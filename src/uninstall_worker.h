// The running image cannot be deleted on Windows. Start an identical, locked
// copy from the user's local temp directory and hand it only four handles.
// No command interpreter, scripts, scheduled tasks, or reboot operations.
struct Child {
    Handle process;
    DWORD pid;
};

template <size_t N>
Child startProcess(const wstring& image, const wstring& args, const wstring& cwd,
                   const std::array<HANDLE, N>& inherited) {
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (!size)
        fail(image);
    std::vector<BYTE> storage(size);
    auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!attributes)
        fail(image, ERROR_NOT_ENOUGH_MEMORY);
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size))
        fail(image);
    struct Release {
        LPPROC_THREAD_ATTRIBUTE_LIST ptr;
        ~Release() { DeleteProcThreadAttributeList(ptr); }
    } release{attributes};
    auto handles = inherited;
    for (auto handle : handles)
        if (!SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
            fail(image);
    if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(),
                                   sizeof(handles), nullptr, nullptr))
        fail(image);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION process{};
    auto command = quoted(image) + L" " + args;
    if (!CreateProcessW(image.c_str(), command.data(), nullptr, nullptr, TRUE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, cwd.c_str(),
                        &startup.StartupInfo, &process))
        fail(image);
    CloseHandle(process.hThread);
    return {Handle(process.hProcess), process.dwProcessId};
}

std::vector<BYTE> readImage(HANDLE file) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 32 * 1024 * 1024 ||
        !SetFilePointerEx(file, {}, nullptr, FILE_BEGIN))
        fail(unsafe, ERROR_BAD_EXE_FORMAT);
    std::vector<BYTE> bytes(size.LowPart);
    DWORD read = 0;
    if (!ReadFile(file, bytes.data(), size.LowPart, &read, nullptr) || read != size.LowPart)
        fail(unsafe, ERROR_READ_FAULT);
    return bytes;
}

Handle makeCopy(const wstring& path, HANDLE original) {
    const auto bytes = readImage(original);
    Handle writer(CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr));
    if (!writer)
        fail(path);
    try {
        verifyFile(writer.h, path);
        DWORD written = 0;
        if (!WriteFile(writer.h, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
            written != bytes.size())
            fail(path, ERROR_WRITE_FAULT);
        Handle reader(ReOpenFile(writer.h, GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 FILE_FLAG_OPEN_REPARSE_POINT));
        if (!reader)
            fail(path);
        writer.reset();
        // Reopen the same object, never a new lookup by name after writing.
        Handle copy(ReOpenFile(reader.h, GENERIC_READ | DELETE, FILE_SHARE_READ,
                               FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_DELETE_ON_CLOSE));
        if (!copy) {
            DWORD code = GetLastError();
            Handle cleanup = lockForRemoval(reader, path);
            erase(cleanup, path);
            fail(path, code);
        }
        reader.reset();
        verifyFile(copy.h, path);
        if (readImage(copy.h) != bytes)
            fail(path, ERROR_BAD_EXE_FORMAT);
        return copy;
    } catch (...) {
        if (writer) {
            FILE_DISPOSITION_INFO remove{TRUE};
            SetFileInformationByHandle(writer.h, FileDispositionInfo, &remove, sizeof remove);
        }
        throw;
    }
}

wstring handleArgs(const std::array<HANDLE, 4>& handles) {
    wstring args = L"--finish";
    for (auto h : handles)
        args += L" " + std::to_wstring(reinterpret_cast<UINT_PTR>(h));
    return args;
}
bool inheritedHandle(HANDLE value) {
    DWORD flags = 0;
    return value && value != INVALID_HANDLE_VALUE && GetHandleInformation(value, &flags) &&
           (flags & HANDLE_FLAG_INHERIT) != 0;
}

std::array<HANDLE, 4> parseHandles(const wstring& args) {
    if (!args.starts_with(L"--finish "))
        fail(unsafe, ERROR_INVALID_PARAMETER);
    std::array<HANDLE, 4> handles{};
    const wchar_t* pos = args.c_str() + 8;
    for (auto& handle : handles) {
        if (*pos != L' ' || pos[1] < L'1' || pos[1] > L'9')
            fail(unsafe, ERROR_INVALID_PARAMETER);
        wchar_t* end = nullptr;
        UINT_PTR value = _wcstoui64(pos + 1, &end, 10);
        if (!value || value > MAXDWORD)
            fail(unsafe, ERROR_INVALID_PARAMETER);
        handle = reinterpret_cast<HANDLE>(value);
        if (!inheritedHandle(handle))
            fail(unsafe, ERROR_INVALID_HANDLE);
        pos = end;
    }
    if (args != handleArgs(handles))
        fail(unsafe, ERROR_INVALID_PARAMETER);
    return handles;
}

void launchWorker(const Paths& paths) {
    Handle directory =
        openChecked(paths.directory, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, true);
    Handle original = openChecked(paths.self, GENERIC_READ | DELETE, FILE_SHARE_READ);
    Handle temp =
        openChecked(paths.temp, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, true);
    const auto path = paths.worker(GetCurrentProcessId());
    Handle copy = makeCopy(path, original.h);
    Handle parent(
        OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, GetCurrentProcessId()));
    Handle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!parent || !ready)
        fail(path);
    const std::array<HANDLE, 4> handles{parent.h, original.h, copy.h, ready.h};
    auto child = startProcess(path, handleArgs(handles), paths.installRoot, handles);
    AllowSetForegroundWindow(child.pid);
    HANDLE wait[]{ready.h, child.process.h};
    DWORD result = WaitForMultipleObjects(ARRAYSIZE(wait), wait, FALSE, 20000);
    if (result != WAIT_OBJECT_0)
        fail(L"Windows could not start the removal process. The app was left in place.",
             result == WAIT_TIMEOUT ? ERROR_TIMEOUT : ERROR_PROCESS_ABORTED);
}

// Windows closes a process's handles before unloading its image. A short,
// windowless system timer holds only the temporary file's delete-on-close
// handle across that boundary. The timer receives no filenames or user data.
void releaseCopy(HANDLE copy) {
    wchar_t path[MAX_PATH]{};
    DWORD size = GetSystemDirectoryW(path, ARRAYSIZE(path));
    if (!size || size >= ARRAYSIZE(path))
        fail(L"Windows system directory");
    const wstring timer = wstring(path) + L"\\timeout.exe";
    auto child = startProcess(timer, L"/T 3 /NOBREAK", path, std::array<HANDLE, 1>{copy});
    if (WaitForSingleObject(child.process.h, 100) != WAIT_TIMEOUT)
        fail(timer, ERROR_PROCESS_ABORTED);
}

template <class Action>
int runWorker(const Paths& paths, const wstring& image, const wstring& args, Action action) {
    auto handles = parseHandles(args);
    Handle parent(handles[0]), original(handles[1]), copy(handles[2]), ready(handles[3]);
    DWORD pid = GetProcessId(parent.h);
    if (!pid || pid == GetCurrentProcessId() || !equal(image, paths.worker(pid)) ||
        !equal(processImage(parent.h), paths.self))
        fail(unsafe, ERROR_INVALID_PARAMETER);
    verifyFile(original.h, paths.self);
    verifyFile(copy.h, image);
    if (readImage(original.h) != readImage(copy.h))
        fail(unsafe, ERROR_BAD_EXE_FORMAT);
    for (auto handle : handles)
        SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0);
    if (!SetEvent(ready.h))
        fail(unsafe);
    int result = ERROR_PROCESS_ABORTED;
    try {
        DWORD exitCode = 1;
        if (WaitForSingleObject(parent.h, 15000) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(parent.h, &exitCode) || exitCode != 0)
            fail(L"The original uninstaller is still running. Close it and try again.", ERROR_BUSY);
        result = action(original);
    } catch (...) {
        releaseCopy(copy.h);
        throw;
    }
    try {
        releaseCopy(copy.h);
    } catch (const Error& error) {
        fail(
            L"Windows could not clean up the temporary uninstaller. Close this window, then remove this file.\n\n" +
                image,
            error.code);
    }
    return result;
}
