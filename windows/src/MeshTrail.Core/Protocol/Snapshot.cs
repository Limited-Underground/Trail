namespace MeshTrail.Core.Protocol;

public enum RadioState : byte { Unknown, Unavailable, Ready, Degraded, Fault }
public enum GnssState : byte { Unknown, Unavailable, Searching, Current, Stale, Fault }
public enum PowerState : byte { Unknown, External, Normal, Low, Critical, Fault }
public enum SharingState : byte { Stopped, WaitingForFix, Active, Deferred, Fault }

/// <summary>The board's short status (OTN0).</summary>
public sealed record StatusSnapshot(uint Revision, RadioState Radio, GnssState Gnss, PowerState Power,
    SharingState Sharing, ushort QueuedActions, ulong PendingAlert)
{
    public static byte[] EncodeRequest() => Wire.Record("OTX0"u8, 8);

    public static StatusSnapshot? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length != 32 || !b.StartsWith("OTN0"u8) || b[4] != 0 || b[5] != 0 || !Wire.Zero(b[24..]) ||
            b[6] > (byte)RadioState.Fault || b[7] > (byte)GnssState.Fault || b[8] > (byte)PowerState.Fault ||
            b[9] > (byte)SharingState.Fault || Wire.U32(b, 12) == 0)
            return null;
        return new StatusSnapshot(Wire.U32(b, 12), (RadioState)b[6], (GnssState)b[7], (PowerState)b[8], (SharingState)b[9],
            Wire.U16(b, 10), Wire.U64(b, 16));
    }
}
