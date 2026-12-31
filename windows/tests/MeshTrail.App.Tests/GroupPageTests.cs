using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.VisualTree;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Protocol;
using MeshTrail.Core.Tests;
using Xunit;

namespace MeshTrail.App.Tests;

/// <summary>Groups in the real window.</summary>
public sealed partial class AppTests
{
    private const ulong Ridge = 0x51;

    private static void WithCrew(FakeComputer computer)
    {
        SetUp(computer);
        computer.Board.Groups.Add(1, Ridge, "Ridge Crew", ("Marko", 11), ("Ana", 12), ("Nina", FakeGroups.Own), ("Ivana", 13));
    }

    private static Task InCrew(Bench b) => b.Until(() => b.Shell.Page is MessagesPage { Title: "Ridge Crew" } p && p.Subtitle.EndsWith("and you"), "the group is listed");

    private static async Task Paste(Bench b, string text)
    {
        await b.Window.Clipboard!.SetTextAsync(text);
        b.Press(PhysicalKey.V, RawInputModifiers.Control);
    }

    [Fact]
    public Task A_group_message_says_how_many_have_it() => Run(async b =>
    {
        await InCrew(b);
        Assert.Contains("Group · Marko, Ana, Ivana and you", b.Text);
        await b.Until(() => b.Text.Contains("chats 0 of 8 · groups 1 of 4"), "the places");
        b.Board.Groups.Reached = (2, 0);
        await Write(b, "Lunch at the lake");
        await b.Until(() => b.Text.Contains("Sent to 2 of 3. Will retry."), "two have it");
        Assert.Equal("Send", Chat(b).SendLabel); // the next one does not wait
        b.Board.Groups.Reached = (3, 0);
        await b.Until(() => b.Text.Contains("Sent to all 3"), "all have it");
        b.Board.Groups.Reached = (0, 0);
        await Write(b, "Anyone up there?");
        await Write(b, "Turning back");
        // It says Sending… from the start, also before the device has it.
        await b.Until(() => b.Board.Groups.Sent.Count == 2 && b.Text.Contains("Sending…") && b.Text.Contains("Queued"), "the second waits");
        Assert.Equal("Queue", Chat(b).SendLabel);
        b.Click("Edit");
        await b.Until(() => b.Shell is { Typing: true, Page: MessagesPage { Editing: true } }, "it is changed");
        b.Type("Going home");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Text.Contains("Going home"), "changed");
        b.Click("Delete");
        b.Main.Do("delete-now");
        await b.Until(() => !b.Text.Contains("Going home"), "deleted");
        Assert.DoesNotContain("Delivered", b.Text);
        b.Board.Groups.Says(Ridge, 11, 5, "Behind the pine", missing: 2);
        await b.Until(() => b.Text.Contains("Behind the pine") && b.Text.Contains("2 earlier messages from this person didn't arrive."), "it came");
        Assert.Equal("from Marko", Chat(b).Cards[3].Context);
        Assert.Contains(b.Computer.Kept().Groups[0].Texts, t => t.Text == "Behind the pine");
    }, WithCrew);

    [Fact]
    public Task A_message_that_may_be_out_is_sent_again_or_deleted_by_the_person() => Run(async b =>
    {
        await InCrew(b);
        b.Board.Groups.SendStatus = GroupStatus.Uncertain;
        await Write(b, "Lunch at the lake");
        await b.Until(() => b.Text.Contains("Your device didn't confirm this message."), "not confirmed");
        Assert.Equal("Send", Chat(b).SendLabel);
        await Write(b, "Turning back");
        await b.Until(() => Chat(b).Lines.Count(l => l.CanAgain) == 2 && b.Text.Contains("Queued messages wait until you send or delete the ones your device didn't confirm."), "two are not");
        b.Board.Groups.SendStatus = GroupStatus.Ok;
        Assert.Equal("Queue", Chat(b).SendLabel);
        await Write(b, "Anyone up there?");
        await b.Until(() => b.Text.Contains("Queued"), "it waits");
        Assert.Empty(b.Board.Groups.Sent);
        b.Click("Send again");
        await b.Until(() => b.Text.Contains("Your device may already have it. The group could then get it twice."), "it warns");
        Assert.Empty(b.Board.Groups.Sent);
        b.Main.Do("again-now");
        await b.Until(() => b.Board.Groups.Sent.Count == 2, "both went");
        Assert.Equal(["Lunch at the lake", "Anyone up there?"], b.Board.Groups.Sent.Select(s => s.Text));
        b.Click("Delete");
        await b.Until(() => b.Text.Contains("Delete this message?"), "it asks");
        b.Main.Do("remove-now");
        await b.Until(() => !b.Text.Contains("Turning back"), "deleted");
        Assert.Equal(2, b.Computer.Kept().Groups[0].Texts.Count);
    }, WithCrew);

    [Theory, InlineData(false), InlineData(true)]
    public Task A_message_the_device_does_not_take_goes_later_or_is_tried_again_by_the_person(bool bubbles) => Run(async b =>
    {
        await InCrew(b);
        await b.Until(() => b.Text.Contains("Not sent. Your device didn't take it."), "one was given up");
        b.Board.Groups.SendStatus = GroupStatus.Stale;
        b.Click("Try again");
        await b.Until(() => b.Text.Contains("Queued. Your device can't take it yet. Will retry."), "it goes later");
        Assert.False(b.Shell.HasDialog); // nobody has it, so there is nothing to ask
        Assert.DoesNotContain("Try again", b.Window.GetVisualDescendants().OfType<Button>().Where(x => x.IsEffectivelyVisible).Select(x => x.Content));
        b.Click("Edit");
        await b.Until(() => b.Shell.Page is MessagesPage { Editing: true }, "it can still be changed");
    }, GivenUp, bubbles);

    [Fact]
    public Task Members_that_did_not_get_a_message_are_counted() => Run(async b =>
    {
        await InCrew(b);
        b.Board.Groups.Reached = (2, 1);
        await Write(b, "Lunch at the lake");
        await b.Until(() => b.Text.Contains("Sent to 2 of 3. 1 did not get it."), "one missed it");
        b.Board.Groups.Reached = (0, 3);
        await Write(b, "Turning back");
        await b.Until(() => Chat(b).Lines[^1].Status == "Failed sending.", "nobody got it");
    }, WithCrew);

    [Theory]
    [InlineData(1, 0, 1, 0, true, "Sent")]
    [InlineData(2, 0, 2, 0, true, "Sent to all 2")]
    [InlineData(2, 1, 2, 0, true, "Sent to all 2 · 1 member not connected yet")]
    [InlineData(1, 2, 1, 0, true, "Sent · 2 members not connected yet")]
    [InlineData(3, 1, 1, 0, false, "Sent to 1 of 3. Will retry. · 1 member not connected yet")]
    [InlineData(3, 1, 2, 1, true, "Sent to 2 of 3. 1 did not get it. · 1 member not connected yet")]
    [InlineData(2, 1, 0, 2, true, "Failed sending. · 1 member not connected yet")]
    [InlineData(2, 1, 0, 0, false, "Sending… · 1 member not connected yet")]
    public void Members_are_counted_as_on_the_phone(int total, int noPair, int reached, int failed, bool final, string words)
    {
        var t = new GroupText { Id = 1, Mine = true, Text = "Lunch at the lake", Total = total, NoPair = noPair, Reached = reached, Failed = failed, Final = final };
        Assert.Equal(words, Words.Group(new Group { Id = Ridge, Texts = [t] }, t, false));
    }

    [Theory, InlineData(false), InlineData(true)]
    public Task Need_assistance_goes_ahead_in_a_group_and_again_adds_nothing(bool bubbles) => Run(async b =>
    {
        await InCrew(b);
        b.Board.Groups.Recipients = (2, 1);
        b.Board.Groups.Reached = (0, 0);
        await Write(b, "Lunch at the lake");
        await b.Until(() => b.Board.Groups.Sent.Count == 1, "it is out");
        for (var i = 0; i < 10; i++) await Write(b, $"Stop {i}");
        await b.Until(() => Chat(b) is { CanSend: false, SendLabel: "Queue is full" }, "no place is left");
        b.Type("Need assistance");
        await b.Until(() => Chat(b) is { CanSend: true, SendLabel: "Send" }, "it may go all the same");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Board.Groups.Sent.Count == 2, "it goes at once");
        Assert.Equal("Need assistance", b.Board.Groups.Sent[1].Text);
        await Write(b, "Need assistance");
        await b.Until(() => Chat(b).Draft.Text == "", "taken");
        Assert.Single(Chat(b).Lines, l => l.Text == "Need assistance");
        b.Board.Groups.Reached = (2, 0);
        await b.Until(() => Chat(b).Lines.Single(l => l.Text == "Need assistance") is { Good: true, Status: "Sent to all 2 · 1 member not connected yet" }, "all it goes to have it");
        await b.Until(() => b.Text.Contains("Sent to all 2 · 1 member not connected yet"), "the window says so");
        await Write(b, "Need assistance");
        await b.Until(() => b.Board.Groups.Sent.Count(s => s.Text == "Need assistance") == 2, "a new one goes");
    }, WithCrew, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Messages_wait_behind_need_assistance_the_device_does_not_take_yet(bool bubbles) => Run(async b =>
    {
        await InCrew(b);
        b.Board.Groups.SendStatus = GroupStatus.Stale;
        await Write(b, "Need assistance");
        await b.Until(() => Chat(b).Lines is [.., { Status: "Queued. Your device can't take it yet. Will retry." }], "it goes later");
        b.Board.Groups.SendStatus = GroupStatus.Ok; // a place is free, and its next try is some seconds away
        await b.Until(() => Chat(b).SendLabel == "Queue", "the next one has to wait");
        await Write(b, "Turning back");
        await b.Until(() => Chat(b).Lines is [.., { Text: "Turning back", Status: "Queued" }], "it waits");
        await b.Until(() => b.Board.Groups.Sent.Count == 2, "both go");
        Assert.Equal(["Need assistance", "Turning back"], b.Board.Groups.Sent.Select(s => s.Text));
    }, WithCrew, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Messages_after_one_that_was_given_up_wait_for_the_person(bool bubbles) => Run(async b =>
    {
        const string Waits = "Queued messages wait until you try again or delete the one that wasn't sent.";
        await InCrew(b);
        await b.Until(() => b.Text.Contains(Waits), "it says why");
        Assert.Equal("Queue", Chat(b).SendLabel);
        await Write(b, "Turning back");
        await b.Until(() => Chat(b).Lines[^1] is { Text: "Turning back", Status: "Queued" }, "it waits");
        await Write(b, "Need assistance");
        await b.Until(() => b.Board.Groups.Sent.Count == 1, "this one does not");
        Assert.Equal("Need assistance", b.Board.Groups.Sent[0].Text);
        b.Click("Try again");
        await b.Until(() => b.Board.Groups.Sent.Count == 3, "the others follow");
        Assert.Equal(["Lunch at the lake", "Turning back"], b.Board.Groups.Sent.Skip(1).Select(s => s.Text));
        Assert.DoesNotContain(Waits, b.Text);
    }, GivenUp, bubbles);

    private static void GivenUp(FakeComputer computer)
    {
        WithCrew(computer);
        computer.Chats.Save(new ChatBook
        {
            NextId = 5,
            Groups = [new Group { Id = Ridge, Name = "Ridge Crew", Since = DateTimeOffset.UtcNow, Texts = [new GroupText
                { Id = 1, Mine = true, Text = "Lunch at the lake", At = DateTimeOffset.UtcNow, Final = true, Failure = GroupFailure.NotTaken }] }],
        });
    }

    [Fact]
    public Task An_invite_code_is_pasted_and_the_group_opens() => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("groups 0 of 4"), "no groups");
        b.Press(PhysicalKey.J);
        await b.Until(() => b.Shell is { Dialog: JoinGroupDialog, Typing: true }, "the code is asked");
        await Paste(b, "hello");
        await b.Until(() => b.Text.Contains("That isn't a MeshTrail invite code."), "not a code");
        b.Press(PhysicalKey.Enter);
        Assert.Empty(b.Board.Groups.Uploaded);
        b.Press(PhysicalKey.A, RawInputModifiers.Control);
        var code = GroupInvite.Text(FakeGroups.Invite(Ridge, "Ridge Crew", LocationRule.Preferred));
        await Paste(b, $"{code[..80]}\r\n{code[80..]}\r\n");
        await b.Until(() => b.Shell.Dialog is JoinGroupDialog { Name: "Ridge Crew", CanJoin: true }, "the code is read");
        Assert.Contains("you join without it", b.Text);
        b.Board.Groups.JoinSteps.Enqueue(JoinStep.Waiting);
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Text.Contains("Looking for the group administrator's device."), "it joins");
        b.Board.Groups.JoinSteps.Enqueue(JoinStep.ReviewCode);
        await b.Until(() => b.Text.Contains("The devices are checking each other."), "it goes on");
        b.Board.Groups.JoinSteps.Enqueue(JoinStep.Joined);
        await b.Until(() => b.Shell is { Dialog: null, Page: MessagesPage { Title: "Ridge Crew" } }, "the group opens by itself");
        Assert.DoesNotContain(code[30..60], b.Log.Text);
        Assert.DoesNotContain("Ridge", b.Log.Text);
    }, SetUp);

    [Fact]
    public Task A_group_that_requires_locations_cannot_be_joined_here() => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("groups 0 of 4"), "no groups");
        b.Click("Join group");
        await b.Until(() => b.Shell.Typing, "the code is asked");
        await Paste(b, GroupInvite.Text(FakeGroups.Invite(Ridge, "Ridge Crew", LocationRule.Required)));
        await b.Until(() => b.Text.Contains("This group requires location sharing"), "it says why");
        b.Press(PhysicalKey.Enter);
        Assert.Empty(b.Board.Groups.Uploaded);
        b.Press(PhysicalKey.Escape);
        await b.Until(() => b.Shell.Dialog is null, "closed");
    }, SetUp);

    [Fact]
    public Task A_group_is_created_and_shared() => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("groups 0 of 4"), "no groups");
        b.Press(PhysicalKey.G);
        await b.Until(() => b.Shell is { Dialog: CreateGroupDialog, Typing: true }, "the name is asked");
        b.Press(PhysicalKey.Enter);
        Assert.Equal("Enter a name for the group.", b.Shell.Notice);
        b.Type("Lake Weekend");
        b.Click("Off");
        b.Click("Create group");
        b.Main.Do("create-now"); // a second click makes no second group
        await b.Until(() => b.Shell is { Dialog: null, Page: MessagesPage { Title: "Lake Weekend" } }, "it opens");
        Assert.Equal((LocationRule.Off, 1), (b.Board.Groups.Slots[0]!.Rule, b.Board.Groups.Slots.Count(s => s is not null)));
        Assert.Contains("Nobody else is here yet.", b.Text);
        b.Click("Group options");
        await b.Until(() => b.Text.Contains("Members (1 of 6)"), "the options");
        b.Board.Groups.Side = JoinSide.Admin;
        b.Board.Groups.JoinSteps.Enqueue(JoinStep.Joined); // still about someone before
        b.Click("Invite someone");
        await b.Until(() => b.Text.Contains("Works once, while your device stays on. 2:5"), "the invitation");
        await Task.Delay(50);
        Assert.DoesNotContain("The new member was added", b.Text);
        b.Click("Copy code");
        await b.Until(() => b.Text.Length > 0 && b.Shell.Dialog is InviteDialog { Copied: true }, "copied");
        Assert.Equal("Lake Weekend", GroupInvite.Decode(GroupInvite.Bytes((await b.Window.Clipboard!.TryGetTextAsync())!)!)!.Label);
        b.Board.Groups.JoinSteps.Enqueue(JoinStep.Waiting);
        await b.Until(() => b.Text.Contains("Waiting for the person joining."), "someone comes");
        b.Board.Groups.JoinSteps.Enqueue(JoinStep.Joined);
        await b.Until(() => b.Text.Contains("The new member was added to the group."), "added");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => b.Shell.Dialog is null, "closed");
    }, SetUp);

    [Fact]
    public Task Leaving_and_clearing_ask_first_and_keep_the_messages() => Run(async b =>
    {
        await InCrew(b);
        await Write(b, "Bye all");
        await b.Until(() => b.Text.Contains("Sent to all 3"), "sent");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.Typing, "not writing");
        async Task Choose(string button, string question, string action)
        {
            b.Press(PhysicalKey.O);
            await b.Until(() => b.Shell.Dialog is GroupOptionsDialog, "the options");
            await b.Until(() => b.Window.GetVisualDescendants().OfType<Button>().Any(x => x.IsEffectivelyVisible && x.Content as string == button), button);
            b.Click(button);
            await b.Until(() => b.Text.Contains(question), "it asks");
            b.Main.Do(action);
        }
        await Choose("Leave group", "Leave Ridge Crew?", "leave-now");
        await b.Until(() => b.Text.Contains("You are leaving this group.") && !Chat(b).CanSend, "leaving");
        await Choose("Stop using it now", "Stop using Ridge Crew now?", "stop-now");
        await b.Until(() => b.Text.Contains("You are no longer in this group."), "out");
        await Choose("Clear", "Clear Ridge Crew?", "clear-now");
        await b.Until(() => b.Text.Contains("groups 0 of 4") && b.Text.Contains("Bye all"), "the place is free, the messages stay");
        await Choose("Delete messages", "Delete the messages of Ridge Crew?", "delete-chat-now");
        await b.Until(() => b.Text.Contains("No chats yet"), "gone");
        Assert.Empty(b.Computer.Kept().Groups);
    }, WithCrew);

    [Fact]
    public Task A_join_goes_on_behind_a_closed_box_and_does_not_move_someone_who_writes() => Run(async b =>
    {
        await InChat(b);
        b.Press(PhysicalKey.J);
        await b.Until(() => b.Shell.Typing, "the code is asked");
        await Paste(b, GroupInvite.Text(FakeGroups.Invite(Ridge, "Ridge Crew", LocationRule.Off)));
        await b.Until(() => b.Shell.Dialog is JoinGroupDialog { CanJoin: true }, "read");
        b.Board.Groups.JoinSteps.Enqueue(JoinStep.Waiting);
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Text.Contains("Looking for the group administrator's device."), "it joins");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => b.Shell is { Dialog: null, Typing: false }, "closed");
        b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "writing to Ana");
        b.Type("See you");
        b.Board.Groups.JoinSteps.Enqueue(JoinStep.Joined);
        await b.Until(() => b.Text.Contains("Your device is now in Ridge Crew."), "it is said");
        Assert.Equal(("Ana", "See you"), (Chat(b).Title, Chat(b).Draft.Text));
    }, WithAna);

    private static bool HasBox(Bench b)
    {
        b.Window.UpdateLayout();
        var box = b.Window.GetVisualDescendants().OfType<TextBox>().Any(x => x.Name == "Write" && x.IsEffectivelyVisible);
        // The counter and Send come and go with it.
        Assert.Equal(box, b.Text.Contains(" of 80") || b.Text.Contains(" of 86"));
        Assert.Equal(box, b.Window.GetVisualDescendants().OfType<Button>().Any(x => x.Tag as string == "send" && x.IsEffectivelyVisible));
        Assert.Equal(box, b.Shell.Typing ? b.Shell.Keys.Any(k => k.Does is "send" or "queue") : b.Shell.Keys.Contains(new("m", "write")));
        return box;
    }

    public enum Closed { Ended, Gone, Leaving }

    private static void Close(Bench b, Closed how)
    {
        var held = b.Board.Groups.Slots[1]!;
        if (how == Closed.Ended) (held.State, held.Version) = (RosterState.Ended, held.Version + 1);
        if (how == Closed.Gone) b.Board.Groups.Slots[1] = null;
        else held.Sign();
        if (how == Closed.Leaving) { b.Main.Do("options"); b.Main.Do("leave"); b.Main.Do("leave-now"); }
    }

    [Theory]
    [InlineData(Closed.Ended, false), InlineData(Closed.Ended, true)]
    [InlineData(Closed.Gone, false), InlineData(Closed.Gone, true)]
    [InlineData(Closed.Leaving, false), InlineData(Closed.Leaving, true)]
    public Task A_closed_group_has_no_message_box_and_a_half_typed_text_goes_nowhere(Closed how, bool bubbles) => Run(async b =>
    {
        await b.Until(() => Chat(b).Conversations.Count == 2, "the chat and the group are listed");
        b.Main.Do("choose", Chat(b).Conversations.First(c => c.Name == "Ridge Crew"));
        await InCrew(b);
        await Write(b, "Lunch at the lake");
        await b.Until(() => b.Text.Contains("Sent to all 3"), "sent");
        b.Type("See you at");
        await b.Until(() => Chat(b).Draft.Text == "See you at", "half typed");
        Assert.True(HasBox(b));
        Close(b, how);
        await b.Until(() => !Chat(b).CanWrite && !b.Shell.HasDialog && !b.Shell.Typing, "closed");
        // The rest of the message: every one of these is a shortcut.
        if (how != Closed.Leaving)
        {
            foreach (var key in new[] { PhysicalKey.A, PhysicalKey.N, PhysicalKey.E, PhysicalKey.T, PhysicalKey.O, PhysicalKey.Digit2, PhysicalKey.M }) b.Press(key);
            b.Press(PhysicalKey.Enter);
            Assert.Equal((null, "Messages", false), (b.Shell.Dialog, b.Shell.PageName, b.Shell.Light));
        }
        Assert.False(HasBox(b));
        Assert.Contains(how switch
        {
            Closed.Ended => "This group has ended. You can still read its messages.",
            Closed.Gone => "You are no longer in this group. You can still read its messages.",
            _ => "You are leaving this group.",
        }, b.Text);
        Assert.Contains("Lunch at the lake", b.Text);
        b.Main.Do("send");
        b.Main.Do("choose", Chat(b).Conversations.First(c => c.Name == "Ana"));
        await b.Until(() => Chat(b).Title == "Ana" && b.Text.Contains("0 of 86"), "the other chat");
        Assert.Equal("", Chat(b).Draft.Text);
        Assert.Equal("", b.Window.GetVisualDescendants().OfType<TextBox>().Single(x => x.Name == "Write" && x.IsEffectivelyVisible).Text ?? "");
        Assert.Single(b.Board.Groups.Sent);
        Assert.Empty(b.Board.Chats.Sent);
        await Task.Delay(1600);
        b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "shortcuts work again");
        Assert.DoesNotContain(b.Computer.Kept().Groups.SelectMany(g => g.Texts), t => t.Text.StartsWith("See you"));
    }, computer =>
    {
        WithCrew(computer);
        computer.Board.Chats.Add(2, "Ana", 40);
    }, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Changing_a_queued_message_stops_when_the_group_ends(bool bubbles) => Run(async b =>
    {
        await InCrew(b);
        b.Board.Groups.Reached = (0, 0);
        await Write(b, "Turning back");
        await Write(b, "Home by six");
        await b.Until(() => Chat(b).Lines is [_, { CanEdit: true }], "one waits");
        b.Click("Edit");
        await b.Until(() => b.Shell.Typing && Chat(b).Editing, "it is changed");
        b.Type("Home by nine");
        Close(b, Closed.Ended);
        await b.Until(() => !Chat(b).CanWrite && !b.Shell.Typing, "ended");
        Assert.False(HasBox(b));
        Assert.Contains("This group has ended.", b.Text);
        Assert.Equal((false, "Home by six", false), (Chat(b).Editing, Chat(b).Lines[1].Text, Chat(b).Lines[1].CanEdit));
        Assert.Single(b.Board.Groups.Sent);
    }, WithCrew, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task A_full_queue_keeps_the_message_box(bool bubbles) => Run(async b =>
    {
        await InCrew(b);
        b.Board.Groups.Reached = (0, 0);
        for (var i = 0; i < 11; i++) await Write(b, $"Stop {i}");
        await b.Until(() => Chat(b) is { CanSend: false, CanWrite: true, SendLabel: "Queue is full" }, "no place is left");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.Typing, "not writing");
        Assert.True(HasBox(b));
    }, WithCrew, bubbles);
}
