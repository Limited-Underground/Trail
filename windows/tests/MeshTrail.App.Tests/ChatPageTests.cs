using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.VisualTree;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;
using MeshTrail.Core.Tests;
using Xunit;

namespace MeshTrail.App.Tests;

/// <summary>Private chats and contacts in the real window.</summary>
public sealed partial class AppTests
{
    private static readonly string AnasKey = Convert.ToHexString(FakeChats.Someone("", 40).Peer);

    private static void WithAna(FakeComputer computer)
    {
        SetUp(computer);
        computer.Board.Chats.Add(2, "Ana", 40);
    }

    private static MessagesPage Chat(Bench b) => Assert.IsType<MessagesPage>(b.Shell.Page);

    private static async Task InChat(Bench b)
    {
        await b.Until(() => b.Shell.Page is MessagesPage { Title: "Ana" }, "the chat is listed");
        Assert.False(b.Shell.Typing);
    }

    private static async Task Write(Bench b, string text)
    {
        if (!b.Shell.Typing) b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "the message box has the keyboard");
        b.Type(text);
        b.Press(PhysicalKey.Enter);
    }

    [Theory, InlineData(false), InlineData(true)]
    public Task A_message_is_written_and_queued_with_the_keyboard(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        b.Board.Chats.Phase = DeliveryPhase.Queued;
        await Write(b, "On my way");
        await b.Until(() => b.Board.Chats.Sent.Count == 1 && b.Text.Contains("Sending…"), "it is on its way");
        Assert.Equal(("", "Queue", true), (Chat(b).Draft.Text, Chat(b).SendLabel, b.Shell.Typing)); // the next one can be typed at once
        b.Type("m2é");
        await b.Until(() => b.Text.Contains("4 of 86"), "the counter follows");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Text.Contains("Queued"), "it waits");
        Assert.Single(b.Board.Chats.Sent);
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.Typing, "letters are shortcuts again");
        b.Board.Chats.Phase = DeliveryPhase.Collected;
        await b.Until(() => Chat(b).Lines.All(l => l.Good) && b.Board.Chats.Sent.Count == 2, "both arrive");
        Assert.Equal("Send", Chat(b).SendLabel);
        Assert.Equal(2, b.Computer.Kept().Chats.Single().Texts.Count);
        Assert.DoesNotContain("On my way", b.Log.Text);
    }, WithAna, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task A_queued_message_can_be_changed_and_deleted(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        b.Board.Chats.Phase = DeliveryPhase.Queued;
        await Write(b, "one");
        await Write(b, "two");
        await Write(b, "three");
        await b.Until(() => Chat(b).Lines.Count(l => l.CanEdit) == 2, "two wait");
        b.Type("a draft");
        b.Click("Edit");
        await b.Until(() => b.Text.Contains("Edit queued message") && b.Shell.Typing && Chat(b).Draft.Text == "two", "the box has the queued message");
        b.Type("second"); // all of it is selected
        b.Press(PhysicalKey.Enter);
        await b.Until(() => !Chat(b).Editing, "it is changed");
        Assert.Equal(["one", "second", "three", "a draft"], [.. Chat(b).Lines.Select(l => l.Text), Chat(b).Draft.Text]);
        b.Main.Do("edit", Chat(b).Lines[2]);
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !Chat(b).Editing, "left as it was");
        b.Main.Do("delete", Chat(b).Lines[2]);
        await b.Until(() => b.Text.Contains("It hasn't been sent."), "it asks");
        b.Press(PhysicalKey.Enter); // the keyboard is on Keep
        Assert.Equal(3, Chat(b).Lines.Count);
        b.Main.Do("delete", Chat(b).Lines[2]);
        await b.Until(() => b.Text.Contains("Delete this message?"), "it asks again");
        b.Click(b.Window.GetVisualDescendants().OfType<Button>().Single(x => x.Tag as string == "delete-now"));
        await b.Until(() => b.Shell.Dialog is null && Chat(b).Lines.Count == 2, "it is gone");
        b.Board.Chats.Phase = DeliveryPhase.Collected;
        await b.Until(() => b.Board.Chats.Sent.Count == 2, "the rest goes");
        Assert.Equal("second", b.Board.Chats.Sent[1].Text);
    }, WithAna, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Need_assistance_goes_ahead_in_a_chat_and_again_adds_nothing(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        b.Board.Chats.Phase = DeliveryPhase.Queued;
        await Write(b, "On my way");
        await b.Until(() => b.Board.Chats.Sent.Count == 1, "it is out");
        for (var i = 0; i < 10; i++) await Write(b, $"Stop {i}");
        await b.Until(() => Chat(b) is { CanSend: false, SendLabel: "Queue is full" }, "no place is left");
        b.Type("Need assistance");
        await b.Until(() => Chat(b) is { CanSend: true, SendLabel: "Send" }, "it may go all the same");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Board.Chats.Sent.Count == 2 && Chat(b).Cards[2].Value == "10 of 10", "it goes at once");
        Assert.Equal(("Need assistance", "Sending…", "Queued"), (b.Board.Chats.Sent[1].Text, Chat(b).Lines[^1].Status, Chat(b).Lines[0].Status));
        Assert.False(Chat(b).Lines[0].CanEdit); // the device already had it
        await Write(b, "Need assistance");
        await b.Until(() => Chat(b).Draft.Text == "", "taken");
        Assert.Single(Chat(b).Lines, l => l.Text == "Need assistance");
        b.Board.Chats.Phase = DeliveryPhase.Collected;
        await b.Until(() => Chat(b).Lines.All(l => l.Good), "all arrive");
        await Write(b, "Need assistance");
        await b.Until(() => Chat(b).Lines.Count(l => l.Text == "Need assistance") == 2, "a new one goes");
    }, WithAna, bubbles);

    [Fact]
    public Task Messages_that_come_in_are_new_until_the_person_sees_them() => Run(async b =>
    {
        await InChat(b);
        b.Press(PhysicalKey.Digit2);
        b.Board.Chats.Slots[2]!.Says("Ten minutes out.");
        await b.Until(() => b.Board.Chats.Collected.Count == 1, "it arrives");
        await Task.Delay(50);
        Assert.Equal(1, b.Computer.Kept().Chats.Single().Unread);
        b.Press(PhysicalKey.Digit1);
        await b.Until(() => b.Text.Contains("Ten minutes out.") && !Chat(b).Conversations[0].HasUnread, "seen");
        b.Main.SetInFront(false);
        b.Board.Chats.Slots[2]!.Says("Here.");
        await b.Until(() => b.Text.Contains("1 new"), "the window is behind another");
        b.Main.SetInFront(true);
        await b.Until(() => !b.Text.Contains("1 new"), "seen");
    }, WithAna);

    [Fact]
    public Task A_chat_starts_with_a_code_from_this_side() => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("chats 0 of 8") && b.Text.Contains("No chats yet"), "no chats");
        b.Board.Chats.ReviewBusy = int.MaxValue;
        b.Press(PhysicalKey.N);
        await b.Until(() => b.Board.Chats.Begun is not null, "the device looks");
        var shown = Assert.IsType<YourCodeDialog>(b.Shell.Dialog).Code;
        Assert.Equal((true, int.Parse(shown.Replace(" ", ""))), b.Board.Chats.Begun);
        b.Press(PhysicalKey.Escape);
        await b.Until(() => b.Board.Chats.Declined == 1, "the device is told to stop");
        Assert.Equal((null, ""), (b.Shell.Dialog, b.Shell.Notice));
        b.Board.Chats.ReviewBusy = 3;
        b.Click("Start a chat");
        await b.Until(() => b.Shell.Page is MessagesPage { Title: "Ana" } && b.Shell.Dialog is null, "the chat opens by itself");
        Assert.DoesNotContain(shown.Replace(" ", ""), b.Log.Text);
    }, SetUp);

    [Fact]
    public Task A_chat_starts_with_the_code_of_the_other_side() => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("chats 0 of 8"), "no chats");
        b.Press(PhysicalKey.E);
        await b.Until(() => b.Shell is { Dialog: EnterCodeDialog, Typing: true }, "the code is asked");
        b.Type("4829");
        b.Press(PhysicalKey.Enter);
        Assert.Equal(("The code is six digits.", null), (b.Shell.Notice, b.Board.Chats.Begun));
        b.Board.Chats.ReviewStatus = DirectStatus.WrongCode;
        b.Type("13");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Shell.Notice.StartsWith("The codes didn't match."), "a wrong code is said");
        Assert.Equal(((false, 482913), null), (b.Board.Chats.Begun!.Value, b.Shell.Dialog));
        b.Board.Chats.ReviewStatus = DirectStatus.Ok;
        b.Click("Enter code");
        await b.Until(() => b.Shell.Typing, "the code is asked again");
        b.Type("482 913");
        b.Click("Connect");
        await b.Until(() => b.Shell.Page is MessagesPage { Title: "Ana" } && b.Shell.Dialog is null, "the chat opens");
    }, SetUp);

    /// <summary>The device can have the chat before it has the other person's name.</summary>
    [Theory, InlineData(false), InlineData(true)]
    public Task The_heading_of_a_chat_by_code_follows_the_name_that_comes_later(bool bubbles) => Run(async b =>
    {
        await b.Until(() => b.Text.Contains("chats 0 of 8"), "no chats");
        b.Board.Chats.Other.Name = "";
        b.Click("Start a chat");
        await b.Until(() => b.Shell.Dialog is null && Chat(b).Title.StartsWith("Chat with "), "it opens without a name");
        b.Board.Chats.Other.Name = "Megan";
        await b.Until(() => Chat(b).Conversations[0].Name == "Megan", "the name is in the list");
        b.Window.UpdateLayout();
        var shown = b.Window.GetVisualDescendants().OfType<TextBlock>().Where(t => t.IsEffectivelyVisible && t.Text == "Megan").ToList();
        Assert.Equal(2, shown.Count); // in the list and over the messages
        Assert.DoesNotContain("Chat with ", b.Text);
    }, SetUp, bubbles);

    [Fact]
    public Task Contacts_can_be_named_blocked_and_removed() => Run(async b =>
    {
        await InChat(b);
        b.Press(PhysicalKey.Digit2);
        await b.Until(() => b.Shell.Page is ContactsPage { Name: "Ana", CanOpen: true }, "Ana is a contact");
        b.Press(PhysicalKey.K);
        await b.Until(() => b.Shell is { Dialog: NicknameDialog, Typing: true }, "the nickname is asked");
        b.Type("Ana from camp");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Text.Contains("Ana from camp") && b.Shell.Dialog is null, "it is shown");
        b.Press(PhysicalKey.Enter);
        await b.Until(() => b.Shell.Page is MessagesPage { Title: "Ana from camp" }, "Enter opens the chat");
        b.Press(PhysicalKey.Digit2);
        b.Click("Remove");
        Assert.Equal("End the chat with this device first.", b.Shell.Notice);
        b.Click("Block");
        await b.Until(() => b.Text.Contains("Block Ana from camp's device?"), "it asks");
        b.Main.Do("block-now");
        await b.Until(() => b.Shell.Page is ContactsPage { Blocked: true, CanOpen: false }, "blocked");
        Assert.Null(b.Board.Chats.Slots[2]);
        b.Click("Unblock");
        await b.Until(() => b.Shell.Page is ContactsPage { Blocked: false }, "unblocked");
        b.Click("Remove");
        b.Main.Do("remove-now");
        await b.Until(() => b.Text.Contains("No contacts yet."), "removed");
        Assert.Equal((1, 0), (b.Board.Chats.Forgotten.Count, b.Computer.Kept().Contacts.Count));
    }, WithAna);

    [Fact]
    public Task Ending_a_chat_asks_first() => Run(async b =>
    {
        await InChat(b);
        b.Press(PhysicalKey.O);
        await b.Until(() => b.Shell.Dialog is OptionsDialog, "the options");
        b.Click("End chat");
        await b.Until(() => b.Text.Contains("End this chat?"), "it asks");
        b.Main.Do("end-now");
        await b.Until(() => b.Text.Contains("No chats yet") && b.Shell.Dialog is null, "ended");
        Assert.Single(b.Computer.Kept().Contacts);
    }, WithAna);

    [Theory, InlineData(false), InlineData(true)]
    public Task Up_and_down_choose_a_chat_and_each_keeps_its_draft(bool bubbles) => Run(async b =>
    {
        await b.Until(() => b.Shell.Page is MessagesPage { Conversations.Count: 2 }, "two chats");
        var first = Chat(b).Title;
        b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "writing");
        b.Type("for the first");
        b.Press(PhysicalKey.Escape);
        await b.Until(() => !b.Shell.Typing, "not writing");
        b.Press(PhysicalKey.ArrowDown);
        Assert.NotEqual(first, Chat(b).Title);
        Assert.Equal("", Chat(b).Draft.Text);
        b.Press(PhysicalKey.ArrowDown);
        Assert.NotEqual(first, Chat(b).Title);
        b.Click(b.Window.GetVisualDescendants().OfType<Button>().First(x => x.Tag as string == "choose"));
        Assert.Equal((first, "for the first"), (Chat(b).Title, Chat(b).Draft.Text));
    }, computer =>
    {
        WithAna(computer);
        computer.Board.Chats.Add(5, "Marko", 90);
    }, bubbles);

    [Theory]
    [InlineData(ChatState.Ending, false), InlineData(ChatState.Ending, true)]
    [InlineData(ChatState.Empty, false), InlineData(ChatState.Empty, true)]
    public Task A_closed_chat_has_no_message_box_and_a_half_typed_text_goes_nowhere(ChatState how, bool bubbles) => Run(async b =>
    {
        await b.Until(() => Chat(b).Conversations.Count == 2, "two chats");
        b.Main.Do("choose", Chat(b).Conversations.First(c => c.Name == "Ana"));
        await InChat(b);
        await Write(b, "Lunch at the lake");
        await b.Until(() => Chat(b).Lines is [{ Good: true }], "delivered");
        b.Type("See you at");
        await b.Until(() => Chat(b).Draft.Text == "See you at", "half typed");
        Assert.True(HasBox(b));
        var ana = b.Board.Chats.Slots[2]!;
        if (how == ChatState.Ending) ana.State = how;
        else b.Board.Chats.Slots[2] = null;
        await b.Until(() => !Chat(b).CanWrite && !b.Shell.Typing, "closed");
        // The rest of the message: every one of these is a shortcut.
        foreach (var key in new[] { PhysicalKey.A, PhysicalKey.N, PhysicalKey.E, PhysicalKey.T, PhysicalKey.O, PhysicalKey.Digit2, PhysicalKey.M }) b.Press(key);
        b.Press(PhysicalKey.Enter);
        Assert.Equal((null, "Messages", false), (b.Shell.Dialog, b.Shell.PageName, b.Shell.Light));
        Assert.False(HasBox(b));
        Assert.Contains(how == ChatState.Ending ? "This chat is ending. You can still read its messages."
            : "Your device no longer has this chat. You can still read its messages. Start a chat with a code to talk again.", b.Text);
        Assert.Contains("Lunch at the lake", b.Text);
        b.Main.Do("send");
        Assert.Equal("", b.Shell.Notice);
        b.Main.Do("choose", Chat(b).Conversations.First(c => c.Name == "Marko"));
        await b.Until(() => Chat(b).Title == "Marko" && b.Text.Contains("0 of 86"), "the other chat");
        Assert.True(HasBox(b));
        Assert.Equal("", Chat(b).Draft.Text);
        Assert.Single(b.Board.Chats.Sent);
        Assert.DoesNotContain(b.Computer.Kept().Chats.SelectMany(c => c.Texts), t => t.Text.StartsWith("See you"));
        // Started again with a new code: it can be written in once more, and nothing went by itself.
        (ana.State, ana.Generation, ana.Scope[0]) = (ChatState.WaitingForPeer, 10, 1);
        b.Board.Chats.Slots[2] = ana;
        b.Main.Do("choose", Chat(b).Conversations.First(c => c.Name == "Ana"));
        await b.Until(() => Chat(b) is { Title: "Ana", CanWrite: true }, "it starts again");
        Assert.True(HasBox(b));
        Assert.Single(b.Board.Chats.Sent);
    }, computer =>
    {
        WithAna(computer);
        computer.Board.Chats.Add(5, "Marko", 90);
    }, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task Changing_a_queued_message_stops_when_the_chat_closes(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        b.Board.Chats.Phase = DeliveryPhase.Queued;
        await Write(b, "Turning back");
        await Write(b, "Home by six");
        await b.Until(() => Chat(b).Lines is [_, { CanEdit: true }], "one waits");
        b.Click("Edit");
        await b.Until(() => b.Shell.Typing && Chat(b).Editing, "it is changed");
        b.Type("Home by nine");
        b.Board.Chats.Slots[2] = null;
        await b.Until(() => !Chat(b).CanWrite && !b.Shell.Typing, "closed");
        Assert.False(HasBox(b));
        Assert.Equal((false, "Home by six", false), (Chat(b).Editing, Chat(b).Lines[1].Text, Chat(b).Lines[1].CanEdit));
        Assert.Single(b.Board.Chats.Sent);
    }, WithAna, bubbles);

    [Theory, InlineData(false), InlineData(true)]
    public Task A_chat_that_starts_or_connects_again_keeps_its_message_box(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        var ana = b.Board.Chats.Slots[2]!;
        foreach (var state in new[] { ChatState.WaitingForPeer, ChatState.Accepted })
        {
            ana.State = state;
            await b.Until(() => b.Text.Contains("It opens for typing once both devices have a secure connection."), "not ready");
            Assert.True(HasBox(b));
            ana.State = ChatState.Ready;
            await b.Until(() => Chat(b).Subtitle.Contains("Connected"), "ready");
            Assert.True(HasBox(b));
        }
        b.Press(PhysicalKey.M);
        await b.Until(() => b.Shell.Typing, "writing");
        b.Type("See you at");
        var gone = false;
        b.Main.Changed += s => gone |= s.Page is MessagesPage { CanWrite: false };
        for (var i = 0; i < 1000; i++) b.Board.OpenFailures.Enqueue(new BoardException(BoardProblem.Link, "no link"));
        b.Board.Links[^1].Drop();
        await b.Until(() => b.Text.Contains("Messages you send now go when it's back."), "the link is gone");
        b.Type(" six");
        b.Board.OpenFailures.Clear();
        await b.Until(() => Chat(b).Subtitle.Contains("Connected") && Chat(b).Places.Length > 0, "it is back");
        Assert.Equal((false, true, "See you at six"), (gone, b.Shell.Typing, Chat(b).Draft.Text));
    }, WithAna, bubbles);

    [Fact]
    public Task Without_the_device_a_message_waits_here() => Run(async b =>
    {
        await InChat(b);
        for (var i = 0; i < 1000; i++) b.Board.OpenFailures.Enqueue(new BoardException(BoardProblem.Link, "no link"));
        b.Board.Links[^1].Drop();
        await b.Until(() => b.Text.Contains("Messages you send now go when it's back."), "the person is told");
        await Write(b, "Later then");
        await b.Until(() => b.Text.Contains("Failed sending. Will retry."), "it waits");
        Assert.Empty(b.Board.Chats.Sent);
        b.Board.OpenFailures.Clear();
        await b.Until(() => b.Text.Contains("Delivered |") && b.Board.Chats.Sent.Count == 1, "it goes by itself");
    }, WithAna);

    [Theory, InlineData(false), InlineData(true)]
    public Task A_long_chat_opens_at_its_end_and_stays_where_the_person_reads(bool bubbles) => Run(async b =>
    {
        await InChat(b);
        var scroll = b.Window.GetVisualDescendants().OfType<ScrollViewer>().Single(s => s.Name == "Scroll");
        bool AtEnd() => scroll.Extent.Height > scroll.Viewport.Height + 100 && scroll.Offset.Y >= scroll.Extent.Height - scroll.Viewport.Height - 2;
        await b.Until(AtEnd, "the newest message is in view");
        b.Board.Chats.Slots[2]!.Says("one more");
        await b.Until(() => b.Text.Contains("one more") && AtEnd(), "and the next one too");
        b.Press(PhysicalKey.PageUp);
        await b.Until(() => !AtEnd(), "scrolled up");
        var at = scroll.Offset.Y;
        b.Board.Chats.Slots[2]!.Says("and one more");
        await b.Until(() => Chat(b).Lines[^1].Text == "and one more", "it came");
        await Task.Delay(50);
        Assert.Equal(at, scroll.Offset.Y);
    }, computer =>
    {
        WithAna(computer);
        var now = DateTimeOffset.UtcNow;
        computer.Chats.Save(new ChatBook
        {
            NextId = 5,
            Chats = [new Chat { Peer = AnasKey, Since = now, Texts = [.. Enumerable.Range(0, 60).Select(i =>
                new ChatText { Id = (uint)i + 1, Text = $"text {i}", At = now.AddDays(-1).AddMinutes(i) })] }],
        });
    }, bubbles);

    [Fact]
    public Task Chats_that_cannot_be_read_do_not_stop_the_app() => Run(async b =>
    {
        await InChat(b);
        Assert.True(File.Exists(b.Computer.ChatsPath + ".unreadable"));
    }, computer =>
    {
        WithAna(computer);
        File.WriteAllBytes(computer.ChatsPath, [1, 2, 3]);
    });
}
