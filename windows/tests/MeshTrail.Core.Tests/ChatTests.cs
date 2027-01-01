using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;
using MeshTrail.Platform;
using Xunit;

namespace MeshTrail.Core.Tests;

public class ChatTests
{
    private const string Fixtures = "companion_direct_configuration_v1.tsv";

    [Fact]
    public void Own_quick_messages_keep_the_android_apps_rules()
    {
        List<QuickMessage> Of(params string[] texts) => [.. texts.Select(t => new QuickMessage(t))];
        var own = Of("A", "B", "C");
        Assert.Equal(Of("A", "B", "C", "Camp is set"), QuickMessages.Add(own, "  Camp is set "));
        foreach (var bad in new[] { "", " ", "A", " A ", "a\nb", new string('x', 81), new string('ž', 41), "On my way", Urgent.Text })
        {
            Assert.Null(QuickMessages.Add(own, bad));
            Assert.Null(QuickMessages.Edit(own, "B", bad));
        }
        foreach (var longest in new[] { new string('x', 80), new string('ž', 40) })
        {
            Assert.Equal(Of("A", longest, "C"), QuickMessages.Edit(own, "B", longest));
            Assert.Null(GroupClient.Refusal(longest));
            Assert.Null(ChatClient.Refusal(longest));
        }
        Assert.Equal(own, QuickMessages.Edit(own, "B", "B"));
        Assert.Null(QuickMessages.Edit(own, "gone", "D"));
        var full = Of([.. Enumerable.Range(1, 12).Select(i => $"M{i}")]);
        Assert.Null(QuickMessages.Add(full, "one more"));
        Assert.Equal("changed", QuickMessages.Edit(full, "M12", "changed")![11].Text);
        Assert.Equal(Of("B", "A", "C"), QuickMessages.Move(own, "B", -1));
        Assert.Equal(Of("A", "C", "B"), QuickMessages.Move(own, "B", 1));
        Assert.Equal(own, QuickMessages.Move(own, "A", -1));
        Assert.Equal(own, QuickMessages.Move(own, "C", 1));
        Assert.Equal(Of("A", "C"), QuickMessages.Remove(own, "B"));
        // A file from before quick messages has none.
        Assert.Empty(JsonSerializer.Deserialize<ChatBook>("{\"NextId\":4}")!.Quick);
    }

    [Fact]
    public void Chat_commands_and_answers_match_the_shared_vectors()
    {
        int commands = 0, answers = 0;
        foreach (var file in new[] { Fixtures, "companion_direct_code_proof_v1.tsv", "companion_direct_ended_chat_v1.tsv" })
            foreach (var row in Vectors.Tsv(file))
            {
                var bytes = Vectors.Hex(row[3]);
                // The shared files also hold commands this app does not have.
                var ours = bytes.Length > 5 && Enum.IsDefined((DirectOp)bytes[5]) && !(row[1] == "command" && bytes[5] == 1 && bytes.Length > 8 && bytes[8] is 3 or 4);
                var good = ours && row[2] == "1";
                if (row[1] == "command") Assert.True(good == (Rebuild(bytes)?.SequenceEqual(bytes) == true), row[0]);
                else Assert.True(good == DirectReply.Decode(bytes) is not null, row[0]);
                if (good && row[1] == "command") commands++;
                else if (good) answers++;
            }
        Assert.Equal((22, 45), (commands, answers));
    }

    /// <summary>Takes the values out of the bytes without any check and gives them to the builder.</summary>
    private static byte[]? Rebuild(byte[] b)
    {
        if (b.Length < 8) return null;
        var body = b[8..].Concat(new byte[80]).ToArray();
        var rest = b[8..];
        string Key(int at) => Convert.ToHexString(rest.Skip(at).Take(32).ToArray());
        var chat = new DirectBinding(Key(0), Key(32));
        var (slot, generation, number) = ((int)body[0], BinaryPrimitives.ReadUInt64LittleEndian(body.AsSpan(4)), BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(12)));
        return (DirectOp)b[5] switch
        {
            DirectOp.Begin => body[0] is 1 or 2 ? DirectCommand.Begin(body[0] == 1, BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(1))) : null,
            DirectOp.Review => DirectCommand.Review(),
            DirectOp.Decline => DirectCommand.Decline(),
            DirectOp.Accept => DirectCommand.Accept(chat),
            DirectOp.Finish => DirectCommand.Finish(chat),
            DirectOp.End => DirectCommand.End(chat),
            DirectOp.Block => DirectCommand.Block(chat),
            DirectOp.Unblock => DirectCommand.Unblock(Key(0)),
            DirectOp.BlockKey => DirectCommand.BlockKey(Key(0)),
            DirectOp.Forget => DirectCommand.Forget(Key(0)),
            DirectOp.Read => DirectCommand.Read(slot),
            DirectOp.ReadBlocked => DirectCommand.ReadBlocked(slot),
            DirectOp.Send or DirectOp.SendFirst => DirectCommand.Send(slot, generation, number, Encoding.UTF8.GetString(rest.Skip(16).ToArray()), b[5] == 32),
            DirectOp.Received => DirectCommand.Received(slot, generation, number),
            DirectOp.Delivery => DirectCommand.Delivery(slot, generation, number),
            DirectOp.Collected => DirectCommand.Collected(slot, generation, number),
            _ => null,
        };
    }

    [Theory]
    [InlineData("Ana", true)]
    [InlineData("Zoë Г", true)]
    [InlineData("", false)]
    [InlineData(" Ana", false)]
    [InlineData("An\u200Ba", false)]
    [InlineData("\u202Eana", false)]
    [InlineData("Ana\u2028", false)]
    [InlineData("Annnnnnnnnnnnnnnnnnnnnna", false)]
    public void Names_of_others_follow_the_boards_rules(string name, bool good) => Assert.Equal(good, PublicName.Valid(name, 20));

    // ------------------------------------------------------------------ with a board

    /// <summary>A clock the test moves.</summary>
    private sealed class Hand : TimeProvider
    {
        public long Ticks = TimeSpan.TicksPerDay;
        public override long TimestampFrequency => TimeSpan.TicksPerSecond;
        public override long GetTimestamp() => Ticks;
        public override DateTimeOffset GetUtcNow() => new(new DateTime(2026, 12, 28).Ticks + Ticks, TimeSpan.Zero);
        public void Pass(double seconds) => Ticks += (long)(seconds * TimeSpan.TicksPerSecond);
    }

    private sealed class Bench : IAsyncDisposable
    {
        public readonly FakeBoard Board = new();
        public readonly MemoryLog Log = new();
        public readonly Hand Clock = new();
        public readonly BoardSession Session;
        public ChatBook Book = new();
        public ChatClient Client;
        public int Saves;
        public Action? OnSave;

        public Bench()
        {
            Session = new(Board.Open, Log, new() { QuietBeforeClose = TimeSpan.Zero, Request = TimeSpan.FromMilliseconds(400) });
            Client = Make();
        }

        public FakeChats Chats => Board.Chats;
        public Chat Ana => Book.Chat(Peer(40))!;
        public Task Round() => Client.RoundAsync(Session);

        /// <summary>The app stops and starts: only what is saved stays.</summary>
        public void Restart()
        {
            Book = JsonSerializer.Deserialize<ChatBook>(JsonSerializer.Serialize(Book))!;
            Client = Make();
        }

        private ChatClient Make()
        {
            var client = new ChatClient(Book, () => { Saves++; OnSave?.Invoke(); }, Log, Clock);
            client.Resume();
            return client;
        }

        public Shown? Says(ChatText t, bool off = false) => Book.Chats.Single(c => c.Texts.Contains(t)).ShownAs(t, off);

        public ChatText Write(string text, Chat? to = null)
        {
            Client.Write(to ?? Ana, text);
            return (to ?? Ana).Texts[^1];
        }

        public ValueTask DisposeAsync() => Session.DisposeAsync();
    }

    private static string Peer(byte key) => Convert.ToHexString(FakeChats.Someone("", key).Peer);

    private static async Task With(Func<Bench, Task> test, bool chat = true, ulong without = 0)
    {
        await using var b = new Bench();
        b.Board.Features &= ~without;
        await b.Session.ConnectAsync();
        if (chat)
        {
            b.Chats.Add(3, "Ana", 40);
            await b.Round();
        }
        await test(b);
    }

    private static async Task Says(string words, Func<Task> work) =>
        Assert.Equal(words, (await Assert.ThrowsAnyAsync<BoardException>(work)).Message);

    [Fact]
    public Task One_text_is_on_its_way_and_the_others_follow_in_order() => With(async b =>
    {
        b.Chats.Phase = DeliveryPhase.Delivered; // on the other device, not on the phone yet
        var (one, two, three) = (b.Write("one"), b.Write("two"), b.Write("three"));
        Assert.Equal((Shown.Sending, Shown.Queued, Shown.Queued, 2), (b.Says(one), b.Says(two), b.Says(three), b.Ana.Queued));
        await b.Round();
        await b.Round();
        Assert.Equal(Shown.Sending, b.Says(one));
        Assert.Single(b.Chats.Sent);
        b.Clock.Pass(4);
        b.Chats.Phase = DeliveryPhase.Collected;
        await b.Round();
        Assert.Equal((Shown.Delivered, Shown.Sending, Shown.Queued), (b.Says(one), b.Says(two), b.Says(three)));
        await b.Round();
        await b.Round();
        Assert.Equal(["one", "two", "three"], b.Chats.Sent.Select(s => s.Text));
        Assert.Equal([one.Id, one.Id + 1, one.Id + 2], b.Chats.Sent.Select(s => s.Id));
        Assert.Equal((4.0, 1), (one.Took!.Value.TotalSeconds, one.Tries));
        var ana = b.Book.Contacts.Single();
        Assert.Equal(("Ana", 3, 3), (ana.Name, ana.Sent, ana.Delivered));
        Assert.DoesNotContain("two", b.Log.Text);
    });

    [Fact]
    public void The_newest_unseen_need_assistance_is_found_in_chats_and_groups()
    {
        var at = DateTimeOffset.UnixEpoch;
        ChatText In(string text, bool mine = false) => new() { Text = text, Mine = mine, At = at = at.AddMinutes(1) };
        GroupText InGroup(string text, bool mine = false) => new() { Text = text, Mine = mine, At = at = at.AddMinutes(1) };
        var book = new ChatBook();
        Assert.Null(book.Assistance);
        var (ana, marko, crew) = (new Chat { Peer = "A" }, new Chat { Peer = "B" }, new Group { Id = 0x51 });
        book.Chats.AddRange([ana, marko]);
        book.Groups.Add(crew);

        (ana.Texts, ana.Unread) = ([In(Urgent.Text), In("Found a way down")], 1);
        Assert.Null(ana.Assistance); // that one was seen
        (ana.Texts, ana.Unread) = ([In("one"), In(Urgent.Text), In(Urgent.Text, mine: true), In("two")], 2);
        Assert.Same(ana.Texts[1], ana.Assistance); // also behind others; your own does not count
        Assert.Equal("A", book.Assistance);
        (marko.Texts, marko.Unread) = ([In(Urgent.Text, mine: true), In("need assistance")], 1);
        Assert.Null(marko.Assistance); // only in just these words
        (crew.Texts, crew.Unread) = ([InGroup(Urgent.Text), InGroup(Urgent.Text, mine: true)], 1);
        Assert.Equal(crew.Key, book.Assistance);
        (marko.Texts, marko.Unread) = ([In(Urgent.Text)], 5); // the older ones are no longer kept
        Assert.Equal("B", book.Assistance);
        marko.EndedHere = true;
        Assert.Equal(crew.Key, book.Assistance);
        crew.Unread = 0;
        Assert.Equal("A", book.Assistance);
        ana.Unread = 0;
        Assert.Null(book.Assistance);
    }

    [Theory]
    [InlineData(true)]
    [InlineData(false)] // an older device, which has no way of its own for it
    public Task Need_assistance_goes_before_the_others_which_go_on_when_it_arrived(bool first) => With(async b =>
    {
        List<string> Sent() => [.. b.Chats.Sent.Select(s => s.Text)];
        b.Chats.Phase = DeliveryPhase.Failed;
        var (one, two) = (b.Write("one"), b.Write("two"));
        await b.Round();
        await b.Round();
        var urgent = b.Write(Urgent.Text);
        Assert.Equal((Shown.Queued, Shown.Queued, Shown.Sending), (b.Says(one), b.Says(two), b.Says(urgent)));
        await b.Round();
        Assert.Equal(["one", Urgent.Text], Sent());
        Assert.Equal((first ? 1 : 0, first ? 1 : 2), (b.Chats.Asked.Count(o => o == DirectOp.SendFirst), b.Chats.Asked.Count(o => o == DirectOp.Send)));
        for (var i = 0; i < 30; i++)
        {
            b.Clock.Pass(10);
            await b.Round();
        }
        Assert.True(Sent().Count > 3);
        Assert.All(Sent().Skip(1), t => Assert.Equal(Urgent.Text, t)); // the others wait until it arrived
        b.Chats.Phase = DeliveryPhase.Collected;
        for (var i = 0; i < 6; i++) await b.Round();
        Assert.Equal(["one", "two"], Sent().SkipWhile(t => t != "two").Prepend(Sent()[^2]));
        Assert.All(b.Ana.Texts, t => Assert.Equal(Shown.Delivered, b.Says(t)));
        Assert.Equal(b.Chats.Sent[0].Id, b.Chats.Sent[^2].Id); // the first one still has its number
    }, without: first ? 0 : 1UL << 22);

    [Fact]
    public Task Need_assistance_is_never_too_many_and_again_adds_nothing_until_it_arrived() => With(async b =>
    {
        b.Chats.Phase = DeliveryPhase.Failed;
        for (var i = 0; i < 11; i++) b.Write($"{i}");
        Assert.Equal("Queue is full", Assert.Throws<BoardException>(() => b.Write("more")).Message);
        int Urgents() => b.Ana.Texts.Count(t => t.Urgent);
        b.Write(Urgent.Text);
        await b.Round();
        for (var i = 0; i < 3; i++)
        {
            b.Client.Write(b.Ana, Urgent.Text);
            await b.Round();
        }
        Assert.Equal((1, Urgent.Text), (Urgents(), b.Chats.Sent[0].Text));
        b.Write("need assistance", Fresh(b)); // other words are an ordinary text
        Assert.False(b.Book.Chat(Peer(90))!.Texts[^1].Urgent);
        b.Chats.Phase = DeliveryPhase.Collected;
        b.Clock.Pass(61);
        await b.Round(); // it goes again
        await b.Round();
        Assert.Equal(Shown.Delivered, b.Says(b.Ana.Texts.Single(t => t.Urgent)));
        b.Client.Write(b.Ana, Urgent.Text);
        Assert.Equal(2, Urgents());

        static Chat Fresh(Bench b)
        {
            b.Book.Chats.Add(new Chat { Peer = Peer(90), State = ChatState.Ready, Generation = 9, Slot = 5 });
            return b.Book.Chat(Peer(90))!;
        }
    });

    [Fact]
    public Task A_busy_device_is_asked_sooner_for_need_assistance_and_other_chats_do_not_hold_it_up() => With(async b =>
    {
        b.Chats.Add(5, "Marko", 90);
        b.Clock.Pass(16);
        await b.Round();
        b.Chats.SendStatus = DirectStatus.Busy;
        b.Write("one");
        b.Write(Urgent.Text, b.Book.Chat(Peer(90)));
        await b.Round();
        Assert.Equal([Urgent.Text, "one"], b.Chats.Sent.Select(s => s.Text));
        b.Clock.Pass(2);
        await b.Round();
        Assert.Equal([Urgent.Text, "one", Urgent.Text], b.Chats.Sent.Select(s => s.Text));
    });

    [Theory]
    [InlineData(DirectStatus.Busy)]
    [InlineData(DirectStatus.Stale)]
    [InlineData(DirectStatus.Unavailable)]
    public Task Need_assistance_again_tries_the_waiting_one_at_once(DirectStatus none) => With(async b =>
    {
        b.Chats.SendStatus = none;
        b.Write(Urgent.Text);
        await b.Round();
        await b.Round();
        Assert.Single(b.Chats.Sent); // its next try is not due
        b.Chats.SendStatus = DirectStatus.Ok;
        b.Client.Write(b.Ana, Urgent.Text);
        await b.Round();
        Assert.Equal([Urgent.Text, Urgent.Text], b.Chats.Sent.Select(s => s.Text));
        Assert.Equal((b.Chats.Sent[0].Id, 1), (b.Chats.Sent[1].Id, b.Ana.Texts.Count(t => t.Urgent)));
    });

    [Fact]
    public Task Need_assistance_goes_again_right_after_a_repeat_in_another_chat() => With(async b =>
    {
        b.Chats.Add(5, "Marko", 90);
        b.Clock.Pass(16);
        await b.Round();
        b.Chats.Phase = DeliveryPhase.Failed;
        b.Write("one", b.Book.Chat(Peer(90)));
        await b.Round();
        b.Clock.Pass(5);
        b.Write(Urgent.Text);
        await b.Round();
        b.Clock.Pass(56);
        await b.Round();
        Assert.Equal(["one", Urgent.Text, "one"], b.Chats.Sent.Select(s => s.Text));
        b.Clock.Pass(5);
        await b.Round();
        Assert.Equal(["one", Urgent.Text, "one", Urgent.Text], b.Chats.Sent.Select(s => s.Text));
    });

    [Fact]
    public Task A_text_that_failed_goes_again_with_its_number() => With(async b =>
    {
        b.Chats.Phase = DeliveryPhase.Failed;
        var t = b.Write("hello");
        await b.Round();
        await b.Round();
        Assert.Equal((Shown.WillRetry, 1), (b.Says(t), b.Chats.Sent.Count)); // not before its minute
        b.Chats.Phase = DeliveryPhase.Queued;
        b.Clock.Pass(61);
        await b.Round();
        Assert.Equal((Shown.Retrying, 2, 2), (b.Says(t), b.Chats.Sent.Count, t.Tries));
        Assert.Equal(b.Chats.Sent[0], b.Chats.Sent[1]);
        b.Clock.Pass(61); // the device still calls it queued: given again
        await b.Round();
        Assert.Equal(3, b.Chats.Sent.Count);
        b.Chats.Phase = DeliveryPhase.Collected;
        await b.Round();
        Assert.Equal(Shown.Delivered, b.Says(t));
    });

    [Fact]
    public Task A_text_waiting_only_for_the_phone_asks_less_and_less_often() => With(async b =>
    {
        b.Chats.Phase = DeliveryPhase.Delivered;
        b.Write("hello");
        var gaps = new List<int>();
        var last = 0;
        for (var second = 0; second < 1500; second++)
        {
            var before = b.Chats.Sent.Count;
            await b.Round();
            if (b.Chats.Sent.Count > before) { gaps.Add(second - last); last = second; }
            b.Clock.Pass(1);
        }
        Assert.Equal([0, 60, 120, 240, 300, 300, 300], gaps);
        // The other person writes: they are there, so the receipt is asked for at once.
        b.Clock.Pass(35);
        var count = b.Chats.Sent.Count;
        b.Chats.Slots[3]!.Says("still here");
        await b.Round();
        await b.Round();
        Assert.Equal(count + 1, b.Chats.Sent.Count);
    });

    [Fact]
    public Task Repeats_in_different_chats_keep_their_distance() => With(async b =>
    {
        b.Chats.Add(5, "Marko", 90);
        b.Clock.Pass(16);
        await b.Round();
        b.Chats.Phase = DeliveryPhase.Failed;
        b.Write("a");
        b.Write("b", b.Book.Chat(Peer(90)));
        await b.Round();
        Assert.Equal(2, b.Chats.Sent.Count);
        await b.Round();
        b.Clock.Pass(61);
        await b.Round();
        Assert.Equal(3, b.Chats.Sent.Count);
        b.Clock.Pass(19);
        await b.Round();
        Assert.Equal(3, b.Chats.Sent.Count);
        b.Clock.Pass(2);
        await b.Round();
        Assert.Equal((4, 2), (b.Chats.Sent.Count, b.Chats.Sent.Skip(2).Select(s => s.Slot).Distinct().Count()));
    });

    [Fact]
    public Task A_busy_device_is_asked_again_and_new_keys_send_again() => With(async b =>
    {
        b.Chats.SendStatus = DirectStatus.Busy;
        var t = b.Write("hello");
        await b.Round();
        Assert.Equal((Shown.Sending, true, 0), (b.Says(t), t.Here, t.Tries));
        b.Chats.SendStatus = DirectStatus.Ok;
        await b.Round();
        Assert.Single(b.Chats.Sent);
        b.Clock.Pass(5.1);
        b.Chats.Phase = DeliveryPhase.Queued;
        await b.Round();
        Assert.Equal(2, b.Chats.Sent.Count);
        b.Chats.Slots[3]!.Generation = 10; // the chat was started again; found out by the refused question
        await b.Round();
        await b.Round();
        Assert.Equal((3, 10ul, t.Id), (b.Chats.Sent.Count, b.Chats.Sent[^1].Generation, b.Chats.Sent[^1].Id));
        Assert.Equal(Shown.Retrying, b.Says(t));
    });

    [Fact]
    public Task A_send_nobody_answered_goes_again_with_its_number() => With(async b =>
    {
        b.Board.Silent.Add(FrameKind.DirectRequest);
        var t = b.Write("hello");
        await Says("Your device didn't answer.", b.Round);
        Assert.False(t.Here);
        b.Board.Silent.Clear();
        await b.Round();
        await b.Round();
        Assert.Equal((Shown.Delivered, t.Id), (b.Says(t), Assert.Single(b.Chats.Sent).Id));
        Assert.Equal(1, b.Book.Contacts[0].Sent);
    });

    [Fact]
    public Task The_queue_has_ten_places_and_a_waiting_text_can_change() => With(async b =>
    {
        b.Chats.Phase = DeliveryPhase.Failed;
        var first = b.Write("first");
        var waiting = Enumerable.Range(0, 10).Select(i => b.Write($"text {i}")).ToList();
        Assert.Equal("Queue is full", Assert.Throws<BoardException>(() => b.Write("one more")).Message);
        Assert.Equal("Shorten your message before sending.", Assert.Throws<BoardException>(() => ChatClient.Edit(b.Ana, waiting[0].Id, new string('x', 87))).Message);
        Assert.NotNull(ChatClient.Refusal(new string('é', 44)));
        Assert.Null(ChatClient.Refusal(new string('é', 43)));
        Assert.NotNull(ChatClient.Refusal("  "));
        Assert.True(ChatClient.Edit(b.Ana, waiting[0].Id, "changed"));
        Assert.False(ChatClient.Edit(b.Ana, first.Id, "changed")); // the one on its way
        Assert.False(ChatClient.Delete(b.Ana, first.Id, deviceOff: false));
        await b.Round();
        await b.Round();
        Assert.True(ChatClient.Delete(b.Ana, first.Id, deviceOff: false)); // it failed, nothing is out
        b.Chats.Phase = DeliveryPhase.Collected;
        await b.Round();
        Assert.Equal("changed", b.Chats.Sent[^1].Text);
        await b.Round();
        Assert.False(ChatClient.Delete(b.Ana, waiting[0].Id, deviceOff: false)); // it arrived
    });

    [Fact]
    public Task A_text_that_comes_twice_shows_once_and_is_saved_before_the_receipt() => With(async b =>
    {
        var ana = b.Chats.Slots[3]!;
        ana.Says("hi", 500);
        ana.Says("hi", 500);
        ana.Says("there", 501);
        b.OnSave = () => throw new IOException("disk full");
        await Assert.ThrowsAsync<IOException>(b.Round);
        Assert.Empty(b.Chats.Collected); // the other side must not hear that it is safe
        b.OnSave = () => Assert.Empty(b.Chats.Collected);
        await b.Round();
        Assert.Equal([500u, 501u], b.Chats.Collected);
        Assert.Equal(["hi", "there"], b.Ana.Texts.Select(t => t.Text));
        Assert.Equal((2, 2), (b.Ana.Unread, b.Book.Contacts[0].Received));
        b.OnSave = null;
        b.Restart();
        ana.Generation = 10; // the device gives everything again under new keys
        await b.Round();
        Assert.Equal(2, b.Ana.Texts.Count);
    });

    [Fact]
    public Task A_full_device_gets_the_receipt_a_little_later() => With(async b =>
    {
        b.Chats.CollectedStatus = DirectStatus.Busy;
        b.Chats.Slots[3]!.Says("hi");
        await b.Round();
        b.Chats.CollectedStatus = DirectStatus.Ok;
        await b.Round();
        Assert.Empty(b.Chats.Collected);
        b.Clock.Pass(5);
        await b.Round();
        Assert.Single(b.Chats.Collected);
    });

    [Fact]
    public Task After_a_restart_the_texts_go_on_where_they_were() => With(async b =>
    {
        b.Chats.Phase = DeliveryPhase.Queued;
        b.Write("one");
        b.Write("two");
        await b.Round();
        b.Restart();
        Assert.Equal(["one", "two"], b.Ana.Texts.Select(t => t.Text));
        Assert.False(b.Ana.Ready); // the device was not asked yet
        await b.Round();
        Assert.Single(b.Chats.Sent); // still under the same keys: only asked about
        b.Chats.Phase = DeliveryPhase.Collected;
        await b.Round();
        await b.Round();
        Assert.All(b.Ana.Texts, t => Assert.Equal(DeliveryPhase.Collected, t.Phase));
        Assert.Equal((2, 2), (b.Chats.Sent.Count, b.Chats.Sent.Select(s => s.Id).Distinct().Count()));
    });

    [Fact]
    public Task Without_an_answer_the_chat_says_since_when() => With(async b =>
    {
        b.Chats.Phase = DeliveryPhase.Failed;
        Assert.Null(b.Ana.WaitingSince);
        b.Clock.Pass(10);
        var t = b.Write("hello");
        await b.Round();
        Assert.Equal(t.WentAt, b.Ana.WaitingSince);
        b.Clock.Pass(5);
        b.Chats.Slots[3]!.Says("sorry, was driving");
        await b.Round();
        Assert.Null(b.Ana.WaitingSince);
    });

    [Fact]
    public Task A_new_name_never_replaces_the_one_the_person_knows() => With(async b =>
    {
        async Task Named(string name)
        {
            b.Chats.Slots[3]!.Name = name;
            b.Clock.Pass(16);
            await b.Round();
        }
        await Named("Marko");
        Assert.Equal("Ana (now Marko)", b.Book.Contacts[0].Known);
        await Named("Ma\u200Brko");
        Assert.Equal("Ana (now Marko)", b.Book.Contacts[0].Known);
        b.Book.Contacts[0].Nickname = "Ana from camp";
        Assert.Equal("Ana from camp", b.Book.Contacts[0].Known);
        await Named("Ana");
        Assert.Equal("Ana", b.Book.Contacts[0].TheirName);
    });

    [Fact]
    public Task Starting_by_code_needs_nothing_from_the_person() => With(async b =>
    {
        var client = new ChatClient(b.Book, () => { }, b.Log, timings: new() { Poll = TimeSpan.FromMilliseconds(1), NoneYet = TimeSpan.Zero });
        (b.Chats.ReviewBusy, b.Chats.FinishBusy) = (2, 2);
        var said = new List<string>();
        var code = ChatClient.NewCode();
        Assert.InRange(code, 100_000, 999_999);
        Assert.Equal(Peer(40), await client.StartAsync(b.Session, start: true, code, said.Add, default));
        Assert.Equal((true, code), b.Chats.Begun);
        Assert.Equal([ChatClient.NoneYet, ChatClient.Found], said);
        Assert.True(b.Ana.Ready);
        Assert.Equal(("Ana", 0), (b.Book.Contacts.Single().Name, b.Chats.Declined));
        Assert.DoesNotContain($"{code}", b.Log.Text);
    }, chat: false);

    [Theory]
    [InlineData(DirectOp.Begin, DirectStatus.TryLater, "Too many wrong codes. Try a code again in 30 minutes.")]
    [InlineData(DirectOp.Begin, DirectStatus.Full, "Your device already has 8 chats. End one before starting another.")]
    [InlineData(DirectOp.Review, DirectStatus.WrongCode, "The codes didn't match. No chat was started. Start again with a new code.")]
    [InlineData(DirectOp.Review, DirectStatus.Declined, "They declined. No chat was started.")]
    [InlineData(DirectOp.Review, DirectStatus.OtherNeedsUpdate, "The other device needs an update to chat by code. No chat was started.")]
    [InlineData(DirectOp.Review, DirectStatus.Refused, "The devices couldn't connect. Keep them close and start again with a new code.")]
    [InlineData(DirectOp.Accept, DirectStatus.Refused, "No chat was started. The code ran out of time or the other person stopped. Start again with a new code.")]
    [InlineData(DirectOp.Accept, DirectStatus.Stale, "The other device changed. Start again with a new code.")]
    public Task A_start_that_ends_says_why(DirectOp at, DirectStatus status, string words) => With(async b =>
    {
        if (at == DirectOp.Begin) b.Chats.BeginStatus = status;
        else if (at == DirectOp.Review) b.Chats.ReviewStatus = status;
        else b.Chats.AcceptStatus = status;
        await Says(words, () => b.Client.StartAsync(b.Session, false, 123456, _ => { }, default));
        Assert.Empty(b.Book.Chats);
    }, chat: false);

    [Fact]
    public Task A_start_that_is_stopped_or_runs_out_tells_the_device() => With(async b =>
    {
        b.Chats.ReviewBusy = int.MaxValue;
        var timings = new ChatTimings { Poll = TimeSpan.FromMilliseconds(1), Find = TimeSpan.FromMilliseconds(30) };
        await Says("The code ran out of time. Start again with a new code.",
            () => new ChatClient(b.Book, () => { }, b.Log, timings: timings).StartAsync(b.Session, false, 123456, _ => { }, default));
        Assert.Equal(1, b.Chats.Declined);
        using var stop = new CancellationTokenSource(30);
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => b.Client.StartAsync(b.Session, false, 123456, _ => { }, stop.Token));
        Assert.Equal(2, b.Chats.Declined);
    }, chat: false);

    [Fact]
    public async Task A_device_that_cannot_prove_the_code_is_not_asked()
    {
        await using var b = new Bench();
        b.Board.Features = 0xffff;
        await b.Session.ConnectAsync();
        await Says(ChatClient.NeedsUpdate, () => b.Client.StartAsync(b.Session, true, 123456, _ => { }, default));
        Assert.Null(b.Chats.Begun);
    }

    [Fact]
    public Task Ending_removes_the_texts_and_keeps_the_contact() => With(async b =>
    {
        b.Write("hello");
        b.Chats.EndStatus = DirectStatus.Busy;
        await Says("Your device didn't end the chat. Try again.", () => b.Client.EndAsync(b.Session, b.Ana));
        Assert.Single(b.Ana.Texts);
        b.Chats.EndStatus = DirectStatus.Ok;
        await b.Client.EndAsync(b.Session, b.Ana);
        Assert.Empty(b.Book.Chats);
        Assert.Single(b.Book.Contacts);
        b.Chats.ForgetStatus = DirectStatus.Refused;
        await Says("End the chat with this device first.", () => b.Client.ForgetAsync(b.Session, Peer(40)));
        Assert.Single(b.Book.Contacts);
        b.Chats.ForgetStatus = DirectStatus.Ok;
        await b.Client.ForgetAsync(b.Session, Peer(40));
        Assert.Empty(b.Book.Contacts);
        Assert.Single(b.Chats.Forgotten);
    });

    [Fact]
    public Task A_chat_is_closed_only_when_the_device_says_so() => With(async b =>
    {
        async Task<bool> Closed(ChatState? state)
        {
            if (state is { } now) (b.Chats.Slots[3] ??= FakeChats.Someone("Ana", 40)).State = now;
            else b.Chats.Slots[3] = null;
            b.Clock.Pass(16);
            await b.Round();
            return b.Ana.Closed;
        }

        foreach (var state in new[] { ChatState.WaitingForPeer, ChatState.Accepted, ChatState.Ready }) Assert.False(await Closed(state));
        b.Client.LinkChanged();
        Assert.False(b.Ana.Closed); // connecting again
        b.Restart();
        Assert.Equal((false, ChatState.Empty), (b.Ana.Closed, b.Ana.State)); // not asked yet
        Assert.True(await Closed(ChatState.Ending));
        Assert.False(await Closed(ChatState.WaitingForPeer)); // started again
        Assert.True(await Closed(ChatState.Ended));
        Assert.False(await Closed(ChatState.Ready));
        Assert.True(await Closed(null));
        b.Client.LinkChanged();
        Assert.True(b.Ana.Closed); // nothing new is known
        b.Restart();
        Assert.True(b.Ana.Closed);
        Assert.False(await Closed(ChatState.Ready));
        b.Chats.ReadStatus = DirectStatus.Unavailable;
        await Closed(null);
        Assert.False(b.Ana.Closed); // the device did not say which chats it has
    });

    [Fact]
    public Task A_chat_the_device_lost_keeps_its_texts_until_the_person_ends_it() => With(async b =>
    {
        b.Chats.Slots[3]!.Says("hi");
        await b.Round();
        b.Chats.Slots[3] = null;
        b.Clock.Pass(16);
        await b.Round();
        Assert.Equal((ChatState.Empty, 1), (b.Ana.State, b.Ana.Texts.Count));
        Assert.Throws<BoardException>(() => b.Write("hello"));
        b.Chats.Add(1, "Ana", 40).Scope[0] = 1; // started again: the same person, new keys
        b.Clock.Pass(16);
        await b.Round();
        Assert.Equal((1, 1, true), (b.Ana.Slot, b.Ana.Texts.Count, b.Ana.Ready));
        b.Chats.Slots[1] = null;
        await b.Client.EndAsync(b.Session, b.Ana);
        Assert.Empty(b.Book.Chats);
    });

    [Fact]
    public Task Blocking_works_with_and_without_a_chat() => With(async b =>
    {
        await b.Client.BlockAsync(b.Session, Peer(40));
        Assert.Empty(b.Book.Chats);
        Assert.Equal([Peer(40)], b.Client.Blocked);
        await b.Client.UnblockAsync(b.Session, Peer(40));
        Assert.Empty(b.Client.Blocked);
        await b.Client.BlockAsync(b.Session, Peer(40));
        Assert.Equal([Peer(40)], b.Client.Blocked);
        Assert.Contains(DirectOp.BlockKey, b.Chats.Asked);
        b.Chats.BlockStatus = DirectStatus.Full;
        await Says("Your device already blocks 16 devices. Unblock one first.", () => b.Client.BlockAsync(b.Session, Peer(90)));
    });

    [Fact]
    public Task A_device_without_chats_is_asked_once() => With(async b =>
    {
        b.Chats.ReadStatus = DirectStatus.Unavailable;
        await b.Round();
        await b.Round();
        Assert.False(b.Client.Available);
        Assert.Single(b.Chats.Asked);
    }, chat: false);

    // ------------------------------------------------------------------ on the disk

    [Fact]
    public void Saved_chats_are_encrypted_and_a_file_that_cannot_be_read_is_kept()
    {
        var folder = Directory.CreateTempSubdirectory("meshtrail-chats-");
        try
        {
            var path = Path.Combine(folder.FullName, "chats.dat");
            var book = new ChatBook { NextId = 7 };
            book.Chats.Add(new Chat { Peer = Peer(40), Texts = [new ChatText { Id = 6, Mine = true, Text = "Meet at the ridge", Here = true }] });
            book.Contacts.Add(new Contact { Peer = Peer(40), Name = "Ana", Nickname = "Ana from camp" });
            new SavedChats(path).Save(book);
            foreach (var secret in new[] { "ridge", "Ana", Peer(40) }) Assert.DoesNotContain(secret, Encoding.UTF8.GetString(File.ReadAllBytes(path)));
            var saved = new SavedChats(path);
            var read = saved.Load();
            Assert.Equal((7u, "Meet at the ridge", true, "Ana from camp"), (read.NextId, read.Chats[0].Texts[0].Text, read.Chats[0].Texts[0].Here, read.Contacts[0].Known));
            var written = File.GetLastWriteTimeUtc(path);
            saved.Save(read);
            Assert.Equal(written, File.GetLastWriteTimeUtc(path)); // nothing changed, nothing written
            File.WriteAllBytes(path, [1, 2, 3]);
            Assert.Throws<InvalidDataException>(() => saved.Load());
            saved.SetAside();
            Assert.Empty(saved.Load().Chats);
            Assert.Equal([1, 2, 3], File.ReadAllBytes(path + ".unreadable"));
        }
        finally
        {
            folder.Delete(recursive: true);
        }
    }
}
