// Base for our per-pixel-alpha popups (overlay, tray menu): a borderless transparent WPF window that is
// placed and drawn in physical screen pixels, with a 100 ms fade in/out.
//
// Drawing happens in Render(DrawingContext) in pixel units relative to FrameRect's top-left; a scale
// transform maps those back to WPF's DIPs. WM_DPICHANGED is swallowed so WPF never resizes the window
// itself and the scale stays the one the window was created with.
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;
using WindowTamer.Interop;
using static WindowTamer.Interop.N;
using Rect = WindowTamer.Core.Rect;

namespace WindowTamer.Ui;

public abstract class LayeredWindow : Window
{
    public const int FadeMs = 100;

    sealed class Surface(LayeredWindow owner) : FrameworkElement
    {
        protected override void OnRender(DrawingContext dc) => owner.Render(dc);
    }

    readonly Surface surface_;
    readonly ScaleTransform scale_ = new(1, 1);
    readonly DispatcherTimer fade_ = new(DispatcherPriority.Render) { Interval = TimeSpan.FromMilliseconds(10) };
    double alpha_;      // 0..1 fade
    double opacity_ = 1;
    int fadeDir_;
    ulong fadeStart_;
    bool shown_, onScreen_;
    nint hwnd_;
    Rect applied_;   // where the HWND actually is

    protected Rect FrameRect;   // where the window sits, screen px
    public nint Handle => hwnd_;
    public bool IsShown => shown_;
    public void SetOpacity(byte a) { opacity_ = a / 255.0; ApplyAlpha(); }

    protected LayeredWindow(bool noActivate)
    {
        WindowStyle = WindowStyle.None;
        AllowsTransparency = true;
        Background = Brushes.Transparent;
        ResizeMode = ResizeMode.NoResize;
        ShowInTaskbar = false;
        ShowActivated = !noActivate;
        Topmost = true;
        Left = -32000; Top = -32000; Width = 1; Height = 1;
        surface_ = new Surface(this) { RenderTransform = scale_ };
        Content = surface_;
        surface_.Opacity = 0;
        fade_.Tick += (_, _) => OnFade();
        SourceInitialized += (_, _) =>
        {
            hwnd_ = new WindowInteropHelper(this).Handle;
            long ex = GetWindowLongPtr(hwnd_, GWL_EXSTYLE);
            ex |= WS_EX_TOOLWINDOW | (noActivate ? WS_EX_NOACTIVATE : 0);
            SetWindowLongPtr(hwnd_, GWL_EXSTYLE, (nint)ex);
            HwndSource.FromHwnd(hwnd_).AddHook(WndProc);
            var dpi = VisualTreeHelper.GetDpi(this);
            scale_.ScaleX = 1 / dpi.DpiScaleX;
            scale_.ScaleY = 1 / dpi.DpiScaleY;
            Draw.PixelsPerDip = dpi.PixelsPerDip;
        };
    }

    /// <summary>Create the HWND up front, hidden.</summary>
    public void Create()
    {
        // Shown once through WPF (so it renders), then shown/hidden natively only: WPF's Show() would
        // move the window to its own idea of Left/Top first, which made the fade-in jump.
        Show();
        ShowWindow(hwnd_, 0);
    }

    protected virtual nint WndProc(nint hwnd, int msg, nint wp, nint lp, ref bool handled)
    {
        if (msg == WM_DPICHANGED) handled = true;   // we place ourselves in px
        return 0;
    }

    protected void SetExStyle(long add, long remove)
    {
        long ex = GetWindowLongPtr(hwnd_, GWL_EXSTYLE);
        ex = (ex | add) & ~remove;
        SetWindowLongPtr(hwnd_, GWL_EXSTYLE, (nint)ex);
    }

    protected abstract void Render(DrawingContext g);

    /// <summary>Move/size the window (screen px) and redraw.</summary>
    protected void Present(Rect screen)
    {
        FrameRect = screen;
        if (screen != applied_)
        {
            applied_ = screen;
            SetWindowPos(hwnd_, HWND_TOPMOST, screen.Left, screen.Top, screen.Width, screen.Height, SWP_NOACTIVATE);
        }
        surface_.InvalidateVisual();
    }

    void ApplyAlpha() => surface_.Opacity = alpha_ * opacity_;

    public void FadeIn()
    {
        if (!shown_) alpha_ = 0;
        shown_ = true;
        ApplyAlpha();
        applied_ = FrameRect;
        fadeDir_ = +1;
        if (onScreen_)
        {
            SetWindowPos(hwnd_, HWND_TOPMOST, FrameRect.Left, FrameRect.Top, FrameRect.Width, FrameRect.Height, SWP_NOACTIVATE);
            StartFade();
            return;
        }
        // Not on screen: let WPF commit a frame at opacity 0 first. Showing straight away flashed
        // the last frame it drew (full opacity) before the fade started.
        SetWindowPos(hwnd_, HWND_TOPMOST, FrameRect.Left, FrameRect.Top, FrameRect.Width, FrameRect.Height, SWP_NOACTIVATE);
        surface_.InvalidateVisual();
        int ticket = ++showTicket_;
        AfterFrame(() =>
        {
            if (ticket != showTicket_ || fadeDir_ <= 0) return;
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            onScreen_ = true;
            StartFade();
        });
    }
    int showTicket_;

    void StartFade()
    {
        fadeStart_ = GetTickCount64() - (ulong)((fadeDir_ > 0 ? alpha_ : 1 - alpha_) * FadeMs);
        fade_.Start();
    }

    // Runs `a` once WPF has rendered (and handed to DWM) the next frame.
    void AfterFrame(Action a)
    {
        int frames = 0;
        EventHandler? h = null;
        h = (_, _) =>
        {
            if (++frames < 2) return;   // the frame after the one with our change
            System.Windows.Media.CompositionTarget.Rendering -= h;
            Dispatcher.BeginInvoke(a, DispatcherPriority.Background);
        };
        System.Windows.Media.CompositionTarget.Rendering += h;
    }

    public void FadeOut()
    {
        if (!shown_) return;
        fadeDir_ = -1;
        fadeStart_ = GetTickCount64() - (ulong)((1 - alpha_) * FadeMs);
        fade_.Start();
    }

    void OnFade()
    {
        double t = Math.Min(1.0, (GetTickCount64() - fadeStart_) / (double)FadeMs);
        alpha_ = fadeDir_ > 0 ? t : 1.0 - t;
        ApplyAlpha();
        if (t < 1.0) return;
        fade_.Stop();
        if (fadeDir_ < 0)
        {
            // hide only after the opacity-0 frame reached the screen, so the next show starts from it
            int ticket = ++showTicket_;
            AfterFrame(() =>
            {
                if (ticket != showTicket_ || fadeDir_ > 0) return;
                ShowWindow(hwnd_, 0);
                onScreen_ = false;
                shown_ = false;
                fadeDir_ = 0;
                OnHidden();
            });
            return;
        }
        fadeDir_ = 0;
    }

    protected virtual void OnHidden() { }

    /// <summary>Win32 activation (WPF's Activate() refuses for a window that isn't in front).</summary>
    protected void ForceForeground() { SetForegroundWindow(hwnd_); Activate(); Focus(); }

    protected static POINT CursorPos() { GetCursorPos(out var p); return p; }
}
