using System.Security.Cryptography;
using System.Text.Json;

namespace MeshTrail.Platform;

/// <summary>One file that Windows encrypts for the signed-in user (DPAPI).</summary>
/// <param name="purpose">Mixed into the encryption, so one kind of file can't be read as another.</param>
internal sealed class ProtectedFile(string path, string purpose, string unreadable)
{
    private readonly byte[] extra = System.Text.Encoding.UTF8.GetBytes(purpose);

    /// <summary>Null when there is no file. One that can't be read is an error, not an empty answer.</summary>
    public T? Read<T>() where T : class
    {
        if (!File.Exists(path)) return null;
        try
        {
            return JsonSerializer.Deserialize<T>(ProtectedData.Unprotect(File.ReadAllBytes(path), extra, DataProtectionScope.CurrentUser));
        }
        catch (Exception e) when (e is CryptographicException or JsonException)
        {
            throw new InvalidDataException(unreadable, e);
        }
    }

    public void Write(byte[] json)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var next = path + ".new";
        File.WriteAllBytes(next, ProtectedData.Protect(json, extra, DataProtectionScope.CurrentUser));
        File.Move(next, path, overwrite: true); // the old file stays whole if the computer stops here
    }

    /// <summary>Keeps a file that can't be read under another name.</summary>
    public void SetAside()
    {
        var kept = path + ".unreadable";
        for (var i = 2; File.Exists(kept); i++) kept = $"{path}.unreadable-{i}"; // an earlier one is never replaced
        File.Move(path, kept);
    }
}
