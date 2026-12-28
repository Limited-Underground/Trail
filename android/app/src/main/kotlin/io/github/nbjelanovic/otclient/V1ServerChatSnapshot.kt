package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionServerDirectCodec
import io.github.nbjelanovic.otprotocol.CompanionServerDirectReason
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream

/** D-426: the chats with group servers as they are kept on the phone, with the position the texts were read up to. */
internal class V1ServerChatSnapshot(
    val nextId: Long = 1L,
    val position: V1ServerReadPosition? = null,
    val lastTaken: ByteArray? = null,
    val chats: List<V1ServerChat> = emptyList(),
) {
    override fun toString() = "V1ServerChatSnapshot(chats=${chats.size}, redacted)"
}

/** The same three answers as [V1GroupChatLoad]. */
internal sealed interface V1ServerChatLoad {
    class Found(val snapshot: V1ServerChatSnapshot) : V1ServerChatLoad
    data object Unreadable : V1ServerChatLoad
    data object Failed : V1ServerChatLoad
}

internal interface V1ServerChatStorage {
    fun load(): V1ServerChatLoad
    fun save(snapshot: V1ServerChatSnapshot): Boolean
    /** Moves an unreadable file aside (one copy), so a new save never writes over it. */
    fun keepAside(): Boolean
}

internal object V1ServerChatSnapshotCodec {
    private const val VERSION = 1
    private const val MARK = 32
    private const val HEADER = 1 + 8 + 1 + 1
    private const val POSITION_BYTES = 4 + 4 + MARK
    private const val CHAT_BYTES = 8 + 4 + 1 + 1 + 1 + 4 + 8 + 1
    private const val MESSAGE_BYTES = 8 + 4 + 1 + 8 + 4 + 1 + 1 + 1 + 1 + CompanionServerDirectCodec.MAX_TEXT_BYTES
    const val MAX_BYTES = HEADER + POSITION_BYTES +
        V1ServerChatStore.CHAT_LIMIT * (CHAT_BYTES + V1ServerChatStore.HISTORY_LIMIT * MESSAGE_BYTES)
    private const val LIVE = 1
    private const val ON = 2
    private const val TURNED_OFF = 4
    private const val CAN_SEND = 8

    fun encode(snapshot: V1ServerChatSnapshot): ByteArray? {
        if (!valid(snapshot)) return null
        val buffer = ByteArrayOutputStream()
        DataOutputStream(buffer).use { out ->
            out.writeByte(VERSION)
            out.writeLong(snapshot.nextId)
            out.writeByte(if (snapshot.position == null) 0 else 1)
            snapshot.position?.let {
                out.writeInt(it.boot.toInt())
                out.writeInt(it.serial.toInt())
                out.write(checkNotNull(snapshot.lastTaken))
            }
            out.writeByte(snapshot.chats.size)
            for (chat in snapshot.chats) {
                out.writeLong(chat.groupId.toLong())
                out.writeInt(chat.tag.toInt())
                out.writeByte((if (chat.live) LIVE else 0) or (if (chat.on) ON else 0) or
                    (if (chat.turnedOff) TURNED_OFF else 0) or (if (chat.canSend) CAN_SEND else 0))
                out.writeByte(chat.waiting)
                out.writeByte(when (chat.wanted) { null -> 0; false -> 1; true -> 2 })
                out.writeInt(chat.lastSent.toInt())
                out.writeLong(chat.seenId)
                out.writeByte(chat.messages.size)
                for (m in chat.messages) {
                    out.writeLong(m.id)
                    out.writeInt(m.tag.toInt())
                    out.writeBoolean(m.incoming)
                    out.writeLong(m.atMillis)
                    out.writeInt(m.number.toInt())
                    out.writeByte(m.state.wire)
                    out.writeByte(m.reason.wire)
                    out.writeByte(m.skipped)
                    val text = m.text.encodeToByteArray()
                    out.writeByte(text.size)
                    out.write(text)
                }
            }
        }
        return buffer.toByteArray()
    }

    fun decode(bytes: ByteArray): V1ServerChatSnapshot? {
        if (bytes.size !in HEADER..MAX_BYTES) return null
        return try {
            DataInputStream(ByteArrayInputStream(bytes)).use { input ->
                if (input.readUnsignedByte() != VERSION) return null
                val next = input.readLong()
                val read = input.readBoolean()
                val position = if (read) V1ServerReadPosition(input.readInt().toUInt(), input.readInt().toUInt()) else null
                val mark = if (read) ByteArray(MARK).also(input::readFully) else null
                val chats = List(input.readUnsignedByte()) {
                    val group = input.readLong().toULong()
                    val tag = input.readInt().toUInt()
                    val flags = input.readUnsignedByte()
                    if (flags >= 2 * CAN_SEND) return null
                    val waiting = input.readUnsignedByte()
                    val wanted = when (input.readUnsignedByte()) { 0 -> null; 1 -> false; 2 -> true; else -> return null }
                    V1ServerChat(group, tag, flags and LIVE != 0, flags and ON != 0, flags and TURNED_OFF != 0,
                        flags and CAN_SEND != 0, waiting, wanted = wanted, lastSent = input.readInt().toUInt(),
                        seenId = input.readLong(), messages = List(input.readUnsignedByte()) { message(input) ?: return null })
                }
                V1ServerChatSnapshot(next, position, mark, chats).takeIf { input.read() == -1 && valid(it) }
            }
        } catch (_: java.io.IOException) {
            null
        }
    }

    private fun message(input: DataInputStream): V1ServerMessage? {
        val id = input.readLong()
        val tag = input.readInt().toUInt()
        val incoming = input.readBoolean()
        val at = input.readLong()
        val number = input.readInt().toUInt()
        val state = input.readUnsignedByte().let { wire -> V1ServerTextState.entries.firstOrNull { it.wire == wire } } ?: return null
        val reason = input.readUnsignedByte().let { wire -> CompanionServerDirectReason.entries.firstOrNull { it.wire == wire } }
            ?: return null
        val skipped = input.readUnsignedByte()
        val text = ByteArray(input.readUnsignedByte()).also(input::readFully).decodeToString(throwOnInvalidSequence = true)
        return V1ServerMessage(id, tag, incoming, text, at, number, state, reason, skipped)
    }

    private fun valid(snapshot: V1ServerChatSnapshot): Boolean {
        if (snapshot.nextId < 1L || snapshot.chats.size > V1ServerChatStore.CHAT_LIMIT) return false
        if (snapshot.position.let { it != null && (it.boot == 0u || it.serial == 0u) } ||
            snapshot.position != null && snapshot.lastTaken?.size != MARK) return false
        if (snapshot.chats.distinctBy { it.groupId }.size != snapshot.chats.size) return false
        return snapshot.chats.all { chat ->
            var last = 0L
            chat.groupId != 0uL && chat.tag != 0u && chat.waiting in 0..CompanionServerDirectCodec.MAX_WAITING &&
                chat.seenId in 0L until snapshot.nextId && chat.messages.size <= V1ServerChatStore.HISTORY_LIMIT &&
                chat.messages.all { m ->
                    val ordered = m.id > last && m.id < snapshot.nextId
                    last = m.id
                    ordered && m.tag != 0u && m.atMillis >= 0 && m.skipped in 0..255 &&
                        CompanionServerDirectCodec.textValid(m.text) &&
                        // A text has its number once the device took it, and a received one is always numbered.
                        (m.number != 0u || !m.incoming && m.state != V1ServerTextState.WAITING) &&
                        (!m.incoming || m.state == V1ServerTextState.DELIVERED)
                }
        }
    }
}
