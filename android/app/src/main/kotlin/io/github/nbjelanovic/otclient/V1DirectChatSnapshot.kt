package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.nio.ByteBuffer

/** I-236: messages kept per chat outside a group across an app restart (the newest ones). */
internal const val DIRECT_SAVED_MESSAGES = 200
/** I-236: chats kept: the device's eight places and as many again that wait for the device to list them. */
internal const val DIRECT_SAVED_CHATS = 2 * CompanionDirectConfigurationCodec.CONVERSATIONS

/** D-423: name changes kept per chat (the newest ones). */
internal const val DIRECT_NAME_LINES = 20

/**
 * I-236: one chat outside a group as it is kept on the phone: its messages (sent ones with their delivery and
 * resend state, D-264), the other phone's ids already shown, the receipts its device has not taken yet, and the
 * place reached in the device's received texts. [peer] and [scope] are the chat's binding in hex.
 */
internal data class V1DirectSavedChat(
    val peer: String,
    val scope: String,
    val messages: List<V1DirectMessage>,
    val seen: List<UInt> = emptyList(),
    val collected: List<UInt> = emptyList(),
    val cursorGeneration: ULong = 0uL,
    val cursor: UInt = 0u,
    /** D-295: this phone asked its device to end or block the chat; its messages go when the device drops it. */
    val ended: Boolean = false,
    /** D-423: the other device's name changes. */
    val names: List<V1DirectNameLine> = emptyList(),
    /** I-617: the time of the newest received text the person has seen; 0: none. */
    val readAt: Long = 0L,
) {
    override fun toString() = "V1DirectSavedChat(messages=${messages.size}, redacted)"
}

internal data class V1DirectChatSnapshot(
    val nextMessageId: UInt = 0u,
    val chats: List<V1DirectSavedChat> = emptyList(),
) {
    override fun toString() = "V1DirectChatSnapshot(chats=${chats.size}, redacted)"
}

/** I-236 (#467 review): what reading the kept chats gave. */
internal sealed interface V1DirectChatLoad {
    /** The kept chats; an empty snapshot when there is no file yet. */
    data class Found(val snapshot: V1DirectChatSnapshot) : V1DirectChatLoad
    /** The file is there but can never be read: wrong version or size, failed authentication, its key gone. */
    data object Unreadable : V1DirectChatLoad
    /** Reading failed this time (a Keystore or storage error); the file itself may well be fine. */
    data object Failed : V1DirectChatLoad
}

/** I-236: where the chats outside a group are kept. */
internal interface V1DirectChatStorage {
    fun load(): V1DirectChatLoad
    fun save(snapshot: V1DirectChatSnapshot): Boolean
    /** Moves an unreadable file aside (one copy, replacing an older one), so a new save never writes over it. */
    fun keepAside(): Boolean
}

internal object V1DirectChatSnapshotCodec {
    private const val VERSION = 1
    /** D-423: with each chat's name changes; written only when there are any, so other files stay as they were. */
    private const val VERSION_NAMES = 2
    /** D-428: with messages only this phone has; written only when there are any. Has the name changes too. */
    private const val VERSION_QUEUE = 3
    /** I-617: with what the person has read; written only when something was. Has all of the above too. */
    private const val VERSION_READ = 4
    private const val NAME = V1ContactMemory.MAX_NAME_BYTES
    /** A binding's peer key and scope: 32 bytes each. */
    private const val ID = 32
    private const val TEXT = CompanionDirectConfigurationCodec.MAX_TEXT_BYTES
    private const val MESSAGE_BYTES = 4 + 1 + 1 + 8 + 8 + 4 + 2 + 8 + 1 + TEXT
    private const val CHAT_BYTES = 2 * ID + 1 + 8 + 4 + 2 + DIRECT_SAVED_MESSAGES * MESSAGE_BYTES +
        2 + DIRECT_SEEN_IDS * 4 + 1 + DIRECT_COLLECTED_WAITING * 4 +
        1 + DIRECT_NAME_LINES * (8 + 3 * (1 + NAME)) + 8
    const val MAX_BYTES = 1 + 4 + 1 + DIRECT_SAVED_CHATS * CHAT_BYTES
    private const val MAX_ATTEMPTS = 0xffff
    private const val OUTGOING = 1
    private const val GAVE_UP = 2
    private const val MISSED_ACK = 4
    private const val ON_PHONE = 8
    private val key = Regex("[0-9a-f]{${2 * ID}}")

    fun encode(snapshot: V1DirectChatSnapshot): ByteArray? {
        if (!valid(snapshot)) return null
        val read = snapshot.chats.any { it.readAt != 0L }
        val queued = read || snapshot.chats.any { chat -> chat.messages.any { it.onPhone } }
        val named = queued || snapshot.chats.any { it.names.isNotEmpty() }
        val buffer = ByteArrayOutputStream()
        DataOutputStream(buffer).use { out ->
            out.writeByte(if (read) VERSION_READ else if (queued) VERSION_QUEUE else if (named) VERSION_NAMES else VERSION)
            out.writeInt(snapshot.nextMessageId.toInt())
            out.writeByte(snapshot.chats.size)
            for (chat in snapshot.chats) {
                out.write(bytes(chat.peer))
                out.write(bytes(chat.scope))
                out.writeByte(if (chat.ended) 1 else 0)
                out.writeLong(chat.cursorGeneration.toLong())
                out.writeInt(chat.cursor.toInt())
                out.writeShort(chat.messages.size)
                for (m in chat.messages) {
                    out.writeInt(m.messageId.toInt())
                    out.writeByte((if (m.outgoing) OUTGOING else 0) or (if (m.gaveUp) GAVE_UP else 0) or
                        (if (m.missedAck) MISSED_ACK else 0) or (if (m.onPhone) ON_PHONE else 0))
                    out.writeByte(m.delivery?.wire ?: 0)
                    out.writeLong(m.atMillis)
                    out.writeLong(m.generation.toLong())
                    out.writeInt(m.senderId.toInt())
                    out.writeShort(m.attempts)
                    out.writeLong(m.nextAttemptMillis)
                    val text = m.text.toByteArray(Charsets.UTF_8)
                    out.writeByte(text.size)
                    out.write(text)
                }
                out.writeShort(chat.seen.size)
                for (id in chat.seen) out.writeInt(id.toInt())
                out.writeByte(chat.collected.size)
                for (id in chat.collected) out.writeInt(id.toInt())
                if (named) {
                    out.writeByte(chat.names.size)
                    for (line in chat.names) {
                        out.writeLong(line.atMillis)
                        for (name in listOf(line.old, line.new, line.lookalike.orEmpty())) {
                            val text = name.toByteArray(Charsets.UTF_8)
                            out.writeByte(text.size)
                            out.write(text)
                        }
                    }
                }
                if (read) out.writeLong(chat.readAt)
            }
        }
        return buffer.toByteArray()
    }

    fun decode(bytes: ByteArray): V1DirectChatSnapshot? {
        if (bytes.size !in 6..MAX_BYTES) return null
        return try {
            DataInputStream(ByteArrayInputStream(bytes)).use { input ->
                val version = input.readUnsignedByte()
                if (version !in VERSION..VERSION_READ) return null
                val known = OUTGOING or GAVE_UP or MISSED_ACK or (if (version >= VERSION_QUEUE) ON_PHONE else 0)
                val next = input.readInt().toUInt()
                val count = input.readUnsignedByte()
                if (count > DIRECT_SAVED_CHATS) return null
                val chats = List(count) {
                    val peer = hex(ByteArray(ID).also(input::readFully))
                    val scope = hex(ByteArray(ID).also(input::readFully))
                    val ended = when (input.readUnsignedByte()) { 0 -> false; 1 -> true; else -> return null }
                    val cursorGeneration = input.readLong().toULong()
                    val cursor = input.readInt().toUInt()
                    val messageCount = input.readUnsignedShort()
                    if (messageCount > DIRECT_SAVED_MESSAGES) return null
                    val messages = List(messageCount) {
                        val id = input.readInt().toUInt()
                        val flags = input.readUnsignedByte()
                        if (flags and known.inv() != 0) return null
                        val wire = input.readUnsignedByte()
                        val delivery = if (wire == 0) null
                            else CompanionDirectDelivery.entries.firstOrNull { it.wire == wire } ?: return null
                        val at = input.readLong()
                        val generation = input.readLong().toULong()
                        val sender = input.readInt().toUInt()
                        val attempts = input.readUnsignedShort()
                        val nextAttempt = input.readLong()
                        val size = input.readUnsignedByte()
                        if (size !in 1..TEXT) return null
                        val text = Charsets.UTF_8.newDecoder()
                            .decode(ByteBuffer.wrap(ByteArray(size).also(input::readFully))).toString()
                        V1DirectMessage(id, flags and OUTGOING != 0, text, delivery, at, generation, sender, attempts,
                            nextAttempt, flags and GAVE_UP != 0, flags and MISSED_ACK != 0,
                            onPhone = flags and ON_PHONE != 0)
                    }
                    val seenCount = input.readUnsignedShort()
                    if (seenCount > DIRECT_SEEN_IDS) return null
                    val seen = List(seenCount) { input.readInt().toUInt() }
                    val collectedCount = input.readUnsignedByte()
                    if (collectedCount > DIRECT_COLLECTED_WAITING) return null
                    val collected = List(collectedCount) { input.readInt().toUInt() }
                    val nameCount = if (version == VERSION) 0 else input.readUnsignedByte()
                    if (nameCount > DIRECT_NAME_LINES) return null
                    val names = List(nameCount) {
                        val at = input.readLong()
                        fun name() = Charsets.UTF_8.newDecoder()
                            .decode(ByteBuffer.wrap(ByteArray(input.readUnsignedByte()).also(input::readFully))).toString()
                        V1DirectNameLine(name(), name(), at, name().ifEmpty { null })
                    }
                    val readAt = if (version >= VERSION_READ) input.readLong() else 0L
                    V1DirectSavedChat(peer, scope, messages, seen, collected, cursorGeneration, cursor, ended, names, readAt)
                }
                V1DirectChatSnapshot(next, chats).takeIf { input.read() == -1 && valid(it) }
            }
        } catch (_: java.io.IOException) {
            null
        }
    }

    private fun valid(snapshot: V1DirectChatSnapshot): Boolean {
        if (snapshot.nextMessageId > TEXT_ID_MAX || snapshot.chats.size > DIRECT_SAVED_CHATS) return false
        if (snapshot.chats.distinctBy { it.peer to it.scope }.size != snapshot.chats.size) return false
        for (chat in snapshot.chats) {
            if (!key.matches(chat.peer) || !key.matches(chat.scope) || chat.peer.all { it == '0' } ||
                chat.scope.all { it == '0' } || chat.readAt < 0) return false
            if (chat.messages.size > DIRECT_SAVED_MESSAGES || chat.seen.size > DIRECT_SEEN_IDS ||
                chat.collected.size > DIRECT_COLLECTED_WAITING) return false
            if (chat.seen.distinct().size != chat.seen.size || chat.collected.distinct().size != chat.collected.size) return false
            if (chat.names.size > DIRECT_NAME_LINES || chat.names.any { line ->
                    line.atMillis < 0 || line.old.isEmpty() || line.new.isEmpty() || line.lookalike?.isEmpty() == true ||
                        !listOfNotNull(line.old, line.new, line.lookalike).all(V1ContactMemory::nameFits) }) return false
            for (m in chat.messages) {
                // The text as the device gave it: 1 to 90 bytes that read back the same (no broken characters).
                val text = m.text.toByteArray(Charsets.UTF_8)
                if (m.messageId == 0u || m.atMillis < 0 || m.nextAttemptMillis < 0 || m.attempts !in 0..MAX_ATTEMPTS ||
                    text.size !in 1..TEXT || text.toString(Charsets.UTF_8) != m.text) return false
                // Only what is written comes back: the two timers of a running app are not kept.
                if (m.takenAtMillis != 0L || m.heldSinceMillis != 0L || m.wentAtMillis != 0L) return false
                // A received text has no delivery or resend state of its own.
                if (!m.outgoing && (m.delivery != null || m.gaveUp || m.missedAck || m.onPhone)) return false
            }
        }
        return true
    }

    private fun hex(bytes: ByteArray) = bytes.joinToString("") { "%02x".format(it) }
    internal fun bytes(hex: String) = ByteArray(hex.length / 2) { hex.substring(2 * it, 2 * it + 2).toInt(16).toByte() }
}
