// Small Win32 helpers: frame bounds, moving windows, monitors, hotkeys, autostart, dark menus, storage.
#pragma once
#include "../core/Layout.h"

namespace winutil {

inline wt::Rect ToRect(const RECT& r) { return { r.left, r.top, r.right, r.bottom }; }

// Win32 MOD_* flags for RegisterHotKey (same bits as wt::Mod*).
static_assert(wt::ModAlt == MOD_ALT && wt::ModCtrl == MOD_CONTROL && wt::ModShift == MOD_SHIFT && wt::ModWin == MOD_WIN);

// Visible frame of a window (without the invisible ~7px resize borders on Win10/11).
wt::Rect VisibleFrame(HWND hwnd);

// Place a window so that its *visible* frame equals `frame`.
void MoveVisibleFrameTo(HWND hwnd, const wt::Rect& frame);

// Put a window into a zone: resize to it, or maximize on that monitor for a fullscreen zone.
// Fullscreen on an already-maximized window restores it instead. restoreFrame (visible frame)
// = where restore should go back to, e.g. where a drag started.
void ApplyZone(HWND hwnd, const wt::MonitorLayout& m, const wt::Zone& z, const wt::Rect* restoreFrame = nullptr);

// A top-level window we should touch (visible, not a tool window, not us).
bool IsSnappable(HWND hwnd);

struct MonitorInfo { std::wstring id; wt::Rect workArea; };
// All monitors, primary first.
std::vector<MonitorInfo> Monitors();

// Modifier keys held, as wt::Mod* bits. async = physical state now (for hooks);
// otherwise the state as of the message being handled (for WM_KEYDOWN).
int CurrentModifiers(bool async = true);
// "Ctrl+Alt+Num 7"
std::wstring FormatHotkey(const wt::Hotkey& hk);

// HKCU\...\Run autostart.
bool IsStartupEnabled();
void SetStartupEnabled(bool on);

// Ask Windows to draw our popup menus dark (uxtheme, undocumented but stable since 1903).
void EnableDarkMenus();

// Zone-picker shortcut, HKCU\Software\WindowTamer (default Ctrl+Win+X).
wt::Hotkey LoadPickerHotkey();
void SavePickerHotkey(const wt::Hotkey& hk);

// Colours (ARGB) in HKCU\Software\WindowTamer.
unsigned LoadColor(const wchar_t* name, unsigned fallback);
void SaveColor(const wchar_t* name, unsigned argb);

// %APPDATA%\WindowTamer\layout.txt
std::wstring LoadLayoutText();
void SaveLayoutText(const std::wstring& text);
// Any UTF-8 text file in %APPDATA%\WindowTamer.
std::wstring LoadDataText(const wchar_t* name);
void SaveDataText(const wchar_t* name, const std::wstring& text);
bool DataFileExists(const wchar_t* name);
void AppendDataText(const wchar_t* name, const std::wstring& text);

// Lower-case exe path of the process that owns the window ("" if it can't be opened).
std::wstring ProcessPath(HWND hwnd);

// Plain DWORD settings in HKCU\Software\WindowTamer.
DWORD LoadDword(const wchar_t* name, DWORD fallback);
void SaveDword(const wchar_t* name, DWORD v);

} // namespace winutil
