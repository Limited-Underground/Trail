using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Chats;

/// <summary>One of the person's own quick messages. A record, so a saved file can say more about each one later.</summary>
public sealed record QuickMessage(string Text);

/// <summary>Messages that go with one click, with the Android app's words and rules (V1QuickMessages.kt), but none that is too long to send.</summary>
public static class QuickMessages
{
    public const int MostOwn = 12;
    /// <summary>What a group message can hold; a private one can hold a little more.</summary>
    public const int MostBytes = GroupCommand.TextBytes;

    /// <summary>In the order they are shown. "Need assistance" has its own place before them.</summary>
    public static IReadOnlyList<string> BuiltIn { get; } =
        ["I'm OK", "Stopping here", "On my way", "Please check in", "Anyone online?", "Available to help"];

    public static IReadOnlyList<string> All(IReadOnlyList<QuickMessage> own) => [.. BuiltIn, .. own.Select(m => m.Text)];

    /// <summary>The list with one more at its end; null when this text can't be added.</summary>
    public static List<QuickMessage>? Add(IReadOnlyList<QuickMessage> own, string text) =>
        own.Count < MostOwn && Usable(own, text, -1) is { } said ? [.. own, new(said)] : null;

    /// <summary>The list with this one changed in its place; null when it is gone or can't have this text.</summary>
    public static List<QuickMessage>? Edit(IReadOnlyList<QuickMessage> own, string old, string text)
    {
        var at = At(own, old);
        return at >= 0 && Usable(own, text, at) is { } said ? [.. own.Select((m, i) => i == at ? m with { Text = said } : m)] : null;
    }

    public static List<QuickMessage> Move(IReadOnlyList<QuickMessage> own, string text, int by)
    {
        List<QuickMessage> moved = [.. own];
        var (from, to) = (At(own, text), At(own, text) + by);
        if (from < 0 || to < 0 || to >= own.Count) return moved;
        moved.RemoveAt(from);
        moved.Insert(to, own[from]);
        return moved;
    }

    public static List<QuickMessage> Remove(IReadOnlyList<QuickMessage> own, string text) => [.. own.Where(m => m.Text != text)];

    private static int At(IReadOnlyList<QuickMessage> own, string text) => own.ToList().FindIndex(m => m.Text == text);

    private static string? Usable(IReadOnlyList<QuickMessage> own, string text, int besides)
    {
        var said = text.Trim();
        return GroupClient.Refusal(said) is null && !said.Any(char.IsControl) && !Urgent.Is(said) && !BuiltIn.Contains(said) &&
            !own.Where((m, i) => i != besides && m.Text == said).Any() ? said : null;
    }
}
