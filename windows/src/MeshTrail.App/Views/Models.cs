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
    public string Text => On ? $"[{Name}]" : $" {Name} ";
}

/// <summary>What the screens show. Plain values, so the pictures and the running app use the same screens.</summary>
public sealed record ShellModel(object Page, string Device = "", string Id = "", string Board = "", string Link = "Not connected",
    bool Connected = false, string Last = "", object? Dialog = null, bool Typing = false)
{
    public string PageName => Page switch { MessagesPage => "Messages", ContactsPage => "Contacts", DevicePage => "Device", _ => "Set up" };
    /// <summary>The Messages page shows this itself and needs the room for its shortcuts.</summary>
    public string Note => Page is MessagesPage ? "" : Last;
    public bool HasDevice => Device.Length > 0;
    public bool OnSetup => Page is SetupPage;
    public bool HasDialog => Dialog is not null;
    public IReadOnlyList<Tab> Tabs =>
        [new("1 Messages", Page is MessagesPage), new("2 Contacts", Page is ContactsPage), new("3 Device", Page is DevicePage)];

    public IReadOnlyList<Key> Keys => (Dialog, Page) switch
    {
        (JoinGroupDialog, _) => [new("Enter", "join group"), new("Esc", "cancel")],
        (not null, _) => [new("Esc", "cancel")],
        (_, MessagesPage m) when Typing => [new("Enter", m.SendLabel.ToLowerInvariant()), new("Esc", "stop writing"), new("Ctrl+1-3", "pages"), new("PgUp PgDn", "scroll")],
        (_, MessagesPage) => [new("1-3", "pages"), new("↑↓", "choose"), new("m", "write"), new("n", "start a chat"), new("e", "enter code"),
            new("j", "join"), new("g", "create group"), new("o", "options"), new("t", "theme"), new("?", "help")],
        (_, ContactsPage) => [new("1-3", "pages"), new("↑↓", "choose"), new("Enter", "open chat"), new("k", "nickname"),
            new("n", "start a chat"), new("e", "enter code"), new("t", "theme"), new("?", "help")],
        (_, DevicePage) => [new("1-3", "pages"), new("r", "refresh"), new("c", "change name"), new("t", "theme"), new("?", "help")],
        _ => [new("↑↓", "choose"), new("Enter", "pair"), new("Esc", "back"), new("F1", "help")],
    };
}

public sealed record Conversation(string Name, string Kind, string Preview, string Time, int Unread = 0)
{
    public bool HasUnread => Unread > 0;
    public string New => $"{Unread} new";
}

/// <summary>The Android app's words under a message this device sent (strings_direct_chat.xml, strings_group_delivery.xml).</summary>
public static class Delivery
{
    public const string Queued = "Queued";
    public const string Sending = "Sending…";
    public const string Retrying = "Failed sending. Retrying.";
    public const string WillRetry = "Failed sending. Will retry.";
    public const string Failed = "Failed sending.";
    public const string Delivered = "Delivered";
    public static string ToAll(int members) => $"Delivered to all {members}";
}

/// <summary>Times as Windows is set: a 12- or 24-hour clock.</summary>
public static class Clock
{
    public static string Text(int hour, int minute) =>
        new TimeOnly(hour, minute).ToString("t", System.Globalization.CultureInfo.CurrentCulture);
}

public sealed record Line(string Time, string From, string Text, string Status = "", string Took = "", bool Mine = false,
    string Bytes = "", string Tries = "")
{
    public bool Good => Status.StartsWith(Delivery.Delivered, StringComparison.Ordinal);
    /// <summary>Given up. One that goes again by itself is not shown as trouble.</summary>
    public bool Trouble => Status == Delivery.Failed;
    public bool Pending => !Good && !Trouble;
    /// <summary>In a private chat only one message is on its way; later ones wait behind it.</summary>
    public bool Waits => Status is Delivery.Queued or Delivery.Sending or Delivery.Retrying or Delivery.WillRetry;
    public bool CanEdit => Status == Delivery.Queued;
    public bool CanDelete => Status is Delivery.Queued or Delivery.WillRetry;
}

public sealed record Card(string Title, string Value, string Context, IReadOnlyList<double>? Values = null);

public sealed record Fill(string Label, string Text, IReadOnlyList<double> Share);

public sealed record Fact(string Name, string Value);

public sealed record MessagesPage(IReadOnlyList<Conversation> Conversations, int Selected, string Places, string Title, string Subtitle,
    IReadOnlyList<Card> Cards, IReadOnlyList<Line> Lines, string Draft, string Counter, bool Group = false)
{
    public string OptionsLabel => Group ? "Group options" : "Chat options";
    /// <summary>Private chats only: Queue while an earlier message is not delivered.</summary>
    public string SendLabel => !Group && Lines.Any(l => l.Waits) ? "Queue" : "Send";
}

public sealed record Person(string Name, string DeviceId, string State, string Groups, string Sent, string Received, string Last);

public sealed record ContactsPage(IReadOnlyList<Person> People, int Selected, IReadOnlyList<Card> Cards, IReadOnlyList<Fact> Facts, IReadOnlyList<Line> Recent)
{
    public Person Chosen => People[Selected];
}

public sealed record DevicePage(IReadOnlyList<State> States, IReadOnlyList<Card> Cards, IReadOnlyList<Fill> Fills, IReadOnlyList<Fact> Facts,
    IReadOnlyList<Line> Recent);

public sealed record NearbyDevice(string Code, string Distance, string Signal, string Seen, IReadOnlyList<double> Strength);

public sealed record SetupPage(IReadOnlyList<State> Steps, double Done, IReadOnlyList<Card> Cards, IReadOnlyList<NearbyDevice> Devices, string? ChosenCode, string Digits)
{
    public IReadOnlyList<double> Progress => [Done];
    public IReadOnlyList<Fact> Next =>
    [
        new("3 Name", "The name other people see when you start a chat or join a group."),
        new("4 Region", "Where you use your device. It stays silent until you choose."),
        new("5 Ready", "The Messages page opens. Start a chat with a code, or join a group."),
    ];
    public bool Searching => Devices.Count == 0;
    public bool Pairing => ChosenCode is not null;
}

public sealed record YourCodeDialog(string Code);

public sealed record JoinGroupDialog(string Invite, string Group, string Rule);
