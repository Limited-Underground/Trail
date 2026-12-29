using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using MeshTrail.App.Views;

namespace MeshTrail.App;

public sealed class App : Application
{
    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var folder = WindowsComputer.DefaultFolder;
            var main = new Main(new WindowsComputer(folder), new FileLog(folder));
            var window = new MainWindow(main);
            desktop.MainWindow = window;
            Program.WhenOpenedAgain(window);
            main.Start();
        }
        base.OnFrameworkInitializationCompleted();
    }
}
