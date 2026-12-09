package io.github.nbjelanovic.otprotocol

import java.security.MessageDigest

/**
 * D-271 (DESIGN.md "Words"): a board's Device ID, the one ID a person sees for a device. It is the first 10 bytes
 * (80 bits) of SHA-256("MeshTrail device ID v1" || identity key), written as 16 Crockford base32 characters in four
 * groups of four ("7K2Q M4XB 9RTA 3WEH"). It replaces the 12-hex-digit check code. Vectors:
 * tests/fixtures/meshtrail_device_id_v1.tsv.
 */
object MeshTrailDeviceId {
    const val KEY_BYTES = 32
    private const val ID_BYTES = 10
    private const val ALPHABET = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"
    private val domain = "MeshTrail device ID v1".encodeToByteArray()

    /** The grouped Device ID of a 32-byte identity key, or null for a wrong size or an all-zero key. */
    fun of(key: ByteArray): String? {
        if (key.size != KEY_BYTES || key.all { it == 0.toByte() }) return null
        val digest = MessageDigest.getInstance("SHA-256").run { update(domain); update(key); digest() }
        var bits = 0L
        var count = 0
        val out = StringBuilder(19)
        for (i in 0 until ID_BYTES) {
            bits = (bits shl 8) or (digest[i].toLong() and 0xff)
            count += 8
            while (count >= 5) {
                count -= 5
                out.append(ALPHABET[((bits shr count) and 31).toInt()])
            }
        }
        return out.chunked(4).joinToString(" ")
    }
}
