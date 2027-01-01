package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import io.github.nbjelanovic.otprotocol.MeshTrailPublicName
import io.github.nbjelanovic.otprotocol.MeshTrailReplyToken
import kotlinx.coroutines.flow.MutableStateFlow

/** Where an invitation to talk outside a group stands (A6). The board owns consent; this only mirrors it. */
sealed interface V1DirectInvite {
    data object None : V1DirectInvite
    /**
     * [again] (D-295): a chat started again with a contact, run without asking the person. [expected]: the hex of
     * the contact's full key this phone asked (the one who starts); null on the side the device answered by itself
     * (its device trusts the other one and keeps the pairing to exactly that key). [asked] (I-549): the person
     * nearby this phone asked; the device reached must be the one behind that entry.
     */
    data class Waiting(
        val role: CompanionDirectRole,
        val code: Int,
        val again: Boolean = false,
        val expected: String? = null,
        val asked: CompanionDirectResult.Heard? = null,
    ) : V1DirectInvite {
        override fun toString() = "Waiting(role=$role, again=$again, code=redacted)"
    }
    /** The device named the other one; this phone's Accept is on its way, without asking the person (I-539, D-295). */
    data class Review(val binding: CompanionDirectBinding, val again: Boolean = false) : V1DirectInvite
    /** This board said yes; waiting for the other board to confirm. */
    data class Finishing(val binding: CompanionDirectBinding, val again: Boolean = false) : V1DirectInvite
    /**
     * [binding]: the chat it is about, when there is one: the chat just started (CONNECTED, I-326) or the chat
     * with that device this device is still ending (ALREADY, I-325).
     */
    data class Ended(val outcome: V1DirectOutcome, val binding: CompanionDirectBinding? = null) : V1DirectInvite
}

/** Text message ids stay below the board's location id space (top bit set). */
internal const val TEXT_ID_MAX = 0x7fff_ffffu

/** I-254: how long a chat by code looks before the screen says no device with that code was found yet. */
internal const val V1_CODE_NOT_FOUND_MILLIS = 60_000L

/** D-295: how long a chat the device dropped by itself keeps its messages for the same device's new chat. */
internal const val DIRECT_CARRY_MILLIS = 10L * 60_000L

private fun hex(bytes: ByteArray) = bytes.joinToString("") { "%02x".format(it) }

/**
 * D-264 (I-213): a sent text stays on this phone until the other phone says it has it ("collected").
 * Until then it goes again with the same message id. Nothing about the text is kept in the board's flash.
 *
 * D-428 (I-563): others wait behind it ([V1DirectQueue]), so it is never given up, and one that did not reach the other
 * device goes again every [DIRECT_RESEND_FIRST_MILLIS]. One the other device has only waits for its phone: its copies
 * ask for the receipt, up to [DIRECT_RESEND_DELIVERED_MILLIS] apart. After [DIRECT_RESEND_WINDOW_MILLIS] both go every
 * [DIRECT_RESEND_MAX_MILLIS]. Hearing the other device sends it at once, whatever the wait. The repeats of several
 * waiting chats go at least [DIRECT_REPEAT_GAP_MILLIS] apart.
 */
internal const val DIRECT_RESEND_FIRST_MILLIS = 60_000L
internal const val DIRECT_RESEND_DELIVERED_MILLIS = 5L * 60_000L
internal const val DIRECT_RESEND_MAX_MILLIS = 30L * 60_000L
/**
 * D-428: an unanswered text keeps the device's radio busy for about 12 s. Repeats in different chats go this far apart,
 * the longest due first, so group messages and positions always find it free in between.
 */
internal const val DIRECT_REPEAT_GAP_MILLIS = 20_000L
internal const val DIRECT_RESEND_WINDOW_MILLIS = 24L * 60L * 60_000L
/**
 * I-528: a text an app before D-428 gave up after 24 hours no longer goes again, but one that reached the other device
 * may still be collected by its phone. Its delivery is asked about once on each connection and then this often, until
 * [DIRECT_LATE_WINDOW_MILLIS] after it was first sent.
 */
internal const val DIRECT_LATE_ASK_MILLIS = 5L * 60_000L
internal const val DIRECT_LATE_WINDOW_MILLIS = 7L * DIRECT_RESEND_WINDOW_MILLIS
/** D-428: how long a receipt may take before a text from the other person asks for it again. */
internal const val DIRECT_RECEIPT_GRACE_MILLIS = 30_000L
/** Sender ids remembered per chat to drop a text that came again. */
internal const val DIRECT_SEEN_IDS = 256
/** Receipts waiting for the board per chat; older ones make room (the sender sends again). */
internal const val DIRECT_COLLECTED_WAITING = 32
/** A board that is busy (sending a text or receipt) is asked again this soon. */
internal const val DIRECT_BUSY_RETRY_MILLIS = 5_000L
/**
 * I-632: a text the device was too busy for is offered again this soon at first: what keeps it busy (a text or receipt
 * of its own) mostly ends within a few seconds. Longer than a poll, so every other poll still asks for new texts.
 * After [DIRECT_BUSY_SOON_FOR_MILLIS] the device's longest single send is over, and the usual waits hold.
 */
internal const val DIRECT_BUSY_SOON_MILLIS = 1_500L
internal const val DIRECT_BUSY_SOON_FOR_MILLIS = 15_000L
/** I-632: how long after a text came the phone asks every second for the next one. */
internal const val DIRECT_TEXT_CAME_MILLIS = 20_000L
/** D-428: Need assistance waits only until the text now on the radio ends (12 s at most), so it is offered more often. */
internal const val DIRECT_URGENT_RETRY_MILLIS = 2_000L
/** I-538: how long an ended chat the device opened by itself waits for its first text before it is shown without. */
internal const val DIRECT_HELD_MILLIS = 30_000L
/**
 * I-320: a sent text left without an answer this long counts as unanswered even when the device never reported it
 * failed: the device took it and still calls it queued (its own tries end within 30 s), or the
 * device keeps refusing it as busy because an earlier frame of this chat still waits for the other device's ACK.
 */
internal const val DIRECT_NO_ANSWER_MILLIS = 60_000L

/**
 * I-330: the check that turned a Send away. The person sees [notice] in the chat; the support log keeps only the
 * name, never the text.
 */
enum class V1DirectSendGuard(val notice: String) {
    /** The app has no ready connection to its device. */
    NOT_CONNECTED("Not sent: your device isn't connected."),
    /** The app was in the middle of updating the screen (it can't take a request at that moment). */
    APP_BUSY("Not sent: MeshTrail was busy. Tap Send again."),
    /** The connection to the device changed under the tap (it reconnected). */
    LINK_CHANGED("Not sent: your device reconnected. Tap Send again."),
    /** An earlier request of the person's is still waiting (one waits at a time). */
    REQUEST_OUT("Your device is still answering. Try again in a moment."),
    /** The chat isn't Ready on the device (no live keys yet). */
    CHAT_NOT_READY("Not sent: this chat isn't ready yet."),
    /** D-428: [V1DirectQueue.LIMIT] messages wait in this chat already. */
    QUEUE_FULL("Queue is full"),
    /** Empty, too long or not sendable text: the chat's own reason is shown instead. */
    INVALID_TEXT("Not sent: this message can't be sent."),
    /** The text didn't fit a request to the device. */
    NOT_ENCODABLE("Not sent: your device can't take this message."),
    /** D-354: the version check found the app or the device must be updated first. */
    UPDATE_NEEDED("Not sent: the app or your device needs an update first."),
}

/**
 * NOT_CONNECTED: the device's attempt to reach the other device ended (a refused review or finish).
 * ALREADY (I-325): this device's earlier chat with that device is still ending, so the device refused the new one
 * for now. A chat it still has (accepted or ready) is replaced once both boards commit (bench 2026-12-15).
 */
/**
 * [REFUSED]: the device would not begin a code chat at all (it was paired by "Pair two boards"). [ENDED_EARLY]: the
 * attempt had begun and the device ended it without saying why (the code ran out of time, or the other side stopped).
 * I-539: [WRONG_CODE]: the two devices did not have the same code. [OTHER_NEEDS_UPDATE], [NEEDS_UPDATE]: the other
 * device, or this one, cannot prove the code. [TRY_LATER]: too many wrong codes.
 */
enum class V1DirectOutcome {
    CONNECTED, DECLINED, THEY_DECLINED, BLOCKED, FULL, EXPIRED, STALE, REFUSED, UNAVAILABLE, NOT_CONNECTED, ALREADY,
    ENDED_EARLY, WRONG_CODE, OTHER_NEEDS_UPDATE, NEEDS_UPDATE, TRY_LATER,
}

data class V1DirectConversation(
    val slot: Int,
    val state: CompanionDirectState,
    val generation: ULong,
    val binding: CompanionDirectBinding,
    /**
     * D-287: the other device's own public name, as its board last reported it in this chat's authenticated
     * session (null: none yet, or a device on older firmware). Kept while the board has none to report again (after
     * a restart). What the chat is called comes from [V1DirectChatRules.peerName].
     */
    val deviceName: String? = null,
) {
    /** Text may be sent only on a Ready conversation with a live traffic generation from the board. */
    val composerEnabled: Boolean get() = state == CompanionDirectState.READY && generation != 0uL
    /** I-538: the chat has ended; only its location sharing goes on. */
    val ended: Boolean get() = state == CompanionDirectState.ENDED
    /** Positions may go both ways: a Ready chat, or an ended one with live keys. */
    val locationReady: Boolean get() = composerEnabled || (ended && generation != 0uL)
    override fun toString() = "V1DirectConversation(slot=$slot, state=$state)"
}

data class V1DirectMessage(
    val messageId: UInt,
    val outgoing: Boolean,
    val text: String,
    val delivery: CompanionDirectDelivery?,
    /** When this phone sent or received it (task 6: time shown in the chat). */
    val atMillis: Long = 0L,
    /** The traffic generation a sent message went out under; its delivery is asked only under it. */
    val generation: ULong = 0uL,
    /** Received: the other phone's message id, the same on every copy of this text (D-264). */
    val senderId: UInt = 0u,
    /** Sent: copies sent so far, and when the next one goes if the other phone hasn't collected it. */
    val attempts: Int = 1,
    val nextAttemptMillis: Long = 0L,
    /** Sent: the resend window ended without the other phone collecting it. */
    val gaveUp: Boolean = false,
    /**
     * Sent: the device reported a copy failed or unconfirmed, or a minute passed without an answer (I-320). Cleared
     * when any later acknowledgement in this chat shows the other device can be reached.
     */
    val missedAck: Boolean = false,
    /** Sent: when the device last took a copy of it (0: not yet). */
    val takenAtMillis: Long = 0L,
    /** Sent: since when the device has refused every copy as busy (0: it isn't held back). */
    val heldSinceMillis: Long = 0L,
    /**
     * I-305 (audit A-10): when it was first sent on the elapsed clock, for the resend window. [atMillis] is the phone's
     * clock, shown in the chat; a clock change must neither stall resends nor end them early. Not kept in the file:
     * after an app restart it is counted back from [atMillis] once.
     */
    val sentElapsedMillis: Long = 0L,
    /** D-428: written, and never taken by this phone's device: no one else can have it, so it may still be changed. */
    val onPhone: Boolean = false,
    /** D-428: when it first went to the device, on the phone's clock (0: with [atMillis]). Not kept in the file. */
    val wentAtMillis: Long = 0L,
) {
    /** Written here and not yet collected by the other phone: on its way or in the queue ([V1DirectQueue]). */
    val retrying: Boolean get() = outgoing && !gaveUp && delivery != CompanionDirectDelivery.COLLECTED
    override fun toString() = "V1DirectMessage(outgoing=$outgoing, delivery=$delivery, text=redacted)"
}

/**
 * D-423: the other device changed its name in this chat, from [old] to [new]. [lookalike]: the contact the new name
 * looks like, if any, for the warning beside it. Not a text: it never counts as unread and makes no notification.
 */
data class V1DirectNameLine(val old: String, val new: String, val atMillis: Long, val lookalike: String? = null) {
    override fun toString() = "V1DirectNameLine(lookalike=${lookalike != null}, redacted)"
}

/**
 * The phone side of conversations outside a group. Pure state: every method returns the next
 * command to send to the protected board connection, or null. The board's answers come back
 * through [onResult]. Drafts stay on the phone and are only offered once the exact same
 * conversation (peer and scope) is Ready; a different peer in a slot drops them.
 */
class V1DirectConversations(
    /** The phone's clock: the times shown in the chat, and "not answering since". */
    private val nowMillis: () -> Long = System::currentTimeMillis,
    /** Ids start at a random place so a restarted app does not reuse the ids the other phone has seen. */
    firstMessageId: UInt = (java.security.SecureRandom().nextInt(TEXT_ID_MAX.toInt()) + 1).toUInt(),
    /**
     * I-305 (audit A-10): the elapsed clock for every resend, receipt and wait timer ([V1DirectMessage.nextAttemptMillis],
     * takenAtMillis, heldSinceMillis, the resend window), so a phone clock change never stalls or rushes them. The
     * app's store passes its elapsed clock; a model made on its own (tests) runs both on one clock.
     */
    private val elapsedMillis: () -> Long = nowMillis,
) {
    var invite: V1DirectInvite = V1DirectInvite.None
        private set
    /** OT-0664: test builds follow how each text goes; null in a release. */
    internal var trace: V1TextTrace? = null
    private val slots = arrayOfNulls<V1DirectConversation>(CompanionDirectConfigurationCodec.CONVERSATIONS)
    private val drafts = HashMap<CompanionDirectBinding, String>()
    private val messages = HashMap<CompanionDirectBinding, MutableList<V1DirectMessage>>()
    /** D-423: the other device's name changes, kept and dropped with the chat's texts. */
    private val names = HashMap<CompanionDirectBinding, List<V1DirectNameLine>>()
    // The board's receive serial the phone has, per conversation and traffic generation.
    private val cursors = HashMap<CompanionDirectBinding, Pair<ULong, UInt>>()
    private var lastSend: Pair<CompanionDirectBinding, UInt>? = null
    /** D-428: [lastSend] was the text's first copy, so a device that refuses it leaves the text on this phone only. */
    private var lastSendFirst = false
    private class Issue(val elapsed: Long, val wall: Long)
    /** D-428: when the last copy went to the device in each chat, and when the person last wrote there. */
    private val lastIssue = HashMap<CompanionDirectBinding, Issue>()
    private val wroteAt = HashMap<CompanionDirectBinding, Long>()
    private class Copy(val id: UInt, val wall: Long, val failed: Boolean)
    /**
     * D-428: a further copy of a message already on the other device that has not reached it: it is off or away now, or
     * its chat is gone. With others waiting behind that message this is the only sign of it.
     */
    private val copyOut = HashMap<CompanionDirectBinding, Copy>()
    /** When a message last went again, in any chat; null: not since the app started. */
    private var lastRepeat: Long? = null
    /** I-632: when a new text last came, in any chat; null: not since the app started. */
    private var lastTextCame: Long? = null
    /** Chats whose other device was just heard, or whose person here just wrote: a repeat there waits for no other chat. */
    private val repeatNow = HashSet<CompanionDirectBinding>()
    private var nextMessageId = firstMessageId.coerceIn(1u, TEXT_ID_MAX)
    // D-264: other phones' ids already shown here, and receipts the board has not taken yet.
    private val seen = HashMap<CompanionDirectBinding, LinkedHashSet<UInt>>()
    private val collected = HashMap<CompanionDirectBinding, LinkedHashSet<UInt>>()
    /** Per chat, so chats asked about in turn don't keep landing on the same text of each. */
    private val deliveryTurns = HashMap<CompanionDirectBinding, Int>()
    /** I-528: when each late text is asked about next on this connection; none yet: now. */
    private val lateAsk = HashMap<Pair<CompanionDirectBinding, UInt>, Long>()
    /** A board with no room for another receipt is asked again after [DIRECT_BUSY_RETRY_MILLIS], so other polls still run. */
    private val collectedPause = HashMap<CompanionDirectBinding, Long>()
    /** D-295: chats this phone asked its device to end or block: their messages go when the device drops them. */
    private val endedHere = HashSet<CompanionDirectBinding>()
    /**
     * D-295: a chat the device dropped by itself (it started again with the same device, under new keys): its
     * messages wait here, by the other device's key, for the new chat to show ([DIRECT_CARRY_MILLIS]).
     */
    private val carried = HashMap<String, Pair<CompanionDirectBinding, Long>>()
    /**
     * D-324 (I-394): when the other device was last heard in each chat on this run of the app: a text from it, a
     * receipt for one of ours, the chat's keys agreed, or a fresh position. A chat first seen Ready counts as heard
     * then. Not kept across a restart.
     */
    private val heardAt = HashMap<CompanionDirectBinding, Long>()
    /** I-538: chats the device had as ended on this run; one it opens by itself is held back ([held]) first. */
    private val wasEnded = HashSet<CompanionDirectBinding>()
    private class Held(val at: Long, var oldText: Boolean = false)
    /**
     * I-538: an ended chat the device opened by itself, until its first text is read. A copy of a text this phone
     * already has also opens it (the sender had no receipt): that is no new chat, and it is ended again.
     */
    private val held = HashMap<CompanionDirectBinding, Held>()
    private val heardGeneration = HashMap<CompanionDirectBinding, ULong>()
    /** D-324: when this phone last asked for the other device's position (Request location the device took). */
    private val requestedAt = HashMap<CompanionDirectBinding, Long>()
    /**
     * I-236: where the chats are kept across an app restart (null: in memory only), what was last written, and
     * the chats read back that the device has not listed yet on this run.
     */
    private var storage: V1DirectChatStorage? = null
    private var saved: V1DirectChatSnapshot? = null
    /**
     * I-617 (2026-12-30 bench): per chat, the time of the newest text the person has seen. They were kept in memory
     * only, so after the app was closed every received text of the chat counted as unread again.
     */
    private var marks: MutableStateFlow<Map<String, Long>>? = null
    /**
     * #467 review: the kept file was read on this run (or an unreadable one set aside). Until then nothing is written:
     * a read that failed this time (a Keystore hiccup at start) must never let an empty snapshot replace the history.
     */
    private var loaded = false
    /** D-339 item 1.2: false once a kept file was found but could not be read this time. */
    internal val opened get() = storage == null || loaded
    private val restored = LinkedHashSet<CompanionDirectBinding>()
    private val slotsRead = BooleanArray(CompanionDirectConfigurationCodec.CONVERSATIONS)

    /** The chats. An ended one whose location sharing goes on (I-538) is not a chat: [endedSharing]. */
    val conversations: List<V1DirectConversation> get() = slots.filterNotNull().filter { !it.ended }

    /** I-538: ended chats the device keeps because either person still shares location. */
    val endedSharing: List<V1DirectConversation> get() = slots.filterNotNull().filter { it.ended }

    /** Every place in use on the device: the chats and [endedSharing]. */
    val rows: List<V1DirectConversation> get() = slots.filterNotNull()

    /**
     * I-419: chats the device dropped by itself while it starts them again with the same device (D-295, D-306), whose
     * new chat is not listed yet. Their messages wait in [carried]; the screens keep them open meanwhile.
     */
    val restartingChats: List<CompanionDirectBinding>
        get() = carried.values.map { it.first }.filter { old ->
            slots.none { it != null && it.binding.peer.contentEquals(old.peer) }
        }

    /** D-428: what waits in this chat. */
    fun queue(binding: CompanionDirectBinding) = V1DirectQueue.of(messages[binding].orEmpty())

    /**
     * D-306, I-511: the message on its way in this chat went unanswered, also the copy that went after the person last
     * wrote here, and the other device was not heard since. Once heard, the chat works again: the waiting messages go
     * over it, and it is not started again for them.
     */
    fun headUnanswered(binding: CompanionDirectBinding): Boolean {
        val list = messages[binding] ?: return false
        val m = list.getOrNull(V1DirectQueue.head(list)) ?: return false
        val issue = lastIssue[binding] ?: return false
        // One the device still calls queued, or never took: a minute from what the person last wrote.
        val waited = elapsedMillis() - (wroteAt[binding] ?: 0L) >= DIRECT_NO_ANSWER_MILLIS
        val ended = when (m.delivery) {
            CompanionDirectDelivery.FAILED, CompanionDirectDelivery.UNCONFIRMED -> m.heldSinceMillis == 0L || waited
            CompanionDirectDelivery.QUEUED -> waited && overdue(m, elapsedMillis())
            else -> false
        }
        val copyLost = copyOut[binding]?.let { it.id == m.messageId && it.failed } == true
        return (V1DirectQueue.unanswered(m) && ended || copyLost) && issue.elapsed >= (wroteAt[binding] ?: Long.MIN_VALUE) &&
            issue.wall >= (heardAt[binding] ?: Long.MIN_VALUE)
    }

    /** I-511: the device with key [peer] was heard in a chat after [sinceMillis]. */
    fun heardAfter(peer: ByteArray, sinceMillis: Long): Boolean =
        heardAt.any { (binding, at) -> at > sinceMillis && binding.peer.contentEquals(peer) }

    fun conversation(binding: CompanionDirectBinding) = conversations.firstOrNull { it.binding == binding }
    fun row(binding: CompanionDirectBinding) = slots.firstOrNull { it?.binding == binding }
    /** I-538: not shown as a chat yet, for at most [DIRECT_HELD_MILLIS]. */
    fun heldBack(binding: CompanionDirectBinding) =
        held[binding]?.let { elapsedMillis() - it.at in 0..DIRECT_HELD_MILLIS } == true

    /** I-538: only an old text opened this chat; the End that closes it again was not asked for by the person. */
    fun openedByOldText(binding: CompanionDirectBinding) = held[binding]?.oldText == true

    /** I-538: no more texts wait in this chat. Its End when only old ones opened it and their receipts have gone. */
    fun endAgain(slot: Int): CompanionDirectCommand? {
        val binding = slots.getOrNull(slot)?.binding ?: return null
        if (!openedByOldText(binding) || !collected[binding].isNullOrEmpty()) return null
        return end(binding)
    }

    /** The person asked for the chat with [peer]: a held one is shown now. True when there was one. */
    fun showHeld(peer: ByteArray): Boolean {
        val binding = held.keys.firstOrNull { it.peer.contentEquals(peer) && conversation(it) != null } ?: return false
        held.remove(binding)
        return true
    }

    fun endedWith(peer: ByteArray) = endedSharing.firstOrNull { it.binding.peer.contentEquals(peer) }
    fun messages(binding: CompanionDirectBinding): List<V1DirectMessage> = messages[binding].orEmpty().toList()

    fun names(binding: CompanionDirectBinding): List<V1DirectNameLine> = names[binding].orEmpty()

    /**
     * D-423: one line per change. The same change again is not said twice (the app stopped, or could not save, before
     * the contact had the new name). The newest [DIRECT_NAME_LINES] stay; they take no place from the texts.
     */
    internal fun nameChanged(binding: CompanionDirectBinding, line: V1DirectNameLine) {
        val now = names(binding)
        if (now.lastOrNull()?.let { it.old == line.old && it.new == line.new } == true) return
        names[binding] = (now + line).takeLast(DIRECT_NAME_LINES)
        save()
    }

    /**
     * I-236: keep the chats on the phone from now on, and read back what an earlier run of the app kept: the
     * history, and the sent texts the other phone has not collected yet, which go again once their chat is Ready
     * (D-264). Only the first storage counts. What is already in memory stays; the file's chats are added to it.
     * I-617: the read marks [seen] are kept with them.
     */
    internal fun attach(storage: V1DirectChatStorage, seen: MutableStateFlow<Map<String, Long>>? = null) {
        if (this.storage != null) return
        this.storage = storage
        marks = seen
        if (load()) save()
    }

    /**
     * #467 review: reads the kept file. Found: its chats are added to memory. Unreadable for good: the file is moved
     * aside before anything new is written. Failed this time: nothing is written until a later read works (each
     * change tries again). True once the file may be written.
     */
    private fun load(): Boolean {
        val target = storage ?: return false
        when (val result = runCatching { target.load() }.getOrDefault(V1DirectChatLoad.Failed)) {
            is V1DirectChatLoad.Found -> {
                restore(result.snapshot)
                saved = result.snapshot
            }
            V1DirectChatLoad.Unreadable -> {
                if (!runCatching { target.keepAside() }.getOrDefault(false)) return false
                saved = null
            }
            V1DirectChatLoad.Failed -> return false
        }
        loaded = true
        return true
    }

    /**
     * Adds the kept chats to what is in memory (#467 review: a late read after a failed one finds texts sent since).
     * A message already in memory keeps its newer state; the kept ones go before it.
     */
    private fun restore(kept: V1DirectChatSnapshot) {
        val now = elapsedMillis()
        val wall = nowMillis()
        // Ids go on where they stopped, so a kept text and a new one never share one.
        if (kept.nextMessageId in 1u..TEXT_ID_MAX &&
            (messages.values.none { list -> list.any { it.outgoing } } || kept.nextMessageId > nextMessageId)
        ) nextMessageId = kept.nextMessageId
        fun same(m: V1DirectMessage) = Triple(m.outgoing, m.messageId, if (m.outgoing) 0u else m.senderId)
        for (chat in kept.chats) {
            val binding = CompanionDirectBinding(V1DirectChatSnapshotCodec.bytes(chat.peer), V1DirectChatSnapshotCodec.bytes(chat.scope))
            val fromFile = chat.messages.map { kept ->
                // A-10: the resend window counts from the first send, counted back once on the phone's clock; a text
                // still to reach the other phone goes again at once (its timer was not kept).
                val m = if (!kept.outgoing) kept else kept.copy(nextAttemptMillis = now,
                    sentElapsedMillis = now - (wall - kept.atMillis).coerceIn(0L, DIRECT_LATE_WINDOW_MILLIS))
                when {
                    // D-428: still only on this phone; it keeps its place in the queue.
                    !m.outgoing || m.onPhone -> m
                    // The app stopped before the device answered this send. It goes again with its id; the other
                    // phone shows a text that came twice once (D-264).
                    m.delivery == null -> m.copy(delivery = CompanionDirectDelivery.FAILED, attempts = 0, nextAttemptMillis = now)
                    // The device had taken it: its answer is awaited from now (I-320).
                    m.delivery == CompanionDirectDelivery.QUEUED -> m.copy(takenAtMillis = now)
                    else -> m
                }
            }
            val current = messages[binding]
            if (current == null) {
                if (fromFile.isNotEmpty()) messages[binding] = fromFile.toMutableList()
            } else {
                val have = current.map(::same).toSet()
                current.addAll(0, fromFile.filter { same(it) !in have })
            }
            if (chat.readAt != 0L) marks?.let { flow ->
                val key = V1ConversationKey.Direct(V1DirectChatRules.tag(binding.peer)).key
                if ((flow.value[key] ?: 0L) < chat.readAt) flow.value += key to chat.readAt
            }
            if (chat.names.isNotEmpty()) names[binding] = (chat.names + names(binding)).distinct().takeLast(DIRECT_NAME_LINES)
            if (chat.seen.isNotEmpty()) seen.getOrPut(binding) { LinkedHashSet() }.addAll(chat.seen)
            if (chat.collected.isNotEmpty()) collected.getOrPut(binding) { LinkedHashSet() }.addAll(chat.collected)
            if (chat.cursor != 0u && binding !in cursors) cursors[binding] = chat.cursorGeneration to chat.cursor
            if (chat.ended) endedHere += binding
            // A chat the device already lists on this connection is current; only the others wait to be judged.
            if (slots.none { it?.binding == binding }) restored += binding
        }
    }

    /** I-236: what is kept: per chat the newest messages; the two timers of a running app are left out. */
    private fun snapshot(): V1DirectChatSnapshot {
        val listed = slots.mapNotNull { it?.binding }
        val known = LinkedHashSet<CompanionDirectBinding>().apply {
            addAll(listed); addAll(messages.keys); addAll(names.keys); addAll(seen.keys); addAll(collected.keys); addAll(cursors.keys)
        }
        val chats = known.mapNotNull { binding ->
            val kept = V1DirectQueue.newest(messages[binding].orEmpty(), DIRECT_SAVED_MESSAGES)
                // A-10: the elapsed-clock timers mean nothing after a phone restart; none is kept.
                .map { if (it.takenAtMillis == 0L && it.heldSinceMillis == 0L && it.nextAttemptMillis == 0L &&
                        it.sentElapsedMillis == 0L && it.wentAtMillis == 0L) it
                    else it.copy(takenAtMillis = 0L, heldSinceMillis = 0L, nextAttemptMillis = 0L, sentElapsedMillis = 0L,
                        wentAtMillis = 0L) }
            val shown = seen[binding].orEmpty().toList()
            val receipts = collected[binding].orEmpty().toList()
            val cursor = cursors[binding]
            val mark = marks?.value?.get(V1ConversationKey.Direct(V1DirectChatRules.tag(binding.peer)).key) ?: 0L
            val readAt = kept.filter { !it.outgoing && it.atMillis <= mark }.maxOfOrNull { it.atMillis } ?: 0L
            if (kept.isEmpty() && shown.isEmpty() && receipts.isEmpty() && cursor == null && names(binding).isEmpty()) null
            else V1DirectSavedChat(hex(binding.peer), hex(binding.scope), kept, shown, receipts,
                cursor?.first ?: 0uL, cursor?.second ?: 0u, binding in endedHere, names(binding), readAt)
        }
        // More chats than there is room for: the ones the device lists stay (they come first). With no chat kept
        // the next id says nothing either, so a phone without chats writes nothing at each start.
        return V1DirectChatSnapshot(if (chats.isEmpty()) 0u else nextMessageId,
            chats.take(DIRECT_SAVED_CHATS).sortedBy { it.peer + it.scope })
    }

    /** I-617: the person has seen more; kept at once, so an app closed right after still knows. */
    internal fun marksChanged() = save()

    /** I-236: written only when something kept changed; a failed write is tried again at the next change. */
    private fun save() {
        trace.tell { directNow(messages.values.asSequence().flatten()) }
        val target = storage ?: return
        // #467 review: never written before the kept file was read (or set aside) on this run.
        if (!loaded && !load()) return
        val now = snapshot()
        if (now == saved) return
        if (runCatching { target.save(now) }.getOrDefault(false)) saved = now
    }

    /** A draft is kept per conversation but only shown with an enabled composer. */
    fun draft(binding: CompanionDirectBinding): String? =
        drafts[binding]?.takeIf { conversation(binding)?.composerEnabled == true }

    fun keepDraft(binding: CompanionDirectBinding, text: String) {
        if (text.isEmpty()) drafts.remove(binding) else drafts[binding] = text
    }

    fun start(role: CompanionDirectRole, code: Int): CompanionDirectCommand? {
        if (invite is V1DirectInvite.Waiting || invite is V1DirectInvite.Review || invite is V1DirectInvite.Finishing) return null
        if (code !in CompanionDirectConfigurationCodec.CODE_MIN..CompanionDirectConfigurationCodec.CODE_MAX) return null
        invite = V1DirectInvite.Waiting(role, code)
        return CompanionDirectCommand.Begin(role, code)
    }

    /**
     * D-295: the device's start of a chat started again (people nearby), run without asking. [expected]: the
     * contact's key this phone asked, when it is the one who starts; the review must reach exactly that key.
     */
    fun startAgain(role: CompanionDirectRole, code: Int, expected: ByteArray?,
        asked: CompanionDirectResult.Heard? = null): CompanionDirectCommand? {
        if (invite is V1DirectInvite.Waiting || invite is V1DirectInvite.Review || invite is V1DirectInvite.Finishing) return null
        if (code !in CompanionDirectConfigurationCodec.CODE_MIN..CompanionDirectConfigurationCodec.CODE_MAX) return null
        invite = V1DirectInvite.Waiting(role, code, again = true, expected = expected?.let(::hex), asked = asked)
        return CompanionDirectCommand.Begin(role, code, peopleNearby = true)
    }

    /** D-295: true while a chat started again is being set up. */
    val startingAgain: Boolean get() = when (val i = invite) {
        is V1DirectInvite.Waiting -> i.again
        is V1DirectInvite.Review -> i.again
        is V1DirectInvite.Finishing -> i.again
        else -> false
    }

    /** Ask the board which peer the authenticated attempt reached. Repeat while it is busy. */
    fun pollReview(): CompanionDirectCommand? = CompanionDirectCommand.Review.takeIf { invite is V1DirectInvite.Waiting }

    fun decline(): CompanionDirectCommand? =
        if (invite is V1DirectInvite.Waiting || invite is V1DirectInvite.Review) CompanionDirectCommand.Decline else null

    fun pollFinish(): CompanionDirectCommand? =
        (invite as? V1DirectInvite.Finishing)?.let { CompanionDirectCommand.Finish(it.binding) }

    fun clearOutcome() {
        if (invite is V1DirectInvite.Ended) invite = V1DirectInvite.None
    }

    fun refresh(): List<CompanionDirectCommand> =
        (0 until CompanionDirectConfigurationCodec.CONVERSATIONS).map { CompanionDirectCommand.Read(it) }

    fun end(binding: CompanionDirectBinding): CompanionDirectCommand? =
        conversation(binding)?.let { endedHere += binding; save(); CompanionDirectCommand.End(binding) }

    fun block(binding: CompanionDirectBinding): CompanionDirectCommand {
        // Blocking is allowed from a pending review too; the board refuses anything it cannot bind.
        endedHere += binding
        save()
        return CompanionDirectCommand.Block(binding)
    }

    /**
     * I-538: the device ended the chat and keeps its location link if either person shares; its next read says which.
     * From now on it is no chat on this phone, so what the other person writes next opens a new, empty one.
     */
    fun chatEnded(binding: CompanionDirectBinding) {
        val index = slots.indexOfFirst { it?.binding == binding }.takeIf { it >= 0 } ?: return
        slots[index] = slots[index]?.copy(state = CompanionDirectState.ENDED)
        wasEnded += binding
        held.remove(binding)
        clearHistory(binding)
        save()
    }

    /** I-538: the device opened an ended chat again; its next read says whether it is Ready. */
    fun reopened(binding: CompanionDirectBinding) {
        val index = slots.indexOfFirst { it?.binding == binding && it.ended }.takeIf { it >= 0 } ?: return
        slots[index] = slots[index]?.copy(state = CompanionDirectState.ACCEPTED, generation = 0uL)
        wasEnded.remove(binding)
        endedHere.remove(binding)
        save()
    }

    /** I-538: the device forgot or blocked [peer]: nothing is shared with it any more. */
    fun endedGone(peer: ByteArray) {
        for (i in slots.indices) slots[i]?.takeIf { it.ended && it.binding.peer.contentEquals(peer) }?.let {
            slots[i] = null
            forget(it.binding)
        }
        save()
    }

    /** I-388: an End or Block the device never confirmed: the chat is no longer marked as ended here. */
    fun endUndone(binding: CompanionDirectBinding) {
        if (endedHere.remove(binding)) save()
    }

    /** Whether this phone ended or blocked [binding] and waits for the device to stop listing it. */
    fun endedHere(binding: CompanionDirectBinding): Boolean = binding in endedHere

    /**
     * D-428: the person wrote [text] in this chat. It takes its place in the queue ([V1DirectQueue]) and goes by itself
     * when its turn comes ([resendDue]), also when this phone's device is off now (I-442). [refused] hears which check
     * turned it away (I-330: a refusal is never silent). Need assistance pressed again while one waits adds nothing.
     */
    fun write(binding: CompanionDirectBinding, text: String, refused: (V1DirectSendGuard) -> Unit = {}): Boolean {
        fun no(guard: V1DirectSendGuard): Boolean { refused(guard); return false }
        conversation(binding)?.takeIf { it.composerEnabled } ?: return no(V1DirectSendGuard.CHAT_NOT_READY)
        if (!fits(text)) return no(V1DirectSendGuard.NOT_ENCODABLE)
        val urgent = V1DirectQueue.urgent(text)
        // D-557: an "I'm OK" that never left is taken back, or it would arrive after this call as if it were about it.
        if (urgent) messages[binding]?.removeAll { it.retrying && it.onPhone && V1Calls.ok(it.text) }
        val list = messages[binding].orEmpty()
        val now = elapsedMillis()
        val full = V1DirectQueue.of(list).full
        // One that left was for the call before it, so this is a new one.
        val already = if (urgent) list.drop(list.indexOfLast { it.outgoing && V1Calls.ok(it.text) } + 1)
            .any { it.retrying && V1DirectQueue.urgent(it.text) }
            else full && V1Calls.prompt(text) && list.any { it.retrying && it.onPhone && it.text == text }
        if (!already) {
            if (full && V1Calls.rank(text) == 2) return no(V1DirectSendGuard.QUEUE_FULL)
            val id = nextMessageId
            // The board keeps ids with the top bit set for location frames (requirement 7): text stays below.
            nextMessageId = if (id >= TEXT_ID_MAX) 1u else id + 1u
            messages.getOrPut(binding) { mutableListOf() } +=
                V1DirectMessage(id, true, text, null, nowMillis(), attempts = 0, onPhone = true)
        }
        // The person is there now, so the message on its way is tried at once (D-381: that try allows a restart).
        wroteAt[binding] = now
        dueNow(binding, now)
        drafts.remove(binding)
        save()
        return true
    }

    // D-309 (I-030): a new text fits one radio frame (86 bytes); the wire would take up to 90.
    private fun fits(text: String) = text.encodeToByteArray().size <= CompanionDirectConfigurationCodec.SEND_TEXT_BYTES &&
        CompanionDirectConfigurationCodec.encode(CompanionDirectCommand.Send(CompanionDirectText(0, 1uL, 1u, text))) != null

    /** [write], and the copy that goes to the device now, if any. */
    fun send(binding: CompanionDirectBinding, text: String, refused: (V1DirectSendGuard) -> Unit = {}): CompanionDirectCommand? =
        if (write(binding, text, refused)) resendDue(binding) else null

    /** D-428: changes a queued message no one else can have. False when it is on its way by now, or gone. */
    fun edit(binding: CompanionDirectBinding, messageId: UInt, text: String): Boolean {
        val list = messages[binding] ?: return false
        val index = list.indexOfFirst { it.outgoing && it.messageId == messageId }
        if (index < 0 || !V1DirectQueue.editable(list, index) || !fits(text)) return false
        list[index] = list[index].copy(text = text)
        save()
        return true
    }

    /**
     * D-428: takes a queued message out, or the one on its way while it is failing. One that went out before may have
     * arrived all the same. False when it is being sent right now, arrived, or is gone.
     */
    fun delete(binding: CompanionDirectBinding, messageId: UInt): Boolean {
        val list = messages[binding] ?: return false
        val index = list.indexOfFirst { it.outgoing && it.messageId == messageId }
        if (index < 0 || !V1DirectQueue.deletable(list, index)) return false
        list.removeAt(index)
        if (lastSend == binding to messageId) lastSend = null
        save()
        return true
    }

    /**
     * D-428: the copy of this chat's message on its way that is due now: its first, or another with the same id under
     * the chat's current keys (D-264), so the other phone shows it once. Null when none is due. Only that one message
     * of a chat ever goes, so the messages arrive in the order they were written, Need assistance before the others.
     */
    fun resendDue(binding: CompanionDirectBinding): CompanionDirectCommand? {
        val conversation = conversation(binding)?.takeIf { it.composerEnabled } ?: return null
        val list = messages[binding] ?: return null
        val now = elapsedMillis()
        val index = dueIndex(binding, list, now) ?: return null
        return resend(conversation, binding, list, index, now).also { save() }
    }

    /** The next copy that is due in any of [chats]: Need assistance first, then answers to it, then the one due the longest. */
    fun resendNext(chats: List<CompanionDirectBinding>): CompanionDirectCommand? {
        val now = elapsedMillis()
        return chats.mapNotNull { chat ->
            val list = messages[chat].orEmpty()
            dueIndex(chat, list, now)?.let { chat to list[it] }
        }.minWithOrNull(compareBy({ V1Calls.rank(it.second.text) }, { it.second.nextAttemptMillis }))
            ?.let { resendDue(it.first) }
    }

    /** The message on its way, when a copy of it goes now. */
    private fun dueIndex(binding: CompanionDirectBinding, list: List<V1DirectMessage>, now: Long): Int? {
        val head = V1DirectQueue.head(list)
        val m = list.getOrNull(head) ?: return null
        val waits = when (m.delivery) {
            // Given to the device just now: its answer comes first.
            null -> m.onPhone
            // Its own tries end within 30 s. One it still calls queued after a minute is given again; a device that
            // holds it for later (D-365) knows the id and keeps one.
            CompanionDirectDelivery.QUEUED -> overdue(m, now)
            else -> true
        }
        return head.takeIf { waits && now >= m.nextAttemptMillis && !givesWay(binding, m, now) }
    }

    /** [m] only goes again because its time came, and another repeat went moments ago ([DIRECT_REPEAT_GAP_MILLIS]). */
    private fun givesWay(binding: CompanionDirectBinding, m: V1DirectMessage, now: Long): Boolean =
        !m.onPhone && m.heldSinceMillis == 0L && !V1DirectQueue.urgent(m.text) && binding !in repeatNow &&
            lastRepeat?.let { now - it < DIRECT_REPEAT_GAP_MILLIS } == true

    private fun overdue(m: V1DirectMessage, now: Long) =
        m.takenAtMillis > 0L && now - m.takenAtMillis >= DIRECT_NO_ANSWER_MILLIS

    /** The chat's message on its way goes now. */
    fun goesNow(binding: CompanionDirectBinding): Boolean = conversation(binding)?.composerEnabled == true &&
        dueIndex(binding, messages[binding].orEmpty(), elapsedMillis()) != null

    /** Need assistance is the message on its way in this chat. */
    fun urgentWaits(binding: CompanionDirectBinding): Boolean = queue(binding).urgent

    /** I-511: a text of a Ready chat that did not reach the other device goes (again) now. */
    fun resendReady(): Boolean {
        val now = elapsedMillis()
        return conversations.any { chat ->
            val list = messages[chat.binding].orEmpty()
            chat.composerEnabled && dueIndex(chat.binding, list, now)?.let { list[it].delivery != CompanionDirectDelivery.DELIVERED } == true
        }
    }

    /** I-511: a text the device took less than a minute ago is on its way, and others wait behind it. */
    fun othersWaitBehind(binding: CompanionDirectBinding): Boolean {
        val now = elapsedMillis()
        val list = messages[binding].orEmpty()
        return V1DirectQueue.of(list).queued > 0 && list.any {
            it.retrying && it.takenAtMillis > 0L && !overdue(it, now) &&
                (it.delivery == CompanionDirectDelivery.QUEUED || it.delivery == CompanionDirectDelivery.DELIVERED)
        }
    }

    /**
     * I-351: the other device was just heard from, so the texts held for it (failed or unconfirmed) go again now, in
     * order (resendDue), not when their timers say.
     */
    private fun dueNow(binding: CompanionDirectBinding, now: Long) {
        val list = messages[binding] ?: return
        repeatNow += binding
        for (i in list.indices) {
            val m = list[i]
            if (m.retrying && m.nextAttemptMillis > now && (m.delivery == CompanionDirectDelivery.FAILED ||
                    m.delivery == CompanionDirectDelivery.UNCONFIRMED)) list[i] = m.copy(nextAttemptMillis = now, attempts = 0)
        }
    }

    /**
     * D-428: the other person is there (they just wrote), but the receipt for the message on its way never came. A copy
     * asks for it again now, unless one went moments ago and its receipt may still be coming.
     */
    private fun receiptDue(binding: CompanionDirectBinding) {
        val list = messages[binding] ?: return
        val index = V1DirectQueue.head(list)
        val m = list.getOrNull(index)?.takeIf { it.delivery == CompanionDirectDelivery.DELIVERED } ?: return
        val now = elapsedMillis()
        if (now - (lastIssue[binding]?.elapsed ?: 0L) >= DIRECT_RECEIPT_GRACE_MILLIS && m.nextAttemptMillis > now) {
            list[index] = m.copy(nextAttemptMillis = now, attempts = 0)
            repeatNow += binding
        }
    }

    /** The device's answer about [m], which the other device has: [phase] is that of its newest copy. */
    private fun copyAnswered(binding: CompanionDirectBinding, m: V1DirectMessage, phase: CompanionDirectDelivery) {
        val out = copyOut[binding]?.takeIf { it.id == m.messageId }
        when (phase) {
            CompanionDirectDelivery.COLLECTED -> copyOut.remove(binding)
            CompanionDirectDelivery.DELIVERED -> if (out != null) { copyOut.remove(binding); heard(binding) }
            else -> lastIssue[binding]?.let { issue ->
                // The first copy since the other device was heard tells since when it does not answer.
                val wall = out?.wall?.takeIf { it > (heardAt[binding] ?: Long.MIN_VALUE) } ?: issue.wall
                copyOut[binding] = Copy(m.messageId, wall, phase != CompanionDirectDelivery.QUEUED)
            }
        }
    }

    /**
     * I-320: marks the sent texts the other device has left without an answer for [DIRECT_NO_ANSWER_MILLIS] although
     * the device never reported them failed (2026-12-11 bench: it kept the first text queued and refused every later
     * one as busy).
     */
    fun noteUnanswered(binding: CompanionDirectBinding): Boolean {
        val list = messages[binding] ?: return false
        val now = elapsedMillis()
        var marked = false
        for (i in list.indices) {
            val m = list[i]
            if (!m.outgoing || m.missedAck || V1DirectQueue.acknowledged(m)) continue
            val queued = m.delivery == CompanionDirectDelivery.QUEUED && overdue(m, now)
            val held = m.heldSinceMillis > 0L && now - m.heldSinceMillis >= DIRECT_NO_ANSWER_MILLIS
            if (queued || held) { list[i] = m.copy(missedAck = true); marked = true }
        }
        if (marked) save()
        // True when what the chat shows changed, so the screen is told at once.
        return marked
    }

    private fun resend(conversation: V1DirectConversation, binding: CompanionDirectBinding,
        list: MutableList<V1DirectMessage>, i: Int, now: Long): CompanionDirectCommand? {
        val m = list[i]
        val command = CompanionDirectCommand.Send(CompanionDirectText(conversation.slot, conversation.generation, m.messageId, m.text))
        if (CompanionDirectConfigurationCodec.encode(command) == null) return null
        val since = m.sentElapsedMillis.takeIf { it > 0L } ?: now
        val wait = when {
            now - since >= DIRECT_RESEND_WINDOW_MILLIS -> DIRECT_RESEND_MAX_MILLIS
            m.delivery == CompanionDirectDelivery.DELIVERED ->
                (DIRECT_RESEND_FIRST_MILLIS shl m.attempts.coerceAtMost(16)).coerceAtMost(DIRECT_RESEND_DELIVERED_MILLIS)
            else -> DIRECT_RESEND_FIRST_MILLIS
        }
        lastSendFirst = m.onPhone
        if (!m.onPhone) lastRepeat = now
        repeatNow -= binding
        // One the device only had no time for yet (busy) stays as it is; any other first copy starts afresh.
        list[i] = m.copy(generation = conversation.generation, attempts = m.attempts + 1, nextAttemptMillis = now + wait,
            sentElapsedMillis = since, wentAtMillis = m.wentAtMillis.takeIf { it > 0L } ?: nowMillis(), onPhone = false,
            delivery = if (m.onPhone && m.heldSinceMillis == 0L) null else m.delivery)
        lastSend = binding to m.messageId
        lastIssue[binding] = Issue(now, nowMillis())
        if (m.onPhone && m.wentAtMillis == 0L) trace.tell { directSent(m.messageId) }
        return command
    }

    /** D-264: tell the board this phone has the other phone's text, so its receipt can go. */
    fun pollCollected(binding: CompanionDirectBinding): CompanionDirectCommand? {
        val conversation = conversation(binding)?.takeIf { it.composerEnabled } ?: return null
        val id = collected[binding]?.firstOrNull() ?: return null
        if (elapsedMillis() < (collectedPause[binding] ?: 0L)) return null
        return CompanionDirectCommand.Collected(conversation.slot, conversation.generation, id)
    }

    /** The board answered a collected request: [keep] when it had no room yet (ask again later). */
    fun collectedAnswered(binding: CompanionDirectBinding, messageId: UInt, keep: Boolean) {
        val waiting = collected[binding] ?: return
        if (keep) {
            collectedPause[binding] = elapsedMillis() + DIRECT_BUSY_RETRY_MILLIS
            return
        }
        collectedPause.remove(binding)
        waiting.remove(messageId)
        if (waiting.isEmpty()) collected.remove(binding)
        save()
    }

    /**
     * The board keeps new texts until the phone has them: poll while a conversation is Ready.
     * The cursor starts again at 0 when the traffic generation changes.
     */
    fun pollReceived(binding: CompanionDirectBinding): CompanionDirectCommand? {
        val conversation = conversation(binding)?.takeIf { it.composerEnabled } ?: return null
        val cursor = cursors[binding]?.takeIf { it.first == conversation.generation }?.second ?: 0u
        return CompanionDirectCommand.PollReceived(conversation.slot, conversation.generation, cursor)
    }

    /** D-324: the other device in [binding] was heard at [atMillis] (a position's own age counted back). */
    fun heard(binding: CompanionDirectBinding, atMillis: Long = nowMillis()) {
        if (conversation(binding) == null) return
        if (atMillis > (heardAt[binding] ?: Long.MIN_VALUE)) heardAt[binding] = atMillis
        // D-428: heard after the last copy went (a position too): the message on its way goes again now, not when its
        // timer says. The same old position read again changes nothing.
        val now = elapsedMillis()
        if (now - (nowMillis() - atMillis) > (lastIssue[binding]?.elapsed ?: Long.MIN_VALUE)) dueNow(binding, now)
    }

    /**
     * D-324 (I-394): in a Ready chat, when this phone sent the first text the other device has not answered since it
     * was last heard. Null while nothing waits for an answer, so a quiet chat is never called not answering. The
     * chat says "Not answering" once that is [DIRECT_NOT_ANSWERING_MILLIS] ago ([V1DirectChatRules.notAnsweringSince]).
     */
    fun waitingSince(binding: CompanionDirectBinding): Long? {
        conversation(binding)?.takeIf { it.composerEnabled } ?: return null
        val since = heardAt[binding] ?: return null
        val text = messages[binding].orEmpty().firstOrNull {
            it.outgoing && !it.onPhone && maxOf(it.atMillis, it.wentAtMillis) > since && it.delivery != CompanionDirectDelivery.DELIVERED &&
                it.delivery != CompanionDirectDelivery.COLLECTED
        }?.let { maxOf(it.atMillis, it.wentAtMillis) }
        val request = requestedAt[binding]?.takeIf { it > since }
        val copy = copyOut[binding]?.wall?.takeIf { it > since }
        return listOfNotNull(text, request, copy).minOrNull()
    }

    /**
     * D-324 (owner, 2026-12-16): Request location is a send too; its answer (a position) is the other device heard.
     * This phone's own positions are sent by the device by itself, so the phone cannot count them.
     */
    fun requested(binding: CompanionDirectBinding, atMillis: Long = nowMillis()) {
        if (conversation(binding) != null) requestedAt[binding] = atMillis
    }

    /**
     * I-395 (2026-12-16 bench): a text this phone sent in the last [DIRECT_FRESH_SEND_MILLIS] that the other device
     * has not taken yet. While one is out the phone asks its device every second, so Delivered shows soon after it
     * happens instead of after "Sending…" stayed for a while. D-428: with others waiting behind it, until the other
     * phone has it, so the next one follows soon.
     */
    fun freshSendOut(): Boolean {
        val now = elapsedMillis()
        return conversations.any { chat ->
            val behind = queue(chat.binding).queued > 0
            chat.composerEnabled && messages[chat.binding].orEmpty().any {
                // I-419: a text sent again (under new keys after a restart) is fresh again from when the device took it.
                it.outgoing && it.generation == chat.generation &&
                    now - maxOf(it.sentElapsedMillis, it.takenAtMillis) in 0 until DIRECT_FRESH_SEND_MILLIS &&
                    (it.delivery == null || it.delivery == CompanionDirectDelivery.QUEUED ||
                        behind && it.delivery == CompanionDirectDelivery.DELIVERED)
            }
        }
    }

    /**
     * I-632: the device was too busy for the message on its way less than a minute ago: it is asked at the fast pace,
     * so the text is offered again when its wait ends and not at a later poll.
     */
    fun heldBack(): Boolean {
        val now = elapsedMillis()
        return conversations.any { chat ->
            val list = messages[chat.binding].orEmpty()
            val since = list.getOrNull(V1DirectQueue.head(list))?.heldSinceMillis ?: 0L
            chat.composerEnabled && since > 0L && now - since < DIRECT_NO_ANSWER_MILLIS
        }
    }

    /**
     * I-632: a text came moments ago, so more may follow: the other phone sends its next one only once this phone has
     * the last ([V1DirectQueue]).
     */
    fun textJustCame(): Boolean = lastTextCame?.let { elapsedMillis() - it in 0 until DIRECT_TEXT_CAME_MILLIS } == true

    /**
     * The delivery question for the message on its way; taking turns with it, for others that went out before it and may
     * still arrive (D-428: put back behind Need assistance). I-632: while others wait behind it, the one on its
     * way is asked about for [DIRECT_RECEIPT_GRACE_MILLIS] after its copy went also when it failed: the other phone may
     * have it all the same, and its receipt then lets the next one go at once.
     */
    fun pollDelivery(binding: CompanionDirectBinding): CompanionDirectCommand? {
        val conversation = conversation(binding)?.takeIf { it.composerEnabled } ?: return null
        val list = messages[binding] ?: return null
        val first = V1DirectQueue.head(list)
        val late = queue(binding).queued > 0 && lastIssue[binding]?.let { elapsedMillis() - it.elapsed < DIRECT_RECEIPT_GRACE_MILLIS } == true
        val asked = list.filterIndexed { i, it -> it.retrying && !it.onPhone && it.generation == conversation.generation &&
            (it.delivery == null || i == first && late && it.delivery == CompanionDirectDelivery.FAILED || it.delivery == CompanionDirectDelivery.QUEUED || it.delivery == CompanionDirectDelivery.DELIVERED) }
        if (asked.isEmpty()) return null
        val turn = deliveryTurns[binding] ?: 0
        deliveryTurns[binding] = (turn + 1) and 0xffff
        val head = list.getOrNull(first)?.takeIf { it in asked }
        val others = asked.filter { it !== head }
        val next = if (head != null && (turn % 2 == 0 || others.isEmpty())) head
            else others[(if (head != null) turn / 2 else turn) % others.size]
        return CompanionDirectCommand.PollDelivery(conversation.slot, conversation.generation, next.messageId)
    }

    /**
     * I-528: the delivery question for a text that reached the other device but was not collected within its 24 hours.
     * The device may have no record of it (it keeps the newest few, in memory); a late receipt makes one again, so
     * that answer does not end the questions.
     */
    fun pollLateDelivery(binding: CompanionDirectBinding): CompanionDirectCommand? {
        val conversation = conversation(binding)?.takeIf { it.composerEnabled } ?: return null
        val now = elapsedMillis()
        val late = messages[binding].orEmpty().firstOrNull {
            it.outgoing && it.gaveUp && it.delivery == CompanionDirectDelivery.DELIVERED &&
                it.generation == conversation.generation && now - it.sentElapsedMillis < DIRECT_LATE_WINDOW_MILLIS &&
                now >= (lateAsk[binding to it.messageId] ?: now)
        } ?: return null
        lateAsk[binding to late.messageId] = now + DIRECT_LATE_ASK_MILLIS
        return CompanionDirectCommand.PollDelivery(conversation.slot, conversation.generation, late.messageId)
    }

    /**
     * The protected link changed: an invitation lives on that link, so it starts over. Chats stay shown
     * until the board is read again (a reconnect is not an end); sending needs the link anyway.
     */
    fun linkChanged() {
        lateAsk.clear()
        if (invite !is V1DirectInvite.Ended) invite = V1DirectInvite.None
    }

    /** I-539: this phone's device cannot prove a code, so a chat by code is not begun. */
    fun codeNeedsUpdate() {
        if (invite is V1DirectInvite.None || invite is V1DirectInvite.Ended) invite = V1DirectInvite.Ended(V1DirectOutcome.NEEDS_UPDATE)
    }

    /** The invitation's request never reached the board. */
    fun inviteNotSent() {
        if (invite is V1DirectInvite.Waiting) invite = V1DirectInvite.Ended(V1DirectOutcome.UNAVAILABLE)
    }

    /** The board blocked the device of a pending invitation: it ends here. */
    fun blockedInvite() {
        if (invite is V1DirectInvite.Waiting || invite is V1DirectInvite.Review || invite is V1DirectInvite.Finishing) {
            invite = V1DirectInvite.Ended(V1DirectOutcome.BLOCKED)
        }
    }

    /** The board can no longer answer for this sent message: its delivery stays unconfirmed. */
    fun deliveryUnknown(binding: CompanionDirectBinding, messageId: UInt) {
        messages[binding]?.let { list ->
            val index = list.indexOfFirst { it.outgoing && it.messageId == messageId }
            if (index >= 0 && list[index].delivery.let { it == null || it == CompanionDirectDelivery.QUEUED }) {
                list[index] = list[index].copy(delivery = CompanionDirectDelivery.UNCONFIRMED, missedAck = true)
            }
        }
        if (lastSend == binding to messageId) lastSend = null
        save()
    }

    /** The protected connection dropped: board state must be read again, and invites start over. */
    fun disconnected() {
        slots.fill(null)
        slotsRead.fill(false)
        if (invite !is V1DirectInvite.Ended) invite = V1DirectInvite.None
    }

    fun onResult(result: CompanionDirectResult): CompanionDirectCommand? = handle(result).also { save() }

    private fun handle(result: CompanionDirectResult): CompanionDirectCommand? = when (result) {
        is CompanionDirectResult.Plain -> onPlain(result)
        is CompanionDirectResult.Reviewed -> {
            val waiting = invite as? V1DirectInvite.Waiting
            when {
                waiting == null -> null
                // D-295: a chat started again is accepted without asking, only for the device asked (the board
                // keeps the pairing to the trusted key on the side it answered by itself).
                waiting.again && (waiting.expected != null && hex(result.binding.peer) != waiting.expected ||
                    waiting.asked?.let { !MeshTrailReplyToken.matches(result.binding.peer, it.probe, it.salt, it.token) } == true) -> {
                    invite = V1DirectInvite.Ended(V1DirectOutcome.NOT_CONNECTED)
                    CompanionDirectCommand.Decline
                }
                // I-539: a chat by code too. The device names the other one only once both proved they know the
                // code, and a device that cannot is never asked to begin ([codeNeedsUpdate]).
                else -> {
                    invite = V1DirectInvite.Review(result.binding, again = waiting.again)
                    CompanionDirectCommand.Accept(result.binding)
                }
            }
        }
        is CompanionDirectResult.Conversation -> {
            onConversation(result)
            null
        }
        is CompanionDirectResult.Received -> {
            val conversation = slots.getOrNull(result.text.slot)
            if (conversation != null && conversation.composerEnabled && conversation.generation == result.text.generation) {
                val binding = conversation.binding
                val cursor = cursors[binding]?.takeIf { it.first == conversation.generation }?.second ?: 0u
                if (result.text.messageId > cursor) {
                    cursors[binding] = conversation.generation to result.text.messageId
                    lastTextCame = elapsedMillis()
                    heard(binding)
                    // I-351: the other device was just heard: texts held for it go again now, in order.
                    dueNow(binding, elapsedMillis())
                    receiptDue(binding)
                    val sender = result.senderId
                    val known = seen.getOrPut(binding) { LinkedHashSet() }
                    // D-264: the same text came again (the other phone had no receipt yet): show it once.
                    if (sender == 0u || known.add(sender)) {
                        held.remove(binding)  // I-538: something new: a chat again
                        messages.getOrPut(binding) { mutableListOf() } +=
                            V1DirectMessage(result.text.messageId, false, result.text.text, null, nowMillis(), senderId = sender)
                        trace.tell { received(group = false) }
                        while (known.size > DIRECT_SEEN_IDS) known.remove(known.first())
                    } else held[binding]?.oldText = true
                    if (sender != 0u) {
                        val waiting = collected.getOrPut(binding) { LinkedHashSet() }
                        waiting += sender
                        while (waiting.size > DIRECT_COLLECTED_WAITING) waiting.remove(waiting.first())
                    }
                }
            }
            null
        }
        is CompanionDirectResult.Delivery -> {
            val conversation = slots.getOrNull(result.slot)
            if (conversation != null && conversation.generation == result.generation) {
                messages[conversation.binding]?.let { list ->
                    val index = list.indexOfFirst { it.outgoing && it.messageId == result.messageId }
                    if (index >= 0) {
                        val before = list[index]
                        val phase = laterPhase(before.delivery, result.phase)
                        // I-527: only news counts as the other device heard. The device gives the same answer each
                        // time it is asked, also when the other device has been off since.
                        if (phase != before.delivery && (phase == CompanionDirectDelivery.DELIVERED ||
                                phase == CompanionDirectDelivery.COLLECTED)) heard(conversation.binding)
                        if (before.delivery == CompanionDirectDelivery.DELIVERED) copyAnswered(conversation.binding, before, result.phase)
                        list[index] = before.copy(delivery = phase,
                            missedAck = before.missedAck || result.phase == CompanionDirectDelivery.FAILED ||
                                result.phase == CompanionDirectDelivery.UNCONFIRMED)
                        // An acknowledgement, even a late one for an older message, shows the other device can be
                        // reached: messages already unanswered no longer count as such, and the minute of the ones
                        // still waiting starts again (I-320).
                        if (!V1DirectQueue.acknowledged(before) && V1DirectQueue.acknowledged(list[index])) {
                            val at = elapsedMillis()
                            for (i in list.indices) {
                                val m = list[i]
                                if (m.missedAck || m.takenAtMillis > 0L || m.heldSinceMillis > 0L) list[i] = m.copy(
                                    missedAck = false, takenAtMillis = if (m.takenAtMillis > 0L) at else 0L,
                                    heldSinceMillis = if (m.heldSinceMillis > 0L) at else 0L)
                            }
                            // I-351: the texts held behind it follow now, in order.
                            dueNow(conversation.binding, at)
                        }
                    }
                }
            }
            null
        }
        is CompanionDirectResult.BlockedPeer -> null
        // Requirement 7: the location view reads its own polls (app work, not here yet).
        // Requirement 7: positions are kept by the direct session, not the conversation model.
        is CompanionDirectResult.Location -> null
        // D-271: approval slots are kept by the direct session, not the conversation model.
        is CompanionDirectResult.ApprovalSlot -> null
        // D-271 people nearby: not part of the conversation model.
        is CompanionDirectResult.Heard, is CompanionDirectResult.Outgoing, is CompanionDirectResult.Request,
        is CompanionDirectResult.PairingStart -> null
        // D-295: the board's contacts-only setting, kept by the direct session.
        is CompanionDirectResult.ContactsOnly -> null
    }

    private fun onPlain(result: CompanionDirectResult.Plain): CompanionDirectCommand? {
        val status = result.status
        when (result.operation) {
            CompanionDirectOperation.BEGIN, CompanionDirectOperation.REVIEW ->
                if (invite is V1DirectInvite.Waiting && status != CompanionDirectStatus.OK && status != CompanionDirectStatus.BUSY) {
                    // The device answers a review with "refused" once its attempt ended (D-271 bench).
                    val failed = result.operation == CompanionDirectOperation.REVIEW && status == CompanionDirectStatus.REFUSED
                    invite = V1DirectInvite.Ended(if (failed) V1DirectOutcome.NOT_CONNECTED else outcome(status))
                }
            CompanionDirectOperation.ACCEPT -> (invite as? V1DirectInvite.Review)?.let {
                invite = if (status == CompanionDirectStatus.OK) V1DirectInvite.Finishing(it.binding, it.again) else refusedEnd(status, it.binding)
                if (status == CompanionDirectStatus.OK) return CompanionDirectCommand.Finish(it.binding)
            }
            CompanionDirectOperation.DECLINE ->
                if (status == CompanionDirectStatus.OK && (invite is V1DirectInvite.Waiting || invite is V1DirectInvite.Review)) {
                    invite = V1DirectInvite.Ended(V1DirectOutcome.DECLINED)
                }
            CompanionDirectOperation.FINISH -> (invite as? V1DirectInvite.Finishing)?.takeIf { status != CompanionDirectStatus.BUSY }?.let {
                // I-538, I-539: both people just started this chat, so it is not held back as one an old text opened.
                if (status == CompanionDirectStatus.OK && (wasEnded.remove(it.binding) or (held.remove(it.binding) != null))) {
                    endedHere.remove(it.binding)
                }
                invite = when (status) {
                    // I-326: the screen opens this chat once the device lists it.
                    CompanionDirectStatus.OK -> V1DirectInvite.Ended(V1DirectOutcome.CONNECTED, it.binding)
                    CompanionDirectStatus.REFUSED -> V1DirectInvite.Ended(V1DirectOutcome.NOT_CONNECTED)
                    else -> refusedEnd(status, it.binding)
                }
            }
            CompanionDirectOperation.SEND, CompanionDirectOperation.SEND_FIRST -> lastSend?.let { (binding, id) -> sendAnswered(binding, id, status) }
            else -> Unit
        }
        return null
    }

    /** The board answered the send of [id]: it took it (queued) or refused it (failed); later phases come from delivery polls. */
    fun sendAnswered(binding: CompanionDirectBinding, id: UInt, status: CompanionDirectStatus) {
        val phase = if (status == CompanionDirectStatus.OK) CompanionDirectDelivery.QUEUED else CompanionDirectDelivery.FAILED
        messages[binding]?.let { list ->
            val index = list.indexOfFirst { it.outgoing && it.messageId == id }
            if (index >= 0) {
                val m = list[index]
                val now = m.delivery
                // D-428: a first copy the device did not take never left this phone.
                val first = lastSendFirst && lastSend == binding to id
                // A copy sent again (D-264) only moves a failed or unconfirmed text back to queued.
                val next = when (now) {
                    null -> phase
                    CompanionDirectDelivery.FAILED, CompanionDirectDelivery.UNCONFIRMED ->
                        if (status == CompanionDirectStatus.OK) phase else now
                    else -> now
                }
                val at = elapsedMillis()
                list[index] = when (status) {
                    // The device took this copy: the other device's answer is awaited from now (I-320), or since it
                    // took the one it still has.
                    CompanionDirectStatus.OK -> m.copy(delivery = next, heldSinceMillis = 0L,
                        takenAtMillis = if (now == CompanionDirectDelivery.QUEUED && m.takenAtMillis > 0L) m.takenAtMillis else at)
                    // Busy: the device is still sending an earlier text, receipt or position of this chat. This
                    // copy didn't go, so it isn't counted as one and goes again soon, not after the full wait.
                    // Held back a whole minute, it counts as unanswered (I-320, noteUnanswered).
                    CompanionDirectStatus.BUSY -> m.copy(delivery = next, attempts = (m.attempts - 1).coerceAtLeast(0),
                        nextAttemptMillis = at + when {
                            m.heldSinceMillis <= 0L || at - m.heldSinceMillis < DIRECT_BUSY_SOON_FOR_MILLIS -> DIRECT_BUSY_SOON_MILLIS
                            V1DirectQueue.urgent(m.text) -> DIRECT_URGENT_RETRY_MILLIS
                            else -> DIRECT_BUSY_RETRY_MILLIS
                        },
                        heldSinceMillis = m.heldSinceMillis.takeIf { it > 0L } ?: at, onPhone = first)
                    else -> m.copy(delivery = next, heldSinceMillis = 0L, onPhone = first)
                }
            }
        }
        if (lastSend == binding to id) lastSend = null
        save()
    }

    private fun onConversation(result: CompanionDirectResult.Conversation) {
        val previous = slots[result.slot]
        val binding = result.binding
        val now = elapsedMillis()
        carried.entries.removeAll { (_, held) -> (now - held.second !in 0..DIRECT_CARRY_MILLIS).also { old -> if (old) forget(held.first) } }
        slotsRead[result.slot] = true
        if (binding == null) {
            slots[result.slot] = null
            previous?.let { if (it.ended) forget(it.binding) else park(it.binding, now) }
            settleRestored(now)
            return
        }
        if (previous != null && previous.binding != binding) {
            if (!previous.ended && previous.binding.peer.contentEquals(binding.peer)) park(previous.binding, now) else forget(previous.binding)
        }
        // I-538: no chat any more, only a person location is still shared with. What this phone has read stays noted,
        // so none of it comes back should the other person write again.
        if (result.state == CompanionDirectState.ENDED) {
            restored.remove(binding)
            wasEnded += binding
            held.remove(binding)
            clearHistory(binding)
            slots[result.slot] = V1DirectConversation(result.slot, result.state, result.generation, binding,
                result.peerName?.takeIf { MeshTrailPublicName.valid(it, CompanionDirectConfigurationCodec.PEER_NAME_BYTES) }
                    ?: previous?.takeIf { it.binding == binding }?.deviceName)
            settleRestored(now)
            return
        }
        // I-538: the other person wrote, or this phone opened it again: a new chat, no longer one ended here.
        if (wasEnded.remove(binding)) {
            endedHere.remove(binding)
            held[binding] = Held(now)
        }
        // D-295: the same device's chat under new keys (started again): its messages continue here.
        carried.remove(hex(binding.peer))?.let { (old, _) -> if (old != binding) adopt(old, binding) }
        // I-236: a chat kept from an earlier run of the app. The device lists it: it goes on. The device lists the
        // same device's chat under other keys (it was started again while the app was stopped): it continues there,
        // unless this phone had ended it.
        restored.remove(binding)
        restored.filter { it.peer.contentEquals(binding.peer) && slots.none { s -> s?.binding == it } }.forEach { old ->
            restored.remove(old)
            if (old in endedHere) forget(old) else adopt(old, binding)
        }
        // D-287: a name outside the public-name rules is not taken; one the board no longer reports (it restarted
        // and the devices have not sent their names again yet) stays.
        val reported = result.peerName?.takeIf {
            MeshTrailPublicName.valid(it, CompanionDirectConfigurationCodec.PEER_NAME_BYTES)
        }
        val deviceName = reported ?: previous?.takeIf { it.binding == binding }?.deviceName
        slots[result.slot] = V1DirectConversation(result.slot, result.state, result.generation, binding, deviceName)
        // D-324: a chat first seen Ready on this run, or Ready under new keys (the devices just agreed them), counts
        // as heard now. A new connection to this phone's own device is not hearing the other one.
        if (result.state == CompanionDirectState.READY) {
            val firstRead = binding !in heardAt && binding !in repeatNow
            if (binding !in heardAt || heardGeneration[binding] != result.generation) heard(binding)
            // Only the first read since the app started: the chats' repeats still go one after the other (D-428).
            if (firstRead) repeatNow -= binding
            heardGeneration[binding] = result.generation
        }
        // New keys (a restart or rekey): the board no longer answers for texts sent under the old ones.
        // I-335/I-351: the two devices just agreed those keys, so the other one can be reached: a text that never
        // got through under the old keys goes again now (in send order, resendDue), not when its timer says.
        val renewed = result.state == CompanionDirectState.READY && result.generation != 0uL
        // I-419 (2026-12-18 bench): the chat came back Ready under the same keys (its device restarted or reconnected
        // its radio): a text this phone sent before then and that has not reached the other device went again only
        // on its own timer, about 13 s after the chat was Ready. It goes now, in send order (resendDue, D-309).
        val cameReady = renewed && previous != null && previous.binding == binding &&
            previous.state != CompanionDirectState.READY
        messages[binding]?.let { list ->
            // The other device agreed new keys or came back: its repeat waits for no other chat's.
            if (cameReady || renewed && list.any { it.retrying && it.generation != 0uL && it.generation != result.generation })
                repeatNow += binding
            for (i in list.indices) {
                val m = list[i]
                // D-428: only on this phone so far: nothing is unconfirmed, and it goes when its turn comes.
                if (m.onPhone) {
                    if (renewed && (cameReady || m.generation != result.generation)) list[i] = m.copy(nextAttemptMillis = minOf(m.nextAttemptMillis, now))
                    continue
                }
                if (cameReady && m.outgoing && m.retrying && m.generation == result.generation &&
                    (m.delivery == CompanionDirectDelivery.QUEUED || m.delivery == CompanionDirectDelivery.FAILED ||
                        m.delivery == CompanionDirectDelivery.UNCONFIRMED)) {
                    // The device took it while the chat was not Ready; whatever became of it, it goes again now.
                    list[i] = m.copy(delivery = if (m.delivery == CompanionDirectDelivery.QUEUED)
                        CompanionDirectDelivery.UNCONFIRMED else m.delivery, nextAttemptMillis = minOf(m.nextAttemptMillis, now))
                    continue
                }
                val due = if (renewed) minOf(m.nextAttemptMillis, now) else m.nextAttemptMillis
                // I-511: the waits after that start short again; those counted while it was away say nothing now.
                val attempts = if (renewed) 0 else m.attempts
                if (m.outgoing && m.generation != result.generation &&
                    (m.delivery == null || m.delivery == CompanionDirectDelivery.QUEUED)
                ) list[i] = m.copy(delivery = CompanionDirectDelivery.UNCONFIRMED, missedAck = true,
                    nextAttemptMillis = due, attempts = attempts)
                // Reached the other device: the board still answers for its id, so keep asking for the receipt (D-264).
                else if (m.outgoing && m.generation != result.generation && m.delivery == CompanionDirectDelivery.DELIVERED) {
                    // D-428: others may wait for that receipt, so a copy asks for it under the new keys at once.
                    list[i] = m.copy(generation = result.generation, nextAttemptMillis = due, attempts = attempts)
                    lateAsk.remove(binding to m.messageId)  // I-528: the question under the old keys got no answer
                }
                else if (m.retrying && m.generation != result.generation && (m.delivery == CompanionDirectDelivery.FAILED ||
                        m.delivery == CompanionDirectDelivery.UNCONFIRMED)) list[i] = m.copy(nextAttemptMillis = due, attempts = attempts)
            }
        }
        settleRestored(now)
    }

    /**
     * I-236: once the device has reported every place on this connection, a chat kept from an earlier run that it
     * lists nowhere is treated as one it dropped just now: ended on this phone, it is forgotten; otherwise its
     * messages wait [DIRECT_CARRY_MILLIS] for the same device's new chat (D-295).
     */
    private fun settleRestored(now: Long) {
        if (restored.isEmpty() || slotsRead.any { !it }) return
        val left = restored.toList()
        restored.clear()
        for (binding in left) park(binding, now)
    }

    /**
     * D-295: a chat the device no longer lists. One this phone ended or blocked is forgotten. One the device dropped
     * by itself keeps its messages a while, in case the same device's chat comes back under new keys.
     */
    private fun park(binding: CompanionDirectBinding, now: Long) {
        if (slots.any { it?.binding == binding }) return  // still listed in another slot
        if (endedHere.remove(binding)) { forget(binding); return }
        // I-395 (2026-12-16 bench): the same device's new chat is already listed (started again, in another place):
        // the messages move there now. Carried, they moved only at that chat's next read, so it showed "No messages
        // yet" for a while.
        slots.firstOrNull { it != null && !it.ended && it.binding != binding && it.binding.peer.contentEquals(binding.peer) }
            ?.let { adopt(binding, it.binding); return }
        carried.put(hex(binding.peer), binding to now)?.let { (older, _) -> if (older != binding) forget(older) }
    }

    /** D-295: [old]'s messages and draft move to [new], the same device's chat under new keys. */
    private fun adopt(old: CompanionDirectBinding, new: CompanionDirectBinding) {
        // Texts still waiting go again under the new keys as after any key change (D-264, onConversation).
        messages.remove(old)?.let { list -> messages.getOrPut(new) { mutableListOf() }.addAll(0, list) }
        names.remove(old)?.let { lines -> names[new] = (lines + names(new)).distinct().takeLast(DIRECT_NAME_LINES) }
        drafts.remove(old)?.let { draft -> if (new !in drafts) drafts[new] = draft }
        seen.remove(old)?.let { ids -> seen.getOrPut(new) { LinkedHashSet() }.addAll(ids) }
        cursors.remove(old)
        collected.remove(old)
        collectedPause.remove(old)
        deliveryTurns.remove(old)
        endedHere.remove(old)
        lastIssue.remove(old)
        wroteAt.remove(old)
        copyOut.remove(old)
        repeatNow.remove(old)
        heardAt.remove(old)
        heardGeneration.remove(old)
        requestedAt.remove(old)
    }

    /** I-538: what the chat showed goes; the notes of which texts were read here stay ([cursors], [seen]). */
    private fun clearHistory(binding: CompanionDirectBinding) {
        lastIssue.remove(binding)
        wroteAt.remove(binding)
        copyOut.remove(binding)
        repeatNow.remove(binding)
        heardAt.remove(binding)
        heardGeneration.remove(binding)
        requestedAt.remove(binding)
        drafts.remove(binding)
        messages.remove(binding)
        names.remove(binding)
        collectedPause.remove(binding)
        deliveryTurns.remove(binding)
        lateAsk.keys.removeAll { it.first == binding }
        if (lastSend?.first == binding) lastSend = null
    }

    private fun forget(binding: CompanionDirectBinding) {
        lastIssue.remove(binding)
        wroteAt.remove(binding)
        copyOut.remove(binding)
        repeatNow.remove(binding)
        heardAt.remove(binding)
        heardGeneration.remove(binding)
        requestedAt.remove(binding)
        endedHere.remove(binding)
        wasEnded.remove(binding)
        held.remove(binding)
        drafts.remove(binding)
        messages.remove(binding)
        names.remove(binding)
        cursors.remove(binding)
        seen.remove(binding)
        collected.remove(binding)
        collectedPause.remove(binding)
        deliveryTurns.remove(binding)
    }

    /**
     * A board's answer never takes a text back: collected (the other phone has it) stays, and a copy sent
     * again does not turn "reached the other device" into queued, failed or unconfirmed.
     */
    private fun laterPhase(now: CompanionDirectDelivery?, answer: CompanionDirectDelivery): CompanionDirectDelivery = when {
        now == CompanionDirectDelivery.COLLECTED -> now
        now == CompanionDirectDelivery.DELIVERED && answer != CompanionDirectDelivery.COLLECTED -> now
        else -> answer
    }

    /**
     * I-325: the device answers "stale" while its earlier chat with the device just found is still ending (a chat
     * it still has, accepted or ready, is replaced once both boards commit, bench 2026-12-15). That is said as it
     * is, with that chat to open; other stale answers keep their meaning.
     */
    private fun refusedEnd(status: CompanionDirectStatus, reviewed: CompanionDirectBinding): V1DirectInvite.Ended {
        val existing = if (status == CompanionDirectStatus.STALE)
            liveChatWith(reviewed)?.takeIf { it.state == CompanionDirectState.ENDING } else null
        // 2026-12-17 night bench (step 7): an Accept the device refused because its attempt had already ended said
        // "Pair two boards", which only a refused Begin means. After the start it says the attempt ended.
        return if (existing != null) V1DirectInvite.Ended(V1DirectOutcome.ALREADY, existing.binding)
            else if (status == CompanionDirectStatus.REFUSED) V1DirectInvite.Ended(V1DirectOutcome.ENDED_EARLY)
            else V1DirectInvite.Ended(outcome(status))
    }

    /** A chat this device holds with the device of [reviewed], other than the attempt itself. */
    internal fun liveChatWith(reviewed: CompanionDirectBinding): V1DirectConversation? = slots.firstOrNull {
        it != null && it.binding != reviewed && it.binding.peer.contentEquals(reviewed.peer) &&
            (it.state == CompanionDirectState.ACCEPTED || it.state == CompanionDirectState.READY ||
                it.state == CompanionDirectState.ENDING)
    }

    private fun outcome(status: CompanionDirectStatus) = when (status) {
        CompanionDirectStatus.BLOCKED -> V1DirectOutcome.BLOCKED
        CompanionDirectStatus.FULL -> V1DirectOutcome.FULL
        CompanionDirectStatus.EXPIRED -> V1DirectOutcome.EXPIRED
        // I-414: said within seconds, not as "ran out of time" minutes later.
        CompanionDirectStatus.DECLINED -> V1DirectOutcome.THEY_DECLINED
        CompanionDirectStatus.STALE -> V1DirectOutcome.STALE
        CompanionDirectStatus.WRONG_CODE -> V1DirectOutcome.WRONG_CODE
        CompanionDirectStatus.OTHER_NEEDS_UPDATE -> V1DirectOutcome.OTHER_NEEDS_UPDATE
        CompanionDirectStatus.TRY_LATER -> V1DirectOutcome.TRY_LATER
        CompanionDirectStatus.UNAVAILABLE -> V1DirectOutcome.UNAVAILABLE
        else -> V1DirectOutcome.REFUSED
    }
}

/**
 * D-428 (I-563): the message queue of a private chat, read from the chat's own messages, so it lasts as long as they do.
 * One message is on its way ([head]); every other one waits on this phone in the order written and goes by itself when
 * the one before it is on the other person's phone. Need assistance goes ahead of all of them, also of one already on
 * its way: that one keeps its place, so it is the next regular message. Groups have no queue; they pause (D-276).
 */
internal object V1DirectQueue {
    const val LIMIT = 10

    fun urgent(text: String) = text == V1DirectChatRules.assistanceLabel

    /**
     * The place in [messages] (one chat, oldest first) of the message on its way; -1: none. D-557: an answer to a call
     * or "I'm OK" goes before the others that wait, and never takes the place of one that already went out.
     */
    fun head(messages: List<V1DirectMessage>): Int {
        fun first(which: (V1DirectMessage) -> Boolean) = messages.indexOfFirst { it.retrying && which(it) }.takeIf { it >= 0 }
        return first { urgent(it.text) } ?: first { !it.onPhone } ?: first { V1Calls.prompt(it.text) } ?: first { true } ?: -1
    }

    fun of(messages: List<V1DirectMessage>): V1DirectQueueState {
        val head = messages.getOrNull(head(messages)) ?: return V1DirectQueueState()
        return V1DirectQueueState(head.messageId, messages.count { it.retrying } - 1, urgent(head.text))
    }

    fun editable(messages: List<V1DirectMessage>, index: Int) =
        messages[index].let { it.retrying && it.onPhone } && index != head(messages)

    fun deletable(messages: List<V1DirectMessage>, index: Int): Boolean {
        val m = messages[index]
        return m.retrying && (index != head(messages) || m.onPhone || m.delivery == CompanionDirectDelivery.FAILED ||
            m.delivery == CompanionDirectDelivery.UNCONFIRMED)
    }

    /** The newest [limit] messages; one still to arrive is never among those left out. */
    fun newest(messages: List<V1DirectMessage>, limit: Int): List<V1DirectMessage> {
        var over = messages.size - limit
        if (over <= 0) return messages.toList()
        return messages.filter { it.retrying || over-- <= 0 }.takeLast(limit)
    }

    fun acknowledged(m: V1DirectMessage) =
        m.delivery == CompanionDirectDelivery.DELIVERED || m.delivery == CompanionDirectDelivery.COLLECTED

    /** The device reported it failed or unconfirmed, or a minute passed, and nothing acknowledged it since. */
    fun unanswered(m: V1DirectMessage) = m.outgoing && !acknowledged(m) && m.missedAck
}

/** D-428: what a private chat shows about its queue. */
data class V1DirectQueueState(
    /** The message on its way; null: everything arrived, so the button says Send. */
    val current: UInt? = null,
    /** How many wait behind it. */
    val queued: Int = 0,
    /** The one on its way is Need assistance. */
    val urgent: Boolean = false,
) {
    val waits: Boolean get() = current != null
    val full: Boolean get() = queued >= V1DirectQueue.LIMIT
    /** Need assistance, an answer to it and "I'm OK" are never refused for a full queue. */
    fun allows(text: String) = !full || V1Calls.rank(text) < 2
    /** Whether [message] waits in the queue, behind the one on its way. */
    fun queued(message: V1DirectMessage) = message.retrying && message.messageId != current
}
