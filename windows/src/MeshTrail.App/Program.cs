using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;

namespace MeshTrail.App;

internal static class Program
{
    /// <summary>Longer than closing the link to a board takes.</summary>
    private static readonly TimeSpan Closing = TimeSpan.FromSeconds(30);
    private static OnlyOne? one;

    [STAThread]
    public static int Main(string[] args)
    {
        one = OnlyOne.Start("LimitedUnderground.MeshTrail", Closing);
        if (one is null) return 0;
        using (one) return AppBuilder.Configure<App>().UsePlatformDetect().StartWithClassicDesktopLifetime(args);
    }

    public static void WhenOpenedAgain(Window window)
    {
        window.Closing += (_, _) => one!.Closing();
        one!.Listen(() => Dispatcher.UIThread.Post(() =>
        {
            if (window.WindowState == WindowState.Minimized) window.WindowState = WindowState.Normal;
            window.Activate();
        }));
    }
}
