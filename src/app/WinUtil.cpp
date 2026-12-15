#include "pch.h"
#include "WinUtil.h"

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
    auto* out = reinterpret_cast<std::vector<wt::Rect>*>(lp);
    MONITORINFO mi{ sizeof mi };
    if (::GetMonitorInfoW(mon, &mi)) {
        if (mi.dwFlags & MONITORINFOF_PRIMARY) out->insert(out->begin(), ToRect(mi.rcWork));
        else out->push_back(ToRect(mi.rcWork));
    }
    return TRUE;
}

std::vector<wt::Rect> MonitorWorkAreas() {
    std::vector<wt::Rect> v;
    ::EnumDisplayMonitors(nullptr, nullptr, EnumMon, reinterpret_cast<LPARAM>(&v));
    return v;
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

} // namespace winutil
