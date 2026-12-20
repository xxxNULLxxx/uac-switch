#include "paint.h"
#include "identity.h"
#include <algorithm>
#include <cmath>
namespace art {
namespace {
using U = std::uint32_t;
U pixel(COLORREF c) {
    return RGB(GetBValue(c), GetGValue(c), GetRValue(c));
}
COLORREF blend(COLORREF first, COLORREF second, int amount) {
    const int k = 255 - amount;
    return RGB((GetRValue(first) * k + GetRValue(second) * amount + 127) / 255,
               (GetGValue(first) * k + GetGValue(second) * amount + 127) / 255,
               (GetBValue(first) * k + GetBValue(second) * amount + 127) / 255);
}
HFONT font(int height, bool bold, LPCWSTR face = nullptr) {
    return CreateFontW(-height, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH, face ? face : L"Segoe UI");
}
void inset(RECT& r, int n) {
    InflateRect(&r, -n, -n);
}
void outline(Canvas& b, RECT rect, Dim d, COLORREF c, COLORREF fill, int radius = 5) {
    b.box(rect, static_cast<float>(d(radius)), c);
    inset(rect, std::max(1, d(1)));
    b.box(rect, static_cast<float>(d(radius - 1)), fill);
}
COLORREF tone(int icon) {
    return icon == flow::Off  ? RGB(255, 148, 43)
           : icon == flow::On ? RGB(22, 212, 161)
                              : RGB(60, 150, 255);
}
} // namespace
Theme Palette(bool dark, bool contrast) {
    if (contrast)
        return {dark,
                true,
                GetSysColor(COLOR_WINDOW),
                GetSysColor(COLOR_WINDOWTEXT),
                GetSysColor(COLOR_WINDOWTEXT),
                GetSysColor(COLOR_WINDOW),
                GetSysColor(COLOR_WINDOWTEXT),
                GetSysColor(COLOR_HIGHLIGHT),
                GetSysColor(COLOR_HIGHLIGHTTEXT)};
    if (dark)
        return {true,
                false,
                RGB(32, 32, 34),
                RGB(250, 250, 251),
                RGB(196, 196, 202),
                RGB(43, 43, 46),
                RGB(61, 61, 66),
                RGB(105, 195, 252),
                RGB(0, 28, 47)};
    return {false,
            false,
            RGB(249, 249, 250),
            RGB(25, 25, 28),
            RGB(88, 88, 96),
            RGB(242, 242, 244),
            RGB(223, 223, 227),
            RGB(0, 98, 174),
            RGB(255, 255, 255)};
}
Theme SystemTheme() {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    const bool contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
                          (hc.dwFlags & HCF_HIGHCONTRASTON);
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, id::Settings, L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr,
                 &light, &size);
    return Palette(contrast ? (GetGValue(GetSysColor(COLOR_WINDOW)) < 128) : !light, contrast);
}
Canvas::Canvas(int width, int height) : w(width), h(height) {
    if (w <= 0 || h <= 0)
        return;
    dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return;
    BITMAPINFO info{};
    auto& f = info.bmiHeader;
    f.biSize = sizeof(f);
    f.biWidth = w;
    f.biHeight = -h;
    f.biPlanes = 1;
    f.biBitCount = 32;
    f.biCompression = BI_RGB;
    image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&px), nullptr, 0);
    if (image)
        old = SelectObject(dc, image);
    SetBkMode(dc, TRANSPARENT);
}
Canvas::~Canvas() {
    if (dc && old)
        SelectObject(dc, old);
    if (image)
        DeleteObject(image);
    if (dc)
        DeleteDC(dc);
}
void Canvas::fill(COLORREF c) {
    std::fill_n(px, w * h, 0xff000000u | pixel(c));
}
// Antialias a small rounded rectangle in premultiplied BGRA. Layered windows
// can then be drawn without a composition engine, GPU surface or timer.
void Canvas::box(RECT r, float radius, COLORREF c, int alpha, int blur) {
    if (r.left >= r.right || r.top >= r.bottom)
        return;
    const float cx = (r.left + r.right) * 0.5f, cy = (r.top + r.bottom) * 0.5f;
    radius = std::min(radius, std::min(cx - r.left, cy - r.top));
    const float dx = cx - r.left - radius, dy = cy - r.top - radius;
    const int x1 = std::max(0, static_cast<int>(r.left) - blur),
              x2 = std::min(w, static_cast<int>(r.right) + blur);
    const int y1 = std::max(0, static_cast<int>(r.top) - blur),
              y2 = std::min(h, static_cast<int>(r.bottom) + blur);
    const U base = pixel(c);
    for (int y = y1; y < y2; ++y) {
        const float ay = std::abs(y + .5f - cy) - dy;
        for (int x = x1; x < x2; ++x) {
            const float ax = std::abs(x + .5f - cx) - dx;
            const float dist =
                (ax > 0 && ay > 0 ? std::sqrt(ax * ax + ay * ay) : std::max(ax, ay)) - radius;
            const float coverage = std::clamp(.5f - dist / (1 + 2 * blur), 0.f, 1.f);
            const U a = static_cast<U>(alpha * coverage + .5f);
            if (!a)
                continue;
            U& v = px[y * w + x];
            if (a == 255) {
                v = 0xff000000u | base;
                continue;
            }
            const U k = 255 - a;
            v = (((v >> 24) * k + 127) / 255 + a) << 24 |
                ((((v >> 16) & 255) * k + GetRValue(c) * a + 127) / 255) << 16 |
                ((((v >> 8) & 255) * k + GetGValue(c) * a + 127) / 255) << 8 |
                (((v & 255) * k + GetBValue(c) * a + 127) / 255);
        }
    }
}
void Canvas::label(RECT r, LPCWSTR text, int height, COLORREF color, bool bold, UINT align,
                   LPCWSTR face) {
    if (!text || !*text)
        return;
    HFONT f = font(height, bold, face);
    HGDIOBJ prev = SelectObject(dc, f);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &r, align | DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER);
    SelectObject(dc, prev);
    DeleteObject(f);
}
void Canvas::icon(int index, int left, int top, int size) {
    HICON img = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(index),
                                              IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
    if (img) {
        DrawIconEx(dc, left, top, img, size, size, 0, nullptr, DI_NORMAL);
        DestroyIcon(img);
    }
    GdiFlush();
}
RECT Rect(Part part, const Scene& s) {
    const auto d = s.d;
    if (s.settings) {
        if (part >= TopLeft && part <= BottomRight) {
            const int x = 28 + (part - TopLeft) * 89;
            return {d(x), d(192), d(x + 83), d(258)};
        }
        switch (part) {
        case Title:
            return {d(28), d(10), d(378), d(50)};
        case Toggle:
            return {d(18), d(55), d(388), d(107)};
        case Top:
            return {d(18), d(109), d(388), d(161)};
        case Detail:
            return {d(28), d(162), d(378), d(188)};
        case Exit:
            return {d(28), d(294), d(198), d(332)};
        case Done:
            return {d(208), d(294), d(378), d(332)};
        default:
            return {};
        }
    }
    const int lift = s.v.undo ? 10 : 0;
    switch (part) {
    case Title:
        return {0, d(105 - lift), d(Width), d(142 - lift)};
    case Detail:
        return {0, d(144 - lift), d(Width), d(190 - lift)};
    case Primary:
        return {d(s.v.paired() ? 208 : 28), d(212), d(378), d(254)};
    case Secondary:
        return s.v.paired() ? RECT{d(28), d(212), d(198), d(254)} : RECT{};
    case Undo:
        return s.v.undo ? RECT{d(130), d(180), d(276), d(208)} : RECT{};
    case Toggle:
        return {d(18), d(285), d(332), d(341)};
    case Gear:
        return {d(342), d(295), d(378), d(331)};
    default:
        return {};
    }
}
LPCWSTR TitleFor(Part part, const Scene& s) {
    if (s.settings) {
        switch (part) {
        case Title:
            return L"Indicator settings";
        case Detail:
            return L"Position on primary display";
        case Top:
            return s.top ? L"Always on top, on. Turn off" : L"Always on top, off. Turn on";
        case TopLeft:
            return s.corner == 1 ? L"Top left, selected" : L"Top left";
        case TopRight:
            return s.corner == 0 ? L"Top right, selected" : L"Top right";
        case BottomLeft:
            return s.corner == 3 ? L"Bottom left, selected" : L"Bottom left";
        case BottomRight:
            return s.corner == 2 ? L"Bottom right, selected" : L"Bottom right";
        case Done:
            return L"Done";
        case Exit:
            return L"Exit UAC Switch";
        default:
            break;
        }
    }
    switch (part) {
    case Title:
        return s.v.title;
    case Detail:
        return s.v.detail;
    case Primary:
        return s.v.primary;
    case Secondary:
        return s.v.secondary;
    case Undo:
        return L"Undo change";
    case Toggle:
        return s.indicator ? L"Desktop indicator, on. Turn off" : L"Desktop indicator, off. Turn on";
    case Gear:
        return L"Indicator settings";
    default:
        return L"";
    }
}
void Backdrop(Canvas& b, const Scene& s) {
    auto d = s.d;
    auto& t = s.t;
    b.fill(t.canvas);
    int size = d(s.v.undo ? 64 : 76);
    int top = d(s.v.undo ? 17 : 18);
    if (!t.contrast && !s.settings) {
        int mid = top + size / 2, rad = d(109);
        const auto tint = tone(s.v.icon);
        for (int y = 0; y < std::min(mid + rad, static_cast<int>(d(105))); ++y) {
            for (int x = b.w / 2 - rad; x < b.w / 2 + rad; ++x) {
                const double r =
                    (double(x - b.w / 2) * (x - b.w / 2) + double(y - mid) * (y - mid) * 2.4) /
                    (double(rad) * rad);
                const double fade = std::clamp(double(d(105) - y) / d(20), 0., 1.);
                if (r < 1 && x >= 0 && x < b.w)
                    b.px[y * b.w + x] =
                        pixel(blend(t.canvas, tint,
                                    static_cast<int>((1 - r) * (1 - r) * fade * (t.dark ? 38 : 34)))) |
                        0xff000000u;
            }
        }
    }
    if (!s.settings)
        b.icon(s.v.icon, (b.w - size) / 2, top, size);
    if (!s.review) {
        std::fill(b.px + d(278) * b.w, b.px + b.h * b.w, pixel(t.surface) | 0xff000000u);
        std::fill(b.px + d(278) * b.w, b.px + (d(278) + 1) * b.w, pixel(t.line) | 0xff000000u);
    }
}
void DrawPart(Canvas& b, Part part, const Scene& s, Button btn) {
    auto& t = s.t;
    auto d = s.d;
    RECT r{0, 0, b.w, b.h};
    const auto label = TitleFor(part, s);
    const auto canvas = (s.settings ? (part == Exit || part == Done) : (part == Toggle || part == Gear))
                            ? t.surface
                            : t.canvas;
    b.fill(canvas);
    const auto hover = blend(canvas, t.text, btn.pressed ? 27 : btn.hot ? 17 : 0);
    if (part == Title) {
        if (s.settings) {
            b.label(r, label, d(22), t.text, true, DT_LEFT);
            return;
        }
        b.label(r, label, d(25), t.text, true);
        return;
    }
    if (part == Detail) {
        if (s.settings) {
            b.label(r, label, d(14), t.text, true, DT_LEFT);
            return;
        }
        const auto line = wcschr(label, L'\n');
        if (line) {
            wchar_t first[160]{};
            wcsncpy_s(first, label, static_cast<size_t>(line - label));
            RECT a = r, z = r;
            a.bottom = b.h / 2;
            z.top = a.bottom;
            b.label(a, first, d(15), t.muted, false);
            b.label(z, line + 1, d(15), t.muted, false);
        } else
            b.label(r, label, d(15), t.muted, false);
        return;
    }
    if (btn.focus) {
        b.box(r, static_cast<float>(d(7)), t.text);
        inset(r, d(2));
        b.box(r, static_cast<float>(d(5)), canvas);
        inset(r, d(1));
    }
    if (part >= TopLeft && part <= BottomRight) {
        constexpr LPCWSTR labels[] = {L"Top left", L"Top right", L"Bottom left", L"Bottom right"};
        const int n = part - TopLeft;
        const bool chosen = (n ^ 1) == s.corner;
        const bool right = n % 2 != 0;
        const bool bottom = n >= 2;
        const auto fg = chosen && !t.contrast ? t.accent : t.text;
        const auto bg = chosen ? blend(hover, t.accent, t.dark ? 30 : 19) : hover;
        outline(b, r, d, chosen ? t.accent : t.line, bg, 6);
        RECT monitor{b.w / 2 - d(17), d(11), b.w / 2 + d(17), d(33)};
        outline(b, monitor, d, chosen ? fg : t.muted, bg, 4);
        const int x = right ? monitor.right - d(14) : monitor.left + d(4);
        const int y = bottom ? monitor.bottom - d(9) : monitor.top + d(4);
        b.box({x, y, x + d(10), y + d(5)}, static_cast<float>(d(2)), fg);
        b.label({0, d(35), b.w, d(59)}, labels[n], d(12), fg, false);
    } else if (part == Primary || part == Done) {
        const auto accent =
            s.v.warning && !t.contrast ? (t.dark ? RGB(255, 158, 132) : RGB(179, 53, 24)) : t.accent;
        const auto bg = blend(accent, canvas, btn.disabled ? 95 : btn.pressed ? 53 : btn.hot ? 20 : 0);
        b.box(r, static_cast<float>(d(6)), bg);
        b.label(r, label, d(15), t.ink, true);
    } else if (part == Secondary || part == Exit) {
        outline(b, r, d, t.line,
                blend(t.dark ? t.surface : RGB(255, 255, 255), t.text,
                      btn.pressed ? 32
                      : btn.hot   ? 15
                                  : 0),
                6);
        b.label(r, label, d(15), t.text, true);
    } else if (part == Undo) {
        b.label(r, label, d(13), t.contrast ? t.text : blend(t.accent, t.text, btn.hot ? 100 : 0), true);
    } else if (part == Gear) {
        if (btn.hot || btn.pressed)
            b.box(r, static_cast<float>(d(5)), hover);
        b.label(r, L"\xE713", d(17), t.text, false, DT_CENTER, L"Segoe Fluent Icons");
    } else if (part == Toggle || part == Top) {
        if (btn.hot || btn.pressed)
            b.box(r, static_cast<float>(d(6)), hover);
        const int cy = b.h / 2;
        const bool on = part == Toggle ? s.indicator : s.top;
        b.label({d(10), cy - d(21), b.w, cy + d(1)},
                part == Toggle ? L"Desktop indicator" : L"Always on top", d(14), t.text, true, DT_LEFT);
        auto note = part == Toggle
                        ? (s.blocked ? L"Startup disabled in Windows" : L"Show now and at sign-in")
                        : L"Keep the indicator above other windows";
        b.label({d(10), cy + d(1), b.w, cy + d(21)}, note, d(12), t.muted, false, DT_LEFT);
        RECT track{b.w - d(50), cy - d(10), b.w - d(10), cy + d(10)};
        if (on)
            b.box(track, static_cast<float>(d(10)), t.accent);
        else
            outline(b, track, d, t.muted, hover, 10);
        const int cx = on ? track.right - d(10) : track.left + d(10);
        const int radius = d(btn.hot ? 7 : 6);
        b.box({cx - radius, cy - radius, cx + radius, cy + radius}, static_cast<float>(radius),
              on ? t.ink : t.muted);
    }
}
SIZE BadgeSize(const Scene& s) {
    auto d = s.d;
    auto dc = CreateCompatibleDC(nullptr);
    auto f = font(d(13), true);
    auto old = SelectObject(dc, f);
    SIZE m{};
    GetTextExtentPoint32W(dc, s.v.badge, lstrlenW(s.v.badge), &m);
    SelectObject(dc, old);
    DeleteObject(f);
    DeleteDC(dc);
    return {m.cx + d(60), d(46)};
}
void Badge(Canvas& b, const Scene& s, bool hot) {
    auto d = s.d;
    auto& t = s.t;
    std::fill_n(b.px, b.w * b.h, 0u);
    RECT r{d(5), d(4), b.w - d(5), b.h - d(6)};
    const int cy = (r.top + r.bottom) / 2;
    RECT shadow = r;
    OffsetRect(&shadow, 0, d(2));
    if (!t.contrast)
        b.box(shadow, static_cast<float>(d(16)), 0, 78, d(4));
    const auto frame = t.contrast ? t.text : blend(t.surface, t.text, hot ? 80 : 39);
    const auto bg = t.contrast ? t.canvas : blend(t.canvas, t.text, hot ? 14 : 3);
    outline(b, r, d, frame, bg, 18);
    b.icon(s.v.icon, d(15), cy - d(10), d(20));
    RECT label{d(41), cy - d(12), b.w - d(12), cy + d(12)};
    b.label(label, s.v.badge, d(13), t.text, true, DT_LEFT);
    GdiFlush();
    // GDI zeroes the alpha channel on text. Restore the fully covered interior
    // and leave the rounded edges and shadow in premultiplied form.
    for (int y = cy - d(12); y < cy + d(12); ++y)
        for (int x = d(14); x < b.w - d(14); ++x)
            b.px[y * b.w + x] |= 0xff000000u;
    if (!hot && !t.contrast) {
        for (int i = 0; i < b.w * b.h; ++i) {
            U v = b.px[i];
            b.px[i] = ((v & 0xfefefefeu) >> 1) + ((v & 0xfcfcfcfcu) >> 2) + ((v & 0xf8f8f8f8u) >> 3) +
                      ((v & 0xf0f0f0f0u) >> 4);
        }
    }
}
} // namespace art
