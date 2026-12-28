package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionServerDirectBody
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCodec
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionServerDirectResult
import io.github.nbjelanovic.otprotocol.CompanionServerDirectStatus

/**
 * D-426: one connection's part of the chats with group servers. It shares the one request at a time of the protected
 * configuration owner. One reader serves all groups: the device hands out its texts in one row, so a text of a group the
 * phone does not show is still read, or it would hold up the others. A send is never repeated by itself.
 */
internal class BleServerChatSession(
    private val store: V1ServerChatStore,
    private val isCurrent: () -> Boolean,
    private val allocate: () -> UInt?,
    private val send: (UInt, ByteArray) -> Boolean,
    private val changed: () -> Unit,
    /** Both sides have the feature. Nothing at all is sent without it. */
    private val enabled: () -> Boolean,
    /** The groups this device is an active member of; null until the device has listed them on this connection. */
    private val groups: () -> List<ULong>?,
    private val onReceived: (ULong, V1ServerMessage) -> Unit = { _, _ -> },
    private val elapsedMillis: () -> Long = { System.nanoTime() / 1_000_000L },
) {
    private class Pending(val exchange: UInt, val command: CompanionServerDirectCommand, val messageId: Long)
    private class Held(val groupId: ULong, val message: V1ServerMessage)
    private var pending: Pending? = null
    /** A text the person sent that waits for the shared lane. */
    private var held: Held? = null
    private val stateDue = LinkedHashSet<ULong>()
    /** Groups the device has described on this connection; before that nothing is sent under a kept tag. */
    private val known = HashSet<ULong>()
    /** Groups whose state was asked for on this connection; one that joins later is asked about at the next turn. */
    private val asked = HashSet<ULong>()
    private var nextRound: Long? = null
    private val turnTried = HashSet<ULong>()
    private var readDue = false
    private var readToEnd = false
    private var deliveryDue = false
    private val askedAt = HashMap<Long, Long>()
    private val firstAskedAt = HashMap<Long, Long>()
    /** This is a gateway's own board: its texts belong to the server, and there is no such chat here. */
    private var gateway = false
    private var closed = false

    val busy get() = pending != null
    val pendingExchange get() = pending?.exchange
    private val active get() = !closed && !gateway && isCurrent() && enabled()

    /** The regular questions are worth asking. */
    val pollable: Boolean get() {
        val listed = groups()
        return active && listed != null &&
            (listed.isNotEmpty() || !readToEnd || store.chats.any { it.live || store.waitingTexts(it).isNotEmpty() })
    }

    /** Something can go as soon as the lane is free. */
    val waiting: Boolean get() = active && (held != null || groups() != null &&
        (readDue || deliveryDue || stateDue.isNotEmpty() || turnDue() != null))

    /** The chats this connection's device has described, so a text can go under their tags. */
    val described: Set<ULong> get() = if (active) known.toSet() else emptySet()

    fun ready(groupId: ULong): Boolean = active && groupId in known && store.chat(groupId)?.sendable == true

    /** False: it cannot go now, and nothing was kept of it. */
    fun sendText(groupId: ULong, text: String, laneFree: Boolean = true): Boolean {
        if (!ready(groupId) || held != null || !CompanionServerDirectCodec.textValid(text)) return false
        val message = store.writing(groupId, text) ?: return false
        held = Held(groupId, message)
        changed()
        if (laneFree && !busy) next()
        return true
    }

    fun turn(groupId: ULong, on: Boolean) {
        store.want(groupId, on)
        turnTried.remove(groupId)
        changed()
    }

    /** The chat was opened: read its state again. */
    fun refresh(groupId: ULong) { stateDue.add(groupId) }

    /** The regular questions fall due: new texts, texts still on their way and, once a minute, every chat's state. */
    fun tick() {
        val listed = groups()
        if (!active || listed == null) return
        readDue = true
        deliveryDue = true
        // A group this device is not in any more: its chat stays readable, and "off" belonged to that membership.
        store.chats.filter { it.groupId !in listed && (it.live || it.wanted != null) }.forEach {
            store.left(it.groupId)
            known.remove(it.groupId)
            changed()
        }
        val now = elapsedMillis()
        if (nextRound.let { it == null || now >= it }) {
            nextRound = now + STATE_ROUND_MS
            stateDue.addAll(listed)
            turnTried.clear()
        } else listed.filterTo(stateDue) { it !in asked }
        asked.clear()
        asked.addAll(listed)
    }

    /** One question; each is taken off the list before it goes, so a failed write is not tried in a loop. */
    fun next(): Boolean {
        if (busy || !active) return false
        held?.let { text ->
            held = null
            val command = CompanionServerDirectCommand.Send(text.groupId, text.message.tag, text.message.text)
            return request(command, text.message.id).also { written ->
                if (!written) {
                    store.notSent(text.groupId, text.message.id)
                    changed()
                }
            }
        }
        if (groups() == null) return false
        turnDue()?.let { chat ->
            turnTried.add(chat.groupId)
            return request(CompanionServerDirectCommand.Turn(chat.groupId, chat.wanted == true))
        }
        stateDue.firstOrNull()?.let {
            stateDue.remove(it)
            return request(CompanionServerDirectCommand.State(it))
        }
        if (deliveryDue) {
            deliveryDue = false
            openText()?.let { (chat, text) ->
                return request(CompanionServerDirectCommand.Delivery(chat.groupId, text.tag, text.number))
            }
        }
        if (readDue) {
            readDue = false
            // Without the kept file nothing says which texts this phone has already, or could keep a new one.
            if (!store.open()) return false
            val from = store.position
            return request(CompanionServerDirectCommand.Read(from?.boot ?: 0u, from?.serial ?: 0u))
        }
        return false
    }

    private fun turnDue(): V1ServerChat? =
        store.chats.firstOrNull { it.turnDue && it.groupId in known && it.groupId !in turnTried }

    /** The text asked about longest ago. One still waiting after the first while is asked about once a minute. */
    private fun openText(): Pair<V1ServerChat, V1ServerMessage>? {
        val now = elapsedMillis()
        val open = store.chats.flatMap { chat -> store.waitingTexts(chat).map { chat to it } }
        askedAt.keys.retainAll(open.mapTo(HashSet()) { it.second.id })
        firstAskedAt.keys.retainAll(askedAt.keys)
        val next = open.filter { (_, text) ->
            val first = firstAskedAt[text.id]
            first == null || now - first < V1GroupChatRules.DELIVERY_WATCH_MS || now - askedAt.getValue(text.id) >= STATE_ROUND_MS
        }.minByOrNull { (_, text) -> askedAt[text.id] ?: Long.MIN_VALUE } ?: return null
        askedAt[next.second.id] = now
        firstAskedAt.putIfAbsent(next.second.id, now)
        return next
    }

    fun receive(exchange: UInt, payload: ByteArray): Boolean {
        val request = pending ?: return false
        if (request.exchange != exchange || !isCurrent()) return false
        pending = null
        val result = CompanionServerDirectCodec.decodeResult(payload)
            ?.takeIf { CompanionServerDirectCodec.matches(request.command, it) }
        if (result == null) unanswered(request) else answered(request, result)
        changed()
        return true
    }

    private fun answered(request: Pending, result: CompanionServerDirectResult) {
        val status = result.status
        when (val command = request.command) {
            is CompanionServerDirectCommand.State -> when (status) {
                CompanionServerDirectStatus.OK -> {
                    store.described(result.body as CompanionServerDirectBody.State, held?.message?.id)
                    known.add(command.groupId)
                }
                CompanionServerDirectStatus.MISSING -> {
                    known.remove(command.groupId)
                    store.ended(command.groupId, held?.message?.id)
                }
                CompanionServerDirectStatus.REFUSED -> {
                    gateway = true
                    store.chats.filter { it.live }.forEach { store.ended(it.groupId) }
                }
                else -> soon()
            }
            is CompanionServerDirectCommand.Turn -> if (status == CompanionServerDirectStatus.OK) {
                store.turned(command.groupId, command.on)
                stateDue.add(command.groupId)
            } else soon()
            is CompanionServerDirectCommand.Send -> {
                when (status) {
                    CompanionServerDirectStatus.OK ->
                        return store.sent(command.groupId, request.messageId, (result.body as CompanionServerDirectBody.Sent).number)
                    // It may have been kept: the state's last number says so.
                    CompanionServerDirectStatus.UNCERTAIN -> Unit
                    else -> store.notSent(command.groupId, request.messageId)
                }
                stateDue.add(command.groupId)
            }
            is CompanionServerDirectCommand.Read -> when (status) {
                CompanionServerDirectStatus.OK -> {
                    val text = result.body as CompanionServerDirectBody.Text
                    val received = store.received(text)
                    // A text not kept yet is asked for again at the next turn; the device still has it.
                    readDue = received.kept
                    if (store.chat(text.groupId)?.let { it.live && it.tag == text.tag } != true &&
                        groups()?.contains(text.groupId) == true) stateDue.add(text.groupId)
                    received.message?.let { onReceived(text.groupId, it) }
                }
                CompanionServerDirectStatus.MISSING -> readToEnd = true
                CompanionServerDirectStatus.STALE -> if (store.position != null) {
                    store.forgetPosition()
                    readDue = true
                }
                else -> Unit
            }
            is CompanionServerDirectCommand.Delivery ->
                if (status == CompanionServerDirectStatus.OK || status == CompanionServerDirectStatus.MISSING)
                    store.delivery(command.groupId, command.tag, command.number,
                        result.body as CompanionServerDirectBody.Delivery?)
        }
    }

    /** The device was not ready: the states are read again well before the next round. */
    private fun soon() {
        nextRound = minOf(nextRound ?: Long.MAX_VALUE, elapsedMillis() + STATE_RETRY_MS)
    }

    /** A send without an answer may have been taken: only the state can tell, and until then it stays "sending". */
    private fun unanswered(request: Pending) {
        (request.command as? CompanionServerDirectCommand.Send)?.let { stateDue.add(it.groupId) }
        if (request.command is CompanionServerDirectCommand.State || request.command is CompanionServerDirectCommand.Turn) soon()
    }

    fun lost(exchange: UInt) {
        val request = pending ?: return
        if (request.exchange != exchange || !isCurrent()) return
        pending = null
        unanswered(request)
        changed()
    }

    /** A text that never left the phone is not sent. One that did is cleared up on the next connection. */
    fun dropWaiting() {
        held?.let { store.notSent(it.groupId, it.message.id) }
        held = null
    }

    fun close() {
        dropWaiting()
        closed = true
        pending = null
    }

    private fun request(command: CompanionServerDirectCommand, messageId: Long = 0L): Boolean {
        val payload = CompanionServerDirectCodec.encode(command) ?: return false
        val exchange = allocate() ?: return false
        val request = Pending(exchange, command, messageId)
        pending = request
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) pending = null
        return written
    }

    companion object {
        const val STATE_ROUND_MS = 60_000L
        const val STATE_RETRY_MS = 10_000L
    }
}
