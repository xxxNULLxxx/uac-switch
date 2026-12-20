#define SWITCH_TEST
#include "../src/main.cpp"
#include <cstdio>
namespace {
int checks = 0, failures = 0;
#define CHECK(x)                                                                                        \
    do {                                                                                                \
        ++checks;                                                                                       \
        if (!(x)) {                                                                                     \
            std::printf("FAIL line %d %s\n", __LINE__, #x);                                             \
            ++failures;                                                                                 \
        }                                                                                               \
    } while (false)
void reset(policy::State s, bool admin = true) {
    using namespace simulation;
    state = s;
    simulation::admin = admin;
    lastError = applyError = restartError = 0;
    reviewError = ERROR_CANCELLED;
    writes = reboots = reviews = 0;
    app.model = {s};
    app.ready = true;
    app.readyAt = 0;
    app.closing = false;
    app.waiting = false;
    app.reviewOnly = false;
    app.expectedTarget = -1;
    app.exitStatus = 0;
    app.layout(false);
}
void advance() {
    // Simulate expiration of the monotonic time gate in an isolated process.
    app.readyAt = 0;
    PanelProc(app.panel, WM_TIMER, ArmReview, 0);
}
void arm() {
    CHECK(!app.ready);
    CHECK(app.readyAt > GetTickCount64());
    PanelProc(app.panel, WM_TIMER, ArmReview, 0);
    CHECK(!app.ready);
    advance();
    CHECK(app.ready);
}
void roundTrip(int start, int consent) {
    using namespace simulation;
    reset({start, start, consent});
    app.act(Action::Apply);
    app.act(Action::Reboot);
    app.act(Action::Undo);
    CHECK(!writes && !reboots);
    app.act(Action::Review);
    CHECK(app.model.page == Page::Review);
    app.act(Action::Apply);
    CHECK(!writes);
    arm();
    app.act(Action::Back);
    CHECK(!writes && app.model.page == Page::Status);
    app.act(Action::Review);
    arm();
    app.act(Action::Apply);
    CHECK(writes == 1 && !reboots);
    CHECK(state.configured == 1 - start && state.active == start && state.consent == consent);
    CHECK(app.model.needsRestart());
    app.act(Action::Apply);
    app.act(Action::Review);
    app.act(Action::Reboot);
    CHECK(writes == 1 && !reboots);
    app.act(Action::Restart);
    CHECK(app.model.page == Page::Restart);
    app.act(Action::Reboot);
    CHECK(!reboots);
    arm();
    app.act(Action::Back);
    CHECK(!reboots && app.model.needsRestart());
    app.act(Action::Undo);
    arm();
    app.act(Action::Apply);
    CHECK(writes == 2 && !reboots && state.configured == start && !app.model.needsRestart());
    app.act(Action::Review);
    arm();
    app.act(Action::Apply);
    app.act(Action::Restart);
    arm();
    app.act(Action::Reboot);
    CHECK(writes == 3 && reboots == 1);
    app.act(Action::Reboot);
    CHECK(reboots == 1);
    state.active = state.configured;
    app.refresh();
    CHECK(!app.model.needsRestart() && app.model.state.active != start);
}
void edgeCases(int start) {
    using namespace simulation;
    reset({start, start, 5}, false);
    app.act(Action::Review);
    CHECK(!writes && reviews == 1 && !lastError && !app.waiting);
    reviewError = ERROR_ACCESS_DENIED;
    app.act(Action::Review);
    CHECK(lastError == reviewError && !writes);
    reset({start, start, 5});
    app.act(Action::Review);
    state.configured = !start;
    app.refresh();
    CHECK(app.ready && !app.readyAt && app.model.page == Page::Status && app.model.needsRestart());
    app.act(Action::Apply);
    CHECK(!writes);
    app.act(Action::Restart);
    arm();
    state.configured = start;
    app.act(Action::Reboot);
    CHECK(!reboots && !app.model.needsRestart() && app.model.page == Page::Status);
    app.act(Action::Review);
    arm();
    state.consent = 0;
    app.act(Action::Apply);
    CHECK(!writes && app.model.page == Page::Status);
    app.act(Action::Review);
    arm();
    state.error = ERROR_FILE_NOT_FOUND;
    state.configured = -1;
    app.act(Action::Apply);
    CHECK(!writes && !app.model.valid());
    app.act(Action::Refresh);
    CHECK(lastError == state.error);
    reset({start, start, 5});
    app.act(Action::Review);
    arm();
    applyError = ERROR_ACCESS_DENIED;
    app.act(Action::Apply);
    CHECK(!writes && lastError == ERROR_ACCESS_DENIED && app.model.state.active == start);
    reset({!start, start, 5});
    app.act(Action::Restart);
    arm();
    restartError = ERROR_PRIVILEGE_NOT_HELD;
    app.act(Action::Reboot);
    CHECK(reboots == 1 && lastError == restartError && app.model.needsRestart());
    reset({start, start, 5});
    app.reviewOnly = true;
    app.expectedTarget = 1 - start;
    app.to(Page::Review);
    arm();
    app.act(Action::Apply);
    CHECK(app.closing && !app.exitStatus && writes == 1);
    reset({start, start, 5});
    app.reviewOnly = true;
    app.expectedTarget = 1 - start;
    app.to(Page::Review);
    arm();
    state.configured = 1 - start;
    app.act(Action::Apply);
    CHECK(app.closing && app.exitStatus == ERROR_REVISION_MISMATCH && !writes);
    reset({start, start, 5});
    app.reviewOnly = true;
    app.expectedTarget = 1 - start;
    app.to(Page::Review);
    app.act(Action::Back);
    CHECK(app.closing && app.exitStatus == ERROR_CANCELLED && !writes);
    reset({start, start, 5});
    app.act(Action::Review);
    arm();
    app.dialogDepth = 1;
    app.act(Action::Apply);
    app.dialogDepth = 0;
    app.waiting = true;
    app.act(Action::Apply);
    app.waiting = false;
    simulation::admin = false;
    app.act(Action::Apply);
    CHECK(!writes);
}
} // namespace
int main() {
    // Message-only parent prevents any visible windows on the user's desktop.
    auto inst = GetModuleHandleW(nullptr);
    app.instance = inst;
    if (!Register(inst, PanelClass, PanelProc))
        return 2;
    app.panel =
        CreateWindowExW(0, PanelClass, L"test", 0, 0, 0, 406, 348, HWND_MESSAGE, nullptr, inst, nullptr);
    if (!app.panel)
        return 3;
    for (int i = art::Title; i < art::Count; ++i) {
        app.controls[i] = CreateWindowExW(
            0, i < art::Primary ? L"STATIC" : L"BUTTON", L"", WS_CHILD | WS_TABSTOP, 0, 0, 0, 0,
            app.panel, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(i)), inst, nullptr);
        if (!app.controls[i])
            return 4;
    }
    for (int start = 0; start <= 1; ++start) {
        for (int consent = -1; consent <= 5; ++consent)
            roundTrip(start, consent);
        edgeCases(start);
    }
    DestroyWindow(app.panel);
    std::printf("UI dispatch: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
