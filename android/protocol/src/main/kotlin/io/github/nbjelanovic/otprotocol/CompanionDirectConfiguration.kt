package io.github.nbjelanovic.otprotocol

import java.nio.ByteBuffer
import java.nio.ByteOrder

enum class CompanionDirectOperation(val wire: Int) {
    BEGIN(1), REVIEW(2), ACCEPT(3), DECLINE(4), FINISH(5), READ(6), END(7), BLOCK(8), UNBLOCK(9),
    READ_BLOCKED(10), SEND(11), RECEIVED(12), DELIVERY(13), LOCATION(14), COLLECTED(15),
    /** D-271: the board's approval slots, which replace every button press on the board. */
    APPROVAL(16), APPROVE(17), REJECT(18),
    /** D-271 checkpoint 2: people nearby. Names are claims (never authenticated); tokens commit to a key. */
    SEARCH(19), HEARD(20), ASK(21), OUTGOING(22), REQUESTS(23), ANSWER(24), START(25),
    /** D-295: Remove from contacts (the board forgets the trust) and "Only my contacts can ask to chat". */
    FORGET(26), CONTACTS_ONLY(27),
    /** D-296: start a chat again with a contact, with no search, also while either side is not discoverable. */
    AGAIN(28),
    /** D-309 (I-340): Block from Contacts without an open chat, by the device's key. */
    BLOCK_KEY(29),
    /** I-538: end a chat and keep its location link while either person shares; open such a chat again. */
    END_CHAT(30), REOPEN(31),
    /** I-563 (D-428): send an urgent text before the regular ones the board holds. */
    SEND_FIRST(32),
}

/** D-295 CONTACTS_ONLY: read the setting, or turn it off or on. */
enum class CompanionContactsOnlyAction(val wire: Int) { READ(0), OFF(1), ON(2) }

/** D-271 SEARCH: start or stop a search for people nearby. */
enum class CompanionSearchAction(val wire: Int) { START(1), STOP(2) }

/** D-271 ANSWER to a waiting request from a person nearby. */
enum class CompanionRequestAnswer(val wire: Int) { ACCEPT(1), NOT_NOW(2), MUTE(3) }

/** D-271 OUTGOING: this phone's request. ANSWERED: the pairing reached the picked key. */
enum class CompanionOutgoingState(val wire: Int) { WAITING(1), ANSWERED(2), NO_ANSWER(3) }

/** What a D-271 approval slot asks for (the board's ApprovalKind). Only BOARD_PAIR is opened today. */
enum class CompanionApprovalKind(val wire: Int) {
    CHAT_OUT(1), CHAT_IN(2), QR_SHARE(3), GROUP_QR(4), GROUP_PIN(5), GROUP_APPROVAL(6), BOARD_PAIR(7), POST_CHECK(8),
}

/** Same order as the board's DirectResult. */
enum class CompanionDirectStatus(val wire: Int) {
    OK(0), BUSY(1), REFUSED(2), BLOCKED(3), FULL(4), EXPIRED(5), STALE(6), UNAVAILABLE(7),
    /** I-414: the other person declined this chat by code. */
    DECLINED(8),
    /** I-539: the other device did not know this code. The attempt is over. */
    WRONG_CODE(9),
    /** I-539: a device that cannot prove the code answered with it. The attempt is over. */
    OTHER_NEEDS_UPDATE(10),
    /** I-539: too many wrong codes; chats by code wait. People nearby still works. */
    TRY_LATER(11),
    ;

    /** The code's own answers come only from the steps of a chat by code that can find them out. */
    internal fun answers(op: CompanionDirectOperation): Boolean = when (this) {
        WRONG_CODE -> op == CompanionDirectOperation.REVIEW || op == CompanionDirectOperation.ACCEPT ||
            op == CompanionDirectOperation.FINISH
        OTHER_NEEDS_UPDATE -> op == CompanionDirectOperation.REVIEW
        TRY_LATER -> op == CompanionDirectOperation.BEGIN
        else -> true
    }
}

enum class CompanionDirectState(val wire: Int) {
    EMPTY(0), WAITING_FOR_PEER(1), ACCEPTED(2), READY(3), ENDING(4),
    /** I-538: the chat has ended and at least one of the two still shares location. Not a chat to list. */
    ENDED(5),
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
    /** [peopleNearby]: this begin is for a people-nearby start (wire role 3 or 4); the board refuses it without one. */
    data class Begin(val role: CompanionDirectRole, val code: Int, val peopleNearby: Boolean = false) :
        CompanionDirectCommand
    data object Review : CompanionDirectCommand
    data class Accept(val binding: CompanionDirectBinding) : CompanionDirectCommand
    data object Decline : CompanionDirectCommand
    data class Finish(val binding: CompanionDirectBinding) : CompanionDirectCommand
    data class Read(val slot: Int) : CompanionDirectCommand
    /**
     * [keepLocation] (I-538): the chat ends and its location link stays while either person shares; without it the
     * board deletes the chat's keys at once.
     */
    data class End(val binding: CompanionDirectBinding, val keepLocation: Boolean = false) : CompanionDirectCommand
    /** I-538: open an ended chat again, without pairing. OK; STALE: no ended chat with that binding. */
    data class Reopen(val binding: CompanionDirectBinding) : CompanionDirectCommand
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
    /** I-563: as [Send], for an urgent text; only to a device with [CompanionFeature.SEND_FIRST]. */
    data class SendFirst(val text: CompanionDirectText) : CompanionDirectCommand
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
    /** D-271: start or stop a search for people nearby. OK; BUSY: the board's probe limit (6 per 10 minutes). */
    data class Search(val action: CompanionSearchAction) : CompanionDirectCommand
    /** D-271: read the person heard at [index] (0-15). OK: [CompanionDirectResult.Heard]; BUSY: no entry. */
    data class ReadHeard(val index: Int) : CompanionDirectCommand
    /**
     * D-271: ask a person the current search heard, with the card's probe ID, salt and token
     * ([CompanionDirectResult.Heard.ask]). OK: the request is out; STALE: not a person this search heard;
     * REFUSED: no public name; BUSY: no secure random bytes yet.
     */
    class Ask(probe: ByteArray, salt: ByteArray, token: ByteArray) : CompanionDirectCommand {
        private val p = probe.copyOf()
        private val s = salt.copyOf()
        private val t = token.copyOf()
        val probe: ByteArray get() = p.copyOf()
        val salt: ByteArray get() = s.copyOf()
        val token: ByteArray get() = t.copyOf()
        override fun equals(other: Any?) = other is Ask && p.contentEquals(other.p) && s.contentEquals(other.s) &&
            t.contentEquals(other.t)
        override fun hashCode() = listOf(p.contentHashCode(), s.contentHashCode(), t.contentHashCode()).hashCode()
        override fun toString() = "Ask(redacted)"
    }
    /** D-271: read this phone's request. OK: [CompanionDirectResult.Outgoing]; BUSY: no request. */
    data object ReadOutgoing : CompanionDirectCommand
    /** D-271: read the waiting request at [index] (0-2). OK: [CompanionDirectResult.Request]; BUSY: no entry. */
    data class ReadRequest(val index: Int) : CompanionDirectCommand
    /**
     * D-271: answer the waiting request [requestId]. OK; STALE: no such waiting request; BUSY: the last accepted
     * pairing has not started yet.
     */
    data class Answer(val requestId: UInt, val answer: CompanionRequestAnswer) : CompanionDirectCommand
    /** D-271: read a pairing to start now. OK: [CompanionDirectResult.PairingStart]; BUSY: none. */
    data object ReadStart : CompanionDirectCommand
    /**
     * D-295 Remove from contacts: the board no longer trusts [peer]. OK (also when it did not); REFUSED: a chat
     * with it is still on the board; UNAVAILABLE: not saved.
     */
    class Forget(peer: ByteArray) : CompanionDirectCommand {
        private val key = peer.copyOf()
        val peer: ByteArray get() = key.copyOf()
        override fun equals(other: Any?) = other is Forget && key.contentEquals(other.key)
        override fun hashCode() = key.contentHashCode()
        override fun toString() = "Forget(redacted)"
    }
    /**
     * D-296: start a chat again with the contact [peer], straight to its device (no search), tagged with the
     * pair's contact secret; also while either side is not discoverable. Then poll as after [Ask]. OK: the
     * request is out; STALE: not a contact this board can start again with; REFUSED: no public name; BUSY: no
     * secure random bytes yet.
     */
    class Again(peer: ByteArray) : CompanionDirectCommand {
        private val key = peer.copyOf()
        val peer: ByteArray get() = key.copyOf()
        override fun equals(other: Any?) = other is Again && key.contentEquals(other.key)
        override fun hashCode() = key.contentHashCode()
        override fun toString() = "Again(redacted)"
    }
    /**
     * D-309 (I-340): block the device [peer] from Contacts, without an open chat. With a chat with it, that chat is
     * blocked; without one, a contact of the device is. OK (also when blocked already); REFUSED: a device the device
     * does not know; FULL: the block list is full; UNAVAILABLE: not saved.
     */
    class BlockKey(peer: ByteArray) : CompanionDirectCommand {
        private val key = peer.copyOf()
        val peer: ByteArray get() = key.copyOf()
        override fun equals(other: Any?) = other is BlockKey && key.contentEquals(other.key)
        override fun hashCode() = key.contentHashCode()
        override fun toString() = "BlockKey(redacted)"
    }
    /** D-295: read or set "Only my contacts can ask to chat". OK: [CompanionDirectResult.ContactsOnly]. */
    data class ContactsOnly(val action: CompanionContactsOnlyAction) : CompanionDirectCommand
}

sealed interface CompanionDirectResult {
    val status: CompanionDirectStatus

    /**
     * Status-only reply to BEGIN, ACCEPT, DECLINE, FINISH, END, BLOCK, UNBLOCK, SEND, or any refusal.
     * For RECEIVED, BUSY means nothing new yet; for both polls, STALE means read the conversation again.
     * D-271: also the reply to SEARCH, ASK and ANSWER, and BUSY (nothing held) to HEARD, OUTGOING, REQUESTS, START.
     */
    data class Plain(val operation: CompanionDirectOperation, override val status: CompanionDirectStatus) :
        CompanionDirectResult
    data class Reviewed(val binding: CompanionDirectBinding) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
    }
    /**
     * D-287: [peerName] is the other device's own public name as its board sent it inside this chat's authenticated
     * session (accepted or Ready chats only); null when the board holds none (none came yet, or a device on older
     * firmware, which sends none). The board took it within the public-name rules; the app decides what it shows.
     */
    data class Conversation(
        val slot: Int,
        val state: CompanionDirectState,
        val generation: ULong,
        val binding: CompanionDirectBinding?,
        val peerName: String? = null,
    ) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
        override fun toString() =
            "Conversation(slot=$slot, state=$state, generation=$generation, named=${peerName != null}, redacted)"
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
     * Requirement 7: the peer's latest position. [current] is false once it is 750 s old (stale); the board drops
     * it at 1200 s (D-288: 2.5 and 4 sharing intervals of 5 minutes). Coordinates are degrees times 10^4. Never
     * log them: toString is redacted.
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
    /**
     * D-271: a person the current search heard: its [index], the reply's [flags], the one-time commitment (probe
     * ID, salt, token) and the claimed [name] (never authenticated). Ask them with [ask].
     */
    class Heard(val index: Int, val flags: Int, probe: ByteArray, salt: ByteArray, token: ByteArray, val name: String) :
        CompanionDirectResult {
        private val p = probe.copyOf()
        private val s = salt.copyOf()
        private val t = token.copyOf()
        val probe: ByteArray get() = p.copyOf()
        val salt: ByteArray get() = s.copyOf()
        val token: ByteArray get() = t.copyOf()
        override val status get() = CompanionDirectStatus.OK
        fun ask() = CompanionDirectCommand.Ask(p, s, t)
        override fun equals(other: Any?) = other is Heard && index == other.index && flags == other.flags &&
            name == other.name && p.contentEquals(other.p) && s.contentEquals(other.s) && t.contentEquals(other.t)
        override fun hashCode() = listOf(index, flags, name, t.contentHashCode()).hashCode()
        override fun toString() = "Heard(index=$index, redacted)"
    }
    /** D-271: the state of this phone's request. */
    data class Outgoing(val state: CompanionOutgoingState) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
    }
    /** D-271: a waiting request from a person nearby, with its claimed [name] and the time left. */
    data class Request(val index: Int, val requestId: UInt, val remainingMs: UInt, val name: String) :
        CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
        fun answer(answer: CompanionRequestAnswer) = CompanionDirectCommand.Answer(requestId, answer)
        override fun toString() = "Request(index=$index, remainingMs=$remainingMs, redacted)"
    }
    /**
     * D-271: a pairing to start now with the other side's claimed [name]. The phone then sends [begin] (BEGIN with
     * this role and code).
     */
    data class PairingStart(
        val role: CompanionDirectRole,
        val code: Int,
        val remainingMs: UInt,
        val name: String,
        /**
         * D-295: this pairing starts a chat again with a contact; the phone runs it without asking. D-296: the
         * side that asked gets no [name] (empty); its phone has the contact's name.
         */
        val again: Boolean = false,
    ) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
        fun begin() = CompanionDirectCommand.Begin(role, code, peopleNearby = true)
        override fun toString() = "PairingStart(role=$role, again=$again, remainingMs=$remainingMs, redacted)"
    }
    /** D-295: "Only my contacts can ask to chat" as the board holds it. */
    data class ContactsOnly(val on: Boolean) : CompanionDirectResult {
        override val status get() = CompanionDirectStatus.OK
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
    /** What a text record may hold on the wire (the board's codec, D-024's 90). */
    const val MAX_TEXT_BYTES = 90
    /** D-309 (I-030): what the app lets a person send in one text, 86 bytes, so it fits one radio frame. */
    const val SEND_TEXT_BYTES = OtxtPayloadCodec.SEND_TEXT_UTF8_BYTES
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
    /** The board's pin ages (V1_LOCATION_SHARING.md): current below 750 s (2.5 intervals), gone at 1200 s (4). */
    const val PIN_STALE_SECONDS = 750u
    const val PIN_REMOVE_SECONDS = 1200u
    /** D-271 approval slots. */
    const val ATTEMPT_BYTES = 16
    const val APPROVAL_WINDOW_MS = 300_000u
    private const val REJECT_BYTES = HEADER + ATTEMPT_BYTES
    private const val APPROVE_BYTES = HEADER + ATTEMPT_BYTES + 4 + 2 * ID
    private const val APPROVAL_RESULT = HEADER + ATTEMPT_BYTES + 8 + 3 * ID
    /** D-271 checkpoint 2: people nearby. */
    const val HEARD_ENTRIES = 16
    const val REQUEST_ENTRIES = 3
    const val PROBE_BYTES = 4
    const val SALT_BYTES = 8
    const val TOKEN_BYTES = 10
    const val NAME_BYTES = 20
    const val REQUEST_NAME_BYTES = 13
    /** D-287: the longest other-device name a read carries (the rest of the payload after the binding). */
    const val PEER_NAME_BYTES = MAX_PAYLOAD_BYTES - (8 + 12 + 2 * CompanionDirectBinding.ID_BYTES)
    /** D-110: the human wait for a request; OD-6: the machine exchange of a started pairing. */
    const val REQUEST_WINDOW_MS = 300_000u
    const val PAIRING_WINDOW_MS = 120_000u
    private const val SEARCH_BYTES = HEADER + 4
    private const val ASK_BYTES = HEADER + 24
    private const val ANSWER_BYTES = HEADER + 8
    private const val HEARD_RESULT = HEADER + 48
    private const val OUTGOING_RESULT = HEADER + 4
    private const val REQUEST_RESULT = HEADER + 28
    private const val START_RESULT = HEADER + 32
    private const val CONTACTS_ONLY_BYTES = HEADER + 4
    private val magic = "OTDC".encodeToByteArray()

    fun encode(command: CompanionDirectCommand): ByteArray? = when (command) {
        is CompanionDirectCommand.Begin ->
            if (command.code !in CODE_MIN..CODE_MAX) null
            else header(HEADER + 5, CompanionDirectOperation.BEGIN).also {
                it[HEADER] = (command.role.wire + if (command.peopleNearby) 2 else 0).toByte()
                le(it).putInt(HEADER + 1, command.code)
            }
        CompanionDirectCommand.Review -> header(HEADER, CompanionDirectOperation.REVIEW)
        CompanionDirectCommand.Decline -> header(HEADER, CompanionDirectOperation.DECLINE)
        is CompanionDirectCommand.Accept -> bindingCommand(CompanionDirectOperation.ACCEPT, command.binding)
        is CompanionDirectCommand.Finish -> bindingCommand(CompanionDirectOperation.FINISH, command.binding)
        is CompanionDirectCommand.End -> bindingCommand(
            if (command.keepLocation) CompanionDirectOperation.END_CHAT else CompanionDirectOperation.END, command.binding)
        is CompanionDirectCommand.Reopen -> bindingCommand(CompanionDirectOperation.REOPEN, command.binding)
        is CompanionDirectCommand.Block -> bindingCommand(CompanionDirectOperation.BLOCK, command.binding)
        is CompanionDirectCommand.Unblock -> command.peer.takeIf { it.size == ID && it.any { b -> b != 0.toByte() } }
            ?.let { peer -> header(HEADER + ID, CompanionDirectOperation.UNBLOCK).also { peer.copyInto(it, HEADER) } }
        is CompanionDirectCommand.Read -> if (command.slot !in 0 until CONVERSATIONS) null
            else header(HEADER + 1, CompanionDirectOperation.READ).also { it[HEADER] = command.slot.toByte() }
        is CompanionDirectCommand.ReadBlocked -> if (command.slot !in 0 until BLOCKED) null
            else header(HEADER + 1, CompanionDirectOperation.READ_BLOCKED).also { it[HEADER] = command.slot.toByte() }
        is CompanionDirectCommand.Send -> textRecord(CompanionDirectOperation.SEND, command.text)
        is CompanionDirectCommand.SendFirst -> textRecord(CompanionDirectOperation.SEND_FIRST, command.text)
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
        is CompanionDirectCommand.Search ->
            header(SEARCH_BYTES, CompanionDirectOperation.SEARCH).also { it[HEADER] = command.action.wire.toByte() }
        is CompanionDirectCommand.ReadHeard -> if (command.index !in 0 until HEARD_ENTRIES) null
            else header(HEADER + 1, CompanionDirectOperation.HEARD).also { it[HEADER] = command.index.toByte() }
        is CompanionDirectCommand.Ask -> {
            val probe = command.probe
            val salt = command.salt
            val token = command.token
            if (probe.size != PROBE_BYTES || salt.size != SALT_BYTES || token.size != TOKEN_BYTES || !token.nonzero()) null
            else header(ASK_BYTES, CompanionDirectOperation.ASK).also {
                probe.copyInto(it, HEADER)
                salt.copyInto(it, HEADER + PROBE_BYTES)
                token.copyInto(it, HEADER + PROBE_BYTES + SALT_BYTES)
            }
        }
        CompanionDirectCommand.ReadOutgoing -> header(HEADER, CompanionDirectOperation.OUTGOING)
        is CompanionDirectCommand.ReadRequest -> if (command.index !in 0 until REQUEST_ENTRIES) null
            else header(HEADER + 1, CompanionDirectOperation.REQUESTS).also { it[HEADER] = command.index.toByte() }
        is CompanionDirectCommand.Answer -> if (command.requestId == 0u) null
            else header(ANSWER_BYTES, CompanionDirectOperation.ANSWER).also {
                le(it).putInt(HEADER, command.requestId.toInt())
                it[HEADER + 4] = command.answer.wire.toByte()
            }
        CompanionDirectCommand.ReadStart -> header(HEADER, CompanionDirectOperation.START)
        is CompanionDirectCommand.BlockKey -> command.peer.takeIf { it.size == ID && it.any { b -> b != 0.toByte() } }
            ?.let { peer -> header(HEADER + ID, CompanionDirectOperation.BLOCK_KEY).also { peer.copyInto(it, HEADER) } }
        is CompanionDirectCommand.Again -> command.peer.takeIf { it.size == ID && it.any { b -> b != 0.toByte() } }
            ?.let { peer -> header(HEADER + ID, CompanionDirectOperation.AGAIN).also { peer.copyInto(it, HEADER) } }
        is CompanionDirectCommand.Forget -> command.peer.takeIf { it.size == ID && it.any { b -> b != 0.toByte() } }
            ?.let { peer -> header(HEADER + ID, CompanionDirectOperation.FORGET).also { peer.copyInto(it, HEADER) } }
        is CompanionDirectCommand.ContactsOnly ->
            header(CONTACTS_ONLY_BYTES, CompanionDirectOperation.CONTACTS_ONLY).also { it[HEADER] = command.action.wire.toByte() }
    }

    fun decodeCommand(bytes: ByteArray): CompanionDirectCommand? {
        val op = operation(bytes) ?: return null
        if (bytes[6] != 0.toByte()) return null
        val command = when (op) {
            CompanionDirectOperation.BEGIN -> {
                if (bytes.size != HEADER + 5) return null
                val wire = u8(bytes[HEADER])
                val people = wire == 3 || wire == 4
                val role = CompanionDirectRole.entries.firstOrNull { it.wire == if (people) wire - 2 else wire }
                    ?: return null
                CompanionDirectCommand.Begin(role, le(bytes).getInt(HEADER + 1), people)
            }
            CompanionDirectOperation.REVIEW -> CompanionDirectCommand.Review.takeIf { bytes.size == HEADER }
            CompanionDirectOperation.DECLINE -> CompanionDirectCommand.Decline.takeIf { bytes.size == HEADER }
            CompanionDirectOperation.ACCEPT -> readBinding(bytes)?.let { CompanionDirectCommand.Accept(it) }
            CompanionDirectOperation.FINISH -> readBinding(bytes)?.let { CompanionDirectCommand.Finish(it) }
            CompanionDirectOperation.END -> readBinding(bytes)?.let { CompanionDirectCommand.End(it) }
            CompanionDirectOperation.END_CHAT -> readBinding(bytes)?.let { CompanionDirectCommand.End(it, keepLocation = true) }
            CompanionDirectOperation.REOPEN -> readBinding(bytes)?.let { CompanionDirectCommand.Reopen(it) }
            CompanionDirectOperation.BLOCK -> readBinding(bytes)?.let { CompanionDirectCommand.Block(it) }
            CompanionDirectOperation.UNBLOCK ->
                if (bytes.size != HEADER + ID) null
                else CompanionDirectCommand.Unblock(bytes.copyOfRange(HEADER, HEADER + ID))
            CompanionDirectOperation.READ ->
                if (bytes.size != HEADER + 1) null else CompanionDirectCommand.Read(u8(bytes[HEADER]))
            CompanionDirectOperation.READ_BLOCKED ->
                if (bytes.size != HEADER + 1) null else CompanionDirectCommand.ReadBlocked(u8(bytes[HEADER]))
            CompanionDirectOperation.SEND -> readText(bytes)?.let { CompanionDirectCommand.Send(it) }
            CompanionDirectOperation.SEND_FIRST -> readText(bytes)?.let { CompanionDirectCommand.SendFirst(it) }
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
            // D-271 checkpoint 2. Reserved bytes are checked by the canonical re-encode below.
            CompanionDirectOperation.SEARCH -> {
                if (bytes.size != SEARCH_BYTES) return null
                CompanionSearchAction.entries.firstOrNull { it.wire == u8(bytes[HEADER]) }
                    ?.let { CompanionDirectCommand.Search(it) }
            }
            CompanionDirectOperation.HEARD ->
                if (bytes.size != HEADER + 1) null else CompanionDirectCommand.ReadHeard(u8(bytes[HEADER]))
            CompanionDirectOperation.ASK -> {
                if (bytes.size != ASK_BYTES) return null
                val salt = HEADER + PROBE_BYTES
                val token = salt + SALT_BYTES
                if (!zero(bytes, token + TOKEN_BYTES, 2)) return null
                CompanionDirectCommand.Ask(bytes.copyOfRange(HEADER, salt), bytes.copyOfRange(salt, token),
                    bytes.copyOfRange(token, token + TOKEN_BYTES))
            }
            CompanionDirectOperation.OUTGOING -> CompanionDirectCommand.ReadOutgoing.takeIf { bytes.size == HEADER }
            CompanionDirectOperation.REQUESTS ->
                if (bytes.size != HEADER + 1) null else CompanionDirectCommand.ReadRequest(u8(bytes[HEADER]))
            CompanionDirectOperation.ANSWER -> {
                if (bytes.size != ANSWER_BYTES) return null
                val answer = CompanionRequestAnswer.entries.firstOrNull { it.wire == u8(bytes[HEADER + 4]) } ?: return null
                CompanionDirectCommand.Answer(le(bytes).getInt(HEADER).toUInt(), answer)
            }
            CompanionDirectOperation.START -> CompanionDirectCommand.ReadStart.takeIf { bytes.size == HEADER }
            CompanionDirectOperation.BLOCK_KEY ->
                if (bytes.size != HEADER + ID) null
                else CompanionDirectCommand.BlockKey(bytes.copyOfRange(HEADER, HEADER + ID))
            CompanionDirectOperation.AGAIN ->
                if (bytes.size != HEADER + ID) null
                else CompanionDirectCommand.Again(bytes.copyOfRange(HEADER, HEADER + ID))
            CompanionDirectOperation.FORGET ->
                if (bytes.size != HEADER + ID) null
                else CompanionDirectCommand.Forget(bytes.copyOfRange(HEADER, HEADER + ID))
            CompanionDirectOperation.CONTACTS_ONLY -> {
                if (bytes.size != CONTACTS_ONLY_BYTES) return null
                CompanionContactsOnlyAction.entries.firstOrNull { it.wire == u8(bytes[HEADER]) }
                    ?.let { CompanionDirectCommand.ContactsOnly(it) }
            }
        } ?: return null
        // Canonical form only: the same bytes must come back.
        return command.takeIf { encode(it)?.contentEquals(bytes) == true }
    }

    fun decodeResult(bytes: ByteArray): CompanionDirectResult? {
        val op = operation(bytes) ?: return null
        val status = CompanionDirectStatus.entries.firstOrNull { it.wire == u8(bytes[6]) } ?: return null
        if (!status.answers(op)) return null
        val event = op == CompanionDirectOperation.RECEIVED || op == CompanionDirectOperation.DELIVERY ||
            op == CompanionDirectOperation.LOCATION
        if (status != CompanionDirectStatus.OK || bytes.size == HEADER) {
            if (bytes.size != HEADER) return null
            val needsBody = op == CompanionDirectOperation.REVIEW || op == CompanionDirectOperation.READ ||
                op == CompanionDirectOperation.READ_BLOCKED || op == CompanionDirectOperation.APPROVAL || event ||
                op == CompanionDirectOperation.HEARD || op == CompanionDirectOperation.OUTGOING ||
                op == CompanionDirectOperation.REQUESTS || op == CompanionDirectOperation.START ||
                op == CompanionDirectOperation.CONTACTS_ONLY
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
            CompanionDirectOperation.HEARD -> readHeard(bytes)
            CompanionDirectOperation.OUTGOING -> {
                if (bytes.size != OUTGOING_RESULT || !zero(bytes, HEADER + 1, 3)) return null
                CompanionOutgoingState.entries.firstOrNull { it.wire == u8(bytes[HEADER]) }
                    ?.let { CompanionDirectResult.Outgoing(it) }
            }
            CompanionDirectOperation.REQUESTS -> readRequest(bytes)
            CompanionDirectOperation.START -> readStart(bytes)
            CompanionDirectOperation.CONTACTS_ONLY -> {
                if (bytes.size != CONTACTS_ONLY_BYTES || !zero(bytes, HEADER + 1, 3)) return null
                when (u8(bytes[HEADER])) {
                    0 -> CompanionDirectResult.ContactsOnly(false)
                    1 -> CompanionDirectResult.ContactsOnly(true)
                    else -> null
                }
            }
            else -> null
        }
    }

    // D-271: index, flags, name size, 1 reserved, probe ID 4, salt 8, token 10, 2 reserved, name 20.
    private fun readHeard(bytes: ByteArray): CompanionDirectResult.Heard? {
        if (bytes.size != HEARD_RESULT || bytes[HEADER + 3] != 0.toByte() || !zero(bytes, HEADER + 26, 2)) return null
        val index = u8(bytes[HEADER])
        val salt = HEADER + 4 + PROBE_BYTES
        val token = salt + SALT_BYTES
        val tokenBytes = bytes.copyOfRange(token, token + TOKEN_BYTES)
        if (index >= HEARD_ENTRIES || !tokenBytes.nonzero()) return null
        val name = claimedName(bytes, HEADER + 28, u8(bytes[HEADER + 2]), NAME_BYTES, NAME_BYTES) ?: return null
        return CompanionDirectResult.Heard(index, u8(bytes[HEADER + 1]), bytes.copyOfRange(HEADER + 4, salt),
            bytes.copyOfRange(salt, token), tokenBytes, name)
    }

    // D-271: index, name size, 2 reserved, request id, remaining ms, name 13, 3 reserved.
    private fun readRequest(bytes: ByteArray): CompanionDirectResult.Request? {
        if (bytes.size != REQUEST_RESULT || !zero(bytes, HEADER + 2, 2) ||
            !zero(bytes, HEADER + 12 + REQUEST_NAME_BYTES, 3)
        ) return null
        val index = u8(bytes[HEADER])
        val id = le(bytes).getInt(HEADER + 4).toUInt()
        val remaining = le(bytes).getInt(HEADER + 8).toUInt()
        if (index >= REQUEST_ENTRIES || id == 0u || remaining > REQUEST_WINDOW_MS) return null
        val name = claimedName(bytes, HEADER + 12, u8(bytes[HEADER + 1]), REQUEST_NAME_BYTES, REQUEST_NAME_BYTES)
            ?: return null
        return CompanionDirectResult.Request(index, id, remaining, name)
    }

    // D-271: role, name size, again (D-295), 1 reserved, code, remaining ms, the other side's claimed name 20.
    private fun readStart(bytes: ByteArray): CompanionDirectResult.PairingStart? {
        if (bytes.size != START_RESULT || bytes[HEADER + 3] != 0.toByte() || u8(bytes[HEADER + 2]) > 1) return null
        val role = CompanionDirectRole.entries.firstOrNull { it.wire == u8(bytes[HEADER]) } ?: return null
        val code = le(bytes).getInt(HEADER + 4)
        val remaining = le(bytes).getInt(HEADER + 8).toUInt()
        if (code !in CODE_MIN..CODE_MAX || remaining > PAIRING_WINDOW_MS) return null
        val again = bytes[HEADER + 2] == 1.toByte()
        val nameSize = u8(bytes[HEADER + 1])
        val name = if (again && nameSize == 0 && zero(bytes, HEADER + 12, NAME_BYTES)) ""
        else claimedName(bytes, HEADER + 12, nameSize, NAME_BYTES, NAME_BYTES) ?: return null
        return CompanionDirectResult.PairingStart(role, code, remaining, name, again = again)
    }

    /**
     * A claimed name (never authenticated): 1 to [max] bytes of well-formed UTF-8 without C0 or C1 controls or
     * DEL, zero padded to its [field]. The board's name_valid, byte for byte.
     */
    private fun claimedName(bytes: ByteArray, from: Int, size: Int, max: Int, field: Int): String? {
        if (size !in 1..max || !zero(bytes, from + size, field - size)) return null
        val end = from + size
        var i = from
        while (i < end) {
            val first = u8(bytes[i++])
            var c: Int
            val more: Int
            val minimum: Int
            when (first) {
                in 0x00..0x7f -> { c = first; more = 0; minimum = 0 }
                in 0xc2..0xdf -> { c = first and 0x1f; more = 1; minimum = 0x80 }
                in 0xe0..0xef -> { c = first and 0x0f; more = 2; minimum = 0x800 }
                in 0xf0..0xf4 -> { c = first and 0x07; more = 3; minimum = 0x10000 }
                else -> return null
            }
            if (more > end - i) return null
            repeat(more) {
                val next = u8(bytes[i++])
                if ((next and 0xc0) != 0x80) return null
                c = (c shl 6) or (next and 0x3f)
            }
            if (c < minimum || c > 0x10ffff || c in 0xd800..0xdfff || c < 0x20 || c in 0x7f..0x9f) return null
        }
        return String(bytes, from, size, Charsets.UTF_8)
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
        if (slot >= CONVERSATIONS || generation == 0uL || age >= PIN_REMOVE_SECONDS || current != (age < PIN_STALE_SECONDS) ||
            latitude !in -900_000..900_000 || longitude !in -1_800_000..1_800_000
        ) return null
        return CompanionDirectResult.Location(slot, generation, current, age, latitude, longitude)
    }

    // Slot, state, name size (D-287), 1 reserved, generation, binding, then the other device's name (0 to 44 bytes).
    // A board on older firmware always sends name size 0 and no name.
    private fun readConversation(bytes: ByteArray): CompanionDirectResult.Conversation? {
        if (bytes.size < READ_RESULT) return null
        val nameSize = u8(bytes[HEADER + 2])
        if (nameSize > PEER_NAME_BYTES || bytes.size != READ_RESULT + nameSize || bytes[HEADER + 3] != 0.toByte()) return null
        val slot = u8(bytes[HEADER])
        val state = CompanionDirectState.entries.firstOrNull { it.wire == u8(bytes[HEADER + 1]) } ?: return null
        val generation = le(bytes).getLong(HEADER + 4).toULong()
        val peer = bytes.copyOfRange(HEADER + 12, HEADER + 12 + ID)
        val scope = bytes.copyOfRange(HEADER + 12 + ID, HEADER + 12 + 2 * ID)
        if (slot >= CONVERSATIONS) return null
        if (state == CompanionDirectState.EMPTY) {
            if (generation != 0uL || nameSize != 0 || peer.any { it != 0.toByte() } || scope.any { it != 0.toByte() }) return null
            return CompanionDirectResult.Conversation(slot, state, 0uL, null)
        }
        val binding = CompanionDirectBinding(peer, scope).takeIf { it.valid() } ?: return null
        // An ended chat may have live keys (its location goes on) or none since the board started.
        if (state != CompanionDirectState.ENDED && (state == CompanionDirectState.READY) != (generation != 0uL)) return null
        val name = if (nameSize == 0) null else {
            if (state != CompanionDirectState.ACCEPTED && state != CompanionDirectState.READY &&
                state != CompanionDirectState.ENDED) return null
            claimedName(bytes, READ_RESULT, nameSize, PEER_NAME_BYTES, nameSize) ?: return null
        }
        return CompanionDirectResult.Conversation(slot, state, generation, binding, name)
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
