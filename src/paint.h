#pragma once
#include "flow.h"
#include <cstdint>
namespace art {
enum Part : int {
    None,
    Title,
    Detail,
    Primary,
    Secondary,
    Undo,
    Toggle,
    Gear,
    Top,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    Exit,
    Done,
    Count
};
inline constexpr int Width = 406, Height = 348;
struct Theme {
    bool dark, contrast;
    COLORREF canvas, text, muted, surface, line, accent, ink;
};
Theme Palette(bool dark, bool contrast = false);
Theme SystemTheme();
struct Dim {
    UINT dpi;
    int operator()(int px) const { return MulDiv(px, static_cast<int>(dpi), 96); }
};
struct Scene {
    Dim d;
    Theme t;
    flow::View v;
    bool indicator;
    bool review;
    bool blocked = false;
    bool settings = false;
    bool top = false;
    int corner = 0;
};
struct Canvas {
    int w, h;
    HDC dc{};
    HBITMAP image{};
    HGDIOBJ old{};
    std::uint32_t* px{};
    Canvas(int width, int height);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    explicit operator bool() const { return dc && image && px; }
    void fill(COLORREF c);
    void box(RECT r, float radius, COLORREF c, int alpha = 255, int blur = 0);
    void label(RECT r, LPCWSTR text, int height, COLORREF color, bool bold, UINT align = DT_CENTER,
               LPCWSTR face = nullptr);
    void icon(int index, int left, int top, int size);
};
struct Button {
    bool hot = false, pressed = false, focus = false, disabled = false;
};
RECT Rect(Part part, const Scene& s);
LPCWSTR TitleFor(Part part, const Scene& s);
void Backdrop(Canvas& buf, const Scene& s);
void DrawPart(Canvas& buf, Part part, const Scene& s, Button button);
SIZE BadgeSize(const Scene& s);
void Badge(Canvas& buf, const Scene& s, bool hot);
} // namespace art
