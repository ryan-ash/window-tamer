// Hidden main window: tray icon + menu, move/size hook, drag tracking, hotkeys.
#pragma once
#include "OverlayWnd.h"

class CTrayWnd : public CFrameWnd {
public:
    CTrayWnd();
    bool CreateHidden();

protected:
    afx_msg int OnCreate(LPCREATESTRUCT cs);
    afx_msg void OnDestroy();
    afx_msg void OnTimer(UINT_PTR id);
    afx_msg LRESULT OnTrayIcon(WPARAM, LPARAM);
    afx_msg void OnHotKey(UINT id, UINT mods, UINT vk);
    afx_msg void OnDisplayChange(UINT bpp, int cx, int cy);
    afx_msg void OnSettingChange(UINT flags, LPCTSTR section);
    LRESULT OnTaskbarCreated(WPARAM, LPARAM);
    DECLARE_MESSAGE_MAP()

private:
    static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD evt, HWND hwnd, LONG idObj, LONG idChild, DWORD, DWORD);
    void OnMoveSizeStart(HWND hwnd);
    void OnMoveSizeEnd(HWND hwnd);
    wt::SnapResult EvaluateNow() const;

    void AddTrayIcon();
    void ShowTrayMenu();
    void RebuildLayouts();
    void RegisterHotkeys();
    void UnregisterHotkeys();

    static CTrayWnd* self_;
    HWINEVENTHOOK hook_ = nullptr;
    HICON icon_ = nullptr;
    bool enabled_ = true;

    std::vector<wt::MonitorLayout> layouts_;
    std::unique_ptr<wt::SnapEngine> engine_;
    COverlayWnd overlay_;

    HWND dragged_ = nullptr;
    wt::Rect dragStart_;
    std::vector<int> hotkeys_;
};
