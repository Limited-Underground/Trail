package io.github.nbjelanovic.otclient

import android.content.Context
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.ThreadPoolExecutor
import java.util.concurrent.TimeUnit

/** OT-0664: a test build keeps hours of its log, not minutes; the whole log still goes in the support report. */
internal const val OPERATION_LOG_SEGMENT_BYTES = 2 * 1024 * 1024
internal const val OPERATION_LOG_ATTACHMENT_MAX_BYTES = 8 * 1024 * 1024

internal enum class V1TextEvent { SENT, ACCEPTED, DELIVERED, RECEIVED }

/** One for the app process: the service's owner comes and goes, the running numbers don't start again. */
private var processTrace: V1TextTracer? = null

@Synchronized
internal fun Context.openTextTrace(log: (String) -> Unit): V1TextTrace? = processTrace ?: run {
    val told = applicationContext.textEventListener()
    // Telling another app is a call out of this process: never on the thread the chats run on.
    val teller = ThreadPoolExecutor(1, 1, 30, TimeUnit.SECONDS, ArrayBlockingQueue(256)).apply { allowCoreThreadTimeOut(true) }
    V1TextTracer(log) { event, group, number, at ->
        if (told != null) teller.execute { runCatching { told(event, group, number, at) } }
    }.also { processTrace = it }
}

/**
 * Numbers the texts of this run of the app from 1 (one count for sent ones, one for received ones) and reports each
 * change with its time. A text sent before the app last started has no number and is left out.
 */
internal class V1TextTracer(
    private val log: (String) -> Unit,
    private val nowMillis: () -> Long = System::currentTimeMillis,
    private val event: (V1TextEvent, Boolean, Int, Long) -> Unit,
) : V1TextTrace {
    private class Tracked(val number: Int) {
        var state = ""
        var accepted = false
        var delivered = false
    }

    private var lastSent = 0
    private var lastReceived = 0
    private val direct = LinkedHashMap<UInt, Tracked>()
    private val group = LinkedHashMap<Pair<ULong, UInt>, Tracked>()

    override fun directSent(id: UInt) {
        direct[id] = Tracked(++lastSent)
        report(false, lastSent, "SENT", V1TextEvent.SENT)
    }

    override fun directNow(texts: Sequence<V1DirectMessage>) {
        if (direct.isEmpty()) return
        val now = texts.filter { it.outgoing && it.messageId in direct }.associateBy { it.messageId }
        val left = direct.iterator()
        while (left.hasNext()) {
            val (id, tracked) = left.next()
            val text = now[id]
            if (text == null) {
                changed(false, tracked, "REMOVED", accepted = false, delivered = false)
                left.remove()
                continue
            }
            val delivery = text.delivery ?: continue
            val delivered = delivery == CompanionDirectDelivery.DELIVERED || delivery == CompanionDirectDelivery.COLLECTED
            changed(false, tracked, if (text.gaveUp && !delivered) "GAVE_UP" else delivery.name,
                accepted = delivery == CompanionDirectDelivery.QUEUED, delivered = delivered)
            if (delivery == CompanionDirectDelivery.COLLECTED) left.remove()
        }
    }

    override fun groupSent(): Int = (++lastSent).also { report(true, it, "SENT", V1TextEvent.SENT) }

    override fun groupAccepted(sent: Int, groupId: ULong, number: UInt) {
        group[groupId to number] = Tracked(sent)
    }

    override fun groupNotSent(sent: Int) = report(true, sent, "NOT_SENT", null)

    override fun groupNow(texts: List<V1GroupChatMessage>) {
        if (group.isEmpty()) return
        val now = texts.filter { !it.incoming }.associateBy { it.groupId to it.number }
        val left = group.iterator()
        while (left.hasNext()) {
            val (key, tracked) = left.next()
            val text = now[key]
            val delivery = text?.delivery
            if (text == null || delivery == null) {
                changed(true, tracked, "REMOVED", accepted = false, delivered = false)
                left.remove()
                continue
            }
            val state = if (text.deliveryFinal) "FINAL" else if (text.waiting) "WAITING" else "QUEUED"
            changed(true, tracked, "$state delivered=${delivery.delivered} failed=${delivery.failed} " +
                "total=${delivery.total} no_pair=${delivery.noPair}", accepted = true,
                // Delivered: every member has it, those the device could not send to included.
                delivered = delivery.total > 0 && delivery.noPair == 0 && delivery.delivered >= delivery.total)
            if (tracked.delivered) left.remove()
        }
    }

    override fun received(group: Boolean) = report(group, ++lastReceived, "RECEIVED", V1TextEvent.RECEIVED)

    private fun changed(group: Boolean, tracked: Tracked, state: String, accepted: Boolean, delivered: Boolean) {
        if (tracked.state == state) return
        tracked.state = state
        val at = nowMillis()
        runCatching { log(row(group, tracked.number, state, at)) }
        if (accepted && !tracked.accepted) {
            tracked.accepted = true
            runCatching { event(V1TextEvent.ACCEPTED, group, tracked.number, at) }
        }
        if (delivered && !tracked.delivered) {
            tracked.delivered = true
            runCatching { event(V1TextEvent.DELIVERED, group, tracked.number, at) }
        }
    }

    private fun report(group: Boolean, number: Int, state: String, told: V1TextEvent?) {
        val at = nowMillis()
        runCatching { log(row(group, number, state, at)) }
        if (told != null) runCatching { event(told, group, number, at) }
    }

    private fun row(group: Boolean, number: Int, state: String, at: Long) =
        "${if (group) "GROUP" else "DIRECT"} n=$number utc_ms=$at $state"
}
