package io.github.nbjelanovic.otprotocol

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest

enum class CompanionGroupOperation(val wire: Int) {
    DISCOVER(1), CREATE(2), STOP_TRUST(3), READ_ROSTER(4),
    /** F8 live Invite and Join. Invite issues a boot-scoped signed invite on the admin board. */
    INVITE(5), READ_INVITE(6), JOIN(7),
    /** F8 step 2e: the step this board's QR join is at. */
    JOIN_PROGRESS(8),
    /** I-158 / D-231: the admin board ends the group for everyone and keeps the "group ended" roster. */
    END_GROUP(9),
    /** F8 member messages: send a group text, read received texts, read a delivery. */
    SEND_GROUP_TEXT(10), READ_GROUP_MESSAGES(11), GROUP_DELIVERY(12),
    /** I-212: one member position the board received for a group, by index. */
    READ_GROUP_LOCATIONS(13),
    /**
     * I-159: each member's pair state. 14 was this person's one tap accepting a newer member (D-059); D-375 (firmware
     * #627) retired it: a member's device accepts an introduced pair by itself, and the app no longer sends it.
     */
    ACCEPT_MEMBER(14), GROUP_PAIRS(15),
    /**
     * I-199 / D-307: the board forgets a group gone from it (removed here, or this board removed by its admin) and
     * frees its place. Scope in (as Read Roster reported it), the same scope out.
     */
    FORGET_GROUP(16),
    /**
     * I-425 / D-337: a member board asks its group's administrator to take it off the roster (a signed leave over
     * the pair with the administrator). Scope in, the same scope out once the leave waits to go. The administrator's
     * new roster then reaches this board, which reports the group as removed.
     */
    LEAVE_GROUP(17),
    /**
     * D-377 part 3: for each other member of a group, how many of its texts this board still expects (missing and
     * not answered "gone"). Group in; the Group Pairs layout out, each entry's last byte the count (0 to 255). Asked
     * only of a device that reports [CompanionFeature.GROUP_COMING]: an older one refuses the write (ATT 0x08).
     */
    GROUP_COMING(18),
    /**
     * I-501: whether this board is the group's administrator. Group in; the same group and one byte out, 1 for yes and
     * 0 for no. Asked only of a device that reports [CompanionFeature.GROUP_ADMIN].
     */
    GROUP_ADMIN(19),
}

/** I-159: whether this board has a pair with another member of a group (Group Pairs). */
enum class CompanionGroupPairState(val wire: Int) {
    /** Not paired with this member (no longer listed). */
    NONE(0),
    /** Texts and positions reach this member. */
    CONNECTED(1),
    /**
     * Waiting for the other member's device to be in range. D-375 (firmware #627): a member's device accepts an
     * introduced pair by itself, so state 2 (once "waits for this person's tap") is no longer reported; an older
     * device's 2 is read as this.
     */
    WAITING(3),
    /** The two devices are setting up their pair. */
    CONNECTING(4),
    /** The device could not keep the pair's records; it tries again. */
    FAILED(5),
}

/** One other member of a group and its [state]. [member] is the first 8 bytes of its key. */
class CompanionGroupPair(member: ByteArray, val state: CompanionGroupPairState) {
    private val tag = member.copyOf()
    val member: ByteArray get() = tag.copyOf()
    override fun toString() = "CompanionGroupPair(state=$state, member=redacted)"
}

/** Group Pairs result (every other member, in roster order) and Accept Member result (one member). */
data class CompanionGroupPairs(val groupId: ULong, val members: List<CompanionGroupPair>)

/** D-377 part 3: one other member of a group and the [count] of its texts still coming. */
class CompanionGroupComingMember(member: ByteArray, val count: Int) {
    private val tag = member.copyOf()
    val member: ByteArray get() = tag.copyOf()
    override fun toString() = "CompanionGroupComingMember(count=$count, member=redacted)"
}

/** D-377 part 3: Group Coming result (every other member, in roster order). */
data class CompanionGroupComing(val groupId: ULong, val members: List<CompanionGroupComingMember>)

/**
 * One member position a board received (I-212 Read Group Locations): the [index]th of [count] in
 * [groupId]. [member] is the first 8 bytes of that member's key. Coordinates are 1e-4 degrees;
 * [ageSeconds] is the fix age when sent plus the time since the board received it. The text form
 * never shows the coordinates.
 */
class CompanionGroupLocation(
    val groupId: ULong,
    val index: Int,
    val count: Int,
    member: ByteArray,
    val stale: Boolean,
    val latitudeE4: Int,
    val longitudeE4: Int,
    val ageSeconds: Long,
) {
    private val tag = member.copyOf()
    val member: ByteArray get() = tag.copyOf()
    override fun toString() = "CompanionGroupLocation(index=$index, count=$count, stale=$stale, fields=redacted)"
}

/**
 * One received group text (F8 Read Group Messages). [boot] changes when the board restarts; serials
 * then start again. [sender] is the first 8 bytes of the sender's key, matched against the roster.
 */
class CompanionGroupMessage(
    val boot: UInt,
    val serial: UInt,
    val groupId: ULong,
    sender: ByteArray,
    val number: UInt,
    val conflict: Boolean,
    val missingBefore: Int,
    val text: String,
) {
    private val tag = sender.copyOf()
    val sender: ByteArray get() = tag.copyOf()
    override fun toString() = "CompanionGroupMessage(serial=$serial, number=$number, fields=redacted)"
}

/**
 * Send Group Text result and Group Delivery counts. [total] members with a pair were sent to;
 * [noPair] other members have no pair yet. Send results always report 0 delivered and 0 failed.
 */
data class CompanionGroupDelivery(
    val groupId: ULong,
    val number: UInt,
    val total: Int,
    val noPair: Int,
    val delivered: Int = 0,
    val failed: Int = 0,
)

/** The step a board's QR group join is at. The comparison values stay on the board's screen. */
enum class CompanionGroupJoinStep(val wire: Int) {
    NONE(0), WAITING(1), REVIEW_IDS(2), REVIEW_CODE(3), WAITING_PEER(4), SAVING(5),
    JOINED(6), CANCELLED(7), FAILED(8),
    /**
     * D-352 (version check B2a, firmware OT-0575): the join ended because the two boards are outside each other's
     * version window. Final, like FAILED. 9: this board is too old for the other one; 10: the other board is too old.
     */
    UPDATE_THIS_DEVICE(9), UPDATE_OTHER_DEVICE(10),
}

enum class CompanionGroupJoinSide(val wire: Int) { NONE(0), JOINER(1), ADMIN(2) }

data class CompanionGroupJoinProgress(
    val step: CompanionGroupJoinStep,
    val side: CompanionGroupJoinSide,
    val groupId: ULong,
)

/** One page of a signed group invite, or Invite's ID and total. */
class CompanionGroupInvitePage(
    inviteId: ByteArray?,
    val offset: Int,
    val totalBytes: Int,
    bytes: ByteArray,
) {
    private val id = inviteId?.copyOf()
    private val page = bytes.copyOf()
    val inviteId: ByteArray? get() = id?.copyOf()
    val bytes: ByteArray get() = page.copyOf()
    override fun toString() = "CompanionGroupInvitePage(offset=$offset, total=$totalBytes, bytes=redacted)"
}

/**
 * The fields of a signed group invite that a joiner reviews. The joiner's board verifies the
 * admin signature when it accepts the invite; this projection checks only the layout.
 */
class CompanionGroupInvite(
    adminKey: ByteArray,
    val groupId: ULong,
    val rosterVersion: UInt,
    val locationRule: Int,
    val label: String,
    inviteId: ByteArray,
) {
    private val admin = adminKey.copyOf()
    private val id = inviteId.copyOf()
    val adminKey: ByteArray get() = admin.copyOf()
    val inviteId: ByteArray get() = id.copyOf()
    override fun toString() = "CompanionGroupInvite(redacted)"
}

enum class CompanionGroupStatus(val wire: Int) {
    OK(0), UNAVAILABLE(1), REFUSED(2), STALE(3), UNCERTAIN(4), MISSING(5),
    /** I-199: Create or Join only. The board has no message records left for another group. */
    RECORDS_FULL(6),
}

enum class CompanionGroupRosterState(val wire: Int) {
    ACTIVE(1), DISTRUSTED(2),
    /** I-158 / D-231: the administrator ended the group. */
    ENDED(3),
}

/** The Heltec uses the administrator's raw Ed25519 public key as its fingerprint. */
class CompanionGroupScope(adminFingerprint: ByteArray, val groupId: ULong, rosterDigest: ByteArray) {
    private val admin = adminFingerprint.copyOf()
    private val digest = rosterDigest.copyOf()
    val adminFingerprint: ByteArray get() = admin.copyOf()
    val rosterDigest: ByteArray get() = digest.copyOf()

    internal fun valid() = groupId != 0uL && admin.size == 32 && digest.size == 32 &&
        admin.any { it != 0.toByte() } && digest.any { it != 0.toByte() }

    override fun equals(other: Any?) = other is CompanionGroupScope &&
        groupId == other.groupId && admin.contentEquals(other.admin) && digest.contentEquals(other.digest)

    override fun hashCode() = 31 * (31 * admin.contentHashCode() + groupId.hashCode()) + digest.contentHashCode()
    override fun toString() = "CompanionGroupScope(redacted)"
}

class CompanionGroupChunk(
    val slot: Int,
    val state: CompanionGroupRosterState,
    val offset: Int,
    val totalBytes: Int,
    bytes: ByteArray,
) {
    private val fragment = bytes.copyOf()
    val bytes: ByteArray get() = fragment.copyOf()
    override fun toString() = "CompanionGroupChunk(state=$state, bytes=redacted)"
}

data class CompanionGroupResult(
    val operation: CompanionGroupOperation,
    val status: CompanionGroupStatus,
    val scope: CompanionGroupScope? = null,
    val chunk: CompanionGroupChunk? = null,
    val invite: CompanionGroupInvitePage? = null,
    val progress: CompanionGroupJoinProgress? = null,
    val message: CompanionGroupMessage? = null,
    val delivery: CompanionGroupDelivery? = null,
    val location: CompanionGroupLocation? = null,
    val pairs: CompanionGroupPairs? = null,
    val coming: CompanionGroupComing? = null,
    val admin: CompanionGroupAdmin? = null,
)

/** I-501: whether the board that answered administers [groupId]. */
data class CompanionGroupAdmin(val groupId: ULong, val administrator: Boolean) {
    override fun toString() = "CompanionGroupAdmin(administrator=$administrator)"
}

class CompanionGroupRosterMember(
    val alias: String,
    val administrator: Boolean,
    fingerprint: ByteArray,
) {
    private val key = fingerprint.copyOf()
    val fingerprint: ByteArray get() = key.copyOf()
    override fun toString() = "CompanionGroupRosterMember(administrator=$administrator, fields=redacted)"
}

data class CompanionGroupRoster(
    val version: UInt,
    val locationRule: Int,
    val members: List<CompanionGroupRosterMember>,
    /** I-158: the group's name from the signed roster; empty for none (and for older rosters). */
    val name: String = "",
    /** I-158 / D-231: this is the administrator's "group ended" roster. */
    val ended: Boolean = false,
)

/** Mirrors the firmware OTGC payload carried in negotiated OTC0 minor 5. */
object CompanionGroupConfigurationCodec {
    const val REQUEST_KIND = 0x0b
    const val RESPONSE_KIND = 0x8f
    const val SLOT_COUNT = 4
    const val MAX_CHUNK_BYTES = 42
    const val MAX_ROSTER_BYTES = GroupRosterWire.MAX_ROSTER_BYTES

    private const val HEADER_BYTES = 8
    private const val SCOPE_BYTES = 72
    private const val READ_POSITION_BYTES = 4
    private const val READ_COMMAND_BYTES = HEADER_BYTES + READ_POSITION_BYTES
    private const val READ_SCOPE_OFFSET = READ_COMMAND_BYTES + 2
    private const val READ_RESULT_BYTES = READ_SCOPE_OFFSET + SCOPE_BYTES
    private val magic = "OTGC".encodeToByteArray()
    private val digestDomain = "OpenTrail group roster digest v1".encodeToByteArray()

    fun discover(): ByteArray = command(HEADER_BYTES, CompanionGroupOperation.DISCOVER)

    /** F8 step 2e: ask where the board's QR join is now. */
    fun joinProgress(): ByteArray = command(HEADER_BYTES, CompanionGroupOperation.JOIN_PROGRESS)

    private const val JOIN_PROGRESS_RESULT_BYTES = HEADER_BYTES + 4 + 8

    private fun decodeJoinProgress(status: CompanionGroupStatus, bytes: ByteArray): CompanionGroupResult? {
        if (status == CompanionGroupStatus.MISSING) return null
        if (status != CompanionGroupStatus.OK) {
            return CompanionGroupResult(CompanionGroupOperation.JOIN_PROGRESS, status).takeIf { bytes.size == HEADER_BYTES }
        }
        if (bytes.size != JOIN_PROGRESS_RESULT_BYTES || bytes[HEADER_BYTES + 2] != 0.toByte() ||
            bytes[HEADER_BYTES + 3] != 0.toByte()
        ) return null
        val step = CompanionGroupJoinStep.entries.firstOrNull { it.wire == u8(bytes[HEADER_BYTES]) } ?: return null
        val side = CompanionGroupJoinSide.entries.firstOrNull { it.wire == u8(bytes[HEADER_BYTES + 1]) } ?: return null
        val group = ByteBuffer.wrap(bytes, HEADER_BYTES + 4, 8).order(ByteOrder.LITTLE_ENDIAN).long.toULong()
        val none = step == CompanionGroupJoinStep.NONE
        if (none != (side == CompanionGroupJoinSide.NONE) || none != (group == 0UL)) return null
        return CompanionGroupResult(
            CompanionGroupOperation.JOIN_PROGRESS, status, progress = CompanionGroupJoinProgress(step, side, group),
        )
    }

    const val MAX_GROUP_TEXT_BYTES = 80
    const val SENDER_TAG_BYTES = 8
    private const val TEXT_COMMAND_FIXED = HEADER_BYTES + 8 + 1
    private const val READ_MESSAGES_COMMAND_BYTES = HEADER_BYTES + 4
    private const val DELIVERY_COMMAND_BYTES = HEADER_BYTES + 8 + 4
    private const val SEND_RESULT_BYTES = HEADER_BYTES + 8 + 4 + 2
    private const val DELIVERY_RESULT_BYTES = HEADER_BYTES + 8 + 4 + 4
    private const val MESSAGE_RESULT_FIXED = HEADER_BYTES + 4 + 4 + 8 + SENDER_TAG_BYTES + 4 + 3

    /** F8: send [text] (1 to 80 bytes of UTF-8) to [groupId]'s members with a pair. */
    fun sendGroupText(groupId: ULong, text: String): ByteArray? {
        val bytes = text.encodeToByteArray()
        if (groupId == 0uL || bytes.size !in 1..MAX_GROUP_TEXT_BYTES || bytes.decodeToString() != text) return null
        return command(TEXT_COMMAND_FIXED + bytes.size, CompanionGroupOperation.SEND_GROUP_TEXT).also {
            littleEndian(it).putLong(HEADER_BYTES, groupId.toLong())
            it[HEADER_BYTES + 8] = bytes.size.toByte()
            bytes.copyInto(it, TEXT_COMMAND_FIXED)
        }
    }

    /** F8: the oldest kept text after serial [after] (0 for the oldest kept). */
    fun readGroupMessages(after: UInt): ByteArray =
        command(READ_MESSAGES_COMMAND_BYTES, CompanionGroupOperation.READ_GROUP_MESSAGES).also {
            littleEndian(it).putInt(HEADER_BYTES, after.toInt())
        }

    const val MAX_LOCATION_PEERS = 5
    private const val LOCATIONS_COMMAND_BYTES = HEADER_BYTES + 8 + 1
    private const val LOCATION_RESULT_BYTES = HEADER_BYTES + 8 + 2 + SENDER_TAG_BYTES + 1 + 12

    /** I-212: the [index]th member position the board holds for [groupId] (0 to 4). */
    fun readGroupLocations(groupId: ULong, index: Int): ByteArray? {
        if (groupId == 0uL || index !in 0 until MAX_LOCATION_PEERS) return null
        return command(LOCATIONS_COMMAND_BYTES, CompanionGroupOperation.READ_GROUP_LOCATIONS).also {
            littleEndian(it).putLong(HEADER_BYTES, groupId.toLong())
            it[HEADER_BYTES + 8] = index.toByte()
        }
    }

    private fun decodeLocationResult(status: CompanionGroupStatus, bytes: ByteArray): CompanionGroupResult? {
        val operation = CompanionGroupOperation.READ_GROUP_LOCATIONS
        if (status != CompanionGroupStatus.OK) {
            return CompanionGroupResult(operation, status).takeIf { bytes.size == HEADER_BYTES }
        }
        if (bytes.size != LOCATION_RESULT_BYTES) return null
        val buffer = littleEndian(bytes)
        val group = buffer.getLong(HEADER_BYTES).toULong()
        val index = u8(bytes[HEADER_BYTES + 8])
        val count = u8(bytes[HEADER_BYTES + 9])
        val p = HEADER_BYTES + 10 + SENDER_TAG_BYTES
        val stale = u8(bytes[p])
        val latitude = buffer.getInt(p + 1)
        val longitude = buffer.getInt(p + 5)
        val age = buffer.getInt(p + 9).toUInt().toLong()
        if (group == 0uL || count !in 1..MAX_LOCATION_PEERS || index >= count || stale > 1 ||
            latitude !in -900_000..900_000 || longitude !in -1_800_000..1_800_000
        ) return null
        return CompanionGroupResult(operation, status, location = CompanionGroupLocation(
            groupId = group, index = index, count = count,
            member = bytes.copyOfRange(HEADER_BYTES + 10, HEADER_BYTES + 10 + SENDER_TAG_BYTES),
            stale = stale == 1, latitudeE4 = latitude, longitudeE4 = longitude, ageSeconds = age,
        ))
    }

    /** D-375: the pair state an older device reports for "waits for this person's tap"; read as waiting. */
    private const val RETIRED_NEEDS_YOUR_OK = 2
    private const val PAIRS_COMMAND_BYTES = HEADER_BYTES + 8
    private const val PAIRS_RESULT_FIXED = HEADER_BYTES + 8 + 1
    private const val PAIRS_ENTRY_BYTES = SENDER_TAG_BYTES + 1
    const val MAX_PAIR_MEMBERS = 5

    /** I-159: the pair state of every other member of [groupId]. */
    fun groupPairs(groupId: ULong): ByteArray? {
        if (groupId == 0uL) return null
        return command(PAIRS_COMMAND_BYTES, CompanionGroupOperation.GROUP_PAIRS).also {
            littleEndian(it).putLong(HEADER_BYTES, groupId.toLong())
        }
    }

    /** D-377 part 3: how many texts are still coming from each other member of [groupId]. */
    fun groupComing(groupId: ULong): ByteArray? {
        if (groupId == 0uL) return null
        return command(PAIRS_COMMAND_BYTES, CompanionGroupOperation.GROUP_COMING).also {
            littleEndian(it).putLong(HEADER_BYTES, groupId.toLong())
        }
    }

    /** I-501: whether this board is the administrator of [groupId]. */
    fun groupAdmin(groupId: ULong): ByteArray? {
        if (groupId == 0uL) return null
        return command(PAIRS_COMMAND_BYTES, CompanionGroupOperation.GROUP_ADMIN).also {
            littleEndian(it).putLong(HEADER_BYTES, groupId.toLong())
        }
    }

    private fun decodeAdminResult(status: CompanionGroupStatus, bytes: ByteArray): CompanionGroupResult? {
        val operation = CompanionGroupOperation.GROUP_ADMIN
        if (status != CompanionGroupStatus.OK) {
            return CompanionGroupResult(operation, status).takeIf { bytes.size == HEADER_BYTES }
        }
        if (bytes.size != PAIRS_COMMAND_BYTES + 1) return null
        val group = littleEndian(bytes).getLong(HEADER_BYTES).toULong()
        val administrator = when (u8(bytes[PAIRS_COMMAND_BYTES])) { 0 -> false; 1 -> true; else -> return null }
        if (group == 0uL) return null
        return CompanionGroupResult(operation, status, admin = CompanionGroupAdmin(group, administrator))
    }

    private fun decodePairsResult(
        operation: CompanionGroupOperation,
        status: CompanionGroupStatus,
        bytes: ByteArray,
    ): CompanionGroupResult? {
        if (status != CompanionGroupStatus.OK) {
            return CompanionGroupResult(operation, status).takeIf { bytes.size == HEADER_BYTES }
        }
        if (bytes.size < HEADER_BYTES + 8) return null
        val group = littleEndian(bytes).getLong(HEADER_BYTES).toULong()
        if (group == 0uL) return null
        if (bytes.size < PAIRS_RESULT_FIXED) return null
        val count = u8(bytes[HEADER_BYTES + 8])
        if (count > MAX_PAIR_MEMBERS || bytes.size != PAIRS_RESULT_FIXED + count * PAIRS_ENTRY_BYTES) return null
        if (operation == CompanionGroupOperation.GROUP_COMING) {
            val coming = (0 until count).map { i ->
                val at = PAIRS_RESULT_FIXED + i * PAIRS_ENTRY_BYTES
                val tag = bytes.copyOfRange(at, at + SENDER_TAG_BYTES)
                if (tag.all { it == 0.toByte() }) return null
                CompanionGroupComingMember(tag, u8(bytes[at + SENDER_TAG_BYTES]))
            }
            return CompanionGroupResult(operation, status, coming = CompanionGroupComing(group, coming))
        }
        val members = (0 until count).map { i ->
            val at = PAIRS_RESULT_FIXED + i * PAIRS_ENTRY_BYTES
            val tag = bytes.copyOfRange(at, at + SENDER_TAG_BYTES)
            val wire = u8(bytes[at + SENDER_TAG_BYTES]).let { if (it == RETIRED_NEEDS_YOUR_OK) CompanionGroupPairState.WAITING.wire else it }
            val state = CompanionGroupPairState.entries.firstOrNull { it.wire == wire }
            if (state == null || tag.all { it == 0.toByte() }) return null
            CompanionGroupPair(tag, state)
        }
        return CompanionGroupResult(operation, status, pairs = CompanionGroupPairs(group, members))
    }

    /** F8: the delivery counts of sent text [number] in [groupId]. */
    fun groupDelivery(groupId: ULong, number: UInt): ByteArray? {
        if (groupId == 0uL || number == 0u) return null
        return deliveryCommand(groupId, number)
    }

    /**
     * I-158 / D-231 (firmware OT-0584): how far an ended group's "group ended" roster went, asked on the administrator's
     * device. The same command with number 0; the answer's delivered members' boards took it on this boot.
     */
    fun groupEndProgress(groupId: ULong): ByteArray? {
        if (groupId == 0uL) return null
        return deliveryCommand(groupId, 0u)
    }

    private fun deliveryCommand(groupId: ULong, number: UInt): ByteArray {
        return command(DELIVERY_COMMAND_BYTES, CompanionGroupOperation.GROUP_DELIVERY).also {
            littleEndian(it).putLong(HEADER_BYTES, groupId.toLong())
            littleEndian(it).putInt(HEADER_BYTES + 8, number.toInt())
        }
    }

    private fun decodeMessageResult(
        operation: CompanionGroupOperation,
        status: CompanionGroupStatus,
        bytes: ByteArray,
    ): CompanionGroupResult? {
        if (status != CompanionGroupStatus.OK) {
            return CompanionGroupResult(operation, status).takeIf { bytes.size == HEADER_BYTES }
        }
        val buffer = littleEndian(bytes)
        if (operation == CompanionGroupOperation.READ_GROUP_MESSAGES) {
            if (bytes.size < MESSAGE_RESULT_FIXED + 1) return null
            val p = HEADER_BYTES + 20 + SENDER_TAG_BYTES
            val conflict = u8(bytes[p])
            val size = u8(bytes[p + 2])
            if (conflict > 1 || size !in 1..MAX_GROUP_TEXT_BYTES || bytes.size != MESSAGE_RESULT_FIXED + size) return null
            val raw = bytes.copyOfRange(MESSAGE_RESULT_FIXED, bytes.size)
            val text = raw.decodeToString()
            val serial = buffer.getInt(HEADER_BYTES + 4).toUInt()
            val group = buffer.getLong(HEADER_BYTES + 8).toULong()
            val number = buffer.getInt(HEADER_BYTES + 16 + SENDER_TAG_BYTES).toUInt()
            if (serial == 0u || group == 0uL || number == 0u || !text.encodeToByteArray().contentEquals(raw)) return null
            return CompanionGroupResult(operation, status, message = CompanionGroupMessage(
                boot = buffer.getInt(HEADER_BYTES).toUInt(),
                serial = serial,
                groupId = group,
                sender = bytes.copyOfRange(HEADER_BYTES + 16, HEADER_BYTES + 16 + SENDER_TAG_BYTES),
                number = number,
                conflict = conflict == 1,
                missingBefore = u8(bytes[p + 1]),
                text = text,
            ))
        }
        val send = operation == CompanionGroupOperation.SEND_GROUP_TEXT
        if (bytes.size != (if (send) SEND_RESULT_BYTES else DELIVERY_RESULT_BYTES)) return null
        val delivery = CompanionGroupDelivery(
            groupId = buffer.getLong(HEADER_BYTES).toULong(),
            number = buffer.getInt(HEADER_BYTES + 8).toUInt(),
            total = u8(bytes[HEADER_BYTES + 12]),
            noPair = u8(bytes[HEADER_BYTES + 13]),
            delivered = if (send) 0 else u8(bytes[HEADER_BYTES + 14]),
            failed = if (send) 0 else u8(bytes[HEADER_BYTES + 15]),
        )
        // I-158: number 0 on Group Delivery is an ended group's end progress, with nothing failed.
        val endProgress = !send && delivery.number == 0u
        if (delivery.groupId == 0uL || (send && delivery.number == 0u) || (endProgress && delivery.failed != 0) ||
            delivery.delivered + delivery.failed > delivery.total || delivery.total + delivery.noPair > 5
        ) return null
        return CompanionGroupResult(operation, status, delivery = delivery)
    }

    /**
     * Create a group. [name] (optional, I-158) is kept in the signed roster so every member's
     * device reads it; same rules as an invitation label. Without a name the command is the
     * original 9 bytes.
     */
    fun create(locationRule: Int, name: String? = null): ByteArray? {
        if (locationRule !in 0..2) return null
        val text = name?.encodeToByteArray() ?: ByteArray(0)
        if (name != null && !labelValid(name, text)) return null
        val size = if (text.isEmpty()) HEADER_BYTES + 1 else HEADER_BYTES + 2 + text.size
        return command(size, CompanionGroupOperation.CREATE).also {
            it[HEADER_BYTES] = locationRule.toByte()
            if (text.isNotEmpty()) {
                it[HEADER_BYTES + 1] = text.size.toByte()
                text.copyInto(it, HEADER_BYTES + 2)
            }
        }
    }

    /** I-158 / D-231: admin board only. The result carries the ended roster's scope (new digest). */
    fun endGroup(scope: CompanionGroupScope): ByteArray? {
        if (!scope.valid()) return null
        return command(HEADER_BYTES + SCOPE_BYTES, CompanionGroupOperation.END_GROUP).also {
            writeScope(it, HEADER_BYTES, scope)
        }
    }

    /** I-199 / D-307: forget a group gone from this board and free its place. */
    fun forgetGroup(scope: CompanionGroupScope): ByteArray? {
        if (!scope.valid()) return null
        return command(HEADER_BYTES + SCOPE_BYTES, CompanionGroupOperation.FORGET_GROUP).also {
            writeScope(it, HEADER_BYTES, scope)
        }
    }

    /** I-425 / D-337: member board only; the same scope bytes as Stop Trust. */
    fun leaveGroup(scope: CompanionGroupScope): ByteArray? {
        if (!scope.valid()) return null
        return command(HEADER_BYTES + SCOPE_BYTES, CompanionGroupOperation.LEAVE_GROUP).also {
            writeScope(it, HEADER_BYTES, scope)
        }
    }

    fun stopTrust(scope: CompanionGroupScope): ByteArray? {
        if (!scope.valid()) return null
        return command(HEADER_BYTES + SCOPE_BYTES, CompanionGroupOperation.STOP_TRUST).also {
            writeScope(it, HEADER_BYTES, scope)
        }
    }

    fun readRoster(
        slot: Int,
        offset: Int = 0,
        scope: CompanionGroupScope? = null,
        state: CompanionGroupRosterState? = null,
    ): ByteArray? {
        if (!positionValid(slot, offset)) return null
        if (offset == 0 && (scope != null || state != null)) return null
        if (offset != 0 && (scope?.valid() != true || state == null)) return null
        val size = if (offset == 0) READ_COMMAND_BYTES else READ_COMMAND_BYTES + SCOPE_BYTES
        return command(size, CompanionGroupOperation.READ_ROSTER).also {
            it[HEADER_BYTES] = slot.toByte()
            it[HEADER_BYTES + 1] = (state?.wire ?: 0).toByte()
            littleEndian(it).putShort(HEADER_BYTES + 2, offset.toShort())
            if (scope != null) writeScope(it, READ_COMMAND_BYTES, scope)
        }
    }

    const val INVITE_ID_BYTES = 16
    const val MIN_INVITE_BYTES = 167
    const val MAX_INVITE_BYTES = 287
    const val INVITE_PAGE_BYTES = 96
    const val MAX_INVITE_LABEL_BYTES = 47
    private const val INVITE_COMMAND_FIXED = HEADER_BYTES + SCOPE_BYTES + 1
    private const val READ_INVITE_COMMAND_BYTES = HEADER_BYTES + INVITE_ID_BYTES + 2
    private const val JOIN_FIXED = HEADER_BYTES + 4
    private const val INVITE_RESULT_BYTES = HEADER_BYTES + SCOPE_BYTES + INVITE_ID_BYTES + 2
    private const val READ_INVITE_RESULT_FIXED = HEADER_BYTES + INVITE_ID_BYTES + 4
    private const val JOIN_RESULT_FINAL_BYTES = JOIN_FIXED + SCOPE_BYTES + INVITE_ID_BYTES
    private val inviteMagic = "OTGQ".encodeToByteArray()

    /** Admin board: issue (or repeat) the live invite for [scope], shown to joiners as [label]. */
    fun invite(scope: CompanionGroupScope, label: String): ByteArray? {
        val text = label.encodeToByteArray()
        if (!scope.valid() || !labelValid(label, text)) return null
        return command(INVITE_COMMAND_FIXED + text.size, CompanionGroupOperation.INVITE).also {
            writeScope(it, HEADER_BYTES, scope)
            it[HEADER_BYTES + SCOPE_BYTES] = text.size.toByte()
            text.copyInto(it, INVITE_COMMAND_FIXED)
        }
    }

    fun readInvite(inviteId: ByteArray, offset: Int): ByteArray? {
        if (!idValid(inviteId) || offset !in 0 until MAX_INVITE_BYTES || offset % INVITE_PAGE_BYTES != 0) return null
        return command(READ_INVITE_COMMAND_BYTES, CompanionGroupOperation.READ_INVITE).also {
            inviteId.copyInto(it, HEADER_BYTES)
            littleEndian(it).putShort(HEADER_BYTES + INVITE_ID_BYTES, offset.toShort())
        }
    }

    /** Joiner board: one page of the scanned invite. Pages are sent in order from offset zero. */
    fun joinPage(invite: ByteArray, offset: Int): ByteArray? {
        val count = invitePage(offset, invite.size)
        if (count == 0) return null
        return command(JOIN_FIXED + count, CompanionGroupOperation.JOIN).also {
            littleEndian(it).putShort(HEADER_BYTES, offset.toShort())
            littleEndian(it).putShort(HEADER_BYTES + 2, invite.size.toShort())
            invite.copyInto(it, JOIN_FIXED, offset, offset + count)
        }
    }

    /** Layout check of a signed invite. The joiner's board verifies its signature. */
    fun decodeInvite(bytes: ByteArray): CompanionGroupInvite? {
        if (bytes.size !in MIN_INVITE_BYTES..MAX_INVITE_BYTES ||
            !inviteMagic.indices.all { bytes[it] == inviteMagic[it] } ||
            bytes[4] != 1.toByte() || bytes[5] != 1.toByte() || bytes[6] != 2.toByte() || bytes[7] != 0.toByte()
        ) return null
        val labelBytes = u8(bytes[102])
        val rule = u8(bytes[100])
        if (bytes.size != MIN_INVITE_BYTES + labelBytes || rule !in 0..2 || bytes[101] != 1.toByte()) return null
        val group = ByteBuffer.wrap(bytes).getLong(40).toULong()  // descriptor integers are big-endian
        val version = ByteBuffer.wrap(bytes).getInt(48).toUInt()
        val label = bytes.copyOfRange(103, 103 + labelBytes)
        val text = label.decodeToString()
        if (group == 0uL || version == 0u || !text.encodeToByteArray().contentEquals(label) ||
            !labelValid(text, label)
        ) return null
        val id = bytes.copyOfRange(84, 100)
        if (!idValid(id)) return null
        return CompanionGroupInvite(bytes.copyOfRange(8, 40), group, version, rule, text, id)
    }

    private fun labelValid(text: String, bytes: ByteArray) = bytes.size in 1..MAX_INVITE_LABEL_BYTES &&
        text.isNotEmpty() && text.first() != ' ' && text.last() != ' ' && text.codePointCount(0, text.length) <= 40 &&
        text.none { it.isISOControl() }

    private fun idValid(id: ByteArray) = id.size == INVITE_ID_BYTES && id.any { it != 0.toByte() }

    private fun invitePage(offset: Int, total: Int): Int =
        if (total !in MIN_INVITE_BYTES..MAX_INVITE_BYTES || offset !in 0 until total || offset % INVITE_PAGE_BYTES != 0) 0
        else minOf(INVITE_PAGE_BYTES, total - offset)

    private fun validInviteCommand(operation: CompanionGroupOperation, bytes: ByteArray): Boolean = when (operation) {
        CompanionGroupOperation.INVITE -> bytes.size >= INVITE_COMMAND_FIXED &&
            readScope(bytes, HEADER_BYTES) != null &&
            u8(bytes[HEADER_BYTES + SCOPE_BYTES]).let { size ->
                size in 1..MAX_INVITE_LABEL_BYTES && bytes.size == INVITE_COMMAND_FIXED + size
            }
        CompanionGroupOperation.READ_INVITE -> bytes.size == READ_INVITE_COMMAND_BYTES &&
            idValid(bytes.copyOfRange(HEADER_BYTES, HEADER_BYTES + INVITE_ID_BYTES)) &&
            u16(bytes, HEADER_BYTES + INVITE_ID_BYTES).let { it < MAX_INVITE_BYTES && it % INVITE_PAGE_BYTES == 0 }
        else -> bytes.size >= JOIN_FIXED &&
            invitePage(u16(bytes, HEADER_BYTES), u16(bytes, HEADER_BYTES + 2)).let { it != 0 && bytes.size == JOIN_FIXED + it }
    }

    private fun decodeInviteResult(
        operation: CompanionGroupOperation,
        status: CompanionGroupStatus,
        bytes: ByteArray,
    ): CompanionGroupResult? {
        if (status == CompanionGroupStatus.MISSING) return null
        if (status != CompanionGroupStatus.OK) {
            return CompanionGroupResult(operation, status).takeIf { bytes.size == HEADER_BYTES }
        }
        return when (operation) {
            CompanionGroupOperation.INVITE -> {
                if (bytes.size != INVITE_RESULT_BYTES) return null
                val scope = readScope(bytes, HEADER_BYTES) ?: return null
                val id = bytes.copyOfRange(HEADER_BYTES + SCOPE_BYTES, HEADER_BYTES + SCOPE_BYTES + INVITE_ID_BYTES)
                val total = u16(bytes, HEADER_BYTES + SCOPE_BYTES + INVITE_ID_BYTES)
                if (!idValid(id) || total !in MIN_INVITE_BYTES..MAX_INVITE_BYTES) return null
                CompanionGroupResult(operation, status, scope, invite = CompanionGroupInvitePage(id, 0, total, ByteArray(0)))
            }
            CompanionGroupOperation.READ_INVITE -> {
                if (bytes.size < READ_INVITE_RESULT_FIXED) return null
                val id = bytes.copyOfRange(HEADER_BYTES, HEADER_BYTES + INVITE_ID_BYTES)
                val offset = u16(bytes, HEADER_BYTES + INVITE_ID_BYTES)
                val total = u16(bytes, HEADER_BYTES + INVITE_ID_BYTES + 2)
                val count = invitePage(offset, total)
                if (!idValid(id) || count == 0 || bytes.size != READ_INVITE_RESULT_FIXED + count) return null
                CompanionGroupResult(operation, status, invite = CompanionGroupInvitePage(
                    id, offset, total, bytes.copyOfRange(READ_INVITE_RESULT_FIXED, bytes.size)))
            }
            else -> {
                if (bytes.size != JOIN_FIXED && bytes.size != JOIN_RESULT_FINAL_BYTES) return null
                val offset = u16(bytes, HEADER_BYTES)
                val total = u16(bytes, HEADER_BYTES + 2)
                val count = invitePage(offset, total)
                if (count == 0) return null
                val last = offset + count == total
                if (last != (bytes.size == JOIN_RESULT_FINAL_BYTES)) return null
                if (!last) return CompanionGroupResult(operation, status,
                    invite = CompanionGroupInvitePage(null, offset, total, ByteArray(0)))
                val scope = readScope(bytes, JOIN_FIXED) ?: return null
                val id = bytes.copyOfRange(JOIN_FIXED + SCOPE_BYTES, JOIN_RESULT_FINAL_BYTES)
                if (!idValid(id)) return null
                CompanionGroupResult(operation, status, scope, invite = CompanionGroupInvitePage(id, offset, total, ByteArray(0)))
            }
        }
    }

    internal fun validCommand(bytes: ByteArray): Boolean {
        val operation = operation(bytes) ?: return false
        if (bytes[6] != 0.toByte()) return false
        return when (operation) {
            CompanionGroupOperation.INVITE, CompanionGroupOperation.READ_INVITE, CompanionGroupOperation.JOIN ->
                validInviteCommand(operation, bytes)
            CompanionGroupOperation.DISCOVER, CompanionGroupOperation.JOIN_PROGRESS -> bytes.size == HEADER_BYTES
            CompanionGroupOperation.SEND_GROUP_TEXT ->
                bytes.size in TEXT_COMMAND_FIXED + 1..TEXT_COMMAND_FIXED + MAX_GROUP_TEXT_BYTES &&
                    littleEndian(bytes).getLong(HEADER_BYTES) != 0L &&
                    bytes.size == TEXT_COMMAND_FIXED + u8(bytes[HEADER_BYTES + 8])
            CompanionGroupOperation.READ_GROUP_MESSAGES -> bytes.size == READ_MESSAGES_COMMAND_BYTES
            CompanionGroupOperation.READ_GROUP_LOCATIONS -> bytes.size == LOCATIONS_COMMAND_BYTES &&
                littleEndian(bytes).getLong(HEADER_BYTES) != 0L && u8(bytes[HEADER_BYTES + 8]) < MAX_LOCATION_PEERS
            CompanionGroupOperation.GROUP_PAIRS, CompanionGroupOperation.GROUP_COMING,
            CompanionGroupOperation.GROUP_ADMIN -> bytes.size == PAIRS_COMMAND_BYTES &&
                littleEndian(bytes).getLong(HEADER_BYTES) != 0L
            // D-375: retired; never a valid command from this app.
            CompanionGroupOperation.ACCEPT_MEMBER -> false
            // I-158: number 0 asks for an ended group's end progress.
            CompanionGroupOperation.GROUP_DELIVERY -> bytes.size == DELIVERY_COMMAND_BYTES &&
                littleEndian(bytes).getLong(HEADER_BYTES) != 0L
            CompanionGroupOperation.CREATE -> bytes.size > HEADER_BYTES && u8(bytes[HEADER_BYTES]) in 0..2 && (bytes.size == HEADER_BYTES + 1 ||
                bytes.size > HEADER_BYTES + 2 && u8(bytes[HEADER_BYTES + 1]) in 1..MAX_INVITE_LABEL_BYTES &&
                bytes.size == HEADER_BYTES + 2 + u8(bytes[HEADER_BYTES + 1]))
            CompanionGroupOperation.STOP_TRUST, CompanionGroupOperation.END_GROUP, CompanionGroupOperation.FORGET_GROUP,
            CompanionGroupOperation.LEAVE_GROUP ->
                bytes.size == HEADER_BYTES + SCOPE_BYTES && readScope(bytes, HEADER_BYTES) != null
            CompanionGroupOperation.READ_ROSTER -> {
                if (bytes.size < READ_COMMAND_BYTES) return false
                val slot = u8(bytes[HEADER_BYTES])
                val state = u8(bytes[HEADER_BYTES + 1])
                val offset = u16(bytes, HEADER_BYTES + 2)
                if (!positionValid(slot, offset)) return false
                if (offset == 0) bytes.size == READ_COMMAND_BYTES && state == 0
                else bytes.size == READ_COMMAND_BYTES + SCOPE_BYTES &&
                    rosterState(state) != null && readScope(bytes, READ_COMMAND_BYTES) != null
            }
        }
    }

    fun decodeResult(bytes: ByteArray): CompanionGroupResult? {
        val operation = operation(bytes) ?: return null
        val status = CompanionGroupStatus.entries.firstOrNull { it.wire == u8(bytes[6]) } ?: return null
        if (status == CompanionGroupStatus.RECORDS_FULL && operation != CompanionGroupOperation.CREATE &&
            operation != CompanionGroupOperation.JOIN) return null
        if (operation == CompanionGroupOperation.JOIN_PROGRESS) return decodeJoinProgress(status, bytes)
        if (operation == CompanionGroupOperation.READ_GROUP_LOCATIONS) return decodeLocationResult(status, bytes)
        if (operation == CompanionGroupOperation.GROUP_ADMIN) return decodeAdminResult(status, bytes)
        if (operation == CompanionGroupOperation.GROUP_PAIRS || operation == CompanionGroupOperation.GROUP_COMING)
            return decodePairsResult(operation, status, bytes)
        if (operation == CompanionGroupOperation.SEND_GROUP_TEXT || operation == CompanionGroupOperation.READ_GROUP_MESSAGES ||
            operation == CompanionGroupOperation.GROUP_DELIVERY
        ) return decodeMessageResult(operation, status, bytes)
        if (operation == CompanionGroupOperation.INVITE || operation == CompanionGroupOperation.READ_INVITE ||
            operation == CompanionGroupOperation.JOIN
        ) return decodeInviteResult(operation, status, bytes)
        if (status == CompanionGroupStatus.MISSING && operation != CompanionGroupOperation.READ_ROSTER) return null
        if (operation == CompanionGroupOperation.DISCOVER) {
            if (status != CompanionGroupStatus.OK && status != CompanionGroupStatus.UNAVAILABLE) return null
            return CompanionGroupResult(operation, status).takeIf { bytes.size == HEADER_BYTES }
        }
        if (status != CompanionGroupStatus.OK) {
            return CompanionGroupResult(operation, status).takeIf { bytes.size == HEADER_BYTES }
        }
        if (operation != CompanionGroupOperation.READ_ROSTER) {
            if (bytes.size != HEADER_BYTES + SCOPE_BYTES) return null
            return CompanionGroupResult(operation, status, readScope(bytes, HEADER_BYTES) ?: return null)
        }
        if (bytes.size !in READ_RESULT_BYTES + 1..READ_RESULT_BYTES + MAX_CHUNK_BYTES) return null
        val slot = u8(bytes[HEADER_BYTES])
        val state = rosterState(u8(bytes[HEADER_BYTES + 1])) ?: return null
        val offset = u16(bytes, HEADER_BYTES + 2)
        val total = u16(bytes, READ_COMMAND_BYTES)
        if (!positionValid(slot, offset) || total !in offset + 1..MAX_ROSTER_BYTES ||
            bytes.size - READ_RESULT_BYTES != minOf(MAX_CHUNK_BYTES, total - offset)
        ) return null
        val scope = readScope(bytes, READ_SCOPE_OFFSET) ?: return null
        val chunk = CompanionGroupChunk(slot, state, offset, total, bytes.copyOfRange(READ_RESULT_BYTES, bytes.size))
        return CompanionGroupResult(operation, status, scope, chunk)
    }

    /**
     * Check the exact assembled signed bytes against the scope returned by the protected board.
     * The board authenticates the Ed25519 signature on read. This projection checks the signed
     * format, qualified group and digest and does not verify the signature independently.
     */
    fun decodeRoster(bytes: ByteArray, scope: CompanionGroupScope): CompanionGroupRoster? {
        if (!scope.valid() || bytes.size > MAX_ROSTER_BYTES) return null
        val encoded = bytes.copyOf()
        val roster = GroupRosterWire.decode(encoded) ?: return null
        val admin = roster.members.first().publicKey()
        if (roster.groupId != scope.groupId || !admin.contentEquals(scope.adminFingerprint)) return null
        val digest = MessageDigest.getInstance("SHA-256").apply { update(digestDomain) }.digest(encoded)
        if (!MessageDigest.isEqual(digest, scope.rosterDigest)) return null
        return CompanionGroupRoster(
            roster.version,
            roster.locationRule.wireValue,
            roster.members.map { member ->
                CompanionGroupRosterMember(member.alias, member.role == GroupRosterRole.ADMIN, member.publicKey())
            },
            roster.label,
            roster.ended,
        )
    }

    private fun operation(bytes: ByteArray): CompanionGroupOperation? {
        if (bytes.size < HEADER_BYTES || !magic.indices.all { bytes[it] == magic[it] } ||
            bytes[4] != 1.toByte() || bytes[7] != 0.toByte()
        ) return null
        return CompanionGroupOperation.entries.firstOrNull { it.wire == u8(bytes[5]) }
    }

    private fun rosterState(wire: Int) = CompanionGroupRosterState.entries.firstOrNull { it.wire == wire }

    private fun command(size: Int, operation: CompanionGroupOperation) = ByteArray(size).also {
        magic.copyInto(it)
        it[4] = 1
        it[5] = operation.wire.toByte()
    }

    private fun positionValid(slot: Int, offset: Int) =
        slot in 0 until SLOT_COUNT && offset in 0 until MAX_ROSTER_BYTES && offset % MAX_CHUNK_BYTES == 0

    private fun readScope(bytes: ByteArray, start: Int): CompanionGroupScope? {
        val idOffset = start + 32
        val digestOffset = idOffset + 8
        return CompanionGroupScope(
            bytes.copyOfRange(start, idOffset),
            littleEndian(bytes).getLong(idOffset).toULong(),
            bytes.copyOfRange(digestOffset, start + SCOPE_BYTES),
        ).takeIf { it.valid() }
    }

    private fun writeScope(bytes: ByteArray, start: Int, scope: CompanionGroupScope) {
        scope.adminFingerprint.copyInto(bytes, start)
        littleEndian(bytes).putLong(start + 32, scope.groupId.toLong())
        scope.rosterDigest.copyInto(bytes, start + 40)
    }

    private fun littleEndian(bytes: ByteArray) = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
    private fun u8(value: Byte) = value.toInt() and 255
    private fun u16(bytes: ByteArray, index: Int) = littleEndian(bytes).getShort(index).toInt() and 65535
}
