// Pure C++ (no Win32): decides what to highlight during a drag and where the window goes on drop.
#pragma once
#include "Layout.h"
#include <optional>

namespace wt {

// Where each zone's icon sits (screen px). Normally the zone's centre; icons that would overlap
// are spread evenly on a circle around their average spot, keeping their direction from it.
// Hidden zones are left out of the spreading unless includeHidden (edit mode shows them).
struct IconPos { int x = 0, y = 0; };
std::vector<IconPos> IconCenters(const MonitorLayout& m, int iconRadius, bool includeHidden);

enum class SnapKind { None, Edges, FillZone };

struct SnapResult {
    SnapKind kind = SnapKind::None;
    Rect target;                 // where the window's visible frame should end up
    int monitor = -1;            // index into layouts
    int zone = -1;               // FillZone: index into layouts[monitor].zones
    std::optional<int> lineX;    // Edges: screen x of the vertical line we snap to
    std::optional<int> lineY;    // Edges: screen y of the horizontal line we snap to
};

struct SnapSettings {
    int edgeThresholdPx = 20;    // how close an edge must get to a line
    int iconRadiusPx = 36;       // rhombus "hit" radius (Manhattan distance, it's a diamond)
};

class SnapEngine {
public:
    SnapEngine(const std::vector<MonitorLayout>& layouts, SnapSettings s = {})
        : layouts_(layouts), s_(s) {}

    // start: window frame when the drag began; current: frame now; cursor: mouse pos.
    // A drag where the size didn't change is a move; otherwise it's a resize of the changed edges.
    SnapResult Evaluate(const Rect& start, const Rect& current, int cursorX, int cursorY) const;

    // Index of the monitor containing the point (or nearest), -1 if none.
    int MonitorAt(int x, int y) const;

    // True if (x,y) is on the rhombus icon of the zone.
    bool OnIcon(const MonitorLayout& m, const Zone& z, int x, int y) const;

    const SnapSettings& Settings() const { return s_; }

private:
    std::optional<int> Nearest(const std::vector<int>& lines, int edge, int& bestDist) const;

    const std::vector<MonitorLayout>& layouts_;
    SnapSettings s_;
};

} // namespace wt
