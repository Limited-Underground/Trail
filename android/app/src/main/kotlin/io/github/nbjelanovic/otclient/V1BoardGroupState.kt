package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupJoinStep
import io.github.nbjelanovic.otprotocol.CompanionGroupPairState

/** Group readback is scoped to the current protected connection. */
data class V1BoardGroupState(
    val supported: Boolean = false,
    val available: Boolean = false,
    val busy: Boolean = false,
    val canCreate: Boolean = false,
    val groups: List<V1BoardGroupSummary> = emptyList(),
    /** I-619: the places whose group the device could not read. Which group that is, it did not say. */
    val unreadable: Set<Int> = emptySet(),
    val notice: String? = null,
    /** The live invite this board just issued, for display until it expires. */
    val invite: V1BoardGroupInvite? = null,
    /** Where this device's QR group join is now (F8 step 2e), when it reported one. */
    val joinProgress: V1BoardGroupJoinProgress? = null,
    /** I-158 / D-231: how far each ended group's end went, as this (administrator's) device last reported it. */
    val endProgress: Map<ULong, V1GroupEndProgress> = emptyMap(),
    /** The group this device just created, so the phone can keep the name typed for it (D-229). */
    val createdGroup: ULong? = null,
    /** I-212: the members' positions this device received, for "Where people are". */
    val locations: List<V1GroupMemberLocation> = emptyList(),
    /**
     * I-425 / D-337: live groups this device was asked to leave on this connection. The leave waits on the device
     * until the administrator's device takes it; its new roster then shows the group as removed here.
     */
    val leaving: Set<ULong> = emptySet(),
    /**
     * I-501: per group, whether this device is its administrator, as the device said. Asked only when this phone has
     * no record of its own; [V1GroupNameRules.administrator] puts the two together.
     */
    val administers: Map<ULong, Boolean> = emptyMap(),
)

/**
 * I-158 / D-231 ("reached n of m"): of [members] (with a pair or not), [reached] members' devices took the "group ended"
 * roster since the administrator's device last started. It sends it again to the others as they come in range.
 */
data class V1GroupEndProgress(val reached: Int, val members: Int) {
    val everyone get() = members > 0 && reached >= members
}

/** The step a device's QR group join is at. The comparison values stay on the device's screen. */
data class V1BoardGroupJoinProgress(val step: CompanionGroupJoinStep, val admin: Boolean, val groupId: ULong) {
    val active get() = step != CompanionGroupJoinStep.NONE && !finished
    val finished get() = step == CompanionGroupJoinStep.JOINED || step == CompanionGroupJoinStep.CANCELLED ||
        step == CompanionGroupJoinStep.FAILED || step == CompanionGroupJoinStep.UPDATE_THIS_DEVICE ||
        step == CompanionGroupJoinStep.UPDATE_OTHER_DEVICE
    override fun toString() = "V1BoardGroupJoinProgress(step=$step, admin=$admin)"
}

data class V1BoardGroupSummary(
    val slot: Int,
    val groupId: ULong,
    val version: UInt,
    val locationRule: Int,
    val members: List<V1BoardGroupMember>,
    val distrusted: Boolean,
    /** I-158 / D-231: the administrator ended the group for everyone; nothing more goes. */
    val ended: Boolean = false,
    /** I-505: the group's name from its signed roster; empty when the roster has none. */
    val name: String = "",
) {
    /** The group is live on this device: neither removed from it nor ended. */
    val active get() = !distrusted && !ended
    override fun toString() = "V1BoardGroupSummary(slot=$slot, version=$version, distrusted=$distrusted, ended=$ended)"
}

data class V1BoardGroupMember(
    val alias: String,
    val administrator: Boolean,
    /** Hex of the first 8 bytes of the member's key: how group texts name their sender (task 5). */
    val senderTag: String = "",
    /** I-159: whether this device has a pair with that member now; null when the device didn't say. */
    val pairState: CompanionGroupPairState? = null,
) {
    override fun toString() = "V1BoardGroupMember(administrator=$administrator)"
}

/** A signed invite read back from the admin board. [code] is the QR and text payload. */
class V1BoardGroupInvite(val groupId: ULong, val label: String, val code: String, val issuedAtMs: Long) {
    val expiresAtMs get() = issuedAtMs + LIFETIME_MS
    override fun toString() = "V1BoardGroupInvite(redacted)"
    companion object { const val LIFETIME_MS = 180_000L }
}

sealed interface V1BoardGroupAction {
    data object Refresh : V1BoardGroupAction
    /**
     * I-550: reads the groups again without anyone asking (the tab opened, a join finished). The groups shown stay,
     * and can be used, until the read is done; it waits for the lane, and a tapped action goes first.
     */
    data object Reread : V1BoardGroupAction
    /** I-551: asks whether the live groups are still as shown; only a change reads them again. */
    data object Check : V1BoardGroupAction
    /** Reads where the device's QR join is. Changes nothing on the device. */
    data object JoinProgress : V1BoardGroupAction
    /** I-158: reads how far an ended group's end went (the administrator's device). Changes nothing on the device. */
    data class EndProgress(val groupId: ULong) : V1BoardGroupAction
    /** [name] (I-158): kept by the device in the signed roster, so every member sees the same name. */
    data class Create(val locationRule: Int, val name: String? = null) : V1BoardGroupAction
    /** I-158 / D-231: the administrator's device ends the group for everyone. */
    data class EndGroup(val group: V1BoardGroupSummary) : V1BoardGroupAction
    /** This device stops using the group on its own; nothing goes to the administrator. */
    data class StopTrust(val group: V1BoardGroupSummary) : V1BoardGroupAction
    /**
     * I-425 / D-337: a member's Leave. The device sends a signed leave to the administrator's device, which takes it
     * off the roster; that roster then reaches this device, which shows the group as removed.
     */
    data class Leave(val group: V1BoardGroupSummary) : V1BoardGroupAction
    /** I-199 / D-307: the device forgets a group already removed from it and frees its place. */
    /** [deleteChat] (I-583): once the device confirms it, the group's chat goes from this phone too. */
    data class Forget(val group: V1BoardGroupSummary, val deleteChat: Boolean = false) : V1BoardGroupAction
    /** Admin board issues (or repeats) the live invite; [label] is what the joiner sees. */
    data class Invite(val group: V1BoardGroupSummary, val label: String) : V1BoardGroupAction
    /** I-159: reads each member's pair state after a roster read. Changes nothing on the device. */
    data object PairStates : V1BoardGroupAction
    /** Joiner board verifies and claims a scanned or pasted invite. */
    class Join(invite: ByteArray) : V1BoardGroupAction {
        private val bytes = invite.copyOf()
        val invite: ByteArray get() = bytes.copyOf()
        override fun equals(other: Any?) = other is Join && bytes.contentEquals(other.bytes)
        override fun hashCode() = bytes.contentHashCode()
        override fun toString() = "Join(redacted)"
    }
}
