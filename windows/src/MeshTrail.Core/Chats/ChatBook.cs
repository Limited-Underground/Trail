using System.Text.Json.Serialization;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Chats;

/// <summary>What stands next to a text this computer sent. The app has the words.</summary>
public enum Shown { Queued, Sending, Retrying, WillRetry, Delivered }

/// <summary>One text of a chat. What has a public setter is saved; the timers are not.</summary>
public sealed class ChatText
{
    public uint Id { get; set; }
    public bool Mine { get; set; }
    public string Text { get; set; } = "";
    /// <summary>When it was written, or when it came in.</summary>
    public DateTimeOffset At { get; set; }
    public DeliveryPhase Phase { get; set; }
    /// <summary>The device never took it, so nobody else can have it and it may still be changed.</summary>
    public bool Here { get; set; }
    /// <summary>The other device did not answer, and nothing was heard since.</summary>
    public bool Missed { get; set; }
    /// <summary>The chat's keys it last went out under.</summary>
    public ulong Generation { get; set; }
    /// <summary>How many copies the device took.</summary>
    public int Tries { get; set; }
    public DateTimeOffset? WentAt { get; set; }
    public DateTimeOffset? ArrivedAt { get; set; }

    [JsonIgnore] public bool Waits => Mine && Phase != DeliveryPhase.Collected;
    [JsonIgnore] public TimeSpan? Took => ArrivedAt - WentAt;

    internal TimeSpan? HeldSince; // the device was too busy to take it
    internal TimeSpan? TakenAt;
    internal TimeSpan? FirstAt;
    internal TimeSpan? IssuedAt;
    internal TimeSpan NextAt;
    internal int Attempts;

    public override string ToString() => $"ChatText(mine={Mine}, {Phase})";
}

/// <summary>A chat with one other device. A chat that starts again under new keys goes on with the same texts.</summary>
public sealed class Chat
{
    public string Peer { get; set; } = "";
    public string Scope { get; set; } = "";
    public DateTimeOffset Since { get; set; }
    public List<ChatText> Texts { get; set; } = [];
    public int Unread { get; set; }
    /// <summary>The person ended or blocked it here: its texts go when the device lets go of it.</summary>
    public bool EndedHere { get; set; }
    /// <summary>The other side's numbers already shown, so a text that comes again is shown once.</summary>
    public List<uint> Seen { get; set; } = [];
    /// <summary>Texts the other side has not yet been told about.</summary>
    public List<uint> ToCollect { get; set; } = [];
    public ulong CursorGeneration { get; set; }
    public uint Cursor { get; set; }

    /// <summary>What the device last said. Empty: it does not list this chat, or was not asked yet.</summary>
    [JsonIgnore] public ChatState State { get; internal set; }
    [JsonIgnore] public ulong Generation { get; internal set; }
    [JsonIgnore] public bool Ready => State == ChatState.Ready && Generation != 0;
    [JsonIgnore] public int Slot { get; internal set; }
    /// <summary>When the other device was last heard since the app started.</summary>
    [JsonIgnore] public DateTimeOffset? HeardAt { get; internal set; }

    internal bool RepeatNow;
    internal TimeSpan CollectAfter;

    /// <summary>Texts still to arrive, oldest first: the first is on its way, the others wait behind it.</summary>
    [JsonIgnore] public IEnumerable<ChatText> Waiting => Texts.Where(t => t.Waits);
    [JsonIgnore] public ChatText? OnItsWay => Waiting.FirstOrDefault();
    [JsonIgnore] public int Queued => Math.Max(0, Waiting.Count() - 1);
    [JsonIgnore] public bool Full => Queued >= ChatClient.QueueLimit;
    [JsonIgnore] public DateTimeOffset LastAt => Texts.Count > 0 ? Texts[^1].At : Since;
    internal DirectBinding Binding => new(Peer, Scope);

    /// <param name="deviceOff">This person's own device is not connected.</param>
    public Shown? ShownAs(ChatText t, bool deviceOff)
    {
        if (!t.Mine) return null;
        if (!t.Waits) return Shown.Delivered;
        if (t != OnItsWay) return Shown.Queued;
        if (t.Here && (deviceOff || State == ChatState.Empty)) return Shown.WillRetry;
        return t.Phase switch
        {
            DeliveryPhase.Queued => t.Missed ? Shown.Retrying : Shown.Sending,
            // Only this person's own device was busy: it is asked again within seconds, and nothing has failed yet.
            DeliveryPhase.Failed or DeliveryPhase.Unconfirmed => t.HeldSince is not null && !t.Missed ? Shown.Sending : Shown.WillRetry,
            _ => Shown.Sending,
        };
    }

    /// <summary>Since when a text has no answer, if the other device was not heard since; null while nothing waits for one.</summary>
    [JsonIgnore] public DateTimeOffset? WaitingSince => !Ready || HeardAt is not { } heard ? null :
        Waiting.FirstOrDefault(t => !t.Here && t.WentAt > heard && t.Phase != DeliveryPhase.Delivered)?.WentAt;

    public override string ToString() => $"Chat(slot={Slot}, {State}, texts={Texts.Count})";
}

/// <summary>Someone this person's device has had a chat with. The key stays who they are, whatever name they send.</summary>
public sealed class Contact
{
    public string Peer { get; set; } = "";
    /// <summary>The first name their device sent; empty while none came.</summary>
    public string Name { get; set; } = "";
    /// <summary>The name it sends now, when that is another one.</summary>
    public string? NowName { get; set; }
    public string? Nickname { get; set; }
    public DateTimeOffset FirstSeen { get; set; }
    public int Sent { get; set; }
    public int Delivered { get; set; }
    public int Received { get; set; }
    public DateTimeOffset? LastAt { get; set; }

    [JsonIgnore] public string DeviceId => Protocol.DeviceId.Of(Convert.FromHexString(Peer)) ?? "";
    /// <summary>
    /// A changed name never replaces the one the person knows: both are shown, so nobody can pass for another contact by
    /// taking their name.
    /// </summary>
    [JsonIgnore] public string TheirName => NowName is null ? Name : $"{Name} (now {NowName})";
    /// <summary>Empty when neither a nickname nor a name is known.</summary>
    [JsonIgnore] public string Known => Nickname ?? TheirName;

    internal void Take(string name)
    {
        if (Name.Length == 0) Name = name;
        else NowName = name == Name ? null : name;
    }

    public override string ToString() => "Contact(redacted)";
}

/// <summary>Everything about chats that is saved on this computer.</summary>
public sealed class ChatBook
{
    public const int TextsPerChat = 200;
    public const int MostContacts = 200;

    public uint NextId { get; set; }
    public List<Chat> Chats { get; set; } = [];
    public List<Contact> Contacts { get; set; } = [];

    public Chat? Chat(string peer) => Chats.Find(c => c.Peer == peer);
    public Contact? Contact(string peer) => Contacts.Find(c => c.Peer == peer);
}
