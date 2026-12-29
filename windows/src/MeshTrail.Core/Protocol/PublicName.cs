using System.Text;

namespace MeshTrail.Core.Protocol;

/// <summary>
/// Which names of other people are taken (MeshTrailPublicName in the Android app, the same rules as the board): no
/// control, invisible or direction-changing character, no space at either end.
/// </summary>
public static class PublicName
{
    private static readonly (int From, int To)[] Hidden =
    [
        (0x00ad, 0x00ad), (0x034f, 0x034f), (0x0600, 0x0605), (0x061c, 0x061c), (0x06dd, 0x06dd), (0x070f, 0x070f),
        (0x0890, 0x0891), (0x08e2, 0x08e2), (0x115f, 0x1160), (0x17b4, 0x17b5), (0x180b, 0x180f), (0x200b, 0x200f),
        (0x202a, 0x202e), (0x2060, 0x206f), (0x3164, 0x3164), (0xfe00, 0xfe0f), (0xfeff, 0xfeff), (0xffa0, 0xffa0),
        (0xfff0, 0xfffb), (0x110bd, 0x110bd), (0x110cd, 0x110cd), (0x13430, 0x1343f), (0x1bca0, 0x1bca3),
        (0x1d173, 0x1d17a), (0xe0000, 0xe0fff),
    ];

    public static bool Valid(string name, int maxBytes) =>
        Wire.Bytes(name) is { Length: > 0 } bytes && bytes.Length <= maxBytes && name[0] != ' ' && name[^1] != ' ' &&
        !name.EnumerateRunes().Any(Forbidden);

    private static bool Forbidden(Rune r)
    {
        var c = r.Value;
        return c is <= 0x1f or >= 0x7f and <= 0x9f or 0x2028 or 0x2029 or >= 0xfdd0 and <= 0xfdef || (c & 0xfffe) == 0xfffe ||
               Hidden.Any(h => c >= h.From && c <= h.To);
    }
}
