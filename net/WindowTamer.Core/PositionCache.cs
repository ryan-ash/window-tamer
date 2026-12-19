// Plain C# (no Win32): where each app's first window was when the app last closed.
using System.Globalization;
using System.Text;

namespace WindowTamer.Core;

public record struct CachedPos(Rect Normal, bool Maximized, string Monitor, ulong Zone);
// Normal = rcNormalPosition (workspace coords); Zone = zone id it filled (0 = none), re-resolved on restore.

/// <summary>Key = lower-case exe path. One line per app: &lt;max&gt; &lt;l&gt; &lt;t&gt; &lt;r&gt; &lt;b&gt; &lt;zone hex&gt;\t&lt;monitor&gt;\t&lt;exe&gt;</summary>
public sealed class PositionCache : SortedDictionary<string, CachedPos>
{
    public PositionCache() : base(StringComparer.Ordinal) { }

    public string Serialize()
    {
        var o = new StringBuilder("positions 1\n");
        foreach (var (app, p) in this)
            o.Append(p.Maximized ? 1 : 0).Append(' ').Append(p.Normal.Left).Append(' ').Append(p.Normal.Top).Append(' ')
             .Append(p.Normal.Right).Append(' ').Append(p.Normal.Bottom).Append(' ').Append(p.Zone.ToString("x"))
             .Append('\t').Append(p.Monitor).Append('\t').Append(app).Append('\n');
        return o.ToString();
    }

    public static PositionCache Parse(string text)
    {
        var c = new PositionCache();
        foreach (var raw in text.Split('\n'))
        {
            var line = raw.EndsWith('\r') ? raw[..^1] : raw;
            int t1 = line.IndexOf('\t');
            if (t1 < 0) continue;
            int t2 = line.IndexOf('\t', t1 + 1);
            if (t2 < 0) continue;
            var w = line[..t1].Split(' ', StringSplitOptions.RemoveEmptyEntries);
            if (w.Length < 6) continue;
            var inv = CultureInfo.InvariantCulture;
            if (!int.TryParse(w[0], inv, out var max) || !int.TryParse(w[1], inv, out var l) || !int.TryParse(w[2], inv, out var t)
                || !int.TryParse(w[3], inv, out var r) || !int.TryParse(w[4], inv, out var b)
                || !ulong.TryParse(w[5], NumberStyles.HexNumber, inv, out var z)) continue;
            var rc = new Rect(l, t, r, b);
            if (rc.Width <= 0 || rc.Height <= 0) continue;
            string app = line[(t2 + 1)..];
            if (app.Length > 0) c[app] = new CachedPos(rc, max != 0, line[(t1 + 1)..t2], z);
        }
        return c;
    }

    /// <summary>A zone the window almost fills: every edge within `tol` px. -1 if none. Fullscreen skipped.</summary>
    public static int RefillZone(MonitorLayout m, Rect f, int tol = 30)
    {
        int best = -1, bestD = int.MaxValue;
        for (int i = 0; i < m.Zones.Count; ++i)
        {
            var z = m.Zones[i];
            if (z.Maximize) continue;
            var r = m.ZoneRect(z);
            int dl = Math.Abs(r.Left - f.Left), dt = Math.Abs(r.Top - f.Top), dr = Math.Abs(r.Right - f.Right), db = Math.Abs(r.Bottom - f.Bottom);
            if (dl >= tol || dt >= tol || dr >= tol || db >= tol) continue;
            int d = dl + dt + dr + db;
            if (d < bestD) { bestD = d; best = i; }
        }
        return best;
    }
}
