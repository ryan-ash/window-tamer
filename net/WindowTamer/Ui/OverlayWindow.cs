// Full virtual-screen overlay.
//  Drag mode: click-through, shows zones + what the dragged window will snap to.
//  Edit mode: interactive; drag rulers (out of a screen edge = new one, back to the edge = gone),
//             hover a zone + press keys to bind a hotkey, X to close.
//  Pick mode: interactive; click a zone (or press its key) to send the focused window there.
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using WindowTamer.Core;
using WindowTamer.Interop;
using static WindowTamer.Interop.N;
using static WindowTamer.Ui.Draw;
using Rect = WindowTamer.Core.Rect;
using WRect = System.Windows.Rect;

namespace WindowTamer.Ui;

/// <summary>What the overlay tells its owner (each call is posted, like the MFC build's PostMessage).</summary>
public interface IOverlayOwner
{
    void OverlayClose();                // X / Esc: close edit mode / cancel the picker
    void OverlayToEdit();               // picker: the edit button
    void OverlaySettings(POINT anchor); // picker: the settings button
    void OverlayEdited();               // edit mode: a line moved or a key was bound (save it)
    void OverlayPick(int mon, int zone);
    void OverlayLayout(int index);      // a layout tab was clicked
    void OverlayLayoutAdd();            // edit mode: the "+" tab
    void OverlayLayoutDel(int index);   // edit mode: a tab's bin
}

public sealed class OverlayWindow : LayeredWindow
{
    const int RulerGrab = 8, CloseSize = 44, EdgeGrab = 10, RemovePx = 20, RulerSnapPx = 10;
    // Layout tabs: ~32px triangles, alternating up/down, interlocked with a ~6px gap.
    const float TabW = 36, TabH = 32, TabStep = 31, TabDrop = TabH / 3;
    const int TabX = 20, TabY = 16;
    const int FlashInMs = 500, FlashMs = 2000;   // normal -> accent in 0.5 s, back in 1.5 s, looped while picking

    record struct RulerHit(int Monitor, bool Vertical, double Value) { public static RulerHit None => new(-1, false, 0); }
    record struct EdgeHit(int Monitor, bool Vertical) { public static EdgeHit None => new(-1, false); }

    readonly IOverlayOwner owner_;
    List<MonitorLayout>? layouts_;
    int iconRadius_ = 36;
    SnapResult snap_ = Empty();
    Rect? target_;

    bool edit_, pick_;
    string pickerText_ = "";
    int hoverMon_ = -1, hoverZone_ = -1;
    RulerHit hoverRuler_ = RulerHit.None, dragRuler_ = RulerHit.None;
    bool dragging_;
    EdgeHit pendingNew_ = EdgeHit.None, hoverEdge_ = EdgeHit.None;
    bool removeArmed_;
    double? snapGuide_;   // 0.4: ruler snapped to this value (drawn as a guide)
    List<string> lost_ = new();
    int tabCount_ = 1, tabActive_;
    int hoverTab_ = -1, hoverTrash_ = -1;
    bool hoverClose_, hoverEdit_, hoverSettings_;
    bool previewing_;
    byte userOpacity_ = 179;
    ulong flashStart_;    // 0.4: picker's window frame starts in the accent colour and fades to normal
    readonly DispatcherTimer flashTimer_ = new(DispatcherPriority.Render) { Interval = TimeSpan.FromMilliseconds(15) };

    static SnapResult Empty() => new() { Monitor = -1, Zone = -1 };

    public OverlayWindow(IOverlayOwner owner) : base(noActivate: true)
    {
        owner_ = owner;
        SourceInitialized += (_, _) => SetExStyle(WS_EX_TRANSPARENT, 0);
        MouseMove += (_, _) => OnMouseMoveScreen();
        MouseLeftButtonDown += (_, e) => { OnLButtonDown(); e.Handled = true; };
        MouseLeftButtonUp += (_, e) => { OnLButtonUp(); e.Handled = true; };
        PreviewKeyDown += (_, e) =>
        {
            int vk = KeyInterop.VirtualKeyFromKey(e.Key == Key.System ? e.SystemKey : e.Key);
            if (RecordKey(vk, WinUtil.CurrentModifiers(false))) e.Handled = true;
        };
        flashTimer_.Tick += (_, _) =>
        {
            if (flashStart_ == 0) { flashTimer_.Stop(); return; }
            Paint();
        };
    }

    void Post(Action a) => Dispatcher.BeginInvoke(a);

    protected override nint WndProc(nint hwnd, int msg, nint wp, nint lp, ref bool handled)
    {
        if (msg == WM_MOUSEACTIVATE && !edit_ && !pick_) { handled = true; return MA_NOACTIVATE; }
        return base.WndProc(hwnd, msg, wp, lp, ref handled);
    }

    public void SetUserOpacity(byte a) => userOpacity_ = a;
    public bool IsPreviewing => previewing_;
    public bool IsEditing => edit_;
    public bool IsPicking => pick_;
    public void SetPickerText(string t) => pickerText_ = t;
    public int HoverMonitor => hoverMon_;
    public int HoverZone => hoverZone_;
    public void SetTabs(int count, int active) { tabCount_ = count; tabActive_ = active; }
    public void SetHoverTab(int tab) { if (tab != hoverTab_) { hoverTab_ = tab; Paint(); } }
    public List<string> TakeLostHotkeys() { var v = lost_; lost_ = new(); return v; }

    void Begin(List<MonitorLayout> layouts, int iconRadius, bool edit, bool pick)
    {
        if (!pick) flashStart_ = 0;
        layouts_ = layouts;
        iconRadius_ = iconRadius;
        snap_ = Empty();
        edit_ = edit;
        pick_ = pick;
        hoverMon_ = hoverZone_ = -1;
        hoverRuler_ = dragRuler_ = RulerHit.None;
        dragging_ = hoverClose_ = hoverEdit_ = hoverSettings_ = false;
        pendingNew_ = hoverEdge_ = EdgeHit.None;
        removeArmed_ = false;
        snapGuide_ = null;
        hoverTab_ = hoverTrash_ = -1;

        // Drag mode lets every click through; edit and pick modes take mouse + keyboard.
        if (edit || pick) SetExStyle(0, WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        else SetExStyle(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, 0);

        if (pick) UpdateHover(CursorPos());
        Paint();
        FadeIn();
        if (edit || pick) ForceForeground();
    }

    // ---------- pick mode ----------

    public void ShowPick(List<MonitorLayout> layouts, int iconRadius, Rect window)
    {
        target_ = window;
        SetOpacity(userOpacity_);
        flashStart_ = Math.Max(1, GetTickCount64());
        flashTimer_.Start();
        Begin(layouts, iconRadius, false, true);
    }

    // the flash loops while the picker is up and keeps going through its fade-out; stop it once hidden
    protected override void OnHidden() { base.OnHidden(); flashStart_ = 0; flashTimer_.Stop(); }

    public void HidePick()
    {
        if (!pick_) return;
        pick_ = false;
        FadeOut();
    }

    void Pick(int mon, int zone) => Post(() => owner_.OverlayPick(mon, zone));

    // ---------- drag mode ----------

    public void ShowDrag(List<MonitorLayout> layouts, int iconRadius, Rect window)
    {
        target_ = window;
        SetOpacity(userOpacity_);
        Begin(layouts, iconRadius, false, false);
    }

    static bool Same(SnapResult a, SnapResult b) => a.Kind == b.Kind && a.Zone == b.Zone && a.Monitor == b.Monitor &&
        a.LineX == b.LineX && a.LineY == b.LineY && a.Target == b.Target;

    public void UpdateDrag(SnapResult snap, Rect window)
    {
        if (edit_ || pick_ || (Same(snap, snap_) && target_ == window)) return;
        snap_ = snap;
        target_ = window;
        Paint();
    }

    /// <summary>Settings > Opacity / colours: the drag overlay, click-through, at `alpha`.</summary>
    public void ShowPreview(List<MonitorLayout> layouts, int iconRadius, byte alpha, bool sample = false, Rect? window = null)
    {
        if (edit_ || pick_) return;
        previewing_ = true;
        target_ = null;
        SetOpacity(alpha);
        Begin(layouts, iconRadius, false, false);
        if (sample && layouts.Count > 0 && layouts[0].Zones.Count > 0)
        {
            var m = layouts[0];
            snap_.Kind = SnapKind.FillZone;
            snap_.Monitor = 0;
            snap_.Zone = 0;
            snap_.Target = m.ZoneRect(m.Zones[0]);
            var w = snap_.Target;
            int dx = w.Width / 5, dy = w.Height / 5;
            target_ = window ?? new Rect(w.Left + dx, w.Top + dy, w.Right - dx / 2, w.Bottom - dy / 2);
            Paint();
        }
    }

    public void SetPreviewOpacity(byte alpha)
    {
        if (!previewing_) return;
        SetOpacity(alpha);
        Paint();
    }

    public void HidePreview()
    {
        if (!previewing_) return;
        previewing_ = false;
        FadeOut();
    }

    public void HideDrag() { if (!edit_ && !pick_) FadeOut(); }

    // ---------- edit mode ----------

    public void ShowEdit(List<MonitorLayout> layouts, int iconRadius)
    {
        target_ = null;
        SetOpacity(255);
        Begin(layouts, iconRadius, true, false);
    }

    public void HideEdit()
    {
        if (dragging_) ReleaseMouseCapture();
        edit_ = false;
        dragging_ = false;
        FadeOut();
    }

    Rect CloseButtonRect()
    {
        if (layouts_ == null || layouts_.Count == 0) return default;
        var wa = layouts_[0].WorkArea;
        return new Rect(wa.Right - CloseSize - 16, wa.Top + 16, wa.Right - 16, wa.Top + 16 + CloseSize);
    }
    static Rect Offset(Rect r, int dx, int dy) => new(r.Left + dx, r.Top + dy, r.Right + dx, r.Bottom + dy);
    Rect EditButtonRect() => pick_ ? Offset(CloseButtonRect(), -(CloseSize + 12), 0) : default;
    Rect SettingsButtonRect() => pick_ ? Offset(EditButtonRect(), -(CloseSize + 12), 0) : default;
    static bool In(Rect r, POINT p) => p.x >= r.Left && p.x < r.Right && p.y >= r.Top && p.y < r.Bottom;

    static int Rd(double v) => (int)Math.Round(v, MidpointRounding.AwayFromZero);

    RulerHit HitRuler(POINT p)
    {
        var best = RulerHit.None;
        int bestD = RulerGrab + 1;
        for (int mi = 0; mi < layouts_!.Count; ++mi)
        {
            var m = layouts_[mi];
            if (!m.WorkArea.Contains(p.x, p.y)) continue;
            foreach (double v in m.Rulers(true))
            {
                int d = Math.Abs(p.x - (m.WorkArea.Left + Rd(v * m.WorkArea.Width)));
                if (d < bestD) { bestD = d; best = new(mi, true, v); }
            }
            foreach (double v in m.Rulers(false))
            {
                int d = Math.Abs(p.y - (m.WorkArea.Top + Rd(v * m.WorkArea.Height)));
                if (d < bestD) { bestD = d; best = new(mi, false, v); }
            }
        }
        return best;
    }

    EdgeHit HitEdge(POINT p)
    {
        for (int mi = 0; mi < layouts_!.Count; ++mi)
        {
            var wa = layouts_[mi].WorkArea;
            if (!wa.Contains(p.x, p.y)) continue;
            int dx = Math.Min(p.x - wa.Left, wa.Right - 1 - p.x), dy = Math.Min(p.y - wa.Top, wa.Bottom - 1 - p.y);
            if (Math.Min(dx, dy) > EdgeGrab) return EdgeHit.None;
            return new(mi, dx <= dy);
        }
        return EdgeHit.None;
    }


    // ---------- layout tabs ----------

    Point[] TabTriangle(int i, out Point centroid)
    {
        var wa = layouts_![0].WorkArea;
        float x0 = wa.Left + TabX, y0 = wa.Top + TabY;
        float cx = x0 + TabW / 2 + i * TabStep;
        if (i % 2 == 0)
        {
            centroid = new(cx, y0 + TabH * 2 / 3);
            return new[] { new Point(cx, y0), new Point(cx + TabW / 2, y0 + TabH), new Point(cx - TabW / 2, y0 + TabH) };
        }
        float t = y0 + TabDrop;
        centroid = new(cx, t + TabH / 3);
        return new[] { new Point(cx - TabW / 2, t), new Point(cx + TabW / 2, t), new Point(cx, t + TabH) };
    }

    static bool InTriangle(Point[] t, double x, double y)
    {
        double Side(Point a, Point b) => (b.X - a.X) * (y - a.Y) - (b.Y - a.Y) * (x - a.X);
        double d1 = Side(t[0], t[1]), d2 = Side(t[1], t[2]), d3 = Side(t[2], t[0]);
        bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
        return !(neg && pos);
    }

    bool TabsShown => layouts_ != null && layouts_.Count > 0 && (edit_ || tabCount_ > 1);

    Rect TrashRect(int i)
    {
        var wa = layouts_![0].WorkArea;
        int cx = (int)(wa.Left + TabX + TabW / 2 + i * TabStep), y = (int)(wa.Top + TabY + TabDrop + TabH + 7);
        return new Rect(cx - 7, y, cx + 7, y + 15);
    }

    public int TabAt(POINT p)
    {
        if (!TabsShown) return -1;
        int n = tabCount_ + (edit_ ? 1 : 0);
        for (int i = 0; i < n; ++i)
            if (InTriangle(TabTriangle(i, out _), p.x, p.y)) return i;
        return -1;
    }

    int TrashAt(POINT p)
    {
        if (!edit_ || !TabsShown || tabCount_ < 2) return -1;
        for (int i = 0; i < tabCount_; ++i)
        {
            var r = TrashRect(i);
            if (new Rect(r.Left - 3, r.Top - 3, r.Right + 3, r.Bottom + 3).Contains(p.x, p.y)) return i;
        }
        return -1;
    }

    /// <summary>The layouts were swapped underneath: re-hover, redraw.</summary>
    public void Refresh(List<MonitorLayout>? layouts = null)
    {
        if (layouts != null) layouts_ = layouts;
        if (dragging_ || pendingNew_.Monitor >= 0) ReleaseMouseCapture();
        dragging_ = false;
        pendingNew_ = EdgeHit.None;
        removeArmed_ = false;
        snapGuide_ = null;
        snap_ = Empty();
        hoverMon_ = hoverZone_ = -1;
        hoverRuler_ = dragRuler_ = RulerHit.None;
        if (edit_ || pick_) UpdateHover(CursorPos());
        Paint();
    }

    void UpdateHover(POINT p)
    {
        // Target zone = the one whose icon is nearest the cursor (zones overlap, icons don't).
        int mon = -1, zone = -1;
        long bestD = long.MaxValue;
        for (int mi = 0; mi < layouts_!.Count; ++mi)
        {
            var m = layouts_[mi];
            if (!m.WorkArea.Contains(p.x, p.y)) continue;
            var ic = SnapEngine.IconCenters(m, iconRadius_);
            for (int zi = 0; zi < m.Zones.Count; ++zi)
            {
                long dx = p.x - ic[zi].X, dy = p.y - ic[zi].Y, d = dx * dx + dy * dy;
                if (d < bestD) { bestD = d; mon = mi; zone = zi; }
            }
        }
        var ruler = edit_ ? HitRuler(p) : RulerHit.None;
        var edge = edit_ && ruler.Monitor < 0 ? HitEdge(p) : EdgeHit.None;
        bool close = In(CloseButtonRect(), p), editBtn = In(EditButtonRect(), p), setBtn = In(SettingsButtonRect(), p);
        int tab = TabAt(p), trash = TrashAt(p);
        if (close || editBtn || setBtn || tab >= 0 || trash >= 0) { mon = zone = -1; edge = EdgeHit.None; ruler = RulerHit.None; }
        bool changed = false;
        if (edge != hoverEdge_ || tab != hoverTab_ || trash != hoverTrash_) { hoverEdge_ = edge; hoverTab_ = tab; hoverTrash_ = trash; changed = true; }
        if (mon != hoverMon_ || zone != hoverZone_ || ruler != hoverRuler_ || close != hoverClose_ || editBtn != hoverEdit_ || setBtn != hoverSettings_)
        {
            hoverMon_ = mon; hoverZone_ = zone; hoverRuler_ = ruler; hoverClose_ = close; hoverEdit_ = editBtn; hoverSettings_ = setBtn;
            changed = true;
        }
        if (changed) Paint();
        UpdateCursor();
    }

    void UpdateCursor()
    {
        if (!edit_ && !pick_) return;
        var r = dragging_ ? dragRuler_ : hoverRuler_;
        var e = pendingNew_.Monitor >= 0 ? pendingNew_ : hoverEdge_;
        Cursor = r.Monitor >= 0 && !hoverClose_ ? (r.Vertical ? Cursors.SizeWE : Cursors.SizeNS)
               : e.Monitor >= 0 ? (e.Vertical ? Cursors.SizeWE : Cursors.SizeNS)
               : hoverClose_ || hoverEdit_ || hoverSettings_ || hoverTab_ >= 0 || hoverTrash_ >= 0 ? Cursors.Hand : Cursors.Arrow;
    }

    void OnMouseMoveScreen()
    {
        if (!edit_ && !pick_ || layouts_ == null) return;
        var p = CursorPos();
        if (pendingNew_.Monitor >= 0)
        {   // pulled far enough out of the edge: the ruler exists now
            var m = layouts_[pendingNew_.Monitor];
            double v = pendingNew_.Vertical ? (double)(p.x - m.WorkArea.Left) / m.WorkArea.Width
                                            : (double)(p.y - m.WorkArea.Top) / m.WorkArea.Height;
            if (m.CanPlace(pendingNew_.Vertical, v) && m.AddRuler(pendingNew_.Vertical, v))
            {
                dragRuler_ = new(pendingNew_.Monitor, pendingNew_.Vertical, v);
                dragging_ = true;
                pendingNew_ = EdgeHit.None;
                Paint();
            }
            return;
        }
        if (dragging_)
        {
            var m = layouts_[dragRuler_.Monitor];
            var wa = m.WorkArea;
            double v = dragRuler_.Vertical ? (double)(p.x - wa.Left) / wa.Width : (double)(p.y - wa.Top) / wa.Height;
            // 0.4: stick to the middle, thirds, or halfway between the neighbouring rulers / edges
            var others = m.Rulers(dragRuler_.Vertical).Where(o => Math.Abs(o - dragRuler_.Value) > 1e-9);
            var (sv, snapped) = RulerSnap.Snap(v, others, dragRuler_.Vertical ? wa.Width : wa.Height, RulerSnapPx);
            double actual = m.MoveRuler(dragRuler_.Vertical, dragRuler_.Value, sv);
            double? guide = snapped && Math.Abs(actual - sv) < 1e-9 ? sv : null;
            int edgeDist = dragRuler_.Vertical ? Math.Min(p.x - wa.Left, wa.Right - p.x) : Math.Min(p.y - wa.Top, wa.Bottom - p.y);
            bool armed = edgeDist < RemovePx;
            if (actual != dragRuler_.Value || armed != removeArmed_ || guide != snapGuide_)
            {
                dragRuler_ = dragRuler_ with { Value = actual };
                removeArmed_ = armed;
                snapGuide_ = guide;
                Paint();
            }
            return;
        }
        UpdateHover(p);
    }

    void OnLButtonDown()
    {
        if (!edit_ && !pick_ || layouts_ == null) return;
        var p = CursorPos();
        if (In(CloseButtonRect(), p)) { Post(owner_.OverlayClose); return; }
        if (In(EditButtonRect(), p)) { Post(owner_.OverlayToEdit); return; }
        if (In(SettingsButtonRect(), p))
        {
            var s = SettingsButtonRect();
            var anchor = new POINT { x = s.CenterX, y = s.Bottom };
            Post(() => owner_.OverlaySettings(anchor));
            return;
        }
        int tab = TabAt(p);
        if (tab >= 0)
        {
            if (tab == tabCount_) Post(owner_.OverlayLayoutAdd); else Post(() => owner_.OverlayLayout(tab));
            return;
        }
        int bin = TrashAt(p);
        if (bin >= 0) { Post(() => owner_.OverlayLayoutDel(bin)); return; }
        if (pick_)
        {
            UpdateHover(p);
            if (hoverZone_ >= 0) Pick(hoverMon_, hoverZone_);
            return;
        }
        var hit = HitRuler(p);
        if (hit.Monitor >= 0)
        {
            dragRuler_ = hit;
            dragging_ = true;
            removeArmed_ = false;
            CaptureMouse();
            Paint();
            return;
        }
        var edge = HitEdge(p);
        if (edge.Monitor >= 0) { pendingNew_ = edge; CaptureMouse(); }
    }

    void OnLButtonUp()
    {
        if (pendingNew_.Monitor >= 0) { pendingNew_ = EdgeHit.None; ReleaseMouseCapture(); return; }
        if (!dragging_) return;
        dragging_ = false;
        snapGuide_ = null;
        ReleaseMouseCapture();
        if (removeArmed_)
        {   // dropped back on an edge: the ruler goes, zones are rebuilt without it
            lost_.AddRange(layouts_![dragRuler_.Monitor].RemoveRuler(dragRuler_.Vertical, dragRuler_.Value));
            removeArmed_ = false;
        }
        hoverRuler_ = RulerHit.None;
        Post(owner_.OverlayEdited);
        UpdateHover(CursorPos());
        Paint();
    }

    /// <summary>Edit mode: bind vk+mods to the hovered zone (Esc closes). Pick mode: pick by key. True if used.</summary>
    public bool RecordKey(int vk, int mods)
    {
        if (pick_) { PickKey(vk); return true; }
        if (!edit_ || WinUtil.IsModifierVk(vk)) return false;
        if (vk == VK_ESCAPE) { Post(owner_.OverlayClose); return true; }
        if (hoverMon_ < 0 || hoverZone_ < 0) return false;
        var hk = new Hotkey(vk, mods);
        if ((vk == VK_DELETE || vk == VK_BACK) && hk.Mods == 0) hk = default;
        layouts_![hoverMon_].SetHotkey(hoverZone_, hk);
        Post(owner_.OverlayEdited);
        Paint();
        return true;
    }

    void PickKey(int vk)
    {
        if (WinUtil.IsModifierVk(vk)) return;
        if (vk == VK_ESCAPE) { Post(owner_.OverlayClose); return; }
        if (vk == VK_RETURN || vk == VK_SPACE) { if (hoverZone_ >= 0) Pick(hoverMon_, hoverZone_); return; }
        var hk = new Hotkey(vk, WinUtil.CurrentModifiers(false));
        int mon = hoverMon_ >= 0 ? hoverMon_ : 0;
        var zones = layouts_![mon].Zones;
        for (int zi = 0; zi < zones.Count; ++zi)
            if (zones[zi].Hotkey == hk) { Pick(mon, zi); return; }
    }

    // ---------- drawing ----------

    void Paint()
    {
        if (layouts_ == null) return;
        var virt = new Rect(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                            GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                            GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN));
        Present(virt);
    }

    WRect Local(Rect r) => new(r.Left - FrameRect.Left, r.Top - FrameRect.Top, r.Width, r.Height);

    static void DrawBin(DrawingContext g, WRect r, Color col)
    {
        var pen = P(col, 1.4);
        double cx = r.X + r.Width / 2;
        g.Line(pen, r.X + 1, r.Y + 3, r.Right - 1, r.Y + 3);
        g.Line(pen, cx - 2, r.Y + 1, cx + 2, r.Y + 1);
        g.DrawGeometry(null, pen, Poly(new(r.X + 2.5, r.Y + 4.5), new(r.Right - 2.5, r.Y + 4.5), new(r.Right - 3.5, r.Bottom), new(r.X + 3.5, r.Bottom)));
        g.Line(pen, cx, r.Y + 7, cx, r.Bottom - 2.5);
    }

    void DrawTabs(DrawingContext g)
    {
        int n = tabCount_ + (edit_ ? 1 : 0);
        double ox = FrameRect.Left, oy = FrameRect.Top;
        for (int i = 0; i < n; ++i)
        {
            var t = TabTriangle(i, out var c).Select(p => new Point(p.X - ox, p.Y - oy)).ToArray();
            c = new Point(c.X - ox, c.Y - oy);
            bool active = i == tabActive_, hot = i == hoverTab_, plus = i == tabCount_;
            g.DrawGeometry(B(Color.FromArgb((byte)(active ? 230 : 128), 0x2a, 0x2a, 0x2e)),
                           active || hot ? P(Theme.Accent, active ? 2.0 : 1.2) : null, Poly(t));
            var ft = Text(plus ? "+" : (i + 1).ToString(), 13, active ? Theme.Accent : Color.FromArgb(255, 205, 205, 210), true);
            g.DrawText(ft, new Point(c.X - ft.Width / 2, c.Y - ft.Height / 2));
        }
        if (edit_ && tabCount_ > 1)
            for (int i = 0; i < tabCount_; ++i)
                DrawBin(g, Local(TrashRect(i)), i == hoverTrash_ ? Theme.CloseBgHover : Color.FromArgb(150, 170, 170, 180));
    }

    void DrawZoneIcon(DrawingContext g, MonitorLayout m, int zi, IconPos ic, bool active, bool hover)
    {
        var z = m.Zones[zi];
        double cx = ic.X - FrameRect.Left, cy = ic.Y - FrameRect.Top, R = iconRadius_;
        g.DrawGeometry(B(active ? Theme.Accent : hover ? Theme.IconFillHover : Theme.IconFill),
                       P(active || hover ? Theme.Accent : Theme.IconBorder, 2.0), Poly(Diamond(new(cx, cy), R)));

        // Mini map inside the rhombus: a tiny monitor with this zone's part filled.
        double s = R * 0.9;
        var mini = new WRect(cx - s / 2, cy - s / 2 * 0.75, s, s * 0.75);
        var miniCol = active ? Theme.Background : Theme.IconGlyph;
        g.Fill(miniCol, mini.X + z.Bounds.X * mini.Width, mini.Y + z.Bounds.Y * mini.Height, z.Bounds.W * mini.Width, z.Bounds.H * mini.Height);
        g.DrawRectangle(null, P(miniCol, 1.0), mini);

        if (!z.Hotkey.Empty)
        {
            var ft = Text(WinUtil.FormatHotkey(z.Hotkey), 13, active || hover ? Theme.Accent : Theme.Text, true);
            var pill = new WRect(cx + R + 6, cy - ft.Height / 2 - 2, ft.WidthIncludingTrailingWhitespace + 8, ft.Height + 4);
            g.DrawRectangle(B(Theme.LabelBg), null, pill);
            g.DrawText(ft, new Point(pill.X + 4, pill.Y + 2));
        }
    }

    void DrawEditExtras(DrawingContext g)
    {
        double ox = FrameRect.Left, oy = FrameRect.Top;
        string? hint = !edit_ ? null
            : dragging_ ? (removeArmed_ ? "Let go to remove this ruler" : null)
            : pendingNew_.Monitor >= 0 || hoverEdge_.Monitor >= 0 ? "Drag out of the edge to add a ruler"
            : null;
        var wa0 = layouts_![0].WorkArea;
        var at = new Point(wa0.Left - ox + 20, wa0.Bottom - oy - 36);
        if (hint != null)
        {
            var ft = Text(hint, 15, Theme.Text);
            g.Fill(Theme.LabelBg, at.X - 6, at.Y - 3, ft.WidthIncludingTrailingWhitespace + 12, ft.Height + 6);
            g.DrawText(ft, at);
        }
        else if (edit_ && !dragging_ && hoverMon_ >= 0 && hoverZone_ >= 0)
        {
            var z = layouts_[hoverMon_].Zones[hoverZone_];
            var before = Text("Press a key to set the shortcut for ", 15, Theme.Text);
            var after = Text(". Delete removes it.", 15, Theme.Text);
            double iw = 26, ih = 17, ix = at.X + before.WidthIncludingTrailingWhitespace + 2, iy = at.Y + (before.Height - ih) / 2;
            var at2 = new Point(ix + iw + 1, at.Y);
            g.Fill(Theme.LabelBg, at.X - 6, at.Y - 3, at2.X + after.WidthIncludingTrailingWhitespace - at.X + 12, before.Height + 6);
            g.DrawText(before, at);
            g.Fill(Theme.Accent, ix + z.Bounds.X * iw, iy + z.Bounds.Y * ih, z.Bounds.W * iw, z.Bounds.H * ih);
            g.Frame(P(Theme.Text, 1.5), ix, iy, iw, ih);
            g.DrawText(after, at2);
        }

        {   // Close button: half-transparent X.
            var c = Local(CloseButtonRect());
            g.Ellipse(B(hoverClose_ ? Theme.CloseBgHover : Theme.CloseBg), null, c.X, c.Y, c.Width, c.Height);
            var x = P(hoverClose_ ? Theme.Text : Theme.CloseX, 3.0);
            double k = c.Width * 0.3;
            g.Line(x, c.Left + k, c.Top + k, c.Right - k, c.Bottom - k);
            g.Line(x, c.Right - k, c.Top + k, c.Left + k, c.Bottom - k);
        }
        if (pick_)
        {   // Picker: pencil (to zone editing) and gear (settings diamond).
            var c = Local(EditButtonRect());
            g.Ellipse(B(hoverEdit_ ? Theme.CloseBgHover : Theme.CloseBg), null, c.X, c.Y, c.Width, c.Height);
            var col = hoverEdit_ ? Theme.Text : Theme.CloseX;
            double cx = c.X + c.Width / 2, cy = c.Y + c.Height / 2, s = c.Width / 48;
            g.Line(P(col, 5.0 * s), cx + 8 * s, cy - 8 * s, cx - 4 * s, cy + 4 * s);
            g.DrawGeometry(B(col), null, Poly(new(cx - 5.5 * s, cy + 0.5 * s), new(cx - 0.5 * s, cy + 5.5 * s), new(cx - 9 * s, cy + 9 * s)));

            var sc = Local(SettingsButtonRect());
            g.Ellipse(B(hoverSettings_ ? Theme.CloseBgHover : Theme.CloseBg), null, sc.X, sc.Y, sc.Width, sc.Height);
            var gc = hoverSettings_ ? Theme.Text : Theme.CloseX;
            double gx = sc.X + sc.Width / 2, gy = sc.Y + sc.Height / 2;
            var teeth = P(gc, 4.0 * s);
            for (int i = 0; i < 8; ++i)
            {
                double a = i * Math.PI / 4;
                g.Line(teeth, gx + 6 * s * Math.Cos(a), gy + 6 * s * Math.Sin(a), gx + 10 * s * Math.Cos(a), gy + 10 * s * Math.Sin(a));
            }
            g.Ellipse(null, P(gc, 2.5 * s), gx - 6.5 * s, gy - 6.5 * s, 13 * s, 13 * s);
        }

        if (dragging_)
        {   // While dragging a ruler: size of every zone touching it, stacked per corner.
            var m = layouts_[dragRuler_.Monitor];
            var stack = new Dictionary<(int, int), int>();
            foreach (int zi in m.ZonesOnRuler(dragRuler_.Vertical, dragRuler_.Value))
            {
                var z = m.Zones[zi];
                var r = m.ZoneRect(z);
                stack.TryGetValue((r.Left, r.Top), out int n);
                stack[(r.Left, r.Top)] = n + 1;
                var ft = Text($"{z.Name}  {r.Width} \u00D7 {r.Height}", 14, Theme.Accent, true);
                var p = new Point(r.Left - ox + 10, r.Top - oy + 10 + n * 24);
                g.Fill(Theme.LabelBg, p.X - 4, p.Y - 2, ft.WidthIncludingTrailingWhitespace + 8, ft.Height + 4);
                g.DrawText(ft, p);
            }
        }
    }

    protected override void Render(DrawingContext g)
    {
        if (layouts_ == null) return;
        double ox = FrameRect.Left, oy = FrameRect.Top;
        var guide = P(Theme.Guide, 1.0);
        var hot = P(Theme.Accent, 3.0);
        var rulerPen = P(Theme.Ruler, 2.0);
        // truly fullscreen: the tint covers every monitor edge to edge, taskbar included
        g.DrawRectangle(B(Theme.Dim), null, new WRect(0, 0, FrameRect.Width, FrameRect.Height));

        for (int mi = 0; mi < layouts_.Count; ++mi)
        {
            var m = layouts_[mi];
            var area = Local(m.WorkArea);
            // zone edges, but not the screen's own edges (they read as a 1px border)
            foreach (int x in m.VerticalLines()) if (x != m.WorkArea.Left && x != m.WorkArea.Right) g.Line(guide, x - ox, area.Y, x - ox, area.Bottom);
            foreach (int y in m.HorizontalLines()) if (y != m.WorkArea.Top && y != m.WorkArea.Bottom) g.Line(guide, area.X, y - oy, area.Right, y - oy);

            if (edit_)
            {
                {   // Edge bands: rulers are pulled out of any monitor edge, so show where that works.
                    var on = pendingNew_.Monitor >= 0 ? pendingNew_ : hoverEdge_;
                    double b = EdgeGrab;
                    void Band(WRect r, bool vertical)
                    {
                        bool lit = on.Monitor == mi && on.Vertical == vertical;
                        g.DrawRectangle(B(Theme.WithAlpha(Theme.Accent, (byte)(lit ? 90 : 38))), null, r);
                    }
                    Band(new(area.X, area.Y, b, area.Height), true);
                    Band(new(area.Right - b, area.Y, b, area.Height), true);
                    Band(new(area.X + b, area.Y, area.Width - 2 * b, b), false);
                    Band(new(area.X + b, area.Bottom - b, area.Width - 2 * b, b), false);
                    g.DrawRectangle(null, P(Theme.WithAlpha(Theme.Accent, 120), 1.0, Dot), new WRect(area.X + b, area.Y + b, area.Width - 2 * b, area.Height - 2 * b));
                }
                var eh = pendingNew_.Monitor >= 0 ? pendingNew_ : hoverEdge_;
                if (eh.Monitor == mi && !dragging_)
                {   // a stub showing a ruler can be pulled out of this edge
                    var c = CursorPos();
                    if (eh.Vertical)
                    {
                        double x = c.x - m.WorkArea.Left < m.WorkArea.Right - c.x ? m.WorkArea.Left : m.WorkArea.Right - 4;
                        g.Fill(Theme.Accent, x - ox, c.y - oy - 30, 4, 60);
                    }
                    else
                    {
                        double y = c.y - m.WorkArea.Top < m.WorkArea.Bottom - c.y ? m.WorkArea.Top : m.WorkArea.Bottom - 4;
                        g.Fill(Theme.Accent, c.x - ox - 30, y - oy, 60, 4);
                    }
                }
                // 0.4: the line a dragged ruler snapped to (middle / third / halfway)
                if (dragging_ && snapGuide_ is double sg && dragRuler_.Monitor == mi)
                {
                    var gp = P(Theme.WithAlpha(Theme.Accent, 90), 9.0);
                    if (dragRuler_.Vertical) { double x = m.WorkArea.Left - ox + sg * m.WorkArea.Width; g.Line(gp, x, area.Y, x, area.Bottom); }
                    else { double y = m.WorkArea.Top - oy + sg * m.WorkArea.Height; g.Line(gp, area.X, y, area.Right, y); }
                }
                void DrawRuler(bool vertical, double v)
                {
                    var act = dragging_ ? dragRuler_ : hoverRuler_;
                    bool on = act.Monitor == mi && act.Vertical == vertical && Math.Abs(act.Value - v) < 1e-9;
                    bool doomed = on && dragging_ && removeArmed_;
                    var pen = doomed ? P(Theme.CloseBgHover, 3.0, Draw.Dash) : on ? hot : rulerPen;
                    var handle = doomed ? Theme.CloseBgHover : on ? Theme.Accent : Theme.Ruler;
                    if (vertical)
                    {
                        double x = m.WorkArea.Left - ox + v * m.WorkArea.Width;
                        g.Line(pen, x, area.Y, x, area.Bottom);
                        g.Fill(handle, x - 4, area.Y + area.Height / 2 - 20, 8, 40);
                    }
                    else
                    {
                        double y = m.WorkArea.Top - oy + v * m.WorkArea.Height;
                        g.Line(pen, area.X, y, area.Right, y);
                        g.Fill(handle, area.X + area.Width / 2 - 20, y - 4, 40, 8);
                    }
                }
                foreach (double v in m.Rulers(true)) DrawRuler(true, v);
                foreach (double v in m.Rulers(false)) DrawRuler(false, v);

                if (hoverMon_ == mi && hoverZone_ >= 0 && !dragging_)
                    g.DrawRectangle(B(Theme.ZoneHover), P(Theme.Accent, 1.0), Local(m.ZoneRect(m.Zones[hoverZone_])));
            }
            else if (pick_)
            {
                if (hoverMon_ == mi && hoverZone_ >= 0)
                    g.DrawRectangle(B(Theme.ZoneHighlight), P(Theme.Accent, 2.0), Local(m.ZoneRect(m.Zones[hoverZone_])));
            }
            else
            {
                if (snap_.Monitor == mi && snap_.Kind == SnapKind.FillZone)
                    g.DrawRectangle(B(Theme.ZoneHighlight), P(Theme.Accent, 2.0), Local(m.ZoneRect(m.Zones[snap_.Zone])));
                if (snap_.Monitor == mi && snap_.LineX is int lx) g.Line(hot, lx - ox, area.Y, lx - ox, area.Bottom);
                if (snap_.Monitor == mi && snap_.LineY is int ly) g.Line(hot, area.X, ly - oy, area.Right, ly - oy);
            }

            var ic = SnapEngine.IconCenters(m, iconRadius_);
            for (int zi = 0; zi < m.Zones.Count; ++zi)
            {
                bool active = pick_ ? hoverMon_ == mi && hoverZone_ == zi
                                    : !edit_ && snap_.Kind == SnapKind.FillZone && snap_.Monitor == mi && snap_.Zone == zi;
                bool hover = edit_ && !dragging_ && hoverMon_ == mi && hoverZone_ == zi;
                DrawZoneIcon(g, m, zi, ic[zi], active, hover);
            }
        }

        if (!edit_ && snap_.Kind == SnapKind.Edges)
            g.DrawRectangle(null, P(Theme.Accent, 2.0, Draw.Dash), Local(snap_.Target));
        if (target_ is Rect t && !edit_)
        {   // the window we're placing: 6px at a quarter of the frame colour's alpha, just inside its edges
            var col = Theme.WithAlpha(Theme.TargetFrame, (byte)(Theme.TargetFrame.A / 4));
            if (flashStart_ != 0)
            {   // 0.4: normal frame -> accent at full opacity -> slow ease back to normal
                double tms = (GetTickCount64() - flashStart_) % FlashMs, k;
                if (tms < FlashInMs) { k = tms / FlashInMs; k = 1 - k * k; }
                else { k = Math.Min(1, (tms - FlashInMs) / (FlashMs - FlashInMs)); k = k * k * (3 - 2 * k); }
                var a = Theme.Accent;
                col = Color.FromArgb((byte)(a.A + (col.A - a.A) * k), (byte)(a.R + (col.R - a.R) * k),
                                     (byte)(a.G + (col.G - a.G) * k), (byte)(a.B + (col.B - a.B) * k));
            }
            var r = Local(t);
            r.Inflate(-3, -3);
            if (r.Width > 0 && r.Height > 0) g.DrawRectangle(null, P(col, 6.0), r);
        }
        if (TabsShown) DrawTabs(g);
        if (edit_ || pick_) DrawEditExtras(g);
    }
}
