#include "SnapEngine.h"
#include <climits>
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <numeric>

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

std::vector<IconPos> IconCenters(const MonitorLayout& m, int R, bool includeHidden) {
    const int n = (int)m.zones.size();
    std::vector<IconPos> pos(n);
    for (int i = 0; i < n; ++i) { Rect r = m.ZoneRect(m.zones[i]); pos[i] = { r.CenterX(), r.CenterY() }; }

    // Group icons that touch (diamonds: Manhattan distance), transitively.
    const int touch = 2 * R + 8;
    std::vector<int> group(n);
    std::iota(group.begin(), group.end(), 0);
    auto root = [&](int i) { while (group[i] != i) i = group[i] = group[group[i]]; return i; };
    auto shown = [&](int i) { return includeHidden || !m.zones[i].hidden; };
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            if (shown(i) && shown(j) && std::abs(pos[i].x - pos[j].x) + std::abs(pos[i].y - pos[j].y) < touch)
                group[root(i)] = root(j);

    const double kPi = 3.14159265358979;
    std::vector<IconPos> out = pos;
    for (int g = 0; g < n; ++g) {
        std::vector<int> members;
        for (int i = 0; i < n; ++i) if (shown(i) && root(i) == g) members.push_back(i);
        const int k = (int)members.size();
        if (k < 2) continue;
        double cx = 0, cy = 0;
        for (int i : members) { cx += pos[i].x; cy += pos[i].y; }
        cx /= k; cy /= k;
        // Keep each icon's own direction from the average (ties: zone order), then even out the angles.
        std::vector<std::pair<double, int>> byAngle;
        for (int idx = 0; idx < k; ++idx) {
            int i = members[idx];
            double dx = pos[i].x - cx, dy = pos[i].y - cy;
            double a = (std::abs(dx) + std::abs(dy) < 1) ? 2 * kPi * idx / k - kPi / 2 : std::atan2(dy, dx);
            byAngle.push_back({ a, i });
        }
        std::sort(byAngle.begin(), byAngle.end());
        // Radius so neighbours on the circle are `touch` apart (diamond corners need the full gap).
        const double radius = (touch + 8) / (2 * std::sin(kPi / k));
        const double start = byAngle[0].first;
        for (int idx = 0; idx < k; ++idx) {
            double a = start + 2 * kPi * idx / k;
            out[byAngle[idx].second] = { int(std::lround(cx + radius * std::cos(a))), int(std::lround(cy + radius * std::sin(a))) };
        }
    }
    return out;
}

bool SnapEngine::OnIcon(const MonitorLayout& m, const Zone& z, int x, int y) const {
    IconPos c = IconCenters(m, s_.iconRadiusPx, false)[&z - m.zones.data()];
    return std::abs(x - c.x) + std::abs(y - c.y) <= s_.iconRadiusPx;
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
