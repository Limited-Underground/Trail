package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionFeature
import io.github.nbjelanovic.otprotocol.CompanionApprovalKind
import io.github.nbjelanovic.otprotocol.CompanionContactsOnlyAction
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import io.github.nbjelanovic.otprotocol.CompanionRequestAnswer
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactNames
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailNameSkeleton
import io.github.nbjelanovic.otprotocol.MeshTrailPublicName
import java.security.SecureRandom

/**
 * App task 6 (A6, F9): chats outside a group. A chat starts with an in-person code (D-230): one phone
 * shows it (Start a chat), the other types it (Enter code); both devices then show each other's ID and
 * each person holds the device button. The board owns consent, keys and delivery (OTDC on profile 5);
 * the phone asks, because the board has no push.
 */
/** #462 review: a device's key as the notice tag. */
internal fun peerHex(peer: ByteArray) = peer.joinToString("") { "%02x".format(it) }

internal object V1DirectChatRules {
    /** Codes are six digits so they read out and type easily (the board takes 1..999999). */
    const val CODE_DIGITS = 6
    const val CODE_MIN = 100_000
    const val CODE_MAX = 999_999
    const val HISTORY_LIMIT = 200
    /** Ask a Ready chat for the other person's position every this many polls (about 9 s). */
    const val LOCATION_EVERY_TICKS = 3

    fun parseCode(value: String): Int? {
        val digits = value.filter { !it.isWhitespace() }
        if (digits.length != CODE_DIGITS || !digits.all { it in '0'..'9' }) return null
        return digits.toInt().takeIf { it in CODE_MIN..CODE_MAX }
    }

    /** "123 456": easier to read out. */
    fun showCode(code: Int) = code.toString().padStart(CODE_DIGITS, '0').chunked(3).joinToString(" ")

    /** OT-0454: a notice that names the texts it is about, like the group chat's. */
    fun unsent(reason: String, texts: List<String>): String =
        reason + (if (texts.size == 1) " Your message: " else " Your messages: ") + texts.joinToString(", ") { "“$it”" }

    fun refusal(text: String): String? = when {
        text.isBlank() -> "Enter a message before sending."
        text.any { it.isISOControl() && it != '\n' } -> "This message contains text MeshTrail can't read."
        text.encodeToByteArray().size > CompanionDirectConfigurationCodec.SEND_TEXT_BYTES -> "Shorten your message before sending."
        else -> null
    }

    fun counter(text: String) = "${text.encodeToByteArray().size}/${CompanionDirectConfigurationCodec.SEND_TEXT_BYTES}"

    /** I-330: shown when a Send was turned away and no reason came with it (the app between screens, say). */
    const val NOT_SENT = "Not sent. Try again in a moment."
    /** The device was busy with an earlier text; it goes again by itself (I-627: [V1DirectChatStore.stillSendingOver]). */
    const val STILL_SENDING = "Your device is still sending. MeshTrail will send it in a moment."

    /** I-254: a minute into a chat by code with no device found. */
    const val CODE_NOT_FOUND_TYPED = "No device with this code found yet. Check the code."
    const val CODE_NOT_FOUND_SHOWN = "No device with this code found yet. Check the other person typed this code."
    /** I-332: an action the person tapped (End chat, Block and the like) that could not go to the device. */
    const val ACTION_NOT_CONNECTED = "Your device isn't connected. Try again when it is."
    const val ACTION_APP_BUSY = "MeshTrail was busy. Try again."
    /** D-354: the version check found the app or the device must be updated first. */
    const val ACTION_UPDATE_NEEDED = "Not done: the app or your device needs an update first."
    /** I-332: an Approve or Reject that waited its turn while the device's request changed or closed. */
    const val APPROVAL_CHANGED = "That request is no longer open."
    /** I-388: an End chat or Block the link dropped before the device confirmed it; the chat stays as it was. */
    const val END_NOT_SENT = "Not sent: the chat was not ended. Try again when your device is connected."
    const val BLOCK_NOT_SENT = "Not sent: the device was not blocked. Try again when your device is connected."

    /** What the chat says under its messages: the app's reason, or [NOT_SENT] after a Send turned away without one. */
    fun notice(state: V1DirectChatState, chat: CompanionDirectBinding, sendRefused: Boolean): String? =
        state.noticeFor(chat) ?: NOT_SENT.takeIf { sendRefused }

    /**
     * D-287: what a chat is called: the other device's own name ([peerName]) when there is one, else, as before,
     * "Chat with" its Device ID (a device on older firmware sends no name).
     */
    fun name(binding: CompanionDirectBinding, known: String? = null): String =
        known?.takeIf { it.isNotEmpty() } ?: "Chat with ${binding.peerCheckCode()}"

    /**
     * D-287 (DESIGN.md 3.4, 5.1): the other device's own name for a chat, or null for its Device ID. The contact
     * memory's name comes first: the one the device sent inside the chat's authenticated session, and its later ones
     * (D-423, [V1ContactMemory.takeName]); one that looks like another contact's is shown beside the name the person
     * knows ([MeshTrailContactNames.shown]), so a device cannot rename itself into another contact. Else (nothing
     * remembered yet) the name its board reports now, [deviceName]. A nickname (D-290) is the screens' and goes
     * before both; [nickname]: the other contacts' ones, which a changed name is compared with too.
     */
    fun peerName(binding: CompanionDirectBinding, deviceName: String?, contacts: List<MeshTrailContact>,
        nickname: (ByteArray) -> String? = { null }): String? =
        contacts.firstOrNull { it.sameKey(binding.peer) }?.takeIf { it.name.isNotEmpty() }
            ?.let { MeshTrailContactNames.shown(it, contacts, nickname) }
            ?: deviceName?.takeIf { it.isNotEmpty() }

    /**
     * D-423: the chat's texts with its name changes between them, by time. A change older than the texts still shown
     * of a long chat is left out with them.
     */
    fun history(messages: List<V1DirectMessage>, names: List<V1DirectNameLine>): List<V1DirectHistoryItem> {
        val from = if (messages.size < HISTORY_LIMIT) Long.MIN_VALUE else messages.first().atMillis
        val shown = ArrayList<V1DirectHistoryItem>(messages.map(V1DirectHistoryItem::Text))
        for (line in names) if (line.atMillis >= from) {
            val before = shown.indexOfLast { it.atMillis <= line.atMillis }
            shown.add(before + 1, V1DirectHistoryItem.Name(line))
        }
        return shown
    }

    /** D-423: always with the old name, so a change can be seen. */
    fun nameChanged(line: V1DirectNameLine): String = "${line.old} is now ${line.new}"

    fun tag(peer: ByteArray) = peer.copyOfRange(0, 6).joinToString("") { "%02x".format(it) }

    fun stateText(state: CompanionDirectState): String = when (state) {
        CompanionDirectState.READY -> "Connected"
        CompanionDirectState.ACCEPTED -> "Setting up a secure connection. This can take up to 2 minutes."
        CompanionDirectState.WAITING_FOR_PEER -> "Waiting for the other device."
        CompanionDirectState.ENDING -> "Ending this chat."
        CompanionDirectState.EMPTY, CompanionDirectState.ENDED -> "Ended"
    }

    /** D-324 (I-394): a chat whose other device has not answered this phone's text for two minutes. */
    fun notAnswering(sinceMillis: Long, nowMillis: Long): String =
        "Not answering since " + V1ConversationRules.timeLabel(sinceMillis, nowMillis)

    /** D-324: since when the chat is not answering: a text has waited [DIRECT_NOT_ANSWERING_MILLIS] with nothing heard. */
    fun notAnsweringSince(chat: V1DirectChatEntry, nowMillis: Long): Long? =
        chat.waitingSince?.takeIf { nowMillis - it >= DIRECT_NOT_ANSWERING_MILLIS }

    /**
     * D-324: what a chat says about itself: "Not answering since ..." while the other device has not answered a
     * text for two minutes (the chat stays usable), otherwise its state.
     */
    fun statusText(chat: V1DirectChatEntry, invite: V1DirectInvite, nowMillis: Long): String =
        if (chat.restarting) RESTARTING
        else notAnsweringSince(chat, nowMillis)?.let { notAnswering(it, nowMillis) } ?: stateText(chat, invite)

    /** I-419: a chat the device is starting again with the same device (D-306). */
    const val RESTARTING = "Restarting the chat…"

    /** I-252: a chat only this device accepted, with no invitation under way for it: nothing will finish it. */
    const val NOT_FINISHED = "Not finished. End it or start again."

    /**
     * I-252: what a chat's state line says. A chat still waiting for the other device says so only while its own
     * invitation is on this phone ([invite] is checking or finishing exactly this chat); a leftover one (the attempt
     * dropped, bench 2026-12-09) says what to do instead: End it (Chat options), or start again with that device.
     */
    fun stateText(chat: V1DirectChatEntry, invite: V1DirectInvite): String {
        if (chat.restarting) return RESTARTING
        val state = chat.conversation.state
        val underWay = when (invite) {
            is V1DirectInvite.Review -> invite.binding == chat.binding
            is V1DirectInvite.Finishing -> invite.binding == chat.binding
            else -> false
        }
        return if (state == CompanionDirectState.WAITING_FOR_PEER && !underWay) NOT_FINISHED else stateText(state)
    }

    /** D-406: the statuses under a text this phone sent. On its way, until it is on the other phone. */
    const val SENDING = "Sending\u2026"
    /** It did not arrive and is being sent again now, or the chat is being started again for it. */
    const val FAILED_RETRYING = "Failed sending. Retrying."
    /**
     * It did not arrive and goes again by itself later (D-264). Also when the other person removed this phone: this
     * phone cannot tell that from being away, and there the text arrives only once the chat is started again.
     */
    const val FAILED_WILL_RETRY = "Failed sending. Will retry."
    /** Given up by an app before D-428 after 24 hours: nothing sends it again. */
    const val FAILED = "Failed sending."
    /** The other phone has it. */
    const val DELIVERED = "Delivered"
    /** D-428: on this phone, behind the message on its way. */
    const val QUEUED = "Queued"

    /** I-442 (D-264): this phone's device is off; what is written now is kept and goes once it is back. */
    const val SENDS_WHEN_BACK = "Your device isn't connected. Messages you send now go when it's back."

    /**
     * D-406. [startingAgain] (D-328): the other device is asked to start the chat again, so a text that failed is being
     * retried now. A text the other device has and its phone has not collected yet is still on its way, never failed.
     * D-428: [queue] says which of the chat's messages wait behind the one on its way. [deviceOff]: this phone's own
     * device is not connected, so a text it never took goes later.
     */
    fun delivery(message: V1DirectMessage, startingAgain: Boolean = false, queue: V1DirectQueueState? = null,
        deviceOff: Boolean = false): V1DirectDeliveryText = when {
        queue?.queued(message) == true -> V1DirectDeliveryText.QUEUED
        message.onPhone && deviceOff && message.retrying -> V1DirectDeliveryText.WILL_RETRY
        else -> when (message.delivery) {
            null, CompanionDirectDelivery.DELIVERED -> V1DirectDeliveryText.SENDING
            // A text that failed before and is out again (missedAck: nothing from the other device since).
            CompanionDirectDelivery.QUEUED ->
                if (message.missedAck) V1DirectDeliveryText.RETRYING else V1DirectDeliveryText.SENDING
            CompanionDirectDelivery.COLLECTED -> V1DirectDeliveryText.DELIVERED
            CompanionDirectDelivery.FAILED, CompanionDirectDelivery.UNCONFIRMED -> when {
                !message.retrying -> V1DirectDeliveryText.FAILED
                // This phone's device was only busy: it is asked again within seconds, and nothing has failed yet (I-320).
                message.heldSinceMillis > 0L && !message.missedAck -> V1DirectDeliveryText.SENDING
                startingAgain -> V1DirectDeliveryText.RETRYING
                else -> V1DirectDeliveryText.WILL_RETRY
            }
        }
    }

    fun deliveryText(message: V1DirectMessage, startingAgain: Boolean = false, queue: V1DirectQueueState? = null,
        deviceOff: Boolean = false): String = delivery(message, startingAgain, queue, deviceOff).english

    /** D-428: a queued message may be deleted, and the one on its way while it says it failed and nothing is out. */
    fun mayDelete(message: V1DirectMessage, shown: V1DirectDeliveryText): Boolean = when (shown) {
        V1DirectDeliveryText.QUEUED, V1DirectDeliveryText.WILL_RETRY -> true
        V1DirectDeliveryText.RETRYING -> message.delivery != CompanionDirectDelivery.QUEUED
        else -> false
    }

    private const val FULL = "Your device already has 8 chats. End one before starting another."

    /** I-538: people whose ended chats still share location take places too; [sharing]: their names. */
    fun fullText(sharing: List<String>): String = if (sharing.isEmpty()) FULL else
        "All 8 places on your device are in use, by chats and by location sharing with ${sharing.joinToString(", ")}. " +
            "End a chat or stop sharing before starting another."

    fun outcomeText(outcome: V1DirectOutcome): String = when (outcome) {
        V1DirectOutcome.CONNECTED -> "Chat started. It opens for typing once both devices have a secure connection."
        V1DirectOutcome.DECLINED -> "No chat was started."
        V1DirectOutcome.THEY_DECLINED -> "They declined. No chat was started."
        V1DirectOutcome.BLOCKED -> "No chat was started. That device is blocked."
        V1DirectOutcome.FULL -> FULL
        V1DirectOutcome.EXPIRED -> "The code ran out of time. Start again with a new code."
        V1DirectOutcome.STALE -> "The other device changed. Start again with a new code."
        V1DirectOutcome.REFUSED ->
            "Your device couldn't start a chat. A device paired with another device by \"Pair two boards\" can't start chats."
        V1DirectOutcome.UNAVAILABLE -> "Your device isn't ready for chats. Check it is connected and try again."
        V1DirectOutcome.NOT_CONNECTED -> "The devices couldn't connect. Keep them close and start again with a new code."
        V1DirectOutcome.ALREADY -> "Your earlier chat with this device is still ending. Try again in a moment."
        V1DirectOutcome.ENDED_EARLY -> "No chat was started. The code ran out of time or the other person stopped. Start again with a new code."
        V1DirectOutcome.WRONG_CODE -> "The codes didn't match. No chat was started. Start again with a new code."
        V1DirectOutcome.OTHER_NEEDS_UPDATE -> "The other device needs an update to chat by code. No chat was started."
        V1DirectOutcome.NEEDS_UPDATE -> "Your device needs an update to chat by code. No chat was started."
        V1DirectOutcome.TRY_LATER -> "Too many wrong codes. Try a code again in 30 minutes, or use Add a person."
    }

    internal val assistanceLabel = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)
}

/** D-406, D-428: what stands under a text this phone sent, in English and as the screens' own text. */
enum class V1DirectDeliveryText(val english: String, val resource: Int) {
    QUEUED(V1DirectChatRules.QUEUED, R.string.direct_queued),
    SENDING(V1DirectChatRules.SENDING, R.string.direct_sending),
    RETRYING(V1DirectChatRules.FAILED_RETRYING, R.string.direct_failed_retrying),
    WILL_RETRY(V1DirectChatRules.FAILED_WILL_RETRY, R.string.direct_failed_will_retry),
    FAILED(V1DirectChatRules.FAILED, R.string.direct_failed),
    DELIVERED(V1DirectChatRules.DELIVERED, R.string.direct_delivered),
}

/**
 * Requirement 7: the other person's last position the board received in this chat. Coordinates
 * stay on the phone; the screen shows distance, direction and age only.
 */
class V1DirectPeerLocation internal constructor(
    internal val latitudeE4: Int,
    internal val longitudeE4: Int,
    private val ageSecondsAtRead: Long,
    private val readAtMillis: Long,
    /** The traffic generation it was read under: new keys hide it at once. */
    internal val generation: ULong = 0uL,
    /** The board's own word when it was read: current (true) or old. */
    private val currentAtRead: Boolean = true,
) {
    /** The board's age when read, counted on from then until the next read replaces it. */
    fun ageSeconds(nowMillis: Long): Long = ageSecondsAtRead + ((nowMillis - readAtMillis).coerceAtLeast(0L) / 1_000L)
    /** I-343: the board's ages (current below 750 s, removed at 1200 s), not the app's own (the old 150/240 s). */
    fun stale(nowMillis: Long) = !currentAtRead ||
        ageSeconds(nowMillis) >= CompanionDirectConfigurationCodec.PIN_STALE_SECONDS.toLong()
    fun gone(nowMillis: Long) = ageSeconds(nowMillis) >= CompanionDirectConfigurationCodec.PIN_REMOVE_SECONDS.toLong()
    internal fun coordinate() = GroupLocationCoordinate.create(latitudeE4 * 1_000, longitudeE4 * 1_000)
    override fun toString() = "V1DirectPeerLocation(redacted)"
}

/** D-423: one row of a chat: a text, or the line that says the other device changed its name. */
sealed interface V1DirectHistoryItem {
    val atMillis: Long
    data class Text(val message: V1DirectMessage) : V1DirectHistoryItem { override val atMillis get() = message.atMillis }
    data class Name(val line: V1DirectNameLine) : V1DirectHistoryItem { override val atMillis get() = line.atMillis }
}

/** One chat outside a group, for the screens. */
class V1DirectChatEntry internal constructor(
    val conversation: V1DirectConversation,
    val messages: List<V1DirectMessage>,
    /** The other person's last shared position, if they share and the board holds one. */
    val peerLocation: V1DirectPeerLocation? = null,
    /** The person chose to share when this chat started; sharing begins when the chat is opened and Ready. */
    val shareWhenReady: Boolean = false,
    /** D-428: the chat's queue, read from its whole history exactly as the send path reads it (I-330). */
    val queue: V1DirectQueueState = V1DirectQueue.of(messages),
    /** D-287: the name this chat shows ([V1DirectChatRules.peerName]); null: the Device ID form. */
    val peerName: String? = null,
    /** D-324 (I-394): when this phone sent the first text the other device has not answered; null: nothing waits. */
    val waitingSince: Long? = null,
    /**
     * I-419: the device dropped this chat while it starts it again with the same device (D-306); the new chat takes
     * its messages once the device lists it. Shown so an open chat stays on screen meanwhile; nothing is sent here.
     */
    val restarting: Boolean = false,
    /** D-328 (I-415): this phone asked the other device to start the chat again; it has not accepted yet. */
    val awaitingAccept: Boolean = false,
    /** D-423: the other device's name changes in this chat, oldest first. */
    val names: List<V1DirectNameLine> = emptyList(),
    /** I-605: the name the person was found or asked under, until their device has sent its own ([V1DirectChatStore.startName]). */
    private val startName: String? = null,
) {
    val binding: CompanionDirectBinding get() = conversation.binding
    val name: String get() = V1DirectChatRules.name(conversation.binding, peerName)
    /** D-287: the other device's own name as its board last reported it (it may differ from [name]). */
    val deviceName: String? get() = conversation.deviceName?.takeIf { it.isNotEmpty() } ?: startName
    internal val key get() = V1ConversationKey.Direct(V1DirectChatRules.tag(conversation.binding.peer))
    override fun toString() = "V1DirectChatEntry(slot=${conversation.slot}, state=${conversation.state}, count=${messages.size})"
}

/** A device this board refuses chats from; [peer] is what Unblock sends back. */
class V1DirectBlockedPeer internal constructor(val slot: Int, peer: ByteArray) {
    private val key = peer.copyOf()
    val peer: ByteArray get() = key.copyOf()
    val code: String get() = CompanionDirectBinding(key, ByteArray(32) { 1 }).peerCheckCode()
    override fun toString() = "V1DirectBlockedPeer(slot=$slot, redacted)"
}

data class V1DirectChatState(
    /** Null until the device answered once; false when its software has no chats outside a group. */
    val available: Boolean? = null,
    val invite: V1DirectInvite = V1DirectInvite.None,
    val chats: List<V1DirectChatEntry> = emptyList(),
    val blocked: List<V1DirectBlockedPeer> = emptyList(),
    /** A request the person made is on its way to the device. */
    val busy: Boolean = false,
    val notice: String? = null,
    /** I-328: the chat [notice] is about (a message sent in it); null: about the invitation or the device. */
    val noticeChat: CompanionDirectBinding? = null,
    /** #462 review: the device [notice] is about (Block or Unblock on its contact page), as hex of its key. */
    val noticePeer: String? = null,
    /** Requirement 7: the person ticked "Share my location" for the invitation under way. */
    val shareChoice: Boolean = false,
    /**
     * D-271: the board's open approval slot ("Pair two boards": approve the other device), read only while a
     * screen asked for it with [V1DirectAction.WatchApprovals]. Null: none open.
     */
    val approval: CompanionDirectResult.ApprovalSlot? = null,
    /** I-267: the "Pair two devices" attempt the person cancelled on this phone, if any. */
    val boardPairCancel: V1BoardPairCancel? = null,
    /** D-271: Add a person (people nearby) and this phone's request. */
    val people: V1PeopleNearbyState = V1PeopleNearbyState(),
    /** D-295: "Only my contacts can ask to chat" as the device holds it; null: not read (or an older device). */
    val contactsOnly: Boolean? = null,
    /** I-558: the value being saved on the device; null: none. */
    val contactsOnlySaving: Boolean? = null,
    /** I-558: the device did not confirm the last change. */
    val contactsOnlyFailed: Boolean = false,
    /** D-295: a device was just blocked: offer to hide from people nearby and to take only contacts' requests. */
    val afterBlock: Boolean = false,
    /** I-419: chats the device is starting again with the same device, not listed meanwhile ([openChat]). */
    val restarting: List<V1DirectChatEntry> = emptyList(),
    /** D-271 request cards (I-415): chat requests the device holds for this person. */
    val requests: List<V1ChatRequestCard> = emptyList(),
    /** I-538: people whose chat has ended and with whom location is still shared, by either side. Not chats. */
    val endedSharing: List<V1DirectChatEntry> = emptyList(),
) {
    /** I-538: the ended chat with this device whose location sharing goes on, if any. */
    fun endedWith(peer: ByteArray): V1DirectChatEntry? = endedSharing.firstOrNull { it.binding.peer.contentEquals(peer) }
    fun chat(key: String): V1DirectChatEntry? = chats.firstOrNull { it.key.key == key }

    /** I-419: the chat to keep on screen for [key]: the listed one, or the same device's chat being started again. */
    fun openChat(key: String): V1DirectChatEntry? = chat(key) ?: restarting.firstOrNull { it.key.key == key }
    /** I-328: what the Start a chat and Blocked screens show; a chat's message notice stays in that chat. */
    val generalNotice: String? get() = notice.takeIf { noticeChat == null && noticePeer == null }
    fun noticeFor(chat: CompanionDirectBinding): String? =
        notice.takeIf { noticePeer == null && (noticeChat == null || noticeChat == chat) }
    /** #462 review: a contact page shows only what its own Block or Unblock answered. */
    fun noticeForPeer(peer: ByteArray): String? = notice.takeIf { noticePeer != null && noticePeer == peerHex(peer) }
    override fun toString() = "V1DirectChatState(available=$available, chats=${chats.size}, blocked=${blocked.size}, busy=$busy)"
}

/**
 * I-267: a "Pair two devices" attempt cancelled on this phone, named by the pairing request that started it
 * ([exchangeId], [sessionNonce]) and its window ([deadlineMillis], on the runtime's monotonic clock).
 * [rejected]: the device took this phone's Reject of its approval request, so the attempt ended there.
 */
data class V1BoardPairCancel(
    val exchangeId: Long,
    val sessionNonce: Long,
    val deadlineMillis: Long,
    val rejected: Boolean = false,
) {
    fun names(state: BoardPairingState.Ready) = exchangeId == state.exchangeId && sessionNonce == state.sessionNonce &&
        deadlineMillis == state.deadlineMillis
}

sealed interface V1DirectAction {
    /** Show a new code on this phone for the other person to type. */
    data object StartChat : V1DirectAction
    data class EnterCode(val code: Int) : V1DirectAction {
        override fun toString() = "EnterCode(redacted)"
    }
    /** Cancel a chat by code that has not started. */
    data object Decline : V1DirectAction
    data object DismissOutcome : V1DirectAction
    data class Send(val binding: CompanionDirectBinding, val text: String) : V1DirectAction {
        override fun toString() = "Send(redacted)"
    }
    /** D-428: Save after changing a queued message. Refused once it is on its way. */
    data class EditQueued(val binding: CompanionDirectBinding, val messageId: UInt, val text: String) : V1DirectAction {
        override fun toString() = "EditQueued(redacted)"
    }
    /** D-428: Delete on a queued message, or on the one on its way while it is failing. */
    data class DeleteQueued(val binding: CompanionDirectBinding, val messageId: UInt) : V1DirectAction
    data class End(val binding: CompanionDirectBinding) : V1DirectAction
    data class Block(val binding: CompanionDirectBinding) : V1DirectAction
    data class Unblock(val peer: V1DirectBlockedPeer) : V1DirectAction
    /** D-309 (I-340): Block from Contacts, without an open chat (by the device's key). */
    data class BlockContact(val contact: MeshTrailContact) : V1DirectAction
    data object Refresh : V1DirectAction
    /**
     * Requirement 7: "Share when accepted" (the one who starts) or "Share back" (the one who enters the
     * code), chosen during the invitation. It is bound to this invitation only and ends with it.
     */
    data class ShareWhenStarted(val share: Boolean) : V1DirectAction
    /** The chosen sharing started (or the person turned it off): the choice is used up. */
    data class ShareChoiceUsed(val binding: CompanionDirectBinding) : V1DirectAction
    /** D-271: a screen that may need the person's approval is open (true) or closed (false). */
    data class WatchApprovals(val on: Boolean) : V1DirectAction
    /** D-271: approve exactly the slot shown on the card the person tapped. */
    data class Approve(val slot: CompanionDirectResult.ApprovalSlot) : V1DirectAction
    /** D-271: close the slot without approving it (Cancel). */
    data class Reject(val slot: CompanionDirectResult.ApprovalSlot) : V1DirectAction
    /**
     * I-267: Cancel on the "Pair two devices" screen. The device has no command to end the attempt early;
     * this phone never approves it and answers its approval request with Reject until the window ends.
     */
    data class CancelBoardPair(val attempt: V1BoardPairCancel) : V1DirectAction
    /** D-271: the Add a person screen opened (a new search) or closed. */
    data class WatchPeople(val on: Boolean) : V1DirectAction
    /** D-271: "Search again" on Add a person. */
    data object SearchPeople : V1DirectAction
    /** D-271: ask exactly the person on the card tapped. */
    data class AskPerson(val person: CompanionDirectResult.Heard) : V1DirectAction {
        override fun toString() = "AskPerson(redacted)"
    }
    /** D-271: the person saw "No answer" (or that the chat started). */
    data object DismissAsk : V1DirectAction
    /** D-271 request card (I-415): Accept, Not now or Mute on the card the person tapped. */
    data class AnswerRequest(val card: V1ChatRequestCard, val answer: CompanionRequestAnswer) : V1DirectAction
    /** D-295: start a chat again with a contact (Contacts > Start a chat): no code, no Add a person, no Accept. */
    data class StartAgain(val contact: MeshTrailContact, val name: String) : V1DirectAction {
        override fun toString() = "StartAgain(redacted)"
    }
    /** D-295: the person saw how starting again went. */
    data object DismissStartAgain : V1DirectAction
    /** D-295: Remove from contacts: the device forgets it first, then this phone does. */
    class RemoveContact(peer: ByteArray) : V1DirectAction {
        private val key = peer.copyOf()
        val peer: ByteArray get() = key.copyOf()
        override fun toString() = "RemoveContact(redacted)"
    }
    /** D-295: "Only my contacts can ask to chat". */
    data class SetContactsOnly(val on: Boolean) : V1DirectAction
    /** D-295: read it from the device (Settings shows it). */
    data object ReadContactsOnly : V1DirectAction
    /** D-295: the offer after Block was answered or closed. */
    data object DismissAfterBlock : V1DirectAction
}

/**
 * Process memory, like the group chat: chats survive reconnects and a new service owner. Across an app restart the
 * messages come back from the phone once the service attaches their storage (I-236, [V1DirectConversations.attach]).
 */
class V1DirectChatStore internal constructor(internal val nowMillis: () -> Long = System::currentTimeMillis) {
    /** I-267: the clock of the pairing window (the runtime's monotonic clock); tests set their own. */
    internal var elapsedMillis: () -> Long = { System.nanoTime() / 1_000_000L }
    // I-305 (audit A-10): resends and waits run on the elapsed clock; the phone clock is only for times shown.
    internal val model = V1DirectConversations(nowMillis, elapsedMillis = { elapsedMillis() })
    internal val peerLocations = HashMap<CompanionDirectBinding, V1DirectPeerLocation>()
    /** Chosen during the current invitation (requirement 7); moves to [shareWhenReady] when it connects. */
    internal var shareChoice = false
    /**
     * I-342: until this elapsed time, the next new contact came from people nearby: this phone's request was answered,
     * or it accepted someone's request. 0: none. A code chat set up meanwhile is the rare mix-up it allows.
     */
    internal var nearbyStartUntil = 0L

    /** I-342: a chat with a person nearby is being set up; the contact it makes is marked as from people nearby. */
    internal fun nearbyStart() { nearbyStartUntil = elapsedMillis() + NEARBY_START_WINDOW_MILLIS }
    /** I-605: the name of the person nearby whose chat is being set up, until [startNamed] knows their device. */
    internal var startingName: String? = null
    private var started: Pair<CompanionDirectBinding, String>? = null

    /** I-605: the chat being set up with the person called [startingName]. */
    internal fun startNamed(chat: CompanionDirectBinding) {
        startingName?.let { started = chat to it }
        startingName = null
    }

    /**
     * I-605: what a chat just started with a person nearby is called until their device sends its name inside the chat:
     * the name in their request, or the one tapped. It is only what they said, so one that looks like another
     * contact's is not used (the chat then keeps its Device ID), and it is never stored.
     */
    internal fun startName(chat: CompanionDirectBinding): String? {
        val name = started?.takeIf { it.first == chat }?.second ?: return null
        return name.takeIf {
            contacts.all().none { other ->
                !other.sameKey(chat.peer) && (listOfNotNull(other.name, nickname(other.key)) + other.change?.formers.orEmpty())
                    .any { known -> known.isNotEmpty() && MeshTrailNameSkeleton.same(known, name) }
            }
        }
    }
    internal val shareWhenReady = HashSet<CompanionDirectBinding>()
    var available: Boolean? = null
        internal set
    internal val blocked = arrayOfNulls<ByteArray>(CompanionDirectConfigurationCodec.BLOCKED)
    internal var notice: String? = null
    /** I-328: the chat [notice] is about, if any. */
    internal var noticeChat: CompanionDirectBinding? = null
    /** #462 review: the device [notice] is about (Block or Unblock by key), if any. */
    internal var noticePeer: String? = null
    /** I-627: the text a [V1DirectChatRules.STILL_SENDING] notice is about. */
    internal var stillSendingId: UInt? = null
    /** D-271: a screen wants the board's approval slots read; the open slot, if any. */
    internal var approvalWatch = false
    internal var approval: CompanionDirectResult.ApprovalSlot? = null
    /** I-267: kept in process memory, so leaving the screen or a new Activity never forgets it. */
    internal var boardPairCancel: V1BoardPairCancel? = null
    /** D-271: Add a person; and the phone's contact memory (stored once a service attaches its storage). */
    internal val people = V1PeopleNearby { elapsedMillis() }
    /** D-271 request cards (I-415): the device's waiting chat requests and this person's answers. */
    internal val requests = V1ChatRequests { elapsedMillis() }
    /**
     * D-381 (refines D-306): the devices (by key) whose chat may be restarted by itself once, because the person sent
     * a new text there. A restart uses it up; only the next text the person sends allows another. Kept by the store,
     * so a text sent before a reconnect still counts.
     */
    internal val restartAllowed = HashSet<String>()
    /** I-511: when the quiet restart now under way was asked for. */
    internal var quietAskedAtMillis = 0L
    /** D-381: the person sent a new text to [peer]: if it goes unanswered, its chat may be restarted once. */
    internal fun textSent(peer: ByteArray) { restartAllowed.add(restartId(peer)) }
    /** D-306 review: the device's blocked list has been read on this connection (no restart before that). */
    internal var blockedKnown = false
    init {
        // I-511 (2026-12-23 walk): texts sent while a restart ran each allowed another, so a new one was asked for a
        // second after the first ended. The restart that ran was for them too.
        people.quietEnded = { key -> restartAllowed.remove(restartId(key)) }
    }
    internal val contacts = V1ContactMemory(nowMillis)
    /** I-330: hears the check that turned a Send away (the service writes its name to the support log). */
    internal var sendRefused: (V1DirectSendGuard) -> Unit = {}
    /** D-295: the board's contacts-only setting, and the offer after a Block. */
    internal var contactsOnly: Boolean? = null
    internal var contactsOnlySaving: Boolean? = null
    internal var contactsOnlyFailed = false
    internal var afterBlock = false
    /** D-295: the device forgot a contact (Remove): the nickname and mutes go too (the service sets this). */
    internal var contactRemoved: (ByteArray) -> Unit = {}
    /** D-423: the person's nickname for a contact; a changed name is compared with them too (the service sets this). */
    internal var nickname: (ByteArray) -> String? = { null }
    /**
     * D-295: ask the device now and then for a chat to start again (the other person's request, answered by the
     * device). The service turns this on for its process store; a store made for one screen or test leaves it off.
     */
    internal var startReads = false

    /** D-428: Save or Delete on a queued message: only this phone has it, so the device is not needed. */
    internal fun changeQueue(action: V1DirectAction): Boolean = when (action) {
        is V1DirectAction.EditQueued -> V1DirectChatRules.refusal(action.text) == null &&
            model.edit(action.binding, action.messageId, action.text)
        is V1DirectAction.DeleteQueued -> model.delete(action.binding, action.messageId).also { stillSendingOver() }
        else -> false
    }

    /**
     * I-627 (2026-12-31 bench): "still sending" stayed under a text that was delivered. It goes once the device took a
     * text of that chat ([taken]), or the text it is about arrived or was deleted. Other notices stay.
     */
    internal fun stillSendingOver(taken: CompanionDirectBinding? = null) {
        if (notice != V1DirectChatRules.STILL_SENDING) return
        val chat = noticeChat
        val text = chat?.let { model.messages(it) }?.firstOrNull { it.outgoing && it.messageId == stillSendingId }
        val over = if (chat == null) taken != null else taken == chat || text == null ||
            text.delivery == CompanionDirectDelivery.DELIVERED || text.delivery == CompanionDirectDelivery.COLLECTED
        if (!over) return
        notice = null
        noticeChat = null
        noticePeer = null
    }

    /** I-330: a Send turned away says why in its chat, and the check is logged by name. */
    internal fun refuse(guard: V1DirectSendGuard, chat: CompanionDirectBinding, notice: String = guard.notice) {
        this.notice = notice
        noticeChat = chat
        noticePeer = null
        runCatching { sendRefused(guard) }
    }

    /** Until its window ends, or until the device took the Reject, every board-pairing request is answered Reject. */
    internal fun boardPairCancelActive(): Boolean {
        val cancel = boardPairCancel ?: return false
        return !cancel.rejected && elapsedMillis() < cancel.deadlineMillis
    }

    internal fun cancelBoardPair(attempt: V1BoardPairCancel) {
        if (boardPairCancel?.let { it.exchangeId == attempt.exchangeId && it.sessionNonce == attempt.sessionNonce } == true) return
        boardPairCancel = attempt.copy(rejected = false)
    }

    /** A new pairing request: an earlier cancel never answers its approval. */
    internal fun boardPairStarted() { boardPairCancel = null }

    private fun cancelledSlot(slot: CompanionDirectResult.ApprovalSlot?) =
        slot != null && slot.kind == CompanionApprovalKind.BOARD_PAIR && boardPairCancelActive()

    /** D-287: the name [conversation] shows, from the contact memory and the device's own name. */
    internal fun peerName(conversation: V1DirectConversation): String? =
        V1DirectChatRules.peerName(conversation.binding, conversation.deviceName?.takeIf { it.isNotEmpty() }
            ?: startName(conversation.binding), contacts.all(), nickname)

    fun state(busy: Boolean = false) = V1DirectChatState(
        available = available,
        invite = model.invite,
        chats = model.conversations.filterNot { model.heldBack(it.binding) }.map {
            V1DirectChatEntry(it, V1DirectQueue.newest(model.messages(it.binding), V1DirectChatRules.HISTORY_LIMIT),
                pin(it),
                it.binding in shareWhenReady,
                model.queue(it.binding),
                peerName(it),
                model.waitingSince(it.binding),
                awaitingAccept = people.askingKey?.contentEquals(it.binding.peer) == true,
                names = model.names(it.binding),
                startName = startName(it.binding))
        },
        shareChoice = shareChoice,
        blocked = blocked.withIndex().mapNotNull { (slot, peer) -> peer?.let { V1DirectBlockedPeer(slot, it) } },
        busy = busy,
        notice = notice,
        noticeChat = noticeChat,
        noticePeer = noticePeer,
        // I-267: a cancelled attempt's request never makes an Approve card.
        approval = approval.takeIf { approvalWatch && !cancelledSlot(it) },
        boardPairCancel = boardPairCancel,
        people = people.state(contacts.all()),
        contactsOnly = contactsOnly,
        contactsOnlySaving = contactsOnlySaving,
        contactsOnlyFailed = contactsOnlyFailed,
        afterBlock = afterBlock,
        restarting = model.restartingChats.map { binding ->
            V1DirectChatEntry(V1DirectConversation(-1, CompanionDirectState.EMPTY, 0uL, binding),
                V1DirectQueue.newest(model.messages(binding), V1DirectChatRules.HISTORY_LIMIT),
                peerName = V1DirectChatRules.peerName(binding, null, contacts.all(), nickname), restarting = true,
                names = model.names(binding))
        },
        requests = requests.cards(),
        // I-538: a held back one is shown as it was, ended, until its first text says otherwise.
        endedSharing = (model.endedSharing + model.conversations.filter { model.heldBack(it.binding) }
            .map { it.copy(state = CompanionDirectState.ENDED) }).map {
            V1DirectChatEntry(it, emptyList(), pin(it), peerName = peerName(it))
        },
    )

    private fun pin(row: V1DirectConversation) = peerLocations[row.binding]?.takeIf { pin ->
        row.locationReady && pin.generation == row.generation && !pin.gone(nowMillis())
    }

    companion object {
        val process: V1DirectChatStore by lazy { V1DirectChatStore() }
    }
}

internal const val DIRECT_POLL_FAST_MILLIS = 1_000L
internal const val DIRECT_POLL_MILLIS = 3_000L
/** D-324: how long a text goes with nothing heard back before the chat says "Not answering". */
internal const val DIRECT_NOT_ANSWERING_MILLIS = 120_000L
/** I-395: how long after a send the phone asks every second for its delivery. */
internal const val DIRECT_FRESH_SEND_MILLIS = 60_000L
/** Every this many polls the conversations are read again (a new key, an end from the other side). */
internal const val DIRECT_READ_EVERY_TICKS = 10
/**
 * I-419 (2026-12-17 pm bench): after a chat is set up (Finish), the device's chats are followed closely for this long,
 * until the new chat is Ready, so a text waiting for it goes at once (it went 26 s after Ready).
 */
internal const val DIRECT_SETTLE_MILLIS = 120_000L
/**
 * D-295: with no chat open, the device is still asked this often whether a chat should start again (the other
 * person's request to start again is answered by the device and set up by both phones without asking).
 */
internal const val DIRECT_IDLE_POLL_MILLIS = 6_000L
/** D-295: among the automatic reads, the device's start is asked every this many polls. */
internal const val DIRECT_START_EVERY_POLLS = 3
/**
 * I-511 (2026-12-25 bench): a device that was off comes back to a chat restart the other side begins some seconds later,
 * while this phone still reads the groups. For this long after connecting the device's start is asked for every
 * [DIRECT_START_CHECK_MILLIS], before the group reads.
 */
internal const val DIRECT_START_WATCH_MILLIS = 60_000L
internal const val DIRECT_START_CHECK_MILLIS = 3_000L
/** The chats and their waiting texts are read before the groups after connecting, for at most this long. */
internal const val DIRECT_OPENING_MILLIS = 10_000L

internal fun restartId(peer: ByteArray) = peer.joinToString("") { "%02x".format(it) }
/** I-342: how long after a nearby request was answered or accepted its new contact counts as from people nearby. */
internal const val NEARBY_START_WINDOW_MILLIS = 10L * 60_000L
/** Unanswered or refused location polls in a row before this link stops asking (an older board). */
internal const val DIRECT_LOCATION_FAILURES_BEFORE_OFF = 3
/** I-334: typed group texts that may wait behind the person's earlier request; one more is turned away and says why. */
internal const val V1_TEXTS_WAITING_MAX = 4

/**
 * Runs on the protected configuration owner and shares its one request at a time. A sent text goes
 * again by itself, with the same id, until the other phone has collected it (D-264,
 * [V1DirectConversations.resendDue]); a text that came again is shown once and its receipt is sent.
 */
internal class BleDirectSession(
    private val store: V1DirectChatStore,
    private val isCurrent: () -> Boolean,
    private val allocate: () -> UInt?,
    private val send: (UInt, ByteArray) -> Boolean,
    private val changed: () -> Unit,
    private val onReceived: (V1DirectChatEntry, V1DirectMessage) -> Unit = { _, _ -> },
    private val newCode: () -> Int = { SecureRandom().nextInt(V1DirectChatRules.CODE_MAX - V1DirectChatRules.CODE_MIN + 1) + V1DirectChatRules.CODE_MIN },
    /** Whether the device said it has a feature; false until its version answer came. */
    private val deviceHas: (CompanionFeature) -> Boolean = { false },
) {
    /** [wire] is what went to the device: [command], or for Need assistance its send-first form (I-563). */
    private class Pending(val exchange: UInt, val command: CompanionDirectCommand, val user: Boolean,
        val wire: CompanionDirectCommand = command)
    private var pending: Pending? = null
    /** OT-0632: the feature behind the command now out, should the board say it doesn't have it; null for the basics. */
    internal val pendingFeature: CompanionFeature? get() = when (val command = pending?.wire) {
        is CompanionDirectCommand.BlockKey, is CompanionDirectCommand.ContactsOnly -> CompanionFeature.CONTACTS_ONLY_BLOCKED
        is CompanionDirectCommand.Again, CompanionDirectCommand.ReadStart -> CompanionFeature.START_CHAT_AGAIN
        is CompanionDirectCommand.Reopen -> CompanionFeature.LOCATION_AFTER_END
        is CompanionDirectCommand.SendFirst -> CompanionFeature.SEND_FIRST
        is CompanionDirectCommand.End -> CompanionFeature.LOCATION_AFTER_END.takeIf { command.keepLocation }
        is CompanionDirectCommand.Search, is CompanionDirectCommand.ReadHeard, is CompanionDirectCommand.Ask,
        CompanionDirectCommand.ReadOutgoing, is CompanionDirectCommand.ReadRequest, is CompanionDirectCommand.Answer ->
            CompanionFeature.PEOPLE_NEARBY
        else -> null
    }
    /** I-538: the contact whose ended chat is being opened again; asked for as a new chat if the device has none. */
    private var reopening: V1DirectAction.StartAgain? = null
    /** A request the person made while the shared lane was busy; it goes out before any poll. */
    private var userNext: CompanionDirectCommand? = null
    /** I-332: the approval card a waiting Approve or Reject answers; it goes only while that card is still open. */
    private var userNextSlot: CompanionDirectResult.ApprovalSlot? = null
    /** I-558: a contacts-only change waits beside another tapped action instead of being turned away for it. */
    private var settingNext: CompanionDirectCommand.ContactsOnly? = null
    /**
     * I-334: chats the person wrote in while an earlier request of theirs was out. Their messages (D-428: the chat's
     * one on its way) go before any poll, in tap order; Need assistance before everything else (I-322). True: the
     * person just wrote. False: a queued message follows the one that arrived, by itself.
     */
    private val sendNext = LinkedHashMap<CompanionDirectBinding, Boolean>()
    private val queue = ArrayDeque<CompanionDirectCommand>()
    /** I-527: the rest of the turn under way; it goes at once, one request at a time, and never speeds up the timer. */
    private val turnNext = ArrayDeque<CompanionDirectCommand>()
    private var ticks = 0
    private var textTurn = 0
    /** I-527: the last turn was a routine one, so the next is for texts. */
    private var routineLast = false
    private var readDue = false
    private var unreadyDue = false
    private var startDue = false
    private var locationTurn = 0
    private var followTurn = 0
    /** Location polls in a row without an answer: an older board stays silent, so stop asking on this link. */
    private var locationFailures = 0
    /** I-511: a quiet restart's start, held while the chat in this slot is read once more. */
    private var startHeld: Pair<Int, CompanionDirectResult.PairingStart>? = null
    private var locationDue = false
    private val locationSupported get() = locationFailures < DIRECT_LOCATION_FAILURES_BEFORE_OFF
    private var closed = false
    private var approvalTick = 0
    private var peopleTurn = 0
    private var startTurn = 0
    private var requestTurn = 0
    /** I-419: until when a chat just set up is followed closely (store elapsed clock); 0: none. */
    private var settleUntil = 0L
    /** I-419: the chats Ready when it was set up (the new one is not among them). */
    private var settleBefore: Set<CompanionDirectBinding> = emptySet()

    /** I-419: a chat was just set up and the device does not list it Ready yet. */
    private fun settling(): Boolean {
        if (settleUntil == 0L) return false
        val readyNew = store.model.conversations.any { it.composerEnabled && it.binding !in settleBefore }
        if (store.elapsedMillis() >= settleUntil || readyNew) {
            settleUntil = 0L
            settleBefore = emptySet()
            return false
        }
        return true
    }

    /** I-511: until when the start check and the first chat reads go before the groups (store elapsed clock); 0: not. */
    private var startWatchUntil = 0L
    private var startCheckAt = 0L
    private var openingUntil = 0L
    /** When the running restart's next step may be asked about before the groups. */
    private var startStepAt = 0L
    /** This poll belongs to the first reads: the chats' texts go before the blocked devices. */
    private var opening = false

    private fun startCheckDue(): Boolean {
        val now = store.elapsedMillis()
        return now < startWatchUntil && now >= startCheckAt && store.startReads && store.available == true &&
            startHeld == null && store.people.againKey == null && !store.requests.accepted &&
            store.model.invite.let { it is V1DirectInvite.None || it is V1DirectInvite.Ended }
    }

    /** A restart is running: its next step waits, or is due to be asked about (once a second). */
    private fun startStepDue() = store.model.startingAgain && (store.elapsedMillis() >= startStepAt ||
        queue.firstOrNull().let { it is CompanionDirectCommand.Begin || it is CompanionDirectCommand.Accept ||
            it is CompanionDirectCommand.Finish })

    private fun readyChats() = store.model.conversations.count { it.composerEnabled }

    private fun openingDue() = store.elapsedMillis() < openingUntil &&
        (queue.isNotEmpty() || turnNext.isNotEmpty() || textTurn < readyChats())

    /** The first text turns go before the blocked devices are read. */
    private fun textsBeforeBlocked() = opening && turnNext.isEmpty() && textTurn < readyChats() &&
        queue.firstOrNull() is CompanionDirectCommand.ReadBlocked

    /** I-511: a chat question that goes before the group reads. [groupsWaiting]: the connection's first group read. */
    fun goesFirst(groupsWaiting: Boolean): Boolean = !closed && isCurrent() && store.available != false &&
        (startCheckDue() || startStepDue() || groupsWaiting && openingDue())

    /** Sends the question [goesFirst] is about. When nothing went, none is due any more for now. */
    fun pollFirst(groupsWaiting: Boolean): Boolean {
        if (closed || busy || !isCurrent()) return false
        val now = store.elapsedMillis()
        val check = startCheckDue()
        val step = startStepDue()
        if (check) startCheckAt = now + DIRECT_START_CHECK_MILLIS
        if (step) startStepAt = now + DIRECT_POLL_FAST_MILLIS
        val tapped = userNext != null || sendNext.isNotEmpty()
        if (check && !tapped) return request(CompanionDirectCommand.ReadStart, user = false)
        opening = groupsWaiting && !step
        val sent = try { poll() } finally { opening = false }
        if (!sent && !step) openingUntil = 0L
        return sent
    }

    /** I-511: a restart is running, so the timer's own poll adds nothing to [pollFirst]'s. */
    val startingAgain get() = store.model.startingAgain

    val busy get() = pending != null
    val pendingExchange get() = pending?.exchange
    /** Follow-up questions are waiting; the runtime asks again at once. */
    val waiting get() = !closed && store.available != false &&
        (userNext != null || settingNext != null || sendNext.isNotEmpty() || queue.isNotEmpty() || turnNext.isNotEmpty())

    fun state() = store.state(busy = pending?.user == true || userNext != null || sendNext.containsValue(true))

    /** How soon to ask the board again, or null when there is nothing to ask about. */
    fun pollDelayMillis(): Long? {
        if (closed) return null
        if (store.approvalWatch || store.boardPairCancelActive()) return DIRECT_POLL_FAST_MILLIS
        if (store.available == false) return null
        if (store.people.active || store.requests.accepted) return DIRECT_POLL_FAST_MILLIS
        val invite = store.model.invite
        if (invite is V1DirectInvite.Waiting || invite is V1DirectInvite.Finishing) return DIRECT_POLL_FAST_MILLIS
        // I-395: a text just sent is followed every second until the other device has it (at most a minute).
        if (store.model.freshSendOut()) return DIRECT_POLL_FAST_MILLIS
        // I-419: reads already asked for go one a second, not one every [DIRECT_POLL_MILLIS].
        if (queue.isNotEmpty() || settling()) return DIRECT_POLL_FAST_MILLIS
        // I-511: so does a text that is due to go again.
        if (store.model.resendReady()) return DIRECT_POLL_FAST_MILLIS
        // I-632: and one the device was too busy for, and the texts that may follow one that just came.
        if (store.model.heldBack() || store.model.textJustCame()) return DIRECT_POLL_FAST_MILLIS
        return when {
            store.model.rows.isNotEmpty() -> DIRECT_POLL_MILLIS
            // D-295: a chat may be started again from the other side.
            store.available == true && store.startReads -> DIRECT_IDLE_POLL_MILLIS
            else -> null
        }
    }

    /** A new protected connection: read the board's chats and blocked devices. */
    fun connected() {
        // I-406 (2026-12-16 bench): "Your device isn't connected" stayed in the chat after the device came back.
        if (store.notice == V1DirectChatRules.ACTION_NOT_CONNECTED) notify(null)
        store.model.linkChanged()
        // I-373 (2026-12-16 bench, R1): a quiet restart the new connection cuts short (the device forgets this
        // phone's request with the old connection, D-309's quiet reconnect included) goes again on this one: the
        // text that allowed it still counts (D-381).
        val cutShort = store.people.quietRestartKey
        store.people.linkChanged()
        cutShort?.let { key -> store.restartAllowed.add(restartId(key)) }
        store.requests.disconnected()
        store.shareChoice = false
        store.available = null
        store.blockedKnown = false
        store.contactsOnlySaving = null
        store.contactsOnlyFailed = false
        locationFailures = 0
        queue.clear()
        turnNext.clear()
        startHeld = null
        val now = store.elapsedMillis()
        startWatchUntil = now + DIRECT_START_WATCH_MILLIS
        startCheckAt = now
        openingUntil = now + DIRECT_OPENING_MILLIS
        readAll()
        readBlocked()
    }

    /**
     * [laneFree] false: another request holds the shared lane; this one waits and goes out first
     * when it is free. Only one such request waits at a time.
     */
    fun submit(action: V1DirectAction, laneFree: Boolean = true): Boolean {
        if (closed || !isCurrent()) {
            // I-330: a Send is never turned away without a word.
            if (action is V1DirectAction.Send) { store.refuse(V1DirectSendGuard.LINK_CHANGED, action.binding); changed() }
            return false
        }
        if (action is V1DirectAction.CancelBoardPair) {
            // Never refused for a busy lane: the poll answers the device's request with Reject.
            store.cancelBoardPair(action.attempt)
            changed()
            return true
        }
        if (action is V1DirectAction.WatchApprovals) {
            // I-327: reading the device's approval slot is this phone's own choice, never refused for a busy lane
            // (the pairing request itself is still out when the screen asks) or an earlier request.
            store.approvalWatch = action.on
            if (!action.on) store.approval = null
            changed()
            return true
        }
        if (action is V1DirectAction.SetContactsOnly) {
            val change = CompanionDirectCommand.ContactsOnly(if (action.on) CompanionContactsOnlyAction.ON else CompanionContactsOnlyAction.OFF)
            store.contactsOnlySaving = action.on
            store.contactsOnlyFailed = false
            if (store.available == false) { contactsOnlySaved(false); changed(); return false }
            if (!busy && laneFree && userNext == null && sendNext.isEmpty()) return request(change, user = true)
            settingNext = change
            changed()
            return true
        }
        if (action is V1DirectAction.EditQueued || action is V1DirectAction.DeleteQueued)
            return store.changeQueue(action).also { changed() }
        if (action is V1DirectAction.Send) {
            // I-330: every check that turns the text away says why in this chat.
            val refusal = V1DirectChatRules.refusal(action.text)
            if (refusal != null) {
                store.refuse(V1DirectSendGuard.INVALID_TEXT, action.binding, refusal); changed(); return false
            }
            if (!store.model.write(action.binding, action.text) { store.refuse(it, action.binding) }) { changed(); return false }
            store.textSent(action.binding.peer)
            notify(null)
            // D-428: written, it goes by itself: now when its turn has come and the lane is free, else later.
            if (!store.model.goesNow(action.binding)) changed()
            else if (busy || !laneFree || userNext != null || sendNext.isNotEmpty()) { sendNext[action.binding] = true; changed() }
            else store.model.resendDue(action.binding)?.let { request(it, user = true) }
            return true
        }
        if (userNext != null || (pending?.user == true) || sendNext.containsValue(true)) {
            notify(V1DirectSendGuard.REQUEST_OUT.notice)
            changed()
            return false
        }
        val model = store.model
        notify(null)
        // I-539: without the proof anyone nearby who heard the code could answer it, so nothing is begun.
        if ((action is V1DirectAction.StartChat || action is V1DirectAction.EnterCode) && store.available == true &&
            !deviceHas(CompanionFeature.CODE_PROOF)) {
            model.codeNeedsUpdate(); store.shareChoice = false; changed(); return false
        }
        val command: CompanionDirectCommand? = when (action) {
            V1DirectAction.StartChat -> if (store.available != true) null else model.start(CompanionDirectRole.START, newCode())
            is V1DirectAction.EnterCode -> if (store.available != true) null else model.start(CompanionDirectRole.JOIN, action.code)
            V1DirectAction.Decline -> model.decline()
            V1DirectAction.DismissOutcome -> { model.clearOutcome(); changed(); return true }
            // Above.
            is V1DirectAction.Send, is V1DirectAction.EditQueued, is V1DirectAction.DeleteQueued -> null
            is V1DirectAction.End -> model.end(action.binding)
            is V1DirectAction.Block -> model.conversation(action.binding)?.let { model.block(action.binding) }
            is V1DirectAction.Unblock -> CompanionDirectCommand.Unblock(action.peer.peer)
            is V1DirectAction.BlockContact -> CompanionDirectCommand.BlockKey(action.contact.key)
            V1DirectAction.Refresh -> { readAll(); readBlocked(); changed(); return true }
            is V1DirectAction.ShareWhenStarted -> {
                val invite = model.invite
                store.shareChoice = action.share && (store.people.isOpen || invite is V1DirectInvite.None ||
                    invite is V1DirectInvite.Waiting || invite is V1DirectInvite.Review)
                changed(); return true
            }
            is V1DirectAction.ShareChoiceUsed -> { store.shareWhenReady.remove(action.binding); changed(); return true }
            is V1DirectAction.WatchApprovals -> null
            // The answer names the slot on the card the person tapped, never a later read (DESIGN.md 3.1).
            is V1DirectAction.Approve -> action.slot.takeIf { shown -> store.approval?.sameSlot(shown) == true }?.approve()
            is V1DirectAction.Reject -> action.slot.takeIf { shown -> store.approval?.sameSlot(shown) == true }?.reject()
            is V1DirectAction.CancelBoardPair -> null
            is V1DirectAction.WatchPeople -> if (action.on) {
                if (store.available != true) null else { model.clearOutcome(); store.people.open() }
            } else {
                store.people.close() ?: run { changed(); return true }
            }
            V1DirectAction.SearchPeople -> if (store.available != true || !store.people.isOpen) null
                else store.people.search()
            // The share choice goes with this request, so no other chat started meanwhile takes it.
            is V1DirectAction.AskPerson -> store.people.ask(action.person, store.shareChoice, store.contacts.all())
                ?.also { store.shareChoice = false }
            V1DirectAction.DismissAsk -> { store.people.dismissAnswer(); changed(); return true }
            is V1DirectAction.AnswerRequest -> store.requests.answer(action.card.requestId, action.answer)
                ?: run { notify(V1ChatRequestText.ENDED); changed(); return false }
            is V1DirectAction.StartAgain -> {
                // D-306 review: a tap takes over a restart this phone runs by itself: the same contact's shows
                // from now on; another contact's quiet one gives way.
                if (store.people.takeOver(action.contact)) { changed(); return true }
                // I-538: a chat that ended while location is still shared only needs opening; no pairing.
                if (model.showHeld(action.contact.key)) { changed(); return true }
                val ended = model.endedWith(action.contact.key)
                if (store.available != true) null
                else if (ended != null) { reopening = action; CompanionDirectCommand.Reopen(ended.binding) }
                else store.people.startAgain(action.contact, action.name)
            }
            V1DirectAction.DismissStartAgain -> { store.people.dismissAgain(); changed(); return true }
            is V1DirectAction.RemoveContact -> CompanionDirectCommand.Forget(action.peer)
            is V1DirectAction.SetContactsOnly -> null  // Above.
            V1DirectAction.ReadContactsOnly -> CompanionDirectCommand.ContactsOnly(CompanionContactsOnlyAction.READ)
            V1DirectAction.DismissAfterBlock -> { store.afterBlock = false; changed(); return true }
        }
        if (command == null) { changed(); return false }
        if (busy || !laneFree) {
            userNext = command
            userNextSlot = (action as? V1DirectAction.Approve)?.slot ?: (action as? V1DirectAction.Reject)?.slot
            changed()
            return true
        }
        return request(command, user = true)
    }

    /** One automatic question: queued reads first, then the invitation, then the chats' texts and delivery. */
    fun poll(): Boolean {
        val cancelWatch = store.boardPairCancelActive()
        if (closed || busy || !isCurrent() || (store.available == false && !store.approvalWatch && !cancelWatch)) return false
        nextWritten(urgent = true)?.let { (send, user) -> return request(send, user) }
        userNext?.let { waiting ->
            userNext = null
            // I-332: an Approve or Reject that waited its turn answers the card the person tapped. If the device's
            // request changed or closed meanwhile it is not sent, and the screen says so.
            val slot = userNextSlot
            userNextSlot = null
            if (slot != null && store.approval?.sameSlot(slot) != true) {
                notify(V1DirectChatRules.APPROVAL_CHANGED)
                changed()
            } else {
                return request(waiting, user = true)
            }
        }
        settingNext?.let { settingNext = null; return request(it, user = true) }
        nextWritten(urgent = false)?.let { (send, user) -> return request(send, user) }
        if (!textsBeforeBlocked()) nextOfTurn()?.let { return request(it, user = false) }
        // I-267: a cancelled attempt's open request is answered Reject, again after each read that still shows it.
        if (cancelWatch) store.approval?.takeIf { it.kind == CompanionApprovalKind.BOARD_PAIR }
            ?.let { return request(it.reject(), user = false) }
        // D-271: while a screen waits for an approval, ask for the board's open slot every other poll.
        if ((store.approvalWatch || cancelWatch) && approvalTick++ % 2 == 0)
            return request(CompanionDirectCommand.ReadApproval, user = false)
        if (store.available == false) return false
        dropRestartOnceHeard()
        val model = store.model
        model.pollReview()?.let { return request(it, user = false) }
        model.pollFinish()?.let { return request(it, user = false) }
        // D-295: a chat started again (by this phone, or by the other person, whose request the device answered by
        // itself) waits as the device's start: asked at once while this phone waits for one, else now and then.
        val idle = model.invite.let { it is V1DirectInvite.None || it is V1DirectInvite.Ended }
        // While this phone waits for its own request, the start and the request's state take turns.
        if (idle && store.people.againKey != null && startTurn++ % 2 == 0)
            return request(CompanionDirectCommand.ReadStart, user = false)
        // I-549: the person nearby may have accepted this phone's request: its start is asked for every few polls.
        if (idle && store.people.askWaiting && startTurn++ % 3 == 2)
            return request(CompanionDirectCommand.ReadStart, user = false)
        // I-415: after an Accept on a request card the device's start for this phone is asked for at once.
        if (idle && store.requests.accepted) return request(CompanionDirectCommand.ReadStart, user = false)
        val chats = model.conversations
        val ended = model.endedSharing
        // D-271: Add a person's reads take turns with the chats' (every poll when there is no chat).
        if (chats.isEmpty() || peopleTurn++ % 2 == 0) {
            val before = store.people.askState
            store.people.poll()?.let { return request(it, user = false) }
            if (store.people.askState != before) changed()  // I-549: not found again
        }
        // D-271 request cards (I-415): the device's waiting requests are read in turn with its start.
        if (chats.isEmpty() && ended.isEmpty()) return if (idle && store.startReads) request(
            if (requestTurn++ % 2 == 0) store.requests.poll() else CompanionDirectCommand.ReadStart, user = false) else false
        // I-511 (2026-12-23 walk): several texts waited for a device that is back. The routine reads below took most
        // turns, so they went about 30 seconds apart. A text due goes first, and the one on its way is asked about
        // every other turn while others wait behind it.
        val open = chats.filter { it.composerEnabled }
        // I-320: a text left a minute without an answer counts as unanswered, and the screen says so at once.
        if (open.map { model.noteUnanswered(it.binding) }.any { it }) changed()
        // D-306: a contact's chat whose texts go unanswered is restarted by itself (no Accept, no button).
        autoRestart(chats, idle)?.let { return request(it, user = false) }
        model.resendNext(open.map { it.binding })?.let { return request(it, user = false) }
        if (followTurn++ % 2 == 0) open.firstOrNull { model.othersWaitBehind(it.binding) }
            ?.let { model.pollDelivery(it.binding) }?.let { return request(it, user = false) }
        ticks++
        if (ticks % V1DirectChatRules.LOCATION_EVERY_TICKS == 0) locationDue = true
        if (ticks % DIRECT_READ_EVERY_TICKS == 0) readDue = true
        if (ticks % DIRECT_START_EVERY_POLLS == 0) startDue = true
        val ready = chats.filter { it.composerEnabled }
        // I-419: while a chat just set up is not Ready yet, the chats not Ready are read on every routine turn.
        // I-538: so is an ended one: it is a chat again as soon as the other person writes.
        val unready = chats.filter { !it.composerEnabled } + ended
        val located = ready + ended.filter { it.locationReady }
        if (settling() || ticks % 2 == 0) unreadyDue = true
        // I-527 (2026-12-23 bench): "Delivered" came about a minute late, because the routine reads took most polls and
        // texts got what was left. Now they take at most every other poll, all that are due together (I-393: none waits
        // behind another), and every other poll is for texts.
        if (!textsBeforeBlocked() && (!routineLast || ready.isEmpty())) {
            if (readDue) readAll()
            else if (unreadyDue) unready.forEach { queue.addLast(CompanionDirectCommand.Read(it.slot)) }
            readDue = false
            unreadyDue = false
            if (startDue && idle && store.startReads) {
                startDue = false
                queue.addLast(CompanionDirectCommand.ReadStart)
                queue.addLast(store.requests.poll())
            }
            // Requirement 7: the other person's position, now and then (the board keeps the latest only).
            if (locationDue && locationSupported && located.isNotEmpty()) {
                locationDue = false
                val chat = located[locationTurn++ % located.size]
                turnNext.addLast(CompanionDirectCommand.PollLocation(chat.slot, chat.generation))
            }
            nextOfTurn()?.let { routineLast = true; return request(it, user = false) }
        }
        routineLast = false
        if (ready.isEmpty()) return false
        // The text turn: a receipt still to give (D-264), then new texts, then delivery, for the chats in turn.
        val turn = textTurn++
        val inTurn = ready.indices.map { ready[(turn + it) % ready.size].binding }
        inTurn.firstNotNullOfOrNull(model::pollCollected)?.let(turnNext::addLast)
        model.pollReceived(inTurn.first())?.let(turnNext::addLast)
        inTurn.firstNotNullOfOrNull(model::pollDelivery)?.let(turnNext::addLast)
        // I-528: a text past its 24 hours comes last, one per turn, so it never holds up a newer one.
        inTurn.firstNotNullOfOrNull(model::pollLateDelivery)?.let(turnNext::addLast)
        return nextOfTurn()?.let { request(it, user = false) } ?: false
    }

    private fun nextOfTurn(): CompanionDirectCommand? =
        if (opening && turnNext.isNotEmpty() && queue.firstOrNull() is CompanionDirectCommand.ReadBlocked) turnNext.removeFirst()
        else queue.removeFirstOrNull() ?: turnNext.removeFirstOrNull()

    /** The device has new keys for the chat in [slot]: read it again, and drop what the turn still asks under the old ones. */
    private fun readAgain(slot: Int) {
        turnNext.removeAll { command ->
            when (command) {
                is CompanionDirectCommand.PollLocation -> command.slot == slot
                is CompanionDirectCommand.PollReceived -> command.slot == slot
                is CompanionDirectCommand.PollDelivery -> command.slot == slot
                is CompanionDirectCommand.Collected -> command.slot == slot
                else -> false
            }
        }
        queue.addLast(CompanionDirectCommand.Read(slot))
    }

    /**
     * D-306: when the other person ended the chat, this phone's texts go unanswered; if they are a contact, the
     * chat starts again by itself (OTDC 28, quiet: nothing shows), the window continues and the texts go again
     * under the new keys. D-381 (I-463, 2026-12-22 bench): only a new text the person sent starts it, once per text;
     * nothing restarts on a timer. A restart repeated every 10 minutes for an unanswered chat held the device's
     * radio for 5 minutes each time, and group texts to it were lost.
     */
    private fun autoRestart(chats: List<V1DirectConversation>, idle: Boolean): CompanionDirectCommand? {
        if (!idle || store.available != true || !store.blockedKnown || store.people.againActive) return null
        for (chat in chats) {
            val id = restartId(chat.binding.peer)
            if (id !in store.restartAllowed || !store.model.headUnanswered(chat.binding)) continue
            val contact = store.contacts.all().firstOrNull { it.sameKey(chat.binding.peer) } ?: continue
            if (store.blocked.any { it?.contentEquals(chat.binding.peer) == true }) continue
            val command = store.people.startAgain(contact, store.peerName(chat) ?: "", quiet = true) ?: return null
            store.restartAllowed.remove(id)
            store.quietAskedAtMillis = store.nowMillis()
            return command
        }
        return null
    }

    /** Begins the device's start when it is for something this phone or its device agreed to. */
    private fun runStart(result: CompanionDirectResult.PairingStart) {
        val model = store.model
        val expected = if (result.role == CompanionDirectRole.START) store.people.againKey else null
        // I-549: the person nearby this phone asked has accepted: the start of that request, once.
        val asked = if (result.role == CompanionDirectRole.START && !result.again) store.people.askedFor(result.name) else null
        if (asked != null) {
            model.startAgain(result.role, result.code, expected = null, asked = asked)?.let {
                store.people.askStarted()
                store.startingName = asked.name.takeIf(MeshTrailPublicName::valid)
                store.nearbyStart()  // I-342
                queue.addFirst(it)
            }
            return
        }
        // I-415: the start an Accept on a request card made runs with no second tap (DESIGN 4.3); the
        // device checks the other side after the handshake (SR-6).
        val accepted = result.role != CompanionDirectRole.START && store.requests.accepted
        if ((result.again && result.role != CompanionDirectRole.START) || expected != null || accepted) {
            val begin = model.startAgain(result.role, result.code, expected)
            // I-373: which way the start went, in the operation log (by name only).
            if (expected != null) store.people.log(if (begin != null) V1RestartStep.START_READ else V1RestartStep.START_BUSY)
            if (accepted && begin != null) {
                store.requests.started()
                store.startingName = result.name.takeIf(MeshTrailPublicName::valid)
                store.nearbyStart()  // I-342: someone nearby asked and this phone accepted
            }
            begin?.let {
                store.people.againConnecting()
                queue.addFirst(it)
            }
        } else if (result.role == CompanionDirectRole.START) {
            store.people.log(V1RestartStep.START_NOT_ASKED)
        }
    }

    /** I-511: the chat was read again after a quiet restart's start came: begin it only if the chat is still silent. */
    private fun startAfterRead(command: CompanionDirectCommand) {
        val (slot, start) = startHeld ?: return
        if ((command as? CompanionDirectCommand.Read)?.slot != slot) return
        startHeld = null
        dropRestartOnceHeard()
        if (store.people.quietAskingKey != null) runStart(start)
    }

    /**
     * I-511 (2026-12-23 walk): a quiet restart was asked for while the other device was out of range. It came back and
     * the chat worked again, but the start was still begun: the device closed the chat's radio for 5 minutes and
     * nothing went. Heard in the chat since the restart was asked for, the other device needs none.
     */
    private fun dropRestartOnceHeard() {
        val key = store.people.quietAskingKey ?: return
        if (!store.model.heardAfter(key, store.quietAskedAtMillis)) return
        store.people.log(V1RestartStep.CHAT_BACK)
        store.people.againEnded(false)
    }

    /** True when the reply belonged to this session. */
    fun receive(exchange: UInt, payload: ByteArray): Boolean {
        val request = pending ?: return false
        if (request.exchange != exchange || !isCurrent()) return false
        pending = null
        val result = CompanionDirectConfigurationCodec.decodeResult(payload)
        if (result == null || operation(result) != operation(request.wire)) {
            finish(request)
            return true
        }
        val model = store.model
        if (result is CompanionDirectResult.Plain && result.status == CompanionDirectStatus.UNAVAILABLE &&
            (request.command is CompanionDirectCommand.Read || request.command is CompanionDirectCommand.ReadBlocked)
        ) {
            // The device's software has no chats outside a group (not a Link Test build): stop asking.
            store.available = false
            if (settingNext != null) { settingNext = null; contactsOnlySaved(false) }
            queue.clear()
            turnNext.clear()
            changed()
            return true
        }
        val command = request.command
        // A device that has no starts to give is not asked early again on this connection.
        if (command == CompanionDirectCommand.ReadStart && result is CompanionDirectResult.Plain &&
            result.status != CompanionDirectStatus.BUSY) startWatchUntil = 0L
        // D-271: an approval answer says nothing about chats (an older board may refuse the operation).
        val approvalCommand = command is CompanionDirectCommand.ReadApproval ||
            command is CompanionDirectCommand.Approve || command is CompanionDirectCommand.Reject
        if (!approvalCommand) store.available = true
        val invitedPeer = (model.invite as? V1DirectInvite.Finishing)?.binding
        val wasAgain = model.startingAgain
        val before = model.invite
        when {
            // D-295: a chat started again is run without asking: on the side that asked, only while this phone
            // asked a contact and only for that contact (the review must reach that key); on the side whose device
            // answered by itself, the device keeps the pairing to the key it trusts. A first-time start runs only
            // after this person's Accept (I-415), or for the person nearby this phone asked (I-549).
            result is CompanionDirectResult.PairingStart -> {
                dropRestartOnceHeard()
                // I-511: the chat may be back without this phone knowing: a chat is read only now and then. So before
                // a quiet restart is begun, which closes the chat's radio, the chat is read once more.
                val chat = store.people.quietAskingKey?.takeIf { result.role == CompanionDirectRole.START }
                    ?.let { key -> model.conversations.firstOrNull { it.composerEnabled && it.binding.peer.contentEquals(key) } }
                if (chat != null) {
                    startHeld = chat.slot to result
                    queue.addFirst(CompanionDirectCommand.Read(chat.slot))
                } else {
                    runStart(result)
                }
            }
            result is CompanionDirectResult.ContactsOnly -> {
                store.contactsOnly = result.on
                if (command is CompanionDirectCommand.ContactsOnly && command.action != CompanionContactsOnlyAction.READ)
                    contactsOnlySaved(result.on == store.contactsOnlySaving)
            }
            result is CompanionDirectResult.Plain && command is CompanionDirectCommand.ContactsOnly -> {
                if (command.action != CompanionContactsOnlyAction.READ) {
                    contactsOnlySaved(false)
                    notify("Your device didn't save that. Try again.")
                } else store.contactsOnly = null
            }
            result is CompanionDirectResult.Plain && command is CompanionDirectCommand.Forget -> when (result.status) {
                CompanionDirectStatus.OK -> {
                    V1PendingStops.cancelPeer(command.peer)
                    // D-346: a removed person is not shared with again by itself in a later chat.
                    V1RememberedSharing.forget(command.peer)
                    store.model.endedGone(command.peer)  // I-538: the device deleted the location link too
                    store.contacts.remove(command.peer)
                    V1ContactsRevision.bump()
                    runCatching { store.contactRemoved(command.peer) }
                }
                CompanionDirectStatus.REFUSED -> notify("End the chat with this device first.")
                else -> notify("Your device didn't remove it. Try again.")
            }
            result is CompanionDirectResult.ApprovalSlot -> {
                // Keep the slot already on screen while it is the same one (only the time left changes).
                val shown = store.approval
                store.approval = if (shown != null && shown.sameSlot(result)) shown else result
            }
            result is CompanionDirectResult.Plain && command is CompanionDirectCommand.ReadApproval ->
                store.approval = null
            result is CompanionDirectResult.Plain &&
                (command is CompanionDirectCommand.Approve || command is CompanionDirectCommand.Reject) -> {
                store.approval = null
                // I-267: the device took the Reject of a cancelled attempt: its review, and the attempt, ended.
                if (command is CompanionDirectCommand.Reject && result.status == CompanionDirectStatus.OK &&
                    store.boardPairCancelActive()) store.boardPairCancel = store.boardPairCancel?.copy(rejected = true)
                if (command is CompanionDirectCommand.Approve && result.status != CompanionDirectStatus.OK) {
                    notify(when (result.status) {
                        CompanionDirectStatus.EXPIRED -> "The request ran out of time. Start again on both phones."
                        CompanionDirectStatus.STALE -> "That request has already ended."
                        else -> "Your device didn't take the approval. Start again on both phones."
                    })
                }
            }
            result is CompanionDirectResult.BlockedPeer -> {
                store.blocked[result.slot] = result.peer
                if (result.slot == CompanionDirectConfigurationCodec.BLOCKED - 1) store.blockedKnown = true
            }
            result is CompanionDirectResult.Location -> {
                val chat = model.rows.firstOrNull { it.slot == result.slot && it.generation == result.generation }
                locationFailures = 0
                if (chat != null) {
                    store.peerLocations[chat.binding] = V1DirectPeerLocation(result.latitudeE4,
                        result.longitudeE4, result.ageSeconds.toLong(), store.nowMillis(), result.generation, result.current)
                    // D-324: a position is the other device heard, when it was sent (its age counted back).
                    model.heard(chat.binding, store.nowMillis() - result.ageSeconds.toLong() * 1_000L)
                }
            }
            result is CompanionDirectResult.Plain && command is CompanionDirectCommand.PollLocation -> {
                val chat = model.rows.firstOrNull { it.slot == command.slot }
                when (result.status) {
                    CompanionDirectStatus.BUSY -> { locationFailures = 0; chat?.let { store.peerLocations.remove(it.binding) } }
                    CompanionDirectStatus.STALE -> { locationFailures = 0; readAgain(command.slot) }
                    else -> locationFailures++
                }
            }
            result is CompanionDirectResult.Plain && command is CompanionDirectCommand.PollReceived -> {
                if (result.status == CompanionDirectStatus.STALE) readAgain(command.slot)
                if (result.status == CompanionDirectStatus.BUSY) model.endAgain(command.slot)?.let { queue.addFirst(it) }
            }
            result is CompanionDirectResult.Plain && command is CompanionDirectCommand.Collected -> {
                val chat = model.conversations.firstOrNull { it.slot == command.slot }
                // Busy: no room on the board yet. Stale: read the chat; the receipt goes under the new keys.
                val keep = result.status == CompanionDirectStatus.BUSY || result.status == CompanionDirectStatus.STALE
                chat?.let { model.collectedAnswered(it.binding, command.messageId, keep) }
                // I-527: receipts still waiting follow at once.
                if (!keep) chat?.let { model.pollCollected(it.binding) }?.let { queue.addFirst(it) }
                if (result.status == CompanionDirectStatus.STALE) readAgain(command.slot)
            }
            result is CompanionDirectResult.Plain && command is CompanionDirectCommand.Send -> {
                model.conversations.firstOrNull { it.slot == command.text.slot }
                    ?.let { model.sendAnswered(it.binding, command.text.messageId, result.status) }
                afterPlain(command, result.status, request.user)
            }
            result is CompanionDirectResult.Plain && command is CompanionDirectCommand.PollDelivery -> {
                val chat = model.conversations.firstOrNull { it.slot == command.slot }
                when (result.status) {
                    CompanionDirectStatus.BUSY -> Unit
                    CompanionDirectStatus.STALE -> readAgain(command.slot)
                    else -> chat?.let { model.deliveryUnknown(it.binding, command.messageId) }
                }
            }
            people(command) -> {
                val wasAnswered = store.people.askAnswered
                store.people.onResult(command, result)?.let { queue.addFirst(it) }
                // I-342: this phone's request to a person nearby was answered; their chat follows.
                if (!wasAnswered && store.people.askAnswered) store.nearbyStart()
            }
            command is CompanionDirectCommand.ReadRequest || command is CompanionDirectCommand.Answer -> {
                store.requests.onResult(command, result)?.let { notify(it) }
                if (store.requests.accepted) queue.addFirst(CompanionDirectCommand.ReadStart)
            }
            result is CompanionDirectResult.Received -> {
                val before = model.conversations.firstOrNull { it.slot == result.text.slot }
                    ?.let { model.messages(it.binding).size } ?: 0
                model.onResult(result)
                val chat = model.conversations.firstOrNull { it.slot == result.text.slot }
                if (chat != null) {
                    val messages = model.messages(chat.binding)
                    // A text that came again (D-264) is not shown or announced twice.
                    if (messages.size > before) {
                        onReceived(V1DirectChatEntry(chat, messages, peerName = store.peerName(chat)), messages.last())
                    }
                    // I-527: its receipt goes at once, then the next text is asked for, until the device has none.
                    model.pollReceived(chat.binding)?.let { queue.addFirst(it) }
                    model.pollCollected(chat.binding)?.let { queue.addFirst(it) }
                }
            }
            else -> {
                val endedBefore = (result as? CompanionDirectResult.Conversation)
                    ?.let { read -> model.endedSharing.firstOrNull { it.slot == read.slot } }
                val follow = model.onResult(result)
                if (follow != null) queue.addFirst(follow)
                // I-538: nobody shares there any more, so the device let the link go: no Stop has to wait for it.
                endedBefore?.takeIf { gone -> model.rows.none { it.binding.peer.contentEquals(gone.binding.peer) } }?.let {
                    V1PendingStops.cancel(it.binding)
                    store.peerLocations.remove(it.binding)
                }
                // I-527: the other phone has this text. D-428: the next one goes at once; else ask about another that
                // went out before.
                if (result is CompanionDirectResult.Delivery && result.phase == CompanionDirectDelivery.COLLECTED)
                    model.conversations.firstOrNull { it.slot == result.slot && it.generation == result.generation }?.let {
                        if (model.goesNow(it.binding)) sendNext.putIfAbsent(it.binding, false)
                        else model.pollDelivery(it.binding)?.let { ask -> queue.addFirst(ask) }
                    }
                // I-328: a notice about a chat the device no longer has (ended, or the device erased) goes with it.
                val noticeChat = store.noticeChat
                if (result is CompanionDirectResult.Conversation && noticeChat != null && model.conversation(noticeChat) == null)
                    notify(null)
                // D-271 (DESIGN.md 5.1): a board this phone has a chat with is remembered, even after the chat ends.
                // D-287: with the name the device sent inside the chat's session, once it came (a device on older
                // firmware sends none: remembered by key only). D-423: a later, different name is taken too, and the
                // chat says so (V1ContactMemory.takeName).
                if (result is CompanionDirectResult.Conversation && result.state == CompanionDirectState.READY) {
                    result.binding?.let { chat ->
                        val name = model.conversation(chat)?.deviceName.orEmpty()
                        // I-342: a new contact from a chat started with a person nearby says so; otherwise by code. A
                        // contact already known keeps the source it was added with.
                        val isNew = store.contacts.find(chat.peer) == null
                        val nearby = isNew && store.nearbyStartUntil != 0L && store.elapsedMillis() < store.nearbyStartUntil
                        val source = if (nearby) MeshTrailContactSource.NEARBY else MeshTrailContactSource.CODE
                        if (store.contacts.remember(chat.peer, name, source = source) && nearby) store.nearbyStartUntil = 0L
                        store.contacts.takeName(chat.peer, name, store.nickname) { line -> model.nameChanged(chat, line) }
                    }
                }
                if (result is CompanionDirectResult.Plain) afterPlain(command, result.status, request.user)
                startAfterRead(command)
            }
        }
        (model.invite as? V1DirectInvite.Finishing)?.takeIf { it.again }?.let { store.startNamed(it.binding) }  // I-605
        // D-295: a chat started again ended its setup: said on the Contacts page that asked for it.
        if (wasAgain && !model.startingAgain) {
            store.startingName = null
            val ended = model.invite as? V1DirectInvite.Ended
            val started = ended?.outcome == V1DirectOutcome.CONNECTED
            if (store.people.askRunning) {
                if (store.people.askEnded(started, invitedPeer)) invitedPeer?.let { store.shareWhenReady += it }
            } else store.people.againEnded(started)
        }
        // Requirement 7: a choice made during the invitation follows the chat it started.
        val invite = model.invite
        if (invite is V1DirectInvite.Ended && before !is V1DirectInvite.Ended && !wasAgain) {
            if (invite.outcome == V1DirectOutcome.CONNECTED && invitedPeer != null && store.shareChoice) {
                store.shareWhenReady += invitedPeer
            }
            store.shareChoice = false
        }
        store.stillSendingOver((command as? CompanionDirectCommand.Send)?.takeIf {
            result is CompanionDirectResult.Plain && result.status == CompanionDirectStatus.OK }?.let(::chatOf))
        changed()
        return true
    }

    private fun afterPlain(command: CompanionDirectCommand, status: CompanionDirectStatus, user: Boolean = true) {
        val ok = status == CompanionDirectStatus.OK
        when (command) {
            is CompanionDirectCommand.Finish -> if (ok) {
                settleUntil = store.elapsedMillis() + DIRECT_SETTLE_MILLIS
                settleBefore = store.model.conversations.filter { it.composerEnabled }.map { it.binding }.toSet()
                readAll()
            }
            is CompanionDirectCommand.End -> if (ok) {
                // Closing a chat clears its pin and any sharing choice (V1_LOCATION_SHARING.md). D-335 (I-431): End
                // leaves this phone's sharing as it was, so a Stop still waiting for that device stays and goes.
                // I-538: a device that keeps the location link keeps the other person's position too.
                if (command.keepLocation) store.model.chatEnded(command.binding) else store.peerLocations.remove(command.binding)
                store.shareWhenReady.remove(command.binding)
                readAll()
            } else store.model.endUndone(command.binding)  // I-388: the device kept the chat
            is CompanionDirectCommand.Reopen -> {
                val asked = reopening
                reopening = null
                when (status) {
                    CompanionDirectStatus.OK -> store.model.reopened(command.binding)
                    // The link is gone (nobody shares any more): the chat is started as with any contact.
                    CompanionDirectStatus.STALE -> asked?.let { store.people.startAgain(it.contact, it.name) }
                        ?.let { queue.addFirst(it) }
                    else -> notify("Your device didn't open the chat. Try again.", peer = command.binding.peer)
                }
                readAll()
            }
            is CompanionDirectCommand.Block -> {
                if (ok) {
                    V1PendingStops.cancel(command.binding)
                    store.peerLocations.remove(command.binding)
                    store.shareWhenReady.remove(command.binding)
                    if ((store.model.invite as? V1DirectInvite.Review)?.binding == command.binding) store.model.blockedInvite()
                    // D-295: one tap each to hide from people nearby and to take only contacts' requests.
                    store.afterBlock = true
                    readAll()
                    readBlocked()
                } else {
                    store.model.endUndone(command.binding)  // I-388: the device kept the chat
                    notify("Your device didn't block it. Try again.")
                }
            }
            is CompanionDirectCommand.BlockKey -> when (status) {
                CompanionDirectStatus.OK -> {
                    V1PendingStops.cancelPeer(command.peer)
                    // D-346: as Block in a chat (Stop sharing), a device blocked from Contacts is forgotten too.
                    V1RememberedSharing.forget(command.peer)
                    store.model.endedGone(command.peer)
                    // D-295: one tap each to hide from people nearby and to take only contacts' requests.
                    store.afterBlock = true
                    readAll()
                    readBlocked()
                }
                CompanionDirectStatus.REFUSED ->
                    notify("Your device doesn't know this device. Start a chat with it first.", peer = command.peer)
                CompanionDirectStatus.FULL ->
                    notify("Your device's block list is full. Unblock a device first.", peer = command.peer)
                else -> notify("Your device didn't block it. Try again.", peer = command.peer)
            }
            is CompanionDirectCommand.Unblock -> if (ok) {
                readBlocked()
                // D-296: an unblocked device is a newly discovered one, not a contact: its device no longer trusts
                // it, so Start a chat from Contacts could only fail (bench 2026-12-15 showed a stale "Chat
                // started"). The phone forgets it too; a new chat takes the first-time steps.
                store.contacts.remove(command.peer)
                V1ContactsRevision.bump()
                runCatching { store.contactRemoved(command.peer) }
                store.people.dismissAgain(command.peer)
            } else notify("Your device didn't unblock it. Try again.", peer = command.peer)
            // A copy sent again by itself says nothing: it goes again later (D-264).
            is CompanionDirectCommand.Send -> if (!ok && user) notify(when (status) {
                CompanionDirectStatus.BUSY -> V1DirectChatRules.STILL_SENDING.also { store.stillSendingId = command.text.messageId }
                CompanionDirectStatus.STALE -> "The secure connection was renewed. MeshTrail will send it again."
                else -> "Not sent: your device refused this message."
            }, chatOf(command)).also { if (status == CompanionDirectStatus.STALE) readAll() }
            else -> Unit
        }
    }

    /** A Ready chat, or an ended one with live keys (I-538), by its binding, for its location audience. */
    fun readyConversation(binding: CompanionDirectBinding): V1DirectConversation? =
        store.model.row(binding)?.takeIf { it.locationReady }

    /**
     * I-380: every chat the device lists, Ready or not, and the ended ones it keeps for location (I-538); its sharing
     * can be read and turned off by its ID (D-286).
     */
    fun listedBindings(): List<CompanionDirectBinding> = store.model.rows.map { it.binding }
    fun listed(binding: CompanionDirectBinding): Boolean = store.model.row(binding) != null

    fun lost(exchange: UInt) {
        val request = pending ?: return
        if (request.exchange != exchange || !isCurrent()) return
        pending = null
        // A board without location in chats stays silent: don't ask it again on this link.
        if (request.command is CompanionDirectCommand.PollLocation) locationFailures++
        finish(request)
    }

    /** The message on its way in the next chat of [sendNext] that is due; [urgent]: only Need assistance. */
    private fun nextWritten(urgent: Boolean): Pair<CompanionDirectCommand, Boolean>? {
        while (true) {
            val binding = sendNext.keys.firstOrNull { !urgent || store.model.urgentWaits(it) } ?: return null
            val user = sendNext.remove(binding) == true
            store.model.resendDue(binding)?.let { return it to user }
        }
    }

    /**
     * #581 review: what waits for the lane never goes once an update is needed. Texts stay in their queue; a waiting
     * action is undone and the chat says why.
     */
    fun dropWaiting(notice: String) {
        if (closed) return
        if (settingNext != null) { settingNext = null; contactsOnlySaved(false); changed() }
        val waiting = userNext
        if (waiting == null && sendNext.isEmpty()) return
        userNext = null
        userNextSlot = null
        sendNext.clear()
        waiting?.let(::abandon)
        notify(notice)
        changed()
    }

    fun close() {
        closed = true
        settingNext = null
        store.contactsOnlySaving = null
        val shown = userNext != null || sendNext.isNotEmpty() || pending?.command?.let(::ends) == true
        pending?.let { abandon(it.command) }
        // Texts waiting for the lane never left this phone: they stay in their queue and go once the chat is back.
        userNext?.let(::abandon)
        pending = null
        userNext = null
        userNextSlot = null
        sendNext.clear()
        queue.clear()
        turnNext.clear()
        store.model.linkChanged()
        if (shown) changed()
    }

    /** A request that will get no answer: never sent again by itself, and the invitation ends. */
    private fun abandon(command: CompanionDirectCommand) {
        when (command) {
            is CompanionDirectCommand.Send -> store.model.conversations.firstOrNull { it.slot == command.text.slot }
                ?.let { store.model.deliveryUnknown(it.binding, command.text.messageId) }
            is CompanionDirectCommand.Begin -> store.model.inviteNotSent()
            // I-388: an End or Block marked the chat ended here when tapped. Unconfirmed, the mark goes and the
            // chat stays as it was; the screen says it was not sent.
            is CompanionDirectCommand.End -> notEnded(command.binding, V1DirectChatRules.END_NOT_SENT)
            is CompanionDirectCommand.Block -> notEnded(command.binding, V1DirectChatRules.BLOCK_NOT_SENT)
            else -> Unit
        }
    }

    private fun ends(command: CompanionDirectCommand) =
        command is CompanionDirectCommand.End || command is CompanionDirectCommand.Block

    private fun notEnded(binding: CompanionDirectBinding, notice: String) {
        store.model.endUndone(binding)
        if (store.model.openedByOldText(binding)) return  // I-538: not the person's End; it goes again by itself
        notify(notice, binding.takeIf { store.model.conversation(it) != null })
    }

    private fun contactsOnlySaved(saved: Boolean) {
        store.contactsOnlyFailed = !saved && store.contactsOnlySaving != null
        store.contactsOnlySaving = null
    }

    private fun finish(request: Pending) {
        val command = request.command
        if (command == CompanionDirectCommand.ReadStart) startWatchUntil = 0L
        store.people.lost(command)
        if (command is CompanionDirectCommand.ContactsOnly && command.action != CompanionContactsOnlyAction.READ) contactsOnlySaved(false)
        if (command is CompanionDirectCommand.Begin) {
            store.model.inviteNotSent()
            store.startingName = null
            if (store.people.askRunning) store.people.askEnded(false) else store.shareChoice = false
        }
        // I-388: an End or Block with no answer is not marked as done; the device's next read shows the chat.
        if (command is CompanionDirectCommand.End) store.model.endUndone(command.binding)
        if (command is CompanionDirectCommand.Block) store.model.endUndone(command.binding)
        if (command is CompanionDirectCommand.Send) {
            // It may have reached the device; it goes again by itself with the same id (D-264), and the
            // other phone shows it once.
            abandon(command)
            if (request.user) notify("Your device didn't confirm this message. MeshTrail will try again.", chatOf(command))
        } else if (request.user) {
            notify("Your device didn't answer. Try again.")
        }
        changed()
    }

    /** I-328: a notice tied to the chat it is about ([chat]), or to nothing (the invitation, the device). */
    private fun notify(text: String?, chat: CompanionDirectBinding? = null, peer: ByteArray? = null) {
        store.notice = text
        store.noticeChat = chat.takeIf { text != null }
        store.noticePeer = peer?.takeIf { text != null }?.let(::peerHex)
    }

    private fun chatOf(command: CompanionDirectCommand): CompanionDirectBinding? =
        (command as? CompanionDirectCommand.Send)?.let { send -> store.model.conversations.firstOrNull { it.slot == send.text.slot }?.binding }

    private fun readAll() {
        queue.removeAll { it is CompanionDirectCommand.Read }
        repeat(CompanionDirectConfigurationCodec.CONVERSATIONS) { queue.addLast(CompanionDirectCommand.Read(it)) }
    }

    private fun readBlocked() {
        queue.removeAll { it is CompanionDirectCommand.ReadBlocked }
        repeat(CompanionDirectConfigurationCodec.BLOCKED) { queue.addLast(CompanionDirectCommand.ReadBlocked(it)) }
    }

    private fun request(asked: CompanionDirectCommand, user: Boolean): Boolean {
        // I-538: chosen as it goes, so an End that waited for the device's version answer still keeps sharing on.
        val command = if (asked is CompanionDirectCommand.End && deviceHas(CompanionFeature.LOCATION_AFTER_END))
            asked.copy(keepLocation = true) else asked
        // I-563: Need assistance goes before the texts the device holds, when the device can do that. Chosen as it goes,
        // so another device, or one whose version answer is still to come, gets the ordinary send.
        val wire = if (command is CompanionDirectCommand.Send && V1DirectQueue.urgent(command.text.text) &&
            deviceHas(CompanionFeature.SEND_FIRST)) CompanionDirectCommand.SendFirst(command.text) else command
        val exchange = CompanionDirectConfigurationCodec.encode(wire)?.let { payload -> allocate()?.let { it to payload } }
        if (exchange == null) {
            if (command is CompanionDirectCommand.ContactsOnly && user) contactsOnlySaved(false)
            if (command is CompanionDirectCommand.Send) finish(Pending(0u, command, user))
            else if (user) { abandon(command); notify("Your device didn't take this. Try again."); changed() }
            return false
        }
        val (id, payload) = exchange
        val request = Pending(id, command, user, wire)
        pending = request
        if (user) changed()
        val written = try { send(id, payload) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            finish(request)
            return false
        }
        return true
    }

    private fun people(command: CompanionDirectCommand) = command is CompanionDirectCommand.Search ||
        command is CompanionDirectCommand.ReadHeard || command is CompanionDirectCommand.Ask ||
        command is CompanionDirectCommand.Again ||
        command == CompanionDirectCommand.ReadOutgoing

    private fun operation(command: CompanionDirectCommand): CompanionDirectOperation = when (command) {
        is CompanionDirectCommand.Begin -> CompanionDirectOperation.BEGIN
        CompanionDirectCommand.Review -> CompanionDirectOperation.REVIEW
        is CompanionDirectCommand.Accept -> CompanionDirectOperation.ACCEPT
        CompanionDirectCommand.Decline -> CompanionDirectOperation.DECLINE
        is CompanionDirectCommand.Finish -> CompanionDirectOperation.FINISH
        is CompanionDirectCommand.Read -> CompanionDirectOperation.READ
        is CompanionDirectCommand.End ->
            if (command.keepLocation) CompanionDirectOperation.END_CHAT else CompanionDirectOperation.END
        is CompanionDirectCommand.Reopen -> CompanionDirectOperation.REOPEN
        is CompanionDirectCommand.Block -> CompanionDirectOperation.BLOCK
        is CompanionDirectCommand.BlockKey -> CompanionDirectOperation.BLOCK_KEY
        is CompanionDirectCommand.Unblock -> CompanionDirectOperation.UNBLOCK
        is CompanionDirectCommand.ReadBlocked -> CompanionDirectOperation.READ_BLOCKED
        is CompanionDirectCommand.Send -> CompanionDirectOperation.SEND
        is CompanionDirectCommand.SendFirst -> CompanionDirectOperation.SEND_FIRST
        is CompanionDirectCommand.PollReceived -> CompanionDirectOperation.RECEIVED
        is CompanionDirectCommand.PollDelivery -> CompanionDirectOperation.DELIVERY
        is CompanionDirectCommand.PollLocation -> CompanionDirectOperation.LOCATION
        is CompanionDirectCommand.Collected -> CompanionDirectOperation.COLLECTED
        CompanionDirectCommand.ReadApproval -> CompanionDirectOperation.APPROVAL
        is CompanionDirectCommand.Approve -> CompanionDirectOperation.APPROVE
        is CompanionDirectCommand.Reject -> CompanionDirectOperation.REJECT
        is CompanionDirectCommand.Search -> CompanionDirectOperation.SEARCH
        is CompanionDirectCommand.ReadHeard -> CompanionDirectOperation.HEARD
        is CompanionDirectCommand.Ask -> CompanionDirectOperation.ASK
        CompanionDirectCommand.ReadOutgoing -> CompanionDirectOperation.OUTGOING
        is CompanionDirectCommand.ReadRequest -> CompanionDirectOperation.REQUESTS
        is CompanionDirectCommand.Answer -> CompanionDirectOperation.ANSWER
        CompanionDirectCommand.ReadStart -> CompanionDirectOperation.START
        is CompanionDirectCommand.Forget -> CompanionDirectOperation.FORGET
        is CompanionDirectCommand.Again -> CompanionDirectOperation.AGAIN
        is CompanionDirectCommand.ContactsOnly -> CompanionDirectOperation.CONTACTS_ONLY
    }

    private fun operation(result: CompanionDirectResult): CompanionDirectOperation = when (result) {
        is CompanionDirectResult.Plain -> result.operation
        is CompanionDirectResult.Reviewed -> CompanionDirectOperation.REVIEW
        is CompanionDirectResult.Conversation -> CompanionDirectOperation.READ
        is CompanionDirectResult.BlockedPeer -> CompanionDirectOperation.READ_BLOCKED
        is CompanionDirectResult.Received -> CompanionDirectOperation.RECEIVED
        is CompanionDirectResult.Delivery -> CompanionDirectOperation.DELIVERY
        is CompanionDirectResult.Location -> CompanionDirectOperation.LOCATION
        is CompanionDirectResult.ApprovalSlot -> CompanionDirectOperation.APPROVAL
        is CompanionDirectResult.Heard -> CompanionDirectOperation.HEARD
        is CompanionDirectResult.Outgoing -> CompanionDirectOperation.OUTGOING
        is CompanionDirectResult.Request -> CompanionDirectOperation.REQUESTS
        is CompanionDirectResult.PairingStart -> CompanionDirectOperation.START
        is CompanionDirectResult.ContactsOnly -> CompanionDirectOperation.CONTACTS_ONLY
    }
}
