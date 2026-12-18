#include "pch.h"
#include "OverlayWnd.h"
#include "Theme.h"
#include "WinUtil.h"
#include <map>

using namespace Gdiplus;

namespace {
constexpr int kRulerGrab = 8;          // px either side of a ruler that grabs it
constexpr int kCloseSize = 44;
constexpr int kEdgeGrab = 10;          // px from a screen edge that pulls out a new ruler
constexpr int kRemovePx = 20;          // a ruler dropped this close to an edge is removed
constexpr int kEyeSize = 22;
// Layout tabs: ~32px triangles, alternating up/down, interlocked with a ~6px gap. Down ones are
// dropped by a third of the height so every centroid (and number) sits on one line.
constexpr float kTabW = 36, kTabH = 32;
constexpr float kTabStep = 31;         // 18 (half width) + 18*11/32 (the drop, along the slope) + ~6.9 (6px gap)
constexpr float kTabDrop = kTabH / 3;
constexpr int kTabX = 20, kTabY = 16;

bool InTriangle(const PointF t[3], float x, float y) {
    auto side = [&](const PointF& a, const PointF& b) { return (b.X - a.X) * (y - a.Y) - (b.Y - a.Y) * (x - a.X); };
    float d1 = side(t[0], t[1]), d2 = side(t[1], t[2]), d3 = side(t[2], t[0]);
    bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(neg && pos);
}

void DrawBin(Graphics& g, RectF r, const Color& col) {
    Pen pen(col, 1.4f);
    const REAL cx = r.X + r.Width / 2;
    g.DrawLine(&pen, r.X + 1, r.Y + 3, r.GetRight() - 1, r.Y + 3);          // lid
    g.DrawLine(&pen, cx - 2, r.Y + 1, cx + 2, r.Y + 1);                      // handle
    PointF can[4] = { {r.X + 2.5f, r.Y + 4.5f}, {r.GetRight() - 2.5f, r.Y + 4.5f},
                      {r.GetRight() - 3.5f, r.GetBottom()}, {r.X + 3.5f, r.GetBottom()} };
    g.DrawPolygon(&pen, can, 4);
    g.DrawLine(&pen, cx, r.Y + 7, cx, r.GetBottom() - 2.5f);
}

// Eye button: open = zone shown while dragging, crossed = hidden.
void DrawEye(Graphics& g, RectF r, bool hidden, bool hot) {
    SolidBrush bg(hot ? theme::CloseBgHover : theme::CloseBg);
    g.FillEllipse(&bg, r);
    const Color col = hot ? theme::Text : hidden ? Color(150, 150, 150, 160) : theme::CloseX;
    const REAL cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2;
    Pen pen(col, 1.6f);
    GraphicsPath lid;
    lid.AddBezier(cx - 7, cy, cx - 3, cy - 5.5f, cx + 3, cy - 5.5f, cx + 7, cy);
    lid.AddBezier(cx + 7, cy, cx + 3, cy + 5.5f, cx - 3, cy + 5.5f, cx - 7, cy);
    g.DrawPath(&pen, &lid);
    SolidBrush pupil(col);
    g.FillEllipse(&pupil, cx - 2.2f, cy - 2.2f, 4.4f, 4.4f);
    if (hidden) { Pen cross(col, 1.8f); g.DrawLine(&cross, cx - 7, cy + 6, cx + 7, cy - 6); }
}

RectF Local(const wt::Rect& r, const CRect& origin) {
    return RectF(REAL(r.left - origin.left), REAL(r.top - origin.top), REAL(r.Width()), REAL(r.Height()));
}

bool IsModifierKey(UINT vk) {
    switch (vk) {
    case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LWIN: case VK_RWIN:
    case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
        return true;
    }
    return false;
}
}

BEGIN_MESSAGE_MAP(COverlayWnd, CLayeredWnd)
    ON_WM_MOUSEMOVE()
    ON_WM_LBUTTONDOWN()
    ON_WM_LBUTTONUP()
    ON_WM_KEYDOWN()
    ON_WM_SYSKEYDOWN()
    ON_WM_SETCURSOR()
    ON_WM_MOUSEACTIVATE()
END_MESSAGE_MAP()

bool COverlayWnd::Create(CWnd* notify) {
    notify_ = notify;
    return CreateLayered(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
}

void COverlayWnd::Begin(std::vector<wt::MonitorLayout>* layouts, int iconRadius, bool edit, bool pick) {
    layouts_ = layouts;
    iconRadius_ = iconRadius;
    snap_ = {};
    edit_ = edit;
    pick_ = pick;
    hoverMon_ = hoverZone_ = -1;
    hoverRuler_ = dragRuler_ = {};
    dragging_ = hoverClose_ = hoverEdit_ = hoverSettings_ = false;
    pendingNew_ = hoverEdge_ = {};
    removeArmed_ = false;
    hoverEyeMon_ = hoverEyeZone_ = -1;
    hoverTab_ = hoverTrash_ = -1;

    // Drag mode lets every click through; edit and pick modes take mouse + keyboard.
    if (edit || pick) ModifyStyleEx(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, 0);
    else              ModifyStyleEx(0, WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);

    if (pick) {   // start with the zone nearest the cursor highlighted
        CPoint p;
        ::GetCursorPos(&p);
        UpdateHover(p);
    }
    Render();
    FadeIn();
    if (edit || pick) {
        SetForegroundWindow();
        SetFocus();
    }
}

// ---------- pick mode ----------

void COverlayWnd::ShowPick(const std::vector<wt::MonitorLayout>& layouts, int iconRadius, const wt::Rect& window) {
    target_ = window;
    SetOpacity(userOpacity_);   // user setting (Settings > Opacity)
    Begin(const_cast<std::vector<wt::MonitorLayout>*>(&layouts), iconRadius, false, true);
}

void COverlayWnd::HidePick() {
    if (!pick_) return;
    pick_ = false;
    FadeOut();
}

void COverlayWnd::Pick(int mon, int zone) {
    if (notify_) notify_->PostMessage(WM_OVERLAY_PICK, WPARAM(mon), LPARAM(zone));
}

// ---------- drag mode ----------

void COverlayWnd::ShowDrag(const std::vector<wt::MonitorLayout>& layouts, int iconRadius, const wt::Rect& window) {
    target_ = window;
    SetOpacity(userOpacity_);
    // Drag mode never modifies the layouts.
    Begin(const_cast<std::vector<wt::MonitorLayout>*>(&layouts), iconRadius, false, false);
}

static bool Same(const wt::SnapResult& a, const wt::SnapResult& b) {
    return a.kind == b.kind && a.zone == b.zone && a.monitor == b.monitor &&
           a.lineX == b.lineX && a.lineY == b.lineY && a.target == b.target;
}

void COverlayWnd::UpdateDrag(const wt::SnapResult& snap, const wt::Rect& window) {
    if (edit_ || pick_ || (Same(snap, snap_) && target_ == window)) return;
    snap_ = snap;
    target_ = window;
    Render();
}

// Settings > Opacity: the drag overlay, click-through and without a window frame, at `alpha`.
void COverlayWnd::ShowPreview(const std::vector<wt::MonitorLayout>& layouts, int iconRadius, BYTE alpha) {
    if (edit_ || pick_) return;
    previewing_ = true;
    target_.reset();
    SetOpacity(alpha);
    Begin(const_cast<std::vector<wt::MonitorLayout>*>(&layouts), iconRadius, false, false);
}

void COverlayWnd::SetPreviewOpacity(BYTE alpha) {
    if (!previewing_) return;
    SetOpacity(alpha);
    Render();
}

void COverlayWnd::HidePreview() {
    if (!previewing_) return;
    previewing_ = false;
    FadeOut();
}

void COverlayWnd::HideDrag() { if (!edit_ && !pick_) FadeOut(); }

// ---------- edit mode ----------

void COverlayWnd::ShowEdit(std::vector<wt::MonitorLayout>& layouts, int iconRadius) {
    target_.reset();
    SetOpacity(255);
    Begin(&layouts, iconRadius, true, false);
}

void COverlayWnd::HideEdit() {
    if (dragging_) ReleaseCapture();
    edit_ = false;
    dragging_ = false;
    FadeOut();
}

CRect COverlayWnd::CloseButtonRect() const {
    if (!layouts_ || layouts_->empty()) return {};
    const wt::Rect& wa = (*layouts_)[0].workArea;   // primary monitor, top-right corner
    return CRect(wa.right - kCloseSize - 16, wa.top + 16, wa.right - 16, wa.top + 16 + kCloseSize);
}

CRect COverlayWnd::EditButtonRect() const {
    if (!pick_) return {};
    CRect c = CloseButtonRect();
    c.OffsetRect(-(kCloseSize + 12), 0);
    return c;
}

CRect COverlayWnd::SettingsButtonRect() const {
    if (!pick_) return {};
    CRect c = EditButtonRect();
    c.OffsetRect(-(kCloseSize + 12), 0);
    return c;
}

COverlayWnd::RulerHit COverlayWnd::HitRuler(CPoint p) const {
    RulerHit best;
    int bestD = kRulerGrab + 1;
    for (int mi = 0; mi < (int)layouts_->size(); ++mi) {
        const auto& m = (*layouts_)[mi];
        if (!m.workArea.Contains(p.x, p.y)) continue;
        for (double v : m.Rulers(true)) {
            int d = std::abs(p.x - (m.workArea.left + (int)std::lround(v * m.workArea.Width())));
            if (d < bestD) { bestD = d; best = { mi, true, v }; }
        }
        for (double v : m.Rulers(false)) {
            int d = std::abs(p.y - (m.workArea.top + (int)std::lround(v * m.workArea.Height())));
            if (d < bestD) { bestD = d; best = { mi, false, v }; }
        }
    }
    return best;
}

COverlayWnd::EdgeHit COverlayWnd::HitEdge(CPoint p) const {
    for (int mi = 0; mi < (int)layouts_->size(); ++mi) {
        const wt::Rect& wa = (*layouts_)[mi].workArea;
        if (!wa.Contains(p.x, p.y)) continue;
        int dx = (std::min)(p.x - wa.left, wa.right - 1 - p.x), dy = (std::min)(p.y - wa.top, wa.bottom - 1 - p.y);
        if ((std::min)(dx, dy) > kEdgeGrab) return {};
        return { mi, dx <= dy };
    }
    return {};
}

wt::IconPos COverlayWnd::Icon(const wt::MonitorLayout& m, const wt::Zone& z) const {
    return wt::IconCenters(m, iconRadius_, edit_)[&z - m.zones.data()];
}

wt::Rect COverlayWnd::EyeRect(const wt::MonitorLayout& m, const wt::Zone& z) const {
    wt::IconPos c = Icon(m, z);
    int x = c.x - iconRadius_ - 8 - kEyeSize, y = c.y - kEyeSize / 2;
    return { x, y, x + kEyeSize, y + kEyeSize };
}

bool COverlayWnd::HitEye(CPoint p, int& mon, int& zone) const {
    if (!edit_) return false;
    for (int mi = 0; mi < (int)layouts_->size(); ++mi) {
        const auto& m = (*layouts_)[mi];
        if (!m.workArea.Contains(p.x, p.y)) continue;
        for (int zi = 0; zi < (int)m.zones.size(); ++zi)
            if (EyeRect(m, m.zones[zi]).Contains(p.x, p.y)) { mon = mi; zone = zi; return true; }
    }
    return false;
}

// ---------- layout tabs ----------

void COverlayWnd::TabTriangle(int i, PointF out[3], PointF* centroid) const {
    const wt::Rect& wa = (*layouts_)[0].workArea;
    const float x0 = float(wa.left + kTabX), y0 = float(wa.top + kTabY);
    const float cx = x0 + kTabW / 2 + i * kTabStep;
    if (i % 2 == 0) {   // up
        out[0] = { cx, y0 }; out[1] = { cx + kTabW / 2, y0 + kTabH }; out[2] = { cx - kTabW / 2, y0 + kTabH };
        if (centroid) *centroid = { cx, y0 + kTabH * 2 / 3 };
    } else {            // down
        const float t = y0 + kTabDrop;
        out[0] = { cx - kTabW / 2, t }; out[1] = { cx + kTabW / 2, t }; out[2] = { cx, t + kTabH };
        if (centroid) *centroid = { cx, t + kTabH / 3 };
    }
}

wt::Rect COverlayWnd::TrashRect(int i) const {
    const wt::Rect& wa = (*layouts_)[0].workArea;
    int cx = int(wa.left + kTabX + kTabW / 2 + i * kTabStep), y = int(wa.top + kTabY + kTabDrop + kTabH + 7);
    return { cx - 7, y, cx + 7, y + 15 };
}

int COverlayWnd::TabAt(CPoint p) const {
    if (!TabsShown()) return -1;
    const int n = tabCount_ + (edit_ ? 1 : 0);   // edit mode: the "+" tab after the last one
    for (int i = 0; i < n; ++i) {
        PointF t[3];
        TabTriangle(i, t);
        if (InTriangle(t, float(p.x), float(p.y))) return i;
    }
    return -1;
}

int COverlayWnd::TrashAt(CPoint p) const {
    if (!edit_ || !TabsShown() || tabCount_ < 2) return -1;
    for (int i = 0; i < tabCount_; ++i) {
        wt::Rect r = TrashRect(i);
        r.left -= 3; r.right += 3; r.top -= 3; r.bottom += 3;
        if (r.Contains(p.x, p.y)) return i;
    }
    return -1;
}

void COverlayWnd::Refresh() {
    if (dragging_ || pendingNew_.monitor >= 0) ReleaseCapture();
    dragging_ = false;
    pendingNew_ = {};
    removeArmed_ = false;
    snap_ = {};
    hoverMon_ = hoverZone_ = hoverEyeMon_ = hoverEyeZone_ = -1;
    hoverRuler_ = dragRuler_ = {};
    if (edit_ || pick_) {
        CPoint p;
        ::GetCursorPos(&p);
        UpdateHover(p);
    }
    Render();
}

void COverlayWnd::DrawTabs(Graphics& g) {
    const CRect& o = frameRect_;
    FontFamily ff(L"Segoe UI");
    Font font(&ff, 13, FontStyleBold, UnitPixel);
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentCenter);
    fmt.SetLineAlignment(StringAlignmentCenter);
    SolidBrush text(Color(255, 205, 205, 210));
    const int n = tabCount_ + (edit_ ? 1 : 0);
    for (int i = 0; i < n; ++i) {
        PointF t[3], c;
        TabTriangle(i, t, &c);
        for (auto& p : t) { p.X -= o.left; p.Y -= o.top; }
        c.X -= o.left; c.Y -= o.top;
        const bool active = i == tabActive_, hot = i == hoverTab_, plus = i == tabCount_;
        SolidBrush fill(Color(active ? 230 : 128, 0x2a, 0x2a, 0x2e));   // #2a2a2e, 90% active / 50%
        g.FillPolygon(&fill, t, 3);
        if (active || hot) {
            Pen edge(theme::Accent, active ? 2.0f : 1.2f);
            g.DrawPolygon(&edge, t, 3);
        }
        std::wstring label = plus ? L"+" : std::to_wstring(i + 1);
        SolidBrush accentText(theme::Accent);
        g.DrawString(label.c_str(), -1, &font, RectF(c.X - 14, c.Y - 9, 28, 18), &fmt, active ? &accentText : &text);
    }
    if (edit_ && tabCount_ > 1)
        for (int i = 0; i < tabCount_; ++i) {
            RectF r = Local(TrashRect(i), o);
            DrawBin(g, r, i == hoverTrash_ ? theme::CloseBgHover : Color(150, 170, 170, 180));
        }
}

void COverlayWnd::UpdateHover(CPoint p) {
    // Target zone = the one whose icon is nearest the cursor (zones overlap, icons don't).
    int mon = -1, zone = -1;
    long long bestD = LLONG_MAX;
    for (int mi = 0; mi < (int)layouts_->size(); ++mi) {
        const auto& m = (*layouts_)[mi];
        if (!m.workArea.Contains(p.x, p.y)) continue;
        for (int zi = 0; zi < (int)m.zones.size(); ++zi) {
            if (!Shows(m.zones[zi])) continue;
            wt::IconPos c = Icon(m, m.zones[zi]);
            long long dx = p.x - c.x, dy = p.y - c.y, d = dx * dx + dy * dy;
            if (d < bestD) { bestD = d; mon = mi; zone = zi; }
        }
    }
    RulerHit ruler = edit_ ? HitRuler(p) : RulerHit{};
    EdgeHit edge = edit_ && ruler.monitor < 0 ? HitEdge(p) : EdgeHit{};
    int eyeMon = -1, eyeZone = -1;
    HitEye(p, eyeMon, eyeZone);
    bool close = CloseButtonRect().PtInRect(p) != FALSE;
    bool editBtn = EditButtonRect().PtInRect(p) != FALSE;
    bool setBtn = SettingsButtonRect().PtInRect(p) != FALSE;
    const int tab = TabAt(p), trash = TrashAt(p);
    if (close || editBtn || setBtn || tab >= 0 || trash >= 0) { mon = zone = -1; edge = {}; ruler = {}; }   // over a button: no zone under it
    if (edge.monitor != hoverEdge_.monitor || edge.vertical != hoverEdge_.vertical ||
        eyeMon != hoverEyeMon_ || eyeZone != hoverEyeZone_ || tab != hoverTab_ || trash != hoverTrash_) {
        hoverEdge_ = edge; hoverEyeMon_ = eyeMon; hoverEyeZone_ = eyeZone; hoverTab_ = tab; hoverTrash_ = trash;
        Render();
    }

    if (mon != hoverMon_ || zone != hoverZone_ || ruler.monitor != hoverRuler_.monitor ||
        ruler.vertical != hoverRuler_.vertical || ruler.value != hoverRuler_.value || close != hoverClose_ || editBtn != hoverEdit_ || setBtn != hoverSettings_) {
        hoverMon_ = mon; hoverZone_ = zone; hoverRuler_ = ruler; hoverClose_ = close; hoverEdit_ = editBtn; hoverSettings_ = setBtn;
        Render();
    }
}

void COverlayWnd::OnMouseMove(UINT flags, CPoint pt) {
    if (!edit_ && !pick_) return CLayeredWnd::OnMouseMove(flags, pt);
    CPoint p = ToScreen(pt);
    if (pendingNew_.monitor >= 0) {   // pulled far enough out of the edge: the ruler exists now
        auto& m = (*layouts_)[pendingNew_.monitor];
        double v = pendingNew_.vertical ? double(p.x - m.workArea.left) / m.workArea.Width()
                                        : double(p.y - m.workArea.top) / m.workArea.Height();
        if (m.CanPlace(pendingNew_.vertical, v) && m.AddRuler(pendingNew_.vertical, v)) {
            dragRuler_ = { pendingNew_.monitor, pendingNew_.vertical, v };
            dragging_ = true;
            pendingNew_ = {};
            Render();
        }
        return;
    }
    if (dragging_) {
        auto& m = (*layouts_)[dragRuler_.monitor];
        const wt::Rect& wa = m.workArea;
        double v = dragRuler_.vertical ? double(p.x - wa.left) / wa.Width() : double(p.y - wa.top) / wa.Height();
        double actual = m.MoveRuler(dragRuler_.vertical, dragRuler_.value, v);
        int edgeDist = dragRuler_.vertical ? (std::min)(p.x - wa.left, wa.right - p.x) : (std::min)(p.y - wa.top, wa.bottom - p.y);
        bool armed = edgeDist < kRemovePx;
        if (actual != dragRuler_.value || armed != removeArmed_) { dragRuler_.value = actual; removeArmed_ = armed; Render(); }
        return;
    }
    UpdateHover(p);
}

void COverlayWnd::OnLButtonDown(UINT, CPoint pt) {
    if (!edit_ && !pick_) return;
    CPoint p = ToScreen(pt);
    if (CloseButtonRect().PtInRect(p)) {
        if (notify_) notify_->PostMessage(WM_OVERLAY_CLOSE);
        return;
    }
    if (EditButtonRect().PtInRect(p)) {
        if (notify_) notify_->PostMessage(WM_OVERLAY_TOEDIT);
        return;
    }
    if (SettingsButtonRect().PtInRect(p)) {
        CRect s = SettingsButtonRect();
        if (notify_) notify_->PostMessage(WM_OVERLAY_SETTINGS, MAKEWPARAM(s.CenterPoint().x, 0), s.bottom);
        return;
    }
    if (int tab = TabAt(p); tab >= 0) {   // switch layout ("+" adds one)
        if (notify_) {
            if (tab == tabCount_) notify_->PostMessage(WM_OVERLAY_LAYOUTADD);
            else notify_->PostMessage(WM_OVERLAY_LAYOUT, WPARAM(tab));
        }
        return;
    }
    if (int bin = TrashAt(p); bin >= 0) {
        if (notify_) notify_->PostMessage(WM_OVERLAY_LAYOUTDEL, WPARAM(bin));
        return;
    }
    if (pick_) {   // click anywhere = pick the highlighted zone
        UpdateHover(p);
        if (hoverZone_ >= 0) Pick(hoverMon_, hoverZone_);
        return;
    }
    int eyeMon, eyeZone;
    if (HitEye(p, eyeMon, eyeZone)) {   // show / hide this zone while dragging
        (*layouts_)[eyeMon].ToggleHidden(eyeZone);
        if (notify_) notify_->PostMessage(WM_OVERLAY_EDITED);
        Render();
        return;
    }
    RulerHit hit = HitRuler(p);
    if (hit.monitor >= 0) {
        dragRuler_ = hit;
        dragging_ = true;
        removeArmed_ = false;
        SetCapture();
        Render();
        return;
    }
    EdgeHit edge = HitEdge(p);
    if (edge.monitor >= 0) { pendingNew_ = edge; SetCapture(); }
}

void COverlayWnd::OnLButtonUp(UINT, CPoint pt) {
    if (pendingNew_.monitor >= 0) { pendingNew_ = {}; ReleaseCapture(); return; }   // never left the edge
    if (!dragging_) return;
    dragging_ = false;
    ReleaseCapture();
    if (removeArmed_) {   // dropped back on an edge: the ruler goes, zones are rebuilt without it
        auto lost = (*layouts_)[dragRuler_.monitor].RemoveRuler(dragRuler_.vertical, dragRuler_.value);
        lost_.insert(lost_.end(), lost.begin(), lost.end());
        removeArmed_ = false;
    }
    hoverRuler_ = {};
    if (notify_) notify_->PostMessage(WM_OVERLAY_EDITED);
    UpdateHover(ToScreen(pt));
    Render();
}

BOOL COverlayWnd::OnSetCursor(CWnd* wnd, UINT hit, UINT msg) {
    if (edit_ || pick_) {
        const RulerHit& r = dragging_ ? dragRuler_ : hoverRuler_;
        const EdgeHit& e = pendingNew_.monitor >= 0 ? pendingNew_ : hoverEdge_;
        LPCWSTR cur = r.monitor >= 0 && !hoverClose_ ? (r.vertical ? IDC_SIZEWE : IDC_SIZENS)
                    : e.monitor >= 0 ? (e.vertical ? IDC_SIZEWE : IDC_SIZENS)
                    : hoverClose_ || hoverEdit_ || hoverSettings_ || hoverEyeZone_ >= 0 || hoverTab_ >= 0 || hoverTrash_ >= 0
                        ? IDC_HAND : IDC_ARROW;
        ::SetCursor(::LoadCursorW(nullptr, cur));
        return TRUE;
    }
    return CLayeredWnd::OnSetCursor(wnd, hit, msg);
}

int COverlayWnd::OnMouseActivate(CWnd*, UINT, UINT) {
    return edit_ || pick_ ? MA_ACTIVATE : MA_NOACTIVATE;
}

void COverlayWnd::OnKeyDown(UINT vk, UINT, UINT) { RecordKey(vk, winutil::CurrentModifiers(false)); }
void COverlayWnd::OnSysKeyDown(UINT vk, UINT, UINT) { RecordKey(vk, winutil::CurrentModifiers(false)); }   // Alt+key, F10

bool COverlayWnd::RecordKey(UINT vk, int mods) {
    if (pick_) { PickKey(vk); return true; }
    if (!edit_ || IsModifierKey(vk)) return false;
    if (vk == VK_ESCAPE) { if (notify_) notify_->PostMessage(WM_OVERLAY_CLOSE); return true; }   // close, never a binding
    if (hoverMon_ < 0 || hoverZone_ < 0) return false;
    wt::Hotkey hk{ int(vk), mods };
    if ((vk == VK_DELETE || vk == VK_BACK) && hk.mods == 0) hk = {};   // Del / Backspace clears
    (*layouts_)[hoverMon_].SetHotkey(hoverZone_, hk);   // one zone per combo per monitor
    if (notify_) notify_->PostMessage(WM_OVERLAY_EDITED);
    Render();
    return true;
}

// ---------- drawing ----------

void COverlayWnd::DrawZoneIcon(Graphics& g, const wt::MonitorLayout& m, const wt::Zone& z, bool active, bool hover) {
    const CRect& o = frameRect_;
    const wt::IconPos ic = Icon(m, z);
    const REAL cx = REAL(ic.x - o.left), cy = REAL(ic.y - o.top);
    const REAL R = REAL(iconRadius_);

    PointF diamond[4] = { {cx, cy - R}, {cx + R, cy}, {cx, cy + R}, {cx - R, cy} };
    SolidBrush fill(active ? theme::Accent : hover ? theme::IconFillHover : theme::IconFill);
    Pen border(active || hover ? theme::Accent : theme::IconBorder, 2.0f);
    g.FillPolygon(&fill, diamond, 4);
    g.DrawPolygon(&border, diamond, 4);

    // Mini map inside the rhombus: a tiny monitor with this zone's part filled.
    const REAL s = R * 0.9f;
    RectF mini(cx - s / 2, cy - s / 2 * 0.75f, s, s * 0.75f);
    Pen miniPen(active ? theme::Background : theme::IconGlyph, 1.0f);
    SolidBrush miniFill(active ? theme::Background : theme::IconGlyph);
    g.FillRectangle(&miniFill, mini.X + REAL(z.bounds.x) * mini.Width, mini.Y + REAL(z.bounds.y) * mini.Height,
                    REAL(z.bounds.w) * mini.Width, REAL(z.bounds.h) * mini.Height);
    g.DrawRectangle(&miniPen, mini);

    // Hotkey label to the right of the rhombus.
    if (!z.hotkey.Empty()) {
        std::wstring label = winutil::FormatHotkey(z.hotkey);
        FontFamily ff(L"Segoe UI");
        Font font(&ff, 13, FontStyleBold, UnitPixel);
        RectF box;
        g.MeasureString(label.c_str(), -1, &font, PointF(0, 0), &box);
        RectF pill(cx + R + 6, cy - box.Height / 2 - 2, box.Width + 8, box.Height + 4);
        SolidBrush pillBg(theme::LabelBg);
        g.FillRectangle(&pillBg, pill);
        SolidBrush text(active || hover ? theme::Accent : theme::Text);
        g.DrawString(label.c_str(), -1, &font, PointF(pill.X + 4, pill.Y + 2), &text);
    }
}

void COverlayWnd::DrawEditExtras(Graphics& g) {
    const CRect& o = frameRect_;
    FontFamily ff(L"Segoe UI");

    // Edit mode: one plain line about what's under the mouse.
    const wchar_t* hint = !edit_ ? nullptr
        : dragging_ ? (removeArmed_ ? L"Let go to remove this ruler" : nullptr)
        : pendingNew_.monitor >= 0 || hoverEdge_.monitor >= 0 ? L"Drag out of the edge to add a ruler"
        : hoverEyeZone_ >= 0 ? ((*layouts_)[hoverEyeMon_].zones[hoverEyeZone_].hidden
                                 ? L"Hidden while dragging, its shortcut still works. Click to show it."
                                 : L"Click to hide this zone while dragging (its shortcut keeps working)")
        : nullptr;
    if (hint) {
        const wt::Rect& wa = (*layouts_)[0].workArea;
        Font font(&ff, 15, FontStyleRegular, UnitPixel);
        SolidBrush text(theme::Text), shade(theme::LabelBg);
        PointF at(REAL(wa.left - o.left + 20), REAL(wa.bottom - o.top - 36));
        StringFormat tf(StringFormat::GenericTypographic());
        RectF b;
        g.MeasureString(hint, -1, &font, at, &tf, &b);
        g.FillRectangle(&shade, b.X - 6, b.Y - 3, b.Width + 12, b.Height + 6);
        g.DrawString(hint, -1, &font, at, &tf, &text);
    } else if (edit_ && !dragging_ && hoverMon_ >= 0 && hoverZone_ >= 0) {
        const wt::Rect& wa = (*layouts_)[0].workArea;
        const wt::Zone& z = (*layouts_)[hoverMon_].zones[hoverZone_];
        const wchar_t* before = L"Press a key to set the shortcut for";
        const wchar_t* after = L". Delete removes it.";
        Font font(&ff, 15, FontStyleRegular, UnitPixel);
        SolidBrush text(theme::Text), shade(theme::LabelBg), fill(theme::Accent);
        PointF at(REAL(wa.left - o.left + 20), REAL(wa.bottom - o.top - 36));
        RectF b1, b2;
        // typographic format: no extra padding around the text, so the icon sits right after it
        StringFormat tf(StringFormat::GenericTypographic());
        tf.SetFormatFlags(tf.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces);
        g.MeasureString(before, -1, &font, at, &tf, &b1);
        // the zone itself as a mini monitor with its area filled, in place of its name
        const REAL iw = 26, ih = 17, ix = b1.GetRight() + 6, iy = b1.Y + (b1.Height - ih) / 2;
        PointF at2(ix + iw + 1, at.Y);
        g.MeasureString(after, -1, &font, at2, &tf, &b2);
        g.FillRectangle(&shade, b1.X - 6, b1.Y - 3, b2.GetRight() - b1.X + 12, b1.Height + 6);
        g.DrawString(before, -1, &font, at, &tf, &text);
        g.FillRectangle(&fill, REAL(ix + z.bounds.x * iw), REAL(iy + z.bounds.y * ih), REAL(z.bounds.w * iw), REAL(z.bounds.h * ih));
        Pen frame(theme::Text, 1.5f);
        g.DrawRectangle(&frame, ix, iy, iw, ih);
        g.DrawString(after, -1, &font, at2, &tf, &text);
    }

    // Close button: half-transparent X.
    {
        CRect c = CloseButtonRect();
        c.OffsetRect(-o.TopLeft());
        SolidBrush bg(hoverClose_ ? theme::CloseBgHover : theme::CloseBg);
        g.FillEllipse(&bg, REAL(c.left), REAL(c.top), REAL(c.Width()), REAL(c.Height()));
        Pen x(hoverClose_ ? theme::Text : theme::CloseX, 3.0f);
        const REAL k = REAL(c.Width()) * 0.3f;
        g.DrawLine(&x, c.left + k, c.top + k, c.right - k, c.bottom - k);
        g.DrawLine(&x, c.right - k, c.top + k, c.left + k, c.bottom - k);
    }
    // Picker: pencil button next to it, switches to zone editing.
    if (pick_) {
        CRect c = EditButtonRect();
        c.OffsetRect(-o.TopLeft());
        SolidBrush bg(hoverEdit_ ? theme::CloseBgHover : theme::CloseBg);
        g.FillEllipse(&bg, REAL(c.left), REAL(c.top), REAL(c.Width()), REAL(c.Height()));
        const Color& col = hoverEdit_ ? theme::Text : theme::CloseX;
        const REAL cx = REAL(c.CenterPoint().x), cy = REAL(c.CenterPoint().y), s = REAL(c.Width()) / 48;
        Pen body(col, 5.0f * s);
        body.SetStartCap(LineCapFlat);
        g.DrawLine(&body, cx + 8 * s, cy - 8 * s, cx - 4 * s, cy + 4 * s);
        SolidBrush tip(col);
        PointF t[3] = { {cx - 5.5f * s, cy + 0.5f * s}, {cx - 0.5f * s, cy + 5.5f * s}, {cx - 9 * s, cy + 9 * s} };
        g.FillPolygon(&tip, t, 3);

        // gear: opens the settings diamond
        CRect sc = SettingsButtonRect();
        sc.OffsetRect(-o.TopLeft());
        SolidBrush sbg(hoverSettings_ ? theme::CloseBgHover : theme::CloseBg);
        g.FillEllipse(&sbg, REAL(sc.left), REAL(sc.top), REAL(sc.Width()), REAL(sc.Height()));
        const Color& gc = hoverSettings_ ? theme::Text : theme::CloseX;
        const REAL gx = REAL(sc.CenterPoint().x), gy = REAL(sc.CenterPoint().y);
        Pen teeth(gc, 4.0f * s);
        for (int i = 0; i < 8; ++i) {
            double a = i * 3.14159265 / 4;
            g.DrawLine(&teeth, gx + REAL(6 * s * cos(a)), gy + REAL(6 * s * sin(a)), gx + REAL(10 * s * cos(a)), gy + REAL(10 * s * sin(a)));
        }
        Pen ring(gc, 2.5f * s);
        g.DrawEllipse(&ring, gx - 6.5f * s, gy - 6.5f * s, 13.0f * s, 13.0f * s);
    }

    // While dragging a ruler: size of every zone touching it, stacked per corner.
    if (dragging_) {
        const auto& m = (*layouts_)[dragRuler_.monitor];
        Font font(&ff, 14, FontStyleBold, UnitPixel);
        SolidBrush text(theme::Accent), bg(theme::LabelBg);
        std::map<std::pair<int, int>, int> stack;
        for (int zi : m.ZonesOnRuler(dragRuler_.vertical, dragRuler_.value)) {
            const auto& z = m.zones[zi];
            wt::Rect r = m.ZoneRect(z);
            wchar_t buf[128];
            swprintf_s(buf, L"%s  %d \x00D7 %d", z.name.c_str(), r.Width(), r.Height());
            int n = stack[{ r.left, r.top }]++;
            PointF at(REAL(r.left - o.left + 10), REAL(r.top - o.top + 10 + n * 24));
            RectF box;
            g.MeasureString(buf, -1, &font, at, &box);
            g.FillRectangle(&bg, box.X - 4, box.Y - 2, box.Width + 8, box.Height + 4);
            g.DrawString(buf, -1, &font, at, &text);
        }
    }
}

void COverlayWnd::Render() {
    if (!layouts_) return;
    CRect virt(CPoint(::GetSystemMetrics(SM_XVIRTUALSCREEN), ::GetSystemMetrics(SM_YVIRTUALSCREEN)),
               CSize(::GetSystemMetrics(SM_CXVIRTUALSCREEN), ::GetSystemMetrics(SM_CYVIRTUALSCREEN)));
    HDC dc = BeginFrame(virt);
    {
        Graphics g(dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        const CRect& o = frameRect_;

        SolidBrush dim(theme::Dim);
        Pen guide(theme::Guide, 1.0f);
        Pen hot(theme::Accent, 3.0f);
        Pen rulerPen(theme::Ruler, 2.0f);

        for (int mi = 0; mi < (int)layouts_->size(); ++mi) {
            const auto& m = (*layouts_)[mi];
            RectF area = Local(m.workArea, o);
            g.FillRectangle(&dim, area);

            for (int x : m.VerticalLines())
                g.DrawLine(&guide, REAL(x - o.left), area.Y, REAL(x - o.left), area.GetBottom());
            for (int y : m.HorizontalLines())
                g.DrawLine(&guide, area.X, REAL(y - o.top), area.GetRight(), REAL(y - o.top));

            if (edit_) {
                // Rulers: thicker, with a grab handle in the middle; hovered/dragged one in accent.
                auto drawRuler = [&](bool vertical, double v) {
                    const RulerHit& act = dragging_ ? dragRuler_ : hoverRuler_;
                    bool on = act.monitor == mi && act.vertical == vertical && std::abs(act.value - v) < 1e-9;
                    const bool doomed = on && dragging_ && removeArmed_;
                    Pen gone(theme::CloseBgHover, 3.0f);
                    gone.SetDashStyle(DashStyleDash);
                    Pen& pen = doomed ? gone : on ? hot : rulerPen;
                    SolidBrush handle(doomed ? theme::CloseBgHover : on ? theme::Accent : theme::Ruler);
                    if (vertical) {
                        REAL x = REAL(m.workArea.left - o.left + v * m.workArea.Width());
                        g.DrawLine(&pen, x, area.Y, x, area.GetBottom());
                        g.FillRectangle(&handle, x - 4, area.Y + area.Height / 2 - 20, 8.0f, 40.0f);
                    } else {
                        REAL y = REAL(m.workArea.top - o.top + v * m.workArea.Height());
                        g.DrawLine(&pen, area.X, y, area.GetRight(), y);
                        g.FillRectangle(&handle, area.X + area.Width / 2 - 20, y - 4, 40.0f, 8.0f);
                    }
                };
                // Hidden zones: dimmed and hatched (#2a2a2e at 0.3 with diagonal stripes).
                SolidBrush hiddenFill(Color(77, 0x2a, 0x2a, 0x2e));
                HatchBrush stripes(HatchStyleWideUpwardDiagonal, Color(70, 150, 150, 160), Color(0, 0, 0, 0));
                for (const auto& z : m.zones)
                    if (z.hidden) {
                        RectF zr = Local(m.ZoneRect(z), o);
                        g.FillRectangle(&hiddenFill, zr);
                        g.FillRectangle(&stripes, zr);
                    }
                // Edge bands: rulers are pulled out of any monitor edge, so show where that works.
                {
                    const EdgeHit& on = pendingNew_.monitor >= 0 ? pendingNew_ : hoverEdge_;
                    const REAL b = REAL(kEdgeGrab);
                    auto band = [&](RectF r, bool vertical) {
                        const bool lit = on.monitor == mi && on.vertical == vertical;
                        SolidBrush fill(Color(lit ? 90 : 38, theme::Accent.GetR(), theme::Accent.GetG(), theme::Accent.GetB()));
                        g.FillRectangle(&fill, r);
                    };
                    band(RectF(area.X, area.Y, b, area.Height), true);
                    band(RectF(area.GetRight() - b, area.Y, b, area.Height), true);
                    band(RectF(area.X + b, area.Y, area.Width - 2 * b, b), false);
                    band(RectF(area.X + b, area.GetBottom() - b, area.Width - 2 * b, b), false);
                    Pen line(Color(120, theme::Accent.GetR(), theme::Accent.GetG(), theme::Accent.GetB()), 1.0f);
                    RectF inner(area.X + b, area.Y + b, area.Width - 2 * b, area.Height - 2 * b);
                    line.SetDashStyle(DashStyleDot);
                    g.DrawRectangle(&line, inner);
                }
                // Screen edge the mouse is on: a stub showing a ruler can be pulled out of it.
                const EdgeHit& eh = pendingNew_.monitor >= 0 ? pendingNew_ : hoverEdge_;
                if (eh.monitor == mi && !dragging_) {
                    SolidBrush stub(theme::Accent);
                    CPoint c;
                    ::GetCursorPos(&c);
                    if (eh.vertical) {
                        REAL x = REAL(c.x - m.workArea.left < m.workArea.right - c.x ? m.workArea.left : m.workArea.right - 4);
                        g.FillRectangle(&stub, x - o.left, REAL(c.y - o.top - 30), 4.0f, 60.0f);
                    } else {
                        REAL y = REAL(c.y - m.workArea.top < m.workArea.bottom - c.y ? m.workArea.top : m.workArea.bottom - 4);
                        g.FillRectangle(&stub, REAL(c.x - o.left - 30), y - o.top, 60.0f, 4.0f);
                    }
                }
                for (double v : m.Rulers(true)) drawRuler(true, v);
                for (double v : m.Rulers(false)) drawRuler(false, v);

                if (hoverMon_ == mi && hoverZone_ >= 0 && !dragging_) {
                    SolidBrush zoneFill(theme::ZoneHover);
                    Pen zonePen(theme::Accent, 1.0f);
                    RectF zr = Local(m.ZoneRect(m.zones[hoverZone_]), o);
                    g.FillRectangle(&zoneFill, zr);
                    g.DrawRectangle(&zonePen, zr);
                }
            } else if (pick_) {
                if (hoverMon_ == mi && hoverZone_ >= 0) {
                    SolidBrush zoneFill(theme::ZoneHighlight);
                    Pen zonePen(theme::Accent, 2.0f);
                    RectF zr = Local(m.ZoneRect(m.zones[hoverZone_]), o);
                    g.FillRectangle(&zoneFill, zr);
                    g.DrawRectangle(&zonePen, zr);
                }
            } else {
                if (snap_.monitor == mi && snap_.kind == wt::SnapKind::FillZone) {
                    SolidBrush zoneFill(theme::ZoneHighlight);
                    Pen zonePen(theme::Accent, 2.0f);
                    RectF zr = Local(m.ZoneRect(m.zones[snap_.zone]), o);
                    g.FillRectangle(&zoneFill, zr);
                    g.DrawRectangle(&zonePen, zr);
                }
                if (snap_.monitor == mi && snap_.lineX)
                    g.DrawLine(&hot, REAL(*snap_.lineX - o.left), area.Y, REAL(*snap_.lineX - o.left), area.GetBottom());
                if (snap_.monitor == mi && snap_.lineY)
                    g.DrawLine(&hot, area.X, REAL(*snap_.lineY - o.top), area.GetRight(), REAL(*snap_.lineY - o.top));
            }

            for (int zi = 0; zi < (int)m.zones.size(); ++zi) {
                if (!Shows(m.zones[zi])) continue;
                if (edit_) {
                    wt::Rect er = EyeRect(m, m.zones[zi]);
                    DrawEye(g, Local(er, o), m.zones[zi].hidden, hoverEyeMon_ == mi && hoverEyeZone_ == zi);
                }
                bool active = pick_ ? (hoverMon_ == mi && hoverZone_ == zi)
                                    : !edit_ && snap_.kind == wt::SnapKind::FillZone && snap_.monitor == mi && snap_.zone == zi;
                bool hover = edit_ && !dragging_ && hoverMon_ == mi && hoverZone_ == zi;
                DrawZoneIcon(g, m, m.zones[zi], active, hover);
            }
        }

        if (!edit_ && snap_.kind == wt::SnapKind::Edges) {
            Pen ghost(theme::Accent, 2.0f);
            ghost.SetDashStyle(DashStyleDash);
            g.DrawRectangle(&ghost, Local(snap_.target, o));
        }
        if (target_ && !edit_) {   // the window we're placing (frame colour, default dark cyan)
            Pen frame(theme::TargetFrame, 3.0f);   // drawn just inside the window's edges
            RectF r = Local(*target_, o);
            r.Inflate(-1.5f, -1.5f);
            g.DrawRectangle(&frame, r);
        }
        if (TabsShown()) DrawTabs(g);
        if (edit_ || pick_) DrawEditExtras(g);
    }
    EndFrame();
}

void COverlayWnd::PickKey(UINT vk) {
    if (IsModifierKey(vk)) return;
    if (vk == VK_ESCAPE) { if (notify_) notify_->PostMessage(WM_OVERLAY_CLOSE); return; }
    if (vk == VK_RETURN || vk == VK_SPACE) { if (hoverZone_ >= 0) Pick(hoverMon_, hoverZone_); return; }
    // A zone's own hotkey picks it (on the monitor under the cursor).
    wt::Hotkey hk{ int(vk), winutil::CurrentModifiers(false) };
    int mon = hoverMon_ >= 0 ? hoverMon_ : 0;
    const auto& zones = (*layouts_)[mon].zones;
    for (int zi = 0; zi < (int)zones.size(); ++zi)
        if (zones[zi].hotkey == hk) { Pick(mon, zi); return; }
}