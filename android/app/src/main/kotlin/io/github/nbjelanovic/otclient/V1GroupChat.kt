package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionFeature
import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import io.github.nbjelanovic.otprotocol.CompanionGroupOperation
import io.github.nbjelanovic.otprotocol.CompanionGroupResult
import io.github.nbjelanovic.otprotocol.CompanionGroupStatus
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import kotlinx.coroutines.flow.MutableStateFlow

/**
 * Task 5 (F8 member messages): the group conversation. The board keeps only its last 16 received and
 * last 8 sent texts in memory and has no push, so the phone asks (Read Group Messages, Group Delivery)
 * and keeps the conversation while the app runs, across reconnects.
 */
class V1GroupChatMessage internal constructor(
    val id: Long,
    val groupId: ULong,
    val incoming: Boolean,
    /** Hex of the first 8 bytes of the sender's key; matched to a member of the roster for its name. */
    val senderTag: String,
    val text: String,
    val atMillis: Long,
    val number: UInt,
    val delivery: CompanionGroupDelivery? = null,
    /** True once the counts can't change any more (all answered, or the board no longer keeps the text). */
    val deliveryFinal: Boolean = false,
    /** Texts from this sender the board reports as skipped before this one. */
    val missingBefore: Int = 0,
    val conflict: Boolean = false,
    /** D-276: unanswered, but an acknowledgement for this group arrived later, so it no longer counts. */
    internal val pauseCleared: Boolean = false,
    /**
     * D-377 part 2: past [V1GroupChatRules.DELIVERY_WATCH_MS] with members still unconfirmed. The device keeps the
     * text and sends it again when such a member is heard, so those members are waiting, not failed, until the
     * device says failed (24 h of its running time) or no longer knows the text (evicted).
     */
    internal val waiting: Boolean = false,
) {
    internal val assistance: Boolean get() = incoming && text == V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)

    internal fun with(delivery: CompanionGroupDelivery, final: Boolean) = V1GroupChatMessage(
        id, groupId, incoming, senderTag, text, atMillis, number, delivery, final, missingBefore, conflict, pauseCleared,
        waiting,
    )

    internal fun withId(id: Long) = V1GroupChatMessage(
        id, groupId, incoming, senderTag, text, atMillis, number, delivery, deliveryFinal, missingBefore, conflict,
        pauseCleared, waiting,
    )

    internal fun pauseCleared() = V1GroupChatMessage(
        id, groupId, incoming, senderTag, text, atMillis, number, delivery, deliveryFinal, missingBefore, conflict, true,
        waiting,
    )

    internal fun waiting() = V1GroupChatMessage(
        id, groupId, incoming, senderTag, text, atMillis, number, delivery, deliveryFinal, missingBefore, conflict,
        pauseCleared, true,
    )

    override fun toString() = "V1GroupChatMessage(id=$id, incoming=$incoming, text=redacted)"
}

/** I-583: why a group's chat is only for reading now. [GONE]: left, removed or cleared. */
enum class V1GroupLeft { GONE, ENDED }

data class V1GroupChatState(
    /** Null until the device answered once; false when its software has no group messages. */
    val available: Boolean? = null,
    val messages: List<V1GroupChatMessage> = emptyList(),
    val sending: Boolean = false,
    val notice: String? = null,
    val noticeGroup: ULong? = null,
    /** #450 review: every group's own notice; [notice] is the newest of them. */
    val notices: Map<ULong, String> = emptyMap(),
    /** D-377 part 3: per group, per sender tag, the texts the device still expects from that member (only above 0). */
    val coming: Map<ULong, Map<String, Int>> = emptyMap(),
    /** I-504: saving on this phone keeps failing (as with a full phone), so new messages may be gone after a restart. */
    val notKept: Boolean = false,
    /** I-583: the groups with messages that this device is no longer in, also while it is not connected. */
    val left: Map<ULong, V1GroupLeft> = emptyMap(),
) {
    internal fun conversation(groupId: ULong) = messages.filter { it.groupId == groupId }
    /** D-276: whether sending to this group is paused. */
    internal fun pause(groupId: ULong) = V1GroupChatRules.pause(conversation(groupId))
    override fun toString() = "V1GroupChatState(available=$available, count=${messages.size}, sending=$sending)"
}

/**
 * I-504: what the app did with each answer to Read Group Messages, for the support log (with the board's serial and
 * the sender's number, never the text or who sent it). A text the board kept that never shows can then be traced.
 */
enum class V1GroupReadStep {
    /** Shown and notified. */
    SHOWN,
    /** Shown without a notification: kept on the board before this app first reached it. */
    SHOWN_QUIETLY,
    /** Not shown: the same group, sender and number is already in the conversation. */
    SAME_TEXT,
    /** Not shown: its serial is not past the last one read in this board start. */
    OLD_SERIAL,
    /** The board started anew (or this is the first answer): read again from the start. */
    NEW_BOOT,
    /** The board has no further text (logged once until the next text or board start). */
    NONE_LEFT,
    /** Shown, but the phone could not save it: read again at the next polls, so the board keeps it meanwhile. */
    NOT_SAVED,
    /** Still not saved after several reads: the app read on, and this text is lost if the app restarts. */
    PASSED_UNSAVED,
    /** Saving works again: everything on screen that is to be kept is saved now. */
    SAVED_AGAIN,
    /** A group was cleared from the device: its texts are no longer kept on the phone. */
    CLEARED_GROUP,
    /** The whole group conversation was cleared: this phone was set up with a device anew. */
    CLEARED_NEW_SETUP,
}

/**
 * I-331: the check that turned a group Send away. The person sees [notice] in the group chat (the D-276 pause also
 * shows its own notice with Try again); the support log keeps only the name, never the text.
 */
enum class V1GroupSendGuard(val notice: String) {
    /** The app has no ready connection to its device. */
    NOT_CONNECTED("Not sent: your device isn't connected."),
    /** The app was in the middle of updating the screen (it can't take a request at that moment). */
    APP_BUSY("Not sent: MeshTrail was busy. Tap Send again."),
    /** The connection to the device changed under the tap (it reconnected). */
    LINK_CHANGED("Not sent: your device reconnected. Tap Send again."),
    /** The device doesn't hold this group right now (or no longer trusts it). */
    NO_GROUP("Not sent: your device doesn't have this group right now."),
    /** The device's software has no group messages. */
    UNAVAILABLE("Not sent: this device's software can't send group messages."),
    /** An earlier text of the person's is still waiting or on its way (one waits at a time). */
    REQUEST_OUT("Your device is still answering. Try again in a moment."),
    /** D-276: sending to this group is paused; only Try again and quick statuses go. */
    PAUSED("Not sent: sending is paused. Use Try again, or send a quick status."),
    /** D-276: Try again is already on its way. */
    TRYING("Not sent: MeshTrail is already trying again."),
    /** Empty, too long or unreadable text: the chat's own reason is shown instead. */
    INVALID_TEXT("Not sent: this message can't be sent."),
    /** The text didn't fit a request to the device. */
    NOT_ENCODABLE("Not sent: your device can't take this message."),
    /** The request couldn't be handed to the device. */
    WRITE_FAILED("Couldn't send. Your message is still in the box."),
    /** The link closed while the text waited its turn: it never left this phone. */
    LINK_CLOSED("Not sent: your device disconnected before your message went."),
    /** D-354: the version check found the app or the device must be updated first. */
    UPDATE_NEEDED("Not sent: the app or your device needs an update first."),
}

/** D-377 part 3: how often the device is asked how many texts are still coming (one group per question). */
internal const val GROUP_COMING_MS = 15_000L

/** How long after an "unavailable" answer the device is asked about group texts again (same connection). */
internal const val GROUP_UNAVAILABLE_RETRY_MS = 30_000L

/**
 * The words of a sent group text's delivery line, from the app's string resources (ten languages). [AndroidResources]
 * is the app's; the tests read the English resource file.
 */
internal interface V1GroupDeliveryWords {
    fun text(id: Int): String
    fun plural(id: Int, count: Int, vararg args: Any): String

    class AndroidResources(private val resources: android.content.res.Resources) : V1GroupDeliveryWords {
        override fun text(id: Int): String = resources.getString(id)
        override fun plural(id: Int, count: Int, vararg args: Any): String = resources.getQuantityString(id, count, *args)
    }
}

internal object V1GroupChatRules {
    const val HISTORY_LIMIT = 200
    /** Delivery is asked again while a sent text is younger than this. */
    const val DELIVERY_WATCH_MS = 90_000L
    /**
     * D-377 part 2: after the watch, one waiting text is asked about at most this often, the one asked longest ago
     * first. The device keeps at most 24, so each is asked again within about 4 minutes and the reads of new texts
     * keep nearly all the questions.
     */
    const val DELIVERY_RECHECK_MS = 10_000L

    /** I-331: what the group chat says under its messages: the app's reason, or a short one after a Send turned away. */
    fun notice(state: V1GroupChatState, groupId: ULong, sendRefused: Boolean): String? =
        (state.notices[groupId] ?: state.notice?.takeIf { state.noticeGroup == groupId })
            ?: V1DirectChatRules.NOT_SENT.takeIf { sendRefused }

    /**
     * I-331: a text that waited its turn left the box when it was tapped. If it then can't go, the notice repeats it so
     * the person can send it again.
     */
    fun unsent(reason: String, texts: List<String>): String =
        reason + (if (texts.size == 1) " Your message: " else " Your messages: ") + texts.joinToString(", ") { "“$it”" }

    fun refusal(text: String): String? = when {
        text.isBlank() -> "Enter a message before sending."
        text.any { it.isISOControl() && it != '\n' } -> "This message contains text MeshTrail can't read."
        text.encodeToByteArray().size > CompanionGroupConfigurationCodec.MAX_GROUP_TEXT_BYTES -> "Shorten your message before sending."
        else -> null
    }

    /** Space used as the device counts it, e.g. "42/80". */
    fun counter(text: String) = "${text.encodeToByteArray().size}/${CompanionGroupConfigurationCodec.MAX_GROUP_TEXT_BYTES}"

    fun tag(sender: ByteArray) = sender.joinToString("") { "%02x".format(it) }

    /**
     * The member a sender tag belongs to, named as the Group tab names members. I-542: without the device's list (not
     * connected, or being read again) by the members it last listed, [lastMembers].
     */
    fun senderName(tag: String, group: V1BoardGroupSummary?, thisPhoneAdministers: Boolean?,
                   lastMembers: List<V1BoardGroupMember> = emptyList()): String {
        val member = (group?.members ?: lastMembers).firstOrNull { it.senderTag.isNotEmpty() && it.senderTag == tag }
            ?: return "Someone in the group"
        return groupMemberLine(member, thisPhoneAdministers)
    }

    /** What happened to a sent text, in plain words, in the app's language (strings_group_delivery.xml). */
    fun deliveryText(message: V1GroupChatMessage, words: V1GroupDeliveryWords): String {
        val d = message.delivery ?: return words.text(R.string.group_delivery_sending)
        // I-446: with every other member gone there is no one to send to; say so, not that no one is connected.
        if (d.total == 0 && d.noPair == 0) return words.text(R.string.group_delivery_no_one_else)
        if (d.total == 0) return words.text(R.string.group_delivery_no_member_connected)
        fun of() = words.plural(R.plurals.group_delivery_of, d.total, d.delivered, d.total)
        fun failed() = words.plural(R.plurals.group_delivery_failed, d.failed, d.failed)
        val parts = when {
            d.delivered == d.total -> listOf(if (d.total == 1) words.text(R.string.group_delivery_delivered)
                else words.plural(R.plurals.group_delivery_to_all, d.total, d.total))
            d.failed == d.total -> listOf(words.text(R.string.group_delivery_not_delivered))
            d.delivered + d.failed == d.total -> listOf(of(), failed())
            message.deliveryFinal && d.delivered == 0 -> listOf(words.text(R.string.group_delivery_not_confirmed))
            message.deliveryFinal -> listOf(of(), words.text(R.string.group_delivery_rest_not_confirmed))
            message.waiting -> listOfNotNull(
                if (d.delivered > 0) of() else words.text(R.string.group_delivery_not_delivered_yet),
                failed().takeIf { d.failed > 0 },
                (d.total - d.delivered - d.failed).let { words.plural(R.plurals.group_delivery_waiting, it, it) })
            d.delivered > 0 -> listOf(words.plural(R.plurals.group_delivery_of_still_sending, d.total, d.delivered, d.total))
            else -> listOf(words.plural(R.plurals.group_delivery_sending_to, d.total, d.total))
        }
        val noPair = if (d.noPair == 0) null else words.plural(R.plurals.group_delivery_not_connected, d.noPair, d.noPair)
        return (parts + listOfNotNull(noPair)).joinToString(" · ")
    }

    /**
     * D-276: a group message counts as unanswered only when no member acknowledged it (one member away
     * must not pause the group); one that reached nobody connected never went on air and doesn't count.
     * Anything received from anyone in the group lifts the pause. [messages]: one group, oldest first.
     */
    fun pause(messages: List<V1GroupChatMessage>): V1SendPauseState {
        if (!V1SendPause.paused(messages.asReversed().asSequence().map(::outcome))) return V1SendPauseState()
        // I-305 (audit A-5): the Try again probe is the newest typed text, not the newest sent entry. A quick status
        // sent after it (never paused, D-276) must not hide a probe still on its way, or a second Try again could go.
        val probe = messages.lastOrNull { !it.incoming && !V1SendPause.alwaysSent(it.text) }
        val trying = probe != null && outcome(probe) == V1SendPause.Outcome.OPEN && probe.delivery?.total != 0
        // D-309 (I-354): Try again sends the oldest unanswered text, so held texts keep their order.
        return V1SendPauseState(true, trying,
            messages.firstOrNull { !it.incoming && outcome(it) == V1SendPause.Outcome.UNANSWERED }?.text)
    }

    fun unanswered(message: V1GroupChatMessage) = outcome(message) == V1SendPause.Outcome.UNANSWERED

    private fun outcome(message: V1GroupChatMessage): V1SendPause.Outcome {
        if (message.incoming) return V1SendPause.Outcome.HEARD
        val d = message.delivery ?: return V1SendPause.Outcome.OPEN
        return when {
            d.total == 0 -> V1SendPause.Outcome.OPEN
            d.delivered > 0 -> V1SendPause.Outcome.ACKNOWLEDGED
            message.pauseCleared -> V1SendPause.Outcome.OPEN
            // D-276 is kept: no member's acknowledgement within the watch still pauses the group (part 2 waiting too).
            message.deliveryFinal || message.waiting || d.failed >= d.total -> V1SendPause.Outcome.UNANSWERED
            else -> V1SendPause.Outcome.OPEN
        }
    }

    fun failed(message: V1GroupChatMessage): Boolean {
        val d = message.delivery ?: return false
        return d.total == 0 || d.failed > 0 || (message.deliveryFinal && d.delivered < d.total)
    }

    /**
     * Who a text goes to (I-159: members pair with each other once each accepted the newer one, so
     * texts reach everyone connected with this device; the Group tab shows who is connected).
     */
    fun reachText(administrator: Boolean?): String = when (administrator) {
        true -> "Your messages go to every member who has joined through your device."
        false -> "Your messages go to the administrator and to every member your device is connected with. " +
            "See who is connected on the Group tab."
        null -> "Messages go only to members connected with your device."
    }
}

/**
 * The conversation survives reconnects and the screen being rebuilt and, once a storage is attached (I-504), an app
 * restart. The board drops a text once the phone has read past it, so the phone's copy is then the only one.
 */
class V1GroupChatStore internal constructor(private val nowMillis: () -> Long = System::currentTimeMillis) {
    var available: Boolean? = null
    /** OT-0664: test builds follow how each text goes; null in a release. */
    internal var trace: V1TextTrace? = null
    /**
     * 2026-12-22 night bench: one "unavailable" answer (the device's group records or key briefly busy, as right after
     * a join) turned group chat off for the rest of the app run: no group in Messages, no Open group chat, and texts
     * the device received were never read. Now the next connection, or [GROUP_UNAVAILABLE_RETRY_MS]
     * later, asks again.
     */
    private var unavailableAtMillis: Long? = null

    internal fun markUnavailable() {
        available = false
        unavailableAtMillis = nowMillis()
    }

    /** True when the device may be asked about group texts now. */
    internal fun askable(): Boolean {
        if (available != false) return true
        val at = unavailableAtMillis ?: return true
        val elapsed = nowMillis() - at
        return elapsed < 0 || elapsed >= GROUP_UNAVAILABLE_RETRY_MS
    }

    /** A new connection: a device that said "unavailable" on the last one is asked again at once. */
    internal fun connectionStarted() { unavailableAtMillis = null }

    /** A new connection: the last device's counts no longer hold; the texts are read first, the first question later. */
    internal fun comingCleared() { coming = emptyMap(); comingAskedAt = nowMillis() }
    var messages: List<V1GroupChatMessage> = emptyList()
        private set
    /** D-377 part 2: when each waiting text was last asked about. */
    private val deliveryAskedAt = HashMap<Long, Long>()
    private var waitingAskedAt: Long? = null

    /** D-377 part 3: the device's last Group Coming answers, this connection only (counts above 0). */
    var coming: Map<ULong, Map<String, Int>> = emptyMap()
        private set
    private var comingAskedAt: Long? = null
    private var comingTurn = 0

    /** The group to ask Group Coming about now, in turn, at most once every [GROUP_COMING_MS]. */
    internal fun nextComingGroup(groups: List<ULong>): ULong? {
        coming = coming.filterKeys { it in groups }
        if (groups.isEmpty()) return null
        val now = nowMillis()
        val last = comingAskedAt
        if (last != null && now - last >= 0 && now - last < GROUP_COMING_MS) return null
        comingAskedAt = now
        return groups[comingTurn++ % groups.size]
    }

    internal fun comingAnswered(groupId: ULong, counts: Map<String, Int>) {
        val shown = counts.filterValues { it > 0 }
        coming = if (shown.isEmpty()) coming - groupId else coming + (groupId to shown)
    }
    var boot: UInt? = null
        private set
    var lastSerial: UInt = 0u
        private set
    /**
     * True while the texts a board already kept when this app first reached it are read. They are
     * shown but not notified: after an app restart they are old news. A board restart's texts are new.
     */
    var catchingUp = false
    private var nextId = 1L

    private var storage: V1GroupChatStorage? = null
    private var marks: MutableStateFlow<Map<ULong, Long>>? = null
    /** The kept file was read (or set aside), so it may be written. */
    internal var opened = false
        private set
    /** What the file holds now. */
    private var saved: ByteArray? = null
    /** A new setup while the kept file could not be read yet: its texts belong to the earlier device. */
    private var dropKept = false
    /** I-583: the groups with messages that this device is no longer in; kept, so it holds without a connection. */
    var left: Map<ULong, V1GroupLeft> = emptyMap()
        private set
    /** What the device last listed: null for a group in use, else why it is not. */
    private var listed: Map<ULong, V1GroupLeft?>? = null
    /**
     * I-583: per deleted chat and sender, the highest number it held. The board may still keep those texts and offers
     * them again after a restart of the app or the board; a sender's numbers in a group only grow.
     */
    private var deleted: Map<Pair<ULong, String>, UInt> = emptyMap()
    /** I-583: hears that a chat was deleted (the service takes its notification away). */
    internal var deletedChat: (ULong) -> Unit = {}
    /** The last text read is shown but not saved yet: the next read asks for it again, so the board still keeps it. */
    internal var holding = false
        private set
    private var held: UInt? = null
    private var holds = 0
    /** Saving failed for about 10 seconds; the group chats say so until it works again. */
    internal var notKept = false
        private set
    /** Polls in a row that found something unsaved and could not save it. */
    private var missedSaves = 0

    /**
     * I-504: keep the conversations on the phone from now on, with the read marks [seen], and read back what an
     * earlier run of the app kept. Only the first storage counts.
     */
    internal fun attach(storage: V1GroupChatStorage, seen: MutableStateFlow<Map<ULong, Long>>) {
        if (this.storage != null) return
        this.storage = storage
        marks = seen
        save()
    }

    /** As for chats outside a group (#467 review): a file that failed to read this time is never written over. */
    private fun open(): Boolean {
        if (opened) return true
        val target = storage ?: return false
        when (val result = runCatching { target.load() }.getOrDefault(V1GroupChatLoad.Failed)) {
            is V1GroupChatLoad.Found -> {
                restore(result.snapshot)
                saved = V1GroupChatSnapshotCodec.encode(result.snapshot)
            }
            V1GroupChatLoad.Unreadable -> if (!runCatching { target.keepAside() }.getOrDefault(false)) return false
            V1GroupChatLoad.Failed -> return false
        }
        opened = true
        return true
    }

    /** The kept texts go first; anything this run already has (a late read after a failed one) is numbered after them. */
    private fun restore(kept: V1GroupChatSnapshot) {
        val shift = kept.nextId - 1
        val before = if (dropKept) emptyList() else kept.messages
        val now = messages.filterNot { m -> m.incoming && m.number != 0u &&
            before.any { it.incoming && it.groupId == m.groupId && it.senderTag == m.senderTag && it.number == m.number } }
        messages = (before + now.map { it.withId(it.id + shift) }).takeLast(V1GroupChatRules.HISTORY_LIMIT)
        nextId += shift
        if (!dropKept) {
            left = kept.left + left
            deleted = kept.deleted + deleted
            messages = messages.filterNot(::wasDeleted)
        }
        markLeft()
        deliveryAskedAt.clear()
        marks?.let { flow ->
            flow.value = (if (dropKept) emptyMap() else kept.seen) + flow.value.mapValues { it.value + shift }
        }
    }

    /**
     * Written only when something kept changed; a failed write is tried again at the next change and at each poll
     * ([readNoneLeft]). False when the phone does not have the current state saved.
     */
    internal fun save(): Boolean = write().also { done ->
        trace.tell { groupNow(messages) }
        if (!done) return@also
        missedSaves = 0
        if (notKept) {
            notKept = false
            step(V1GroupReadStep.SAVED_AGAIN, 0u, 0u)
        }
    }

    private fun write(): Boolean {
        val target = storage ?: return true
        if (!open()) return false
        val groups = messages.mapTo(HashSet()) { it.groupId }
        val snapshot = V1GroupChatSnapshot(nextId, messages,
            marks?.value.orEmpty().filter { (group, id) -> group in groups && id in 1L until nextId },
            left.filterKeys { it in groups }, deleted)
        val bytes = V1GroupChatSnapshotCodec.encode(snapshot) ?: return false
        if (saved?.contentEquals(bytes) == true) return true
        return runCatching { target.save(snapshot) }.getOrDefault(false).also { if (it) saved = bytes }
    }

    /**
     * The next read asks past [serial], which lets the board drop that text, so the phone must have it saved first.
     * After [SAVE_TRIES] reads the app goes on without: a phone that can't save must still show the texts that follow.
     * From then on each text gets one try, so a full phone does not show every one of them 10 seconds late. All of
     * them stay in memory and are saved together once saving works.
     */
    private fun readPast(serial: UInt, number: UInt) {
        val done = save()
        holding = !done && !notKept && ++holds < SAVE_TRIES
        if (holding) {
            if (held != serial) step(V1GroupReadStep.NOT_SAVED, serial, number)
            held = serial
            return
        }
        if (!done) {
            notKept = true
            step(V1GroupReadStep.PASSED_UNSAVED, serial, number)
        }
        released()
        lastSerial = serial
    }

    private fun released() {
        holding = false
        held = null
        holds = 0
    }

    /** The device confirmed that this group was cleared. Its chat stays, for reading, unless it goes too ([deleteChat]). */
    internal fun groupCleared(groupId: ULong, deleteChat: Boolean = false) {
        open()
        val why = left[groupId] ?: V1GroupLeft.GONE
        listed = listed?.plus(groupId to why)
        if (messages.any { it.groupId == groupId }) left = left + (groupId to why)
        if (deleteChat) forget(groupId) else save()
        step(V1GroupReadStep.CLEARED_GROUP, 0u, 0u)
    }

    /** I-583: every group the device holds, as it just listed them. A chat of any other group is an old one. */
    internal fun groupsListed(groups: List<V1BoardGroupSummary>) {
        open()
        listed = groups.associate { it.groupId to when {
            it.active -> null
            it.ended -> V1GroupLeft.ENDED
            else -> V1GroupLeft.GONE
        } }
        if (markLeft()) save()
    }

    private fun markLeft(): Boolean {
        val held = listed ?: return false
        val now = messages.map { it.groupId }.distinct().mapNotNull { id ->
            val why = if (id in held) held[id] ?: return@mapNotNull null else V1GroupLeft.GONE
            // A group that ended stays "ended" after it was cleared.
            id to (if (left[id] == V1GroupLeft.ENDED) V1GroupLeft.ENDED else why)
        }.toMap()
        return (now != left).also { left = now }
    }

    /** I-583: deletes the chat of a group this device is no longer in; false for any other. */
    internal fun delete(groupId: ULong): Boolean {
        // A kept file that can't be read now would bring the chat back.
        if (storage != null && !open() || groupId !in left) return false
        forget(groupId)
        return true
    }

    private fun forget(groupId: ULong) {
        val marks = messages.filter { it.groupId == groupId && it.incoming && it.number != 0u }
            .groupBy { groupId to it.senderTag }
            .mapValues { (key, texts) -> maxOf(texts.maxOf { it.number }, deleted[key] ?: 0u) }
        // The newest deletions last, so the oldest marks go first.
        deleted = (deleted - marks.keys + marks).entries.toList().takeLast(V1GroupChatSnapshotCodec.DELETED_LIMIT)
            .associate { it.key to it.value }
        messages = messages.filter { it.groupId != groupId }
        left = left - groupId
        coming = coming - groupId
        notices.remove(groupId)
        save()
        runCatching { deletedChat(groupId) }
    }

    private fun wasDeleted(message: V1GroupChatMessage) =
        message.incoming && wasDeleted(message.groupId, message.senderTag, message.number)

    private fun wasDeleted(groupId: ULong, sender: String, number: UInt) =
        number != 0u && number <= (deleted[groupId to sender] ?: 0u)

    /**
     * I-331: the group chat's notice, kept with the conversation (as chats outside a group keep theirs), so a Send
     * turned away says why also while no connection is ready, and a text that waited and never went is not forgotten.
     */
    private val notices = linkedMapOf<ULong, String>()
    /** #450 review: each group keeps its own notice, so a text that never went is only ever listed in its own group. */
    val noticesByGroup: Map<ULong, String> get() = notices.toMap()
    /** The newest notice and its group. */
    val notice: String? get() = notices.values.lastOrNull()
    val noticeGroup: ULong? get() = notices.keys.lastOrNull()
    /** I-331: hears the check that turned a group Send away (the service writes its name to the support log). */
    internal var sendRefused: (V1GroupSendGuard) -> Unit = {}
    /** I-504: hears what became of each read answer: step, the board's serial and the sender's number. */
    internal var readStep: (V1GroupReadStep, UInt, UInt) -> Unit = { _, _, _ -> }

    /** The app asks every few seconds: "none left" is logged once after each text or board start, not on every ask. */
    private var noneLeftLogged = false

    private fun step(step: V1GroupReadStep, serial: UInt, number: UInt) {
        if (step == V1GroupReadStep.NONE_LEFT && noneLeftLogged) return
        noneLeftLogged = step == V1GroupReadStep.NONE_LEFT
        runCatching { readStep(step, serial, number) }
    }

    /** [groupId] null clears every group's notice; [text] null clears that group's. */
    internal fun notify(groupId: ULong?, text: String?) {
        when {
            groupId == null -> notices.clear()
            text == null -> notices.remove(groupId)
            else -> { notices.remove(groupId); notices[groupId] = text }
        }
    }

    /** I-331: a group Send turned away says why in its group chat, and the check is logged by name. */
    internal fun refuse(guard: V1GroupSendGuard, groupId: ULong, notice: String = guard.notice) {
        notify(groupId, notice)
        runCatching { sendRefused(guard) }
    }

    companion object {
        /** Reads of the same text, one per poll, before the app goes on without having saved it. */
        internal const val SAVE_TRIES = 3

        /**
         * I-209: one store for the app process. With background connection off the service's owner
         * closes when MeshTrail leaves the screen and a new one starts on return; a store per owner
         * restarted message numbers below the read marks and treated new texts as already kept, so a
         * Need assistance read after the reconnect raised neither the banner nor the notification.
         */
        val process: V1GroupChatStore by lazy { V1GroupChatStore() }
    }

    fun received(boot: UInt, serial: UInt, groupId: ULong, sender: String, number: UInt, text: String,
        missingBefore: Int, conflict: Boolean): V1GroupChatMessage? {
        // A new boot starts serials again; the caller reads from the start of that boot.
        if (this.boot != boot) return null
        // A kept file that could not be read before goes first, so this text gets its place and number after it.
        open()
        if (serial <= lastSerial) {
            step(V1GroupReadStep.OLD_SERIAL, serial, number)
            return null
        }
        if (serial == held) {
            readPast(serial, number)
            return null
        }
        // D-377 part 1: the board keeps received texts until this phone's read reaches them, so a text read just
        // before a board restart is offered again after it. Its sender numbers its texts per group and the number
        // never repeats, so the same group, sender and number is the text already shown.
        if (wasDeleted(groupId, sender, number) || number != 0u && messages.any {
                it.incoming && it.groupId == groupId && it.senderTag == sender && it.number == number }) {
            step(V1GroupReadStep.SAME_TEXT, serial, number)
            readPast(serial, number)
            return null
        }
        val message = V1GroupChatMessage(nextId++, groupId, true, sender, text, nowMillis(), number,
            missingBefore = missingBefore, conflict = conflict)
        add(message)
        trace.tell { received(group = true) }
        step(if (catchingUp) V1GroupReadStep.SHOWN_QUIETLY else V1GroupReadStep.SHOWN, serial, number)
        readPast(serial, number)
        return message
    }

    /**
     * I-214: this phone was set up with a device anew (Add device), so the device may be another one. Its kept texts
     * are old news like those found after an app restart: read from the start, shown, not notified. The earlier
     * device's conversation and notices leave the screen; they belonged to its groups.
     */
    fun newBoard() {
        boot = null
        lastSerial = 0u
        catchingUp = false
        messages = emptyList()
        left = emptyMap()
        listed = null
        deleted = emptyMap()
        notices.clear()
        released()
        if (!opened) dropKept = true
        save()
        step(V1GroupReadStep.CLEARED_NEW_SETUP, 0u, 0u)
    }

    /** I-504: the board answered a read with no further text. */
    fun readNoneLeft() {
        step(V1GroupReadStep.NONE_LEFT, lastSerial, 0u)
        // What is still unsaved is tried again at each poll, the person's own texts included.
        if (save() || notKept) return
        if (++missedSaves == 1) step(V1GroupReadStep.NOT_SAVED, 0u, 0u)
        if (missedSaves >= SAVE_TRIES) notKept = true
    }

    /** The board restarted (or this is the first answer): read its kept texts from the start. */
    fun restarted(boot: UInt) {
        step(V1GroupReadStep.NEW_BOOT, 0u, 0u)
        catchingUp = this.boot == null
        this.boot = boot
        lastSerial = 0u
        released()
    }

    /** [traced]: its number in the [trace], 0 without one. */
    fun sent(groupId: ULong, text: String, delivery: CompanionGroupDelivery, traced: Int = 0): V1GroupChatMessage {
        if (traced > 0) trace.tell { groupAccepted(traced, groupId, delivery.number) }
        val message = V1GroupChatMessage(nextId++, groupId, false, "", text, nowMillis(), delivery.number,
            delivery, deliveryFinal = delivery.total == 0)
        add(message)
        return message
    }

    fun delivery(delivery: CompanionGroupDelivery?, groupId: ULong, number: UInt) {
        val before = messages
        messages = messages.map { m ->
            if (m.incoming || m.groupId != groupId || m.number != number) m
            // D-377 part 2: "missing" = the device no longer keeps the text (evicted): the rest did not get it.
            else if (delivery == null) checkNotNull(m.delivery).let { d ->
                m.with(d.copy(failed = maxOf(d.failed, d.total - d.delivered)), final = true)
            }
            else m.with(delivery.copy(noPair = m.delivery?.noPair ?: delivery.noPair),
                final = delivery.delivered + delivery.failed >= delivery.total)
        }
        // D-276: a member's first acknowledgement of this text, even a late one for an older text, shows the
        // group can be reached: the texts already unanswered no longer count toward a send pause.
        fun acked(list: List<V1GroupChatMessage>) = list.any {
            !it.incoming && it.groupId == groupId && it.number == number && (it.delivery?.delivered ?: 0) > 0
        }
        if (!acked(before) && acked(messages)) messages = messages.map {
            if (!it.incoming && it.groupId == groupId && V1GroupChatRules.unanswered(it)) it.pauseCleared() else it
        }
        save()
    }

    /** The oldest sent text whose counts may still change, if it is young enough to ask about. */
    fun pendingDelivery(): V1GroupChatMessage? {
        val now = nowMillis()
        // D-377 part 2: past the watch, the text is waiting (the device keeps it), not given up; it is asked about
        // again, in turn, until the device says delivered, failed or missing.
        messages = messages.map {
            if (!it.incoming && !it.deliveryFinal && !it.waiting && it.delivery != null &&
                now - it.atMillis > V1GroupChatRules.DELIVERY_WATCH_MS) it.waiting() else it
        }
        save()
        val open = messages.filter { !it.incoming && !it.deliveryFinal && it.delivery != null }
        open.firstOrNull { !it.waiting }?.let { return it }
        val last = waitingAskedAt
        if (last != null && now - last >= 0 && now - last < V1GroupChatRules.DELIVERY_RECHECK_MS) return null
        return open.minByOrNull { deliveryAskedAt[it.id] ?: Long.MIN_VALUE }?.also {
            deliveryAskedAt[it.id] = now
            waitingAskedAt = now
        }
    }

    private fun add(message: V1GroupChatMessage) {
        messages = (messages + message).takeLast(V1GroupChatRules.HISTORY_LIMIT)
        if (!message.incoming) save()
    }
}

/**
 * Runs on the protected configuration owner and shares its one request at a time. A send is never
 * repeated: an unanswered send stays "not confirmed".
 */
internal class BleGroupMessageSession(
    private val store: V1GroupChatStore,
    private val isCurrent: () -> Boolean,
    private val allocate: () -> UInt?,
    private val send: (UInt, ByteArray) -> Boolean,
    private val changed: () -> Unit,
    private val onReceived: (V1GroupChatMessage) -> Unit = {},
    /** D-377 part 3: the active groups to ask Group Coming about; empty when the device lacks the feature. */
    private val comingGroups: () -> List<ULong> = { emptyList() },
) {
    private class Pending(val exchange: UInt, val operation: CompanionGroupOperation, val groupId: ULong = 0uL,
        val number: UInt = 0u, val text: String = "", val waited: Boolean = false,
        /** OT-0664: its number in the store's trace, 0 without one. */
        val traced: Int = 0)
    private var pending: Pending? = null
    /** I-331: a text the person tapped while it couldn't go at once; it left the box and goes before any poll. */
    private class Waiting(val groupId: ULong, val text: String, val payload: ByteArray, var traced: Int = 0)
    /**
     * I-331: the person's texts waiting for the shared lane, in tap order. I-334: up to [V1_TEXTS_WAITING_MAX] wait,
     * also behind a text still on its way, so Send never greys out while the app is busy.
     */
    private val textNext = ArrayDeque<Waiting>()
    /** I-331 (D-276): quick statuses tapped while an earlier text of the person's waits or is out; they go first. */
    private val statusNext = ArrayDeque<Waiting>()
    private var closed = false
    /**
     * I-210: false until this connection's board has named its boot. A board restart always drops
     * the link, and "nothing newer" carries no boot, so asking "after the last serial" of the old
     * boot finds nothing on a restarted board that holds fewer texts. Each connection therefore
     * starts by reading from the start, and only trusts the kept serial once the boot matches.
     */
    private var bootConfirmed = false
    /**
     * I-590: a question about a sent text or about texts still coming went out, so new texts are read next. A member
     * out of reach keeps a sent text open for [V1GroupChatRules.DELIVERY_WATCH_MS], and every text sent starts that
     * again; without turns the other members' texts were not read all that time.
     */
    private var readNext = false

    init { store.connectionStarted(); store.comingCleared() }

    val busy get() = pending != null
    val pendingExchange get() = pending?.exchange
    /** OT-0632: the feature behind the question now out, should the board say it doesn't have it. */
    internal val pendingFeature: CompanionFeature? get() = when (pending?.operation) {
        null -> null
        CompanionGroupOperation.GROUP_COMING -> CompanionFeature.GROUP_COMING
        else -> CompanionFeature.GROUP_MESSAGES
    }
    val available get() = store.available
    /** I-331: a text of the person's waits for the lane; the runtime sends it as soon as the lane is free. */
    val waiting get() = !closed && (textNext.isNotEmpty() || statusNext.isNotEmpty())

    fun state() = V1GroupChatState(store.available, store.messages,
        sending = pending?.operation == CompanionGroupOperation.SEND_GROUP_TEXT || waiting,
        notice = store.notice, noticeGroup = store.noticeGroup, notices = store.noticesByGroup, coming = store.coming,
        notKept = store.notKept, left = store.left)

    /** I-331: a group Send turned away says why in its chat, and the check is logged by name. */
    fun refuse(groupId: ULong, guard: V1GroupSendGuard, notice: String = guard.notice): Boolean {
        store.refuse(guard, groupId, notice)
        changed()
        return false
    }

    /**
     * [laneFree] false: another request holds the shared lane (I-331); the text waits its turn and goes out first
     * when the lane is free. Up to [V1_TEXTS_WAITING_MAX] typed texts wait (I-334); quick statuses always wait
     * their turn (D-276).
     */
    fun sendText(groupId: ULong, text: String, laneFree: Boolean = true): Boolean {
        if (closed || !isCurrent()) return refuse(groupId, V1GroupSendGuard.LINK_CHANGED)
        if (store.available == false) return refuse(groupId, V1GroupSendGuard.UNAVAILABLE)
        V1GroupChatRules.refusal(text)?.let { return refuse(groupId, V1GroupSendGuard.INVALID_TEXT, it) }
        // D-276: while paused only quick statuses and one Try again (the oldest unanswered text, D-309) go.
        val pause = V1GroupChatRules.pause(store.messages.filter { it.groupId == groupId })
        if (pause.paused && !V1SendPause.alwaysSent(text)) {
            if (text != pause.retryText) return refuse(groupId, V1GroupSendGuard.PAUSED)
            if (pause.trying) return refuse(groupId, V1GroupSendGuard.TRYING)
        }
        val payload = CompanionGroupConfigurationCodec.sendGroupText(groupId, text)
            ?: return refuse(groupId, V1GroupSendGuard.NOT_ENCODABLE)
        val send = Waiting(groupId, text, payload)
        if (textNext.isNotEmpty() || pending?.operation == CompanionGroupOperation.SEND_GROUP_TEXT) {
            // I-322 (D-276): a quick status is never turned away; it waits its turn and goes first.
            // I-334: a typed text waits its turn too, after the texts typed before it.
            if (V1SendPause.alwaysSent(text)) statusNext.addLast(send)
            else if (textNext.size < V1_TEXTS_WAITING_MAX) textNext.addLast(send)
            else return refuse(groupId, V1GroupSendGuard.REQUEST_OUT)
            store.trace.tell { send.traced = groupSent() }
            // #450 review: the text was taken, so an older notice of this group (say, one listing it as not sent)
            // goes, as it does when a text goes at once.
            store.notify(groupId, null)
            changed()
            return true
        }
        store.trace.tell { send.traced = groupSent() }
        store.notify(groupId, null)
        // Statuses keep their tap order in statusNext; a typed text never goes ahead of statuses still waiting.
        if (busy || !laneFree || statusNext.isNotEmpty()) {
            if (V1SendPause.alwaysSent(text)) statusNext.addLast(send) else textNext.addLast(send)
            changed()
            return true
        }
        return request(Pending(0u, CompanionGroupOperation.SEND_GROUP_TEXT, groupId, text = text,
            traced = send.traced), payload)
    }

    /**
     * I-331: sends the person's waiting text, quick statuses first. False when none could go now.
     * #450 review: the D-276 pause is checked again when a typed text's turn comes. A group that paused while its texts
     * waited (texts sent before them went unanswered) keeps them back: they are listed in that group's notice, as the
     * pause allows only quick statuses and one Try again.
     */
    fun sendWaiting(): Boolean {
        if (closed || busy || !isCurrent()) return false
        val next = statusNext.removeFirstOrNull() ?: nextTypedText() ?: return false
        return request(Pending(0u, CompanionGroupOperation.SEND_GROUP_TEXT, next.groupId, text = next.text,
            waited = true, traced = next.traced), next.payload)
    }

    /**
     * One question to the board: the person's waiting text first, then a delivery still under way or the next text, in
     * turn (I-590).
     */
    fun poll(): Boolean {
        if (busy || !isCurrent() || !store.askable()) return false
        if (waiting) return sendWaiting()
        if (readNext) return readTexts()
        val open = store.pendingDelivery()
        if (open != null) {
            readNext = true
            val payload = CompanionGroupConfigurationCodec.groupDelivery(open.groupId, open.number) ?: return false
            return request(Pending(0u, CompanionGroupOperation.GROUP_DELIVERY, open.groupId, open.number), payload)
        }
        store.nextComingGroup(comingGroups())?.let { group ->
            readNext = true
            val payload = CompanionGroupConfigurationCodec.groupComing(group) ?: return false
            return request(Pending(0u, CompanionGroupOperation.GROUP_COMING, group), payload)
        }
        return readTexts()
    }

    private fun readTexts(): Boolean {
        readNext = false
        return request(Pending(0u, CompanionGroupOperation.READ_GROUP_MESSAGES),
            CompanionGroupConfigurationCodec.readGroupMessages(if (store.boot == null || !bootConfirmed) 0u else store.lastSerial))
    }

    /** True when the reply belonged to this session. [more] asks the caller to read again at once. */
    fun receive(exchange: UInt, result: CompanionGroupResult?, more: (Boolean) -> Unit = {}): Boolean {
        val request = pending ?: return false
        if (request.exchange != exchange || !isCurrent()) return false
        pending = null
        if (result == null || result.operation != request.operation) {
            finish(request)
            return true
        }
        if (request.operation == CompanionGroupOperation.GROUP_COMING) {
            // D-377 part 3: only a count; an answer other than OK (the group not ready, gone) shows nothing for it.
            val coming = result.coming?.takeIf { result.status == CompanionGroupStatus.OK && it.groupId == request.groupId }
            store.comingAnswered(request.groupId,
                coming?.members?.associate { V1GroupChatRules.tag(it.member) to it.count }.orEmpty())
            changed()
            more(true)
            return true
        }
        if (result.status == CompanionGroupStatus.UNAVAILABLE) {
            store.markUnavailable()
            notSent(request.traced)
            changed()
            return true
        }
        store.available = true
        when (request.operation) {
            CompanionGroupOperation.SEND_GROUP_TEXT -> {
                val delivery = result.delivery
                val taken = result.status == CompanionGroupStatus.OK && delivery != null && delivery.groupId == request.groupId
                if (!taken) notSent(request.traced)
                when {
                    taken && delivery != null ->
                        store.sent(request.groupId, request.text, delivery, request.traced)
                    result.status == CompanionGroupStatus.MISSING -> setNotice(request.groupId,
                        "Not sent: your device doesn't have this group's member list yet. Try again in a minute.")
                    result.status == CompanionGroupStatus.REFUSED -> setNotice(request.groupId,
                        "Not sent: your device refused this message.")
                    else -> setNotice(request.groupId, "Not sent. Try again.")
                }
            }
            CompanionGroupOperation.GROUP_DELIVERY -> {
                val delivery = result.delivery
                if (result.status == CompanionGroupStatus.OK && delivery != null && delivery.groupId == request.groupId &&
                    delivery.number == request.number
                ) store.delivery(delivery, request.groupId, request.number)
                else if (result.status == CompanionGroupStatus.MISSING) store.delivery(null, request.groupId, request.number)
                // I-590: the texts are read at once, not at the next poll.
                more(true)
            }
            CompanionGroupOperation.READ_GROUP_MESSAGES -> {
                val message = result.message
                if (result.status == CompanionGroupStatus.OK && message != null) {
                    if (store.boot != message.boot) {
                        // First answer or a restarted board: read its kept texts from the start.
                        store.restarted(message.boot)
                        bootConfirmed = true
                        changed()
                        more(true)
                        return true
                    }
                    bootConfirmed = true
                    store.received(message.boot, message.serial, message.groupId, V1GroupChatRules.tag(message.sender),
                        message.number, message.text, message.missingBefore, message.conflict)
                        ?.takeIf { !store.catchingUp }?.let(onReceived)
                    changed()
                    // I-504: a text not saved yet is asked for again at the next poll, not at once.
                    if (!store.holding) more(true)
                    return true
                }
                if (result.status == CompanionGroupStatus.MISSING) {
                    store.catchingUp = false
                    store.readNoneLeft()
                }
            }
            else -> Unit
        }
        changed()
        return true
    }

    fun lost(exchange: UInt) {
        val request = pending ?: return
        if (request.exchange != exchange || !isCurrent()) return
        pending = null
        finish(request)
    }

    fun close() {
        closed = true
        pending?.let { notSent(it.traced) }
        pending = null
        dropWaiting(V1GroupSendGuard.LINK_CLOSED)
    }

    /**
     * I-331: texts still waiting for the lane never left this phone, and they left the box when tapped: the notice
     * repeats them so the person can send them again (the link closed, or an update is needed first).
     */
    fun dropWaiting(guard: V1GroupSendGuard) {
        val lost = statusNext.toList() + textNext
        statusNext.clear()
        textNext.clear()
        lost.forEach { notSent(it.traced) }
        // #450 review: one notice per group, listing only the texts meant for it.
        lost.groupBy { it.groupId }.forEach { (groupId, texts) ->
            store.refuse(guard, groupId, V1GroupChatRules.unsent(guard.notice, texts.map { it.text }))
        }
        if (lost.isNotEmpty() && !closed) changed()
    }

    private fun nextTypedText(): Waiting? {
        while (true) {
            val next = textNext.firstOrNull() ?: return null
            val pause = V1GroupChatRules.pause(store.messages.filter { it.groupId == next.groupId })
            if (!pause.paused) return textNext.removeFirst()
            // Paused: the one Try again (the oldest unanswered text, D-309) still goes; the group's other texts are held
            // and named in its notice. They are not sent by themselves once the pause lifts.
            val retry = pause.retryText.takeIf { !pause.trying }
            val group = textNext.filter { it.groupId == next.groupId }
            val goes = group.firstOrNull { it.text == retry }
            val held = group.filter { it !== goes }
            textNext.removeAll { it.groupId == next.groupId && it !== goes }
            held.forEach { notSent(it.traced) }
            if (held.isNotEmpty()) refuse(next.groupId, V1GroupSendGuard.PAUSED,
                V1GroupChatRules.unsent(V1GroupSendGuard.PAUSED.notice, held.map { it.text }))
            if (goes != null) {
                textNext.remove(goes)
                return goes
            }
        }
    }

    private fun notSent(traced: Int) {
        if (traced > 0) store.trace.tell { groupNotSent(traced) }
    }

    private fun finish(request: Pending) {
        notSent(request.traced)
        if (request.operation == CompanionGroupOperation.SEND_GROUP_TEXT) {
            // It may have reached the board: never send it again by itself.
            setNotice(request.groupId, "Your device didn't confirm this message. Check the conversation before sending it again.")
        }
        changed()
    }

    private fun setNotice(groupId: ULong, text: String) = store.notify(groupId, text)

    private fun request(template: Pending, payload: ByteArray): Boolean {
        val isSend = template.operation == CompanionGroupOperation.SEND_GROUP_TEXT
        val exchange = allocate() ?: run { if (isSend) notWritten(template); return false }
        val request = Pending(exchange, template.operation, template.groupId, template.number, template.text,
            traced = template.traced)
        pending = request
        if (isSend) changed()
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            if (isSend) notWritten(template)
        }
        return written
    }

    /** The text never reached the device. A text that waited is no longer in the box (I-331), so the notice repeats it. */
    private fun notWritten(template: Pending) {
        notSent(template.traced)
        refuse(template.groupId, V1GroupSendGuard.WRITE_FAILED, if (!template.waited) V1GroupSendGuard.WRITE_FAILED.notice
            else V1GroupChatRules.unsent("Not sent: your device didn't take it.", listOf(template.text)))
    }
}
