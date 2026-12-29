package io.github.nbjelanovic.otprotocol

import java.nio.BufferUnderflowException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * D-398, D-400: groups nearby and request to join (docs/security/GROUPS_NEARBY_V1.md). Group operations 20 to 28, in the
 * frames and with the header of [CompanionGroupConfigurationCodec], and with their own bodies, little-endian. Only a
 * device that reports [CompanionFeature.GROUPS_NEARBY] is asked.
 */
enum class CompanionGroupNearbyOperation(val wire: Int) {
    DISCOVERABLE(20), SEARCH(21), READ_FOUND(22), ASK(23), ASK_STATUS(24), CANCEL_ASK(25), READ_REQUEST(26), APPROVE(27),
    DENY(28),
}

enum class CompanionGroupNearbyStatus(val wire: Int) {
    OK(0), UNAVAILABLE(1), REFUSED(2),
    /** The group found is no longer known: search again. */
    STALE(3),
    UNCERTAIN(4), MISSING(5), RECORDS_FULL(6),
    /** Another join runs, or an approved device is on its way: up to 3 minutes. */
    BUSY(7),
    /** The group, or the device's own places for groups. */
    FULL(8),
    /** It can't be used, or another member has it. */
    INVALID_NAME(9),
}

enum class CompanionGroupNearbyAction(val wire: Int) { OFF(0), ON(1), READ(2) }

/** Whether people nearby can see the group now. */
enum class CompanionGroupNearbyShown(val wire: Int) { NO(0), YES(1), NAME_NOT_USABLE(2), GROUP_FULL(3) }

enum class CompanionGroupAskState(val wire: Int) {
    NONE(0), ASKING(1),
    /** Both devices have the code; the administrator compares it. */
    CODE_READY(2),
    /** Approved: the join's own progress shows the rest. */
    JOINING(3),
    NOT_APPROVED(4), NO_ANSWER(5), FAILED(6), ALREADY_MEMBER(7), NO_PLACE(8),
}

/** One group found by one search: it changes every time, so it names the group only until the next search. */
class CompanionGroupNearbyToken(bytes: ByteArray) {
    private val b = bytes.copyOf()
    init { require(b.size == BYTES) }
    val bytes: ByteArray get() = b.copyOf()
    val zero: Boolean get() = b.all { it == 0.toByte() }
    override fun equals(other: Any?) = other is CompanionGroupNearbyToken && b.contentEquals(other.b)
    override fun hashCode() = b.contentHashCode()
    override fun toString() = "CompanionGroupNearbyToken(redacted)"
    companion object { const val BYTES = 10 }
}

sealed interface CompanionGroupNearbyCommand {
    val operation: CompanionGroupNearbyOperation

    data class Discoverable(val groupId: ULong, val action: CompanionGroupNearbyAction) : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.DISCOVERABLE
    }
    data class Search(val on: Boolean) : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.SEARCH
    }
    data class ReadFound(val index: Int) : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.READ_FOUND
    }
    data class Ask(val token: CompanionGroupNearbyToken) : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.ASK
    }
    data object AskStatus : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.ASK_STATUS
    }
    data object CancelAsk : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.CANCEL_ASK
    }
    data class ReadRequest(val index: Int) : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.READ_REQUEST
    }
    /** [name] empty: the member gets the name the request shows. */
    data class Approve(val request: ULong, val name: String = "") : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.APPROVE
        override fun toString() = "Approve(redacted)"
    }
    data class Deny(val request: ULong) : CompanionGroupNearbyCommand {
        override val operation get() = CompanionGroupNearbyOperation.DENY
    }
}

/** What an OK answer carries; every other status is the header alone. */
sealed interface CompanionGroupNearbyBody {
    data class Discoverable(val groupId: ULong, val on: Boolean, val shown: CompanionGroupNearbyShown) : CompanionGroupNearbyBody
    data class Search(val searching: Boolean) : CompanionGroupNearbyBody
    data class Group(val token: CompanionGroupNearbyToken, val locationRule: Int, val name: String) {
        override fun toString() = "Group(rule=$locationRule, fields=redacted)"
    }
    /** [group] null: there is no group at [index]. */
    data class Found(val index: Int, val count: Int, val searching: Boolean, val group: Group?) : CompanionGroupNearbyBody
    data class Asked(val token: CompanionGroupNearbyToken) : CompanionGroupNearbyBody
    /** [code] only in CODE_READY; [groupId] only in JOINING, otherwise 0. */
    data class Ask(
        val state: CompanionGroupAskState,
        val locationRule: Int,
        val code: String,
        val token: CompanionGroupNearbyToken,
        val secondsLeft: Int,
        val groupId: ULong,
    ) : CompanionGroupNearbyBody {
        override fun toString() = "Ask(state=$state, fields=redacted)"
    }
    data object Cancelled : CompanionGroupNearbyBody
    /** [alreadyMember]: [name] is then the member's name in the group. */
    data class Request(
        val request: ULong,
        val groupId: ULong,
        val code: String,
        val secondsLeft: Int,
        val name: String,
        val removedBefore: Boolean,
        val alreadyMember: Boolean,
    ) {
        override fun toString() = "Request(secondsLeft=$secondsLeft, fields=redacted)"
    }
    data class Waiting(val index: Int, val count: Int, val request: Request?) : CompanionGroupNearbyBody
    data class Answered(val request: ULong, val groupId: ULong) : CompanionGroupNearbyBody
}

data class CompanionGroupNearbyResult(
    val operation: CompanionGroupNearbyOperation,
    val status: CompanionGroupNearbyStatus,
    val body: CompanionGroupNearbyBody? = null,
)

/** Mirrors the firmware's companion_group_nearby_configuration; both follow companion_group_nearby_v1.tsv. */
object CompanionGroupNearbyCodec {
    const val MAX_NAME_BYTES = 32
    private const val CODE_BYTES = 4
    private const val ADMIN_BYTES = 32
    private const val HEADER_BYTES = 8
    private const val REMOVED_BEFORE = 1
    private const val ALREADY_MEMBER = 2
    private val start = byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1) // 'OTGC', version 1

    /** A name Approve can carry; the device also refuses one another member has. */
    fun nameValid(name: String): Boolean = MeshTrailPublicName.valid(name, MAX_NAME_BYTES)

    fun encode(command: CompanionGroupNearbyCommand): ByteArray? {
        val out = ByteBuffer.allocate(CompanionConfigurationCodec.MAX_PAYLOAD_BYTES).order(ByteOrder.LITTLE_ENDIAN)
        out.put(start).put(command.operation.wire.toByte()).putShort(0)
        when (command) {
            is CompanionGroupNearbyCommand.Discoverable ->
                out.putLong(command.groupId.toLong()).put(command.action.wire.toByte())
            is CompanionGroupNearbyCommand.Search -> out.put(if (command.on) 1 else 0)
            is CompanionGroupNearbyCommand.ReadFound -> out.putIndex(command.index) ?: return null
            is CompanionGroupNearbyCommand.ReadRequest -> out.putIndex(command.index) ?: return null
            is CompanionGroupNearbyCommand.Ask -> out.put(command.token.bytes)
            CompanionGroupNearbyCommand.AskStatus, CompanionGroupNearbyCommand.CancelAsk -> Unit
            is CompanionGroupNearbyCommand.Approve -> {
                if (command.name.isNotEmpty() && !nameValid(command.name)) return null
                val name = command.name.encodeToByteArray()
                out.putLong(command.request.toLong()).put(name.size.toByte()).put(name)
            }
            is CompanionGroupNearbyCommand.Deny -> out.putLong(command.request.toLong())
        }
        // The same rules as reading one: a zero group, token or request never goes out.
        return out.array().copyOf(out.position()).takeIf { decodeCommand(it) != null }
    }

    private fun ByteBuffer.putIndex(index: Int): ByteBuffer? = if (index in 0..0xff) put(index.toByte()) else null

    fun decodeCommand(bytes: ByteArray): CompanionGroupNearbyCommand? {
        if (bytes.size < HEADER_BYTES || bytes[6] != 0.toByte()) return null
        return body(bytes) { operation ->
            when (operation) {
                CompanionGroupNearbyOperation.DISCOVERABLE -> CompanionGroupNearbyCommand.Discoverable(id(),
                    u8().let { wire -> CompanionGroupNearbyAction.entries.first { it.wire == wire } })
                CompanionGroupNearbyOperation.SEARCH -> CompanionGroupNearbyCommand.Search(flag())
                CompanionGroupNearbyOperation.READ_FOUND -> CompanionGroupNearbyCommand.ReadFound(u8())
                CompanionGroupNearbyOperation.ASK -> CompanionGroupNearbyCommand.Ask(token().also { require(!it.zero) })
                CompanionGroupNearbyOperation.ASK_STATUS -> CompanionGroupNearbyCommand.AskStatus
                CompanionGroupNearbyOperation.CANCEL_ASK -> CompanionGroupNearbyCommand.CancelAsk
                CompanionGroupNearbyOperation.READ_REQUEST -> CompanionGroupNearbyCommand.ReadRequest(u8())
                CompanionGroupNearbyOperation.APPROVE -> CompanionGroupNearbyCommand.Approve(id(), name(minimum = 0))
                CompanionGroupNearbyOperation.DENY -> CompanionGroupNearbyCommand.Deny(id())
            }
        }
    }

    fun decodeResult(bytes: ByteArray): CompanionGroupNearbyResult? {
        if (bytes.size < HEADER_BYTES) return null
        val status = CompanionGroupNearbyStatus.entries.firstOrNull { it.wire == bytes[6].toInt() and 0xff } ?: return null
        return body(bytes) { operation ->
            CompanionGroupNearbyResult(operation, status,
                if (status == CompanionGroupNearbyStatus.OK) resultBody(operation) else null)
        }
    }

    private fun ByteBuffer.resultBody(operation: CompanionGroupNearbyOperation): CompanionGroupNearbyBody = when (operation) {
        CompanionGroupNearbyOperation.DISCOVERABLE -> CompanionGroupNearbyBody.Discoverable(id(), flag(),
            u8().let { wire -> CompanionGroupNearbyShown.entries.first { it.wire == wire } })
            .also { require(it.on || it.shown == CompanionGroupNearbyShown.NO) }
        CompanionGroupNearbyOperation.SEARCH -> CompanionGroupNearbyBody.Search(flag())
        CompanionGroupNearbyOperation.READ_FOUND -> {
            val index = u8()
            val count = u8()
            val searching = flag()
            val present = flag()
            require(present == (index < count))
            CompanionGroupNearbyBody.Found(index, count, searching,
                if (present) CompanionGroupNearbyBody.Group(token(), rule(), name()) else null)
        }
        CompanionGroupNearbyOperation.ASK -> CompanionGroupNearbyBody.Asked(token())
        CompanionGroupNearbyOperation.ASK_STATUS -> {
            val state = u8().let { wire -> CompanionGroupAskState.entries.first { it.wire == wire } }
            val rule = rule()
            val code = code(expected = state == CompanionGroupAskState.CODE_READY)
            val token = token()
            val seconds = u16()
            val group = getLong().toULong()
            val admin = ByteArray(ADMIN_BYTES).also { get(it) }
            require((state == CompanionGroupAskState.JOINING) == (group != 0uL) && (group != 0uL) == admin.any { it != 0.toByte() })
            CompanionGroupNearbyBody.Ask(state, rule, code, token, seconds, group)
        }
        CompanionGroupNearbyOperation.CANCEL_ASK -> CompanionGroupNearbyBody.Cancelled
        CompanionGroupNearbyOperation.READ_REQUEST -> {
            val index = u8()
            val count = u8()
            val present = flag()
            val flags = u8()
            require(present == (index < count) && flags <= (REMOVED_BEFORE or ALREADY_MEMBER) && (present || flags == 0))
            CompanionGroupNearbyBody.Waiting(index, count, if (present) CompanionGroupNearbyBody.Request(
                request = id(), groupId = id(), code = code(expected = true), secondsLeft = u16(), name = name(),
                removedBefore = flags and REMOVED_BEFORE != 0, alreadyMember = flags and ALREADY_MEMBER != 0) else null)
        }
        CompanionGroupNearbyOperation.APPROVE, CompanionGroupNearbyOperation.DENY ->
            CompanionGroupNearbyBody.Answered(id(), id())
    }

    /** Whether a group payload is one of these: its header and operation say so, whatever else it holds. */
    internal fun owns(payload: ByteArray): Boolean = payload.size >= HEADER_BYTES &&
        start.indices.all { payload[it] == start[it] } &&
        CompanionGroupNearbyOperation.entries.any { it.wire == payload[5].toInt() and 0xff }

    /** The answer belongs to that command. */
    fun matches(command: CompanionGroupNearbyCommand, result: CompanionGroupNearbyResult): Boolean {
        if (result.operation != command.operation) return false
        if (result.status != CompanionGroupNearbyStatus.OK) return true
        val body = result.body
        return when (command) {
            is CompanionGroupNearbyCommand.Discoverable ->
                body is CompanionGroupNearbyBody.Discoverable && body.groupId == command.groupId &&
                    (command.action == CompanionGroupNearbyAction.READ || body.on == (command.action == CompanionGroupNearbyAction.ON))
            is CompanionGroupNearbyCommand.Search -> body is CompanionGroupNearbyBody.Search
            is CompanionGroupNearbyCommand.ReadFound -> body is CompanionGroupNearbyBody.Found && body.index == command.index
            is CompanionGroupNearbyCommand.Ask -> body is CompanionGroupNearbyBody.Asked && body.token == command.token
            CompanionGroupNearbyCommand.AskStatus -> body is CompanionGroupNearbyBody.Ask
            CompanionGroupNearbyCommand.CancelAsk -> body is CompanionGroupNearbyBody.Cancelled
            is CompanionGroupNearbyCommand.ReadRequest -> body is CompanionGroupNearbyBody.Waiting && body.index == command.index
            is CompanionGroupNearbyCommand.Approve -> body is CompanionGroupNearbyBody.Answered && body.request == command.request
            is CompanionGroupNearbyCommand.Deny -> body is CompanionGroupNearbyBody.Answered && body.request == command.request
        }
    }

    /** [read] throws for anything it does not allow; bytes left over are refused too. */
    private fun <T> body(bytes: ByteArray, read: ByteBuffer.(CompanionGroupNearbyOperation) -> T): T? {
        if (bytes.size !in HEADER_BYTES..CompanionConfigurationCodec.MAX_PAYLOAD_BYTES ||
            start.indices.any { bytes[it] != start[it] } || bytes[7] != 0.toByte()) return null
        val operation = CompanionGroupNearbyOperation.entries.firstOrNull { it.wire == bytes[5].toInt() and 0xff } ?: return null
        val buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN).position(HEADER_BYTES) as ByteBuffer
        return try {
            buffer.read(operation).takeIf { !buffer.hasRemaining() }
        } catch (_: BufferUnderflowException) {
            null
        } catch (_: IllegalArgumentException) {
            null
        } catch (_: NoSuchElementException) {
            null
        } catch (_: java.nio.charset.CharacterCodingException) {
            null
        }
    }

    private fun ByteBuffer.u8() = get().toInt() and 0xff
    private fun ByteBuffer.u16() = getShort().toInt() and 0xffff
    private fun ByteBuffer.flag() = u8().let { require(it <= 1); it == 1 }
    private fun ByteBuffer.id() = getLong().toULong().also { require(it != 0uL) }
    private fun ByteBuffer.rule() = u8().also { require(it <= 2) }
    private fun ByteBuffer.token() = CompanionGroupNearbyToken(ByteArray(CompanionGroupNearbyToken.BYTES).also { get(it) })
    private fun ByteBuffer.code(expected: Boolean): String {
        val bytes = ByteArray(CODE_BYTES).also { get(it) }
        if (!expected) {
            require(bytes.all { it == 0.toByte() })
            return ""
        }
        return bytes.decodeToString().also { text -> require(text.all { it in '0'..'9' || it in 'A'..'Z' }) }
    }
    private fun ByteBuffer.name(minimum: Int = 1): String {
        val size = u8()
        require(size in minimum..MAX_NAME_BYTES && remaining() >= size)
        return ByteArray(size).also { get(it) }.decodeToString(throwOnInvalidSequence = true)
    }
}
