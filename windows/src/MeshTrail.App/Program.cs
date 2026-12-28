using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;

namespace MeshTrail.App;

internal static class Program
{
    private static EventWaitHandle? again;

    /// <summary>One window per person: a board talks to one app at a time. A second start brings the first window forward.</summary>
    [STAThread]
    public static int Main(string[] args)
    {
        again = new EventWaitHandle(false, EventResetMode.AutoReset, @"Local\LimitedUnderground.MeshTrail", out var first);
        if (!first)
        {
            again.Set();
            return 0;
        }
        return AppBuilder.Configure<App>().UsePlatformDetect().StartWithClassicDesktopLifetime(args);
    }

    public static void WhenOpenedAgain(Window window) =>
        ThreadPool.RegisterWaitForSingleObject(again!, (_, _) => Dispatcher.UIThread.Post(() =>
        {
            if (window.WindowState == WindowState.Minimized) window.WindowState = WindowState.Normal;
            window.Activate();
        }), null, Timeout.Infinite, executeOnlyOnce: false);
}
