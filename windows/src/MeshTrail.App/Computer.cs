using MeshTrail.Core.Connection;
using MeshTrail.Platform;

namespace MeshTrail.App;

/// <summary>What the app needs from this computer. The tests use a made-up one, so they touch no Bluetooth.</summary>
public interface IComputer
{
    /// <summary>Calls back on any thread until cancelled.</summary>
    Task ScanAsync(Action<FoundBoard> found, CancellationToken cancel);
    Task PairAsync(BoardAddress address, Func<Task<string?>> askDigits, CancellationToken cancel);
    Task UnpairAsync(BoardAddress address, CancellationToken cancel);
    OpenLink LinkTo(BoardAddress address);
    SavedBoards Boards { get; }
    SavedChats Chats { get; }
    /// <summary>How the window looks. This and the next two are kept for the next start.</summary>
    bool Light { get; set; }
    bool Bubbles { get; set; }
    /// <summary>An urgent message goes when its button is pressed twice; else the button is held.</summary>
    bool PressTwice { get; set; }
    /// <summary>The text size of the Windows settings, from 1 to 2.25.</summary>
    double TextSize { get; }
}

public sealed class WindowsComputer(string folder) : IComputer
{
    private readonly string look = Path.Combine(folder, "look.txt");
    private string[]? chosen;

    public static string DefaultFolder => Path.GetDirectoryName(SavedBoards.DefaultPath)!;

    public Task ScanAsync(Action<FoundBoard> found, CancellationToken cancel) => WindowsBoardScanner.ScanAsync(found, cancel);
    public Task PairAsync(BoardAddress address, Func<Task<string?>> askDigits, CancellationToken cancel) =>
        WindowsBoardPairing.PairAsync(address, askDigits, cancel);
    public Task UnpairAsync(BoardAddress address, CancellationToken cancel) => WindowsBoardPairing.ForgetAsync(address, cancel);
    public OpenLink LinkTo(BoardAddress address) => (onFrame, onLost) => new WindowsBoardLink(address, onFrame, onLost);
    public SavedBoards Boards { get; } = new(Path.Combine(folder, "boards.dat"));
    public SavedChats Chats { get; } = new(Path.Combine(folder, "chats.dat"));

    public bool Light
    {
        get => Look.Contains("light");
        set => Keep(value, Bubbles, PressTwice);
    }

    public bool Bubbles
    {
        get => Look.Contains("bubbles");
        set => Keep(Light, value, PressTwice);
    }

    public bool PressTwice
    {
        get => Look.Contains("twice");
        set => Keep(Light, Bubbles, value);
    }

    public double TextSize => new Windows.UI.ViewManagement.UISettings().TextScaleFactor;

    /// <summary>Words, such as "dark terminal hold". An older file has fewer, and then the first choice counts.</summary>
    private string[] Look => chosen ??= File.Exists(look) ? File.ReadAllText(look).Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries) : [];

    private void Keep(bool light, bool bubbles, bool twice)
    {
        chosen = [light ? "light" : "dark", bubbles ? "bubbles" : "terminal", twice ? "twice" : "hold"];
        Directory.CreateDirectory(folder);
        File.WriteAllText(look, string.Join(' ', chosen));
    }
}

/// <summary>Names of steps, counts and results for support, never a name, code, address or text. The last megabyte or two.</summary>
public sealed class FileLog(string folder) : ISessionLog
{
    private const long Limit = 1_000_000;
    private readonly Lock gate = new();
    private readonly string path = Path.Combine(folder, "log.txt");

    public void Write(string step, string detail = "")
    {
        lock (gate)
        {
            try
            {
                Directory.CreateDirectory(folder);
                if (File.Exists(path) && new FileInfo(path).Length > Limit) File.Move(path, path + ".old", overwrite: true);
                File.AppendAllText(path, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} {step} {detail}\n");
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                // The app works without its log.
            }
        }
    }
}
