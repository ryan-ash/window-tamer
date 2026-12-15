// Pure C++ (no Win32): zones, guidelines, default layouts.
#pragma once
#include <string>
#include <vector>

namespace wt {

struct Rect {
    int left = 0, top = 0, right = 0, bottom = 0;
    int Width() const { return right - left; }
    int Height() const { return bottom - top; }
    int CenterX() const { return (left + right) / 2; }
    int CenterY() const { return (top + bottom) / 2; }
    bool operator==(const Rect&) const = default;
};

// Rectangle in normalized monitor coordinates (0..1), survives resolution changes.
struct NRect {
    double x = 0, y = 0, w = 1, h = 1;
};

struct Zone {
    std::wstring name;   // "Top-left", "Left half", ...
    NRect bounds;
    int hotkeyVk = 0;    // e.g. VK_NUMPAD7 (0x67); combined with the global modifier
};

// Zones for one monitor.
struct MonitorLayout {
    Rect workArea;               // monitor work area in screen px (excludes taskbar)
    std::vector<Zone> zones;

    Rect ZoneRect(const Zone& z) const;
    std::vector<int> VerticalLines() const;   // screen x of every zone edge
    std::vector<int> HorizontalLines() const; // screen y of every zone edge
};

// Default: 4 quarters + left/right halves + top/bottom halves, mapped to the numpad
// the way they look on it (7 9 1 3 = quarters, 4 6 8 2 = halves).
MonitorLayout DefaultLayout(const Rect& workArea);

} // namespace wt
