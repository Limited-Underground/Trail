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

/// <summary>An open call stands on top of its chat until it is answered or hidden on this computer.</summary>
public sealed partial class AppTests
{
    private static CallBar[] Bars(Bench b) => [.. Chat(b).Calls];
    private static CallBar Bar(Bench b) => Assert.Single(Chat(b).Calls);

    /// <summary>The colour of the bar on the screen.</summary>
    private static Color Ground(Bench b, CallBar bar)
    {
        b.Window.UpdateLayout();
        return Of(b.Window.GetVisualDescendants().OfType<Border>().Single(x => x.IsEffectivelyVisible && x.Classes.Contains("call") && x.DataContext == bar).Background);
    }

    private static async Task Calling(Bench b, string chat)
    {
        await Choose(b, chat);
        if (chat == "Marko") b.Board.Chats.Slots[3]!.Says(Urgent.Text);
        else b.Board.Groups.Says(Ridge, 11, 5, Urgent.Text);
        await b.Until(() => Bars(b).Length == 1, "the call stands on top");
        await b.Until(() => Bar(b).CanSend, "ready");
    }

    [Theory, InlineData("Marko", false), InlineData("Marko", true), InlineData("Ridge Crew", false), InlineData("Ridge Crew", true)]
    public Task A_call_stays_on_top_of_its_chat_until_it_is_answered_or_hidden(string chat, bool bubbles) => Run(async b =>
    {
        await Calling(b, chat);
        Assert.Equal("Marko needs assistance", Bar(b).Title);
        Assert.Equal(Named(b, "Alarm"), Ground(b, Bar(b)));
        Assert.False(Strip(b)); // it is on the screen already
        Assert.Contains(Chat(b).Conversations, c => c.Name == chat && c is { Urgent: true, Unread: 0 });
        await SameInBoth(b, "a call");
        await Show(b, bubbles);
        b.Click("Answer");
        await b.Until(() => Bar(b).Answers, "the answers");
        await SameInBoth(b, "the answers");
        await Show(b, bubbles);
        b.Click("Where are you?");
        await b.Until(() => Said(b) is ["Where are you?"] && !Bar(b).Answers, "asked");
        Assert.Equal((false, true), (Bar(b).Calm, Bar(b).About.EndsWith("You: Where are you?"))); // nobody is on the way yet
        b.Click("Answer");
        b.Click("On my way");
        await b.Until(() => Bar(b) is { Calm: true, Title: "You're on the way" }, "calm here");
        Assert.Equal(Named(b, "Chosen"), Ground(b, Bar(b)));
        Assert.DoesNotContain(Chat(b).Conversations, c => c.Urgent);
        b.Click("Hide");
        await b.Until(() => Bars(b).Length == 0, "hidden");
        Assert.Equal(["Where are you?", "On my way"], Said(b)); // hiding tells nobody
        await b.Until(() => b.Computer.Kept().Chats.SelectMany(c => c.Texts).Cast<ICallText>().Concat(b.Computer.Kept().Groups.SelectMany(g => g.Texts))
            .Single(t => Urgent.Is(t.Text)).Hidden, "and that is saved");
    }, WithAnaMarkoAndCrew, bubbles);

    [Fact]
    public Task Words_of_the_others_and_typed_ones_leave_it_red() => Run(async b =>
    {
        await Calling(b, "Ridge Crew");
        b.Board.Groups.Says(Ridge, 12, 6, Calls.OnMyWay);
        await b.Until(() => Bar(b).About.EndsWith("Ana: On my way"), "somebody else goes");
        Assert.False(Bar(b).Calm);
        await Write(b, Calls.OnMyWay);
        await b.Until(() => Said(b).Length == 1, "typed");
        Assert.False(Bar(b).Calm);
        Assert.False(Bar(b).CanHide); // first the answers
        b.Board.Groups.Says(Ridge, 11, 6, Calls.Ok);
        await b.Until(() => Bar(b).About.EndsWith("Marko: I'm OK"), "the caller's own words");
        Assert.Equal((false, true), (Bar(b).Calm, Bar(b).CanHide));
        Assert.Equal(Named(b, "Alarm"), Ground(b, Bar(b)));
    }, WithAnaMarkoAndCrew);

    [Theory, InlineData("Marko", "I'm OK now", Calls.Ok), InlineData("Ridge Crew", "Sent by mistake", Calls.Mistake)]
    public Task Your_own_call_stays_until_you_say_that_you_are_ok(string chat, string button, string text) => Run(async b =>
    {
        await Choose(b, chat);
        await Write(b, Urgent.Text);
        await b.Until(() => Bars(b) is [{ Own: true, Title: "You asked for assistance" }], "your own call");
        Assert.EndsWith("No answer yet", Bar(b).About);
        if (chat == "Marko") b.Board.Chats.Slots[3]!.Says(Calls.OnMyWay);
        else b.Board.Groups.Says(Ridge, 11, 5, Calls.OnMyWay);
        await b.Until(() => Bar(b).About.EndsWith("Marko: On my way"), "an answer");
        Assert.False(Bar(b).CanHide);
        await SameInBoth(b, "your own call");
        b.Click(button);
        await b.Until(() => Bars(b).Length == 0, "done");
        Assert.Equal([Urgent.Text, text], Said(b));
    }, WithAnaMarkoAndCrew);

    [Theory, InlineData(false), InlineData(true)]
    public Task Three_people_share_one_bar(bool bubbles) => Run(async b =>
    {
        await Choose(b, "Ridge Crew");
        foreach (var who in new byte[] { 11, 12 }) b.Board.Groups.Says(Ridge, who, 5, Urgent.Text);
        await b.Until(() => Bars(b).Length == 2, "two stand by themselves");
        b.Board.Groups.Says(Ridge, 13, 5, Urgent.Text);
        await b.Until(() => Bars(b) is [{ Many: true }], "three in one");
        Assert.Equal("3 people need assistance", Bar(b).Title);
        Assert.StartsWith("Marko, Ana, Ivana.", Bar(b).About);
        b.Click("Show all");
        await b.Until(() => Bars(b).Length == 4, "each of them");
        b.Main.Do("call-answers", Bars(b)[2]);
        await b.Until(() => Bars(b)[2].Answers, "her answers");
        b.Main.Do("call-answer", Bars(b)[2].Replies[1]);
        await b.Until(() => Bars(b) is [_, { Title: "Marko needs assistance" }, { Title: "Ivana needs assistance" }, { Title: "You said help is on the way", Calm: true }],
            "the red ones first");
        Assert.Contains("Ana asked", Bars(b)[3].About);
        b.Click("Show fewer");
        await b.Until(() => Bars(b) is [{ Many: true, Calm: false }], "one again");
    }, WithAnaMarkoAndCrew, bubbles);

    [Fact]
    public Task An_answer_goes_also_with_a_full_queue_and_before_it() => Run(async b =>
    {
        b.Board.Chats.Phase = DeliveryPhase.Queued;
        await Calling(b, "Marko");
        for (var i = 0; i < 12; i++) b.Main.Do("quick", Ready(b, "Stopping here").DataContext);
        await b.Until(() => !Ready(b, "Stopping here").IsEffectivelyEnabled, "the queue is full");
        Assert.True(Ready(b, "On my way").IsEffectivelyEnabled);
        Assert.True(Ready(b, "I'm OK").IsEffectivelyEnabled);
        b.Click("Answer");
        await b.Until(() => Bar(b).Answers, "the answers");
        b.Click("Help is on the way");
        await b.Until(() => Bar(b).Calm, "answered");
        b.Board.Chats.Phase = DeliveryPhase.Collected;
        b.Clock.Jump(61);
        await b.Until(() => b.Board.Chats.Sent.Select(s => s.Text).Distinct().Count() > 1, "the next one went");
        Assert.Equal(["Stopping here", "Help is on the way"], b.Board.Chats.Sent.Select(s => s.Text).Distinct().Take(2));
        Assert.Single(b.Board.Chats.Sent.Where(s => s.Text == "Stopping here").Select(s => s.Id).Distinct());
    }, WithAnaMarkoAndCrew);

    [Theory, InlineData(false), InlineData(true)]
    public Task In_the_smallest_window_the_messages_stay_in_view(bool bubbles) => Run(async b =>
    {
        (b.Window.Width, b.Window.Height) = (b.Window.MinWidth, b.Window.MinHeight);
        await Calling(b, "Ridge Crew");
        b.Board.Groups.Says(Ridge, 12, 5, Urgent.Text);
        await b.Until(() => Bars(b).Length == 2, "two calls");
        b.Main.Do("call-answers", Bars(b)[0]);
        await b.Until(() => Bars(b)[0].Answers, "the answers");
        b.Window.UpdateLayout();
        var scroll = b.Window.GetVisualDescendants().OfType<ScrollViewer>().Single(x => x.Name == "Scroll" && x.IsEffectivelyVisible);
        Assert.True(scroll.Bounds.Height >= 60, $"{scroll.Bounds.Height}");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !Bars(b)[0].Answers, "closed again");
    }, WithAnaMarkoAndCrew, bubbles);

    [Fact]
    public Task A_chat_that_is_only_for_reading_can_only_hide_it() => Run(async b =>
    {
        await b.Until(() => b.Shell.Page is MessagesPage { Title: "Marko", CanWrite: false } p && p.Calls.Count == 2, "the chat your device no longer has");
        Assert.All(Bars(b), bar => Assert.Equal((false, false, true), (bar.CanAnswer, bar.CanClose, bar.CanHide)));
        foreach (var bar in Bars(b)) b.Main.Do("call-hide", bar);
        await b.Until(() => Bars(b).Length == 0, "hidden");
    }, computer =>
    {
        WithAna(computer);
        var now = DateTimeOffset.UtcNow;
        computer.Chats.Save(new ChatBook
        {
            CallsSince = now.AddDays(-1), NextId = 10,
            Chats = [new Chat { Peer = Convert.ToHexString(FakeChats.Someone("Marko", 90).Peer), Since = now.AddDays(-1), State = ChatState.Empty,
                Texts = [new() { Id = 1, Text = Urgent.Text, At = now.AddMinutes(-1) }, new() { Id = 2, Mine = true, Text = Urgent.Text, At = now, Phase = DeliveryPhase.Collected }] }],
        });
    });
}
