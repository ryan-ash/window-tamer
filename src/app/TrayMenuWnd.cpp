#include "pch.h"
#include "TrayMenuWnd.h"
#include "Theme.h"

using namespace Gdiplus;

namespace {
// Diamonds tile in a zig-zag: even buttons on the top row, odd ones on the bottom row,
// each nested into the gap of its neighbours. Captions go above the top row / below the bottom row.
constexpr int kR = 24;              // diamond "radius"
constexpr int kGap = 4;             // space between neighbouring diamonds
constexpr int kStepX = kR + kGap;   // horizontal distance between centers
constexpr int kStepY = kR + kGap;   // vertical offset of the bottom row
constexpr int kCaptionH = 22;
constexpr int kPadX = 56;           // room for captions wider than a diamond
constexpr int kPadY = 6;
constexpr int kW = kPadX * 2 + kR * 2 + kStepX * 3;
constexpr int kH = kPadY * 2 + kCaptionH * 2 + kR * 2 + kStepY;
const wchar_t* kCaptions[] = { L"Zone picker", L"Settings", L"Edit zones", L"Exit" };
}

BEGIN_MESSAGE_MAP(CTrayMenuWnd, CLayeredWnd)
    ON_WM_MOUSEMOVE()
    ON_WM_MOUSELEAVE()
    ON_WM_LBUTTONUP()
    ON_WM_ACTIVATE()
END_MESSAGE_MAP()

bool CTrayMenuWnd::Create(CWnd* notify) {
    notify_ = notify;
    return CreateLayered(0, notify);
}

PointF CTrayMenuWnd::Center(int b) const {
    return PointF(REAL(kPadX + kR + b * kStepX), REAL(kPadY + kCaptionH + kR + (b % 2) * kStepY));
}

int CTrayMenuWnd::HitTest(CPoint p) const {
    for (int b = 0; b < Count; ++b) {
        PointF c = Center(b);
        if (std::abs(p.x - c.X) + std::abs(p.y - c.Y) <= kR) return b;   // inside the diamond
    }
    return -1;
}

void CTrayMenuWnd::ShowNear(CPoint anchor) {
    MONITORINFO mi{ sizeof mi };
    ::GetMonitorInfoW(::MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi);
    CRect wa(mi.rcWork);
    CRect r(CPoint(anchor.x - kW / 2, anchor.y - kH - 12), CSize(kW, kH));
    if (r.right > wa.right) r.OffsetRect(wa.right - r.right - 8, 0);
    if (r.left < wa.left) r.OffsetRect(wa.left - r.left + 8, 0);
    if (r.top < wa.top) r.OffsetRect(0, anchor.y + 12 - r.top);           // taskbar at the top
    if (r.bottom > wa.bottom) r.OffsetRect(0, wa.bottom - r.bottom - 8);
    frameRect_ = r;

    hot_ = -1;
    Render();
    FadeIn();
    SetForegroundWindow();
}

void CTrayMenuWnd::Close() { FadeOut(); }

void CTrayMenuWnd::SetEditActive(bool on) {
    editActive_ = on;
    if (IsShown()) Render();
}

void CTrayMenuWnd::OnMouseMove(UINT, CPoint pt) {
    if (!tracking_) {
        TRACKMOUSEEVENT tme{ sizeof tme, TME_LEAVE, m_hWnd, 0 };
        tracking_ = ::TrackMouseEvent(&tme) != FALSE;
    }
    int h = HitTest(pt);
    if (h != hot_) { hot_ = h; Render(); }
}

void CTrayMenuWnd::OnMouseLeave() {
    tracking_ = false;
    if (hot_ != -1) { hot_ = -1; Render(); }
}

void CTrayMenuWnd::OnLButtonUp(UINT, CPoint pt) {
    int b = HitTest(pt);
    if (b < 0) return;
    if (b == Picker || !(b == Edit || editActive_)) Close();   // the menu stays while editing
    notify_->PostMessage(WM_TRAYMENU_COMMAND, b);
}

void CTrayMenuWnd::OnActivate(UINT state, CWnd* other, BOOL minimized) {
    CLayeredWnd::OnActivate(state, other, minimized);
    if (state == WA_INACTIVE && !editActive_) Close();   // click elsewhere closes it
}

static void DrawGear(Graphics& g, PointF c, const Color& col) {
    Pen teeth(col, 4.0f);
    for (int i = 0; i < 8; ++i) {
        double a = i * 3.14159265 / 4;
        g.DrawLine(&teeth, c.X + REAL(6 * cos(a)), c.Y + REAL(6 * sin(a)),
                           c.X + REAL(10 * cos(a)), c.Y + REAL(10 * sin(a)));
    }
    Pen ring(col, 2.5f);
    g.DrawEllipse(&ring, c.X - 6.5f, c.Y - 6.5f, 13.0f, 13.0f);
}

static void DrawPencil(Graphics& g, PointF c, const Color& col) {
    Pen body(col, 5.0f);
    body.SetStartCap(LineCapFlat);
    g.DrawLine(&body, c.X + 8, c.Y - 8, c.X - 4, c.Y + 4);
    SolidBrush tip(col);
    PointF t[3] = { {c.X - 5.5f, c.Y + 0.5f}, {c.X - 0.5f, c.Y + 5.5f}, {c.X - 9, c.Y + 9} };
    g.FillPolygon(&tip, t, 3);
}

static void DrawPickerGlyph(Graphics& g, PointF c, const Color& col) {   // tiny monitor split in 4
    Pen pen(col, 1.8f);
    RectF r(c.X - 10, c.Y - 7.5f, 20, 15);
    g.DrawRectangle(&pen, r);
    g.DrawLine(&pen, c.X, r.Y, c.X, r.GetBottom());
    g.DrawLine(&pen, r.X, c.Y, r.GetRight(), c.Y);
    SolidBrush fill(col);
    g.FillRectangle(&fill, r.X, r.Y, 10.0f, 7.5f);
}

static void DrawCross(Graphics& g, PointF c, const Color& col) {
    Pen x(col, 3.0f);
    g.DrawLine(&x, c.X - 7, c.Y - 7, c.X + 7, c.Y + 7);
    g.DrawLine(&x, c.X + 7, c.Y - 7, c.X - 7, c.Y + 7);
}

void CTrayMenuWnd::Render() {
    HDC dc = BeginFrame(frameRect_);
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

    for (int b = 0; b < Count; ++b) {
        PointF c = Center(b);
        const bool lit = (b == Edit && editActive_);
        const bool hot = b == hot_;
        PointF d[4] = { {c.X, c.Y - kR}, {c.X + kR, c.Y}, {c.X, c.Y + kR}, {c.X - kR, c.Y} };
        PointF shadow[4] = { {d[0].X + 2, d[0].Y + 3}, {d[1].X + 2, d[1].Y + 3}, {d[2].X + 2, d[2].Y + 3}, {d[3].X + 2, d[3].Y + 3} };

        SolidBrush sh(theme::MenuShadow);
        g.FillPolygon(&sh, shadow, 4);
        SolidBrush fill(lit ? theme::Accent : hot ? theme::MenuButtonHot : theme::MenuButton);
        g.FillPolygon(&fill, d, 4);
        Pen border(lit || hot ? theme::Accent : theme::MenuBorder, 1.5f);
        g.DrawPolygon(&border, d, 4);

        const Color& glyph = lit ? theme::Background : hot ? theme::Accent : theme::MenuGlyph;
        if (b == Picker) DrawPickerGlyph(g, c, glyph);
        else if (b == Settings) DrawGear(g, c, glyph);
        else if (b == Edit) DrawPencil(g, c, glyph);
        else DrawCross(g, c, glyph);
    }

    // Caption for the hovered button: above it on the top row, below it on the bottom row.
    // While editing, the Edit button always shows its caption.
    int cap = hot_ >= 0 ? hot_ : editActive_ ? Edit : -1;
    if (cap >= 0) {
        std::wstring caption = cap == Edit && editActive_ ? (hot_ == Edit ? L"Apply & close" : L"Editing\x2026")
                             : cap == Picker && !pickerShortcut_.empty() ? std::wstring(kCaptions[cap]) + L"  (" + pickerShortcut_ + L")"
                             : kCaptions[cap];
        FontFamily ff(L"Segoe UI");
        Font font(&ff, 12, FontStyleRegular, UnitPixel);
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentCenter);
        PointF c = Center(cap);
        REAL y = cap % 2 == 0 ? c.Y - kR - kCaptionH + 2 : c.Y + kR + 4;
        RectF box(0, y, REAL(kW), REAL(kCaptionH - 4));
        RectF m;
        g.MeasureString(caption.c_str(), -1, &font, box, &fmt, &m);
        // centre on the button, but keep inside the window
        REAL shift = c.X - (m.X + m.Width / 2);
        shift = (std::max)(-m.X + 4, (std::min)(shift, REAL(kW) - m.GetRight() - 4));
        m.Offset(shift, 0);
        box.Offset(shift, 0);
        SolidBrush bg(theme::LabelBg), text(theme::Text);
        g.FillRectangle(&bg, m.X - 6, m.Y - 1, m.Width + 12, m.Height + 2);
        g.DrawString(caption.c_str(), -1, &font, box, &fmt, &text);
    }
    EndFrame();
}
