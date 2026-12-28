namespace MeshTrail.Core.Protocol;

/// <summary>What a settings record is: the two requests, then the board's answers.</summary>
public enum SettingKind : byte { Read = 1, Write = 2, Current = 0x81, Applied = 0x82, Rejected = 0x83, Uncertain = 0x84 }

/// <summary>The board's own name (OTNC): "Your name", up to 32 characters.</summary>
public sealed record DeviceName(SettingKind Kind, ulong Revision = 0, string Name = "", byte Reason = 0)
{
    private bool Valid
    {
        get
        {
            var named = Wire.NameValid(Name, 32, 96);
            var empty = Name.Length == 0;
            return Kind switch
            {
                SettingKind.Read => Reason == 0 && empty && Revision == 0,
                SettingKind.Write => Reason == 0 && named && Revision != ulong.MaxValue,
                SettingKind.Current => Reason == 0 && (empty ? Revision == 0 : named && Revision > 0),
                SettingKind.Applied => Reason == 0 && named && Revision > 0,
                SettingKind.Rejected => Reason is >= 1 and <= 5 && empty && Revision == 0,
                SettingKind.Uncertain => Reason == 4 && empty && Revision == 0,
                _ => false,
            };
        }
    }

    public byte[]? Encode()
    {
        if (!Valid) return null;
        var name = Wire.Bytes(Name)!;
        var b = Wire.Record("OTNC"u8, 16 + name.Length);
        b[4] = 1;
        b[5] = (byte)Kind;
        b[6] = Reason;
        b[7] = (byte)name.Length;
        Wire.Put64(b, 8, Revision);
        name.CopyTo(b, 16);
        return b;
    }

    public static DeviceName? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length is < 16 or > 112 || !b.StartsWith("OTNC"u8) || b[4] != 1 || b.Length != 16 + b[7] ||
            Wire.Text(b[16..]) is not { } name)
            return null;
        var p = new DeviceName((SettingKind)b[5], Wire.U64(b, 8), name, b[6]);
        return p.Valid ? p : null;
    }
}

/// <summary>The name people nearby see (OTPC), up to 40 characters.</summary>
public sealed record PublicProfile(SettingKind Kind, ulong Revision = 0, string Name = "", bool Visible = false, byte Reason = 0)
{
    private bool Valid
    {
        get
        {
            var named = Wire.NameValid(Name, 40, 96);
            var empty = Name.Length == 0;
            return Kind switch
            {
                SettingKind.Read => Reason == 0 && empty && Revision == 0 && !Visible,
                SettingKind.Write => Reason == 0 && named && Revision != ulong.MaxValue,
                SettingKind.Current => Reason == 0 && (empty ? Revision == 0 && Visible : named && Revision > 0),
                SettingKind.Applied => Reason == 0 && named && Revision > 0,
                SettingKind.Rejected => Reason is >= 1 and <= 5 && empty && Revision == 0 && !Visible,
                SettingKind.Uncertain => Reason == 4 && empty && Revision == 0 && !Visible,
                _ => false,
            };
        }
    }

    public byte[]? Encode()
    {
        if (!Valid) return null;
        var name = Wire.Bytes(Name)!;
        var b = Wire.Record("OTPC"u8, 20 + name.Length);
        b[4] = 1;
        b[5] = (byte)Kind;
        b[6] = Reason;
        b[7] = (byte)name.Length;
        Wire.Put64(b, 8, Revision);
        b[16] = Visible ? (byte)1 : (byte)0;
        name.CopyTo(b, 20);
        return b;
    }

    public static PublicProfile? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length is < 20 or > 116 || !b.StartsWith("OTPC"u8) || b[4] != 1 || b[7] != b.Length - 20 || b[16] > 1 ||
            !Wire.Zero(b[17..20]) || Wire.Text(b[20..]) is not { } name)
            return null;
        var p = new PublicProfile((SettingKind)b[5], Wire.U64(b, 8), name, b[16] == 1, b[6]);
        return p.Valid ? p : null;
    }
}

/// <summary>The saved radio region (OTRC). Selection 0: none saved, and the board holds its transmitter.</summary>
public sealed record RadioRegion(SettingKind Kind, ulong Revision = 0, ushort Selection = 0, byte Status = 0)
{
    /// <summary>V1 is US915 only.</summary>
    public const ushort Us915 = 1;

    private static readonly string[] Labels =
        ["US915", "EU868", "AU915", "EU433", "CN470", "AS923-1", "AS923-2", "AS923-3", "AS923-4", "KR920", "IN865", "RU864"];

    public string? Label => Selection >= 1 && Selection <= Labels.Length ? Labels[Selection - 1] : null;

    private bool Valid => Kind switch
    {
        SettingKind.Read => Status == 0 && Revision == 0 && Selection == 0,
        SettingKind.Write => Status == 0 && Selection != 0,
        SettingKind.Current => Status == 0 && Revision == 0 == (Selection == 0),
        SettingKind.Applied => Status == 0 && Revision != 0 && Selection != 0,
        SettingKind.Rejected => Status is >= 1 and <= 4 && Revision == 0 && Selection == 0,
        SettingKind.Uncertain => Status == 5 && Revision == 0 && Selection == 0,
        _ => false,
    };

    public byte[]? Encode()
    {
        if (!Valid) return null;
        var b = Wire.Record("OTRC"u8, 24);
        b[4] = 1;
        b[5] = (byte)Kind;
        b[6] = Status;
        Wire.Put64(b, 8, Revision);
        Wire.Put16(b, 16, Selection);
        return b;
    }

    public static RadioRegion? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length != 24 || !b.StartsWith("OTRC"u8) || b[4] != 1 || b[7] != 0 || !Wire.Zero(b[18..])) return null;
        var p = new RadioRegion((SettingKind)b[5], Wire.U64(b, 8), Wire.U16(b, 16), b[6]);
        return p.Valid ? p : null;
    }
}

/// <summary>The board screen's clock (OTTC): 1 ask, 2 challenge, 3 local second of the day, 4 result (code 0: set).</summary>
public sealed record DisplayTime(byte Kind, ulong Challenge = 0, uint LocalSecond = 0, byte Format = 0, byte Code = 0)
{
    public const byte Hours12 = 1;
    public const byte Hours24 = 2;

    private bool Valid => Code <= 8 && Kind switch
    {
        1 => Code == 0 && Format == 0 && Challenge == 0 && LocalSecond == 0,
        2 => Code == 0 && Format == 0 && Challenge != 0 && LocalSecond == 0,
        3 => Code == 0 && (Format is Hours12 or Hours24) && Challenge != 0 && LocalSecond < 86400,
        4 => Format == 0 && LocalSecond == 0 && (Code != 0 || Challenge != 0),
        _ => false,
    };

    public byte[]? Encode()
    {
        if (!Valid) return null;
        var b = Wire.Record("OTTC"u8, 24);
        b[4] = 1;
        b[5] = Kind;
        b[6] = Code;
        b[7] = Format;
        Wire.Put64(b, 8, Challenge);
        Wire.Put32(b, 16, LocalSecond);
        return b;
    }

    public static DisplayTime? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length != 24 || !b.StartsWith("OTTC"u8) || b[4] != 1 || !Wire.Zero(b[20..])) return null;
        var t = new DisplayTime(b[5], Wire.U64(b, 8), Wire.U32(b, 16), b[7], b[6]);
        return t.Valid ? t : null;
    }
}
