namespace MeshTrail.Core.Protocol;

/// <summary>Frame kinds of the companion link: the first group in profile 0, the rest in configuration profile 5.</summary>
public static class FrameKind
{
    public const byte SnapshotRequest = 0x01;
    public const byte ActionRequest = 0x02;
    public const byte ClaimStart = 0x03;
    public const byte Snapshot = 0x81;
    public const byte ActionResult = 0x82;
    public const byte Event = 0x83;
    public const byte ClaimStatus = 0x84;
    public const byte ClaimResult = 0x85;

    public const byte NameRequest = 0x04;
    public const byte NameResponse = 0x86;
    public const byte TimeRequest = 0x05;
    public const byte TimeResponse = 0x87;
    public const byte RegionRequest = 0x06;
    public const byte RegionResponse = 0x88;
    public const byte ProfileRequest = 0x08;
    public const byte ProfileResponse = 0x8a;
    public const byte ParametersRequest = 0x09;
    public const byte ParametersResponse = 0x8b;
    public const byte LocationRequest = 0x0a;
    public const byte LocationResponse = 0x8c;
    public const byte GroupRequest = 0x0b;
    public const byte GroupResponse = 0x8f;
    public const byte DirectRequest = 0x0c;
    public const byte DirectResponse = 0x90;
    public const byte CompatibilityRequest = 0x0d;
    public const byte CompatibilityResponse = 0x91;

    internal static bool InProfileZero(byte kind) => kind is >= 0x01 and <= 0x03 or >= 0x81 and <= 0x85;

    /// <summary>The one reply kind accepted for a request.</summary>
    internal static byte ReplyTo(byte request) => request switch
    {
        SnapshotRequest => Snapshot,
        ActionRequest => ActionResult,
        NameRequest => NameResponse,
        TimeRequest => TimeResponse,
        RegionRequest => RegionResponse,
        ProfileRequest => ProfileResponse,
        ParametersRequest => ParametersResponse,
        LocationRequest => LocationResponse,
        GroupRequest => GroupResponse,
        DirectRequest => DirectResponse,
        CompatibilityRequest => CompatibilityResponse,
        _ => throw new ArgumentOutOfRangeException(nameof(request)),
    };
}

/// <summary>One OTC0 frame. ToString shows no payload: it can hold codes, names or positions.</summary>
public sealed class Fragment(byte kind, uint sessionNonce, uint exchangeId, byte[] payload,
    byte minor = 0, byte index = 0, byte count = 1)
{
    public const int HeaderBytes = 20;
    public const int MaxPayloadBytes = 128;
    public const int MaxCount = 16;

    public byte Kind { get; } = kind;
    public uint SessionNonce { get; } = sessionNonce;
    public uint ExchangeId { get; } = exchangeId;
    public byte[] Payload { get; } = payload;
    public byte Minor { get; } = minor;
    public byte Index { get; } = index;
    public byte Count { get; } = count;

    private bool Valid => SessionNonce != 0 && ExchangeId != 0 && Count is >= 1 and <= MaxCount && Index < Count &&
        Payload.Length <= MaxPayloadBytes && (Minor == 0 ? FrameKind.InProfileZero(Kind) : Index == 0 && Count == 1);

    public byte[]? Encode()
    {
        if (!Valid) return null;
        var b = Wire.Record("OTC0"u8, HeaderBytes + Payload.Length);
        b[5] = Minor;
        b[6] = Kind;
        Wire.Put32(b, 8, SessionNonce);
        Wire.Put32(b, 12, ExchangeId);
        b[16] = Index;
        b[17] = Count;
        Wire.Put16(b, 18, (ushort)Payload.Length);
        Payload.CopyTo(b, HeaderBytes);
        return b;
    }

    /// <summary>The envelope only; each payload is checked by its own codec.</summary>
    public static Fragment? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length is < HeaderBytes or > HeaderBytes + MaxPayloadBytes || !b.StartsWith("OTC0"u8) || b[4] != 0 ||
            b[7] != 0 || Wire.U16(b, 18) != b.Length - HeaderBytes)
            return null;
        var f = new Fragment(b[6], Wire.U32(b, 8), Wire.U32(b, 12), b[HeaderBytes..].ToArray(), b[5], b[16], b[17]);
        return f.Valid ? f : null;
    }

    public override string ToString() =>
        $"Fragment(kind=0x{Kind:x2}, profile={Minor}, exchange={ExchangeId}, bytes={Payload.Length})";
}
