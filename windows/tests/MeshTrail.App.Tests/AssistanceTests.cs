using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.Styling;
using Avalonia.VisualTree;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Tests;
using Xunit;

namespace MeshTrail.App.Tests;

/// <summary>"Need assistance" stands out, and stays across the top of every other page until it is dealt with.</summary>
public sealed partial class AppTests
{
    private static void WithAnaMarkoAndCrew(FakeComputer computer)
    {
        WithAna(computer);
        computer.Board.Chats.Add(3, "Marko", 90);
        WithCrew(computer);
    }

    private static async Task Choose(Bench b, string name)
    {
        await b.Until(() => b.Shell.Page is MessagesPage p && p.Conversations.Any(c => c.Name == name), $"{name} is listed");
        b.Main.Do("choose", Chat(b).Conversations.First(c => c.Name == name));
        await b.Until(() => Chat(b).Title == name, $"{name} is open");
    }

    /// <summary>The strip is on the screen, over the whole width, at the top.</summary>
    private static bool Strip(Bench b)
    {
        b.Window.UpdateLayout();
        var strip = b.Window.GetVisualDescendants().OfType<AssistanceStrip>().Single();
        if (!strip.IsEffectivelyVisible) return false;
        Assert.Equal((default, b.Window.Bounds.Width), (strip.TranslatePoint(default, b.Window)!.Value, strip.Bounds.Width));
        return true;
    }

    private static Color Of(IBrush? brush) => Assert.IsAssignableFrom<ISolidColorBrush>(brush).Color;
    private static Color Named(Bench b, string name) => Of(b.Window.FindResource(b.Window.ActualThemeVariant, name) as IBrush);

    /// <summary>The colours and weight of a message of the open chat.</summary>
    private static (Color Ground, Color Letters, FontWeight Weight) Looks(Bench b, string text)
    {
        b.Window.UpdateLayout();
        var block = b.Window.GetVisualDescendants().OfType<TextBlock>().Last(t => t.IsEffectivelyVisible && t.DataContext is Line && t.Text == text);
        // Every line of the bubble can be read, also the name and the time.
        if (b.Shell.Bubbles && text == Urgent.Text)
            Assert.All(block.GetVisualAncestors().OfType<Border>().First(x => x.Classes.Contains("bubble")).GetVisualDescendants().OfType<TextBlock>()
                .Where(t => t.IsEffectivelyVisible), t => Assert.Equal(Named(b, "OnAlarm"), Of(t.Foreground)));
        var ground = b.Shell.Bubbles ? block.GetVisualAncestors().OfType<Border>().First(x => x.Classes.Contains("bubble")).Background : block.Background;
        return (ground is null ? default : Of(ground), Of(block.Foreground), block.FontWeight);
    }

    [Theory, InlineData(false), InlineData(true)]
    public Task A_call_for_assistance_stays_on_every_page_but_its_own_chat(bool bubbles) => Run(async b =>
    {
        await Choose(b, "Ana");
        b.Board.Chats.Slots[3]!.Says("Road is open again");
        await b.Until(() => Chat(b).Conversations.Any(c => c is { Name: "Marko", Unread: 1, Urgent: false }), "an ordinary message");
        Assert.False(Strip(b));
        b.Board.Chats.Slots[3]!.Says(Urgent.Text);
        b.Board.Chats.Slots[3]!.Says("By the big pine");
        await b.Until(() => Chat(b).Conversations.Any(c => c is { Name: "Marko", Unread: 3 }), "it came");
        Assert.Contains(Chat(b).Conversations, c => c is { Name: "Marko", Urgent: true, Preview: Urgent.Text }); // also behind a newer one
        Assert.Equal("Marko needs assistance", b.Shell.Assistance);
        Assert.StartsWith("Private chat · ", b.Shell.AssistanceAbout);
        foreach (var page in new[] { "page1", "page2", "page3" })
        {
            b.Main.Do(page);
            await b.Until(() => true, "");
            Assert.True(Strip(b), page);
            await SameInBoth(b, page);
            await Show(b, bubbles);
        }
        b.Main.Do("change-name");
        await b.Until(() => b.Shell is { HasDialog: true, Typing: true }, "a dialog is open");
        Assert.True(Strip(b));
        b.Press(PhysicalKey.A); // a letter of the name
        Assert.True(b.Shell.HasDialog);
        b.Click("Open");
        await b.Until(() => b.Shell is { HasDialog: false, Page: MessagesPage { Title: "Marko" } }, "its chat is open");
        await b.Until(() => !Strip(b), "it stands in the chat now");
        Assert.Contains(Chat(b).Conversations, c => c is { Name: "Marko", Unread: 0, Urgent: true, Preview: Urgent.Text });
        Assert.Equal((Named(b, "Alarm"), Named(b, "OnAlarm"), FontWeight.Bold), Looks(b, Urgent.Text));
        Assert.NotEqual(Named(b, "Alarm"), Looks(b, "By the big pine").Ground);
        b.Main.Do("page2");
        await b.Until(() => Strip(b), "seen, but not dealt with");
        b.Main.Do("page1");
        b.Main.Do("call-hide", Bar(b));
        b.Main.Do("page2");
        await b.Until(() => !Strip(b), "hidden");
        b.Main.Do("page1");
        Assert.Contains(Chat(b).Conversations, c => c is { Name: "Marko", Urgent: false, Preview: "By the big pine" });
    }, WithAnaMarkoAndCrew, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task The_oldest_call_is_opened_first_and_the_strip_says_who(bool bubbles) => Run(async b =>
    {
        await Choose(b, "Ana");
        b.Board.Chats.Slots[3]!.Says(Urgent.Text);
        await b.Until(() => b.Shell.Assistance == "Marko needs assistance", "from Marko");
        b.Board.Groups.Says(Ridge, 13, 5, Urgent.Text);
        await b.Until(() => b.Shell.Assistance == "2 people need assistance", "and in the group");
        Assert.Equal("Marko, Ivana", b.Shell.AssistanceAbout);
        Assert.Contains(Chat(b).Conversations, c => c is { Name: "Ridge Crew", Urgent: true, Preview: Urgent.Text });
        b.Press(PhysicalKey.A);
        await b.Until(() => Chat(b).Title == "Marko" && b.Shell.Assistance == "Ivana needs assistance" && Strip(b), "the other one is left");
        Assert.StartsWith("Ridge Crew · ", b.Shell.AssistanceAbout);
        Assert.Equal((Named(b, "Alarm"), Named(b, "OnAlarm"), FontWeight.Bold), Looks(b, Urgent.Text));
        b.Press(PhysicalKey.A);
        await b.Until(() => Chat(b).Title == "Ridge Crew" && b.Shell.Assistance == "Marko needs assistance", "the first is not dealt with");
        b.Main.Do("call-answers", Bar(b));
        b.Main.Do("call-answer", Bar(b).Replies[0]);
        await Choose(b, "Marko");
        await b.Until(() => !Strip(b), "answered");
        b.Press(PhysicalKey.A);
        Assert.Equal("Marko", Chat(b).Title);
    }, WithAnaMarkoAndCrew, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Your_own_call_stands_out_but_has_no_strip(bool bubbles) => Run(async b =>
    {
        await Choose(b, "Ana");
        b.Board.Chats.Phase = MeshTrail.Core.Protocol.DeliveryPhase.Queued;
        await Write(b, "On my way");
        await Write(b, Urgent.Text);
        await b.Until(() => Chat(b).Lines.Count == 2, "written");
        Assert.Equal((Named(b, "Alarm"), Named(b, "OnAlarm"), FontWeight.Bold), Looks(b, Urgent.Text));
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.Typing, "not writing");
        await Choose(b, "Ridge Crew");
        await Write(b, Urgent.Text);
        await b.Until(() => Chat(b).Lines.Count == 1, "written to the group");
        Assert.Equal((Named(b, "Alarm"), Named(b, "OnAlarm"), FontWeight.Bold), Looks(b, Urgent.Text));
        Assert.False(Strip(b));
        Assert.DoesNotContain(Chat(b).Conversations, c => c.Urgent);
    }, WithAnaMarkoAndCrew, bubbles);

    [Fact]
    public Task A_call_nobody_saw_is_still_there_after_a_restart() => Run(async b =>
    {
        await b.Until(() => b.Shell.Page is MessagesPage { Title: "Ana" }, "the newest chat is open");
        Assert.True(Strip(b));
        b.Click("Open");
        await b.Until(() => Chat(b).Title == "Marko" && !Strip(b) && Bars(b).Length == 1, "opened");
    }, computer =>
    {
        WithAnaMarkoAndCrew(computer);
        computer.Board.Groups.Slots[1] = null;
        var now = DateTimeOffset.UtcNow;
        Chat Of(int slot, int unread, int minutes, string text) => new()
        {
            Peer = Convert.ToHexString(computer.Board.Chats.Slots[slot]!.Peer), Unread = unread, Since = now.AddDays(-1),
            Texts = [new() { Id = 1, Text = text, At = now.AddMinutes(-minutes) }],
        };
        computer.Chats.Save(new ChatBook { Chats = [Of(2, 0, 1, "Ten minutes out"), Of(3, 1, 20, Urgent.Text)], NextId = 10, CallsSince = now.AddHours(-1) });
    });

    [Fact]
    public Task The_warning_colours_can_be_read_in_both_looks() => Run(async b =>
    {
        await InChat(b);
        foreach (var bubbles in new[] { false, true })
            foreach (var light in new[] { false, true })
            {
                b.Computer.Light = light;
                await Show(b, bubbles);
                await b.Until(() => b.Window.ActualThemeVariant == (light ? ThemeVariant.Light : ThemeVariant.Dark), "the colours");
                var (ground, letters) = (Named(b, "Alarm"), Named(b, "OnAlarm"));
                Assert.True(ground.R > 2 * Math.Max(ground.G, ground.B), "red");
                Assert.InRange(Contrast(ground, letters), 4.5, 21);
            }

        static double Contrast(Color a, Color b)
        {
            static double Part(byte c) => c / 255.0 is var x && x <= 0.03928 ? x / 12.92 : Math.Pow((x + 0.055) / 1.055, 2.4);
            static double Light(Color c) => 0.2126 * Part(c.R) + 0.7152 * Part(c.G) + 0.0722 * Part(c.B);
            var (one, two) = (Light(a), Light(b));
            return (Math.Max(one, two) + 0.05) / (Math.Min(one, two) + 0.05);
        }
    }, WithAna);
}
