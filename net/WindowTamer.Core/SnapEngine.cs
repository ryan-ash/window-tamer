// Plain C# (no Win32): decides what to highlight during a drag and where the window goes on drop.
namespace WindowTamer.Core;

public record struct IconPos(int X, int Y);

public enum SnapKind { None, Edges, FillZone }

public struct SnapResult
{
    public SnapKind Kind;
    public Rect Target;      // where the window's visible frame should end up
    public int Monitor;      // index into layouts
    public int Zone;         // FillZone: index into layouts[monitor].Zones
    public int? LineX;       // Edges: screen x of the vertical line we snap to
    public int? LineY;       // Edges: screen y of the horizontal line we snap to
}

public sealed class SnapSettings
{
    public int EdgeThresholdPx = 20;   // how close an edge must get to a line
    public int IconRadiusPx = 36;      // rhombus "hit" radius (Manhattan distance, it's a diamond)
}

public sealed class SnapEngine(IReadOnlyList<MonitorLayout> layouts, SnapSettings? s = null)
{
    readonly SnapSettings s_ = s ?? new SnapSettings();
    public SnapSettings Settings => s_;

    /// <summary>Index of the monitor containing the point (or nearest), -1 if none.</summary>
    public int MonitorAt(int x, int y)
    {
        int best = -1;
        long bestD = long.MaxValue;
        for (int i = 0; i < layouts.Count; ++i)
        {
            var r = layouts[i].WorkArea;
            long dx = x < r.Left ? r.Left - x : (x > r.Right ? x - r.Right : 0);
            long dy = y < r.Top ? r.Top - y : (y > r.Bottom ? y - r.Bottom : 0);
            long d = dx * dx + dy * dy;
            if (d < bestD) { bestD = d; best = i; }
        }
        return best;
    }

    /// <summary>
    /// Where each zone's icon sits (screen px). Normally the zone's centre; icons that would overlap
    /// are laid out side by side / stacked around their average spot.
    /// </summary>
    public static List<IconPos> IconCenters(MonitorLayout m, int R)
    {
        int n = m.Zones.Count;
        var pos = new IconPos[n];
        for (int i = 0; i < n; ++i) { var r = m.ZoneRect(m.Zones[i]); pos[i] = new(r.CenterX, r.CenterY); }

        int hStep = 2 * R + 70, vStep = 2 * R + 12;
        var group = Enumerable.Range(0, n).ToArray();
        int Root(int i) { while (group[i] != i) i = group[i] = group[group[i]]; return i; }
        for (int i = 0; i < n; ++i)
            for (int j = i + 1; j < n; ++j)
                if (Math.Abs(pos[i].X - pos[j].X) < hStep && Math.Abs(pos[i].Y - pos[j].Y) < vStep)
                    group[Root(i)] = Root(j);

        var o = pos.ToList();
        for (int g = 0; g < n; ++g)
        {
            var members = Enumerable.Range(0, n).Where(i => Root(i) == g).ToList();
            int k = members.Count;
            if (k < 2) continue;
            double cx = 0, cy = 0;
            int x0 = int.MaxValue, x1 = int.MinValue, y0 = int.MaxValue, y1 = int.MinValue;
            foreach (int i in members)
            {
                cx += pos[i].X; cy += pos[i].Y;
                x0 = Math.Min(x0, pos[i].X); x1 = Math.Max(x1, pos[i].X);
                y0 = Math.Min(y0, pos[i].Y); y1 = Math.Max(y1, pos[i].Y);
            }
            cx /= k; cy /= k;
            bool row = (long)(x1 - x0) * vStep >= (long)(y1 - y0) * hStep;
            members = (row ? members.OrderBy(a => pos[a].X) : members.OrderBy(a => pos[a].Y)).ToList();   // stable
            for (int idx = 0; idx < k; ++idx)
            {
                double off = (idx - (k - 1) / 2.0) * (row ? hStep : vStep);
                static int Rd(double v) => (int)Math.Round(v, MidpointRounding.AwayFromZero);
                o[members[idx]] = row ? new(Rd(cx + off), Rd(cy)) : new(Rd(cx), Rd(cy + off));
            }
        }
        return o;
    }

    public bool OnIcon(MonitorLayout m, int zone, int x, int y)
    {
        var c = IconCenters(m, s_.IconRadiusPx)[zone];
        return Math.Abs(x - c.X) + Math.Abs(y - c.Y) <= s_.IconRadiusPx;
    }

    int? Nearest(List<int> lines, int edge, ref int bestDist)
    {
        int? best = null;
        foreach (int l in lines)
        {
            int d = Math.Abs(l - edge);
            if (d <= s_.EdgeThresholdPx && d < bestDist) { bestDist = d; best = l; }
        }
        return best;
    }

    /// <summary>
    /// start: frame when the drag began; cur: frame now. A drag where the size didn't change is a move,
    /// otherwise it's a resize of the changed edges.
    /// </summary>
    public SnapResult Evaluate(Rect start, Rect cur, int cx, int cy)
    {
        var res = new SnapResult { Target = cur, Monitor = MonitorAt(cx, cy), Zone = -1 };
        if (res.Monitor < 0) return res;
        var m = layouts[res.Monitor];
        bool isMove = start.Width == cur.Width && start.Height == cur.Height;

        if (isMove)
        {
            var ic = IconCenters(m, s_.IconRadiusPx);
            for (int i = 0; i < m.Zones.Count; ++i)
                if (Math.Abs(cx - ic[i].X) + Math.Abs(cy - ic[i].Y) <= s_.IconRadiusPx)
                {
                    res.Kind = SnapKind.FillZone;
                    res.Zone = i;
                    res.Target = m.ZoneRect(m.Zones[i]);
                    return res;
                }
        }

        var vx = m.VerticalLines();
        var hy = m.HorizontalLines();
        var t = res.Target;
        if (isMove)
        {
            int dX = int.MaxValue, dY = int.MaxValue;
            var l = Nearest(vx, cur.Left, ref dX);
            var r = Nearest(vx, cur.Right, ref dX);
            var tp = Nearest(hy, cur.Top, ref dY);
            var b = Nearest(hy, cur.Bottom, ref dY);
            if (r is int rv) { res.LineX = rv; t.Left += rv - cur.Right; t.Right = rv; }
            else if (l is int lv) { res.LineX = lv; t.Right += lv - cur.Left; t.Left = lv; }
            if (b is int bv) { res.LineY = bv; t.Top += bv - cur.Bottom; t.Bottom = bv; }
            else if (tp is int tv) { res.LineY = tv; t.Bottom += tv - cur.Top; t.Top = tv; }
        }
        else
        {
            int d;
            if (cur.Left != start.Left) { d = int.MaxValue; if (Nearest(vx, cur.Left, ref d) is int v) { res.LineX = v; t.Left = v; } }
            if (cur.Right != start.Right) { d = int.MaxValue; if (Nearest(vx, cur.Right, ref d) is int v) { res.LineX = v; t.Right = v; } }
            if (cur.Top != start.Top) { d = int.MaxValue; if (Nearest(hy, cur.Top, ref d) is int v) { res.LineY = v; t.Top = v; } }
            if (cur.Bottom != start.Bottom) { d = int.MaxValue; if (Nearest(hy, cur.Bottom, ref d) is int v) { res.LineY = v; t.Bottom = v; } }
        }
        res.Target = t;
        if (res.LineX != null || res.LineY != null) res.Kind = SnapKind.Edges;
        return res;
    }
}

/// <summary>0.4: where a ruler being dragged in edit mode sticks (screen middle, thirds, midpoint of its neighbours).</summary>
public static class RulerSnap
{
    /// <param name="pos">normalized position the cursor asks for</param>
    /// <param name="others">the other rulers on the same axis (normalized)</param>
    /// <param name="lengthPx">monitor size along the axis, in px</param>
    /// <returns>the snapped position and whether it snapped</returns>
    public static (double pos, bool snapped) Snap(double pos, IEnumerable<double> others, int lengthPx, int thresholdPx = 10)
    {
        if (lengthPx <= 0) return (pos, false);
        var targets = new List<double> { 0.5, 1.0 / 3, 2.0 / 3 };
        var sorted = others.Where(o => Math.Abs(o - pos) > 1e-9).Order().ToList();
        double lo = 0, hi = 1;
        foreach (var o in sorted) { if (o < pos) lo = o; else { hi = o; break; } }
        targets.Add((lo + hi) / 2);
        double best = pos, bestD = thresholdPx + 1e-9;
        foreach (var t in targets)
        {
            double d = Math.Abs(t - pos) * lengthPx;
            if (d <= bestD) { bestD = d; best = t; }
        }
        return (best, best != pos);
    }
}
