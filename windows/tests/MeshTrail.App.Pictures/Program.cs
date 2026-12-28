using Avalonia;
using Avalonia.Headless;
using Avalonia.Media.Imaging;
using Avalonia.Styling;
using Avalonia.Threading;
using MeshTrail.App;
using MeshTrail.App.Tests;
using MeshTrail.App.Views;
using MeshTrail.Core.Protocol;
using MeshTrail.Core.Tests;

// Draws the real screens with made-up people, without opening a window: Pictures <folder>.
// The pictures named "now" come from the running app with a made-up board; the others show the pages with sample values.
var folder = Directory.CreateDirectory(args.Length == 1 ? args[0] : throw new ArgumentException("Give a folder.")).FullName;
AppBuilder.Configure<App>().UseSkia().UseHeadless(new AvaloniaHeadlessPlatformOptions { UseHeadlessDrawing = false }).SetupWithoutStarting();

Conversation[] conversations =
[
    new("Ridge Crew", "Group", "Marko: Creek crossing is washed out", T(14, 32), 2),
    new("Ana", "Chat", "You: Bring the spare tow strap", T(14, 28)),
    new("Marko", "Chat", "Camp is set up by the big pine", T(13, 5)),
    new("Cabin Weekend", "Group", "Ivana: Firewood is stacked", T(9, 41)),
    new("Luka", "Chat", "Back at the trailhead at six", "Sat"),
];
const string places = "chats 3 of 8 · groups 2 of 4";
var ana = new MessagesPage(conversations, 1, places, "Ana", "Chat · Connected · 69WH RE80 A9Z4 EB8Q",
[
    new("Delivered today", "5", "4 s on average", [0.6, 1, 0.8, 0.6, 0.8]),
    new("On its way", "1", "will retry", [0]),
    new("Queue", "1 of 10", "waits its turn", [0.1]),
    new("Last from Ana", T(14, 26), "6 received today", [0.3, 0.02, 0.3, 0.6, 0.3, 0.02, 0.3]),
],
[
    In(13, 31, "Ana", "Loaded up. Leaving town now."),
    Out(13, 33, "See you at the trailhead.", Delivery.Delivered, "3 s"),
    Out(13, 52, "Parked by the information board.", Delivery.Delivered, "5 s"),
    In(13, 55, "Ana", "Ten minutes out."),
    In(14, 2, "Ana", "We're at the second gate. Road is rough but dry."),
    Out(14, 4, "Good. We left the trailhead at two.", Delivery.Delivered, "4 s"),
    In(14, 11, "Ana", "Fuel stop first or straight to camp?"),
    Out(14, 12, "Straight to camp, I have two full cans.", Delivery.Delivered, "3 s"),
    In(14, 17, "Ana", "Perfect. Marko has the stove and the big tent."),
    Out(14, 19, "I have water for two days.", Delivery.Delivered, "4 s"),
    In(14, 26, "Ana", "Marko is stuck in the wash below the ridge. Not bad, just needs a pull."),
    Out(14, 27, "On my way to him.", Delivery.WillRetry),
    Out(14, 28, "Bring the spare tow strap", Delivery.Queued),
], "See you at the ridge", "20 of 86");
var crew = new MessagesPage(conversations, 0, places, "Ridge Crew", "Group · Ana, Ivana, Marko and you",
[
    new("Members", "4 of 6", "admin: Marko", [4 / 6.0]),
    new("Location rule", "Preferred", "yours not shared"),
    new("Delivered today", "3", "11 s on average", [0.9, 1, 0.75]),
    new("Last heard", T(14, 32), "from Marko", [0.5, 0.3, 0.3, 0.02, 0.5, 0.3, 1]),
],
[
    In(12, 52, "Ana", "Truck is packed, coffee is on."),
    In(12, 58, "Ivana", "Filling up in town, then I'm with you."),
    In(13, 12, "Marko", "All set. Meet at the water tower, then north."),
    Out(13, 15, "Copy. Tires are down to 18 psi.", Delivery.ToAll(3), "11 s"),
    In(13, 22, "Ana", "Bring extra straps, the wash is soft."),
    In(13, 40, "Ivana", "Everyone past the water tower?"),
    In(13, 41, "Marko", "Yes, taking the left fork."),
    Out(13, 44, "Two minutes behind you.", Delivery.ToAll(3), "12 s"),
    In(13, 58, "Ivana", "Cattle on the road after the bend, go slow."),
    In(14, 20, "Ana", "Dust storm coming over the flats. Close your windows."),
    Out(14, 21, "Thanks, stopping here until it passes.", Delivery.ToAll(3), "9 s"),
    In(14, 31, "Ivana", "Anyone see the turn for the upper trail?"),
    In(14, 32, "Marko", "Creek crossing is washed out, take the upper trail after the red gate."),
], "", "0 of 80", Group: true);
var contacts = new ContactsPage(
[
    new("Ana", "69WH RE80 A9Z4 EB8Q", "Open", "Ridge Crew", "42", "38", T(14, 28)),
    new("Ivana", "D1G4 BBCD 2KR0 YEWX", "None", "Ridge Crew, Cabin Weekend", "6", "9", "Fri"),
    new("Luka", "7QMT 04VN HX3S P9CE", "Open", "None", "11", "14", "Sat"),
    new("Marko", "YDQ4 K0JW 8FJ8 HKBS", "Open", "Ridge Crew", "31", "27", T(13, 5)),
    new("Petra", "3HVA N7TE 5ZC2 WM8D", "None", "Cabin Weekend", "4", "3", "Dec 14"),
    new("Stefan", "C8RX 1PDJ G6YB 40QK", "None", "None", "19", "22", "Dec 9"),
    new("Tessa", "HQ02 9VKM E7TA 3NPW", "None", "Cabin Weekend", "2", "5", "Dec 6"),
    new("Will", "5MZF XJ41 RT8C B6GD", "None", "None", "8", "6", "Nov 29"),
], 3,
[
    new("Chat", "Open", "since Dec 26"),
    new("Messages", "58", "31 sent · 27 received", [0.2, 0.5, 0.3, 0.02, 0.8, 1, 0.4]),
    new("Delivered", "31 of 31", "5 s on average", [1]),
    new("Last from Marko", T(13, 5), "4 received today", [0.02, 0.3, 0.6, 0.02, 0.3, 1, 0.6]),
],
[
    new("Their own name", "Marko"), new("Your nickname", "None"), new("Device ID", "YDQ4 K0JW 8FJ8 HKBS"),
    new("Same groups", "Ridge Crew"),
],
[
    In(13, 5, "Marko", "Camp is set up by the big pine"),
    Out(12, 48, "Bringing the big cooler and two chairs", Delivery.Delivered),
    In(12, 41, "Marko", "Need anything from the store?"),
    Out(9, 20, "Leaving at noon, there by three", Delivery.Delivered),
    In(9, 12, "Marko", "Road to the pine is open again"),
    Out(8, 55, "Did the grader come through?", Delivery.Delivered),
    In(8, 40, "Marko", "Checking the road now"),
]);
double[] Wave(double low, double high, double speed) =>
    [.. Enumerable.Range(0, 40).Select(i => low + (high - low) * (0.5 + 0.5 * Math.Sin(i / speed)) * (i % 7 == 0 ? 0.8 : 1))];
double[] Bursts(params int[] at) => [.. Enumerable.Range(0, 40).Select(i => at.Contains(i) ? 0.3 + i % 5 * 0.17 : 0.02)];
var device = new DevicePage([new("Connected", true), new("Connecting", false), new("Reconnecting", false), new("Not connected", false)],
[
    new("Battery", "82 %", "3.98 V · Battery", [.. Enumerable.Range(0, 40).Select(i => 1 - i * 0.0045)]),
    new("GPS", "9 satellites", "Position fixed", Wave(0.35, 0.9, 5)),
    new("Signal at the device", "-71 dBm", "last packet 12 s ago", Wave(0.3, 0.8, 3)),
    new("Signal-to-noise ratio", "9.5 dB", "last packet 12 s ago", Wave(0.5, 0.95, 4)),
    new("Radio sent", "1,204", "3 not sent, channel busy", Bursts(4, 5, 11, 12, 13, 22, 23, 31, 36, 37)),
    new("Radio received", "3,377", "12 receive errors", Bursts(2, 3, 8, 9, 10, 15, 17, 21, 24, 28, 29, 33, 38)),
    new("Free memory", "118,432 bytes", "lowest 96,208 bytes", Wave(0.55, 0.65, 6)),
    new("Messages today", "34", "13 sent · 21 received", Bursts(9, 10, 16, 23, 24, 25, 34, 35, 38)),
],
[new("Chats", "3 of 8", [3 / 8.0]), new("Groups", "2 of 4", [0.5]), new("Storage", "312 of 1,008", [312 / 1008.0])],
[
    new("Your name", "Nina"), new("Radio region", "US915"), new("Running for", "2 days 4 h"), new("Last restart", "Power on"),
    new("Connected for", "3 h 12 min"), new("App version", "1.0.0-dev"), new("Works together", "Yes"),
],
[
    Row(14, 28, "Ana", 25, Delivery.Queued),
    Row(14, 27, "Ana", 17, Delivery.WillRetry, "3"),
    Row(14, 21, "Ridge Crew", 38, Delivery.ToAll(3), "1", "9 s"),
    Row(14, 19, "Ana", 26, Delivery.Delivered, "1", "4 s"),
    Row(14, 12, "Ana", 39, Delivery.Delivered, "1", "3 s"),
    Row(14, 4, "Ana", 35, Delivery.Delivered, "1", "4 s"),
    Row(13, 52, "Ana", 32, Delivery.Delivered, "1", "5 s"),
    Row(13, 44, "Ridge Crew", 23, Delivery.ToAll(3), "1", "12 s"),
    Row(13, 33, "Ana", 25, Delivery.Delivered, "1", "3 s"),
    Row(13, 15, "Ridge Crew", 31, Delivery.ToAll(3), "1", "11 s"),
    Row(12, 48, "Marko", 38, Delivery.Delivered, "2", "14 s"),
    Row(9, 20, "Marko", 31, Delivery.Delivered, "1", "3 s"),
    Row(8, 55, "Marko", 28, Delivery.Delivered, "1", "4 s"),
]);
var setup = new SetupPage([new("1 Find", false), new("2 Pair", true), new("3 Name", false), new("4 Region", false), new("5 Ready", false)], 0.2,
[
    new("Bluetooth", "On", "this computer"),
    new("Devices found", "2", "ready to pair"),
    new("Searching for", "19 s", "new ones show up below"),
    new("App version", "1.0.0-dev", "MeshTrail for Windows"),
],
[new("K7M2QX", "very close", "-48 dBm", "just now", [0.85]), new("R4DW9H", "further away", "-79 dBm", "2 s ago", [0.35])], "K7M2QX", "482 913");
var join = new JoinGroupDialog("MESHTRAIL-INVITE-1:q83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEj…",
    "Trail Cleanup", "This group prefers shared locations. This app can't share yours yet, so you join without it.");

string T(int hour, int minute) => Clock.Text(hour, minute);
Line In(int hour, int minute, string from, string text) => new(T(hour, minute), from, text);
Line Out(int hour, int minute, string text, string status, string took = "") => new(T(hour, minute), "You", text, status, took, Mine: true);
Line Row(int hour, int minute, string to, int bytes, string status, string tries = "", string took = "") =>
    new(T(hour, minute), to, "", status, took, Bytes: $"{bytes}", Tries: tries);
ShellModel Shell(object page, object? dialog = null, bool typing = false) => new(page, "Nina", "4TZ8 M1KC RW6E 0XHD", "Heltec V4.3 · 1.0.0",
    "Connected", true, $"Last message {T(14, 32)}", dialog, typing);
(string Name, ShellModel Model)[] pictures =
[
    ("1-set-up", new ShellModel(setup)), ("2-chat", Shell(ana, typing: true)), ("3-group", Shell(crew)), ("4-start-a-chat", Shell(ana, new YourCodeDialog("482 913"))),
    ("5-join-a-group", Shell(crew, join)), ("6-contacts", Shell(contacts)), ("7-device", Shell(device)),
];
foreach (var look in new[] { ThemeVariant.Dark, ThemeVariant.Light })
{
    Application.Current!.RequestedThemeVariant = look;
    foreach (var (name, model) in pictures)
    {
        var window = new MainWindow { DataContext = model };
        window.Show();
        Dispatcher.UIThread.RunJobs();
        Save(window, name, look);
        window.Close();
    }
    Running(look);
}
Console.WriteLine($"{Directory.GetFiles(folder, "*.png").Length} pictures in {folder}");

void Save(MainWindow window, string name, ThemeVariant look)
{
    using var frame = window.CaptureRenderedFrame() ?? throw new InvalidOperationException("No picture.");
    frame.Save(Path.Combine(folder, $"{name}-{look.Key.ToString()!.ToLowerInvariant()}.png"), PngBitmapEncoderOptions.Default);
}

// From an empty list to a device that is set up, through the app itself.
void Running(ThemeVariant look)
{
    using var computer = new FakeComputer { Light = look == ThemeVariant.Light };
    (computer.Board.Name, computer.Board.NameRevision, computer.Board.Others) = ("", 0, new PublicProfile(SettingKind.Current, 0, "", true));
    computer.Board.Measured = () => FakeBoard.AllParameters();
    var main = new Main(computer, new MemoryLog());
    var window = new MainWindow(main);
    window.Show();
    main.Start();
    Until(() => main.Shell.Page is SetupPage { Devices.Count: 2 });
    Save(window, "now-1-find", look);
    main.Do("pick", ((SetupPage)main.Shell.Page).Devices[0]);
    Until(() => main.Shell.Page is SetupPage { AskDigits: true });
    ((SetupPage)main.Shell.Page).Digits.Text = FakeComputer.Digits;
    main.Do("pair");
    Until(() => main.Shell.Page is SetupPage { Step: SetupStep.Name });
    ((SetupPage)main.Shell.Page).Name.Text = "Nina";
    Until(() => main.Shell.Typing);
    Save(window, "now-2-name", look);
    main.Do("save-name");
    Until(() => main.Shell.Page is SetupPage { Step: SetupStep.Region, Saving: false });
    Save(window, "now-3-region", look);
    main.Do("save-region");
    Until(() => main.Shell.Page is LaterPage && main.Shell.Board.Length > 0);
    Save(window, "now-4-messages", look);
    main.Do("page3");
    Until(() => main.Shell.Page is DevicePage);
    Save(window, "now-5-device", look);
    foreach (var (action, name) in new[] { ("change-name", "now-6-change-name"), ("forget", "now-7-forget"), ("help", "now-8-help") })
    {
        main.Do(action);
        Until(() => main.Shell.HasDialog);
        Save(window, name, look);
        main.Do("cancel");
    }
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
