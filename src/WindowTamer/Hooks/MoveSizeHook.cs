using System.Runtime.InteropServices;

namespace WindowTamer.Hooks;

/// <summary>
/// Out-of-context WinEvent hook: tells us when ANY window starts/ends a move or resize.
/// No DLL injection needed. Callbacks arrive on the thread that called Start (needs a message loop).
/// </summary>
sealed class MoveSizeHook : IDisposable
{
    const uint EVENT_SYSTEM_MOVESIZESTART = 0x000A;
    const uint EVENT_SYSTEM_MOVESIZEEND = 0x000B;
    const uint WINEVENT_OUTOFCONTEXT = 0x0000;
    const uint WINEVENT_SKIPOWNPROCESS = 0x0002;

    delegate void WinEventProc(IntPtr hook, uint evt, IntPtr hwnd, int idObject, int idChild, uint thread, uint time);

    [DllImport("user32.dll")]
    static extern IntPtr SetWinEventHook(uint min, uint max, IntPtr hmod, WinEventProc proc, uint pid, uint tid, uint flags);
    [DllImport("user32.dll")]
    static extern bool UnhookWinEvent(IntPtr hook);

    readonly WinEventProc _proc; // keep delegate alive (GC!)
    IntPtr _handle;

    public event Action<IntPtr>? MoveSizeStarted;
    public event Action<IntPtr>? MoveSizeEnded;

    public MoveSizeHook() => _proc = OnEvent;

    public void Start() =>
        _handle = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, IntPtr.Zero, _proc, 0, 0,
                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    void OnEvent(IntPtr hook, uint evt, IntPtr hwnd, int idObject, int idChild, uint thread, uint time)
    {
        if (idObject != 0) return; // OBJID_WINDOW only
        if (evt == EVENT_SYSTEM_MOVESIZESTART) MoveSizeStarted?.Invoke(hwnd);
        else if (evt == EVENT_SYSTEM_MOVESIZEEND) MoveSizeEnded?.Invoke(hwnd);
    }

    public void Dispose()
    {
        if (_handle != IntPtr.Zero) UnhookWinEvent(_handle);
        _handle = IntPtr.Zero;
    }
}
