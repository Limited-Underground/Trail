using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.VisualTree;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Protocol;
using MeshTrail.Core.Tests;
using Xunit;

namespace MeshTrail.App.Tests;

/// <summary>The two looks: the same functions and words, and the choice between them.</summary>
public sealed partial class AppTests
{
    private static Button Tagged(Bench b, string tag) =>
        b.Window.GetVisualDescendants().OfType<Button>().First(x => x.IsEffectivelyVisible && x.Tag as string == tag);

    private static async Task Show(Bench b, bool bubbles)
    {
        b.Computer.Bubbles = bubbles;
        await b.Until(() => b.Window.Shell is BubblesShell == bubbles && b.Shell.Bubbles == bubbles, "the look changes");
        b.Window.UpdateLayout();
    }

    private static HashSet<string> Actions(Bench b) =>
        [.. b.Window.GetVisualDescendants().OfType<Button>().Where(x => x.IsEffectivelyVisible && x.Tag is string).Select(x => $"{x.Tag} {x.IsEffectivelyEnabled}")];

    /// <summary>What the terminal look offers and says here, the other one does too.</summary>
    private static async Task SameInBoth(Bench b, string place)
    {
        // The app goes on in between, such as from "Will retry" to "Retrying": only a difference that stays counts.
        var limit = DateTime.UtcNow.AddSeconds(5);
        string difference;
        while ((difference = await Difference(b)).Length > 0) Assert.True(DateTime.UtcNow < limit, $"{place}: {difference}");
    }

    private static async Task<string> Difference(Bench b)
    {
        await Show(b, false);
        var (actions, words) = (Actions(b), b.Text.Split(" | "));
        // Those stand in the options there (checked by itself).
        var boxes = b.Shell.Page is MessagesPage m ? m.Cards.SelectMany(c => new[] { c.Title, c.Value, c.Context }).ToArray() : [];
        // Not in the other look: the line of shortcuts, the page name, brackets, the state in words twice and the heads over the messages.
        var skip = b.Shell.Keys.SelectMany(k => new[] { k.Name, k.Does }).Concat(boxes).Concat(b.Shell.Tabs.Select(t => t.Text))
            .Concat(["TIME", "FROM", "MESSAGE", "TOOK", "STATUS", "Device state", "Connected", "Connecting", "Reconnecting", "Not connected", b.Shell.Note, b.Shell.Board])
            .Concat(b.Shell.Page is MessagesPage p ? [p.Subtitle] : Array.Empty<string>()).ToHashSet();
        await Show(b, true);
        var (more, text) = (Actions(b), b.Text);
        more.Remove("help True");
        if (!actions.SetEquals(more)) return $"{string.Join(", ", actions.Except(more))} / {string.Join(", ", more.Except(actions))}";
        // Ages move on in between.
        var missing = words.Where(w => w.Length > 0 && !skip.Contains(w) && !Regex.IsMatch(w, @"^\[|\d (s|min)( ago)?$|^just now$")
            && !text.Contains(w, StringComparison.OrdinalIgnoreCase)).ToList();
        return missing.Count == 0 ? "" : $"{string.Join(", ", missing)}\n{text}";
    }

    [Fact]
    public Task Both_looks_offer_and_say_the_same_in_chats_contacts_and_the_device_page() => Run(async b =>
    {
        await InChat(b);
        b.Board.Chats.Phase = DeliveryPhase.Failed;
        foreach (var text in new[] { "one", "two" }) await Write(b, text);
        b.Press(PhysicalKey.Escape);
        await b.Until(() => Chat(b).Lines is [{ CanDelete: true, CanEdit: false }, { CanEdit: true }], "one failed, one waits");
        await SameInBoth(b, "chat");
        foreach (var action in new[] { "options", "nickname", "start-chat", "enter-code", "join-group", "create-group", "appearance", "help" })
        {
            if (action == "nickname") b.Main.Do("options");
            b.Main.Do(action);
            Assert.True(b.Shell.HasDialog, action);
            await SameInBoth(b, action);
            b.Main.Do("cancel");
            await b.Until(() => !b.Shell.HasDialog, "closed");
        }
        b.Main.Do("options");
        await b.Until(() => b.Text.Contains("1 of 10 · waits its turn") && b.Text.Contains("1 · will retry"), "the options say what the boxes say");
        b.Main.Do("cancel");
        b.Main.Do("edit", Chat(b).Lines[1]);
        await SameInBoth(b, "edit");
        b.Main.Do("cancel");
        b.Main.Do("page2");
        await SameInBoth(b, "contacts");
        b.Main.Do("page3");
        await b.Until(() => b.Text.Contains("US915") && b.Text.Contains("0 of 4"), "the device is read");
        await SameInBoth(b, "device");
        Assert.Contains("1.0.0-dev", b.Text);
        b.Main.Do("forget");
        await SameInBoth(b, "forget");
    }, WithAna);

    [Fact]
    public Task Both_looks_offer_and_say_the_same_in_groups_and_setup() => Run(async b =>
    {
        await InCrew(b);
        b.Board.Groups.Says(Ridge, 11, 5, "Behind the pine", missing: 1);
        b.Board.Groups.Reached = (2, 0);
        await Write(b, "Lunch at the lake");
        await b.Until(() => b.Text.Contains("Sent to 2 of 3. Will retry."), "two have it");
        b.Board.Groups.SendStatus = GroupStatus.Uncertain;
        await Write(b, "Anyone up there?");
        await b.Until(() => Chat(b).Lines.Any(l => l.CanAgain), "one is not confirmed");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.Typing && Chat(b).Lines.Count == 3, "not writing");
        await SameInBoth(b, "group");
        // Others left with their name, yours right.
        var bubbles = b.Window.GetVisualDescendants().OfType<Border>().Where(x => x.Classes.Contains("bubble")).ToList();
        double Left(Border x) => x.TranslatePoint(default, b.Window)!.Value.X;
        var theirs = bubbles.Single(x => !x.Classes.Contains("mine"));
        Assert.All(bubbles.Where(x => x != theirs), x => Assert.True(Left(x) + x.Bounds.Width > Left(theirs) + theirs.Bounds.Width + 100));
        Assert.Contains("Marko | Behind the pine", b.Text);
        b.Main.Do("options");
        await SameInBoth(b, "group options");
        b.Main.Do("cancel");
        b.Click("Send again");
        Assert.IsType<AskDialog>(b.Shell.Dialog);
        await SameInBoth(b, "send again");
        b.Main.Do("cancel");
        b.Main.Do("page3");
        b.Main.Do("forget");
        b.Main.Do("forget-now");
        await b.Until(() => b.Step == SetupStep.Find && b.Text.Contains("K7M2QX") && b.Text.Contains("R4DW9H"), "setup");
        await SameInBoth(b, "find");
    }, WithCrew);

    [Fact]
    public Task The_look_is_chosen_with_the_mouse_and_nothing_is_lost() => Run(async b =>
    {
        await InChat(b);
        b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "writing");
        b.Type("See you at");
        var before = b.Window.Background;
        b.Click("Appearance");
        await b.Until(() => b.Text.Contains("Both looks do the same things."), "the box is open");
        b.Click(Tagged(b, "look-bubbles"));
        await b.Until(() => b.Window.Shell is BubblesShell && b.Text.Contains("Both looks do the same things."), "the box stays open in the other look");
        Assert.True(b.Computer.Bubbles);
        b.Click("Light");
        await b.Until(() => b.Computer.Light && b.Window.Background is ISolidColorBrush { Color: { R: 0xF4, G: 0xF5, B: 0xF2 } }, "its light colours");
        b.Click("Dark");
        await b.Until(() => !b.Computer.Light && b.Window.Background is ISolidColorBrush { Color: { R: 0x14, G: 0x18, B: 0x16 } }, "its dark colours");
        b.Click("Close");
        await b.Until(() => b.Shell is { Dialog: null, Typing: false }, "closed");
        Assert.Equal("See you at", Chat(b).Draft.Text);
        b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "writing goes on");
        b.Press(PhysicalKey.End);
        b.Press(PhysicalKey.T); // a letter, not a shortcut
        b.Type(" six");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Board.Chats.Sent.Count == 1 && b.Text.Contains("See you at six"), "sent");
        Assert.False(b.Computer.Light);
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.Typing, "not writing");
        b.Click("Help");
        await b.Until(() => b.Text.Contains("Shortcuts on this page") && b.Text.Contains("start a chat"), "the shortcuts are listed");
        b.Press(PhysicalKey.Escape);
        b.Click("Appearance");
        await b.Until(() => b.Text.Contains("Both looks do the same things."), "open again");
        b.Click(Tagged(b, "look-terminal"));
        await b.Until(() => b.Window.Shell is TerminalShell, "back");
        Assert.Equal((before as ISolidColorBrush)?.Color, (b.Window.Background as ISolidColorBrush)?.Color);
    }, WithAna);

    [Fact]
    public Task Changing_the_look_loses_no_text_and_sends_nothing_again() => Run(async b =>
    {
        await InCrew(b);
        b.Board.Groups.SendStatus = GroupStatus.Uncertain;
        await Write(b, "Anyone up there?");
        await b.Until(() => Chat(b).Lines is [{ CanAgain: true }], "one is not confirmed");
        b.Board.Groups.SendStatus = GroupStatus.Ok;
        b.Board.Groups.Reached = (0, 0);
        await Write(b, "Turning back");
        await Write(b, "Home by six");
        await b.Until(() => Chat(b).Lines is [_, { Status: Delivery.Sending }, { CanEdit: true }], "one is on its way, one waits");
        b.Type("Bring the");
        var (sent, lines) = (b.Board.Groups.Sent.Count, Chat(b).Lines.ToArray());
        async Task Change(string look)
        {
            b.Click("Appearance");
            await b.Until(() => b.Shell is { Dialog: AppearanceDialog, Typing: false }, "the box is open");
            b.Click(Tagged(b, look));
            b.Press(PhysicalKey.Escape);
            await b.Until(() => !b.Shell.HasDialog && b.Text.Contains("Home by six"), "closed");
        }
        foreach (var look in new[] { "look-bubbles", "look-terminal", "look-bubbles" })
        {
            await Change(look);
            Assert.Equal(lines, Chat(b).Lines);
            Assert.Equal(("Bring the", sent), (Chat(b).Draft.Text, b.Board.Groups.Sent.Count));
            Assert.Equal("Bring the", b.Window.GetVisualDescendants().OfType<TextBox>().Single(x => x.Name == "Write").Text);
        }
        Assert.Equal(3, b.Computer.Kept().Groups.Single().Texts.Count);
        // Also in the middle of changing a queued message.
        b.Click("Edit");
        await b.Until(() => b.Shell is { Typing: true, Page: MessagesPage { Editing: true } }, "it is changed");
        b.Type("Home by");
        await Change("look-terminal");
        await b.Until(() => b.Shell.Typing, "the box has the keyboard again");
        b.Type(" nine");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => Chat(b).Lines[^1].Text == "Home by nine", "changed");
        Assert.Equal("Bring the", Chat(b).Draft.Text);
    }, WithCrew);

    [Theory, InlineData(false), InlineData(true)]
    public Task The_look_is_chosen_with_the_keyboard_alone(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        async Task To(string tag)
        {
            for (var i = 0; (b.Window.FocusManager!.GetFocusedElement() as Button)?.Tag as string != tag; i++)
            {
                Assert.True(i < 40, tag);
                b.Press(PhysicalKey.Tab);
                await b.Until(() => true, "");
            }
        }
        await To("appearance");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Shell.Dialog is AppearanceDialog && (b.Window.FocusManager!.GetFocusedElement() as Button)?.Tag as string == "cancel", "the keyboard is on Close");
        await To(bubbles ? "look-terminal" : "look-bubbles");
        b.Press(PhysicalKey.Space);
        await b.Until(() => b.Window.Shell is BubblesShell != bubbles && b.Window.FocusManager!.GetFocusedElement() is Button, "the other look, the keyboard still in the box");
        await To("colors-light");
        b.Press(PhysicalKey.Space);
        await b.Until(() => b.Computer.Light, "light");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.HasDialog, "closed");
        b.Press(PhysicalKey.Digit2);
        Assert.Equal("Contacts", b.Shell.PageName);
    }, WithAna, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Everything_fits_a_small_window_and_larger_text(bool bubbles) => Run(async b =>
    {
        await Choose(b, "Ana");
        await Write(b, "A message that is long enough to need more than one line in it, really");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.Typing && Chat(b).Lines.Count == 1, "not writing");
        b.Board.Chats.Slots[3]!.Says(Urgent.Text); // the strip takes room too
        await b.Until(() => b.Shell.HasAssistance, "the strip");
        Assert.True(b.Window.Width > 1180 * 1.4, "the window starts larger with larger text");
        foreach (var (width, height, size, by) in new[] { (940, 560, 1.0, 1.0), (940, 560, 2.25, 1.0), (1410, 840, 2.25, 1.5), (1880, 1120, 1.5, 1.5) })
        {
            b.Computer.TextSize = size;
            (b.Window.Width, b.Window.Height) = (width, height);
            b.Window.Hide();
            b.Window.Show();
            b.Window.Activate();
            await b.Until(() => b.Window.Bounds.Width == width, "the size");
            foreach (var action in new[] { "page1", "options", "join-group", "create-group", "enter-code", "appearance", "page2", "page3" })
            {
                b.Main.Do("page1");
                b.Main.Do(action);
                await b.Until(() => true, "");
                b.Window.UpdateLayout();
                var shown = b.Window.GetVisualDescendants().OfType<Control>().Where(x => x is Button or TextBox && x.IsEffectivelyVisible).ToList();
                Assert.NotEmpty(shown);
                foreach (var x in shown)
                {
                    var (from, to) = (x.TranslatePoint(default, b.Window)!.Value, x.TranslatePoint(new Point(x.Bounds.Width, x.Bounds.Height), b.Window)!.Value);
                    var where = $"{action} at {width} with {size}: {x.Tag ?? x.Name} {from} {to}";
                    Assert.True(from.X >= 0 && to.X <= width + 1 && x.Bounds.Width > 10, where);
                    // What scrolls may be further down.
                    Assert.True(from.Y >= 0 && to.Y <= height + 1 || x.FindAncestorOfType<ScrollViewer>() is not null, where);
                    Assert.Equal(by, Math.Round((to.X - from.X) / x.Bounds.Width, 2));
                }
                if (action == "page2")
                    Assert.All(b.Window.GetVisualDescendants().OfType<TextBlock>().Where(t => t.IsEffectivelyVisible && t.Text == "Ana"), t => Assert.True(t.Bounds.Width > 20, "the name"));
                b.Main.Do("cancel");
            }
        }
    }, computer =>
    {
        WithAna(computer);
        computer.Board.Chats.Add(3, "Marko", 90);
        computer.TextSize = 1.5;
    }, bubbles);

    [Fact]
    public void The_look_and_the_colours_are_kept_for_the_next_start()
    {
        var folder = Directory.CreateTempSubdirectory("meshtrail-look-").FullName;
        try
        {
            WindowsComputer Start() => new(folder);
            (bool, bool) Kept() => (Start().Light, Start().Bubbles);
            Assert.Equal((false, false), Kept());
            Assert.InRange(Start().TextSize, 1, 2.25);
            Start().Bubbles = true;
            Assert.Equal((false, true), Kept());
            Start().Light = true;
            Assert.Equal((true, true), Kept());
            Start().Bubbles = false;
            Assert.Equal((true, false), Kept());
            File.WriteAllText(Path.Combine(folder, "look.txt"), "light"); // from before there were two looks
            Assert.Equal((true, false), Kept());
        }
        finally { Directory.Delete(folder, recursive: true); }
    }
}
