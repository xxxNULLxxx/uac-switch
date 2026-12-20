#pragma once
// Dispatch harness. Its binary substitutes *all* privileged operations, process
// launches and settings writes, and never opens the live policy key.
#include <shobjidl.h>
struct PolicyWatch {
    bool armed = true;
    bool arm() { return true; }
};
namespace simulation {
inline policy::State state;
inline bool admin = true;
inline DWORD lastError = 0, applyError = 0, reviewError = ERROR_CANCELLED, restartError = 0;
inline int writes = 0, reboots = 0, reviews = 0;
} // namespace simulation
namespace policy {
State Read() {
    return simulation::state;
}
DWORD Apply(int expected, int desired) {
    using namespace simulation;
    if (applyError)
        return applyError;
    if (state.configured != expected || !admin || (desired != 0 && desired != 1) || expected == desired)
        return ERROR_INVALID_DATA;
    state.configured = desired;
    ++writes;
    return 0;
}
} // namespace policy
namespace sys {
bool Admin() {
    return simulation::admin;
}
DWORD LaunchReview(HWND, int, HANDLE&) {
    ++simulation::reviews;
    return simulation::reviewError;
}
DWORD Reboot() {
    ++simulation::reboots;
    return simulation::restartError;
}
} // namespace sys
namespace prefs {
struct Values {
    placement::Corner corner{};
    bool top = false, visible = false, installed = true, blocked = false;
};
Values Read() {
    return {};
}
DWORD Visible(bool) {
    return ERROR_CANCELLED;
}
DWORD Save(LPCWSTR, DWORD) {
    return ERROR_CANCELLED;
}
} // namespace prefs
