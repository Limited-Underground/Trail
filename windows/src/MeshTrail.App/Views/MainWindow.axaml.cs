using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Markup.Xaml;
using Avalonia.Styling;
using Avalonia.Threading;
using Avalonia.VisualTree;

namespace MeshTrail.App.Views;

/// <summary>Turns buttons and keys into actions of <see cref="Main"/>. Without one it only shows its model (the pictures).</summary>
public sealed partial class MainWindow : Window
{
    private readonly Main? main;
    private string place = "";
    private bool closed;

    public MainWindow() => AvaloniaXamlLoader.Load(this);

    public MainWindow(Main main) : this()
    {
        this.main = main;
        DataContext = main.Shell;
        main.Changed += Take;
        AddHandler(Button.ClickEvent, (_, e) =>
        {
            if (e.Source is Button { Tag: string action } button) main.Do(action, button.DataContext);
        });
        AddHandler(GotFocusEvent, (_, _) => CheckTyping(), handledEventsToo: true);
        AddHandler(LostFocusEvent, (_, _) => Dispatcher.UIThread.Post(CheckTyping), handledEventsToo: true);
    }

    private bool Typing => FocusManager?.GetFocusedElement() is TextBox { IsEffectivelyVisible: true };

    private void CheckTyping() => main!.SetTyping(Typing);

    private void Take(ShellModel model)
    {
        DataContext = model;
        var look = model.Light ? ThemeVariant.Light : ThemeVariant.Dark;
        if (Application.Current!.RequestedThemeVariant != look) Application.Current.RequestedThemeVariant = look;
        if (model.Place == place) return;
        place = model.Place;
        // After the new controls are laid out.
        Dispatcher.UIThread.Post(() =>
        {
            var inside = this.FindControl<ContentControl>(model.HasDialog ? "DialogPlace" : "PagePlace")!
                .GetVisualDescendants().OfType<Control>().Where(c => c.IsEffectivelyVisible && c.IsEffectivelyEnabled).ToList();
            var first = inside.OfType<TextBox>().FirstOrDefault() ?? (Control?)inside.OfType<Button>().FirstOrDefault(b => b.Classes.Contains("first"));
            if (first is null) FocusManager?.Focus(null);
            else first.Focus();
            (first as TextBox)?.SelectAll();
        }, DispatcherPriority.Loaded);
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.Handled || main is null) return;
        var control = e.KeyModifiers == KeyModifiers.Control;
        if (!control && (e.KeyModifiers & ~KeyModifiers.Shift) != 0) return;
        var action = e.Key switch
        {
            Avalonia.Input.Key.Escape => "cancel",
            Avalonia.Input.Key.F1 => "help",
            Avalonia.Input.Key.Enter when Typing => EnterAction(main.Shell),
            Avalonia.Input.Key.Up or Avalonia.Input.Key.Down when !Typing && MoveChoice(e.Key == Avalonia.Input.Key.Down) => "",
            Avalonia.Input.Key.D1 or Avalonia.Input.Key.D2 or Avalonia.Input.Key.D3 when control => $"page{e.Key - Avalonia.Input.Key.D0}",
            // The letter itself, so it works on every keyboard layout, and only while nothing is being typed.
            _ when !control && !Typing && !main.Shell.HasDialog => LetterAction(e.KeySymbol),
            _ => null,
        };
        if (action is null) return;
        e.Handled = true;
        if (action.Length > 0) main.Do(action);
    }

    private static string? EnterAction(ShellModel shell) => (shell.Dialog, shell.Page) switch
    {
        (NameDialog, _) => "save-name",
        (null, SetupPage { Step: SetupStep.Pair }) => "pair",
        (null, SetupPage { Step: SetupStep.Name }) => "save-name",
        _ => null,
    };

    private static string? LetterAction(string? symbol) => symbol?.ToLowerInvariant() switch
    {
        "1" => "page1", "2" => "page2", "3" => "page3",
        "r" => "refresh", "c" => "change-name", "t" => "theme", "?" => "help",
        _ => null,
    };

    /// <summary>Up and down go through the found devices; Enter then presses the button that has the keyboard.</summary>
    private bool MoveChoice(bool down)
    {
        var picks = this.GetVisualDescendants().OfType<Button>()
            .Where(b => b.Classes.Contains("pick") && b.IsEffectivelyVisible && b.IsEffectivelyEnabled).ToList();
        if (picks.Count == 0) return false;
        var at = picks.IndexOf((FocusManager?.GetFocusedElement() as Button)!);
        picks[at < 0 ? 0 : Math.Clamp(at + (down ? 1 : -1), 0, picks.Count - 1)].Focus(NavigationMethod.Directional);
        return true;
    }

    /// <summary>The window goes at once; the app ends when the link to the board is closed.</summary>
    protected override async void OnClosing(WindowClosingEventArgs e)
    {
        base.OnClosing(e);
        if (main is null || closed) return;
        closed = e.Cancel = true;
        Hide();
        main.Changed -= Take;
        try { await main.DisposeAsync(); }
        finally { Close(); }
    }
}
