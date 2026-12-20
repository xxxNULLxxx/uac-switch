// Compile this file AND src/policy.cpp with /DPOLICY_TESTS. Link Advapi32.lib.
#ifndef POLICY_TESTS
#error The policy tests require /DPOLICY_TESTS to exclude the production write entry point.
#endif

#include "../src/policy.h"

#include <cstdio>
#include <cwchar>

namespace {
using policy::State;
using namespace policy::test;

int checks = 0, failures = 0;

bool Check(bool passed, int line, const char* expression) {
    ++checks;
    if (!passed) {
        std::fprintf(stderr, "FAIL at line %d: %s\n", line, expression);
        ++failures;
    }
    return passed;
}

#define CHECK(expr) Check((expr), __LINE__, #expr)

void StateTests() {
    const State unknown;
    CHECK(unknown.active == -1 && unknown.configured == -1 && unknown.consent == -1);
    for (int saved = -1; saved <= 2; ++saved) {
        for (int active = -1; active <= 2; ++active) {
            const State state{saved, active};
            const bool pending =
                saved >= 0 && saved <= 1 && active >= 0 && active <= 1 && saved != active;
            CHECK(state.pending() == pending);
        }
    }
    CHECK(DecodeActive(0, 0, TokenElevationTypeDefault) == 0);
    CHECK(DecodeActive(0, 0x1e, TokenElevationTypeDefault) == 0);
    CHECK(DecodeActive(0, 1, TokenElevationTypeDefault) == 1);
    CHECK(DecodeActive(0, 0x1f, TokenElevationTypeDefault) == 1);
    CHECK(DecodeActive(-1, 1, TokenElevationTypeDefault) == -1);
    CHECK(DecodeActive(-1, 0, TokenElevationTypeLimited) == 1);
    CHECK(DecodeActive(-1, 0, TokenElevationTypeFull) == 1);
}

void KeyTests(HKEY key, LPCWSTR path) {
    constexpr auto enable = L"EnableLUA";
    constexpr auto consent = L"ConsentPromptBehaviorAdmin";
    constexpr auto desktop = L"PromptOnSecureDesktop";
    const auto set = [key](LPCWSTR name, DWORD value, DWORD type = REG_DWORD,
                           DWORD bytes = sizeof(DWORD)) {
        CHECK(RegSetValueExW(key, name, 0, type, reinterpret_cast<const BYTE*>(&value), bytes) ==
              ERROR_SUCCESS);
    };

    State state = ReadKey(key, 1);
    CHECK(state.configured == -1 && state.active == 1 && !state.pending());
    CHECK(state.error == ERROR_FILE_NOT_FOUND && state.consent == -1);
    CHECK(ApplyKey(key, 0, 1) == ERROR_FILE_NOT_FOUND);
    CHECK(ReadKey(key, 1).configured == -1);

    set(enable, 0, REG_BINARY);
    CHECK(ReadKey(key, 1).error == ERROR_INVALID_DATA);
    CHECK(ApplyKey(key, 0, 1) == ERROR_INVALID_DATA);
    set(enable, 1, REG_DWORD, 1);
    CHECK(ReadKey(key, 1).error == ERROR_INVALID_DATA);
    CHECK(ApplyKey(key, 1, 0) == ERROR_INVALID_DATA);
    const ULONGLONG oversized = 1;
    CHECK(RegSetValueExW(key, enable, 0, REG_QWORD, reinterpret_cast<const BYTE*>(&oversized),
                         sizeof(oversized)) == ERROR_SUCCESS);
    CHECK(ReadKey(key, 1).error == ERROR_INVALID_DATA);
    set(enable, 2);
    CHECK(ApplyKey(key, 1, 0) == ERROR_INVALID_DATA);
    CHECK(ReadKey(key, 0).configured == -1);

    set(enable, 0);
    set(desktop, 1);
    CHECK(ReadKey(key, 0).consent == -1);
    set(consent, 6);
    state = ReadKey(key, -1);
    CHECK(state.error == ERROR_SUCCESS && state.consent == -1 && !state.pending());
    set(consent, 0, REG_BINARY);
    CHECK(ReadKey(key, 0).consent == -1);
    for (int mode = 5; mode >= 0; --mode) {
        set(consent, static_cast<DWORD>(mode));
        CHECK(ReadKey(key, 0).consent == mode);
    }

    CHECK(ApplyKey(key, -1, 1) == ERROR_INVALID_PARAMETER);
    CHECK(ApplyKey(key, 0, 0) == ERROR_INVALID_PARAMETER);
    CHECK(ApplyKey(key, 1, 1) == ERROR_INVALID_PARAMETER);
    CHECK(ApplyKey(key, 0, 2) == ERROR_INVALID_PARAMETER);
    CHECK(ApplyKey(key, 1, 0) == ERROR_REVISION_MISMATCH);
    CHECK(ReadKey(key, 0).configured == 0);

    HKEY readOnly = nullptr;
    if (CHECK(RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &readOnly) ==
              ERROR_SUCCESS)) {
        CHECK(ApplyKey(readOnly, 0, 1) == ERROR_ACCESS_DENIED);
        CHECK(ReadKey(key, 0).configured == 0);
        RegCloseKey(readOnly);
    }
    CHECK(ApplyKey(key, 0, 1) == ERROR_SUCCESS);
    state = ReadKey(key, 0);
    CHECK(state.configured == 1 && state.pending() && state.consent == 0);
    CHECK(!ReadKey(key, 1).pending());
    CHECK(ApplyKey(key, 0, 1) == ERROR_REVISION_MISMATCH);
    CHECK(ApplyKey(key, 1, 0) == ERROR_SUCCESS);
    state = ReadKey(key, 1);
    CHECK(state.configured == 0 && state.pending() && state.consent == 0);
    CHECK(!ReadKey(key, 0).pending());
    DWORD secure = 0, bytes = sizeof(secure);
    CHECK(RegGetValueW(key, nullptr, desktop, RRF_RT_REG_DWORD, nullptr, &secure, &bytes) ==
              ERROR_SUCCESS &&
          secure == 1);
}
} // namespace

int main() {
    StateTests();
    wchar_t path[128];
    if (!CHECK(swprintf_s(path, L"Software\\UACPolicyTests-%lu-%llu", GetCurrentProcessId(),
                          GetTickCount64()) > 0))
        return 1;
    HKEY key = nullptr;
    DWORD disposition = 0;
    if (!CHECK(RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr, REG_OPTION_VOLATILE,
                               KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key,
                               &disposition) == ERROR_SUCCESS))
        return 1;
    if (!CHECK(disposition == REG_CREATED_NEW_KEY)) {
        RegCloseKey(key); // Never modify or delete a pre-existing key.
        return 1;
    }
    KeyTests(key, path);
    CHECK(RegCloseKey(key) == ERROR_SUCCESS);
    CHECK(RegDeleteKeyExW(HKEY_CURRENT_USER, path, KEY_WOW64_64KEY, 0) == ERROR_SUCCESS);

    std::printf("Policy tests: %d checks, %d failures.\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
