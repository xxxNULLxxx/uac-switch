#pragma once

#include <windows.h>

namespace policy {

struct State {
    int configured = -1;         // EnableLUA for the next boot
    int active = -1;             // This boot. -1 means Windows couldn't confirm it.
    int consent = -1;            // ConsentPromptBehaviorAdmin (0..5), or -1 if unknown
    DWORD error = ERROR_SUCCESS; // Only the EnableLUA read/validation error

    constexpr bool pending() const {
        return (configured == 0 && active == 1) || (configured == 1 && active == 0);
    }
};

State Read();

#ifndef POLICY_TESTS
// Caller confirms the exact 0 -> 1 or 1 -> 0 change before calling.
// Returns ERROR_REVISION_MISMATCH if the saved value changed in the meantime.
DWORD Apply(int expected, int desired);
#else
// The test executable has no machine policy write entry point.
namespace test {
int DecodeActive(LONG status, ULONG flags, TOKEN_ELEVATION_TYPE token);
State ReadKey(HKEY key, int active);
DWORD ApplyKey(HKEY key, int expected, int desired);
} // namespace test
#endif

} // namespace policy
