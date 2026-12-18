#include "pch.h"
#include "WinUtil.h"
#include <afx.h>

namespace winutil {

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunValue = L"WindowTamer";

wt::Rect VisibleFrame(HWND hwnd) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)))
        ::GetWindowRect(hwnd, &r);
    return ToRect(r);
}

void MoveVisibleFrameTo(HWND hwnd, const wt::Rect& frame) {
    if (::IsZoomed(hwnd) || ::IsIconic(hwnd)) ::ShowWindow(hwnd, SW_RESTORE);

    RECT win{};
    ::GetWindowRect(hwnd, &win);
    wt::Rect vis = VisibleFrame(hwnd);
    // Invisible border on each side = window rect minus visible frame.
    int l = vis.left - win.left, t = vis.top - win.top;
    int r = win.right - vis.right, b = win.bottom - vis.bottom;

    ::SetWindowPos(hwnd, nullptr,
                   frame.left - l, frame.top - t,
                   frame.Width() + l + r, frame.Height() + t + b,
                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void ApplyZone(HWND hwnd, const wt::MonitorLayout& m, const wt::Zone& z, const wt::Rect* restoreFrame) {
    if (!z.maximize) { MoveVisibleFrameTo(hwnd, m.ZoneRect(z)); return; }

    HMONITOR target = ::MonitorFromPoint({ m.workArea.CenterX(), m.workArea.CenterY() }, MONITOR_DEFAULTTONEAREST);
    HMONITOR current = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);

    // Already maximized here: the fullscreen zone toggles back to the normal size/position.
    if (::IsZoomed(hwnd) && current == target && !restoreFrame) { ::ShowWindow(hwnd, SW_RESTORE); return; }

    // Maximize via the window placement, so "restore" later goes back to where the window was
    // (rcNormalPosition) instead of wherever we had to move it.
    WINDOWPLACEMENT wp{ sizeof wp };
    ::GetWindowPlacement(hwnd, &wp);
    CRect normal(wp.rcNormalPosition);

    if (restoreFrame && !::IsZoomed(hwnd)) {
        // Dropped mid-drag: restore should go back to where the drag started, not the drop point.
        // rcNormalPosition is in workspace coords, so work out the offset from the current rects.
        RECT win{};
        ::GetWindowRect(hwnd, &win);
        wt::Rect vis = VisibleFrame(hwnd);
        const int dx = normal.left - win.left, dy = normal.top - win.top;
        normal.SetRect(restoreFrame->left - (vis.left - win.left) + dx,
                       restoreFrame->top - (vis.top - win.top) + dy,
                       restoreFrame->right + (win.right - vis.right) + dx,
                       restoreFrame->bottom + (win.bottom - vis.bottom) + dy);
    } else if (current != target) {
        // Moving to another monitor: carry the normal rect over so restore stays on that monitor.
        MONITORINFO from{ sizeof from }, to{ sizeof to };
        ::GetMonitorInfoW(current, &from);
        ::GetMonitorInfoW(target, &to);
        normal.OffsetRect(to.rcWork.left - from.rcWork.left, to.rcWork.top - from.rcWork.top);
    }

    wp.rcNormalPosition = normal;
    wp.showCmd = SW_SHOWMAXIMIZED;
    wp.flags = 0;
    ::SetWindowPlacement(hwnd, &wp);
}
bool IsSnappable(HWND hwnd) {
    if (!hwnd || !::IsWindowVisible(hwnd)) return false;
    if (::GetAncestor(hwnd, GA_ROOT) != hwnd) return false;
    LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    return pid != ::GetCurrentProcessId();
}

static BOOL CALLBACK EnumMon(HMONITOR mon, HDC, LPRECT, LPARAM lp) {
    auto* out = reinterpret_cast<std::vector<MonitorInfo>*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    if (::GetMonitorInfoW(mon, &mi)) {
        MonitorInfo info{ mi.szDevice, ToRect(mi.rcWork) };
        if (mi.dwFlags & MONITORINFOF_PRIMARY) out->insert(out->begin(), info);
        else out->push_back(info);
    }
    return TRUE;
}

std::vector<MonitorInfo> Monitors() {
    std::vector<MonitorInfo> v;
    ::EnumDisplayMonitors(nullptr, nullptr, EnumMon, reinterpret_cast<LPARAM>(&v));
    return v;
}

int CurrentModifiers(bool async) {
    auto down = [async](int vk) { return ((async ? ::GetAsyncKeyState(vk) : ::GetKeyState(vk)) & 0x8000) != 0; };
    int m = 0;
    if (down(VK_CONTROL)) m |= wt::ModCtrl;
    if (down(VK_MENU)) m |= wt::ModAlt;
    if (down(VK_SHIFT)) m |= wt::ModShift;
    if (down(VK_LWIN) || down(VK_RWIN)) m |= wt::ModWin;
    return m;
}

std::wstring FormatHotkey(const wt::Hotkey& hk) {
    if (hk.vk == 0 && hk.mods == 0) return L"";
    std::wstring s;
    if (hk.mods & wt::ModCtrl) s += L"Ctrl+";
    if (hk.mods & wt::ModAlt) s += L"Alt+";
    if (hk.mods & wt::ModShift) s += L"Shift+";
    if (hk.mods & wt::ModWin) s += L"Win+";

    if (hk.vk == 0) { s.pop_back(); return s; }   // modifiers only: "Ctrl+Alt+Win"
    const int vk = hk.vk;
    wchar_t name[64]{};
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) swprintf_s(name, L"Num %d", vk - VK_NUMPAD0);
    else if (vk >= VK_F1 && vk <= VK_F24)     swprintf_s(name, L"F%d", vk - VK_F1 + 1);
    else if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) swprintf_s(name, L"%c", vk);
    else {
        LONG sc = LONG(::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
        switch (vk) {   // keys that need the "extended" bit to get the right name
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_DIVIDE: case VK_NUMLOCK:
            sc |= 1 << 24;
        }
        if (!::GetKeyNameTextW(sc, name, 64)) swprintf_s(name, L"Key %d", vk);
    }
    return s + name;
}

static std::wstring DataPath(const wchar_t* name, bool createDir) {
    wchar_t appdata[MAX_PATH]{};
    ::GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    std::wstring dir = std::wstring(appdata) + L"\\WindowTamer";
    if (createDir) ::CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\" + name;
}

std::wstring LoadLayoutText() { return LoadDataText(L"layout.txt"); }
void SaveLayoutText(const std::wstring& text) { SaveDataText(L"layout.txt", text); }

std::wstring LoadDataText(const wchar_t* name) {
    CStdioFile f;
    if (!f.Open(DataPath(name, false).c_str(), CFile::modeRead | CFile::typeBinary)) return L"";
    ULONGLONG len = f.GetLength();
    std::string utf8(size_t(len), '\0');
    f.Read(utf8.data(), UINT(len));
    int n = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring text(n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), text.data(), n);
    return text;
}

void SaveDataText(const wchar_t* name, const std::wstring& text) {
    int n = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), utf8.data(), n, nullptr, nullptr);
    CFile f;
    if (f.Open(DataPath(name, true).c_str(), CFile::modeCreate | CFile::modeWrite | CFile::typeBinary))
        f.Write(utf8.data(), UINT(utf8.size()));
}

void AppendDataText(const wchar_t* name, const std::wstring& text) {
    int n = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), utf8.data(), n, nullptr, nullptr);
    HANDLE h = ::CreateFileW(DataPath(name, true).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    ::WriteFile(h, utf8.data(), DWORD(utf8.size()), &w, nullptr);
    ::CloseHandle(h);
}

bool DataFileExists(const wchar_t* name) {
    return ::GetFileAttributesW(DataPath(name, false).c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring ProcessPath(HWND hwnd) {
    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    HANDLE p = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return L"";
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = DWORD(std::size(buf));
    std::wstring out;
    if (::QueryFullProcessImageNameW(p, 0, buf, &n)) out.assign(buf, n);
    ::CloseHandle(p);
    for (auto& c : out) c = wchar_t(::towlower(c));
    return out;
}

DWORD LoadDword(const wchar_t* name, DWORD fallback) {
    DWORD v = 0, size = sizeof v;
    if (::RegGetValueW(HKEY_CURRENT_USER, L"Software\\WindowTamer", name, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS)
        return v;
    return fallback;
}

void SaveDword(const wchar_t* name, DWORD v) {
    ::RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\WindowTamer", name, REG_DWORD, &v, sizeof v);
}

static std::wstring ExePathQuoted() {
    wchar_t path[MAX_PATH]{};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return L"\"" + std::wstring(path) + L"\"";
}

bool IsStartupEnabled() {
    wchar_t buf[MAX_PATH + 4]{};
    DWORD size = sizeof buf;
    if (::RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return false;
    return _wcsicmp(buf, ExePathQuoted().c_str()) == 0;
}

void SetStartupEnabled(bool on) {
    HKEY key;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
    if (on) {
        auto v = ExePathQuoted();
        ::RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()),
                         DWORD((v.size() + 1) * sizeof(wchar_t)));
    } else {
        ::RegDeleteValueW(key, kRunValue);
    }
    ::RegCloseKey(key);
}

void EnableDarkMenus() {
    // uxtheme ordinal 135 = SetPreferredAppMode(AppMode), 136 = FlushMenuThemes.
    enum AppMode { Default, AllowDark, ForceDark, ForceLight };
    using SetModeFn = int(WINAPI*)(AppMode);
    using FlushFn = void(WINAPI*)();
    if (HMODULE ux = ::LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (auto set = reinterpret_cast<SetModeFn>(::GetProcAddress(ux, MAKEINTRESOURCEA(135)))) set(ForceDark);
        if (auto flush = reinterpret_cast<FlushFn>(::GetProcAddress(ux, MAKEINTRESOURCEA(136)))) flush();
    }
}

static const wchar_t* kAppKey = L"Software\\WindowTamer";

wt::Hotkey LoadPickerHotkey() {
    DWORD v = 0, size = sizeof v;
    if (::RegGetValueW(HKEY_CURRENT_USER, kAppKey, L"PickerHotkey", RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS && v)
        return { int(v & 0xFFFF), int(v >> 16) };
    return { 'X', wt::ModCtrl | wt::ModWin };
}

void SavePickerHotkey(const wt::Hotkey& hk) {
    DWORD v = (DWORD(hk.mods) << 16) | DWORD(hk.vk);
    ::RegSetKeyValueW(HKEY_CURRENT_USER, kAppKey, L"PickerHotkey", REG_DWORD, &v, sizeof v);
}

unsigned LoadColor(const wchar_t* name, unsigned fallback) {
    DWORD v = 0, size = sizeof v;
    if (::RegGetValueW(HKEY_CURRENT_USER, kAppKey, name, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS)
        return v | 0xFF000000u;
    return fallback;
}

void SaveColor(const wchar_t* name, unsigned argb) {
    DWORD v = argb;
    ::RegSetKeyValueW(HKEY_CURRENT_USER, kAppKey, name, REG_DWORD, &v, sizeof v);
}

} // namespace winutil
