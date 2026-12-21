package io.github.nbjelanovic.otprotocol

const val COMPANION_AUTHORIZATION_PROTOCOL_MAJOR = 0
const val COMPANION_AUTHORIZATION_PROTOCOL_MINOR = 1
const val COMPANION_AUTHORIZATION_PROTOCOL_INFO_BYTES = 20
/** D-352: Protocol Info 1.0 adds the device's step, the oldest app step it serves and its features (32 bytes). */
const val COMPANION_AUTHORIZATION_PROTOCOL_V1_MAJOR = 1
const val COMPANION_AUTHORIZATION_PROTOCOL_V1_INFO_BYTES = 32
/** The longest value a GATT read can return; a longer Protocol Info is not one. */
const val COMPANION_AUTHORIZATION_PROTOCOL_INFO_MAX_BYTES = 512
const val COMPANION_AUTHORIZATION_CLAIM_CAPABILITY = 0x10
const val COMPANION_AUTHORIZATION_CAPABILITY_MASK =
    COMPANION_KNOWN_CAPABILITY_MASK or COMPANION_AUTHORIZATION_CLAIM_CAPABILITY
const val COMPANION_AUTHORIZATION_MINIMUM_ATT_MTU = 51

enum class CompanionAuthorizationProtocolInfoError {
    NONE,
    MALFORMED,
    UNSUPPORTED_VERSION,
    INVALID_ROLE,
    INVALID_CAPABILITY,
    INVALID_LIMIT,
    INVALID_SESSION_NONCE,
    RESERVED_BITS_SET,
}

data class CompanionAuthorizationProtocolInfo(
    val role: CompanionDeviceRole = CompanionDeviceRole.SCREENLESS_CLIENT,
    val capabilities: Int = COMPANION_AUTHORIZATION_CAPABILITY_MASK,
    val maxFragmentPayloadBytes: Int = COMPANION_MAX_FRAGMENT_PAYLOAD_BYTES,
    val minimumNormalAttMtu: Int = COMPANION_MINIMUM_ATT_MTU,
    val maxFragmentCount: Int = COMPANION_MAX_FRAGMENT_COUNT,
    val maxActiveControllers: Int = 1,
    val provisionalSessionNonce: Long,
    /** Protocol Info 1.0 only (D-352); null on the 0.1 record, which says no step. */
    val deviceStep: Int? = null,
    val oldestAppStep: Int? = null,
    val deviceFeatures: ULong? = null,
)

data class CompanionAuthorizationProtocolInfoResult<T>(
    val value: T? = null,
    val error: CompanionAuthorizationProtocolInfoError = CompanionAuthorizationProtocolInfoError.NONE,
) {
    val isSuccess: Boolean get() = error == CompanionAuthorizationProtocolInfoError.NONE && value != null

    companion object {
        fun <T> success(value: T) = CompanionAuthorizationProtocolInfoResult(value)
        fun <T> failure(error: CompanionAuthorizationProtocolInfoError) =
            CompanionAuthorizationProtocolInfoResult<T>(error = error)
    }
}

/** Strict codec for the separate OTB0 v0.1 provisional-authorization record. */
object CompanionAuthorizationProtocolInfoCodec {
    private val magic = byteArrayOf(0x4f, 0x54, 0x42, 0x30)

    fun encode(info: CompanionAuthorizationProtocolInfo): CompanionAuthorizationProtocolInfoResult<ByteArray> {
        validate(info)?.let { return CompanionAuthorizationProtocolInfoResult.failure(it) }
        val v1 = info.deviceStep != null
        val output = ByteArray(if (v1) COMPANION_AUTHORIZATION_PROTOCOL_V1_INFO_BYTES else COMPANION_AUTHORIZATION_PROTOCOL_INFO_BYTES)
        magic.copyInto(output)
        output[4] = (if (v1) COMPANION_AUTHORIZATION_PROTOCOL_V1_MAJOR else COMPANION_AUTHORIZATION_PROTOCOL_MAJOR).toByte()
        output[5] = (if (v1) 0 else COMPANION_AUTHORIZATION_PROTOCOL_MINOR).toByte()
        if (v1) {
            output.writeU16Le(20, info.deviceStep!!)
            output.writeU16Le(22, info.oldestAppStep!!)
            repeat(8) { output[24 + it] = (info.deviceFeatures!! shr (8 * it)).toByte() }
        }
        output[6] = info.role.wireValue.toByte()
        output[7] = info.capabilities.toByte()
        output.writeU16Le(8, info.maxFragmentPayloadBytes)
        output.writeU16Le(10, info.minimumNormalAttMtu)
        output[12] = info.maxFragmentCount.toByte()
        output[13] = info.maxActiveControllers.toByte()
        output.writeU32Le(14, info.provisionalSessionNonce)
        return CompanionAuthorizationProtocolInfoResult.success(output)
    }

    fun decode(encoded: ByteArray): CompanionAuthorizationProtocolInfoResult<CompanionAuthorizationProtocolInfo> {
        if (encoded.size < COMPANION_AUTHORIZATION_PROTOCOL_INFO_BYTES ||
            encoded.size > COMPANION_AUTHORIZATION_PROTOCOL_INFO_MAX_BYTES || !encoded.hasMagic(magic)) {
            return CompanionAuthorizationProtocolInfoResult.failure(CompanionAuthorizationProtocolInfoError.MALFORMED)
        }
        // D-352: major 1 is at least 32 bytes and its minor only informs; bytes past 31 are ignored. Major 0 stays
        // the exact 20-byte 0.1 record (a board from before the version check: step unknown).
        val v1 = encoded.u8(4) == COMPANION_AUTHORIZATION_PROTOCOL_V1_MAJOR
        if (v1 && encoded.size < COMPANION_AUTHORIZATION_PROTOCOL_V1_INFO_BYTES) {
            return CompanionAuthorizationProtocolInfoResult.failure(CompanionAuthorizationProtocolInfoError.MALFORMED)
        }
        if (!v1 && (
            encoded.size != COMPANION_AUTHORIZATION_PROTOCOL_INFO_BYTES ||
            encoded.u8(4) != COMPANION_AUTHORIZATION_PROTOCOL_MAJOR ||
            encoded.u8(5) != COMPANION_AUTHORIZATION_PROTOCOL_MINOR)
        ) {
            return CompanionAuthorizationProtocolInfoResult.failure(
                CompanionAuthorizationProtocolInfoError.UNSUPPORTED_VERSION,
            )
        }
        if (encoded.u8(18) != 0 || encoded.u8(19) != 0) {
            return CompanionAuthorizationProtocolInfoResult.failure(
                CompanionAuthorizationProtocolInfoError.RESERVED_BITS_SET,
            )
        }
        val role = CompanionDeviceRole.fromWire(encoded.u8(6))
            ?: return CompanionAuthorizationProtocolInfoResult.failure(
                CompanionAuthorizationProtocolInfoError.INVALID_ROLE,
            )
        val info = CompanionAuthorizationProtocolInfo(
            role = role,
            capabilities = encoded.u8(7),
            maxFragmentPayloadBytes = encoded.readU16Le(8),
            minimumNormalAttMtu = encoded.readU16Le(10),
            maxFragmentCount = encoded.u8(12),
            maxActiveControllers = encoded.u8(13),
            provisionalSessionNonce = encoded.readU32Le(14),
            deviceStep = if (v1) encoded.readU16Le(20) else null,
            oldestAppStep = if (v1) encoded.readU16Le(22) else null,
            deviceFeatures = if (v1) (0 until 8).fold(0uL) { bits, i -> bits or (encoded.u8(24 + i).toULong() shl (8 * i)) } else null,
        )
        validate(info)?.let { return CompanionAuthorizationProtocolInfoResult.failure(it) }
        return CompanionAuthorizationProtocolInfoResult.success(info)
    }

    private fun validate(info: CompanionAuthorizationProtocolInfo): CompanionAuthorizationProtocolInfoError? {
        if (info.role != CompanionDeviceRole.SCREENLESS_CLIENT) {
            return CompanionAuthorizationProtocolInfoError.INVALID_ROLE
        }
        if (info.capabilities != COMPANION_AUTHORIZATION_CAPABILITY_MASK) {
            return CompanionAuthorizationProtocolInfoError.INVALID_CAPABILITY
        }
        if (
            info.maxFragmentPayloadBytes !in
                COMPANION_AUTHORIZATION_CLAIM_RESULT_BYTES..COMPANION_MAX_FRAGMENT_PAYLOAD_BYTES ||
            info.minimumNormalAttMtu !in COMPANION_MINIMUM_ATT_MTU..0xffff ||
            info.maxFragmentCount !in 1..COMPANION_MAX_FRAGMENT_COUNT ||
            info.maxActiveControllers != 1
        ) {
            return CompanionAuthorizationProtocolInfoError.INVALID_LIMIT
        }
        if (info.provisionalSessionNonce !in 1..0xffff_ffffL) {
            return CompanionAuthorizationProtocolInfoError.INVALID_SESSION_NONCE
        }
        val v1Fields = listOf(info.deviceStep, info.oldestAppStep, info.deviceFeatures)
        if (v1Fields.any { it != null } && v1Fields.any { it == null } ||
            info.deviceStep?.let { it !in 0..0xffff } == true || info.oldestAppStep?.let { it !in 0..0xffff } == true) {
            return CompanionAuthorizationProtocolInfoError.INVALID_LIMIT
        }
        return null
    }
}

private fun ByteArray.hasMagic(expected: ByteArray): Boolean =
    size >= expected.size && expected.indices.all { this[it] == expected[it] }

private fun ByteArray.u8(offset: Int): Int = this[offset].toInt() and 0xff

private fun ByteArray.readU16Le(offset: Int): Int = u8(offset) or (u8(offset + 1) shl 8)

private fun ByteArray.readU32Le(offset: Int): Long =
    (0 until 4).fold(0L) { value, index -> value or (u8(offset + index).toLong() shl (index * 8)) }

private fun ByteArray.writeU16Le(offset: Int, value: Int) {
    this[offset] = value.toByte()
    this[offset + 1] = (value ushr 8).toByte()
}

private fun ByteArray.writeU32Le(offset: Int, value: Long) {
    repeat(4) { index -> this[offset + index] = (value ushr (index * 8)).toByte() }
}
