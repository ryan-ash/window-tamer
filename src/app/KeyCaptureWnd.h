// Small popup: "press the new shortcut". Used by settings to remap the zone-picker shortcut.
#pragma once
#include "LayeredWnd.h"
#include "../core/Layout.h"

#define WM_KEYCAPTURE_DONE (WM_APP + 30)   // wParam = vk (0 = cancelled), lParam = mods

class CKeyCaptureWnd : public CLayeredWnd {
public:
    bool Create(CWnd* notify);
    void Ask(const std::wstring& title, const wt::Hotkey& current);

protected:
    afx_msg void OnKeyDown(UINT vk, UINT rep, UINT flags);
    afx_msg void OnSysKeyDown(UINT vk, UINT rep, UINT flags);
    afx_msg void OnActivate(UINT state, CWnd* other, BOOL minimized);
    DECLARE_MESSAGE_MAP()

private:
    void Render();
    void Finish(const wt::Hotkey& hk);

    CWnd* notify_ = nullptr;
    std::wstring title_;
    wt::Hotkey current_;
    bool needModifier_ = false;   // last key had no Ctrl/Alt/Win: show a hint
    bool done_ = true;
};
