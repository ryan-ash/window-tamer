// Pure C++ (no Win32): where each app's first window was when the app last closed.
#pragma once
#include "Layout.h"
#include <cstdint>
#include <map>

namespace wt {

struct CachedPos {
    Rect normal;                 // rcNormalPosition (workspace coords), the size it restores to
    bool maximized = false;
    std::wstring monitor;        // device name the window was on
    uint64_t zone = 0;           // zone id it filled (0 = none), re-resolved on restore
    bool operator==(const CachedPos&) const = default;
};

// Key = lower-case exe path.
using PositionCache = std::map<std::wstring, CachedPos>;

// One line per app: <maximized> <l> <t> <r> <b> <zone hex>\t<monitor>\t<exe path>
std::wstring SerializeCache(const PositionCache& c);
PositionCache ParseCache(const std::wstring& text);

// A zone the window almost fills: every edge within `tol` px of the zone's edge. -1 if none.
// Fullscreen (maximize) and hidden zones are skipped; the closest match wins.
int RefillZone(const MonitorLayout& m, const Rect& frame, int tol = 30);

} // namespace wt
