// Pure C++ (no Win32): zones, rulers, default layouts, save/load.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace wt {

struct Rect {
    int left = 0, top = 0, right = 0, bottom = 0;
    int Width() const { return right - left; }
    int Height() const { return bottom - top; }
    int CenterX() const { return (left + right) / 2; }
    int CenterY() const { return (top + bottom) / 2; }
    bool Contains(int x, int y) const { return x >= left && x < right && y >= top && y < bottom; }
    bool operator==(const Rect&) const = default;
};

// Rectangle in normalized monitor coordinates (0..1), survives resolution changes.
struct NRect {
    double x = 0, y = 0, w = 1, h = 1;
};

// Modifier bits match Win32 MOD_ALT / MOD_CONTROL / MOD_SHIFT / MOD_WIN.
enum : int { ModAlt = 1, ModCtrl = 2, ModShift = 4, ModWin = 8 };

struct Hotkey {
    int vk = 0;     // virtual-key code, 0 = none
    int mods = 0;   // Mod* bits
    bool Empty() const { return vk == 0; }
    bool operator==(const Hotkey&) const = default;
};

struct Zone {
    std::wstring name;   // "Top-left", "Left half", ...
    NRect bounds;
    Hotkey hotkey;
    bool maximize = false;   // applying it maximizes the window instead of resizing it
    uint64_t id = 0;         // stable id (survives ruler moves), 0 = none
    bool hidden = false;     // not shown or snapped to while dragging (its hotkey still works)
};

// Zones for one monitor.
struct MonitorLayout {
    std::wstring id;             // monitor device name, e.g. \\.\DISPLAY1 (used for saving)
    Rect workArea;               // monitor work area in screen px (excludes taskbar)
    std::vector<Zone> zones;

    Rect ZoneRect(const Zone& z) const;
    std::vector<int> VerticalLines() const;   // screen x of every zone edge
    std::vector<int> HorizontalLines() const; // screen y of every zone edge

    // Rulers = zone edges strictly inside the monitor (normalized 0..1), the draggable ones.
    std::vector<double> Rulers(bool vertical) const;
    // Move every zone edge lying on ruler `from` to `to` (clamped so no zone gets too thin).
    // Returns the value actually used.
    double MoveRuler(bool vertical, double from, double to);
    // Zones that have an edge on the ruler.
    std::vector<int> ZonesOnRuler(bool vertical, double value) const;
};

// Default: 4 quarters + left/right halves + top/bottom halves + fullscreen. Hotkeys: Q E Z C quarters,
// A D W S halves, X fullscreen (old numpad defaults in saved files are migrated).
MonitorLayout DefaultLayout(const Rect& workArea, const std::wstring& id = L"");

// Text format, one block per monitor:
//   [monitor \\.\DISPLAY1]
//   zone <x> <y> <w> <h> <mods> <vk> [max] <name>
std::wstring Serialize(const std::vector<MonitorLayout>& layouts);
// Replaces zones of monitors whose id appears in `text`. Unknown monitors keep their defaults.
void ApplySaved(std::vector<MonitorLayout>& layouts, const std::wstring& text);

} // namespace wt
