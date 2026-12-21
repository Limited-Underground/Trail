package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class CompanionAuthorizationProtocolInfoTest {
    private val vector by lazy {
        checkNotNull(javaClass.classLoader.getResourceAsStream("companion_gatt_authorization_v0_vectors.csv"))
            .bufferedReader().readLines().drop(1).single { it.isNotBlank() }
            .substringAfter(',').decodeHex()
    }

    @Test
    fun exactCppGeneratedVectorRoundTripsWithoutChangingV0Codec() {
        val decoded = CompanionAuthorizationProtocolInfoCodec.decode(vector)
        assertTrue(decoded.isSuccess)
        assertEquals(
            CompanionAuthorizationProtocolInfo(provisionalSessionNonce = 0x11223344),
            decoded.value,
        )
        assertContentEquals(vector, CompanionAuthorizationProtocolInfoCodec.encode(decoded.value!!).value)
        assertEquals(
            CompanionCodecError.MALFORMED,
            CompanionProtocolCodec.decodeProtocolInfo(vector).error,
        )
    }

    @Test
    fun exactCapabilityVersionReservesAndBoundsFailClosed() {
        assertEquals(
            CompanionAuthorizationProtocolInfoError.MALFORMED,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.copyOf(19)).error,
        )
        assertEquals(
            CompanionAuthorizationProtocolInfoError.UNSUPPORTED_VERSION,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.changed(5, 2)).error,
        )
        assertEquals(
            CompanionAuthorizationProtocolInfoError.INVALID_CAPABILITY,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.changed(7, 0x0f)).error,
        )
        assertEquals(
            CompanionAuthorizationProtocolInfoError.RESERVED_BITS_SET,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.changed(18, 1)).error,
        )
        assertEquals(
            CompanionAuthorizationProtocolInfoError.RESERVED_BITS_SET,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.changed(19, 1)).error,
        )
        assertEquals(
            CompanionAuthorizationProtocolInfoError.INVALID_ROLE,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.changed(6, 2)).error,
        )
        assertEquals(
            CompanionAuthorizationProtocolInfoError.INVALID_SESSION_NONCE,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.copyOf().also { bytes ->
                (14..17).forEach { bytes[it] = 0 }
            }).error,
        )
        assertEquals(
            CompanionAuthorizationProtocolInfoError.INVALID_LIMIT,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.changed(13, 2)).error,
        )
        assertEquals(
            CompanionAuthorizationProtocolInfoError.INVALID_LIMIT,
            CompanionAuthorizationProtocolInfoCodec.decode(
                vector.copyOf().also { bytes ->
                    bytes[8] = 27
                    bytes[9] = 0
                },
            ).error,
        )
        assertTrue(
            CompanionAuthorizationProtocolInfoCodec.decode(
                vector.copyOf().also { bytes ->
                    bytes[8] = 28
                    bytes[9] = 0
                },
            ).isSuccess,
        )
    }

    // D-352: Protocol Info 1.0 is the 0.1 record with major 1, then the device's step, the oldest app step it serves
    // and its features; at least 32 bytes, minor informational, the tail ignored.
    @Test
    fun protocolInfoOneReadsTheStepsAndFeaturesAndIgnoresTheTail() {
        val v1 = vector.copyOf(32).also {
            it[4] = 1; it[5] = 0
            it[20] = 3; it[21] = 0; it[22] = 2; it[23] = 0
            it[24] = 0xff.toByte(); it[25] = 0x7f
        }
        val decoded = CompanionAuthorizationProtocolInfoCodec.decode(v1)
        assertTrue(decoded.isSuccess)
        assertEquals(3, decoded.value!!.deviceStep)
        assertEquals(2, decoded.value!!.oldestAppStep)
        assertEquals(0x7fffuL, decoded.value!!.deviceFeatures)
        assertContentEquals(v1, CompanionAuthorizationProtocolInfoCodec.encode(decoded.value!!).value)
        // A later minor and a longer value still read the same.
        val later = (v1 + ByteArray(8) { 0x55 }).also { it[5] = 7 }
        assertEquals(decoded.value, CompanionAuthorizationProtocolInfoCodec.decode(later).value)
        // Major 1 needs all 32 bytes; the 0.1 record has none of the new fields.
        assertEquals(CompanionAuthorizationProtocolInfoError.MALFORMED,
            CompanionAuthorizationProtocolInfoCodec.decode(v1.copyOf(31)).error)
        assertEquals(CompanionAuthorizationProtocolInfoError.MALFORMED,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.changed(4, 1)).error)
        assertEquals(null, CompanionAuthorizationProtocolInfoCodec.decode(vector).value!!.deviceStep)
        // Major 0 stays exactly 20 bytes; another major is unsupported.
        assertEquals(CompanionAuthorizationProtocolInfoError.UNSUPPORTED_VERSION,
            CompanionAuthorizationProtocolInfoCodec.decode(vector.copyOf(32)).error)
        assertEquals(CompanionAuthorizationProtocolInfoError.UNSUPPORTED_VERSION,
            CompanionAuthorizationProtocolInfoCodec.decode(v1.changed(4, 2)).error)
        assertEquals(CompanionAuthorizationProtocolInfoError.RESERVED_BITS_SET,
            CompanionAuthorizationProtocolInfoCodec.decode(v1.changed(18, 1)).error)
    }

    @Test
    fun manuallyConstructedValuesCannotExceedWireWidths() {
        listOf(-1L, 0L, 0x1_0000_0000L, Long.MAX_VALUE).forEach { nonce ->
            assertEquals(
                CompanionAuthorizationProtocolInfoError.INVALID_SESSION_NONCE,
                CompanionAuthorizationProtocolInfoCodec.encode(
                    CompanionAuthorizationProtocolInfo(provisionalSessionNonce = nonce),
                ).error,
            )
        }
        assertEquals(
            CompanionAuthorizationProtocolInfoError.INVALID_LIMIT,
            CompanionAuthorizationProtocolInfoCodec.encode(
                CompanionAuthorizationProtocolInfo(
                    minimumNormalAttMtu = 0x1_0000,
                    provisionalSessionNonce = 1,
                ),
            ).error,
        )
    }

    private fun ByteArray.changed(index: Int, value: Int): ByteArray = copyOf().also { it[index] = value.toByte() }

    private fun String.decodeHex(): ByteArray = chunked(2).map { it.toInt(16).toByte() }.toByteArray()
}
