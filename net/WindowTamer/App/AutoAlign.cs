// Auto-align new windows.
//  - The first window of an app goes back where that app's first window was when it last closed.
//  - Startup grace: windows of the app that show up in the first ~1.5 s are left alone, and if more
//    than one shows up (a session restore) the cached position is undone.
//  - After the grace, a new window that almost fills a zone (every edge < 30 px off) is snapped into it.
// Event driven: callbacks from out-of-context WinEvent hooks, plus a short timer only while
// something is pending (grace, a re-check, an unsaved cache).
using System.Windows.Threading;
using WindowTamer.Core;
using WindowTamer.Interop;
using static WindowTamer.Interop.N;

namespace WindowTamer.App;

public sealed class AutoAlign
{
    const ulong GraceMs = 1500, RecheckMs = 600, SaveEveryMs = 2000, SettleMs = 300;
    const int RefillTol = 30;
    const string CacheFile = "positions.txt", ExcludeFile = "autoalign-exclude.txt";
    const string DefaultExcludes =
        "# Apps auto-align leaves alone. One exe name per line, * and ? work.\r\n" +
        "msiexec.exe\r\n*setup*.exe\r\n*install*.exe\r\nunins*.exe\r\napplicationframehost.exe\r\nconsent.exe\r\n";

    sealed class Win { public nint Hwnd; public bool HavePos; public CachedPos Pos; }
    sealed class AppState
    {
        public List<Win> Wins = new();   // oldest first: Wins[0] has the "first window" role
        public ulong GraceUntil;
        public int GraceCount;
        public bool Applied;
        public WINDOWPLACEMENT Before;
    }
    record struct Check(nint Hwnd, ulong Due, Rect Target);
    record struct Settle(nint Hwnd, ulong Due);

    Func<List<MonitorLayout>>? layouts_;
    bool enabled_;
    nint objHook_, minHook_, cloakHook_;
    readonly N.WinEventProc proc_;
    readonly DispatcherTimer timer_ = new() { Interval = TimeSpan.FromMilliseconds(100) };

    PositionCache cache_ = new();
    readonly Dictionary<string, AppState> apps_ = new();
    readonly Dictionary<nint, string> owner_ = new();
    readonly List<Check> checks_ = new();
    readonly List<Settle> settles_ = new();
    bool log_;
    List<string> excludes_ = new();
    bool dirty_;
    ulong lastSave_;
    nint lastFg_;

    public AutoAlign()
    {
        proc_ = EventProc;
        timer_.Tick += (_, _) => Tick();
    }

    public bool Enabled => enabled_;

    public void Start(Func<List<MonitorLayout>> layouts)
    {
        layouts_ = layouts;
        cache_ = PositionCache.Parse(WinUtil.LoadDataText(CacheFile));
        LoadExcludes();
        log_ = WinUtil.LoadDword("AutoAlignLog", 0) != 0;
    }

    void Log(string s)
    {
        if (!log_) return;
        WinUtil.AppendDataText("autoalign.log", $"{DateTime.Now:HH:mm:ss.fff} {s}\r\n");
    }

    /// <summary>Saves, unhooks.</summary>
    public void Stop()
    {
        foreach (var (key, app) in apps_)
        {
            if (app.Wins.Count == 0) continue;
            Snapshot(app.Wins[0].Hwnd);
            if (app.Wins[0].HavePos) { cache_[key] = app.Wins[0].Pos; dirty_ = true; }
        }
        if (dirty_) { WinUtil.SaveDataText(CacheFile, cache_.Serialize()); dirty_ = false; }
        Hook(false);
        timer_.Stop();
        apps_.Clear();
        owner_.Clear();
        checks_.Clear();
    }

    public void SetEnabled(bool on)
    {
        if (on == enabled_) return;
        enabled_ = on;
        if (on)
        {
            LoadExcludes();
            Hook(true);
            EnumWindows((h, _) => { OnShow(h, true); return true; }, 0);
        }
        else
        {
            Stop();
            cache_ = PositionCache.Parse(WinUtil.LoadDataText(CacheFile));
        }
    }

    void Hook(bool on)
    {
        const uint f = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
        if (on)
        {
            if (objHook_ == 0) objHook_ = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE, 0, proc_, 0, 0, f);
            if (cloakHook_ == 0) cloakHook_ = SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, 0, proc_, 0, 0, f);
            if (minHook_ == 0) minHook_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, 0, proc_, 0, 0, f);
        }
        else
        {
            if (objHook_ != 0) { UnhookWinEvent(objHook_); objHook_ = 0; }
            if (minHook_ != 0) { UnhookWinEvent(minHook_); minHook_ = 0; }
            if (cloakHook_ != 0) { UnhookWinEvent(cloakHook_); cloakHook_ = 0; }
        }
    }

    void EventProc(nint hook, uint evt, nint hwnd, int idObj, int idChild, uint thread, uint time)
    {
        if (!enabled_ || idObj != OBJID_WINDOW || idChild != CHILDID_SELF || hwnd == 0) return;
        switch (evt)
        {
            case EVENT_OBJECT_SHOW:
            case EVENT_OBJECT_UNCLOAKED: OnShow(hwnd, false); break;
            case EVENT_OBJECT_HIDE: OnHide(hwnd); break;
            case EVENT_OBJECT_DESTROY: OnDestroy(hwnd); break;
            case EVENT_SYSTEM_MINIMIZESTART:
            case EVENT_SYSTEM_MINIMIZEEND: if (owner_.ContainsKey(hwnd)) Snapshot(hwnd); break;
        }
    }

    public void OnForeground(nint hwnd)
    {
        if (!enabled_) return;
        if (lastFg_ != 0 && lastFg_ != hwnd && owner_.ContainsKey(lastFg_)) Snapshot(lastFg_);
        if (owner_.ContainsKey(hwnd)) Snapshot(hwnd);
        lastFg_ = hwnd;
    }

    /// <summary>The user took over: no re-check for this window.</summary>
    public void OnMoveSizeStart(nint hwnd)
    {
        checks_.RemoveAll(c => c.Hwnd == hwnd);
        settles_.RemoveAll(s => s.Hwnd == hwnd);
    }

    public void OnMoveSizeEnd(nint hwnd) { if (enabled_ && owner_.ContainsKey(hwnd)) Snapshot(hwnd); }

    // ---------- tracking ----------

    static bool Eligible(nint hwnd, bool adopt)
    {
        if (!WinUtil.IsSnappable(hwnd) || GetWindow(hwnd, GW_OWNER) != 0) return false;
        long st = GetWindowLongPtr(hwnd, GWL_STYLE);
        if ((st & WS_CAPTION) != WS_CAPTION || (st & WS_CHILD) != 0) return false;
        if (adopt) return true;
        return !WinUtil.IsCloaked(hwnd);
    }

    bool Excluded(string exe)
    {
        string name = Path.GetFileName(exe);
        foreach (var p in excludes_) if (PathMatchSpec(name, p)) return true;
        return false;
    }

    void LoadExcludes()
    {
        if (!WinUtil.DataFileExists(ExcludeFile)) WinUtil.SaveDataText(ExcludeFile, DefaultExcludes);
        excludes_ = WinUtil.LoadDataText(ExcludeFile).Split('\n')
            .Select(l => l.Trim(' ', '\t', '\r'))
            .Where(l => l.Length > 0 && l[0] != '#').ToList();
    }

    AppState? AppOf(nint hwnd, out string key)
    {
        key = "";
        if (!owner_.TryGetValue(hwnd, out var k)) return null;
        key = k;
        return apps_.GetValueOrDefault(k);
    }

    void OnShow(nint hwnd, bool adopt)
    {
        if (owner_.ContainsKey(hwnd) || !Eligible(hwnd, adopt)) return;
        string key = WinUtil.ProcessPath(hwnd);
        if (key.Length == 0 || Excluded(key)) return;

        if (!apps_.TryGetValue(key, out var a)) apps_[key] = a = new AppState();
        if (!adopt)
        {
            var f = WinUtil.VisibleFrame(hwnd);
            Log($"show {hwnd:X} {key}  {f.Left},{f.Top} {f.Width}x{f.Height}  open={a.Wins.Count}");
        }
        a.Wins.RemoveAll(w =>
        {
            if (IsWindow(w.Hwnd)) return false;
            owner_.Remove(w.Hwnd);
            if (w.HavePos && a.Wins.Count == 1) { cache_[key] = w.Pos; SaveSoon(); }
            return true;
        });

        ulong now = GetTickCount64();
        owner_[hwnd] = key;
        a.Wins.Add(new Win { Hwnd = hwnd });

        if (adopt) { Snapshot(hwnd); return; }

        if (a.Wins.Count == 1)
        {
            a.GraceUntil = now + GraceMs;
            a.GraceCount = 1;
            a.Applied = false;
            if (cache_.TryGetValue(key, out var c))
            {
                a.Before = WINDOWPLACEMENT.New();
                GetWindowPlacement(hwnd, ref a.Before);
                a.Applied = ApplyCached(hwnd, c);
                Log($"  first window: cached {c.Normal.Left},{c.Normal.Top}-{c.Normal.Right},{c.Normal.Bottom} max={(c.Maximized ? 1 : 0)} zone={c.Zone:x} -> {(a.Applied ? "applied" : "failed")}");
            }
            else Log("  first window: nothing cached");
            ArmTimer();
        }
        else if (now < a.GraceUntil)
        {
            if (++a.GraceCount == 2 && a.Applied && IsWindow(a.Wins[0].Hwnd))
            {
                nint first = a.Wins[0].Hwnd;
                checks_.RemoveAll(c => c.Hwnd == first);
                SetWindowPlacement(first, ref a.Before);
                Log("  2nd window in grace: undid the cached move");
            }
            a.Applied = false;
        }
        else
        {
            settles_.Add(new(hwnd, now + SettleMs));
            ArmTimer();
        }
        Snapshot(hwnd);
    }

    void OnHide(nint hwnd) { if (owner_.ContainsKey(hwnd) && IsWindow(hwnd)) Snapshot(hwnd); }

    void OnDestroy(nint hwnd)
    {
        var a = AppOf(hwnd, out var key);
        owner_.Remove(hwnd);
        checks_.RemoveAll(c => c.Hwnd == hwnd);
        settles_.RemoveAll(s => s.Hwnd == hwnd);
        if (a == null) return;
        int i = a.Wins.FindIndex(w => w.Hwnd == hwnd);
        if (i < 0) return;
        if (a.Wins.Count == 1 && a.Wins[i].HavePos) { cache_[key] = a.Wins[i].Pos; SaveSoon(); }
        a.Wins.RemoveAt(i);
        if (a.Wins.Count == 0) apps_.Remove(key);
    }

    static bool Close(Rect a, Rect b, int tol) =>
        Math.Abs(a.Left - b.Left) <= tol && Math.Abs(a.Top - b.Top) <= tol && Math.Abs(a.Right - b.Right) <= tol && Math.Abs(a.Bottom - b.Bottom) <= tol;

    void Snapshot(nint hwnd)
    {
        var a = AppOf(hwnd, out _);
        if (a == null || !IsWindow(hwnd)) return;
        var w = a.Wins.Find(x => x.Hwnd == hwnd);
        if (w == null) return;
        var wp = WINDOWPLACEMENT.New();
        if (!GetWindowPlacement(hwnd, ref wp)) return;
        var normal = WinUtil.ToRect(wp.rcNormalPosition);
        if (normal.Width <= 0 || normal.Height <= 0) return;
        bool iconic = IsIconic(hwnd);
        bool max = IsZoomed(hwnd) || (iconic && (wp.flags & WPF_RESTORETOMAXIMIZED) != 0);
        string mon = WinUtil.MonitorId(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
        ulong zone = 0;
        if (!max && !iconic && layouts_ != null)
        {
            var f = WinUtil.VisibleFrame(hwnd);
            foreach (var m in layouts_())
                if (m.Id == mon)
                    foreach (var z in m.Zones)
                        if (z.Id != 0 && !z.Maximize && Close(m.ZoneRect(z), f, 2)) { zone = z.Id; break; }
        }
        w.Pos = new CachedPos(normal, max, mon, zone);
        w.HavePos = true;
    }

    // ---------- placing ----------

    bool ApplyCached(nint hwnd, CachedPos c)
    {
        if (c.Zone != 0 && !c.Maximized && layouts_ != null)
            foreach (var m in layouts_())
                if (m.Id == c.Monitor)
                    foreach (var z in m.Zones)
                        if (z.Id == c.Zone && !z.Maximize)
                        {
                            if (IsZoomed(hwnd) || IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
                            WinUtil.MoveVisibleFrameTo(hwnd, m.ZoneRect(z));
                            Recheck(hwnd, m.ZoneRect(z));
                            return true;
                        }

        var wp = WINDOWPLACEMENT.New();
        GetWindowPlacement(hwnd, ref wp);
        var r = WinUtil.ToRECT(c.Normal);
        if (MonitorFromRect(ref r, MONITOR_DEFAULTTONULL) == 0)
        {   // that monitor is gone: centre on the primary one (workspace coords start at its work area)
            var mi = MONITORINFOEX.New();
            GetMonitorInfo(MonitorFromPoint(new POINT(), MONITOR_DEFAULTTOPRIMARY), ref mi);
            int ww = mi.rcWork.right - mi.rcWork.left, wh = mi.rcWork.bottom - mi.rcWork.top;
            int w = Math.Min(c.Normal.Width, ww), h = Math.Min(c.Normal.Height, wh);
            r = new RECT { left = (ww - w) / 2, top = (wh - h) / 2 };
            r.right = r.left + w; r.bottom = r.top + h;
        }
        wp.rcNormalPosition = r;
        wp.showCmd = c.Maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        wp.flags = 0;
        if (!SetWindowPlacement(hwnd, ref wp)) return false;
        if (!c.Maximized) Recheck(hwnd, WinUtil.VisibleFrame(hwnd));
        return true;
    }

    void Refill(nint hwnd)
    {
        if (layouts_ == null || IsZoomed(hwnd) || IsIconic(hwnd)) { Log($"  refill {hwnd:X}: maximized/minimized, skip"); return; }
        var f = WinUtil.VisibleFrame(hwnd);
        foreach (var m in layouts_())
        {
            if (!m.WorkArea.Contains(f.CenterX, f.CenterY)) continue;
            int zi = PositionCache.RefillZone(m, f, RefillTol);
            if (zi < 0)
            {
                int bestWorst = int.MaxValue; string bestName = "";
                foreach (var z in m.Zones)
                {
                    var r = m.ZoneRect(z);
                    int w = new[] { Math.Abs(r.Left - f.Left), Math.Abs(r.Top - f.Top), Math.Abs(r.Right - f.Right), Math.Abs(r.Bottom - f.Bottom) }.Max();
                    if (!z.Maximize && w < bestWorst) { bestWorst = w; bestName = z.Name; }
                }
                Log($"  refill {hwnd:X} at {f.Left},{f.Top} {f.Width}x{f.Height}: no zone (closest {bestName}, worst edge {bestWorst} px)");
                return;
            }
            Log($"  refill {hwnd:X} -> {m.Zones[zi].Name}");
            var target = m.ZoneRect(m.Zones[zi]);
            if (target == f) return;
            WinUtil.MoveVisibleFrameTo(hwnd, target);
            Recheck(hwnd, target);
            return;
        }
    }

    void Recheck(nint hwnd, Rect target)
    {
        checks_.RemoveAll(c => c.Hwnd == hwnd);
        checks_.Add(new(hwnd, GetTickCount64() + RecheckMs, target));
        ArmTimer();
    }

    // ---------- timer ----------

    void SaveSoon() { dirty_ = true; ArmTimer(); }
    void ArmTimer() { if (!timer_.IsEnabled) timer_.Start(); }

    void Tick()
    {
        ulong now = GetTickCount64();
        bool pending = false;
        foreach (var a in apps_.Values)
            if (a.GraceUntil != 0) { if (now >= a.GraceUntil) a.GraceUntil = 0; else pending = true; }

        var settled = settles_.Where(s => s.Due <= now).ToList();
        settles_.RemoveAll(s => s.Due <= now);
        foreach (var s in settled) if (IsWindow(s.Hwnd) && owner_.ContainsKey(s.Hwnd)) { Refill(s.Hwnd); Snapshot(s.Hwnd); }
        pending |= settles_.Count > 0;

        var due = checks_.Where(c => c.Due <= now).ToList();
        checks_.RemoveAll(c => c.Due <= now);
        foreach (var c in due)
            if (IsWindow(c.Hwnd) && !IsZoomed(c.Hwnd) && !IsIconic(c.Hwnd) && !Close(WinUtil.VisibleFrame(c.Hwnd), c.Target, 2))
            {
                WinUtil.MoveVisibleFrameTo(c.Hwnd, c.Target);
                Log($"  recheck {c.Hwnd:X}: it moved itself, put back");
                Snapshot(c.Hwnd);
            }
        pending |= checks_.Count > 0;

        if (dirty_)
        {
            if (now - lastSave_ >= SaveEveryMs)
            {
                WinUtil.SaveDataText(CacheFile, cache_.Serialize());
                dirty_ = false;
                lastSave_ = now;
            }
            else pending = true;
        }
        if (!pending) timer_.Stop();
    }
}
