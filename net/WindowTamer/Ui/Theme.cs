// Dark-mode palette for everything we draw, plus small drawing helpers shared by the overlay and the menu.
using System.Globalization;
using System.Windows;
using System.Windows.Media;

namespace WindowTamer.Ui;

public static class Theme
{
    static Color C(byte a, byte r, byte g, byte b) => Color.FromArgb(a, r, g, b);
    public static Color FromArgb(uint v) => Color.FromArgb((byte)(v >> 24), (byte)(v >> 16), (byte)(v >> 8), (byte)v);
    public static Color WithAlpha(Color c, byte a) => Color.FromArgb(a, c.R, c.G, c.B);

    public static readonly Color Dim = C(175, 10, 10, 14);      // screen tint
    public static readonly Color Guide = C(150, 120, 120, 130); // zone edges
    public static readonly Color Ruler = C(230, 190, 190, 200); // draggable lines in edit mode
    public const uint DefaultAccent = 0xFF1E3C67;               // deep blue
    public const uint DefaultFrame = 0xFF969696;                // grey: the window being placed
    public static Color Accent = FromArgb(DefaultAccent);
    public static Color ZoneHighlight = C(60, 30, 60, 103);
    public static Color TargetFrame = FromArgb(DefaultFrame);
    public static Color ZoneHover = C(35, 30, 60, 103);
    public static void SetAccent(uint c)
    {
        Accent = FromArgb(c);
        ZoneHighlight = WithAlpha(Accent, 60);
        ZoneHover = WithAlpha(Accent, 35);
    }
    public static void SetFrame(uint c) => TargetFrame = FromArgb(c);
    public static readonly Color IconFill = C(220, 28, 28, 34);
    public static readonly Color IconFillHover = C(240, 40, 48, 40);
    public static readonly Color IconBorder = C(255, 200, 200, 210);
    public static readonly Color IconGlyph = C(255, 170, 170, 180);
    public static readonly Color Text = C(255, 220, 220, 225);
    public static readonly Color LabelBg = C(200, 13, 13, 15);
    public static readonly Color Background = C(255, 13, 13, 15);
    public static readonly Color CloseBg = C(110, 30, 30, 34);
    public static readonly Color CloseBgHover = C(190, 200, 40, 60);
    public static readonly Color CloseX = C(150, 230, 230, 235);

    // Tray diamond menu
    public static readonly Color MenuButton = C(245, 30, 30, 36);
    public static readonly Color MenuButtonHot = C(255, 48, 52, 48);
    public static readonly Color MenuBorder = C(255, 110, 110, 120);
    public static readonly Color MenuGlyph = C(255, 220, 220, 225);
    public static readonly Color MenuShadow = C(170, 0, 0, 0);
    public static readonly Color MenuSlot = C(90, 30, 30, 36);
    public static readonly Color MenuContainer = C(120, 110, 110, 120);
}

/// <summary>GDI+-style calls on a WPF DrawingContext, so the drawing code reads like the MFC build's.</summary>
public static class Draw
{
    static readonly Dictionary<Color, SolidColorBrush> brushes = new();
    public static SolidColorBrush B(Color c)
    {
        if (!brushes.TryGetValue(c, out var b)) { b = new SolidColorBrush(c); b.Freeze(); brushes[c] = b; }
        return b;
    }
    public static Pen P(Color c, double w, DashStyle? dash = null, PenLineCap cap = PenLineCap.Flat, PenLineJoin join = PenLineJoin.Miter)
    {
        var p = new Pen(B(c), w) { StartLineCap = cap, EndLineCap = cap, LineJoin = join };
        if (dash != null) p.DashStyle = dash;
        p.Freeze();
        return p;
    }
    public static readonly DashStyle Dash = new(new double[] { 3, 1 }, 0);    // GDI+ DashStyleDash (pen-width units)
    public static readonly DashStyle Dot = new(new double[] { 1, 1 }, 0);
    public static readonly Typeface Segoe = new(new FontFamily("Segoe UI"), FontStyles.Normal, FontWeights.Normal, FontStretches.Normal);
    public static readonly Typeface SegoeBold = new(new FontFamily("Segoe UI"), FontStyles.Normal, FontWeights.Bold, FontStretches.Normal);
    public static double PixelsPerDip = 1;

    public static FormattedText Text(string s, double px, Color c, bool bold = false) =>
        new(s, CultureInfo.InvariantCulture, FlowDirection.LeftToRight, bold ? SegoeBold : Segoe, px, B(c), PixelsPerDip);

    public static void Line(this DrawingContext g, Pen p, double x0, double y0, double x1, double y1) => g.DrawLine(p, new Point(x0, y0), new Point(x1, y1));
    public static void Fill(this DrawingContext g, Color c, double x, double y, double w, double h) => g.DrawRectangle(B(c), null, new System.Windows.Rect(x, y, Math.Max(0, w), Math.Max(0, h)));
    public static void Frame(this DrawingContext g, Pen p, double x, double y, double w, double h) => g.DrawRectangle(null, p, new System.Windows.Rect(x, y, Math.Max(0, w), Math.Max(0, h)));
    public static void Ellipse(this DrawingContext g, Brush? b, Pen? p, double x, double y, double w, double h) =>
        g.DrawEllipse(b, p, new Point(x + w / 2, y + h / 2), w / 2, h / 2);

    public static StreamGeometry Poly(params Point[] pts)
    {
        var sg = new StreamGeometry();
        using (var c = sg.Open()) { c.BeginFigure(pts[0], true, true); c.PolyLineTo(pts[1..], true, true); }
        sg.Freeze();
        return sg;
    }
    public static StreamGeometry Polyline(params Point[] pts)
    {
        var sg = new StreamGeometry();
        using (var c = sg.Open()) { c.BeginFigure(pts[0], false, false); c.PolyLineTo(pts[1..], true, true); }
        sg.Freeze();
        return sg;
    }
    public static Point[] Diamond(Point c, double r) => new[] { new Point(c.X, c.Y - r), new Point(c.X + r, c.Y), new Point(c.X, c.Y + r), new Point(c.X - r, c.Y) };

    /// <summary>GDI+ DrawArc: ellipse in (x,y,w,h), angles in degrees clockwise from +x.</summary>
    public static void Arc(this DrawingContext g, Pen p, double x, double y, double w, double h, double start, double sweep)
    {
        double rx = w / 2, ry = h / 2, cx = x + rx, cy = y + ry;
        Point At(double deg) { double a = deg * Math.PI / 180; return new Point(cx + rx * Math.Cos(a), cy + ry * Math.Sin(a)); }
        var sg = new StreamGeometry();
        using (var c = sg.Open())
        {
            c.BeginFigure(At(start), false, false);
            c.ArcTo(At(start + sweep), new Size(rx, ry), 0, Math.Abs(sweep) > 180, sweep > 0 ? SweepDirection.Clockwise : SweepDirection.Counterclockwise, true, true);
        }
        sg.Freeze();
        g.DrawGeometry(null, p, sg);
    }
}
