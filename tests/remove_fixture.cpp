// Use the production ownership checks, replacing only process and shell actions.
#define UAC_SWITCH_REMOVER_TEST
#include "../src/uninstall.cpp"
#include <cstdio>

bool removeFixture(const std::wstring& base, HKEY hive, bool preserveFile) {
    const Paths p{base + L"\\Programs", base + L"\\Start menu", base + L"\\Pins", base + L"\\Temp"};
    const Ui simulated{[](const wstring&) {}, [](const wstring&) { return true; },
                       []() { return false; }};
    try {
        if (!targetMatches(p.shortcut, p.app))
            return false;
        const wstring extra = p.directory + L"\\unrelated.txt";
        if (preserveFile) {
            Handle file(CreateFileW(extra.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr));
            if (!file)
                return false;
        }
        Handle self = openChecked(p.self, GENERIC_READ | DELETE, FILE_SHARE_READ);
        if (removeInstallation(p, hive, self, simulated) == preserveFile)
            return false;
        verifyGone(p.app);
        verifyGone(p.self);
        verifyGone(p.shortcut);
        if (preserveFile && (!DeleteFileW(extra.c_str()) || !RemoveDirectoryW(p.directory.c_str())))
            return false;
        verifyGone(p.directory);
        return !Key(hive, id::PrefKey, 0).key && !Key(hive, id::ARP, 0).key;
    } catch (const Error& e) {
        std::fwprintf(stderr, L"Removal failed at %ls (%lu)\n", e.item.c_str(), e.code);
        return false;
    }
}
