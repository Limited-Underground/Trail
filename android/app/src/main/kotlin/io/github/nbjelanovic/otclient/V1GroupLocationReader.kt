package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupOperation
import io.github.nbjelanovic.otprotocol.CompanionGroupResult
import io.github.nbjelanovic.otprotocol.CompanionGroupStatus

/**
 * One member position the board received for a group (I-212). [memberTag] is the hex of the first
 * 8 bytes of the member's key, as group texts name their sender. Coordinates are 1e-4 degrees. The
 * text form never shows the coordinates.
 */
class V1GroupMemberLocation(
    val groupId: ULong,
    val memberTag: String,
    val stale: Boolean,
    val latitudeE4: Int,
    val longitudeE4: Int,
    val ageSeconds: Long,
) {
    override fun equals(other: Any?) = other is V1GroupMemberLocation && groupId == other.groupId &&
        memberTag == other.memberTag && stale == other.stale && latitudeE4 == other.latitudeE4 &&
        longitudeE4 == other.longitudeE4 && ageSeconds == other.ageSeconds

    override fun hashCode(): Int {
        var result = groupId.hashCode()
        result = 31 * result + memberTag.hashCode()
        result = 31 * result + latitudeE4
        return 31 * result + longitudeE4
    }

    override fun toString() = "V1GroupMemberLocation(stale=$stale, fields=redacted)"
}

/**
 * Reads the members' positions the board holds (OTGC 13), one group at a time, one position per
 * request, on the protected configuration owner's one request at a time. A board that leaves it
 * unanswered three times in a row (older firmware) is not asked again on this connection; a board
 * that is not ready yet (unavailable, refused) is asked again on a later poll.
 */
internal class BleGroupLocationSession(
    private val isCurrent: () -> Boolean,
    private val allocate: () -> UInt?,
    private val send: (UInt, ByteArray) -> Boolean,
    private val changed: () -> Unit,
) {
    private class Pending(val exchange: UInt, val groupId: ULong, val index: Int)
    private var pending: Pending? = null
    private var group: ULong? = null
    private var partial = mutableListOf<V1GroupMemberLocation>()
    private var rotation = 0
    private var unanswered = 0

    var locations: List<V1GroupMemberLocation> = emptyList()
        private set
    var unsupported = false
        private set

    val busy get() = pending != null
    val pendingExchange get() = pending?.exchange

    /** Asks for the next position among [groupIds] (the groups that share location). */
    fun poll(groupIds: List<ULong>): Boolean {
        if (busy || unsupported || !isCurrent()) return false
        val kept = locations.filter { it.groupId in groupIds }
        if (kept.size != locations.size) {
            locations = kept
            changed()
        }
        if (groupIds.isEmpty()) return false
        val current = group?.takeIf { it in groupIds } ?: groupIds[rotation++ % groupIds.size].also {
            group = it
            partial = mutableListOf()
        }
        val payload = CompanionGroupConfigurationCodec.readGroupLocations(current, partial.size) ?: return false
        val exchange = allocate() ?: return false
        val request = Pending(exchange, current, partial.size)
        pending = request
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            group = null
        }
        return written
    }

    /** True when the reply belonged to this session. [more] asks the caller to read again at once. */
    fun receive(exchange: UInt, result: CompanionGroupResult?, more: (Boolean) -> Unit = {}): Boolean {
        val request = pending ?: return false
        if (request.exchange != exchange || !isCurrent()) return false
        pending = null
        unanswered = 0
        if (result == null || result.operation != CompanionGroupOperation.READ_GROUP_LOCATIONS) {
            group = null
            return true
        }
        when (result.status) {
            CompanionGroupStatus.OK -> {
                val location = result.location
                if (location == null || location.groupId != request.groupId || location.index != request.index) {
                    group = null
                    return true
                }
                partial += V1GroupMemberLocation(location.groupId, V1GroupChatRules.tag(location.member),
                    location.stale, location.latitudeE4, location.longitudeE4, location.ageSeconds)
                if (partial.size < location.count && partial.size < CompanionGroupConfigurationCodec.MAX_LOCATION_PEERS) {
                    more(true)
                    return true
                }
                commit(request.groupId)
            }
            CompanionGroupStatus.MISSING -> commit(request.groupId)
            // Not ready yet (the board's group messenger starts after the companion), or the
            // request aged in the queue: ask again on a later poll.
            else -> group = null
        }
        return true
    }

    fun lost(exchange: UInt) {
        val request = pending ?: return
        if (request.exchange != exchange) return
        pending = null
        group = null
        // Firmware without Read Group Locations does not answer it.
        if (++unanswered >= UNANSWERED_LIMIT) unsupported = true
    }

    fun close() {
        pending = null
        group = null
    }

    private companion object { const val UNANSWERED_LIMIT = 3 }

    private fun commit(groupId: ULong) {
        val next = locations.filter { it.groupId != groupId } + partial
        group = null
        partial = mutableListOf()
        if (next != locations) {
            locations = next
            changed()
        }
    }
}

/** Builds the "Where people are" list from the members' positions the board holds (I-212). */
internal object V1GroupLocationPeers {
    fun snapshot(state: V1BoardGroupState, base: GroupLocationSnapshot?): GroupLocationSnapshot? {
        if (base == null) return null
        val used = mutableSetOf<String>()
        val peers = state.locations.mapNotNull { location ->
            val group = state.groups.firstOrNull { it.groupId == location.groupId && it.active }
                ?: return@mapNotNull null
            if (group.locationRule !in 1..2) return@mapNotNull null
            val member = group.members.firstOrNull { it.senderTag.isNotEmpty() && it.senderTag == location.memberTag }
            val name = alias(member)
            var shown = name
            var n = 2
            while (!used.add(shown.lowercase(java.util.Locale.ROOT))) shown = "$name ${n++}"
            val coordinate = GroupLocationCoordinate.create(location.latitudeE4 * 1000, location.longitudeE4 * 1000)
                ?: return@mapNotNull null
            val age = location.ageSeconds
            // The line shows the age ("2 min ago"). I-343: current or old is the board's word (old from 12.5 min);
            // the board drops a position at 20 min.
            val state = if (location.stale || age > CURRENT_POSITION_MAX_AGE_SECONDS) GroupPositionState.STALE
                else GroupPositionState.CURRENT
            val position = GroupLocationPosition.available(state, coordinate, age, null)
            position?.let { GroupLocationPeer.create(shown, it, administrator = member?.administrator == true) }
        }.take(MAX_GROUP_LOCATION_PEERS)
        return GroupLocationSnapshot.create(base.provenance, base.sourceSnapshotRevision, base.sharingState,
            base.selfPosition, peers) ?: base
    }

    private fun alias(member: V1BoardGroupMember?): String {
        if (member == null) return "Group member"
        // 2026-12-21 bench: the administrator by name, as every member is; "Administrator" only without a usable name.
        return member.alias.takeIf { StablePeerDisplayAlias.create(it) != null }
            ?: if (member.administrator) "Administrator" else "Group member"
    }
}
