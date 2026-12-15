// Tiny popup shown on tray click: diamond buttons in a zig-zag (Zone picker, Settings, Edit, Exit).
#pragma once
#include "LayeredWnd.h"

#define WM_TRAYMENU_COMMAND (WM_APP + 20)   // wParam = CTrayMenuWnd::Button

class CTrayMenuWnd : public CLayeredWnd {
public:
    enum Button { Picker, Settings, Edit, Exit, Count };

    bool Create(CWnd* notify);
    void ShowNear(CPoint anchor);    // anchor = cursor pos at the tray click
    void Close();
    void SetEditActive(bool on);     // Edit button lit + menu pinned while editing
    void SetPickerShortcut(const std::wstring& text) { pickerShortcut_ = text; }

protected:
    afx_msg void OnMouseMove(UINT flags, CPoint pt);
    afx_msg void OnMouseLeave();
    afx_msg void OnLButtonUp(UINT flags, CPoint pt);
    afx_msg void OnActivate(UINT state, CWnd* other, BOOL minimized);
    DECLARE_MESSAGE_MAP()

private:
    void Render();
    int HitTest(CPoint client) const;
    Gdiplus::PointF Center(int button) const;

    CWnd* notify_ = nullptr;
    int hot_ = -1;
    bool editActive_ = false;
    bool tracking_ = false;
    std::wstring pickerShortcut_;
};
