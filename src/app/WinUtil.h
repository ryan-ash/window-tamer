// Small Win32 helpers: frame bounds, moving windows, autostart, dark menus, monitors.
#pragma once
#include "../core/Layout.h"

namespace winutil {

inline wt::Rect ToRect(const RECT& r) { return { r.left, r.top, r.right, r.bottom }; }
inline RECT ToRECT(const wt::Rect& r) { return { r.left, r.top, r.right, r.bottom }; }

// Visible frame of a window (without the invisible ~7px resize borders on Win10/11).
wt::Rect VisibleFrame(HWND hwnd);

// Place a window so that its *visible* frame equals `frame`.
void MoveVisibleFrameTo(HWND hwnd, const wt::Rect& frame);

// A top-level window we should touch (visible, not a tool window, not us).
bool IsSnappable(HWND hwnd);

// Work areas of all monitors, primary first.
std::vector<wt::Rect> MonitorWorkAreas();

// HKCU\...\Run autostart.
bool IsStartupEnabled();
void SetStartupEnabled(bool on);

// Ask Windows to draw our popup menus dark (uxtheme, undocumented but stable since 1903).
void EnableDarkMenus();

} // namespace winutil
