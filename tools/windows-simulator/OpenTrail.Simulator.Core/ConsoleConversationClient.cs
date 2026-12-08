using System.Text;

namespace OpenTrail.Simulator.Core;

internal enum ConsoleSendState
{
    Received,     // an incoming text
    Waiting,      // handed to the link, no answer yet
    Sent,         // the Tracker took it (group: sent to Counts.Total members with a pair)
    Delivered,    // every addressed board acknowledged it
    Partial,      // group: some acknowledged, the rest gave up
    Failed,       // the Tracker gave up after its retries
    Refused,      // the Tracker refused it (Refusal names why)
    Unknown,      // the link dropped or the conversation moved on before an answer; it may or may not have gone
}

internal sealed record ConsoleGroupEntry(
    long Local, bool Outgoing, string Text, uint Number, ConsoleSendState State, GroupDelivery? Counts = null,
    byte[]? Sender = null, bool Conflict = false, byte MissingBefore = 0, GroupStatus? Refusal = null);

internal sealed record ConsoleDirectEntry(
    long Local, bool Outgoing, string Text, ulong Generation, uint MessageId, ConsoleSendState State,
    DirectStatus? Refusal = null);

internal enum ConsoleReceive { Applied, Stale, Invalid }

// The Console's side of profile 5 messaging over the local link. It owns the
// exchange numbers for one link session, matches each result to its request and
// keeps a bounded history per conversation. It never resends: a request lost
// with the link stays Unknown for the person to decide.
internal sealed class ConsoleConversationClient
{
    internal const int MaxEntries = 64;
    private readonly Dictionary<uint, Pending> pending = new();
    private readonly Dictionary<ulong, List<ConsoleGroupEntry>> groups = new();
    private readonly Dictionary<byte, Conversation> direct = new();
    private uint session;
    private uint nextExchange = 1;
    private uint lastEvent;
    private uint? boot;
    private uint cursor;
    private uint nextMessageId = 1;
    private long nextLocal = 1;

    internal uint Session => session;
    internal bool BoardRestarted { get; private set; }
    internal bool HasNewerMessages { get; private set; } = true;
    internal int PendingCount => pending.Count;

    // A new link session. Earlier requests can no longer be answered.
    internal void Bind(uint linkSession)
    {
        LinkLost();
        session = linkSession;
        nextExchange = 1;
        lastEvent = 0;
    }

    internal void LinkLost()
    {
        foreach (var p in pending.Values)
            MarkUnknown(p);
        pending.Clear();
        session = 0;
    }

    internal IReadOnlyList<ConsoleGroupEntry> GroupThread(ulong group) =>
        groups.TryGetValue(group, out var list) ? list : [];

    internal IReadOnlyList<ConsoleDirectEntry> DirectThread(byte slot) =>
        direct.TryGetValue(slot, out var t) ? t.Entries : [];

    internal (DirectState State, ulong Generation)? DirectConversation(byte slot) =>
        direct.TryGetValue(slot, out var t) && t.Known ? (t.State, t.Generation) : null;

    internal byte[]? SendGroupText(ulong group, string text)
    {
        var payload = GroupMessageCodec.EncodeCommand(new(GroupMessageOp.Send, group, Text: Encoding.UTF8.GetBytes(text)));
        if (payload is null || !CanIssue) return null;
        var entry = new ConsoleGroupEntry(nextLocal++, true, text, 0, ConsoleSendState.Waiting);
        Add(GroupList(group), entry);
        return Issue(ConsoleRecordCodec.GroupCommand, payload, new(ConsoleRecordCodec.GroupCommand, (byte)GroupMessageOp.Send, group, 0, entry.Local));
    }

    internal byte[]? ReadGroupMessages() =>
        Issue(ConsoleRecordCodec.GroupCommand, GroupMessageCodec.EncodeCommand(new(GroupMessageOp.Read, After: cursor)),
            new(ConsoleRecordCodec.GroupCommand, (byte)GroupMessageOp.Read, 0, 0, 0));

    internal byte[]? CheckGroupDelivery(ulong group, uint number)
    {
        var entry = GroupThread(group).LastOrDefault(e => e.Outgoing && e.Number == number && number != 0);
        return entry is null ? null : Issue(ConsoleRecordCodec.GroupCommand,
            GroupMessageCodec.EncodeCommand(new(GroupMessageOp.Delivery, group, number)),
            new(ConsoleRecordCodec.GroupCommand, (byte)GroupMessageOp.Delivery, group, 0, entry.Local));
    }

    internal byte[]? ReadDirect(byte slot) =>
        Issue(ConsoleRecordCodec.DirectCommand, DirectRecordCodec.EncodeCommand(new(DirectOp.Read, Slot: slot)),
            new(ConsoleRecordCodec.DirectCommand, (byte)DirectOp.Read, 0, slot, 0));

    internal byte[]? SendDirect(byte slot, string text)
    {
        if (!direct.TryGetValue(slot, out var t) || t.State != DirectState.Ready || t.Generation == 0 || !CanIssue)
            return null;
        var id = nextMessageId == 0 ? 1 : nextMessageId;
        var payload = DirectRecordCodec.EncodeCommand(new(DirectOp.Send, Slot: slot, Generation: t.Generation,
            MessageId: id, Text: Encoding.UTF8.GetBytes(text)));
        if (payload is null) return null;
        nextMessageId = id + 1;
        var entry = new ConsoleDirectEntry(nextLocal++, true, text, t.Generation, id, ConsoleSendState.Waiting);
        Add(t.Entries, entry);
        return Issue(ConsoleRecordCodec.DirectCommand, payload, new(ConsoleRecordCodec.DirectCommand, (byte)DirectOp.Send, 0, slot, entry.Local));
    }

    internal ConsoleReceive Receive(ReadOnlySpan<byte> bytes)
    {
        var record = ConsoleRecordCodec.Decode(bytes);
        if (record is null) return ConsoleReceive.Invalid;
        if (record.Session != session || session == 0) return ConsoleReceive.Stale;
        if (record.Exchange >= LocalLinkCodec.TrackerEventExchange)
            return record.Kind == ConsoleRecordCodec.DirectResult ? DirectEvent(record) : ConsoleReceive.Invalid;
        if (!pending.TryGetValue(record.Exchange, out var p))
            return ConsoleReceive.Stale;
        if (record.Kind == ConsoleRecordCodec.GroupResult && p.Kind == ConsoleRecordCodec.GroupCommand)
        {
            var result = GroupMessageCodec.DecodeResult(record.Payload)!;
            if ((byte)result.Op != p.Op) return ConsoleReceive.Invalid;
            pending.Remove(record.Exchange);
            return ApplyGroup(result, p);
        }
        if (record.Kind == ConsoleRecordCodec.DirectResult && p.Kind == ConsoleRecordCodec.DirectCommand)
        {
            var result = DirectRecordCodec.DecodeResult(record.Payload)!;
            if ((byte)result.Op != p.Op) return ConsoleReceive.Invalid;
            pending.Remove(record.Exchange);
            return ApplyDirect(result, p);
        }
        return ConsoleReceive.Invalid;
    }

    private ConsoleReceive ApplyGroup(GroupResult r, Pending p)
    {
        switch (r.Op)
        {
            case GroupMessageOp.Send:
                ChangeGroup(p.Group, p.Local, e => r.Status == GroupStatus.Ok
                    ? e with { Number = r.Delivery!.Number, State = SendState(r.Delivery), Counts = r.Delivery }
                    : e with
                    {
                        State = r.Status == GroupStatus.Uncertain ? ConsoleSendState.Unknown : ConsoleSendState.Refused,
                        Refusal = r.Status,
                    });
                return ConsoleReceive.Applied;
            case GroupMessageOp.Delivery:
                if (r.Status != GroupStatus.Ok) return ConsoleReceive.Applied;
                var entry = GroupThread(p.Group).FirstOrDefault(e => e.Local == p.Local);
                if (entry is null || r.Delivery!.Group != p.Group || r.Delivery.Number != entry.Number)
                    return ConsoleReceive.Invalid;
                ChangeGroup(p.Group, p.Local, e => e with { State = SendState(r.Delivery), Counts = r.Delivery });
                return ConsoleReceive.Applied;
            default:
                if (r.Status == GroupStatus.Missing)
                {
                    HasNewerMessages = false;
                    return ConsoleReceive.Applied;
                }
                if (r.Status != GroupStatus.Ok) return ConsoleReceive.Applied;
                var m = r.Message!;
                if (boot is { } known && known != m.Boot)
                {
                    // The board restarted: its serials began again and earlier texts are gone.
                    // This answer was read past the new numbering, so start over from the oldest kept.
                    boot = m.Boot;
                    cursor = 0;
                    BoardRestarted = true;
                    HasNewerMessages = true;
                    return ConsoleReceive.Stale;
                }
                boot = m.Boot;
                if (m.Serial <= cursor) return ConsoleReceive.Stale;
                cursor = m.Serial;
                HasNewerMessages = true;
                Add(GroupList(m.Group), new(nextLocal++, false, Display(m.Text), m.Number, ConsoleSendState.Received,
                    Sender: m.Sender, Conflict: m.Conflict, MissingBefore: m.MissingBefore));
                return ConsoleReceive.Applied;
        }
    }

    private ConsoleReceive ApplyDirect(DirectResult r, Pending p)
    {
        if (r.Op == DirectOp.Read)
        {
            if (r.Status != DirectStatus.Ok) return ConsoleReceive.Applied;
            if (r.Slot != p.Slot) return ConsoleReceive.Invalid;
            var t = Thread(p.Slot);
            if (t.Known && t.Generation != r.Generation)
            {
                // A new traffic generation: messages still waiting on the old one cannot complete.
                for (var i = 0; i < t.Entries.Count; i++)
                    if (t.Entries[i] is { Outgoing: true, State: ConsoleSendState.Waiting or ConsoleSendState.Sent })
                        t.Entries[i] = t.Entries[i] with { State = ConsoleSendState.Unknown };
            }
            t.Known = true;
            t.State = r.State;
            t.Generation = r.Generation;
            return ConsoleReceive.Applied;
        }
        ChangeDirect(p.Slot, p.Local, e => e.State != ConsoleSendState.Waiting ? e : r.Status == DirectStatus.Ok
            ? e with { State = ConsoleSendState.Sent }
            : e with { State = ConsoleSendState.Refused, Refusal = r.Status });
        return ConsoleReceive.Applied;
    }

    private ConsoleReceive DirectEvent(ConsoleRecord record)
    {
        if (record.Exchange <= lastEvent) return ConsoleReceive.Stale;
        var r = DirectRecordCodec.DecodeResult(record.Payload)!;
        if (r.Op is not (DirectOp.Received or DirectOp.Delivery)) return ConsoleReceive.Invalid;
        lastEvent = record.Exchange;
        if (!direct.TryGetValue(r.Slot, out var t) || !t.Known || t.Generation != r.Generation)
            return ConsoleReceive.Stale;
        if (r.Op == DirectOp.Received)
        {
            Add(t.Entries, new(nextLocal++, false, Display(r.Text!), r.Generation, r.MessageId, ConsoleSendState.Received));
            return ConsoleReceive.Applied;
        }
        var index = t.Entries.FindLastIndex(e => e.Outgoing && e.MessageId == r.MessageId && e.Generation == r.Generation);
        // A final phase never goes back.
        if (index < 0 || t.Entries[index].State is ConsoleSendState.Delivered or ConsoleSendState.Failed or ConsoleSendState.Refused)
            return ConsoleReceive.Stale;
        t.Entries[index] = t.Entries[index] with
        {
            State = r.Phase switch
            {
                DirectPhase.Queued => ConsoleSendState.Sent,
                DirectPhase.Delivered or DirectPhase.Collected => ConsoleSendState.Delivered,
                DirectPhase.Failed => ConsoleSendState.Failed,
                _ => ConsoleSendState.Unknown,
            },
        };
        return ConsoleReceive.Applied;
    }

    private bool CanIssue => session != 0 && nextExchange < LocalLinkCodec.TrackerEventExchange;

    private byte[]? Issue(byte kind, byte[]? payload, Pending p)
    {
        if (payload is null || !CanIssue)
        {
            MarkUnknown(p);
            return null;
        }
        var exchange = nextExchange++;
        var bytes = ConsoleRecordCodec.Encode(new(kind, session, exchange, payload))!;
        pending[exchange] = p;
        return bytes;
    }

    private void MarkUnknown(Pending p)
    {
        if (p.Local == 0) return;
        if (p.Kind == ConsoleRecordCodec.GroupCommand)
            ChangeGroup(p.Group, p.Local, e => e.State == ConsoleSendState.Waiting ? e with { State = ConsoleSendState.Unknown } : e);
        else
            ChangeDirect(p.Slot, p.Local, e => e.State == ConsoleSendState.Waiting ? e with { State = ConsoleSendState.Unknown } : e);
    }

    private static ConsoleSendState SendState(GroupDelivery d)
    {
        if (d.Total == 0) return ConsoleSendState.Failed;
        if (d.Delivered == d.Total) return ConsoleSendState.Delivered;
        if (d.Delivered + d.Failed == d.Total) return d.Delivered == 0 ? ConsoleSendState.Failed : ConsoleSendState.Partial;
        return ConsoleSendState.Sent;
    }

    private static string Display(byte[] text) => Encoding.UTF8.GetString(text);

    // Keeps the newest MaxEntries; the oldest entry goes first even if still waiting,
    // and an answer for a dropped entry is then simply not shown.
    private static void Add<T>(List<T> list, T entry)
    {
        list.Add(entry);
        if (list.Count > MaxEntries) list.RemoveAt(0);
    }

    private List<ConsoleGroupEntry> GroupList(ulong group)
    {
        if (!groups.TryGetValue(group, out var list)) groups[group] = list = [];
        return list;
    }

    private Conversation Thread(byte slot)
    {
        if (!direct.TryGetValue(slot, out var t)) direct[slot] = t = new();
        return t;
    }

    private void ChangeGroup(ulong group, long local, Func<ConsoleGroupEntry, ConsoleGroupEntry> change)
    {
        if (!groups.TryGetValue(group, out var list)) return;
        var i = list.FindIndex(e => e.Local == local);
        if (i >= 0) list[i] = change(list[i]);
    }

    private void ChangeDirect(byte slot, long local, Func<ConsoleDirectEntry, ConsoleDirectEntry> change)
    {
        if (!direct.TryGetValue(slot, out var t)) return;
        var i = t.Entries.FindIndex(e => e.Local == local);
        if (i >= 0) t.Entries[i] = change(t.Entries[i]);
    }

    private sealed class Conversation
    {
        internal bool Known;
        internal DirectState State;
        internal ulong Generation;
        internal List<ConsoleDirectEntry> Entries { get; } = [];
    }

    // Kind is the command kind; Op its operation; Local the history entry it answers (0 for reads).
    private sealed record Pending(byte Kind, byte Op, ulong Group, byte Slot, long Local);
}
