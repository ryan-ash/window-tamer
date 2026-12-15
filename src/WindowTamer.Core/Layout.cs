namespace WindowTamer.Core;

/// <summary>Rectangle in normalized monitor coords (0..1), so layouts survive resolution changes.</summary>
public readonly record struct NRect(double X, double Y, double W, double H)
{
    public double Right => X + W;
    public double Bottom => Y + H;
}

/// <summary>One snap target: a rectangle with a center icon and an optional hotkey (e.g. "NumPad7").</summary>
public sealed record Zone(string Id, NRect Bounds, string? Hotkey = null, string? Icon = null);

/// <summary>Zones for one monitor. Guidelines are just the union of zone edges (+ extra lines).</summary>
public sealed class Layout
{
    public string MonitorId { get; init; } = "primary";
    public List<Zone> Zones { get; init; } = [];
    public List<double> ExtraVerticalLines { get; init; } = [];
    public List<double> ExtraHorizontalLines { get; init; } = [];

    public IEnumerable<double> VerticalLines =>
        Zones.SelectMany(z => new[] { z.Bounds.X, z.Bounds.Right }).Concat(ExtraVerticalLines).Distinct();

    public IEnumerable<double> HorizontalLines =>
        Zones.SelectMany(z => new[] { z.Bounds.Y, z.Bounds.Bottom }).Concat(ExtraHorizontalLines).Distinct();

    /// <summary>Default: 3x2 grid, numpad-mapped.</summary>
    public static Layout DefaultGrid()
    {
        var keys = new[] { "NumPad7", "NumPad8", "NumPad9", "NumPad1", "NumPad2", "NumPad3" };
        var zones = new List<Zone>();
        for (int r = 0; r < 2; r++)
            for (int c = 0; c < 3; c++)
                zones.Add(new Zone($"z{r * 3 + c}", new NRect(c / 3.0, r / 2.0, 1 / 3.0, 1 / 2.0), keys[r * 3 + c]));
        return new Layout { Zones = zones };
    }
}
