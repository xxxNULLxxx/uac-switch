// Per-user installer. Windows supplies both the program and Start menu folders.
#include <windows.h>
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
#pragma comment(lib, "version.lib")

namespace {
using Microsoft::WRL::ComPtr;
using std::wstring;
using Bytes = std::vector<BYTE>;
constexpr wchar_t appFile[] = L"UAC Switch.exe";
constexpr wchar_t removeFile[] = L"Uninstall UAC Switch.exe";
constexpr wchar_t description[] = L"View and manage User Account Control settings.";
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
    wstring source, installRoot, programs;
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

// Inspect the actual x64 image and its resources without executing the payload.
Bytes payload(const wstring& source, PCWSTR name, bool app) {
    const auto path = source + L"\\" + name;
    File file;
    file.h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file.h == INVALID_HANDLE_VALUE)
        fail(path);
    file.verify(path, false);
    auto bytes = file.read(path);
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

    DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    if (!size || size > bytes.size())
        fail(path, ERROR_BAD_EXE_FORMAT);
    Bytes version(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, version.data()))
        fail(path);
    auto matches = [&](PCWSTR field, PCWSTR expected) {
        void* value{};
        UINT length{};
        wstring key = wstring(L"\\StringFileInfo\\040904b0\\") + field;
        return VerQueryValueW(version.data(), key.c_str(), &value, &length) && value &&
               length >= wcslen(expected) + 1 &&
               std::memcmp(value, expected, (wcslen(expected) + 1) * sizeof(wchar_t)) == 0;
    };
    if (!matches(L"OriginalFilename", name) || !matches(L"ProductName", id::Name) ||
        !matches(L"ProductVersion", id::Version))
        fail(path, ERROR_BAD_EXE_FORMAT);
    HMODULE image = LoadLibraryExW(path.c_str(), nullptr,
                                   LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!image)
        fail(path);
    constexpr WORD stamp[]{0x55c1, 0x38a0, 0x4f32, 0x8933, 0xac97, 0x6e12, 0xb7ca, 0x0111};
    auto resource = FindResourceW(image, MAKEINTRESOURCEW(303), RT_RCDATA);
    HGLOBAL loaded = resource ? LoadResource(image, resource) : nullptr;
    const void* data = loaded ? LockResource(loaded) : nullptr;
    bool valid = app ? (data && SizeofResource(image, resource) == sizeof stamp &&
                        !std::memcmp(data, stamp, sizeof stamp))
                     : !resource;
    FreeLibrary(image);
    if (!valid)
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
void registerApp(const Paths& p, HKEY root, HANDLE tx, DWORD sizeKiB) {
    Key arp, prefs, run;
    arp.open(root, id::ARP, tx);
    prefs.open(root, id::PrefKey, tx);
    run.open(root, id::Run, tx, true);
    run.text(id::Name, p.startup);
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
void deploy(const Paths& p, HKEY root) {
    if (p.startup.size() >= MAX_PATH || p.uninstaller.size() >= MAX_PATH ||
        p.shortcut.size() >= MAX_PATH)
        fail(p.dir, ERROR_FILENAME_EXCED_RANGE);
    File source, installRoot, programs;
    source.folder(p.source);
    installRoot.folder(p.installRoot);
    programs.folder(p.programs);
    for (const auto* path : {&p.dir, &p.shortcut}) {
        if (GetFileAttributesW(path->c_str()) != INVALID_FILE_ATTRIBUTES)
            fail(*path, ERROR_ALREADY_EXISTS);
        DWORD code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND)
            fail(*path, code);
    }
    const Bytes app = payload(p.source, appFile, true);
    const Bytes remove = payload(p.source, removeFile, false);
    Transaction tx;
    registerApp(p, root, tx.handle, static_cast<DWORD>((app.size() + remove.size() + 1023) / 1024));
    File dir, program, uninstaller, link;
    dir.folder(p.dir, true);
    program.create(p.app, app);
    uninstaller.create(p.uninstaller, remove);
    link.create(p.shortcut, shortcut(p));
    tx.commit();
    dir.undo = program.undo = uninstaller.undo = link.undo = false;
}
#ifndef UAC_SWITCH_INSTALL_TEST
wstring folder(REFKNOWNFOLDERID id) {
    PWSTR path{};
    check(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &path), L"Known folder");
    wstring result(path);
    CoTaskMemFree(path);
    return result;
}
#endif
} // namespace

#ifndef UAC_SWITCH_INSTALL_TEST
int wmain(int argc, wchar_t**) {
    if (argc != 1)
        return ERROR_INVALID_PARAMETER;
    try {
        if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32))
            fail(L"Library search");
        check(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE), L"COM");
        struct Apartment {
            ~Apartment() { CoUninitialize(); }
        } apartment;
        wchar_t exe[MAX_PATH]{};
        DWORD count = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
        if (!count || count >= ARRAYSIZE(exe))
            fail(L"Source directory", ERROR_FILENAME_EXCED_RANGE);
        auto slash = wcsrchr(exe, L'\\');
        if (!slash)
            fail(L"Source directory", ERROR_BAD_PATHNAME);
        *slash = 0;
        Paths paths{exe, folder(FOLDERID_UserProgramFiles), folder(FOLDERID_Programs)};
        deploy(paths, HKEY_CURRENT_USER);
        SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, paths.shortcut.c_str(), nullptr);
        std::wprintf(L"Installed %ls\nStart menu shortcut %ls\n", paths.app.c_str(),
                     paths.shortcut.c_str());
        return 0;
    } catch (const Error& e) {
        std::fwprintf(stderr, L"Install failed at %ls (Windows error %lu / 0x%08lX).\n", e.where.c_str(),
                      e.code, e.code);
    } catch (...) {
        std::fwprintf(stderr, L"Install failed unexpectedly.\n");
    }
    return 1;
}
#endif
