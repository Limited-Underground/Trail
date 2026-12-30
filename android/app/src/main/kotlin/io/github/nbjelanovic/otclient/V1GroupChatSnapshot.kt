package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.nio.ByteBuffer

/**
 * I-504: the group conversations as they are kept on the phone: the messages, the id the next one gets (so a new text
 * is never below a read mark, I-209) and, per group, the newest message the person has seen.
 */
internal class V1GroupChatSnapshot(
    val nextId: Long = 1L,
    val messages: List<V1GroupChatMessage> = emptyList(),
    val seen: Map<ULong, Long> = emptyMap(),
    /** I-583: the groups among [messages] that the device is no longer in. */
    val left: Map<ULong, V1GroupLeft> = emptyMap(),
    /** I-583: per deleted chat (group, sender tag), the highest number it held. */
    val deleted: Map<Pair<ULong, String>, UInt> = emptyMap(),
    /** I-598: who joined and left the groups. */
    val lines: List<V1GroupChatLine> = emptyList(),
) {
    override fun toString() = "V1GroupChatSnapshot(messages=${messages.size}, redacted)"
}

/** The same three answers as [V1DirectChatLoad]. */
internal sealed interface V1GroupChatLoad {
    class Found(val snapshot: V1GroupChatSnapshot) : V1GroupChatLoad
    data object Unreadable : V1GroupChatLoad
    data object Failed : V1GroupChatLoad
}

internal interface V1GroupChatStorage {
    fun load(): V1GroupChatLoad
    fun save(snapshot: V1GroupChatSnapshot): Boolean
    /** Moves an unreadable file aside (one copy), so a new save never writes over it. */
    fun keepAside(): Boolean
}

internal object V1GroupChatSnapshotCodec {
    /** Without [V1GroupChatSnapshot.left] and [V1GroupChatSnapshot.deleted], which an app before I-583 can't read. */
    private const val PLAIN = 1
    private const val LEFT = 2
    /** D-481: also the texts still on this phone, which an app before I-564 can't read. */
    private const val HELD = 3
    /**
     * I-598: also who joined and left; the texts still on this phone may then be none. I-601: also which of them were
     * sent again; the lines may then be none.
     */
    private const val VERSION = 4
    private const val HELD_BYTES = 8 + 1 + 8
    private const val TAG = CompanionGroupConfigurationCodec.SENDER_TAG_BYTES
    private const val TEXT = CompanionGroupConfigurationCodec.MAX_GROUP_TEXT_BYTES
    private const val HEADER = 1 + 8 + 2 + 2
    private const val MESSAGE_BYTES = 8 + 8 + 1 + TAG + 8 + 4 + 4 + 4 * 4 + 1 + TEXT
    private const val SEEN_BYTES = 8 + 8
    /** Eight groups' worth of senders. */
    const val DELETED_LIMIT = 48
    private const val OLD_BYTES = 2 + 2 + V1GroupChatRules.HISTORY_LIMIT * (8 + 1) + DELETED_LIMIT * (8 + TAG + 4)
    /** I-598: over all groups; the oldest go first. */
    const val LINE_LIMIT = 100
    private const val LINE_NAME = 128
    private const val LINES_BYTES = 2 + LINE_LIMIT * (8 + 8 + 1 + TAG + 4 + 8 + 1 + LINE_NAME)
    /** At most one mark per kept message. */
    const val MAX_BYTES = HEADER + V1GroupChatRules.HISTORY_LIMIT * (MESSAGE_BYTES + SEEN_BYTES + HELD_BYTES) + OLD_BYTES + 2 + LINES_BYTES
    private const val INCOMING = 1
    private const val DELIVERY = 2
    private const val FINAL = 4
    private const val CONFLICT = 8
    // 16 was set by an app before I-564 and means nothing now.
    private const val WAITING = 32
    /** I-601: only in [VERSION]. */
    private const val AGAIN = 64
    private val tag = Regex("[0-9a-f]{${2 * TAG}}")

    /** A name the kept file can hold. */
    fun lineName(name: String) = name.toByteArray(Charsets.UTF_8).let {
        it.size in 1..LINE_NAME && it.toString(Charsets.UTF_8) == name && name.isNotBlank() }

    fun encode(snapshot: V1GroupChatSnapshot): ByteArray? {
        if (!valid(snapshot)) return null
        val buffer = ByteArrayOutputStream()
        DataOutputStream(buffer).use { out ->
            val plain = snapshot.left.isEmpty() && snapshot.deleted.isEmpty()
            val held = snapshot.messages.filter { it.hold != null }
            val lines = snapshot.lines
            val latest = lines.isNotEmpty() || held.any { it.again }
            out.writeByte(if (latest) VERSION else if (held.isNotEmpty()) HELD else if (plain) PLAIN else LEFT)
            out.writeLong(snapshot.nextId)
            out.writeShort(snapshot.messages.size)
            for (m in snapshot.messages) {
                out.writeLong(m.id)
                out.writeLong(m.groupId.toLong())
                out.writeByte((if (m.incoming) INCOMING else 0) or (if (m.delivery != null) DELIVERY else 0) or
                    (if (m.deliveryFinal) FINAL else 0) or (if (m.conflict) CONFLICT else 0) or
                    (if (m.waiting) WAITING else 0) or (if (m.again) AGAIN else 0))
                if (m.incoming) out.write(V1DirectChatSnapshotCodec.bytes(m.senderTag))
                out.writeLong(m.atMillis)
                out.writeInt(m.number.toInt())
                out.writeInt(m.missingBefore)
                m.delivery?.let { d ->
                    out.writeInt(d.total)
                    out.writeInt(d.noPair)
                    out.writeInt(d.delivered)
                    out.writeInt(d.failed)
                }
                val text = m.text.toByteArray(Charsets.UTF_8)
                out.writeByte(text.size)
                out.write(text)
            }
            out.writeShort(snapshot.seen.size)
            for ((group, id) in snapshot.seen) {
                out.writeLong(group.toLong())
                out.writeLong(id)
            }
            if (!plain || held.isNotEmpty() || latest) {
                out.writeShort(snapshot.left.size)
                for ((group, why) in snapshot.left) {
                    out.writeLong(group.toLong())
                    out.writeByte(why.ordinal)
                }
                out.writeShort(snapshot.deleted.size)
                for ((chat, number) in snapshot.deleted) {
                    out.writeLong(chat.first.toLong())
                    out.write(V1DirectChatSnapshotCodec.bytes(chat.second))
                    out.writeInt(number.toInt())
                }
            }
            if (held.isNotEmpty() || latest) {
                out.writeShort(held.size)
                for (m in held) {
                    out.writeLong(m.id)
                    out.writeByte(checkNotNull(m.hold).ordinal)
                    out.writeLong(m.retry?.waitedMs ?: -1L)
                }
            }
            if (latest) {
                out.writeShort(lines.size)
                for (line in lines) {
                    out.writeLong(line.id)
                    out.writeLong(line.groupId.toLong())
                    out.writeByte(line.kind.ordinal)
                    if (line.kind != V1GroupLineKind.YOU_JOINED) out.write(V1DirectChatSnapshotCodec.bytes(line.tag))
                    out.writeInt(line.version.toInt())
                    out.writeLong(line.atMillis)
                    val name = line.name.toByteArray(Charsets.UTF_8)
                    out.writeByte(name.size)
                    out.write(name)
                }
            }
        }
        return buffer.toByteArray()
    }

    fun decode(bytes: ByteArray): V1GroupChatSnapshot? {
        if (bytes.size !in HEADER..MAX_BYTES) return null
        return try {
            DataInputStream(ByteArrayInputStream(bytes)).use { input ->
                val version = input.readUnsignedByte()
                if (version !in PLAIN..VERSION) return null
                val next = input.readLong()
                val count = input.readUnsignedShort()
                if (count > V1GroupChatRules.HISTORY_LIMIT) return null
                val messages = List(count) {
                    val id = input.readLong()
                    val group = input.readLong().toULong()
                    val flags = input.readUnsignedByte()
                    if (flags >= (if (version == VERSION) 2 * AGAIN else AGAIN)) return null
                    val incoming = flags and INCOMING != 0
                    val sender = if (incoming) V1GroupChatRules.tag(ByteArray(TAG).also(input::readFully)) else ""
                    val at = input.readLong()
                    val number = input.readInt().toUInt()
                    val missing = input.readInt()
                    val delivery = if (flags and DELIVERY == 0) null
                        else CompanionGroupDelivery(group, number, total = input.readInt(), noPair = input.readInt(),
                            delivered = input.readInt(), failed = input.readInt())
                    val size = input.readUnsignedByte()
                    if (size !in 1..TEXT) return null
                    val text = Charsets.UTF_8.newDecoder()
                        .decode(ByteBuffer.wrap(ByteArray(size).also(input::readFully))).toString()
                    V1GroupChatMessage(id, group, incoming, sender, text, at, number, delivery, flags and FINAL != 0,
                        missing, flags and CONFLICT != 0, flags and WAITING != 0,
                        again = flags and AGAIN != 0)
                }
                val seenCount = input.readUnsignedShort()
                if (seenCount > V1GroupChatRules.HISTORY_LIMIT) return null
                val seen = LinkedHashMap<ULong, Long>()
                repeat(seenCount) {
                    if (seen.put(input.readLong().toULong(), input.readLong()) != null) return null
                }
                val left = LinkedHashMap<ULong, V1GroupLeft>()
                val deleted = LinkedHashMap<Pair<ULong, String>, UInt>()
                if (version >= LEFT) {
                    val leftCount = input.readUnsignedShort()
                    if (leftCount > V1GroupChatRules.HISTORY_LIMIT) return null
                    repeat(leftCount) {
                        val group = input.readLong().toULong()
                        val why = V1GroupLeft.entries.getOrNull(input.readUnsignedByte()) ?: return null
                        if (left.put(group, why) != null) return null
                    }
                    val deletedCount = input.readUnsignedShort()
                    if (deletedCount > DELETED_LIMIT) return null
                    repeat(deletedCount) {
                        val chat = input.readLong().toULong() to V1GroupChatRules.tag(ByteArray(TAG).also(input::readFully))
                        if (deleted.put(chat, input.readInt().toUInt()) != null) return null
                    }
                }
                val held = LinkedHashMap<Long, V1GroupChatMessage>()
                if (version >= HELD) {
                    val heldCount = input.readUnsignedShort()
                    if (heldCount !in (if (version == HELD) 1 else 0)..messages.size) return null
                    val byId = messages.associateBy { it.id }
                    repeat(heldCount) {
                        val message = byId[input.readLong()] ?: return null
                        val hold = V1GroupHold.entries.getOrNull(input.readUnsignedByte()) ?: return null
                        val waited = input.readLong()
                        if (waited < -1L || held.put(message.id, message.held(hold,
                                if (waited < 0) null else V1GroupRetry(waited))) != null) return null
                    }
                }
                val lines = if (version < VERSION) emptyList() else {
                    val lineCount = input.readUnsignedShort()
                    if (lineCount > LINE_LIMIT) return null
                    List(lineCount) {
                        val id = input.readLong()
                        val group = input.readLong().toULong()
                        val kind = V1GroupLineKind.entries.getOrNull(input.readUnsignedByte()) ?: return null
                        val who = if (kind == V1GroupLineKind.YOU_JOINED) ""
                            else V1GroupChatRules.tag(ByteArray(TAG).also(input::readFully))
                        val list = input.readInt().toUInt()
                        val at = input.readLong()
                        val name = ByteArray(input.readUnsignedByte()).also(input::readFully)
                        V1GroupChatLine(id, group, kind,
                            Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(name)).toString(), who, list, at)
                    }
                }
                V1GroupChatSnapshot(next, messages.map { held[it.id] ?: it }, seen, left, deleted, lines).takeIf { input.read() == -1 && valid(it) }
            }
        } catch (_: java.io.IOException) {
            null
        }
    }

    private fun valid(snapshot: V1GroupChatSnapshot): Boolean {
        if (snapshot.messages.size > V1GroupChatRules.HISTORY_LIMIT || snapshot.nextId < 1L) return false
        val groups = snapshot.messages.mapTo(HashSet()) { it.groupId }
        if (snapshot.seen.any { (group, id) -> group !in groups || id !in 1L until snapshot.nextId }) return false
        if (snapshot.left.keys.any { it !in groups }) return false
        if (snapshot.deleted.size > DELETED_LIMIT ||
            snapshot.deleted.any { (chat, number) -> chat.first == 0uL || !tag.matches(chat.second) || number == 0u }) return false
        var line = 0L
        for (l in snapshot.lines) {
            if (l.id <= line || l.id >= snapshot.nextId || l.groupId == 0uL || l.atMillis < 0) return false
            line = l.id
            val own = l.kind == V1GroupLineKind.YOU_JOINED
            if (if (own) l.tag.isNotEmpty() || l.name.isNotEmpty() else !tag.matches(l.tag)) return false
            if (l.name.isNotEmpty() && !lineName(l.name)) return false
        }
        if (snapshot.lines.size > LINE_LIMIT) return false
        var last = 0L
        for (m in snapshot.messages) {
            // Ids grow in the order the messages are listed, and the next one is past them all.
            if (m.id <= last || m.id >= snapshot.nextId || m.groupId == 0uL || m.atMillis < 0 || m.missingBefore < 0) {
                return false
            }
            last = m.id
            val text = m.text.toByteArray(Charsets.UTF_8)
            if (text.size !in 1..TEXT || text.toString(Charsets.UTF_8) != m.text) return false
            // A received text has its sender and no delivery of its own; a sent one the other way round.
            if (if (m.incoming) !tag.matches(m.senderTag) || m.delivery != null else m.senderTag.isNotEmpty()) return false
            // A text still on this phone is the person's own and the device has given it no number.
            if (m.again && m.hold == null) return false
            if (m.hold != null && (m.incoming || m.delivery != null || m.number != 0u)) return false
            m.delivery?.let { d ->
                if (d.groupId != m.groupId || d.number != m.number || d.total < 0 || d.noPair < 0 || d.delivered < 0 ||
                    d.failed < 0) return false
            }
        }
        return true
    }
}
