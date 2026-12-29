namespace MeshTrail.Core.Protocol;

public enum CompatibilityStatus : byte { Ok, AppUpdateNeeded, DeviceUpdateNeeded }

/// <summary>The version check at the start of every session (docs/protocol/COMPATIBILITY.md).</summary>
public sealed record Compatibility(CompatibilityStatus Status, ushort DeviceStep, ushort OldestAppStep, ulong DeviceFeatures)
{
    public const ushort AppStep = 1;
    public const ushort OldestDeviceStep = 1;

    /// <summary>
    /// Only what this app can do, so the board keeps its older ways for the rest: group messages (0), invites (2), leaving (3),
    /// ending and clearing (4), private chats (5), names (7), radio region (8), the blocked list (13), who administers a group (17),
    /// chats by code (20) and an urgent chat text first (22). Location adds its bits in the same change as its code.
    /// </summary>
    public const ulong AppFeatures = 1UL << (int)Feature.GroupMessages | 1UL << (int)Feature.GroupInvite |
        1UL << (int)Feature.GroupLeave | 1UL << (int)Feature.GroupEnd | 1UL << (int)Feature.GroupAdmin | 1UL << (int)Feature.DirectMessages | 1UL << (int)Feature.PublicProfile |
        1UL << (int)Feature.RegionConfiguration | 1UL << (int)Feature.ContactsOnlyAndBlocked | 1UL << (int)Feature.ChatCodeProof |
        1UL << (int)Feature.SendFirst;

    // One per line, with the names and numbers of the registry in COMPATIBILITY.md: the version tracker reads them.
    public enum Feature
    {
        GroupMessages = 0,
        GroupInvite = 2,
        GroupLeave = 3,
        GroupEnd = 4,
        DirectMessages = 5,
        PublicProfile = 7,
        RegionConfiguration = 8,
        ContactsOnlyAndBlocked = 13,
        GroupAdmin = 17,
        ChatCodeProof = 20,
        SendFirst = 22,
    }

    public bool AppTooOld => Status == CompatibilityStatus.AppUpdateNeeded || AppStep < OldestAppStep;
    public bool DeviceTooOld => !AppTooOld && (Status == CompatibilityStatus.DeviceUpdateNeeded || DeviceStep < OldestDeviceStep);
    public bool Has(Feature feature) => (DeviceFeatures & AppFeatures & 1UL << (int)feature) != 0;

    public static byte[] EncodeRequest()
    {
        var b = Wire.Record("OTCV"u8, 20);
        b[4] = 1;
        Wire.Put16(b, 8, AppStep);
        Wire.Put16(b, 10, OldestDeviceStep);
        Wire.Put64(b, 12, AppFeatures);
        return b;
    }

    public static Compatibility? Decode(ReadOnlySpan<byte> b)
    {
        // Bytes 5 to 7 and anything after byte 20 are ignored: a later board may use them.
        if (b.Length is < 21 or > 128 || !b.StartsWith("OTCV"u8) || b[4] != 1 || b[8] > 2) return null;
        return new Compatibility((CompatibilityStatus)b[8], Wire.U16(b, 9), Wire.U16(b, 11), Wire.U64(b, 13));
    }
}
