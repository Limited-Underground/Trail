using System.Buffers;
using System.Text;

namespace MeshTrail.Core.Protocol;

public enum PowerSource : byte { Unknown, BatteryOnly, External, Charging, Fault }
public enum GnssFix : byte { Unknown, Unavailable, Searching, Fix, Stale, Invalid }
public enum ResetReason : byte { Unknown, PowerOn, External, Software, Panic, Watchdog, DeepSleep, Brownout, Other }

/// <summary>The last radio packet the board received.</summary>
public sealed record LastPacket(int SignalDbm, int NoiseQuarterDb, uint FrequencyHz, TimeSpan Age);

/// <summary>Counted since the board started its radio. Each wraps at 2^32, and some overlap (docs in device_parameters).</summary>
public sealed record RadioCounters(uint SendAttempts, uint Sent, uint Received, uint ReceiveErrors, uint ReceivedDropped,
    uint SendRefused, uint NotSentBusy, uint NotSentDropped);

public sealed record FreeMemory(uint Now, uint Lowest);

public sealed record StorageUse(uint Used, uint Total);

/// <summary>Battery, GPS and firmware details (OTDP), read as two pages of one snapshot. Null: the board has no value.</summary>
public sealed record DeviceParameters(uint Sequence, ushort? BatteryMillivolts, byte? BatteryPercent, PowerSource? Source,
    GnssFix? Gnss, byte? Satellites, string? FirmwareVersion, uint? FirmwareGeneration, TimeSpan Uptime)
{
    public LastPacket? Packet { get; private init; }
    public RadioCounters? Radio { get; private init; }
    /// <summary>Waits for a clear channel.</summary>
    public uint? ChannelWaits { get; private init; }
    public ResetReason? LastRestart { get; private init; }
    public FreeMemory? Memory { get; private init; }
    public uint? MainStackFree { get; private init; }
    public uint? BluetoothStackFree { get; private init; }
    public StorageUse? Storage { get; private init; }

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
        if (b[44] > (byte)PowerSource.Fault || b[108] > (byte)GnssFix.Invalid || b[116] > (byte)ResetReason.Other) return null;
        byte satellites = b[109], known = b[110];
        if (known > 1 || satellites > 99 || known == 0 && satellites != 0) return null;

        int signal = (short)Wire.U16(b, 52), noise = (short)Wire.U16(b, 54);
        var frequency = Wire.U32(b, 56);
        if (Present(2) && (signal is < -200 or > 0 || noise is < -128 or > 127 || frequency is < 100_000_000 or > 1_000_000_000)) return null;
        uint memory = Wire.U32(b, 124), lowest = Wire.U32(b, 128), mainStack = Wire.U32(b, 136), bluetoothStack = Wire.U32(b, 144);
        if (memory > 64 * 1024 * 1024 || lowest > memory || mainStack > 1024 * 1024 || bluetoothStack > 1024 * 1024) return null;
        uint used = Wire.U32(b, 152), free = Wire.U32(b, 156), total = Wire.U32(b, 160);
        if (Present(10) && (total is < 1 or > 1_000_000 || (ulong)used + free != total)) return null;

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
            version, generation, TimeSpan.FromMilliseconds((long)Math.Min(uptime + age, (ulong)(long.MaxValue / TimeSpan.TicksPerMillisecond))))
        {
            // An age at the 32-bit limit means at least that old.
            Packet = Present(2) ? new(signal, noise, frequency, TimeSpan.FromMilliseconds(Math.Min((ulong)Wire.U32(b, 48) + age, uint.MaxValue))) : null,
            Radio = Present(3) ? new(Wire.U32(b, 64), Wire.U32(b, 68), Wire.U32(b, 72), Wire.U32(b, 76), Wire.U32(b, 80),
                Wire.U32(b, 84), Wire.U32(b, 88), Wire.U32(b, 92)) : null,
            ChannelWaits = Present(4) ? Wire.U32(b, 100) : null,
            LastRestart = Present(6) ? (ResetReason)b[116] : null,
            Memory = Present(7) ? new(memory, lowest) : null,
            MainStackFree = Present(8) ? mainStack : null,
            BluetoothStackFree = Present(9) ? bluetoothStack : null,
            Storage = Present(10) ? new(used, total) : null,
        };

        bool Present(int part) => (mask & 1u << part) != 0;
    }
}
