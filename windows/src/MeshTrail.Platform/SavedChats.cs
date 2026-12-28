using System.Text.Json;
using MeshTrail.Core.Chats;

namespace MeshTrail.Platform;

/// <summary>The private chats and contacts on this computer, encrypted by Windows for the signed-in user.</summary>
public sealed class SavedChats(string path)
{
    private readonly ProtectedFile file = new(path, "MeshTrail saved chats 1", "Your saved messages and contacts can't be read on this computer.");
    private byte[] last = [];

    public ChatBook Load()
    {
        var book = file.Read<ChatBook>() ?? new ChatBook();
        last = JsonSerializer.SerializeToUtf8Bytes(book);
        return book;
    }

    /// <summary>Writes only when something changed.</summary>
    public void Save(ChatBook book)
    {
        var now = JsonSerializer.SerializeToUtf8Bytes(book);
        if (now.AsSpan().SequenceEqual(last)) return;
        file.Write(now);
        last = now;
    }

    public void SetAside() => file.SetAside();
}
