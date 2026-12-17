package io.github.nbjelanovic.otprotocol

import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Body version 1 (1 to 5): the lease the app renewed while a chat was open. Kept in the codec for older boards;
 * the app no longer sends it. Body version 2 (6 to 10, D-286 to D-291): sharing the board keeps until the person
 * turns it off. The body's first byte names the version, and an operation from the other version is refused.
 */
enum class CompanionLocationOperation(val wire: Int) {
    CONSENT(1), START(2), RENEW(3), STOP(4), WITHDRAW(5),
    /** The exact verified scope, as Consent. The board turns the choice on and stores it. */
    SHARE_ON(6),
    /** Kind, slot and ID name the scope. Always accepted for a valid scope; any lease ends too. */
    SHARE_OFF(7),
    /** An all-zero scope and a phone fix (sample, age under 15 s); the reply's ID is 0. */
    PHONE_POSITION(8),
    /** The flags for one scope; nothing changes. */
    STATE(9),
    /** Request location (chats only, D-291): the exact verified chat scope. */
    REQUEST(10),
    ;

    val version2: Boolean get() = wire >= SHARE_ON.wire
}

/** Version 2 reply flags (byte 3). Version 1 keeps that byte zero. */
object CompanionLocationFlags {
    /** This board shares the scope. */
    const val SHARING = 0x01
    /** The board's own GPS has a fresh fix. */
    const val BOARD_FIX = 0x02
    /** The board holds a phone fix under 15 s old. */
    const val PHONE_FIX = 0x04
    /** A chat only: the other person shares with this device (Request location may be offered). */
    const val PEER_SHARES = 0x08
    /** A chat only: a request went in the last 60 s (another is refused). */
    const val REQUEST_OUT = 0x10
    /**
     * I-412, a chat only: the other device answered this phone's last request with "no position right now" (no fresh
     * fix in time); set for 60 s or until a position comes.
     */
    const val PEER_NO_FIX = 0x20
    const val ALL = 0x3f
}

enum class CompanionLocationStatus(val wire: Int) {
    OK(1), DENIED(2), UNAVAILABLE(3),
}

data class CompanionLocationRequest(
    val operation: CompanionLocationOperation,
    val kind: Int,
    val slot: Int,
    val scopeId: ULong,
    val generation: ULong,
    val lease: ULong = 0uL,
    val sample: ULong = 0uL,
    val ageMs: Int = 0,
    val latitudeE4: Int = 0,
    val longitudeE4: Int = 0,
    val adminFingerprint: ByteArray = ByteArray(32),
    val rosterDigest: ByteArray = ByteArray(32),
) {
    override fun toString() = "CompanionLocationRequest(operation=$operation, fields=redacted)"
}

data class CompanionLocationReply(
    val operation: CompanionLocationOperation,
    val status: CompanionLocationStatus,
    val scopeId: ULong,
    val generation: ULong,
    val lease: ULong,
    /** Version 2 only: [CompanionLocationFlags]. */
    val flags: Int = 0,
) {
    override fun toString() = "CompanionLocationReply(operation=$operation, status=$status, flags=$flags, fields=redacted)"
}

/** Payload codec for protected configuration profile 5. The session supplies authority and exchange correlation. */
object CompanionLocationCodec {
    const val REQUEST_KIND = 0x0a
    const val RESPONSE_KIND = 0x8c
    const val REQUEST_BYTES = 112
    const val REPLY_BYTES = 28
    const val MAX_FIX_AGE_MS = 15_000
    const val GROUP_KIND = 1
    const val DIRECT_KIND = 2
    const val DIRECT_SLOT = 255
    private const val VERSION: Byte = 1
    private const val VERSION_STAYS_ON: Byte = 2
    private const val DISCRIMINATOR_BYTES = 32

    private fun version(operation: CompanionLocationOperation): Byte = if (operation.version2) VERSION_STAYS_ON else VERSION

    /** Version 2 Phone position: an all-zero scope and the phone's fix. */
    fun phonePosition(sample: ULong, ageMs: Int, latitudeE4: Int, longitudeE4: Int) = CompanionLocationRequest(
        CompanionLocationOperation.PHONE_POSITION, 0, 0, 0uL, 0uL,
        sample = sample, ageMs = ageMs, latitudeE4 = latitudeE4, longitudeE4 = longitudeE4,
    )

    fun encode(request: CompanionLocationRequest): ByteArray? {
        if (!validRequest(request)) return null
        return ByteBuffer.allocate(REQUEST_BYTES).order(ByteOrder.BIG_ENDIAN)
            .put(version(request.operation))
            .put(request.operation.wire.toByte())
            .put(request.kind.toByte())
            .put(request.slot.toByte())
            .putLong(request.scopeId.toLong())
            .putLong(request.generation.toLong())
            .putLong(request.lease.toLong())
            .putLong(request.sample.toLong())
            .putInt(request.ageMs)
            .putInt(request.latitudeE4)
            .putInt(request.longitudeE4)
            .put(request.adminFingerprint)
            .put(request.rosterDigest)
            .array()
    }

    internal fun validCommand(payload: ByteArray): Boolean {
        if (payload.size != REQUEST_BYTES) return false
        val operation = operation(payload[1]) ?: return false
        if (payload[0] != version(operation)) return false
        val fields = reader(payload)
        return validRequest(CompanionLocationRequest(
            operation,
            fields.get().unsigned(),
            fields.get().unsigned(),
            fields.long.toULong(),
            fields.long.toULong(),
            fields.long.toULong(),
            fields.long.toULong(),
            fields.int,
            fields.int,
            fields.int,
            ByteArray(DISCRIMINATOR_BYTES).also { fields.get(it) },
            ByteArray(DISCRIMINATOR_BYTES).also { fields.get(it) },
        ))
    }

    internal fun validReply(payload: ByteArray): Boolean = readReply(payload) != null

    fun decodeReply(payload: ByteArray, expected: CompanionLocationRequest): CompanionLocationReply? {
        if (!validRequest(expected)) return null
        return decodeReply(payload, expected.operation, expected.scopeId, expected.generation, expected.lease)
    }

    /** Binds the reply without retaining the position or roster bytes from the sent request. */
    fun decodeReply(
        payload: ByteArray,
        operation: CompanionLocationOperation,
        scopeId: ULong,
        generation: ULong,
        expectedLease: ULong = 0uL,
    ): CompanionLocationReply? {
        val reply = readReply(payload) ?: return null
        if (reply.operation != operation || reply.scopeId != scopeId || reply.generation != generation) return null
        // A version 2 reply echoes the scope as sent (a Phone position: ID and generation 0).
        if (reply.status == CompanionLocationStatus.OK &&
            operation == CompanionLocationOperation.RENEW && reply.lease != expectedLease
        ) return null
        return reply
    }

    private fun validRequest(request: CompanionLocationRequest): Boolean {
        if (request.adminFingerprint.size != DISCRIMINATOR_BYTES || request.rosterDigest.size != DISCRIMINATOR_BYTES) return false
        if (request.operation.version2) return validStaysOn(request)
        if (request.scopeId == 0uL || request.generation == 0uL) return false

        val hasAdmin = request.adminFingerprint.any { it != 0.toByte() }
        val hasDigest = request.rosterDigest.any { it != 0.toByte() }
        val validScope = when (request.kind) {
            GROUP_KIND -> request.slot in 0 until CompanionGroupConfigurationCodec.SLOT_COUNT &&
                request.generation <= UInt.MAX_VALUE.toULong() && hasAdmin && hasDigest
            DIRECT_KIND -> request.slot == DIRECT_SLOT && !hasAdmin && !hasDigest
            else -> false
        }
        if (!validScope) return false

        val zeroFix = zeroFix(request)
        val freshFix = freshFix(request)
        return when (request.operation) {
            CompanionLocationOperation.CONSENT, CompanionLocationOperation.WITHDRAW -> request.lease == 0uL && zeroFix
            CompanionLocationOperation.START -> request.lease == 0uL && freshFix
            CompanionLocationOperation.RENEW -> request.lease != 0uL && (freshFix || zeroFix)
            CompanionLocationOperation.STOP -> request.lease != 0uL && zeroFix
            else -> false
        }
    }

    private fun freshFix(request: CompanionLocationRequest) =
        request.sample != 0uL && request.ageMs in 0 until MAX_FIX_AGE_MS &&
            request.latitudeE4 in -900_000..900_000 && request.longitudeE4 in -1_800_000..1_800_000

    private fun zeroFix(request: CompanionLocationRequest) =
        request.sample == 0uL && request.ageMs == 0 && request.latitudeE4 == 0 && request.longitudeE4 == 0

    /** Matches the board's version 2 checks (companion_location_owner.cpp, valid_stays_on). */
    private fun validStaysOn(request: CompanionLocationRequest): Boolean {
        if (request.lease != 0uL) return false
        val hasAdmin = request.adminFingerprint.any { it != 0.toByte() }
        val hasDigest = request.rosterDigest.any { it != 0.toByte() }
        // Share off and State name the scope by kind, slot and ID only.
        val named = request.scopeId != 0uL && when (request.kind) {
            GROUP_KIND -> request.slot in 0 until CompanionGroupConfigurationCodec.SLOT_COUNT &&
                request.generation <= UInt.MAX_VALUE.toULong()
            DIRECT_KIND -> request.slot == DIRECT_SLOT && !hasAdmin && !hasDigest
            else -> false
        }
        // Share on and Request: the exact verified scope, as a version 1 Consent.
        val exact = named && request.generation != 0uL && (request.kind != GROUP_KIND || hasAdmin && hasDigest)
        return when (request.operation) {
            CompanionLocationOperation.SHARE_ON -> exact && zeroFix(request)
            CompanionLocationOperation.REQUEST -> exact && request.kind == DIRECT_KIND && zeroFix(request)
            CompanionLocationOperation.SHARE_OFF, CompanionLocationOperation.STATE -> named && zeroFix(request)
            CompanionLocationOperation.PHONE_POSITION -> request.kind == 0 && request.slot == 0 &&
                request.scopeId == 0uL && request.generation == 0uL && !hasAdmin && !hasDigest && freshFix(request)
            else -> false
        }
    }

    private fun readReply(payload: ByteArray): CompanionLocationReply? {
        if (payload.size != REPLY_BYTES) return null
        val operation = operation(payload[1]) ?: return null
        if (payload[0] != version(operation)) return null
        val status = CompanionLocationStatus.entries.firstOrNull { it.wire == payload[2].unsigned() } ?: return null
        val flags = payload[3].unsigned()
        val fields = reader(payload).apply { position(4) }
        val id = fields.long.toULong()
        val generation = fields.long.toULong()
        val lease = fields.long.toULong()
        if (operation.version2) {
            // No lease; the ID is zero exactly for a Phone position, whose generation is zero too.
            val phone = operation == CompanionLocationOperation.PHONE_POSITION
            if (lease != 0uL || flags and CompanionLocationFlags.ALL.inv() != 0 || phone != (id == 0uL) ||
                phone && generation != 0uL) return null
            return CompanionLocationReply(operation, status, id, generation, 0uL, flags)
        }
        if (flags != 0) return null
        val requiresLease = status == CompanionLocationStatus.OK &&
            (operation == CompanionLocationOperation.START || operation == CompanionLocationOperation.RENEW)
        if (id == 0uL || generation == 0uL || requiresLease != (lease != 0uL)) return null
        return CompanionLocationReply(operation, status, id, generation, lease)
    }

    private fun operation(wire: Byte) = CompanionLocationOperation.entries.firstOrNull { it.wire == wire.unsigned() }

    private fun reader(payload: ByteArray) = ByteBuffer.wrap(payload).order(ByteOrder.BIG_ENDIAN).apply { position(2) }

    private fun Byte.unsigned(): Int = toInt() and 255
}
