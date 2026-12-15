using System.Drawing;

namespace WindowTamer.Core;

public enum SnapKind { None, Edges, FillZone }

/// <summary>What the overlay should highlight and what rect to apply on drop.</summary>
public sealed record SnapResult(SnapKind Kind, Rectangle Target, Zone? Zone = null,
                                int? SnappedX = null, int? SnappedY = null);

/// <summary>Pure math, no Win32: given cursor + window rect, decide the snap. Unit-testable.</summary>
public sealed class SnapEngine(Layout layout)
{
    public int EdgeThresholdPx { get; set; } = 16;
    public int IconRadiusPx { get; set; } = 32;

    public SnapResult Evaluate(Rectangle monitor, Point cursor, Rectangle window, bool isResize)
    {
        // 1) Cursor on a zone's center icon => fill zone (move only).
        if (!isResize)
            foreach (var z in layout.Zones)
            {
                var r = ToPx(monitor, z.Bounds);
                var c = new Point(r.X + r.Width / 2, r.Y + r.Height / 2);
                if (Dist2(c, cursor) <= IconRadiusPx * IconRadiusPx)
                    return new SnapResult(SnapKind.FillZone, r, z);
            }

        // 2) Edge snapping to nearest guideline. TODO: for resize, only the dragged edge.
        int? sx = Nearest(window.Left, window.Right, layout.VerticalLines.Select(v => monitor.X + (int)(v * monitor.Width)));
        int? sy = Nearest(window.Top, window.Bottom, layout.HorizontalLines.Select(v => monitor.Y + (int)(v * monitor.Height)));
        if (sx is null && sy is null) return new SnapResult(SnapKind.None, window);
        // TODO: compute adjusted target rect from sx/sy.
        return new SnapResult(SnapKind.Edges, window, null, sx, sy);
    }

    int? Nearest(int a, int b, IEnumerable<int> lines)
    {
        int? best = null; int bestD = EdgeThresholdPx + 1;
        foreach (var l in lines)
            foreach (var e in new[] { a, b })
                if (Math.Abs(l - e) < bestD) { bestD = Math.Abs(l - e); best = l; }
        return best;
    }

    static Rectangle ToPx(Rectangle m, NRect n) =>
        new(m.X + (int)(n.X * m.Width), m.Y + (int)(n.Y * m.Height), (int)(n.W * m.Width), (int)(n.H * m.Height));

    static int Dist2(Point a, Point b) => (a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y);
}
