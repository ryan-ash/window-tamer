// Tiny self-contained tests for the pure C++ core. Build: tests\build.cmd
#include "../src/core/SnapEngine.h"
#include <cstdio>

using namespace wt;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

int main() {
    std::vector<MonitorLayout> mons = { DefaultLayout({0, 0, 1920, 1040}), DefaultLayout({1920, 0, 3840, 1040}) };
    SnapEngine e(mons);

    CHECK(mons[0].zones.size() == 8);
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

    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures;
}
