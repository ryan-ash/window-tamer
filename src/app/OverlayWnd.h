// Full virtual-screen, click-through, per-pixel-alpha overlay shown while a window is dragged.
#pragma once
#include "../core/SnapEngine.h"

class COverlayWnd : public CWnd {
public:
    bool Create();
    void Show(const std::vector<wt::MonitorLayout>& layouts, const wt::SnapEngine& engine);
    void Update(const wt::SnapResult& snap);   // redraws only if the result changed
    void Hide();

private:
    void Render();
    void DrawRhombus(Gdiplus::Graphics& g, const wt::MonitorLayout& m, const wt::Zone& z, bool active);

    const std::vector<wt::MonitorLayout>* layouts_ = nullptr;
    const wt::SnapEngine* engine_ = nullptr;
    wt::SnapResult snap_;
    CRect virt_;   // virtual screen in screen px
};
