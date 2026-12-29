using System.Buffers.Binary;
using System.Text;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Tests;

/// <summary>The board's groups, reduced to what the app sees (as in tests/host/pc_member_groups_tests.py).</summary>
internal sealed class FakeGroups
{
    public sealed class Held
    {
        public ulong Id;
        public uint Version = 1;
        public LocationRule Rule;
        public string Name = "";
        public RosterState State = RosterState.Active;
        public List<(string Name, byte Key)> Members = [];
        public byte[] Wire = [];
        public GroupScope Scope = null!;
        public Dictionary<byte, PairState> Pairs = [];

        /// <summary>After a change: a new version of the list, with its digest.</summary>
        public Held Sign()
        {
            Wire = Roster(this);
            Scope = new GroupScope(Convert.ToHexString(Key(Members[0].Key)), Id, GroupRoster.Digest(Wire));
            return this;
        }
    }

    public const byte Own = 77;
    public readonly Held?[] Slots = new Held?[GroupCommand.Groups];
    public readonly List<(ulong Group, string Text)> Sent = [];
    public readonly List<(uint Serial, ulong Group, byte Sender, uint Number, int Missing, bool Conflict, string Text)> Inbox = [];
    public readonly List<GroupOp> Asked = [];
    /// <summary>The board may drop every text up to the highest of these.</summary>
    public uint MayDrop;
    public uint Boot = 0x51;
    public GroupStatus DiscoverStatus, SendStatus, JoinStatus, InviteStatus, LeaveStatus, CreateStatus;
    /// <summary>What a text gets when it is sent, and what is said of it later. Null: the board follows it no more.</summary>
    public (int Total, int NoPair) Recipients = (3, 0);
    public (int Delivered, int Failed)? Reached = (3, 0);
    public readonly Queue<JoinStep> JoinSteps = new();
    public JoinSide Side = JoinSide.Joiner;
    /// <summary>How often the list is still read without the group after the join ended.</summary>
    public int ListAfter = 2;
    public byte[] Uploaded = [];
    private JoinStep lastStep;
    private Held? joining;

    public static byte[] Key(byte key) => [.. Enumerable.Repeat(key, 32)];
    public static string Tag(byte key) => Convert.ToHexString(Key(key))[..16];

    public Held Add(int slot, ulong id, string name, params (string Name, byte Key)[] members) =>
        Slots[slot] = new Held { Id = id, Name = name, Version = (uint)members.Length, Members = [.. members] }.Sign();

    public void Says(ulong group, byte sender, uint number, string text, int missing = 0, bool conflict = false)
    {
        lock (Inbox) Inbox.Add(((uint)Inbox.Count + 1, group, sender, number, missing, conflict, text));
    }

    public static byte[] Invite(ulong group, string name, LocationRule rule, byte admin = 11, byte id = 0x33)
    {
        var label = Encoding.UTF8.GetBytes(name);
        var b = new byte[GroupInvite.MinBytes + label.Length];
        b.AsSpan().Fill(5);
        byte[] head = [.. "OTGQ"u8, 1, 1, 2, 0, .. Key(admin)];
        head.CopyTo(b, 0);
        BinaryPrimitives.WriteUInt64BigEndian(b.AsSpan(40), group);
        BinaryPrimitives.WriteUInt32BigEndian(b.AsSpan(48), 3);
        b.AsSpan(84, 16).Fill(id);
        (b[100], b[101], b[102]) = ((byte)rule, 1, (byte)label.Length);
        label.CopyTo(b, 103);
        return b;
    }

    public static byte[] Roster(Held g)
    {
        var b = new List<byte>([.. "OTGR"u8, 2, .. Big(g.Id, 8), .. Big(g.Version, 4), .. Enumerable.Repeat((byte)(g.Version == 1 ? 0 : 7), 32),
            (byte)g.Rule, (byte)(g.State == RosterState.Ended ? 1 : 0)]);
        var name = Encoding.UTF8.GetBytes(g.Name);
        b.AddRange([(byte)name.Length, .. name, (byte)g.Members.Count]);
        for (var i = 0; i < g.Members.Count; i++)
        {
            var alias = Encoding.UTF8.GetBytes(g.Members[i].Name);
            b.AddRange([(byte)(i == 0 ? 1 : 2), .. Big((ulong)i + 1, 4), .. Key(g.Members[i].Key), (byte)alias.Length, .. alias]);
        }
        b.AddRange(Enumerable.Repeat((byte)9, 64));
        return [.. b];
    }

    private static byte[] Big(ulong value, int bytes)
    {
        var b = new byte[8];
        BinaryPrimitives.WriteUInt64BigEndian(b, value);
        return b[(8 - bytes)..];
    }

    private static byte[] Keys(GroupScope s) => [.. Convert.FromHexString(s.Admin), .. BitConverter.GetBytes(s.Id), .. Convert.FromHexString(s.Digest)];

    public byte[] Answer(byte[] p)
    {
        var op = (GroupOp)p[5];
        lock (Asked) Asked.Add(op);
        var body = p[8..];
        switch (op)
        {
            case GroupOp.Discover:
                return Say(DiscoverStatus);
            case GroupOp.ReadRoster:
                if (body[0] == 0 && joining is not null && lastStep == JoinStep.Joined && --ListAfter <= 0)
                {
                    Slots[Array.IndexOf(Slots, null)] = joining;
                    joining = null;
                }
                if (Slots[body[0]] is not { } held) return Say(GroupStatus.Missing);
                var from = BitConverter.ToUInt16(body, 2);
                return Say(GroupStatus.Ok, [body[0], (byte)held.State, .. body[2..4], .. BitConverter.GetBytes((ushort)held.Wire.Length), .. Keys(held.Scope),
                    .. held.Wire.Skip(from).Take(GroupCommand.ChunkBytes)]);
            case GroupOp.Create:
                if (CreateStatus != GroupStatus.Ok) return Say(CreateStatus);
                var made = Add(Array.IndexOf(Slots, null), 0x1000, Encoding.UTF8.GetString(body[2..]), ("Nina", Own));
                made.Rule = (LocationRule)body[0];
                return Say(GroupStatus.Ok, Keys(made.Sign().Scope));
            case GroupOp.Invite:
                if (InviteStatus != GroupStatus.Ok) return Say(InviteStatus);
                return Say(GroupStatus.Ok, [.. body[..72], .. Enumerable.Repeat((byte)0x33, 16), .. BitConverter.GetBytes((ushort)Code(body).Length)]);
            case GroupOp.ReadInvite:
                var at = BitConverter.ToUInt16(body, 16);
                var code = invited!;
                return Say(GroupStatus.Ok, [.. body[..18], .. BitConverter.GetBytes((ushort)code.Length), .. code.Skip(at).Take(96)]);
            case GroupOp.Join:
                if (JoinStatus != GroupStatus.Ok) return Say(JoinStatus);
                var (offset, total) = (BitConverter.ToUInt16(body, 0), BitConverter.ToUInt16(body, 2));
                Uploaded = [.. Uploaded.Take(offset), .. body[4..]];
                if (Uploaded.Length < total) return Say(GroupStatus.Ok, body[..4]);
                var to = GroupInvite.Decode(Uploaded)!;
                joining = new Held { Id = to.Group, Name = to.Label, Rule = to.Rule, Version = 3, Members = [("Marko", 11), ("Ana", 12), ("Nina", Own)] }.Sign();
                joining.Pairs = new() { [11] = PairState.Connected, [12] = PairState.Connecting };
                return Say(GroupStatus.Ok, [.. body[..4], .. Keys(joining.Scope), .. to.Id]);
            case GroupOp.JoinProgress:
                if (JoinSteps.TryDequeue(out var step)) lastStep = step;
                var with = joining?.Id ?? Slots.FirstOrDefault(s => s is not null)?.Id ?? 0;
                return Say(GroupStatus.Ok, lastStep == JoinStep.None ? new byte[12] : [(byte)lastStep, (byte)Side, 0, 0, .. BitConverter.GetBytes(with)]);
            case GroupOp.Received:
                lock (Inbox)
                {
                    var after = BitConverter.ToUInt32(body);
                    MayDrop = Math.Max(MayDrop, after);
                    var m = Inbox.FirstOrDefault(m => m.Serial > after);
                    if (m.Text is null) return Say(GroupStatus.Missing);
                    var text = Encoding.UTF8.GetBytes(m.Text);
                    return Say(GroupStatus.Ok, [.. BitConverter.GetBytes(Boot), .. BitConverter.GetBytes(m.Serial), .. BitConverter.GetBytes(m.Group), .. Key(m.Sender)[..8],
                        .. BitConverter.GetBytes(m.Number), (byte)(m.Conflict ? 1 : 0), (byte)m.Missing, (byte)text.Length, .. text]);
                }
        }
        var id = BitConverter.ToUInt64(body, op is GroupOp.StopTrust or GroupOp.End or GroupOp.Forget or GroupOp.Leave ? 32 : 0);
        var slot = Array.FindIndex(Slots, s => s?.Id == id);
        if (slot < 0) return Say(GroupStatus.Missing);
        var group = Slots[slot]!;
        switch (op)
        {
            case GroupOp.Send:
                if (SendStatus != GroupStatus.Ok) return Say(SendStatus);
                Sent.Add((id, Encoding.UTF8.GetString(body[9..])));
                return Say(GroupStatus.Ok, [.. body[..8], .. BitConverter.GetBytes((uint)Sent.Count), (byte)Recipients.Total, (byte)Recipients.NoPair]);
            case GroupOp.Delivery:
                return Reached is not { } r ? Say(GroupStatus.Missing)
                    : Say(GroupStatus.Ok, [.. body[..12], (byte)Recipients.Total, (byte)Recipients.NoPair, (byte)r.Delivered, (byte)r.Failed]);
            case GroupOp.Pairs:
                var others = group.Members.Where(m => m.Key != Own).ToList();
                return Say(GroupStatus.Ok, [.. body[..8], (byte)others.Count,
                    .. others.SelectMany(m => (byte[])[.. Key(m.Key)[..8], (byte)group.Pairs.GetValueOrDefault(m.Key, PairState.Connected)])]);
            case GroupOp.Admin:
                return Say(GroupStatus.Ok, [.. body[..8], (byte)(group.Members[0].Key == Own ? 1 : 0)]);
        }
        if (!body.AsSpan().SequenceEqual(Keys(group.Scope))) return Say(GroupStatus.Stale);
        switch (op)
        {
            case GroupOp.Leave:
                return LeaveStatus == GroupStatus.Ok ? Say(GroupStatus.Ok, body) : Say(LeaveStatus);
            case GroupOp.StopTrust:
                group.State = RosterState.Distrusted;
                return Say(GroupStatus.Ok, body);
            case GroupOp.End:
                (group.State, group.Version) = (RosterState.Ended, group.Version + 1);
                return Say(GroupStatus.Ok, Keys(group.Sign().Scope));
            default:
                Slots[slot] = null;
                return Say(GroupStatus.Ok, body);
        }

        byte[] Say(GroupStatus answer, params byte[] rest) => [.. "OTGC"u8, 1, (byte)op, (byte)answer, 0, .. rest];
    }

    private byte[]? invited;
    private byte[] Code(byte[] scope) => invited = Invite(BitConverter.ToUInt64(scope, 32), Encoding.UTF8.GetString(scope[73..]), LocationRule.Off, scope[0]);
}
