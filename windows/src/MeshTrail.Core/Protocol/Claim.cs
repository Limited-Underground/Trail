namespace MeshTrail.Core.Protocol;

public enum ClaimOutcome : byte { Accepted = 1, Denied = 2, Replaced = 3 }

public enum ClaimReason : byte
{
    None, Unknown, Unsupported, PhysicalPresenceRequired, PhysicalPresenceExpired, OwnerStateConflict, PolicyDenied,
    PersistenceUnavailable, InternalFailure,
}

/// <summary>
/// The claim: a paired computer or phone asks to be the board's controller, on every connection. The correlation
/// ties the result to the status; it is compared here and never shown or logged.
/// </summary>
public static class Claim
{
    public const byte Authorize = 1;
    public const byte Replace = 2;

    public static byte[] EncodeStart(byte purpose = Authorize)
    {
        var b = Wire.Record("OTL0"u8, 8);
        b[6] = purpose;
        return b;
    }

    public sealed class Status(byte purpose, byte[] correlation)
    {
        public byte Purpose { get; } = purpose;
        internal byte[] Correlation { get; } = correlation;
    }

    public sealed class Result(byte purpose, ClaimOutcome outcome, ClaimReason reason, byte[] correlation)
    {
        public byte Purpose { get; } = purpose;
        public ClaimOutcome Outcome { get; } = outcome;
        public ClaimReason Reason { get; } = reason;
        internal byte[] Correlation { get; } = correlation;
        public override string ToString() => $"ClaimResult({Outcome}, {Reason})";
    }

    public static Status? DecodeStatus(ReadOnlySpan<byte> b)
    {
        if (b.Length != 24 || !b.StartsWith("OTP0"u8) || b[4] != 0 || b[5] != 0 || b[6] is not (Authorize or Replace) ||
            b[7] != 1 || Wire.Zero(b[8..]))
            return null;
        return new Status(b[6], b[8..].ToArray());
    }

    public static Result? DecodeResult(ReadOnlySpan<byte> b)
    {
        if (b.Length != 28 || !b.StartsWith("OTF0"u8) || b[4] != 0 || b[5] != 0 || !Wire.Zero(b[9..12]) || Wire.Zero(b[12..]))
            return null;
        byte purpose = b[6], reason = b[8];
        if (reason > (byte)ClaimReason.InternalFailure) return null;
        var consistent = (ClaimOutcome)b[7] switch
        {
            ClaimOutcome.Accepted => purpose == Authorize && reason == 0,
            ClaimOutcome.Denied => purpose is Authorize or Replace && reason != 0,
            ClaimOutcome.Replaced => purpose == Replace && reason == 0,
            _ => false,
        };
        return consistent
            ? new Result(purpose, (ClaimOutcome)b[7], (ClaimReason)reason, b[12..].ToArray())
            : null;
    }
}
