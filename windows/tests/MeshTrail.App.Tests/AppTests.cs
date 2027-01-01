using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.VisualTree;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;
using MeshTrail.Core.Tests;
using MeshTrail.Platform;
using Xunit;

namespace MeshTrail.App.Tests;

public sealed class HeadlessApp
{
    public static AppBuilder BuildAvaloniaApp() => AppBuilder.Configure<App>().UseHeadless(new AvaloniaHeadlessPlatformOptions());
    public static readonly HeadlessUnitTestSession Session = HeadlessUnitTestSession.StartNew(typeof(HeadlessApp));
}

/// <summary>The real window and the real app, with a made-up board. Everything goes through keys and buttons, as for a person.</summary>
public sealed partial class AppTests
{
    private static readonly TimeSpan Tick = TimeSpan.FromMilliseconds(10);
    private static readonly MainTimings Quick = new()
    {
        Tick = Tick, ReadShown = Tick, ReadHidden = Tick, TryAgain = Tick, ScanAgain = Tick,
        Gone = TimeSpan.FromHours(1), // a slow computer must not lose the made-up devices; tests about that give their own time
        // Minutes instead of seconds, and a clock that jumps, so a slow computer changes nothing.
        UrgentHold = TimeSpan.FromSeconds(60), UrgentPause = TimeSpan.FromSeconds(30), UrgentArmed = TimeSpan.FromSeconds(180),
        Session = new()
        {
            BusyWait = Tick, Request = TimeSpan.FromMilliseconds(400), FirstConnectWaits = [], ReconnectWaits = [Tick], ReconnectPeriod = Tick,
            QuietBeforeClose = TimeSpan.Zero,
        },
        Chats = new() { Poll = Tick, List = Tick, ListUnready = Tick },
    };

    /// <summary>The real time, and what a test adds to it.</summary>
    private sealed class JumpingClock : TimeProvider
    {
        private TimeSpan ahead;
        public void Jump(int seconds) => ahead += TimeSpan.FromSeconds(seconds);
        public override long GetTimestamp() => base.GetTimestamp() + (long)(ahead.TotalSeconds * TimestampFrequency);
    }

    private sealed class Bench(FakeComputer computer, MemoryLog log, Main main, MainWindow window, JumpingClock clock)
    {
        public FakeComputer Computer => computer;
        public FakeBoard Board => computer.Board;
        public MemoryLog Log => log;
        public JumpingClock Clock => clock;
        public Main Main => main;
        public MainWindow Window => window;
        public ShellModel Shell => main.Shell;
        public SetupStep? Step => (Shell.Page as SetupPage)?.Step;

        /// <summary>The code of the found device that has the keyboard.</summary>
        public string? Picked => window.FocusManager!.GetFocusedElement() is Button { DataContext: NearbyDevice device } ? device.Code : null;

        public async Task Until(Func<bool> done, string what)
        {
            var limit = DateTime.UtcNow.AddSeconds(10);
            while (!done())
            {
                Assert.True(DateTime.UtcNow < limit, $"{what}; the window shows: {Text}");
                await Task.Delay(5);
            }
            // The keyboard follows the page a moment later.
            await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
        }

        public string Text
        {
            get
            {
                window.UpdateLayout(); // as before each drawing: new rows have no controls until then
                return string.Join(" | ", window.GetVisualDescendants().OfType<TextBlock>()
                    .Where(t => t.IsEffectivelyVisible).Select(t => t.Inlines is { Count: > 0 } i ? i.Text : t.Text));
            }
        }

        public void Press(PhysicalKey key, RawInputModifiers with = RawInputModifiers.None)
        {
            window.KeyPressQwerty(key, with);
            window.KeyReleaseQwerty(key, with);
        }

        public void Type(string text) => window.KeyTextInput(text);

        public void Click(string label)
        {
            window.UpdateLayout();
            Click(window.GetVisualDescendants().OfType<Button>().First(b => b.IsEffectivelyVisible && b.Content as string == label));
        }

        public void Click(Button button)
        {
            var at = button.TranslatePoint(new Point(button.Bounds.Width / 2, button.Bounds.Height / 2), window)!.Value;
            window.MouseMove(at);
            window.MouseDown(at, MouseButton.Left);
            window.MouseUp(at, MouseButton.Left);
        }
    }

    private static Task Run(Func<Bench, Task> test, Action<FakeComputer>? prepare = null, bool bubbles = false, TimeSpan? gone = null) => HeadlessApp.Session.Dispatch(async () =>
    {
        using var computer = new FakeComputer();
        prepare?.Invoke(computer);
        computer.Bubbles = bubbles;
        var log = new MemoryLog();
        var clock = new JumpingClock();
        var main = new Main(computer, log, Quick with { Gone = gone ?? Quick.Gone }, clock);
        var window = new MainWindow(main);
        window.Show();
        main.Start();
        try { await test(new Bench(computer, log, main, window, clock)); }
        finally { await main.DisposeAsync(); }
        return true;
    }, CancellationToken.None);

    private static void SetUp(FakeComputer computer) => SetUp(computer, region: 1);

    private static void SetUp(FakeComputer computer, ushort region)
    {
        computer.Boards.Save(new SavedBoard(FakeComputer.Near.Value, true, "Nina"));
        computer.Paired = true;
        (computer.Board.Name, computer.Board.Region, computer.Board.RegionRevision) = ("Nina", region, region);
        computer.Board.Measured = () => FakeBoard.AllParameters();
    }

    private static async Task Ready(Bench b)
    {
        await b.Until(() => b.Shell is { Connected: true, OnSetup: false, Board.Length: > 0 }, "connected");
        b.Press(PhysicalKey.Digit3);
        await b.Until(() => b.Shell.Page is DevicePage, "the Device page");
    }

    [Theory, InlineData(false), InlineData(true)]
    public Task A_new_device_is_set_up_with_the_keyboard_alone(bool bubbles) => Run(async b =>
    {
        (b.Board.Name, b.Board.NameRevision, b.Board.Others) = ("", 0, new PublicProfile(SettingKind.Current, 0, "", true));
        await b.Until(() => b.Text.Contains("K7M2QX") && b.Text.Contains("very close"), "the device is found");
        b.Press(PhysicalKey.ArrowDown);
        b.Press(PhysicalKey.ArrowDown);
        b.Press(PhysicalKey.ArrowUp);
        Assert.Equal("K7M2QX", b.Picked);
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Shell is { Page: SetupPage { AskDigits: true }, Typing: true }, "the digits are asked");
        Assert.Contains("Pairing with K7M2QX", b.Text);
        b.Type("4829");
        b.Press(PhysicalKey.Enter);
        Assert.Equal("The code is six digits.", b.Shell.Notice);
        b.Type("13");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b is { Step: SetupStep.Name, Shell.Typing: true }, "the name is asked");
        Assert.True(b.Computer.Paired);
        b.Press(PhysicalKey.T); // a letter of the name, not a shortcut
        Assert.False(b.Computer.Light);
        b.Type("Nina");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Step == SetupStep.Region, "the region is asked");
        Assert.Equal(("Nina", "Nina", false), (b.Board.Name, b.Board.Others.Name, b.Board.Others.Visible));
        Assert.Equal(0, b.Board.Region); // nothing is chosen for the person
        b.Press(PhysicalKey.Enter);
        await b.Until(() => !b.Shell.OnSetup, "setup is done");
        Assert.Equal((RadioRegion.Us915, "Messages", "Nina"), (b.Board.Region, b.Shell.PageName, b.Shell.Device));
        Assert.Equal("Nina", Assert.Single(b.Computer.Boards.Load()).Name);
        foreach (var secret in new[] { "482913", "Nina", "K7M2QX", "12648430" }) Assert.DoesNotContain(secret, b.Log.Text);
    }, bubbles: bubbles);

    [Fact]
    public Task Letters_are_text_while_someone_types_and_shortcuts_otherwise() => Run(async b =>
    {
        await Ready(b);
        b.Press(PhysicalKey.C);
        await b.Until(() => b.Shell is { Dialog: NameDialog, Typing: true }, "the name box is open");
        var box = Assert.IsType<TextBox>(b.Window.FocusManager!.GetFocusedElement());
        Assert.Equal("Nina", box.Text);
        foreach (var key in new[] { PhysicalKey.T, PhysicalKey.R, PhysicalKey.Digit1 }) b.Press(key);
        b.Type("tr1");
        Assert.Equal((false, "tr1", true), (b.Computer.Light, box.Text, b.Shell.Dialog is NameDialog));
        b.Press(PhysicalKey.Escape);
        await b.Until(() => b.Shell is { Dialog: null, Typing: false }, "the box is closed");
        Assert.Equal("Nina", b.Board.Name);
        b.Press(PhysicalKey.T);
        Assert.True(b.Computer.Light);
        b.Press(PhysicalKey.Digit2);
        Assert.Equal("Contacts", b.Shell.PageName);
        b.Press(PhysicalKey.C); // belongs to the Device page
        Assert.Null(b.Shell.Dialog);
        b.Press(PhysicalKey.T, RawInputModifiers.Control);
        b.Press(PhysicalKey.T, RawInputModifiers.Alt);
        Assert.True(b.Computer.Light);
        b.Press(PhysicalKey.Digit3, RawInputModifiers.Control);
        Assert.Equal("Device", b.Shell.PageName);
        // The made-up keyboard has no signs of its own; Windows gives "?" on every layout.
        b.Window.KeyPress(Avalonia.Input.Key.OemQuestion, RawInputModifiers.Shift, PhysicalKey.Slash, "?");
        Assert.IsType<HelpDialog>(b.Shell.Dialog);
        b.Press(PhysicalKey.Digit1); // not behind a dialog
        b.Press(PhysicalKey.T);
        Assert.True(b.Computer.Light);
        Assert.Equal("Device", b.Shell.PageName);
        await b.Until(() => b.Text.Contains("Shortcuts on this page"), "help is shown");
        b.Press(PhysicalKey.Escape);
        Assert.Null(b.Shell.Dialog);
    }, SetUp);

    [Fact]
    public Task The_device_page_shows_what_the_board_says() => Run(async b =>
    {
        await Ready(b);
        await b.Until(() => b.Text.Contains("US915"), "the settings are read");
        foreach (var words in new[] { "82 %", "3.98 V · Battery", "9 satellites", "Position fixed", "-71 dBm", "9.5 dB", "last packet 12 s ago", "1,204",
            "3 not sent, channel busy", "3,377", "12 receive errors", "118,432 bytes", "lowest 96,208 bytes", "87", "312 of 1,008", "2 days 4 h", "Power on",
            "925.100 MHz", "5,120 bytes", "Firmware 1.0.0-dev", "[Connected]", "Yes" })
            Assert.Contains(words, b.Text);
        Assert.DoesNotContain("Recent messages", b.Text);
        await b.Until(() => b.Text.Contains("0 of 8"), "the chats are listed");
        b.Board.Measured = () => FakeBoard.Parameters();
        await b.Until(() => b.Text.Contains("Not available") && b.Text.Contains("no packet yet"), "parts the board does not send");
    }, SetUp);

    [Fact]
    public Task Buttons_keep_working_while_the_page_is_updated() => Run(async b =>
    {
        await Ready(b);
        b.Click("Change name");
        await b.Until(() => b.Shell is { Dialog: NameDialog, Typing: true }, "the name box is open");
        b.Type("Nina K");
        await Task.Delay(100); // several updates of the page
        Assert.Equal("Nina K", Assert.IsType<TextBox>(b.Window.FocusManager!.GetFocusedElement()).Text);
        b.Click("Save name");
        await b.Until(() => b.Shell is { Dialog: null, Device: "Nina K" }, "the name is saved");
        Assert.Equal(("Nina K", "Nina K"), (b.Board.Name, b.Board.Others.Name));
        b.Click(" 2 Contacts ");
        Assert.Equal("Contacts", b.Shell.PageName);
    }, SetUp);

    [Fact]
    public Task A_button_stays_readable_under_the_mouse() => Run(async b =>
    {
        await b.Until(() => b.Step == SetupStep.Region, "a page with the main button");
        var button = b.Window.GetVisualDescendants().OfType<Button>().Single(x => x.Content as string == "Save region");
        b.Window.MouseMove(button.TranslatePoint(new Point(5, 5), b.Window)!.Value);
        Assert.True(button.IsPointerOver);
        var part = button.GetVisualDescendants().OfType<Avalonia.Controls.Presenters.ContentPresenter>().First();
        Assert.Equal((b.Window.FindResource(b.Window.ActualThemeVariant, "Accent"), b.Window.FindResource(b.Window.ActualThemeVariant, "OnAccent")),
            (part.Background, part.Foreground));
    }, computer => SetUp(computer, region: 0));

    [Fact]
    public Task Pairing_can_be_cancelled_and_a_wrong_code_says_so() => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("K7M2QX"), "the device is found");
        b.Click("This is my device");
        await b.Until(() => b.Shell is { Page: SetupPage { AskDigits: true }, Typing: true }, "the digits are asked");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => b.Step == SetupStep.Find && b.Text.Contains("K7M2QX"), "back to the list");
        Assert.Equal("", b.Shell.Notice);
        b.Click("This is my device");
        await b.Until(() => b.Shell is { Page: SetupPage { AskDigits: true }, Typing: true }, "the digits are asked again");
        b.Type("111 111");
        b.Click("Pair");
        await b.Until(() => b.Step == SetupStep.Find, "back to the list");
        Assert.Equal(("111111", "The code didn't match. Restart your device and try again."), (b.Computer.Typed, b.Shell.Notice));
        Assert.Empty(b.Computer.Boards.Load());
        Assert.Empty(b.Board.Links);
    });

    [Fact]
    public Task A_device_that_is_gone_leaves_the_list_and_bluetooth_off_is_said() => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("R4DW9H"), "both are found");
        b.Computer.InTheAir = [new(FakeComputer.Near, false, null, -48)]; // one got an owner, one is off
        await b.Until(() => ((SetupPage)b.Shell.Page).Searching && b.Text.Contains("Looking for devices"), "the list is empty");
        b.Computer.BluetoothProblem = new BoardException(BoardProblem.Link, "Bluetooth is off on this computer.");
        await b.Until(() => b.Text.Contains("Bluetooth is off") && b.Text.Contains("| Off |"), "Bluetooth is off");
        b.Computer.BluetoothProblem = null;
        await b.Until(() => !b.Shell.HasNotice && b.Text.Contains("| On |"), "Bluetooth is back");
    }, gone: TimeSpan.FromMilliseconds(300));

    [Theory, InlineData(false), InlineData(true)]
    public Task When_the_chosen_device_is_gone_Enter_does_not_take_another(bool bubbles) => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("K7M2QX") && b.Text.Contains("R4DW9H"), "both are found");
        b.Press(PhysicalKey.ArrowDown);
        if (b.Picked != "K7M2QX") b.Press(PhysicalKey.ArrowDown);
        Assert.Equal("K7M2QX", b.Picked);
        b.Computer.InTheAir = [new(FakeComputer.Near, false, null, -48), .. b.Computer.InTheAir.Skip(1)];
        await b.Until(() => !b.Text.Contains("K7M2QX"), "the chosen one is gone");
        Assert.Null(b.Picked);
        b.Press(PhysicalKey.Enter);
        await b.Until(() => true, "");
        Assert.Equal(SetupStep.Find, b.Step);
        b.Press(PhysicalKey.ArrowDown);
        Assert.Equal("R4DW9H", b.Picked);
    }, bubbles: bubbles);

    [Fact]
    public Task Setup_goes_on_where_it_stopped() => Run(async b =>
    {
        await b.Until(() => b.Step == SetupStep.Region, "only the region is missing");
        Assert.Contains("Your radio region", b.Text);
        b.Board.Override = f => f.Kind == FrameKind.RegionRequest && f.Payload[5] == 2 ? new RadioRegion(SettingKind.Rejected, Status: 3).Encode() : null;
        b.Click("Save region");
        await b.Until(() => b.Shell.Notice.StartsWith("Your device didn't save"), "a refusal is said");
        Assert.Equal(SetupStep.Region, b.Step);
        b.Board.Override = null;
        b.Click("Save region");
        await b.Until(() => !b.Shell.OnSetup, "setup is done");
    }, computer => SetUp(computer, region: 0));

    [Fact]
    public Task The_app_keeps_trying_until_the_device_answers() => Run(async b =>
    {
        await b.Until(() => b.Shell.Connected, "connected at the fourth try");
        Assert.Equal((4, ""), (b.Board.Links.Count, b.Shell.Notice));
        b.Board.OpenFailures.Enqueue(new BoardException(BoardProblem.Link, "no link"));
        b.Board.Links[^1].Drop();
        await b.Until(() => b.Shell.Link == "Reconnecting", "the loss is shown");
        await b.Until(() => b.Shell.Connected, "connected again");
    }, computer =>
    {
        SetUp(computer);
        for (var i = 0; i < 3; i++) computer.Board.OpenFailures.Enqueue(new BoardException(BoardProblem.Link, "no link"));
    });

    [Fact]
    public Task A_device_of_someone_else_is_asked_once_and_can_be_forgotten() => Run(async b =>
    {
        await b.Until(() => b.Shell.Notice == "Your device did not accept this computer.", "the refusal is said");
        await Task.Delay(100);
        Assert.Single(b.Board.Links);
        b.Press(PhysicalKey.Digit3);
        await b.Until(() => b.Text.Contains("Forget this device"), "the Device page");
        b.Click("Forget this device");
        await b.Until(() => b.Text.Contains("The device keeps its owner"), "it asks first");
        b.Press(PhysicalKey.Enter); // the keyboard is on Cancel
        Assert.Null(b.Shell.Dialog);
        Assert.Single(b.Computer.Boards.Load());
        b.Computer.UnpairProblem = new BoardException(BoardProblem.Pairing, "Windows couldn't forget the device.");
        b.Main.Do("forget");
        b.Main.Do("forget-now");
        await b.Until(() => b.Board.Links.Count == 2, "a device Windows did not forget stays");
        Assert.Single(b.Computer.Boards.Load());
        b.Computer.UnpairProblem = null;
        b.Main.Do("forget");
        b.Main.Do("forget-now");
        await b.Until(() => b.Step == SetupStep.Find, "back to the start");
        Assert.Equal((false, 0), (b.Computer.Paired, b.Computer.Boards.Load().Count));
    }, computer =>
    {
        SetUp(computer);
        computer.Board.ClaimAnswer = ClaimOutcome.Denied;
    });

    [Fact]
    public Task A_list_that_cannot_be_read_does_not_stop_the_app() => Run(async b =>
    {
        await b.Until(() => b.Step == SetupStep.Find, "setup starts");
        Assert.Contains("can't be read on this computer", b.Shell.Notice);
        Assert.True(File.Exists(b.Computer.ListPath + ".unreadable"));
    }, computer => File.WriteAllBytes(computer.ListPath, [1, 2, 3]));

    [Fact]
    public Task Closing_the_window_frees_the_device() => Run(async b =>
    {
        await Ready(b);
        var gone = false;
        b.Window.Closed += (_, _) => gone = true;
        b.Window.Close();
        await b.Until(() => gone, "the window is closed");
        Assert.True(b.Board.Links[^1].Closed);
    }, SetUp);

    [Fact]
    public void History_has_one_bar_for_half_a_minute_and_counts_what_was_added()
    {
        DeviceParameters Sent(uint n) => DeviceParameters.Decode(FakeBoard.AllParameters(sent: n))!;
        IReadOnlyList<double> Bars(Readings r, int seconds) => r.Cards(TimeSpan.FromSeconds(seconds), default, new Card("", "", ""))[4].Values!;
        var readings = new Readings();
        Assert.All(Bars(readings, 0), b => Assert.Equal(0, b)); // starts empty
        readings.Add(Sent(100), TimeSpan.FromSeconds(1));
        readings.Add(Sent(104), TimeSpan.FromSeconds(29)); // the same bar
        readings.Add(Sent(114), TimeSpan.FromSeconds(31));
        readings.Add(Sent(119), TimeSpan.FromSeconds(65));
        Assert.Equal([0, 1, 0.5], Bars(readings, 65).TakeLast(3));
        Assert.Equal([1, 0.5, 0], Bars(readings, 95).TakeLast(3)); // time goes on without a reading
        readings.Add(Sent(uint.MaxValue), TimeSpan.FromSeconds(3000));
        readings.Add(Sent(4), TimeSpan.FromSeconds(3030)); // the count went round
        Assert.Equal((40, 1), (Bars(readings, 3030).Count, Bars(readings, 3030)[^1]));
        Assert.Equal(0, Bars(readings, 3030).Take(39).Sum());
    }

    [Theory]
    [InlineData(0, "just now", "0 s")]
    [InlineData(75, "1 min ago", "1 min 15 s")]
    [InlineData(7500, "2 h ago", "2 h 5 min")]
    [InlineData(187_200, "2 days ago", "2 days 4 h")]
    [InlineData(4_294_967, "more than 49 days ago", "49 days 17 h")]
    public void Times_use_the_phone_apps_words(int seconds, string ago, string duration) =>
        Assert.Equal((ago, duration), (Words.Ago(TimeSpan.FromSeconds(seconds)), Words.Duration(TimeSpan.FromSeconds(seconds))));
}
