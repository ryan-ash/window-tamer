#include "PositionCache.h"
#include <climits>
#include <cstdlib>
#include <sstream>

namespace wt {

std::wstring SerializeCache(const PositionCache& c) {
    std::wostringstream o;
    o << L"positions 1\n";
    for (const auto& [app, p] : c) {
        o << (p.maximized ? 1 : 0) << L' ' << p.normal.left << L' ' << p.normal.top << L' ' << p.normal.right
          << L' ' << p.normal.bottom << L' ' << std::hex << p.zone << std::dec << L'\t' << p.monitor << L'\t'
          << app << L'\n';
    }
    return o.str();
}

PositionCache ParseCache(const std::wstring& text) {
    PositionCache c;
    std::wistringstream in(text);
    std::wstring line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        size_t t1 = line.find(L'\t');
        if (t1 == std::wstring::npos) continue;
        size_t t2 = line.find(L'\t', t1 + 1);
        if (t2 == std::wstring::npos) continue;
        std::wistringstream ls(line.substr(0, t1));
        CachedPos p;
        int max = 0;
        ls >> max >> p.normal.left >> p.normal.top >> p.normal.right >> p.normal.bottom >> std::hex >> p.zone;
        if (!ls || p.normal.Width() <= 0 || p.normal.Height() <= 0) continue;
        p.maximized = max != 0;
        p.monitor = line.substr(t1 + 1, t2 - t1 - 1);
        std::wstring app = line.substr(t2 + 1);
        if (!app.empty()) c[app] = p;
    }
    return c;
}

int RefillZone(const MonitorLayout& m, const Rect& f, int tol) {
    int best = -1, bestD = INT_MAX;
    for (int i = 0; i < (int)m.zones.size(); ++i) {
        const Zone& z = m.zones[i];
        if (z.maximize || z.hidden) continue;
        Rect r = m.ZoneRect(z);
        int dl = std::abs(r.left - f.left), dt = std::abs(r.top - f.top);
        int dr = std::abs(r.right - f.right), db = std::abs(r.bottom - f.bottom);
        if (dl >= tol || dt >= tol || dr >= tol || db >= tol) continue;
        int d = dl + dt + dr + db;
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

} // namespace wt
