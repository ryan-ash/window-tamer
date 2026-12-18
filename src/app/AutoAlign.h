// Auto-align new windows.
//  - The first window of an app goes back where that app's first window was when it last closed.
//  - Startup grace: windows of the app that show up in the first ~1.5 s are left alone, and if more
//    than one shows up (a session restore) the cached position is undone.
//  - After the grace, a new window that almost fills a zone (every edge < 30 px off) is snapped into it.
// Event driven: callbacks from out-of-context WinEvent hooks, plus a short timer only while
// something is pending (grace, a re-check, an unsaved cache).
#pragma once
#include "../core/PositionCache.h"
#include <functional>
#include <map>

class CAutoAlign {
public:
    using LayoutsFn = std::function<const std::vector<wt::MonitorLayout>&()>;

    void Start(LayoutsFn layouts);   // loads the cache, adopts the windows already open
    void Stop();                     // saves, unhooks
    void SetEnabled(bool on);
    bool Enabled() const { return enabled_; }

    // From the owner's WinEvent hook.
    void OnForeground(HWND hwnd);
    void OnMoveSizeStart(HWND hwnd);  // the user took over: no re-check for this window
    void OnMoveSizeEnd(HWND hwnd);

private:
    struct Win {
        HWND hwnd = nullptr;
        bool havePos = false;
        wt::CachedPos pos;            // last known placement
    };
    struct App {
        std::vector<Win> wins;        // oldest first: wins[0] has the "first window" role
        ULONGLONG graceUntil = 0;
        int graceCount = 0;
        bool applied = false;         // the cache was applied to wins[0]
        WINDOWPLACEMENT before{};     // ...and this is where the app had put it (for undo)
    };
    struct Check { HWND hwnd; ULONGLONG due; wt::Rect target; };
    struct Settle { HWND hwnd; ULONGLONG due; };   // new window after the grace: look once it has settled

    static void CALLBACK EventProc(HWINEVENTHOOK, DWORD evt, HWND hwnd, LONG idObj, LONG idChild, DWORD, DWORD);
    static void CALLBACK TimerProc(HWND, UINT, UINT_PTR, DWORD);
    void Hook(bool on);
    void OnShow(HWND hwnd, bool adopt);
    void OnHide(HWND hwnd);
    void OnDestroy(HWND hwnd);
    void Snapshot(HWND hwnd);
    void Tick();
    void ArmTimer();
    void SaveSoon() { dirty_ = true; ArmTimer(); }

    bool Eligible(HWND hwnd, bool adopt) const;
    bool Excluded(const std::wstring& exe) const;
    void LoadExcludes();
    bool ApplyCached(HWND hwnd, const wt::CachedPos& c);
    void Refill(HWND hwnd);
    void Recheck(HWND hwnd, const wt::Rect& target);
    App* AppOf(HWND hwnd, std::wstring* key = nullptr);

    static CAutoAlign* self_;
    LayoutsFn layouts_;
    bool enabled_ = false;
    HWINEVENTHOOK objHook_ = nullptr, minHook_ = nullptr, cloakHook_ = nullptr;
    UINT_PTR timer_ = 0;

    wt::PositionCache cache_;
    std::map<std::wstring, App> apps_;
    std::map<HWND, std::wstring> owner_;   // hwnd -> app key
    std::vector<Check> checks_;
    std::vector<Settle> settles_;
    bool log_ = false;                     // HKCU\Software\WindowTamer\AutoAlignLog = 1 -> autoalign.log
    void Log(const wchar_t* fmt, ...);
    std::vector<std::wstring> excludes_;   // wildcard patterns on the exe file name
    bool dirty_ = false;
    ULONGLONG lastSave_ = 0;
};
