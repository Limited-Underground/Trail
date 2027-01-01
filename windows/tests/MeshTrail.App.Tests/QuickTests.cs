using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.VisualTree;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Tests;
using Xunit;

namespace MeshTrail.App.Tests;

/// <summary>Messages that go with one click, and the editor for the person's own ones.</summary>
public sealed partial class AppTests
{
    private static Button Ready(Bench b, string text)
    {
        b.Window.UpdateLayout();
        return b.Window.GetVisualDescendants().OfType<Button>().Single(x => x.IsEffectivelyVisible && x.DataContext is QuickButton q && q.Text == text);
    }

    private static string? HasKeyboard(Bench b) => ((b.Window.FocusManager!.GetFocusedElement() as Button)?.DataContext as QuickButton)?.Text;
    private static string[] Said(Bench b) => [.. Chat(b).Lines.Where(l => l.Mine).Select(l => l.Text)];

    private static Button OfRow(Bench b, string action, string text) =>
        b.Window.GetVisualDescendants().OfType<Button>().Single(x => x.IsEffectivelyVisible && x.Tag as string == action && x.DataContext is OwnQuick q && q.Text == text);

    [Theory, InlineData(false), InlineData(true)]
    public Task One_click_sends_and_what_is_being_written_stays(bool bubbles) => Run(async b =>
    {
        foreach (var place in new[] { "Ana", "Ridge Crew" })
        {
            await Choose(b, place);
            await b.Until(() => Ready(b, "I'm OK").IsEffectivelyEnabled, "ready");
            Assert.Equal(["I'm OK", "Stopping here", "On my way", "Please check in", "Anyone online?", "Available to help"], Chat(b).Quick.Select(q => q.Text));
            b.Press(PhysicalKey.M);
            await b.Until(() => b.Shell.Typing, "writing");
            b.Type("Bring the");
            b.Click(Ready(b, "On my way"));
            await b.Until(() => Said(b) is ["On my way"] && b.Shell.Typing, "sent, and the box has the keyboard again");
            b.Type(" rope");
            Assert.Equal("Bring the rope", Chat(b).Draft.Text);
            b.Press(PhysicalKey.Escape);
            await b.Until(() => !b.Shell.Typing, "not writing");
            b.Click(Ready(b, "Please check in"));
            await b.Until(() => Said(b).Length == 2, "sent too");
            Assert.False(b.Shell.Typing);
        }
    }, WithAnaMarkoAndCrew, bubbles);

    [Theory, InlineData("Ana"), InlineData("Ridge Crew")]
    public Task Others_wait_their_turn_but_need_assistance_always_goes(string place) => Run(async b =>
    {
        b.Board.Chats.Phase = MeshTrail.Core.Protocol.DeliveryPhase.Queued;
        b.Board.Groups.Reached = (0, 0);
        await Choose(b, place);
        await b.Until(() => Ready(b, "I'm OK").IsEffectivelyEnabled, "ready");
        Assert.Equal("Send: I'm OK", ((QuickButton)Ready(b, "I'm OK").DataContext!).Spoken);
        b.Click(Ready(b, "I'm OK"));
        await b.Until(() => ((QuickButton)Ready(b, "I'm OK").DataContext!).Spoken == "Queue: I'm OK", "the next one waits");
        for (var i = 0; i < ChatClient.QueueLimit; i++) b.Main.Do("quick", Ready(b, "Stopping here").DataContext);
        await b.Until(() => !Ready(b, "Stopping here").IsEffectivelyEnabled, "the queue is full");
        var before = Said(b).Length;
        b.Main.Do("quick", Ready(b, "Stopping here").DataContext);
        Assert.Equal(before, Said(b).Length);
        b.Main.Do("quick", Ready(b, Urgent.Text).DataContext); // it has its own way
        Assert.Equal(before, Said(b).Length);
        Down(b);
        b.Clock.Jump(61);
        await b.Until(() => Said(b).Count(t => t == Urgent.Text) == 1, "it goes");
    }, WithAnaMarkoAndCrew);

    [Theory, InlineData(false), InlineData(true)]
    public Task Quick_messages_work_with_the_keyboard(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        await b.Until(() => Ready(b, "I'm OK").IsEffectivelyEnabled, "ready");
        b.Press(PhysicalKey.Q);
        Assert.Equal("I'm OK", HasKeyboard(b)); // never on the urgent one
        b.Press(PhysicalKey.ArrowRight);
        b.Press(PhysicalKey.ArrowRight);
        Assert.Equal("On my way", HasKeyboard(b));
        b.Press(PhysicalKey.Enter);
        b.Press(PhysicalKey.Enter); // held down
        await b.Until(() => Said(b).Length > 0, "sent");
        Assert.Equal(["On my way"], Said(b));
        b.Press(PhysicalKey.Q);
        b.Press(PhysicalKey.ArrowLeft);
        Assert.Equal(Urgent.Text, HasKeyboard(b));
        KeyDown(b);
        b.Clock.Jump(61);
        await b.Until(() => Said(b).Contains(Urgent.Text), "sent too");
        KeyUp(b);
        b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "writing");
        b.Type("q");
        Assert.Equal("q", Chat(b).Draft.Text);
    }, WithAna, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Own_quick_messages_are_added_ordered_changed_and_removed(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        b.Click("Edit quick messages");
        await b.Until(() => b.Shell is { Dialog: QuickMessagesDialog, Typing: true }, "the editor is open");
        QuickMessagesDialog Editor() => Assert.IsType<QuickMessagesDialog>(b.Shell.Dialog);
        foreach (var text in new[] { "At the trailhead", "Camp is set", "Low on water" })
        {
            b.Type(text);
            b.Press(PhysicalKey.Enter);
            await b.Until(() => Editor().Own.Any(o => o.Text == text) && Editor().Text.Text == "", $"{text} is added");
        }
        await SameInBoth(b, "the editor");
        await Show(b, bubbles);
        foreach (var text in new[] { "Camp is set", "On my way", Urgent.Text, " ", new string('ž', 41) })
        {
            Editor().Text.Text = text;
            await b.Until(() => !Editor().CanSave, $"'{text}' can't be added");
            Assert.StartsWith("Enter a different message", Editor().Help);
        }
        Editor().Text.Text = "";

        OfRow(b, "quick-up", "Low on water").Focus(NavigationMethod.Tab);
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Window.FocusManager!.GetFocusedElement() is Button { Tag: "quick-up", DataContext: OwnQuick { Text: "Low on water", Up: true, Down: true } }, "the keyboard goes with it");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => Editor().Own[0].Text == "Low on water", "first");
        b.Click(OfRow(b, "quick-remove", "Camp is set"));
        await b.Until(() => Editor().Own.Count == 2, "removed");

        b.Click(OfRow(b, "quick-edit", "At the trailhead"));
        await b.Until(() => Editor() is { Editing: true, Text.Text: "At the trailhead" } && b.Shell.Typing, "it is being changed");
        b.Type("At the north trailhead");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => !Editor().Editing, "changed");
        b.Click(OfRow(b, "quick-edit", "Low on water"));
        await b.Until(() => Editor().Editing && b.Shell.Typing, "another");
        b.Type("No");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !Editor().Editing, "left as it was");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.HasDialog, "closed");

        string[] own = ["Low on water", "At the north trailhead"];
        Assert.Equal(own, Chat(b).Quick.Select(q => q.Text).TakeLast(2));
        Assert.Equal(own, b.Computer.Kept().Quick.Select(q => q.Text));
        await b.Until(() => Ready(b, own[1]).IsEffectivelyEnabled, "ready");
        Ready(b, own[1]).BringIntoView();
        b.Click(Ready(b, own[1]));
        await b.Until(() => Said(b) is ["At the north trailhead"], "sent");
    }, WithAna, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Need_assistance_and_the_editor_are_always_in_view(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        (b.Window.Width, b.Window.Height) = (b.Window.MinWidth, b.Window.MinHeight);
        await b.Until(() => b.Window.Bounds.Width == b.Window.MinWidth && Chat(b).Quick.Count == 18, "the smallest window with every own message");
        await b.Until(() => Ready(b, "I'm OK").IsEffectivelyEnabled, "ready");
        foreach (var button in new[] { Ready(b, Urgent.Text), b.Window.GetVisualDescendants().OfType<Button>().Single(x => x.Tag as string == "edit-quick-messages") })
        {
            Assert.Null(button.FindAncestorOfType<ScrollViewer>());
            var end = button.TranslatePoint(new Point(button.Bounds.Width, button.Bounds.Height), b.Window)!.Value;
            Assert.True(end.X <= b.Window.Width && end.Y <= b.Window.Height, $"{button.Tag} {end}");
        }
        var help = Ready(b, Urgent.Text);
        Assert.Equal((Named(b, "Alarm"), Named(b, "OnAlarm")), (Of(help.GetVisualDescendants().OfType<ContentControl>().Single(x => x.Classes.Contains("red")).Background), Of(help.GetVisualDescendants().OfType<ContentControl>().Single(x => x.Classes.Contains("red")).Foreground)));
        Assert.Equal(Named(b, "OnAlarm"), Of(help.GetVisualDescendants().OfType<Avalonia.Controls.Shapes.Path>().Last().Fill));
        Assert.NotEqual(Named(b, "Alarm"), Of(Ready(b, "I'm OK").Background));
        // There is still room to read, and the buttons can be reached.
        var room = b.Window.GetVisualDescendants().OfType<ScrollViewer>().Single(x => x.Name == "Scroll" && x.IsEffectivelyVisible).Bounds.Height;
        Assert.True(room > 60, $"{room}");
    }, computer =>
    {
        WithAna(computer);
        computer.Chats.Save(new ChatBook { Quick = [.. Enumerable.Range(0, QuickMessages.MostOwn).Select(i => new QuickMessage(Long(i)))] });
    }, bubbles);

    private static string Long(int i) => $"{i} {new string('m', 76)}";

    [Fact]
    public Task A_quick_message_that_cannot_be_saved_is_not_shown_as_saved() => Run(async b =>
    {
        await InChat(b);
        b.Main.Do("edit-quick-messages");
        ((QuickMessagesDialog)b.Shell.Dialog!).Text.Text = "Camp is set";
        b.Computer.Block();
        b.Main.Do("save-quick");
        await b.Until(() => b.Shell.Notice == "Your messages can't be saved on this computer.", "it says so");
        var editor = Assert.IsType<QuickMessagesDialog>(b.Shell.Dialog);
        Assert.Empty(editor.Own);
        Assert.Equal("Camp is set", editor.Text.Text);
        b.Computer.Unblock();
    }, WithAna);
}
