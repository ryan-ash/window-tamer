// The hidden main window of the MFC build: tray icon, diamond menu, move/size hook, drag tracking,
// hotkeys, edit mode, the zone picker, layout tabs.
using System.Runtime.InteropServices;
using System.Windows.Interop;
using System.Windows.Threading;
using WindowTamer.Core;
using WindowTamer.Interop;
using WindowTamer.Ui;
using static WindowTamer.Interop.N;
using Rect = WindowTamer.Core.Rect;

namespace WindowTamer.App;

public sealed class Controller : IOverlayOwner, ITrayMenuOwner
{
    const int WM_TRAYICON = WM_APP + 1;
    const int PickerHotkeyId = 0xB000;   // zone hotkeys use 0..n
    static readonly uint WM_TASKBARCREATED = RegisterWindowMessage("TaskbarCreated");

    readonly HwndSource host_;
    nint Hwnd => host_.Handle;
    readonly Dispatcher disp_ = Dispatcher.CurrentDispatcher;

    readonly N.WinEventProc winEvent_;
    readonly N.HookProc kbProc_, pickerKbProc_;
    nint hook_, fgHook_, kbHook_, pickerHook_;
    bool pickerPaused_;
    nint lastActive_;
    nint icon_;
    bool enabled_ = true;

    Config config_ = new();
    List<MonitorLayout> layouts_ = new();
    List<MonitorLayout> editLayouts_ = new();
    SnapEngine engine_ = new(new List<MonitorLayout>());
    readonly OverlayWindow overlay_;
    readonly AutoAlign autoAlign_ = new();
    readonly TrayMenuWindow menu_;
    bool editing_;

    nint dragged_;
    Rect dragStart_;
    int forcedMon_ = -1, forcedZone_ = -1;
    int dwellTab_ = -1;
    ulong dwellStart_;
    readonly DispatcherTimer dragTimer_ = new(DispatcherPriority.Normal) { Interval = TimeSpan.FromMilliseconds(15) };

    readonly List<Hotkey> globalHotkeys_ = new();
    Hotkey pickerHotkey_;
    nint pickTarget_;
    readonly List<ulong> shortcutZones_ = new();
    uint accent_, frame_;
    int opacity_ = 179;

    // modifier-only picker hook state
    int pkHeld_, pkPeak_;
    bool pkOther_, pkMasked_;

    public Controller()
    {
        winEvent_ = WinEventProc;
        kbProc_ = KeyboardProc;
        pickerKbProc_ = PickerKbProc;

        var p = new HwndSourceParameters("WindowTamer") { WindowStyle = 0, Width = 0, Height = 0, PositionX = 0, PositionY = 0 };
        host_ = new HwndSource(p);
        host_.AddHook(WndProc);

        overlay_ = new OverlayWindow(this);
        menu_ = new TrayMenuWindow(this);
        overlay_.Create();
        menu_.Create();
        dragTimer_.Tick += (_, _) => OnDragTimer();

        var icons = new nint[1];
        if (Environment.ProcessPath is string exe && ExtractIconEx(exe, 0, null, icons, 1) > 0) icon_ = icons[0];

        string text = WinUtil.LoadLayoutText();
        config_ = Config.Parse(text);
        if (text.Length > 0 && !text.StartsWith("version 3"))
        {   // older file: keep a copy, save the new format
            WinUtil.SaveDataText("layout-v2-backup.txt", text);
            SaveConfig();
        }
        pickerHotkey_ = WinUtil.LoadPickerHotkey();
        accent_ = WinUtil.LoadColor("AccentColor", Theme.DefaultAccent);
        frame_ = WinUtil.LoadColor("FrameColor", Theme.DefaultFrame);
        Theme.SetAccent(accent_);
        Theme.SetFrame(frame_);
        {   // stored as 0xFF0000aa; snapped to the 10% steps of the opacity page (default 70%)
            int pct = (int)(WinUtil.LoadColor("Opacity", 0xFF000000u | 179u) & 0xFF) * 100 / 255;
            pct = Math.Clamp((pct + 5) / 10 * 10, 30, 100);
            opacity_ = (pct * 255 + 50) / 100;
        }
        overlay_.SetUserOpacity((byte)opacity_);
        RebuildLayouts();
        RegisterHotkeys();
        AddTrayIcon();
        RefreshMenu();
        if (!RegisterPicker()) Notify("The zone picker shortcut is taken by another app. Change it in Settings.");

        const uint f = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
        hook_ = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, 0, winEvent_, 0, 0, f);
        fgHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, 0, winEvent_, 0, 0, f);
        nint fg = GetForegroundWindow();
        if (WinUtil.IsPickable(fg)) lastActive_ = fg;
        autoAlign_.Start(() => layouts_);
        autoAlign_.SetEnabled(WinUtil.LoadDword("AutoAlign", 1) != 0);
    }

    public void Shutdown()
    {
        autoAlign_.Stop();
        if (hook_ != 0) UnhookWinEvent(hook_);
        if (fgHook_ != 0) UnhookWinEvent(fgHook_);
        if (kbHook_ != 0) UnhookWindowsHookEx(kbHook_);
        if (pickerHook_ != 0) UnhookWindowsHookEx(pickerHook_);
        UnregisterHotkeys();
        UnregisterHotKey(Hwnd, PickerHotkeyId);
        var nid = NOTIFYICONDATA.New(Hwnd);
        Shell_NotifyIcon(NIM_DELETE, ref nid);
        overlay_.Close();
        menu_.Close();
        if (icon_ != 0) DestroyIcon(icon_);
        host_.Dispose();
        System.Windows.Application.Current.Shutdown();
    }

    void Post(Action a) => disp_.BeginInvoke(a);

    nint WndProc(nint hwnd, int msg, nint wp, nint lp, ref bool handled)
    {
        switch (msg)
        {
            case WM_TRAYICON:
                if ((int)lp == WM_LBUTTONUP || (int)lp == WM_RBUTTONUP) OnTrayClick();
                handled = true; break;
            case WM_HOTKEY: OnHotKey((int)wp); handled = true; break;
            case WM_DISPLAYCHANGE: RebuildLayouts(); RegisterHotkeys(); break;
            case WM_SETTINGCHANGE: if ((int)wp == SPI_SETWORKAREA) RebuildLayouts(); break;
            case WM_ENDSESSION: if (wp != 0) autoAlign_.Stop(); break;
            default:
                if ((uint)msg == WM_TASKBARCREATED) AddTrayIcon();   // Explorer restarted
                break;
        }
        return 0;
    }

    // ---------- tray ----------

    void AddTrayIcon()
    {
        var nid = NOTIFYICONDATA.New(Hwnd);
        nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = WM_TRAYICON;
        nid.hIcon = icon_;
        nid.szTip = "WindowTamer";
        Shell_NotifyIcon(NIM_ADD, ref nid);
    }

    void OnTrayClick()
    {
        if (editing_) { EndEdit(true); return; }   // no menu while editing: the icon closes edit mode
        GetCursorPos(out var pt);
        RefreshMenu();
        menu_.ShowNear(pt);
    }

    public void MenuCommand(MenuCommand cmd)
    {
        switch (cmd)
        {
            case Ui.MenuCommand.Picker: TogglePicker(); break;
            case Ui.MenuCommand.Edit: if (editing_) EndEdit(true); else StartEdit(); break;
            case Ui.MenuCommand.Exit: if (editing_) EndEdit(false); Shutdown(); return;
            case Ui.MenuCommand.ToggleSnap:
                enabled_ = !enabled_;
                if (enabled_) RegisterHotkeys(); else UnregisterHotkeys();
                break;
            case Ui.MenuCommand.ToggleStartup: WinUtil.SetStartupEnabled(!WinUtil.IsStartupEnabled()); break;
            case Ui.MenuCommand.ToggleAutoAlign:
                autoAlign_.SetEnabled(!autoAlign_.Enabled);
                WinUtil.SaveDword("AutoAlign", autoAlign_.Enabled ? 1u : 0u);
                break;
        }
        RefreshMenu();
    }

    // Shortcuts page order: the picker, then zones roughly where they sit on screen.
    void RefreshMenu()
    {
        menu_.SetState(enabled_, WinUtil.IsStartupEnabled(), autoAlign_.Enabled);
        menu_.SetColors(accent_, frame_);
        menu_.SetMenuOpacity(opacity_);

        var list = new List<TrayMenuWindow.Shortcut> { new("Zone picker", pickerHotkey_, default, true, false) };
        shortcutZones_.Clear();
        shortcutZones_.Add(0);
        if (layouts_.Count > 0)
        {
            string[] order = { "Top-left", "Top-right", "Left half", "Fullscreen", "Right half", "Bottom-left", "Top half", "Bottom half", "Bottom-right" };
            var zones = layouts_[0].Zones;
            var idx = new List<int>();
            foreach (var n in order)
                for (int i = 0; i < zones.Count; ++i) if (zones[i].Name == n) idx.Add(i);
            for (int i = 0; i < zones.Count; ++i) if (!idx.Contains(i)) idx.Add(i);
            foreach (int i in idx)
            {
                var z = zones[i];
                list.Add(new(z.Name, z.Hotkey, z.Bounds, false, z.Maximize));
                shortcutZones_.Add(z.Id);
            }
        }
        menu_.SetShortcuts(list);
        overlay_.SetPickerText(WinUtil.FormatHotkey(pickerHotkey_));
    }

    public void MenuListen(bool on)
    {
        // While a shortcut is being recorded, release ours so pressing an existing one records it.
        if (on) { UnregisterHotkeys(); UnregisterHotKey(Hwnd, PickerHotkeyId); pickerPaused_ = true; }
        else { RegisterHotkeys(); RegisterPicker(); }
    }

    public void MenuShortcut(int index, Hotkey hk)
    {
        if (index >= shortcutZones_.Count) return;
        if (shortcutZones_[index] == 0)
        {   // the zone picker
            if (hk.Vk == 0 && hk.Mods == 0) return;   // it always needs a shortcut
            var old = pickerHotkey_;
            pickerHotkey_ = hk;
            if (RegisterPicker()) WinUtil.SavePickerHotkey(pickerHotkey_);
            else
            {
                Notify($"{WinUtil.FormatHotkey(pickerHotkey_)} is taken by another app, keeping {WinUtil.FormatHotkey(old)}.");
                pickerHotkey_ = old;
            }
        }
        else
        {   // the same zone on every monitor gets the key; a zone that had this key loses it
            ulong zid = shortcutZones_[index];
            foreach (var m in layouts_) { m.SetHotkey(m.FindZone(zid), hk); config_.Store(config_.Active, m); }
            foreach (var m in editLayouts_) m.SetHotkey(m.FindZone(zid), hk);
            engine_ = new SnapEngine(layouts_);
            SaveConfig();
        }
        RefreshMenu();
    }

    public void MenuOpacity(int what, int alpha)
    {
        if (what == 2) { overlay_.HidePreview(); return; }
        if (what == 1)
        {
            opacity_ = Math.Clamp(alpha, 76, 255);
            overlay_.SetUserOpacity((byte)opacity_);
            WinUtil.SaveColor("Opacity", 0xFF000000u | (uint)opacity_);
            RefreshMenu();
            overlay_.SetPreviewOpacity((byte)opacity_);
            return;
        }
        if (overlay_.IsPreviewing) overlay_.SetPreviewOpacity((byte)alpha);
        else if (!editing_ && dragged_ == 0 && !overlay_.IsPicking)
        {
            RebuildLayouts();
            Rect? win = null;
            if (lastActive_ != 0 && IsWindow(lastActive_) && WinUtil.IsPickable(lastActive_) && !IsIconic(lastActive_))
                win = WinUtil.VisibleFrame(lastActive_);
            overlay_.ShowPreview(layouts_, engine_.Settings.IconRadiusPx, (byte)alpha, what == 3, win);
            menu_.BringToTop();
        }
    }

    public void MenuColor(bool frame, uint argb)
    {
        uint c = argb | 0xFF000000u;
        if (!frame) { accent_ = c; Theme.SetAccent(c); WinUtil.SaveColor("AccentColor", c); }
        else { frame_ = c; Theme.SetFrame(c); WinUtil.SaveColor("FrameColor", c); }
        RefreshMenu();
        overlay_.SetPreviewOpacity((byte)opacity_);
    }

    // ---------- edit mode ----------

    static List<MonitorLayout> Clone(List<MonitorLayout> src) => src.Select(m =>
    {
        var c = new MonitorLayout { Id = m.Id, WorkArea = m.WorkArea, VRulers = m.VRulers.ToList(), HRulers = m.HRulers.ToList(),
                                    NextRulerId = m.NextRulerId, Hotkeys = new(m.Hotkeys) };
        c.Rebuild();
        return c;
    }).ToList();

    void StartEdit()
    {
        if (editing_) return;
        if (dragged_ != 0) OnMoveSizeEnd(dragged_);
        editing_ = true;
        UnregisterHotkeys();
        RebuildLayouts();
        editLayouts_ = Clone(layouts_);
        menu_.CloseMenu();
        overlay_.ShowEdit(editLayouts_, engine_.Settings.IconRadiusPx);
        InstallKbHook();
    }

    void EndEdit(bool apply)
    {
        if (!editing_) return;
        editing_ = false;
        if (apply) SaveEdits();
        if (kbHook_ != 0 && dragged_ == 0 && !overlay_.IsPicking) RemoveKbHook();
        overlay_.HideEdit();
        if (enabled_) RegisterHotkeys();
    }

    void InstallKbHook() { if (kbHook_ == 0) kbHook_ = SetWindowsHookEx(WH_KEYBOARD_LL, kbProc_, GetModuleHandle(null), 0); }
    void RemoveKbHook() { if (kbHook_ != 0) { UnhookWindowsHookEx(kbHook_); kbHook_ = 0; } }

    public void OverlayClose()
    {
        if (overlay_.IsPicking) ClosePicker();
        else EndEdit(true);
    }

    public void OverlayToEdit()
    {
        if (!overlay_.IsPicking) return;
        overlay_.HidePick();
        RemoveKbHook();
        pickTarget_ = 0;
        StartEdit();
    }

    public void OverlaySettings(POINT anchor)
    {
        if (!overlay_.IsPicking) return;
        overlay_.HidePick();
        RemoveKbHook();
        pickTarget_ = 0;
        RefreshMenu();
        menu_.ShowSettings(anchor);
    }

    public void OverlayEdited() { if (editing_) SaveEdits(); }

    void SaveEdits()
    {
        layouts_ = Clone(editLayouts_);
        foreach (var m in layouts_) config_.Store(config_.Active, m);
        engine_ = new SnapEngine(layouts_);
        SaveConfig();
        var lost = overlay_.TakeLostHotkeys();
        if (lost.Count > 0) Notify("That ruler is gone, and so are the shortcuts of " + string.Join(", ", lost) + ".");
    }

    void SaveConfig() => WinUtil.SaveLayoutText(config_.Serialize());

    // ---------- zone picker ----------

    bool RegisterPicker()
    {
        UnregisterHotKey(Hwnd, PickerHotkeyId);
        pickerPaused_ = false;
        if (pickerHotkey_.Vk == 0)
        {   // modifiers only (e.g. Ctrl+Win+Alt): RegisterHotKey can't, a hook can
            if (pickerHook_ == 0) pickerHook_ = SetWindowsHookEx(WH_KEYBOARD_LL, pickerKbProc_, GetModuleHandle(null), 0);
            return pickerHook_ != 0;
        }
        if (pickerHook_ != 0) { UnhookWindowsHookEx(pickerHook_); pickerHook_ = 0; }
        return RegisterHotKey(Hwnd, PickerHotkeyId, (uint)pickerHotkey_.Mods | MOD_NOREPEAT, (uint)pickerHotkey_.Vk);
    }

    // Modifier-only picker shortcut: fires when exactly that set was held and released with no other key.
    nint PickerKbProc(int code, nint wp, nint lp)
    {
        if (code == HC_ACTION && !pickerPaused_)
        {
            var k = Marshal.PtrToStructure<KBDLLHOOKSTRUCT>(lp);
            bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            int bit = WinUtil.ModBit((int)k.vkCode);
            int want = pickerHotkey_.Mods;
            if (k.vkCode == 0xE8) { }   // our own mask key
            else if (bit == 0) { if (down) pkOther_ = true; }
            else if (down)
            {
                if (pkHeld_ == 0) { pkPeak_ = 0; pkOther_ = false; pkMasked_ = false; }
                pkHeld_ |= bit;
                pkPeak_ |= pkHeld_;
                if (pkHeld_ == want && !pkMasked_ && (want & (Mod.Win | Mod.Alt)) != 0)
                {   // a mask key stops the Start menu (and Alt the menu bar) on release
                    pkMasked_ = true;
                    var inp = new INPUT[2];
                    inp[0].type = inp[1].type = INPUT_KEYBOARD;
                    inp[0].ki.wVk = inp[1].ki.wVk = 0xE8;
                    inp[1].ki.dwFlags = KEYEVENTF_KEYUP;
                    SendInput(2, inp, Marshal.SizeOf<INPUT>());
                }
            }
            else
            {
                pkHeld_ &= ~bit;
                if (pkHeld_ == 0 && pkPeak_ == want && !pkOther_) Post(() => OnHotKey(PickerHotkeyId));
            }
        }
        return CallNextHookEx(0, code, wp, lp);
    }

    void TogglePicker()
    {
        if (overlay_.IsPicking) { ClosePicker(); return; }
        if (editing_ || dragged_ != 0) return;
        // From the tray button the foreground is the taskbar, so fall back to the last real window.
        // 0.4: only windows you can see (IsPickable), so the picker never grabs an invisible one.
        nint fg = GetForegroundWindow();
        if (!WinUtil.IsPickable(fg)) fg = lastActive_;
        if (fg == 0 || !IsWindow(fg) || !WinUtil.IsPickable(fg)) { MessageBeep(MB_ICONWARNING); return; }
        pickTarget_ = fg;
        RebuildLayouts();
        overlay_.ShowPick(layouts_, engine_.Settings.IconRadiusPx, WinUtil.VisibleFrame(fg));
        InstallKbHook();
    }

    void ClosePicker()
    {
        overlay_.HidePick();
        RemoveKbHook();
        if (pickTarget_ != 0 && IsWindow(pickTarget_)) SetForegroundWindow(pickTarget_);
        pickTarget_ = 0;
    }

    public void OverlayPick(int mon, int zone)
    {
        nint target = pickTarget_;
        ClosePicker();
        if (target != 0 && IsWindow(target) && mon >= 0 && mon < layouts_.Count && zone >= 0 && zone < layouts_[mon].Zones.Count)
            WinUtil.ApplyZone(target, layouts_[mon], layouts_[mon].Zones[zone]);
    }

    void Notify(string text)
    {
        var nid = NOTIFYICONDATA.New(Hwnd);
        nid.uFlags = NIF_INFO;
        nid.szInfoTitle = "WindowTamer";
        nid.szInfo = text.Length > 255 ? text[..255] : text;
        nid.dwInfoFlags = NIIF_WARNING;
        Shell_NotifyIcon(NIM_MODIFY, ref nid);
    }

    // ---------- layouts & hotkeys ----------

    void RebuildLayouts()
    {
        if (editing_ && layouts_.Count > 0) return;   // don't pull the rug from under the editor
        BuildLayouts();
    }

    void BuildLayouts()
    {
        layouts_ = WinUtil.Monitors().Select(mon => config_.Build(config_.Active, mon.Id, mon.WorkArea)).ToList();
        engine_ = new SnapEngine(layouts_);
        overlay_.SetTabs(config_.Layouts.Count, config_.Active);
    }

    void SwitchLayout(int index)
    {
        if (index < 0 || index >= config_.Layouts.Count) return;
        if (editing_) SaveEdits();
        config_.Active = index;
        SaveConfig();
        BuildLayouts();
        forcedMon_ = forcedZone_ = -1;
        if (editing_) { editLayouts_ = Clone(layouts_); overlay_.Refresh(editLayouts_); }
        else { RegisterHotkeys(); overlay_.Refresh(layouts_); }
        RefreshMenu();
    }

    public void OverlayLayout(int index) => SwitchLayout(index);

    public void OverlayLayoutAdd()
    {
        if (!editing_) return;
        SaveEdits();
        SwitchLayout(config_.AddLayout());
    }

    public void OverlayLayoutDel(int index)
    {
        if (!editing_ || config_.Layouts.Count < 2) return;
        SaveEdits();
        config_.RemoveLayout(index);
        SaveConfig();
        BuildLayouts();
        editLayouts_ = Clone(layouts_);
        overlay_.Refresh(editLayouts_);
        RefreshMenu();
    }

    bool OnLayoutKey(Hotkey hk)
    {
        if (hk.Mods != 0 || !(dragged_ != 0 || editing_ || overlay_.IsPicking)) return false;
        int n = hk.Vk >= '1' && hk.Vk <= '9' ? hk.Vk - '0' : 0;   // top-row digits only: Num1..9 stay free for zones
        if (n != 0)
        {
            if (n > config_.Layouts.Count) return false;
            Post(() => SwitchLayout(n - 1));
            return true;
        }
        if (editing_ && (hk.Vk == VK_ADD || hk.Vk == VK_OEM_PLUS)) { Post(OverlayLayoutAdd); return true; }
        return false;
    }

    // Combos with a modifier (Ctrl/Alt/Win) work any time on the focused window.
    // Plain keys (e.g. Num 7) only work while dragging, so they don't break typing.
    void RegisterHotkeys()
    {
        UnregisterHotkeys();
        if (!enabled_ || editing_) return;
        foreach (var m in layouts_)
            foreach (var z in m.Zones)
            {
                var hk = z.Hotkey;
                if (hk.Empty || (hk.Mods & (Mod.Ctrl | Mod.Alt | Mod.Win)) == 0) continue;
                if (globalHotkeys_.Contains(hk)) continue;
                if (RegisterHotKey(Hwnd, globalHotkeys_.Count, (uint)hk.Mods | MOD_NOREPEAT, (uint)hk.Vk)) globalHotkeys_.Add(hk);
            }
    }

    void UnregisterHotkeys()
    {
        for (int id = 0; id < globalHotkeys_.Count; ++id) UnregisterHotKey(Hwnd, id);
        globalHotkeys_.Clear();
    }

    void OnHotKey(int id)
    {
        if (id == PickerHotkeyId) { TogglePicker(); return; }
        if (id < 0 || id >= globalHotkeys_.Count) return;
        nint fg = GetForegroundWindow();
        if (!enabled_ || !WinUtil.IsPickable(fg)) return;
        var f = WinUtil.VisibleFrame(fg);
        int mi = engine_.MonitorAt(f.CenterX, f.CenterY);
        if (mi < 0) return;
        var m = layouts_[mi];
        foreach (var z in m.Zones)
            if (z.Hotkey == globalHotkeys_[id]) { WinUtil.ApplyZone(fg, m, z); return; }
    }

    // ---------- drag tracking ----------

    void WinEventProc(nint hook, uint evt, nint hwnd, int idObj, int idChild, uint thread, uint time)
    {
        if (idObj != OBJID_WINDOW) return;
        if (evt == EVENT_SYSTEM_FOREGROUND)
        {
            if (WinUtil.IsPickable(hwnd)) lastActive_ = hwnd;
            autoAlign_.OnForeground(hwnd);
        }
        else if (evt == EVENT_SYSTEM_MOVESIZESTART)
        {
            autoAlign_.OnMoveSizeStart(hwnd);
            OnMoveSizeStart(hwnd);
        }
        else if (evt == EVENT_SYSTEM_MOVESIZEEND)
        {
            OnMoveSizeEnd(hwnd);
            autoAlign_.OnMoveSizeEnd(hwnd);   // after the snap, so the zone it landed in is saved
        }
    }

    nint KeyboardProc(int code, nint wp, nint lp)
    {
        if (code == HC_ACTION && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN))
        {
            var k = Marshal.PtrToStructure<KBDLLHOOKSTRUCT>(lp);
            int vk = (int)k.vkCode;
            var hk = new Hotkey(vk, WinUtil.CurrentModifiers());
            if (!WinUtil.IsModifierVk(vk) && (OnDragKey(hk) || OnPickKey(hk) || OnLayoutKey(hk) ||
                                              (editing_ && overlay_.RecordKey(vk, hk.Mods))))
                return 1;   // swallow: the dragged app shouldn't see it
        }
        return CallNextHookEx(0, code, wp, lp);
    }

    bool OnPickKey(Hotkey hk)
    {
        if (!overlay_.IsPicking) return false;
        if (hk.Vk == VK_ESCAPE && hk.Mods == 0) { Post(OverlayClose); return true; }
        if ((hk.Vk == VK_RETURN || hk.Vk == VK_SPACE) && hk.Mods == 0)
        {
            if (overlay_.HoverZone >= 0) { int m = overlay_.HoverMonitor, z = overlay_.HoverZone; Post(() => OverlayPick(m, z)); }
            return true;
        }
        GetCursorPos(out var pt);
        int mi = engine_.MonitorAt(pt.x, pt.y);
        if (mi < 0) return false;
        var zones = layouts_[mi].Zones;
        for (int zi = 0; zi < zones.Count; ++zi)
            if (zones[zi].Hotkey == hk) { int z = zi; Post(() => OverlayPick(mi, z)); return true; }
        return false;
    }

    bool OnDragKey(Hotkey hk)
    {
        if (dragged_ == 0) return false;
        GetCursorPos(out var pt);
        int mi = engine_.MonitorAt(pt.x, pt.y);
        if (mi < 0) return false;
        var zones = layouts_[mi].Zones;
        for (int zi = 0; zi < zones.Count; ++zi)
            if (zones[zi].Hotkey == hk)
            {
                forcedMon_ = mi;
                forcedZone_ = zi;
                overlay_.UpdateDrag(EvaluateNow(), WinUtil.VisibleFrame(dragged_));
                return true;
            }
        return false;
    }

    void OnMoveSizeStart(nint hwnd)
    {
        if (!enabled_ || editing_ || overlay_.IsPicking || !WinUtil.IsSnappable(hwnd)) return;
        RebuildLayouts();
        dragged_ = hwnd;
        dragStart_ = WinUtil.VisibleFrame(hwnd);
        forcedMon_ = forcedZone_ = -1;
        dwellTab_ = -1;
        overlay_.ShowDrag(layouts_, engine_.Settings.IconRadiusPx, dragStart_);
        RemoveKbHook();
        InstallKbHook();
        dragTimer_.Start();
    }

    SnapResult EvaluateNow()
    {
        if (forcedZone_ >= 0)
            return new SnapResult { Kind = SnapKind.FillZone, Monitor = forcedMon_, Zone = forcedZone_,
                                    Target = layouts_[forcedMon_].ZoneRect(layouts_[forcedMon_].Zones[forcedZone_]) };
        GetCursorPos(out var pt);
        return engine_.Evaluate(dragStart_, WinUtil.VisibleFrame(dragged_), pt.x, pt.y);
    }

    void OnDragTimer()
    {
        if (dragged_ == 0 || !IsWindow(dragged_)) { OnMoveSizeEnd(dragged_); dragTimer_.Stop(); return; }
        // A maximized or Windows-snapped window gets its old size back once the drag begins; all four
        // edges moving means it's a move: start over from here.
        if (forcedZone_ < 0)
        {
            var f = WinUtil.VisibleFrame(dragged_);
            if (f.Left != dragStart_.Left && f.Right != dragStart_.Right && f.Top != dragStart_.Top &&
                f.Bottom != dragStart_.Bottom && (f.Width != dragStart_.Width || f.Height != dragStart_.Height))
                dragStart_ = f;
        }
        // Hovering a layout tab for ~250 ms switches to that layout mid-drag.
        GetCursorPos(out var pt);
        int tab = overlay_.TabAt(pt);
        overlay_.SetHoverTab(tab);
        if (tab != dwellTab_) { dwellTab_ = tab; dwellStart_ = GetTickCount64(); }
        else if (tab >= 0 && tab != config_.Active && GetTickCount64() - dwellStart_ >= 250) SwitchLayout(tab);
        overlay_.UpdateDrag(EvaluateNow(), WinUtil.VisibleFrame(dragged_));
    }

    void OnMoveSizeEnd(nint hwnd)
    {
        if (dragged_ == 0 || hwnd != dragged_) return;
        dragTimer_.Stop();
        RemoveKbHook();
        overlay_.HideDrag();
        // Esc cancels the drag: Windows puts the window back, so the size/pos equals the start.
        if (IsWindow(dragged_) && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) == 0)
        {
            var r = EvaluateNow();
            if (r.Kind == SnapKind.FillZone) WinUtil.ApplyZone(dragged_, layouts_[r.Monitor], layouts_[r.Monitor].Zones[r.Zone], dragStart_);
            else if (r.Kind == SnapKind.Edges) WinUtil.MoveVisibleFrameTo(dragged_, r.Target);
        }
        dragged_ = 0;
        forcedMon_ = forcedZone_ = -1;
    }
}
