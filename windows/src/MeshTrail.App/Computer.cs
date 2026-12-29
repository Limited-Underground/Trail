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
    bool Light { get; set; }
}

public sealed class WindowsComputer(string folder) : IComputer
{
    private readonly string look = Path.Combine(folder, "look.txt");
    private bool? light;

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
        get => light ??= File.Exists(look) && File.ReadAllText(look).Trim() == "light";
        set
        {
            light = value;
            Directory.CreateDirectory(folder);
            File.WriteAllText(look, value ? "light" : "dark");
        }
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
