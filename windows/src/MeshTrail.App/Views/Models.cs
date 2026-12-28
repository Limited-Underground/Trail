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

/// <param name="Trouble">The status is a failure: shown in the warning colour.</param>
public sealed record Line(string Time, string From, string Text, string Status = "", bool Mine = false, bool Trouble = false)
{
    public bool Good => Status.StartsWith("Delivered", StringComparison.Ordinal);
    public bool Pending => !Good && !Trouble;
}

public sealed record MessagesPage(IReadOnlyList<Conversation> Conversations, int Selected, string Title, string Subtitle,
    IReadOnlyList<Line> Lines, string Draft, string Counter, string OptionsLabel);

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
