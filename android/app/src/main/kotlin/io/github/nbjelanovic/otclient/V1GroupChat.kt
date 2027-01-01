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
    /**
     * D-377 part 2: past [V1GroupChatRules.DELIVERY_WATCH_MS] with members still unconfirmed. The device keeps the
     * text and sends it again when such a member is heard, so those members are waiting, not failed, until the
     * device says failed (24 h of its running time) or no longer knows the text (evicted).
     */
    internal val waiting: Boolean = false,
    /** D-481: why the text is on this phone only; null: the device has it. */
    internal val hold: V1GroupHold? = null,
    /** D-481: the device has not taken this text yet; null once it did, and before the first try. */
    internal val retry: V1GroupRetry? = null,
    /** When the device took it; 0 when not known, then [atMillis] counts. Not kept over an app restart. */
    internal val takenAtMillis: Long = 0L,
    /** OT-0664: its number in the store's trace, 0 without one. */
    internal val traced: Int = 0,
    /** I-601: sent again after no clear answer, so the device may have its first copy; false once it took it. */
    internal val again: Boolean = false,
) {
    internal val assistance: Boolean get() = incoming && text == V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)

    private fun copy(id: Long = this.id, text: String = this.text, number: UInt = this.number,
        delivery: CompanionGroupDelivery? = this.delivery, deliveryFinal: Boolean = this.deliveryFinal,
        waiting: Boolean = this.waiting, hold: V1GroupHold? = this.hold, retry: V1GroupRetry? = this.retry,
        takenAtMillis: Long = this.takenAtMillis, again: Boolean = this.again) = V1GroupChatMessage(id, groupId, incoming, senderTag,
        text, atMillis, number, delivery, deliveryFinal, missingBefore, conflict, waiting, hold, retry, takenAtMillis, traced, again)

    internal fun with(delivery: CompanionGroupDelivery, final: Boolean) = copy(delivery = delivery, deliveryFinal = final)
    internal fun withId(id: Long) = copy(id = id)
    internal fun waiting() = copy(waiting = true)
    /** One that may have gone out before is never surely "not sent": it is unconfirmed again. */
    internal fun held(hold: V1GroupHold, retry: V1GroupRetry? = this.retry) =
        copy(hold = if (again && hold == V1GroupHold.STOPPED) V1GroupHold.UNCONFIRMED else hold, retry = retry)
    /** The person sends it once more; it keeps its place. */
    internal fun sentAgain() = copy(hold = V1GroupHold.QUEUED, retry = null, again = again || hold == V1GroupHold.UNCONFIRMED)
    internal fun edited(text: String) = copy(text = text)
    internal fun taken(delivery: CompanionGroupDelivery, now: Long) = copy(number = delivery.number, delivery = delivery,
        deliveryFinal = delivery.total == 0, hold = null, retry = null, takenAtMillis = now, again = false)

    override fun toString() = "V1GroupChatMessage(id=$id, incoming=$incoming, text=redacted)"
}

/** I-598, D-493: what a line in the group chat tells. The order is the kept file's. */
enum class V1GroupLineKind { JOINED, LEFT, YOU_JOINED }

/**
 * I-598: "Megan joined the group", between the messages. Its [id] comes from the messages' own numbers, so it keeps its
 * place, but it is no message: it never counts as unread, is never previewed and never goes anywhere.
 */
class V1GroupChatLine internal constructor(
    val id: Long,
    val groupId: ULong,
    val kind: V1GroupLineKind,
    /** As the group last named the member; empty for this phone's own join, or a member without a readable name. */
    val name: String,
    /** The member, as [V1GroupChatMessage.senderTag]; empty for this phone's own join. */
    val tag: String,
    /** The version of the member list that told it. */
    val version: UInt,
    /** When this phone learned of it. */
    val atMillis: Long,
) {
    internal fun withId(id: Long) = V1GroupChatLine(id, groupId, kind, name, tag, version, atMillis)
    override fun toString() = "V1GroupChatLine(id=$id, kind=$kind, redacted)"
}

/** I-583: why a group's chat is only for reading now. [GONE]: left, removed or cleared. */
enum class V1GroupLeft { GONE, ENDED }

/** D-481: a sent text that is still on this phone only, and why. */
enum class V1GroupHold {
    /** Waits for the text before it, which nobody has yet. */
    QUEUED,
    /** The device said it did not take it; the app offers it again by itself. */
    REFUSED,
    /** Not taken for a whole day: the person decides. */
    STOPPED,
    /** No clear answer: the device may have it, so the app never sends it again by itself. */
    UNCONFIRMED,
    /** Handed to the device, its answer still to come. Found after an app restart, it is [UNCONFIRMED]. */
    SENDING,
}

/**
 * D-481: a text the device surely did not take is offered again by itself, waiting longer each time. A device whose
 * places are all held by Need assistance answers like that for up to 24 hours, and so does one whose storage is broken
 * or full; so the tries go on for [LIMIT_MS] and then stop until the person decides.
 */
internal data class V1GroupRetry(
    /** The waits between tries so far, together: only time spent trying with a device connected counts. */
    val waitedMs: Long = 0L,
    val step: Int = 0,
    /** When the device last said no; null: the next try is due now (a new connection, an app restart). */
    val refusedAtMillis: Long? = null,
) {
    private val wait: Long get() = WAITS_MS[(step - 1).coerceIn(WAITS_MS.indices)]

    fun due(now: Long): Boolean {
        val at = refusedAtMillis ?: return true
        return now < at || now - at >= wait
    }

    fun refused(now: Long) =
        V1GroupRetry(waitedMs + (if (refusedAtMillis == null) 0L else wait), step + 1, now)

    /** The person pressed it again: tried at once, then from the shortest wait on. */
    fun asked() = copy(step = 0, refusedAtMillis = null)

    /** This phone could not hand it over: not at once again, so other questions get their turn. */
    fun later(now: Long) = copy(step = maxOf(step, 1), refusedAtMillis = now)

    val hold: V1GroupHold get() = when {
        waitedMs >= LIMIT_MS -> V1GroupHold.STOPPED
        waitedMs >= TELL_MS -> V1GroupHold.REFUSED
        else -> V1GroupHold.QUEUED
    }

    companion object {
        val WAITS_MS = listOf(15_000L, 30_000L, 60_000L, 120_000L, 300_000L, 600_000L)
        /** The chat says that the device can't take it yet; before that it is only Queued. */
        const val TELL_MS = 45_000L
        const val LIMIT_MS = 24 * 60 * 60_000L
    }
}

/**
 * D-481: the message queue of a group, read from the group's own texts. A new text waits only while nobody has the one
 * before it; one member is enough to go on. Need assistance never waits.
 */
internal object V1GroupQueue {
    const val LIMIT = 10
    /** After this many texts in a row without a clear answer the queue slows down, or it would all go out unconfirmed. */
    const val UNCONFIRMED_LIMIT = 2

    fun urgent(text: String) = text == V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)

    /** The device has it and is still trying, and no member has it yet. */
    fun nobodyYet(m: V1GroupChatMessage): Boolean {
        val d = m.delivery ?: return false
        return !m.incoming && m.hold == null && !m.deliveryFinal && d.total > 0 && d.delivered == 0 && d.failed < d.total
    }

    /** Surely not with the device, and it goes by itself. */
    fun goes(m: V1GroupChatMessage) = m.hold == V1GroupHold.QUEUED || m.hold == V1GroupHold.REFUSED

    /** A Need assistance still on its way that nobody has yet; pressing it again adds nothing, as in a private chat. */
    fun calling(m: V1GroupChatMessage) =
        !m.incoming && urgent(m.text) && (goes(m) || m.hold == V1GroupHold.SENDING || nobodyYet(m))

    /**
     * I-601: the person may edit or delete it. Only one that is surely not with the device; or some members could get
     * a text this phone no longer shows, or shows with other words.
     */
    fun mayChange(m: V1GroupChatMessage) = !m.again && (goes(m) || m.hold == V1GroupHold.STOPPED)

    /**
     * The person may send it once more. Not an older Need assistance while a newer one is on its way: that would be a
     * second call. [messages]: one group's.
     */
    fun mayGoAgain(m: V1GroupChatMessage, messages: List<V1GroupChatMessage>) =
        (m.hold == V1GroupHold.UNCONFIRMED || m.hold == V1GroupHold.STOPPED) && !(urgent(m.text) && messages.any(::calling))

    /** I-603: saving [text] for the message [id] would be a second call while another one is on its way. */
    fun secondCall(id: Long, text: String, messages: List<V1GroupChatMessage>) =
        urgent(text) && messages.any { it.id != id && calling(it) }

    /** [messages]: one group's, oldest first. [paused]: the device confirms nothing now, see [V1GroupChatStore.paused]. */
    fun of(messages: List<V1GroupChatMessage>, paused: Boolean = false): V1GroupQueueState {
        val held = messages.count { goes(it) || it.hold == V1GroupHold.STOPPED }
        return V1GroupQueueState(
            paused || messages.any { goes(it) || stopped(it) || nobodyYet(it) || it.hold == V1GroupHold.SENDING },
            held, messages.any(::stopped) && messages.any(::goes))
    }

    /** Not taken for a day: the texts after it wait for the person's decision. Need assistance holds up none. */
    private fun stopped(m: V1GroupChatMessage) = m.hold == V1GroupHold.STOPPED && !urgent(m.text)

    /** What goes next in this group now: Need assistance before all others, else the first queued when nothing holds it. */
    fun next(messages: List<V1GroupChatMessage>, now: Long, paused: Boolean): V1GroupChatMessage? {
        messages.firstOrNull { goes(it) && urgent(it.text) && it.retry?.due(now) != false }?.let { return it }
        // One still to be tried again keeps the others back, or they could take the place on the device it waits for.
        if (paused || messages.any { nobodyYet(it) || goes(it) && urgent(it.text) }) return null
        // D-557: an answer to a call and "I'm OK" go before the other waiting texts.
        messages.firstOrNull { goes(it) && V1Calls.prompt(it.text) }?.let { return it.takeIf { m -> m.retry?.due(now) != false } }
        if (messages.any(::stopped)) return null
        return messages.firstOrNull { goes(it) && !urgent(it.text) }?.takeIf { it.retry?.due(now) != false }
    }

    /** The newest [limit] texts; one the person still waits for is never among those left out. */
    fun newest(messages: List<V1GroupChatMessage>, limit: Int): List<V1GroupChatMessage> {
        var over = messages.size - limit
        if (over <= 0) return messages
        return messages.filter { it.hold != null && it.hold != V1GroupHold.UNCONFIRMED || over-- <= 0 }.takeLast(limit)
    }
}

internal data class V1GroupQueueState(
    /** A new text is queued, and the button says so. */
    val waits: Boolean = false,
    val held: Int = 0,
    /** Queued texts wait until the person decides about the one that was not sent. */
    val stopped: Boolean = false,
) {
    val full: Boolean get() = held >= V1GroupQueue.LIMIT
    fun allows(text: String) = !full || V1Calls.rank(text) < 2
}

/** D-481: what a person does with a text still on this phone. */
sealed interface V1GroupQueueAction {
    val groupId: ULong
    val id: Long
    data class Edit(override val groupId: ULong, override val id: Long, val text: String) : V1GroupQueueAction
    data class Delete(override val groupId: ULong, override val id: Long) : V1GroupQueueAction
    /** Send again (unconfirmed) or Try again (not taken for a day). */
    data class SendAgain(override val groupId: ULong, override val id: Long) : V1GroupQueueAction
}

data class V1GroupChatState(
    /** Null until the device answered once; false when its software has no group messages. */
    val available: Boolean? = null,
    val messages: List<V1GroupChatMessage> = emptyList(),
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
    /** I-598: who joined and left, over all groups. */
    val lines: List<V1GroupChatLine> = emptyList(),
    /** I-601: the device confirms no text now, so a new one is queued. */
    internal val paused: Boolean = false,
) {
    internal fun conversation(groupId: ULong) = messages.filter { it.groupId == groupId }
    /** D-481: this group's queue. */
    internal fun queue(groupId: ULong) = V1GroupQueue.of(conversation(groupId), paused)
    override fun toString() = "V1GroupChatState(available=$available, count=${messages.size})"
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
 * I-331: the check that turned a group Send away. The person sees [notice] in the group chat; the support log keeps
 * only the name, never the text.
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
    /** D-481: [V1GroupQueue.LIMIT] texts of this group already wait. */
    QUEUE_FULL("Not sent: the queue is full."),
    /** Empty, too long or unreadable text: the chat's own reason is shown instead. */
    INVALID_TEXT("Not sent: this message can't be sent."),
    /** The text didn't fit a request to the device. */
    NOT_ENCODABLE("Not sent: your device can't take this message."),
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
    /** I-595: the shortest time between two questions about one young text; under [GROUP_CHAT_POLL_MILLIS]. */
    const val DELIVERY_ASK_MS = 4_000L

    /** I-331: what the group chat says under its messages: the app's reason, or a short one after a Send turned away. */
    fun notice(state: V1GroupChatState, groupId: ULong, sendRefused: Boolean): String? =
        (state.notices[groupId] ?: state.notice?.takeIf { state.noticeGroup == groupId })
            ?: V1DirectChatRules.NOT_SENT.takeIf { sendRefused }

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
     * connected, or being read again) by the members it last listed, [lastMembers]. I-603: somebody who has left keeps
     * the name they had, from the group's [lines] about them.
     */
    fun senderName(tag: String, group: V1BoardGroupSummary?, thisPhoneAdministers: Boolean?,
                   lastMembers: List<V1BoardGroupMember> = emptyList(), lines: List<V1GroupChatLine> = emptyList()): String {
        val member = (group?.members ?: lastMembers).firstOrNull { it.senderTag.isNotEmpty() && it.senderTag == tag }
            ?: return lines.lastOrNull { tag.isNotEmpty() && it.tag == tag && it.name.isNotEmpty() }?.name
                ?: "Someone in the group"
        return groupMemberLine(member, thisPhoneAdministers)
    }

    /** What happened to a sent text, in plain words, in the app's language (strings_group_delivery.xml). */
    fun deliveryText(message: V1GroupChatMessage, words: V1GroupDeliveryWords): String {
        when (message.hold) {
            // Need assistance does not wait for the texts before it.
            V1GroupHold.QUEUED -> return words.text(if (V1GroupQueue.urgent(message.text)) R.string.group_delivery_sending
                else R.string.group_delivery_queued)
            V1GroupHold.REFUSED -> return words.text(R.string.group_delivery_refused)
            V1GroupHold.STOPPED -> return words.text(R.string.group_delivery_stopped)
            V1GroupHold.UNCONFIRMED -> return words.text(R.string.group_delivery_unconfirmed)
            V1GroupHold.SENDING -> return words.text(R.string.group_delivery_sending)
            null -> Unit
        }
        val d = message.delivery ?: return words.text(R.string.group_delivery_sending)
        // I-446: with every other member gone there is no one to send to; say so, not that no one is connected.
        if (d.total == 0 && d.noPair == 0) return words.text(R.string.group_delivery_no_one_else)
        if (d.total == 0) return words.text(R.string.group_delivery_no_member_connected)
        // D-481: a member counts once their device has the text; "Delivered" waits until phones confirm.
        val over = message.deliveryFinal || d.delivered + d.failed >= d.total
        val missed = d.total - d.delivered
        val parts = listOf(when {
            d.delivered >= d.total -> if (d.total == 1) words.text(R.string.group_delivery_sent)
                else words.plural(R.plurals.group_delivery_sent_to_all, d.total, d.total)
            over && d.delivered == 0 -> words.text(R.string.group_delivery_failed_final)
            over -> words.plural(R.plurals.group_delivery_sent_to, d.total, d.delivered, d.total) + " " +
                words.plural(R.plurals.group_delivery_missed, missed, missed)
            d.delivered > 0 -> words.plural(R.plurals.group_delivery_sent_to, d.total, d.delivered, d.total) + " " +
                words.text(R.string.group_delivery_will_retry)
            message.waiting -> words.text(R.string.group_delivery_failed_retry)
            else -> words.text(R.string.group_delivery_sending)
        })
        val noPair = if (d.noPair == 0) null else words.plural(R.plurals.group_delivery_not_connected, d.noPair, d.noPair)
        return (parts + listOfNotNull(noPair)).joinToString(" · ")
    }

    fun failed(message: V1GroupChatMessage): Boolean {
        if (message.hold == V1GroupHold.STOPPED || message.hold == V1GroupHold.UNCONFIRMED) return true
        val d = message.delivery ?: return false
        return d.total == 0 || (d.delivered < d.total && (message.deliveryFinal || d.delivered + d.failed >= d.total))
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
    internal fun connectionStarted() {
        unavailableAtMillis = null
        unconfirmed()
        retryNow()
    }

    /** A new connection: the last device's counts no longer hold; the texts are read first, the first question later. */
    internal fun comingCleared() { coming = emptyMap(); comingAskedAt = nowMillis() }
    var messages: List<V1GroupChatMessage> = emptyList()
        private set
    /** I-598: who joined and left, oldest first. */
    internal var lines: List<V1GroupChatLine> = emptyList()
        private set
    /** D-377 part 2: when each waiting text was last asked about. */
    private val deliveryAskedAt = HashMap<Long, Long>()
    private var waitingAskedAt: Long? = null
    /** I-595: when a young text that somebody already has was last asked about. */
    private var sharedAskedAt: Long? = null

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
    /** D-481: the texts the file holds as not sent yet. An app restart would send them. */
    private var savedToGo: Set<Long> = emptySet()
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
                savedToGo = toGo(result.snapshot.messages)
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
        // D-481: a text that was with the device when the app stopped may have been taken: never sent again by itself.
        messages = V1GroupQueue.newest(before.map { if (it.hold == V1GroupHold.SENDING) it.held(V1GroupHold.UNCONFIRMED) else it } +
            now.map { it.withId(it.id + shift) }, V1GroupChatRules.HISTORY_LIMIT)
        nextId += shift
        lines = ((if (dropKept) emptyList() else kept.lines) + lines.map { it.withId(it.id + shift) })
            .takeLast(V1GroupChatSnapshotCodec.LINE_LIMIT)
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
            left.filterKeys { it in groups }, deleted, lines)
        val bytes = V1GroupChatSnapshotCodec.encode(snapshot) ?: return false
        if (saved?.contentEquals(bytes) == true) return true
        return runCatching { target.save(snapshot) }.getOrDefault(false).also {
            if (!it) return@also
            saved = bytes
            savedToGo = toGo(snapshot.messages)
        }
    }

    private fun toGo(messages: List<V1GroupChatMessage>) =
        messages.filter { V1GroupQueue.goes(it) || it.hold == V1GroupHold.STOPPED }.mapTo(HashSet()) { it.id }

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
        if (deleteChat) forget(groupId) else {
            dropLines()
            save()
        }
        step(V1GroupReadStep.CLEARED_GROUP, 0u, 0u)
    }

    /**
     * I-583: every group the device holds, as it just listed them. A chat of any other group is an old one. I-619: with
     * [complete] false the device could not read all of them, so a group that isn't listed stays what it was.
     */
    internal fun groupsListed(groups: List<V1BoardGroupSummary>, complete: Boolean = true,
        lastMembers: (ULong) -> List<V1BoardGroupMember> = { emptyList() }) {
        open()
        val told = tellChanges(groups, lastMembers)
        val asBefore = if (complete) emptyMap() else
            (messages.map { it.groupId } + lines.map { it.groupId }).associateWith { left[it] } + listed.orEmpty()
        listed = asBefore + groups.associate { it.groupId to when {
            it.active -> null
            it.ended -> V1GroupLeft.ENDED
            else -> V1GroupLeft.GONE
        } }
        val dropped = dropLines()
        if (markLeft() || told || dropped) save()
    }

    /**
     * I-598: the lines for what changed since the device last listed its groups; [lastMembers] is that list, which the
     * phone keeps. A group read for the first time tells nothing. The member list doesn't say why somebody is gone.
     */
    private fun tellChanges(groups: List<V1BoardGroupSummary>, lastMembers: (ULong) -> List<V1BoardGroupMember>): Boolean {
        val before = lines
        for (group in groups) {
            if (!group.active || group.groupId == 0uL) continue
            // Gone or never there at the last list, and there now. One this device just created has no other member.
            val new = group.groupId in left || listed?.let { it[group.groupId] == V1GroupLeft.GONE || group.groupId !in it } == true
            if (new) {
                if (group.members.size > 1) tell(group, V1GroupLineKind.YOU_JOINED, null)
                continue
            }
            val old = lastMembers(group.groupId)
            if (old.isEmpty() || group.members.isEmpty() || (old + group.members).any { it.senderTag.isEmpty() }) continue
            old.filter { m -> group.members.none { it.senderTag == m.senderTag } }.forEach { tell(group, V1GroupLineKind.LEFT, it) }
            group.members.filter { m -> old.none { it.senderTag == m.senderTag } }.forEach { tell(group, V1GroupLineKind.JOINED, it) }
        }
        return lines !== before
    }

    private fun tell(group: V1BoardGroupSummary, kind: V1GroupLineKind, member: V1BoardGroupMember?) {
        val tag = member?.senderTag.orEmpty()
        // The same change is told once, also when the app stopped before it kept the new list.
        if (lines.any { it.groupId == group.groupId && it.kind == kind && it.tag == tag && it.version == group.version }) return
        val name = member?.alias.orEmpty().takeIf(V1GroupChatSnapshotCodec::lineName).orEmpty()
        lines = (lines + V1GroupChatLine(nextId++, group.groupId, kind, name, tag, group.version, nowMillis()))
            .takeLast(V1GroupChatSnapshotCodec.LINE_LIMIT)
    }

    /** The lines of a group this device is not in go with its chat. */
    private fun dropLines(): Boolean {
        val held = listed ?: return false
        val kept = lines.filter { line -> held.containsKey(line.groupId) && held[line.groupId] == null ||
            messages.any { it.groupId == line.groupId } }
        return (kept.size != lines.size).also { if (it) lines = kept }
    }

    private fun markLeft(): Boolean {
        val held = listed ?: return false
        val now = messages.map { it.groupId }.distinct().mapNotNull { id ->
            val why = if (id in held) held[id] ?: return@mapNotNull null else V1GroupLeft.GONE
            // A group that ended stays "ended" after it was cleared.
            id to (if (left[id] == V1GroupLeft.ENDED) V1GroupLeft.ENDED else why)
        }.toMap()
        // D-481: nothing goes to a group this device is not in.
        messages = messages.map { if (it.groupId in now && V1GroupQueue.goes(it)) it.held(V1GroupHold.STOPPED) else it }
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
        lines = lines.filter { it.groupId != groupId }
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
        lines = emptyList()
        left = emptyMap()
        listed = null
        deleted = emptyMap()
        unclear = 0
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

    /** D-481: the person's text, on this phone until its turn comes. */
    internal fun queue(groupId: ULong, text: String) {
        var traced = 0
        trace.tell { traced = groupSent() }
        add(V1GroupChatMessage(nextId++, groupId, false, "", text, nowMillis(), 0u, hold = V1GroupHold.QUEUED, traced = traced))
    }

    /**
     * Need assistance pressed while one is on its way that nobody has: true, and one still on this phone is tried now.
     * Also true for an answer that waits already when the queue is full.
     */
    internal fun callsAlready(groupId: ULong, text: String): Boolean {
        if (!V1GroupQueue.urgent(text)) return messages.any {
            it.groupId == groupId && V1GroupQueue.goes(it) && it.text == text && V1Calls.prompt(text)
        } && V1GroupQueue.of(messages.filter { it.groupId == groupId }).full
        // D-557: an "I'm OK" that never left is taken back, or it would arrive after this call as if it were about it.
        val late = messages.filter { it.groupId == groupId && V1Calls.ok(it.text) && V1GroupQueue.mayChange(it) }
        if (late.isNotEmpty()) {
            late.forEach { if (it.traced > 0) trace.tell { groupNotSent(it.traced) } }
            messages = messages - late.toSet()
            save()
        }
        val call = messages.lastOrNull { it.groupId == groupId && V1GroupQueue.calling(it) } ?: return false
        // One that left was for that call, so this is a new one.
        if (messages.any { it.groupId == groupId && !it.incoming && it.id > call.id && V1Calls.ok(it.text) }) return false
        if (V1GroupQueue.goes(call)) replace(call.id) { it.held(checkNotNull(it.hold), it.retry?.asked()) }
        return true
    }

    /** What goes to the device next, over all [groups]: Need assistance first, then the text written first. */
    internal fun nextToSend(groups: List<ULong>): V1GroupChatMessage? {
        if (messages.none(V1GroupQueue::goes)) return null
        val now = nowMillis()
        return messages.groupBy { it.groupId }.filterKeys { it in groups }.values.mapNotNull { V1GroupQueue.next(it, now, paused) }
            .minWithOrNull(compareBy({ V1Calls.rank(it.text) }, { it.id }))
    }

    private fun replace(id: Long, new: (V1GroupChatMessage) -> V1GroupChatMessage) {
        messages = messages.map { if (it.id == id) new(it) else it }
    }

    /**
     * D-481: [message] is about to go. That is saved first, or an app restart would send it a second time; false when
     * the phone can't save it. Need assistance goes all the same.
     */
    internal fun sending(message: V1GroupChatMessage): Boolean {
        replace(message.id) { it.held(V1GroupHold.SENDING) }
        if (save() || message.id !in savedToGo || V1GroupQueue.urgent(message.text)) return true
        replace(message.id) { message.held(checkNotNull(message.hold), (message.retry ?: V1GroupRetry()).later(nowMillis())) }
        return false
    }

    /** I-601: texts in a row without a clear answer, when the last one was, and whether the device answered anything since. */
    private var unclear = 0
    private var unclearAt = 0L
    private var answered = false

    /** The device answered a question other than a send. */
    internal fun answered() { answered = true }

    /**
     * I-601: after [V1GroupQueue.UNCONFIRMED_LIMIT] texts in a row without a clear answer the next one waits until the
     * device answers something, and a while longer each time: a device can answer every question and still confirm no
     * text. A new connection doesn't shorten that; a text it takes ends it. Need assistance never waits.
     */
    internal val paused: Boolean get() {
        if (unclear < V1GroupQueue.UNCONFIRMED_LIMIT) return false
        val since = nowMillis() - unclearAt
        val wait = V1GroupRetry.WAITS_MS[(unclear - V1GroupQueue.UNCONFIRMED_LIMIT).coerceAtMost(V1GroupRetry.WAITS_MS.lastIndex)]
        return !answered || since in 0 until wait
    }

    private fun sendingNow() = messages.firstOrNull { it.hold == V1GroupHold.SENDING }

    /** The device took the text that was sent. */
    internal fun taken(delivery: CompanionGroupDelivery) {
        val message = sendingNow() ?: return
        if (message.traced > 0) trace.tell { groupAccepted(message.traced, message.groupId, delivery.number) }
        val now = nowMillis()
        unclear = 0
        replace(message.id) { it.taken(delivery, now) }
        save()
    }

    /** It never left this phone, so it goes a little later. */
    internal fun notWritten() {
        val message = sendingNow() ?: return
        val retry = (message.retry ?: V1GroupRetry()).later(nowMillis())
        replace(message.id) { it.held(retry.hold, retry) }
        save()
    }

    /** The device surely did not take it. [forGood]: trying again by itself would not help. */
    internal fun refusedByDevice(forGood: Boolean = false) {
        val message = sendingNow() ?: return
        val retry = (message.retry ?: V1GroupRetry()).refused(nowMillis())
        replace(message.id) { it.held(if (forGood) V1GroupHold.STOPPED else retry.hold, retry) }
        save()
    }

    /** No clear answer: it may be with the device, so it is never sent again by itself. */
    internal fun unconfirmed() {
        val message = sendingNow() ?: return
        if (message.traced > 0) trace.tell { groupNotSent(message.traced) }
        replace(message.id) { it.held(V1GroupHold.UNCONFIRMED) }
        unclear++
        unclearAt = nowMillis()
        answered = false
        save()
    }

    /** A new connection: a text the last device state refused is offered again at once. */
    private fun retryNow() {
        messages = messages.map { m -> m.retry?.takeIf { V1GroupQueue.goes(m) }
            ?.let { m.held(checkNotNull(m.hold), it.copy(refusedAtMillis = null)) } ?: m }
    }

    /** D-481: what the person did with a text still on this phone. False when its turn came meanwhile. */
    internal fun act(action: V1GroupQueueAction): Boolean {
        val message = messages.firstOrNull { it.id == action.id && it.groupId == action.groupId } ?: return false
        when (action) {
            is V1GroupQueueAction.Edit -> {
                if (message.groupId in left || !V1GroupQueue.mayChange(message) ||
                    V1GroupChatRules.refusal(action.text) != null ||
                    V1GroupQueue.secondCall(message.id, action.text, messages.filter { it.groupId == message.groupId })) return false
                // I-601: one that was not sent for a day is queued again, in its place.
                replace(message.id) {
                    it.edited(action.text).let { new -> if (it.hold == V1GroupHold.STOPPED) new.held(V1GroupHold.QUEUED, null) else new }
                }
            }
            is V1GroupQueueAction.Delete -> {
                if (!V1GroupQueue.mayChange(message)) return false
                if (message.traced > 0) trace.tell { groupNotSent(message.traced) }
                messages = messages.filter { it.id != message.id }
            }
            is V1GroupQueueAction.SendAgain -> {
                if (message.groupId in left ||
                    !V1GroupQueue.mayGoAgain(message, messages.filter { it.groupId == message.groupId })) return false
                // It keeps its place, so it goes before the texts written after it.
                replace(message.id) { it.sentAgain() }
                // The person asked for it, so it doesn't wait for the pause.
                unclear = minOf(unclear, V1GroupQueue.UNCONFIRMED_LIMIT - 1)
            }
        }
        save()
        return true
    }

    fun delivery(delivery: CompanionGroupDelivery?, groupId: ULong, number: UInt) {
        messages = messages.map { m ->
            if (m.incoming || m.delivery == null || m.groupId != groupId || m.number != number) m
            // D-377 part 2: "missing" = the device no longer keeps the text (evicted): the rest did not get it.
            else if (delivery == null) checkNotNull(m.delivery).let { d ->
                m.with(d.copy(failed = maxOf(d.failed, d.total - d.delivered)), final = true)
            }
            else m.with(delivery.copy(noPair = m.delivery?.noPair ?: delivery.noPair),
                final = delivery.delivered + delivery.failed >= delivery.total)
        }
        save()
    }

    /**
     * The sent text to ask the device about now. I-595: each text that nobody has yet is asked about in every turn, Need
     * assistance first, because its group's queue waits for the answer; the others take turns. Before, the oldest open
     * text was asked about for its whole watch, so one member out of reach held back the news about all later texts.
     */
    fun pendingDelivery(): V1GroupChatMessage? {
        val now = nowMillis()
        // D-377 part 2: past the watch, the text is waiting (the device keeps it), not given up; it is asked about
        // again, in turn, until the device says delivered, failed or missing.
        messages = messages.map {
            if (!it.incoming && !it.deliveryFinal && !it.waiting && it.delivery != null &&
                now - maxOf(it.atMillis, it.takenAtMillis) > V1GroupChatRules.DELIVERY_WATCH_MS) it.waiting() else it
        }
        save()
        val next = dueDelivery(now) ?: return null
        deliveryAskedAt[next.id] = now
        if (!V1GroupQueue.nobodyYet(next)) if (next.waiting) waitingAskedAt = now else sharedAskedAt = now
        return next
    }

    /** I-595: another sent text is to be asked about in this same turn. */
    internal fun deliveryDue() = dueDelivery(nowMillis()) != null

    private fun openDeliveries() = messages.filter { !it.incoming && !it.deliveryFinal && it.delivery != null }

    private fun dueDelivery(now: Long): V1GroupChatMessage? {
        fun over(at: Long?, wait: Long) = at == null || now < at || now - at >= wait
        fun wait(waiting: Boolean) =
            if (waiting) V1GroupChatRules.DELIVERY_RECHECK_MS else V1GroupChatRules.DELIVERY_ASK_MS
        val (nobody, reached) = openDeliveries().filter { over(deliveryAskedAt[it.id], wait(it.waiting)) }
            .partition(V1GroupQueue::nobodyYet)
        nobody.minWithOrNull(compareBy({ !V1GroupQueue.urgent(it.text) }, { deliveryAskedAt[it.id] ?: Long.MIN_VALUE }))
            ?.let { return it }
        // The ones somebody has: one of the waiting and one of the young at a time.
        val (waiting, young) = reached.partition { it.waiting }
        return longestUnasked(waiting).takeIf { over(waitingAskedAt, wait(true)) }
            ?: longestUnasked(young).takeIf { over(sharedAskedAt, wait(false)) }
    }

    private fun longestUnasked(texts: List<V1GroupChatMessage>) =
        texts.minByOrNull { deliveryAskedAt[it.id] ?: Long.MIN_VALUE }

    private fun add(message: V1GroupChatMessage) {
        messages = V1GroupQueue.newest(messages + message, V1GroupChatRules.HISTORY_LIMIT)
        if (!message.incoming) save()
    }
}

/**
 * Runs on the protected configuration owner and shares its one request at a time. D-481: the person's texts wait in the
 * store's queue. One the device surely did not take goes again by itself; one without a clear answer never does.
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
    /** D-481: the groups a queued text can go to now. */
    private val activeGroups: () -> List<ULong>,
) {
    private class Pending(val exchange: UInt, val operation: CompanionGroupOperation, val groupId: ULong = 0uL,
        val number: UInt = 0u)
    private var pending: Pending? = null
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
    /** I-331: a text of the person's can go now; the runtime sends it as soon as the lane is free. */
    val waiting get() = next() != null

    private fun next() = if (closed || !store.askable()) null else store.nextToSend(activeGroups())

    fun state() = V1GroupChatState(store.available, store.messages,
        notice = store.notice, noticeGroup = store.noticeGroup, notices = store.noticesByGroup, coming = store.coming,
        notKept = store.notKept, left = store.left, lines = store.lines, paused = store.paused)

    /** I-331: a group Send turned away says why in its chat, and the check is logged by name. */
    fun refuse(groupId: ULong, guard: V1GroupSendGuard, notice: String = guard.notice): Boolean {
        store.refuse(guard, groupId, notice)
        changed()
        return false
    }

    /**
     * D-481: the text joins its group's queue and goes at once when nothing holds it back. [laneFree] false: another
     * request holds the shared lane (I-331), and it goes when the lane is free.
     */
    fun sendText(groupId: ULong, text: String, laneFree: Boolean = true): Boolean {
        if (closed || !isCurrent()) return refuse(groupId, V1GroupSendGuard.LINK_CHANGED)
        if (store.available == false) return refuse(groupId, V1GroupSendGuard.UNAVAILABLE)
        V1GroupChatRules.refusal(text)?.let { return refuse(groupId, V1GroupSendGuard.INVALID_TEXT, it) }
        CompanionGroupConfigurationCodec.sendGroupText(groupId, text) ?: return refuse(groupId, V1GroupSendGuard.NOT_ENCODABLE)
        if (!store.callsAlready(groupId, text)) {
            if (!V1GroupQueue.of(store.messages.filter { it.groupId == groupId }).allows(text)) {
                return refuse(groupId, V1GroupSendGuard.QUEUE_FULL)
            }
            store.queue(groupId, text)
        }
        store.notify(groupId, null)
        changed()
        if (laneFree) sendWaiting()
        return true
    }

    /** Sends the text whose turn it is. False when none could go now. */
    fun sendWaiting(): Boolean {
        if (closed || busy || !isCurrent()) return false
        val next = next() ?: return false
        val payload = CompanionGroupConfigurationCodec.sendGroupText(next.groupId, next.text) ?: return false
        if (!store.sending(next)) return false
        changed()
        val written = request(Pending(0u, CompanionGroupOperation.SEND_GROUP_TEXT, next.groupId), payload)
        if (!written) {
            store.notWritten()
            changed()
        }
        return written
    }

    /**
     * One question to the board: the person's waiting text first, then a delivery still under way or the next text, in
     * turn (I-590).
     */
    fun poll(): Boolean {
        if (busy || !isCurrent() || !store.askable()) return false
        if (waiting && sendWaiting()) return true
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
        if (request.operation != CompanionGroupOperation.SEND_GROUP_TEXT) store.answered()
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
            if (request.operation == CompanionGroupOperation.SEND_GROUP_TEXT) store.notWritten()
            changed()
            return true
        }
        store.available = true
        when (request.operation) {
            CompanionGroupOperation.SEND_GROUP_TEXT -> {
                val delivery = result.delivery
                when (result.status) {
                    CompanionGroupStatus.OK -> if (delivery != null && delivery.groupId == request.groupId) store.taken(delivery)
                        else store.unconfirmed()
                    // Surely not taken: no place or number for it (stale), or the group's member list is still missing.
                    // Firmware before OT-0732 never answers stale here; it says uncertain.
                    CompanionGroupStatus.STALE, CompanionGroupStatus.MISSING -> store.refusedByDevice()
                    CompanionGroupStatus.REFUSED -> store.refusedByDevice(forGood = true)
                    else -> store.unconfirmed()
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
                    // I-595: every text whose turn it is, each followed by a read (I-590).
                    if (store.deliveryDue()) more(true)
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

    /** What waits stays in the store's queue and goes with the next connection. */
    fun close() {
        closed = true
        if (pending?.operation == CompanionGroupOperation.SEND_GROUP_TEXT) store.unconfirmed()
        pending = null
    }

    private fun finish(request: Pending) {
        // It may have reached the board: never send it again by itself.
        if (request.operation == CompanionGroupOperation.SEND_GROUP_TEXT) store.unconfirmed()
        changed()
    }

    private fun request(template: Pending, payload: ByteArray): Boolean {
        val exchange = allocate() ?: return false
        val request = Pending(exchange, template.operation, template.groupId, template.number)
        pending = request
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) pending = null
        return written
    }
}
