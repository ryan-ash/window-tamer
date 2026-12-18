#include "SnapEngine.h"
#include <climits>
#include <cstdlib>

namespace wt {

int SnapEngine::MonitorAt(int x, int y) const {
    int best = -1;
    long long bestD = LLONG_MAX;
    for (int i = 0; i < (int)layouts_.size(); ++i) {
        const Rect& r = layouts_[i].workArea;
        long long dx = x < r.left ? r.left - x : (x > r.right ? x - r.right : 0);
        long long dy = y < r.top ? r.top - y : (y > r.bottom ? y - r.bottom : 0);
        long long d = dx * dx + dy * dy;
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

bool SnapEngine::OnIcon(const MonitorLayout& m, const Zone& z, int x, int y) const {
    Rect r = m.ZoneRect(z);
    return std::abs(x - r.CenterX()) + std::abs(y - r.CenterY()) <= s_.iconRadiusPx;
}

std::optional<int> SnapEngine::Nearest(const std::vector<int>& lines, int edge, int& bestDist) const {
    std::optional<int> best;
    for (int l : lines) {
        int d = std::abs(l - edge);
        if (d <= s_.edgeThresholdPx && d < bestDist) { bestDist = d; best = l; }
    }
    return best;
}

SnapResult SnapEngine::Evaluate(const Rect& start, const Rect& cur, int cx, int cy) const {
    SnapResult res;
    res.target = cur;
    res.monitor = MonitorAt(cx, cy);
    if (res.monitor < 0) return res;
    const MonitorLayout& m = layouts_[res.monitor];

    const bool isMove = start.Width() == cur.Width() && start.Height() == cur.Height();

    // 1) Move + cursor on a zone's rhombus => fill that zone.
    if (isMove) {
        for (int i = 0; i < (int)m.zones.size(); ++i) {
            if (!m.zones[i].hidden && OnIcon(m, m.zones[i], cx, cy)) {
                res.kind = SnapKind::FillZone;
                res.zone = i;
                res.target = m.ZoneRect(m.zones[i]);
                return res;
            }
        }
    }

    const auto vx = m.VerticalLines();
    const auto hy = m.HorizontalLines();

    if (isMove) {
        // 2a) Move: whichever window edge is closest to a line wins, the window shifts.
        int dX = INT_MAX, dY = INT_MAX;
        auto l = Nearest(vx, cur.left, dX);
        auto r = Nearest(vx, cur.right, dX);   // r overrides l only if strictly closer
        auto t = Nearest(hy, cur.top, dY);
        auto b = Nearest(hy, cur.bottom, dY);
        if (r) { res.lineX = r; res.target.left += *r - cur.right; res.target.right = *r; }
        else if (l) { res.lineX = l; res.target.right += *l - cur.left; res.target.left = *l; }
        if (b) { res.lineY = b; res.target.top += *b - cur.bottom; res.target.bottom = *b; }
        else if (t) { res.lineY = t; res.target.bottom += *t - cur.top; res.target.top = *t; }
    } else {
        // 2b) Resize: only the edges being dragged snap.
        int d;
        if (cur.left != start.left)     { d = INT_MAX; if (auto v = Nearest(vx, cur.left, d))   { res.lineX = v; res.target.left = *v; } }
        if (cur.right != start.right)   { d = INT_MAX; if (auto v = Nearest(vx, cur.right, d))  { res.lineX = v; res.target.right = *v; } }
        if (cur.top != start.top)       { d = INT_MAX; if (auto v = Nearest(hy, cur.top, d))    { res.lineY = v; res.target.top = *v; } }
        if (cur.bottom != start.bottom) { d = INT_MAX; if (auto v = Nearest(hy, cur.bottom, d)) { res.lineY = v; res.target.bottom = *v; } }
    }

    if (res.lineX || res.lineY) res.kind = SnapKind::Edges;
    return res;
}

} // namespace wt
