using System.Text.Json;
using MeshTrail.Core.Connection;

namespace MeshTrail.Platform;

public sealed record SavedBoard(ulong Address, bool Random, string Name)
{
    public BoardAddress BoardAddress => new(Address, Random);
    public override string ToString() => $"SavedBoard({Name})";
}

/// <summary>
/// The boards this person has set up on this computer. The file is encrypted by Windows for the signed-in user
/// (DPAPI). The pairing keys are not in it: Windows keeps those.
/// </summary>
public sealed class SavedBoards(string path)
{
    private readonly ProtectedFile file = new(path, "MeshTrail saved boards 1", "The list of saved devices can't be read on this computer.");

    public static string DefaultPath => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Limited Underground", "MeshTrail", "boards.dat");

    /// <summary>Empty when there is no file. A file that can't be read is an error, not an empty list.</summary>
    public IReadOnlyList<SavedBoard> Load() => file.Read<SavedBoard[]>() ?? [];

    public void Save(SavedBoard board) => Write([.. Load().Where(b => b.Address != board.Address), board]);

    public void Forget(BoardAddress address) => Write([.. Load().Where(b => b.Address != address.Value)]);

    /// <summary>Keeps a list that can't be read under another name, so a device can be set up again.</summary>
    public void SetAside() => file.SetAside();

    private void Write(SavedBoard[] boards) => file.Write(JsonSerializer.SerializeToUtf8Bytes(boards));
}
