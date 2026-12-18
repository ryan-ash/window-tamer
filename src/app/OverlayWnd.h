// Full virtual-screen overlay.
//  Drag mode: click-through, shows zones + what the dragged window will snap to.
//  Edit mode: interactive; drag rulers (out of a screen edge = new one, back to the edge = gone),
//             hover a zone + press keys to bind a hotkey, the eye next to a zone hides it, X to close.
//  Pick mode: interactive; click a zone (or press its key) to send the focused window there.
#pragma once
#include "LayeredWnd.h"
#include "../core/SnapEngine.h"

#define WM_OVERLAY_CLOSE (WM_APP + 10)   // X / Esc: close edit mode / cancel the picker
#define WM_OVERLAY_TOEDIT (WM_APP + 13)  // picker: the edit button was clicked
#define WM_OVERLAY_SETTINGS (WM_APP + 14) // picker: the settings button was clicked
#define WM_OVERLAY_EDITED (WM_APP + 12)  // edit mode: a line moved or a key was bound (save it)
#define WM_OVERLAY_PICK  (WM_APP + 11)   // pick mode: wParam = monitor, lParam = zone
#define WM_OVERLAY_LAYOUT (WM_APP + 15)  // a layout tab was clicked: wParam = layout index
#define WM_OVERLAY_LAYOUTADD (WM_APP + 16) // edit mode: the "+" tab
#define WM_OVERLAY_LAYOUTDEL (WM_APP + 17) // edit mode: a tab's bin, wParam = layout index

class COverlayWnd : public CLayeredWnd {
public:
    bool Create(CWnd* notify);

    // Drag mode
    void ShowDrag(const std::vector<wt::MonitorLayout>& layouts, int iconRadius, const wt::Rect& window);
    // Redraws only if something changed. window = dragged window's current frame.
    void UpdateDrag(const wt::SnapResult& snap, const wt::Rect& window);
    void HideDrag();
    void SetUserOpacity(BYTE a) { userOpacity_ = a; }   // picker + drag overlay
    void ShowPreview(const std::vector<wt::MonitorLayout>& layouts, int iconRadius, BYTE alpha);
    void SetPreviewOpacity(BYTE alpha);
    void HidePreview();
    bool IsPreviewing() const { return previewing_; }

    // Edit mode: edits `layouts` in place.
    void ShowEdit(std::vector<wt::MonitorLayout>& layouts, int iconRadius);
    void HideEdit();
    bool IsEditing() const { return edit_; }

    // Pick mode
    void ShowPick(const std::vector<wt::MonitorLayout>& layouts, int iconRadius, const wt::Rect& window);
    void HidePick();
    bool IsPicking() const { return pick_; }
    // Edit mode: bind `vk`+`mods` to the hovered zone (Esc closes). True if the key was used.
    bool RecordKey(UINT vk, int mods);
    void SetPickerText(const std::wstring& t) { pickerText_ = t; }
    // Zone currently highlighted under the cursor (-1 if none).
    int HoverMonitor() const { return hoverMon_; }
    int HoverZone() const { return hoverZone_; }
    // Layout tabs (top-left of the primary monitor): shown in edit mode, and while dragging or
    // picking when there's more than one layout.
    void SetTabs(int count, int active) { tabCount_ = count; tabActive_ = active; }
    int TabAt(CPoint screen) const;     // layout index under the point, -1 none (the "+" tab = count)
    void Refresh();                     // the layouts were swapped underneath: re-hover, redraw
    void SetHoverTab(int tab) { if (tab != hoverTab_) { hoverTab_ = tab; Render(); } }   // drag mode
    // Names of zones whose own hotkey went with a removed ruler (since the last call).
    std::vector<std::wstring> TakeLostHotkeys() { auto v = std::move(lost_); lost_.clear(); return v; }

protected:
    afx_msg void OnMouseMove(UINT flags, CPoint pt);
    afx_msg void OnLButtonDown(UINT flags, CPoint pt);
    afx_msg void OnLButtonUp(UINT flags, CPoint pt);
    afx_msg void OnKeyDown(UINT vk, UINT rep, UINT flags);
    afx_msg void OnSysKeyDown(UINT vk, UINT rep, UINT flags);
    afx_msg BOOL OnSetCursor(CWnd* wnd, UINT hit, UINT msg);
    afx_msg int OnMouseActivate(CWnd* top, UINT hit, UINT msg);
    DECLARE_MESSAGE_MAP()

private:
    struct RulerHit { int monitor = -1; bool vertical = false; double value = 0; };
    struct EdgeHit { int monitor = -1; bool vertical = false; };   // vertical = left/right edge

    void Begin(std::vector<wt::MonitorLayout>* layouts, int iconRadius, bool edit, bool pick);
    void Pick(int mon, int zone);
    void PickKey(UINT vk);
    void Render();
    void DrawZoneIcon(Gdiplus::Graphics& g, const wt::MonitorLayout& m, const wt::Zone& z, bool active, bool hover);
    void DrawEditExtras(Gdiplus::Graphics& g);

    CPoint ToScreen(CPoint client) const { return client + frameRect_.TopLeft(); }
    RulerHit HitRuler(CPoint screen) const;
    EdgeHit HitEdge(CPoint screen) const;
    bool HitEye(CPoint screen, int& mon, int& zone) const;
    wt::Rect EyeRect(const wt::MonitorLayout& m, const wt::Zone& z) const;
    wt::IconPos Icon(const wt::MonitorLayout& m, const wt::Zone& z) const;   // spread when icons overlap
    bool Shows(const wt::Zone& z) const { return edit_ || !z.hidden; }
    bool TabsShown() const { return layouts_ && !layouts_->empty() && (edit_ || tabCount_ > 1); }
    void TabTriangle(int i, Gdiplus::PointF out[3], Gdiplus::PointF* centroid = nullptr) const;   // screen px
    wt::Rect TrashRect(int i) const;
    int TrashAt(CPoint screen) const;
    void DrawTabs(Gdiplus::Graphics& g);
    void UpdateHover(CPoint screen);
    CRect CloseButtonRect() const;   // screen px
    CRect EditButtonRect() const;    // picker only: switch to zone editing (left of the X)
    CRect SettingsButtonRect() const; // picker only: open the settings diamond (left of edit)

    CWnd* notify_ = nullptr;
    std::vector<wt::MonitorLayout>* layouts_ = nullptr;
    int iconRadius_ = 36;
    wt::SnapResult snap_;
    std::optional<wt::Rect> target_;   // frame of the window being placed (drag / pick)

    bool edit_ = false;
    bool pick_ = false;
    std::wstring pickerText_;   // picker shortcut, shown in the key bar
    int hoverMon_ = -1, hoverZone_ = -1;
    RulerHit hoverRuler_, dragRuler_;
    bool dragging_ = false;
    EdgeHit pendingNew_, hoverEdge_;   // pulling a new ruler out of a screen edge
    bool removeArmed_ = false;         // dragged ruler is back at an edge: dropping removes it
    int hoverEyeMon_ = -1, hoverEyeZone_ = -1;
    std::vector<std::wstring> lost_;
    int tabCount_ = 1, tabActive_ = 0;
    int hoverTab_ = -1, hoverTrash_ = -1;
    bool hoverClose_ = false;
    bool hoverEdit_ = false;
    bool hoverSettings_ = false;
    bool previewing_ = false;
    BYTE userOpacity_ = 179;
};
