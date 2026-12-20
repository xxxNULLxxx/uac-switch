#pragma once

#include <windows.h>

namespace placement {

enum class Corner { TopRight = 0, TopLeft = 1, BottomRight = 2, BottomLeft = 3 };

// The overload with a window honors its exact per-monitor scale after a DPI change.
UINT Dpi();
UINT Dpi(HWND badge);

// Physical pixels, including work area offsets. Invalid inputs yield an empty RECT.
RECT Bounds(RECT work, int widthPx, int heightPx, Corner corner, UINT dpi);

// Call on the UI thread for an unowned, no-activate popup.
void Place(HWND badge, int widthPx, int heightPx, Corner corner, bool onTop);

} // namespace placement
