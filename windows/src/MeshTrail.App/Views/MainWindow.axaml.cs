using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using Avalonia.Markup.Xaml;
using Avalonia.Media;
using Avalonia.Styling;
using Avalonia.Threading;
using Avalonia.VisualTree;
using MeshTrail.App.Look;

namespace MeshTrail.App.Views;

/// <summary>Turns buttons and keys into actions of <see cref="Main"/>. Without one it only shows its model (the pictures).</summary>
public sealed partial class MainWindow : Window
{
    private const long WritingPause = 1500;
    private readonly Main? main;
    private string place = "";
    private bool closed;
    private double textSize = 1;
    /// <summary>When the last letter came after the message box went away under someone who was writing.</summary>
    private long? stillWriting;
    /// <summary>The message box had the keyboard when a button that sends was clicked.</summary>
    private bool wasWriting;
    private readonly LayoutTransformControl larger = new();

    /// <summary>The look that is chosen.</summary>
    public Control Shell => larger.Child!;

    public MainWindow()
    {
        AvaloniaXamlLoader.Load(this);
        larger.Child = new TerminalShell();
        Content = larger;
        SizeChanged += (_, _) => Enlarge();
    }

    public MainWindow(Main main) : this()
    {
        this.main = main;
        DataContext = main.Shell;
        main.Changed += Take;
        textSize = main.TextSize;
        if (Screens.Primary is { } screen)
        {
            Width = Math.Max(Width, Math.Min(Width * textSize, screen.WorkingArea.Width / screen.Scaling * 0.95));
            Height = Math.Max(Height, Math.Min(Height * textSize, screen.WorkingArea.Height / screen.Scaling * 0.9));
        }
        Enlarge();
        AddHandler(Button.ClickEvent, (_, e) =>
        {
            if (e.Source is not Button { Tag: string action } button) return;
            var about = button.DataContext; // a row that is replaced loses it
            if (action == "copy" && about is InviteDialog invite) Copy(invite.Code);
            else main.Do(action, about);
            AfterClick(action, about);
        });
        AddHandler(UrgentButton.PressEvent, (_, e) =>
        {
            var sent = main.PressUrgent(e.Step);
            if (e.Step is not (UrgentStep.End or UrgentStep.Invoke)) return;
            if (wasWriting || sent) AfterClick("quick", null);
        });
        AddHandler(LostFocusEvent, (_, e) => wasWriting =
            e is FocusChangedEventArgs { NavigationMethod: NavigationMethod.Pointer, OldFocusedElement: TextBox { Name: "Write" }, NewFocusedElement: Button { Tag: "quick" } }, handledEventsToo: true);
        Activated += (_, _) =>
        {
            main.SetInFront(true);
            textSize = main.TextSize; // it may come back from the Windows settings
            Enlarge();
        };
        Deactivated += (_, _) => main.SetInFront(false);
        // The box for an invite code takes line breaks, so Enter is caught before it.
        AddHandler(KeyDownEvent, (_, e) =>
        {
            if (e.Key != Avalonia.Input.Key.Enter || e.KeyModifiers != KeyModifiers.None || !Typing || main.Shell.Dialog is not JoinGroupDialog) return;
            e.Handled = true;
            main.Do("join-now");
        }, RoutingStrategies.Tunnel);
        AddHandler(GotFocusEvent, (_, _) => CheckTyping(), handledEventsToo: true);
        AddHandler(LostFocusEvent, (_, _) => Dispatcher.UIThread.Post(CheckTyping), handledEventsToo: true);
    }

    /// <summary>Avalonia doesn't follow the text size of Windows. Everything grows with it, as far as the smallest layout still fits.</summary>
    private void Enlarge()
    {
        var room = Math.Min(Bounds.Width / MinWidth, Bounds.Height / MinHeight);
        var by = Math.Clamp(textSize, 1, Math.Max(1, room));
        if (larger.LayoutTransform is ScaleTransform now ? now.ScaleX != by : by != 1) larger.LayoutTransform = new ScaleTransform(by, by);
    }

    /// <summary>The same model in other views, styles and colours.</summary>
    private void SetLook(bool bubbles)
    {
        Resources.MergedDictionaries.Clear();
        if (bubbles) Resources.MergedDictionaries.Add(new BubblesColors());
        Classes.Set("bubbles", bubbles);
        larger.Child = bubbles ? new BubblesShell() : new TerminalShell();
    }

    private void AfterClick(string action, object? about)
    {
        if (action == "quick")
        {
            // The person goes on writing. A key that is held down must not send it again.
            if (wasWriting) Chat?.FindControl<TextBox>("Write")!.Focus();
            else FocusManager?.Focus(null);
        }
        else if (action is "quick-up" or "quick-down" && about is OwnQuick moved)
            Dispatcher.UIThread.Post(() =>
            {
                UpdateLayout(); // the message has new buttons in its new place
                this.GetVisualDescendants().OfType<Button>()
                    .Where(b => b.DataContext is OwnQuick row && row.Text == moved.Text && b.Tag is "quick-up" or "quick-down" && b.IsEffectivelyEnabled)
                    .OrderByDescending(b => b.Tag as string == action).FirstOrDefault()?.Focus(NavigationMethod.Tab);
            }, DispatcherPriority.Loaded);
    }

    private async void Copy(string code)
    {
        if (Clipboard is null) return;
        try
        {
            await Clipboard.SetTextAsync(code);
            main!.Do("copied");
        }
        catch (Exception e) when (e is System.Runtime.InteropServices.COMException or TimeoutException or InvalidOperationException)
        {
            // Another program holds the clipboard: the button still says Copy.
        }
    }

    private bool Typing => FocusManager?.GetFocusedElement() is TextBox { IsEffectivelyVisible: true };

    private void CheckTyping() => main!.SetTyping(Typing);

    private void Take(ShellModel model)
    {
        var back = (DataContext as ShellModel)?.HasDialog == true && !model.HasDialog;
        if (Typing && DataContext is ShellModel { HasDialog: false, Page: MessagesPage { CanWrite: true } was } &&
            model.Page is MessagesPage { CanWrite: false } now && now.Peer == was.Peer) stillWriting = Environment.TickCount64;
        if (model.Bubbles != Shell is BubblesShell) SetLook(model.Bubbles);
        DataContext = model;
        var look = model.Light ? ThemeVariant.Light : ThemeVariant.Dark;
        if (Application.Current!.RequestedThemeVariant != look) Application.Current.RequestedThemeVariant = look;
        if (model.Place == place) return;
        place = model.Place;
        Dispatcher.UIThread.Post(() =>
        {
            UpdateLayout(); // else a new dialog may have no box yet, and the keyboard goes nowhere
            var inside = Shell.FindControl<ContentControl>(model.HasDialog ? "DialogPlace" : "PagePlace")!
                .GetVisualDescendants().OfType<Control>().Where(c => c.IsEffectivelyVisible && c.IsEffectivelyEnabled).ToList();
            // The Messages page waits for "m": its letters are shortcuts until then.
            if (model is { HasDialog: false, Page: MessagesPage { Editing: false } }) inside.Clear();
            var first = inside.OfType<TextBox>().FirstOrDefault() ?? (Control?)inside.OfType<Button>().FirstOrDefault(b => b.Classes.Contains("first"));
            if (first is null) FocusManager?.Focus(null);
            else first.Focus();
            if (first is not TextBox box) return;
            // After a dialog the person goes on writing; a new box can be typed over.
            if (back) box.CaretIndex = box.Text?.Length ?? 0;
            else box.SelectAll();
        }, DispatcherPriority.Loaded);
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        base.OnKeyDown(e);
        if (e.Handled || main is null) return;
        var control = e.KeyModifiers == KeyModifiers.Control;
        if (!control && (e.KeyModifiers & ~KeyModifiers.Shift) != 0) return;
        if (!control && !Typing && e.KeySymbol is [var letter, ..] && !char.IsControl(letter) && StillWriting())
        {
            e.Handled = true;
            return;
        }
        var action = e.Key switch
        {
            Avalonia.Input.Key.Escape when Writing => StopWriting(),
            Avalonia.Input.Key.Escape => "cancel",
            Avalonia.Input.Key.F1 => "help",
            Avalonia.Input.Key.Enter when Typing => EnterAction(main.Shell),
            Avalonia.Input.Key.Enter when main.Shell is { HasDialog: false, Page: ContactsPage } => "open-chat",
            Avalonia.Input.Key.Up or Avalonia.Input.Key.Down when !Typing && MoveChoice("pick", e.Key == Avalonia.Input.Key.Down) => "",
            Avalonia.Input.Key.Left or Avalonia.Input.Key.Right when FocusManager?.GetFocusedElement() is Button { Tag: "quick" } &&
                MoveChoice("quick", e.Key == Avalonia.Input.Key.Right) => "",
            Avalonia.Input.Key.Up when !Typing => "up",
            Avalonia.Input.Key.Down when !Typing => "down",
            Avalonia.Input.Key.PageUp or Avalonia.Input.Key.PageDown when Chat is { } chat => Scroll(chat, e.Key == Avalonia.Input.Key.PageDown),
            Avalonia.Input.Key.D1 or Avalonia.Input.Key.D2 or Avalonia.Input.Key.D3 when control => $"page{e.Key - Avalonia.Input.Key.D0}",
            // The letter itself, so it works on every keyboard layout, and only while nothing is being typed.
            _ when !control && !Typing && !main.Shell.HasDialog => LetterAction(e.KeySymbol),
            _ => null,
        };
        if (action is null) return;
        e.Handled = true;
        if (action == "write") Chat?.FindControl<TextBox>("Write")!.Focus();
        else if (action == "quick-messages")
            // Not on "Need assistance": one more key would send it.
            Chat?.GetVisualDescendants().OfType<Button>().FirstOrDefault(b => b.Classes.Contains("quick") && !b.Classes.Contains("help") && b.IsEffectivelyEnabled)
                ?.Focus(NavigationMethod.Tab);
        else if (action.Length > 0) main.Do(action);
    }

    private ChatView? Chat => main!.Shell is { HasDialog: false, Page: MessagesPage { HasChat: true } }
        ? this.GetVisualDescendants().OfType<ChatView>().FirstOrDefault() : null;

    private bool Writing => Typing && main!.Shell is { HasDialog: false, Page: MessagesPage { Editing: false } };

    /// <summary>The rest of a message that has no box any more must not press shortcuts. It is over after a short pause.</summary>
    private bool StillWriting()
    {
        if (stillWriting is not { } last) return false;
        var now = Environment.TickCount64;
        stillWriting = now - last < WritingPause ? now : null;
        return stillWriting is not null;
    }

    private string StopWriting()
    {
        FocusManager?.Focus(null);
        return "";
    }

    private static string Scroll(ChatView chat, bool down)
    {
        chat.ScrollPage(down);
        return "";
    }

    private static string? EnterAction(ShellModel shell) => (shell.Dialog, shell.Page) switch
    {
        (NameDialog, _) => "save-name",
        (EnterCodeDialog, _) => "connect",
        (NicknameDialog, _) => "save-nickname",
        (CreateGroupDialog, _) => "create-now",
        (QuickMessagesDialog, _) => "save-quick",
        (null, MessagesPage) => "send",
        (null, SetupPage { Step: SetupStep.Pair }) => "pair",
        (null, SetupPage { Step: SetupStep.Name }) => "save-name",
        _ => null,
    };

    private static string? LetterAction(string? symbol) => symbol?.ToLowerInvariant() switch
    {
        "1" => "page1", "2" => "page2", "3" => "page3",
        "r" => "refresh", "c" => "change-name", "t" => "theme", "?" => "help",
        "m" => "write", "q" => "quick-messages", "n" => "start-chat", "e" => "enter-code", "o" => "options", "k" => "nickname",
        "a" => "open-assistance", "j" => "join-group", "g" => "create-group",
        _ => null,
    };

    /// <summary>The arrows go through the found devices or the quick messages; Enter then presses the button that has the keyboard.</summary>
    private bool MoveChoice(string kind, bool down)
    {
        var picks = this.GetVisualDescendants().OfType<Button>()
            .Where(b => b.Classes.Contains(kind) && b.IsEffectivelyVisible && b.IsEffectivelyEnabled).ToList();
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
