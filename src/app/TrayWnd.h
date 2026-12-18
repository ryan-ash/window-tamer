// Hidden main window: tray icon, diamond menu, move/size hook, drag tracking, hotkeys, edit mode.
#pragma once
#include "OverlayWnd.h"
#include "TrayMenuWnd.h"
#include "AutoAlign.h"

class CTrayWnd : public CFrameWnd {
public:
    CTrayWnd();
    bool CreateHidden();

protected:
    afx_msg int OnCreate(LPCREATESTRUCT cs);
    afx_msg void OnDestroy();
    afx_msg void OnTimer(UINT_PTR id);
    afx_msg LRESULT OnTrayIcon(WPARAM, LPARAM);
    afx_msg LRESULT OnMenuCommand(WPARAM, LPARAM);
    afx_msg LRESULT OnOverlayClose(WPARAM, LPARAM);
    afx_msg LRESULT OnPick(WPARAM, LPARAM);
    afx_msg LRESULT OnOverlayEdited(WPARAM, LPARAM);
    afx_msg LRESULT OnOverlayToEdit(WPARAM, LPARAM);
    afx_msg LRESULT OnOverlaySettings(WPARAM, LPARAM);
    afx_msg LRESULT OnOverlayLayout(WPARAM, LPARAM);
    afx_msg LRESULT OnOverlayLayoutAdd(WPARAM, LPARAM);
    afx_msg LRESULT OnOverlayLayoutDel(WPARAM, LPARAM);
    void SaveEdits();
    afx_msg LRESULT OnMenuShortcut(WPARAM, LPARAM);
    afx_msg LRESULT OnMenuListen(WPARAM, LPARAM);
    afx_msg LRESULT OnMenuColor(WPARAM, LPARAM);
    afx_msg LRESULT OnMenuOpacity(WPARAM, LPARAM);
    afx_msg void OnHotKey(UINT id, UINT mods, UINT vk);
    afx_msg void OnDisplayChange(UINT bpp, int cx, int cy);
    afx_msg void OnSettingChange(UINT flags, LPCTSTR section);
    afx_msg void OnEndSession(BOOL ending);
    LRESULT OnTaskbarCreated(WPARAM, LPARAM);
    DECLARE_MESSAGE_MAP()

private:
    // window drag tracking
    static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD evt, HWND hwnd, LONG idObj, LONG idChild, DWORD, DWORD);
    static LRESULT CALLBACK KeyboardProc(int code, WPARAM wp, LPARAM lp);   // zone hotkeys mid-drag
    static LRESULT CALLBACK PickerKbProc(int code, WPARAM wp, LPARAM lp);   // modifier-only picker shortcut
    HHOOK pickerHook_ = nullptr;
    bool pickerPaused_ = false;
    void OnMoveSizeStart(HWND hwnd);
    void OnMoveSizeEnd(HWND hwnd);
    bool OnDragKey(const wt::Hotkey& hk);
    bool OnPickKey(const wt::Hotkey& hk);
    bool OnLayoutKey(const wt::Hotkey& hk);   // 1..9 switch layouts while the overlay is up, + adds one (edit)
    wt::SnapResult EvaluateNow() const;

    // tray
    void AddTrayIcon();
    void RefreshMenu();   // push settings / shortcuts / colours into the tray pages

    // edit mode
    void StartEdit();
    void EndEdit(bool apply);

    // zone picker (summoned by shortcut, no drag needed)
    void TogglePicker();
    void ClosePicker();
    bool RegisterPicker();
    void Notify(const wchar_t* text);

    // layouts & hotkeys
    void RebuildLayouts();
    void BuildLayouts();                       // from config_ for the active layout, even mid-edit
    void SwitchLayout(int index);              // tabs are global: every monitor switches
    void RegisterHotkeys();
    void UnregisterHotkeys();

    static CTrayWnd* self_;
    HWINEVENTHOOK hook_ = nullptr;
    HWINEVENTHOOK fgHook_ = nullptr;
    HWND lastActive_ = nullptr;                // last snappable foreground window (for the tray picker button)
    HHOOK kbHook_ = nullptr;
    HICON icon_ = nullptr;
    bool enabled_ = true;

    wt::Config config_;                        // every layout (layout.txt)
    void SaveConfig();
    std::vector<wt::MonitorLayout> layouts_;
    std::vector<wt::MonitorLayout> editLayouts_;
    std::unique_ptr<wt::SnapEngine> engine_;
    COverlayWnd overlay_;
    CAutoAlign autoAlign_;
    CTrayMenuWnd menu_;
    bool editing_ = false;

    HWND dragged_ = nullptr;
    wt::Rect dragStart_;
    int forcedMon_ = -1, forcedZone_ = -1;     // zone picked by hotkey during the drag
    int dwellTab_ = -1;                        // layout tab the dragged window hovers (switches after 250 ms)
    ULONGLONG dwellStart_ = 0;

    std::vector<wt::Hotkey> globalHotkeys_;    // index = RegisterHotKey id

    wt::Hotkey pickerHotkey_;
    HWND pickTarget_ = nullptr;
    std::vector<uint64_t> shortcutZones_;      // Shortcuts page index -> zone id (0 = picker)
    unsigned accent_ = 0, frame_ = 0;
    int opacity_ = 179;
};
