#include "pch.h"
#include "TrayWnd.h"
#include "WinUtil.h"
#include "resource.h"

namespace {
constexpr UINT_PTR kDragTimer = 1;
constexpr UINT kDragTimerMs = 15;
constexpr UINT kHotkeyMods = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;   // Ctrl+Alt+NumN
const UINT WM_TASKBARCREATED = ::RegisterWindowMessageW(L"TaskbarCreated");
}

CTrayWnd* CTrayWnd::self_ = nullptr;

BEGIN_MESSAGE_MAP(CTrayWnd, CFrameWnd)
    ON_WM_CREATE()
    ON_WM_DESTROY()
    ON_WM_TIMER()
    ON_WM_HOTKEY()
    ON_WM_DISPLAYCHANGE()
    ON_WM_SETTINGCHANGE()
    ON_MESSAGE(WM_TRAYICON, &CTrayWnd::OnTrayIcon)
    ON_REGISTERED_MESSAGE(WM_TASKBARCREATED, &CTrayWnd::OnTaskbarCreated)
END_MESSAGE_MAP()

CTrayWnd::CTrayWnd() { self_ = this; }

bool CTrayWnd::CreateHidden() {
    return Create(nullptr, L"WindowTamer", WS_OVERLAPPED, rectDefault) != FALSE;
}

int CTrayWnd::OnCreate(LPCREATESTRUCT cs) {
    if (CFrameWnd::OnCreate(cs) == -1) return -1;

    icon_ = (HICON)::LoadImageW(AfxGetInstanceHandle(), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                ::GetSystemMetrics(SM_CXSMICON), ::GetSystemMetrics(SM_CYSMICON), 0);
    overlay_.Create();
    RebuildLayouts();
    RegisterHotkeys();
    AddTrayIcon();

    // Out-of-context hook: no DLL injection; callbacks come through our message loop.
    hook_ = ::SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, WinEventProc,
                              0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    return 0;
}

void CTrayWnd::OnDestroy() {
    if (hook_) ::UnhookWinEvent(hook_);
    UnregisterHotkeys();
    NOTIFYICONDATAW nid{ sizeof nid, m_hWnd, 1 };
    ::Shell_NotifyIconW(NIM_DELETE, &nid);
    if (overlay_.m_hWnd) overlay_.DestroyWindow();
    if (icon_) ::DestroyIcon(icon_);
    CFrameWnd::OnDestroy();
}

// ---------- tray ----------

void CTrayWnd::AddTrayIcon() {
    NOTIFYICONDATAW nid{ sizeof nid, m_hWnd, 1 };
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = icon_;
    wcscpy_s(nid.szTip, L"WindowTamer");
    ::Shell_NotifyIconW(NIM_ADD, &nid);
}

LRESULT CTrayWnd::OnTaskbarCreated(WPARAM, LPARAM) {  // Explorer restarted
    AddTrayIcon();
    return 0;
}

LRESULT CTrayWnd::OnTrayIcon(WPARAM, LPARAM lp) {
    if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP) ShowTrayMenu();
    return 0;
}

void CTrayWnd::ShowTrayMenu() {
    CMenu menu;
    menu.CreatePopupMenu();
    menu.AppendMenuW(MF_STRING | (enabled_ ? MF_CHECKED : 0), ID_TRAY_ENABLED, L"Enabled");
    menu.AppendMenuW(MF_STRING | (winutil::IsStartupEnabled() ? MF_CHECKED : 0), ID_TRAY_STARTUP, L"Start with Windows");
    menu.AppendMenuW(MF_SEPARATOR);
    menu.AppendMenuW(MF_STRING, ID_TRAY_EXIT, L"Exit");

    CPoint pt;
    ::GetCursorPos(&pt);
    SetForegroundWindow();  // so the menu closes when clicking elsewhere
    UINT cmd = menu.TrackPopupMenu(TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, this);
    PostMessage(WM_NULL);

    switch (cmd) {
    case ID_TRAY_ENABLED:
        enabled_ = !enabled_;
        if (enabled_) RegisterHotkeys(); else UnregisterHotkeys();
        break;
    case ID_TRAY_STARTUP:
        winutil::SetStartupEnabled(!winutil::IsStartupEnabled());
        break;
    case ID_TRAY_EXIT:
        DestroyWindow();
        break;
    }
}

// ---------- layouts & hotkeys ----------

void CTrayWnd::RebuildLayouts() {
    layouts_.clear();
    for (const auto& wa : winutil::MonitorWorkAreas()) layouts_.push_back(wt::DefaultLayout(wa));
    engine_ = std::make_unique<wt::SnapEngine>(layouts_);
}

void CTrayWnd::OnDisplayChange(UINT, int, int) { RebuildLayouts(); }

void CTrayWnd::OnSettingChange(UINT flags, LPCTSTR) {
    if (flags == SPI_SETWORKAREA) RebuildLayouts();  // taskbar moved/resized
}

void CTrayWnd::RegisterHotkeys() {
    UnregisterHotkeys();
    if (layouts_.empty()) return;
    for (const auto& z : layouts_[0].zones)
        if (z.hotkeyVk && ::RegisterHotKey(m_hWnd, z.hotkeyVk, kHotkeyMods, z.hotkeyVk))
            hotkeys_.push_back(z.hotkeyVk);
}

void CTrayWnd::UnregisterHotkeys() {
    for (int id : hotkeys_) ::UnregisterHotKey(m_hWnd, id);
    hotkeys_.clear();
}

void CTrayWnd::OnHotKey(UINT id, UINT, UINT) {
    HWND fg = ::GetForegroundWindow();
    if (!enabled_ || !winutil::IsSnappable(fg)) return;
    wt::Rect f = winutil::VisibleFrame(fg);
    int mi = engine_->MonitorAt(f.CenterX(), f.CenterY());
    if (mi < 0) return;
    const auto& m = layouts_[mi];
    for (const auto& z : m.zones)
        if (z.hotkeyVk == (int)id) { winutil::MoveVisibleFrameTo(fg, m.ZoneRect(z)); return; }
}

// ---------- drag tracking ----------

void CALLBACK CTrayWnd::WinEventProc(HWINEVENTHOOK, DWORD evt, HWND hwnd, LONG idObj, LONG, DWORD, DWORD) {
    if (!self_ || idObj != OBJID_WINDOW) return;
    if (evt == EVENT_SYSTEM_MOVESIZESTART) self_->OnMoveSizeStart(hwnd);
    else if (evt == EVENT_SYSTEM_MOVESIZEEND) self_->OnMoveSizeEnd(hwnd);
}

void CTrayWnd::OnMoveSizeStart(HWND hwnd) {
    if (!enabled_ || !winutil::IsSnappable(hwnd)) return;
    RebuildLayouts();
    dragged_ = hwnd;
    dragStart_ = winutil::VisibleFrame(hwnd);
    overlay_.Show(layouts_, *engine_);
    SetTimer(kDragTimer, kDragTimerMs, nullptr);
}

wt::SnapResult CTrayWnd::EvaluateNow() const {
    POINT pt;
    ::GetCursorPos(&pt);
    return engine_->Evaluate(dragStart_, winutil::VisibleFrame(dragged_), pt.x, pt.y);
}

void CTrayWnd::OnTimer(UINT_PTR id) {
    if (id != kDragTimer) { CFrameWnd::OnTimer(id); return; }
    if (!dragged_ || !::IsWindow(dragged_)) { OnMoveSizeEnd(dragged_); return; }
    overlay_.Update(EvaluateNow());
}

void CTrayWnd::OnMoveSizeEnd(HWND hwnd) {
    if (!dragged_ || hwnd != dragged_) return;
    KillTimer(kDragTimer);
    overlay_.Hide();

    // Esc cancels the drag: Windows puts the window back, so the size/pos equals the start.
    if (::IsWindow(dragged_) && !(::GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
        wt::SnapResult r = EvaluateNow();
        if (r.kind != wt::SnapKind::None) winutil::MoveVisibleFrameTo(dragged_, r.target);
    }
    dragged_ = nullptr;
}
