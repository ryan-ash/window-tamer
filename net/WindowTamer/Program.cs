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
        app.Startup += (_, _) => controller = new App.Controller();
        app.SessionEnding += (_, _) => controller?.Shutdown();
        return app.Run();
    }
}
