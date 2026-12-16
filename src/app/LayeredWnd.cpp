#include "pch.h"
#include "LayeredWnd.h"

namespace { constexpr UINT_PTR kFadeTimer = 0xFADE; }

BEGIN_MESSAGE_MAP(CLayeredWnd, CWnd)
    ON_WM_TIMER()
END_MESSAGE_MAP()

CLayeredWnd::~CLayeredWnd() { FreeFrame(); }

bool CLayeredWnd::CreateLayered(DWORD exStyle, CWnd* owner) {
    CString cls = AfxRegisterWndClass(CS_DBLCLKS, ::LoadCursor(nullptr, IDC_ARROW));
    return CreateEx(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | exStyle, cls, L"", WS_POPUP,
                    0, 0, 1, 1, owner ? owner->GetSafeHwnd() : nullptr, 0) != FALSE;
}

void CLayeredWnd::FreeFrame() {
    if (memDC_) {
        ::SelectObject(memDC_, oldBmp_);
        ::DeleteObject(bmp_);
        ::DeleteDC(memDC_);
    }
    memDC_ = nullptr; bmp_ = nullptr; bmpSize_ = {};
}

HDC CLayeredWnd::BeginFrame(const CRect& screenRect) {
    frameRect_ = screenRect;
    const CSize size = screenRect.Size();
    if (size != bmpSize_) {
        FreeFrame();
        BITMAPINFO bi{};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), size.cx, -size.cy, 1, 32, BI_RGB };
        void* bits = nullptr;
        HDC screen = ::GetDC(nullptr);
        memDC_ = ::CreateCompatibleDC(screen);
        bmp_ = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ::ReleaseDC(nullptr, screen);
        oldBmp_ = ::SelectObject(memDC_, bmp_);
        bmpSize_ = size;
    }
    BITMAP bm{};
    ::GetObject(bmp_, sizeof bm, &bm);
    memset(bm.bmBits, 0, size_t(bm.bmWidthBytes) * bm.bmHeight);
    return memDC_;
}

void CLayeredWnd::EndFrame() { Present(); }

void CLayeredWnd::Present() {
    if (!memDC_ || !m_hWnd) return;
    POINT dst{ frameRect_.left, frameRect_.top }, src{ 0, 0 };
    SIZE size{ bmpSize_.cx, bmpSize_.cy };
    BLENDFUNCTION blend{ AC_SRC_OVER, 0, BYTE(alpha_ * opacity_ / 255), AC_SRC_ALPHA };
    ::UpdateLayeredWindow(m_hWnd, nullptr, &dst, &size, memDC_, &src, 0, &blend, ULW_ALPHA);
}

void CLayeredWnd::FadeIn() {
    if (!shown_) alpha_ = 0;
    shown_ = true;
    Present();
    SetWindowPos(&wndTopMost, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    fadeDir_ = +1;
    fadeStart_ = ::GetTickCount64() - ULONGLONG(alpha_) * kFadeMs / 255;  // continue from current alpha
    SetTimer(kFadeTimer, 10, nullptr);
}

void CLayeredWnd::FadeOut() {
    if (!shown_) return;
    fadeDir_ = -1;
    fadeStart_ = ::GetTickCount64() - ULONGLONG(255 - alpha_) * kFadeMs / 255;
    SetTimer(kFadeTimer, 10, nullptr);
}

void CLayeredWnd::OnTimer(UINT_PTR id) {
    if (id != kFadeTimer) { CWnd::OnTimer(id); return; }
    const double t = (std::min)(1.0, double(::GetTickCount64() - fadeStart_) / kFadeMs);
    alpha_ = BYTE(255 * (fadeDir_ > 0 ? t : 1.0 - t));
    Present();
    if (t >= 1.0) {
        KillTimer(kFadeTimer);
        if (fadeDir_ < 0) {
            ShowWindow(SW_HIDE);
            shown_ = false;
            fadeDir_ = 0;
            OnHidden();
        }
        fadeDir_ = 0;
    }
}
