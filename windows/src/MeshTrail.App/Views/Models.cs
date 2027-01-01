using System.ComponentModel;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;

namespace MeshTrail.App.Views;

/// <summary>A shortcut in the bottom line. Single letters work only while no text is being typed.</summary>
public sealed record Key(string Name, string Does);

/// <summary>A row of states with the current one marked.</summary>
public sealed record State(string Name, bool Now)
{
    public string Text => Now ? $"[{Name}]" : Name;
}

/// <summary>A page number and name in the second line; the open page stands in brackets.</summary>
public sealed record Tab(string Name, bool On)
{
    public string Action => $"page{Name[0]}";
    public string Text => On ? $"[{Name}]" : $" {Name} ";
    public string Label => Name[2..];
}

/// <summary>What the screens show. Plain values, so the pictures and the running app use the same screens.</summary>
public sealed record ShellModel(object Page, string Device = "", string Id = "", string Board = "", string Link = "Not connected",
    bool Connected = false, string Last = "", object? Dialog = null, bool Typing = false)
{
    /// <summary>What went wrong last, in words.</summary>
    public string Notice { get; init; } = "";
    public bool Light { get; init; }
    /// <summary>The look with cards and chat bubbles instead of the terminal one. It shows the same things.</summary>
    public bool Bubbles { get; init; }
    /// <summary>Who needs assistance in the chats that are not on the screen; empty when nobody does.</summary>
    public string Assistance { get; init; } = "";
    public bool HasAssistance => Assistance.Length > 0;
    /// <summary>Where and when, or the names.</summary>
    public string AssistanceAbout { get; init; } = "";
    public bool HasNotice => Notice.Length > 0;
    public bool HasId => Id.Length > 0;
    public string PageName => Page switch { MessagesPage => "Messages", ContactsPage => "Contacts", DevicePage => "Device", _ => "Set up" };
    /// <summary>When this changes, the writing cursor or the main button gets the keyboard.</summary>
    public string Place => $"{Dialog?.GetType().Name} {(Page as SetupPage)?.Step} {(Page as SetupPage)?.AskDigits} {(Page as MessagesPage)?.Editing} {(Dialog as QuickMessagesDialog)?.Editing} {PageName} {Bubbles}";
    /// <summary>The Messages page shows this itself and needs the room for its shortcuts.</summary>
    public string Note => Page is MessagesPage ? "" : Last;
    public bool HasDevice => Device.Length > 0;
    public bool OnSetup => Page is SetupPage;
    public bool HasDialog => Dialog is not null;
    // Made once: a new list would replace the buttons under the mouse.
    private static readonly IReadOnlyList<Tab>[] EveryTabs = [.. new[] { "Messages", "Contacts", "Device" }.Select(open =>
        (IReadOnlyList<Tab>)[.. new[] { "1 Messages", "2 Contacts", "3 Device" }.Select(n => new Tab(n, n.EndsWith(open)))])];
    public IReadOnlyList<Tab> Tabs => EveryTabs[PageName switch { "Contacts" => 1, "Device" => 2, _ => 0 }];

    public IReadOnlyList<Key> Keys => HasAssistance && !HasDialog && !Typing ? [new("a", "open Need assistance"), .. PageKeys] : PageKeys;

    private IReadOnlyList<Key> PageKeys => (Dialog, Page) switch
    {
        (EnterCodeDialog { Connecting: false }, _) => [new("Enter", "connect"), new("Esc", "cancel")],
        (NameDialog or NicknameDialog, _) => [new("Enter", "save"), new("Esc", "cancel")],
        (JoinGroupDialog { CanJoin: true }, _) => [new("Enter", "join group"), new("Esc", "cancel")],
        (CreateGroupDialog { Creating: false }, _) => [new("Enter", "create group"), new("Esc", "cancel")],
        (InviteDialog or GroupOptionsDialog or JoinGroupDialog { Busy: true }, _) => [new("Esc", "close")],
        (QuickMessagesDialog d, _) => [new("Enter", "save"), new("Esc", d.Editing ? "cancel edit" : "close")],
        (HelpDialog or SettingsDialog, _) => [new("Esc", "close")],
        (not null, _) => [new("Esc", "cancel")],
        (_, MessagesPage { Editing: true }) when Typing => [new("Enter", "save"), new("Esc", "leave it as it was")],
        (_, MessagesPage { CanWrite: true } m) when Typing => [new("Enter", m.SendLabel.ToLowerInvariant()), new("Esc", "stop writing"), new("Ctrl+1-3", "pages"), new("PgUp PgDn", "scroll")],
        (_, MessagesPage { HasChat: false }) => [new("1-3", "pages"), new("n", "start a chat"), new("e", "enter code"), new("j", "join group"),
            new("g", "create group"), new("t", "theme"), new("?", "help")],
        (_, MessagesPage m) => [new("1-3", "pages"), new("↑↓", "choose"), .. m.CanWrite ? [new Key("m", "write"), new Key("q", "quick")] : Array.Empty<Key>(), new("n", "start a chat"), new("e", "enter code"),
            new("j", "join"), new("g", "create group"), new("o", "options"), new("t", "theme"), new("?", "help")],
        (_, ContactsPage { HasPeople: false }) => [new("1-3", "pages"), new("n", "start a chat"), new("e", "enter code"), new("t", "theme"), new("?", "help")],
        (_, ContactsPage) => [new("1-3", "pages"), new("↑↓", "choose"), new("Enter", "open chat"), new("k", "nickname"),
            new("n", "start a chat"), new("e", "enter code"), new("t", "theme"), new("?", "help")],
        (_, DevicePage) => [new("1-3", "pages"), new("r", "refresh"), new("c", "change name"), new("t", "theme"), new("?", "help")],
        (_, SetupPage { Step: SetupStep.Find }) => [new("↑↓", "choose"), new("Enter", "this is my device"), new("F1", "help")],
        (_, SetupPage { Step: SetupStep.Pair, AskDigits: false }) => [new("Esc", "back"), new("F1", "help")],
        (_, SetupPage { Step: SetupStep.Pair }) => [new("Enter", "pair"), new("Esc", "back"), new("F1", "help")],
        _ => [new("Enter", "save"), new("F1", "help")],
    };
}

public sealed record Conversation(string Peer, string Name, string Preview, string Time, int Unread, bool Chosen, bool Urgent = false)
{
    public bool HasUnread => Unread > 0;
    public string New => $"{Unread} new";
}

/// <summary>The Android app's words next to a message this device sent (strings_direct_chat.xml, strings_group_delivery.xml).</summary>
public static class Delivery
{
    public const string Queued = "Queued";
    public const string Sending = "Sending…";
    public const string Retrying = "Failed sending. Retrying.";
    public const string WillRetry = "Failed sending. Will retry.";
    public const string Delivered = "Delivered";
    public const string NotTakenYet = "Queued. Your device can't take it yet. Will retry.";
    public const string NotTaken = "Not sent. Your device didn't take it.";
    public const string NotConfirmed = "Your device didn't confirm this message.";
}

/// <param name="Day">A heading above the first message of another day.</param>
public sealed record Line(uint Id, string Time, string From, string Text, string Status = "", string Took = "", bool Mine = false,
    string Bytes = "", string Tries = "", string Day = "")
{
    public bool HasDay => Day.Length > 0;
    /// <summary>"Need assistance", sent or received: it stands out.</summary>
    public bool Urgent { get; init; }
    /// <summary>Everyone it was for has it.</summary>
    public bool Good { get; init; }
    public bool CanEdit { get; init; }
    public bool CanDelete { get; init; }
    /// <summary>It may be out, or never went: the person chooses.</summary>
    public bool CanAgain { get; init; }
    public string AgainLabel { get; init; } = "Send again";
    public bool CanRemove { get; init; }
    /// <summary>What the person should know about this message.</summary>
    public string Remark { get; init; } = "";
    public bool HasRemark => Remark.Length > 0;
    /// <summary>From one of several people, so the bubble says who.</summary>
    public bool Named { get; init; }
    public bool HasOwnRemark => Mine && HasRemark;
    /// <summary>The line under the text of a bubble; what to know about your own message stands below it.</summary>
    public string Meta => string.Join(" · ", new[] { Time, Status, Took, Mine ? "" : Remark }.Where(s => s.Length > 0));
}

public sealed record Card(string Title, string Value, string Context, IReadOnlyList<double>? Values = null)
{
    /// <summary>The same in one row, for the look without boxes.</summary>
    public Fact Row => new(Title, Context.Length == 0 ? Value : Context.StartsWith("since ") ? $"{Value} {Context}" : $"{Value} · {Context}");
}

public sealed record Fill(string Label, string Text, IReadOnlyList<double> Share)
{
    public double Part => Share[0];
}

public sealed record Fact(string Name, string Value)
{
    public bool IsId => Name == "Device ID";
}

public sealed record MessagesPage(IReadOnlyList<Conversation> Conversations, IReadOnlyList<Line> Lines, string Places)
{
    /// <summary>The open chat or group; empty when there is none.</summary>
    public string Peer { get; init; } = "";
    public string Title { get; init; } = "";
    public string Subtitle { get; init; } = "";
    /// <summary>The device ID at the end of <see cref="Subtitle"/>, if it has one.</summary>
    public string Id { get; init; } = "";
    public string About => Subtitle[..^Id.Length];
    public IReadOnlyList<Card> Cards { get; init; } = [];
    /// <summary>What the person has to know before writing.</summary>
    public string Note { get; init; } = "";
    public Field Draft { get; init; } = "";
    public string Counter { get; init; } = "";
    /// <summary>Queue while an earlier message is not delivered.</summary>
    public string SendLabel { get; init; } = "Send";
    public bool CanSend { get; init; } = true;
    /// <summary>False when the chat is only for reading: there is no message box then.</summary>
    public bool CanWrite { get; init; } = true;
    public bool Editing { get; init; }
    /// <summary>The open calls for assistance of this chat.</summary>
    public IReadOnlyList<CallBar> Calls { get; init; } = [];
    public bool HasCalls => Calls.Count > 0;
    public UrgentQuick Help { get; init; } = new(Urgent.Text);
    /// <summary>The other messages that go with one click.</summary>
    public IReadOnlyList<QuickButton> Quick { get; init; } = [];
    public string OptionsLabel { get; init; } = "Chat options";
    public bool HasChat => Peer.Length > 0;
    public bool HasNote => Note.Length > 0;
    public bool NoLines => HasChat && Lines.Count == 0;
    public string NoLinesText => CanWrite ? "No messages yet. Write the first one below." : "No messages.";
}

public sealed record Person(string Peer, string Name, string DeviceId, string State, string Sent, string Received, string Last, bool Chosen);

public sealed record ContactsPage(IReadOnlyList<Person> People)
{
    public string Name { get; init; } = "";
    public IReadOnlyList<Card> Cards { get; init; } = [];
    public IReadOnlyList<Fact> Facts { get; init; } = [];
    public IReadOnlyList<Fact> Today => [.. Cards.Select(c => c.Row)];
    public IReadOnlyList<Line> Recent { get; init; } = [];
    public bool Known { get; init; }
    public bool CanOpen { get; init; }
    public bool Blocked { get; init; }
    public string NicknameLabel { get; init; } = "Set nickname";
    public bool HasPeople => People.Count > 0;
    public bool HasRecent => Recent.Count > 0;
}

public sealed record DevicePage(IReadOnlyList<State> States, IReadOnlyList<Card> Cards, IReadOnlyList<Fill> Fills, IReadOnlyList<Fact> Facts,
    IReadOnlyList<Line> Recent)
{
    public IReadOnlyList<Fact> More { get; init; } = [];
    public string Firmware { get; init; } = "";
    /// <summary>With the firmware, for the look that has no room for it at the top.</summary>
    public IReadOnlyList<Fact> AllFacts => [.. Facts.Take(2), new("Firmware", Firmware), .. Facts.Skip(2)];
    public bool HasRecent => Recent.Count > 0;
    public bool HasMore => More.Count > 0;
}

/// <summary>Something that changes in place, so the control that shows it stays.</summary>
public abstract class Changing : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;
    /// <summary>An empty name means every property.</summary>
    protected void Changed(string name = "") => PropertyChanged?.Invoke(this, new(name));
}

/// <summary>What the person types.</summary>
public sealed class Field : Changing
{
    private string text = "";
    public string Text
    {
        get => text;
        set
        {
            if (text == value) return;
            text = value ?? "";
            Changed(nameof(Text));
        }
    }
    public static implicit operator Field(string text) => new() { Text = text };
}

public sealed class NearbyDevice(string code, string distance, string signal, string seen, IReadOnlyList<double> strength) : Changing
{
    public BoardAddress Address { get; init; }
    public string Code { get; private set; } = code;
    public string Distance { get; private set; } = distance;
    public string Signal { get; private set; } = signal;
    public string Seen
    {
        get => seen;
        set { seen = value; Changed(nameof(Seen)); }
    }
    public IReadOnlyList<double> Strength { get; private set; } = strength;

    public void Set(string newCode, string newDistance, string newSignal, string newSeen, IReadOnlyList<double> newStrength)
    {
        (Code, Distance, Signal, seen, Strength) = (newCode, newDistance, newSignal, newSeen, newStrength);
        Changed();
    }
}

/// <summary>A message that goes with one click. It changes in place, so it keeps the keyboard.</summary>
public class QuickButton(string text) : Changing
{
    public string Text => text;
    public bool On { get; private set; }
    private bool waits;
    public virtual string Spoken => $"{(waits ? "Queue" : "Send")}: {text}";

    public void Set(bool on, bool queued)
    {
        if ((On, waits) == (on, queued)) return;
        (On, waits) = (on, queued);
        Changed();
    }
}

/// <summary>The red button. It is held, or pressed twice.</summary>
public sealed class UrgentQuick(string text) : QuickButton(text)
{
    /// <summary>It was pressed once.</summary>
    public bool Armed { get; private set; }
    /// <summary>How much of it is red: all, or what is done of holding it.</summary>
    public double Red { get; private set; } = 1;
    public string Hint { get; private set; } = "";
    public string Again => "Press again to send";
    public override string Spoken => Armed ? $"{Again}: {Text}" : Text;

    public void Show(bool armed, double red, string hint)
    {
        if ((Armed, Red, Hint) == (armed, red, hint)) return;
        (Armed, Red, Hint) = (armed, red, hint);
        Changed();
    }
}

public enum CallKind { Own, Other, Many }

/// <summary>One of the ready answers to a call.</summary>
public sealed record CallReply(CallBar Bar, string Text)
{
    public bool First => Text == Calls.OnMyWay;
    public override string ToString() => Text;
}

/// <summary>An open call on top of its chat, or several in one. It changes in place, so its buttons keep the keyboard.</summary>
public sealed class CallBar : Changing
{
    public CallBar(uint id, CallKind kind)
    {
        (Id, Kind) = (id, kind);
        Replies = kind == CallKind.Other ? [.. Calls.Answers.Select(text => new CallReply(this, text))] : [];
    }

    public uint Id { get; }
    public CallKind Kind { get; }
    public IReadOnlyList<CallReply> Replies { get; }
    public string Title { get; private set; } = "";
    public string About { get; private set; } = "";
    /// <summary>Somebody is on it from here, so it is no longer red.</summary>
    public bool Calm { get; private set; }
    public bool CanSend { get; private set; }
    /// <summary>The answers are shown, or each of several calls.</summary>
    public bool Opened { get; private set; }
    private bool writable;
    private bool saysOk;

    public bool Own => Kind == CallKind.Own;
    public bool Many => Kind == CallKind.Many;
    public bool Answers => Kind == CallKind.Other && Opened;
    public bool CanAnswer => Kind == CallKind.Other && writable;
    /// <summary>The person's own call ends with their own words; where none can be sent any more it can be hidden.</summary>
    public bool CanClose => Own && writable;
    public bool CanHide => !Many && !Opened && (!writable || Calm || saysOk);
    public string AnswerLabel => Opened ? "Close" : "Answer";
    public string AnswerName => $"{AnswerLabel}: {Title}";
    public string HideName => $"Hide: {Title}";
    public string AllLabel => Opened ? "Show fewer" : "Show all";

    public void Set(string title, string about, bool calm, bool canSend, bool canWrite, bool opened, bool callerSaysOk)
    {
        if ((Title, About, Calm, CanSend, writable, Opened, saysOk) == (title, about, calm, canSend, canWrite, opened, callerSaysOk)) return;
        (Title, About, Calm, CanSend, writable, Opened, saysOk) = (title, about, calm, canSend, canWrite, opened, callerSaysOk);
        Changed();
    }
}

public enum SetupStep { Find, Pair, Name, Region }

public sealed record SetupPage(IReadOnlyList<State> Steps, double Done, IReadOnlyList<Card> Cards, IReadOnlyList<NearbyDevice> Devices, string? ChosenCode, Field Digits)
{
    public IReadOnlyList<double> Progress => [Done];
    public SetupStep Step { get; init; } = SetupStep.Pair;
    public Field Name { get; init; } = "";
    public bool AskDigits { get; init; } = true;
    public string Waiting { get; init; } = "";
    public bool Saving { get; init; }
    public bool Looking => Step <= SetupStep.Pair;
    public bool Picking => Step == SetupStep.Find;
    public bool Naming => Step == SetupStep.Name;
    public bool Placing => Step == SetupStep.Region;
    public string SaveNameLabel => Saving ? "Saving…" : "Save and continue";
    public string SaveRegionLabel => Saving ? "Saving…" : "Save region";
    public IReadOnlyList<Fact> Next =>
    [.. new Fact[] {
        new("2 Pair", "Type the six digits your device shows, so nobody else can use it."),
        new("3 Name", "The name other people see when you start a chat or join a group."),
        new("4 Region", "Where you use your device. It stays silent until you choose."),
        new("5 Ready", "The Messages page opens. Start a chat with a code, or join a group."),
    }.Skip((int)Step)];
    public bool Searching => Devices.Count == 0;
    public bool Pairing => ChosenCode is not null;
}

public sealed record YourCodeDialog(string Code, string Status);

public sealed record EnterCodeDialog(Field Code, bool Connecting, string Status);

/// <param name="Name">The group's name, once the code is a good one.</param>
/// <param name="About">What to know before joining, or what is wrong with the code.</param>
public sealed record JoinGroupDialog(Field Code, string Name, string About, bool CanJoin, bool Busy, string Status)
{
    public bool HasName => Name.Length > 0;
    public bool HasAbout => About.Length > 0;
    public string CloseLabel => Busy ? "Close" : "Cancel";
}

public sealed record CreateGroupDialog(Field Name, LocationRule Rule, bool Creating)
{
    public bool Off => Rule == LocationRule.Off;
    public bool Preferred => Rule == LocationRule.Preferred;
    public string RuleText => Off ? "Nobody shares their location." : "People choose when they join, and can change it later.";
    public string CreateLabel => Creating ? "Creating…" : "Create group";
}

/// <summary>An invitation for one person. The code is never saved.</summary>
public sealed record InviteDialog(string Code, string Name, string Left, string Status, bool Copied)
{
    public string Title => $"Invitation to {Name}";
    public string CopyLabel => Copied ? "Copied" : "Copy code";
    public override string ToString() => "InviteDialog(redacted)";
}

/// <summary>What can be done with one group.</summary>
public sealed record GroupOptionsDialog(string Key, string Name, IReadOnlyList<Fact> Facts, string MembersTitle, IReadOnlyList<Fact> Members)
{
    /// <summary>With what the terminal look shows in boxes above the chat.</summary>
    public IReadOnlyList<Fact> AllFacts { get; init; } = [];
    public bool CanInvite { get; init; }
    public bool CanLeave { get; init; }
    public bool CanStop { get; init; }
    public bool CanEnd { get; init; }
    public bool CanClear { get; init; }
    public bool CanDelete { get; init; }
}

/// <summary>One of the person's own quick messages in the editor.</summary>
public sealed record OwnQuick(string Text, bool CanUp, bool CanDown, bool Free)
{
    public bool Up => Free && CanUp;
    public bool Down => Free && CanDown;
}

/// <param name="Editing">One of the saved ones is being changed.</param>
public sealed record QuickMessagesDialog(IReadOnlyList<OwnQuick> Own, Field Text, bool Editing, bool CanSave, string Help)
{
    public string BuiltIn { get; } = string.Join(" · ", QuickMessages.BuiltIn.Prepend(Urgent.Text));
    public bool HasOwn => Own.Count > 0;
    public string Label => Editing ? "Edit quick message" : "Your quick message";
    public string SaveLabel => Editing ? "Save changes" : "Save quick message";
    public string CloseLabel => Editing ? "Cancel edit" : "Done";
}

public sealed record NameDialog(Field Name);

public sealed record NicknameDialog(string Peer, string Title, Field Name);

/// <summary>What can be done with one chat.</summary>
public sealed record OptionsDialog(string Peer, string Name, IReadOnlyList<Fact> Facts, string NicknameLabel)
{
    /// <summary>With what the terminal look shows in boxes above the chat.</summary>
    public IReadOnlyList<Fact> AllFacts { get; init; } = [];
}

/// <summary>Asks before something that can't be undone. The keyboard is on No.</summary>
/// <param name="Action">What <see cref="Main.Do"/> gets when the person says yes.</param>
public sealed record AskDialog(string Title, string Text, string No, string Yes, string Action, string Peer, uint Id = 0);

public sealed record ForgetDialog;

/// <summary>Where the person chooses the look and the colours.</summary>
public sealed record SettingsDialog(bool Bubbles, bool Light, bool PressTwice);

public sealed record HelpDialog(IReadOnlyList<Key> Keys);
