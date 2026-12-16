// Base for our per-pixel-alpha popups (overlay, tray menu): draw a frame with GDI+, fade in/out.
#pragma once

class CLayeredWnd : public CWnd {
public:
    ~CLayeredWnd() override;

    void FadeIn();                 // show + animate alpha 0 -> 255
    void FadeOut();                // animate to 0, then hide
    bool IsShown() const { return shown_; }
    void SetOpacity(BYTE a) { opacity_ = a; }   // overall window opacity on top of the fade

    static constexpr int kFadeMs = 100;

protected:
    bool CreateLayered(DWORD exStyle, CWnd* owner = nullptr);

    // Draw a new frame: BeginFrame gives a cleared 32bpp ARGB DC covering `screenRect`.
    HDC BeginFrame(const CRect& screenRect);
    void EndFrame();               // pushes the frame to the screen at the current fade alpha

    virtual void OnHidden() {}     // fade-out finished

    afx_msg void OnTimer(UINT_PTR id);
    DECLARE_MESSAGE_MAP()

    CRect frameRect_;              // where the window sits, screen px

private:
    void Present();
    void FreeFrame();

    HDC memDC_ = nullptr;
    HBITMAP bmp_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    CSize bmpSize_;

    BYTE alpha_ = 0;
    BYTE opacity_ = 255;
    int fadeDir_ = 0;              // +1 fading in, -1 fading out
    ULONGLONG fadeStart_ = 0;
    bool shown_ = false;
};
