#include "pch.h"
#include "TrayWnd.h"
#include "WinUtil.h"
#include "resource.h"
#include "Theme.h"

namespace {
constexpr UINT_PTR kDragTimer = 1;
constexpr UINT kDragTimerMs = 15;
constexpr int kPickerHotkeyId = 0xB000;   // zone hotkeys use 0..n
const UINT WM_TASKBARCREATED = ::RegisterWindowMessageW(L"TaskbarCreated");

bool IsModifierVk(DWORD vk) {
    switch (vk) {
    case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LWIN: case VK_RWIN:
    case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
        return true;
    }
    return false;
}
}

CTrayWnd* CTrayWnd::self_ = nullptr;

BEGIN_MESSAGE_MAP(CTrayWnd, CFrameWnd)
    ON_WM_CREATE()
    ON_WM_DESTROY()
    ON_WM_TIMER()
    ON_WM_HOTKEY()
    ON_WM_DISPLAYCHANGE()
    ON_WM_SETTINGCHANGE()
    ON_WM_ENDSESSION()
    ON_MESSAGE(WM_TRAYICON, &CTrayWnd::OnTrayIcon)
    ON_MESSAGE(WM_TRAYMENU_COMMAND, &CTrayWnd::OnMenuCommand)
    ON_MESSAGE(WM_OVERLAY_CLOSE, &CTrayWnd::OnOverlayClose)
    ON_MESSAGE(WM_OVERLAY_PICK, &CTrayWnd::OnPick)
    ON_MESSAGE(WM_OVERLAY_EDITED, &CTrayWnd::OnOverlayEdited)
    ON_MESSAGE(WM_OVERLAY_TOEDIT, &CTrayWnd::OnOverlayToEdit)
    ON_MESSAGE(WM_OVERLAY_SETTINGS, &CTrayWnd::OnOverlaySettings)
    ON_MESSAGE(WM_OVERLAY_LAYOUT, &CTrayWnd::OnOverlayLayout)
    ON_MESSAGE(WM_OVERLAY_LAYOUTADD, &CTrayWnd::OnOverlayLayoutAdd)
    ON_MESSAGE(WM_OVERLAY_LAYOUTDEL, &CTrayWnd::OnOverlayLayoutDel)
    ON_MESSAGE(WM_TRAYMENU_SHORTCUT, &CTrayWnd::OnMenuShortcut)
    ON_MESSAGE(WM_TRAYMENU_LISTEN, &CTrayWnd::OnMenuListen)
    ON_MESSAGE(WM_TRAYMENU_COLOR, &CTrayWnd::OnMenuColor)
    ON_MESSAGE(WM_TRAYMENU_OPACITY, &CTrayWnd::OnMenuOpacity)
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
    {
        std::wstring text = winutil::LoadLayoutText();
        config_ = wt::Parse(text);
        if (!text.empty() && text.rfind(L"version 3", 0) != 0) {   // older file: keep a copy, save the new format
            winutil::SaveDataText(L"layout-v2-backup.txt", text);
            SaveConfig();
        }
    }
    overlay_.Create(this);
    menu_.Create(this);
    pickerHotkey_ = winutil::LoadPickerHotkey();
    accent_ = winutil::LoadColor(L"AccentColor", theme::DefaultAccent);
    frame_ = winutil::LoadColor(L"FrameColor", theme::DefaultFrame);
    theme::SetAccent(accent_);
    theme::SetFrame(frame_);
    {   // stored as 0xFF0000aa; snapped to the 10% steps of the opacity page (default 70%)
        int pct = int(winutil::LoadColor(L"Opacity", 0xFF000000u | 179u) & 0xFF) * 100 / 255;
        pct = std::clamp((pct + 5) / 10 * 10, 30, 100);
        opacity_ = (pct * 255 + 50) / 100;
    }
    overlay_.SetUserOpacity(BYTE(opacity_));
    RebuildLayouts();
    RegisterHotkeys();
    AddTrayIcon();
    RefreshMenu();
    if (!RegisterPicker()) Notify(L"The zone picker shortcut is taken by another app. Change it in Settings.");

    // Out-of-context hook: no DLL injection; callbacks come through our message loop.
    hook_ = ::SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, WinEventProc,
                              0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    fgHook_ = ::SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WinEventProc,
                                0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (HWND fg = ::GetForegroundWindow(); winutil::IsSnappable(fg)) lastActive_ = fg;
    autoAlign_.Start([this]() -> const std::vector<wt::MonitorLayout>& { return layouts_; });
    autoAlign_.SetEnabled(winutil::LoadDword(L"AutoAlign", 1) != 0);
    return 0;
}

void CTrayWnd::OnEndSession(BOOL ending) {
    if (ending) autoAlign_.Stop();   // logging off: save where the windows are
    CFrameWnd::OnEndSession(ending);
}

void CTrayWnd::OnDestroy() {
    autoAlign_.Stop();
    if (hook_) ::UnhookWinEvent(hook_);
    if (fgHook_) ::UnhookWinEvent(fgHook_);
    if (kbHook_) ::UnhookWindowsHookEx(kbHook_);
    if (pickerHook_) ::UnhookWindowsHookEx(pickerHook_);
    UnregisterHotkeys();
    ::UnregisterHotKey(m_hWnd, kPickerHotkeyId);
    NOTIFYICONDATAW nid{ sizeof nid, m_hWnd, 1 };
    ::Shell_NotifyIconW(NIM_DELETE, &nid);
    if (overlay_.m_hWnd) overlay_.DestroyWindow();
    if (menu_.m_hWnd) menu_.DestroyWindow();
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
    if (lp == WM_LBUTTONUP || lp == WM_RBUTTONUP) {
        if (editing_) { EndEdit(true); return 0; }   // no menu while editing: the icon closes edit mode
        CPoint pt;
        ::GetCursorPos(&pt);
        RefreshMenu();
        menu_.ShowNear(pt);
    }
    return 0;
}

LRESULT CTrayWnd::OnMenuCommand(WPARAM cmd, LPARAM) {
    switch (cmd) {
    case CTrayMenuWnd::Picker: TogglePicker(); break;
    case CTrayMenuWnd::Edit:   if (editing_) EndEdit(true); else StartEdit(); break;
    case CTrayMenuWnd::Exit:   if (editing_) EndEdit(false); DestroyWindow(); return 0;
    case CTrayMenuWnd::ToggleSnap:
        enabled_ = !enabled_;
        if (enabled_) RegisterHotkeys(); else UnregisterHotkeys();
        break;
    case CTrayMenuWnd::ToggleStartup: winutil::SetStartupEnabled(!winutil::IsStartupEnabled()); break;
    case CTrayMenuWnd::ToggleAutoAlign:
        autoAlign_.SetEnabled(!autoAlign_.Enabled());
        winutil::SaveDword(L"AutoAlign", autoAlign_.Enabled() ? 1 : 0);
        break;
    }
    RefreshMenu();
    return 0;
}

// Shortcuts page order: the picker, then zones roughly where they sit on screen.
void CTrayWnd::RefreshMenu() {
    menu_.SetState(enabled_, winutil::IsStartupEnabled(), autoAlign_.Enabled());
    menu_.SetColors(accent_, frame_);
    menu_.SetOpacity(opacity_);

    std::vector<CTrayMenuWnd::Shortcut> list;
    shortcutZones_.clear();
    list.push_back({ L"Zone picker", pickerHotkey_, {}, true, false });
    shortcutZones_.push_back(0);
    if (!layouts_.empty()) {
        static const wchar_t* order[] = { L"Top-left", L"Top-right", L"Left half", L"Fullscreen", L"Right half",
                                          L"Bottom-left", L"Top half", L"Bottom half", L"Bottom-right" };
        const auto& zones = layouts_[0].zones;
        std::vector<int> idx;
        for (const wchar_t* n : order)
            for (int i = 0; i < (int)zones.size(); ++i)
                if (zones[i].name == n) idx.push_back(i);
        for (int i = 0; i < (int)zones.size(); ++i)
            if (std::find(idx.begin(), idx.end(), i) == idx.end()) idx.push_back(i);
        for (int i : idx) {
            const auto& z = zones[i];
            list.push_back({ z.name, z.hotkey, z.bounds, false, z.maximize });
            shortcutZones_.push_back(z.id);
        }
    }
    menu_.SetShortcuts(std::move(list));
    overlay_.SetPickerText(winutil::FormatHotkey(pickerHotkey_));
}

LRESULT CTrayWnd::OnMenuListen(WPARAM on, LPARAM) {
    // While a shortcut is being recorded, release ours so pressing an existing one records it.
    if (on) { UnregisterHotkeys(); ::UnregisterHotKey(m_hWnd, kPickerHotkeyId); pickerPaused_ = true; }
    else { RegisterHotkeys(); RegisterPicker(); }
    return 0;
}

LRESULT CTrayWnd::OnMenuShortcut(WPARAM index, LPARAM lp) {
    if (index >= shortcutZones_.size()) return 0;
    wt::Hotkey hk{ LOWORD(lp), HIWORD(lp) };
    if (!shortcutZones_[index]) {          // the zone picker
        if (hk.vk == 0 && hk.mods == 0) return 0;   // it always needs a shortcut
        wt::Hotkey old = pickerHotkey_;
        pickerHotkey_ = hk;
        if (RegisterPicker()) winutil::SavePickerHotkey(pickerHotkey_);
        else {
            Notify((winutil::FormatHotkey(pickerHotkey_) + L" is taken by another app, keeping " +
                    winutil::FormatHotkey(old) + L".").c_str());
            pickerHotkey_ = old;
        }
    } else {
        // The same zone on every monitor gets the key; a zone that had this key loses it.
        const uint64_t zid = shortcutZones_[index];
        for (auto* set : { &layouts_, &editLayouts_ })
            for (auto& m : *set) {
                m.SetHotkey(m.FindZone(zid), hk);
                if (set == &layouts_) config_.Store(config_.active, m);
            }
        engine_ = std::make_unique<wt::SnapEngine>(layouts_);
        SaveConfig();
    }
    RefreshMenu();
    return 0;
}

LRESULT CTrayWnd::OnMenuOpacity(WPARAM what, LPARAM alpha) {
    if (what == 2) { overlay_.HidePreview(); return 0; }
    if (what == 1) {
        opacity_ = std::clamp(int(alpha), 76, 255);
        overlay_.SetUserOpacity(BYTE(opacity_));
        winutil::SaveColor(L"Opacity", 0xFF000000u | unsigned(opacity_));
        RefreshMenu();
        overlay_.SetPreviewOpacity(BYTE(opacity_));
        return 0;
    }
    if (overlay_.IsPreviewing()) overlay_.SetPreviewOpacity(BYTE(alpha));
    else if (!editing_ && !dragged_ && !overlay_.IsPicking()) {
        RebuildLayouts();
        // Colour pages outline the window the picker would grab (the last active one), if there is one.
        std::optional<wt::Rect> win;
        if (lastActive_ && ::IsWindow(lastActive_) && winutil::IsSnappable(lastActive_) && !::IsIconic(lastActive_))
            win = winutil::VisibleFrame(lastActive_);
        overlay_.ShowPreview(layouts_, engine_->Settings().iconRadiusPx, BYTE(alpha), what == 3, win ? &*win : nullptr);
        menu_.SetWindowPos(&CWnd::wndTopMost, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);   // keep the page above it
    }
    return 0;
}

LRESULT CTrayWnd::OnMenuColor(WPARAM which, LPARAM argb) {
    unsigned c = unsigned(argb) | 0xFF000000u;
    if (which == 0) { accent_ = c; theme::SetAccent(c); winutil::SaveColor(L"AccentColor", c); }
    else { frame_ = c; theme::SetFrame(c); winutil::SaveColor(L"FrameColor", c); }
    RefreshMenu();
    overlay_.SetPreviewOpacity(BYTE(opacity_));   // repaint the preview in the new colour
    return 0;
}

// ---------- edit mode ----------

void CTrayWnd::StartEdit() {
    if (editing_) return;
    if (dragged_) OnMoveSizeEnd(dragged_);
    editing_ = true;
    UnregisterHotkeys();          // so pressing a bound combo records it instead of firing
    RebuildLayouts();
    editLayouts_ = layouts_;
    menu_.Close();                // no tray buttons while editing: Esc or the X closes it
    overlay_.ShowEdit(editLayouts_, engine_->Settings().iconRadiusPx);
    // Keys come through the low-level hook: the overlay doesn't always get keyboard focus.
    if (!kbHook_) kbHook_ = ::SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, ::GetModuleHandleW(nullptr), 0);
}

void CTrayWnd::EndEdit(bool apply) {
    if (!editing_) return;
    editing_ = false;
    if (apply) SaveEdits();
    if (kbHook_ && !dragged_ && !overlay_.IsPicking()) { ::UnhookWindowsHookEx(kbHook_); kbHook_ = nullptr; }
    overlay_.HideEdit();
    if (enabled_) RegisterHotkeys();
}

// Edits apply as you make them; X / Esc just closes edit mode (or cancels the picker).
LRESULT CTrayWnd::OnOverlayClose(WPARAM, LPARAM) {
    if (overlay_.IsPicking()) ClosePicker();
    else EndEdit(true);
    return 0;
}

LRESULT CTrayWnd::OnOverlayToEdit(WPARAM, LPARAM) {   // picker -> zone editing
    if (!overlay_.IsPicking()) return 0;
    overlay_.HidePick();
    if (kbHook_) { ::UnhookWindowsHookEx(kbHook_); kbHook_ = nullptr; }
    pickTarget_ = nullptr;
    StartEdit();
    return 0;
}

LRESULT CTrayWnd::OnOverlaySettings(WPARAM wp, LPARAM lp) {   // picker -> settings diamond under the button
    if (!overlay_.IsPicking()) return 0;
    overlay_.HidePick();
    if (kbHook_) { ::UnhookWindowsHookEx(kbHook_); kbHook_ = nullptr; }
    pickTarget_ = nullptr;
    RefreshMenu();
    menu_.ShowSettings(CPoint(short(LOWORD(wp)), int(lp)));
    return 0;
}

LRESULT CTrayWnd::OnOverlayEdited(WPARAM, LPARAM) {
    if (editing_) SaveEdits();
    return 0;
}

void CTrayWnd::SaveEdits() {
    layouts_ = editLayouts_;
    for (const auto& m : layouts_) config_.Store(config_.active, m);
    engine_ = std::make_unique<wt::SnapEngine>(layouts_);
    SaveConfig();
    std::vector<std::wstring> lost = overlay_.TakeLostHotkeys();
    if (!lost.empty()) {
        std::wstring text = L"That ruler is gone, and so are the shortcuts of ";
        for (size_t i = 0; i < lost.size(); ++i) text += (i ? L", " : L"") + lost[i];
        Notify((text + L".").c_str());
    }
}

void CTrayWnd::SaveConfig() { winutil::SaveLayoutText(wt::Serialize(config_)); }

// ---------- zone picker ----------

bool CTrayWnd::RegisterPicker() {
    ::UnregisterHotKey(m_hWnd, kPickerHotkeyId);
    pickerPaused_ = false;
    if (pickerHotkey_.vk == 0) {   // modifiers only (e.g. Ctrl+Win+Alt): RegisterHotKey can't, a hook can
        if (!pickerHook_) pickerHook_ = ::SetWindowsHookExW(WH_KEYBOARD_LL, PickerKbProc, ::GetModuleHandleW(nullptr), 0);
        return pickerHook_ != nullptr;
    }
    if (pickerHook_) { ::UnhookWindowsHookEx(pickerHook_); pickerHook_ = nullptr; }
    return ::RegisterHotKey(m_hWnd, kPickerHotkeyId, UINT(pickerHotkey_.mods) | MOD_NOREPEAT, UINT(pickerHotkey_.vk)) != FALSE;
}

// Modifier-only picker shortcut: fires when exactly that set was held and released with no other key.
LRESULT CALLBACK CTrayWnd::PickerKbProc(int code, WPARAM wp, LPARAM lp) {
    static int held = 0, peak = 0;
    static bool other = false, masked = false;
    if (code == HC_ACTION && self_ && !self_->pickerPaused_) {
        auto* k = reinterpret_cast<KBDLLHOOKSTRUCT*>(lp);
        const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
        int bit = 0;
        switch (k->vkCode) {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: bit = wt::ModShift; break;
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: bit = wt::ModCtrl; break;
        case VK_MENU: case VK_LMENU: case VK_RMENU: bit = wt::ModAlt; break;
        case VK_LWIN: case VK_RWIN: bit = wt::ModWin; break;
        }
        const int want = self_->pickerHotkey_.mods;
        if (k->vkCode == 0xE8) {}   // our own mask key
        else if (!bit) { if (down) other = true; }
        else if (down) {
            if (!held) { peak = 0; other = false; masked = false; }
            held |= bit;
            peak |= held;
            // Win in the combo: a mask key stops the Start menu (and Alt the menu bar) on release.
            if (held == want && !masked && (want & (wt::ModWin | wt::ModAlt))) {
                masked = true;
                INPUT in[2]{};
                in[0].type = in[1].type = INPUT_KEYBOARD;
                in[0].ki.wVk = in[1].ki.wVk = 0xE8;
                in[1].ki.dwFlags = KEYEVENTF_KEYUP;
                ::SendInput(2, in, sizeof(INPUT));
            }
        } else {
            held &= ~bit;
            if (!held && peak == want && !other) self_->PostMessage(WM_HOTKEY, kPickerHotkeyId);
        }
    }
    return ::CallNextHookEx(nullptr, code, wp, lp);
}

void CTrayWnd::TogglePicker() {
    if (overlay_.IsPicking()) { ClosePicker(); return; }   // shortcut again = cancel
    if (editing_ || dragged_) return;
    // From the tray button the foreground is the taskbar, so fall back to the last real window.
    HWND fg = ::GetForegroundWindow();
    if (!winutil::IsSnappable(fg)) fg = lastActive_;
    if (!fg || !::IsWindow(fg) || !winutil::IsSnappable(fg)) { ::MessageBeep(MB_ICONWARNING); return; }
    pickTarget_ = fg;
    RebuildLayouts();
    overlay_.ShowPick(layouts_, engine_->Settings().iconRadiusPx, winutil::VisibleFrame(fg));
    if (!kbHook_) kbHook_ = ::SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, ::GetModuleHandleW(nullptr), 0);
}

void CTrayWnd::ClosePicker() {
    overlay_.HidePick();
    if (kbHook_) { ::UnhookWindowsHookEx(kbHook_); kbHook_ = nullptr; }
    if (pickTarget_ && ::IsWindow(pickTarget_)) ::SetForegroundWindow(pickTarget_);
    pickTarget_ = nullptr;
}

LRESULT CTrayWnd::OnPick(WPARAM mon, LPARAM zone) {
    HWND target = pickTarget_;
    ClosePicker();
    if (target && ::IsWindow(target) && int(mon) < (int)layouts_.size() &&
        int(zone) < (int)layouts_[mon].zones.size())
        winutil::ApplyZone(target, layouts_[mon], layouts_[mon].zones[zone]);
    return 0;
}

void CTrayWnd::Notify(const wchar_t* text) {
    NOTIFYICONDATAW nid{ sizeof nid, m_hWnd, 1 };
    nid.uFlags = NIF_INFO;
    wcscpy_s(nid.szInfoTitle, L"WindowTamer");
    wcsncpy_s(nid.szInfo, text, _TRUNCATE);
    nid.dwInfoFlags = NIIF_WARNING;
    ::Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// ---------- layouts & hotkeys ----------

void CTrayWnd::RebuildLayouts() {
    if (editing_ && !layouts_.empty()) return;   // don't pull the rug from under the editor
    BuildLayouts();
}

void CTrayWnd::BuildLayouts() {
    layouts_.clear();
    for (const auto& mon : winutil::Monitors()) layouts_.push_back(config_.Build(config_.active, mon.id, mon.workArea));
    engine_ = std::make_unique<wt::SnapEngine>(layouts_);
    overlay_.SetTabs(int(config_.layouts.size()), config_.active);
}

// ---------- layouts (global tabs) ----------

void CTrayWnd::SwitchLayout(int index) {
    if (index < 0 || index >= (int)config_.layouts.size()) return;
    if (editing_) SaveEdits();
    config_.active = index;
    SaveConfig();
    BuildLayouts();
    forcedMon_ = forcedZone_ = -1;
    if (editing_) editLayouts_ = layouts_;
    else RegisterHotkeys();   // keys are per layout
    overlay_.Refresh();
    RefreshMenu();
}

LRESULT CTrayWnd::OnOverlayLayout(WPARAM index, LPARAM) { SwitchLayout(int(index)); return 0; }

LRESULT CTrayWnd::OnOverlayLayoutAdd(WPARAM, LPARAM) {   // new layout: the 2x2 centred split everywhere
    if (!editing_) return 0;
    SaveEdits();
    SwitchLayout(config_.AddLayout());
    return 0;
}

LRESULT CTrayWnd::OnOverlayLayoutDel(WPARAM index, LPARAM) {   // later tabs move down a number
    if (!editing_ || config_.layouts.size() < 2) return 0;
    SaveEdits();
    config_.RemoveLayout(int(index));
    SaveConfig();
    BuildLayouts();
    editLayouts_ = layouts_;
    overlay_.Refresh();
    RefreshMenu();
    return 0;
}

bool CTrayWnd::OnLayoutKey(const wt::Hotkey& hk) {
    if (hk.mods || !(dragged_ || editing_ || overlay_.IsPicking())) return false;
    int n = hk.vk >= '1' && hk.vk <= '9' ? hk.vk - '0' : 0;   // top-row digits only: Num1..9 stay free for zones
    if (n) {
        if (n > (int)config_.layouts.size()) return false;
        PostMessage(WM_OVERLAY_LAYOUT, n - 1);
        return true;
    }
    if (editing_ && (hk.vk == VK_ADD || hk.vk == VK_OEM_PLUS)) {   // "+", "=" (same key) and Num+
        PostMessage(WM_OVERLAY_LAYOUTADD);
        return true;
    }
    return false;
}

void CTrayWnd::OnDisplayChange(UINT, int, int) { RebuildLayouts(); RegisterHotkeys(); }

void CTrayWnd::OnSettingChange(UINT flags, LPCTSTR) {
    if (flags == SPI_SETWORKAREA) RebuildLayouts();  // taskbar moved/resized
}

// Combos with a modifier (Ctrl/Alt/Win) work any time on the focused window.
// Plain keys (e.g. Num 7) only work while dragging, so they don't break typing.
void CTrayWnd::RegisterHotkeys() {
    UnregisterHotkeys();
    if (!enabled_ || editing_) return;
    for (const auto& m : layouts_)
        for (const auto& z : m.zones) {
            const wt::Hotkey& hk = z.hotkey;
            if (hk.Empty() || !(hk.mods & (wt::ModCtrl | wt::ModAlt | wt::ModWin))) continue;
            if (std::find(globalHotkeys_.begin(), globalHotkeys_.end(), hk) != globalHotkeys_.end()) continue;
            if (::RegisterHotKey(m_hWnd, int(globalHotkeys_.size()), UINT(hk.mods) | MOD_NOREPEAT, UINT(hk.vk)))
                globalHotkeys_.push_back(hk);
        }
}

void CTrayWnd::UnregisterHotkeys() {
    for (int id = 0; id < (int)globalHotkeys_.size(); ++id) ::UnregisterHotKey(m_hWnd, id);
    globalHotkeys_.clear();
}

void CTrayWnd::OnHotKey(UINT id, UINT, UINT) {
    if (id == kPickerHotkeyId) { TogglePicker(); return; }
    if (id >= globalHotkeys_.size()) return;
    HWND fg = ::GetForegroundWindow();
    if (!enabled_ || !winutil::IsSnappable(fg)) return;
    wt::Rect f = winutil::VisibleFrame(fg);
    int mi = engine_->MonitorAt(f.CenterX(), f.CenterY());
    if (mi < 0) return;
    const auto& m = layouts_[mi];
    for (const auto& z : m.zones)
        if (z.hotkey == globalHotkeys_[id]) { winutil::ApplyZone(fg, m, z); return; }
}

// ---------- drag tracking ----------

void CALLBACK CTrayWnd::WinEventProc(HWINEVENTHOOK, DWORD evt, HWND hwnd, LONG idObj, LONG, DWORD, DWORD) {
    if (!self_ || idObj != OBJID_WINDOW) return;
    if (evt == EVENT_SYSTEM_FOREGROUND) {
        if (winutil::IsSnappable(hwnd)) self_->lastActive_ = hwnd;
        self_->autoAlign_.OnForeground(hwnd);
    } else if (evt == EVENT_SYSTEM_MOVESIZESTART) {
        self_->autoAlign_.OnMoveSizeStart(hwnd);
        self_->OnMoveSizeStart(hwnd);
    } else if (evt == EVENT_SYSTEM_MOVESIZEEND) {
        self_->OnMoveSizeEnd(hwnd);
        self_->autoAlign_.OnMoveSizeEnd(hwnd);   // after the snap, so the zone it landed in is saved
    }
}

LRESULT CALLBACK CTrayWnd::KeyboardProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && self_ && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)) {
        auto* k = reinterpret_cast<KBDLLHOOKSTRUCT*>(lp);
        wt::Hotkey hk{ int(k->vkCode), winutil::CurrentModifiers() };
        if (!IsModifierVk(k->vkCode) && (self_->OnDragKey(hk) || self_->OnPickKey(hk) || self_->OnLayoutKey(hk) ||
                                         (self_->editing_ && self_->overlay_.RecordKey(k->vkCode, hk.mods))))
            return 1;   // swallow: the dragged app shouldn't see it
    }
    return ::CallNextHookEx(nullptr, code, wp, lp);
}

// Keys while the picker is open. Handled through the low-level hook so it works even if
// Windows refuses to give the overlay keyboard focus.
bool CTrayWnd::OnPickKey(const wt::Hotkey& hk) {
    if (!overlay_.IsPicking()) return false;
    if (hk.vk == VK_ESCAPE && hk.mods == 0) { PostMessage(WM_OVERLAY_CLOSE); return true; }
    if ((hk.vk == VK_RETURN || hk.vk == VK_SPACE) && hk.mods == 0) {
        if (overlay_.HoverZone() >= 0) PostMessage(WM_OVERLAY_PICK, overlay_.HoverMonitor(), overlay_.HoverZone());
        return true;
    }
    POINT pt;
    ::GetCursorPos(&pt);
    int mi = engine_->MonitorAt(pt.x, pt.y);
    if (mi < 0) return false;
    const auto& zones = layouts_[mi].zones;
    for (int zi = 0; zi < (int)zones.size(); ++zi)
        if (zones[zi].hotkey == hk) { PostMessage(WM_OVERLAY_PICK, mi, zi); return true; }
    return false;
}

bool CTrayWnd::OnDragKey(const wt::Hotkey& hk) {
    if (!dragged_) return false;
    POINT pt;
    ::GetCursorPos(&pt);
    int mi = engine_->MonitorAt(pt.x, pt.y);
    if (mi < 0) return false;
    const auto& zones = layouts_[mi].zones;
    for (int zi = 0; zi < (int)zones.size(); ++zi)
        if (zones[zi].hotkey == hk) {
            forcedMon_ = mi;
            forcedZone_ = zi;
            overlay_.UpdateDrag(EvaluateNow(), winutil::VisibleFrame(dragged_));
            return true;
        }
    return false;
}

void CTrayWnd::OnMoveSizeStart(HWND hwnd) {
    if (!enabled_ || editing_ || overlay_.IsPicking() || !winutil::IsSnappable(hwnd)) return;
    RebuildLayouts();
    dragged_ = hwnd;
    dragStart_ = winutil::VisibleFrame(hwnd);
    forcedMon_ = forcedZone_ = -1;
    dwellTab_ = -1;
    overlay_.ShowDrag(layouts_, engine_->Settings().iconRadiusPx, dragStart_);
    kbHook_ = ::SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, ::GetModuleHandleW(nullptr), 0);
    SetTimer(kDragTimer, kDragTimerMs, nullptr);
}

wt::SnapResult CTrayWnd::EvaluateNow() const {
    if (forcedZone_ >= 0) {   // a zone hotkey was pressed during this drag: it wins
        wt::SnapResult r;
        r.kind = wt::SnapKind::FillZone;
        r.monitor = forcedMon_;
        r.zone = forcedZone_;
        r.target = layouts_[forcedMon_].ZoneRect(layouts_[forcedMon_].zones[forcedZone_]);
        return r;
    }
    POINT pt;
    ::GetCursorPos(&pt);
    return engine_->Evaluate(dragStart_, winutil::VisibleFrame(dragged_), pt.x, pt.y);
}

void CTrayWnd::OnTimer(UINT_PTR id) {
    if (id != kDragTimer) { CFrameWnd::OnTimer(id); return; }
    if (!dragged_ || !::IsWindow(dragged_)) { OnMoveSizeEnd(dragged_); return; }
    // A maximized or Windows-snapped window gets its old size back once the drag begins, so the
    // size differs from the start and it looked like a resize (no zone icons). A resize moves at most
    // one edge per axis; all four edges moving means it's a move: start over from here.
    if (forcedZone_ < 0) {
        wt::Rect f = winutil::VisibleFrame(dragged_);
        if (f.left != dragStart_.left && f.right != dragStart_.right && f.top != dragStart_.top &&
            f.bottom != dragStart_.bottom && (f.Width() != dragStart_.Width() || f.Height() != dragStart_.Height()))
            dragStart_ = f;
    }
    // Hovering a layout tab for ~250 ms switches to that layout mid-drag.
    POINT pt;
    ::GetCursorPos(&pt);
    int tab = overlay_.TabAt(pt);
    overlay_.SetHoverTab(tab);
    if (tab != dwellTab_) { dwellTab_ = tab; dwellStart_ = ::GetTickCount64(); }
    else if (tab >= 0 && tab != config_.active && ::GetTickCount64() - dwellStart_ >= 250) SwitchLayout(tab);
    overlay_.UpdateDrag(EvaluateNow(), winutil::VisibleFrame(dragged_));
}

void CTrayWnd::OnMoveSizeEnd(HWND hwnd) {
    if (!dragged_ || hwnd != dragged_) return;
    KillTimer(kDragTimer);
    if (kbHook_) { ::UnhookWindowsHookEx(kbHook_); kbHook_ = nullptr; }
    overlay_.HideDrag();

    // Esc cancels the drag: Windows puts the window back, so the size/pos equals the start.
    if (::IsWindow(dragged_) && !(::GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
        wt::SnapResult r = EvaluateNow();
        if (r.kind == wt::SnapKind::FillZone)
            winutil::ApplyZone(dragged_, layouts_[r.monitor], layouts_[r.monitor].zones[r.zone], &dragStart_);
        else if (r.kind == wt::SnapKind::Edges)
            winutil::MoveVisibleFrameTo(dragged_, r.target);
    }
    dragged_ = nullptr;
    forcedMon_ = forcedZone_ = -1;
}
