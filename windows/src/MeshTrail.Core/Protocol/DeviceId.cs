using System.Security.Cryptography;

namespace MeshTrail.Core.Protocol;

/// <summary>The Device ID a person sees for a board: 16 characters in groups of four, made from its public key.</summary>
public static class DeviceId
{
    private const string Crockford = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

    public static string? Of(ReadOnlySpan<byte> publicKey)
    {
        if (publicKey.Length != 32 || Wire.Zero(publicKey)) return null;
        var digest = SHA256.HashData([.. "MeshTrail device ID v1"u8, .. publicKey]);
        var bits = new System.Numerics.BigInteger(digest.AsSpan(0, 10), isUnsigned: true, isBigEndian: true);
        return string.Join(' ', Enumerable.Range(0, 4).Select(group =>
            new string([.. Enumerable.Range(0, 4).Select(i => Crockford[(int)(bits >> 75 - 5 * (group * 4 + i) & 31)])])));
    }
}
