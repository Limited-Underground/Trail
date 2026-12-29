package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupAskState
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyBody
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyShown
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyToken
import io.github.nbjelanovic.otprotocol.MeshTrailNameSkeleton

/** D-398, D-400, D-488: a group found nearby. */
data class V1GroupNearby(val token: CompanionGroupNearbyToken, val name: String, val locationRule: Int,
    /** Another group found has the same name, or one that looks like it. */
    val sharesName: Boolean = false) {
    override fun toString() = "V1GroupNearby(rule=$locationRule, fields=redacted)"
}

enum class V1GroupAskStep {
    /** Tapped, or on its way to the device. */
    SENDING, ASKING, CODE,
    /** Approved: [V1GroupAsk.groupId] says which group, and the join's own progress shows the rest. */
    JOINING,
    NOT_APPROVED, NO_ANSWER, FAILED, ALREADY_MEMBER, NO_PLACE;

    /** The administrator can still answer it. */
    val open get() = this == SENDING || this == ASKING || this == CODE
}

/** This device's request to join a group. The device holds one at a time. */
data class V1GroupAsk(
    val step: V1GroupAskStep,
    /** Null when the app was closed since: the device does not say the group's name. */
    val name: String?,
    val locationRule: Int,
    /** The person chose to share their location once in the group. */
    val share: Boolean = false,
    val token: CompanionGroupNearbyToken? = null,
    val code: String = "",
    val endsAtMs: Long = 0L,
    val groupId: ULong? = null,
) {
    override fun toString() = "V1GroupAsk(step=$step, fields=redacted)"
}

/** Someone who asks to join a group this device administers. */
data class V1GroupJoinCard(
    val request: ULong,
    val groupId: ULong,
    val name: String,
    val code: String,
    val endsAtMs: Long,
    val removedBefore: Boolean = false,
    /** [name] is then the one the group has for them. */
    val alreadyMember: Boolean = false,
    /** Another waiting request has the same name, or one that looks like it. */
    val sharesName: Boolean = false,
) {
    override fun toString() = "V1GroupJoinCard(fields=redacted)"
}

/** Whether people nearby can find a group, and see it now. */
data class V1GroupDiscoverable(val on: Boolean, val shown: CompanionGroupNearbyShown)

/** Why something the person tapped did not happen, or how it ended. The words are in strings_group_nearby.xml. */
enum class V1GroupNearbyNotice {
    TRY_AGAIN,
    /** Two searches in the last ten minutes: the device would not look again yet. */
    SEARCH_LATER,
    GROUP_GONE,
    JOIN_RUNNING,
    NO_PLACE,
    /** This device has no name to ask with. */
    OWN_NAME,
    GROUP_FULL,
    /** Another name for the new member is needed. */
    MEMBER_NAME,
    REQUEST_GONE,
    GROUP_NAME,
    NOT_SAVED,
}

/** Groups nearby, for the screens. */
data class V1GroupNearbyState(
    /** The connected device has the feature. Nothing of it shows without. */
    val available: Boolean = false,
    /** Something the person tapped is on its way to the device. */
    val busy: Boolean = false,
    val searching: Boolean = false,
    /** A search ended, so an empty list means that nothing answered. */
    val searched: Boolean = false,
    val groups: List<V1GroupNearby> = emptyList(),
    val searchNotice: V1GroupNearbyNotice? = null,
    val ask: V1GroupAsk? = null,
    val discoverable: Map<ULong, V1GroupDiscoverable> = emptyMap(),
    /** The switch of this group was just moved to this position; the device has not answered yet. */
    val saving: Pair<ULong, Boolean>? = null,
    val settingNotice: Pair<ULong, V1GroupNearbyNotice>? = null,
    val requests: List<V1GroupJoinCard> = emptyList(),
    /** What the device said about one request, or (request 0) about one that is gone. */
    val requestNotice: Pair<ULong, V1GroupNearbyNotice>? = null,
    /** The third request in ten minutes: the card points to the switch. */
    val manyRequests: Boolean = false,
) {
    override fun toString() = "V1GroupNearbyState(available=$available, groups=${groups.size}, requests=${requests.size})"
}

sealed interface V1GroupNearbyAction {
    /** The list is on screen: searches unless what it shows is still good. */
    data object Look : V1GroupNearbyAction
    data object Search : V1GroupNearbyAction
    /** While something is awaited on screen, every two seconds. */
    data object Poll : V1GroupNearbyAction
    data class Ask(val group: V1GroupNearby, val share: Boolean) : V1GroupNearbyAction
    /** Ends a request, or puts away one that has ended. */
    data object Close : V1GroupNearbyAction
    data class Discoverable(val groupId: ULong, val on: Boolean) : V1GroupNearbyAction
    /** [name] null: the name the request shows. */
    data class Approve(val request: ULong, val name: String?) : V1GroupNearbyAction {
        override fun toString() = "Approve(redacted)"
    }
    data class Deny(val request: ULong) : V1GroupNearbyAction
}

/** What outlives one connection: the device keeps a search and a request through a short Bluetooth drop. */
class V1GroupNearbyStore internal constructor(internal val nowMillis: () -> Long = System::currentTimeMillis) {
    internal var ask: V1GroupAsk? = null
    /** A request was closed here and the device may still hold it. */
    internal var closeDue = false
    internal var groups: List<V1GroupNearby> = emptyList()
        private set
    internal var searched = false
        private set
    internal var requests: List<V1GroupJoinCard> = emptyList()
        private set
    /** A request came in: a notification. */
    @Volatile internal var shown: (V1GroupJoinCard) -> Unit = {}
    /** It was answered, or it ended. */
    @Volatile internal var gone: (ULong) -> Unit = {}
    private var device: Any? = null
    private var searchedAt: Long? = null
    private val searches = ArrayDeque<Long>()
    private val arrivals = LinkedHashMap<ULong, Long>()

    /** Another device knows nothing of what this one was asked. */
    internal fun connected(to: Any?) {
        if (device == to) return
        if (device != null) {
            ask = null
            closeDue = false
            forgetFound()
            searches.clear()
            arrivals.clear()
            waiting(emptyList())
        }
        device = to
    }

    /** The device sends at most six questions in ten minutes, and a search takes three: a third one would stay silent. */
    internal fun maySearch(): Boolean {
        val now = nowMillis()
        searches.removeAll { now - it !in 0 until LIMIT_MS }
        return searches.size < SEARCHES
    }

    /** What was found names groups only for a few minutes; until then it need not be asked again. */
    internal val fresh: Boolean get() = searchedAt?.let { nowMillis() - it in 0 until FRESH_MS } == true

    internal fun searchStarted() {
        val now = nowMillis()
        searches.addLast(now)
        searchedAt = now
        searched = false
        groups = emptyList()
    }

    internal fun found(list: List<CompanionGroupNearbyBody.Group>, ended: Boolean) {
        groups = list.map { group ->
            V1GroupNearby(group.token, group.name, group.locationRule,
                sharesName = list.any { it.token != group.token && MeshTrailNameSkeleton.same(it.name, group.name) })
        }
        if (ended) searched = true
    }

    internal fun forgetFound() {
        groups = emptyList()
        searched = false
        searchedAt = null
    }

    /** All the requests the device has now. */
    internal fun waiting(list: List<CompanionGroupNearbyBody.Request>) {
        val now = nowMillis()
        val before = requests
        requests = list.map { it.request }.distinct().map { id -> list.first { it.request == id } }.map { heard ->
            val ends = now + heard.secondsLeft * 1_000L
            // The device counts whole seconds: the clock on screen should not jump with each reading.
            val kept = before.firstOrNull { it.request == heard.request }?.endsAtMs?.takeIf { ends - it in -2_000L..2_000L }
            V1GroupJoinCard(heard.request, heard.groupId, heard.name, heard.code, kept ?: ends, heard.removedBefore,
                heard.alreadyMember, sharesName = list.any {
                    it.request != heard.request && it.groupId == heard.groupId && MeshTrailNameSkeleton.same(it.name, heard.name)
                })
        }
        before.filter { old -> requests.none { it.request == old.request } }.forEach { gone(it.request) }
        requests.filter { card -> before.none { it.request == card.request } }.forEach {
            // One heard before this app looked away (a Bluetooth drop) is not a new one.
            if (arrivals.putIfAbsent(it.request, now) == null) shown(it)
        }
    }

    internal fun answered(request: ULong) {
        if (requests.none { it.request == request }) return
        requests = requests.filter { it.request != request }
        gone(request)
    }

    internal val manyRequests: Boolean get() {
        val now = nowMillis()
        arrivals.values.removeAll { now - it !in 0 until LIMIT_MS }
        return arrivals.size >= MANY
    }

    companion object {
        /** The app's own store: it outlives a connection and the screens. */
        val process = V1GroupNearbyStore()
        const val FRESH_MS = 240_000L
        const val LIMIT_MS = 600_000L
        const val SEARCHES = 2
        const val MANY = 3
    }
}

/** "K742" as people read it out: "K7-42". */
internal fun groupCodeText(code: String): String = if (code.length == 4) code.take(2) + "-" + code.drop(2) else code

internal fun groupAskStep(state: CompanionGroupAskState): V1GroupAskStep? = when (state) {
    CompanionGroupAskState.NONE -> null
    CompanionGroupAskState.ASKING -> V1GroupAskStep.ASKING
    CompanionGroupAskState.CODE_READY -> V1GroupAskStep.CODE
    CompanionGroupAskState.JOINING -> V1GroupAskStep.JOINING
    CompanionGroupAskState.NOT_APPROVED -> V1GroupAskStep.NOT_APPROVED
    CompanionGroupAskState.NO_ANSWER -> V1GroupAskStep.NO_ANSWER
    CompanionGroupAskState.FAILED -> V1GroupAskStep.FAILED
    CompanionGroupAskState.ALREADY_MEMBER -> V1GroupAskStep.ALREADY_MEMBER
    CompanionGroupAskState.NO_PLACE -> V1GroupAskStep.NO_PLACE
}
