using System.ComponentModel;
using MeshTrail.Core.Connection;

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
}

/// <summary>What the screens show. Plain values, so the pictures and the running app use the same screens.</summary>
public sealed record ShellModel(object Page, string Device = "", string Id = "", string Board = "", string Link = "Not connected",
    bool Connected = false, string Last = "", object? Dialog = null, bool Typing = false)
{
    /// <summary>What went wrong last, in words.</summary>
    public string Notice { get; init; } = "";
    public bool Light { get; init; }
    public bool HasNotice => Notice.Length > 0;
    public bool HasId => Id.Length > 0;
    public string PageName => Page switch { MessagesPage => "Messages", ContactsPage => "Contacts", DevicePage => "Device", _ => "Set up" };
    /// <summary>When this changes, the writing cursor or the main button gets the keyboard.</summary>
    public string Place => $"{Dialog?.GetType().Name} {(Page as SetupPage)?.Step} {(Page as SetupPage)?.AskDigits} {(Page as MessagesPage)?.Editing} {PageName}";
    /// <summary>The Messages page shows this itself and needs the room for its shortcuts.</summary>
    public string Note => Page is MessagesPage ? "" : Last;
    public bool HasDevice => Device.Length > 0;
    public bool OnSetup => Page is SetupPage;
    public bool HasDialog => Dialog is not null;
    // Made once: a new list would replace the buttons under the mouse.
    private static readonly IReadOnlyList<Tab>[] EveryTabs = [.. new[] { "Messages", "Contacts", "Device" }.Select(open =>
        (IReadOnlyList<Tab>)[.. new[] { "1 Messages", "2 Contacts", "3 Device" }.Select(n => new Tab(n, n.EndsWith(open)))])];
    public IReadOnlyList<Tab> Tabs => EveryTabs[PageName switch { "Contacts" => 1, "Device" => 2, _ => 0 }];

    public IReadOnlyList<Key> Keys => (Dialog, Page) switch
    {
        (EnterCodeDialog { Connecting: false }, _) => [new("Enter", "connect"), new("Esc", "cancel")],
        (NameDialog or NicknameDialog, _) => [new("Enter", "save"), new("Esc", "cancel")],
        (HelpDialog, _) => [new("Esc", "close")],
        (not null, _) => [new("Esc", "cancel")],
        (_, MessagesPage { Editing: true }) when Typing => [new("Enter", "save"), new("Esc", "leave it as it was")],
        (_, MessagesPage m) when Typing => [new("Enter", m.SendLabel.ToLowerInvariant()), new("Esc", "stop writing"), new("Ctrl+1-3", "pages"), new("PgUp PgDn", "scroll")],
        (_, MessagesPage { HasChat: false }) => [new("1-3", "pages"), new("n", "start a chat"), new("e", "enter code"), new("t", "theme"), new("?", "help")],
        (_, MessagesPage) => [new("1-3", "pages"), new("↑↓", "choose"), new("m", "write"), new("n", "start a chat"), new("e", "enter code"),
            new("o", "options"), new("t", "theme"), new("?", "help")],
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

public sealed record Conversation(string Peer, string Name, string Preview, string Time, int Unread, bool Chosen)
{
    public bool HasUnread => Unread > 0;
    public string New => $"{Unread} new";
}

/// <summary>The Android app's words next to a message this device sent (strings_direct_chat.xml).</summary>
public static class Delivery
{
    public const string Queued = "Queued";
    public const string Sending = "Sending…";
    public const string Retrying = "Failed sending. Retrying.";
    public const string WillRetry = "Failed sending. Will retry.";
    public const string Delivered = "Delivered";
}

/// <param name="Day">A heading above the first message of another day.</param>
public sealed record Line(uint Id, string Time, string From, string Text, string Status = "", string Took = "", bool Mine = false,
    string Bytes = "", string Tries = "", string Day = "")
{
    public bool HasDay => Day.Length > 0;
    public bool Good => Status == Delivery.Delivered;
    public bool CanEdit => Status == Delivery.Queued;
    public bool CanDelete => Status is Delivery.Queued or Delivery.WillRetry;
}

public sealed record Card(string Title, string Value, string Context, IReadOnlyList<double>? Values = null);

public sealed record Fill(string Label, string Text, IReadOnlyList<double> Share);

public sealed record Fact(string Name, string Value);

public sealed record MessagesPage(IReadOnlyList<Conversation> Conversations, IReadOnlyList<Line> Lines, string Places)
{
    /// <summary>The open chat; empty when there is none.</summary>
    public string Peer { get; init; } = "";
    public string Title { get; init; } = "";
    public string Subtitle { get; init; } = "";
    public IReadOnlyList<Card> Cards { get; init; } = [];
    /// <summary>What the person has to know before writing.</summary>
    public string Note { get; init; } = "";
    public Field Draft { get; init; } = "";
    public string Counter { get; init; } = "";
    /// <summary>Queue while an earlier message is not delivered.</summary>
    public string SendLabel { get; init; } = "Send";
    public bool CanSend { get; init; } = true;
    public bool Editing { get; init; }
    public bool HasChat => Peer.Length > 0;
    public bool HasNote => Note.Length > 0;
    public bool NoLines => HasChat && Lines.Count == 0;
}

public sealed record Person(string Peer, string Name, string DeviceId, string State, string Sent, string Received, string Last, bool Chosen);

public sealed record ContactsPage(IReadOnlyList<Person> People)
{
    public string Name { get; init; } = "";
    public IReadOnlyList<Card> Cards { get; init; } = [];
    public IReadOnlyList<Fact> Facts { get; init; } = [];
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

public sealed record NameDialog(Field Name);

public sealed record NicknameDialog(string Peer, string Title, Field Name);

/// <summary>What can be done with one chat.</summary>
public sealed record OptionsDialog(string Peer, string Name, IReadOnlyList<Fact> Facts, string NicknameLabel);

/// <summary>Asks before something that can't be undone. The keyboard is on No.</summary>
/// <param name="Action">What <see cref="Main.Do"/> gets when the person says yes.</param>
public sealed record AskDialog(string Title, string Text, string No, string Yes, string Action, string Peer, uint Id = 0);

public sealed record ForgetDialog;

public sealed record HelpDialog(IReadOnlyList<Key> Keys);
