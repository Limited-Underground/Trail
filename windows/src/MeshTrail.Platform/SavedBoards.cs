using System.Security.Cryptography;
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
    private static readonly byte[] Purpose = "MeshTrail saved boards 1"u8.ToArray();

    public static string DefaultPath => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Limited Underground", "MeshTrail", "boards.dat");

    /// <summary>Empty when there is no file. A file that can't be read is an error, not an empty list.</summary>
    public IReadOnlyList<SavedBoard> Load()
    {
        if (!File.Exists(path)) return [];
        try
        {
            var plain = ProtectedData.Unprotect(File.ReadAllBytes(path), Purpose, DataProtectionScope.CurrentUser);
            return JsonSerializer.Deserialize<SavedBoard[]>(plain) ?? [];
        }
        catch (Exception e) when (e is CryptographicException or JsonException)
        {
            throw new InvalidDataException("The list of saved devices can't be read on this computer.", e);
        }
    }

    public void Save(SavedBoard board) => Write([.. Load().Where(b => b.Address != board.Address), board]);

    public void Forget(BoardAddress address) => Write([.. Load().Where(b => b.Address != address.Value)]);

    /// <summary>Keeps a list that can't be read under another name, so a device can be set up again.</summary>
    public void SetAside() => File.Move(path, path + ".unreadable", overwrite: true);

    private void Write(SavedBoard[] boards)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var secret = ProtectedData.Protect(JsonSerializer.SerializeToUtf8Bytes(boards), Purpose, DataProtectionScope.CurrentUser);
        var next = path + ".new";
        File.WriteAllBytes(next, secret);
        File.Move(next, path, overwrite: true); // the old list stays whole if the computer stops here
    }
}
