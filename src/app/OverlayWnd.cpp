#include "pch.h"
#include "OverlayWnd.h"
#include "Theme.h"

using namespace Gdiplus;

bool COverlayWnd::Create() {
    CString cls = AfxRegisterWndClass(0, ::LoadCursor(nullptr, IDC_ARROW));
    return CreateEx(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                    cls, L"WindowTamerOverlay", WS_POPUP, 0, 0, 1, 1, nullptr, 0) != FALSE;
}

void COverlayWnd::Show(const std::vector<wt::MonitorLayout>& layouts, const wt::SnapEngine& engine) {
    layouts_ = &layouts;
    engine_ = &engine;
    snap_ = {};
    virt_ = CRect(CPoint(::GetSystemMetrics(SM_XVIRTUALSCREEN), ::GetSystemMetrics(SM_YVIRTUALSCREEN)),
                  CSize(::GetSystemMetrics(SM_CXVIRTUALSCREEN), ::GetSystemMetrics(SM_CYVIRTUALSCREEN)));
    Render();
    ShowWindow(SW_SHOWNOACTIVATE);
}

static bool Same(const wt::SnapResult& a, const wt::SnapResult& b) {
    return a.kind == b.kind && a.zone == b.zone && a.monitor == b.monitor &&
           a.lineX == b.lineX && a.lineY == b.lineY && a.target == b.target;
}

void COverlayWnd::Update(const wt::SnapResult& snap) {
    if (Same(snap, snap_)) return;
    snap_ = snap;
    Render();
}

void COverlayWnd::Hide() {
    ShowWindow(SW_HIDE);
    layouts_ = nullptr;
}

static RectF Local(const wt::Rect& r, const CRect& virt) {
    return RectF(REAL(r.left - virt.left), REAL(r.top - virt.top), REAL(r.Width()), REAL(r.Height()));
}

void COverlayWnd::DrawRhombus(Graphics& g, const wt::MonitorLayout& m, const wt::Zone& z, bool active) {
    const wt::Rect zr = m.ZoneRect(z);
    const REAL cx = REAL(zr.CenterX() - virt_.left), cy = REAL(zr.CenterY() - virt_.top);
    const REAL R = REAL(engine_->Settings().iconRadiusPx);

    PointF diamond[4] = { {cx, cy - R}, {cx + R, cy}, {cx, cy + R}, {cx - R, cy} };
    SolidBrush fill(active ? theme::Accent : theme::IconFill);
    Pen border(active ? theme::Accent : theme::IconBorder, 2.0f);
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

    // Key label under the rhombus.
    if (z.hotkeyVk >= VK_NUMPAD0 && z.hotkeyVk <= VK_NUMPAD9) {
        wchar_t label[8];
        swprintf_s(label, L"%d", z.hotkeyVk - VK_NUMPAD0);
        FontFamily ff(L"Segoe UI");
        Font font(&ff, 13, FontStyleBold, UnitPixel);
        SolidBrush text(active ? theme::Accent : theme::Text);
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentCenter);
        g.DrawString(label, -1, &font, PointF(cx, cy + R + 4), &fmt, &text);
    }
}

void COverlayWnd::Render() {
    if (!layouts_ || virt_.IsRectEmpty()) return;
    const int W = virt_.Width(), H = virt_.Height();

    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB };
    void* bits = nullptr;
    HDC screen = ::GetDC(nullptr);
    HDC mem = ::CreateCompatibleDC(screen);
    HBITMAP dib = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = ::SelectObject(mem, dib);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.Clear(Color(0, 0, 0, 0));

        SolidBrush dim(theme::Dim);
        Pen guide(theme::Guide, 1.0f);
        Pen hot(theme::Accent, 3.0f);

        for (int mi = 0; mi < (int)layouts_->size(); ++mi) {
            const auto& m = (*layouts_)[mi];
            RectF area = Local(m.workArea, virt_);
            g.FillRectangle(&dim, area);

            for (int x : m.VerticalLines())
                g.DrawLine(&guide, REAL(x - virt_.left), area.Y, REAL(x - virt_.left), area.GetBottom());
            for (int y : m.HorizontalLines())
                g.DrawLine(&guide, area.X, REAL(y - virt_.top), area.GetRight(), REAL(y - virt_.top));

            if (snap_.monitor == mi && snap_.kind == wt::SnapKind::FillZone) {
                SolidBrush zoneFill(theme::ZoneHighlight);
                Pen zonePen(theme::Accent, 2.0f);
                RectF zr = Local(m.ZoneRect(m.zones[snap_.zone]), virt_);
                g.FillRectangle(&zoneFill, zr);
                g.DrawRectangle(&zonePen, zr);
            }
            if (snap_.monitor == mi && snap_.lineX)
                g.DrawLine(&hot, REAL(*snap_.lineX - virt_.left), area.Y, REAL(*snap_.lineX - virt_.left), area.GetBottom());
            if (snap_.monitor == mi && snap_.lineY)
                g.DrawLine(&hot, area.X, REAL(*snap_.lineY - virt_.top), area.GetRight(), REAL(*snap_.lineY - virt_.top));

            for (int zi = 0; zi < (int)m.zones.size(); ++zi)
                DrawRhombus(g, m, m.zones[zi],
                            snap_.kind == wt::SnapKind::FillZone && snap_.monitor == mi && snap_.zone == zi);
        }

        // Where the window will land.
        if (snap_.kind == wt::SnapKind::Edges) {
            Pen ghost(theme::Accent, 2.0f);
            ghost.SetDashStyle(DashStyleDash);
            g.DrawRectangle(&ghost, Local(snap_.target, virt_));
        }
    }

    POINT dst{ virt_.left, virt_.top }, src{ 0, 0 };
    SIZE size{ W, H };
    BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    ::UpdateLayeredWindow(m_hWnd, screen, &dst, &size, mem, &src, 0, &blend, ULW_ALPHA);

    ::SelectObject(mem, old);
    ::DeleteObject(dib);
    ::DeleteDC(mem);
    ::ReleaseDC(nullptr, screen);
}
