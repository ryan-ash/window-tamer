// Port of tests/core_tests.cpp, plus ruler snapping. Run: dotnet run --project net/WindowTamer.Core.Tests
using System.Runtime.CompilerServices;
using WindowTamer.Core;

int failures = 0;
void CHECK(bool c, [CallerLineNumber] int line = 0, [CallerArgumentExpression(nameof(c))] string expr = "")
{
    if (!c) { Console.WriteLine($"FAIL line {line}: {expr}"); ++failures; }
}
Zone ByName(MonitorLayout m, string n) => m.Zones.FirstOrDefault(z => z.Name == n) ?? new Zone();
Rect R(int l, int t, int r, int b) => new(l, t, r, b);

var mons = new List<MonitorLayout> { MonitorLayout.Default(R(0, 0, 1920, 1040)), MonitorLayout.Default(R(1920, 0, 3840, 1040)) };
var e = new SnapEngine(mons);

CHECK(mons[0].Zones.Count == 9);
CHECK(mons[0].Zones[8].Maximize);
CHECK(mons[0].VerticalLines().SequenceEqual(new[] { 0, 960, 1920 }));
CHECK(e.MonitorAt(2500, 10) == 1);

var w = R(100, 100, 500, 400);
var r = e.Evaluate(w, w, 485, 262);
CHECK(r.Kind == SnapKind.FillZone);
CHECK(r.Target == R(0, 0, 960, 520));
r = e.Evaluate(w, w, 480, 520);
CHECK(r.Kind == SnapKind.FillZone && mons[0].Zones[r.Zone].Name == "Left half");
r = e.Evaluate(w, w, 2880, 260);
CHECK(r.Kind == SnapKind.FillZone && r.Target == R(1920, 0, 3840, 520));

var s = R(550, 600, 950, 800);
r = e.Evaluate(s, s, 700, 700);
CHECK(r.Kind == SnapKind.Edges && r.LineX == 960);
CHECK(r.Target == R(560, 600, 960, 800));

var f = R(300, 700, 600, 900);
r = e.Evaluate(f, f, 400, 750);
CHECK(r.Kind == SnapKind.None);

Rect st = R(100, 100, 400, 300), cur = R(100, 100, 400, 510);
r = e.Evaluate(st, cur, 250, 510);
CHECK(r.Kind == SnapKind.Edges && r.LineY == 520 && r.LineX == null);
CHECK(r.Target == R(100, 100, 400, 520));
r = e.Evaluate(st, R(100, 100, 480, 260), 480, 260);
CHECK(r.Kind != SnapKind.FillZone);

var m = MonitorLayout.Default(R(0, 0, 1000, 1000), @"\\.\DISPLAY1");
CHECK(m.Rulers(true).Count == 1 && m.Rulers(false).Count == 1);
CHECK(m.ZonesOnRuler(true, 0.5).Count == 6);
CHECK(ByName(m, "Top-left").Hotkey == new Hotkey('Q', 0));
CHECK(ByName(m, "Fullscreen").Hotkey == new Hotkey('X', 0));
CHECK(ByName(m, "Bottom half").Hotkey == new Hotkey('S', 0));
ulong tl = ByName(m, "Top-left").Id;

CHECK(m.MoveRuler(true, 0.5, 0.3) == 0.3);
CHECK(m.ZoneRect(ByName(m, "Top-left")) == R(0, 0, 300, 500));
CHECK(m.ZoneRect(ByName(m, "Right half")) == R(300, 0, 1000, 1000));
CHECK(m.ZoneRect(ByName(m, "Top half")) == R(0, 0, 1000, 500));
CHECK(ByName(m, "Top-left").Id == tl);
CHECK(Math.Abs(m.MoveRuler(true, 0.3, -1.0) - 0.05) < 1e-9);
m.MoveRuler(true, 0.05, 0.5);

CHECK(!m.AddRuler(true, 0.52));
CHECK(m.AddRuler(true, 0.75));
CHECK(m.Zones.Count == 12);
CHECK(ByName(m, "Top-left").Id == tl);
CHECK(ByName(m, "Top-right").Bounds.X == 0.75);
CHECK(ByName(m, "Column 2").Bounds.X == 0.5 && ByName(m, "Column 2").Hotkey.Empty);
int col2 = m.FindZone(ByName(m, "Top \u00B7 Column 2").Id);
CHECK(col2 >= 0);
m.SetHotkey(col2, new('K', Mod.Ctrl));
m.MoveRuler(true, 0.75, 0.8);
CHECK(ByName(m, "Top \u00B7 Column 2").Hotkey == new Hotkey('K', Mod.Ctrl));
m.SetHotkey(m.FindZone(tl), new('K', Mod.Ctrl));
CHECK(ByName(m, "Top \u00B7 Column 2").Hotkey.Empty);
CHECK(ByName(m, "Top-left").Hotkey == new Hotkey('K', Mod.Ctrl));
m.SetHotkey(m.FindZone(ByName(m, "Top \u00B7 Column 2").Id), new('J', Mod.Ctrl));
var lost = m.RemoveRuler(true, 0.8);
CHECK(lost.Count == 1 && m.Zones.Count == 9);
CHECK(m.Hotkeys.Count == 1);
CHECK(ByName(m, "Top-left").Hotkey == new Hotkey('K', Mod.Ctrl));
CHECK(ByName(m, "Top-left").Id == tl);

CHECK(m.AddRuler(true, 0.75) && m.AddRuler(false, 0.25));
CHECK(m.Zones.Count == 16 && m.FindZone(tl) < 0);
m.RemoveRuler(false, 0.25);
m.RemoveRuler(true, 0.75);
m.SetHotkey(m.FindZone(tl), new('K', Mod.Ctrl));
m.AddRuler(true, 0.75);
int tli = m.FindZone(tl);

var cfg = new Config();
cfg.Store(0, m);
int l2 = cfg.AddLayout();
var fresh = cfg.Build(l2, m.Id, m.WorkArea);
CHECK(fresh.Zones.Count == 9 && fresh.Hotkeys.Count == 0);
fresh.MoveRuler(false, 0.5, 0.6);
cfg.Store(l2, fresh);
cfg.Active = 1;
var back2 = Config.Parse(cfg.Serialize());
CHECK(back2.Active == 1 && back2.Layouts.Count == 2);
CHECK(back2.Layouts.Zip(cfg.Layouts).All(p => p.First.Count == p.Second.Count &&
    p.First.All(kv => p.Second.TryGetValue(kv.Key, out var o) && kv.Value.SameAs(o))));
var re = back2.Build(0, m.Id, m.WorkArea);
CHECK(re.Zones.Count == 12 && tli >= 0);
CHECK(re.Zones[re.FindZone(tl)].Hotkey == new Hotkey('K', Mod.Ctrl));
CHECK(back2.Build(0, "other", R(0, 0, 10, 10)).Zones.Count == 9);
back2.RemoveLayout(0);
CHECK(back2.Layouts.Count == 1 && back2.Active == 0);
back2.RemoveLayout(0);
CHECK(back2.Layouts.Count == 1);

var mig = Config.Parse("version 2\n[monitor A]\n" +
    "zone 0 0 0.7558139535 0.5 0 81 Top-left\nzone 0.7558139535 0 0.2441860465 0.5 0 69 Top-right\n" +
    "zone 0 0.5 0.7558139535 0.5 0 90 Bottom-left\nzone 0.7558139535 0.5 0.2441860465 0.5 0 67 Bottom-right\n" +
    "zone 0 0 0.7558139535 1 0 65 Left half\nzone 0.7558139535 0 0.2441860465 1 0 68 Right half\n" +
    "zone 0 0 1 0.5 0 87 Top half\nzone 0 0.5 1 0.5 0 83 Bottom half\nzone 0 0 1 1 0 88 max Fullscreen\n");
var ma = mig.Build(0, "A", R(0, 0, 1000, 1000));
CHECK(ma.Zones.Count == 9 && ma.Rulers(true).Count == 1 && Math.Abs(ma.Rulers(true)[0] - 0.7558139535) < 1e-9);
CHECK(ByName(ma, "Top-left").Hotkey == new Hotkey('Q', 0));
CHECK(ByName(ma, "Fullscreen").Hotkey == new Hotkey('X', 0) && ByName(ma, "Fullscreen").Maximize);
CHECK(ByName(ma, "Bottom half").Hotkey == new Hotkey('S', 0));
var old = Config.Parse("[monitor A]\nzone 0 0 0.5 1 0 100 Left half\nzone 0.5 0 0.5 1 0 101 Right half\n");
var mo = old.Build(0, "A", R(0, 0, 1000, 1000));
CHECK(ByName(mo, "Left half").Hotkey == new Hotkey('A', 0));
CHECK(ByName(mo, "Right half").Hotkey == new Hotkey(101, 0));
CHECK(ByName(mo, "Fullscreen").Hotkey == new Hotkey('X', 0));
var v2 = Config.Parse("version 2\n[monitor A]\nzone 0 0 0.5 1 0 100 Left half\n");
CHECK(ByName(v2.Build(0, "A", R(0, 0, 1000, 1000)), "Left half").Hotkey == new Hotkey(100, 0));
CHECK(Config.Parse("").Layouts.Count == 1);

var ov = MonitorLayout.Default(R(0, 0, 1000, 1000));
ov.MoveRuler(true, 0.5, 0.25);
ov.AddRuler(true, 0.75);
var ic = SnapEngine.IconCenters(ov, 36);
for (int i = 0; i < ic.Count; ++i)
    for (int j = i + 1; j < ic.Count; ++j)
        CHECK(Math.Abs(ic[i].X - ic[j].X) >= 2 * 36 + 70 || Math.Abs(ic[i].Y - ic[j].Y) >= 2 * 36 + 12);
{
    int c2 = ov.Zones.FindIndex(z => z.Name == "Column 2"), full = ov.Zones.FindIndex(z => z.Maximize);
    CHECK(c2 >= 0 && full >= 0 && ic[c2].Y == ic[full].Y && ic[c2].X != ic[full].X);
}
{
    var s2 = SnapEngine.IconCenters(MonitorLayout.Default(R(0, 0, 1000, 200)), 36);
    for (int i = 0; i < s2.Count; ++i)
        for (int j = i + 1; j < s2.Count; ++j)
            CHECK(Math.Abs(s2[i].X - s2[j].X) >= 2 * 36 + 70 || Math.Abs(s2[i].Y - s2[j].Y) >= 2 * 36 + 12);
}
var plain = SnapEngine.IconCenters(MonitorLayout.Default(R(0, 0, 1000, 1000)), 36);
CHECK(plain[0].X == 250 && plain[0].Y == 250);

var pc = new PositionCache
{
    [@"c:\program files\app\a.exe"] = new(R(10, 20, 810, 620), false, @"\\.\DISPLAY1", 0x1234),
    [@"c:\b.exe"] = new(R(0, 0, 100, 100), true, @"\\.\DISPLAY2", 0),
};
var back = PositionCache.Parse(pc.Serialize());
CHECK(back.SequenceEqual(pc));
CHECK(PositionCache.Parse("garbage\n1 0 0 0 0 0\tx\ty\n").Count == 0);

var rm = MonitorLayout.Default(R(0, 0, 1920, 1040));
int rz = PositionCache.RefillZone(rm, R(5, 3, 950, 510));
CHECK(rz >= 0 && rm.Zones[rz].Name == "Top-left");
CHECK(PositionCache.RefillZone(rm, R(5, 3, 925, 510)) < 0);
CHECK(PositionCache.RefillZone(rm, R(2, 2, 1918, 1038)) < 0);

// The serialized format must match the MFC build's byte for byte (users keep their layout.txt).
CHECK(cfg.Serialize().Contains("v 2 0.5\n") && cfg.Serialize().StartsWith("version 3\nactive 1\n[layout]\n"));

// 0.4 ruler snapping: middle, thirds, midpoint of neighbours, 10 px.
CHECK(RulerSnap.Snap(0.505, new double[0], 1000) == (0.5, true));          // 5 px from the middle
CHECK(RulerSnap.Snap(0.52, new double[0], 1000).snapped == false);         // 20 px away
CHECK(Math.Abs(RulerSnap.Snap(0.34, new double[0], 1000).pos - 1.0 / 3) < 1e-9);
CHECK(RulerSnap.Snap(0.752, new[] { 0.5 }, 1000) == (0.75, true));         // midpoint of 0.5 and the right edge
CHECK(RulerSnap.Snap(0.405, new[] { 0.3, 0.5 }, 1000) == (0.4, true));     // between two rulers
CHECK(RulerSnap.Snap(0.5, new[] { 0.5 }, 1000) == (0.5, false));           // itself is not a neighbour

Console.WriteLine(failures != 0 ? $"{failures} FAILED" : "all passed");
return failures;
