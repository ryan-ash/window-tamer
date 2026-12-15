#include "pch.h"
#include "TrayWnd.h"
#include "WinUtil.h"

class CWindowTamerApp : public CWinApp {
public:
    BOOL InitInstance() override {
        CWinApp::InitInstance();

        mutex_ = ::CreateMutexW(nullptr, TRUE, L"WindowTamer.SingleInstance");
        if (::GetLastError() == ERROR_ALREADY_EXISTS) return FALSE;

        Gdiplus::GdiplusStartupInput in;
        Gdiplus::GdiplusStartup(&gdiplus_, &in, nullptr);
        winutil::EnableDarkMenus();

        auto* wnd = new CTrayWnd();   // CFrameWnd deletes itself on destroy
        if (!wnd->CreateHidden()) return FALSE;
        m_pMainWnd = wnd;             // stays hidden; lives only in the tray
        return TRUE;
    }

    int ExitInstance() override {
        if (gdiplus_) Gdiplus::GdiplusShutdown(gdiplus_);
        if (mutex_) ::CloseHandle(mutex_);
        return CWinApp::ExitInstance();
    }

private:
    ULONG_PTR gdiplus_ = 0;
    HANDLE mutex_ = nullptr;
};

CWindowTamerApp theApp;
