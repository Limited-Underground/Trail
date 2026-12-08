using System.Buffers.Binary;
using System.Reflection;
using System.Text;

using OpenTrail.Simulator.Core;

// Console messaging over the local link: the profile 5 records against the
// shared fixtures the firmware (and, for direct records, Android) also check,
// the link's negotiation rules, and a Console-to-Tracker run with a scripted Tracker.
internal static class ConsoleCompanionTests
{
    private static readonly Guid Attachment = new("04030201-0605-0807-090a-0b0c0d0e0f10");
    private const uint Session = 0x04030201;
    private const ulong Group = 0x0807060504030201;

    internal static int Run(Action<bool, string> expect)
    {
        var groups = 0;
        void Verify(string name, Action run)
        {
            groups++;
            try { run(); }
            catch (Exception error) { expect(false, $"Console messaging {name}: {error.Message}"); }
        }

        Verify("direct records match the shared OTDC fixture", () =>
        {
            var rows = Fixture("companion_direct_configuration_v1.tsv");
            Require(rows.Count >= 115, "direct vector count");
            foreach (var (name, type, accepted, bytes) in rows)
            {
                if (type == "command")
                {
                    var decoded = DirectRecordCodec.DecodeCommand(bytes);
                    Require((decoded is not null) == accepted, name + " acceptance");
                    if (decoded is not null) Require(DirectRecordCodec.EncodeCommand(decoded)!.SequenceEqual(bytes), name + " round trip");
                }
                else
                {
                    var decoded = DirectRecordCodec.DecodeResult(bytes);
                    Require((decoded is not null) == accepted, name + " acceptance");
                    if (decoded is not null) Require(DirectRecordCodec.EncodeResult(decoded)!.SequenceEqual(bytes), name + " round trip");
                }
            }
        });
        Verify("group message records match the shared OTGC fixture", () =>
        {
            var rows = Fixture("companion_group_messages_v1.tsv");
            Require(rows.Count >= 39, "group vector count");
            foreach (var (name, type, accepted, bytes) in rows)
            {
                if (type == "command")
                {
                    var decoded = GroupMessageCodec.DecodeCommand(bytes);
                    Require((decoded is not null) == accepted, name + " acceptance");
                    if (decoded is not null) Require(GroupMessageCodec.EncodeCommand(decoded)!.SequenceEqual(bytes), name + " round trip");
                }
                else
                {
                    var decoded = GroupMessageCodec.DecodeResult(bytes);
                    Require((decoded is not null) == accepted, name + " acceptance");
                    if (decoded is not null) Require(GroupMessageCodec.EncodeResult(decoded)!.SequenceEqual(bytes), name + " round trip");
                }
            }
        });
        Verify("profile 5 record framing", () =>
        {
            var payload = GroupMessageCodec.EncodeCommand(new(GroupMessageOp.Read))!;
            var record = ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.GroupCommand, Session, 1, payload))!;
            // OTC0, minor 5, kind 0x0b, session, exchange 1, fragment 0 of 1, 12 payload bytes, OTGC read after 0.
            Require(Convert.ToHexString(record).Equals(
                "4F54433000050B00010203040100000000010C004F544743010B000000000000", StringComparison.Ordinal), "record bytes");
            Require(ConsoleRecordCodec.Decode(record) is { Session: Session, Exchange: 1 }, "decode");
            Require(ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.GroupCommand, 0, 1, payload)) is null, "zero session");
            Require(ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.GroupCommand, Session, 0, payload)) is null, "zero exchange");
            Require(ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.GroupResult, Session, 1, payload)) is null, "command as result");
            Require(ConsoleRecordCodec.Encode(new(0x0b, Session, 1, new byte[8])) is null, "unknown payload");
            var trailing = record.Concat(new byte[] { 0 }).ToArray();
            Require(ConsoleRecordCodec.Decode(trailing) is null, "trailing byte");
            var invite = (byte[])record.Clone();
            invite[25] = 5; // group invite: phone-only for now
            Require(ConsoleRecordCodec.Decode(invite) is null, "group setup stays on the phone");
        });
        Verify("link negotiates messaging and consent", () =>
        {
            var pair = Connect(LocalLinkMessaging.MessagesAndConsent, LocalLinkMessaging.Messages);
            Require(pair.Panel.MessagesNegotiated && !pair.Panel.ConsentNegotiated, "intersection keeps consent off");
            Require(pair.Panel.SessionNonce == Session && pair.Tracker.SessionNonce == Session, "session from attachment");
            var read = Direct(DirectOp.Read, 1);
            Require(pair.Panel.TryQueueRecord(read, 1) == LocalLinkWrite.Queued, "message traffic allowed");
            pair = Connect(LocalLinkMessaging.MessagesAndConsent, LocalLinkMessaging.Messages);
            var accept = Record(ConsoleRecordCodec.DirectCommand, 1,
                DirectRecordCodec.EncodeCommand(new(DirectOp.Accept, Peer: Fill(1), Scope: Fill(2)))!);
            Require(pair.Panel.TryQueueRecord(accept, 1) == LocalLinkWrite.InvalidRecord, "consent refused without the bit");
            pair = Connect(LocalLinkMessaging.MessagesAndConsent, LocalLinkMessaging.MessagesAndConsent);
            Require(pair.Panel.ConsentNegotiated && pair.Panel.TryQueueRecord(accept, 1) == LocalLinkWrite.Queued, "consent allowed");
            pair = Connect(LocalLinkMessaging.None, LocalLinkMessaging.MessagesAndConsent);
            Require(!pair.Panel.MessagesNegotiated && pair.Panel.TryQueueRecord(read, 1) == LocalLinkWrite.InvalidRecord,
                "older Console without messaging");
            var bad = LocalLinkCodec.Encode(new(LocalLinkKind.Hello, Guid.Empty, 0, [1, 1, 0, 6, 148, 0, 21, 0]));
            var tracker = new ConsoleLocalLink(LocalLinkRole.Tracker, new FakeAdmission(), messaging: LocalLinkMessaging.MessagesAndConsent);
            tracker.Receive(bad, 0, tracker.CallbackGeneration);
            Require(tracker.LastReset == LocalLinkReset.InvalidFrame, "consent without messages is not a valid offer");
        });
        Verify("link binds records to session, direction and exchange split", () =>
        {
            var pair = Connect(LocalLinkMessaging.Messages, LocalLinkMessaging.Messages);
            var other = Record(ConsoleRecordCodec.DirectCommand, 1, DirectRecordCodec.EncodeCommand(new(DirectOp.Read, Slot: 1))!, Session + 1);
            Require(pair.Panel.TryQueueRecord(other, 1) == LocalLinkWrite.InvalidRecord, "other session");
            var high = Record(ConsoleRecordCodec.DirectCommand, LocalLinkCodec.TrackerEventExchange,
                DirectRecordCodec.EncodeCommand(new(DirectOp.Read, Slot: 1))!);
            Require(pair.Panel.TryQueueRecord(high, 1) == LocalLinkWrite.InvalidRecord, "Console used the event range");
            var result = Record(ConsoleRecordCodec.DirectResult, 1, DirectRecordCodec.EncodeResult(new(DirectOp.Review, DirectStatus.Busy))!);
            Require(pair.Panel.TryQueueRecord(result, 1) == LocalLinkWrite.InvalidRecord, "Console sent a result");
            var eventLow = Record(ConsoleRecordCodec.DirectResult, 1, DirectRecordCodec.EncodeResult(
                new(DirectOp.Received, DirectStatus.Ok, 1, Generation: 9, MessageId: 1, Text: "hi"u8.ToArray(), SenderId: 5))!);
            Require(pair.Tracker.TryQueueRecord(eventLow, 1) == LocalLinkWrite.InvalidRecord, "event outside the event range");
            var eventHigh = Record(ConsoleRecordCodec.DirectResult, LocalLinkCodec.TrackerEventExchange, DirectRecordCodec.EncodeResult(
                new(DirectOp.Received, DirectStatus.Ok, 1, Generation: 9, MessageId: 1, Text: "hi"u8.ToArray(), SenderId: 5))!);
            Require(pair.Tracker.TryQueueRecord(eventHigh, 1) == LocalLinkWrite.Queued, "event in the event range");
            // A Tracker that sends a record outside the rules closes the link at the Console.
            pair = Connect(LocalLinkMessaging.Messages, LocalLinkMessaging.Messages);
            pair.Panel.Receive(LocalLinkCodec.Encode(new(LocalLinkKind.Data, Attachment, 1, eventLow)), 1, pair.Panel.CallbackGeneration);
            Require(pair.Panel.LastReset == LocalLinkReset.InvalidFrame, "Console closes on a misplaced event");
            // Attachments whose session would be zero are never admitted.
            var zero = new ConsoleLocalLink(LocalLinkRole.Tracker, new FakeAdmission(), newAttachment: () => new Guid("00000000-0605-0807-090a-0b0c0d0e0f10"));
            zero.Receive(LocalLinkCodec.Encode(new(LocalLinkKind.Hello, Guid.Empty, 0, [1, 1, 0, 6, 148, 0, 5, 0])), 0, zero.CallbackGeneration);
            Require(zero.LastReset == LocalLinkReset.AdmissionRefused, "zero session refused");
        });
        Verify("group texts end to end", () =>
        {
            var run = new Harness();
            run.Tracker.SendResult = new(Group, 7, 3, 0, 0, 1);
            run.Exchange(run.Client.SendGroupText(Group, "Meet at the ridge")!);
            var sent = run.Client.GroupThread(Group).Single();
            Require(sent is { State: ConsoleSendState.Sent, Number: 7, Counts.Total: 3, Counts.NoPair: 1 }, "sent to three");
            run.Tracker.DeliveryResult = new(Group, 7, 3, 2, 1, 1);
            run.Exchange(run.Client.CheckGroupDelivery(Group, 7)!);
            Require(run.Client.GroupThread(Group).Single().State == ConsoleSendState.Partial, "two delivered, one gave up");
            Require(run.Tracker.Seen.Select(s => s[0..1]).SequenceEqual(new[] { "S", "D" }), "Tracker saw send then delivery");
            Require(run.Tracker.Seen[0] == "S:Meet at the ridge", "text crossed unchanged");

            run.Tracker.Inbox.Add(new(1, 1, Group, Fill(8, 8), 4, false, 0, "On my way"u8.ToArray()));
            run.Tracker.Inbox.Add(new(1, 2, Group, Fill(9, 8), 2, true, 1, "Late"u8.ToArray()));
            while (run.Client.HasNewerMessages) run.Exchange(run.Client.ReadGroupMessages()!);
            var thread = run.Client.GroupThread(Group);
            Require(thread.Count == 3 && thread[1].Text == "On my way" && thread[2] is { Conflict: true, MissingBefore: 1 }, "received in order");
            Require(run.Tracker.Seen.Count(s => s.StartsWith("R:")) == 3 && run.Tracker.Seen.Last() == "R:2", "reads continue after the last serial");

            run.Tracker.Boot = 2;
            run.Tracker.Inbox.Clear();
            run.Tracker.Inbox.Add(new(2, 1, Group, Fill(8, 8), 5, false, 0, "After restart"u8.ToArray()));
            run.Tracker.Inbox.Add(new(2, 2, Group, Fill(8, 8), 6, false, 0, "Again"u8.ToArray()));
            run.Tracker.Inbox.Add(new(2, 3, Group, Fill(8, 8), 7, false, 0, "Third"u8.ToArray()));
            // The Console's cursor is still 2 from before the restart.
            run.Exchange(run.Client.ReadGroupMessages()!);
            Require(run.Client.BoardRestarted, "restart noticed");
            while (run.Client.HasNewerMessages) run.Exchange(run.Client.ReadGroupMessages()!);
            var texts = run.Client.GroupThread(Group).Where(e => !e.Outgoing).Select(e => e.Text).ToArray();
            Require(texts.SequenceEqual(new[] { "On my way", "Late", "After restart", "Again", "Third" }),
                "after a restart the Console reads again from the oldest kept: " + string.Join("|", texts));
        });
        Verify("sustained reading at line rate keeps the link up", () =>
        {
            var run = new Harness();
            for (uint serial = 1; serial <= 40; serial++)
                run.Tracker.Inbox.Add(new(1, serial, Group, Fill(8, 8), serial, false, 0, Fill((byte)'a', 80)));
            var start = run.Now;
            while (run.Client.HasNewerMessages) run.Exchange(run.Client.ReadGroupMessages()!);
            Require(run.Client.GroupThread(Group).Count == 40, "all 40 read");
            Require(run.Panel.State == LocalLinkState.LinkReady && run.Now - start > 1000,
                $"link stayed up over {run.Now - start} ms of traffic");
        });
        Verify("group refusals and limits", () =>
        {
            var run = new Harness();
            Require(run.Client.SendGroupText(Group, new string('x', 81)) is null && run.Client.GroupThread(Group).Count == 0, "81 bytes refused");
            Require(run.Client.SendGroupText(Group, new string('é', 41)) is null, "UTF-8 length counts bytes");
            Require(run.Client.SendGroupText(Group, new string('é', 40)) is not null, "80 bytes of UTF-8 allowed");
            run = new Harness();
            run.Tracker.SendStatus = GroupStatus.Missing;
            run.Exchange(run.Client.SendGroupText(Group, "Hello")!);
            Require(run.Client.GroupThread(Group).Single() is { State: ConsoleSendState.Refused, Refusal: GroupStatus.Missing }, "no such group");
            run.Tracker.SendStatus = GroupStatus.Uncertain;
            run.Exchange(run.Client.SendGroupText(Group, "Hello")!);
            Require(run.Client.GroupThread(Group)[1].State == ConsoleSendState.Unknown, "uncertain stays unknown");
        });
        Verify("direct conversation end to end", () =>
        {
            var run = new Harness();
            Require(run.Client.SendDirect(2, "Hi") is null, "no send before the conversation is read");
            run.Tracker.Conversations[2] = (DirectState.Ready, 77UL);
            run.Exchange(run.Client.ReadDirect(2)!);
            Require(run.Client.DirectConversation(2) == (DirectState.Ready, 77UL), "ready at generation 77");
            run.Exchange(run.Client.SendDirect(2, "Meet at the ridge")!);
            var sent = run.Client.DirectThread(2).Single();
            Require(sent is { State: ConsoleSendState.Sent, Generation: 77, MessageId: 1 }, "accepted by the Tracker");
            run.Event(new(DirectOp.Delivery, DirectStatus.Ok, 2, Generation: 77, MessageId: 1, Phase: DirectPhase.Delivered));
            Require(run.Client.DirectThread(2).Single().State == ConsoleSendState.Delivered, "delivered event");
            run.Event(new(DirectOp.Delivery, DirectStatus.Ok, 2, Generation: 77, MessageId: 1, Phase: DirectPhase.Unconfirmed));
            Require(run.Client.DirectThread(2).Single().State == ConsoleSendState.Delivered, "a final phase never goes back");
            run.Event(new(DirectOp.Received, DirectStatus.Ok, 2, Generation: 77, MessageId: 40, Text: "See you"u8.ToArray(), SenderId: 9));
            Require(run.Client.DirectThread(2).Last() is { Outgoing: false, Text: "See you" }, "received event");
            run.Event(new(DirectOp.Received, DirectStatus.Ok, 2, Generation: 76, MessageId: 41, Text: "old"u8.ToArray(), SenderId: 10));
            Require(run.Client.DirectThread(2).Count == 2, "an older generation is not shown");
            var replay = run.LastEvent!;
            run.Tracker.Push(replay);
            run.Pump();
            Require(run.Client.DirectThread(2).Count == 2, "a repeated event is not shown twice");

            run.Exchange(run.Client.SendDirect(2, "Second")!);
            run.Tracker.Conversations[2] = (DirectState.Ready, 78UL);
            run.Exchange(run.Client.ReadDirect(2)!);
            Require(run.Client.DirectThread(2).Last() is { Text: "Second", State: ConsoleSendState.Unknown },
                "a send on an ended generation becomes unknown");
            run.Tracker.SendDirectStatus = DirectStatus.Stale;
            run.Exchange(run.Client.SendDirect(2, "Third")!);
            Require(run.Client.DirectThread(2).Last() is { State: ConsoleSendState.Refused, Refusal: DirectStatus.Stale }, "stale refusal");
        });
        Verify("cut cable leaves sends unknown and never resends", () =>
        {
            var run = new Harness();
            var record = run.Client.SendGroupText(Group, "Lost")!;
            Require(run.Panel.TryQueueRecord(record, run.Now) == LocalLinkWrite.Queued, "queued");
            _ = run.Panel.TakeOutput(run.Now);
            run.Panel.Disconnect(run.Panel.CallbackGeneration);
            Require(run.Panel.Transfer == LocalLinkTransfer.Unknown, "the link cannot say");
            run.Client.LinkLost();
            Require(run.Client.GroupThread(Group).Single().State == ConsoleSendState.Unknown && run.Client.PendingCount == 0, "unknown, nothing pending");
            run.Reconnect(new Guid("14131211-0605-0807-090a-0b0c0d0e0f10"));
            Require(run.Client.Session == 0x14131211, "new session");
            var late = ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.GroupResult, Session, 1,
                GroupMessageCodec.EncodeResult(new(GroupMessageOp.Send, GroupStatus.Ok, new(Group, 9, 3, 0, 0, 0)))!))!;
            Require(run.Client.Receive(late) == ConsoleReceive.Stale, "an answer from the old session is ignored");
            Require(run.Client.GroupThread(Group).Single().State == ConsoleSendState.Unknown && run.Tracker.Seen.Count == 0, "no resend");
            run.Tracker.SendResult = new(Group, 9, 2, 0, 0, 0);
            run.Exchange(run.Client.SendGroupText(Group, "Again")!);
            Require(run.Client.GroupThread(Group)[1].State == ConsoleSendState.Sent, "works after reconnect");
        });
        Verify("results are matched to their own request", () =>
        {
            var run = new Harness();
            var read = run.Client.ReadDirect(3)!;
            var wrongOp = ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.DirectResult, Session, 1,
                DirectRecordCodec.EncodeResult(new(DirectOp.Review, DirectStatus.Busy))!))!;
            Require(run.Client.Receive(wrongOp) == ConsoleReceive.Invalid && run.Client.PendingCount == 1, "wrong operation");
            var unknownExchange = ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.DirectResult, Session, 9,
                DirectRecordCodec.EncodeResult(new(DirectOp.Read, DirectStatus.Busy))!))!;
            Require(run.Client.Receive(unknownExchange) == ConsoleReceive.Stale, "nobody asked");
            Require(read.Length > 0, "read issued");
            for (var i = 0; i < ConsoleConversationClient.MaxEntries + 5; i++) _ = run.Client.SendGroupText(Group, "n" + i);
            Require(run.Client.GroupThread(Group).Count == ConsoleConversationClient.MaxEntries &&
                run.Client.GroupThread(Group)[0].Text == "n5", "history is bounded to the newest");
        });
        return groups;
    }

    private sealed class Harness
    {
        internal readonly FakeTracker Tracker = new();
        internal readonly ConsoleConversationClient Client = new();
        internal ConsoleLocalLink Panel = null!;
        internal ConsoleLocalLink TrackerLink = null!;
        internal long Now = 1;
        internal byte[]? LastEvent;

        internal Harness() => Reconnect(Attachment);

        internal void Reconnect(Guid attachment)
        {
            var policy = new FakeAdmission();
            Panel = new ConsoleLocalLink(LocalLinkRole.Panel, policy, messaging: LocalLinkMessaging.Messages);
            TrackerLink = new ConsoleLocalLink(LocalLinkRole.Tracker, policy, newAttachment: () => attachment,
                messaging: LocalLinkMessaging.Messages);
            Require(Panel.Begin(Now), "begin");
            Pump();
            Require(Panel.MessagesNegotiated, "messaging negotiated");
            Client.Bind(Panel.SessionNonce);
            Tracker.Session = TrackerLink.SessionNonce;
        }

        internal ConsoleReceive? LastReceive;

        internal void Exchange(byte[] record)
        {
            Require(Panel.TryQueueRecord(record, Now) == LocalLinkWrite.Queued, "queue request");
            Pump();
            var request = TrackerLink.TakeRecord(Now) ?? throw new InvalidOperationException("request lost");
            LastReceive = null;
            Tracker.Push(Tracker.Handle(request));
            Pump();
            Require(LastReceive is ConsoleReceive.Applied or ConsoleReceive.Stale, $"reply applied: {LastReceive} panel {Panel.State}/{Panel.LastReset} tracker {TrackerLink.State}/{TrackerLink.LastReset} transfer {TrackerLink.Transfer}");
        }

        internal void Event(DirectResult r)
        {
            LastEvent = Tracker.Event(r);
            Tracker.Push(LastEvent);
            Pump();
        }

        internal void Pump()
        {
            for (var i = 0; i < 64; i++)
            {
                if (Tracker.Outbox.Count != 0 && TrackerLink.TryQueueRecord(Tracker.Outbox.Peek(), Now) == LocalLinkWrite.Queued)
                    Tracker.Outbox.Dequeue();
                var moved = false;
                if (Panel.TakeOutput(Now) is { } up) { Wire(up); TrackerLink.Receive(up, Now, TrackerLink.CallbackGeneration); moved = true; }
                if (TrackerLink.TakeOutput(Now) is { } down) { Wire(down); Panel.Receive(down, Now, Panel.CallbackGeneration); moved = true; }
                if (Panel.TakeRecord(Now) is { } pushed) { LastReceive = Client.Receive(pushed); moved = true; }
                if (!moved && Tracker.Outbox.Count == 0) return;
                Now++;
            }
            throw new InvalidOperationException("link did not settle");
        }

        // A frame takes its wire time at 115,200 baud, 8N1: ten bit times a byte.
        private void Wire(byte[] frame) => Now += Math.Max(1, (frame.Length * 10 * 1000 + 115199) / 115200);
    }

    // Answers like the Tracker's owners would, from scripted state. Wire shapes only.
    private sealed class FakeTracker
    {
        internal uint Session;
        internal uint Boot = 1;
        internal uint NextEvent = LocalLinkCodec.TrackerEventExchange;
        internal GroupDelivery SendResult = new(Group, 1, 1, 0, 0, 0);
        internal GroupDelivery DeliveryResult = new(Group, 1, 1, 1, 0, 0);
        internal GroupStatus SendStatus = GroupStatus.Ok;
        internal DirectStatus SendDirectStatus = DirectStatus.Ok;
        internal readonly List<GroupMessage> Inbox = [];
        internal readonly Dictionary<byte, (DirectState State, ulong Generation)> Conversations = new();
        internal readonly List<string> Seen = [];
        internal readonly Queue<byte[]> Outbox = new();

        internal byte[] Handle(byte[] bytes)
        {
            var record = ConsoleRecordCodec.Decode(bytes) ?? throw new InvalidOperationException("bad record");
            Require(record.Session == Session, "Tracker saw another session");
            byte[] payload;
            if (record.Kind == ConsoleRecordCodec.GroupCommand)
            {
                var c = GroupMessageCodec.DecodeCommand(record.Payload)!;
                payload = c.Op switch
                {
                    GroupMessageOp.Send => Send(c),
                    GroupMessageOp.Delivery => Answer(c.Op, "D:" + c.Number, new(c.Op, GroupStatus.Ok, DeliveryResult)),
                    _ => Read(c.After),
                };
                return ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.GroupResult, Session, record.Exchange, payload))!;
            }
            var d = DirectRecordCodec.DecodeCommand(record.Payload)!;
            Seen.Add(d.Op + ":" + d.Slot);
            var result = d.Op switch
            {
                DirectOp.Read when Conversations.TryGetValue(d.Slot, out var c) =>
                    new DirectResult(d.Op, DirectStatus.Ok, d.Slot, c.State, c.Generation, Fill(1), Fill(2)),
                DirectOp.Read => new DirectResult(d.Op, DirectStatus.Ok, d.Slot),
                DirectOp.Send => new DirectResult(d.Op,
                    Conversations.TryGetValue(d.Slot, out var c) && c.Generation == d.Generation ? SendDirectStatus : DirectStatus.Stale),
                _ => new DirectResult(d.Op, DirectStatus.Unavailable),
            };
            return ConsoleRecordCodec.Encode(new(ConsoleRecordCodec.DirectResult, Session, record.Exchange,
                DirectRecordCodec.EncodeResult(result)!))!;
        }

        internal byte[] Event(DirectResult r) => ConsoleRecordCodec.Encode(
            new(ConsoleRecordCodec.DirectResult, Session, NextEvent++, DirectRecordCodec.EncodeResult(r)!))!;

        internal void Push(byte[] record) => Outbox.Enqueue(record);

        private byte[] Send(GroupCommand c)
        {
            Seen.Add("S:" + Encoding.UTF8.GetString(c.Text!));
            return GroupMessageCodec.EncodeResult(SendStatus == GroupStatus.Ok
                ? new(c.Op, GroupStatus.Ok, SendResult)
                : new(c.Op, SendStatus))!;
        }

        private byte[] Answer(GroupMessageOp op, string seen, GroupResult result)
        {
            Seen.Add(seen);
            return GroupMessageCodec.EncodeResult(result)!;
        }

        private byte[] Read(uint after)
        {
            Seen.Add("R:" + after);
            var next = Inbox.Where(m => m.Boot == Boot && m.Serial > after).OrderBy(m => m.Serial).FirstOrDefault();
            return GroupMessageCodec.EncodeResult(next is null
                ? new(GroupMessageOp.Read, GroupStatus.Missing)
                : new(GroupMessageOp.Read, GroupStatus.Ok, Message: next))!;
        }
    }

    private static (ConsoleLocalLink Panel, ConsoleLocalLink Tracker) Connect(LocalLinkMessaging panel, LocalLinkMessaging tracker)
    {
        var policy = new FakeAdmission();
        var p = new ConsoleLocalLink(LocalLinkRole.Panel, policy, messaging: panel);
        var t = new ConsoleLocalLink(LocalLinkRole.Tracker, policy, newAttachment: () => Attachment, messaging: tracker);
        Require(p.Begin(0), "begin");
        for (var i = 0; i < 4; i++)
        {
            if (p.TakeOutput(0) is { } a) t.Receive(a, 0, t.CallbackGeneration);
            if (t.TakeOutput(0) is { } b) p.Receive(b, 0, p.CallbackGeneration);
        }
        Require(p.State == LocalLinkState.LinkReady && t.State == LocalLinkState.LinkReady, "handshake");
        return (p, t);
    }

    private static byte[] Direct(DirectOp op, byte slot) =>
        Record(ConsoleRecordCodec.DirectCommand, 1, DirectRecordCodec.EncodeCommand(new(op, Slot: slot))!);

    private static byte[] Record(byte kind, uint exchange, byte[] payload, uint session = Session) =>
        ConsoleRecordCodec.Encode(new(kind, session, exchange, payload)) ?? throw new InvalidOperationException("record");

    private static byte[] Fill(byte value, int length = 32) => Enumerable.Repeat(value, length).ToArray();

    private static List<(string Name, string Type, bool Accepted, byte[] Bytes)> Fixture(string name)
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(name)
            ?? throw new InvalidOperationException("missing fixture " + name);
        using var reader = new StreamReader(stream);
        var rows = new List<(string, string, bool, byte[])>();
        while (reader.ReadLine() is { } line)
        {
            line = line.TrimEnd('\r');
            if (line.Length == 0 || line[0] == '#') continue;
            var f = line.Split('\t');
            rows.Add((f[0], f[1], f[2] == "1", Convert.FromHexString(f[3])));
        }
        return rows;
    }

    private static void Require(bool condition, string reason)
    {
        if (!condition) throw new InvalidOperationException(reason);
    }

    private sealed class FakeAdmission : ILocalLinkAdmission
    {
        public bool TryAdmit(LocalLinkRole role, Guid attachment) => true;
        public bool IsCurrent(LocalLinkRole role, Guid attachment) => true;
        public void Retire(LocalLinkRole role, Guid attachment) { }
    }
}
