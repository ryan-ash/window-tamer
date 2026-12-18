#include "Layout.h"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace wt {

namespace {
constexpr double kEps = 1e-6;
bool Near(double a, double b) { return std::abs(a - b) < kEps; }

std::vector<int> Unique(std::vector<int> v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

// A span along one axis: indexes into the boundary list (edges + rulers).
struct Span { int lo, hi, cls; };   // cls: 0 = touches the low edge, 2 = the high edge, 1 = full, -1 = inside

std::vector<Ruler> Boundaries(const std::vector<Ruler>& rulers) {
    std::vector<Ruler> b;
    b.push_back({ 0, 0.0 });
    b.insert(b.end(), rulers.begin(), rulers.end());
    b.push_back({ 1, 1.0 });
    return b;
}

std::vector<Span> Spans(int n) {   // n = boundary count
    std::vector<Span> s;
    for (int i = 0; i + 1 < n; ++i) {
        int cls = n == 2 ? 1 : i == 0 ? 0 : i + 2 == n ? 2 : -1;
        s.push_back({ i, i + 1, cls });
    }
    if (n > 2) s.push_back({ 0, n - 1, 1 });
    return s;
}

std::wstring ZoneName(const Span& col, const Span& row) {
    static const wchar_t* names[3][3] = {
        { L"Top-left",    L"Top half",    L"Top-right" },
        { L"Left half",   L"Fullscreen",  L"Right half" },
        { L"Bottom-left", L"Bottom half", L"Bottom-right" } };
    if (col.cls >= 0 && row.cls >= 0) return names[row.cls][col.cls];
    auto part = [](const Span& s, const wchar_t* lo, const wchar_t* hi, const wchar_t* inside) -> std::wstring {
        if (s.cls == 0) return lo;
        if (s.cls == 2) return hi;
        if (s.cls == 1) return L"";
        return std::wstring(inside) + L" " + std::to_wstring(s.lo + 1);
    };
    std::wstring r = part(row, L"Top", L"Bottom", L"Row"), c = part(col, L"Left", L"Right", L"Column");
    if (r.empty()) return c;
    if (c.empty()) return r;
    return r + L" \x00B7 " + c;
}

void SortRulers(std::vector<Ruler>& r) {
    std::sort(r.begin(), r.end(), [](const Ruler& a, const Ruler& b) { return a.pos < b.pos; });
}
}

uint64_t ZoneId(int left, int right, int top, int bottom) {
    return uint64_t(uint16_t(left)) | uint64_t(uint16_t(right)) << 16 |
           uint64_t(uint16_t(top)) << 32 | uint64_t(uint16_t(bottom)) << 48;
}

Hotkey DefaultHotkey(int col, int row) {
    if (col < 0 || row < 0 || col > 2 || row > 2) return {};
    // Letters around S, laid out like the screen: Q W E / A X D / Z S C (X = fullscreen, S = bottom half).
    static const char keys[3][4] = { "QWE", "AXD", "ZSC" };
    return { keys[row][col], 0 };
}

void MonitorLayout::Rebuild() {
    SortRulers(vRulers);
    SortRulers(hRulers);
    const auto bv = Boundaries(vRulers), bh = Boundaries(hRulers);
    const auto cols = Spans(int(bv.size())), rows = Spans(int(bh.size()));

    zones.clear();
    std::vector<std::pair<int, int>> cls;   // (col, row) class per zone, for the default keys
    for (const Span& row : rows)
        for (const Span& col : cols) {
            Zone z;
            z.bounds = { bv[col.lo].pos, bh[row.lo].pos, bv[col.hi].pos - bv[col.lo].pos, bh[row.hi].pos - bh[row.lo].pos };
            z.id = ZoneId(bv[col.lo].id, bv[col.hi].id, bh[row.lo].id, bh[row.hi].id);
            z.maximize = col.cls == 1 && row.cls == 1;
            z.name = ZoneName(col, row);
            z.hidden = hidden.count(z.id) != 0;
            auto k = hotkeys.find(z.id);
            if (k != hotkeys.end()) z.hotkey = k->second;
            zones.push_back(z);
            cls.push_back({ col.cls, row.cls });
        }
    // Defaults for zones this layout doesn't set, unless the combo is taken by one that does.
    for (size_t i = 0; i < zones.size(); ++i) {
        if (hotkeys.count(zones[i].id)) continue;
        Hotkey d = DefaultHotkey(cls[i].first, cls[i].second);
        if (d.Empty()) continue;
        bool taken = false;
        for (const auto& [zid, hk] : hotkeys) taken |= hk == d && FindZone(zid) >= 0;
        if (!taken) zones[i].hotkey = d;
    }
}

Rect MonitorLayout::ZoneRect(const Zone& z) const {
    const double w = workArea.Width(), h = workArea.Height();
    Rect r;
    r.left   = workArea.left + (int)std::lround(z.bounds.x * w);
    r.top    = workArea.top  + (int)std::lround(z.bounds.y * h);
    r.right  = workArea.left + (int)std::lround((z.bounds.x + z.bounds.w) * w);
    r.bottom = workArea.top  + (int)std::lround((z.bounds.y + z.bounds.h) * h);
    return r;
}

std::vector<int> MonitorLayout::VerticalLines() const {
    std::vector<int> v;
    for (auto& z : zones) { auto r = ZoneRect(z); v.push_back(r.left); v.push_back(r.right); }
    return Unique(v);
}

std::vector<int> MonitorLayout::HorizontalLines() const {
    std::vector<int> v;
    for (auto& z : zones) { auto r = ZoneRect(z); v.push_back(r.top); v.push_back(r.bottom); }
    return Unique(v);
}

std::vector<double> MonitorLayout::Rulers(bool vertical) const {
    std::vector<double> out;
    for (const auto& r : vertical ? vRulers : hRulers) out.push_back(r.pos);
    return out;
}

std::vector<int> MonitorLayout::ZonesOnRuler(bool vertical, double value) const {
    std::vector<int> out;
    for (int i = 0; i < (int)zones.size(); ++i) {
        const NRect& b = zones[i].bounds;
        double a = vertical ? b.x : b.y, e = vertical ? b.x + b.w : b.y + b.h;
        if (Near(a, value) || Near(e, value)) out.push_back(i);
    }
    return out;
}

double MonitorLayout::MoveRuler(bool vertical, double from, double to) {
    auto& rs = vertical ? vRulers : hRulers;
    for (size_t i = 0; i < rs.size(); ++i) {
        if (!Near(rs[i].pos, from)) continue;
        double lo = i > 0 ? rs[i - 1].pos : 0, hi = i + 1 < rs.size() ? rs[i + 1].pos : 1;
        to = std::clamp(to, lo + kMinZone, hi - kMinZone);
        rs[i].pos = to;
        Rebuild();
        return to;
    }
    return from;
}

bool MonitorLayout::CanPlace(bool vertical, double pos, double ignore) const {
    if (pos < kMinZone - kEps || pos > 1 - kMinZone + kEps) return false;
    for (const auto& r : vertical ? vRulers : hRulers)
        if (!Near(r.pos, ignore) && std::abs(r.pos - pos) < kMinZone - kEps) return false;
    return true;
}

bool MonitorLayout::AddRuler(bool vertical, double pos) {
    if (!CanPlace(vertical, pos)) return false;
    (vertical ? vRulers : hRulers).push_back({ nextRulerId++, pos });
    Rebuild();
    return true;
}

std::vector<std::wstring> MonitorLayout::RemoveRuler(bool vertical, double value) {
    auto& rs = vertical ? vRulers : hRulers;
    auto it = std::find_if(rs.begin(), rs.end(), [&](const Ruler& r) { return Near(r.pos, value); });
    if (it == rs.end()) return {};
    std::map<uint64_t, std::wstring> before;
    for (const auto& z : zones) before[z.id] = z.name;
    rs.erase(it);
    Rebuild();

    std::vector<std::wstring> lost;
    for (auto k = hotkeys.begin(); k != hotkeys.end();) {
        if (FindZone(k->first) >= 0) { ++k; continue; }
        if (!k->second.Empty() && before.count(k->first)) lost.push_back(before[k->first]);
        k = hotkeys.erase(k);
    }
    std::erase_if(hidden, [&](uint64_t id) { return FindZone(id) < 0; });
    Rebuild();   // a dropped key may free up a default
    return lost;
}

int MonitorLayout::FindZone(uint64_t zid) const {
    for (int i = 0; i < (int)zones.size(); ++i)
        if (zones[i].id == zid) return i;
    return -1;
}

void MonitorLayout::SetHotkey(int zone, const Hotkey& hk) {
    if (zone < 0 || zone >= (int)zones.size()) return;
    if (!hk.Empty())   // one zone per combo per monitor
        for (int i = 0; i < (int)zones.size(); ++i)
            if (i != zone && zones[i].hotkey == hk) hotkeys[zones[i].id] = {};
    hotkeys[zones[zone].id] = hk;
    Rebuild();
}

void MonitorLayout::ToggleHidden(int zone) {
    if (zone < 0 || zone >= (int)zones.size()) return;
    uint64_t zid = zones[zone].id;
    if (!hidden.erase(zid)) hidden.insert(zid);
    Rebuild();
}

MonitorLayout DefaultLayout(const Rect& workArea, const std::wstring& monitorId) {
    MonitorLayout m;
    m.id = monitorId;
    m.workArea = workArea;
    m.vRulers = { { 2, 0.5 } };
    m.hRulers = { { 3, 0.5 } };
    m.nextRulerId = 4;
    m.Rebuild();
    return m;
}

// ---------- layouts ----------

MonitorLayout Config::Build(int layout, const std::wstring& monitorId, const Rect& workArea) const {
    MonitorLayout m = DefaultLayout(workArea, monitorId);
    if (layout >= 0 && layout < (int)layouts.size()) {
        auto it = layouts[layout].find(monitorId);
        if (it != layouts[layout].end()) {
            const SavedMonitor& s = it->second;
            m.vRulers = s.v;
            m.hRulers = s.h;
            m.nextRulerId = s.nextRulerId;
            m.hotkeys = s.hotkeys;
            m.hidden = s.hidden;
            m.Rebuild();
        }
    }
    return m;
}

void Config::Store(int layout, const MonitorLayout& m) {
    if (layout < 0 || layout >= (int)layouts.size()) return;
    layouts[layout][m.id] = { m.vRulers, m.hRulers, m.nextRulerId, m.hotkeys, m.hidden };
}

int Config::AddLayout() {
    layouts.push_back({});
    return int(layouts.size()) - 1;
}

void Config::RemoveLayout(int index) {
    if (layouts.size() <= 1 || index < 0 || index >= (int)layouts.size()) return;
    layouts.erase(layouts.begin() + index);
    if (active > index) --active;
    active = std::clamp(active, 0, int(layouts.size()) - 1);
}

// ---------- save / load ----------

std::wstring Serialize(const Config& c) {
    std::wostringstream o;
    o.precision(10);
    o << L"version 3\n";
    o << L"active " << c.active << L"\n";
    for (const auto& layout : c.layouts) {
        o << L"[layout]\n";
        for (const auto& [id, m] : layout) {
            o << L"[monitor " << id << L"]\n";
            o << L"next " << m.nextRulerId << L"\n";
            for (const auto& r : m.v) o << L"v " << r.id << L' ' << r.pos << L'\n';
            for (const auto& r : m.h) o << L"h " << r.id << L' ' << r.pos << L'\n';
            for (const auto& [z, hk] : m.hotkeys)
                o << L"key " << std::hex << z << std::dec << L' ' << hk.mods << L' ' << hk.vk << L'\n';
            for (uint64_t z : m.hidden) o << L"hide " << std::hex << z << std::dec << L'\n';
        }
        o << L'\n';
    }
    return o.str();
}

namespace {
// Version 1/2 files: a list of zones per monitor. Turned into rulers + per-zone keys in layout 1.
Config ParseLegacy(const std::wstring& text) {
    struct Old { NRect b; Hotkey hk; std::wstring name; };
    std::map<std::wstring, std::vector<Old>> saved;
    std::vector<Old>* cur = nullptr;
    std::wistringstream in(text);
    std::wstring line;
    bool versioned = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (line.rfind(L"version ", 0) == 0) { versioned = true; continue; }
        if (line.rfind(L"[monitor ", 0) == 0 && line.back() == L']') {
            cur = &saved[line.substr(9, line.size() - 10)];
        } else if (cur && line.rfind(L"zone ", 0) == 0) {
            std::wistringstream ls(line.substr(5));
            Old z;
            ls >> z.b.x >> z.b.y >> z.b.w >> z.b.h >> z.hk.mods >> z.hk.vk;
            if (!ls) continue;
            std::getline(ls >> std::ws, z.name);
            if (z.name.rfind(L"max ", 0) == 0) z.name.erase(0, 4);
            cur->push_back(z);
        }
    }

    // The keys those versions used by default (letters around S), and older defaults before them.
    static const std::pair<const wchar_t*, int> letters[] = {
        { L"Top-left", 'Q' }, { L"Top-right", 'E' }, { L"Bottom-left", 'Z' }, { L"Bottom-right", 'C' },
        { L"Left half", 'A' }, { L"Right half", 'D' }, { L"Top half", 'W' }, { L"Bottom half", 'S' },
        { L"Fullscreen", 'X' } };
    static const std::pair<const wchar_t*, int> oldKeys[] = {
        { L"Top-left", 0x67 }, { L"Top-right", 0x69 }, { L"Bottom-left", 0x61 }, { L"Bottom-right", 0x63 },
        { L"Left half", 0x64 }, { L"Right half", 0x66 }, { L"Top half", 0x68 }, { L"Bottom half", 0x62 },
        { L"Fullscreen", 0x65 }, { L"Left half", 'L' }, { L"Right half", 'R' }, { L"Bottom half", 'B' } };
    auto letterFor = [&](const std::wstring& name) -> Hotkey {
        for (const auto& [n, vk] : letters) if (name == n) return { vk, 0 };
        return {};
    };

    Config c;
    for (auto& [id, zones] : saved) {
        if (zones.empty()) continue;
        MonitorLayout m;
        m.id = id;
        auto addRuler = [&](std::vector<Ruler>& rs, double v) {
            if (v <= kEps || v >= 1 - kEps) return;
            for (const auto& r : rs) if (Near(r.pos, v)) return;
            rs.push_back({ m.nextRulerId++, v });
        };
        std::vector<double> xs, ys;
        for (const auto& z : zones) { xs.push_back(z.b.x); xs.push_back(z.b.x + z.b.w); ys.push_back(z.b.y); ys.push_back(z.b.y + z.b.h); }
        std::sort(xs.begin(), xs.end());
        std::sort(ys.begin(), ys.end());
        for (double x : xs) addRuler(m.vRulers, x);
        for (double y : ys) addRuler(m.hRulers, y);
        m.Rebuild();
        for (const auto& g : m.zones) {
            const Old* match = nullptr;
            for (const auto& z : zones)
                if (Near(z.b.x, g.bounds.x) && Near(z.b.y, g.bounds.y) && Near(z.b.w, g.bounds.w) && Near(z.b.h, g.bounds.h))
                    match = &z;
            Hotkey hk = match ? match->hk : letterFor(g.name);   // zones the old file didn't have get the old default
            if (match && !versioned)   // still on an even older default: move to the letters
                for (const auto& [n, vk] : oldKeys)
                    if (match->name == n && match->hk == Hotkey{ vk, 0 }) hk = letterFor(n);
            if (match || !hk.Empty()) m.hotkeys[g.id] = hk;
        }
        c.Store(0, m);
    }
    return c;
}
}

Config Parse(const std::wstring& text) {
    if (text.rfind(L"version 3", 0) != 0) return ParseLegacy(text);
    Config c;
    c.layouts.clear();
    SavedMonitor* cur = nullptr;
    std::wistringstream in(text);
    std::wstring line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        std::wistringstream ls(line);
        std::wstring word;
        ls >> word;
        if (word == L"active") ls >> c.active;
        else if (word == L"[layout]") { c.layouts.push_back({}); cur = nullptr; }
        else if (line.rfind(L"[monitor ", 0) == 0 && line.back() == L']' && !c.layouts.empty())
            cur = &c.layouts.back()[line.substr(9, line.size() - 10)];
        else if (!cur) continue;
        else if (word == L"next") ls >> cur->nextRulerId;
        else if (word == L"v" || word == L"h") {
            Ruler r;
            ls >> r.id >> r.pos;
            if (ls && r.id >= 2 && r.pos > 0 && r.pos < 1) (word == L"v" ? cur->v : cur->h).push_back(r);
        } else if (word == L"key") {
            uint64_t z = 0;
            Hotkey hk;
            ls >> std::hex >> z >> std::dec >> hk.mods >> hk.vk;
            if (ls) cur->hotkeys[z] = hk;
        } else if (word == L"hide") {
            uint64_t z = 0;
            ls >> std::hex >> z;
            if (ls) cur->hidden.insert(z);
        }
    }
    if (c.layouts.empty()) c.layouts.push_back({});
    for (auto& layout : c.layouts)
        for (auto& [id, m] : layout) {
            SortRulers(m.v);
            SortRulers(m.h);
            for (const auto& r : m.v) m.nextRulerId = std::max(m.nextRulerId, r.id + 1);
            for (const auto& r : m.h) m.nextRulerId = std::max(m.nextRulerId, r.id + 1);
        }
    c.active = std::clamp(c.active, 0, int(c.layouts.size()) - 1);
    return c;
}

} // namespace wt
