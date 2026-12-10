package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import io.github.nbjelanovic.otprotocol.CompanionGroupOperation
import io.github.nbjelanovic.otprotocol.CompanionGroupResult
import io.github.nbjelanovic.otprotocol.CompanionGroupStatus
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus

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
) {
    internal val assistance: Boolean get() = incoming && text == V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)

    internal fun with(delivery: CompanionGroupDelivery, final: Boolean) = V1GroupChatMessage(
        id, groupId, incoming, senderTag, text, atMillis, number, delivery, final, missingBefore, conflict, pauseCleared,
    )

    internal fun pauseCleared() = V1GroupChatMessage(
        id, groupId, incoming, senderTag, text, atMillis, number, delivery, deliveryFinal, missingBefore, conflict, true,
    )

    override fun toString() = "V1GroupChatMessage(id=$id, incoming=$incoming, text=redacted)"
}

data class V1GroupChatState(
    /** Null until the device answered once; false when its software has no group messages. */
    val available: Boolean? = null,
    val messages: List<V1GroupChatMessage> = emptyList(),
    val sending: Boolean = false,
    val notice: String? = null,
    val noticeGroup: ULong? = null,
) {
    internal fun conversation(groupId: ULong) = messages.filter { it.groupId == groupId }
    /** D-276: whether sending to this group is paused. */
    internal fun pause(groupId: ULong) = V1GroupChatRules.pause(conversation(groupId))
    override fun toString() = "V1GroupChatState(available=$available, count=${messages.size}, sending=$sending)"
}

internal object V1GroupChatRules {
    const val HISTORY_LIMIT = 200
    /** Delivery is asked again while a sent text is younger than this. */
    const val DELIVERY_WATCH_MS = 90_000L

    fun refusal(text: String): String? = when {
        text.isBlank() -> "Enter a message before sending."
        text.any { it.isISOControl() && it != '\n' } -> "This message contains text MeshTrail can't read."
        text.encodeToByteArray().size > CompanionGroupConfigurationCodec.MAX_GROUP_TEXT_BYTES -> "Shorten your message before sending."
        else -> null
    }

    /** Space used as the device counts it, e.g. "42/80". */
    fun counter(text: String) = "${text.encodeToByteArray().size}/${CompanionGroupConfigurationCodec.MAX_GROUP_TEXT_BYTES}"

    fun tag(sender: ByteArray) = sender.joinToString("") { "%02x".format(it) }

    /** The member a sender tag belongs to, named as the Group tab names members. */
    fun senderName(tag: String, group: V1BoardGroupSummary?, thisPhoneAdministers: Boolean?): String {
        val member = group?.members?.firstOrNull { it.senderTag.isNotEmpty() && it.senderTag == tag }
            ?: return "Someone in the group"
        return groupMemberLine(member, thisPhoneAdministers)
    }

    /** What happened to a sent text, in plain words. */
    fun deliveryText(message: V1GroupChatMessage): String {
        val d = message.delivery ?: return "Sending"
        val noPair = if (d.noPair == 0) "" else " · ${d.noPair} " + (if (d.noPair == 1) "member" else "members") + " not connected yet"
        if (d.total == 0) return "Not sent: no member is connected with your device yet"
        val main = when {
            d.delivered == d.total -> if (d.total == 1) "Delivered" else "Delivered to all ${d.total}"
            d.failed == d.total -> "Not delivered"
            d.delivered + d.failed == d.total -> "Delivered to ${d.delivered} of ${d.total} · ${d.failed} not delivered"
            message.deliveryFinal && d.delivered == 0 -> "Delivery not confirmed"
            message.deliveryFinal -> "Delivered to ${d.delivered} of ${d.total} · not confirmed for the rest"
            d.delivered > 0 -> "Delivered to ${d.delivered} of ${d.total}, still sending"
            else -> "Sending to ${d.total}"
        }
        return main + noPair
    }

    /**
     * D-276: a group message counts as unanswered only when no member acknowledged it (one member away
     * must not pause the group); one that reached nobody connected never went on air and doesn't count.
     * Anything received from anyone in the group lifts the pause. [messages]: one group, oldest first.
     */
    fun pause(messages: List<V1GroupChatMessage>): V1SendPauseState {
        if (!V1SendPause.paused(messages.asReversed().asSequence().map(::outcome))) return V1SendPauseState()
        val newestSent = messages.lastOrNull { !it.incoming }
        val trying = newestSent != null && outcome(newestSent) == V1SendPause.Outcome.OPEN &&
            newestSent.delivery?.total != 0 && !V1SendPause.alwaysSent(newestSent.text)
        return V1SendPauseState(true, trying,
            messages.lastOrNull { !it.incoming && outcome(it) == V1SendPause.Outcome.UNANSWERED }?.text)
    }

    fun unanswered(message: V1GroupChatMessage) = outcome(message) == V1SendPause.Outcome.UNANSWERED

    private fun outcome(message: V1GroupChatMessage): V1SendPause.Outcome {
        if (message.incoming) return V1SendPause.Outcome.HEARD
        val d = message.delivery ?: return V1SendPause.Outcome.OPEN
        return when {
            d.total == 0 -> V1SendPause.Outcome.OPEN
            d.delivered > 0 -> V1SendPause.Outcome.ACKNOWLEDGED
            message.pauseCleared -> V1SendPause.Outcome.OPEN
            message.deliveryFinal || d.failed >= d.total -> V1SendPause.Outcome.UNANSWERED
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

/** Process memory: the conversation survives reconnects and the screen being rebuilt, not an app restart. */
class V1GroupChatStore internal constructor(private val nowMillis: () -> Long = System::currentTimeMillis) {
    var available: Boolean? = null
    var messages: List<V1GroupChatMessage> = emptyList()
        private set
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

    companion object {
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
        if (serial <= lastSerial) return null
        lastSerial = serial
        val message = V1GroupChatMessage(nextId++, groupId, true, sender, text, nowMillis(), number,
            missingBefore = missingBefore, conflict = conflict)
        add(message)
        return message
    }

    /** The board restarted (or this is the first answer): read its kept texts from the start. */
    fun restarted(boot: UInt) {
        catchingUp = this.boot == null
        this.boot = boot
        lastSerial = 0u
    }

    fun sent(groupId: ULong, text: String, delivery: CompanionGroupDelivery): V1GroupChatMessage {
        val message = V1GroupChatMessage(nextId++, groupId, false, "", text, nowMillis(), delivery.number,
            delivery, deliveryFinal = delivery.total == 0)
        add(message)
        return message
    }

    fun delivery(delivery: CompanionGroupDelivery?, groupId: ULong, number: UInt) {
        val before = messages
        messages = messages.map { m ->
            if (m.incoming || m.groupId != groupId || m.number != number) m
            else if (delivery == null) m.with(checkNotNull(m.delivery), final = true)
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
    }

    /** The oldest sent text whose counts may still change, if it is young enough to ask about. */
    fun pendingDelivery(): V1GroupChatMessage? {
        val now = nowMillis()
        return messages.firstOrNull { !it.incoming && !it.deliveryFinal && it.delivery != null }
            ?.also { if (now - it.atMillis > V1GroupChatRules.DELIVERY_WATCH_MS) delivery(null, it.groupId, it.number) }
            ?.takeIf { now - it.atMillis <= V1GroupChatRules.DELIVERY_WATCH_MS }
    }

    private fun add(message: V1GroupChatMessage) {
        messages = (messages + message).takeLast(V1GroupChatRules.HISTORY_LIMIT)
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
) {
    private class Pending(val exchange: UInt, val operation: CompanionGroupOperation, val groupId: ULong = 0uL,
        val number: UInt = 0u, val text: String = "")
    private var pending: Pending? = null
    /**
     * I-210: false until this connection's board has named its boot. A board restart always drops
     * the link, and "nothing newer" carries no boot, so asking "after the last serial" of the old
     * boot finds nothing on a restarted board that holds fewer texts. Each connection therefore
     * starts by reading from the start, and only trusts the kept serial once the boot matches.
     */
    private var bootConfirmed = false
    private var notice: String? = null
    private var noticeGroup: ULong? = null

    val busy get() = pending != null
    val pendingExchange get() = pending?.exchange
    val available get() = store.available

    fun state() = V1GroupChatState(store.available, store.messages,
        sending = pending?.operation == CompanionGroupOperation.SEND_GROUP_TEXT, notice = notice, noticeGroup = noticeGroup)

    fun sendText(groupId: ULong, text: String): Boolean {
        if (busy || !isCurrent() || store.available == false || V1GroupChatRules.refusal(text) != null) return false
        // D-276: while paused only Need assistance and one Try again (the newest unanswered text) go.
        val pause = V1GroupChatRules.pause(store.messages.filter { it.groupId == groupId })
        if (pause.paused && !V1SendPause.alwaysSent(text) && (pause.trying || text != pause.retryText)) return false
        val payload = CompanionGroupConfigurationCodec.sendGroupText(groupId, text) ?: return false
        notice = null
        noticeGroup = null
        return request(Pending(0u, CompanionGroupOperation.SEND_GROUP_TEXT, groupId, text = text), payload)
    }

    /** One question to the board: a delivery still under way first, then the next received text. */
    fun poll(): Boolean {
        if (busy || !isCurrent() || store.available == false) return false
        val waiting = store.pendingDelivery()
        if (waiting != null) {
            val payload = CompanionGroupConfigurationCodec.groupDelivery(waiting.groupId, waiting.number) ?: return false
            return request(Pending(0u, CompanionGroupOperation.GROUP_DELIVERY, waiting.groupId, waiting.number), payload)
        }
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
        if (result.status == CompanionGroupStatus.UNAVAILABLE) {
            store.available = false
            changed()
            return true
        }
        store.available = true
        when (request.operation) {
            CompanionGroupOperation.SEND_GROUP_TEXT -> {
                val delivery = result.delivery
                when {
                    result.status == CompanionGroupStatus.OK && delivery != null && delivery.groupId == request.groupId ->
                        store.sent(request.groupId, request.text, delivery)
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
                    more(true)
                    return true
                }
                if (result.status == CompanionGroupStatus.MISSING) store.catchingUp = false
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
        pending = null
    }

    private fun finish(request: Pending) {
        if (request.operation == CompanionGroupOperation.SEND_GROUP_TEXT) {
            // It may have reached the board: never send it again by itself.
            setNotice(request.groupId, "Your device didn't confirm this message. Check the conversation before sending it again.")
        }
        changed()
    }

    private fun setNotice(groupId: ULong, text: String) {
        notice = text
        noticeGroup = groupId
    }

    private fun request(template: Pending, payload: ByteArray): Boolean {
        val exchange = allocate() ?: return false
        val request = Pending(exchange, template.operation, template.groupId, template.number, template.text)
        pending = request
        if (template.operation == CompanionGroupOperation.SEND_GROUP_TEXT) changed()
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            if (template.operation == CompanionGroupOperation.SEND_GROUP_TEXT) {
                setNotice(template.groupId, "Couldn't send. Your message is still in the box.")
                changed()
            }
        }
        return written
    }
}
