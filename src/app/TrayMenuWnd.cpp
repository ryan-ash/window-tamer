#include "pch.h"
#include "TrayMenuWnd.h"
#include "Theme.h"
#include "WinUtil.h"

using namespace Gdiplus;

namespace {
constexpr float kR = 24;              // button diamond radius (centre to tip)
constexpr float kStep = 28;           // lattice step: neighbours share an edge with a 4px gap
constexpr float kSwatchR = 15;        // palette diamonds
constexpr float kSwatchStep = 18;
constexpr float kGlow = 12;           // soft black glow around every diamond
constexpr float kContainerPad = 14;   // big page diamond, past the outermost buttons
constexpr int kCaptionH = 26;
constexpr int kCaptionPadX = 130;     // room for captions wider than the page

// Palette: hue across, lightness down, a grey row at the bottom.
constexpr int kPalN = 7;
// 30%..100% in 10% steps; Back at the bottom.
const int kOpacityPct[8] = { 30, 40, 50, 60, 70, 80, 90, 100 };
const int kOpacitySlot[8] = { 3, 1, 0, 6, 4, 2, 7, 5 };   // 50 / 40 80 / 30 70 100 / 60 90 / back
int PctToAlpha(int pct) { return (pct * 255 + 50) / 100; }

// Minimal pixel gradient: columns of square pixels getting more solid left to right.
void DrawPixelGradient(Graphics& g, PointF c, const Color& col) {
    const float px = 3.2f;
    const BYTE alphas[5] = { 40, 90, 140, 195, 255 };
    for (int x = 0; x < 5; ++x)
        for (int y = 0; y < 4; ++y) {
            if (x < 2 && (x + y) % 2) continue;   // dithered on the faint side
            SolidBrush b(Color(alphas[x], col.GetR(), col.GetG(), col.GetB()));
            g.FillRectangle(&b, c.X - 8.5f + x * (px + 0.4f), c.Y - 7 + y * (px + 0.4f), px, px);
        }
}
const float kHues[kPalN] = { 110, 160, 188, 215, 275, 320, 35 };
const float kLights[kPalN - 1] = { 0.80f, 0.68f, 0.56f, 0.46f, 0.36f, 0.26f };
const BYTE kGreys[kPalN - 2] = { 245, 200, 150, 110, 70 };

ARGB Hsl(float h, float s, float l) {
    auto f = [&](float n) {
        float k = std::fmod(n + h / 30.0f, 12.0f);
        float a = s * (std::min)(l, 1 - l);
        return l - a * (std::max)(-1.0f, (std::min)({ k - 3, 9 - k, 1.0f }));
    };
    auto b = [](float v) { return BYTE(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    return Color::MakeARGB(255, b(f(0)), b(f(8)), b(f(4)));
}

std::wstring Hex(ARGB c) {
    wchar_t buf[16];
    swprintf_s(buf, L"#%02X%02X%02X", (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
    return buf;
}

bool IsModifierVk(DWORD vk) {
    switch (vk) {
    case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LWIN: case VK_RWIN:
    case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
        return true;
    }
    return false;
}

int ModBit(DWORD vk) {
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return wt::ModShift;
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return wt::ModCtrl;
    case VK_MENU: case VK_LMENU: case VK_RMENU: return wt::ModAlt;
    case VK_LWIN: case VK_RWIN: return wt::ModWin;
    }
    return 0;
}

void Diamond(PointF c, float r, PointF out[4]) {
    out[0] = { c.X, c.Y - r }; out[1] = { c.X + r, c.Y }; out[2] = { c.X, c.Y + r }; out[3] = { c.X - r, c.Y };
}

// Soft black glow: a bigger diamond whose gradient fades from dark (under the button) to clear.
void DrawGlow(Graphics& g, PointF c, float r) {
    PointF d[4];
    Diamond(PointF(c.X + 1, c.Y + 3), r + kGlow, d);
    PathGradientBrush b(d, 4);
    b.SetCenterPoint(PointF(c.X + 1, c.Y + 3));
    b.SetCenterColor(theme::MenuShadow);
    Color clear(0, 0, 0, 0);
    int n = 4;
    Color surround[4] = { clear, clear, clear, clear };
    b.SetSurroundColors(surround, &n);
    REAL f = REAL(r / (r + kGlow)) * 0.85f;
    b.SetFocusScales(f, f);
    g.FillPolygon(&b, d, 4);
}

// ---- glyphs (k = scale, 1 = a full-size button) ----

void DrawGear(Graphics& g, PointF c, const Color& col, float k = 1) {
    Pen teeth(col, 4.0f * k);
    for (int i = 0; i < 8; ++i) {
        double a = i * 3.14159265 / 4;
        g.DrawLine(&teeth, c.X + REAL(6 * k * cos(a)), c.Y + REAL(6 * k * sin(a)),
                           c.X + REAL(10 * k * cos(a)), c.Y + REAL(10 * k * sin(a)));
    }
    Pen ring(col, 2.5f * k);
    g.DrawEllipse(&ring, c.X - 6.5f * k, c.Y - 6.5f * k, 13.0f * k, 13.0f * k);
}

void DrawPencil(Graphics& g, PointF c, const Color& col) {
    Pen body(col, 5.0f);
    body.SetStartCap(LineCapFlat);
    g.DrawLine(&body, c.X + 8, c.Y - 8, c.X - 4, c.Y + 4);
    SolidBrush tip(col);
    PointF t[3] = { {c.X - 5.5f, c.Y + 0.5f}, {c.X - 0.5f, c.Y + 5.5f}, {c.X - 9, c.Y + 9} };
    g.FillPolygon(&tip, t, 3);
}

// Mini monitor with `area` filled (zone glyph). Picker = top-left quarter filled.
void DrawMiniMap(Graphics& g, PointF c, const Color& col, const Color& fillCol, wt::NRect area, float k = 1) {
    RectF r(c.X - 10 * k, c.Y - 7.5f * k, 20 * k, 15 * k);
    SolidBrush fill(fillCol);
    g.FillRectangle(&fill, REAL(r.X + area.x * r.Width), REAL(r.Y + area.y * r.Height),
                    REAL(area.w * r.Width), REAL(area.h * r.Height));
    Pen pen(col, 1.6f);
    g.DrawRectangle(&pen, r);
}

void DrawPickerGlyph(Graphics& g, PointF c, const Color& col) {
    DrawMiniMap(g, c, col, col, { 0, 0, 0.5, 0.5 });
    Pen pen(col, 1.6f);
    g.DrawLine(&pen, c.X, c.Y - 7.5f, c.X, c.Y + 7.5f);
    g.DrawLine(&pen, c.X - 10, c.Y, c.X + 10, c.Y);
}

// Door, slightly open: frame, a door leaf swung in, and a knob.
void DrawDoor(Graphics& g, PointF c, const Color& col) {
    Pen frame(col, 1.8f);
    g.DrawRectangle(&frame, c.X - 7, c.Y - 10, 14.0f, 20.0f);
    SolidBrush leaf(col);
    PointF d[4] = { {c.X - 7, c.Y - 10}, {c.X + 3, c.Y - 7}, {c.X + 3, c.Y + 13}, {c.X - 7, c.Y + 10} };
    g.FillPolygon(&leaf, d, 4);
    SolidBrush knob(theme::MenuButton);
    g.FillEllipse(&knob, c.X - 0.5f, c.Y + 0.5f, 2.6f, 2.6f);
}

void DrawCross(Graphics& g, PointF c, const Color& col, float k = 1) {
    Pen x(col, 3.0f * k);
    g.DrawLine(&x, c.X - 7 * k, c.Y - 7 * k, c.X + 7 * k, c.Y + 7 * k);
    g.DrawLine(&x, c.X + 7 * k, c.Y - 7 * k, c.X - 7 * k, c.Y + 7 * k);
}

void DrawSnapGlyph(Graphics& g, PointF c, const Color& col) {   // a window snapped into the left half
    Pen pen(col, 1.6f);
    g.DrawRectangle(&pen, c.X - 10, c.Y - 7.5f, 20.0f, 15.0f);
    SolidBrush fill(col);
    g.FillRectangle(&fill, c.X - 10, c.Y - 7.5f, 9.0f, 15.0f);
    Pen arrow(col, 2.0f);
    g.DrawLine(&arrow, c.X + 6, c.Y, c.X + 1.5f, c.Y);
    g.DrawLine(&arrow, c.X + 3.5f, c.Y - 2.5f, c.X + 1.5f, c.Y);
    g.DrawLine(&arrow, c.X + 3.5f, c.Y + 2.5f, c.X + 1.5f, c.Y);
}

// A new window settling into its slot: dashed zone outline, the window inside it.
void DrawAutoAlignGlyph(Graphics& g, PointF c, const Color& col) {
    Pen dash(col, 1.4f);
    dash.SetDashStyle(DashStyleDash);
    g.DrawRectangle(&dash, c.X - 10, c.Y - 8, 20.0f, 15.0f);
    SolidBrush fill(col);
    g.FillRectangle(&fill, c.X - 6.5f, c.Y - 4.5f, 13.0f, 8.0f);
    Pen arrow(col, 1.6f);
    g.DrawLine(&arrow, c.X + 10, c.Y - 8, c.X + 6.5f, c.Y - 4.5f);
}

void DrawPowerGlyph(Graphics& g, PointF c, const Color& col) {
    Pen pen(col, 2.4f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawArc(&pen, c.X - 8, c.Y - 7, 16.0f, 16.0f, -55, 290);
    g.DrawLine(&pen, c.X, c.Y - 10, c.X, c.Y - 1);
}

void DrawKeyboardGlyph(Graphics& g, PointF c, const Color& col) {
    Pen pen(col, 1.6f);
    g.DrawRectangle(&pen, c.X - 11, c.Y - 7, 22.0f, 14.0f);
    SolidBrush dot(col);
    for (int row = 0; row < 2; ++row)
        for (int i = 0; i < 4; ++i)
            g.FillRectangle(&dot, c.X - 8 + i * 4.5f, c.Y - 4 + row * 4.0f, 2.5f, 2.5f);
    g.FillRectangle(&dot, c.X - 5, c.Y + 3.5f, 10.0f, 1.8f);
}

void DrawBack(Graphics& g, PointF c, const Color& col, float k = 1) {
    Pen pen(col, 3.0f * k);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    PointF p[3] = { {c.X + 3 * k, c.Y - 7 * k}, {c.X - 4 * k, c.Y}, {c.X + 3 * k, c.Y + 7 * k} };
    g.DrawLines(&pen, p, 3);
}

void DrawReset(Graphics& g, PointF c, const Color& col, float k = 1) {
    Pen pen(col, 2.2f * k);
    g.DrawArc(&pen, c.X - 6 * k, c.Y - 6 * k, 12 * k, 12 * k, -60, 300);
    SolidBrush head(col);
    PointF t[3] = { {c.X + 1 * k, c.Y - 9.5f * k}, {c.X + 6.5f * k, c.Y - 5.5f * k}, {c.X + 0.5f * k, c.Y - 2.5f * k} };
    g.FillPolygon(&head, t, 3);
}

void DrawEmptySlot(Graphics& g, PointF c, float r) {
    PointF d[4];
    Diamond(c, r, d);
    SolidBrush b(theme::MenuSlot);
    g.FillPolygon(&b, d, 4);
}
}

CTrayMenuWnd* CTrayMenuWnd::self_ = nullptr;

BEGIN_MESSAGE_MAP(CTrayMenuWnd, CLayeredWnd)
    ON_WM_MOUSEMOVE()
    ON_WM_MOUSELEAVE()
    ON_WM_LBUTTONUP()
    ON_WM_ACTIVATE()
    ON_WM_DESTROY()
END_MESSAGE_MAP()

bool CTrayMenuWnd::Create(CWnd* notify) {
    notify_ = notify;
    self_ = this;
    return CreateLayered(0, notify);
}

void CTrayMenuWnd::OnDestroy() {
    if (kbHook_) { ::UnhookWindowsHookEx(kbHook_); kbHook_ = nullptr; }
    CLayeredWnd::OnDestroy();
}

void CTrayMenuWnd::SetState(bool snapping, bool startup, bool autoAlign) {
    snapping_ = snapping;
    startup_ = startup;
    autoAlign_ = autoAlign;
    if (IsShown()) { BuildPage(); Render(); }
}

void CTrayMenuWnd::SetShortcuts(std::vector<Shortcut> list) {
    shortcuts_ = std::move(list);
    pickerText_.clear();
    for (const auto& s : shortcuts_)
        if (s.picker) pickerText_ = winutil::FormatHotkey(s.hotkey);
    if (IsShown()) { BuildPage(); Render(); }
}

void CTrayMenuWnd::SetColors(unsigned accent, unsigned frame) {
    accent_ = accent;
    frame_ = frame;
    if (IsShown()) { BuildPage(); Render(); }
}

void CTrayMenuWnd::SetEditActive(bool on) {
    editActive_ = on;
    if (IsShown()) { BuildPage(); Render(); }
}

void CTrayMenuWnd::ShowNear(CPoint anchor) {
    anchor_ = anchor;
    StopListening();
    settingsOnly_ = false;
    Open(Page::Main);
    FadeIn();
    SetForegroundWindow();
}

void CTrayMenuWnd::ShowSettings(CPoint anchor) {
    anchor_ = anchor;
    StopListening();
    settingsOnly_ = true;
    Open(Page::Settings);
    FadeIn();
    SetForegroundWindow();
}

void CTrayMenuWnd::OnHidden() {
    if (Previews(page_)) { notify_->PostMessage(WM_TRAYMENU_OPACITY, 2); page_ = Page::Main; }
}

// Opacity page: hovering a level previews it, leaving the levels shows the current setting again.
void CTrayMenuWnd::PreviewHot() {
    if (page_ != Page::Opacity) return;
    // Only a hovered level changes the preview; gaps between buttons keep the last one (no flicker).
    if (hot_ >= 0 && items_[hot_].kind == Kind::OpacityLevel)
        notify_->PostMessage(WM_TRAYMENU_OPACITY, 0, items_[hot_].arg);
}

void CTrayMenuWnd::Close() {
    StopListening();
    FadeOut();
}

void CTrayMenuWnd::Open(Page p) {
    // The opacity page shows the overlay behind it as a live preview.
    // Opacity and colour pages show the overlay behind them (colours: with a sample zone + window).
    if (Previews(p) && !Previews(page_)) notify_->SendMessage(WM_TRAYMENU_OPACITY, p == Page::Opacity ? 0 : 3, opacity_);
    if (!Previews(p) && Previews(page_)) notify_->PostMessage(WM_TRAYMENU_OPACITY, 2);
    page_ = p;
    hot_ = -1;
    BuildPage();
    Render();
}

// Lays out the current page around (0,0), then places the window: page centred on the mouse x,
// bottom just above the mouse, pushed inside the work area if it doesn't fit.
void CTrayMenuWnd::BuildPage() {
    items_.clear();
    slots_.clear();
    containerR_ = 0;
    title_.clear();

    // n x n lattice turned 45 degrees: slot (u, v) sits at ((u - v) * step, (u + v - (n - 1)) * step).
    auto lattice = [&](int n, float step) {
        std::vector<PointF> pts;
        for (int sum = 0; sum <= 2 * (n - 1); ++sum)
            for (int v = (std::min)(sum, n - 1); v >= 0; --v) {   // left to right along each row
                int u = sum - v;
                if (u >= n) continue;
                pts.push_back(PointF((u - v) * step, (sum - (n - 1)) * step));
            }
        containerR_ = (n - 1) * step + (step == kStep ? kR : kSwatchR) + kContainerPad;
        return pts;
    };

    switch (page_) {
    case Page::Main: {
        // Zig-zag: even buttons on the top row, odd ones on the bottom row; group centred on x = 0.
        Kind kinds[4] = { Kind::Picker, Kind::Settings, Kind::Edit, Kind::Exit };
        for (int b = 0; b < 4; ++b) {
            Item it{ kinds[b], (b - 1.5f) * kStep, (b % 2 - 0.5f) * kStep, kR };
            switch (kinds[b]) {
            case Kind::Picker:   it.caption = L"Zone picker" + (pickerText_.empty() ? L"" : L"  " + pickerText_); break;
            case Kind::Settings: it.caption = L"Settings"; break;
            case Kind::Edit:     it.caption = editActive_ ? L"Apply & close" : L"Edit zones"; break;
            default:             it.caption = L"Exit"; break;
            }
            items_.push_back(it);
        }
        break;
    }
    case Page::Settings: {
        title_ = L"Settings";
        auto pts = lattice(3, kStep);   // rows: 1, 2, 3, 2, 1
        auto put = [&](int i, Kind k, std::wstring cap) { items_.push_back({ k, pts[i].X, pts[i].Y, kR, 0, std::move(cap) }); };
        put(0, Kind::Startup, startup_ ? L"Start with Windows: on" : L"Start with Windows: off");
        put(1, Kind::Snap, snapping_ ? L"Snapping: on" : L"Snapping: off");
        put(2, Kind::AccentNav, L"Accent colour  " + Hex(accent_));
        put(3, Kind::AutoAlign, autoAlign_ ? L"Auto-align new windows: on" : L"Auto-align new windows: off");
        put(5, Kind::FrameNav, L"Window frame colour  " + Hex(frame_));
        put(6, Kind::ShortcutsNav, L"Shortcuts");
        put(7, Kind::OpacityNav, L"Overlay opacity  " + std::to_wstring((opacity_ * 100 + 127) / 255) + L"%");
        put(8, Kind::Back, L"Back");
        put(4, Kind::Emblem, L"");   // the page's own gear, not a button
        break;
    }
    case Page::Shortcuts: {
        title_ = L"Shortcuts";
        auto pts = lattice(4, kStep);   // rows: 1, 2, 3, 4, 3, 2, 1 -> 10 slots above the middle row's end
        int used = 0;
        for (int i = 0; i < (int)shortcuts_.size() && used < (int)pts.size() - 1; ++i, ++used) {
            const auto& s = shortcuts_[i];
            std::wstring key = (s.hotkey.vk == 0 && s.hotkey.mods == 0) ? L"none" : winutil::FormatHotkey(s.hotkey);
            std::wstring cap = (listening_ == i)
                ? (listenNeedsMod_ ? L"One modifier alone is too easy to hit: use 2+, or a key" : L"Press keys \x2022 Del clears \x2022 Esc cancels")
                : s.name + L":  " + key;
            items_.push_back({ Kind::Shortcut, pts[used].X, pts[used].Y, kR, i, cap });
        }
        for (int i = used; i < (int)pts.size() - 1; ++i) slots_.push_back(pts[i]);
        items_.push_back({ Kind::Back, pts.back().X, pts.back().Y, kR, 0, L"Back" });
        break;
    }
    case Page::Opacity: {
        title_ = L"Overlay opacity";
        auto pts = lattice(3, kStep);
        for (int i = 0; i < 8; ++i) {
            PointF p = pts[kOpacitySlot[i]];
            items_.push_back({ Kind::OpacityLevel, p.X, p.Y, kR, PctToAlpha(kOpacityPct[i]),
                               std::to_wstring(kOpacityPct[i]) + L"%" });
        }
        items_.push_back({ Kind::Back, pts[8].X, pts[8].Y, kR, 0, L"Back" });
        break;
    }
    case Page::Accent:
    case Page::Frame: {
        const bool accent = page_ == Page::Accent;
        title_ = accent ? L"Accent colour" : L"Window frame colour";
        // Palette lattice: u = hue, v = lightness, so each hue runs down-left and each lightness down-right.
        for (int u = 0; u < kPalN; ++u)
            for (int v = 0; v < kPalN; ++v) {
                PointF p((u - v) * kSwatchStep, (u + v - (kPalN - 1)) * kSwatchStep);
                if (v == kPalN - 1 && u >= kPalN - 2) {   // bottom-right corner: reset + back
                    if (u == kPalN - 2) items_.push_back({ Kind::Reset, p.X, p.Y, kSwatchR, 0, L"Reset to default" });
                    else items_.push_back({ Kind::Back, p.X, p.Y, kSwatchR, 0, L"Back" });
                    continue;
                }
                ARGB c = v < kPalN - 1 ? Hsl(kHues[u], 0.55f, kLights[v]) : Color::MakeARGB(255, kGreys[u], kGreys[u], kGreys[u]);
                items_.push_back({ Kind::Swatch, p.X, p.Y, kSwatchR, int(c), Hex(c) });
            }
        containerR_ = (kPalN - 1) * kSwatchStep + kSwatchR + kContainerPad;
        break;
    }
    }

    // Bounding box of the diamonds (+ glow), then room for captions.
    float l = 0, t = 0, r = 0, b = 0;
    auto grow = [&](float x, float y, float rad) {
        l = (std::min)(l, x - rad); r = (std::max)(r, x + rad);
        t = (std::min)(t, y - rad); b = (std::max)(b, y + rad);
    };
    for (const auto& it : items_) grow(it.x, it.y, it.r + kGlow);
    if (containerR_ > 0) grow(0, 0, containerR_ + 2);
    CRect core(int(std::floor(l)), int(std::floor(t)), int(std::ceil(r)), int(std::ceil(b)));

    MONITORINFO mi{ sizeof mi };
    ::GetMonitorInfoW(::MonitorFromPoint(anchor_, MONITOR_DEFAULTTONEAREST), &mi);
    CRect wa(mi.rcWork), mon(mi.rcMonitor);

    // Page centre on screen: x = mouse x, the diamonds end 12px above the mouse.
    CPoint centre(anchor_.x, anchor_.y - 12 - core.bottom);
    if (centre.y + core.top < wa.top) centre.y = anchor_.y + 12 - core.top;    // taskbar at the top
    // Keep the diamonds themselves on the work area (only shifts when they'd be cut off).
    if (centre.x + core.right > wa.right) centre.x = wa.right - core.right;
    if (centre.x + core.left < wa.left) centre.x = wa.left - core.left;
    if (centre.y + core.bottom > wa.bottom) centre.y = wa.bottom - core.bottom;
    if (centre.y + core.top < wa.top) centre.y = wa.top - core.top;

    CRect win(core);
    win.InflateRect(kCaptionPadX, kCaptionH);
    win.OffsetRect(centre);
    frameRect_ = win;
    origin_ = PointF(REAL(centre.x - win.left), REAL(centre.y - win.top));
    visible_ = mon;
    visible_.OffsetRect(-win.left, -win.top);
}

int CTrayMenuWnd::HitTest(CPoint p) const {
    for (int i = 0; i < (int)items_.size(); ++i) {
        const Item& it = items_[i];
        if (it.kind == Kind::Emblem) continue;
        PointF c = ToLocal(it.x, it.y);
        if (std::abs(p.x - c.X) + std::abs(p.y - c.Y) <= it.r) return i;   // inside the diamond
    }
    return -1;
}

void CTrayMenuWnd::OnMouseMove(UINT, CPoint pt) {
    if (!tracking_) {
        TRACKMOUSEEVENT tme{ sizeof tme, TME_LEAVE, m_hWnd, 0 };
        tracking_ = ::TrackMouseEvent(&tme) != FALSE;
    }
    int h = HitTest(pt);
    if (h != hot_) { hot_ = h; Render(); PreviewHot(); }
}

void CTrayMenuWnd::OnMouseLeave() {
    tracking_ = false;
    if (hot_ != -1) { hot_ = -1; Render(); PreviewHot(); }
}

void CTrayMenuWnd::OnLButtonUp(UINT, CPoint pt) {
    int i = HitTest(pt);
    if (i < 0) return;
    const Item it = items_[i];
    if (listening_ >= 0 && !(it.kind == Kind::Shortcut && it.arg == listening_)) StopListening();

    switch (it.kind) {
    case Kind::Picker:  Close(); notify_->PostMessage(WM_TRAYMENU_COMMAND, Picker); break;
    case Kind::Edit:    if (!editActive_) Close(); notify_->PostMessage(WM_TRAYMENU_COMMAND, Edit); break;
    case Kind::Exit:    Close(); notify_->PostMessage(WM_TRAYMENU_COMMAND, Exit); break;
    case Kind::Settings: Open(Page::Settings); break;
    case Kind::Snap:    notify_->PostMessage(WM_TRAYMENU_COMMAND, ToggleSnap); break;
    case Kind::Startup: notify_->PostMessage(WM_TRAYMENU_COMMAND, ToggleStartup); break;
    case Kind::AutoAlign: notify_->PostMessage(WM_TRAYMENU_COMMAND, ToggleAutoAlign); break;
    case Kind::ShortcutsNav: Open(Page::Shortcuts); break;
    case Kind::AccentNav: Open(Page::Accent); break;
    case Kind::FrameNav:  Open(Page::Frame); break;
    case Kind::OpacityNav: Open(Page::Opacity); break;
    case Kind::OpacityLevel: notify_->PostMessage(WM_TRAYMENU_OPACITY, 1, it.arg); break;
    case Kind::Back:
        if (page_ != Page::Settings) Open(Page::Settings);
        else if (settingsOnly_) Close();   // came from the picker overlay: no main menu
        else Open(Page::Main);
        break;
    case Kind::Shortcut:
        if (listening_ == it.arg) StopListening(); else StartListening(it.arg);
        BuildPage(); Render();
        break;
    case Kind::Swatch:
    case Kind::Reset: {
        const bool accent = page_ == Page::Accent;
        ARGB c = it.kind == Kind::Swatch ? ARGB(unsigned(it.arg)) : (accent ? theme::DefaultAccent : theme::DefaultFrame);
        notify_->PostMessage(WM_TRAYMENU_COLOR, accent ? 0 : 1, LPARAM(c));
        break;
    }
    default: break;
    }
}

void CTrayMenuWnd::OnActivate(UINT state, CWnd* other, BOOL minimized) {
    CLayeredWnd::OnActivate(state, other, minimized);
    if (state == WA_INACTIVE && IsShown()) {
        StopListening();
        if (!editActive_ || page_ != Page::Main) {   // click elsewhere closes it (pinned while editing)
            if (editActive_) Open(Page::Main); else FadeOut();
        }
    }
}

// ---------- recording a shortcut ----------
// A low-level hook so combos the shell owns (Win+X, Win+...) get recorded instead of firing.

void CTrayMenuWnd::StartListening(int index) {
    listening_ = index;
    listenMods_ = 0;
    listenNeedsMod_ = false;
    if (!kbHook_) kbHook_ = ::SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, ::GetModuleHandleW(nullptr), 0);
    notify_->SendMessage(WM_TRAYMENU_LISTEN, 1);
}

void CTrayMenuWnd::StopListening(bool notifyOwner) {
    if (listening_ < 0) return;
    listening_ = -1;
    if (kbHook_) { ::UnhookWindowsHookEx(kbHook_); kbHook_ = nullptr; }
    if (notifyOwner) notify_->PostMessage(WM_TRAYMENU_LISTEN, 0);
    if (IsShown()) { BuildPage(); Render(); }
}

LRESULT CALLBACK CTrayMenuWnd::KeyboardProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && self_ && self_->listening_ >= 0) {
        auto* k = reinterpret_cast<KBDLLHOOKSTRUCT*>(lp);
        bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
        if (self_->OnListenKey(k->vkCode, down)) return 1;   // swallow everything while recording
    }
    return ::CallNextHookEx(nullptr, code, wp, lp);
}

bool CTrayMenuWnd::OnListenKey(DWORD vk, bool down) {
    if (int bit = ModBit(vk)) {   // modifiers are swallowed too, so track them ourselves
        if (down) { if (!listenMods_) { listenPeak_ = 0; listenOther_ = false; } listenMods_ |= bit; listenPeak_ |= listenMods_; }
        else {
            listenMods_ &= ~bit;
            // The picker can be modifiers alone (e.g. Ctrl+Alt+Win): recorded when they're let go.
            int n = 0;
            for (int b = listenPeak_; b; b &= b - 1) ++n;
            if (!listenMods_ && !listenOther_ && shortcuts_[listening_].picker) {
                if (n >= 2) {
                    notify_->PostMessage(WM_TRAYMENU_SHORTCUT, listening_, MAKELPARAM(0, listenPeak_));
                    StopListening();
                } else if (n == 1) { listenNeedsMod_ = true; BuildPage(); Render(); }
            }
        }
        return true;
    }
    if (!down) return true;
    listenOther_ = true;
    const int idx = listening_;
    if (vk == VK_ESCAPE && listenMods_ == 0) { StopListening(); return true; }
    wt::Hotkey hk{ int(vk), listenMods_ };
    if ((vk == VK_DELETE || vk == VK_BACK) && listenMods_ == 0) hk = {};
    notify_->PostMessage(WM_TRAYMENU_SHORTCUT, idx, MAKELPARAM(hk.vk, hk.mods));
    StopListening();
    return true;
}

// ---------- drawing ----------

void CTrayMenuWnd::DrawItem(Graphics& g, const Item& it, bool hot) {
    PointF c = ToLocal(it.x, it.y);
    PointF d[4];
    Diamond(c, it.r, d);
    if (it.kind != Kind::Emblem) DrawGlow(g, c, it.r);

    const bool listening = it.kind == Kind::Shortcut && it.arg == listening_;
    const bool lit = (it.kind == Kind::Edit && editActive_) || listening;

    if (it.kind == Kind::Emblem) {   // page marker, not a button: flat, faint, no glow
        SolidBrush fill(theme::MenuSlot);
        g.FillPolygon(&fill, d, 4);
        DrawGear(g, c, Color(55, 220, 220, 225));
        return;
    }
    if (it.kind == Kind::Swatch) {
        const bool current = unsigned(it.arg) == (page_ == Page::Accent ? accent_ : frame_);
        SolidBrush fill{ Color(ARGB(unsigned(it.arg))) };
        g.FillPolygon(&fill, d, 4);
        if (current || hot) {
            Pen ring(current ? Color(255, 255, 255, 255) : Color(200, 255, 255, 255), current ? 2.5f : 1.5f);
            PointF in[4];
            Diamond(c, it.r - 1.5f, in);
            g.DrawPolygon(&ring, in, 4);
        }
        return;
    }

    SolidBrush fill(lit ? theme::Accent : hot ? theme::MenuButtonHot : theme::MenuButton);
    g.FillPolygon(&fill, d, 4);
    Pen border(lit || hot ? theme::Accent : theme::MenuBorder, 1.5f);
    g.DrawPolygon(&border, d, 4);

    const Color& glyph = lit ? theme::Background : hot ? theme::Accent : theme::MenuGlyph;
    const Color dim(110, glyph.GetR(), glyph.GetG(), glyph.GetB());
    const float k = it.r / kR;
    switch (it.kind) {
    case Kind::Picker:   DrawPickerGlyph(g, c, glyph); break;
    case Kind::Settings: DrawGear(g, c, glyph); break;
    case Kind::Emblem:   DrawGear(g, c, dim); break;   // greyed out: just marks the page
    case Kind::Edit:     DrawPencil(g, c, glyph); break;
    case Kind::Exit:     DrawDoor(g, c, glyph); break;
    case Kind::Back:     DrawBack(g, c, glyph, k); break;
    case Kind::Reset:    DrawReset(g, c, glyph, k); break;
    case Kind::ShortcutsNav: DrawKeyboardGlyph(g, c, glyph); break;
    case Kind::OpacityNav: DrawPixelGradient(g, c, glyph); break;
    case Kind::OpacityLevel: {   // the value itself
        FontFamily ff(L"Segoe UI");
        Font font(&ff, 11, FontStyleBold, UnitPixel);
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentCenter);
        fmt.SetLineAlignment(StringAlignmentCenter);
        SolidBrush t(glyph);
        g.DrawString(it.caption.c_str(), -1, &font, RectF(c.X - 20, c.Y - 8, 40, 16), &fmt, &t);
        if (std::abs(it.arg - opacity_) <= 2) {
            Pen ring(theme::Text, 2.0f);
            PointF out[4];
            Diamond(c, it.r - 3, out);
            g.DrawPolygon(&ring, out, 4);
        }
        break;
    }
    case Kind::Snap:
    case Kind::Startup:
    case Kind::AutoAlign: {
        const bool on = it.kind == Kind::Snap ? snapping_ : it.kind == Kind::Startup ? startup_ : autoAlign_;
        const Color& col = on ? (hot ? theme::Accent : glyph) : dim;
        if (it.kind == Kind::Snap) DrawSnapGlyph(g, c, col);
        else if (it.kind == Kind::Startup) DrawPowerGlyph(g, c, col);
        else DrawAutoAlignGlyph(g, c, col);
        // state pip in the bottom tip: accent = on, hollow = off
        PointF pip[4];
        Diamond(PointF(c.X, c.Y + it.r - 7), 3.5f, pip);
        if (on) { SolidBrush p(theme::Accent); g.FillPolygon(&p, pip, 4); }
        else { Pen p(theme::MenuBorder, 1.2f); g.DrawPolygon(&p, pip, 4); }
        break;
    }
    case Kind::AccentNav:
    case Kind::FrameNav: {   // swatch of the current colour
        PointF in[4];
        Diamond(c, 11, in);
        if (it.kind == Kind::AccentNav) { SolidBrush s{ Color(ARGB(accent_)) }; g.FillPolygon(&s, in, 4); }
        else { Pen s(Color(ARGB(frame_)), 3.0f); g.DrawPolygon(&s, in, 4); }
        break;
    }
    case Kind::Shortcut: {
        const Shortcut& s = shortcuts_[it.arg];
        PointF top(c.X, c.Y - 4);
        if (s.picker) DrawPickerGlyph(g, PointF(c.X, c.Y - 4), glyph);
        else DrawMiniMap(g, top, glyph, lit ? theme::Background : hot ? theme::Accent : Color(200, 150, 150, 160), s.area, 0.75f);
        // key under the map
        // Key under the map; long combos shortened to modifier initials (C+W+X), full text in the caption.
        std::wstring key = (s.hotkey.vk == 0 && s.hotkey.mods == 0) ? L"\x2013" : winutil::FormatHotkey(s.hotkey);
        if (key.size() > 7 && s.hotkey.vk) {
            wt::Hotkey bare{ s.hotkey.vk, 0 };
            key.clear();
            if (s.hotkey.mods & wt::ModCtrl) key += L"C+";
            if (s.hotkey.mods & wt::ModAlt) key += L"A+";
            if (s.hotkey.mods & wt::ModShift) key += L"S+";
            if (s.hotkey.mods & wt::ModWin) key += L"W+";
            key += winutil::FormatHotkey(bare);
            if (key.size() > 8) key = key.substr(0, 7) + L"\x2026";
        }
        FontFamily ff(L"Segoe UI");
        Font font(&ff, 8.5f, FontStyleBold, UnitPixel);
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentCenter);
        SolidBrush text(glyph);
        g.DrawString(key.c_str(), -1, &font, RectF(c.X - 20, c.Y + 4, 40, 12), &fmt, &text);
        break;
    }
    default: break;
    }
}

// Glowing text, no box: a soft dark halo under the letters. Kept inside the monitor.
void CTrayMenuWnd::DrawCaption(Graphics& g, const std::wstring& text, PointF at, bool above) {
    FontFamily ff(L"Segoe UI");
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentCenter);
    GraphicsPath path;
    path.AddString(text.c_str(), -1, &ff, FontStyleRegular, 13, RectF(at.X - 300, 0, 600, 20), &fmt);
    RectF b;
    path.GetBounds(&b);
    REAL y = above ? at.Y - 8 - b.GetBottom() : at.Y + 8 - b.Y;
    REAL x = 0;
    if (b.X + x < visible_.left + 6) x = visible_.left + 6 - b.X;
    if (b.GetRight() + x > visible_.right - 6) x = visible_.right - 6 - b.GetRight();
    Matrix m;
    m.Translate(x, y);
    path.Transform(&m);

    Pen halo1(Color(60, 0, 0, 0), 9.0f), halo2(Color(110, 0, 0, 0), 5.0f);
    halo1.SetLineJoin(LineJoinRound);
    halo2.SetLineJoin(LineJoinRound);
    g.DrawPath(&halo1, &path);
    g.DrawPath(&halo2, &path);
    SolidBrush fill(theme::Text);
    g.FillPath(&fill, &path);
}

void CTrayMenuWnd::Render() {
    HDC dc = BeginFrame(frameRect_);
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

    // The big page diamond the buttons are folded into.
    if (containerR_ > 0) {
        PointF d[4];
        Diamond(origin_, containerR_, d);
        DrawGlow(g, origin_, containerR_);
        SolidBrush bg(Color(235, 16, 16, 19));
        g.FillPolygon(&bg, d, 4);
        Pen edge(theme::MenuContainer, 1.5f);
        g.DrawPolygon(&edge, d, 4);
        PointF in[4];
        Diamond(origin_, containerR_ - 5, in);
        Pen inner(Color(50, theme::Accent.GetR(), theme::Accent.GetG(), theme::Accent.GetB()), 1.0f);
        g.DrawPolygon(&inner, in, 4);
    }
    for (const auto& s : slots_) DrawEmptySlot(g, ToLocal(s.X, s.Y), kR);
    for (int i = 0; i < (int)items_.size(); ++i) DrawItem(g, items_[i], i == hot_);

    // Caption: hovered item, else the recording / editing state, else the page title.
    int cap = hot_;
    if (cap < 0)
        for (int i = 0; i < (int)items_.size(); ++i)
            if ((items_[i].kind == Kind::Shortcut && items_[i].arg == listening_) ||
                (items_[i].kind == Kind::Edit && editActive_)) cap = i;
    if (page_ == Page::Main) {
        if (cap >= 0) {
            const Item& it = items_[cap];
            std::wstring text = it.kind == Kind::Edit && editActive_ && cap != hot_ ? L"Editing\x2026" : it.caption;
            const bool above = it.y < 0;   // top row: above, bottom row: below
            PointF c = ToLocal(it.x, it.y);
            DrawCaption(g, text, PointF(c.X, above ? c.Y - it.r : c.Y + it.r), above);
        }
    } else {
        // Pages: title above the container, the hovered item's caption below it.
        DrawCaption(g, title_, PointF(origin_.X, origin_.Y - containerR_), true);
        if (cap >= 0) DrawCaption(g, items_[cap].caption, PointF(origin_.X, origin_.Y + containerR_), false);
    }
    EndFrame();
}
