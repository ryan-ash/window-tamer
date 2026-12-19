using System.Windows;
using WindowTamer.Interop;

namespace WindowTamer;

public static class Program
{
    [STAThread]
    public static int Main()
    {
        using var mutex = new Mutex(true, "WindowTamer.SingleInstance", out bool created);
        if (!created) return 0;
        WinUtil.EnableDarkMenus();
        var app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        App.Controller? controller = null;
        app.Startup += (_, _) =>
        {
            controller = new App.Controller();
            // The installer sets this event to close a running copy before it replaces the exe.
            var quit = new EventWaitHandle(false, EventResetMode.AutoReset, "WindowTamer.Quit");
            ThreadPool.RegisterWaitForSingleObject(quit, (_, _) =>
                app.Dispatcher.BeginInvoke(() => controller?.Shutdown()), null, -1, true);
        };
        app.SessionEnding += (_, _) => controller?.Shutdown();
        return app.Run();
    }
}
