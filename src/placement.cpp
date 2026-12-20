#include "placement.h"

#include <shellscalingapi.h>
#include <algorithm>
#include <cstdint>

#pragma comment(lib, "Shcore.lib")

namespace placement {
namespace {

HMONITOR Primary() {
    return MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
}

bool HasArea(const RECT& r) {
    return r.left < r.right && r.top < r.bottom;
}

RECT WorkArea(HMONITOR monitor) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (monitor && GetMonitorInfoW(monitor, &info) && HasArea(info.rcWork)) {
        return info.rcWork;
    }
    RECT work{};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) && HasArea(work)) {
        return work;
    }
    return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

UINT PrimaryDpi(HMONITOR monitor, HWND badge) {
    if (badge && monitor && MonitorFromWindow(badge, MONITOR_DEFAULTTONULL) == monitor) {
        if (const UINT dpi = GetDpiForWindow(badge))
            return dpi;
    }
    // At startup or while displays are being rearranged the badge may still be
    // on another monitor. Bootstrap from the destination's scale until it moves.
    DEVICE_SCALE_FACTOR scale{};
    if (monitor && SUCCEEDED(GetScaleFactorForMonitor(monitor, &scale)) && scale > 0) {
        return static_cast<UINT>(MulDiv(USER_DEFAULT_SCREEN_DPI, scale, 100));
    }
    const UINT dpi = GetDpiForSystem();
    return dpi ? dpi : USER_DEFAULT_SCREEN_DPI;
}

bool IsTopmost(HWND window) {
    return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
}

struct Order {
    HWND after;
    UINT flags;
};

Order ZOrder(HWND badge, bool onTop) {
    const bool pinned = IsTopmost(badge);
    if (onTop)
        return {HWND_TOPMOST, pinned ? SWP_NOZORDER : 0u};

    // Show Desktop can bring Explorer's desktop in front of ordinary windows.
    // Follow that desktop directly without owning, parenting or changing it.
    // Re-query each time because Explorer can restart and replace its HWND.
    const HWND shell = GetShellWindow();
    if (!shell || !IsWindowVisible(shell))
        return {HWND_BOTTOM, 0};
    const HWND above = GetWindow(shell, GW_HWNDPREV);
    if (above == badge && !pinned)
        return {nullptr, SWP_NOZORDER};
    if (above && !IsTopmost(above))
        return {above, 0};

    // Inserting behind a topmost window can promote the badge. When the shell
    // is the first normal window, use the top of the normal group explicitly.
    if (!above && GetForegroundWindow() != shell)
        return {HWND_BOTTOM, 0};
    return {pinned ? HWND_NOTOPMOST : HWND_TOP, 0};
}

} // namespace

UINT Dpi() {
    return PrimaryDpi(Primary(), nullptr);
}

UINT Dpi(HWND badge) {
    return PrimaryDpi(Primary(), badge);
}

RECT Bounds(RECT work, int widthPx, int heightPx, Corner corner, UINT dpi) {
    if (!HasArea(work) || widthPx <= 0 || heightPx <= 0)
        return {};
    using Wide = std::int64_t;
    constexpr Wide base = USER_DEFAULT_SCREEN_DPI;
    const Wide margin = (20 * (dpi ? static_cast<Wide>(dpi) : base) + base / 2) / base;
    const bool left = corner == Corner::TopLeft || corner == Corner::BottomLeft;
    const bool bottom = corner == Corner::BottomRight || corner == Corner::BottomLeft;

    // Shrink the margins before clipping the badge on very small work areas.
    auto fit = [margin](Wide begin, Wide end, Wide size, bool farEdge, LONG& lo, LONG& hi) {
        size = std::min(size, end - begin);
        const Wide inset = std::min(margin, (end - begin - size) / 2);
        const Wide start = farEdge ? end - inset - size : begin + inset;
        lo = static_cast<LONG>(start);
        hi = static_cast<LONG>(start + size);
    };
    RECT r{};
    fit(work.left, work.right, widthPx, !left, r.left, r.right);
    fit(work.top, work.bottom, heightPx, bottom, r.top, r.bottom);
    return r;
}

void Place(HWND badge, int widthPx, int heightPx, Corner corner, bool onTop) {
    if (!badge)
        return;
    const HMONITOR monitor = Primary();
    const RECT r = Bounds(WorkArea(monitor), widthPx, heightPx, corner, PrimaryDpi(monitor, badge));
    if (!HasArea(r))
        return;
    if (IsIconic(badge))
        ShowWindow(badge, SW_SHOWNOACTIVATE);
    const Order order = ZOrder(badge, onTop);
    RECT current{};
    if ((order.flags & SWP_NOZORDER) && IsWindowVisible(badge) && GetWindowRect(badge, &current) &&
        EqualRect(&r, &current))
        return;

    constexpr UINT flags = SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    const int w = r.right - r.left, h = r.bottom - r.top;
    const BOOL moved = SetWindowPos(badge, order.after, r.left, r.top, w, h, flags | order.flags);
    // The neighboring window can disappear or change groups between Win32 calls.
    if (!onTop && (!moved || IsTopmost(badge))) {
        SetWindowPos(badge, HWND_BOTTOM, r.left, r.top, w, h, flags);
    }
}

} // namespace placement
