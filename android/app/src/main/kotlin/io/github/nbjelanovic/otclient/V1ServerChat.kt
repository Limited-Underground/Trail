package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec
import io.github.nbjelanovic.otprotocol.CompanionCompatibilitySide
import io.github.nbjelanovic.otprotocol.CompanionFeature
import io.github.nbjelanovic.otprotocol.CompanionServerDirectBody
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCodec
import io.github.nbjelanovic.otprotocol.CompanionServerDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionServerDirectReason
import java.nio.ByteBuffer
import java.security.MessageDigest

/** D-426: private texts between this person and the server that runs their group. Off in every normal build. */
internal object V1ServerDirect {
    /**
     * What this app says about itself in the version check. A device takes the feature bit as "this app can show private
     * texts" and tells the server, so only a build with [BuildConfig.SERVER_DIRECT] says it.
     */
    val appSide: CompanionCompatibilitySide = side(BuildConfig.SERVER_DIRECT)

    fun side(serverDirect: Boolean): CompanionCompatibilitySide = CompanionCompatibilityCodec.APP.let {
        if (serverDirect) it.copy(features = it.features or CompanionFeature.SERVER_DIRECT.mask) else it
    }
}

/** What the person does in a chat with a group's server. */
sealed interface V1ServerChatAction {
    val groupId: ULong

    /** [replaces] is the text that did not arrive, when this one is sent instead of it. */
    data class Send(override val groupId: ULong, val text: String, val replaces: Long? = null) : V1ServerChatAction {
        override fun toString() = "Send(text=redacted)"
    }
    data class Turn(override val groupId: ULong, val on: Boolean) : V1ServerChatAction
    data class Opened(override val groupId: ULong) : V1ServerChatAction
    data class Seen(override val groupId: ULong, val id: Long) : V1ServerChatAction
    data class Delete(override val groupId: ULong) : V1ServerChatAction
}

/** The chats with group servers, for the screens. */
data class V1ServerChatState(
    val chats: List<V1ServerChat> = emptyList(),
    /** The groups whose chat the device has described on this connection. */
    val known: Set<ULong> = emptySet(),
    val notKept: Boolean = false,
) {
    /** A server that takes no private texts has no chat in the list, unless there is something to read or turn on. */
    val shown: List<V1ServerChat> get() = chats.filter { it.messages.isNotEmpty() || it.live && (it.on || it.off) }
}

enum class V1ServerTextState(val wire: Int) {
    /** Handed to the device, or about to be; not known yet whether it took the text. */
    SENDING(0),
    /** The device did not take it. */
    NOT_SENT(1),
    /** The device holds it until the server's device has it (up to 24 hours). */
    WAITING(2),
    /** The server's device has it. Not a sign that anyone read it. */
    DELIVERED(3),
    /** Not confirmed, for [V1ServerMessage.reason]; it may have arrived. */
    FAILED(4),
    /** Nobody can say any more what became of it. */
    UNKNOWN(5),
}

/** One private text. [tag] names the membership it belongs to: with another tag the numbers start again. */
data class V1ServerMessage(
    val id: Long,
    val tag: UInt,
    val incoming: Boolean,
    val text: String,
    val atMillis: Long,
    /** 0 while the device has not given a sent text its number. */
    val number: UInt,
    val state: V1ServerTextState = V1ServerTextState.DELIVERED,
    val reason: CompanionServerDirectReason = CompanionServerDirectReason.NONE,
    /** That many texts just before this received one never arrived. */
    val skipped: Int = 0,
) {
    override fun toString() = "V1ServerMessage(id=$id, incoming=$incoming, state=$state, text=redacted)"
}

/** The one chat with a group's server, as the device last described it, with its texts. */
data class V1ServerChat(
    val groupId: ULong,
    val tag: UInt,
    /** A server runs the group and this device is in it. False: the texts stay readable, nothing more goes. */
    val live: Boolean = false,
    val on: Boolean = false,
    val turnedOff: Boolean = false,
    val canSend: Boolean = false,
    val waiting: Int = 0,
    val lastSent: UInt = 0u,
    /** The person's own choice: false keeps private texts off, true is "on again" until the device has it. */
    val wanted: Boolean? = null,
    /** The newest received text the person has seen. */
    val seenId: Long = 0L,
    val messages: List<V1ServerMessage> = emptyList(),
) {
    val sending: Boolean get() = messages.any { it.state == V1ServerTextState.SENDING }
    val unread: List<V1ServerMessage> get() = messages.filter { it.incoming && it.id > seenId }
    /** What the switch shows. */
    val off: Boolean get() = wanted?.not() ?: turnedOff
    /** The device does not have the person's choice yet. */
    val turnDue: Boolean get() = live && wanted != null && wanted == turnedOff
    /** A text can go now. One at a time, so that a lost answer can be cleared up; at most four wait on the device. */
    val sendable: Boolean get() = live && canSend && !off && !sending && waiting < CompanionServerDirectCodec.MAX_WAITING
    override fun toString() = "V1ServerChat(live=$live, on=$on, off=$off, waiting=$waiting, count=${messages.size})"
}

/** The last text kept on this phone: the device may delete up to [serial], which counts only with its [boot]. */
data class V1ServerReadPosition(val boot: UInt, val serial: UInt)

/**
 * The chats with group servers, kept on the phone. The device deletes a received text once the next read names its
 * serial, so the phone's copy is then the only one: a text and its read position are written together, and a position is
 * never used before that write worked.
 */
class V1ServerChatStore internal constructor(private val nowMillis: () -> Long = System::currentTimeMillis) {
    var chats: List<V1ServerChat> = emptyList()
        private set
    var position: V1ServerReadPosition? = null
        private set
    /** The text [position] came with: after a restart the device may offer it again, also once its chat was deleted. */
    private var lastTaken: ByteArray? = null
    private var nextId = 1L
    private var storage: V1ServerChatStorage? = null
    private var opened = false
    private var saved: ByteArray? = null
    /** The phone could not keep the last change. */
    var notKept = false
        private set

    fun chat(groupId: ULong): V1ServerChat? = chats.firstOrNull { it.groupId == groupId }

    internal fun attach(storage: V1ServerChatStorage) {
        if (this.storage != null) return
        this.storage = storage
        open()
    }

    /** False while the kept file could not be read: nothing is read from the device or written over it until then. */
    fun open(): Boolean {
        if (opened) return true
        val target = storage ?: return true
        when (val result = runCatching { target.load() }.getOrDefault(V1ServerChatLoad.Failed)) {
            is V1ServerChatLoad.Found -> {
                chats = result.snapshot.chats
                position = result.snapshot.position
                lastTaken = result.snapshot.lastTaken
                nextId = result.snapshot.nextId
                saved = V1ServerChatSnapshotCodec.encode(result.snapshot)
            }
            V1ServerChatLoad.Unreadable -> if (!runCatching { target.keepAside() }.getOrDefault(false)) return false
            V1ServerChatLoad.Failed -> return false
        }
        opened = true
        return true
    }

    fun save(): Boolean = write().also { notKept = !it }

    private fun write(): Boolean {
        val target = storage ?: return true
        if (!open()) return false
        val snapshot = V1ServerChatSnapshot(nextId, position, lastTaken, chats)
        val bytes = V1ServerChatSnapshotCodec.encode(snapshot) ?: return false
        if (saved?.contentEquals(bytes) == true) return true
        return runCatching { target.save(snapshot) }.getOrDefault(false).also { if (it) saved = bytes }
    }

    private fun put(chat: V1ServerChat) {
        val kept = chat.copy(messages = chat.messages.takeLast(HISTORY_LIMIT))
        chats = if (chats.any { it.groupId == chat.groupId }) chats.map { if (it.groupId == chat.groupId) kept else it }
            else chats + kept
        while (chats.size > CHAT_LIMIT) {
            val others = chats.filter { it.groupId != chat.groupId }
            val oldest = others.filterNot { it.live }.ifEmpty { others }.minBy { it.messages.lastOrNull()?.id ?: 0L }
            chats = chats - oldest
        }
    }

    private fun edit(groupId: ULong, id: Long, change: (V1ServerMessage) -> V1ServerMessage) {
        val chat = chat(groupId) ?: return
        put(chat.copy(messages = chat.messages.map { if (it.id == id) change(it) else it }))
    }

    /** [message] is null for a text this phone has already. Without [kept] the same read has to be asked again. */
    class Received(val message: V1ServerMessage?, val kept: Boolean)

    fun received(text: CompanionServerDirectBody.Text): Received {
        if (!open()) return Received(null, false)
        val mark = mark(text)
        val chat = chat(text.groupId) ?: V1ServerChat(text.groupId, text.tag)
        // A restart gives texts out again. Same number with other words is another text: both are shown.
        val had = lastTaken?.contentEquals(mark) == true || chat.messages.any {
            it.incoming && it.tag == text.tag && it.number == text.number && it.text == text.text
        }
        val message = if (had) null else V1ServerMessage(nextId++, text.tag, true, text.text, nowMillis(), text.number,
            skipped = text.skipped)
        if (message != null) put(chat.copy(messages = chat.messages + message))
        val before = position
        val beforeTaken = lastTaken
        position = V1ServerReadPosition(text.boot, text.serial)
        lastTaken = mark
        val kept = save()
        if (!kept) {
            position = before
            lastTaken = beforeTaken
        }
        return Received(message, kept)
    }

    /** The device does not know the position it was given: the next read starts from its oldest text. */
    fun forgetPosition() {
        position = null
        save()
    }

    /**
     * What the device said about a group's chat. A send whose answer was lost is cleared up by the last number: gone up
     * under the same tag means that text was taken. [held] is a text that has not left the phone yet.
     */
    fun described(state: CompanionServerDirectBody.State, held: Long? = null) {
        if (!state.server) return ended(state.groupId, held)
        val chat = chat(state.groupId) ?: V1ServerChat(state.groupId, state.tag)
        put(chat.copy(
            tag = state.tag, live = true, on = state.on, turnedOff = state.turnedOff, canSend = state.canSend,
            waiting = state.waiting, lastSent = state.lastSent,
            wanted = chat.wanted.takeUnless { it == true && !state.turnedOff },
            messages = chat.messages.map { m ->
                when {
                    m.state != V1ServerTextState.SENDING || m.id == held -> m
                    m.tag != state.tag -> m.copy(state = V1ServerTextState.UNKNOWN)
                    state.lastSent > chat.lastSent -> m.copy(state = V1ServerTextState.WAITING, number = state.lastSent)
                    else -> m.copy(state = V1ServerTextState.NOT_SENT)
                }
            },
        ))
        save()
    }

    /** The device has no such chat now. The person's "off" stays: a device that lost its record starts as on. */
    fun ended(groupId: ULong, held: Long? = null) {
        val chat = chat(groupId) ?: return
        put(chat.copy(live = false, canSend = false, waiting = 0, messages = chat.messages.map {
            if (it.state == V1ServerTextState.SENDING && it.id != held) it.copy(state = V1ServerTextState.UNKNOWN) else it
        }))
        save()
    }

    /** This device is not in the group any more. A later join is a new membership, which starts as on. */
    fun left(groupId: ULong) {
        val chat = chat(groupId) ?: return
        put(chat.copy(wanted = null))
        ended(groupId)
    }

    fun writing(groupId: ULong, text: String): V1ServerMessage? {
        val chat = chat(groupId)?.takeIf { it.sendable } ?: return null
        val message = V1ServerMessage(nextId++, chat.tag, false, text, nowMillis(), 0u, V1ServerTextState.SENDING)
        put(chat.copy(messages = chat.messages + message))
        save()
        return message
    }

    fun sent(groupId: ULong, id: Long, number: UInt) {
        edit(groupId, id) { it.copy(state = V1ServerTextState.WAITING, number = number) }
        chat(groupId)?.let {
            put(it.copy(lastSent = number, waiting = (it.waiting + 1).coerceAtMost(CompanionServerDirectCodec.MAX_WAITING)))
        }
        save()
    }

    fun notSent(groupId: ULong, id: Long) {
        edit(groupId, id) { it.copy(state = V1ServerTextState.NOT_SENT) }
        save()
    }

    /** [answer] null: the device no longer knows that text. */
    fun delivery(groupId: ULong, tag: UInt, number: UInt, answer: CompanionServerDirectBody.Delivery?) {
        val chat = chat(groupId) ?: return
        val state = when (answer?.state) {
            null -> V1ServerTextState.UNKNOWN
            CompanionServerDirectDelivery.WAITING -> return
            CompanionServerDirectDelivery.DELIVERED -> V1ServerTextState.DELIVERED
            CompanionServerDirectDelivery.FAILED -> V1ServerTextState.FAILED
        }
        put(chat.copy(
            waiting = if (tag == chat.tag) (chat.waiting - 1).coerceAtLeast(0) else chat.waiting,
            messages = chat.messages.map {
                if (it.waits && it.tag == tag && it.number == number)
                    it.copy(state = state, reason = answer?.reason ?: CompanionServerDirectReason.NONE) else it
            },
        ))
        save()
    }

    /** The person turns private texts from this group's server off, or on again. */
    fun want(groupId: ULong, on: Boolean) {
        val chat = chat(groupId)?.takeIf { it.live } ?: return
        put(chat.copy(wanted = if (on && !chat.turnedOff) null else on))
        save()
    }

    fun turned(groupId: ULong, on: Boolean) {
        val chat = chat(groupId) ?: return
        put(chat.copy(turnedOff = !on, canSend = chat.canSend && on, wanted = chat.wanted.takeUnless { it == true && on }))
        save()
    }

    fun seen(groupId: ULong, id: Long) {
        val chat = chat(groupId)?.takeIf { it.seenId < id } ?: return
        put(chat.copy(seenId = id))
        save()
    }

    /** A text that did not arrive, once the person has sent it again. */
    fun remove(groupId: ULong, id: Long) {
        val chat = chat(groupId) ?: return
        put(chat.copy(messages = chat.messages.filter { it.id != id }))
        save()
    }

    /** Only an ended chat: a live one would come back with the next answer. */
    fun delete(groupId: ULong): Boolean {
        val chat = chat(groupId)?.takeIf { !it.live } ?: return false
        chats = chats - chat
        save()
        return true
    }

    /** Every text whose fate the device may still know. */
    fun waitingTexts(chat: V1ServerChat): List<V1ServerMessage> = chat.messages.filter { it.waits }

    private val V1ServerMessage.waits get() = !incoming && state == V1ServerTextState.WAITING

    companion object {
        /** One store for the app process, as [V1GroupChatStore.process]. */
        val process: V1ServerChatStore by lazy { V1ServerChatStore() }

        /** Per chat. */
        const val HISTORY_LIMIT = 100
        const val CHAT_LIMIT = 16

        fun mark(text: CompanionServerDirectBody.Text): ByteArray = MessageDigest.getInstance("SHA-256").run {
            update(ByteBuffer.allocate(16).putLong(text.groupId.toLong()).putInt(text.tag.toInt()).putInt(text.number.toInt())
                .array())
            digest(text.text.encodeToByteArray())
        }
    }
}
