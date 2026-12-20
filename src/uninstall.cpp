// UAC Switch per-user uninstaller. Neither executable accepts a target path.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "identity.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "uuid.lib")

namespace {
using Microsoft::WRL::ComPtr;
using std::wstring;
constexpr wchar_t title[] = L"Uninstall UAC Switch";
constexpr wchar_t mismatch[] = L"The item does not match this installation. It was left in place.";
constexpr wchar_t unsafe[] = L"To remove UAC Switch, open Installed apps and choose Uninstall.";
constexpr DWORD pathSize = 32768;

struct Error {
    wstring item;
    DWORD code;
};
[[noreturn]] void fail(const wstring& text, DWORD code = GetLastError()) {
    throw Error{text, code};
}
bool missing(DWORD code) {
    return code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
}
bool equal(const wstring& a, const wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
wstring quoted(const wstring& file) {
    return L"\"" + file + L"\"";
}

struct Handle {
    HANDLE h = nullptr;
    explicit Handle(HANDLE value = nullptr) : h(value) {}
    Handle(const Handle&) = delete;
    Handle(Handle&& other) noexcept : h(std::exchange(other.h, nullptr)) {}
    ~Handle() { reset(); }
    explicit operator bool() const { return h && h != INVALID_HANDLE_VALUE; }
    void reset() {
        if (*this)
            CloseHandle(h);
        h = nullptr;
    }
};

struct Paths {
    wstring installRoot, programs, pinned, temp;
    wstring directory = installRoot + L"\\" + id::Name;
    wstring app = directory + L"\\UAC Switch.exe";
    wstring self = directory + L"\\Uninstall UAC Switch.exe";
    wstring shortcut = programs + L"\\UAC Switch.lnk";
    wstring pin = pinned + L"\\TaskBar\\UAC Switch.lnk";
    wstring worker(DWORD pid) const {
        return temp + L"\\UAC Switch removal " + std::to_wstring(pid) + L".exe";
    }
};

wstring processImage(HANDLE process) {
    wstring path(pathSize, L'\0');
    DWORD size = pathSize;
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size))
        fail(unsafe);
    path.resize(size);
    return path;
}

// A filename alone is insufficient. Check the opened object, including the
// resolved path of all its ancestors. Keep that same object open for removal.
void verifyFile(HANDLE file, const wstring& path, bool directory = false) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info))
        fail(path);
    wstring physical(pathSize, L'\0');
    DWORD size = GetFinalPathNameByHandleW(file, physical.data(), pathSize, VOLUME_NAME_DOS);
    if (!size || size >= pathSize)
        fail(path);
    physical.resize(size);
    if (path.size() < 3 || path[1] != L':' || path[2] != L'\\' ||
        GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED || !equal(physical, L"\\\\?\\" + path) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        directory != !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (!directory && info.nNumberOfLinks != 1))
        fail(path + L"\n\n" + mismatch, 0);
}

Handle openChecked(const wstring& path, DWORD access, DWORD share, bool directory = false,
                   bool optional = false) {
    DWORD flags = FILE_FLAG_OPEN_REPARSE_POINT | (directory ? FILE_FLAG_BACKUP_SEMANTICS : 0);
    for (int attempt = 0;; ++attempt) {
        Handle file(CreateFileW(path.c_str(), access, share, nullptr, OPEN_EXISTING, flags, nullptr));
        if (file) {
            verifyFile(file.h, path, directory);
            return file;
        }
        DWORD code = GetLastError();
        if (optional && missing(code))
            return Handle{};
        if (code != ERROR_SHARING_VIOLATION || attempt >= 6)
            fail(path, code);
        Sleep(80);
    }
}
void verifyGone(const wstring& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        fail(path, ERROR_ALREADY_EXISTS);
    DWORD code = GetLastError();
    if (!missing(code))
        fail(path, code);
}
bool erase(Handle& file, const wstring& path, bool directory = false) {
    if (!file)
        return true;
    verifyFile(file.h, path, directory);
    FILE_DISPOSITION_INFO_EX remove{FILE_DISPOSITION_FLAG_DELETE |
                                    FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                                    FILE_DISPOSITION_FLAG_FORCE_IMAGE_SECTION_CHECK};
    for (int attempt = 0;
         !SetFileInformationByHandle(file.h, FileDispositionInfoEx, &remove, sizeof remove); ++attempt) {
        DWORD code = GetLastError();
        if (directory && code == ERROR_DIR_NOT_EMPTY)
            return false;
        if (attempt >= 10 || (code != ERROR_SHARING_VIOLATION && code != ERROR_ACCESS_DENIED))
            fail(path, code);
        Sleep(100);
    }
    file.reset();
    verifyGone(path);
    return true;
}
Handle lockForRemoval(Handle& reader, const wstring& path) {
    // Keep the same file identity while upgrading our own read lock. The app
    // and Explorer may hold non-delete-sharing handles until they have closed.
    Handle hold(ReOpenFile(reader.h, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                           FILE_FLAG_OPEN_REPARSE_POINT));
    if (!hold)
        fail(path);
    reader.reset();
    for (int attempt = 0;; ++attempt) {
        Handle file(
            ReOpenFile(hold.h, GENERIC_READ | DELETE, FILE_SHARE_READ, FILE_FLAG_OPEN_REPARSE_POINT));
        if (file) {
            verifyFile(file.h, path);
            return file;
        }
        DWORD code = GetLastError();
        if (attempt >= 12 || code != ERROR_SHARING_VIOLATION)
            fail(path, code);
        Sleep(80);
    }
}
Handle readApplication(const wstring& path) {
    Handle reader = openChecked(path, GENERIC_READ, FILE_SHARE_READ, false, true);
    if (!reader)
        return reader;
    // Map resource data only. Never run any code from the candidate file.
    HMODULE image = LoadLibraryExW(path.c_str(), nullptr,
                                   LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    constexpr WORD stamp[]{0x55c1, 0x38a0, 0x4f32, 0x8933, 0xac97, 0x6e12, 0xb7ca, 0x0111};
    HRSRC resource = image ? FindResourceW(image, MAKEINTRESOURCEW(303), RT_RCDATA) : nullptr;
    HGLOBAL loaded = resource ? LoadResource(image, resource) : nullptr;
    const void* bytes = loaded ? LockResource(loaded) : nullptr;
    bool valid = bytes && SizeofResource(image, resource) == sizeof stamp &&
                 std::memcmp(bytes, stamp, sizeof stamp) == 0;
    if (image)
        FreeLibrary(image);
    if (!valid)
        fail(path + L"\n\n" + mismatch, 0);
    return reader;
}

struct Key {
    HKEY key = nullptr;
    Key(HKEY hive, PCWSTR path, REGSAM access) {
        LSTATUS status = RegOpenKeyExW(hive, path, REG_OPTION_OPEN_LINK, access | KEY_QUERY_VALUE, &key);
        if (!missing(status) && status != ERROR_SUCCESS)
            fail(path, status);
    }
    Key(const Key&) = delete;
    ~Key() {
        if (key)
            RegCloseKey(key);
    }
    bool matches(PCWSTR name, const wstring& expected, size_t pathChars = 0) const {
        if (!key)
            return false;
        DWORD size = static_cast<DWORD>((expected.size() + 1) * sizeof(wchar_t));
        DWORD type = 0;
        wstring text(expected.size() + 1, L'\0');
        LSTATUS status =
            RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(text.data()), &size);
        if (missing(status) || status == ERROR_MORE_DATA)
            return false;
        if (status != ERROR_SUCCESS)
            fail(name, status);
        if (type != REG_SZ || size != text.size() * sizeof(wchar_t) || text.back() != L'\0' ||
            text.find(L'\0') != expected.size())
            return false;
        if (pathChars > expected.size())
            return false;
        int n = static_cast<int>(pathChars);
        return (!pathChars ||
                CompareStringOrdinal(text.c_str(), n, expected.c_str(), n, TRUE) == CSTR_EQUAL) &&
               std::memcmp(text.data() + pathChars, expected.c_str() + pathChars,
                           (expected.size() - pathChars) * sizeof(wchar_t)) == 0;
    }
};

void checkPrivateKey(const Key& entry, PCWSTR path) {
    if (!entry.key)
        return;
    if (!entry.matches(L"Owner", id::Owner))
        fail(wstring(path) + L"\n\n" + mismatch, 0);
    DWORD children{};
    LSTATUS status = RegQueryInfoKeyW(entry.key, nullptr, nullptr, nullptr, &children, nullptr, nullptr,
                                      nullptr, nullptr, nullptr, nullptr, nullptr);
    if (status != ERROR_SUCCESS || children)
        fail(path, children ? ERROR_DIR_NOT_EMPTY : status);
}
void registry(const Paths& paths, HKEY hive, bool remove) {
    const wstring launch = quoted(paths.app) + L" " + id::Background;
    {
        Key prefs(hive, id::PrefKey, DELETE);
        Key arp(hive, id::ARP, DELETE);
        Key run(hive, id::Run, KEY_SET_VALUE);
        checkPrivateKey(prefs, id::PrefKey);
        checkPrivateKey(arp, id::ARP);
        if (arp.key && (!arp.matches(L"InstallLocation", paths.directory, paths.directory.size()) ||
                        !arp.matches(L"UninstallString", quoted(paths.self), paths.self.size() + 2)))
            fail(wstring(id::ARP) + L"\n\n" + mismatch, 0);
        if (!remove)
            return;
        if (run.matches(id::Name, launch, paths.app.size() + 2)) {
            LSTATUS status = RegDeleteValueW(run.key, id::Name);
            if (status != ERROR_SUCCESS && !missing(status))
                fail(id::Run, status);
        }
        // Delete only the two verified leaves. Never recursively walk Software.
        for (const auto* item : {&prefs, &arp})
            if (item->key) {
                LSTATUS status = RegDeleteKeyW(item->key, L"");
                if (status != ERROR_SUCCESS && !missing(status))
                    fail(id::Name, status);
            }
    }
    if (Key(hive, id::PrefKey, 0).key || Key(hive, id::ARP, 0).key ||
        Key(hive, id::Run, 0).matches(id::Name, launch, paths.app.size() + 2))
        fail(L"Windows still reports an app registration.", ERROR_BUSY);
}

struct HostSearch {
    const wstring& path;
    HWND window = nullptr;
    HANDLE process = nullptr;
    DWORD pid = 0;
    wstring buffer = wstring(pathSize, L'\0');
};
BOOL CALLBACK findHost(HWND window, LPARAM param) {
    auto& result = *reinterpret_cast<HostSearch*>(param);
    wchar_t name[128]{};
    DWORD pid = 0;
    if (!GetClassNameW(window, name, ARRAYSIZE(name)) || wcscmp(name, id::Host) ||
        !GetWindowThreadProcessId(window, &pid))
        return TRUE;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    DWORD size = pathSize;
    if (!process || !QueryFullProcessImageNameW(process.h, 0, result.buffer.data(), &size) ||
        CompareStringOrdinal(result.buffer.c_str(), -1, result.path.c_str(), -1, TRUE) != CSTR_EQUAL)
        return TRUE;
    result.window = window;
    result.process = std::exchange(process.h, nullptr);
    result.pid = pid;
    return FALSE;
}
void closeApp(const wstring& path) {
    HostSearch result{path};
    if (!EnumWindows(findHost, reinterpret_cast<LPARAM>(&result)) && !result.process)
        fail(path);
    Handle process(result.process);
    if (!process || WaitForSingleObject(process.h, 0) == WAIT_OBJECT_0)
        return;
    DWORD pid = 0;
    if (result.window && GetWindowThreadProcessId(result.window, &pid) && pid == result.pid &&
        !PostMessageW(result.window, WM_CLOSE, 0, 0) &&
        WaitForSingleObject(process.h, 100) != WAIT_OBJECT_0)
        fail(
            L"Close any open confirmation and choose Exit UAC Switch from the desktop indicator or settings menu.");
    if (WaitForSingleObject(process.h, 8000) != WAIT_OBJECT_0)
        fail(
            L"Close any open confirmation and choose Exit UAC Switch from the desktop indicator or settings menu.",
            ERROR_TIMEOUT);
}

bool targetMatches(const wstring& file, const wstring& app) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persistence;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&persistence)) ||
        FAILED(persistence->Load(file.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE)))
        return false;
    wstring target(pathSize, L'\0'), args(pathSize, L'\0');
    if (link->GetPath(target.data(), pathSize, nullptr, SLGP_RAWPATH) != S_OK ||
        !equal(target.c_str(), app) || FAILED(link->GetArguments(args.data(), pathSize)) || args.front())
        return false;
    ComPtr<IPropertyStore> properties;
    PROPVARIANT value{};
    if (FAILED(link.As(&properties)) || FAILED(properties->GetValue(PKEY_AppUserModel_ID, &value)))
        return false;
    bool valid = value.vt == VT_EMPTY ||
                 (value.vt == VT_LPWSTR && value.pwszVal && wcscmp(value.pwszVal, id::AppID) == 0);
    PropVariantClear(&value);
    return valid;
}
bool requestUnpin(const wstring& shortcut) {
    ComPtr<IShellItem> item;
    ComPtr<IStartMenuPinnedList> list;
    return SUCCEEDED(SHCreateItemFromParsingName(shortcut.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
           SUCCEEDED(CoCreateInstance(CLSID_StartMenuPin, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&list))) &&
           list->RemoveFromList(item.Get()) == S_OK;
}
enum class Pin { absent, verified, unknown };
Pin pinState(const Paths& paths) {
    if (paths.pinned.empty())
        return Pin::unknown;
    try {
        Handle read =
            openChecked(paths.pin, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, false, true);
        if (!read)
            return Pin::absent;
        return targetMatches(paths.pin, paths.app) ? Pin::verified : Pin::unknown;
    } catch (const Error&) {
        return Pin::unknown;
    }
}

// Pin storage belongs to Windows. Only ask the shell to unpin. Never edit
// Explorer settings or delete a link inside the shell-managed pinned folder.
struct Ui {
    void (*stop)(const wstring&);
    bool (*unpin)(const wstring&);
    bool (*manualUnpin)();
};

void shortcuts(const Paths& paths, const Ui& ui) {
    Handle read = openChecked(paths.shortcut, GENERIC_READ, FILE_SHARE_READ, false, true);
    bool owned = read && targetMatches(paths.shortcut, paths.app);
    const Pin before = pinState(paths);
    bool shellError = owned && !ui.unpin(paths.shortcut);
    Pin state = pinState(paths);
    if (state == Pin::verified) {
        shellError = !ui.unpin(paths.pin);
        for (int count = 0; count < 12 && state == Pin::verified; ++count) {
            Sleep(60);
            state = pinState(paths);
        }
    }
    // On Windows 11 the request can return a failure even when Explorer has
    // already removed the verified pin. Check its actual transition as well.
    const bool removed = before == Pin::verified && state == Pin::absent;
    if (!removed && (shellError || state != Pin::absent) && !ui.manualUnpin())
        fail(L"Cancelled", ERROR_CANCELLED);
    if (owned) {
        Handle link = lockForRemoval(read, paths.shortcut);
        erase(link, paths.shortcut);
    }
}

bool removeInstallation(const Paths& paths, HKEY hive, Handle& self, const Ui& ui) {
    verifyFile(self.h, paths.self);
    registry(paths, hive, false);
    Handle reader = readApplication(paths.app);
    if (reader)
        ui.stop(paths.app);
    Handle app = reader ? lockForRemoval(reader, paths.app) : Handle{};
    Handle directory = openChecked(paths.directory, FILE_READ_ATTRIBUTES | DELETE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, true);
    shortcuts(paths, ui);
    erase(app, paths.app);
    verifyGone(paths.app);
    registry(paths, hive, true);
    erase(self, paths.self);
    return erase(directory, paths.directory, true);
}

#include "uninstall_worker.h"

#ifndef UAC_SWITCH_REMOVER_TEST
wstring folder(REFKNOWNFOLDERID id, bool optional = false) {
    PWSTR raw = nullptr;
    HRESULT hr = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw);
    wstring result = raw ? raw : L"";
    CoTaskMemFree(raw);
    if (FAILED(hr) && !optional)
        fail(L"Windows could not find the user folder.", HRESULT_CODE(hr));
    return result;
}

int prompt(PCWSTR heading, PCWSTR text, PCWSTR action = nullptr, bool warning = false) {
    constexpr int accept = 1010;
    TASKDIALOG_BUTTON button{accept, action};
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof config;
    config.hInstance = GetModuleHandleW(nullptr);
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    config.pszWindowTitle = title;
    config.pszMainInstruction = heading;
    config.pszContent = text;
    config.pszMainIcon = warning ? TD_WARNING_ICON : MAKEINTRESOURCEW(101);
    config.dwCommonButtons = action ? TDCBF_CANCEL_BUTTON : TDCBF_OK_BUTTON;
    if (action) {
        config.cButtons = 1;
        config.pButtons = &button;
        config.nDefaultButton = IDCANCEL;
    }
    int selected = 0;
    if (FAILED(TaskDialogIndirect(&config, &selected, nullptr, nullptr))) {
        if (action) {
            MessageBoxW(nullptr, L"Windows could not display the confirmation. Nothing was removed.",
                        title, MB_ICONERROR | MB_OK);
            return 0;
        }
        MessageBoxW(nullptr, text, title, MB_OK | (warning ? MB_ICONWARNING : MB_ICONINFORMATION));
    }
    return selected == accept;
}
bool manualUnpin() {
    return prompt(L"Check your taskbar before continuing",
                  L"If UAC Switch is pinned, right-click its icon and choose “Unpin from taskbar”. "
                  L"Windows may leave a broken pin if you skip this step.",
                  L"Continue uninstalling", true) != 0;
}
int report(const Error& error) {
    if (error.code == ERROR_CANCELLED)
        return ERROR_CANCELLED;
    auto text = error.item;
    if (error.code) {
        wchar_t message[1024]{};
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error.code,
                       0, message, ARRAYSIZE(message), nullptr);
        text += L"\n\nWindows error " + std::to_wstring(error.code) + L"\n" + message;
    }
    if (error.code == ERROR_ACCESS_DENIED || error.code == ERROR_SHARING_VIOLATION ||
        error.code == ERROR_BUSY)
        text += L"\nClose any app using this item and run the uninstaller again.";
    prompt(L"Uninstall could not finish", text.c_str(), nullptr, true);
    return error.code ? static_cast<int>(error.code) : ERROR_INVALID_DATA;
}
int confirmAndRemove(const Paths& paths, Handle& original) {
    try {
        if (!prompt(
                L"Uninstall UAC Switch?",
                L"This will close UAC Switch and remove its files, preferences, startup entry and Start menu shortcut. "
                L"If Windows leaves a taskbar pin, right-click it and choose “Unpin from taskbar”.\n\n"
                L"Your current User Account Control setting will stay the same.",
                L"Uninstall"))
            return ERROR_CANCELLED;
        bool empty = removeInstallation(paths, HKEY_CURRENT_USER, original,
                                        {closeApp, requestUnpin, manualUnpin});
        prompt(L"UAC Switch was removed",
               empty ? L"Your User Account Control setting is unchanged."
                     : L"The installation folder was kept because it contains other files. "
                       L"Your User Account Control setting is unchanged.");
        return 0;
    } catch (const Error& error) {
        return report(error);
    } catch (...) {
        return report({title, ERROR_NOT_ENOUGH_MEMORY});
    }
}
#endif
} // namespace

#ifndef UAC_SWITCH_REMOVER_TEST
int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ PWSTR arguments, _In_ int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    INITCOMMONCONTROLSEX controls{sizeof controls, ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr))
        return report({title, static_cast<DWORD>(HRESULT_CODE(hr))});
    struct Apartment {
        ~Apartment() { CoUninitialize(); }
    } apartment;
    try {
        Paths paths{folder(FOLDERID_UserProgramFiles), folder(FOLDERID_Programs),
                    folder(FOLDERID_UserPinned, true), folder(FOLDERID_LocalAppData) + L"\\Temp"};
        auto image = processImage(GetCurrentProcess());
        if (equal(image, paths.self)) {
            if (*arguments)
                fail(unsafe, ERROR_INVALID_PARAMETER);
            launchWorker(paths);
            return 0;
        }
        if (!*arguments)
            fail(unsafe, ERROR_INVALID_PARAMETER);
        return runWorker(paths, image, arguments,
                         [&](Handle& original) { return confirmAndRemove(paths, original); });
    } catch (const Error& error) {
        return report(error);
    } catch (...) {
        return report({title, ERROR_NOT_ENOUGH_MEMORY});
    }
}
#endif
