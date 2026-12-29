using System.Buffers.Binary;
using System.Text;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Tests;

/// <summary>The board's private chats, reduced to what the app sees (as in tests/host/pc_member_direct_tests.py).</summary>
internal sealed class FakeChats
{
    public sealed class Conversation(string name, byte[] peer, byte[] scope)
    {
        public string Name = name;
        public byte[] Peer = peer;
        public byte[] Scope = scope;
        public ChatState State = ChatState.Ready;
        public ulong Generation = 9;
        public readonly List<(uint Serial, uint Sender, string Text)> Inbox = [];
        /// <summary>How far each text this app sent got; one that is not listed is where <see cref="FakeChats.Phase"/> says.</summary>
        public readonly Dictionary<uint, DeliveryPhase> Reached = [];

        public void Says(string text, uint? sender = null)
        {
            lock (Inbox) Inbox.Add(((uint)Inbox.Count + 1, sender ?? (uint)(1000 + Inbox.Count), text));
        }
    }

    public readonly Conversation?[] Slots = new Conversation?[DirectCommand.Conversations];
    public readonly byte[]?[] Blocked = new byte[]?[DirectCommand.BlockedDevices];
    public readonly List<(int Slot, ulong Generation, uint Id, string Text)> Sent = [];
    public readonly List<uint> Collected = [];
    public readonly List<byte[]> Forgotten = [];
    public readonly List<DirectOp> Asked = [];
    /// <summary>Whom a chat by code finds.</summary>
    public Conversation Other = Someone("Ana", 40);
    public (bool Start, int Code)? Begun;
    public int ReviewBusy;
    public int FinishBusy;
    public int Declined;
    public DirectStatus BeginStatus, ReviewStatus, AcceptStatus, SendStatus, EndStatus, CollectedStatus, ReadStatus, BlockStatus, ForgetStatus;
    public DeliveryPhase Phase = DeliveryPhase.Collected;

    public static Conversation Someone(string name, byte key) =>
        new(name, [.. Enumerable.Range(key, 32).Select(i => (byte)i)], [.. Enumerable.Range(key + 100, 32).Select(i => (byte)i)]);

    public Conversation Add(int slot, string name, byte key) => Slots[slot] = Someone(name, key);

    public byte[] Answer(byte[] p)
    {
        var op = (DirectOp)p[5];
        lock (Asked) Asked.Add(op);
        var body = p.AsSpan(8);
        switch (op)
        {
            case DirectOp.Begin:
                Begun = (body[0] == 1, BinaryPrimitives.ReadInt32LittleEndian(body[1..]));
                return Say(BeginStatus);
            case DirectOp.Decline:
                Declined++;
                return Say();
            case DirectOp.Review:
                if (ReviewBusy-- > 0) return Say(DirectStatus.Busy);
                return ReviewStatus == DirectStatus.Ok ? Say(DirectStatus.Ok, [.. Other.Peer, .. Other.Scope]) : Say(ReviewStatus);
            case DirectOp.Accept:
                return Say(AcceptStatus);
            case DirectOp.Finish:
                if (FinishBusy-- > 0) return Say(DirectStatus.Busy);
                Slots[Array.FindIndex(Slots, s => s is null || s.Peer.SequenceEqual(Other.Peer))] = Other;
                return Say();
            case DirectOp.Read:
                if (ReadStatus != DirectStatus.Ok) return Say(ReadStatus);
                if (Slots[body[0]] is not { } c) return Say(DirectStatus.Ok, [body[0], .. new byte[75]]);
                var name = c.State is ChatState.Ready or ChatState.Accepted ? Encoding.UTF8.GetBytes(c.Name) : [];
                return Say(DirectStatus.Ok, [body[0], (byte)c.State, (byte)name.Length, 0,
                    .. BitConverter.GetBytes(c.State == ChatState.Ready ? c.Generation : 0), .. c.Peer, .. c.Scope, .. name]);
            case DirectOp.ReadBlocked:
                return Say(DirectStatus.Ok, [body[0], 0, 0, 0, .. Blocked[body[0]] ?? new byte[32]]);
            case DirectOp.End or DirectOp.Block:
                var status = op == DirectOp.End ? EndStatus : BlockStatus;
                if (status != DirectStatus.Ok) return Say(status);
                var peer = body[..32].ToArray();
                Slots[Array.FindIndex(Slots, s => s is not null && s.Peer.SequenceEqual(peer))] = null;
                if (op == DirectOp.Block) Blocked[Array.IndexOf(Blocked, null)] = peer;
                return Say();
            case DirectOp.BlockKey:
                if (BlockStatus == DirectStatus.Ok) Blocked[Array.IndexOf(Blocked, null)] = body.ToArray();
                return Say(BlockStatus);
            case DirectOp.Unblock:
                var key = body.ToArray();
                Blocked[Array.FindIndex(Blocked, b => b is not null && b.SequenceEqual(key))] = null;
                return Say();
            case DirectOp.Forget:
                if (ForgetStatus == DirectStatus.Ok) Forgotten.Add(body.ToArray());
                return Say(ForgetStatus);
        }
        var chat = Slots[body[0]];
        var (generation, number) = (BinaryPrimitives.ReadUInt64LittleEndian(body[4..]), BinaryPrimitives.ReadUInt32LittleEndian(body[12..]));
        if (chat is null || chat.State != ChatState.Ready || chat.Generation != generation) return Say(DirectStatus.Stale);
        var place = body[..12].ToArray();
        switch (op)
        {
            case DirectOp.Send or DirectOp.SendFirst:
                Sent.Add((body[0], generation, number, Encoding.UTF8.GetString(body[16..])));
                return Say(SendStatus);
            case DirectOp.Delivery:
                place[1] = (byte)chat.Reached.GetValueOrDefault(number, Phase);
                return Say(DirectStatus.Ok, [.. place, .. body.Slice(12, 4)]);
            case DirectOp.Received:
                lock (chat.Inbox)
                {
                    var next = chat.Inbox.FirstOrDefault(m => m.Serial > number);
                    return next.Text is null ? Say(DirectStatus.Busy)
                        : Say(DirectStatus.Ok, [.. place, .. BitConverter.GetBytes(next.Serial), .. BitConverter.GetBytes(next.Sender), .. Encoding.UTF8.GetBytes(next.Text)]);
                }
            case DirectOp.Collected:
                if (CollectedStatus == DirectStatus.Ok) Collected.Add(number);
                return Say(CollectedStatus);
            default:
                throw new InvalidOperationException($"unexpected {op}");
        }

        byte[] Say(DirectStatus answer = DirectStatus.Ok, params byte[] rest) => [.. "OTDC"u8, 1, (byte)op, (byte)answer, 0, .. rest];
    }
}
