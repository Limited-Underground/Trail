namespace MeshTrail.Core.Protocol;

/// <summary>What the board says before the claim (OTB0 with the claim capability). The nonce never shows in ToString.</summary>
public sealed class AuthorizationInfo
{
    private const byte Capabilities = 0x3f;

    public required uint SessionNonce { get; init; }
    public ushort? DeviceStep { get; init; }
    public ushort? OldestAppStep { get; init; }
    public ulong? DeviceFeatures { get; init; }

    public static AuthorizationInfo? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length is < 20 or > 512 || !b.StartsWith("OTB0"u8)) return null;
        var current = b[4] == 1;
        if (current ? b.Length < 32 : b.Length != 20 || b[4] != 0 || b[5] != 1) return null;
        if (b[18] != 0 || b[19] != 0 || b[6] != 1 || b[7] != Capabilities || b[13] != 1) return null;
        if (Wire.U16(b, 8) is < 28 or > 128 || Wire.U16(b, 10) < ConfigurationInfo.MinimumMtu || b[12] is < 1 or > 16)
            return null;
        var nonce = Wire.U32(b, 14);
        if (nonce == 0) return null;
        return new AuthorizationInfo
        {
            SessionNonce = nonce,
            DeviceStep = current ? Wire.U16(b, 20) : null,
            OldestAppStep = current ? Wire.U16(b, 22) : null,
            DeviceFeatures = current ? Wire.U64(b, 24) : null,
        };
    }

    public override string ToString() => $"AuthorizationInfo(step={DeviceStep}, oldest app step={OldestAppStep})";
}

/// <summary>What the board says after the claim: the configuration profile, always 5 for V1.</summary>
public sealed record ConfigurationInfo(byte Profile, byte Capabilities)
{
    public const byte V1Profile = 5;
    public const int MinimumMtu = 151;

    public static ConfigurationInfo? Decode(ReadOnlySpan<byte> b, byte expected = V1Profile)
    {
        if (b.Length != 16 || !b.StartsWith("OTB0"u8) || b[4] != 0 || b[5] != expected || b[6] != 1 ||
            Wire.U16(b, 8) != 128 || Wire.U16(b, 10) != MinimumMtu || b[12] != 1 || b[13] != 1 || b[14] != 0 || b[15] != 0)
            return null;
        // Profiles 3 and 5 always carry every capability.
        return expected is 3 or V1Profile && b[7] == 0xff ? new ConfigurationInfo(b[5], b[7]) : null;
    }

    public byte[] Encode()
    {
        var b = Wire.Record("OTB0"u8, 16);
        b[5] = Profile;
        b[6] = 1;
        b[7] = Capabilities;
        Wire.Put16(b, 8, 128);
        Wire.Put16(b, 10, MinimumMtu);
        b[12] = b[13] = 1;
        return b;
    }
}
