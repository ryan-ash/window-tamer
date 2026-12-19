// Small Win32 helpers: frame bounds, moving windows, monitors, hotkeys, autostart, storage.
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32;
using WindowTamer.Core;
using static WindowTamer.Interop.N;

namespace WindowTamer.Interop;

public record MonitorInfo(string Id, Rect WorkArea);

public static class WinUtil
{
    const string AppKey = @"Software\WindowTamer";
    const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run";
    const string RunValue = "WindowTamer";

    public static Rect ToRect(RECT r) => new(r.left, r.top, r.right, r.bottom);
    public static RECT ToRECT(Rect r) => new() { left = r.Left, top = r.Top, right = r.Right, bottom = r.Bottom };

    /// <summary>Visible frame of a window (without the invisible ~7px resize borders on Win10/11).</summary>
    public static Rect VisibleFrame(nint hwnd)
    {
        if (DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, out RECT r, Marshal.SizeOf<RECT>()) != 0)
            GetWindowRect(hwnd, out r);
        return ToRect(r);
    }

    /// <summary>Place a window so that its *visible* frame equals `frame`.</summary>
    public static void MoveVisibleFrameTo(nint hwnd, Rect frame, uint extraFlags = 0)
    {
        if (IsZoomed(hwnd) || IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        GetWindowRect(hwnd, out RECT win);
        var vis = VisibleFrame(hwnd);
        int l = vis.Left - win.left, t = vis.Top - win.top, r = win.right - vis.Right, b = win.bottom - vis.Bottom;
        SetWindowPos(hwnd, 0, frame.Left - l, frame.Top - t, frame.Width + l + r, frame.Height + t + b,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | extraFlags);
    }

    /// <summary>
    /// 0.4 fix: some apps (hardware monitors and the like) veto or undo a resize. Move, then look again
    /// shortly after; if it isn't there, retry without WM_WINDOWPOSCHANGING, and if the size still won't
    /// take, at least centre the window in the zone.
    /// </summary>
    public static void MoveVisibleFrameToChecked(nint hwnd, Rect frame)
    {
        MoveVisibleFrameTo(hwnd, frame);
        if (Near(VisibleFrame(hwnd), frame)) { Later(); return; }
        Retry();
        Later();

        void Later()
        {
            var t = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMilliseconds(150) };
            t.Tick += (_, _) =>
            {
                t.Stop();
                if (!IsWindow(hwnd) || IsZoomed(hwnd) || IsIconic(hwnd) || Near(VisibleFrame(hwnd), frame)) return;
                Retry();
            };
            t.Start();
        }
        void Retry()
        {
            MoveVisibleFrameTo(hwnd, frame, SWP_NOSENDCHANGING);
            var now = VisibleFrame(hwnd);
            if (Near(now, frame)) return;
            // the size is the app's call (minimum size, fixed size): keep it, centre it in the zone
            int w = now.Width, h = now.Height;
            var centred = new Rect(frame.CenterX - w / 2, frame.CenterY - h / 2, frame.CenterX - w / 2 + w, frame.CenterY - h / 2 + h);
            MoveVisibleFrameTo(hwnd, centred);
        }
        static bool Near(Rect a, Rect b) => Math.Abs(a.Left - b.Left) <= 2 && Math.Abs(a.Top - b.Top) <= 2 &&
                                           Math.Abs(a.Right - b.Right) <= 2 && Math.Abs(a.Bottom - b.Bottom) <= 2;
    }

    /// <summary>
    /// Put a window into a zone: resize to it, or maximize on that monitor for a fullscreen zone.
    /// Fullscreen on an already-maximized window restores it instead. restoreFrame = where restore goes back to.
    /// </summary>
    public static void ApplyZone(nint hwnd, MonitorLayout m, Zone z, Rect? restoreFrame = null)
    {
        if (!z.Maximize) { MoveVisibleFrameToChecked(hwnd, m.ZoneRect(z)); return; }

        nint target = MonitorFromPoint(new POINT { x = m.WorkArea.CenterX, y = m.WorkArea.CenterY }, MONITOR_DEFAULTTONEAREST);
        nint current = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (IsZoomed(hwnd) && current == target && restoreFrame == null) { ShowWindow(hwnd, SW_RESTORE); return; }

        var wp = WINDOWPLACEMENT.New();
        GetWindowPlacement(hwnd, ref wp);
        var normal = wp.rcNormalPosition;

        if (restoreFrame is Rect rf && !IsZoomed(hwnd))
        {
            GetWindowRect(hwnd, out RECT win);
            var vis = VisibleFrame(hwnd);
            int dx = normal.left - win.left, dy = normal.top - win.top;
            normal = new RECT
            {
                left = rf.Left - (vis.Left - win.left) + dx, top = rf.Top - (vis.Top - win.top) + dy,
                right = rf.Right + (win.right - vis.Right) + dx, bottom = rf.Bottom + (win.bottom - vis.Bottom) + dy,
            };
        }
        else if (current != target)
        {
            var from = MONITORINFOEX.New(); var to = MONITORINFOEX.New();
            GetMonitorInfo(current, ref from);
            GetMonitorInfo(target, ref to);
            int ox = to.rcWork.left - from.rcWork.left, oy = to.rcWork.top - from.rcWork.top;
            normal.left += ox; normal.right += ox; normal.top += oy; normal.bottom += oy;
        }
        wp.rcNormalPosition = normal;
        wp.showCmd = SW_SHOWMAXIMIZED;
        wp.flags = 0;
        SetWindowPlacement(hwnd, ref wp);
    }

    /// <summary>A top-level window we should touch (visible, not a tool window, not us).</summary>
    public static bool IsSnappable(nint hwnd)
    {
        if (hwnd == 0 || !IsWindowVisible(hwnd)) return false;
        if (GetAncestor(hwnd, GA_ROOT) != hwnd) return false;
        long ex = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
        if ((ex & WS_EX_TOOLWINDOW) != 0) return false;
        GetWindowThreadProcessId(hwnd, out uint pid);
        return pid != GetCurrentProcessId();
    }

    public static bool IsCloaked(nint hwnd) =>
        DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, out int c, 4) == 0 && c != 0;

    /// <summary>
    /// 0.4 fix: what the zone picker may grab. Snappable, and also something you can actually see:
    /// not cloaked, not fully transparent, has a frame (caption or sizing border), not zero-sized.
    /// Keeps the picker off the invisible ownerless windows some apps leave around.
    /// </summary>
    public static bool IsPickable(nint hwnd)
    {
        if (!IsSnappable(hwnd) || IsCloaked(hwnd)) return false;
        long st = GetWindowLongPtr(hwnd, GWL_STYLE), ex = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
        if ((st & WS_CHILD) != 0) return false;
        if ((st & WS_CAPTION) != WS_CAPTION && (st & WS_THICKFRAME) == 0) return false;
        if ((ex & WS_EX_LAYERED) != 0 && GetLayeredWindowAttributes(hwnd, out _, out byte a, out uint fl) && (fl & LWA_ALPHA) != 0 && a == 0)
            return false;
        if (!IsIconic(hwnd)) { var f = VisibleFrame(hwnd); if (f.Width <= 1 || f.Height <= 1) return false; }
        return true;
    }

    /// <summary>All monitors, primary first.</summary>
    public static List<MonitorInfo> Monitors()
    {
        var v = new List<MonitorInfo>();
        EnumDisplayMonitors(0, 0, (nint mon, nint _, ref RECT _, nint _) =>
        {
            var mi = MONITORINFOEX.New();
            if (GetMonitorInfo(mon, ref mi))
            {
                var info = new MonitorInfo(mi.szDevice, ToRect(mi.rcWork));
                if ((mi.dwFlags & MONITORINFOF_PRIMARY) != 0) v.Insert(0, info); else v.Add(info);
            }
            return true;
        }, 0);
        return v;
    }

    public static string MonitorId(nint mon)
    {
        var mi = MONITORINFOEX.New();
        return GetMonitorInfo(mon, ref mi) ? mi.szDevice : "";
    }

    /// <summary>Modifier keys held, as Mod bits. async = physical state now; else as of the message being handled.</summary>
    public static int CurrentModifiers(bool async = true)
    {
        bool Down(int vk) => ((async ? GetAsyncKeyState(vk) : GetKeyState(vk)) & 0x8000) != 0;
        int m = 0;
        if (Down(VK_CONTROL)) m |= Mod.Ctrl;
        if (Down(VK_MENU)) m |= Mod.Alt;
        if (Down(VK_SHIFT)) m |= Mod.Shift;
        if (Down(VK_LWIN) || Down(VK_RWIN)) m |= Mod.Win;
        return m;
    }

    public static bool IsModifierVk(int vk) => vk is VK_SHIFT or VK_CONTROL or VK_MENU or VK_LWIN or VK_RWIN
        or VK_LSHIFT or VK_RSHIFT or VK_LCONTROL or VK_RCONTROL or VK_LMENU or VK_RMENU;

    public static int ModBit(int vk) => vk switch
    {
        VK_SHIFT or VK_LSHIFT or VK_RSHIFT => Mod.Shift,
        VK_CONTROL or VK_LCONTROL or VK_RCONTROL => Mod.Ctrl,
        VK_MENU or VK_LMENU or VK_RMENU => Mod.Alt,
        VK_LWIN or VK_RWIN => Mod.Win,
        _ => 0,
    };

    /// <summary>"Ctrl+Alt+Num 7"</summary>
    public static string FormatHotkey(Hotkey hk)
    {
        if (hk.Vk == 0 && hk.Mods == 0) return "";
        var s = new StringBuilder();
        if ((hk.Mods & Mod.Ctrl) != 0) s.Append("Ctrl+");
        if ((hk.Mods & Mod.Alt) != 0) s.Append("Alt+");
        if ((hk.Mods & Mod.Shift) != 0) s.Append("Shift+");
        if ((hk.Mods & Mod.Win) != 0) s.Append("Win+");
        if (hk.Vk == 0) { s.Length--; return s.ToString(); }
        int vk = hk.Vk;
        string name;
        if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) name = $"Num {vk - VK_NUMPAD0}";
        else if (vk >= VK_F1 && vk <= VK_F24) name = $"F{vk - VK_F1 + 1}";
        else if (vk is >= '0' and <= '9' or >= 'A' and <= 'Z') name = ((char)vk).ToString();
        else
        {
            int sc = (int)MapVirtualKey((uint)vk, 0) << 16;
            if (vk is VK_INSERT or VK_DELETE or VK_HOME or VK_END or VK_PRIOR or VK_NEXT or VK_LEFT or VK_RIGHT
                or VK_UP or VK_DOWN or VK_DIVIDE or VK_NUMLOCK) sc |= 1 << 24;
            var buf = new StringBuilder(64);
            name = GetKeyNameText(sc, buf, 64) > 0 ? buf.ToString() : $"Key {vk}";
        }
        return s + name;
    }

    // ---------- storage ----------

    static string DataPath(string name, bool createDir)
    {
        string dir = Path.Combine(Environment.GetEnvironmentVariable("APPDATA") ?? "", "WindowTamer");
        if (createDir) Directory.CreateDirectory(dir);
        return Path.Combine(dir, name);
    }

    static readonly UTF8Encoding Utf8 = new(false);
    public static string LoadDataText(string name)
    {
        try { return File.ReadAllText(DataPath(name, false), Utf8); } catch { return ""; }
    }
    public static void SaveDataText(string name, string text)
    {
        try { File.WriteAllText(DataPath(name, true), text, Utf8); } catch { }
    }
    public static void AppendDataText(string name, string text)
    {
        try { File.AppendAllText(DataPath(name, true), text, Utf8); } catch { }
    }
    public static bool DataFileExists(string name) => File.Exists(DataPath(name, false));
    public static string LoadLayoutText() => LoadDataText("layout.txt");
    public static void SaveLayoutText(string t) => SaveDataText("layout.txt", t);

    /// <summary>Lower-case exe path of the process that owns the window ("" if it can't be opened).</summary>
    public static string ProcessPath(nint hwnd)
    {
        GetWindowThreadProcessId(hwnd, out uint pid);
        nint p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, pid);
        if (p == 0) return "";
        var buf = new StringBuilder(520);
        int n = buf.Capacity;
        string o = QueryFullProcessImageName(p, 0, buf, ref n) ? buf.ToString(0, n) : "";
        CloseHandle(p);
        return o.ToLowerInvariant();
    }

    public static uint LoadDword(string name, uint fallback)
    {
        using var k = Registry.CurrentUser.OpenSubKey(AppKey);
        return k?.GetValue(name) is int v && k.GetValueKind(name) == RegistryValueKind.DWord ? unchecked((uint)v) : fallback;
    }
    public static void SaveDword(string name, uint v)
    {
        using var k = Registry.CurrentUser.CreateSubKey(AppKey);
        k.SetValue(name, unchecked((int)v), RegistryValueKind.DWord);
    }

    public static Hotkey LoadPickerHotkey()
    {
        uint v = LoadDword("PickerHotkey", 0);
        return v != 0 ? new Hotkey((int)(v & 0xFFFF), (int)(v >> 16)) : new Hotkey('X', Mod.Ctrl | Mod.Win);
    }
    public static void SavePickerHotkey(Hotkey hk) => SaveDword("PickerHotkey", ((uint)hk.Mods << 16) | (uint)hk.Vk);

    public static uint LoadColor(string name, uint fallback)
    {
        using var k = Registry.CurrentUser.OpenSubKey(AppKey);
        return k?.GetValue(name) is int v && k.GetValueKind(name) == RegistryValueKind.DWord ? unchecked((uint)v) | 0xFF000000u : fallback;
    }
    public static void SaveColor(string name, uint argb) => SaveDword(name, argb);

    static string ExePathQuoted() => "\"" + Environment.ProcessPath + "\"";

    public static bool IsStartupEnabled()
    {
        using var k = Registry.CurrentUser.OpenSubKey(RunKey);
        return k?.GetValue(RunValue) is string s && string.Equals(s, ExePathQuoted(), StringComparison.OrdinalIgnoreCase);
    }
    public static void SetStartupEnabled(bool on)
    {
        using var k = Registry.CurrentUser.OpenSubKey(RunKey, true);
        if (k == null) return;
        if (on) k.SetValue(RunValue, ExePathQuoted(), RegistryValueKind.String);
        else k.DeleteValue(RunValue, false);
    }

    /// <summary>Ask Windows to draw our popup menus dark (uxtheme ordinals 135/136).</summary>
    public static void EnableDarkMenus()
    {
        nint ux = LoadLibraryEx("uxtheme.dll", 0, 0x800);
        if (ux == 0) return;
        nint set = GetProcAddress(ux, 135), flush = GetProcAddress(ux, 136);
        unsafe
        {
            if (set != 0) ((delegate* unmanaged[Stdcall]<int, int>)set)(2);
            if (flush != 0) ((delegate* unmanaged[Stdcall]<void>)flush)();
        }
    }
}
