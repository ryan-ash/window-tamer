#include "pch.h"
#include "AutoAlign.h"
#include "WinUtil.h"
#include <shlwapi.h>
#include <sstream>
#pragma comment(lib, "shlwapi.lib")

namespace {
constexpr ULONGLONG kGraceMs = 1500;     // startup grace for an app's first window
constexpr ULONGLONG kRecheckMs = 600;    // apps that move themselves after show: look once more
constexpr ULONGLONG kSaveEveryMs = 2000; // positions.txt at most this often
constexpr UINT kTickMs = 100;
constexpr int kRefillTol = 30;
constexpr ULONGLONG kSettleMs = 300;     // apps size/move new windows right after showing them
const wchar_t* kCacheFile = L"positions.txt";
const wchar_t* kExcludeFile = L"autoalign-exclude.txt";

const wchar_t* kDefaultExcludes =
    L"# Apps auto-align leaves alone. One exe name per line, * and ? work.\r\n"
    L"msiexec.exe\r\n"
    L"*setup*.exe\r\n"
    L"*install*.exe\r\n"
    L"unins*.exe\r\n"
    L"applicationframehost.exe\r\n"
    L"consent.exe\r\n";

bool Close(const wt::Rect& a, const wt::Rect& b, int tol) {
    return std::abs(a.left - b.left) <= tol && std::abs(a.top - b.top) <= tol &&
           std::abs(a.right - b.right) <= tol && std::abs(a.bottom - b.bottom) <= tol;
}

std::wstring MonitorId(HMONITOR mon) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    return ::GetMonitorInfoW(mon, &mi) ? mi.szDevice : L"";
}
}

CAutoAlign* CAutoAlign::self_ = nullptr;

void CAutoAlign::Start(LayoutsFn layouts) {
    self_ = this;
    layouts_ = std::move(layouts);
    cache_ = wt::ParseCache(winutil::LoadDataText(kCacheFile));
    LoadExcludes();
    log_ = winutil::LoadDword(L"AutoAlignLog", 0) != 0;
}

void CAutoAlign::Log(const wchar_t* fmt, ...) {
    if (!log_) return;
    wchar_t buf[600];
    va_list ap;
    va_start(ap, fmt);
    vswprintf_s(buf, fmt, ap);
    va_end(ap);
    SYSTEMTIME t;
    ::GetLocalTime(&t);
    wchar_t line[700];
    swprintf_s(line, L"%02d:%02d:%02d.%03d %s\r\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, buf);
    winutil::AppendDataText(L"autoalign.log", line);
}

void CAutoAlign::Stop() {
    // Leaving now: the first window of each running app is where it'd come back.
    for (auto& [key, app] : apps_) {
        if (app.wins.empty()) continue;
        Snapshot(app.wins[0].hwnd);
        if (app.wins[0].havePos) { cache_[key] = app.wins[0].pos; dirty_ = true; }
    }
    if (dirty_) { winutil::SaveDataText(kCacheFile, wt::SerializeCache(cache_)); dirty_ = false; }
    Hook(false);
    if (timer_) { ::KillTimer(nullptr, timer_); timer_ = 0; }
    apps_.clear();
    owner_.clear();
    checks_.clear();
}

void CAutoAlign::SetEnabled(bool on) {
    if (on == enabled_) return;
    enabled_ = on;
    if (on) {
        LoadExcludes();
        Hook(true);
        // Windows already open are adopted as they are: nothing moves when auto-align starts.
        ::EnumWindows([](HWND h, LPARAM) -> BOOL { self_->OnShow(h, true); return TRUE; }, 0);
    } else {
        Stop();
        cache_ = wt::ParseCache(winutil::LoadDataText(kCacheFile));
    }
}

void CAutoAlign::Hook(bool on) {
    if (on) {
        if (!objHook_)   // destroy, show, hide
            objHook_ = ::SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE, nullptr, EventProc, 0, 0,
                                         WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!cloakHook_)   // Firefox and others show new windows cloaked, then uncloak them
            cloakHook_ = ::SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr, EventProc, 0, 0,
                                           WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!minHook_)
            minHook_ = ::SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, EventProc, 0, 0,
                                         WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    } else {
        if (objHook_) { ::UnhookWinEvent(objHook_); objHook_ = nullptr; }
        if (minHook_) { ::UnhookWinEvent(minHook_); minHook_ = nullptr; }
        if (cloakHook_) { ::UnhookWinEvent(cloakHook_); cloakHook_ = nullptr; }
    }
}

void CALLBACK CAutoAlign::EventProc(HWINEVENTHOOK, DWORD evt, HWND hwnd, LONG idObj, LONG idChild, DWORD, DWORD) {
    // Cheapest checks first: these fire for carets, cursors and every child control.
    if (!self_ || !self_->enabled_ || idObj != OBJID_WINDOW || idChild != CHILDID_SELF || !hwnd) return;
    switch (evt) {
    case EVENT_OBJECT_SHOW:
    case EVENT_OBJECT_UNCLOAKED: self_->OnShow(hwnd, false); break;
    case EVENT_OBJECT_HIDE:    self_->OnHide(hwnd); break;
    case EVENT_OBJECT_DESTROY: self_->OnDestroy(hwnd); break;
    case EVENT_SYSTEM_MINIMIZESTART:
    case EVENT_SYSTEM_MINIMIZEEND: if (self_->owner_.count(hwnd)) self_->Snapshot(hwnd); break;
    }
}

void CAutoAlign::OnForeground(HWND hwnd) {
    static HWND last = nullptr;   // the window losing focus may be about to close: remember it now
    if (!enabled_) return;
    if (last && last != hwnd && owner_.count(last)) Snapshot(last);
    if (owner_.count(hwnd)) Snapshot(hwnd);
    last = hwnd;
}

void CAutoAlign::OnMoveSizeStart(HWND hwnd) {
    std::erase_if(checks_, [&](const Check& c) { return c.hwnd == hwnd; });
    std::erase_if(settles_, [&](const Settle& s) { return s.hwnd == hwnd; });
}

void CAutoAlign::OnMoveSizeEnd(HWND hwnd) {
    if (enabled_ && owner_.count(hwnd)) Snapshot(hwnd);
}

// ---------- tracking ----------

bool CAutoAlign::Eligible(HWND hwnd, bool adopt) const {
    if (!winutil::IsSnappable(hwnd) || ::GetWindow(hwnd, GW_OWNER)) return false;   // no dialogs
    LONG_PTR st = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
    if ((st & WS_CAPTION) != WS_CAPTION || (st & WS_CHILD)) return false;          // no borderless / games
    if (adopt) return true;   // windows on other virtual desktops are cloaked: adopt them too
    BOOL cloaked = FALSE;
    ::DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    return !cloaked;
}

bool CAutoAlign::Excluded(const std::wstring& exe) const {
    const wchar_t* name = ::PathFindFileNameW(exe.c_str());
    for (const auto& p : excludes_)
        if (::PathMatchSpecW(name, p.c_str())) return true;
    return false;
}

void CAutoAlign::LoadExcludes() {
    if (!winutil::DataFileExists(kExcludeFile)) winutil::SaveDataText(kExcludeFile, kDefaultExcludes);
    excludes_.clear();
    std::wistringstream in(winutil::LoadDataText(kExcludeFile));
    std::wstring line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ' || line.back() == L'\t')) line.pop_back();
        size_t s = line.find_first_not_of(L" \t");
        if (s == std::wstring::npos || line[s] == L'#') continue;
        excludes_.push_back(line.substr(s));
    }
}

CAutoAlign::App* CAutoAlign::AppOf(HWND hwnd, std::wstring* key) {
    auto it = owner_.find(hwnd);
    if (it == owner_.end()) return nullptr;
    if (key) *key = it->second;
    auto a = apps_.find(it->second);
    return a == apps_.end() ? nullptr : &a->second;
}

void CAutoAlign::OnShow(HWND hwnd, bool adopt) {
    if (owner_.count(hwnd) || !Eligible(hwnd, adopt)) return;
    std::wstring key = winutil::ProcessPath(hwnd);
    if (key.empty() || Excluded(key)) return;

    App& a = apps_[key];
    if (!adopt) {
        wt::Rect f = winutil::VisibleFrame(hwnd);
        Log(L"show %p %s  %d,%d %dx%d  open=%d", hwnd, key.c_str(), f.left, f.top, f.Width(), f.Height(), int(a.wins.size()));
    }
    // Windows we never saw close (missed event): drop them, as if they had closed.
    std::erase_if(a.wins, [&](const Win& w) {
        if (::IsWindow(w.hwnd)) return false;
        owner_.erase(w.hwnd);
        if (w.havePos && a.wins.size() == 1) { cache_[key] = w.pos; SaveSoon(); }
        return true;
    });

    const ULONGLONG now = ::GetTickCount64();
    owner_[hwnd] = key;
    a.wins.push_back({ hwnd });

    if (adopt) { Snapshot(hwnd); return; }

    if (a.wins.size() == 1) {   // the app's first window: back to where it was last time
        a.graceUntil = now + kGraceMs;
        a.graceCount = 1;
        a.applied = false;
        auto c = cache_.find(key);
        if (c != cache_.end()) {
            a.before = { sizeof a.before };
            ::GetWindowPlacement(hwnd, &a.before);
            a.applied = ApplyCached(hwnd, c->second);
            Log(L"  first window: cached %d,%d-%d,%d max=%d zone=%llx -> %s", c->second.normal.left, c->second.normal.top,
                c->second.normal.right, c->second.normal.bottom, int(c->second.maximized), c->second.zone, a.applied ? L"applied" : L"failed");
        } else Log(L"  first window: nothing cached");
        ArmTimer();
    } else if (now < a.graceUntil) {   // several windows at once = a session restore: hands off
        if (++a.graceCount == 2 && a.applied && ::IsWindow(a.wins[0].hwnd)) {
            HWND first = a.wins[0].hwnd;
            std::erase_if(checks_, [&](const Check& c) { return c.hwnd == first; });
            ::SetWindowPlacement(first, &a.before);
            Log(L"  2nd window in grace: undid the cached move");
        }
        a.applied = false;
    } else {
        settles_.push_back({ hwnd, now + kSettleMs });   // decide once the app has placed it
        ArmTimer();
    }
    Snapshot(hwnd);
}

void CAutoAlign::OnHide(HWND hwnd) {
    if (owner_.count(hwnd) && ::IsWindow(hwnd)) Snapshot(hwnd);
}

void CAutoAlign::OnDestroy(HWND hwnd) {
    std::wstring key;
    App* a = AppOf(hwnd, &key);
    owner_.erase(hwnd);
    std::erase_if(checks_, [&](const Check& c) { return c.hwnd == hwnd; });
    std::erase_if(settles_, [&](const Settle& s) { return s.hwnd == hwnd; });
    if (!a) return;
    auto it = std::find_if(a->wins.begin(), a->wins.end(), [&](const Win& w) { return w.hwnd == hwnd; });
    if (it == a->wins.end()) return;
    // The first-window role passes to the oldest sibling (the next one in the list).
    // The cache is written only when the app's last window goes.
    if (a->wins.size() == 1 && it->havePos) { cache_[key] = it->pos; SaveSoon(); }
    a->wins.erase(it);
    if (a->wins.empty()) apps_.erase(key);
}

void CAutoAlign::Snapshot(HWND hwnd) {
    App* a = AppOf(hwnd);
    if (!a || !::IsWindow(hwnd)) return;
    auto it = std::find_if(a->wins.begin(), a->wins.end(), [&](const Win& w) { return w.hwnd == hwnd; });
    if (it == a->wins.end()) return;
    WINDOWPLACEMENT wp{ sizeof wp };
    if (!::GetWindowPlacement(hwnd, &wp)) return;
    wt::CachedPos p;
    p.normal = winutil::ToRect(wp.rcNormalPosition);
    if (p.normal.Width() <= 0 || p.normal.Height() <= 0) return;
    const bool iconic = ::IsIconic(hwnd) != FALSE;
    p.maximized = ::IsZoomed(hwnd) || (iconic && (wp.flags & WPF_RESTORETOMAXIMIZED));
    p.monitor = MonitorId(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
    if (!p.maximized && !iconic && layouts_) {   // sitting in a zone: remember which one
        const wt::Rect f = winutil::VisibleFrame(hwnd);
        for (const auto& m : layouts_())
            if (m.id == p.monitor)
                for (const auto& z : m.zones)
                    if (z.id && !z.maximize && Close(m.ZoneRect(z), f, 2)) { p.zone = z.id; break; }
    }
    it->pos = p;
    it->havePos = true;
}

// ---------- placing ----------

bool CAutoAlign::ApplyCached(HWND hwnd, const wt::CachedPos& c) {
    // The zone it was in, if that monitor and zone still exist: follows rulers that moved since.
    if (c.zone && !c.maximized && layouts_) {
        for (const auto& m : layouts_())
            if (m.id == c.monitor)
                for (const auto& z : m.zones)
                    if (z.id == c.zone && !z.maximize) {
                        if (::IsZoomed(hwnd) || ::IsIconic(hwnd)) ::ShowWindow(hwnd, SW_RESTORE);
                        winutil::MoveVisibleFrameTo(hwnd, m.ZoneRect(z));
                        Recheck(hwnd, m.ZoneRect(z));
                        return true;
                    }
    }

    WINDOWPLACEMENT wp{ sizeof wp };
    ::GetWindowPlacement(hwnd, &wp);
    RECT r{ c.normal.left, c.normal.top, c.normal.right, c.normal.bottom };
    if (!::MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) {
        // That monitor is gone: clamp onto the primary one (workspace coords start at its work area).
        MONITORINFO mi{ sizeof mi };
        ::GetMonitorInfoW(::MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
        const int ww = mi.rcWork.right - mi.rcWork.left, wh = mi.rcWork.bottom - mi.rcWork.top;
        const int w = (std::min)(c.normal.Width(), ww), h = (std::min)(c.normal.Height(), wh);
        r.left = (ww - w) / 2; r.top = (wh - h) / 2; r.right = r.left + w; r.bottom = r.top + h;
    }
    wp.rcNormalPosition = r;
    wp.showCmd = c.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    wp.flags = 0;
    if (!::SetWindowPlacement(hwnd, &wp)) return false;
    if (!c.maximized) Recheck(hwnd, winutil::VisibleFrame(hwnd));
    return true;
}

void CAutoAlign::Refill(HWND hwnd) {
    if (!layouts_ || ::IsZoomed(hwnd) || ::IsIconic(hwnd)) { Log(L"  refill %p: maximized/minimized, skip", hwnd); return; }
    const wt::Rect f = winutil::VisibleFrame(hwnd);
    for (const auto& m : layouts_()) {
        if (!m.workArea.Contains(f.CenterX(), f.CenterY())) continue;
        int zi = wt::RefillZone(m, f, kRefillTol);
        if (zi < 0) {
            // closest zone, for the log: worst edge distance
            int bestWorst = INT_MAX; std::wstring bestName;
            for (const auto& z : m.zones) {
                wt::Rect r = m.ZoneRect(z);
                int w = (std::max)({ std::abs(r.left - f.left), std::abs(r.top - f.top), std::abs(r.right - f.right), std::abs(r.bottom - f.bottom) });
                if (!z.maximize && w < bestWorst) { bestWorst = w; bestName = z.name; }
            }
            Log(L"  refill %p at %d,%d %dx%d: no zone (closest %s, worst edge %d px)", hwnd, f.left, f.top, f.Width(), f.Height(), bestName.c_str(), bestWorst);
            return;
        }
        Log(L"  refill %p -> %s", hwnd, m.zones[zi].name.c_str());
        const wt::Rect target = m.ZoneRect(m.zones[zi]);
        if (target == f) return;
        winutil::MoveVisibleFrameTo(hwnd, target);
        Recheck(hwnd, target);
        return;
    }
}

void CAutoAlign::Recheck(HWND hwnd, const wt::Rect& target) {
    std::erase_if(checks_, [&](const Check& c) { return c.hwnd == hwnd; });
    checks_.push_back({ hwnd, ::GetTickCount64() + kRecheckMs, target });
    ArmTimer();
}

// ---------- timer ----------

void CAutoAlign::ArmTimer() {
    if (!timer_) timer_ = ::SetTimer(nullptr, 0, kTickMs, TimerProc);
}

void CALLBACK CAutoAlign::TimerProc(HWND, UINT, UINT_PTR, DWORD) { if (self_) self_->Tick(); }

void CAutoAlign::Tick() {
    const ULONGLONG now = ::GetTickCount64();
    bool pending = false;
    for (auto& [key, a] : apps_)
        if (a.graceUntil) { if (now >= a.graceUntil) a.graceUntil = 0; else pending = true; }

    // Firefox, Chrome, VS Code and friends put themselves back after showing: reapply once, then leave it.
    std::vector<Settle> settled;
    std::erase_if(settles_, [&](const Settle& s) { if (s.due > now) return false; settled.push_back(s); return true; });
    for (const auto& s : settled) if (::IsWindow(s.hwnd) && owner_.count(s.hwnd)) { Refill(s.hwnd); Snapshot(s.hwnd); }
    pending |= !settles_.empty();

    std::vector<Check> due;
    std::erase_if(checks_, [&](const Check& c) { if (c.due > now) return false; due.push_back(c); return true; });
    for (const auto& c : due)
        if (::IsWindow(c.hwnd) && !::IsZoomed(c.hwnd) && !::IsIconic(c.hwnd) &&
            !Close(winutil::VisibleFrame(c.hwnd), c.target, 2)) {
            winutil::MoveVisibleFrameTo(c.hwnd, c.target);
            Log(L"  recheck %p: it moved itself, put back", c.hwnd);
            Snapshot(c.hwnd);
        }
    pending |= !checks_.empty();

    if (dirty_) {
        if (now - lastSave_ >= kSaveEveryMs) {
            winutil::SaveDataText(kCacheFile, wt::SerializeCache(cache_));
            dirty_ = false;
            lastSave_ = now;
        } else pending = true;
    }
    if (!pending && timer_) { ::KillTimer(nullptr, timer_); timer_ = 0; }
}
