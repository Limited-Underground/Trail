using System.Buffers;
using System.Text;

namespace MeshTrail.Core.Protocol;

public enum PowerSource : byte { Unknown, BatteryOnly, External, Charging, Fault }
public enum GnssFix : byte { Unknown, Unavailable, Searching, Fix, Stale, Invalid }

/// <summary>Battery, GPS and firmware details (OTDP), read as two pages of one snapshot. Null: the board has no value.</summary>
public sealed record DeviceParameters(uint Sequence, ushort? BatteryMillivolts, byte? BatteryPercent, PowerSource? Source,
    GnssFix? Gnss, byte? Satellites, string? FirmwareVersion, uint? FirmwareGeneration, TimeSpan Uptime)
{
    public const int RecordBytes = 212;
    public const int FirstPageBytes = 120;

    // Where each of the twelve measured parts starts; the last number is the record's end.
    private static readonly int[] Starts = [32, 40, 48, 60, 96, 104, 112, 120, 132, 140, 148, 164, RecordBytes];
    private static readonly int[] Reserved = [5, 28, 29, 30, 31, 39, 45, 46, 47, 111, 117, 118, 119, 173, 174, 175];
    private static readonly SearchValues<byte> VersionBytes =
        SearchValues.Create("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-+"u8);

    public static byte[] EncodeFirstPageRequest()
    {
        var b = Wire.Record("OTDQ"u8, 8);
        b[4] = 1;
        return b;
    }

    /// <summary>The second page names the exchange of the first, so both come from one snapshot.</summary>
    public static byte[] EncodeSecondPageRequest(uint firstExchange)
    {
        var b = Wire.Record("OTDQ"u8, 12);
        b[4] = b[5] = 1;
        Wire.Put32(b, 8, firstExchange);
        return b;
    }

    public static byte[]? Page(ReadOnlySpan<byte> b, int page)
    {
        var size = page == 0 ? FirstPageBytes : RecordBytes - FirstPageBytes;
        return b.Length == 8 + size && b.StartsWith("OTDR"u8) && b[4] == 1 && b[5] == page && b[6] == 0 && b[7] == 0
            ? b[8..].ToArray() : null;
    }

    public static DeviceParameters? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length != RecordBytes || !b.StartsWith("OTDP"u8) || b[4] != 1 || Wire.U16(b, 6) != RecordBytes) return null;
        foreach (var at in Reserved)
            if (b[at] != 0) return null;
        uint sequence = Wire.U32(b, 8), age = Wire.U32(b, 12), mask = Wire.U32(b, 24);
        var uptime = Wire.U64(b, 16);
        if (sequence == 0 || mask > 0xfff || uptime > ulong.MaxValue - age) return null;
        for (var part = 0; part < 12; part++)
            if (Present(part) ? Wire.U32(b, Starts[part]) > uptime : !Wire.Zero(b[Starts[part]..Starts[part + 1]]))
                return null;

        var millivolts = Wire.U16(b, 36);
        if (Present(0) && (millivolts is < 2800 or > 4400 || b[38] > 100)) return null;
        if (b[44] > (byte)PowerSource.Fault || b[108] > (byte)GnssFix.Invalid || b[116] > 8) return null;
        byte satellites = b[109], known = b[110];
        if (known > 1 || satellites > 99 || known == 0 && satellites != 0) return null;

        string? version = null;
        uint? generation = null;
        if (Present(11))
        {
            generation = Wire.U32(b, 168);
            int length = b[172];
            var partition = Wire.U32(b, 176);
            if (generation >= 1_000_000_000 || length is < 1 or > 32) return null;
            if (partition != 0 && (partition is < 0x10000 or > 0xff0000 || partition % 0x10000 != 0)) return null;
            var token = b.Slice(180, length);
            if (token.ContainsAnyExcept(VersionBytes) || !Wire.Zero(b[(180 + length)..])) return null;
            version = Encoding.ASCII.GetString(token);
        }
        return new DeviceParameters(sequence,
            Present(0) ? millivolts : null, Present(0) ? b[38] : null, Present(1) ? (PowerSource)b[44] : null,
            Present(5) ? (GnssFix)b[108] : null, Present(5) && known == 1 ? satellites : null,
            version, generation, TimeSpan.FromMilliseconds((long)Math.Min(uptime, (ulong)(long.MaxValue / TimeSpan.TicksPerMillisecond))));

        bool Present(int part) => (mask & 1u << part) != 0;
    }
}
