namespace MeshTrail.Core.Protocol;

/// <summary>
/// The chat commands this app uses (OTDC version 1; CompanionDirectConfiguration.kt has them all). Checks of the bytes
/// only: the board decides who may chat, block and send.
/// </summary>
public enum DirectOp : byte
{
    Begin = 1, Review = 2, Accept = 3, Decline = 4, Finish = 5, Read = 6, End = 7, Block = 8, Unblock = 9, ReadBlocked = 10,
    Send = 11, Received = 12, Delivery = 13, Collected = 15, Forget = 26, BlockKey = 29, SendFirst = 32,
}

public enum DirectStatus : byte { Ok, Busy, Refused, Blocked, Full, Expired, Stale, Unavailable, Declined, WrongCode, OtherNeedsUpdate, TryLater }

/// <summary>Ended: the chat is over and only location sharing goes on. This app lists no such chat.</summary>
public enum ChatState : byte { Empty, WaitingForPeer, Accepted, Ready, Ending, Ended }

/// <summary>Delivered: on the other device. Collected: on the other person's phone or computer, which is what people call delivered.</summary>
public enum DeliveryPhase : byte { None, Queued, Delivered, Failed, Unconfirmed, Collected }

/// <summary>The other device's key and the key of this chat with it, as hex.</summary>
public sealed record DirectBinding(string Peer, string Scope)
{
    public override string ToString() => "DirectBinding(redacted)";
}

/// <summary>Each builder gives null when a value is out of range.</summary>
public static class DirectCommand
{
    public const int Header = 8;
    public const int KeyBytes = 32;
    public const int Conversations = 8;
    public const int BlockedDevices = 16;
    public const int MaxTextBytes = 90;
    /// <summary>What a person may send in one text, so that it fits one radio frame.</summary>
    public const int SendTextBytes = 86;
    public const int MaxCode = 999_999;
    /// <summary>Text numbers stay below this; the rest belongs to locations.</summary>
    public const uint TextIdLimit = 0x8000_0000;
    internal const int TextHeader = Header + 16;

    /// <param name="start">True: this device shows the code. False: it joins with a code someone else shows.</param>
    public static byte[]? Begin(bool start, int code)
    {
        if (code is < 1 or > MaxCode) return null;
        var b = Make(DirectOp.Begin, 5);
        b[Header] = (byte)(start ? 1 : 2);
        Wire.Put32(b, Header + 1, (uint)code);
        return b;
    }

    public static byte[] Review() => Make(DirectOp.Review, 0);
    public static byte[] Decline() => Make(DirectOp.Decline, 0);
    public static byte[]? Accept(DirectBinding chat) => Keys(DirectOp.Accept, chat.Peer, chat.Scope);
    public static byte[]? Finish(DirectBinding chat) => Keys(DirectOp.Finish, chat.Peer, chat.Scope);
    public static byte[]? End(DirectBinding chat) => Keys(DirectOp.End, chat.Peer, chat.Scope);
    public static byte[]? Block(DirectBinding chat) => Keys(DirectOp.Block, chat.Peer, chat.Scope);
    public static byte[]? Unblock(string peer) => Keys(DirectOp.Unblock, peer);
    public static byte[]? BlockKey(string peer) => Keys(DirectOp.BlockKey, peer);
    public static byte[]? Forget(string peer) => Keys(DirectOp.Forget, peer);
    public static byte[]? Read(int slot) => Slot(DirectOp.Read, slot, Conversations);
    public static byte[]? ReadBlocked(int slot) => Slot(DirectOp.ReadBlocked, slot, BlockedDevices);

    /// <param name="first">Before the texts the device holds; only for a device with <see cref="Compatibility.Feature.SendFirst"/>.</param>
    public static byte[]? Send(int slot, ulong generation, uint id, string text, bool first = false)
    {
        if (Wire.Bytes(text) is not { Length: >= 1 and <= MaxTextBytes } said) return null;
        return Numbered(first ? DirectOp.SendFirst : DirectOp.Send, slot, generation, id, said);
    }

    public static byte[]? Received(int slot, ulong generation, uint after) => Numbered(DirectOp.Received, slot, generation, after, []);
    public static byte[]? Delivery(int slot, ulong generation, uint id) => id == 0 ? null : Numbered(DirectOp.Delivery, slot, generation, id, []);
    public static byte[]? Collected(int slot, ulong generation, uint id) =>
        id is 0 or >= TextIdLimit ? null : Numbered(DirectOp.Collected, slot, generation, id, []);

    private static byte[] Make(DirectOp op, int body)
    {
        var b = Wire.Record("OTDC"u8, Header + body);
        (b[4], b[5]) = (1, (byte)op);
        return b;
    }

    private static byte[]? Keys(DirectOp op, params string[] keys)
    {
        var body = keys.Select(Convert.FromHexString).ToArray();
        return body.Any(k => k.Length != KeyBytes || Wire.Zero(k)) ? null : [.. Make(op, 0), .. body.SelectMany(k => k)];
    }

    private static byte[]? Slot(DirectOp op, int slot, int count) =>
        slot < 0 || slot >= count ? null : [.. Make(op, 0), (byte)slot];

    private static byte[]? Numbered(DirectOp op, int slot, ulong generation, uint number, byte[] rest)
    {
        if (slot is < 0 or >= Conversations || generation == 0) return null;
        var b = Make(op, 16);
        b[Header] = (byte)slot;
        Wire.Put64(b, Header + 4, generation);
        Wire.Put32(b, Header + 12, number);
        return [.. b, .. rest];
    }
}

/// <summary>The board's answer to a chat command. ToString shows no key, name or text.</summary>
public record DirectReply(DirectOp Op, DirectStatus Status)
{
    private const int Header = DirectCommand.Header;
    private const int Key = DirectCommand.KeyBytes;
    private const int ReadBytes = Header + 12 + 2 * Key;
    /// <summary>What is left of a frame for the other device's name.</summary>
    public const int NameBytes = Fragment.MaxPayloadBytes - ReadBytes;

    public sealed override string ToString() => $"{GetType().Name}({Op}, {Status})";

    public static DirectReply? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length is < Header or > Fragment.MaxPayloadBytes || !b.StartsWith("OTDC"u8) || b[4] != 1 || b[7] != 0 ||
            !Enum.IsDefined((DirectOp)b[5]) || !Enum.IsDefined((DirectStatus)b[6])) return null;
        var (op, status) = ((DirectOp)b[5], (DirectStatus)b[6]);
        // What a chat by code found out about the code comes only from the steps that can find it out.
        var fits = status switch
        {
            DirectStatus.WrongCode => op is DirectOp.Review or DirectOp.Accept or DirectOp.Finish,
            DirectStatus.OtherNeedsUpdate => op is DirectOp.Review,
            DirectStatus.TryLater => op is DirectOp.Begin,
            _ => true,
        };
        if (!fits) return null;
        if (status != DirectStatus.Ok) return b.Length == Header ? new DirectReply(op, status) : null;
        return op switch
        {
            DirectOp.Review => b.Length == Header + 2 * Key && Binding(b[Header..]) is { } found ? new DirectReviewed(found) : null,
            DirectOp.Read => Conversation(b),
            DirectOp.ReadBlocked => b.Length == Header + 4 + Key && Wire.Zero(b.Slice(Header + 1, 3)) && b[Header] < DirectCommand.BlockedDevices
                ? new DirectBlocked(b[Header], Wire.Zero(b[(Header + 4)..]) ? null : Convert.ToHexString(b[(Header + 4)..])) : null,
            DirectOp.Received => Received(b),
            DirectOp.Delivery => Delivery(b),
            _ => b.Length == Header ? new DirectReply(op, status) : null,
        };
    }

    private static DirectBinding? Binding(ReadOnlySpan<byte> keys) => Wire.Zero(keys[..Key]) || Wire.Zero(keys.Slice(Key, Key))
        ? null : new DirectBinding(Convert.ToHexString(keys[..Key]), Convert.ToHexString(keys.Slice(Key, Key)));

    private static DirectConversation? Conversation(ReadOnlySpan<byte> b)
    {
        if (b.Length < ReadBytes) return null;
        int slot = b[Header], named = b[Header + 2];
        var state = (ChatState)b[Header + 1];
        if (slot >= DirectCommand.Conversations || !Enum.IsDefined(state) || b[Header + 3] != 0 || named > NameBytes ||
            b.Length != ReadBytes + named) return null;
        var generation = Wire.U64(b, Header + 4);
        var keys = b.Slice(Header + 12, 2 * Key);
        if (state == ChatState.Empty)
            return generation == 0 && named == 0 && Wire.Zero(keys) ? new DirectConversation(slot, state, 0, null, null) : null;
        if (Binding(keys) is not { } binding || state != ChatState.Ended && state == ChatState.Ready != (generation != 0)) return null;
        string? name = null;
        if (named > 0)
        {
            if (state is not (ChatState.Accepted or ChatState.Ready or ChatState.Ended)) return null;
            name = Wire.Text(b[ReadBytes..]);
            if (name is null || name.Any(char.IsControl)) return null;
        }
        return new DirectConversation(slot, state, generation, binding, name);
    }

    private static DirectReceived? Received(ReadOnlySpan<byte> b)
    {
        const int start = DirectCommand.TextHeader + 4;
        if (b.Length is <= start or > start + DirectCommand.MaxTextBytes || !Wire.Zero(b.Slice(Header + 1, 3))) return null;
        var sender = Wire.U32(b, Header + 16);
        return b[Header] < DirectCommand.Conversations && Wire.U64(b, Header + 4) != 0 && sender is > 0 and < DirectCommand.TextIdLimit &&
               Wire.Text(b[start..]) is { } text
            ? new DirectReceived(b[Header], Wire.U64(b, Header + 4), Wire.U32(b, Header + 12), sender, text) : null;
    }

    private static DirectDelivery? Delivery(ReadOnlySpan<byte> b)
    {
        if (b.Length != DirectCommand.TextHeader || !Wire.Zero(b.Slice(Header + 2, 2))) return null;
        var phase = (DeliveryPhase)b[Header + 1];
        return b[Header] < DirectCommand.Conversations && Wire.U64(b, Header + 4) != 0 && phase != DeliveryPhase.None && Enum.IsDefined(phase)
            ? new DirectDelivery(b[Header], Wire.U64(b, Header + 4), Wire.U32(b, Header + 12), phase) : null;
    }
}

public sealed record DirectReviewed(DirectBinding Binding) : DirectReply(DirectOp.Review, DirectStatus.Ok);
public sealed record DirectConversation(int Slot, ChatState State, ulong Generation, DirectBinding? Binding, string? Name)
    : DirectReply(DirectOp.Read, DirectStatus.Ok);
public sealed record DirectBlocked(int Slot, string? Peer) : DirectReply(DirectOp.ReadBlocked, DirectStatus.Ok);
/// <param name="Serial">The board's own count, to ask for the next one.</param>
/// <param name="Sender">The other side's number for this text, the same on every copy of it.</param>
public sealed record DirectReceived(int Slot, ulong Generation, uint Serial, uint Sender, string Text) : DirectReply(DirectOp.Received, DirectStatus.Ok);
public sealed record DirectDelivery(int Slot, ulong Generation, uint Id, DeliveryPhase Phase) : DirectReply(DirectOp.Delivery, DirectStatus.Ok);
