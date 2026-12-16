#include "Layout.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

namespace wt {

namespace {
constexpr double kEps = 1e-6;
constexpr double kMinZone = 0.05;   // a ruler can't get closer than 5% to its neighbours
bool Near(double a, double b) { return std::abs(a - b) < kEps; }

std::vector<int> Unique(std::vector<int> v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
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
    auto add = [&](double v) {
        if (v <= kEps || v >= 1 - kEps) return;
        for (double o : out) if (Near(o, v)) return;
        out.push_back(v);
    };
    for (auto& z : zones) {
        if (vertical) { add(z.bounds.x); add(z.bounds.x + z.bounds.w); }
        else          { add(z.bounds.y); add(z.bounds.y + z.bounds.h); }
    }
    std::sort(out.begin(), out.end());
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
    // Clamp between the nearest other edges of the zones touching this ruler.
    double lo = 0, hi = 1;
    for (int i : ZonesOnRuler(vertical, from)) {
        const NRect& b = zones[i].bounds;
        double a = vertical ? b.x : b.y, e = vertical ? b.x + b.w : b.y + b.h;
        if (Near(e, from)) lo = std::max(lo, a);   // zone on the low side
        if (Near(a, from)) hi = std::min(hi, e);   // zone on the high side
    }
    to = std::clamp(to, lo + kMinZone, hi - kMinZone);

    for (auto& z : zones) {
        NRect& b = z.bounds;
        double& pos = vertical ? b.x : b.y;
        double& len = vertical ? b.w : b.h;
        if (Near(pos + len, from)) len = to - pos;          // edge on the far side
        else if (Near(pos, from)) { len += pos - to; pos = to; }  // edge on the near side
    }
    return to;
}

MonitorLayout DefaultLayout(const Rect& workArea, const std::wstring& id) {
    // Letters around S on the keyboard: Q W E / A S D / Z X C S = bottom, X = middle (fullscreen).
    MonitorLayout m;
    m.id = id;
    m.workArea = workArea;
    m.zones = {
        { L"Top-left",     {0.0, 0.0, 0.5, 0.5}, {'Q'} },
        { L"Top-right",    {0.5, 0.0, 0.5, 0.5}, {'E'} },
        { L"Bottom-left",  {0.0, 0.5, 0.5, 0.5}, {'Z'} },
        { L"Bottom-right", {0.5, 0.5, 0.5, 0.5}, {'C'} },
        { L"Left half",    {0.0, 0.0, 0.5, 1.0}, {'A'} },
        { L"Right half",   {0.5, 0.0, 0.5, 1.0}, {'D'} },
        { L"Top half",     {0.0, 0.0, 1.0, 0.5}, {'W'} },
        { L"Bottom half",  {0.0, 0.5, 1.0, 0.5}, {'S'} },
        { L"Fullscreen",   {0.0, 0.0, 1.0, 1.0}, {'X'}, true },
    };
    return m;
}

std::wstring Serialize(const std::vector<MonitorLayout>& layouts) {
    std::wostringstream o;
    o.precision(10);
    o << L"version 2\n";   // keys are user-set from here on: no default-key migration
    for (auto& m : layouts) {
        o << L"[monitor " << m.id << L"]\n";
        for (auto& z : m.zones)
            o << L"zone " << z.bounds.x << L' ' << z.bounds.y << L' ' << z.bounds.w << L' ' << z.bounds.h
              << L' ' << z.hotkey.mods << L' ' << z.hotkey.vk << (z.maximize ? L" max " : L" ") << z.name << L'\n';
        o << L'\n';
    }
    return o.str();
}

void ApplySaved(std::vector<MonitorLayout>& layouts, const std::wstring& text) {
    std::map<std::wstring, std::vector<Zone>> saved;
    std::vector<Zone>* cur = nullptr;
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
            Zone z;
            ls >> z.bounds.x >> z.bounds.y >> z.bounds.w >> z.bounds.h >> z.hotkey.mods >> z.hotkey.vk;
            if (!ls) continue;
            std::getline(ls >> std::ws, z.name);
            if (z.name.rfind(L"max ", 0) == 0) { z.maximize = true; z.name.erase(0, 4); }
            cur->push_back(z);
        }
    }
    for (auto& m : layouts) {
        auto it = saved.find(m.id);
        if (it == saved.end() || it->second.empty()) continue;
        bool hadFullscreen = false;
        for (auto& z : it->second) hadFullscreen |= z.maximize;
        std::vector<Zone> zones = it->second;
        if (!hadFullscreen)   // files saved before the fullscreen zone existed
            for (auto& z : m.zones) if (z.maximize) zones.push_back(z);
        // Zones still on old defaults (numpad, or the first letter set) move to the new letter defaults.
        static const std::pair<const wchar_t*, int> oldKeys[] = {
            { L"Top-left", 0x67 }, { L"Top-right", 0x69 }, { L"Bottom-left", 0x61 }, { L"Bottom-right", 0x63 },
            { L"Left half", 0x64 }, { L"Right half", 0x66 }, { L"Top half", 0x68 }, { L"Bottom half", 0x62 },
            { L"Fullscreen", 0x65 },
            { L"Left half", 'L' }, { L"Right half", 'R' }, { L"Bottom half", 'B' } };   // short-lived letter set
        for (auto& z : zones)
            if (!versioned)
            for (const auto& [name, vk] : oldKeys)
                if (z.name == name && z.hotkey == Hotkey{ vk, 0 })
                    for (const auto& d : m.zones)
                        if (d.name == name) z.hotkey = d.hotkey;
        m.zones = zones;
    }
}

} // namespace wt
