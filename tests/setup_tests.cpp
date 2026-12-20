// Exercise the actual setup resources in a unique, local test directory.
#define UAC_SWITCH_INSTALL_TEST
#include "../src/install.cpp"

bool removeFixture(const std::wstring& base, HKEY hive, bool preserveFile);

namespace {
void require(bool ok, PCWSTR label) {
    if (!ok)
        fail(label, ERROR_ASSERTION_FAILURE);
}

// Transacted registry operations require a mounted user hive. This test owns
// only a fresh GUID-named subkey. Remove keys individually, from the leaves up.
struct Fixture {
    wstring name, base;
    HKEY hive{};
    HMODULE setup{};

    void open(PCWSTR file) {
        GUID guid{};
        wchar_t idText[50]{}, cwd[MAX_PATH]{};
        check(CoCreateGuid(&guid), L"Test ID");
        require(StringFromGUID2(guid, idText, 50) > 0, L"Test ID");
        const auto n = GetCurrentDirectoryW(MAX_PATH, cwd);
        require(n && n < MAX_PATH, L"Test directory");
        setup = LoadLibraryExW(file, nullptr,
                               LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        if (!setup)
            fail(file);
        base = wstring(cwd) + L"\\Setup " + idText;
        name = wstring(L"Software\\UACSwitch-SetupTest-") + idText;
        HKEY created{};
        DWORD mode{};
        reg(RegCreateKeyExW(HKEY_CURRENT_USER, name.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                            &created, &mode),
            L"Test key");
        if (mode != REG_CREATED_NEW_KEY) {
            RegCloseKey(created);
            fail(L"Test key already exists", ERROR_ALREADY_EXISTS);
        }
        hive = created;
        if (!CreateDirectoryW(base.c_str(), nullptr))
            fail(base);
        for (auto child : {L"\\Programs", L"\\Start menu", L"\\Pins", L"\\Temp"})
            if (!CreateDirectoryW((base + child).c_str(), nullptr))
                fail(child);
    }
    void close() {
        if (setup) {
            FreeLibrary(setup);
            setup = nullptr;
        }
        if (!hive)
            return;
        for (auto leaf :
             {id::PrefKey, id::ARP, id::Run, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
              L"Software\\Microsoft\\Windows\\CurrentVersion", L"Software\\Microsoft\\Windows",
              L"Software\\Microsoft", L"Software"})
            RegDeleteKeyW(hive, leaf);
        RegCloseKey(hive);
        hive = nullptr;
        reg(RegDeleteKeyW(HKEY_CURRENT_USER, name.c_str()), L"Test root cleanup");
        for (auto child : {L"\\Programs", L"\\Start menu", L"\\Pins", L"\\Temp", L""})
            if (!RemoveDirectoryW((base + child).c_str()))
                fail(base + child);
    }
    ~Fixture() {
        try {
            close();
        } catch (...) {
            std::fwprintf(stderr, L"Check fixture %ls\n", base.c_str());
        }
    }
};
Bytes readImage(PCWSTR path) {
    File file;
    file.h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file.h == INVALID_HANDLE_VALUE)
        fail(path);
    return file.read(path);
}
wstring value(HKEY root, PCWSTR path, PCWSTR name) {
    wchar_t data[512]{};
    DWORD cb = sizeof data;
    LSTATUS code = RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, data, &cb);
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
        return {};
    reg(code, name);
    return data;
}
void exercise(Fixture& fixture, PCWSTR app, PCWSTR remover, bool show) {
    const Paths paths{fixture.base + L"\\Programs", fixture.base + L"\\Start menu"};
    deploy(paths, fixture.hive, show, fixture.setup);
    require(readImage(app) == readImage(paths.app.c_str()), L"App image");
    require(readImage(remover) == readImage(paths.uninstaller.c_str()), L"Uninstaller image");
    require(value(fixture.hive, id::ARP, L"InstallLocation") == paths.dir, L"Install location");
    require(value(fixture.hive, id::ARP, L"UninstallString") == quote(paths.uninstaller),
            L"Removal command");
    require(value(fixture.hive, id::ARP, L"DisplayVersion") == id::Version, L"Version");
    require(value(fixture.hive, id::Run, id::Name) == (show ? paths.startup : L""), L"Startup choice");
    bool refused = false;
    try {
        deploy(paths, fixture.hive, !show, fixture.setup);
    } catch (const Error& e) {
        refused = e.code == ERROR_ALREADY_EXISTS;
    }
    require(refused, L"Existing installation must be preserved");
    require(removeFixture(fixture.base, fixture.hive, show), L"Removal and preservation");
    require(value(fixture.hive, id::Run, id::Name).empty(), L"Startup removal");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 4 || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 2;
    int result = 0;
    try {
        require(setupMode(L"\"Install UAC Switch.exe\"   ") == Mode::Interactive, L"Interactive setup");
        require(setupMode(L"\"Install UAC Switch.exe\" --quiet ") == Mode::Quiet, L"PowerShell launch");
        require(setupMode(L"setup.exe \"--quiet\"\t") == Mode::Quiet, L"Quoted argument");
        require(setupMode(L"setup.exe --quiet extra") == Mode::Invalid, L"Extra argument");
        require(setupMode(L"setup.exe \"\"") == Mode::Invalid, L"Empty argument");
        require(setupMode(L"setup.exe --other") == Mode::Invalid, L"Unknown argument");
        Fixture fixture;
        fixture.open(argv[1]);
        exercise(fixture, argv[2], argv[3], false);
        exercise(fixture, argv[2], argv[3], true);
        fixture.close();
    } catch (const Error& e) {
        std::fwprintf(stderr, L"Setup check failed at %ls (%lu)\n", e.where.c_str(), e.code);
        result = 1;
    }
    CoUninitialize();
    return result;
}
