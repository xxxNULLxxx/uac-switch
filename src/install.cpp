// Per-user installer. Windows supplies both the program and Start menu folders.
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <ktmw32.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include "identity.h"

#pragma comment(lib, "ktmw32.lib")

namespace {
using Microsoft::WRL::ComPtr;
using std::wstring;
using Bytes = std::vector<BYTE>;
constexpr wchar_t appFile[] = L"UAC Switch.exe";
constexpr wchar_t removeFile[] = L"Uninstall UAC Switch.exe";
constexpr wchar_t description[] = L"View and manage User Account Control settings.";
enum class Mode { Interactive, Quiet, Invalid };

// Shell launchers may quote an argument or leave whitespace after it.
// Compare parsed arguments, never the raw tail supplied to wWinMain.
Mode setupMode(PCWSTR commandLine) {
    int count = 0;
    auto args = CommandLineToArgvW(commandLine, &count);
    if (!args)
        return Mode::Invalid;
    Mode mode = Mode::Invalid;
    if (count == 1)
        mode = Mode::Interactive;
    else if (count == 2 && wcscmp(args[1], L"--quiet") == 0)
        mode = Mode::Quiet;
    LocalFree(args);
    return mode;
}

struct Error {
    wstring where;
    DWORD code;
};
[[noreturn]] void fail(const wstring& where, DWORD code = GetLastError()) {
    throw Error{where, code};
}
void check(HRESULT hr, PCWSTR what) {
    if (FAILED(hr))
        fail(what, static_cast<DWORD>(hr));
}
void reg(LSTATUS rc, PCWSTR what) {
    if (rc)
        fail(what, rc);
}
wstring quote(const wstring& path) {
    return L"\"" + path + L"\"";
}

struct Paths {
    wstring installRoot, programs;
    wstring dir = installRoot + L"\\" + id::Name;
    wstring app = dir + L"\\" + appFile;
    wstring uninstaller = dir + L"\\" + removeFile;
    wstring shortcut = programs + L"\\" + id::Name + L".lnk";
    wstring startup = quote(app) + L" " + id::Background;
};

// Match the uninstaller's fixed-drive, no-redirection and single-link checks.
// Only a newly created object's own handle can be marked for rollback.
struct File {
    HANDLE h = INVALID_HANDLE_VALUE;
    bool undo = false;
    File() = default;
    File(const File&) = delete;
    ~File() {
        if (h == INVALID_HANDLE_VALUE)
            return;
        FILE_DISPOSITION_INFO disposition{TRUE};
        if (undo &&
            !SetFileInformationByHandle(h, FileDispositionInfo, &disposition, sizeof disposition))
            std::fwprintf(stderr, L"Could not roll back an owned file or directory (%lu).\n",
                          GetLastError());
        CloseHandle(h);
    }
    void verify(const wstring& path, bool directory) const {
        BY_HANDLE_FILE_INFORMATION info{};
        wchar_t resolved[MAX_PATH + 4]{};
        if (!GetFileInformationByHandle(h, &info))
            fail(path);
        DWORD n = GetFinalPathNameByHandleW(h, resolved, ARRAYSIZE(resolved), VOLUME_NAME_DOS);
        if (!n || n >= ARRAYSIZE(resolved) || path.size() < 3 || path[1] != L':' ||
            GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED ||
            CompareStringOrdinal(resolved, -1, (L"\\\\?\\" + path).c_str(), -1, TRUE) != CSTR_EQUAL ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
            !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory ||
            (!directory && info.nNumberOfLinks != 1))
            fail(path, ERROR_INVALID_DATA);
    }
    void folder(const wstring& path, bool create = false) {
        if (create && !CreateDirectoryW(path.c_str(), nullptr))
            fail(path);
        h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | (create ? DELETE : 0),
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            fail(path);
        verify(path, true);
        undo = create;
    }
    Bytes read(const wstring& path) const {
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || size.QuadPart > 32 * 1024 * 1024)
            fail(path, ERROR_BAD_LENGTH);
        if (!SetFilePointerEx(h, {}, nullptr, FILE_BEGIN))
            fail(path);
        Bytes data(size.LowPart);
        DWORD count{};
        if (!ReadFile(h, data.data(), size.LowPart, &count, nullptr) || count != size.LowPart)
            fail(path, ERROR_READ_FAULT);
        return data;
    }
    void create(const wstring& path, const Bytes& data) {
        h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ, nullptr,
                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            fail(path);
        undo = true;
        verify(path, false);
        DWORD count{};
        if (!WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &count, nullptr) ||
            count != data.size() || !FlushFileBuffers(h) || read(path) != data)
            fail(path, ERROR_WRITE_FAULT);
    }
};

// Only the two images built into setup are installed. Never load a sidecar
// executable from the download folder. Verify the image type before writing.
Bytes payload(HMODULE module, WORD resource, PCWSTR path) {
    HRSRC item = FindResourceW(module, MAKEINTRESOURCEW(resource), RT_RCDATA);
    HGLOBAL block = item ? LoadResource(module, item) : nullptr;
    const auto* data = block ? static_cast<const BYTE*>(LockResource(block)) : nullptr;
    const DWORD size = item ? SizeofResource(module, item) : 0;
    if (!data || size > 32 * 1024 * 1024)
        fail(path, ERROR_RESOURCE_DATA_NOT_FOUND);
    Bytes bytes(data, data + size);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 pe{};
    if (bytes.size() < sizeof dos + sizeof pe)
        fail(path, ERROR_BAD_EXE_FORMAT);
    std::memcpy(&dos, bytes.data(), sizeof dos);
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        static_cast<size_t>(dos.e_lfanew) > bytes.size() - sizeof pe)
        fail(path, ERROR_BAD_EXE_FORMAT);
    std::memcpy(&pe, bytes.data() + dos.e_lfanew, sizeof pe);
    if (pe.Signature != IMAGE_NT_SIGNATURE || pe.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        pe.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        pe.OptionalHeader.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_GUI ||
        !(pe.FileHeader.Characteristics & IMAGE_FILE_EXECUTABLE_IMAGE) ||
        (pe.FileHeader.Characteristics & IMAGE_FILE_DLL))
        fail(path, ERROR_BAD_EXE_FORMAT);

    return bytes;
}

// Serialize in memory so writing the .lnk can use CREATE_NEW too.
Bytes shortcut(const Paths& p) {
    ComPtr<IShellLinkW> link;
    check(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)),
          L"Shell link");
    check(link->SetPath(p.app.c_str()), L"Target");
    check(link->SetWorkingDirectory(p.dir.c_str()), L"Working directory");
    check(link->SetIconLocation(p.app.c_str(), 0), L"Icon");
    check(link->SetDescription(description), L"Description");
    ComPtr<IPropertyStore> properties;
    check(link.As(&properties), L"Shortcut properties");
    PROPVARIANT value{};
    check(InitPropVariantFromString(id::AppID, &value), L"App ID");
    HRESULT result = properties->SetValue(PKEY_AppUserModel_ID, value);
    PropVariantClear(&value);
    check(result, L"App ID");
    check(properties->Commit(), L"Shortcut properties");
    ComPtr<IPersistStream> persistence;
    ComPtr<IStream> stream;
    check(link.As(&persistence), L"Shortcut persistence");
    check(CreateStreamOnHGlobal(nullptr, TRUE, &stream), L"Shortcut memory");
    check(persistence->Save(stream.Get(), TRUE), L"Save shortcut");
    STATSTG stat{};
    check(stream->Stat(&stat, STATFLAG_NONAME), L"Shortcut size");
    if (!stat.cbSize.QuadPart || stat.cbSize.QuadPart > 1024 * 1024)
        fail(p.shortcut, ERROR_BAD_LENGTH);
    Bytes data(stat.cbSize.LowPart);
    check(stream->Seek({}, STREAM_SEEK_SET, nullptr), L"Shortcut seek");
    ULONG count{};
    check(stream->Read(data.data(), stat.cbSize.LowPart, &count), L"Shortcut data");
    if (count != data.size())
        fail(p.shortcut, ERROR_READ_FAULT);
    return data;
}

// Stage all registry changes together. Other programs never see a partial
// registration, and a rollback cannot erase a concurrent writer's data.
struct Transaction {
    HANDLE handle = CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr);
    bool committed = false;
    Transaction() {
        if (handle == INVALID_HANDLE_VALUE)
            fail(L"Registry transaction");
    }
    Transaction(const Transaction&) = delete;
    ~Transaction() {
        if (!committed)
            RollbackTransaction(handle);
        CloseHandle(handle);
    }
    void commit() {
        if (!CommitTransaction(handle))
            fail(L"Commit registry transaction");
        committed = true;
    }
};
struct Key {
    HKEY key{};
    Key() = default;
    Key(const Key&) = delete;
    ~Key() {
        if (key)
            RegCloseKey(key);
    }
    void open(HKEY root, PCWSTR path, HANDLE tx, bool shared = false) {
        DWORD disposition{};
        reg(RegCreateKeyTransactedW(root, path, 0, nullptr, REG_OPTION_NON_VOLATILE,
                                    KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, &disposition, tx,
                                    nullptr),
            path);
        if (!shared && disposition != REG_CREATED_NEW_KEY)
            fail(path, ERROR_ALREADY_EXISTS);
    }
    void write(PCWSTR name, DWORD type, const void* data, DWORD size) {
        LSTATUS rc = RegQueryValueExW(key, name, nullptr, nullptr, nullptr, nullptr);
        if (rc != ERROR_FILE_NOT_FOUND)
            fail(name, rc ? rc : ERROR_ALREADY_EXISTS);
        reg(RegSetValueExW(key, name, 0, type, static_cast<const BYTE*>(data), size), name);
    }
    void text(PCWSTR name, const wstring& data) {
        write(name, REG_SZ, data.c_str(), static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t)));
    }
    void number(PCWSTR name, DWORD data) { write(name, REG_DWORD, &data, sizeof data); }
};
void registerApp(const Paths& p, HKEY root, HANDLE tx, DWORD sizeKiB, bool show) {
    Key arp, prefs, run;
    arp.open(root, id::ARP, tx);
    prefs.open(root, id::PrefKey, tx);
    if (show) {
        run.open(root, id::Run, tx, true);
        run.text(id::Name, p.startup);
    }
    arp.text(L"Owner", id::Owner);
    arp.text(L"InstallLocation", p.dir);
    arp.text(L"UninstallString", quote(p.uninstaller));
    arp.text(L"DisplayIcon", quote(p.app) + L",0");
    arp.text(L"DisplayName", id::Name);
    arp.text(L"DisplayVersion", id::Version);
    arp.text(L"Publisher", L"xxxNULLxxx");
    arp.text(L"URLInfoAbout", L"https://github.com/xxxNULLxxx/uac-switch");
    arp.text(L"HelpLink", L"https://github.com/xxxNULLxxx/uac-switch/issues");
    arp.number(L"NoModify", 1);
    arp.number(L"NoRepair", 1);
    arp.number(L"EstimatedSize", sizeKiB);
    prefs.text(L"Owner", id::Owner);
    prefs.number(L"Corner", 0);
    prefs.number(L"Top", 0);
}
void deploy(const Paths& p, HKEY root, bool show, HMODULE module) {
    if (p.startup.size() >= MAX_PATH || p.uninstaller.size() >= MAX_PATH ||
        p.shortcut.size() >= MAX_PATH)
        fail(p.dir, ERROR_FILENAME_EXCED_RANGE);
    File installRoot, programs;

    installRoot.folder(p.installRoot);
    programs.folder(p.programs);
    for (const auto* path : {&p.dir, &p.shortcut}) {
        if (GetFileAttributesW(path->c_str()) != INVALID_FILE_ATTRIBUTES)
            fail(*path, ERROR_ALREADY_EXISTS);
        DWORD code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND)
            fail(*path, code);
    }
    const Bytes app = payload(module, 201, appFile);
    const Bytes remove = payload(module, 202, removeFile);
    Transaction tx;
    registerApp(p, root, tx.handle, static_cast<DWORD>((app.size() + remove.size() + 1023) / 1024),
                show);
    File dir, program, uninstaller, link;
    dir.folder(p.dir, true);
    program.create(p.app, app);
    uninstaller.create(p.uninstaller, remove);
    link.create(p.shortcut, shortcut(p));
    tx.commit();
    dir.undo = program.undo = uninstaller.undo = link.undo = false;
}
#ifndef UAC_SWITCH_INSTALL_TEST
wstring folder(REFKNOWNFOLDERID id, DWORD flags) {
    PWSTR path{};
    const HRESULT hr = SHGetKnownFolderPath(id, flags, nullptr, &path);
    wstring result = path ? path : L"";
    CoTaskMemFree(path);
    check(hr, L"Windows could not locate a required user folder.");
    if (result.empty())
        fail(L"User folder", ERROR_PATH_NOT_FOUND);
    return result;
}

constexpr wchar_t title[] = L"UAC Switch Setup";
bool prompt(PCWSTR heading, const wstring& text, PCWSTR action, BOOL* indicator = nullptr) {
    constexpr int accept = 1010;
    TASKDIALOG_BUTTON button{accept, action};
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof config;
    config.hInstance = GetModuleHandleW(nullptr);
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    config.pszWindowTitle = title;
    config.pszMainIcon = MAKEINTRESOURCEW(101);
    config.pszMainInstruction = heading;
    config.pszContent = text.c_str();
    config.dwCommonButtons = indicator ? TDCBF_CANCEL_BUTTON : TDCBF_CLOSE_BUTTON;
    config.cButtons = 1;
    config.pButtons = &button;
    config.nDefaultButton = accept;
    if (indicator) {
        config.dwFlags |= TDF_VERIFICATION_FLAG_CHECKED;
        config.pszVerificationText = L"Show the desktop indicator and start at sign-in";
    }
    int answer = 0;
    const HRESULT hr = TaskDialogIndirect(&config, &answer, nullptr, indicator);
    if (FAILED(hr) && !indicator) {
        MessageBoxW(nullptr, text.c_str(), title, MB_OK | MB_ICONINFORMATION);
        return false;
    }
    check(hr, L"Windows could not show the setup window.");
    return answer == accept;
}

int report(const Error& e, bool quiet) {
    if (!quiet) {
        const bool collision = e.code == ERROR_ALREADY_EXISTS || e.code == ERROR_FILE_EXISTS;
        wstring text =
            collision
                ? L"UAC Switch or one of its files already exists. Uninstall the previous version in Installed apps before installing again. Setup won't overwrite existing files."
                : L"Setup could not finish. Check that this account can write to its local Programs and Start menu folders.";
        wchar_t message[512]{};
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e.code, 0,
                       message, ARRAYSIZE(message), nullptr);
        text += L"\n\n" + e.where + L"\n" + message + L" (" + std::to_wstring(e.code) + L")";
        MessageBoxW(nullptr, text.c_str(), title, MB_OK | MB_ICONWARNING);
    }
    return e.code ? static_cast<int>(e.code) : ERROR_INSTALL_FAILURE;
}
#endif
} // namespace

#ifndef UAC_SWITCH_INSTALL_TEST
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    const auto mode = setupMode(GetCommandLineW());
    if (mode == Mode::Invalid)
        return ERROR_INVALID_PARAMETER;
    const bool quiet = mode == Mode::Quiet;
    try {
        if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32))
            fail(L"Library search");
        INITCOMMONCONTROLSEX common{sizeof common, ICC_STANDARD_CLASSES};
        if (!InitCommonControlsEx(&common))
            fail(L"Common controls");
        check(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE), L"COM");
        struct Apartment {
            ~Apartment() { CoUninitialize(); }
        } apartment;
        const Paths paths{folder(FOLDERID_UserProgramFiles, KF_FLAG_DONT_VERIFY),
                          folder(FOLDERID_Programs, KF_FLAG_DONT_VERIFY)};
        BOOL indicator = TRUE;
        if (!quiet &&
            !prompt(
                L"Install UAC Switch?",
                L"Setup will install the app for your Windows account and add it to Start. Your UAC setting will stay the same.\n\n" +
                    paths.dir,
                L"Install", &indicator))
            return ERROR_CANCELLED;
        // Create the shared per-user roots only after the user accepts.
        if (paths.installRoot != folder(FOLDERID_UserProgramFiles, KF_FLAG_CREATE) ||
            paths.programs != folder(FOLDERID_Programs, KF_FLAG_CREATE))
            fail(L"Windows changed the installation path. Please try again.", ERROR_RETRY);
        deploy(paths, HKEY_CURRENT_USER, indicator != FALSE, GetModuleHandleW(nullptr));
        SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, paths.shortcut.c_str(), nullptr);
        if (!quiet &&
            prompt(
                L"UAC Switch is installed",
                L"Find UAC Switch in Start. To keep it on the taskbar, right-click the app and choose Pin to taskbar.",
                L"Open UAC Switch")) {
            SHELLEXECUTEINFOW info{};
            info.cbSize = sizeof info;
            info.lpFile = paths.app.c_str();
            info.lpDirectory = paths.dir.c_str();
            info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
            info.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&info))
                MessageBoxW(nullptr, L"The app is installed. Open UAC Switch from Start.", title,
                            MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    } catch (const Error& e) {
        return report(e, quiet);
    } catch (...) {
        return report({title, ERROR_NOT_ENOUGH_MEMORY}, quiet);
    }
}
#endif
