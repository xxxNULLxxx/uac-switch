// Build with src/placement.cpp and User32.lib. No desktop windows are created.
#include "../src/placement.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>

using placement::Bounds;
using placement::Corner;

namespace {

void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Placement check failed at line %d\n", line);
        std::exit(1);
    }
}

#define CHECK(expr) Check((expr), __LINE__)

bool Same(RECT a, RECT b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

} // namespace

int main() {
    constexpr RECT desktop{48, 24, 1920, 1040};
    CHECK(Same(Bounds(desktop, 120, 40, Corner::TopRight, 96), {1780, 44, 1900, 84}));
    CHECK(Same(Bounds(desktop, 120, 40, Corner::TopLeft, 120), {73, 49, 193, 89}));
    CHECK(Same(Bounds(desktop, 120, 40, Corner::BottomRight, 144), {1770, 970, 1890, 1010}));
    CHECK(Same(Bounds(desktop, 120, 40, Corner::BottomLeft, 192), {88, 960, 208, 1000}));
    CHECK(
        Same(Bounds({-1920, -1080, 0, -40}, 120, 40, Corner::TopRight, 108), {-143, -1057, -23, -1017}));
    CHECK(Same(Bounds({0, 0, 126, 42}, 120, 40, Corner::BottomLeft, 192), {3, 1, 123, 41}));
    CHECK(Same(Bounds({3, 4, 33, 22}, 120, 40, Corner::TopRight, 96), {3, 4, 33, 22}));
    CHECK(Same(Bounds(desktop, 120, 40, static_cast<Corner>(99), 0), {1780, 44, 1900, 84}));
    CHECK(Same(Bounds({}, 120, 40, Corner::TopLeft, 96), {}));
    CHECK(Same(Bounds({0, 0, -1, 40}, 120, 40, Corner::TopLeft, 96), {}));
    CHECK(Same(Bounds(desktop, 0, 40, Corner::TopLeft, 96), {}));
    CHECK(Same(Bounds(desktop, 120, -1, Corner::TopLeft, 96), {}));
    CHECK(
        Same(Bounds({LONG_MIN, LONG_MIN, LONG_MAX, LONG_MAX}, INT_MAX, INT_MAX, Corner::BottomRight, 96),
             {-20, -20, LONG_MAX - 20, LONG_MAX - 20}));

    int cases = 0;
    for (int width : {1, 19, 39, 105, 119, 120, 121, 159, 1920, 7680}) {
        for (int height : {1, 20, 39, 40, 41, 79, 200, 1080, 4320}) {
            for (UINT dpi : {0u, 96u, 108u, 120u, 144u, 168u, 192u, 240u, 384u, UINT_MAX}) {
                for (auto corner :
                     {Corner::TopRight, Corner::TopLeft, Corner::BottomRight, Corner::BottomLeft}) {
                    const RECT work{-300, 17, width - 300, height + 17};
                    const RECT r = Bounds(work, 120, 40, corner, dpi);
                    CHECK(r.left >= work.left && r.top >= work.top);
                    CHECK(r.right <= work.right && r.bottom <= work.bottom);
                    CHECK(r.right - r.left == std::min(width, 120));
                    CHECK(r.bottom - r.top == std::min(height, 40));
                    ++cases;
                }
            }
        }
    }
    std::printf("Placement passed 13 reference cases and %d work area combinations.\n", cases);
}
