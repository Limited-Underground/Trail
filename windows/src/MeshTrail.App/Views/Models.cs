namespace MeshTrail.App.Views;

/// <summary>What the screens show. Plain values, so the pictures and the running app use the same screens.</summary>
public sealed record ShellModel(object Page, string Device = "No device yet", string State = "Not connected", bool Connected = false,
    string Note = "", object? Dialog = null)
{
    public bool OnMessages => Page is MessagesPage;
    public bool OnContacts => Page is ContactsPage;
    public bool OnDevice => Page is DevicePage;
    public bool OnSetup => Page is SetupPage;
    public bool HasDialog => Dialog is not null;
}

public sealed record Conversation(string Name, string Kind, string Preview, string Time, int Unread = 0)
{
    public bool HasUnread => Unread > 0;
}

/// <summary>The Android app's words under a message this device sent (strings_direct_chat.xml).</summary>
public static class Delivery
{
    public const string Queued = "Queued";
    public const string Sending = "Sending…";
    public const string Retrying = "Failed sending. Retrying.";
    public const string WillRetry = "Failed sending. Will retry.";
    public const string Failed = "Failed sending.";
    public const string Delivered = "Delivered";
}

/// <summary>Times as Windows is set: a 12- or 24-hour clock.</summary>
public static class Clock
{
    public static string Text(int hour, int minute) =>
        new TimeOnly(hour, minute).ToString("t", System.Globalization.CultureInfo.CurrentCulture);
}

public sealed record Line(string Time, string From, string Text, string Status = "", bool Mine = false)
{
    public bool Good => Status == Delivery.Delivered;
    /// <summary>Given up. One that goes again by itself is not shown as trouble.</summary>
    public bool Trouble => Status == Delivery.Failed;
    public bool Pending => !Good && !Trouble;
    /// <summary>In a private chat only one message is on its way; later ones wait behind it.</summary>
    public bool Waits => Status is Delivery.Queued or Delivery.Sending or Delivery.Retrying or Delivery.WillRetry;
    public bool CanEdit => Status == Delivery.Queued;
    public bool CanDelete => Status is Delivery.Queued or Delivery.WillRetry;
}

public sealed record MessagesPage(IReadOnlyList<Conversation> Conversations, int Selected, string Title, string Subtitle,
    IReadOnlyList<Line> Lines, string Draft, string Counter, bool Group = false)
{
    public string OptionsLabel => Group ? "Group options" : "Chat options";
    /// <summary>Private chats only: Queue while an earlier message is not delivered.</summary>
    public string SendLabel => !Group && Lines.Any(l => l.Waits) ? "Queue" : "Send";
}

public sealed record Person(string Name, string DeviceId, string State, string Last);

public sealed record ContactsPage(IReadOnlyList<Person> People, int Selected)
{
    public Person Chosen => People[Selected];
}

public sealed record Card(string Title, string Value, string Context, IReadOnlyList<double>? Values = null);

public sealed record Fill(string Label, string Text, IReadOnlyList<double> Share);

public sealed record DevicePage(IReadOnlyList<Card> Cards, IReadOnlyList<Fill> Fills, string YourName, string Region, string DeviceId,
    IReadOnlyList<Line> Recent);

public sealed record NearbyDevice(string Code, string Signal);

public sealed record SetupPage(IReadOnlyList<NearbyDevice> Devices, string? ChosenCode, string Digits)
{
    public bool Searching => Devices.Count == 0;
    public bool Pairing => ChosenCode is not null;
}

public sealed record YourCodeDialog(string Code);

public sealed record JoinGroupDialog(string Invite, string Group, string Rule);

public sealed record InviteDialog(string Group, string Invite);
