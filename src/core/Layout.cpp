#include "Layout.h"
#include <algorithm>
#include <cmath>

namespace wt {

Rect MonitorLayout::ZoneRect(const Zone& z) const {
    const double w = workArea.Width(), h = workArea.Height();
    Rect r;
    r.left   = workArea.left + (int)std::lround(z.bounds.x * w);
    r.top    = workArea.top  + (int)std::lround(z.bounds.y * h);
    r.right  = workArea.left + (int)std::lround((z.bounds.x + z.bounds.w) * w);
    r.bottom = workArea.top  + (int)std::lround((z.bounds.y + z.bounds.h) * h);
    return r;
}

static std::vector<int> Unique(std::vector<int> v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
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

MonitorLayout DefaultLayout(const Rect& workArea) {
    constexpr int NUM1 = 0x61, NUM2 = 0x62, NUM3 = 0x63, NUM4 = 0x64,
                  NUM6 = 0x66, NUM7 = 0x67, NUM8 = 0x68, NUM9 = 0x69;
    MonitorLayout m;
    m.workArea = workArea;
    m.zones = {
        { L"Top-left",     {0.0, 0.0, 0.5, 0.5}, NUM7 },
        { L"Top-right",    {0.5, 0.0, 0.5, 0.5}, NUM9 },
        { L"Bottom-left",  {0.0, 0.5, 0.5, 0.5}, NUM1 },
        { L"Bottom-right", {0.5, 0.5, 0.5, 0.5}, NUM3 },
        { L"Left half",    {0.0, 0.0, 0.5, 1.0}, NUM4 },
        { L"Right half",   {0.5, 0.0, 0.5, 1.0}, NUM6 },
        { L"Top half",     {0.0, 0.0, 1.0, 0.5}, NUM8 },
        { L"Bottom half",  {0.0, 0.5, 1.0, 0.5}, NUM2 },
    };
    return m;
}

} // namespace wt
