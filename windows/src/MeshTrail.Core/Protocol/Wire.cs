using System.Buffers.Binary;
using System.Text;

namespace MeshTrail.Core.Protocol;

/// <summary>Little-endian reads and strict text, shared by the codecs.</summary>
internal static class Wire
{
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    public static ushort U16(ReadOnlySpan<byte> b, int at) => BinaryPrimitives.ReadUInt16LittleEndian(b[at..]);
    public static uint U32(ReadOnlySpan<byte> b, int at) => BinaryPrimitives.ReadUInt32LittleEndian(b[at..]);
    public static ulong U64(ReadOnlySpan<byte> b, int at) => BinaryPrimitives.ReadUInt64LittleEndian(b[at..]);
    public static void Put16(Span<byte> b, int at, ushort v) => BinaryPrimitives.WriteUInt16LittleEndian(b[at..], v);
    public static void Put32(Span<byte> b, int at, uint v) => BinaryPrimitives.WriteUInt32LittleEndian(b[at..], v);
    public static void Put64(Span<byte> b, int at, ulong v) => BinaryPrimitives.WriteUInt64LittleEndian(b[at..], v);

    public static bool Zero(ReadOnlySpan<byte> b) => b.IndexOfAnyExcept((byte)0) < 0;

    public static byte[] Record(ReadOnlySpan<byte> magic, int length)
    {
        var b = new byte[length];
        magic.CopyTo(b);
        return b;
    }

    /// <summary>The text, or null when the bytes are not valid UTF-8.</summary>
    public static string? Text(ReadOnlySpan<byte> b)
    {
        try
        {
            return StrictUtf8.GetString(b);
        }
        catch (DecoderFallbackException)
        {
            return null;
        }
    }

    /// <summary>The bytes, or null when the text holds half a surrogate pair.</summary>
    public static byte[]? Bytes(string text)
    {
        try
        {
            return StrictUtf8.GetBytes(text);
        }
        catch (EncoderFallbackException)
        {
            return null;
        }
    }

    /// <summary>The app's rule for names: no space at either end, no control characters, limits in UTF-16 units and bytes.</summary>
    public static bool NameValid(string name, int maxUnits, int maxBytes) =>
        name.Length >= 1 && name.Length <= maxUnits && name[0] != ' ' && name[^1] != ' ' &&
        !name.Any(char.IsControl) && Bytes(name) is { } bytes && bytes.Length <= maxBytes;
}
