#pragma once
#include "identity.h"
#include "placement.h"
#include <strsafe.h>
namespace prefs {
struct Values {
    placement::Corner corner = placement::Corner::TopRight;
    bool top = false;
    bool visible = false;
    bool installed = false;
    bool blocked = false;
};
inline bool Exe(wchar_t (&path)[MAX_PATH]) {
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return n && n < MAX_PATH;
}
inline bool Entry(wchar_t (&out)[MAX_PATH + 32]) {
    wchar_t path[MAX_PATH]{};
    return Exe(path) &&
           SUCCEEDED(StringCchPrintfW(out, _countof(out), L"\"%s\" %s", path, id::Background));
}
inline bool OwnsSettings() {
    wchar_t owner[64]{}, location[MAX_PATH]{}, exe[MAX_PATH]{};
    DWORD cb = sizeof(owner);
    if (RegGetValueW(HKEY_CURRENT_USER, id::PrefKey, L"Owner", RRF_RT_REG_SZ, nullptr, owner, &cb) !=
            ERROR_SUCCESS ||
        wcscmp(owner, id::Owner) != 0 || !Exe(exe))
        return false;
    cb = sizeof(location);
    if (RegGetValueW(HKEY_CURRENT_USER, id::ARP, L"InstallLocation", RRF_RT_REG_SZ, nullptr, location,
                     &cb) != ERROR_SUCCESS)
        return false;
    return SUCCEEDED(StringCchCatW(location, _countof(location), L"\\UAC Switch.exe")) &&
           !_wcsicmp(location, exe);
}
inline Values Read() {
    Values result{};
    result.installed = OwnsSettings();
    if (!result.installed)
        return result;
    DWORD val = 0, cb = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER, id::PrefKey, L"Corner", RRF_RT_REG_DWORD, nullptr, &val, &cb) ==
            ERROR_SUCCESS &&
        val < 4)
        result.corner = static_cast<placement::Corner>(val);
    cb = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER, id::PrefKey, L"Top", RRF_RT_REG_DWORD, nullptr, &val, &cb) ==
        ERROR_SUCCESS)
        result.top = (val == 1);
    wchar_t cmd[MAX_PATH + 32]{}, want[MAX_PATH + 32]{};
    cb = sizeof(cmd);
    result.visible =
        Entry(want) &&
        !RegGetValueW(HKEY_CURRENT_USER, id::Run, id::Name, RRF_RT_REG_SZ, nullptr, cmd, &cb) &&
        !_wcsicmp(cmd, want);
    BYTE state[128]{};
    cb = sizeof(state);
    if (!RegGetValueW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                      id::Name, RRF_RT_REG_BINARY, nullptr, state, &cb) &&
        cb >= 4 && result.visible)
        result.blocked = (state[0] & 1) != 0;
    return result;
}
inline DWORD Save(LPCWSTR name, DWORD value) {
    if (!OwnsSettings())
        return ERROR_INVALID_OWNER;
    return RegSetKeyValueW(HKEY_CURRENT_USER, id::PrefKey, name, REG_DWORD, &value, sizeof(value));
}
inline DWORD Visible(bool show) {
    if (!OwnsSettings())
        return ERROR_INVALID_OWNER;
    wchar_t want[MAX_PATH + 32]{}, seen[MAX_PATH + 32]{};
    if (!Entry(want) || wcslen(want) > 259)
        return ERROR_FILENAME_EXCED_RANGE;
    HKEY key{};
    DWORD rc = show
                   ? RegCreateKeyExW(HKEY_CURRENT_USER, id::Run, 0, nullptr, 0,
                                     KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr)
                   : RegOpenKeyExW(HKEY_CURRENT_USER, id::Run, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key);
    if (!show && rc == ERROR_FILE_NOT_FOUND)
        return 0;
    if (rc)
        return rc;
    DWORD sz = sizeof(seen);
    rc = RegGetValueW(key, nullptr, id::Name, RRF_RT_REG_SZ, nullptr, seen, &sz);
    if (!rc && _wcsicmp(want, seen))
        rc = ERROR_ALREADY_EXISTS;
    else if (!rc || rc == ERROR_FILE_NOT_FOUND) {
        if (show)
            rc = RegSetValueExW(key, id::Name, 0, REG_SZ, reinterpret_cast<const BYTE*>(want),
                                static_cast<DWORD>((wcslen(want) + 1) * sizeof(wchar_t)));
        else if (!rc)
            rc = RegDeleteValueW(key, id::Name);
        else
            rc = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return rc;
}
} // namespace prefs
