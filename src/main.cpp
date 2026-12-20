#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>
#include <strsafe.h>
#include "identity.h"
#include "paint.h"
#include "placement.h"
#ifndef SWITCH_TEST
#include "system.h"
#include "watch.h"
#else
#include "../tests/simulator.h"
#endif

namespace {
constexpr UINT OpenPanel = WM_APP + 10, Reflow = WM_APP + 11, Quit = WM_APP + 12;
constexpr UINT Settle = 1, ArmReview = 2;
constexpr wchar_t PanelClass[] = L"UACSwitch.Panel.v1", BadgeClass[] = L"UACSwitch.Badge.v1";
constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
constexpr int menuTop = 121, menuShow = 122, menuQuit = 123, menuCorner = 125;
using flow::Action;
using flow::Page;

struct App {
    HINSTANCE instance{};
    HWND host{}, panel{}, badge{}, controls[art::Count]{};
    HWINEVENTHOOK foreground{}, minimize{};
    UINT taskbar{}, dpi = 96;
    HICON big{}, smallIcon{};
    art::Theme theme{};
    prefs::Values prefs{};
    flow::Model model{};
    PolicyWatch watch{};
    HANDLE elevated{};
    SIZE badgePx{};
    UINT badgeDpi{};
    bool badgeHot{}, reflowPosted{}, reviewOnly{}, waiting{}, cycling{}, ready{}, closing{}, keyboard{};
    bool settings{};
    int dialogDepth{};
    int expectedTarget = -1;
    DWORD exitStatus = 0;
    ULONGLONG readyAt = 0;
    DWORD retryMs = 1000;
    art::Part hot = art::None;
    art::Scene scene() const {
        return {{dpi},         theme,      flow::Present(model),
                prefs.visible, reviewOnly, prefs.blocked,
                settings,      prefs.top,  static_cast<int>(prefs.corner)};
    }
    HWND initialFocus() const {
        return controls[settings ? art::Toggle : scene().v.paired() ? art::Secondary : art::Primary];
    }
    void error(LPCWSTR title, DWORD e) {
#ifdef SWITCH_TEST
        (void)title;
        simulation::lastError = e;
#else
        wchar_t msg[640]{}, detail[320]{};
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, detail,
                       _countof(detail), nullptr);
        StringCchPrintfW(msg, _countof(msg), L"%s\n\n%s (Windows error %lu)", title, detail, e);
        ++dialogDepth;
        MessageBoxW(panel, msg, id::Name, MB_OK | MB_ICONWARNING);
        --dialogDepth;
#endif
    }
    void postReflow() {
        if (!reflowPosted && host && prefs.visible)
            reflowPosted = PostMessageW(host, Reflow, 0, 0) != 0;
    }
    void place() {
        if (!badge || !prefs.visible || !badgePx.cx)
            return;
        if (placement::Dpi(badge) != badgeDpi) {
            paintBadge();
            return;
        }
        placement::Place(badge, badgePx.cx, badgePx.cy, prefs.corner, prefs.top);
    }
    void paintBadge();
    void updateBadge();
    void preferences(bool show);
    void layout(bool focus);
    void open();
    void dismiss();
    void refresh(bool force = false);
    void updateTheme();
    void armWatch();
    void resized(const RECT* suggested);
    void to(Page page);
    void act(Action action);
    void elevatedDone();
    void change(int cmd);
    void stop(DWORD result = 0) {
        if (closing)
            return;
        closing = true;
        exitStatus = result;
        PostQuitMessage(0);
    }
    int run(HINSTANCE inst, LPCWSTR command);
};
App app;

void CALLBACK WinEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (!app.prefs.top)
        app.postReflow();
}
void App::paintBadge() {
    if (!badge || !prefs.visible)
        return;
    auto s = scene();
    s.d.dpi = placement::Dpi(badge);
    auto state = model;
    state.page = Page::Status; // the badge always shows live status, even during a review
    s.v = flow::Present(state);
    if (!watch.armed && state.valid()) {
        s.v.badge = L"UAC unverified";
        s.v.icon = flow::App;
    }
    auto size = art::BadgeSize(s);
    art::Canvas b(size.cx, size.cy);
    if (!b)
        return;
    art::Badge(b, s, badgeHot);
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 0xff, AC_SRC_ALPHA};
    POINT src{};
    RECT r{};
    GetWindowRect(badge, &r);
    POINT at{r.left, r.top};
    if (UpdateLayeredWindow(badge, nullptr, &at, &size, b.dc, &src, 0, &blend, ULW_ALPHA)) {
        badgeDpi = s.d.dpi;
        badgePx = size;
        SetWindowTextW(badge, s.v.badge);
        placement::Place(badge, size.cx, size.cy, prefs.corner, prefs.top);
    }
}
void App::updateBadge() {
    if (!prefs.visible || reviewOnly) {
        if (foreground)
            UnhookWinEvent(foreground);
        if (minimize)
            UnhookWinEvent(minimize);
        foreground = nullptr;
        minimize = nullptr;
        if (host)
            KillTimer(host, Settle);
        if (badge)
            DestroyWindow(badge);
        badge = nullptr;
        badgePx = {};
        badgeDpi = 0;
        badgeHot = false;
        return;
    }
    if (!badge) {
        badge =
            CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED, BadgeClass,
                            L"UAC Switch", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
        if (!badge) {
            error(L"Could not create the desktop indicator.", GetLastError());
            return;
        }
#ifndef SWITCH_TEST
        constexpr DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
        foreground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WinEvent,
                                     0, 0, flags);
        minimize = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr,
                                   WinEvent, 0, 0, flags);
#endif
    }
    paintBadge();
    if (!badgePx.cx) {
        error(L"Could not show the desktop indicator. Close and reopen UAC Switch to try again.",
              ERROR_NOT_ENOUGH_MEMORY);
        prefs.visible = false;
        updateBadge();
    }
}

void App::preferences(bool show) {
    if (!prefs.installed || waiting || dialogDepth || reviewOnly || closing)
        return;
    if (!panel)
        open();
    if (!panel)
        return;
    if (IsIconic(panel))
        ShowWindow(panel, SW_RESTORE);
    SetForegroundWindow(panel);
    settings = show;
    hot = art::None;
    to(Page::Status);
}
void App::change(int cmd) {
    if (cmd == menuQuit) {
        stop();
        return;
    }
    DWORD e = 0;
    if (cmd == menuShow)
        e = prefs::Visible(!prefs.visible);
    else if (cmd == menuTop)
        e = prefs::Save(L"Top", !prefs.top);
    else if (cmd >= menuCorner && cmd < menuCorner + 4)
        e = prefs::Save(L"Corner", cmd - menuCorner);
    else
        return;
    if (e) {
        error(L"Couldn't save the indicator setting.", e);
        return;
    }
    prefs = prefs::Read();
    updateBadge();
    if (panel)
        layout(false);
    else if (!prefs.visible)
        stop();
}
void App::updateTheme() {
    theme = art::SystemTheme();
    if (panel) {
        BOOL dark = theme.dark;
        DwmSetWindowAttribute(panel, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        COLORREF c = theme.canvas;
        DwmSetWindowAttribute(panel, DWMWA_CAPTION_COLOR, &c, sizeof(c));
        layout(false);
    }
    paintBadge();
}
void App::armWatch() {
    bool previouslyArmed = watch.armed;
    if (watch.arm()) {
        retryMs = 1000;
        if (!previouslyArmed && badge)
            paintBadge();
    }
}
void App::refresh(bool force) {
    auto now = policy::Read();
    const bool changed = flow::Changed(model.state, now);
    if (changed) {
        if (reviewOnly) {
            stop(ERROR_REVISION_MISMATCH);
            return;
        }
        if (panel)
            KillTimer(panel, ArmReview);
        ready = true;
        readyAt = 0;
        model = {now, Page::Status};
        force = true;
    }
    if (force) {
        paintBadge();
        if (panel)
            layout(changed && GetActiveWindow() == panel);
    }
}
void App::layout(bool focus) {
    if (!panel)
        return;
    auto s = scene();
    // Suppress individual repaints while laying out children. WM_SETREDRAW
    // on the top-level window would momentarily make it disappear from UIA.
    for (int i = art::Title; i < art::Count; i++) {
        auto part = static_cast<art::Part>(i);
        HWND child = controls[i];
        auto rect = art::Rect(part, s);
        if (IsRectEmpty(&rect) || (i >= art::Toggle && reviewOnly)) {
            ShowWindow(child, SW_HIDE);
            continue;
        }
        SetWindowTextW(child, art::TitleFor(part, s));
        SetWindowPos(child, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW | SWP_NOREDRAW);
        if (i >= art::Primary) {
            bool interactive =
                !waiting && (i != art::Primary || ready) && (i < art::Toggle || prefs.installed);
            EnableWindow(child, interactive);
        }
    }
    RedrawWindow(panel, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME | RDW_NOERASE);
    if (focus && !waiting)
        SetFocus(initialFocus());
}
void App::resized(const RECT* suggested) {
    auto d = art::Dim{dpi};
    RECT r{0, 0, d(art::Width), d(reviewOnly ? 278 : art::Height)};
    AdjustWindowRectExForDpi(&r, style, FALSE, WS_EX_APPWINDOW, dpi);
    const LONG w = r.right - r.left, h = r.bottom - r.top;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(suggested ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                              : MonitorFromWindow(panel, MONITOR_DEFAULTTOPRIMARY),
                    &info);
    const RECT area = info.rcWork;
    LONG x = suggested ? suggested->left : area.left + (area.right - area.left - w) / 2;
    LONG y = suggested ? suggested->top : area.top + (area.bottom - area.top - h) / 2;
    x = std::max(area.left, std::min(x, area.right - w));
    y = std::max(area.top, std::min(y, area.bottom - h));
    SetWindowPos(panel, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}
void App::to(Page page) {
    model.page = page;
    ready = page == Page::Status;
    // A double click or repeated Enter on the previous page must never confirm.
    KillTimer(panel, ArmReview);
    UINT delay = std::max(350u, GetDoubleClickTime());
    readyAt = ready ? 0 : GetTickCount64() + delay;
    if (!ready && !SetTimer(panel, ArmReview, delay, nullptr)) {
        if (reviewOnly) {
            stop(ERROR_NO_SYSTEM_RESOURCES);
            return;
        }
        model.page = Page::Status;
        ready = true;
        readyAt = 0;
        error(L"Could not open the confirmation. Please try again.", ERROR_NO_SYSTEM_RESOURCES);
    }
    layout(true);
}
void App::dismiss() {
    if (waiting || dialogDepth)
        return;
    if (reviewOnly) {
        stop(ERROR_CANCELLED);
        return;
    }
    if (panel) {
        DestroyWindow(panel);
        panel = nullptr;
        for (auto& child : controls)
            child = nullptr;
        hot = art::None;
        settings = false;
        keyboard = false;
        model.page = Page::Status;
        ready = true;
    }
    if (!prefs.visible || !badge || !badgePx.cx)
        stop();
}
void App::act(Action action) {
    if (waiting || settings || dialogDepth || closing || !panel || cycling)
        return;
    const auto current = flow::Present(model);
    if (action == Action::None ||
        (action != current.go && action != current.cancel && !(action == Action::Undo && current.undo)))
        return;
    if (action == current.go && (!ready || GetTickCount64() < readyAt))
        return;
    if (action == Action::Back) {
        if (reviewOnly)
            stop(ERROR_CANCELLED);
        else
            to(Page::Status);
        return;
    }
    if (action == Action::Later) {
        dismiss();
        return;
    }
    if (action == Action::Refresh) {
        armWatch();
        refresh(true);
        if (!model.valid())
            error(L"Couldn't read User Account Control.", model.state.error);
        return;
    }
    const auto prior = model.state;
    refresh();
    if (closing || flow::Changed(prior, model.state) || !model.valid())
        return;
    switch (action) {
    case Action::Review:
    case Action::Undo:
        if (sys::Admin())
            to(Page::Review);
        else {
            waiting = true;
            layout(false);
            DWORD rc = sys::LaunchReview(panel, model.target(), elevated);
            if (rc) {
                waiting = false;
                layout(true);
                if (rc != ERROR_CANCELLED)
                    error(L"Couldn't open the administrator confirmation.", rc);
            }
        }
        break;
    case Action::Apply: {
        if (model.page != Page::Review || !sys::Admin() ||
            (reviewOnly && model.target() != expectedTarget))
            return;
        cycling = true;
        const int target = model.target();
        DWORD result = policy::Apply(prior.configured, target);
        cycling = false;
        if (reviewOnly) {
            stop(result);
            return;
        }
        model = {policy::Read(), Page::Status};
        to(Page::Status);
        paintBadge();
        if (result)
            error(L"Windows couldn't confirm the UAC change. Check the current setting.", result);
        break;
    }
    case Action::Restart:
        if (model.needsRestart())
            to(Page::Restart);
        break;
    case Action::Reboot:
        if (model.page == Page::Restart && model.needsRestart()) {
            to(Page::Status);
            DWORD rc = sys::Reboot();
            if (rc)
                error(L"Could not restart. Save your work and use Restart in the Start menu.", rc);
        }
        break;
    default:
        break;
    }
}
void App::elevatedDone() {
    DWORD rc = 0;
    if (!GetExitCodeProcess(elevated, &rc))
        rc = GetLastError();
    CloseHandle(elevated);
    elevated = nullptr;
    waiting = false;
    refresh(true);
    to(Page::Status);
    if (rc && rc != ERROR_CANCELLED)
        error(L"Windows couldn't confirm the UAC change. Check the current setting.", rc);
    if (panel)
        SetForegroundWindow(panel);
}
} // namespace

namespace {
void watchLeave(HWND window) {
    TRACKMOUSEEVENT event{sizeof(TRACKMOUSEEVENT), TME_LEAVE, window, 0};
    TrackMouseEvent(&event);
}
LRESULT CALLBACK ButtonProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR ix, DWORD_PTR) {
    auto part = static_cast<art::Part>(ix);
    switch (msg) {
    case WM_MOUSEMOVE:
        if (app.hot != part) {
            app.hot = part;
            watchLeave(w);
            InvalidateRect(w, nullptr, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        if (app.hot == part)
            app.hot = art::None;
        InvalidateRect(w, nullptr, FALSE);
        break;
    case WM_LBUTTONDOWN:
        app.keyboard = false;
        break;
    case WM_SETCURSOR:
        if (IsWindowEnabled(w)) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(w, ButtonProc, ix);
        break;
    }
    return DefSubclassProc(w, msg, wp, lp);
}
LRESULT CALLBACK BadgeProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_LBUTTONUP:
        PostMessageW(app.host, OpenPanel, 0, 0);
        return 0;
    case WM_RBUTTONUP:
        app.preferences(true);
        return 0;
    case WM_MOUSEMOVE:
        if (!app.badgeHot) {
            app.badgeHot = true;
            watchLeave(w);
            app.paintBadge();
        }
        return 0;
    case WM_MOUSELEAVE:
        app.badgeHot = false;
        app.paintBadge();
        return 0;
    case WM_DPICHANGED:
        app.postReflow();
        return 0;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_CLOSE:
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}
LRESULT CALLBACK HostProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == app.taskbar && msg) {
        app.updateTheme();
        app.postReflow();
        return 0;
    }
    switch (msg) {
    case OpenPanel:
        if (!app.closing)
            app.open();
        return 0;
    case Reflow:
        app.reflowPosted = false;
        if (app.badge) {
            app.place();
            SetTimer(w, Settle, 160, nullptr);
        }
        return 0;
    case WM_TIMER:
        if (wp == Settle) {
            KillTimer(w, Settle);
            app.place();
        }
        return 0;
    case WM_DISPLAYCHANGE:
    case WM_SYSCOLORCHANGE:
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        app.updateTheme();
        app.postReflow();
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            app.armWatch();
            app.refresh(true);
            app.postReflow();
        }
        return TRUE;
    case WM_CLOSE:
    case Quit:
        if (!app.waiting && !app.dialogDepth && !app.cycling)
            app.stop();
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

LRESULT CALLBACK PanelProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(w, &ps);
        auto s = app.scene();
        art::Canvas b(s.d(art::Width), s.d(s.review ? 278 : art::Height));
        if (b) {
            art::Backdrop(b, s);
            BitBlt(dc, 0, 0, b.w, b.h, b.dc, 0, 0, SRCCOPY);
        }
        EndPaint(w, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        auto* p = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (!p || p->CtlID < art::Title || p->CtlID >= art::Count)
            break;
        auto part = static_cast<art::Part>(p->CtlID);
        auto r = p->rcItem;
        art::Canvas b(r.right - r.left, r.bottom - r.top);
        if (b) {
            art::Button btn{app.hot == part, (p->itemState & ODS_SELECTED) != 0,
                            app.keyboard && (p->itemState & ODS_FOCUS) != 0,
                            (p->itemState & ODS_DISABLED) != 0};
            art::DrawPart(b, part, app.scene(), btn);
            BitBlt(p->hDC, r.left, r.top, b.w, b.h, b.dc, 0, 0, SRCCOPY);
        }
        return TRUE;
    }
    case WM_COMMAND: {
        if (app.dialogDepth || app.waiting || HIWORD(wp) != BN_CLICKED)
            return 0;
        const int i = LOWORD(wp);
        if (i < art::Primary || i >= art::Count || !app.controls[i] ||
            reinterpret_cast<HWND>(lp) != app.controls[i] || !IsWindowEnabled(app.controls[i]) ||
            !IsWindowVisible(app.controls[i]))
            return 0;
        const auto v = flow::Present(app.model);
        if (i == art::Primary)
            app.act(v.go);
        else if (i == art::Secondary)
            app.act(v.cancel);
        else if (i == art::Undo)
            app.act(Action::Undo);
        else if (i == art::Toggle)
            app.change(menuShow);
        else if (i == art::Gear)
            app.preferences(true);
        else if (i == art::Done)
            app.preferences(false);
        else if (i == art::Exit)
            app.change(menuQuit);
        else if (i == art::Top)
            app.change(menuTop);
        else if (i >= art::TopLeft && i <= art::BottomRight)
            app.change(menuCorner + ((i - art::TopLeft) ^ 1));
        return 0;
    }
    case WM_TIMER:
        if (wp == ArmReview) {
            ULONGLONG tick = GetTickCount64();
            if (tick < app.readyAt) {
                SetTimer(w, ArmReview, static_cast<UINT>(app.readyAt - tick), nullptr);
                return 0;
            }
            KillTimer(w, ArmReview);
            app.ready = true;
            if (app.controls[art::Primary] && !app.waiting)
                EnableWindow(app.controls[art::Primary], TRUE);
        }
        return 0;
    case WM_CLOSE:
        app.dismiss();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && app.panel && !app.closing && !app.dialogDepth && !app.cycling) {
            app.armWatch();
            app.refresh();
            if (app.controls[art::Primary] && !app.waiting && !IsChild(w, GetFocus()))
                SetFocus(app.initialFocus());
            return 0;
        }
        break;
    case WM_DPICHANGED:
        if (app.panel && !app.cycling) {
            app.dpi = HIWORD(wp);
            app.resized(reinterpret_cast<const RECT*>(lp));
            app.layout(false);
        }
        return 0;
    case WM_CONTEXTMENU:
        if (wp == reinterpret_cast<WPARAM>(app.controls[art::Toggle]) ||
            wp == reinterpret_cast<WPARAM>(app.controls[art::Gear])) {
            app.preferences(true);
            return 0;
        }
        break;
    }
    return DefWindowProcW(w, msg, wp, lp);
}
void App::open() {
    if (panel) {
        if (dialogDepth) {
            SetForegroundWindow(GetLastActivePopup(panel));
            return;
        }
        if (waiting && elevated) {
            HWND review = FindWindowW(PanelClass, L"UAC Switch · Administrator");
            DWORD processId = 0;
            if (review && GetWindowThreadProcessId(review, &processId) &&
                GetProcessId(elevated) == processId) {
                if (IsIconic(review))
                    ShowWindowAsync(review, SW_RESTORE);
                SetForegroundWindow(review);
            }
            return;
        }
        if (!IsWindowVisible(panel) || IsIconic(panel))
            ShowWindow(panel, SW_RESTORE);
        SetForegroundWindow(panel);
        refresh();
        if (settings && !waiting)
            preferences(false);
        return;
    }
    if (closing)
        return;
    if (!reviewOnly) {
        armWatch();
        model = {policy::Read(), Page::Status};
    }
    if (!big) {
        big =
            static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(flow::App), IMAGE_ICON, 48, 48, 0));
        smallIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(flow::App), IMAGE_ICON,
                                                  GetSystemMetrics(SM_CXSMICON),
                                                  GetSystemMetrics(SM_CYSMICON), 0));
    }
    panel = CreateWindowExW(WS_EX_APPWINDOW, PanelClass,
                            reviewOnly ? L"UAC Switch · Administrator" : id::Name, style, 0, 0, 1, 1,
                            nullptr, nullptr, instance, nullptr);
    if (!panel) {
        stop(GetLastError());
        return;
    }
    dpi = GetDpiForWindow(panel);
    SendMessageW(panel, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
    SendMessageW(panel, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));
    resized(nullptr);
    for (int i = art::Title; i < art::Count; i++) {
        const bool label = i < art::Primary;
        controls[i] =
            CreateWindowExW(0, label ? L"STATIC" : L"BUTTON", L"",
                            WS_CHILD | (label ? SS_OWNERDRAW : BS_OWNERDRAW | WS_TABSTOP), 0, 0, 1, 1,
                            panel, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(i)), instance, nullptr);
        if (!controls[i]) {
            stop(GetLastError());
            return;
        }
        if (!label)
            SetWindowSubclass(controls[i], ButtonProc, i, 0);
    }
    ready = !reviewOnly;
    updateTheme();
    // A launcher may have passed SW_HIDE for the earlier background start.
    // Windows can honor that flag on the process's first ShowWindow call,
    // even though this panel is opening later in response to a user click.
    ShowWindow(panel, SW_SHOWNORMAL);
    if (!IsWindowVisible(panel) || IsIconic(panel))
        ShowWindow(panel, SW_RESTORE);
    SetForegroundWindow(panel);
    to(model.page);
    UpdateWindow(panel);
}
bool handleKey(MSG& msg) {
    if (msg.message != WM_KEYDOWN || !app.panel || app.waiting || app.dialogDepth ||
        (msg.hwnd != app.panel && !IsChild(app.panel, msg.hwnd)))
        return false;
    if (msg.wParam == VK_ESCAPE) {
        if (app.settings)
            app.preferences(false);
        else if (app.model.page == Page::Status)
            app.dismiss();
        else
            app.act(Action::Back);
        return true;
    }
    if (msg.wParam == VK_TAB || msg.wParam == VK_LEFT || msg.wParam == VK_RIGHT || msg.wParam == VK_UP ||
        msg.wParam == VK_DOWN) {
        app.keyboard = true;
        HWND next = GetNextDlgTabItem(app.panel, GetFocus(),
                                      msg.wParam == VK_LEFT || msg.wParam == VK_UP ||
                                          (msg.wParam == VK_TAB && GetKeyState(VK_SHIFT) < 0));
        if (next) {
            SetFocus(next);
            InvalidateRect(next, nullptr, FALSE);
        }
        return true;
    }
    if (msg.wParam == VK_RETURN) {
        if (!(msg.lParam & (1L << 30))) {
            HWND focus = GetFocus();
            if (focus && IsChild(app.panel, focus))
                SendMessageW(focus, BM_CLICK, 0, 0);
        }
        return true;
    }
    return false;
}
bool Register(HINSTANCE instance, LPCWSTR name, WNDPROC proc, bool hand = false) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = name;
    wc.hCursor = LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW);
    return RegisterClassExW(&wc) != 0;
}

#ifndef SWITCH_TEST
struct ScopedHandle {
    HANDLE h{};
    ~ScopedHandle() {
        if (h)
            CloseHandle(h);
    }
};
int App::run(HINSTANCE inst, LPCWSTR command) {
    instance = inst;
    bool background = wcscmp(command, id::Background) == 0;
    if (!wcscmp(command, id::Enable))
        expectedTarget = 1;
    else if (!wcscmp(command, id::Disable))
        expectedTarget = 0;
    else if (*command && !background)
        return ERROR_INVALID_PARAMETER;
    reviewOnly = expectedTarget >= 0;
    if (reviewOnly && !sys::Admin())
        return ERROR_ACCESS_DENIED;
    ScopedHandle singleton{};
    if (!reviewOnly) {
        singleton.h =
            CreateMutexW(nullptr, FALSE, L"Local\\UACSwitch.Main.420e3c73-6eca-4136-92ee-d371c0f22d22");
        if (!singleton.h)
            return GetLastError();
        auto res = WaitForSingleObject(singleton.h, 0);
        if (res == WAIT_TIMEOUT) {
            if (background)
                return 0;
            for (int i = 0; i < 40; i++) {
                HWND first = FindWindowW(id::Host, nullptr);
                if (first) {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(first, &pid);
                    if (pid)
                        AllowSetForegroundWindow(pid);
                    if (PostMessageW(first, OpenPanel, 0, 0))
                        return 0;
                }
                res = WaitForSingleObject(singleton.h, 35);
                if (res != WAIT_TIMEOUT)
                    break;
            }
        }
        if (res != WAIT_OBJECT_0 && res != WAIT_ABANDONED)
            return ERROR_BUSY;
        prefs = prefs::Read();
        if (background && !prefs.visible)
            return 0;
    }
    if (!Register(inst, id::Host, HostProc) || !Register(inst, PanelClass, PanelProc) ||
        !Register(inst, BadgeClass, BadgeProc, true))
        return GetLastError();
    if (!reviewOnly) {
        taskbar = RegisterWindowMessageW(L"TaskbarCreated");
        host = CreateWindowExW(WS_EX_TOOLWINDOW, id::Host, L"UAC Switch Host", WS_POPUP, 0, 0, 0, 0,
                               nullptr, nullptr, inst, nullptr);
        if (!host)
            return GetLastError();
    }
    armWatch();
    model.state = policy::Read();
    if (reviewOnly) {
        if (!model.valid() || model.target() != expectedTarget)
            return ERROR_REVISION_MISMATCH;
        model.page = Page::Review;
    }
    theme = art::SystemTheme();
    updateBadge();
    if (!background)
        open();
    if (!panel && !badge && !closing)
        stop(ERROR_INVALID_WINDOW_HANDLE);
    ULONGLONG retryAt = 0;
    while (!closing) {
        HANDLE events[2]{};
        DWORD n = 0;
        if (watch.armed)
            events[n++] = watch.event;
        if (elevated)
            events[n++] = elevated;
        const ULONGLONG now = GetTickCount64();
        if (watch.armed)
            retryAt = 0;
        if (!watch.armed && !retryAt)
            retryAt = now + retryMs;
        const DWORD timeout = watch.armed     ? INFINITE
                              : now < retryAt ? static_cast<DWORD>(retryAt - now)
                                              : 0;
        DWORD result = MsgWaitForMultipleObjectsEx(n, events, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_FAILED) {
            stop(GetLastError());
            break;
        }
        if (result < n) {
            if (events[result] == elevated)
                elevatedDone();
            else {
                watch.armed = false;
                armWatch();
                retryAt = 0;
                refresh(!watch.armed);
            }
        }
        if (!watch.armed && retryAt && GetTickCount64() >= retryAt) {
            retryAt = 0;
            retryMs = std::min(60000ul, retryMs * 2);
            armWatch();
            refresh(true);
        }
        MSG msg{};
        for (int i = 0; i < 128 && !closing && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); i++) {
            if (msg.message == WM_QUIT) {
                closing = true;
                break;
            }
            if (handleKey(msg))
                continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    prefs.visible = false;
    updateBadge();
    if (panel)
        DestroyWindow(panel);
    if (host)
        DestroyWindow(host);
    if (big)
        DestroyIcon(big);
    if (smallIcon)
        DestroyIcon(smallIcon);
    if (elevated)
        CloseHandle(elevated);
    if (singleton.h)
        ReleaseMutex(singleton.h);
    return static_cast<int>(exitStatus);
}
#endif
} // namespace
#ifndef SWITCH_TEST
int WINAPI wWinMain(_In_ HINSTANCE inst, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args)
        return ERROR_INVALID_PARAMETER;
    if (count < 1 || count > 2 || (count == 2 && !*args[1])) {
        LocalFree(args);
        return ERROR_INVALID_PARAMETER;
    }
    SetCurrentProcessExplicitAppUserModelID(id::AppID);
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    auto result = app.run(inst, count == 2 ? args[1] : L"");
    LocalFree(args);
    if (SUCCEEDED(init))
        CoUninitialize();
    return result;
}
#endif
