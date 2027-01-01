using Avalonia;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Input;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Tests;
using Xunit;

namespace MeshTrail.App.Tests;

/// <summary>"Need assistance" goes only when its button is held, or pressed twice. In these tests the second is a minute.</summary>
public sealed partial class AppTests
{
    private static UrgentQuick Red(Bench b) => Chat(b).Help;
    private static int Calls(Bench b) => Said(b).Count(t => t == Urgent.Text);

    private static Point Middle(Bench b)
    {
        var button = Ready(b, Urgent.Text);
        return button.TranslatePoint(new Point(button.Bounds.Width / 2, button.Bounds.Height / 2), b.Window)!.Value;
    }

    private static void Down(Bench b) => b.Window.MouseDown(Middle(b), MouseButton.Left);
    private static void Up(Bench b) => b.Window.MouseUp(Middle(b), MouseButton.Left);
    private static void KeyDown(Bench b) => b.Window.KeyPressQwerty(PhysicalKey.Enter, RawInputModifiers.None);
    private static void KeyUp(Bench b) => b.Window.KeyReleaseQwerty(PhysicalKey.Enter, RawInputModifiers.None);

    /// <summary>Long enough for the app to look at the time again, more than once.</summary>
    private static Task Passes() => Task.Delay(200);

    private static async Task CanAsk(Bench b, bool twice = false)
    {
        b.Computer.PressTwice = twice;
        await InChat(b);
        await b.Until(() => Ready(b, Urgent.Text).IsEffectivelyEnabled, "ready");
        await b.Until(() => Red(b).Hint.StartsWith(twice ? "Press it twice" : "Hold it"), "it says how");
    }

    [Theory, InlineData(false), InlineData(true)]
    public Task Need_assistance_goes_when_it_is_held_long_enough(bool bubbles) => Run(async b =>
    {
        await CanAsk(b);
        b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "writing");
        b.Type("Bring the");
        Down(b);
        Assert.Equal("Keep holding to send.", Red(b).Hint);
        b.Clock.Jump(40);
        await b.Until(() => Red(b).Red is > 0.6 and < 1, "most of it is red");
        Assert.Equal(0, Calls(b));
        b.Clock.Jump(21);
        await b.Until(() => Calls(b) == 1, "it goes before the button is let go");
        b.Clock.Jump(200);
        await Passes();
        Up(b);
        await b.Until(() => b.Shell.Typing, "the box has the keyboard again");
        b.Type(" rope");
        Assert.Equal(("Bring the rope", 1, 1.0), (Chat(b).Draft.Text, Calls(b), Red(b).Red));
    }, WithAna, bubbles);

    [Theory, InlineData("let go"), InlineData("moved off"), InlineData("key let go"), InlineData("key, then elsewhere")]
    public Task Held_too_short_it_does_not_go(string how) => Run(async b =>
    {
        await CanAsk(b);
        var key = how.StartsWith("key");
        if (key) { Ready(b, Urgent.Text).Focus(NavigationMethod.Tab); KeyDown(b); }
        else Down(b);
        b.Clock.Jump(50);
        await Passes();
        if (how == "let go") Up(b);
        else if (how == "moved off") b.Window.MouseMove(new Point(5, 5));
        else if (how == "key let go") KeyUp(b);
        else Ready(b, "I'm OK").Focus(NavigationMethod.Tab);
        await b.Until(() => Red(b) is { Hint: "Not sent. Hold it until it's red.", Red: 1 }, "it says so");
        b.Clock.Jump(61);
        await Passes();
        Assert.Equal(0, Calls(b));
        b.Clock.Jump(120);
        await b.Until(() => Red(b).Hint == "Hold it to send.", "as before");
    }, WithAna);

    [Fact]
    public Task A_key_that_is_held_sends_once() => Run(async b =>
    {
        await CanAsk(b);
        Ready(b, Urgent.Text).Focus(NavigationMethod.Tab);
        for (var i = 0; i < 12; i++)
        {
            KeyDown(b); // Windows repeats it
            b.Clock.Jump(20);
            await Task.Delay(60);
        }
        KeyUp(b);
        Assert.Equal(1, Calls(b));
    }, WithAna);

    [Theory, InlineData(false), InlineData(true)]
    public Task Two_presses_send_it_but_a_double_click_does_not(bool bubbles) => Run(async b =>
    {
        await CanAsk(b, twice: true);
        b.Click(Ready(b, Urgent.Text));
        b.Click(Ready(b, Urgent.Text));
        Assert.Equal((true, 0.0, "Nothing is sent yet.", 0), (Red(b).Armed, Red(b).Red, Red(b).Hint, Calls(b)));
        b.Clock.Jump(31);
        await Passes();
        Assert.Equal(0, Calls(b));
        b.Click(Ready(b, Urgent.Text));
        await b.Until(() => Calls(b) == 1, "it goes");
        Assert.Equal((false, 1.0), (Red(b).Armed, Red(b).Red));
        b.Clock.Jump(31);
        b.Click(Ready(b, Urgent.Text));
        Assert.Equal((true, 1), (Red(b).Armed, Calls(b))); // that is a first press again
    }, WithAna, bubbles);

    [Fact]
    public Task Without_a_second_press_the_button_goes_back() => Run(async b =>
    {
        await CanAsk(b, twice: true);
        b.Click(Ready(b, Urgent.Text));
        b.Clock.Jump(150);
        await Passes();
        Assert.True(Red(b).Armed);
        b.Clock.Jump(31);
        await b.Until(() => Red(b) is { Armed: false, Red: 1, Hint: "Not sent." }, "it goes back");
        b.Click(Ready(b, Urgent.Text));
        Assert.Equal((true, 0), (Red(b).Armed, Calls(b)));
    }, WithAna);

    [Fact]
    public Task A_key_that_is_kept_down_is_one_press() => Run(async b =>
    {
        await CanAsk(b, twice: true);
        Ready(b, Urgent.Text).Focus(NavigationMethod.Tab);
        for (var i = 0; i < 5; i++)
        {
            KeyDown(b);
            b.Clock.Jump(32);
            await Task.Delay(60);
        }
        Assert.Equal(0, Calls(b));
        KeyUp(b);
        Assert.True(Red(b).Armed);
        b.Clock.Jump(31);
        KeyDown(b);
        KeyUp(b);
        await b.Until(() => Calls(b) == 1, "the second press");
        KeyDown(b); // the keyboard is not on it any more
        KeyUp(b);
        Assert.False(Red(b).Armed);
    }, WithAna);

    [Theory]
    [InlineData("chat", false), InlineData("page", false), InlineData("window", false), InlineData("dialog", false)]
    [InlineData("chat", true), InlineData("page", true), InlineData("window", true), InlineData("dialog", true), InlineData("setting", true), InlineData("setting", false)]
    public Task A_press_counts_only_where_it_was_made(string leaves, bool twice) => Run(async b =>
    {
        b.Computer.PressTwice = twice;
        await Choose(b, "Ana");
        await b.Until(() => Ready(b, Urgent.Text).IsEffectivelyEnabled, "ready");
        if (twice) b.Click(Ready(b, Urgent.Text));
        else Down(b);
        b.Clock.Jump(31);
        await Passes();
        Assert.True(twice ? Red(b).Armed : Red(b).Red < 1);
        switch (leaves)
        {
            case "chat": await Choose(b, "Marko"); await Choose(b, "Ana"); break;
            case "page": b.Main.Do("page2"); b.Main.Do("page1"); break;
            case "window": b.Main.SetInFront(false); b.Main.SetInFront(true); break;
            case "dialog": b.Main.Do("edit-quick-messages"); b.Main.Do("cancel"); break;
            default: b.Computer.PressTwice = !twice; b.Main.SetTyping(true); b.Main.SetTyping(false); b.Computer.PressTwice = twice; break;
        }
        Assert.Equal((false, 1.0), (Red(b).Armed, Red(b).Red));
        b.Clock.Jump(31);
        await Passes();
        if (twice) b.Click(Ready(b, Urgent.Text));
        else Up(b);
        await Passes();
        Assert.Equal(0, Calls(b));
    }, WithAnaMarkoAndCrew);

    [Theory, InlineData(false), InlineData(true)]
    public Task A_screen_reader_presses_twice_because_it_cannot_hold(bool twice) => Run(async b =>
    {
        await CanAsk(b, twice);
        var button = Ready(b, Urgent.Text);
        var reader = Assert.IsAssignableFrom<IInvokeProvider>(ControlAutomationPeer.CreatePeerForElement(button));
        Assert.Equal("Need assistance", ControlAutomationPeer.CreatePeerForElement(button).GetName());
        reader.Invoke();
        await b.Until(() => Red(b).Armed, "once");
        Assert.Equal("Press again to send: Need assistance", ControlAutomationPeer.CreatePeerForElement(button).GetName());
        Assert.Equal(0, Calls(b));
        b.Clock.Jump(31);
        reader.Invoke();
        await b.Until(() => Calls(b) == 1, "twice");
    }, WithAna);

    [Theory, InlineData(false), InlineData(true)]
    public Task How_it_is_sent_is_chosen_in_the_settings(bool bubbles) => Run(async b =>
    {
        await CanAsk(b);
        b.Click("Settings");
        await b.Until(() => b.Text.Contains("How to send urgent messages") && b.Text.Contains("For Need assistance."), "the box is open");
        Assert.Contains("on", Tagged(b, "urgent-hold").Classes);
        b.Click(Tagged(b, "urgent-twice"));
        await b.Until(() => b.Computer.PressTwice && Tagged(b, "urgent-twice").Classes.Contains("on") && !Tagged(b, "urgent-hold").Classes.Contains("on"), "the other one");
        b.Click("Close");
        await b.Until(() => !b.Shell.HasDialog && Red(b).Hint == "Press it twice to send.", "it counts at once");
    }, WithAna, bubbles);

    [Fact]
    public void The_choice_is_kept_on_this_computer_and_an_older_file_holds()
    {
        var folder = Directory.CreateTempSubdirectory("meshtrail-look-");
        try
        {
            File.WriteAllText(Path.Combine(folder.FullName, "look.txt"), "light bubbles");
            var computer = new WindowsComputer(folder.FullName);
            Assert.Equal((true, true, false), (computer.Light, computer.Bubbles, computer.PressTwice));
            computer.PressTwice = true;
            computer.Light = false;
            var next = new WindowsComputer(folder.FullName);
            Assert.Equal((false, true, true), (next.Light, next.Bubbles, next.PressTwice));
        }
        finally { folder.Delete(recursive: true); }
    }

    [Fact]
    public void The_times_are_one_second_half_a_second_and_three_seconds()
    {
        var times = new MainTimings();
        Assert.Equal((1.0, 0.5, 3.0), (times.UrgentHold.TotalSeconds, times.UrgentPause.TotalSeconds, times.UrgentArmed.TotalSeconds));
    }
}
