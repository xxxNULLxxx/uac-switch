#include "policy.h"

#include <bit>

namespace policy {
namespace {

constexpr wchar_t kPath[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System";
constexpr wchar_t kEnable[] = L"EnableLUA";

int Decode(LONG status, ULONG flags, TOKEN_ELEVATION_TYPE token) {
    if (status >= 0)
        return static_cast<int>(flags & 1u); // ElevationEnabled
    // A linked token provides positive evidence. Ordinary users and some
    // administrators have an unlinked token even when UAC is running.
    return token == TokenElevationTypeLimited || token == TokenElevationTypeFull ? 1 : -1;
}

int ActiveThisBoot() {
    // This Windows native export is undocumented. Resolve it optionally and
    // avoid depending on private memory layouts. Its first bit reports the
    // system's boot-time elevation policy, independently of pending edits.
    // https://ntdoc.m417z.com/rtl_elevation_flags
    using Query = LONG(NTAPI*)(ULONG*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto query =
        ntdll ? std::bit_cast<Query>(GetProcAddress(ntdll, "RtlQueryElevationFlags")) : nullptr;
    ULONG flags = 0;
    const LONG status = query ? query(&flags) : -1;
    TOKEN_ELEVATION_TYPE token = TokenElevationTypeDefault;
    if (status < 0) {
        DWORD size = 0;
        if (!GetTokenInformation(GetCurrentProcessToken(), TokenElevationType, &token, sizeof(token),
                                 &size) ||
            size != sizeof(token)) {
            return -1;
        }
    }
    return Decode(status, flags, token);
}

DWORD ReadSetting(HKEY key, LPCWSTR name, DWORD maximum, int& result) {
    DWORD value = 0, bytes = sizeof(value), type = 0;
    const LSTATUS status =
        RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value), &bytes);
    if (status == ERROR_MORE_DATA)
        return ERROR_INVALID_DATA;
    if (status != ERROR_SUCCESS)
        return status;
    if (type != REG_DWORD || bytes != sizeof(value) || value > maximum) {
        return ERROR_INVALID_DATA;
    }
    result = static_cast<int>(value);
    return ERROR_SUCCESS;
}

State ReadValues(HKEY key, int active) {
    State state;
    state.active = active;
    state.error = ReadSetting(key, kEnable, 1, state.configured);
    ReadSetting(key, L"ConsentPromptBehaviorAdmin", 5, state.consent);
    return state;
}

bool ValidChange(int expected, int desired) {
    return (expected == 0 && desired == 1) || (expected == 1 && desired == 0);
}

DWORD WriteVerified(HKEY key, int expected, int desired) {
    // Check again immediately before writing. Registry reads and writes are
    // separate operations, so verify the result too. Never retry or roll back
    // over another writer's change.
    int current = -1;
    DWORD error = ReadSetting(key, kEnable, 1, current);
    if (error != ERROR_SUCCESS)
        return error;
    if (current != expected)
        return ERROR_REVISION_MISMATCH;
    const DWORD value = static_cast<DWORD>(desired);
    error =
        RegSetValueExW(key, kEnable, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    if (error != ERROR_SUCCESS)
        return error;
    error = ReadSetting(key, kEnable, 1, current);
    if (error != ERROR_SUCCESS)
        return error;
    return current == desired ? ERROR_SUCCESS : ERROR_WRITE_FAULT;
}

} // namespace

State Read() {
    State state;
    state.active = ActiveThisBoot();
    HKEY key = nullptr;
    state.error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kPath, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key);
    if (state.error == ERROR_SUCCESS) {
        state = ReadValues(key, state.active);
        RegCloseKey(key);
    }
    return state;
}

#ifndef POLICY_TESTS
DWORD Apply(int expected, int desired) {
    if (!ValidChange(expected, desired))
        return ERROR_INVALID_PARAMETER;
    alignas(DWORD) BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof(sid);
    BOOL admin = FALSE;
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid, &size) ||
        !CheckTokenMembership(nullptr, sid, &admin)) {
        return GetLastError();
    }
    if (!admin)
        return ERROR_ACCESS_DENIED;

    HKEY key = nullptr;
    const DWORD error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kPath, 0,
                                      KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_64KEY, &key);
    if (error != ERROR_SUCCESS)
        return error;
    const DWORD result = WriteVerified(key, expected, desired);
    RegCloseKey(key);
    return result;
}
#else
namespace test {
int DecodeActive(LONG status, ULONG flags, TOKEN_ELEVATION_TYPE token) {
    return Decode(status, flags, token);
}

State ReadKey(HKEY key, int active) {
    return ReadValues(key, active);
}

DWORD ApplyKey(HKEY key, int expected, int desired) {
    if (!ValidChange(expected, desired))
        return ERROR_INVALID_PARAMETER;
    return WriteVerified(key, expected, desired);
}
} // namespace test
#endif

} // namespace policy
