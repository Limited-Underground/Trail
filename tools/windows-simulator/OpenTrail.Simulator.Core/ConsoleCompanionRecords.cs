using System.Buffers.Binary;

namespace OpenTrail.Simulator.Core;

// Console mirror of the Trail companion configuration profile 5 records the
// phone app uses for messaging (firmware companion_configuration_codec.cpp and
// companion_direct_configuration.cpp). Wire validation only: the Tracker's
// owners decide authority. The Console carries a deliberate subset:
//   OTGC operations 10 to 12 (group texts, read received texts, delivery);
//   OTDC v1, all operations (direct conversations), including the D-271
//   approval operations 16 to 18 (wire only: the Console opens no approval slots)
//   and the people nearby operations 19 to 25 (wire only: the Console runs no search).
// Group setup, invite and join stay on the phone app for now.
internal sealed record ConsoleRecord(byte Kind, uint Session, uint Exchange, byte[] Payload);

internal static class ConsoleRecordCodec
{
    internal const byte Minor = 5;
    internal const byte GroupCommand = 0x0b;
    internal const byte GroupResult = 0x8f;
    internal const byte DirectCommand = 0x0c;
    internal const byte DirectResult = 0x90;
    internal const int HeaderBytes = 20;
    internal const int MaxPayload = 128;

    internal static bool IsConfiguration(ReadOnlySpan<byte> record) =>
        record.Length >= 6 && record[..4].SequenceEqual("OTC0"u8) && record[4] == 0 && record[5] == Minor;

    internal static byte[]? Encode(ConsoleRecord record)
    {
        if (record.Session == 0 || record.Exchange == 0 || record.Payload.Length > MaxPayload ||
            !PayloadValid(record.Kind, record.Payload))
            return null;
        var bytes = new byte[HeaderBytes + record.Payload.Length];
        "OTC0"u8.CopyTo(bytes);
        bytes[5] = Minor;
        bytes[6] = record.Kind;
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(8), record.Session);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(12), record.Exchange);
        bytes[17] = 1;
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(18), (ushort)record.Payload.Length);
        record.Payload.CopyTo(bytes, HeaderBytes);
        return bytes;
    }

    internal static ConsoleRecord? Decode(ReadOnlySpan<byte> bytes)
    {
        if (bytes.Length is < HeaderBytes or > HeaderBytes + MaxPayload || !IsConfiguration(bytes) ||
            bytes[7] != 0 || bytes[16] != 0 || bytes[17] != 1 ||
            BinaryPrimitives.ReadUInt16LittleEndian(bytes[18..]) != bytes.Length - HeaderBytes)
            return null;
        var record = new ConsoleRecord(bytes[6], BinaryPrimitives.ReadUInt32LittleEndian(bytes[8..]),
            BinaryPrimitives.ReadUInt32LittleEndian(bytes[12..]), bytes[HeaderBytes..].ToArray());
        if (record.Session == 0 || record.Exchange == 0 || !PayloadValid(record.Kind, record.Payload))
            return null;
        return record;
    }

    internal static bool PayloadValid(byte kind, ReadOnlySpan<byte> payload) => kind switch
    {
        GroupCommand => GroupMessageCodec.DecodeCommand(payload) is not null,
        GroupResult => GroupMessageCodec.DecodeResult(payload) is not null,
        DirectCommand => DirectRecordCodec.DecodeCommand(payload) is not null,
        DirectResult => DirectRecordCodec.DecodeResult(payload) is not null,
        _ => false,
    };
}

internal enum GroupMessageOp : byte { Send = 10, Read = 11, Delivery = 12 }
internal enum GroupStatus : byte { Ok, Unavailable, Refused, Stale, Uncertain, Missing }

// Send: Group and Text. Read: After (last serial the Console has, 0 for oldest kept).
// Delivery: Group and Number.
internal sealed record GroupCommand(GroupMessageOp Op, ulong Group = 0, uint Number = 0, uint After = 0, byte[]? Text = null);
internal sealed record GroupDelivery(ulong Group, uint Number, byte Total, byte Delivered, byte Failed, byte NoPair);
internal sealed record GroupMessage(uint Boot, uint Serial, ulong Group, byte[] Sender, uint Number,
    bool Conflict, byte MissingBefore, byte[] Text);
internal sealed record GroupResult(GroupMessageOp Op, GroupStatus Status, GroupDelivery? Delivery = null, GroupMessage? Message = null);

internal static class GroupMessageCodec
{
    internal const int TextBytes = 80;
    private const int Header = 8;
    private const int SenderBytes = 8;
    private const int SendFixed = Header + 9;
    private const int ReadBytes = Header + 4;
    private const int DeliveryCommandBytes = Header + 12;
    private const int SendResultBytes = Header + 14;
    private const int DeliveryResultBytes = Header + 16;
    private const int MessageFixed = Header + 4 + 4 + 8 + SenderBytes + 4 + 3;

    internal static byte[]? EncodeCommand(GroupCommand c)
    {
        var text = c.Text ?? [];
        byte[] bytes;
        switch (c.Op)
        {
            case GroupMessageOp.Send when c.Group != 0 && c.Number == 0 && c.After == 0 && text.Length is >= 1 and <= TextBytes:
                bytes = Start(c.Op, 0, SendFixed + text.Length);
                BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(Header), c.Group);
                bytes[Header + 8] = (byte)text.Length;
                text.CopyTo(bytes, SendFixed);
                return bytes;
            case GroupMessageOp.Read when c.Group == 0 && c.Number == 0 && text.Length == 0:
                bytes = Start(c.Op, 0, ReadBytes);
                BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(Header), c.After);
                return bytes;
            // I-158: Number 0 asks an admin board for an ended group's end progress.
            case GroupMessageOp.Delivery when c.Group != 0 && c.After == 0 && text.Length == 0:
                bytes = Start(c.Op, 0, DeliveryCommandBytes);
                BinaryPrimitives.WriteUInt64LittleEndian(bytes.AsSpan(Header), c.Group);
                BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(Header + 8), c.Number);
                return bytes;
            default:
                return null;
        }
    }

    internal static GroupCommand? DecodeCommand(ReadOnlySpan<byte> b)
    {
        if (!HeaderValid(b) || b[6] != 0 || b.Length > ConsoleRecordCodec.MaxPayload)
            return null;
        switch ((GroupMessageOp)b[5])
        {
            case GroupMessageOp.Send:
                if (b.Length < SendFixed + 1 || b.Length != SendFixed + b[Header + 8] || b[Header + 8] > TextBytes)
                    return null;
                var group = BinaryPrimitives.ReadUInt64LittleEndian(b[Header..]);
                return group == 0 ? null : new(GroupMessageOp.Send, group, Text: b[SendFixed..].ToArray());
            case GroupMessageOp.Read:
                return b.Length == ReadBytes ?
                    new(GroupMessageOp.Read, After: BinaryPrimitives.ReadUInt32LittleEndian(b[Header..])) : null;
            case GroupMessageOp.Delivery:
                if (b.Length != DeliveryCommandBytes) return null;
                var id = BinaryPrimitives.ReadUInt64LittleEndian(b[Header..]);
                var number = BinaryPrimitives.ReadUInt32LittleEndian(b[(Header + 8)..]);
                return id == 0 ? null : new(GroupMessageOp.Delivery, id, number);
            default:
                return null;
        }
    }

    internal static byte[]? EncodeResult(GroupResult r)
    {
        if (!Enum.IsDefined(r.Op) || (byte)r.Status > (byte)GroupStatus.Missing)
            return null;
        if (r.Status != GroupStatus.Ok)
            return r.Delivery is null && r.Message is null ? Start(r.Op, (byte)r.Status, Header) : null;
        if (r.Op == GroupMessageOp.Read)
        {
            var m = r.Message;
            if (r.Delivery is not null || m is null || !MessageValid(m)) return null;
            var bytes = Start(r.Op, 0, MessageFixed + m.Text.Length);
            var p = bytes.AsSpan(Header);
            BinaryPrimitives.WriteUInt32LittleEndian(p, m.Boot);
            BinaryPrimitives.WriteUInt32LittleEndian(p[4..], m.Serial);
            BinaryPrimitives.WriteUInt64LittleEndian(p[8..], m.Group);
            m.Sender.CopyTo(p[16..]);
            BinaryPrimitives.WriteUInt32LittleEndian(p[(16 + SenderBytes)..], m.Number);
            p = p[(20 + SenderBytes)..];
            p[0] = m.Conflict ? (byte)1 : (byte)0;
            p[1] = m.MissingBefore;
            p[2] = (byte)m.Text.Length;
            m.Text.CopyTo(p[3..]);
            return bytes;
        }
        var send = r.Op == GroupMessageOp.Send;
        var d = r.Delivery;
        if (r.Message is not null || d is null || !DeliveryValid(d, send)) return null;
        var result = Start(r.Op, 0, send ? SendResultBytes : DeliveryResultBytes);
        var q = result.AsSpan(Header);
        BinaryPrimitives.WriteUInt64LittleEndian(q, d.Group);
        BinaryPrimitives.WriteUInt32LittleEndian(q[8..], d.Number);
        q[12] = d.Total;
        q[13] = d.NoPair;
        if (!send)
        {
            q[14] = d.Delivered;
            q[15] = d.Failed;
        }
        return result;
    }

    internal static GroupResult? DecodeResult(ReadOnlySpan<byte> b)
    {
        if (!HeaderValid(b) || b[6] > (byte)GroupStatus.Missing || b.Length > ConsoleRecordCodec.MaxPayload)
            return null;
        var op = (GroupMessageOp)b[5];
        if (!Enum.IsDefined(op)) return null;
        var status = (GroupStatus)b[6];
        if (status != GroupStatus.Ok)
            return b.Length == Header ? new(op, status) : null;
        var p = b[Header..];
        if (op == GroupMessageOp.Read)
        {
            if (b.Length < MessageFixed + 1) return null;
            var tail = p[(20 + SenderBytes)..];
            if (tail[0] > 1 || tail[2] > TextBytes || b.Length != MessageFixed + tail[2]) return null;
            var m = new GroupMessage(BinaryPrimitives.ReadUInt32LittleEndian(p), BinaryPrimitives.ReadUInt32LittleEndian(p[4..]),
                BinaryPrimitives.ReadUInt64LittleEndian(p[8..]), p.Slice(16, SenderBytes).ToArray(),
                BinaryPrimitives.ReadUInt32LittleEndian(p[(16 + SenderBytes)..]), tail[0] == 1, tail[1],
                tail.Slice(3, tail[2]).ToArray());
            return MessageValid(m) ? new(op, status, Message: m) : null;
        }
        var send = op == GroupMessageOp.Send;
        if (b.Length != (send ? SendResultBytes : DeliveryResultBytes)) return null;
        var d = new GroupDelivery(BinaryPrimitives.ReadUInt64LittleEndian(p), BinaryPrimitives.ReadUInt32LittleEndian(p[8..]),
            p[12], send ? (byte)0 : p[14], send ? (byte)0 : p[15], p[13]);
        return DeliveryValid(d, send) ? new(op, status, Delivery: d) : null;
    }

    private static bool HeaderValid(ReadOnlySpan<byte> b) =>
        b.Length >= Header && b[..4].SequenceEqual("OTGC"u8) && b[4] == 1 && b[7] == 0 &&
        b[5] is >= (byte)GroupMessageOp.Send and <= (byte)GroupMessageOp.Delivery;

    private static bool DeliveryValid(GroupDelivery d, bool send) =>
        d.Group != 0 && (d.Number != 0 || !send) && d.Delivered + d.Failed <= d.Total && d.Total + d.NoPair <= 5 &&
        (!send || (d.Delivered == 0 && d.Failed == 0));

    private static bool MessageValid(GroupMessage m) =>
        m.Serial != 0 && m.Group != 0 && m.Number != 0 && m.Sender.Length == SenderBytes &&
        m.Text.Length is >= 1 and <= TextBytes;

    private static byte[] Start(GroupMessageOp op, byte status, int size)
    {
        var bytes = new byte[size];
        "OTGC"u8.CopyTo(bytes);
        bytes[4] = 1;
        bytes[5] = (byte)op;
        bytes[6] = status;
        return bytes;
    }
}

internal enum DirectOp : byte
{
    Begin = 1, Review, Accept, Decline, Finish, Read, End, Block, Unblock, ReadBlocked, Send, Received, Delivery, Location,
    Collected, Approval, Approve, Reject, Search, Heard, Ask, Outgoing, Requests, Answer, Start,
    // D-295: Remove from contacts (the board forgets the trust) and "Only my contacts can ask to chat".
    Forget, ContactsOnly,
    // D-296: start a chat again with a contact (Peer only), also while either side is not discoverable.
    Again,
    // D-309 (I-340): Block from Contacts without an open chat, by the device's key (Peer only).
    BlockKey,
    // I-563: an urgent text, before the regular ones the board holds (as Send). 30 and 31 are not used here.
    SendFirst = 32,
}
internal enum DirectStatus : byte { Ok, Busy, Refused, Blocked, Full, Expired, Stale, Unavailable, Declined }
internal enum DirectState : byte { Empty, WaitingForPeer, Accepted, Ready, Ending }
internal enum DirectPhase : byte { Queued = 1, Delivered, Failed, Unconfirmed, Collected }

// Binding ops (Accept, Finish, End, Block) use Peer and Scope; Unblock uses Peer only.
// D-271: Approve uses Attempt, Kind, Peer and Value; Reject uses Attempt only.
// D-271 people nearby: Search uses Action (1 start, 2 stop); Heard and Requests use Index; Ask uses
// Probe, Salt and Token (the commitment from a heard card); Answer uses RequestId and Action
// (1 accept, 2 not now, 3 mute). Results: Heard ok carries Index, Flags, the commitment and Name;
// Outgoing ok carries OutgoingState (1 waiting, 2 answered, 3 no answer); Requests ok carries Index,
// RequestId, RemainingMs and Name; Start ok carries Role, Code, RemainingMs and Name. Name is the
// claimed name itself (its wire size byte is Name.Length; the field is zero padded).
// D-295: Start ok carries Again (1: starting a chat again with a contact; D-296: the asking side gets
// no name); Forget and Again use Peer only; ContactsOnly uses Action (0 read, 1 off, 2 on) and its ok
// carries ContactsOnlyOn (0 off, 1 on).
internal sealed record DirectCommand(DirectOp Op, byte Role = 0, uint Code = 0, byte Slot = 0,
    byte[]? Peer = null, byte[]? Scope = null, ulong Generation = 0, uint MessageId = 0, byte[]? Text = null,
    byte[]? Attempt = null, byte Kind = 0, byte[]? Value = null, byte Action = 0, byte Index = 0,
    byte[]? Probe = null, byte[]? Salt = null, byte[]? Token = null, uint RequestId = 0);
internal sealed record DirectResult(DirectOp Op, DirectStatus Status, byte Slot = 0, DirectState State = DirectState.Empty,
    ulong Generation = 0, byte[]? Peer = null, byte[]? Scope = null, uint MessageId = 0, byte[]? Text = null,
    DirectPhase Phase = DirectPhase.Queued, byte PinState = 0, uint AgeSeconds = 0, int LatitudeE4 = 0,
    int LongitudeE4 = 0, uint SenderId = 0, byte[]? Attempt = null, byte Kind = 0, uint RemainingMs = 0,
    byte[]? Local = null, byte[]? Value = null, byte Index = 0, byte Flags = 0, byte[]? Probe = null,
    byte[]? Salt = null, byte[]? Token = null, byte[]? Name = null, uint RequestId = 0, byte OutgoingState = 0,
    byte Role = 0, uint Code = 0, byte Again = 0, byte ContactsOnlyOn = 0);

internal static class DirectRecordCodec
{
    internal const int TextBytes = 90;
    internal const int Conversations = 8;
    internal const int BlockedSlots = 16;
    private const int Header = 8;
    private const int Id = 32;
    private const int BeginBytes = Header + 5;
    private const int SlotBytes = Header + 1;
    private const int PeerBytes = Header + Id;
    private const int BindingBytes = Header + 2 * Id;
    private const int TextHeader = Header + 16;
    // I-213: received ok adds the sender's message id (1 to 0x7fffffff) before the text.
    private const int ReceivedHeader = TextHeader + 4;
    private const uint TextIdLimit = 0x80000000;
    private const int ReadResultBytes = Header + 12 + 2 * Id;
    // D-287: a read ok may end with the other device's own name (0 to 44 bytes, size in body[2]).
    private const int PeerNameBytes = 44;
    private const int BlockedResultBytes = Header + 4 + Id;
    private const int LocationResultBytes = Header + 24;
    // D-271 approval slots: attempt 16, kind 1, 3 reserved, then keys (result: u32 time left first).
    private const int AttemptBytes = 16;
    private const int RejectBytes = Header + AttemptBytes;
    private const int ApproveBytes = Header + AttemptBytes + 4 + 2 * Id;
    private const int ApprovalResultBytes = Header + AttemptBytes + 8 + 3 * Id;
    private const uint ApprovalWindowMs = 300000;
    // D-271 people nearby: commitment = probe ID 4, salt 8, token 10 (2 reserved after it).
    private const int ProbeBytes = 4;
    private const int SaltBytes = 8;
    private const int TokenBytes = 10;
    private const int CommitmentBytes = ProbeBytes + SaltBytes + TokenBytes;
    private const int HeardEntries = 16;
    private const int RequestEntries = 3;
    private const int DiscoveryNameBytes = 20;
    private const int RequestNameBytes = 13;
    private const int SearchBytes = Header + 4;
    private const int AskBytes = Header + 24;
    private const int AnswerBytes = Header + 8;
    private const int HeardResultBytes = Header + 48;
    private const int OutgoingResultBytes = Header + 4;
    private const int RequestResultBytes = Header + 28;
    private const int StartResultBytes = Header + 32;
    private const int ContactsOnlyBytes = Header + 4;
    private const uint RequestWindowMs = 300000;
    private const uint PairingWindowMs = 120000;

    internal static bool IsConsent(DirectOp op) => op is DirectOp.Begin or DirectOp.Accept or DirectOp.Decline or
        DirectOp.Finish or DirectOp.End or DirectOp.Block or DirectOp.Unblock;

    internal static byte[]? EncodeCommand(DirectCommand c)
    {
        var size = CommandSize(c);
        if (size == 0) return null;
        var bytes = Start(c.Op, 0, size);
        var body = bytes.AsSpan(Header);
        switch (c.Op)
        {
            case DirectOp.Begin:
                body[0] = c.Role;
                BinaryPrimitives.WriteUInt32LittleEndian(body[1..], c.Code);
                break;
            case DirectOp.Unblock or DirectOp.Forget or DirectOp.Again or DirectOp.BlockKey:
                c.Peer!.CopyTo(body);
                break;
            case DirectOp.ContactsOnly:
                body[0] = c.Action;
                break;
            case DirectOp.Read or DirectOp.ReadBlocked:
                body[0] = c.Slot;
                break;
            case DirectOp.Send or DirectOp.SendFirst:
                WriteTextHeader(body, c.Slot, c.Generation, c.MessageId);
                c.Text!.CopyTo(body[16..]);
                break;
            case DirectOp.Received or DirectOp.Delivery or DirectOp.Location or DirectOp.Collected:
                WriteTextHeader(body, c.Slot, c.Generation, c.MessageId);
                break;
            case DirectOp.Accept or DirectOp.Finish or DirectOp.End or DirectOp.Block:
                c.Peer!.CopyTo(body);
                c.Scope!.CopyTo(body[Id..]);
                break;
            case DirectOp.Approve:
                c.Attempt!.CopyTo(body);
                body[AttemptBytes] = c.Kind;
                c.Peer!.CopyTo(body[(AttemptBytes + 4)..]);
                c.Value!.CopyTo(body[(AttemptBytes + 4 + Id)..]);
                break;
            case DirectOp.Reject:
                c.Attempt!.CopyTo(body);
                break;
            case DirectOp.Search:
                body[0] = c.Action;
                break;
            case DirectOp.Heard or DirectOp.Requests:
                body[0] = c.Index;
                break;
            case DirectOp.Ask:
                WriteCommitment(body, c.Probe, c.Salt, c.Token);
                break;
            case DirectOp.Answer:
                BinaryPrimitives.WriteUInt32LittleEndian(body, c.RequestId);
                body[4] = c.Action;
                break;
        }
        return bytes;
    }

    internal static DirectCommand? DecodeCommand(ReadOnlySpan<byte> b)
    {
        if (!HeaderValid(b) || b[6] != 0) return null;
        var op = (DirectOp)b[5];
        var body = b[Header..];
        DirectCommand c;
        switch (op)
        {
            case DirectOp.Begin:
                if (b.Length != BeginBytes) return null;
                c = new(op, Role: body[0], Code: BinaryPrimitives.ReadUInt32LittleEndian(body[1..]));
                break;
            case DirectOp.Unblock or DirectOp.Forget or DirectOp.Again or DirectOp.BlockKey:
                if (b.Length != PeerBytes) return null;
                c = new(op, Peer: body[..Id].ToArray());
                break;
            case DirectOp.ContactsOnly:
                if (b.Length != ContactsOnlyBytes || !Zero(body.Slice(1, 3))) return null;
                c = new(op, Action: body[0]);
                break;
            case DirectOp.Read or DirectOp.ReadBlocked:
                if (b.Length != SlotBytes) return null;
                c = new(op, Slot: body[0]);
                break;
            case DirectOp.Send or DirectOp.SendFirst:
                if (b.Length <= TextHeader || b.Length > TextHeader + TextBytes || !Zero(body.Slice(1, 3))) return null;
                c = new(op, Slot: body[0], Generation: BinaryPrimitives.ReadUInt64LittleEndian(body[4..]),
                    MessageId: BinaryPrimitives.ReadUInt32LittleEndian(body[12..]), Text: body[16..].ToArray());
                break;
            case DirectOp.Received or DirectOp.Delivery or DirectOp.Location or DirectOp.Collected:
                // F9: the phone's polls (cursor or sent message id), no text; I-213 collected.
                if (b.Length != TextHeader || !Zero(body.Slice(1, 3))) return null;
                c = new(op, Slot: body[0], Generation: BinaryPrimitives.ReadUInt64LittleEndian(body[4..]),
                    MessageId: BinaryPrimitives.ReadUInt32LittleEndian(body[12..]));
                break;
            case DirectOp.Accept or DirectOp.Finish or DirectOp.End or DirectOp.Block:
                if (b.Length != BindingBytes) return null;
                c = new(op, Peer: body[..Id].ToArray(), Scope: body[Id..].ToArray());
                break;
            case DirectOp.Approve:
                if (b.Length != ApproveBytes || !Zero(body.Slice(AttemptBytes + 1, 3))) return null;
                c = new(op, Attempt: body[..AttemptBytes].ToArray(), Kind: body[AttemptBytes],
                    Peer: body.Slice(AttemptBytes + 4, Id).ToArray(), Value: body.Slice(AttemptBytes + 4 + Id, Id).ToArray());
                break;
            case DirectOp.Reject:
                if (b.Length != RejectBytes) return null;
                c = new(op, Attempt: body[..AttemptBytes].ToArray());
                break;
            case DirectOp.Search:
                if (b.Length != SearchBytes || !Zero(body.Slice(1, 3))) return null;
                c = new(op, Action: body[0]);
                break;
            case DirectOp.Heard or DirectOp.Requests:
                if (b.Length != SlotBytes) return null;
                c = new(op, Index: body[0]);
                break;
            case DirectOp.Ask:
                if (b.Length != AskBytes || !Zero(body.Slice(CommitmentBytes, 2))) return null;
                c = new(op, Probe: body[..ProbeBytes].ToArray(), Salt: body.Slice(ProbeBytes, SaltBytes).ToArray(),
                    Token: body.Slice(ProbeBytes + SaltBytes, TokenBytes).ToArray());
                break;
            case DirectOp.Answer:
                if (b.Length != AnswerBytes || !Zero(body.Slice(5, 3))) return null;
                c = new(op, RequestId: BinaryPrimitives.ReadUInt32LittleEndian(body), Action: body[4]);
                break;
            default:
                c = new(op);
                break;
        }
        return CommandSize(c) == b.Length ? c : null;
    }

    internal static byte[]? EncodeResult(DirectResult r)
    {
        var size = ResultSize(r);
        if (size == 0) return null;
        var bytes = Start(r.Op, (byte)r.Status, size);
        var body = bytes.AsSpan(Header);
        if (size == Header) return bytes;
        switch (r.Op)
        {
            case DirectOp.Review:
                r.Peer!.CopyTo(body);
                r.Scope!.CopyTo(body[Id..]);
                break;
            case DirectOp.Read:
                body[0] = r.Slot;
                body[1] = (byte)r.State;
                body[2] = (byte)(r.Name?.Length ?? 0);
                BinaryPrimitives.WriteUInt64LittleEndian(body[4..], r.Generation);
                (r.Peer ?? new byte[Id]).CopyTo(body[12..]);
                (r.Scope ?? new byte[Id]).CopyTo(body[(12 + Id)..]);
                r.Name?.CopyTo(body[(12 + 2 * Id)..]);
                break;
            case DirectOp.ReadBlocked:
                body[0] = r.Slot;
                (r.Peer ?? new byte[Id]).CopyTo(body[4..]);
                break;
            case DirectOp.Received:
                WriteTextHeader(body, r.Slot, r.Generation, r.MessageId);
                BinaryPrimitives.WriteUInt32LittleEndian(body[16..], r.SenderId);
                r.Text!.CopyTo(body[20..]);
                break;
            case DirectOp.Delivery:
                WriteTextHeader(body, r.Slot, r.Generation, r.MessageId);
                body[1] = (byte)r.Phase;
                break;
            case DirectOp.Location:
                body[0] = r.Slot;
                body[1] = r.PinState;
                BinaryPrimitives.WriteUInt64LittleEndian(body[4..], r.Generation);
                BinaryPrimitives.WriteUInt32LittleEndian(body[12..], r.AgeSeconds);
                BinaryPrimitives.WriteInt32LittleEndian(body[16..], r.LatitudeE4);
                BinaryPrimitives.WriteInt32LittleEndian(body[20..], r.LongitudeE4);
                break;
            case DirectOp.Approval:
                r.Attempt!.CopyTo(body);
                body[AttemptBytes] = r.Kind;
                BinaryPrimitives.WriteUInt32LittleEndian(body[(AttemptBytes + 4)..], r.RemainingMs);
                r.Local!.CopyTo(body[(AttemptBytes + 8)..]);
                r.Peer!.CopyTo(body[(AttemptBytes + 8 + Id)..]);
                (r.Value ?? new byte[Id]).CopyTo(body[(AttemptBytes + 8 + 2 * Id)..]);
                break;
            case DirectOp.Heard:
                body[0] = r.Index;
                body[1] = r.Flags;
                body[2] = (byte)r.Name!.Length;
                WriteCommitment(body[4..], r.Probe, r.Salt, r.Token);
                r.Name.CopyTo(body[28..]);
                break;
            case DirectOp.Outgoing:
                body[0] = r.OutgoingState;
                break;
            case DirectOp.Requests:
                body[0] = r.Index;
                body[1] = (byte)r.Name!.Length;
                BinaryPrimitives.WriteUInt32LittleEndian(body[4..], r.RequestId);
                BinaryPrimitives.WriteUInt32LittleEndian(body[8..], r.RemainingMs);
                r.Name.CopyTo(body[12..]);
                break;
            case DirectOp.ContactsOnly:
                body[0] = r.ContactsOnlyOn;
                break;
            case DirectOp.Start:
                body[0] = r.Role;
                body[1] = (byte)r.Name!.Length;
                body[2] = r.Again;
                BinaryPrimitives.WriteUInt32LittleEndian(body[4..], r.Code);
                BinaryPrimitives.WriteUInt32LittleEndian(body[8..], r.RemainingMs);
                r.Name.CopyTo(body[12..]);
                break;
        }
        return bytes;
    }

    internal static DirectResult? DecodeResult(ReadOnlySpan<byte> b)
    {
        if (!HeaderValid(b)) return null;
        var op = (DirectOp)b[5];
        var status = (DirectStatus)b[6];
        var body = b[Header..];
        var r = new DirectResult(op, status);
        if (b.Length > Header)
        {
            switch (op)
            {
                case DirectOp.Review:
                    if (b.Length != BindingBytes) return null;
                    r = r with { Peer = body[..Id].ToArray(), Scope = body[Id..].ToArray() };
                    break;
                case DirectOp.Read:
                    if (b.Length < ReadResultBytes || b.Length != ReadResultBytes + body[2] || body[3] != 0 ||
                        body[1] > (byte)DirectState.Ending) return null;
                    r = r with
                    {
                        Slot = body[0], State = (DirectState)body[1],
                        Generation = BinaryPrimitives.ReadUInt64LittleEndian(body[4..]),
                        Peer = body.Slice(12, Id).ToArray(), Scope = body.Slice(12 + Id, Id).ToArray(),
                        Name = body[2] == 0 ? null : body.Slice(12 + 2 * Id, body[2]).ToArray(),
                    };
                    break;
                case DirectOp.ReadBlocked:
                    if (b.Length != BlockedResultBytes || !Zero(body.Slice(1, 3))) return null;
                    r = r with { Slot = body[0], Peer = body.Slice(4, Id).ToArray() };
                    break;
                case DirectOp.Received:
                    if (b.Length <= ReceivedHeader || b.Length > ReceivedHeader + TextBytes || !Zero(body.Slice(1, 3))) return null;
                    r = r with
                    {
                        Slot = body[0], Generation = BinaryPrimitives.ReadUInt64LittleEndian(body[4..]),
                        MessageId = BinaryPrimitives.ReadUInt32LittleEndian(body[12..]),
                        SenderId = BinaryPrimitives.ReadUInt32LittleEndian(body[16..]), Text = body[20..].ToArray(),
                    };
                    break;
                case DirectOp.Delivery:
                    if (b.Length != TextHeader || !Zero(body.Slice(2, 2))) return null;
                    r = r with
                    {
                        Slot = body[0], Phase = (DirectPhase)body[1],
                        Generation = BinaryPrimitives.ReadUInt64LittleEndian(body[4..]),
                        MessageId = BinaryPrimitives.ReadUInt32LittleEndian(body[12..]),
                    };
                    break;
                case DirectOp.Location:
                    if (b.Length != LocationResultBytes || !Zero(body.Slice(2, 2))) return null;
                    r = r with
                    {
                        Slot = body[0], PinState = body[1],
                        Generation = BinaryPrimitives.ReadUInt64LittleEndian(body[4..]),
                        AgeSeconds = BinaryPrimitives.ReadUInt32LittleEndian(body[12..]),
                        LatitudeE4 = BinaryPrimitives.ReadInt32LittleEndian(body[16..]),
                        LongitudeE4 = BinaryPrimitives.ReadInt32LittleEndian(body[20..]),
                    };
                    break;
                case DirectOp.Approval:
                    if (b.Length != ApprovalResultBytes || !Zero(body.Slice(AttemptBytes + 1, 3))) return null;
                    r = r with
                    {
                        Attempt = body[..AttemptBytes].ToArray(), Kind = body[AttemptBytes],
                        RemainingMs = BinaryPrimitives.ReadUInt32LittleEndian(body[(AttemptBytes + 4)..]),
                        Local = body.Slice(AttemptBytes + 8, Id).ToArray(),
                        Peer = body.Slice(AttemptBytes + 8 + Id, Id).ToArray(),
                        Value = body.Slice(AttemptBytes + 8 + 2 * Id, Id).ToArray(),
                    };
                    break;
                case DirectOp.Heard:
                {
                    if (b.Length != HeardResultBytes || body[3] != 0 || !Zero(body.Slice(4 + CommitmentBytes, 2))) return null;
                    var name = ReadName(body.Slice(28, DiscoveryNameBytes), body[2]);
                    if (name is null) return null;
                    r = r with
                    {
                        Index = body[0], Flags = body[1], Probe = body.Slice(4, ProbeBytes).ToArray(),
                        Salt = body.Slice(4 + ProbeBytes, SaltBytes).ToArray(),
                        Token = body.Slice(4 + ProbeBytes + SaltBytes, TokenBytes).ToArray(), Name = name,
                    };
                    break;
                }
                case DirectOp.Outgoing:
                    if (b.Length != OutgoingResultBytes || !Zero(body.Slice(1, 3))) return null;
                    r = r with { OutgoingState = body[0] };
                    break;
                case DirectOp.Requests:
                {
                    if (b.Length != RequestResultBytes || !Zero(body.Slice(2, 2)) ||
                        !Zero(body.Slice(12 + RequestNameBytes, 3))) return null;
                    var name = ReadName(body.Slice(12, RequestNameBytes), body[1]);
                    if (name is null) return null;
                    r = r with
                    {
                        Index = body[0], RequestId = BinaryPrimitives.ReadUInt32LittleEndian(body[4..]),
                        RemainingMs = BinaryPrimitives.ReadUInt32LittleEndian(body[8..]), Name = name,
                    };
                    break;
                }
                case DirectOp.Start:
                {
                    if (b.Length != StartResultBytes || body[3] != 0) return null;
                    var name = ReadName(body.Slice(12, DiscoveryNameBytes), body[1]);
                    if (name is null) return null;
                    r = r with
                    {
                        Role = body[0], Again = body[2], Code = BinaryPrimitives.ReadUInt32LittleEndian(body[4..]),
                        RemainingMs = BinaryPrimitives.ReadUInt32LittleEndian(body[8..]), Name = name,
                    };
                    break;
                }
                case DirectOp.ContactsOnly:
                    if (b.Length != ContactsOnlyBytes || !Zero(body.Slice(1, 3))) return null;
                    r = r with { ContactsOnlyOn = body[0] };
                    break;
                default:
                    return null;
            }
        }
        return ResultSize(r) == b.Length ? r : null;
    }

    private static int CommandSize(DirectCommand c) => c.Op switch
    {
        DirectOp.Begin => c.Role is >= 1 and <= 4 && c.Code is >= 1 and <= 999999 ? BeginBytes : 0,
        DirectOp.Review or DirectOp.Decline => Header,
        DirectOp.Accept or DirectOp.Finish or DirectOp.End or DirectOp.Block => BindingValid(c.Peer, c.Scope) ? BindingBytes : 0,
        DirectOp.Unblock or DirectOp.Forget or DirectOp.Again or DirectOp.BlockKey => NonZero(c.Peer) && !NonZero(c.Scope) ? PeerBytes : 0,
        DirectOp.ContactsOnly => c.Action <= 2 ? ContactsOnlyBytes : 0,
        DirectOp.Read => c.Slot < Conversations ? SlotBytes : 0,
        DirectOp.ReadBlocked => c.Slot < BlockedSlots ? SlotBytes : 0,
        DirectOp.Send or DirectOp.SendFirst => TextValid(c.Slot, c.Generation, c.Text) ? TextHeader + c.Text!.Length : 0,
        DirectOp.Received => PollValid(c) ? TextHeader : 0,
        DirectOp.Delivery => PollValid(c) && c.MessageId != 0 ? TextHeader : 0,
        DirectOp.Location => PollValid(c) && c.MessageId == 0 ? TextHeader : 0,
        DirectOp.Collected => PollValid(c) && c.MessageId is >= 1 and < TextIdLimit ? TextHeader : 0,
        DirectOp.Approval => Header,
        DirectOp.Approve => AttemptValid(c.Attempt) && c.Kind is >= 1 and <= 8 && c.Peer?.Length == Id && NonZero(c.Peer) &&
            c.Value?.Length == Id ? ApproveBytes : 0,
        DirectOp.Reject => AttemptValid(c.Attempt) && c.Kind == 0 && c.Peer is null && c.Value is null ? RejectBytes : 0,
        DirectOp.Search => c.Action is 1 or 2 ? SearchBytes : 0,
        DirectOp.Heard => c.Index < HeardEntries ? SlotBytes : 0,
        DirectOp.Requests => c.Index < RequestEntries ? SlotBytes : 0,
        DirectOp.Ask => CommitmentValid(c.Probe, c.Salt, c.Token) ? AskBytes : 0,
        DirectOp.Answer => c.RequestId != 0 && c.Action is >= 1 and <= 3 ? AnswerBytes : 0,
        DirectOp.Outgoing or DirectOp.Start => Header,
        _ => 0,
    };

    private static int ResultSize(DirectResult r)
    {
        if ((byte)r.Status > (byte)DirectStatus.Declined || !Enum.IsDefined(r.Op)) return 0;
        if (r.Op is DirectOp.Received or DirectOp.Delivery or DirectOp.Location)
        {
            // A poll answer without a body: busy (nothing new), stale, refused...
            if (r.Status != DirectStatus.Ok) return Header;
            // Requirement 7: pin state 1 current (under 750 s) or 2 stale (under 1200 s, D-288).
            if (r.Op == DirectOp.Location)
                return r.Slot < Conversations && r.Generation != 0 && r.PinState is 1 or 2 && r.AgeSeconds < 1200 &&
                    (r.PinState == 1) == (r.AgeSeconds < 750) && r.LatitudeE4 is >= -900000 and <= 900000 &&
                    r.LongitudeE4 is >= -1800000 and <= 1800000 ? LocationResultBytes : 0;
            if (r.Op == DirectOp.Received)
                return TextValid(r.Slot, r.Generation, r.Text) && r.SenderId is >= 1 and < TextIdLimit
                    ? ReceivedHeader + r.Text!.Length : 0;
            return r.Slot < Conversations && r.Generation != 0 && (r.Text?.Length ?? 0) == 0 &&
                (byte)r.Phase is >= 1 and <= 5 ? TextHeader : 0;
        }
        if (r.Status != DirectStatus.Ok) return Header;
        return r.Op switch
        {
            DirectOp.Review => BindingValid(r.Peer, r.Scope) ? BindingBytes : 0,
            DirectOp.Read => ReadValid(r) ? ReadResultBytes + (r.Name?.Length ?? 0) : 0,
            DirectOp.ReadBlocked => r.Slot < BlockedSlots && !NonZero(r.Scope) ? BlockedResultBytes : 0,
            DirectOp.Approval => ApprovalViewValid(r) ? ApprovalResultBytes : 0,
            DirectOp.Heard => r.Index < HeardEntries && CommitmentValid(r.Probe, r.Salt, r.Token) &&
                NameValid(r.Name, DiscoveryNameBytes) ? HeardResultBytes : 0,
            DirectOp.Outgoing => r.OutgoingState is >= 1 and <= 3 ? OutgoingResultBytes : 0,
            DirectOp.Requests => r.Index < RequestEntries && r.RequestId != 0 && r.RemainingMs <= RequestWindowMs &&
                NameValid(r.Name, RequestNameBytes) ? RequestResultBytes : 0,
            DirectOp.ContactsOnly => r.ContactsOnlyOn <= 1 ? ContactsOnlyBytes : 0,
            DirectOp.Start => r.Role is 1 or 2 && r.Again <= 1 && r.Code is >= 1 and <= 999999 && r.RemainingMs <= PairingWindowMs &&
                (NameValid(r.Name, DiscoveryNameBytes) || (r.Again == 1 && r.Name is { Length: 0 })) ? StartResultBytes : 0,
            _ => Header,
        };
    }

    private static bool ReadValid(DirectResult r)
    {
        if (r.Slot >= Conversations) return false;
        // D-287: a name only on an accepted or ready chat (the board took it within the public-name rules).
        if (r.Name is { Length: > 0 } &&
            (r.State is not (DirectState.Accepted or DirectState.Ready) ||
             !NameValid(r.Name, PeerNameBytes))) return false;
        return r.State switch
        {
            DirectState.Empty => r.Generation == 0 && !NonZero(r.Peer) && !NonZero(r.Scope),
            DirectState.WaitingForPeer or DirectState.Accepted or DirectState.Ending =>
                r.Generation == 0 && BindingValid(r.Peer, r.Scope),
            DirectState.Ready => r.Generation != 0 && BindingValid(r.Peer, r.Scope),
            _ => false,
        };
    }

    private static bool AttemptValid(byte[]? attempt) => attempt?.Length == AttemptBytes && NonZero(attempt);

    private static bool ApprovalViewValid(DirectResult r) =>
        AttemptValid(r.Attempt) && r.Kind is >= 1 and <= 8 && r.Local?.Length == Id && r.Peer?.Length == Id &&
        NonZero(r.Local) && NonZero(r.Peer) && !r.Local!.SequenceEqual(r.Peer!) &&
        r.RemainingMs is >= 1 and <= ApprovalWindowMs && (r.Value is null || r.Value.Length == Id);

    // A commitment needs a token; probe ID and salt may be anything (absent means zero).
    private static bool CommitmentValid(byte[]? probe, byte[]? salt, byte[]? token) =>
        (probe is null || probe.Length == ProbeBytes) && (salt is null || salt.Length == SaltBytes) &&
        token?.Length == TokenBytes && NonZero(token);

    private static void WriteCommitment(Span<byte> body, byte[]? probe, byte[]? salt, byte[]? token)
    {
        (probe ?? new byte[ProbeBytes]).CopyTo(body);
        (salt ?? new byte[SaltBytes]).CopyTo(body[ProbeBytes..]);
        token!.CopyTo(body[(ProbeBytes + SaltBytes)..]);
    }

    // The wire name field holds the size byte's worth of name, then zero padding.
    private static byte[]? ReadName(ReadOnlySpan<byte> field, byte size) =>
        size <= field.Length && Zero(field[size..]) ? field[..size].ToArray() : null;

    // A claimed name: 1..max bytes of well-formed UTF-8 without controls (firmware name_valid).
    private static bool NameValid(byte[]? name, int max)
    {
        if (name is null || name.Length == 0 || name.Length > max) return false;
        var i = 0;
        while (i < name.Length)
        {
            var first = name[i++];
            int more;
            uint c, minimum;
            if (first < 0x80) (c, more, minimum) = (first, 0, 0);
            else if (first is >= 0xc2 and <= 0xdf) (c, more, minimum) = (first & 0x1fu, 1, 0x80);
            else if (first is >= 0xe0 and <= 0xef) (c, more, minimum) = (first & 0x0fu, 2, 0x800);
            else if (first is >= 0xf0 and <= 0xf4) (c, more, minimum) = (first & 0x07u, 3, 0x10000);
            else return false;
            if (more > name.Length - i) return false;
            for (var k = 0; k < more; k++)
            {
                var next = name[i++];
                if ((next & 0xc0) != 0x80) return false;
                c = (c << 6) | (next & 0x3fu);
            }
            if (c < minimum || c > 0x10ffff || c is >= 0xd800 and <= 0xdfff || c < 0x20 || c is >= 0x7f and <= 0x9f)
                return false;
        }
        return true;
    }

    private static bool PollValid(DirectCommand c) =>
        c.Slot < Conversations && c.Generation != 0 && (c.Text?.Length ?? 0) == 0;

    private static bool TextValid(byte slot, ulong generation, byte[]? text) =>
        slot < Conversations && generation != 0 && text is { Length: >= 1 and <= TextBytes };

    private static bool BindingValid(byte[]? peer, byte[]? scope) =>
        peer?.Length == Id && scope?.Length == Id && NonZero(peer) && NonZero(scope);

    private static bool NonZero(byte[]? value) => value is not null && value.Any(x => x != 0);

    private static bool Zero(ReadOnlySpan<byte> value)
    {
        foreach (var x in value) if (x != 0) return false;
        return true;
    }

    private static bool HeaderValid(ReadOnlySpan<byte> b) =>
        b.Length is >= Header and <= ConsoleRecordCodec.MaxPayload && b[..4].SequenceEqual("OTDC"u8) &&
        b[4] == 1 && b[5] is >= 1 and <= (byte)DirectOp.BlockKey or (byte)DirectOp.SendFirst && b[7] == 0;

    private static void WriteTextHeader(Span<byte> body, byte slot, ulong generation, uint messageId)
    {
        body[0] = slot;
        BinaryPrimitives.WriteUInt64LittleEndian(body[4..], generation);
        BinaryPrimitives.WriteUInt32LittleEndian(body[12..], messageId);
    }

    private static byte[] Start(DirectOp op, byte status, int size)
    {
        var bytes = new byte[size];
        "OTDC"u8.CopyTo(bytes);
        bytes[4] = 1;
        bytes[5] = (byte)op;
        bytes[6] = status;
        return bytes;
    }
}
