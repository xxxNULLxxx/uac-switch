#pragma once
#include "policy.h"

namespace flow {
enum class Page { Status, Review, Restart };
enum class Action { None, Review, Apply, Later, Restart, Reboot, Back, Refresh, Undo };
struct Model {
    policy::State state;
    Page page = Page::Status;
    bool valid() const { return !state.error && (state.configured == 0 || state.configured == 1); }
    bool needsRestart() const { return valid() && state.pending(); }
    int target() const { return valid() ? 1 - state.configured : -1; }
};

struct View {
    int icon;
    LPCWSTR badge, title, detail;
    LPCWSTR primary;
    Action go;
    LPCWSTR secondary = L"";
    Action cancel = Action::None;
    bool undo = false;
    bool warning = false;
    bool paired() const { return cancel != Action::None; }
};
constexpr int App = 101, Off = 102, On = 103, Clock = 104;
inline View Present(Model m) {
    const auto s = m.state;
    const bool quiet = s.consent == 0;
    if (!m.valid()) {
        return {App,
                L"UAC unavailable",
                L"UAC status unavailable",
                L"Windows couldn't read the saved setting.\nTry again to check the current status.",
                L"Try again",
                Action::Refresh};
    }
    const auto badge = s.pending()    ? L"Restart required"
                       : s.active < 0 ? L"UAC unverified"
                       : !s.active    ? L"UAC disabled"
                       : quiet        ? L"UAC on · Prompts off"
                                      : L"UAC enabled";
    if (m.page == Page::Restart && s.pending()) {
        return {Clock,
                badge,
                L"Restart Windows now?",
                s.configured ? L"Save your work first. UAC will be enabled\nwhen Windows starts again."
                             : L"Save your work first. UAC will be disabled\nwhen Windows starts again.",
                L"Restart now",
                Action::Reboot,
                L"Cancel",
                Action::Back};
    }
    if (m.page == Page::Review) {
        if (s.pending()) {
            return {s.active ? On : Off,
                    badge,
                    L"Undo this change?",
                    s.active ? L"UAC will stay enabled. You won't need to\nrestart for this change."
                             : L"UAC will stay disabled. You won't need to\nrestart for this change.",
                    L"Undo change",
                    Action::Apply,
                    L"Cancel",
                    Action::Back,
                    false,
                    !s.active};
        }
        if (!s.configured) {
            return {
                On,
                badge,
                L"Enable UAC?",
                quiet ? L"This affects all users after a restart.\nAdmin prompts will stay off."
                      : L"This turns on User Account Control for all\nusers after you restart Windows.",
                L"Enable UAC",
                Action::Apply,
                L"Cancel",
                Action::Back};
        }
        return {
            Off,
            badge,
            L"Disable UAC?",
            L"This lowers protection for all users. Admin\napps can run without approval after a restart.",
            L"Disable UAC",
            Action::Apply,
            L"Cancel",
            Action::Back,
            false,
            true};
    }
    if (s.pending()) {
        return {Clock,
                badge,
                L"Restart required",
                s.configured ? L"UAC is still disabled. Restart Windows\nto finish enabling it."
                             : L"UAC is still enabled. Restart Windows\nto finish disabling it.",
                L"Restart now",
                Action::Restart,
                L"Restart later",
                Action::Later,
                true};
    }
    if (s.active < 0) {
        return {App,
                badge,
                s.configured ? L"UAC is set to enabled" : L"UAC is set to disabled",
                L"Windows couldn't verify the current state.\nRestart to apply the saved setting.",
                s.configured ? L"Disable UAC" : L"Enable UAC",
                Action::Review};
    }
    if (!s.active) {
        return {Off,
                badge,
                L"UAC is disabled",
                L"Apps can make administrator changes\nwithout asking for approval.",
                L"Enable UAC",
                Action::Review};
    }
    return {
        On,
        badge,
        L"UAC is enabled",
        quiet ? L"Administrator prompts are turned off.\nApps can get approval automatically."
        : s.consent < 0
            ? L"User Account Control is on. Windows couldn't\nverify the administrator prompt setting."
            : L"User Account Control helps prevent apps\nfrom making unauthorized changes.",
        L"Disable UAC",
        Action::Review};
}

inline bool Changed(const policy::State& a, const policy::State& b) {
    return a.error != b.error || a.configured != b.configured || a.active != b.active ||
           a.consent != b.consent;
}
} // namespace flow
