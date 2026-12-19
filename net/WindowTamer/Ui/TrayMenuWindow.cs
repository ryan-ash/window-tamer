// Everything behind the tray icon: pages of diamond buttons, the bigger pages as a large
// diamond with a lattice of smaller diamonds inside it ("diamonds folded into a diamond").
//   Main       zone picker · settings · edit zones · exit (zig-zag, centred on the mouse x)
//   Settings   snapping · start with Windows · auto-align · shortcuts · colours · opacity · back
//   Shortcuts  one diamond per zone + the picker; click, press keys (Del clears, Esc cancels)
//   Colour     a diamond palette for the accent (hover/selection) or the window-frame colour
using System.Windows;
using System.Windows.Media;
using WindowTamer.Core;
using WindowTamer.Interop;
using static WindowTamer.Interop.N;
using static WindowTamer.Ui.Draw;
using Rect = WindowTamer.Core.Rect;
using WRect = System.Windows.Rect;

namespace WindowTamer.Ui;

public enum MenuCommand { Picker, Edit, Exit, ToggleSnap, ToggleStartup, ToggleAutoAlign }

public interface ITrayMenuOwner
{
    void MenuCommand(MenuCommand c);
    void MenuShortcut(int index, Hotkey hk);   // vk 0 + mods 0 = cleared
    void MenuListen(bool on);                  // a shortcut is being recorded: release hotkeys
    void MenuColor(bool frame, uint argb);
    void MenuOpacity(int what, int alpha);     // 0 preview / 1 set / 2 stop preview / 3 preview with a sample
}

public sealed class TrayMenuWindow : LayeredWindow
{
    public sealed record Shortcut(string Name, Hotkey Hotkey, NRect Area, bool Picker, bool Maximize);

    const float R0 = 24, Step = 28, SwatchR = 15, SwatchStep = 18, Glow = 12, ContainerPad = 14;
    const int CaptionH = 26, CaptionPadX = 130, PalN = 7;
    static readonly int[] OpacityPct = { 30, 40, 50, 60, 70, 80, 90, 100 };
    static readonly int[] OpacitySlot = { 3, 1, 0, 6, 4, 2, 7, 5 };
    static int PctToAlpha(int pct) => (pct * 255 + 50) / 100;
    static readonly float[] Hues = { 110, 160, 188, 215, 275, 320, 35 };
    static readonly float[] Lights = { 0.80f, 0.68f, 0.56f, 0.46f, 0.36f, 0.26f };
    static readonly byte[] Greys = { 245, 200, 150, 110, 70 };

    enum Page { Main, Settings, Shortcuts, Accent, Frame, Opacity }
    enum Kind { Picker, Settings, Edit, Exit, Snap, Startup, ShortcutsNav, AccentNav, FrameNav,
                Emblem, Back, Shortcut, Swatch, Reset, OpacityNav, OpacityLevel, AutoAlign }
    record struct Item(Kind Kind, double X, double Y, double R, int Arg = 0, string Caption = "");

    readonly ITrayMenuOwner owner_;
    Page page_ = Page.Main;
    readonly List<Item> items_ = new();
    readonly List<Point> slots_ = new();
    double containerR_;
    string title_ = "";
    Point origin_;
    POINT anchor_;
    WRect visible_;
    int hot_ = -1;
    bool editActive_;
    bool snapping_ = true, startup_, autoAlign_ = true;
    uint accent_, frame_;
    int opacity_ = 179;
    List<Shortcut> shortcuts_ = new();
    string pickerText_ = "";
    bool settingsOnly_;
    int listening_ = -1, listenMods_, listenPeak_;
    bool listenOther_, listenNeedsMod_;
    nint kbHook_;
    static N.HookProc? hookProc_;   // kept alive while hooked

    public TrayMenuWindow(ITrayMenuOwner owner) : base(noActivate: false)
    {
        owner_ = owner;
        MouseMove += (_, e) => { var p = e.GetPosition(this); OnMove(ToPx(p)); };
        MouseLeave += (_, _) => { if (hot_ != -1) { hot_ = -1; Repaint(); PreviewHot(); } };
        MouseLeftButtonUp += (_, e) => OnLButtonUp(ToPx(e.GetPosition(this)));
        Deactivated += (_, _) => OnDeactivated();
        Closed += (_, _) => { if (kbHook_ != 0) { UnhookWindowsHookEx(kbHook_); kbHook_ = 0; } };
    }

    Point ToPx(Point dip)
    {   // window-relative DIPs -> window-relative px
        var dpi = VisualTreeHelper.GetDpi(this);
        return new Point(dip.X * dpi.DpiScaleX, dip.Y * dpi.DpiScaleY);
    }

    void Post(Action a) => Dispatcher.BeginInvoke(a);

    public string PickerText => pickerText_;
    public void SetState(bool snapping, bool startup, bool autoAlign)
    {
        snapping_ = snapping; startup_ = startup; autoAlign_ = autoAlign;
        if (IsShown) { BuildPage(); Repaint(); }
    }
    public void SetShortcuts(List<Shortcut> list)
    {
        shortcuts_ = list;
        pickerText_ = "";
        foreach (var s in shortcuts_) if (s.Picker) pickerText_ = WinUtil.FormatHotkey(s.Hotkey);
        if (IsShown) { BuildPage(); Repaint(); }
    }
    public void SetColors(uint accent, uint frame) { accent_ = accent; frame_ = frame; if (IsShown) { BuildPage(); Repaint(); } }
    public void SetEditActive(bool on) { editActive_ = on; if (IsShown) { BuildPage(); Repaint(); } }
    public void SetMenuOpacity(int alpha) { opacity_ = alpha; if (IsShown) { BuildPage(); Repaint(); } }

    public void ShowNear(POINT anchor)
    {
        anchor_ = anchor;
        StopListening();
        settingsOnly_ = false;
        Open(Page.Main);
        FadeIn();
        ForceForeground();
    }

    public void ShowSettings(POINT anchor)
    {
        anchor_ = anchor;
        StopListening();
        settingsOnly_ = true;
        Open(Page.Settings);
        FadeIn();
        ForceForeground();
    }

    /// <summary>Keep the page above the preview overlay.</summary>
    public void BringToTop() => SetWindowPos(Handle, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    protected override void OnHidden()
    {
        if (Previews(page_)) { Post(() => owner_.MenuOpacity(2, 0)); page_ = Page.Main; }
    }

    static bool Previews(Page p) => p is Page.Opacity or Page.Accent or Page.Frame;

    void PreviewHot()
    {
        if (page_ != Page.Opacity) return;
        if (hot_ >= 0 && items_[hot_].Kind == Kind.OpacityLevel) { int a = items_[hot_].Arg; Post(() => owner_.MenuOpacity(0, a)); }
    }

    public void CloseMenu()
    {
        StopListening();
        FadeOut();
    }

    void Open(Page p)
    {
        if (Previews(p) && !Previews(page_)) owner_.MenuOpacity(p == Page.Opacity ? 0 : 3, opacity_);
        if (!Previews(p) && Previews(page_)) Post(() => owner_.MenuOpacity(2, 0));
        page_ = p;
        hot_ = -1;
        BuildPage();
        Repaint();
    }

    static uint Hsl(float h, float s, float l)
    {
        float F(float n)
        {
            float k = (n + h / 30f) % 12f;
            float a = s * Math.Min(l, 1 - l);
            return l - a * Math.Max(-1f, Math.Min(Math.Min(k - 3, 9 - k), 1f));
        }
        static uint B(float v) => (uint)Math.Round(Math.Clamp(v, 0f, 1f) * 255, MidpointRounding.AwayFromZero);
        return 0xFF000000u | B(F(0)) << 16 | B(F(8)) << 8 | B(F(4));
    }
    static string Hex(uint c) => $"#{(c >> 16) & 0xFF:X2}{(c >> 8) & 0xFF:X2}{c & 0xFF:X2}";

    // Lays out the current page around (0,0), then places the window: page centred on the mouse x,
    // bottom just above the mouse, pushed inside the work area if it doesn't fit.
    void BuildPage()
    {
        items_.Clear();
        slots_.Clear();
        containerR_ = 0;
        title_ = "";

        List<Point> Lattice(int n, float step)
        {
            var pts = new List<Point>();
            for (int sum = 0; sum <= 2 * (n - 1); ++sum)
                for (int v = Math.Min(sum, n - 1); v >= 0; --v)
                {
                    int u = sum - v;
                    if (u >= n) continue;
                    pts.Add(new Point((u - v) * step, (sum - (n - 1)) * step));
                }
            containerR_ = (n - 1) * step + (step == Step ? R0 : SwatchR) + ContainerPad;
            return pts;
        }

        switch (page_)
        {
            case Page.Main:
            {
                Kind[] kinds = { Kind.Picker, Kind.Settings, Kind.Edit, Kind.Exit };
                for (int b = 0; b < 4; ++b)
                {
                    string cap = kinds[b] switch
                    {
                        Kind.Picker => "Zone picker" + (pickerText_.Length == 0 ? "" : "  " + pickerText_),
                        Kind.Settings => "Settings",
                        Kind.Edit => editActive_ ? "Apply & close" : "Edit zones",
                        _ => "Exit",
                    };
                    items_.Add(new(kinds[b], (b - 1.5) * Step, (b % 2 - 0.5) * Step, R0, 0, cap));
                }
                break;
            }
            case Page.Settings:
            {
                title_ = "Settings";
                var pts = Lattice(3, Step);
                void Put(int i, Kind k, string cap) => items_.Add(new(k, pts[i].X, pts[i].Y, R0, 0, cap));
                Put(0, Kind.Startup, startup_ ? "Start with Windows: on" : "Start with Windows: off");
                Put(1, Kind.Snap, snapping_ ? "Snapping: on" : "Snapping: off");
                Put(2, Kind.AccentNav, "Accent colour  " + Hex(accent_));
                Put(3, Kind.AutoAlign, autoAlign_ ? "Auto-align new windows: on" : "Auto-align new windows: off");
                Put(5, Kind.FrameNav, "Window frame colour  " + Hex(frame_));
                Put(6, Kind.ShortcutsNav, "Shortcuts");
                Put(7, Kind.OpacityNav, $"Overlay opacity  {(opacity_ * 100 + 127) / 255}%");
                Put(8, Kind.Back, "Back");
                Put(4, Kind.Emblem, "");
                break;
            }
            case Page.Shortcuts:
            {
                title_ = "Shortcuts";
                var pts = Lattice(4, Step);
                int used = 0;
                for (int i = 0; i < shortcuts_.Count && used < pts.Count - 1; ++i, ++used)
                {
                    var s = shortcuts_[i];
                    string key = s.Hotkey.Vk == 0 && s.Hotkey.Mods == 0 ? "none" : WinUtil.FormatHotkey(s.Hotkey);
                    string cap = listening_ == i
                        ? (listenNeedsMod_ ? "One modifier alone is too easy to hit: use 2+, or a key" : "Press keys \u2022 Del clears \u2022 Esc cancels")
                        : s.Name + ":  " + key;
                    items_.Add(new(Kind.Shortcut, pts[used].X, pts[used].Y, R0, i, cap));
                }
                for (int i = used; i < pts.Count - 1; ++i) slots_.Add(pts[i]);
                items_.Add(new(Kind.Back, pts[^1].X, pts[^1].Y, R0, 0, "Back"));
                break;
            }
            case Page.Opacity:
            {
                title_ = "Overlay opacity";
                var pts = Lattice(3, Step);
                for (int i = 0; i < 8; ++i)
                {
                    var p = pts[OpacitySlot[i]];
                    items_.Add(new(Kind.OpacityLevel, p.X, p.Y, R0, PctToAlpha(OpacityPct[i]), $"{OpacityPct[i]}%"));
                }
                items_.Add(new(Kind.Back, pts[8].X, pts[8].Y, R0, 0, "Back"));
                break;
            }
            case Page.Accent:
            case Page.Frame:
            {
                bool accent = page_ == Page.Accent;
                title_ = accent ? "Accent colour" : "Window frame colour";
                for (int u = 0; u < PalN; ++u)
                    for (int v = 0; v < PalN; ++v)
                    {
                        var p = new Point((u - v) * SwatchStep, (u + v - (PalN - 1)) * SwatchStep);
                        if (v == PalN - 1 && u >= PalN - 2)
                        {
                            items_.Add(u == PalN - 2 ? new(Kind.Reset, p.X, p.Y, SwatchR, 0, "Reset to default")
                                                     : new(Kind.Back, p.X, p.Y, SwatchR, 0, "Back"));
                            continue;
                        }
                        uint c = v < PalN - 1 ? Hsl(Hues[u], 0.55f, Lights[v]) : 0xFF000000u | (uint)Greys[u] << 16 | (uint)Greys[u] << 8 | Greys[u];
                        items_.Add(new(Kind.Swatch, p.X, p.Y, SwatchR, unchecked((int)c), Hex(c)));
                    }
                containerR_ = (PalN - 1) * SwatchStep + SwatchR + ContainerPad;
                break;
            }
        }

        double l = 0, t = 0, r = 0, b2 = 0;
        void Grow(double x, double y, double rad) { l = Math.Min(l, x - rad); r = Math.Max(r, x + rad); t = Math.Min(t, y - rad); b2 = Math.Max(b2, y + rad); }
        foreach (var it in items_) Grow(it.X, it.Y, it.R + Glow);
        if (containerR_ > 0) Grow(0, 0, containerR_ + 2);
        int cl = (int)Math.Floor(l), ct = (int)Math.Floor(t), cr = (int)Math.Ceiling(r), cb = (int)Math.Ceiling(b2);

        var mi = MONITORINFOEX.New();
        GetMonitorInfo(MonitorFromPoint(anchor_, MONITOR_DEFAULTTONEAREST), ref mi);
        var wa = mi.rcWork; var mon = mi.rcMonitor;

        int cx = anchor_.x, cy = anchor_.y - 12 - cb;
        if (cy + ct < wa.top) cy = anchor_.y + 12 - ct;
        if (cx + cr > wa.right) cx = wa.right - cr;
        if (cx + cl < wa.left) cx = wa.left - cl;
        if (cy + cb > wa.bottom) cy = wa.bottom - cb;
        if (cy + ct < wa.top) cy = wa.top - ct;

        var win = new Rect(cl - CaptionPadX + cx, ct - CaptionH + cy, cr + CaptionPadX + cx, cb + CaptionH + cy);
        FrameRect = win;
        origin_ = new Point(cx - win.Left, cy - win.Top);
        visible_ = new WRect(mon.left - win.Left, mon.top - win.Top, mon.right - mon.left, mon.bottom - mon.top);
    }

    Point ToLocal(double x, double y) => new(origin_.X + x, origin_.Y + y);

    int HitTest(Point p)
    {
        for (int i = 0; i < items_.Count; ++i)
        {
            var it = items_[i];
            if (it.Kind == Kind.Emblem) continue;
            var c = ToLocal(it.X, it.Y);
            if (Math.Abs(p.X - c.X) + Math.Abs(p.Y - c.Y) <= it.R) return i;
        }
        return -1;
    }

    void OnMove(Point p)
    {
        int h = HitTest(p);
        if (h != hot_) { hot_ = h; Repaint(); PreviewHot(); }
    }

    void OnLButtonUp(Point p)
    {
        int i = HitTest(p);
        if (i < 0) return;
        var it = items_[i];
        if (listening_ >= 0 && !(it.Kind == Kind.Shortcut && it.Arg == listening_)) StopListening();

        switch (it.Kind)
        {
            case Kind.Picker: CloseMenu(); Post(() => owner_.MenuCommand(Ui.MenuCommand.Picker)); break;
            case Kind.Edit: if (!editActive_) CloseMenu(); Post(() => owner_.MenuCommand(Ui.MenuCommand.Edit)); break;
            case Kind.Exit: CloseMenu(); Post(() => owner_.MenuCommand(Ui.MenuCommand.Exit)); break;
            case Kind.Settings: Open(Page.Settings); break;
            case Kind.Snap: Post(() => owner_.MenuCommand(Ui.MenuCommand.ToggleSnap)); break;
            case Kind.Startup: Post(() => owner_.MenuCommand(Ui.MenuCommand.ToggleStartup)); break;
            case Kind.AutoAlign: Post(() => owner_.MenuCommand(Ui.MenuCommand.ToggleAutoAlign)); break;
            case Kind.ShortcutsNav: Open(Page.Shortcuts); break;
            case Kind.AccentNav: Open(Page.Accent); break;
            case Kind.FrameNav: Open(Page.Frame); break;
            case Kind.OpacityNav: Open(Page.Opacity); break;
            case Kind.OpacityLevel: { int a = it.Arg; Post(() => owner_.MenuOpacity(1, a)); break; }
            case Kind.Back:
                if (page_ != Page.Settings) Open(Page.Settings);
                else if (settingsOnly_) CloseMenu();
                else Open(Page.Main);
                break;
            case Kind.Shortcut:
                if (listening_ == it.Arg) StopListening(); else StartListening(it.Arg);
                BuildPage(); Repaint();
                break;
            case Kind.Swatch:
            case Kind.Reset:
            {
                bool accent = page_ == Page.Accent;
                uint c = it.Kind == Kind.Swatch ? unchecked((uint)it.Arg) : (accent ? Theme.DefaultAccent : Theme.DefaultFrame);
                Post(() => owner_.MenuColor(!accent, c));
                break;
            }
        }
    }

    void OnDeactivated()
    {
        if (!IsShown) return;
        StopListening();
        if (!editActive_ || page_ != Page.Main)
        {
            if (editActive_) Open(Page.Main); else FadeOut();
        }
    }

    // ---------- recording a shortcut ----------
    // A low-level hook so combos the shell owns (Win+X, Win+...) get recorded instead of firing.

    void StartListening(int index)
    {
        listening_ = index;
        listenMods_ = 0;
        listenNeedsMod_ = false;
        if (kbHook_ == 0) { hookProc_ = KeyboardProc; kbHook_ = SetWindowsHookEx(WH_KEYBOARD_LL, hookProc_, GetModuleHandle(null), 0); }
        owner_.MenuListen(true);
    }

    void StopListening(bool notifyOwner = true)
    {
        if (listening_ < 0) return;
        listening_ = -1;
        if (kbHook_ != 0) { UnhookWindowsHookEx(kbHook_); kbHook_ = 0; }
        if (notifyOwner) Post(() => owner_.MenuListen(false));
        if (IsShown) { BuildPage(); Repaint(); }
    }

    nint KeyboardProc(int code, nint wp, nint lp)
    {
        if (code == HC_ACTION && listening_ >= 0)
        {
            var k = System.Runtime.InteropServices.Marshal.PtrToStructure<KBDLLHOOKSTRUCT>(lp);
            bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            if (OnListenKey((int)k.vkCode, down)) return 1;
        }
        return CallNextHookEx(0, code, wp, lp);
    }

    bool OnListenKey(int vk, bool down)
    {
        int bit = WinUtil.ModBit(vk);
        if (bit != 0)
        {
            if (down) { if (listenMods_ == 0) { listenPeak_ = 0; listenOther_ = false; } listenMods_ |= bit; listenPeak_ |= listenMods_; }
            else
            {
                listenMods_ &= ~bit;
                int n = System.Numerics.BitOperations.PopCount((uint)listenPeak_);
                if (listenMods_ == 0 && !listenOther_ && shortcuts_[listening_].Picker)
                {
                    if (n >= 2)
                    {
                        int idx = listening_, peak = listenPeak_;
                        Post(() => owner_.MenuShortcut(idx, new Hotkey(0, peak)));
                        StopListening();
                    }
                    else if (n == 1) { listenNeedsMod_ = true; BuildPage(); Repaint(); }
                }
            }
            return true;
        }
        if (!down) return true;
        listenOther_ = true;
        int index = listening_;
        if (vk == VK_ESCAPE && listenMods_ == 0) { StopListening(); return true; }
        var hk = new Hotkey(vk, listenMods_);
        if ((vk == VK_DELETE || vk == VK_BACK) && listenMods_ == 0) hk = default;
        Post(() => owner_.MenuShortcut(index, hk));
        StopListening();
        return true;
    }

    // ---------- drawing ----------

    void Repaint() => Present(FrameRect);

    // hovered icons move only halfway to the accent: the full accent sat too close to the button colour
    static Color Mix(Color a, Color b) => Color.FromArgb((byte)((a.A + b.A) / 2), (byte)((a.R + b.R) / 2), (byte)((a.G + b.G) / 2), (byte)((a.B + b.B) / 2));
    static Color HotGlyph => Mix(Theme.MenuGlyph, Theme.Accent);

    static void DrawGlow(DrawingContext g, Point c, double r)
    {
        var cc = new Point(c.X + 1, c.Y + 3);
        double f = r / (r + Glow) * 0.85;
        var b = new RadialGradientBrush { GradientOrigin = new Point(0.5, 0.5), Center = new Point(0.5, 0.5), RadiusX = 0.5, RadiusY = 0.5 };
        b.GradientStops.Add(new GradientStop(Theme.MenuShadow, 0));
        b.GradientStops.Add(new GradientStop(Theme.MenuShadow, f * 0.75));
        b.GradientStops.Add(new GradientStop(Color.FromArgb(0, 0, 0, 0), 1));
        b.Freeze();
        g.DrawGeometry(b, null, Poly(Diamond(cc, r + Glow)));
    }

    static void DrawGear(DrawingContext g, Point c, Color col, double k = 1)
    {
        var teeth = P(col, 4.0 * k);
        for (int i = 0; i < 8; ++i)
        {
            double a = i * Math.PI / 4;
            g.Line(teeth, c.X + 6 * k * Math.Cos(a), c.Y + 6 * k * Math.Sin(a), c.X + 10 * k * Math.Cos(a), c.Y + 10 * k * Math.Sin(a));
        }
        g.Ellipse(null, P(col, 2.5 * k), c.X - 6.5 * k, c.Y - 6.5 * k, 13 * k, 13 * k);
    }
    static void DrawPencil(DrawingContext g, Point c, Color col)
    {
        g.Line(P(col, 5.0), c.X + 8, c.Y - 8, c.X - 4, c.Y + 4);
        g.DrawGeometry(B(col), null, Poly(new(c.X - 5.5, c.Y + 0.5), new(c.X - 0.5, c.Y + 5.5), new(c.X - 9, c.Y + 9)));
    }
    static void DrawMiniMap(DrawingContext g, Point c, Color col, Color fillCol, NRect area, double k = 1)
    {
        var r = new WRect(c.X - 10 * k, c.Y - 7.5 * k, 20 * k, 15 * k);
        g.Fill(fillCol, r.X + area.X * r.Width, r.Y + area.Y * r.Height, area.W * r.Width, area.H * r.Height);
        g.DrawRectangle(null, P(col, 1.6), r);
    }
    static void DrawPickerGlyph(DrawingContext g, Point c, Color col)
    {
        DrawMiniMap(g, c, col, col, new(0, 0, 0.5, 0.5));
        var pen = P(col, 1.6);
        g.Line(pen, c.X, c.Y - 7.5, c.X, c.Y + 7.5);
        g.Line(pen, c.X - 10, c.Y, c.X + 10, c.Y);
    }
    static void DrawDoor(DrawingContext g, Point c, Color col)
    {
        g.Frame(P(col, 1.8), c.X - 7, c.Y - 10, 14, 20);
        g.DrawGeometry(B(col), null, Poly(new(c.X - 7, c.Y - 10), new(c.X + 3, c.Y - 7), new(c.X + 3, c.Y + 13), new(c.X - 7, c.Y + 10)));
        g.Ellipse(B(Theme.MenuButton), null, c.X - 0.5, c.Y + 0.5, 2.6, 2.6);
    }
    static void DrawSnapGlyph(DrawingContext g, Point c, Color col)
    {
        g.Frame(P(col, 1.6), c.X - 10, c.Y - 7.5, 20, 15);
        g.Fill(col, c.X - 10, c.Y - 7.5, 9, 15);
        var arrow = P(col, 2.0);
        g.Line(arrow, c.X + 6, c.Y, c.X + 1.5, c.Y);
        g.Line(arrow, c.X + 3.5, c.Y - 2.5, c.X + 1.5, c.Y);
        g.Line(arrow, c.X + 3.5, c.Y + 2.5, c.X + 1.5, c.Y);
    }
    static void DrawAutoAlignGlyph(DrawingContext g, Point c, Color col)
    {
        g.Frame(P(col, 1.4, Draw.Dash), c.X - 10, c.Y - 8, 20, 15);
        g.Fill(col, c.X - 6.5, c.Y - 4.5, 13, 8);
        g.Line(P(col, 1.6), c.X + 10, c.Y - 8, c.X + 6.5, c.Y - 4.5);
    }
    static void DrawPowerGlyph(DrawingContext g, Point c, Color col)
    {
        var pen = P(col, 2.4, null, PenLineCap.Round);
        g.Arc(pen, c.X - 8, c.Y - 7, 16, 16, -55, 290);
        g.Line(pen, c.X, c.Y - 10, c.X, c.Y - 1);
    }
    static void DrawKeyboardGlyph(DrawingContext g, Point c, Color col)
    {
        g.Frame(P(col, 1.6), c.X - 11, c.Y - 7, 22, 14);
        for (int row = 0; row < 2; ++row)
            for (int i = 0; i < 4; ++i)
                g.Fill(col, c.X - 8 + i * 4.5, c.Y - 4 + row * 4.0, 2.5, 2.5);
        g.Fill(col, c.X - 5, c.Y + 3.5, 10, 1.8);
    }
    static void DrawBack(DrawingContext g, Point c, Color col, double k = 1) =>
        g.DrawGeometry(null, P(col, 3.0 * k, null, PenLineCap.Round, PenLineJoin.Round),
                       Polyline(new(c.X + 3 * k, c.Y - 7 * k), new(c.X - 4 * k, c.Y), new(c.X + 3 * k, c.Y + 7 * k)));
    static void DrawReset(DrawingContext g, Point c, Color col, double k = 1)
    {
        g.Arc(P(col, 2.2 * k), c.X - 6 * k, c.Y - 6 * k, 12 * k, 12 * k, -60, 300);
        g.DrawGeometry(B(col), null, Poly(new(c.X + 1 * k, c.Y - 9.5 * k), new(c.X + 6.5 * k, c.Y - 5.5 * k), new(c.X + 0.5 * k, c.Y - 2.5 * k)));
    }
    static void DrawPixelGradient(DrawingContext g, Point c, Color col)
    {
        const double px = 3.2;
        byte[] alphas = { 40, 90, 140, 195, 255 };
        for (int x = 0; x < 5; ++x)
            for (int y = 0; y < 4; ++y)
            {
                if (x < 2 && (x + y) % 2 != 0) continue;
                g.Fill(Theme.WithAlpha(col, alphas[x]), c.X - 8.5 + x * (px + 0.4), c.Y - 7 + y * (px + 0.4), px, px);
            }
    }

    void DrawItem(DrawingContext g, Item it, bool hot)
    {
        var c = ToLocal(it.X, it.Y);
        var d = Poly(Diamond(c, it.R));
        if (it.Kind != Kind.Emblem) DrawGlow(g, c, it.R);
        bool listening = it.Kind == Kind.Shortcut && it.Arg == listening_;
        bool lit = (it.Kind == Kind.Edit && editActive_) || listening;

        if (it.Kind == Kind.Emblem)
        {
            g.DrawGeometry(B(Theme.MenuSlot), null, d);
            DrawGear(g, c, Color.FromArgb(55, 220, 220, 225));
            return;
        }
        if (it.Kind == Kind.Swatch)
        {
            uint sw = unchecked((uint)it.Arg);
            bool current = sw == (page_ == Page.Accent ? accent_ : frame_);
            g.DrawGeometry(B(Theme.FromArgb(sw)), null, d);
            if (current || hot)
                g.DrawGeometry(null, P(current ? Colors.White : Color.FromArgb(200, 255, 255, 255), current ? 2.5 : 1.5), Poly(Diamond(c, it.R - 1.5)));
            return;
        }

        g.DrawGeometry(B(lit ? Theme.Accent : hot ? Theme.MenuButtonHot : Theme.MenuButton), P(lit || hot ? Theme.Accent : Theme.MenuBorder, 1.5), d);
        var glyph = lit ? Theme.Background : hot ? HotGlyph : Theme.MenuGlyph;
        var dim = Theme.WithAlpha(glyph, 110);
        double k = it.R / R0;
        switch (it.Kind)
        {
            case Kind.Picker: DrawPickerGlyph(g, c, glyph); break;
            case Kind.Settings: DrawGear(g, c, glyph); break;
            case Kind.Edit: DrawPencil(g, c, glyph); break;
            case Kind.Exit: DrawDoor(g, c, glyph); break;
            case Kind.Back: DrawBack(g, c, glyph, k); break;
            case Kind.Reset: DrawReset(g, c, glyph, k); break;
            case Kind.ShortcutsNav: DrawKeyboardGlyph(g, c, glyph); break;
            case Kind.OpacityNav: DrawPixelGradient(g, c, glyph); break;
            case Kind.OpacityLevel:
            {
                var ft = Text(it.Caption, 11, glyph, true);
                g.DrawText(ft, new Point(c.X - ft.Width / 2, c.Y - ft.Height / 2));
                if (Math.Abs(it.Arg - opacity_) <= 2) g.DrawGeometry(null, P(Theme.Text, 2.0), Poly(Diamond(c, it.R - 3)));
                break;
            }
            case Kind.Snap:
            case Kind.Startup:
            case Kind.AutoAlign:
            {
                bool on = it.Kind == Kind.Snap ? snapping_ : it.Kind == Kind.Startup ? startup_ : autoAlign_;
                var col = on ? (hot ? HotGlyph : glyph) : dim;
                if (it.Kind == Kind.Snap) DrawSnapGlyph(g, c, col);
                else if (it.Kind == Kind.Startup) DrawPowerGlyph(g, c, col);
                else DrawAutoAlignGlyph(g, c, col);
                var pip = Poly(Diamond(new Point(c.X, c.Y + it.R - 7), 3.5));
                if (on) g.DrawGeometry(B(Theme.Accent), null, pip);
                else g.DrawGeometry(null, P(Theme.MenuBorder, 1.2), pip);
                break;
            }
            case Kind.AccentNav:
                g.DrawGeometry(B(Theme.FromArgb(accent_)), null, Poly(Diamond(c, 11)));
                break;
            case Kind.FrameNav:
                g.DrawGeometry(null, P(Theme.FromArgb(frame_), 3.0), Poly(Diamond(c, 11)));
                break;
            case Kind.Shortcut:
            {
                var s = shortcuts_[it.Arg];
                var top = new Point(c.X, c.Y - 4);
                if (s.Picker) DrawPickerGlyph(g, top, glyph);
                else DrawMiniMap(g, top, glyph, lit ? Theme.Background : hot ? Mix(Color.FromArgb(200, 150, 150, 160), Theme.Accent) : Color.FromArgb(200, 150, 150, 160), s.Area, 0.75);
                string key = s.Hotkey.Vk == 0 && s.Hotkey.Mods == 0 ? "\u2013" : WinUtil.FormatHotkey(s.Hotkey);
                if (key.Length > 7 && s.Hotkey.Vk != 0)
                {
                    key = "";
                    if ((s.Hotkey.Mods & Mod.Ctrl) != 0) key += "C+";
                    if ((s.Hotkey.Mods & Mod.Alt) != 0) key += "A+";
                    if ((s.Hotkey.Mods & Mod.Shift) != 0) key += "S+";
                    if ((s.Hotkey.Mods & Mod.Win) != 0) key += "W+";
                    key += WinUtil.FormatHotkey(new Hotkey(s.Hotkey.Vk, 0));
                    if (key.Length > 8) key = key[..7] + "\u2026";
                }
                var ft = Text(key, 8.5, glyph, true);
                g.DrawText(ft, new Point(c.X - ft.Width / 2, c.Y + 4));
                break;
            }
        }
    }

    // Glowing text, no box: a soft dark halo under the letters. Kept inside the monitor.
    void DrawCaption(DrawingContext g, string text, Point at, bool above)
    {
        if (text.Length == 0) return;
        var ft = Text(text, 13, Theme.Text);
        var geo = ft.BuildGeometry(new Point(0, 0));
        var b = geo.Bounds;
        double y = above ? at.Y - 8 - b.Bottom : at.Y + 8 - b.Top;
        double x = at.X - ft.Width / 2;
        if (b.Left + x < visible_.Left + 6) x = visible_.Left + 6 - b.Left;
        if (b.Right + x > visible_.Right - 6) x = visible_.Right - 6 - b.Right;
        g.PushTransform(new TranslateTransform(x, y));
        g.DrawGeometry(null, P(Color.FromArgb(60, 0, 0, 0), 9.0, null, PenLineCap.Round, PenLineJoin.Round), geo);
        g.DrawGeometry(null, P(Color.FromArgb(110, 0, 0, 0), 5.0, null, PenLineCap.Round, PenLineJoin.Round), geo);
        g.DrawGeometry(B(Theme.Text), null, geo);
        g.Pop();
    }

    protected override void Render(DrawingContext g)
    {
        if (containerR_ > 0)
        {
            DrawGlow(g, origin_, containerR_);
            g.DrawGeometry(B(Color.FromArgb(235, 16, 16, 19)), P(Theme.MenuContainer, 1.5), Poly(Diamond(origin_, containerR_)));
            g.DrawGeometry(null, P(Theme.WithAlpha(Theme.Accent, 50), 1.0), Poly(Diamond(origin_, containerR_ - 5)));
        }
        foreach (var s in slots_) g.DrawGeometry(B(Theme.MenuSlot), null, Poly(Diamond(ToLocal(s.X, s.Y), R0)));
        for (int i = 0; i < items_.Count; ++i) DrawItem(g, items_[i], i == hot_);

        int cap = hot_;
        if (cap < 0)
            for (int i = 0; i < items_.Count; ++i)
                if ((items_[i].Kind == Kind.Shortcut && items_[i].Arg == listening_) || (items_[i].Kind == Kind.Edit && editActive_)) cap = i;
        if (page_ == Page.Main)
        {
            if (cap >= 0)
            {
                var it = items_[cap];
                string text = it.Kind == Kind.Edit && editActive_ && cap != hot_ ? "Editing\u2026" : it.Caption;
                bool above = it.Y < 0;
                var c = ToLocal(it.X, it.Y);
                DrawCaption(g, text, new Point(c.X, above ? c.Y - it.R : c.Y + it.R), above);
            }
        }
        else
        {
            DrawCaption(g, title_, new Point(origin_.X, origin_.Y - containerR_), true);
            if (cap >= 0) DrawCaption(g, items_[cap].Caption, new Point(origin_.X, origin_.Y + containerR_), false);
        }
    }
}
