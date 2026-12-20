// Standalone presentation tests. Compile this translation unit alone.
// Every state is synthetic. No policy or restart operations are linked.
#include "../src/flow.h"

#include <climits>
#include <cstdio>
#include <initializer_list>
#include <string_view>

namespace {
using flow::Action;
using flow::Model;
using flow::Page;
using flow::View;
using policy::State;
using Text = std::wstring_view;

constexpr Page pages[] = {Page::Status, Page::Review, Page::Restart};
int checks = 0, failures = 0;

void Check(const Model& m, bool passed, int line, const char* expression) {
    ++checks;
    if (passed)
        return;
    ++failures;
    std::fprintf(stderr, "FAIL line %d (saved=%d active=%d consent=%d error=%lu page=%d): %s\n", line,
                 m.state.configured, m.state.active, m.state.consent, m.state.error,
                 static_cast<int>(m.page), expression);
}
#define CHECK(m, expr) Check((m), (expr), __LINE__, #expr)

bool Has(Text text, Text part) {
    return text.find(part) != Text::npos;
}

void Controls(const Model& m, const View& v, int icon, Text label, Action go,
              Action cancel = Action::None, bool undo = false, bool warning = false) {
    CHECK(m, v.icon == icon);
    CHECK(m, v.primary && v.primary == label);
    CHECK(m, v.go == go);
    CHECK(m, v.cancel == cancel);
    CHECK(m, v.paired() == (cancel != Action::None));
    const Text secondary = cancel == Action::Later  ? L"Restart later"
                           : cancel == Action::Back ? L"Cancel"
                                                    : L"";
    CHECK(m, v.secondary && v.secondary == secondary);
    CHECK(m, v.undo == undo);
    CHECK(m, v.warning == warning);
}

// Specify each direction independently of Model::target and State::pending.
struct Scenario {
    int saved, active, target;
    bool pending;
    int statusIcon;
    Text badge, title;
};
constexpr Scenario scenarios[] = {
    {0, 0, 1, false, flow::Off, L"UAC disabled", L"UAC is disabled"},
    {1, 1, 0, false, flow::On, L"UAC enabled", L"UAC is enabled"},
    {0, 1, 1, true, flow::Clock, L"Restart required", L"Restart required"},
    {1, 0, 0, true, flow::Clock, L"Restart required", L"Restart required"},
    {0, -1, 1, false, flow::App, L"UAC unverified", L"UAC is set to disabled"},
    {1, -1, 0, false, flow::App, L"UAC unverified", L"UAC is set to enabled"},
};

void TestView(const Scenario& s, int consent, Page page) {
    const Model m{{s.saved, s.active, consent}, page};
    const View v = flow::Present(m);
    CHECK(m, m.valid());
    CHECK(m, m.needsRestart() == s.pending);
    CHECK(m, m.target() == s.target);
    const Text badge = (s.statusIcon == flow::On && consent == 0) ? L"UAC on · Prompts off" : s.badge;
    CHECK(m, v.badge && v.badge == badge);
    CHECK(m, v.title && v.detail);
    if (!v.title || !v.detail)
        return;
    const Text title = v.title, detail = v.detail;
    const Text change = s.target ? L"Enable UAC" : L"Disable UAC";

    if (page == Page::Review) {
        Controls(m, v, s.target ? flow::On : flow::Off, s.pending ? L"Undo change" : change,
                 Action::Apply, Action::Back, false, s.target == 0);
        if (s.pending) {
            CHECK(m, m.target() == s.active);
            CHECK(m, title == L"Undo this change?");
            CHECK(m, Has(detail, s.active ? L"stay enabled" : L"stay disabled"));
            CHECK(m, Has(detail, L"won't need to"));
        } else {
            CHECK(m, title == (s.target ? L"Enable UAC?" : L"Disable UAC?"));
            CHECK(m, Has(detail, L"restart"));
            CHECK(m, Has(detail, L"all") && Has(detail, L"users"));
            if (s.target)
                CHECK(m, Has(detail, L"prompts will stay off") == (consent == 0));
            else
                CHECK(m, Has(detail, L"lowers protection"));
        }
    } else if (page == Page::Restart && s.pending) {
        Controls(m, v, flow::Clock, L"Restart now", Action::Reboot, Action::Back);
        CHECK(m, title == L"Restart Windows now?");
        CHECK(m, Has(detail, L"Save your work"));
        CHECK(m, Has(detail, s.saved ? L"will be enabled" : L"will be disabled"));
    } else if (s.pending) {
        // First click asks for confirmation. Only its confirmation may offer Reboot.
        Controls(m, v, s.statusIcon, L"Restart now", Action::Restart, Action::Later, true);
        CHECK(m, title == s.title);
        CHECK(m, Has(detail, s.active ? L"still enabled" : L"still disabled"));
        CHECK(m, Has(detail, s.saved ? L"enabling" : L"disabling"));
    } else {
        // A stale Restart page after a state change must fall back to Status.
        Controls(m, v, s.statusIcon, change, Action::Review);
        CHECK(m, title == s.title);
        if (s.active == -1) {
            CHECK(m, Has(detail, L"couldn't verify the current state"));
            CHECK(m, Has(detail, L"saved setting"));
        } else if (s.active == 0) {
            CHECK(m, Has(detail, L"without asking for approval"));
        } else if (consent == 0) {
            CHECK(m, Has(detail, L"prompts are turned off"));
            CHECK(m, Has(detail, L"automatically"));
        } else if (consent == -1) {
            CHECK(m, Has(detail, L"couldn't") && Has(detail, L"prompt setting"));
        } else {
            CHECK(m, Has(detail, L"unauthorized changes"));
        }
    }
}

void Unavailable(State state) {
    for (Page page : pages) {
        const Model m{state, page};
        const View v = flow::Present(m);
        CHECK(m, !m.valid());
        CHECK(m, !m.needsRestart());
        CHECK(m, m.target() == -1);
        CHECK(m, v.badge && Text(v.badge) == L"UAC unavailable");
        CHECK(m, v.title && Text(v.title) == L"UAC status unavailable");
        CHECK(m, v.detail && Has(v.detail, L"couldn't read"));
        Controls(m, v, flow::App, L"Try again", Action::Refresh);
    }
}

void StateChanges() {
    const Model before{{1, 1, 5}};
    CHECK(before, before.page == Page::Status);
    CHECK(before, !flow::Changed(before.state, State{1, 1, 5}));
    // A change to any one field matters, even if the badge is identical.
    for (State after : {State{0, 1, 5}, State{1, 0, 5}, State{1, -1, 5}, State{1, 1, 4}, State{1, 1, 0},
                        State{1, 1, -1}, State{1, 1, 5, ERROR_ACCESS_DENIED}}) {
        const Model m{after};
        CHECK(m, flow::Changed(before.state, after));
        CHECK(m, flow::Changed(after, before.state));
        CHECK(m, !flow::Changed(after, after));
    }
}
} // namespace

int main() {
    // Production domain: six saved/active pairs, seven prompt modes, all pages.
    for (const Scenario& s : scenarios)
        for (int consent = -1; consent <= 5; ++consent)
            for (Page page : pages)
                TestView(s, consent, page);
    for (int active : {-1, 0, 1}) {
        Unavailable({-1, active, -1, ERROR_ACCESS_DENIED});
        Unavailable({-1, active, 0, ERROR_FILE_NOT_FOUND});
        Unavailable({-1, active, 5, ERROR_INVALID_DATA});
    }

    // Defensive inputs outside the reader's contract, including an error with
    // an otherwise pending pair. Errors must take precedence over all actions.
    Unavailable({});
    for (int saved : {INT_MIN, -2, -1, 2, INT_MAX})
        Unavailable({saved, 1, 0});
    Unavailable({0, 1, 5, ERROR_INVALID_DATA});
    Unavailable({1, 0, 0, ERROR_ACCESS_DENIED});
    StateChanges();
    std::printf("Flow tests: %d checks, %d failures.\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
