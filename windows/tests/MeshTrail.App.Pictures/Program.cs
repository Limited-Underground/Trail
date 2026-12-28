using Avalonia;
using Avalonia.Headless;
using Avalonia.Media.Imaging;
using Avalonia.Styling;
using Avalonia.Threading;
using MeshTrail.App;
using MeshTrail.App.Views;

// Draws the real screens with made-up people, without opening a window: Pictures <folder>.
var folder = Directory.CreateDirectory(args.Length == 1 ? args[0] : throw new ArgumentException("Give a folder.")).FullName;
AppBuilder.Configure<App>().UseSkia().UseHeadless(new AvaloniaHeadlessPlatformOptions { UseHeadlessDrawing = false }).SetupWithoutStarting();

Conversation[] conversations =
[
    new("Ridge Crew", "Group", "Marko: Creek crossing is washed out", Clock.Text(14, 32), 2),
    new("Ana", "Chat", "You: Bring the spare tow strap", Clock.Text(14, 28)),
    new("Marko", "Chat", "Camp is set up by the big pine", Clock.Text(13, 5)),
    new("Cabin Weekend", "Group", "Ivana: Firewood is stacked", Clock.Text(9, 41)),
    new("Luka", "Chat", "Back at the trailhead at six", "Sat"),
];
var ana = new MessagesPage(conversations, 1, "Ana", "Connected · 69WH RE80 A9Z4 EB8Q",
[
    new(Clock.Text(14, 2), "Ana", "We're at the second gate. Road is rough but dry."),
    new(Clock.Text(14, 4), "You", "Good. We left the trailhead at two.", Delivery.Delivered, Mine: true),
    new(Clock.Text(14, 11), "Ana", "Fuel stop first or straight to camp?"),
    new(Clock.Text(14, 12), "You", "Straight to camp, I have two full cans.", Delivery.Delivered, Mine: true),
    new(Clock.Text(14, 26), "Ana", "Marko is stuck in the wash below the ridge. Not bad, just needs a pull."),
    new(Clock.Text(14, 27), "You", "On my way to him.", Delivery.WillRetry, Mine: true),
    new(Clock.Text(14, 28), "You", "Bring the spare tow strap", Delivery.Queued, Mine: true),
], "See you at the ridge", "20/86");
var crew = new MessagesPage(conversations, 0, "Ridge Crew", "Ana, Ivana, Marko and you",
[
    new(Clock.Text(13, 40), "Ivana", "Everyone past the water tower?"),
    new(Clock.Text(13, 41), "Marko", "Yes, taking the left fork."),
    new(Clock.Text(13, 44), "You", "Two minutes behind you.", Delivery.Delivered, Mine: true),
    new(Clock.Text(14, 20), "Ana", "Dust storm coming over the flats. Close your windows."),
    new(Clock.Text(14, 21), "You", "Thanks, stopping here until it passes.", Delivery.Delivered, Mine: true),
    new(Clock.Text(14, 31), "Ivana", "Anyone see the turn for the upper trail?"),
    new(Clock.Text(14, 32), "Marko", "Creek crossing is washed out, take the upper trail after the red gate."),
], "", "0/80", Group: true);
var contacts = new ContactsPage(
[
    new("Ana", "69WH RE80 A9Z4 EB8Q", "Open", Clock.Text(14, 28)),
    new("Ivana", "D1G4 BBCD 2KR0 YEWX", "None", "Fri"),
    new("Luka", "7QMT 04VN HX3S P9CE", "Open", "Sat"),
    new("Marko", "YDQ4 K0JW 8FJ8 HKBS", "Open", Clock.Text(13, 5)),
], 3);
double[] battery = [.. Enumerable.Range(0, 40).Select(i => 1 - i * 0.0045)];
double[] sky = [.. Enumerable.Range(0, 40).Select(i => 0.55 + 0.25 * Math.Sin(i / 4.0) + (i % 7 == 0 ? 0.12 : 0))];
double[] sent = [.. Enumerable.Range(0, 40).Select(i => i is > 4 and < 9 ? 0.4 : i is > 20 and < 24 ? 0.7 : i > 35 ? 1 : 0.02)];
var device = new DevicePage(
[
    new("Battery", "82 %", "3.98 V · on battery", battery),
    new("GPS", "9 satellites", "Position is current", sky),
    new("Radio", "Ready", "US915"),
    new("Bluetooth", "Connected", "for 3 h 12 min"),
    new("Running for", "2 days 4 h", "since the last restart"),
    new("Messages today", "24", "11 sent · 13 received", sent),
    new("Firmware", "1.0.0", "Heltec V4.3"),
    new("Works together", "Yes", "App and device match"),
], [new("Chats", "3 of 8", [0.375]), new("Groups", "2 of 4", [0.5])], "Nina", "US915", "4TZ8 M1KC RW6E 0XHD",
[
    new(Clock.Text(14, 28), "Ana", "", Delivery.Queued),
    new(Clock.Text(14, 27), "Ana", "", Delivery.WillRetry),
    new(Clock.Text(14, 21), "Ridge Crew", "9 s", Delivery.Delivered),
    new(Clock.Text(14, 12), "Ana", "3 s", Delivery.Delivered),
    new(Clock.Text(14, 4), "Ana", "4 s", Delivery.Delivered),
    new(Clock.Text(13, 44), "Ridge Crew", "12 s", Delivery.Delivered),
]);
var setup = new SetupPage([new("K7M2QX", "very close"), new("R4DW9H", "further away")], "K7M2QX", "482 913");
var join = new JoinGroupDialog("MESHTRAIL-INVITE-1:q83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEjRWeJq83vEj…",
    "Cabin Weekend", "This group prefers shared locations. This app can't share yours yet, so you join without it.");

ShellModel Shell(object page, object? dialog = null) => new(page, "Nina", "Connected", true, $"Last message {Clock.Text(14, 32)}", dialog);
(string Name, ShellModel Model)[] pictures =
[
    ("1-set-up", new ShellModel(setup)), ("2-chat", Shell(ana)), ("3-group", Shell(crew)), ("4-start-a-chat", Shell(ana, new YourCodeDialog("482 913"))),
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
        using var frame = window.CaptureRenderedFrame() ?? throw new InvalidOperationException("No picture.");
        frame.Save(Path.Combine(folder, $"{name}-{look.Key.ToString()!.ToLowerInvariant()}.png"), PngBitmapEncoderOptions.Default);
        window.Close();
    }
}
Console.WriteLine($"{pictures.Length * 2} pictures in {folder}");
