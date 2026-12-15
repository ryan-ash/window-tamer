using WindowTamer.Core;
using WindowTamer.Hooks;

namespace WindowTamer;

/// <summary>App root: tray icon + menu, owns the hook and overlay. No main window.</summary>
sealed class TrayContext : ApplicationContext
{
    readonly NotifyIcon _tray;
    readonly MoveSizeHook _hook = new();
    Layout _layout = Layout.DefaultGrid();

    public TrayContext()
    {
        var menu = new ContextMenuStrip();
        var enabled = new ToolStripMenuItem("Enabled") { Checked = true, CheckOnClick = true };
        menu.Items.Add(enabled);
        menu.Items.Add("Edit zones…", null, (_, _) => MessageBox.Show("TODO: edit mode overlay"));
        menu.Items.Add("Settings…", null, (_, _) => MessageBox.Show("TODO: settings"));
        menu.Items.Add(new ToolStripSeparator());
        menu.Items.Add("Exit", null, (_, _) => ExitThread());

        _tray = new NotifyIcon { Icon = SystemIcons.Application, Text = "WindowTamer", ContextMenuStrip = menu, Visible = true };

        _hook.MoveSizeStarted += h => System.Diagnostics.Debug.WriteLine($"start {h}");
        _hook.MoveSizeEnded += h => System.Diagnostics.Debug.WriteLine($"end {h}");
        _hook.Start();
    }

    protected override void ExitThreadCore()
    {
        _hook.Dispose();
        _tray.Visible = false;
        _tray.Dispose();
        base.ExitThreadCore();
    }
}
