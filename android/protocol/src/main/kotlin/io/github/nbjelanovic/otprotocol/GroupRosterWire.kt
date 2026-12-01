package io.github.nbjelanovic.otprotocol

import java.nio.ByteBuffer
import java.nio.CharBuffer
import java.nio.charset.CharacterCodingException
import java.nio.charset.CodingErrorAction
import java.util.Collections

class GroupDigest(bytes: ByteArray) {
    private val value = copyGroupBytes(bytes, 32)

    fun bytes(): ByteArray = value.copyOf()
    override fun equals(other: Any?) = other is GroupDigest && value.contentEquals(other.value)
    override fun hashCode() = value.contentHashCode()
    override fun toString() = "GroupDigest(redacted)"
}

enum class GroupLocationRule(val wireValue: Int) { OFF(0), PREFERRED(1), REQUIRED(2) }
enum class GroupRosterRole(val wireValue: Int) { ADMIN(1), MEMBER(2) }

class GroupRosterMember(
    val role: GroupRosterRole,
    val addedIn: UInt,
    publicKey: ByteArray,
    val alias: String,
) {
    private val key = copyGroupBytes(publicKey, 32)

    fun publicKey(): ByteArray = key.copyOf()
    override fun equals(other: Any?) = other is GroupRosterMember &&
        role == other.role && addedIn == other.addedIn && alias == other.alias && key.contentEquals(other.key)

    override fun hashCode(): Int {
        var result = role.hashCode()
        result = 31 * result + addedIn.hashCode()
        result = 31 * result + key.contentHashCode()
        return 31 * result + alias.hashCode()
    }

    override fun toString() = "GroupRosterMember(role=$role, addedIn=$addedIn, fields=redacted)"
}

/**
 * Structural signed-roster bytes. The board supplies signature verification and fingerprint derivation.
 * [label] is the group's name (format 2, I-158; empty when none). [format] 1 is a roster written
 * before names existed: no name and member names of at most 16 bytes.
 */
class GroupRoster(
    val groupId: ULong,
    val version: UInt,
    val previous: GroupDigest,
    val locationRule: GroupLocationRule,
    members: List<GroupRosterMember>,
    signature: ByteArray,
    val label: String = "",
    val format: Int = GroupRosterWire.FORMAT_VERSION,
    /** I-158 / D-231: the administrator's "group ended" roster (the last version). */
    val ended: Boolean = false,
) {
    val members: List<GroupRosterMember> = Collections.unmodifiableList(members.toList())
    private val signatureBytes = copyGroupBytes(signature, 64)

    fun signature(): ByteArray = signatureBytes.copyOf()
    override fun equals(other: Any?) = other is GroupRoster && groupId == other.groupId &&
        version == other.version && previous == other.previous && locationRule == other.locationRule &&
        members == other.members && signatureBytes.contentEquals(other.signatureBytes) &&
        label == other.label && format == other.format && ended == other.ended

    override fun hashCode(): Int {
        var result = groupId.hashCode()
        result = 31 * result + version.hashCode()
        result = 31 * result + previous.hashCode()
        result = 31 * result + locationRule.hashCode()
        result = 31 * result + members.hashCode()
        result = 31 * result + label.hashCode()
        result = 31 * result + format
        result = 31 * result + ended.hashCode()
        return 31 * result + signatureBytes.contentHashCode()
    }

    override fun toString() = "GroupRoster(version=" + version + ", members=" + members.size + ", fields=redacted)"
}

private fun copyGroupBytes(bytes: ByteArray, size: Int): ByteArray {
    require(bytes.size == size) { "Expected $size bytes" }
    return bytes.copyOf()
}

/**
 * The exact structural counterpart of firmware/components/identity/src/group_roster.cpp.
 * The parser establishes the signed format. The board supplies signature and trust evidence.
 */
object GroupRosterWire {
    const val MAX_MEMBERS = 6
    const val FORMAT_VERSION = 2
    const val LEGACY_FORMAT_VERSION = 1
    const val MAX_ALIAS_UTF8_BYTES = 32
    const val LEGACY_MAX_ALIAS_UTF8_BYTES = 16
    /** The group's name: at most 47 bytes, the same limit as an invitation label. */
    const val MAX_LABEL_UTF8_BYTES = 47
    const val MAX_ROSTER_BYTES = 584
    const val LEGACY_MAX_ROSTER_BYTES = 439
    private const val ROSTER_HEADER_BYTES = 51
    private const val EXTENSION_BYTES = 2
    private const val ENDED_FLAG = 1
    private const val MEMBER_FIXED_BYTES = 38
    private const val SIGNATURE_BYTES = 64
    private val rosterMagic = byteArrayOf(0x4f, 0x54, 0x47, 0x52)

    fun encode(roster: GroupRoster): ByteArray? {
        val aliases = validatedAliases(roster) ?: return null
        val label = validatedLabel(roster) ?: return null
        val extension = if (roster.format == LEGACY_FORMAT_VERSION) 0 else EXTENSION_BYTES + label.size
        val size = ROSTER_HEADER_BYTES + extension + SIGNATURE_BYTES + aliases.sumOf { MEMBER_FIXED_BYTES + it.size }
        val out = ByteArray(size)
        rosterMagic.copyInto(out)
        out[4] = roster.format.toByte()
        putUnsigned(out, 5, 8, roster.groupId)
        putUnsigned(out, 13, 4, roster.version.toULong())
        roster.previous.bytes().copyInto(out, 17)
        out[49] = roster.locationRule.wireValue.toByte()
        if (roster.format != LEGACY_FORMAT_VERSION) {
            out[50] = if (roster.ended) ENDED_FLAG.toByte() else 0
            out[51] = label.size.toByte()
            label.copyInto(out, 52)
        }
        out[50 + extension] = roster.members.size.toByte()
        var cursor = ROSTER_HEADER_BYTES + extension
        roster.members.forEachIndexed { index, member ->
            out[cursor] = member.role.wireValue.toByte()
            putUnsigned(out, cursor + 1, 4, member.addedIn.toULong())
            member.publicKey().copyInto(out, cursor + 5)
            val alias = aliases[index]
            out[cursor + 37] = alias.size.toByte()
            alias.copyInto(out, cursor + MEMBER_FIXED_BYTES)
            cursor += MEMBER_FIXED_BYTES + alias.size
        }
        roster.signature().copyInto(out, cursor)
        return out
    }

    fun decode(encoded: ByteArray): GroupRoster? {
        if (encoded.size !in ROSTER_HEADER_BYTES + SIGNATURE_BYTES..MAX_ROSTER_BYTES) return null
        val bytes = encoded.copyOf()
        val format = unsignedByte(bytes[4])
        if (!rosterMagic.indices.all { bytes[it] == rosterMagic[it] } ||
            format != FORMAT_VERSION && format != LEGACY_FORMAT_VERSION ||
            format == LEGACY_FORMAT_VERSION && bytes.size > LEGACY_MAX_ROSTER_BYTES
        ) return null
        val rule = GroupLocationRule.entries.find { it.wireValue == unsignedByte(bytes[49]) } ?: return null
        val bodyEnd = bytes.size - SIGNATURE_BYTES
        var label = ""
        var ended = false
        var countAt = 50
        if (format != LEGACY_FORMAT_VERSION) {
            if (bodyEnd < 53 || (unsignedByte(bytes[50]) and ENDED_FLAG.inv()) != 0) return null
            ended = unsignedByte(bytes[50]) == ENDED_FLAG
            val labelLength = unsignedByte(bytes[51])
            if (labelLength > MAX_LABEL_UTF8_BYTES || bodyEnd - 52 < labelLength + 1) return null
            if (labelLength > 0) label = decodeUtf8(bytes.copyOfRange(52, 52 + labelLength)) ?: return null
            countAt = 52 + labelLength
        }
        val memberCount = unsignedByte(bytes[countAt])
        if (memberCount !in 1..MAX_MEMBERS) return null
        val aliasMaximum = if (format == LEGACY_FORMAT_VERSION) LEGACY_MAX_ALIAS_UTF8_BYTES else MAX_ALIAS_UTF8_BYTES
        var cursor = countAt + 1
        val members = ArrayList<GroupRosterMember>(memberCount)
        repeat(memberCount) {
            if (bodyEnd - cursor < MEMBER_FIXED_BYTES) return null
            val role = GroupRosterRole.entries.find { it.wireValue == unsignedByte(bytes[cursor]) } ?: return null
            val addedIn = getUnsigned(bytes, cursor + 1, 4).toUInt()
            val key = bytes.copyOfRange(cursor + 5, cursor + 37)
            val aliasLength = unsignedByte(bytes[cursor + 37])
            cursor += MEMBER_FIXED_BYTES
            if (aliasLength !in 1..aliasMaximum || bodyEnd - cursor < aliasLength) return null
            val alias = decodeUtf8(bytes.copyOfRange(cursor, cursor + aliasLength)) ?: return null
            members.add(GroupRosterMember(role, addedIn, key, alias))
            cursor += aliasLength
        }
        if (cursor != bodyEnd) return null
        val roster = GroupRoster(
            getUnsigned(bytes, 5, 8), getUnsigned(bytes, 13, 4).toUInt(),
            GroupDigest(bytes.copyOfRange(17, 49)), rule, members, bytes.copyOfRange(bodyEnd, bytes.size),
            label, format, ended,
        )
        return roster.takeIf { validatedAliases(it) != null && validatedLabel(it) != null }
    }

    /** The name's bytes (empty for none), or null when it breaks the display text rule. */
    private fun validatedLabel(roster: GroupRoster): ByteArray? {
        if (roster.label.isEmpty()) return ByteArray(0)
        if (roster.format == LEGACY_FORMAT_VERSION || roster.label.any { it.code < 0x20 || it.code in 0x7f..0x9f })
            return null
        return encodeUtf8(roster.label, MAX_LABEL_UTF8_BYTES)
    }

    private fun validatedAliases(roster: GroupRoster): List<ByteArray>? {
        if (roster.format != FORMAT_VERSION && roster.format != LEGACY_FORMAT_VERSION) return null
        val aliasMaximum =
            if (roster.format == LEGACY_FORMAT_VERSION) LEGACY_MAX_ALIAS_UTF8_BYTES else MAX_ALIAS_UTF8_BYTES
        if (roster.ended && (roster.format == LEGACY_FORMAT_VERSION || roster.version < 2u)) return null
        if (roster.groupId == 0uL || roster.version == 0u ||
            (roster.version == 1u) != roster.previous.bytes().all { it == 0.toByte() } ||
            roster.members.size !in 1..MAX_MEMBERS ||
            roster.version == 1u && roster.members.size != 1
        ) return null
        var previousAdded = 0u
        val aliases = ArrayList<ByteArray>(roster.members.size)
        roster.members.forEachIndexed { index, member ->
            val expectedRole = if (index == 0) GroupRosterRole.ADMIN else GroupRosterRole.MEMBER
            if (member.role != expectedRole || index == 0 && member.addedIn != 1u ||
                member.addedIn <= previousAdded || member.addedIn > roster.version
            ) return null
            previousAdded = member.addedIn
            val alias = encodeUtf8(member.alias, aliasMaximum) ?: return null
            if (member.alias.any { it.code < 0x20 || it.code in 0x7f..0x9f }) return null
            if (roster.members.take(index).any {
                    it.publicKey().contentEquals(member.publicKey()) || it.alias == member.alias
                }
            ) return null
            aliases.add(alias)
        }
        return aliases
    }

    private fun encodeUtf8(text: String, maximum: Int): ByteArray? {
        if (text.isEmpty() || text.length > maximum) return null
        return try {
            val buffer = Charsets.UTF_8.newEncoder()
                .onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT)
                .encode(CharBuffer.wrap(text))
            if (buffer.remaining() !in 1..maximum) null
            else ByteArray(buffer.remaining()).also { buffer.get(it) }
        } catch (_: CharacterCodingException) {
            null
        }
    }

    private fun decodeUtf8(bytes: ByteArray): String? = try {
        Charsets.UTF_8.newDecoder()
            .onMalformedInput(CodingErrorAction.REPORT)
            .onUnmappableCharacter(CodingErrorAction.REPORT)
            .decode(ByteBuffer.wrap(bytes)).toString()
    } catch (_: CharacterCodingException) {
        null
    }

    private fun unsignedByte(value: Byte) = value.toInt() and 255

    private fun getUnsigned(bytes: ByteArray, offset: Int, count: Int): ULong {
        var result = 0uL
        for (index in offset until offset + count) {
            result = (result shl 8) or unsignedByte(bytes[index]).toULong()
        }
        return result
    }

    private fun putUnsigned(out: ByteArray, offset: Int, count: Int, value: ULong) {
        var remaining = value
        for (index in offset + count - 1 downTo offset) {
            out[index] = remaining.toByte()
            remaining = remaining shr 8
        }
    }
}
