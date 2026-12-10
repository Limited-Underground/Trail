package io.github.nbjelanovic.otprotocol

import java.nio.ByteBuffer
import java.nio.ByteOrder

enum class CompanionDirectOperation(val wire: Int) {
    BEGIN(1), REVIEW(2), ACCEPT(3), DECLINE(4), FINISH(5), READ(6), END(7), BLOCK(8), UNBLOCK(9),
    READ_BLOCKED(10), SEND(11), RECEIVED(12), DELIVERY(13), LOCATION(14), COLLECTED(15),
    /** D-271: the board's approval slots, which replace every button press on the board. */
    APPROVAL(16), APPROVE(17), REJECT(18),
}

/** What a D-271 approval slot asks for (the board's ApprovalKind). Only BOARD_PAIR is opened today. */
enum class CompanionApprovalKind(val wire: Int) {
    CHAT_OUT(1), CHAT_IN(2), QR_SHARE(3), GROUP_QR(4), GROUP_PIN(5), GROUP_APPROVAL(6), BOARD_PAIR(7), POST_CHECK(8),
}

/** Same order as the board's DirectResult. */
enum class CompanionDirectStatus(val wire: Int) {
    OK(0), BUSY(1), REFUSED(2), BLOCKED(3), FULL(4), EXPIRED(5), STALE(6), UNAVAILABLE(7),
}

enum class CompanionDirectState(val wire: Int) {
    EMPTY(0), WAITING_FOR_PEER(1), ACCEPTED(2), READY(3), ENDING(4),
}

/** DELIVERED: the other board has it. COLLECTED (I-213): the other phone stored it; final. */
enum class CompanionDirectDelivery(val wire: Int) {
    QUEUED(1), DELIVERED(2), FAILED(3), UNCONFIRMED(4), COLLECTED(5),
}

enum class CompanionDirectRole(val wire: Int) { START(1), JOIN(2) }

/** The board's authenticated peer and the direct scope from the verified transcript. */
class CompanionDirectBinding(peer: ByteArray, scope: ByteArray) {
    private val peerKey = peer.copyOf()
    private val scopeKey = scope.copyOf()
    val peer: ByteArray get() = peerKey.copyOf()
    val scope: ByteArray get() = scopeKey.copyOf()

    internal fun valid() = peerKey.size == ID_BYTES && scopeKey.size == ID_BYTES &&
        peerKey.any { it != 0.toByte() } && scopeKey.any { it != 0.toByte() }

    /**
     * D-271: the peer's Device ID (80 bits, "7K2Q M4XB 9RTA 3WEH"), the one ID a person sees for a device. It
     * replaced the 12-hex-digit check code.
     */
    fun peerCheckCode(): String = MeshTrailDeviceId.of(peerKey) ?: ""

    override fun equals(other: Any?) = other is CompanionDirectBinding &&
        peerKey.contentEquals(other.peerKey) && scopeKey.contentEquals(other.scopeKey)
    override fun hashCode() = 31 * peerKey.contentHashCode() + scopeKey.contentHashCode()
    override fun toString() = "CompanionDirectBinding(redacted)"

    internal companion object { const val ID_BYTES = 32 }
}

class CompanionDirectText(val slot: Int, val generation: ULong, val messageId: UInt, val text: String) {
    override fun toString() = "CompanionDirectText(slot=$slot, fields=redacted)"
}

sealed interface CompanionDirectCommand {
    data class Begin(val role: CompanionDirectRole, val code: Int) : CompanionDirectCommand
    data object Review : CompanionDirectCommand
    data class Accept(val binding: CompanionDirectBinding) : CompanionDirectCommand
    data object Decline : CompanionDirectCommand
    data class Finish(val binding: CompanionDirectBinding) : CompanionDirectCommand
    data class Read(val slot: Int) : CompanionDirectCommand
    data class End(val binding: CompanionDirectBinding) : CompanionDirectCommand
    data class Block(val binding: CompanionDirectBinding) : CompanionDirectCommand
    class Unblock(peer: ByteArray) : CompanionDirectCommand {
        private val key = peer.copyOf()
        val peer: ByteArray get() = key.copyOf()
        override fun equals(other: Any?) = other is Unblock && key.contentEquals(other.key)
        override fun hashCode() = key.contentHashCode()
        override fun toString() = "Unblock(redacted)"
    }
    data class ReadBlocked(val slot: Int) : CompanionDirectCommand
    data class Send(val text: CompanionDirectText) : CompanionDirectCommand
    /** Ask for the first received text after [after] (the last receive serial the phone has, 0 for none). */
    data class PollReceived(val slot: Int, val generation: ULong, val after: UInt) : CompanionDirectCommand
    /** Ask for the delivery phase of one sent message. */
    data class PollDelivery(val slot: Int, val generation: ULong, val messageId: UInt) : CompanionDirectCommand
    /** Requirement 7: ask for the peer's latest position in this conversation. */
    data class PollLocation(val slot: Int, val generation: ULong) : CompanionDirectCommand
    /**
     * I-213 (D-264): this phone stored the received text whose sender message id is [messageId]
     * ([CompanionDirectResult.Received.senderId], 1 to 0x7fffffff). OK: the board holds a receipt for the other board;
     * BUSY: no room yet, ask again later.
     */
    data class Collected(val slot: Int, val generation: ULong, val messageId: UInt) : CompanionDirectCommand
    /** D-271: read the oldest open approval slot. OK: [CompanionDirectResult.ApprovalSlot]; BUSY: none. */
    data object ReadApproval : CompanionDirectCommand
    /**
     * D-271: approve exactly the slot the person tapped (built from that card, never from a second read).
     * OK: approved; STALE: no such open slot; REFUSED: a field differed and the board closed it; EXPIRED.
     */
    class Approve(attempt: ByteArray, val kind: CompanionApprovalKind, peer: ByteArray, value: ByteArray) :
        CompanionDirectCommand {
        private val a = attempt.copyOf()
        private val p = peer.copyOf()
        private val v = value.copyOf()
        val attempt: ByteArray get() = a.copyOf()
        val peer: ByteArray get() = p.copyOf()
        val value: ByteArray get() = v.copyOf()
        override fun equals(other: Any?) = other is Approve && kind == other.kind && a.contentEquals(other.a) &&
            p.contentEquals(other.p) && v.contentEquals(other.v)
        override fun hashCode() = listOf(kind, a.contentHashCode(), p.contentHashCode(), v.contentHashCode()).hashCode()
        override fun toString() = "Approve(kind=$kind, redacted)"
    }
    /** D-271: close the slot without approving it (Cancel). */
    class Reject(attempt: ByteArray) : CompanionDirectCommand {
        private val a = attempt.copyOf()
        val attempt: ByteArray get() = a.copyOf()
        override fun equals(other: Any?) = other is Reject && a.contentEquals(other.a)
        override fun hashCode() = a.contentHashCode()
        override fun toString() = "Reject(redacted)"
    }
}

sealed interface CompanionDirectResult {
    val status: CompanionDirectStatus

    /**
     * Status-only reply to BEGIN, ACCEPT, DECLINE, FINISH, END, BLOCK, UNBLOCK, SEND, or any refusal.
     * For RECEIVED, BUSY means nothing new yet; for both polls, STALE means read the conversation again.
     */
    data class Plain(val operation: CompanionDirectOperation, override val status: CompanionDirectStatus) :
        CompanionDirectResult
    data class Reviewed(val binding: CompanionDirectBinding) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
    }
    data class Conversation(
        val slot: Int,
        val state: CompanionDirectState,
        val generation: ULong,
        val binding: CompanionDirectBinding?,
    ) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
    }
    class BlockedPeer(val slot: Int, peer: ByteArray?) : CompanionDirectResult {
        private val key = peer?.copyOf()
        val peer: ByteArray? get() = key?.copyOf()
        override val status get() = CompanionDirectStatus.OK
        override fun toString() = "BlockedPeer(slot=$slot, redacted)"
    }
    /**
     * The text's messageId is the board's receive serial: the phone's next cursor. [senderId] (I-213) is the
     * message id the other phone gave the text: the same for a resent copy, and the id to name in COLLECTED.
     */
    data class Received(val text: CompanionDirectText, val senderId: UInt) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
    }
    data class Delivery(val slot: Int, val generation: ULong, val messageId: UInt, val phase: CompanionDirectDelivery) :
        CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
    }
    /**
     * Requirement 7: the peer's latest position. [current] is false once it is 150 s old (stale); the board drops
     * it at 240 s. Coordinates are degrees times 10^4. Never log them: toString is redacted.
     */
    class Location(
        val slot: Int,
        val generation: ULong,
        val current: Boolean,
        val ageSeconds: UInt,
        val latitudeE4: Int,
        val longitudeE4: Int,
    ) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
        override fun equals(other: Any?) = other is Location && slot == other.slot && generation == other.generation &&
            current == other.current && ageSeconds == other.ageSeconds && latitudeE4 == other.latitudeE4 &&
            longitudeE4 == other.longitudeE4
        override fun hashCode() = listOf(slot, generation, current, ageSeconds, latitudeE4, longitudeE4).hashCode()
        override fun toString() = "Location(slot=$slot, current=$current, fields=redacted)"
    }
    /**
     * D-271: an open approval slot on the board: this board's key [local], the other board's key [peer], an
     * optional [value] (zero before a handshake) and the time left. Answer with [approve] or [reject].
     */
    class ApprovalSlot(
        attempt: ByteArray,
        val kind: CompanionApprovalKind,
        val remainingMs: UInt,
        local: ByteArray,
        peer: ByteArray,
        value: ByteArray,
    ) : CompanionDirectResult {
        private val a = attempt.copyOf()
        private val l = local.copyOf()
        private val p = peer.copyOf()
        private val v = value.copyOf()
        val attempt: ByteArray get() = a.copyOf()
        val local: ByteArray get() = l.copyOf()
        val peer: ByteArray get() = p.copyOf()
        val value: ByteArray get() = v.copyOf()
        override val status get() = CompanionDirectStatus.OK
        fun approve() = CompanionDirectCommand.Approve(a, kind, p, v)
        fun reject() = CompanionDirectCommand.Reject(a)
        /** The same slot (the remaining time may differ between reads). */
        fun sameSlot(other: ApprovalSlot) = kind == other.kind && a.contentEquals(other.a) &&
            l.contentEquals(other.l) && p.contentEquals(other.p) && v.contentEquals(other.v)
        override fun equals(other: Any?) = other is ApprovalSlot && sameSlot(other) && remainingMs == other.remainingMs
        override fun hashCode() = listOf(kind, remainingMs, a.contentHashCode(), p.contentHashCode()).hashCode()
        override fun toString() = "ApprovalSlot(kind=$kind, remainingMs=$remainingMs, redacted)"
    }
}

/**
 * Mirrors the firmware OTDC v1 payload (companion_direct_configuration.hpp). Wire checks only:
 * the board's direct conversation owner decides consent, block and traffic authority.
 */
object CompanionDirectConfigurationCodec {
    /** OTC0 profile 5 frame kinds (firmware kConfigurationDirectCommandKind / ResultKind). */
    const val REQUEST_KIND = 0x0c
    const val RESPONSE_KIND = 0x90
    const val CONVERSATIONS = 8
    const val BLOCKED = 16
    const val MAX_TEXT_BYTES = 90
    const val MAX_PAYLOAD_BYTES = 128
    const val CODE_MIN = 1
    const val CODE_MAX = 999_999
    /** Phone text message ids stay below this; the boards use the space above. */
    const val TEXT_ID_LIMIT = 0x8000_0000u

    private const val HEADER = 8
    private const val ID = CompanionDirectBinding.ID_BYTES
    private const val TEXT_HEADER = HEADER + 16
    private const val RECEIVED_HEADER = TEXT_HEADER + 4
    private const val READ_RESULT = HEADER + 12 + 2 * ID
    private const val BLOCKED_RESULT = HEADER + 4 + ID
    private const val LOCATION_RESULT = HEADER + 24
    private const val STALE_SECONDS = 150u
    private const val REMOVE_SECONDS = 240u
    /** D-271 approval slots. */
    const val ATTEMPT_BYTES = 16
    const val APPROVAL_WINDOW_MS = 300_000u
    private const val REJECT_BYTES = HEADER + ATTEMPT_BYTES
    private const val APPROVE_BYTES = HEADER + ATTEMPT_BYTES + 4 + 2 * ID
    private const val APPROVAL_RESULT = HEADER + ATTEMPT_BYTES + 8 + 3 * ID
    private val magic = "OTDC".encodeToByteArray()

    fun encode(command: CompanionDirectCommand): ByteArray? = when (command) {
        is CompanionDirectCommand.Begin ->
            if (command.code !in CODE_MIN..CODE_MAX) null
            else header(HEADER + 5, CompanionDirectOperation.BEGIN).also {
                it[HEADER] = command.role.wire.toByte(); le(it).putInt(HEADER + 1, command.code)
            }
        CompanionDirectCommand.Review -> header(HEADER, CompanionDirectOperation.REVIEW)
        CompanionDirectCommand.Decline -> header(HEADER, CompanionDirectOperation.DECLINE)
        is CompanionDirectCommand.Accept -> bindingCommand(CompanionDirectOperation.ACCEPT, command.binding)
        is CompanionDirectCommand.Finish -> bindingCommand(CompanionDirectOperation.FINISH, command.binding)
        is CompanionDirectCommand.End -> bindingCommand(CompanionDirectOperation.END, command.binding)
        is CompanionDirectCommand.Block -> bindingCommand(CompanionDirectOperation.BLOCK, command.binding)
        is CompanionDirectCommand.Unblock -> command.peer.takeIf { it.size == ID && it.any { b -> b != 0.toByte() } }
            ?.let { peer -> header(HEADER + ID, CompanionDirectOperation.UNBLOCK).also { peer.copyInto(it, HEADER) } }
        is CompanionDirectCommand.Read -> if (command.slot !in 0 until CONVERSATIONS) null
            else header(HEADER + 1, CompanionDirectOperation.READ).also { it[HEADER] = command.slot.toByte() }
        is CompanionDirectCommand.ReadBlocked -> if (command.slot !in 0 until BLOCKED) null
            else header(HEADER + 1, CompanionDirectOperation.READ_BLOCKED).also { it[HEADER] = command.slot.toByte() }
        is CompanionDirectCommand.Send -> textRecord(CompanionDirectOperation.SEND, command.text)
        is CompanionDirectCommand.PollReceived ->
            poll(CompanionDirectOperation.RECEIVED, command.slot, command.generation, command.after)
        is CompanionDirectCommand.PollDelivery ->
            if (command.messageId == 0u) null
            else poll(CompanionDirectOperation.DELIVERY, command.slot, command.generation, command.messageId)
        is CompanionDirectCommand.PollLocation ->
            poll(CompanionDirectOperation.LOCATION, command.slot, command.generation, 0u)
        is CompanionDirectCommand.Collected ->
            if (command.messageId == 0u || command.messageId >= TEXT_ID_LIMIT) null
            else poll(CompanionDirectOperation.COLLECTED, command.slot, command.generation, command.messageId)
        CompanionDirectCommand.ReadApproval -> header(HEADER, CompanionDirectOperation.APPROVAL)
        is CompanionDirectCommand.Approve -> {
            val attempt = command.attempt
            val peer = command.peer
            val value = command.value
            if (attempt.size != ATTEMPT_BYTES || !attempt.nonzero() || peer.size != ID || !peer.nonzero() ||
                value.size != ID
            ) null
            else header(APPROVE_BYTES, CompanionDirectOperation.APPROVE).also {
                attempt.copyInto(it, HEADER)
                it[HEADER + ATTEMPT_BYTES] = command.kind.wire.toByte()
                peer.copyInto(it, HEADER + ATTEMPT_BYTES + 4)
                value.copyInto(it, HEADER + ATTEMPT_BYTES + 4 + ID)
            }
        }
        is CompanionDirectCommand.Reject -> command.attempt.takeIf { it.size == ATTEMPT_BYTES && it.nonzero() }
            ?.let { attempt -> header(REJECT_BYTES, CompanionDirectOperation.REJECT).also { attempt.copyInto(it, HEADER) } }
    }

    fun decodeCommand(bytes: ByteArray): CompanionDirectCommand? {
        val op = operation(bytes) ?: return null
        if (bytes[6] != 0.toByte()) return null
        val command = when (op) {
            CompanionDirectOperation.BEGIN -> {
                if (bytes.size != HEADER + 5) return null
                val role = CompanionDirectRole.entries.firstOrNull { it.wire == u8(bytes[HEADER]) } ?: return null
                CompanionDirectCommand.Begin(role, le(bytes).getInt(HEADER + 1))
            }
            CompanionDirectOperation.REVIEW -> CompanionDirectCommand.Review.takeIf { bytes.size == HEADER }
            CompanionDirectOperation.DECLINE -> CompanionDirectCommand.Decline.takeIf { bytes.size == HEADER }
            CompanionDirectOperation.ACCEPT -> readBinding(bytes)?.let { CompanionDirectCommand.Accept(it) }
            CompanionDirectOperation.FINISH -> readBinding(bytes)?.let { CompanionDirectCommand.Finish(it) }
            CompanionDirectOperation.END -> readBinding(bytes)?.let { CompanionDirectCommand.End(it) }
            CompanionDirectOperation.BLOCK -> readBinding(bytes)?.let { CompanionDirectCommand.Block(it) }
            CompanionDirectOperation.UNBLOCK ->
                if (bytes.size != HEADER + ID) null
                else CompanionDirectCommand.Unblock(bytes.copyOfRange(HEADER, HEADER + ID))
            CompanionDirectOperation.READ ->
                if (bytes.size != HEADER + 1) null else CompanionDirectCommand.Read(u8(bytes[HEADER]))
            CompanionDirectOperation.READ_BLOCKED ->
                if (bytes.size != HEADER + 1) null else CompanionDirectCommand.ReadBlocked(u8(bytes[HEADER]))
            CompanionDirectOperation.SEND -> readText(bytes)?.let { CompanionDirectCommand.Send(it) }
            CompanionDirectOperation.RECEIVED, CompanionDirectOperation.DELIVERY, CompanionDirectOperation.LOCATION,
            CompanionDirectOperation.COLLECTED -> {
                if (bytes.size != TEXT_HEADER || !zero(bytes, HEADER + 1, 3)) return null
                val slot = u8(bytes[HEADER])
                val generation = le(bytes).getLong(HEADER + 4).toULong()
                val id = le(bytes).getInt(HEADER + 12).toUInt()
                when (op) {
                    CompanionDirectOperation.RECEIVED -> CompanionDirectCommand.PollReceived(slot, generation, id)
                    CompanionDirectOperation.DELIVERY -> CompanionDirectCommand.PollDelivery(slot, generation, id)
                    CompanionDirectOperation.COLLECTED -> CompanionDirectCommand.Collected(slot, generation, id)
                    else -> if (id != 0u) null else CompanionDirectCommand.PollLocation(slot, generation)
                }
            }
            CompanionDirectOperation.APPROVAL -> CompanionDirectCommand.ReadApproval.takeIf { bytes.size == HEADER }
            CompanionDirectOperation.APPROVE -> {
                if (bytes.size != APPROVE_BYTES) return null
                val kind = CompanionApprovalKind.entries.firstOrNull { it.wire == u8(bytes[HEADER + ATTEMPT_BYTES]) }
                    ?: return null
                val keys = HEADER + ATTEMPT_BYTES + 4
                CompanionDirectCommand.Approve(bytes.copyOfRange(HEADER, HEADER + ATTEMPT_BYTES), kind,
                    bytes.copyOfRange(keys, keys + ID), bytes.copyOfRange(keys + ID, keys + 2 * ID))
            }
            CompanionDirectOperation.REJECT ->
                if (bytes.size != REJECT_BYTES) null
                else CompanionDirectCommand.Reject(bytes.copyOfRange(HEADER, HEADER + ATTEMPT_BYTES))
        } ?: return null
        // Canonical form only: the same bytes must come back.
        return command.takeIf { encode(it)?.contentEquals(bytes) == true }
    }

    fun decodeResult(bytes: ByteArray): CompanionDirectResult? {
        val op = operation(bytes) ?: return null
        val status = CompanionDirectStatus.entries.firstOrNull { it.wire == u8(bytes[6]) } ?: return null
        val event = op == CompanionDirectOperation.RECEIVED || op == CompanionDirectOperation.DELIVERY ||
            op == CompanionDirectOperation.LOCATION
        if (status != CompanionDirectStatus.OK || bytes.size == HEADER) {
            if (bytes.size != HEADER) return null
            val needsBody = op == CompanionDirectOperation.REVIEW || op == CompanionDirectOperation.READ ||
                op == CompanionDirectOperation.READ_BLOCKED || op == CompanionDirectOperation.APPROVAL || event
            if (status == CompanionDirectStatus.OK && needsBody) return null
            return CompanionDirectResult.Plain(op, status)
        }
        return when (op) {
            CompanionDirectOperation.REVIEW -> readBinding(bytes)?.let { CompanionDirectResult.Reviewed(it) }
            CompanionDirectOperation.READ -> readConversation(bytes)
            CompanionDirectOperation.READ_BLOCKED -> {
                if (bytes.size != BLOCKED_RESULT || !zero(bytes, HEADER + 1, 3)) return null
                val slot = u8(bytes[HEADER])
                if (slot >= BLOCKED) return null
                val peer = bytes.copyOfRange(HEADER + 4, HEADER + 4 + ID)
                CompanionDirectResult.BlockedPeer(slot, peer.takeIf { p -> p.any { it != 0.toByte() } })
            }
            CompanionDirectOperation.RECEIVED -> readReceived(bytes)
            CompanionDirectOperation.DELIVERY -> {
                if (bytes.size != TEXT_HEADER || !zero(bytes, HEADER + 2, 2)) return null
                val slot = u8(bytes[HEADER])
                val phase = CompanionDirectDelivery.entries.firstOrNull { it.wire == u8(bytes[HEADER + 1]) } ?: return null
                val generation = le(bytes).getLong(HEADER + 4).toULong()
                if (slot >= CONVERSATIONS || generation == 0uL) return null
                CompanionDirectResult.Delivery(slot, generation, le(bytes).getInt(HEADER + 12).toUInt(), phase)
            }
            CompanionDirectOperation.LOCATION -> readLocation(bytes)
            CompanionDirectOperation.APPROVAL -> readApproval(bytes)
            else -> null
        }
    }

    // D-271: attempt, kind, 3 reserved, remaining ms, local key, peer key, value.
    private fun readApproval(bytes: ByteArray): CompanionDirectResult.ApprovalSlot? {
        if (bytes.size != APPROVAL_RESULT || !zero(bytes, HEADER + ATTEMPT_BYTES + 1, 3)) return null
        val kind = CompanionApprovalKind.entries.firstOrNull { it.wire == u8(bytes[HEADER + ATTEMPT_BYTES]) } ?: return null
        val remaining = le(bytes).getInt(HEADER + ATTEMPT_BYTES + 4).toUInt()
        val keys = HEADER + ATTEMPT_BYTES + 8
        val attempt = bytes.copyOfRange(HEADER, HEADER + ATTEMPT_BYTES)
        val local = bytes.copyOfRange(keys, keys + ID)
        val peer = bytes.copyOfRange(keys + ID, keys + 2 * ID)
        val value = bytes.copyOfRange(keys + 2 * ID, keys + 3 * ID)
        if (!attempt.nonzero() || !local.nonzero() || !peer.nonzero() || local.contentEquals(peer) ||
            remaining == 0u || remaining > APPROVAL_WINDOW_MS
        ) return null
        return CompanionDirectResult.ApprovalSlot(attempt, kind, remaining, local, peer, value)
    }

    private fun ByteArray.nonzero() = any { it != 0.toByte() }

    // I-213: slot, 3 reserved, generation, receive serial, sender id, then the text.
    private fun readReceived(bytes: ByteArray): CompanionDirectResult.Received? {
        if (bytes.size !in RECEIVED_HEADER + 1..RECEIVED_HEADER + MAX_TEXT_BYTES || !zero(bytes, HEADER + 1, 3)) return null
        val slot = u8(bytes[HEADER])
        val generation = le(bytes).getLong(HEADER + 4).toULong()
        val sender = le(bytes).getInt(HEADER + 16).toUInt()
        if (slot >= CONVERSATIONS || generation == 0uL || sender == 0u || sender >= TEXT_ID_LIMIT) return null
        val text = runCatching {
            Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes, RECEIVED_HEADER, bytes.size - RECEIVED_HEADER)).toString()
        }.getOrNull() ?: return null
        return CompanionDirectResult.Received(
            CompanionDirectText(slot, generation, le(bytes).getInt(HEADER + 12).toUInt(), text),
            sender,
        )
    }

    private fun readLocation(bytes: ByteArray): CompanionDirectResult.Location? {
        if (bytes.size != LOCATION_RESULT || !zero(bytes, HEADER + 2, 2)) return null
        val slot = u8(bytes[HEADER])
        val current = when (u8(bytes[HEADER + 1])) { 1 -> true; 2 -> false; else -> return null }
        val buffer = le(bytes)
        val generation = buffer.getLong(HEADER + 4).toULong()
        val age = buffer.getInt(HEADER + 12).toUInt()
        val latitude = buffer.getInt(HEADER + 16)
        val longitude = buffer.getInt(HEADER + 20)
        if (slot >= CONVERSATIONS || generation == 0uL || age >= REMOVE_SECONDS || current != (age < STALE_SECONDS) ||
            latitude !in -900_000..900_000 || longitude !in -1_800_000..1_800_000
        ) return null
        return CompanionDirectResult.Location(slot, generation, current, age, latitude, longitude)
    }

    private fun readConversation(bytes: ByteArray): CompanionDirectResult.Conversation? {
        if (bytes.size != READ_RESULT || !zero(bytes, HEADER + 2, 2)) return null
        val slot = u8(bytes[HEADER])
        val state = CompanionDirectState.entries.firstOrNull { it.wire == u8(bytes[HEADER + 1]) } ?: return null
        val generation = le(bytes).getLong(HEADER + 4).toULong()
        val peer = bytes.copyOfRange(HEADER + 12, HEADER + 12 + ID)
        val scope = bytes.copyOfRange(HEADER + 12 + ID, HEADER + 12 + 2 * ID)
        if (slot >= CONVERSATIONS) return null
        if (state == CompanionDirectState.EMPTY) {
            if (generation != 0uL || peer.any { it != 0.toByte() } || scope.any { it != 0.toByte() }) return null
            return CompanionDirectResult.Conversation(slot, state, 0uL, null)
        }
        val binding = CompanionDirectBinding(peer, scope).takeIf { it.valid() } ?: return null
        if ((state == CompanionDirectState.READY) != (generation != 0uL)) return null
        return CompanionDirectResult.Conversation(slot, state, generation, binding)
    }

    private fun bindingCommand(op: CompanionDirectOperation, binding: CompanionDirectBinding): ByteArray? {
        if (!binding.valid()) return null
        return header(HEADER + 2 * ID, op).also {
            binding.peer.copyInto(it, HEADER); binding.scope.copyInto(it, HEADER + ID)
        }
    }

    private fun poll(op: CompanionDirectOperation, slot: Int, generation: ULong, id: UInt): ByteArray? {
        if (slot !in 0 until CONVERSATIONS || generation == 0uL) return null
        return header(TEXT_HEADER, op).also {
            it[HEADER] = slot.toByte()
            le(it).putLong(HEADER + 4, generation.toLong()).putInt(HEADER + 12, id.toInt())
        }
    }

    private fun readBinding(bytes: ByteArray): CompanionDirectBinding? {
        if (bytes.size != HEADER + 2 * ID) return null
        return CompanionDirectBinding(bytes.copyOfRange(HEADER, HEADER + ID), bytes.copyOfRange(HEADER + ID, HEADER + 2 * ID))
            .takeIf { it.valid() }
    }

    private fun textRecord(op: CompanionDirectOperation, text: CompanionDirectText): ByteArray? {
        val body = text.text.encodeToByteArray()
        if (text.slot !in 0 until CONVERSATIONS || text.generation == 0uL ||
            body.isEmpty() || body.size > MAX_TEXT_BYTES || body.decodeToString() != text.text
        ) return null
        return header(TEXT_HEADER + body.size, op).also {
            it[HEADER] = text.slot.toByte()
            le(it).putLong(HEADER + 4, text.generation.toLong()).putInt(HEADER + 12, text.messageId.toInt())
            body.copyInto(it, TEXT_HEADER)
        }
    }

    private fun readText(bytes: ByteArray): CompanionDirectText? {
        if (bytes.size !in TEXT_HEADER + 1..TEXT_HEADER + MAX_TEXT_BYTES || !zero(bytes, HEADER + 1, 3)) return null
        val slot = u8(bytes[HEADER])
        val generation = le(bytes).getLong(HEADER + 4).toULong()
        if (slot >= CONVERSATIONS || generation == 0uL) return null
        val body = bytes.copyOfRange(TEXT_HEADER, bytes.size)
        val text = runCatching {
            Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(body)).toString()
        }.getOrNull() ?: return null
        return CompanionDirectText(slot, generation, le(bytes).getInt(HEADER + 12).toUInt(), text)
    }

    private fun operation(bytes: ByteArray): CompanionDirectOperation? {
        if (bytes.size !in HEADER..MAX_PAYLOAD_BYTES || !magic.indices.all { bytes[it] == magic[it] } ||
            bytes[4] != 1.toByte() || bytes[7] != 0.toByte()
        ) return null
        return CompanionDirectOperation.entries.firstOrNull { it.wire == u8(bytes[5]) }
    }

    private fun header(size: Int, op: CompanionDirectOperation) = ByteArray(size).also {
        magic.copyInto(it); it[4] = 1; it[5] = op.wire.toByte()
    }

    private fun le(bytes: ByteArray) = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
    private fun u8(value: Byte) = value.toInt() and 0xff
    private fun zero(bytes: ByteArray, from: Int, count: Int) = (from until from + count).all { bytes[it] == 0.toByte() }
}
