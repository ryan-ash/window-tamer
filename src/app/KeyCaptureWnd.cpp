#include "pch.h"
#include "KeyCaptureWnd.h"
#include "Theme.h"
#include "WinUtil.h"

using namespace Gdiplus;

namespace { constexpr int kW = 420, kH = 130; }

BEGIN_MESSAGE_MAP(CKeyCaptureWnd, CLayeredWnd)
    ON_WM_KEYDOWN()
    ON_WM_SYSKEYDOWN()
    ON_WM_ACTIVATE()
END_MESSAGE_MAP()

bool CKeyCaptureWnd::Create(CWnd* notify) {
    notify_ = notify;
    return CreateLayered(0, notify);
}

void CKeyCaptureWnd::Ask(const std::wstring& title, const wt::Hotkey& current) {
    title_ = title;
    current_ = current;
    needModifier_ = false;
    done_ = false;

    MONITORINFO mi{ sizeof mi };
    ::GetMonitorInfoW(::MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
    CRect wa(mi.rcWork);
    frameRect_ = CRect(CPoint(wa.CenterPoint().x - kW / 2, wa.CenterPoint().y - kH / 2), CSize(kW, kH));
    Render();
    FadeIn();
    SetForegroundWindow();
    SetFocus();
}

void CKeyCaptureWnd::Finish(const wt::Hotkey& hk) {
    if (done_) return;
    done_ = true;
    FadeOut();
    notify_->PostMessage(WM_KEYCAPTURE_DONE, WPARAM(hk.vk), LPARAM(hk.mods));
}

void CKeyCaptureWnd::OnKeyDown(UINT vk, UINT, UINT) {
    switch (vk) {
    case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LWIN: case VK_RWIN:
        return;
    case VK_ESCAPE:
        Finish({});
        return;
    }
    wt::Hotkey hk{ int(vk), winutil::CurrentModifiers(false) };
    // Global shortcuts need Ctrl, Alt or Win, or they'd swallow normal typing.
    if (!(hk.mods & (wt::ModCtrl | wt::ModAlt | wt::ModWin))) {
        needModifier_ = true;
        Render();
        return;
    }
    Finish(hk);
}

void CKeyCaptureWnd::OnSysKeyDown(UINT vk, UINT rep, UINT flags) { OnKeyDown(vk, rep, flags); }

void CKeyCaptureWnd::OnActivate(UINT state, CWnd* other, BOOL minimized) {
    CLayeredWnd::OnActivate(state, other, minimized);
    if (state == WA_INACTIVE) Finish({});   // clicking away cancels
}

void CKeyCaptureWnd::Render() {
    HDC dc = BeginFrame(frameRect_);
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

    SolidBrush bg(theme::Background);
    Pen border(theme::Accent, 1.5f);
    g.FillRectangle(&bg, 0, 0, kW, kH);
    g.DrawRectangle(&border, 0.75f, 0.75f, kW - 1.5f, kH - 1.5f);

    FontFamily ff(L"Segoe UI");
    Font title(&ff, 15, FontStyleBold, UnitPixel), body(&ff, 13, FontStyleRegular, UnitPixel);
    SolidBrush text(theme::Text), accent(theme::Accent), dim(theme::IconGlyph);
    g.DrawString(title_.c_str(), -1, &title, PointF(18, 16), &text);
    std::wstring cur = L"Current: " + winutil::FormatHotkey(current_);
    g.DrawString(cur.c_str(), -1, &body, PointF(18, 46), &accent);
    const wchar_t* hint = needModifier_ ? L"Needs Ctrl, Alt or Win in the combo. Try again, Esc cancels."
                                        : L"Press the new shortcut. Esc cancels.";
    g.DrawString(hint, -1, &body, PointF(18, 86), &dim);
    EndFrame();
}
