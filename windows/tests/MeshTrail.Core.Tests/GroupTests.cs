using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;
using Xunit;

namespace MeshTrail.Core.Tests;

public sealed class GroupTests
{
    private const ulong Ridge = 0x0102030405060708;

    // ------------------------------------------------------------------ bytes

    [Fact]
    public void The_shared_vectors_are_taken_and_refused_as_by_the_board()
    {
        var (commands, answers) = (0, 0);
        foreach (var row in Vectors.Tsv("companion_group_messages_v1.tsv"))
        {
            var bytes = Vectors.Hex(row[3]);
            var good = row[2] == "1";
            if (row[1] == "command") Assert.True(good == (Rebuild(bytes)?.SequenceEqual(bytes) == true), row[0]);
            else Assert.True(good == GroupReply.Decode(bytes) is not null, row[0]);
            if (row[1] == "command") commands++; else answers++;
        }
        Assert.True(commands > 10 && answers > 15, $"{commands} {answers}");
    }

    /// <summary>Takes the values out of the bytes without any check and gives them to the builder.</summary>
    private static byte[]? Rebuild(byte[] b)
    {
        if (b.Length < 8) return null;
        var (body, rest) = (b[8..].Concat(new byte[80]).ToArray(), b[8..]);
        var group = BinaryPrimitives.ReadUInt64LittleEndian(body);
        return (GroupOp)b[5] switch
        {
            GroupOp.Send => GroupCommand.Send(group, Encoding.UTF8.GetString(rest.Skip(9).ToArray())),
            GroupOp.Received => GroupCommand.Received(BinaryPrimitives.ReadUInt32LittleEndian(body)),
            GroupOp.Delivery => GroupCommand.Delivery(group, BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(8))),
            _ => null,
        };
    }

    /// <summary>Made by the firmware (CompanionGroupInviteTest.kt).</summary>
    private static readonly byte[] FirmwareInvite = Convert.FromHexString("4f54475101010200" + new string('1', 64) + "080706050403020100000003" +
        new string('2', 64) + "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf01010a547261696c2063726577" + string.Concat(Enumerable.Repeat("5c", 64)));

    [Fact]
    public void An_invite_of_the_firmware_is_read_also_from_broken_lines()
    {
        var text = GroupInvite.Text(FirmwareInvite);
        var invite = GroupInvite.Decode(GroupInvite.Bytes($"  {text[..70]}\r\n{text[70..200]}\n {text[200..]} ")!)!;
        Assert.Equal(("Trail crew", 0x0807060504030201ul, LocationRule.Preferred), (invite.Label, invite.Group, invite.Rule));
        foreach (var bad in new[] { "", "482913", text[..^1], text[..^5], text + "A", text.ToLowerInvariant(), text.Replace("INVITE-1", "INVITE-2"), text + "=" })
            Assert.False(GroupInvite.Bytes(bad) is { } b && GroupInvite.Decode(b) is not null, bad);
        foreach (var (at, value) in new[] { (0, 1), (4, 2), (100, 3), (101, 0), (102, 9), (103, 0x20) })
        {
            var broken = FirmwareInvite.ToArray();
            broken[at] = (byte)value;
            Assert.Null(GroupInvite.Decode(broken));
        }
    }

    [Fact]
    public void A_member_list_must_be_the_one_the_board_named()
    {
        var g = new FakeGroups().Add(0, Ridge, "Ridge Crew", ("Marko", 11), ("Ana", 12), ("Nina", FakeGroups.Own));
        var roster = GroupRoster.Decode(g.Wire, g.Scope)!;
        Assert.Equal(("Ridge Crew", false, "Marko, Ana, Nina"), (roster.Name, roster.Ended, string.Join(", ", roster.Members.Select(m => m.Alias))));
        Assert.Null(GroupRoster.Decode(g.Wire, g.Scope with { Id = 5 }));
        Assert.Null(GroupRoster.Decode(g.Wire[..^1], g.Scope));
        for (var i = 0; i < g.Wire.Length; i++)
        {
            var broken = g.Wire.ToArray();
            broken[i] ^= 1;
            Assert.Null(GroupRoster.Decode(broken, g.Scope));
        }
        foreach (var change in new Action<FakeGroups.Held>[]
        {
            x => x.Members.Add(("Ana", 13)), x => x.Members.Add(("Luka", 12)), x => x.Members.Add(("Lu\nka", 13)), x => x.Version = 2,
            x => x.Members.AddRange([("a", 1), ("b", 2), ("c", 3), ("d", 4)]),
        })
        {
            var wrong = new FakeGroups().Add(0, Ridge, "Ridge Crew", ("Marko", 11), ("Ana", 12), ("Nina", FakeGroups.Own));
            change(wrong);
            wrong.Sign();
            Assert.Null(GroupRoster.Decode(wrong.Wire, wrong.Scope));
        }
    }

    // ------------------------------------------------------------------ with a board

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
        public GroupClient Client;
        public Action? OnSave;

        public Bench()
        {
            Session = new(Board.Open, Log, new() { QuietBeforeClose = TimeSpan.Zero, Request = TimeSpan.FromMilliseconds(400) });
            Client = Make();
        }

        public FakeGroups Groups => Board.Groups;
        public Group Crew => Book.Groups.Single(g => g.Id == Ridge);
        public async Task Round(double after = 0)
        {
            Clock.Pass(after);
            await Client.RoundAsync(Session);
        }

        public void Restart()
        {
            Book = JsonSerializer.Deserialize<ChatBook>(JsonSerializer.Serialize(Book))!;
            Client = Make();
        }

        private GroupClient Make()
        {
            var tick = TimeSpan.FromMilliseconds(2);
            var client = new GroupClient(Book, () => OnSave?.Invoke(), Log, Clock, new() { Poll = tick, ListUnready = tick });
            client.Resume();
            return client;
        }

        public GroupText Write(string text)
        {
            Client.Write(Crew, text);
            return Crew.Texts[^1];
        }

        public Shown? Says(GroupText t) => Crew.ShownAs(t, false);
        public ValueTask DisposeAsync() => Session.DisposeAsync();
    }

    private static async Task With(Func<Bench, Task> test, bool group = true)
    {
        await using var b = new Bench();
        await b.Session.ConnectAsync();
        if (group)
        {
            b.Groups.Add(1, Ridge, "Ridge Crew", ("Marko", 11), ("Ana", 12), ("Ivana", 13), ("Nina", FakeGroups.Own));
            await b.Round();
        }
        await test(b);
    }

    private static async Task Says(string words, Func<Task> work) =>
        Assert.Equal(words, (await Assert.ThrowsAnyAsync<BoardException>(work)).Message);

    [Fact]
    public Task A_group_is_listed_and_its_list_is_read_again_only_when_it_changed() => With(async b =>
    {
        Assert.Equal(("Ridge Crew", 4, "Nina", false, true), (b.Crew.Name, b.Crew.Members.Count, b.Crew.You!.Name, b.Crew.Administers, b.Crew.Ready));
        int Reads() => b.Groups.Asked.Count(o => o == GroupOp.ReadRoster);
        var before = Reads();
        await b.Round(16);
        Assert.Equal(before + 4, Reads());
        b.Groups.Slots[1]!.Members.Add(("Petra", 14));
        b.Groups.Slots[1]!.Version = 5;
        b.Groups.Slots[1]!.Sign();
        await b.Round(16);
        Assert.Equal(5, b.Crew.Members.Count);
        Assert.True(Reads() > before + 8);
        foreach (var secret in new[] { "Ridge", "Marko", b.Crew.Scope!.Admin }) Assert.DoesNotContain(secret, b.Log.Text);
    });

    [Fact]
    public Task A_text_everyone_has_and_the_next_one_waits_only_while_nobody_has_it() => With(async b =>
    {
        b.Groups.Reached = (0, 0);
        var (one, two) = (b.Write("one"), b.Write("two"));
        await b.Round();
        await b.Round(3);
        Assert.Equal((Shown.Sending, Shown.Queued, 1), (b.Says(one), b.Says(two), b.Groups.Sent.Count));
        b.Groups.Reached = (2, 0);
        await b.Round(3);
        await b.Round();
        Assert.Equal((null, 2, false, 2), (b.Says(one), one.Reached, one.Final, b.Groups.Sent.Count));
        b.Groups.Reached = (3, 0);
        await b.Round(3);
        Assert.Equal((true, true, 9.0), (one.Final, two.Final, one.Took!.Value.TotalSeconds));
        Assert.DoesNotContain("two", b.Log.Text);
    });

    [Fact]
    public Task A_text_nobody_has_is_called_failed_but_never_given_to_the_device_again() => With(async b =>
    {
        b.Groups.Reached = (0, 0);
        var one = b.Write("one");
        for (var i = 0; i < 60; i++) await b.Round(3);
        Assert.Equal((Shown.WillRetry, 1), (b.Says(one), b.Groups.Sent.Count));
        Assert.False(GroupClient.MayDelete(b.Crew, one, false)); // the device has it
        b.Restart();
        await b.Round();
        one = b.Crew.Texts[0];
        Assert.Equal((Shown.WillRetry, 1), (b.Says(one), b.Groups.Sent.Count));
        b.Groups.Reached = (1, 0);
        await b.Round(11);
        Assert.Equal((null, 1, false), (b.Says(one), one.Reached, one.Final));
        b.Groups.Reached = null; // pushed out by newer ones
        await b.Round(11);
        Assert.Equal((true, 1, 2), (one.Final, one.Reached, one.Failed));
    });

    [Fact]
    public Task An_unclear_answer_to_a_text_does_not_send_it_twice() => With(async b =>
    {
        var one = b.Write("one");
        b.Board.Silent.Add(FrameKind.GroupRequest);
        await Says("Your device didn't answer.", () => b.Round());
        b.Board.Silent.Clear();
        await b.Round();
        await b.Round(20);
        Assert.Equal((GroupFailure.NotConfirmed, true, 0), (one.Failure, one.Final, b.Groups.Sent.Count));
        // The app ends between the device's taking and its answer: the same.
        b.Write("two");
        ChatBook? kept = null;
        b.OnSave = () => kept ??= JsonSerializer.Deserialize<ChatBook>(JsonSerializer.Serialize(b.Book));
        await b.Round();
        b.OnSave = null;
        b.Book = kept!;
        b.Restart();
        await b.Round();
        Assert.Equal((GroupFailure.NotConfirmed, 1), (b.Crew.Texts[^1].Failure, b.Groups.Sent.Count));
    });

    [Fact]
    public Task What_the_device_does_not_take_waits_here_or_is_over() => With(async b =>
    {
        b.Groups.SendStatus = GroupStatus.Unavailable;
        var one = b.Write("one");
        await b.Round();
        Assert.True(one.Here);
        b.Groups.SendStatus = GroupStatus.Ok;
        await b.Round();
        Assert.Empty(b.Groups.Sent);
        await b.Round(6);
        Assert.Single(b.Groups.Sent);
        b.Groups.SendStatus = GroupStatus.Refused;
        var two = b.Write("two");
        await b.Round(3);
        await b.Round();
        Assert.Equal(GroupFailure.Refused, two.Failure);
        b.Groups.SendStatus = GroupStatus.Ok;
        foreach (var (noPair, why) in new[] { (0, GroupFailure.NobodyElse), (3, GroupFailure.NobodyConnected) })
        {
            b.Groups.Recipients = (0, noPair);
            var t = b.Write("x");
            await b.Round();
            Assert.Equal((why, true), (t.Failure, t.Final));
        }
    });

    [Theory]
    [InlineData(true)] // the device says that it can't tell
    [InlineData(false)] // no answer at all
    public Task A_text_that_may_be_out_goes_again_only_when_the_person_says_so(bool answers) => With(async b =>
    {
        async Task Unclear(double after = 0)
        {
            var was = b.Crew.Texts.Count(t => t.Failure == GroupFailure.NotConfirmed);
            if (answers)
            {
                b.Groups.SendStatus = GroupStatus.Uncertain;
                await b.Round(after);
                b.Groups.SendStatus = GroupStatus.Ok;
            }
            else
            {
                b.Board.Silent.Add(FrameKind.GroupRequest);
                await Says("Your device didn't answer.", () => b.Round(after));
                b.Board.Silent.Clear();
            }
            Assert.Equal(was + 1, b.Crew.Texts.Count(t => t.Failure == GroupFailure.NotConfirmed));
        }
        List<string> Sent() => [.. b.Groups.Sent.Select(s => s.Text)];

        b.Write("one");
        b.Write("two");
        await Unclear();
        for (var i = 0; i < 40; i++) await b.Round(60); // far longer than any wait
        Assert.Equal(["two"], Sent()); // the next one is not blocked, the unclear one stays
        b.Write("three");
        await Unclear(3);
        var (four, five) = (b.Write("four"), b.Write("five"));
        for (var i = 0; i < 40; i++) await b.Round(60);
        Assert.Equal((true, Shown.Queued, Shown.Queued), (b.Crew.Held, b.Says(four), b.Says(five)));
        Assert.Equal(["two"], Sent());
        Assert.True(GroupClient.Edit(b.Crew, four.Id, "four, changed"));
        b.Restart(); // still for the person to choose
        await b.Round();
        await b.Round(60);
        Assert.Equal(["two"], Sent());
        var one = b.Crew.Texts.Single(t => t.Text == "one");
        Assert.True(b.Client.SendAgain(b.Crew, one.Id));
        Assert.False(b.Client.SendAgain(b.Crew, one.Id)); // a second click
        for (var i = 0; i < 5; i++) await b.Round(3);
        Assert.Equal(["two", "one", "four, changed", "five"], Sent());
        Assert.True(GroupClient.Remove(b.Crew, b.Crew.Texts.Single(t => t.Text == "three").Id));
        Assert.False(GroupClient.Remove(b.Crew, b.Crew.Texts[0].Id)); // only one that waits for a choice
        Assert.Equal(["two", "one", "four, changed", "five"], b.Crew.Texts.Select(t => t.Text));
    });

    [Fact]
    public Task A_text_the_device_did_not_take_goes_by_itself_later_and_later_and_not_for_ever() => With(async b =>
    {
        int Asked() => b.Groups.Asked.Count(o => o == GroupOp.Send);
        b.Groups.SendStatus = GroupStatus.Stale;
        var (one, two) = (b.Write("one"), b.Write("two"));
        await b.Round();
        Assert.Equal((Shown.Queued, Shown.Queued, false), (b.Says(one), b.Says(two), b.Crew.Held));
        var tried = new List<int>();
        for (var at = 5; at <= 900; at += 5)
        {
            var before = Asked();
            await b.Round(5);
            if (Asked() > before) tried.Add(at);
        }
        Assert.Equal([5, 15, 35, 75, 155, 315, 615], tried);
        b.Restart();
        await b.Round();
        one = b.Crew.Texts[0];
        Assert.Equal((Shown.Queued, 9), (b.Says(one), one.Declined));
        b.Groups.SendStatus = GroupStatus.Ok;
        await b.Round(300);
        await b.Round(3);
        Assert.Equal(["one", "two"], b.Groups.Sent.Select(s => s.Text));

        b.Groups.SendStatus = GroupStatus.Stale;
        var three = b.Write("three");
        await b.Round(3);
        three.Waited = GroupClient.GiveUpAfter - TimeSpan.FromSeconds(1);
        await b.Round(301);
        Assert.Equal((GroupFailure.NotTaken, true, false), (three.Failure, three.Final, b.Crew.Held));
        b.Groups.SendStatus = GroupStatus.Ok;
        Assert.True(b.Client.SendAgain(b.Crew, three.Id));
        await b.Round();
        Assert.Equal("three", b.Groups.Sent[^1].Text);
    });

    [Fact]
    public Task Texts_after_one_that_was_given_up_wait_for_the_person() => With(async b =>
    {
        List<string> Sent() => [.. b.Groups.Sent.Select(s => s.Text)];
        async Task<GroupText> GivenUp(string text)
        {
            b.Groups.SendStatus = GroupStatus.Stale;
            var t = b.Write(text);
            await b.Round(3);
            t.Waited = GroupClient.GiveUpAfter - TimeSpan.FromSeconds(1);
            await b.Round(301);
            Assert.Equal(GroupFailure.NotTaken, t.Failure);
            b.Groups.SendStatus = GroupStatus.Ok;
            return t;
        }
        var one = await GivenUp("one");
        var two = b.Write("two");
        for (var i = 0; i < 40; i++) await b.Round(60);
        b.Restart();
        for (var i = 0; i < 5; i++) await b.Round(60);
        Assert.Equal((Shown.Queued, true, true), (b.Says(b.Crew.Texts[1]), b.Crew.Stopped, b.Crew.Blocked));
        Assert.Empty(Sent());
        Assert.True(b.Client.SendAgain(b.Crew, one.Id));
        for (var i = 0; i < 3; i++) await b.Round(3);
        Assert.Equal(["one", "two"], Sent());
        var three = await GivenUp("three");
        b.Write("four");
        await b.Round(3);
        Assert.Equal(2, Sent().Count);
        Assert.True(GroupClient.Remove(b.Crew, three.Id));
        await b.Round(3);
        Assert.Equal(["one", "two", "four"], Sent());
        // Need assistance that was given up holds up nobody.
        await GivenUp(Urgent.Text);
        Assert.False(b.Crew.Blocked);
        b.Write("five");
        await b.Round(3);
        Assert.Equal("five", Sent()[^1]);
    });

    [Fact]
    public Task Need_assistance_goes_before_everything_that_waits() => With(async b =>
    {
        List<string> Sent() => [.. b.Groups.Sent.Select(s => s.Text)];
        b.Groups.Reached = (0, 0);
        b.Write("one");
        await b.Round();
        for (var i = 0; i < 10; i++) b.Write($"{i}");
        Assert.True(b.Crew.Full); // not turned away, and not behind the one nobody has
        var urgent = b.Write(Urgent.Text);
        Assert.Equal(Shown.Sending, b.Says(urgent));
        await b.Round(3);
        Assert.Equal(["one", Urgent.Text], Sent());
        b.Groups.Reached = (3, 0);
        await b.Round(12);
        await b.Round(3);
        Assert.Equal("0", Sent()[2]);
        foreach (var why in new[] { GroupFailure.NotConfirmed, GroupFailure.NotTaken }) // nor for the person's choice
        {
            b.Crew.Texts.Clear();
            b.Groups.Sent.Clear();
            for (uint i = 0; i < 2; i++) b.Crew.Texts.Add(new GroupText { Id = 900 + i, Mine = true, Text = "old", Final = true, Failure = why });
            b.Write("waits");
            b.Write(Urgent.Text);
            for (var i = 0; i < 4; i++) await b.Round(60);
            Assert.Equal([Urgent.Text], Sent());
        }
    });

    [Fact]
    public Task An_answer_to_a_call_goes_before_the_waiting_ones_and_waits_for_no_choice_about_them() => With(async b =>
    {
        List<string> Sent() => [.. b.Groups.Sent.Select(s => s.Text)];
        b.Groups.Reached = (0, 0);
        b.Write("one");
        await b.Round();
        for (var i = 0; i < 10; i++) b.Write($"{i}");
        var answer = b.Write(Calls.HelpComes);
        b.Client.Write(b.Crew, Calls.HelpComes);
        Assert.Equal((1, Shown.Queued), (b.Crew.Texts.Count(t => t.Text == Calls.HelpComes), b.Says(answer)));
        await b.Round(3);
        Assert.Equal(["one"], Sent()); // nobody has that one yet
        b.Groups.Reached = (3, 0);
        await b.Round(12);
        await b.Round(3);
        Assert.Equal(Calls.HelpComes, Sent()[1]);
        b.Crew.Texts.Clear();
        b.Groups.Sent.Clear();
        b.Crew.Texts.Add(new GroupText { Id = 900, Mine = true, Text = "old", Final = true, Failure = GroupFailure.NotTaken });
        var waits = b.Write("waits");
        answer = b.Write(Calls.OnMyWay);
        Assert.Equal((Shown.Queued, Shown.Sending), (b.Says(waits), b.Says(answer)));
        for (var i = 0; i < 4; i++) await b.Round(3);
        Assert.Equal([Calls.OnMyWay], Sent());
    });

    [Fact]
    public Task A_call_takes_back_an_im_ok_that_never_left_and_is_new_after_one_that_did() => With(async b =>
    {
        int Count(string text) => b.Crew.Texts.Count(t => t.Text == text);
        b.Groups.Reached = (0, 0);
        b.Write("one");
        await b.Round();
        b.Write(Calls.Mistake);
        b.Write(Urgent.Text);
        Assert.Equal((0, 1), (Count(Calls.Mistake), Count(Urgent.Text)));
        await b.Round(3);
        b.Crew.Texts.Add(new GroupText { Id = 900, Mine = true, Text = Calls.Ok, Number = 77 }); // this one is out
        b.Write(Urgent.Text);
        Assert.Equal((1, 2), (Count(Calls.Ok), Count(Urgent.Text)));
        b.Client.Write(b.Crew, Urgent.Text);
        Assert.Equal(2, Count(Urgent.Text));
    });

    [Theory]
    [InlineData(GroupStatus.Stale, true)] // urgent texts hold every place
    [InlineData(GroupStatus.Unavailable, true)]
    [InlineData(GroupStatus.Missing, true)]
    [InlineData(GroupStatus.Stale, false)] // the ordinary text was there first
    public Task A_place_that_becomes_free_is_for_need_assistance(GroupStatus none, bool urgentFirst) => With(async b =>
    {
        int Asked() => b.Groups.Asked.Count(o => o == GroupOp.Send);
        b.Groups.SendStatus = none;
        var one = urgentFirst ? null : b.Write("one");
        var urgent = b.Write(Urgent.Text);
        await b.Round();
        one ??= b.Write("one");
        Assert.Equal((1, Shown.Queued, true), (Asked(), b.Says(one), b.Crew.Blocked));
        for (var i = 0; i < 3 && none == GroupStatus.Stale; i++) await b.Round(20); // the next try is 40 s away
        var before = Asked();
        b.Groups.SendStatus = GroupStatus.Ok; // a place is free
        for (var i = 0; i < 2; i++) await b.Round(2);
        Assert.Equal((before, Shown.Queued), (Asked(), b.Says(one)));
        await b.Round(40);
        Assert.Equal([Urgent.Text], b.Groups.Sent.Select(s => s.Text));
        Assert.True(urgent.Number > 0);
        await b.Round(3);
        await b.Round(3);
        Assert.Equal([Urgent.Text, "one"], b.Groups.Sent.Select(s => s.Text));
    });

    [Fact]
    public Task Need_assistance_that_is_given_up_lets_the_others_go() => With(async b =>
    {
        b.Groups.SendStatus = GroupStatus.Stale;
        var urgent = b.Write(Urgent.Text);
        var one = b.Write("one");
        await b.Round();
        urgent.Waited = GroupClient.GiveUpAfter - TimeSpan.FromSeconds(1);
        Assert.Equal(Shown.Queued, b.Says(one));
        await b.Round(6);
        Assert.Equal((GroupFailure.NotTaken, Shown.Sending), (urgent.Failure, b.Says(one)));
        b.Groups.SendStatus = GroupStatus.Ok;
        await b.Round();
        Assert.Equal(["one"], b.Groups.Sent.Select(s => s.Text));
        await b.Round(3);
        Assert.False(b.Crew.Blocked);
    });

    [Theory]
    [InlineData(GroupStatus.Stale)]
    [InlineData(GroupStatus.Unavailable)]
    public Task Need_assistance_again_tries_the_waiting_one_at_once(GroupStatus none) => With(async b =>
    {
        int Asked() => b.Groups.Asked.Count(o => o == GroupOp.Send);
        async Task<List<int>> Tried(int seconds)
        {
            var tried = new List<int>();
            for (var at = 1; at <= seconds; at++)
            {
                var before = Asked();
                await b.Round(1);
                if (Asked() > before) tried.Add(at);
            }
            return tried;
        }
        b.Groups.SendStatus = none;
        var urgent = b.Write(Urgent.Text);
        b.Write("one");
        await b.Round();
        if (none == GroupStatus.Stale) Assert.Equal([5, 15, 35, 75], await Tried(80));
        var before = Asked();
        b.Client.Write(b.Crew, "two"); // an ordinary one changes nothing
        await b.Round();
        Assert.Equal(before, Asked());
        b.Client.Write(b.Crew, Urgent.Text);
        await b.Round();
        Assert.Equal((before + 1, 1), (Asked(), b.Crew.Texts.Count(t => t.Urgent)));
        Assert.Equal(none == GroupStatus.Stale ? [5, 15] : [5, 10, 15], await Tried(15));
        b.Client.Write(b.Crew, Urgent.Text);
        b.Groups.SendStatus = GroupStatus.Ok;
        await b.Round();
        Assert.Equal([Urgent.Text], b.Groups.Sent.Select(s => s.Text));
        Assert.True(urgent.Number > 0);
    });

    [Theory]
    [InlineData(0)]
    [InlineData(20)]
    [InlineData(400)]
    public Task Need_assistance_is_given_up_after_the_same_time_however_often_it_is_asked_for(int every) => With(async b =>
    {
        b.Groups.SendStatus = GroupStatus.Stale;
        var urgent = b.Write(Urgent.Text);
        await b.Round();
        urgent.Waited = GroupClient.GiveUpAfter - TimeSpan.FromHours(2);
        var at = 0;
        for (; !urgent.Final && at < 3 * 3600; at += 5)
        {
            if (every > 0 && at % every == 0) b.Client.Write(b.Crew, Urgent.Text);
            await b.Round(5);
        }
        Assert.Equal(GroupFailure.NotTaken, urgent.Failure);
        Assert.InRange(at, 2 * 3600, 2 * 3600 + 305); // it is noticed at the next try
    });

    [Fact]
    public Task Need_assistance_again_adds_nothing_while_nobody_has_it() => With(async b =>
    {
        int Urgents() => b.Crew.Texts.Count(t => t.Urgent);
        void Again(int expected)
        {
            b.Client.Write(b.Crew, Urgent.Text);
            Assert.Equal(expected, Urgents());
        }
        b.Groups.Reached = (0, 0);
        Again(1); // not with the device yet
        Again(1);
        for (var i = 0; i < 60; i++)
        {
            await b.Round(60);
            Again(1);
        }
        Assert.Single(b.Groups.Sent);
        b.Groups.Reached = (1, 0); // one member has it
        await b.Round(12);
        Again(2);
        Again(2);
        b.Groups.Reached = (0, 3); // it failed for good
        await b.Round(3);
        await b.Round(12);
        Again(3);
        b.Groups.SendStatus = GroupStatus.Uncertain;
        await b.Round(3);
        Assert.Equal(GroupFailure.NotConfirmed, b.Crew.Texts[^1].Failure);
        var unclear = b.Crew.Texts[^1];
        b.Groups.SendStatus = GroupStatus.Stale;
        Again(4);
        await b.Round(3);
        Again(4); // the device does not take it yet
        Assert.False(b.Client.SendAgain(b.Crew, unclear.Id)); // the same words are on their way
        b.Crew.Texts[^1].Waited = GroupClient.GiveUpAfter - TimeSpan.FromSeconds(1);
        await b.Round(301);
        Assert.Equal(GroupFailure.NotTaken, b.Crew.Texts[^1].Failure);
        Assert.True(b.Client.SendAgain(b.Crew, unclear.Id));
        Again(4);
    });

    [Fact]
    public Task The_queue_has_ten_places_and_only_waiting_texts_change() => With(async b =>
    {
        b.Groups.Reached = (0, 0);
        var first = b.Write("first");
        await b.Round();
        var waiting = Enumerable.Range(0, 10).Select(i => b.Write($"{i}")).ToList();
        Assert.Equal("Queue is full", Assert.Throws<BoardException>(() => b.Write("more")).Message);
        Assert.True(GroupClient.Edit(b.Crew, waiting[0].Id, "changed"));
        Assert.False(GroupClient.Edit(b.Crew, first.Id, "changed"));
        Assert.True(GroupClient.Delete(b.Crew, waiting[1].Id, false));
        Assert.False(GroupClient.Delete(b.Crew, first.Id, false));
        Assert.NotNull(GroupClient.Refusal(new string('é', 41)));
        Assert.Null(GroupClient.Refusal(new string('é', 40)));
        b.Groups.Reached = (1, 0);
        for (var i = 0; i < 12; i++) await b.Round(3);
        Assert.Equal(["first", "changed", "2"], b.Groups.Sent.Take(3).Select(s => s.Text));
    });

    [Fact]
    public Task Received_texts_are_saved_before_the_device_may_drop_them_and_shown_once() => With(async b =>
    {
        b.Groups.Says(Ridge, 11, 7, "At the pass", missing: 2);
        b.Groups.Says(Ridge, 12, 4, "Same here", conflict: true);
        b.OnSave = () => throw new BoardException(BoardProblem.Chat, "disk full");
        await Says("disk full", () => b.Round());
        await Says("disk full", () => b.Round());
        Assert.Equal(0u, b.Groups.MayDrop);
        b.OnSave = null;
        await b.Round();
        Assert.Equal([("Marko", "At the pass", 2, false), ("Ana", "Same here", 0, true)], b.Crew.Texts.Select(t => (b.Crew.NameOf(t), t.Text, t.MissingBefore, t.Conflict)));
        Assert.Equal(2, b.Crew.Unread);
        b.Restart(); // asked from the start again
        await b.Round();
        b.Groups.Boot++; // and after a restart of the device
        await b.Round();
        Assert.Equal(2, b.Crew.Texts.Count);
        b.Groups.Says(Ridge, 11, 8, "Down again");
        await b.Round();
        Assert.Equal("Down again", b.Crew.Texts[^1].Text);
    });

    [Fact]
    public Task Joining_follows_the_devices_until_the_group_is_listed() => With(async b =>
    {
        foreach (var s in new[] { JoinStep.Waiting, JoinStep.ReviewCode, JoinStep.Saving, JoinStep.Joined }) b.Groups.JoinSteps.Enqueue(s);
        var said = new List<string>();
        var invite = FakeGroups.Invite(Ridge, "Ridge Crew", LocationRule.Preferred);
        var key = await b.Client.JoinAsync(b.Session, invite, said.Add);
        Assert.Equal((b.Crew.Key, true), (key, invite.SequenceEqual(b.Groups.Uploaded)));
        Assert.Equal([GroupClient.Joining(JoinStep.Waiting), GroupClient.Joining(JoinStep.ReviewCode), GroupClient.Joining(JoinStep.Saving), GroupClient.Joining(JoinStep.Joined)], said);
        await Says("Your device is in this group already.", () => b.Client.JoinAsync(b.Session, invite, said.Add));
    }, group: false);

    [Fact]
    public Task Joining_says_why_it_cannot_be() => With(async b =>
    {
        Task Join(LocationRule rule = LocationRule.Off) => b.Client.JoinAsync(b.Session, FakeGroups.Invite(9, "Lake", rule), _ => { });
        await Says("This group requires location sharing, which this app doesn't have yet.", () => Join(LocationRule.Required));
        b.Groups.JoinStatus = GroupStatus.Stale;
        await Says("This invitation was already used, has expired, or is for a group this device already has. Ask for a new one.", () => Join());
        b.Groups.JoinStatus = GroupStatus.Ok;
        b.Groups.JoinSteps.Enqueue(JoinStep.Failed);
        await Says(GroupClient.NotFinished, () => Join());
        for (var i = 0; i < 4; i++) b.Groups.Slots[i] ??= new FakeGroups().Add(0, (ulong)i + 20, $"Group {i}", ("Marko", 11), ("Nina", FakeGroups.Own));
        await Says(GroupClient.Full, () => Join());
    });

    [Fact]
    public Task A_new_group_can_be_shared_with_a_code() => With(async b =>
    {
        b.Groups.CreateStatus = GroupStatus.RecordsFull;
        await Says("This device has kept records of too many groups. A device reset clears them.", () => b.Client.CreateAsync(b.Session, "Lake", LocationRule.Off));
        b.Groups.CreateStatus = GroupStatus.Ok;
        var key = await b.Client.CreateAsync(b.Session, "Lake Weekend", LocationRule.Preferred);
        var group = b.Book.Group(key)!;
        Assert.Equal(("Lake Weekend", LocationRule.Preferred, true, "Nina"), (group.Name, group.Rule, group.Administers, group.You!.Name));
        var invite = GroupInvite.Decode(GroupInvite.Bytes(await b.Client.InviteAsync(b.Session, group))!)!;
        Assert.Equal((group.Id, "Lake Weekend"), (invite.Group, invite.Label));
        b.Groups.Side = JoinSide.Admin;
        b.Groups.JoinSteps.Enqueue(JoinStep.Waiting);
        Assert.Equal(JoinStep.Waiting, await b.Client.InvitedAsync(b.Session, group));
        b.Groups.InviteStatus = GroupStatus.Refused;
        await Says("Your device can't invite to this group now. Only the administrator's device invites, and a group holds six people.",
            () => b.Client.InviteAsync(b.Session, group));
    }, group: false);

    [Fact]
    public Task Leaving_ending_and_clearing_keep_the_messages() => With(async b =>
    {
        b.Groups.Reached = (1, 0);
        var sent = b.Write("sent");
        await b.Round();
        await b.Round(3);
        var crew = b.Crew;
        b.Groups.LeaveStatus = GroupStatus.Uncertain;
        await Says("Couldn't leave the group. Try again.", () => b.Client.LeaveAsync(b.Session, crew));
        b.Groups.LeaveStatus = GroupStatus.Ok;
        await b.Client.LeaveAsync(b.Session, crew);
        Assert.Equal((true, false, GroupLeft.No), (crew.Leaving, crew.Ready, crew.Left));
        Assert.Throws<BoardException>(() => b.Write("too late"));
        await b.Client.StopHereAsync(b.Session, crew);
        Assert.Equal((false, GroupLeft.Gone, true, 2), (crew.Leaving, crew.Left, sent.Final, sent.Failed));
        Assert.False(b.Client.DeleteChat(crew));
        await b.Client.ClearAsync(b.Session, crew);
        Assert.Equal((null, 1), (crew.Scope, b.Book.Groups.Count));
        Assert.True(b.Client.DeleteChat(crew));
        var own = b.Book.Group(await b.Client.CreateAsync(b.Session, "Lake", LocationRule.Off))!;
        await b.Client.EndAsync(b.Session, own);
        Assert.Equal(GroupLeft.Ended, own.Left);
        await b.Client.ClearAsync(b.Session, own);
        Assert.Empty(b.Book.Groups); // nothing was written in it
    });

    [Fact]
    public Task A_group_that_changed_meanwhile_is_read_again() => With(async b =>
    {
        b.Groups.Slots[1]!.Version = 6;
        b.Groups.Slots[1]!.Sign();
        await Says("The group changed. Look again and repeat it.", () => b.Client.LeaveAsync(b.Session, b.Crew));
        await b.Client.LeaveAsync(b.Session, b.Crew);
        Assert.True(b.Crew.Leaving);
    });

    [Fact]
    public Task A_device_without_groups_is_not_asked() => With(async b =>
    {
        await using var old = new Bench();
        old.Board.Features = 1UL << 5;
        await old.Session.ConnectAsync();
        await old.Round();
        Assert.Equal((false, 0), (old.Client.Available, old.Groups.Asked.Count));
        b.Groups.DiscoverStatus = GroupStatus.Unavailable;
        await b.Round(16);
        Assert.False(b.Client.Available);
        Assert.Single(b.Book.Groups);
    });

    [Fact]
    public void Files_from_before_groups_still_open()
    {
        var book = JsonSerializer.Deserialize<ChatBook>("""{"Chats":[],"Contacts":[],"NextId":5}""")!;
        Assert.Equal((0, 0), (book.Groups.Count, book.GroupSeen.Count));
    }
}
