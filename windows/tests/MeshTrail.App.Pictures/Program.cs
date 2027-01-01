using Avalonia;
using Avalonia.Headless;
using Avalonia.Media.Imaging;
using Avalonia.Styling;
using Avalonia.Threading;
using MeshTrail.App;
using MeshTrail.App.Tests;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Protocol;
using MeshTrail.Core.Tests;
using MeshTrail.Platform;

// Draws the real screens with made-up people, without opening a window: Pictures <folder> [bubbles].
// All come from the running app with a made-up board.
var folder = Directory.CreateDirectory(args.Length is 1 or 2 ? args[0] : throw new ArgumentException("Give a folder.")).FullName;
AppBuilder.Configure<App>().UseSkia().UseHeadless(new AvaloniaHeadlessPlatformOptions { UseHeadlessDrawing = false }).SetupWithoutStarting();

var bubbles = args is [_, "bubbles"];
foreach (var look in new[] { ThemeVariant.Dark, ThemeVariant.Light })
{
    Application.Current!.RequestedThemeVariant = look;
    SettingUp(look);
    Talking(look);
    Closed(look);
    ClosedChats(look);
    Assistance(look);
}
Console.WriteLine($"{Directory.GetFiles(folder, "*.png").Length} pictures in {folder}");

void Save(MainWindow window, string name, ThemeVariant look)
{
    using var frame = window.CaptureRenderedFrame() ?? throw new InvalidOperationException("No picture.");
    frame.Save(Path.Combine(folder, $"{name}-{look.Key.ToString()!.ToLowerInvariant()}.png"), PngBitmapEncoderOptions.Default);
}

// From an empty list to a device that is set up, through the app itself.
void SettingUp(ThemeVariant look)
{
    using var computer = new FakeComputer { Light = look == ThemeVariant.Light, Bubbles = bubbles };
    (computer.Board.Name, computer.Board.NameRevision, computer.Board.Others) = ("", 0, new PublicProfile(SettingKind.Current, 0, "", true));
    computer.Board.Measured = () => FakeBoard.AllParameters();
    var main = new Main(computer, new MemoryLog());
    var window = new MainWindow(main);
    window.Show();
    main.Start();
    Until(() => main.Shell.Page is SetupPage { Devices.Count: 2 });
    Save(window, "1-find", look);
    main.Do("pick", ((SetupPage)main.Shell.Page).Devices[0]);
    Until(() => main.Shell.Page is SetupPage { AskDigits: true });
    ((SetupPage)main.Shell.Page).Digits.Text = FakeComputer.Digits;
    main.Do("pair");
    Until(() => main.Shell.Page is SetupPage { Step: SetupStep.Name });
    ((SetupPage)main.Shell.Page).Name.Text = "Nina";
    Until(() => main.Shell.Typing);
    Save(window, "2-name", look);
    main.Do("save-name");
    Until(() => main.Shell.Page is SetupPage { Step: SetupStep.Region, Saving: false });
    Save(window, "3-region", look);
    main.Do("save-region");
    Until(() => main.Shell.Page is MessagesPage p && p.Places.Contains("groups"));
    Save(window, "4-no-chats", look);
    Close(main, window);
}

// A day out with friends: chats, contacts and the device.
void Talking(ThemeVariant look)
{
    using var computer = new FakeComputer { Light = look == ThemeVariant.Light, Bubbles = bubbles };
    computer.Boards.Save(new SavedBoard(FakeComputer.Near.Value, true, "Nina"));
    computer.Board.Name = "Nina";
    (computer.Board.Region, computer.Board.RegionRevision) = (1, 1);
    computer.Board.Measured = () => FakeBoard.AllParameters();
    var time = new At(new DateTime(2026, 12, 28, 14, 32, 0));
    var people = new[] { "Ana", "Marko", "Luka", "Ivana", "Petra", "Stefan", "Tessa", "Will" }
        .Select((name, i) => FakeChats.Someone(name, (byte)(17 + 13 * i))).ToArray();
    foreach (var i in new[] { 0, 1, 2 }) computer.Board.Chats.Slots[i] = people[i];
    var crew = computer.Board.Groups.Add(0, 0x51, "Ridge Crew", ("Marko", 11), ("Ana", 12), ("Nina", FakeGroups.Own), ("Ivana", 13));
    crew.Rule = LocationRule.Preferred;
    crew.Sign();
    crew.Pairs = new() { [11] = PairState.Connected, [12] = PairState.Connected, [13] = PairState.Failed };
    computer.Board.Groups.Add(1, 0x52, "Lake Weekend", ("Nina", FakeGroups.Own), ("Petra", 21), ("Stefan", 22));
    computer.Board.Groups.Reached = (2, 0); // Ivana is behind the ridge
    uint number = 0;
    var book = new ChatBook
    {
        Chats =
        [
            Chat(people[0], In(13, 31, "Loaded up. Leaving town now."), Out(13, 33, "See you at the trailhead.", 3), Out(13, 52, "Parked by the information board.", 5),
                In(13, 55, "Ten minutes out."), In(14, 2, "We're at the second gate. Road is rough but dry."), Out(14, 4, "Good. We left the trailhead at two.", 4),
                In(14, 11, "Fuel stop first or straight to camp?"), Out(14, 12, "Straight to camp, I have two full cans.", 3),
                In(14, 17, "Perfect. Marko has the stove and the big tent."), Out(14, 19, "I have water for two days.", 4),
                In(14, 26, "Marko is stuck in the wash below the ridge. Not bad, just needs a pull."), Out(14, 27, "On my way to him.", 0),
                Out(14, 28, "Bring the spare tow strap", 0, waits: true)),
            Chat(people[1], In(8, 40, "Checking the road now"), Out(8, 55, "Did the grader come through?", 4), In(9, 12, "Road to the pine is open again"),
                Out(9, 20, "Leaving at noon, there by three", 3), In(12, 41, "Need anything from the store?"), Out(12, 48, "Bringing the big cooler and two chairs", 14),
                In(13, 5, "Camp is set up by the big pine")),
            Chat(people[2], In(17, 10, "Back at the trailhead at six", daysAgo: 2)),
        ],
        Contacts =
        [
            Person(0, 42, 38, 0), Person(1, 31, 27, 0), Person(2, 11, 14, 2), Person(3, 6, 9, 3), Person(4, 4, 3, 14), Person(5, 19, 22, 19), Person(6, 2, 5, 22),
            Person(7, 8, 6, 29),
        ],
        Groups =
        [
            new Group
            {
                Id = 0x51, Name = "Ridge Crew", Since = time.On(9, 0, 3), Texts =
                [
                    From(11, "Marko", 11, 2, "Gate at the ridge road is locked. Taking the lower track."), ToAll(11, 5, "Copy. Lower track it is.", 9),
                    From(12, "Ana", 11, 40, "Two trees down past the creek, we can get around"), From(13, "Ivana", 12, 15, "Fuel stop done, 20 minutes behind you"),
                    ToAll(12, 18, "We wait at the old cabin.", 14), From(11, "Marko", 13, 20, "Cabin is empty, plenty of dry wood"),
                    From(12, "Ana", 13, 36, "Parked next to the cabin.", missing: 1), ToAll(13, 48, "Dinner at seven, bring a chair", 12),
                ],
            },
            new Group
            {
                Id = 0x52, Name = "Lake Weekend", Since = time.On(9, 0, 4),
                Texts = [From(21, "Petra", 18, 5, "Boat is booked for Saturday", daysAgo: 1)],
            },
        ],
        NextId = 100,
    };
    book.Chats[1].Unread = 1;
    book.Contacts[2].Nickname = "Luka (cabin)";
    computer.Chats.Save(book);
    computer.Board.Chats.Phase = DeliveryPhase.Failed; // nobody answers: Ana is behind the ridge
    var main = new Main(computer, new MemoryLog(), time: time);
    var window = new MainWindow(main);
    window.Show();
    main.Start();
    Until(() => main.Shell.Page is MessagesPage { Conversations.Count: 5, Lines: [.., { Status: Delivery.WillRetry }, _], Places.Length: > 0 });
    var page = (MessagesPage)main.Shell.Page;
    page.Draft.Text = "See you at the ridge";
    Until(() => main.Shell.Page is MessagesPage { Counter: "20 of 86" });
    Save(window, "5-chat", look);
    main.Do("edit", page.Lines[^1]);
    Until(() => main.Shell.Typing);
    Save(window, "6-edit-a-queued-message", look);
    main.Do("cancel");
    main.Do("delete", page.Lines[^2]);
    Shown("7-delete-a-message");
    computer.Board.Chats.ReviewBusy = int.MaxValue;
    main.Do("start-chat");
    Shown("8-your-code");
    main.Do("enter-code");
    ((EnterCodeDialog)main.Shell.Dialog!).Code.Text = "482 913";
    Shown("9-enter-code");
    main.Do("options");
    Shown("10-chat-options");
    main.Do("page2");
    main.Do("down");
    main.Do("down");
    main.Do("down");
    Until(() => main.Shell.Page is ContactsPage { Name: "Marko" });
    Save(window, "11-contacts", look);
    main.Do("nickname");
    Until(() => main.Shell.Typing);
    Shown("12-nickname");
    main.Do("block");
    Shown("13-block");
    main.Do("page3");
    Until(() => main.Shell.Page is DevicePage { Fills.Count: 3 });
    Save(window, "14-device", look);
    main.Do("change-name");
    Shown("15-change-name");
    main.Do("forget");
    Shown("16-forget");
    main.Do("page1");
    main.Do("help");
    Shown("17-help");
    main.Do("settings");
    Shown("25-settings");
    main.Do("choose", ((MessagesPage)main.Shell.Page).Conversations.First(c => c.Name == "Ridge Crew"));
    Until(() => main.Shell.Page is MessagesPage { Title: "Ridge Crew" } p && p.Subtitle.EndsWith("and you"));
    Write("On the last climb now");
    Until(() => main.Shell.Page is MessagesPage { Lines: [.., { Status: "Sent to 2 of 3. Will retry." }] });
    computer.Board.Groups.Reached = (0, 0);
    Write("Save me a spot by the fire");
    Write("Bringing the big pot");
    Until(() => main.Shell.Page is MessagesPage { Lines: [.., { Status: Delivery.Sending }, { Status: Delivery.Queued }] });
    Save(window, "18-group", look);
    // Two that may be out, on the other group so that this one stays as it is.
    main.Do("choose", ((MessagesPage)main.Shell.Page).Conversations.First(c => c.Name == "Lake Weekend"));
    Until(() => main.Shell.Page is MessagesPage { Title: "Lake Weekend" });
    computer.Board.Groups.SendStatus = GroupStatus.Uncertain;
    Write("Bringing two coolers");
    Until(() => main.Shell.Page is MessagesPage { Lines: [.., { CanAgain: true }] });
    Write("Need a hand with the ramp at eight");
    Until(() => main.Shell.Page is MessagesPage p && p.Lines.Count(l => l.CanAgain) == 2);
    computer.Board.Groups.SendStatus = GroupStatus.Ok;
    Write("Who has the spare anchor?");
    Until(() => main.Shell.Page is MessagesPage { Lines: [.., { Status: Delivery.Queued }] });
    Save(window, "23-not-confirmed", look);
    main.Do("again", ((MessagesPage)main.Shell.Page).Lines.First(l => l.CanAgain));
    Shown("24-send-again");
    main.Do("choose", ((MessagesPage)main.Shell.Page).Conversations.First(c => c.Name == "Ridge Crew"));
    Until(() => main.Shell.Page is MessagesPage { Title: "Ridge Crew" });
    main.Do("options");
    Shown("19-group-options");
    main.Do("join-group");
    ((JoinGroupDialog)main.Shell.Dialog!).Code.Text = GroupInvite.Text(FakeGroups.Invite(0x53, "Canyon Run", LocationRule.Preferred));
    Until(() => main.Shell.Dialog is JoinGroupDialog { CanJoin: true });
    Shown("20-join-a-group");
    main.Do("create-group");
    ((CreateGroupDialog)main.Shell.Dialog!).Name.Text = "Night Drive";
    Shown("21-create-a-group");
    main.Do("choose", ((MessagesPage)main.Shell.Page).Conversations.First(c => c.Name == "Lake Weekend"));
    main.Do("options");
    computer.Board.Groups.Side = JoinSide.Admin;
    computer.Board.Groups.Slots[0] = null; // the join is about the other one
    computer.Board.Groups.JoinSteps.Enqueue(JoinStep.Waiting);
    main.Do("invite");
    Until(() => main.Shell.Dialog is InviteDialog { Status.Length: > 0 });
    Shown("22-invite");
    Close(main, window);

    void Write(string text)
    {
        ((MessagesPage)main.Shell.Page).Draft.Text = text;
        main.Do("send");
    }

    GroupText From(byte key, string name, int hour, int minute, string text, int missing = 0, int daysAgo = 0) => new()
    {
        Id = ++number, Text = text, At = time.On(hour, minute, daysAgo), Sender = FakeGroups.Tag(key), From = name, MissingBefore = missing,
    };
    GroupText ToAll(int hour, int minute, string text, int took)
    {
        var at = time.On(hour, minute, 0);
        return new() { Id = ++number, Mine = true, Text = text, At = at, Number = number, Total = 3, Reached = 3, Final = true, WentAt = at, ReachedAt = at.AddSeconds(took) };
    }

    void Shown(string name)
    {
        Until(() => main.Shell.HasDialog);
        Save(window, name, look);
        main.Do("cancel");
        Until(() => !main.Shell.HasDialog);
    }

    ChatText In(int hour, int minute, string text, int daysAgo = 0) => new() { Id = ++number, Text = text, At = time.On(hour, minute, daysAgo) };
    ChatText Out(int hour, int minute, string text, int took, bool waits = false)
    {
        var at = time.On(hour, minute, 0);
        return new()
        {
            Id = ++number, Mine = true, Text = text, At = at, Here = waits, Tries = waits ? 0 : 1, WentAt = waits ? null : at,
            Phase = took > 0 ? DeliveryPhase.Collected : waits ? DeliveryPhase.None : DeliveryPhase.Failed, ArrivedAt = took > 0 ? at.AddSeconds(took) : null,
        };
    }
    Chat Chat(FakeChats.Conversation with, params ChatText[] texts) =>
        new() { Peer = Convert.ToHexString(with.Peer), Since = time.On(9, 0, 2), Texts = [.. texts] };
    Contact Person(int i, int sent, int received, int daysAgo) => new()
    {
        Peer = Convert.ToHexString(people[i].Peer), Name = people[i].Name, FirstSeen = time.On(9, 0, 30 + i), Sent = sent, Received = received,
        Delivered = i == 0 ? sent - 1 : sent, LastAt = time.On(i == 1 ? 13 : 14, i == 1 ? 5 : 26, daysAgo),
    };
}

// A group that ended while someone was writing, and one this person is no longer in.
void Closed(ThemeVariant look)
{
    using var computer = new FakeComputer { Light = look == ThemeVariant.Light, Bubbles = bubbles };
    computer.Boards.Save(new SavedBoard(FakeComputer.Near.Value, true, "Nina"));
    computer.Board.Name = "Nina";
    (computer.Board.Region, computer.Board.RegionRevision) = (1, 1);
    computer.Board.Measured = () => FakeBoard.AllParameters();
    computer.Board.Chats.Slots[0] = FakeChats.Someone("Ana", 17);
    var time = new At(new DateTime(2026, 12, 28, 17, 45, 0));
    var crew = computer.Board.Groups.Add(0, 0x51, "Ridge Crew", ("Marko", 11), ("Ana", 12), ("Nina", FakeGroups.Own), ("Ivana", 13));
    computer.Board.Groups.Add(1, 0x52, "Lake Weekend", ("Petra", 21), ("Nina", FakeGroups.Own), ("Stefan", 22));
    uint number = 0;
    GroupText From(byte key, string name, int hour, int minute, string text, int daysAgo = 0) =>
        new() { Id = ++number, Text = text, At = time.On(hour, minute, daysAgo), Sender = FakeGroups.Tag(key), From = name };
    GroupText ToAll(int hour, int minute, string text, int others, int daysAgo = 0)
    {
        var at = time.On(hour, minute, daysAgo);
        return new() { Id = ++number, Mine = true, Text = text, At = at, Number = number, Total = others, Reached = others, Final = true, WentAt = at, ReachedAt = at.AddSeconds(9) };
    }
    computer.Chats.Save(new ChatBook
    {
        Groups =
        [
            new Group
            {
                Id = 0x51, Name = "Ridge Crew", Since = time.On(9, 0, 3), Texts =
                [
                    From(11, "Marko", 16, 2, "Fire is out, camp is packed"), ToAll(16, 5, "Taking the lower track home.", 3),
                    From(12, "Ana", 16, 40, "Back on the paved road"), From(13, "Ivana", 17, 15, "Home. Great trip, everyone"),
                    From(11, "Marko", 17, 31, "Same here. I'll close the group now."),
                ],
            },
            new Group
            {
                Id = 0x52, Name = "Lake Weekend", Since = time.On(9, 0, 4), Texts =
                [
                    From(21, "Petra", 18, 5, "Boat is booked for Saturday", daysAgo: 1), ToAll(18, 9, "I'll bring two coolers.", 2, daysAgo: 1),
                    From(22, "Stefan", 18, 20, "Ramp opens at eight", daysAgo: 1),
                ],
            },
        ],
        NextId = 100,
    });
    var main = new Main(computer, new MemoryLog(), time: time);
    var window = new MainWindow(main);
    window.Show();
    main.Start();
    Until(() => main.Shell.Page is MessagesPage { Title: "Ridge Crew", Places.Length: > 0 } p && p.Subtitle.EndsWith("and you"));
    ((MessagesPage)main.Shell.Page).Draft.Text = "Thanks Marko, see you";
    Until(() => main.Shell.Page is MessagesPage { Counter: "21 of 80" });
    Save(window, "26-before-the-group-ends", look);
    (crew.State, crew.Version) = (RosterState.Ended, crew.Version + 1);
    crew.Sign();
    Until(() => main.Shell.Page is MessagesPage { Note: "This group has ended. You can still read its messages." });
    Save(window, "27-group-ended", look);
    computer.Board.Groups.Slots[1] = null;
    main.Do("choose", ((MessagesPage)main.Shell.Page).Conversations.First(c => c.Name == "Lake Weekend"));
    Until(() => main.Shell.Page is MessagesPage { Title: "Lake Weekend", Note: "You are no longer in this group. You can still read its messages." });
    Save(window, "28-no-longer-in-the-group", look);
    Close(main, window);
}

// A private chat that ends while someone is writing, one the device no longer has, and one that is only starting.
void ClosedChats(ThemeVariant look)
{
    using var computer = new FakeComputer { Light = look == ThemeVariant.Light, Bubbles = bubbles };
    computer.Boards.Save(new SavedBoard(FakeComputer.Near.Value, true, "Nina"));
    computer.Board.Name = "Nina";
    (computer.Board.Region, computer.Board.RegionRevision) = (1, 1);
    computer.Board.Measured = () => FakeBoard.AllParameters();
    var time = new At(new DateTime(2026, 12, 28, 17, 45, 0));
    var people = new[] { "Ana", "Marko", "Luka" }.Select((name, i) => FakeChats.Someone(name, (byte)(17 + 13 * i))).ToArray();
    foreach (var i in new[] { 0, 1, 2 }) computer.Board.Chats.Slots[i] = people[i];
    uint number = 0;
    ChatText In(int hour, int minute, string text, int daysAgo = 0) => new() { Id = ++number, Text = text, At = time.On(hour, minute, daysAgo) };
    ChatText Out(int hour, int minute, string text, int took, int daysAgo = 0)
    {
        var at = time.On(hour, minute, daysAgo);
        return new() { Id = ++number, Mine = true, Text = text, At = at, Tries = 1, WentAt = at, Phase = DeliveryPhase.Collected, ArrivedAt = at.AddSeconds(took) };
    }
    Chat Chat(int i, params ChatText[] texts) => new() { Peer = Convert.ToHexString(people[i].Peer), Since = time.On(9, 0, 2), Texts = [.. texts] };
    computer.Chats.Save(new ChatBook
    {
        Chats =
        [
            Chat(0, In(16, 2, "Fire is out, camp is packed"), Out(16, 5, "Taking the lower track home.", 3), In(16, 40, "Back on the paved road"),
                Out(16, 52, "Same here, about an hour to go.", 4), In(17, 31, "Home. Great trip!")),
            Chat(1, In(15, 12, "Stove and tent are in your truck"), Out(15, 14, "I'll drop them off on Sunday.", 5)),
            Chat(2, In(17, 10, "Back at the trailhead at six", 2), Out(17, 12, "I'll wait by the board.", 4, 2)),
        ],
        Contacts = [.. people.Select(p => new Contact { Peer = Convert.ToHexString(p.Peer), Name = p.Name, FirstSeen = time.On(9, 0, 30) })],
        NextId = 100,
    });
    var main = new Main(computer, new MemoryLog(), time: time);
    var window = new MainWindow(main);
    window.Show();
    main.Start();
    Until(() => main.Shell.Page is MessagesPage { Title: "Ana", Places.Length: > 0 } p && p.Subtitle.Contains("Connected"));
    ((MessagesPage)main.Shell.Page).Draft.Text = "Glad you made it, see";
    Until(() => main.Shell.Page is MessagesPage { Counter: "21 of 86" });
    Save(window, "29-before-the-chat-ends", look);
    people[0].State = ChatState.Ending;
    computer.Board.Chats.Slots[1] = null;
    people[2].State = ChatState.WaitingForPeer;
    Until(() => main.Shell.Page is MessagesPage { Title: "Ana" } p && p.Subtitle.Contains("Ending"));
    Save(window, "30-chat-ending", look);
    main.Do("choose", ((MessagesPage)main.Shell.Page).Conversations.First(c => c.Name == "Marko"));
    Until(() => main.Shell.Page is MessagesPage { Title: "Marko" } p && p.Subtitle.Contains("Not on your device"));
    Save(window, "31-chat-not-on-the-device", look);
    main.Do("choose", ((MessagesPage)main.Shell.Page).Conversations.First(c => c.Name == "Luka"));
    Until(() => main.Shell.Page is MessagesPage { Title: "Luka" } p && p.Subtitle.Contains("Connecting"));
    Save(window, "32-chat-starting", look);
    Close(main, window);
}

// "Need assistance": one that nobody has seen here on every page, and how it looks in a chat and a group, received and sent.
void Assistance(ThemeVariant look)
{
    using var computer = new FakeComputer { Light = look == ThemeVariant.Light, Bubbles = bubbles };
    computer.Boards.Save(new SavedBoard(FakeComputer.Near.Value, true, "Nina"));
    computer.Board.Name = "Nina";
    (computer.Board.Region, computer.Board.RegionRevision) = (1, 1);
    computer.Board.Measured = () => FakeBoard.AllParameters();
    var time = new At(new DateTime(2026, 12, 28, 15, 12, 0));
    var people = new[] { "Ana", "Marko", "Luka" }.Select((name, i) => FakeChats.Someone(name, (byte)(17 + 13 * i))).ToArray();
    foreach (var i in new[] { 0, 1, 2 }) computer.Board.Chats.Slots[i] = people[i];
    computer.Board.Groups.Add(0, 0x51, "Ridge Crew", ("Marko", 11), ("Ana", 12), ("Nina", FakeGroups.Own), ("Ivana", 13));
    computer.Board.Groups.Add(1, 0x52, "Lake Weekend", ("Petra", 21), ("Nina", FakeGroups.Own), ("Stefan", 22));
    uint number = 0;
    ChatText In(int hour, int minute, string text, int daysAgo = 0) => new() { Id = ++number, Text = text, At = time.On(hour, minute, daysAgo) };
    ChatText Out(int hour, int minute, string text, int took, int daysAgo = 0)
    {
        var at = time.On(hour, minute, daysAgo);
        return new() { Id = ++number, Mine = true, Text = text, At = at, Tries = 1, WentAt = at, Phase = DeliveryPhase.Collected, ArrivedAt = at.AddSeconds(took) };
    }
    GroupText From(byte key, string name, int hour, int minute, string text, int daysAgo = 0) =>
        new() { Id = ++number, Text = text, At = time.On(hour, minute, daysAgo), Sender = FakeGroups.Tag(key), From = name };
    GroupText ToAll(int hour, int minute, string text, int others, int daysAgo = 0)
    {
        var at = time.On(hour, minute, daysAgo);
        return new() { Id = ++number, Mine = true, Text = text, At = at, Number = number, Total = others, Reached = others, Final = true, WentAt = at, ReachedAt = at.AddSeconds(9) };
    }
    Chat Chat(int i, params ChatText[] texts) => new() { Peer = Convert.ToHexString(people[i].Peer), Since = time.On(9, 0, 2), Texts = [.. texts] };
    computer.Chats.Save(new ChatBook
    {
        Chats =
        [
            Chat(0, In(14, 20, "Ten minutes from the cabin"), Out(14, 22, "Kettle is on.", 3), In(14, 41, "Here. Where do I park?"), Out(14, 42, "Next to the wood pile.", 4)),
            Chat(1, In(13, 30, "Taking the upper track, it looks dry"), Out(13, 33, "Careful past the creek.", 4)),
            Chat(2, In(10, 15, "Anyone near the quarry road?"), Out(10, 21, "Sliding toward the ditch, both wheels off", 4), Out(10, 22, "Need assistance", 3),
                In(10, 24, "Coming with the winch. Stay in the car.")),
        ],
        Groups =
        [
            new Group { Id = 0x51, Name = "Ridge Crew", Since = time.On(9, 0, 3), Texts =
                [From(11, "Marko", 11, 2, "Gate at the ridge road is locked"), ToAll(11, 5, "Copy. Lower track it is.", 3), From(12, "Ana", 11, 40, "Two trees down past the creek")] },
            new Group { Id = 0x52, Name = "Lake Weekend", Since = time.On(9, 0, 4), Texts =
                [From(21, "Petra", 9, 5, "Boat is in the water"), ToAll(9, 31, "Engine died past the island", 2), ToAll(9, 32, "Need assistance", 2), From(22, "Stefan", 9, 34, "On my way with the tow rope")] },
        ],
        Contacts = [.. people.Select(p => new Contact { Peer = Convert.ToHexString(p.Peer), Name = p.Name, FirstSeen = time.On(9, 0, 30), Sent = 2, Delivered = 2, Received = 2, LastAt = time.On(14, 42, 0) })],
        NextId = 100,
    });
    var main = new Main(computer, new MemoryLog(), time: time);
    var window = new MainWindow(main);
    window.Show();
    main.Start();
    Until(() => main.Shell.Page is MessagesPage { Title: "Ana", Places.Length: > 0 } p && p.Subtitle.Contains("Connected"));
    people[1].Says("Need assistance");
    Until(() => main.Shell.HasAssistance);
    Save(window, "33-assistance-strip", look);
    main.Do("page2");
    Until(() => main.Shell.Page is ContactsPage);
    Save(window, "34-assistance-contacts", look);
    main.Do("page3");
    Until(() => main.Shell.Page is DevicePage { Fills.Count: 3 });
    Save(window, "35-assistance-device", look);
    main.Do("open-assistance");
    Until(() => main.Shell is { HasAssistance: false, Page: MessagesPage { Title: "Marko", HasCalls: true } });
    Save(window, "36-assistance-received", look);
    main.Do("call-answers", Calls()[0]);
    Save(window, "55-call-answers", look);
    main.Do("call-answer", Calls()[0].Replies[0]);
    Until(() => Calls() is [{ Calm: true }] && main.Shell.Page is MessagesPage { Lines: [.., { Status: Delivery.Delivered }] });
    Save(window, "56-call-answered", look);
    Open("Ana");
    computer.Board.Groups.Says(0x51, 13, 5, "Need assistance");
    Until(() => main.Shell.HasAssistance);
    Save(window, "37-assistance-strip-group", look);
    main.Do("open-assistance");
    Until(() => main.Shell is { HasAssistance: false, Page: MessagesPage { Title: "Ridge Crew", HasCalls: true } });
    computer.Board.Groups.Says(0x51, 11, 5, "On my way");
    Until(() => Calls()[0].About.Contains("Marko"));
    Save(window, "38-assistance-received-group", look);
    computer.Board.Groups.Says(0x51, 12, 5, "Need assistance");
    computer.Board.Groups.Says(0x51, 11, 6, "Need assistance");
    Until(() => Calls() is [{ Many: true }]);
    Save(window, "57-three-calls", look);
    main.Do("call-all");
    Save(window, "58-three-calls-all", look);
    Open("Ana");
    Save(window, "59-strip-three", look);
    Open("Ridge Crew");
    foreach (var bar in Calls().Where(c => !c.Many).ToList()) main.Do("call-hide", bar);
    main.Do("call-all");
    PlaceCall("Ridge Crew", 1);
    Open("Luka");
    Save(window, "39-assistance-sent", look);
    Open("Lake Weekend");
    Save(window, "40-assistance-sent-group", look);

    // Quick messages: the built-in ones, the editor, and some of the person's own.
    Open("Ana");
    Save(window, "41-quick", look);
    main.Do("edit-quick-messages");
    foreach (var text in new[] { "At the trailhead", "Camp is set", "Low on water", "Turning back, trail is washed out" })
    {
        ((QuickMessagesDialog)main.Shell.Dialog!).Text.Text = text;
        main.Do("save-quick");
        Until(() => main.Shell.Dialog is QuickMessagesDialog d && d.Own.Any(o => o.Text == text));
    }
    Save(window, "42-quick-editor", look);
    main.Do("quick-edit", ((QuickMessagesDialog)main.Shell.Dialog!).Own[1]);
    Until(() => main.Shell is { Typing: true, Dialog: QuickMessagesDialog { Editing: true } });
    Save(window, "43-quick-editor-change", look);
    main.Do("cancel");
    main.Do("cancel");
    Open("Ridge Crew");
    Save(window, "44-quick-own-group", look);
    (window.Width, window.Height) = (window.MinWidth, window.MinHeight);
    Open("Ana");
    Save(window, "45-quick-small-window", look);
    (window.Width, window.Height) = (1180, 760);

    // Need assistance: held, or pressed twice.
    UrgentQuick Red() => ((MessagesPage)main.Shell.Page).Help;
    main.Do("settings");
    Until(() => main.Shell.Dialog is SettingsDialog);
    Save(window, "46-settings-urgent", look);
    main.Do("cancel");
    Save(window, "47-hold", look);
    main.PressUrgent(UrgentStep.Start);
    Until(() => Red().Red is > 0.55 and < 1);
    Save(window, "48-holding", look);
    main.PressUrgent(UrgentStep.End);
    Save(window, "49-let-go-early", look);
    computer.PressTwice = true;
    Open("Ridge Crew");
    Save(window, "50-press-twice", look);
    main.PressUrgent(UrgentStep.Start);
    main.PressUrgent(UrgentStep.End);
    Save(window, "51-pressed-once", look);
    Until(() => !Red().Armed);
    Save(window, "52-not-sent", look);
    (window.Width, window.Height) = (window.MinWidth, window.MinHeight);
    Open("Ana");
    main.PressUrgent(UrgentStep.Start);
    main.PressUrgent(UrgentStep.End);
    Save(window, "53-pressed-once-small", look);
    main.Do("settings");
    Until(() => main.Shell.Dialog is SettingsDialog);
    Save(window, "54-settings-small", look);
    Close(main, window);

    CallBar[] Calls() => [.. ((MessagesPage)main.Shell.Page).Calls];

    // The person's own call, and the answer of somebody else.
    void PlaceCall(string chat, int answers)
    {
        Open(chat);
        ((MessagesPage)main.Shell.Page).Draft.Text = Urgent.Text;
        main.Do("send");
        Until(() => Calls() is [{ Own: true }]);
        Save(window, "60-own-call", look);
        computer.Board.Groups.Says(0x51, 13, 5 + (uint)answers, "Help is on the way");
        Until(() => Calls()[0].About.Contains("Ivana"));
        Save(window, "61-own-call-answered", look);
        main.Do("call-ok", Calls()[0]);
        Until(() => Calls().Length == 0);
        Save(window, "62-own-call-over", look);
        computer.Board.Groups.Says(0x51, 12, 6, "Need assistance");
        computer.Board.Groups.Says(0x51, 11, 7, "Need assistance");
        Until(() => Calls().Length == 2);
        (window.Width, window.Height) = (window.MinWidth, window.MinHeight);
        main.Do("call-answers", Calls()[0]);
        Save(window, "63-calls-small-window", look);
        (window.Width, window.Height) = (1180, 760);
        foreach (var bar in Calls()) main.Do("call-hide", bar);
    }

    void Open(string name)
    {
        main.Do("choose", ((MessagesPage)main.Shell.Page).Conversations.First(c => c.Name == name));
        Until(() => main.Shell.Page is MessagesPage p && p.Title == name);
    }
}

void Close(Main main, MainWindow window)
{
    var closing = main.DisposeAsync().AsTask();
    Until(() => closing.IsCompleted);
    window.Close();
}

void Until(Func<bool> done)
{
    for (var i = 0; !done(); i++)
    {
        if (i > 4000) throw new TimeoutException("The app did not get there.");
        Dispatcher.UIThread.RunJobs();
        Thread.Sleep(5);
    }
    Thread.Sleep(20);
    Dispatcher.UIThread.RunJobs();
}

/// <summary>A clock that starts at a chosen time.</summary>
internal sealed class At(DateTime start) : TimeProvider
{
    private readonly DateTimeOffset began = System.GetUtcNow();
    public override DateTimeOffset GetUtcNow() => On(start.Hour, start.Minute, 0) + (System.GetUtcNow() - began);
    public DateTimeOffset On(int hour, int minute, int daysAgo) => new DateTimeOffset(start.Date.AddDays(-daysAgo).AddHours(hour).AddMinutes(minute)).ToUniversalTime();
}
