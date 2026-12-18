// Tiny self-contained tests for the pure C++ core. Build: tests\build.cmd
#include "../src/core/SnapEngine.h"
#include "../src/core/PositionCache.h"
#include <cmath>
#include <cstdio>

using namespace wt;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

int main() {
    std::vector<MonitorLayout> mons = { DefaultLayout({0, 0, 1920, 1040}), DefaultLayout({1920, 0, 3840, 1040}) };
    SnapEngine e(mons);

    CHECK(mons[0].zones.size() == 9);
    CHECK(mons[0].zones[8].maximize);
    CHECK(mons[0].VerticalLines() == (std::vector<int>{0, 960, 1920}));
    CHECK(e.MonitorAt(2500, 10) == 1);

    // Drop on top-left quarter rhombus (center 480,260) => fill zone.
    Rect w{100, 100, 500, 400};
    auto r = e.Evaluate(w, w, 485, 262);
    CHECK(r.kind == SnapKind::FillZone);
    CHECK((r.target == Rect{0, 0, 960, 520}));

    // Left-half rhombus (center 480,520).
    r = e.Evaluate(w, w, 480, 520);
    CHECK(r.kind == SnapKind::FillZone && mons[0].zones[r.zone].name == L"Left half");

    // Second monitor, top-half rhombus (center 2880,260).
    r = e.Evaluate(w, w, 2880, 260);
    CHECK(r.kind == SnapKind::FillZone && (r.target == Rect{1920, 0, 3840, 520}));

    // Move with right edge 10px from middle line => shifts so right == 960.
    Rect s{550, 600, 950, 800};
    r = e.Evaluate(s, s, 700, 700);
    CHECK(r.kind == SnapKind::Edges && r.lineX == 960);
    CHECK((r.target == Rect{560, 600, 960, 800}));

    // Far from everything => nothing.
    Rect f{300, 700, 600, 900};
    r = e.Evaluate(f, f, 400, 750);
    CHECK(r.kind == SnapKind::None);

    // Resize dragging the bottom edge near 520 => only bottom snaps.
    Rect st{100, 100, 400, 300}, cur{100, 100, 400, 510};
    r = e.Evaluate(st, cur, 250, 510);
    CHECK(r.kind == SnapKind::Edges && r.lineY == 520 && !r.lineX);
    CHECK((r.target == Rect{100, 100, 400, 520}));

    // Resize must not fill a zone even with cursor on a rhombus.
    r = e.Evaluate(st, Rect{100, 100, 480, 260}, 480, 260);
    CHECK(r.kind != SnapKind::FillZone);

    auto byName = [](const MonitorLayout& m, const wchar_t* n) {
        for (const auto& z : m.zones) if (z.name == n) return z;
        return Zone{};
    };

    // Rulers: one vertical + one horizontal in the middle -> 3 x 3 zones.
    MonitorLayout m = DefaultLayout({0, 0, 1000, 1000}, L"\\\\.\\DISPLAY1");
    CHECK(m.Rulers(true).size() == 1 && m.Rulers(false).size() == 1);
    CHECK(m.ZonesOnRuler(true, 0.5).size() == 6);   // 4 quarters + left/right halves
    CHECK((byName(m, L"Top-left").hotkey == Hotkey{'Q', 0}));
    CHECK((byName(m, L"Fullscreen").hotkey == Hotkey{'X', 0}));
    CHECK((byName(m, L"Bottom half").hotkey == Hotkey{'S', 0}));
    const uint64_t tl = byName(m, L"Top-left").id;

    // Move the vertical ruler to 0.3: left zones shrink, right zones grow, top/bottom halves untouched.
    CHECK(m.MoveRuler(true, 0.5, 0.3) == 0.3);
    CHECK((m.ZoneRect(byName(m, L"Top-left")) == Rect{0, 0, 300, 500}));
    CHECK((m.ZoneRect(byName(m, L"Right half")) == Rect{300, 0, 1000, 1000}));
    CHECK((m.ZoneRect(byName(m, L"Top half")) == Rect{0, 0, 1000, 500}));
    CHECK(byName(m, L"Top-left").id == tl);   // ids survive moves
    // Clamped: can't squash zones below 5%.
    CHECK(std::abs(m.MoveRuler(true, 0.3, -1.0) - 0.05) < 1e-9);
    m.MoveRuler(true, 0.05, 0.5);

    // A second vertical ruler: spans are neighbour gaps + full -> 4 x 3 = 12 zones.
    CHECK(!m.AddRuler(true, 0.52));            // too close to the first
    CHECK(m.AddRuler(true, 0.75));
    CHECK(m.zones.size() == 12);
    CHECK(byName(m, L"Top-left").id == tl);
    CHECK(byName(m, L"Top-right").bounds.x == 0.75);
    CHECK(byName(m, L"Column 2").bounds.x == 0.5 && byName(m, L"Column 2").hotkey.Empty());
    // Custom key: set on a zone, survives a ruler move, is dropped when its ruler goes.
    int col2 = m.FindZone(byName(m, L"Top \x00B7 Column 2").id);
    CHECK(col2 >= 0);
    m.SetHotkey(col2, {'K', ModCtrl});
    m.MoveRuler(true, 0.75, 0.8);
    CHECK((byName(m, L"Top \x00B7 Column 2").hotkey == Hotkey{'K', ModCtrl}));
    // A combo moves: giving it to another zone takes it off the first.
    m.SetHotkey(m.FindZone(tl), {'K', ModCtrl});
    CHECK(byName(m, L"Top \x00B7 Column 2").hotkey.Empty());
    CHECK((byName(m, L"Top-left").hotkey == Hotkey{'K', ModCtrl}));
    m.SetHotkey(m.FindZone(byName(m, L"Top \x00B7 Column 2").id), {'J', ModCtrl});
    auto lost = m.RemoveRuler(true, 0.8);
    CHECK(lost.size() == 1 && m.zones.size() == 9);   // 3 x 3 again
    CHECK(m.hotkeys.size() == 1);   // only Top-left's K is left
    CHECK((byName(m, L"Top-left").hotkey == Hotkey{'K', ModCtrl}));
    CHECK(byName(m, L"Top-left").id == tl);

    // 2 + 2 rulers = 16 zones; a zone that isn't between neighbours any more is gone (and so is its key).
    CHECK(m.AddRuler(true, 0.75) && m.AddRuler(false, 0.25));
    CHECK(m.zones.size() == 16 && m.FindZone(tl) < 0);
    m.RemoveRuler(false, 0.25);
    m.RemoveRuler(true, 0.75);
    m.SetHotkey(m.FindZone(tl), {'K', ModCtrl});
    m.AddRuler(true, 0.75);

    // Hide toggle: keyed by zone id, keeps the hotkey.
    int tli = m.FindZone(tl);
    m.ToggleHidden(tli);
    CHECK(m.zones[tli].hidden && !m.zones[tli].hotkey.Empty());
    m.ToggleHidden(tli);
    CHECK(!m.zones[tli].hidden);

    // Config: layouts are global, each keeps rulers per monitor; unknown monitors get the 2x2 split.
    Config cfg;
    m.ToggleHidden(tli);
    cfg.Store(0, m);
    int l2 = cfg.AddLayout();
    MonitorLayout fresh = cfg.Build(l2, m.id, m.workArea);
    CHECK(fresh.zones.size() == 9 && fresh.hotkeys.empty());
    fresh.MoveRuler(false, 0.5, 0.6);
    cfg.Store(l2, fresh);
    cfg.active = 1;
    Config back2 = Parse(Serialize(cfg));
    CHECK(back2.active == 1 && back2.layouts.size() == 2);
    CHECK(back2.layouts == cfg.layouts);
    MonitorLayout re = back2.Build(0, m.id, m.workArea);
    CHECK(re.zones.size() == 12 && re.zones[re.FindZone(tl)].hidden);
    CHECK((re.zones[re.FindZone(tl)].hotkey == Hotkey{'K', ModCtrl}));
    CHECK(back2.Build(0, L"other", {0, 0, 10, 10}).zones.size() == 9);
    back2.RemoveLayout(0);
    CHECK(back2.layouts.size() == 1 && back2.active == 0);
    back2.RemoveLayout(0);   // the last one stays
    CHECK(back2.layouts.size() == 1);

    // Migration: a version 2 file (Ash's own) becomes rulers + the same keys in layout 1.
    Config mig = Parse(L"version 2\n[monitor A]\n"
        L"zone 0 0 0.7558139535 0.5 0 81 Top-left\nzone 0.7558139535 0 0.2441860465 0.5 0 69 Top-right\n"
        L"zone 0 0.5 0.7558139535 0.5 0 90 Bottom-left\nzone 0.7558139535 0.5 0.2441860465 0.5 0 67 Bottom-right\n"
        L"zone 0 0 0.7558139535 1 0 65 Left half\nzone 0.7558139535 0 0.2441860465 1 0 68 Right half\n"
        L"zone 0 0 1 0.5 0 87 Top half\nzone 0 0.5 1 0.5 0 83 Bottom half\nzone 0 0 1 1 0 88 max Fullscreen\n");
    MonitorLayout ma = mig.Build(0, L"A", {0, 0, 1000, 1000});
    CHECK(ma.zones.size() == 9 && ma.Rulers(true).size() == 1 && std::abs(ma.Rulers(true)[0] - 0.7558139535) < 1e-9);
    CHECK((byName(ma, L"Top-left").hotkey == Hotkey{'Q', 0}));
    CHECK((byName(ma, L"Fullscreen").hotkey == Hotkey{'X', 0}) && byName(ma, L"Fullscreen").maximize);
    CHECK((byName(ma, L"Bottom half").hotkey == Hotkey{'S', 0}));
    // Unversioned files: old numpad defaults move to the letters, custom keys stay, missing zones get letters.
    Config old = Parse(L"[monitor A]\nzone 0 0 0.5 1 0 100 Left half\nzone 0.5 0 0.5 1 0 101 Right half\n");
    MonitorLayout mo = old.Build(0, L"A", {0, 0, 1000, 1000});
    CHECK((byName(mo, L"Left half").hotkey == Hotkey{'A', 0}));
    CHECK((byName(mo, L"Right half").hotkey == Hotkey{101, 0}));
    CHECK((byName(mo, L"Fullscreen").hotkey == Hotkey{'X', 0}));
    // Versioned files keep every key as saved.
    Config v2 = Parse(L"version 2\n[monitor A]\nzone 0 0 0.5 1 0 100 Left half\n");
    CHECK((byName(v2.Build(0, L"A", {0, 0, 1000, 1000}), L"Left half").hotkey == Hotkey{100, 0}));
    CHECK(Parse(L"").layouts.size() == 1);

    // Icons that would overlap get spread around their average spot.
    MonitorLayout ov = DefaultLayout({0, 0, 1000, 1000});
    ov.MoveRuler(true, 0.5, 0.25);
    ov.AddRuler(true, 0.75);                     // "Column 2" now shares the centre with Fullscreen
    auto ic = IconCenters(ov, 36, false);
    for (size_t i = 0; i < ic.size(); ++i)
        for (size_t j = i + 1; j < ic.size(); ++j)
            CHECK(std::abs(ic[i].x - ic[j].x) >= 2 * 36 + 70 || std::abs(ic[i].y - ic[j].y) >= 2 * 36 + 12);
    {   // exact overlap goes side by side, same height
        int col2 = -1, full = -1;
        for (int i = 0; i < (int)ov.zones.size(); ++i) { if (ov.zones[i].name == L"Column 2") col2 = i; if (ov.zones[i].maximize) full = i; }
        CHECK(col2 >= 0 && full >= 0 && ic[col2].y == ic[full].y && ic[col2].x != ic[full].x);
    }
    {   // vertical neighbours stack: a short screen puts Top half / Fullscreen / Bottom half close in y
        MonitorLayout sh = DefaultLayout({0, 0, 1000, 200});
        auto s2 = IconCenters(sh, 36, false);
        for (size_t i = 0; i < s2.size(); ++i)
            for (size_t j = i + 1; j < s2.size(); ++j)
                CHECK(std::abs(s2[i].x - s2[j].x) >= 2 * 36 + 70 || std::abs(s2[i].y - s2[j].y) >= 2 * 36 + 12);
    }
    auto plain = IconCenters(DefaultLayout({0, 0, 1000, 1000}), 36, false);
    CHECK(plain[0].x == 250 && plain[0].y == 250);   // no overlap: icons stay at the zone centre

    // Position cache roundtrip, paths with spaces, maximized flag, zone id.
    PositionCache pc;
    pc[L"c:\\program files\\app\\a.exe"] = { {10, 20, 810, 620}, false, L"\\\\.\\DISPLAY1", 0x1234 };
    pc[L"c:\\b.exe"] = { {0, 0, 100, 100}, true, L"\\\\.\\DISPLAY2", 0 };
    PositionCache back = ParseCache(SerializeCache(pc));
    CHECK(back == pc);
    CHECK(ParseCache(L"garbage\n1 0 0 0 0 0\tx\ty\n").empty());   // zero-size rects are dropped

    // Refill: a window a few px off the top-left quarter snaps; 30+ px off on one edge doesn't.
    MonitorLayout rm = DefaultLayout({0, 0, 1920, 1040});
    int rz = RefillZone(rm, {5, 3, 950, 510});
    CHECK(rz >= 0 && rm.zones[rz].name == L"Top-left");
    CHECK(RefillZone(rm, {5, 3, 925, 510}) < 0);           // right edge 35 px off
    CHECK(RefillZone(rm, {2, 2, 1918, 1038}) < 0);         // fullscreen zone never refills
    rm.zones[0].hidden = true;
    CHECK(RefillZone(rm, {5, 3, 950, 510}) < 0);           // hidden zones don't either

    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures;
}
