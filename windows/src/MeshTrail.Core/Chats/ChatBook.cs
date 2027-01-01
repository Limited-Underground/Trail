using System.Text.Json.Serialization;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Chats;

/// <summary>What stands next to a text this computer sent. The app has the words.</summary>
public enum Shown { Queued, Sending, Retrying, WillRetry, Delivered }

/// <summary>The one text that goes before all others. It is known by its words, as on the board and in the Android app.</summary>
public static class Urgent
{
    public const string Text = "Need assistance";
    public static bool Is(string text) => text == Text;
}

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

    [JsonIgnore] public bool Urgent => Chats.Urgent.Is(Text);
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
    /// <summary>
    /// The device last said that this chat is ending, or that it does not have it: only for reading. A chat that starts, that
    /// makes its connection again, or that the device was not asked about yet, is not.
    /// </summary>
    public bool Closed { get; set; }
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

    /// <summary>Texts still to arrive, oldest first.</summary>
    [JsonIgnore] public IEnumerable<ChatText> Waiting => Texts.Where(t => t.Waits);
    /// <summary>The others wait behind it. An urgent one goes before all, also before one the device already had: that one goes on later.</summary>
    [JsonIgnore] public ChatText? OnItsWay => Waiting.FirstOrDefault(t => t.Urgent) ?? Waiting.FirstOrDefault();
    [JsonIgnore] public int Queued => Math.Max(0, Waiting.Count() - 1);
    [JsonIgnore] public bool Full => Queued >= ChatClient.QueueLimit;
    [JsonIgnore] public DateTimeOffset LastAt => Texts.Count > 0 ? Texts[^1].At : Since;
    /// <summary>The newest "Need assistance" that came in and that the person has not seen; null when there is none.</summary>
    [JsonIgnore] public ChatText? Assistance => Texts.Where(t => !t.Mine).TakeLast(Unread).LastOrDefault(t => t.Urgent);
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

/// <summary>One text of a group. What has a public setter is saved; the timers are not.</summary>
public sealed class GroupText
{
    public uint Id { get; set; }
    public bool Mine { get; set; }
    public string Text { get; set; } = "";
    public DateTimeOffset At { get; set; }
    /// <summary>The first bytes of the sender's key, and the name they had then.</summary>
    public string Sender { get; set; } = "";
    public string From { get; set; } = "";
    public int MissingBefore { get; set; }
    public bool Conflict { get; set; }

    /// <summary>The device never took it, so nobody else can have it and it may still be changed.</summary>
    public bool Here { get; set; }
    /// <summary>The device's number for it; 0 while there is none.</summary>
    public uint Number { get; set; }
    /// <summary>To how many members the device sends it, and how many others it had no connection with.</summary>
    public int Total { get; set; }
    public int NoPair { get; set; }
    /// <summary>How many members' devices have it, and how many will not get it.</summary>
    public int Reached { get; set; }
    public int Failed { get; set; }
    /// <summary>Nothing about it changes any more.</summary>
    public bool Final { get; set; }
    public GroupFailure Failure { get; set; }
    /// <summary>How often the device said that it did not take it.</summary>
    public int Declined { get; set; }
    /// <summary>How long it waited between those tries. After <see cref="GroupClient.GiveUpAfter"/> it is given up.</summary>
    public TimeSpan Waited { get; set; }
    /// <summary>How often it was not taken since the person last asked for it: each wait is longer than the one before.</summary>
    public int Step { get; set; }
    public DateTimeOffset? WentAt { get; set; }
    public DateTimeOffset? ReachedAt { get; set; }

    [JsonIgnore] public bool Urgent => Chats.Urgent.Is(Text);
    /// <summary>Nobody has it yet, so the next one waits behind it.</summary>
    [JsonIgnore] public bool Waits => Mine && !Final && Reached == 0;
    /// <summary>It is over and the person chooses: send it again, or remove it.</summary>
    [JsonIgnore] public bool Choice => Mine && Failure is GroupFailure.NotConfirmed or GroupFailure.NotTaken;
    /// <summary>How long it took until every device it was sent to had it.</summary>
    [JsonIgnore] public TimeSpan? Took => ReachedAt - WentAt;
    /// <summary>Nobody got it for a while. The device goes on trying by itself.</summary>
    [JsonIgnore] public bool Late { get; internal set; }

    internal TimeSpan? HeldSince; // the device did not take it yet
    internal TimeSpan? DeclinedAt;
    internal TimeSpan Wait; // from then to its next try
    internal TimeSpan? TakenAt;
    internal TimeSpan NextAt;
    internal TimeSpan? AskedAt;

    public override string ToString() => $"GroupText(mine={Mine}, {Reached} of {Total})";
}

/// <summary>Why a group text did not go at all.</summary>
public enum GroupFailure { None, NobodyElse, NobodyConnected, Refused, NotConfirmed, LeftGroup, NotTaken }

/// <summary>Why a group's chat is only for reading.</summary>
public enum GroupLeft { No, Gone, Ended }

public sealed record GroupMember(string Name, bool Administrator, string Tag, string DeviceId)
{
    public override string ToString() => "GroupMember(redacted)";
}

/// <summary>A group of this person's device, or one whose messages are still here.</summary>
public sealed class Group
{
    public ulong Id { get; set; }
    public string Name { get; set; } = "";
    public LocationRule Rule { get; set; }
    public List<GroupMember> Members { get; set; } = [];
    /// <summary>This person's device runs the group.</summary>
    public bool Administers { get; set; }
    public GroupLeft Left { get; set; }
    /// <summary>The device told the administrator's device, which has not taken it off yet.</summary>
    public bool Leaving { get; set; }
    public DateTimeOffset Since { get; set; }
    public List<GroupText> Texts { get; set; } = [];
    public int Unread { get; set; }

    [JsonIgnore] public string Key => $"{Id:X16}";
    [JsonIgnore] public string Title => Name.Length > 0 ? Name : "MeshTrail group";
    /// <summary>What the device last said. Null: it does not have this group, or was not asked yet.</summary>
    [JsonIgnore] public GroupScope? Scope { get; internal set; }
    [JsonIgnore] public IReadOnlyDictionary<string, PairState> Pairs { get; internal set; } = new Dictionary<string, PairState>();
    /// <summary>It has not ended and this person has not left it. Else it is only for reading.</summary>
    [JsonIgnore] public bool Open => Left == GroupLeft.No && !Leaving;
    [JsonIgnore] public bool Ready => Scope is not null && Open;
    /// <summary>The device names every other member; the one left over is this person.</summary>
    [JsonIgnore] public GroupMember? You => Administers ? Members.FirstOrDefault() :
        Members.Where(m => !Pairs.ContainsKey(m.Tag)).ToList() is [var one] ? one : null;

    /// <summary>A new ordinary text has to wait.</summary>
    [JsonIgnore] public bool Blocked => Held || Stopped || Texts.Exists(t => t.Waits);
    [JsonIgnore] public int Queued => Texts.Count(IsQueued);
    /// <summary>So many texts may be out without the device having said so that the next ones wait for the person.</summary>
    [JsonIgnore] public bool Held => Texts.Count(t => t.Failure == GroupFailure.NotConfirmed) >= 2;
    [JsonIgnore] public bool Full => Queued >= ChatClient.QueueLimit;
    /// <summary>The device never took a text, so the ones after it wait for the person. An urgent one holds up none.</summary>
    [JsonIgnore] public bool Stopped => Texts.Exists(t => t.Failure == GroupFailure.NotTaken && !t.Urgent);
    [JsonIgnore] public DateTimeOffset LastAt => Texts.Count > 0 ? Texts[^1].At : Since;
    /// <summary>The newest "Need assistance" that came in and that the person has not seen; null when there is none.</summary>
    [JsonIgnore] public GroupText? Assistance => Texts.Where(t => !t.Mine).TakeLast(Unread).LastOrDefault(t => t.Urgent);

    /// <summary>The person may send it once more. Not an urgent one while another is still on its way.</summary>
    public bool MayGoAgain(GroupText t) => t.Choice && Open && !(t.Urgent && Texts.Exists(o => o is { Urgent: true, Waits: true }));

    /// <summary>
    /// What goes to the device now: an urgent text whatever else waits, else the first one when nothing holds it up. An urgent
    /// one that waits for its next try holds it up too, or it would take the place that becomes free on the device.
    /// </summary>
    internal GroupText? Next(TimeSpan now)
    {
        var here = Texts.Where(t => t is { Waits: true, Here: true }).ToList();
        if (here.Find(t => t.Urgent && now >= t.NextAt) is { } urgent) return urgent;
        if (Held || Stopped || Texts.Exists(t => t.Waits && (!t.Here || t.Urgent))) return null;
        return here.FirstOrDefault() is { } first && now >= first.NextAt ? first : null;
    }

    /// <summary>It waits here: behind another one, for the person's choice, or until the device takes it.</summary>
    public bool IsQueued(GroupText t) => t is { Waits: true, Here: true } && (t.Declined > 0 || !t.Urgent && (Held || Stopped ||
        Texts.Exists(o => o.Waits && (!o.Here || o.Urgent)) || Texts.Find(o => o is { Waits: true, Urgent: false }) != t));

    /// <summary>What stands next to a text nobody has yet; null for any other.</summary>
    /// <param name="deviceOff">This person's own device is not connected.</param>
    public Shown? ShownAs(GroupText t, bool deviceOff) => !t.Waits ? null : IsQueued(t) ? Shown.Queued
        : t.Late || t.Here && (deviceOff || Scope is null) ? Shown.WillRetry : Shown.Sending;

    public string NameOf(GroupText t) => Members.Find(m => m.Tag == t.Sender)?.Name ?? (t.From.Length > 0 ? t.From : "Someone in the group");

    public override string ToString() => $"Group({Left}, texts={Texts.Count})";
}

/// <summary>Everything about chats and groups that is saved on this computer.</summary>
public sealed class ChatBook
{
    public const int TextsPerChat = 200;
    public const int MostContacts = 200;

    public uint NextId { get; set; }
    public List<Chat> Chats { get; set; } = [];
    public List<Contact> Contacts { get; set; } = [];
    public List<Group> Groups { get; set; } = [];
    /// <summary>Group texts already shown (group, sender, number). Stays when a chat is deleted: the device may offer them again.</summary>
    public List<string> GroupSeen { get; set; } = [];
    /// <summary>The person's own quick messages, in their order.</summary>
    public List<QuickMessage> Quick { get; set; } = [];

    public Chat? Chat(string peer) => Chats.Find(c => c.Peer == peer);
    public Contact? Contact(string peer) => Contacts.Find(c => c.Peer == peer);
    public Group? Group(string key) => Groups.Find(g => g.Key == key);

    /// <summary>The chat or group with the newest "Need assistance" nobody has seen here; null when there is none.</summary>
    [JsonIgnore] public string? Assistance => Chats.Where(c => !c.EndedHere).Select(c => (c.Assistance?.At, Key: c.Peer))
        .Concat(Groups.Select(g => (g.Assistance?.At, g.Key))).Where(x => x.At is not null).OrderByDescending(x => x.At).Select(x => x.Key).FirstOrDefault();

    internal uint TakeId()
    {
        var id = NextId;
        NextId = NextId >= DirectCommand.TextIdLimit - 1 ? 1 : NextId + 1;
        return id;
    }
}
