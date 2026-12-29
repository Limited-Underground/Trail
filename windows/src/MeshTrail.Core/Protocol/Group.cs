using System.Buffers.Binary;
using System.Security.Cryptography;

namespace MeshTrail.Core.Protocol;

/// <summary>
/// The group commands this app uses (OTGC version 1; CompanionGroupConfiguration.kt has them all). Checks of the bytes
/// only: the board verifies signatures and decides who may invite, join and send.
/// </summary>
public enum GroupOp : byte
{
    Discover = 1, Create = 2, StopTrust = 3, ReadRoster = 4, Invite = 5, ReadInvite = 6, Join = 7, JoinProgress = 8, End = 9,
    Send = 10, Received = 11, Delivery = 12, Pairs = 15, Forget = 16, Leave = 17, Admin = 19,
}

public enum GroupStatus : byte { Ok, Unavailable, Refused, Stale, Uncertain, Missing, RecordsFull }

/// <summary>Distrusted: this device left the group or was taken off it.</summary>
public enum RosterState : byte { None, Active, Distrusted, Ended }

public enum LocationRule : byte { Off, Preferred, Required }

public enum PairState : byte { None, Connected, NeedsOk, Waiting, Connecting, Failed }

public enum JoinStep : byte
{
    None, Waiting, ReviewIds, ReviewCode, WaitingPeer, Saving, Joined, Cancelled, Failed, UpdateThisDevice, UpdateOtherDevice,
}

public enum JoinSide : byte { None, Joiner, Admin }

/// <summary>One version of a group's member list: the administrator's key, the group and the digest of the list, as hex.</summary>
public sealed record GroupScope(string Admin, ulong Id, string Digest)
{
    public const int Bytes = 72;
    public override string ToString() => "GroupScope(redacted)";

    internal byte[]? Encode()
    {
        byte[] admin = Convert.FromHexString(Admin), digest = Convert.FromHexString(Digest);
        return Id == 0 || admin.Length != 32 || digest.Length != 32 || Wire.Zero(admin) || Wire.Zero(digest)
            ? null : [.. admin, .. BitConverter.GetBytes(Id), .. digest];
    }

    internal static GroupScope? Read(ReadOnlySpan<byte> b)
    {
        var admin = b[..32];
        var id = Wire.U64(b, 32);
        var digest = b.Slice(40, 32);
        return id == 0 || Wire.Zero(admin) || Wire.Zero(digest) ? null : new(Convert.ToHexString(admin), id, Convert.ToHexString(digest));
    }
}

/// <summary>Each builder gives null when a value is out of range.</summary>
public static class GroupCommand
{
    internal const int Header = 8;
    public const int Groups = 4;
    public const int Members = 6;
    public const int TextBytes = 80;
    public const int NameChars = 40;
    public const int NameBytes = 47;
    internal const int ChunkBytes = 42;
    internal const int RosterBytes = 584;
    internal const int PageBytes = 96;
    internal const int TagBytes = 8;

    public static byte[] Discover() => Make(GroupOp.Discover);
    public static byte[] JoinProgress() => Make(GroupOp.JoinProgress);
    public static byte[]? StopTrust(GroupScope scope) => Scoped(GroupOp.StopTrust, scope);
    public static byte[]? End(GroupScope scope) => Scoped(GroupOp.End, scope);
    public static byte[]? Forget(GroupScope scope) => Scoped(GroupOp.Forget, scope);
    public static byte[]? Leave(GroupScope scope) => Scoped(GroupOp.Leave, scope);
    public static byte[]? Pairs(ulong group) => Grouped(GroupOp.Pairs, group);
    public static byte[]? Admin(ulong group) => Grouped(GroupOp.Admin, group);

    public static bool NameValid(string name) => Wire.NameValid(name, NameChars, NameBytes);

    public static byte[]? Create(LocationRule rule, string name) =>
        !Enum.IsDefined(rule) || !NameValid(name) ? null : [.. Make(GroupOp.Create), (byte)rule, .. Counted(name)];

    public static byte[]? Invite(GroupScope scope, string label) =>
        !NameValid(label) || scope.Encode() is not { } keys ? null : [.. Make(GroupOp.Invite), .. keys, .. Counted(label)];

    /// <param name="scope">What the first part said; null when asking for the first part.</param>
    public static byte[]? ReadRoster(int slot, int offset = 0, GroupScope? scope = null, RosterState state = RosterState.None)
    {
        if (!Position(slot, offset) || offset == 0 != (scope is null) || offset == 0 != (state == RosterState.None)) return null;
        byte[] first = [.. Make(GroupOp.ReadRoster), (byte)slot, (byte)state, .. BitConverter.GetBytes((ushort)offset)];
        return scope is null ? first : scope.Encode() is { } keys ? [.. first, .. keys] : null;
    }

    public static byte[]? ReadInvite(byte[] id, int offset) =>
        id.Length != GroupInvite.IdBytes || Wire.Zero(id) || offset is < 0 or >= GroupInvite.MaxBytes || offset % PageBytes != 0
            ? null : [.. Make(GroupOp.ReadInvite), .. id, .. BitConverter.GetBytes((ushort)offset)];

    public static byte[]? Join(byte[] invite, int offset) => Page(offset, invite.Length) is not (> 0 and var count) ? null :
        [.. Make(GroupOp.Join), .. BitConverter.GetBytes((ushort)offset), .. BitConverter.GetBytes((ushort)invite.Length), .. invite.AsSpan(offset, count)];

    public static byte[]? Send(ulong group, string text) => group == 0 || Wire.Bytes(text) is not { Length: >= 1 and <= TextBytes } said
        ? null : [.. Make(GroupOp.Send), .. BitConverter.GetBytes(group), (byte)said.Length, .. said];

    public static byte[] Received(uint after) => [.. Make(GroupOp.Received), .. BitConverter.GetBytes(after)];

    public static byte[]? Delivery(ulong group, uint number) =>
        group == 0 ? null : [.. Make(GroupOp.Delivery), .. BitConverter.GetBytes(group), .. BitConverter.GetBytes(number)];

    /// <summary>How many bytes of an invite the page at this place has; 0 when there is no such page.</summary>
    internal static int Page(int offset, int total) =>
        total is < GroupInvite.MinBytes or > GroupInvite.MaxBytes || offset < 0 || offset >= total || offset % PageBytes != 0
            ? 0 : Math.Min(PageBytes, total - offset);

    internal static bool Position(int slot, int offset) => slot is >= 0 and < Groups && offset is >= 0 and < RosterBytes && offset % ChunkBytes == 0;

    private static byte[] Make(GroupOp op) => [.. "OTGC"u8, 1, (byte)op, 0, 0];
    private static byte[] Counted(string text) => Wire.Bytes(text) is { } b ? [(byte)b.Length, .. b] : [];
    private static byte[]? Scoped(GroupOp op, GroupScope scope) => scope.Encode() is { } keys ? [.. Make(op), .. keys] : null;
    private static byte[]? Grouped(GroupOp op, ulong group) => group == 0 ? null : [.. Make(op), .. BitConverter.GetBytes(group)];
}

/// <summary>The board's answer to a group command. ToString shows no key, name or text.</summary>
public record GroupReply(GroupOp Op, GroupStatus Status)
{
    private const int Header = GroupCommand.Header;

    public sealed override string ToString() => $"{GetType().Name}({Op}, {Status})";

    public static GroupReply? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length is < Header or > Fragment.MaxPayloadBytes || !b.StartsWith("OTGC"u8) || b[4] != 1 || b[7] != 0 ||
            !Enum.IsDefined((GroupOp)b[5]) || !Enum.IsDefined((GroupStatus)b[6])) return null;
        var (op, status) = ((GroupOp)b[5], (GroupStatus)b[6]);
        var fits = status switch
        {
            GroupStatus.RecordsFull => op is GroupOp.Create or GroupOp.Join,
            GroupStatus.Missing => op is GroupOp.ReadRoster or GroupOp.Send or GroupOp.Received or GroupOp.Delivery or GroupOp.Pairs or GroupOp.Admin,
            GroupStatus.Ok or GroupStatus.Unavailable => true,
            _ => op != GroupOp.Discover,
        };
        if (!fits) return null;
        if (status != GroupStatus.Ok || op == GroupOp.Discover) return b.Length == Header ? new GroupReply(op, status) : null;
        var body = b[Header..];
        return op switch
        {
            GroupOp.ReadRoster => Roster(body),
            GroupOp.Invite => Invited(body),
            GroupOp.ReadInvite => InvitePage(body),
            GroupOp.Join => Joined(body),
            GroupOp.JoinProgress => Progress(body),
            GroupOp.Send or GroupOp.Delivery => Delivery(op, body),
            GroupOp.Received => Received(body),
            GroupOp.Pairs => Pairs(body),
            GroupOp.Admin => body.Length == 9 && Wire.U64(body, 0) != 0 && body[8] <= 1 ? new GroupAdmin(Wire.U64(body, 0), body[8] == 1) : null,
            _ => body.Length == GroupScope.Bytes && GroupScope.Read(body) is { } scope ? new GroupChanged(op, scope) : null,
        };
    }

    private static GroupRosterPart? Roster(ReadOnlySpan<byte> b)
    {
        const int start = 6 + GroupScope.Bytes;
        if (b.Length <= start) return null;
        int slot = b[0], offset = Wire.U16(b, 2), total = Wire.U16(b, 4);
        var state = (RosterState)b[1];
        return state is RosterState.None or > RosterState.Ended || !GroupCommand.Position(slot, offset) || total <= offset || total > GroupCommand.RosterBytes ||
               b.Length - start != Math.Min(GroupCommand.ChunkBytes, total - offset) || GroupScope.Read(b[6..]) is not { } scope
            ? null : new GroupRosterPart(slot, state, offset, total, scope, b[start..].ToArray());
    }

    private static GroupInvited? Invited(ReadOnlySpan<byte> b)
    {
        if (b.Length != GroupScope.Bytes + GroupInvite.IdBytes + 2 || GroupScope.Read(b) is not { } scope) return null;
        var id = b.Slice(GroupScope.Bytes, GroupInvite.IdBytes);
        var total = Wire.U16(b, GroupScope.Bytes + GroupInvite.IdBytes);
        return Wire.Zero(id) || total is < GroupInvite.MinBytes or > GroupInvite.MaxBytes ? null : new GroupInvited(scope, id.ToArray(), total);
    }

    private static GroupInvitePage? InvitePage(ReadOnlySpan<byte> b)
    {
        const int start = GroupInvite.IdBytes + 4;
        if (b.Length < start) return null;
        int offset = Wire.U16(b, GroupInvite.IdBytes), total = Wire.U16(b, GroupInvite.IdBytes + 2);
        var count = GroupCommand.Page(offset, total);
        return count == 0 || b.Length != start + count || Wire.Zero(b[..GroupInvite.IdBytes])
            ? null : new GroupInvitePage(b[..GroupInvite.IdBytes].ToArray(), offset, total, b[start..].ToArray());
    }

    private static GroupJoinTaken? Joined(ReadOnlySpan<byte> b)
    {
        const int whole = 4 + GroupScope.Bytes + GroupInvite.IdBytes;
        if (b.Length is not (4 or whole)) return null;
        int offset = Wire.U16(b, 0), total = Wire.U16(b, 2);
        var count = GroupCommand.Page(offset, total);
        // Only the answer to the last page says which group it is.
        if (count == 0 || offset + count == total != (b.Length == whole)) return null;
        if (b.Length == 4) return new GroupJoinTaken(offset, total, null, null);
        var id = b[(4 + GroupScope.Bytes)..];
        return GroupScope.Read(b[4..]) is { } scope && !Wire.Zero(id) ? new GroupJoinTaken(offset, total, scope, id.ToArray()) : null;
    }

    private static GroupJoining? Progress(ReadOnlySpan<byte> b)
    {
        if (b.Length != 12 || b[2] != 0 || b[3] != 0) return null;
        var (step, side, group) = ((JoinStep)b[0], (JoinSide)b[1], Wire.U64(b, 4));
        return Enum.IsDefined(step) && Enum.IsDefined(side) && step == JoinStep.None == (side == JoinSide.None) && step == JoinStep.None == (group == 0)
            ? new GroupJoining(step, side, group) : null;
    }

    private static GroupDelivery? Delivery(GroupOp op, ReadOnlySpan<byte> b)
    {
        var send = op == GroupOp.Send;
        if (b.Length != (send ? 14 : 16)) return null;
        var (group, number, total, noPair) = (Wire.U64(b, 0), Wire.U32(b, 8), b[12], b[13]);
        var (delivered, failed) = send ? (0, 0) : (b[14], b[15]);
        return group == 0 || number == 0 && (send || failed != 0) || delivered + failed > total || total + noPair > GroupCommand.Members - 1
            ? null : new GroupDelivery(op, group, number, total, noPair, delivered, failed);
    }

    private static GroupReceived? Received(ReadOnlySpan<byte> b)
    {
        const int start = 31;
        if (b.Length <= start || b[28] > 1 || b[30] is 0 or > GroupCommand.TextBytes || b.Length != start + b[30]) return null;
        var (serial, group, number) = (Wire.U32(b, 4), Wire.U64(b, 8), Wire.U32(b, 24));
        return serial == 0 || group == 0 || number == 0 || Wire.Text(b[start..]) is not { } text ? null
            : new GroupReceived(Wire.U32(b, 0), serial, group, Convert.ToHexString(b.Slice(16, GroupCommand.TagBytes)), number, b[28] == 1, b[29], text);
    }

    private static GroupPairs? Pairs(ReadOnlySpan<byte> b)
    {
        const int each = GroupCommand.TagBytes + 1;
        if (b.Length < 9 || Wire.U64(b, 0) == 0 || b[8] > GroupCommand.Members - 1 || b.Length != 9 + b[8] * each) return null;
        var states = new Dictionary<string, PairState>();
        for (var at = 9; at < b.Length; at += each)
        {
            var tag = b.Slice(at, GroupCommand.TagBytes);
            var state = (PairState)b[at + GroupCommand.TagBytes];
            if (Wire.Zero(tag) || !Enum.IsDefined(state)) return null;
            states[Convert.ToHexString(tag)] = state;
        }
        return new GroupPairs(Wire.U64(b, 0), states);
    }
}

public sealed record GroupChanged(GroupOp Op, GroupScope Scope) : GroupReply(Op, GroupStatus.Ok);
public sealed record GroupRosterPart(int Slot, RosterState State, int Offset, int Total, GroupScope Scope, byte[] Data) : GroupReply(GroupOp.ReadRoster, GroupStatus.Ok);
public sealed record GroupInvited(GroupScope Scope, byte[] Id, int Total) : GroupReply(GroupOp.Invite, GroupStatus.Ok);
public sealed record GroupInvitePage(byte[] Id, int Offset, int Total, byte[] Data) : GroupReply(GroupOp.ReadInvite, GroupStatus.Ok);
public sealed record GroupJoinTaken(int Offset, int Total, GroupScope? Scope, byte[]? Id) : GroupReply(GroupOp.Join, GroupStatus.Ok);
public sealed record GroupJoining(JoinStep Step, JoinSide Side, ulong Group) : GroupReply(GroupOp.JoinProgress, GroupStatus.Ok);
/// <param name="Total">How many members the board sends it to; <paramref name="NoPair"/> are the others.</param>
/// <param name="Delivered">Whose board has it. Nobody says whether their phone does.</param>
public sealed record GroupDelivery(GroupOp Op, ulong Group, uint Number, int Total, int NoPair, int Delivered, int Failed) : GroupReply(Op, GroupStatus.Ok);
/// <param name="Serial">The board's own count since <paramref name="Boot"/>, to ask for the next one.</param>
/// <param name="Sender">The first bytes of the sender's key, as hex.</param>
/// <param name="Number">The sender's number for this text in this group; it never comes again for another text.</param>
/// <param name="MissingBefore">How many earlier ones of this sender did not come.</param>
public sealed record GroupReceived(uint Boot, uint Serial, ulong Group, string Sender, uint Number, bool Conflict, int MissingBefore, string Text)
    : GroupReply(GroupOp.Received, GroupStatus.Ok);
/// <summary>Every member but this device, and whether the two are connected.</summary>
public sealed record GroupPairs(ulong Group, IReadOnlyDictionary<string, PairState> States) : GroupReply(GroupOp.Pairs, GroupStatus.Ok);
public sealed record GroupAdmin(ulong Group, bool Administers) : GroupReply(GroupOp.Admin, GroupStatus.Ok);

/// <summary>What an invite says (decodeInvite) and the text that carries it (V1InviteCodeText). It works once, for 3 minutes.</summary>
public sealed record GroupInvite(string Admin, ulong Group, LocationRule Rule, string Label, byte[] Id)
{
    public const int IdBytes = 16;
    public const int MinBytes = 167;
    public const int MaxBytes = 287;
    private const string Prefix = "MESHTRAIL-INVITE-1:";

    public override string ToString() => "GroupInvite(redacted)";

    public static GroupInvite? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length is < MinBytes or > MaxBytes || !b.StartsWith("OTGQ"u8) || b[4] != 1 || b[5] != 1 || b[6] != 2 || b[7] != 0 ||
            b.Length != MinBytes + b[102] || b[100] > 2 || b[101] != 1) return null;
        var group = BinaryPrimitives.ReadUInt64BigEndian(b[40..]);
        return group == 0 || BinaryPrimitives.ReadUInt32BigEndian(b[48..]) == 0 || Wire.Zero(b.Slice(84, IdBytes)) ||
               Wire.Text(b.Slice(103, b[102])) is not { } label || !GroupCommand.NameValid(label)
            ? null : new GroupInvite(Convert.ToHexString(b.Slice(8, 32)), group, (LocationRule)b[100], label, b.Slice(84, IdBytes).ToArray());
    }

    public static string Text(byte[] invite) => Prefix + Convert.ToBase64String(invite).TrimEnd('=').Replace('+', '-').Replace('/', '_');

    /// <summary>The bytes of an invite code. A mail or a chat may have broken it into lines; no code has a space inside.</summary>
    public static byte[]? Bytes(string text)
    {
        var code = string.Concat(text.Where(c => !char.IsWhiteSpace(c)));
        if (!code.StartsWith(Prefix, StringComparison.Ordinal)) return null;
        var body = code[Prefix.Length..].Replace('-', '+').Replace('_', '/');
        var bytes = new byte[MaxBytes + 3];
        return Convert.TryFromBase64String(body.PadRight((body.Length + 3) / 4 * 4, '='), bytes, out var length) &&
               length is >= MinBytes and <= MaxBytes && Text(bytes[..length]) == code ? bytes[..length] : null;
    }
}

public sealed record RosterMember(string Alias, bool Administrator, string Key)
{
    public override string ToString() => "RosterMember(redacted)";
}

/// <summary>A group's signed member list (GroupRosterWire.kt), checked against what the board said of it.</summary>
public sealed record GroupRoster(LocationRule Rule, string Name, bool Ended, IReadOnlyList<RosterMember> Members)
{
    private const int SignatureBytes = 64;

    public override string ToString() => $"GroupRoster(members={Members.Count})";

    public static string Digest(ReadOnlySpan<byte> b) => Convert.ToHexString(SHA256.HashData([.. "OpenTrail group roster digest v1"u8, .. b]));

    public static GroupRoster? Decode(ReadOnlySpan<byte> b, GroupScope scope) =>
        Decode(b, out var group) is { } roster && group == scope.Id && roster.Members[0].Key == scope.Admin && Digest(b) == scope.Digest ? roster : null;

    private static GroupRoster? Decode(ReadOnlySpan<byte> b, out ulong group)
    {
        group = 0;
        if (b.Length is < 51 + SignatureBytes or > GroupCommand.RosterBytes || !b.StartsWith("OTGR"u8) || b[4] is not (1 or 2) ||
            b[4] == 1 && b.Length > 439 || b[49] > 2) return null;
        var end = b.Length - SignatureBytes;
        var (name, ended, at) = ("", false, 50);
        if (b[4] == 2)
        {
            if (end < 53 || b[50] > 1 || b[51] > GroupCommand.NameBytes || end - 52 < b[51] + 1) return null;
            ended = b[50] == 1;
            if (Wire.Text(b.Slice(52, b[51])) is not { } label || label.Any(char.IsControl)) return null;
            (name, at) = (label, 52 + b[51]);
        }
        int count = b[at++];
        if (count is < 1 or > GroupCommand.Members) return null;
        group = BinaryPrimitives.ReadUInt64BigEndian(b[5..]);
        var version = BinaryPrimitives.ReadUInt32BigEndian(b[13..]);
        var members = new List<RosterMember>();
        uint before = 0;
        for (var i = 0; i < count; i++)
        {
            if (end - at < 38) return null;
            var added = BinaryPrimitives.ReadUInt32BigEndian(b[(at + 1)..]);
            var (role, key, size) = (b[at], Convert.ToHexString(b.Slice(at + 5, 32)), b[at + 37]);
            at += 38;
            if (size < 1 || size > (b[4] == 1 ? 16 : 32) || end - at < size || Wire.Text(b.Slice(at, size)) is not { } alias || alias.Any(char.IsControl) ||
                role != (i == 0 ? 1 : 2) || i == 0 && added != 1 || added <= before || added > version ||
                members.Exists(m => m.Key == key || m.Alias == alias)) return null;
            members.Add(new RosterMember(alias, i == 0, key));
            before = added;
            at += size;
        }
        var first = version == 1;
        return at != end || group == 0 || version == 0 || first != Wire.Zero(b.Slice(17, 32)) || first && count != 1 || ended && version < 2
            ? null : new GroupRoster((LocationRule)b[49], name, ended, members);
    }
}
