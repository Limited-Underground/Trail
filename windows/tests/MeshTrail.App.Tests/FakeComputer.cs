using MeshTrail.App;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Tests;
using MeshTrail.Platform;

namespace MeshTrail.App.Tests;

/// <summary>A computer with made-up Bluetooth and one made-up board near it.</summary>
internal sealed class FakeComputer : IComputer, IDisposable
{
    public const string Digits = "482913";
    public static readonly BoardAddress Near = new(0xc0ffee, true);

    private readonly DirectoryInfo folder = Directory.CreateTempSubdirectory("meshtrail-app-");
    public readonly FakeBoard Board = new();
    public List<FoundBoard> InTheAir = [new(Near, true, "K7M2QX", -48), new(new(2, true), true, "R4DW9H", -79)];
    public BoardException? BluetoothProblem;
    public BoardException? UnpairProblem;
    public string? Typed;
    public bool Paired;

    public FakeComputer() => (Boards, Chats) = (new SavedBoards(ListPath), new SavedChats(ChatsPath));

    public string ListPath => Path.Combine(folder.FullName, "boards.dat");
    public string ChatsPath => Path.Combine(folder.FullName, "chats.dat");
    public SavedBoards Boards { get; }
    public SavedChats Chats { get; }
    /// <summary>What another start of the app reads.</summary>
    public ChatBook Kept() => new SavedChats(ChatsPath).Load();
    /// <summary>Nothing more can be written to the chats file.</summary>
    public void Block() => Directory.CreateDirectory(ChatsPath + ".new");
    public void Unblock() => Directory.Delete(ChatsPath + ".new");
    public bool Light { get; set; }
    public bool Bubbles { get; set; }
    public bool PressTwice { get; set; }
    public double TextSize { get; set; } = 1;

    public async Task ScanAsync(Action<FoundBoard> found, CancellationToken cancel)
    {
        while (true)
        {
            if (BluetoothProblem is { } problem) throw problem;
            foreach (var b in InTheAir.ToList()) found(b);
            try { await Task.Delay(5, cancel).ConfigureAwait(false); } catch (OperationCanceledException) { return; }
        }
    }

    public async Task PairAsync(BoardAddress address, Func<Task<string?>> askDigits, CancellationToken cancel)
    {
        Typed = await Task.Run(askDigits, cancel).ConfigureAwait(false);
        if (Typed is null) throw new BoardException(BoardProblem.Pairing, "Pairing was cancelled.");
        if (Typed != Digits) throw new BoardException(BoardProblem.Pairing, "The code didn't match. Restart your device and try again.");
        Paired = true;
    }

    public Task UnpairAsync(BoardAddress address, CancellationToken cancel)
    {
        if (UnpairProblem is { } problem) throw problem;
        Paired = false;
        return Task.CompletedTask;
    }

    public OpenLink LinkTo(BoardAddress address) => Board.Open;

    public void Dispose() => folder.Delete(recursive: true);
}
