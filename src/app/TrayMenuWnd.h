// Everything behind the tray icon: pages of diamond buttons, the bigger pages as a large
// diamond with a lattice of smaller diamonds inside it ("diamonds folded into a diamond").
//   Main       zone picker · settings · edit zones · exit (zig-zag, centred on the mouse x)
//   Settings   snapping · start with Windows · auto-align · shortcuts · colours · opacity · back
//   Shortcuts  one diamond per zone + the picker; click, press keys (Del clears, Esc cancels)
//   Colour     a diamond palette for the accent (hover/selection) or the window-frame colour
#pragma once
#include "LayeredWnd.h"
#include "../core/Layout.h"

#define WM_TRAYMENU_COMMAND  (WM_APP + 20)   // wParam = CTrayMenuWnd::Command
#define WM_TRAYMENU_SHORTCUT (WM_APP + 21)   // wParam = shortcut index, lParam = MAKELPARAM(vk, mods); vk 0 = cleared
#define WM_TRAYMENU_LISTEN   (WM_APP + 22)   // wParam = 1 while a shortcut is being recorded (release hotkeys), 0 after
#define WM_TRAYMENU_COLOR    (WM_APP + 23)   // wParam = 0 accent / 1 frame, lParam = ARGB
#define WM_TRAYMENU_OPACITY  (WM_APP + 24)   // wParam = 0 preview / 1 set / 2 stop preview / 3 preview with a sample, lParam = alpha

class CTrayMenuWnd : public CLayeredWnd {
public:
    enum Command { Picker, Edit, Exit, ToggleSnap, ToggleStartup, ToggleAutoAlign };

    // One row on the Shortcuts page. Index 0 is the zone picker, the rest are zones.
    struct Shortcut {
        std::wstring name;
        wt::Hotkey hotkey;
        wt::NRect area;          // for the mini-map glyph
        bool picker = false;
        bool maximize = false;
    };

    bool Create(CWnd* notify);
    void ShowNear(CPoint anchor);    // anchor = cursor pos at the tray click; opens the main page
    void Close();
    void ShowSettings(CPoint anchor);   // straight to the settings page (from the picker overlay)
    void SetEditActive(bool on);     // Edit button lit + menu pinned while editing
    void SetState(bool snapping, bool startup, bool autoAlign);
    void SetShortcuts(std::vector<Shortcut> list);
    void SetColors(unsigned accent, unsigned frame);
    void SetOpacity(int alpha) { opacity_ = alpha; if (IsShown()) { BuildPage(); Render(); } }
    const std::wstring& PickerText() const { return pickerText_; }

protected:
    afx_msg void OnMouseMove(UINT flags, CPoint pt);
    void PreviewHot();
    afx_msg void OnMouseLeave();
    afx_msg void OnLButtonUp(UINT flags, CPoint pt);
    afx_msg void OnActivate(UINT state, CWnd* other, BOOL minimized);
    afx_msg void OnDestroy();
    DECLARE_MESSAGE_MAP()

private:
    enum class Page { Main, Settings, Shortcuts, Accent, Frame, Opacity };
    enum class Kind { Picker, Settings, Edit, Exit, Snap, Startup, ShortcutsNav, AccentNav, FrameNav,
                      Emblem, Back, Shortcut, Swatch, Reset, OpacityNav, OpacityLevel, AutoAlign };
    struct Item {
        Kind kind;
        float x, y;              // centre, relative to the page centre
        float r;                 // diamond radius
        int arg = 0;             // shortcut index / swatch colour
        std::wstring caption;
    };

    void Open(Page p);
    static bool Previews(Page p) { return p == Page::Opacity || p == Page::Accent || p == Page::Frame; }
    void BuildPage();
    void Render();
    void DrawItem(Gdiplus::Graphics& g, const Item& it, bool hot);
    void DrawCaption(Gdiplus::Graphics& g, const std::wstring& text, Gdiplus::PointF at, bool above);
    int HitTest(CPoint client) const;
    Gdiplus::PointF ToLocal(float x, float y) const { return { origin_.X + x, origin_.Y + y }; }

    void StartListening(int index);
    void StopListening(bool notifyOwner = true);
    static LRESULT CALLBACK KeyboardProc(int code, WPARAM wp, LPARAM lp);
    bool OnListenKey(DWORD vk, bool down);

    static CTrayMenuWnd* self_;
    CWnd* notify_ = nullptr;
    Page page_ = Page::Main;
    std::vector<Item> items_;
    std::vector<Gdiplus::PointF> slots_;   // empty lattice positions (drawn faint)
    float containerR_ = 0;                 // big diamond around the page (0 = none)
    std::wstring title_;
    Gdiplus::PointF origin_;               // page centre in window coords
    CPoint anchor_;
    CRect visible_;                        // monitor rect in window coords (captions stay inside)

    int hot_ = -1;
    bool editActive_ = false;
    bool tracking_ = false;
    bool snapping_ = true, startup_ = false, autoAlign_ = true;
    unsigned accent_ = 0, frame_ = 0;
    int opacity_ = 179;
    void OnHidden() override;
    std::vector<Shortcut> shortcuts_;
    std::wstring pickerText_;

    bool settingsOnly_ = false;            // opened from the picker: Back from settings just closes
    int listening_ = -1;                   // shortcut index being recorded
    int listenMods_ = 0;
    int listenPeak_ = 0;                   // every modifier held since the first went down
    bool listenOther_ = false;             // a non-modifier key was pressed meanwhile
    bool listenNeedsMod_ = false;          // last attempt had no Ctrl/Alt/Win (picker needs one)
    HHOOK kbHook_ = nullptr;
};
