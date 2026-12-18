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

    // Rulers: one vertical + one horizontal in the middle.
    MonitorLayout m = DefaultLayout({0, 0, 1000, 1000}, L"\\\\.\\DISPLAY1");
    CHECK(m.Rulers(true).size() == 1 && m.Rulers(false).size() == 1);
    CHECK(m.ZonesOnRuler(true, 0.5).size() == 6);   // 4 quarters + left/right halves

    // Move the vertical ruler to 0.3: left zones shrink, right zones grow, top/bottom halves untouched.
    CHECK(m.MoveRuler(true, 0.5, 0.3) == 0.3);
    CHECK((m.ZoneRect(m.zones[0]) == Rect{0, 0, 300, 500}));     // top-left
    CHECK((m.ZoneRect(m.zones[5]) == Rect{300, 0, 1000, 1000})); // right half
    CHECK((m.ZoneRect(m.zones[6]) == Rect{0, 0, 1000, 500}));    // top half
    // Clamped: can't squash zones below 5%.
    CHECK(std::abs(m.MoveRuler(true, 0.3, -1.0) - 0.05) < 1e-9);

    // Save / load roundtrip with a custom hotkey.
    m.zones[0].hotkey = {0x41, ModCtrl | ModShift};
    std::vector<MonitorLayout> saved = {m};
    std::vector<MonitorLayout> loaded = {DefaultLayout({0, 0, 1000, 1000}, L"\\\\.\\DISPLAY1"),
                                         DefaultLayout({1000, 0, 2000, 1000}, L"\\\\.\\DISPLAY2")};
    ApplySaved(loaded, Serialize(saved));
    CHECK(loaded[0].zones[0].hotkey == (Hotkey{0x41, ModCtrl | ModShift}));
    CHECK(loaded[0].zones[0].name == L"Top-left");
    CHECK(std::abs(loaded[0].zones[0].bounds.w - 0.05) < 1e-9);
    CHECK(loaded[1].zones[0].bounds.w == 0.5);   // unknown monitor keeps defaults
    CHECK(loaded[0].zones.back().maximize && loaded[0].zones.back().name == L"Fullscreen");

    // Old files without the fullscreen zone get it added.
    std::vector<MonitorLayout> old = {DefaultLayout({0, 0, 1000, 1000}, L"A")};
    ApplySaved(old, L"[monitor A]\nzone 0 0 0.5 1 0 100 Left half\n");
    CHECK(old[0].zones.size() == 2 && old[0].zones[1].maximize);
    // ...and old numpad defaults (Num 4 = 100) move to the letter defaults; custom keys stay.
    CHECK(old[0].zones[0].hotkey == (Hotkey{'A', 0}));
    CHECK(old[0].zones[1].hotkey == (Hotkey{'X', 0}));
    std::vector<MonitorLayout> custom = {DefaultLayout({0, 0, 1000, 1000}, L"A")};
    ApplySaved(custom, L"[monitor A]\nzone 0 0 0.5 1 0 101 Left half\n");
    CHECK(custom[0].zones[0].hotkey == (Hotkey{101, 0}));
    // Files we wrote (versioned) keep every key as saved, even an old default.
    std::vector<MonitorLayout> v2 = {DefaultLayout({0, 0, 1000, 1000}, L"A")};
    ApplySaved(v2, L"version 2\n[monitor A]\nzone 0 0 0.5 1 0 100 Left half\n");
    CHECK(v2[0].zones[0].hotkey == (Hotkey{100, 0}));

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
