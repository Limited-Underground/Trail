package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyAction
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyBody
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.AskStatus
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.CancelAsk
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.ReadFound
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.ReadRequest
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyResult
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyShown
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyStatus

/**
 * D-398, D-400: one connection's part of groups nearby. It shares the one request at a time of the protected
 * configuration owner. The device holds the search and the request, so after a reconnect this one only reads how far they
 * are. Nothing the person tapped is ever sent twice by itself, except the end of a request.
 */
internal class BleGroupNearbySession(
    private val store: V1GroupNearbyStore,
    private val isCurrent: () -> Boolean,
    private val allocate: () -> UInt?,
    private val send: (UInt, ByteArray) -> Boolean,
    private val changed: () -> Unit,
    /** Both sides have the feature. Nothing at all is sent without it. */
    private val enabled: () -> Boolean,
    /** The groups this device is an active member of; null until the device has listed them on this connection. */
    private val groups: () -> List<ULong>?,
    /** The administrator approved, and the device joins this group now. */
    private val onJoining: (ULong) -> Unit = {},
) {
    private class Pending(val exchange: UInt, val command: CompanionGroupNearbyCommand)
    private var pending: Pending? = null
    /** What the person tapped, while the shared lane is in use. */
    private val taps = ArrayDeque<CompanionGroupNearbyCommand>()
    /** A search from before a short Bluetooth drop goes on. */
    private var searching = store.fresh && !store.searched
    /** The search ended; the list is being read for the last time. */
    private var lastPass = false
    private var searchNotice: V1GroupNearbyNotice? = null
    private var foundNext: Int? = if (searching) 0 else null
    private val foundRead = ArrayList<CompanionGroupNearbyBody.Group>()
    /** The device may hold a request of an earlier connection. */
    private var statusDue = true
    private var closeTried = false
    private val discoverable = HashMap<ULong, V1GroupDiscoverable>()
    private val settingsDue = LinkedHashSet<ULong>()
    private val asked = HashSet<ULong>()
    private var nextRound: Long? = null
    private var saving: Pair<ULong, Boolean>? = null
    private var settingNotice: Pair<ULong, V1GroupNearbyNotice>? = null
    private var requestNext: Int? = null
    private val requestsRead = ArrayList<CompanionGroupNearbyBody.Request>()
    private var requestNotice: Pair<ULong, V1GroupNearbyNotice>? = null
        set(value) {
            field = value
            noticeAt = store.nowMillis()
        }
    private var noticeAt = 0L
    private var closed = false

    val busy get() = pending != null
    val pendingExchange get() = pending?.exchange
    private val active get() = !closed && isCurrent() && enabled()

    /** Something the person tapped can go as soon as the lane is free. */
    val tapWaiting: Boolean get() = active && (taps.isNotEmpty() || closeWaiting)
    private val closeWaiting get() = store.closeDue && !closeTried
    /** A question of the app's own can go. */
    val waiting: Boolean get() = active && (statusDue || foundNext != null || settingsDue.isNotEmpty() || requestNext != null)
    /** Something here changes without a tap, so the regular questions are worth asking. */
    val pollable: Boolean get() = active && (searching || store.closeDue || store.ask?.step?.open == true ||
        groups()?.isNotEmpty() == true)

    fun state(): V1GroupNearbyState = if (!active) V1GroupNearbyState() else V1GroupNearbyState(
        available = true,
        busy = taps.isNotEmpty() || pending?.command?.tapped == true,
        searching = searching || taps.any { it is CompanionGroupNearbyCommand.Search },
        searched = store.searched,
        groups = store.groups,
        searchNotice = searchNotice,
        ask = store.ask,
        discoverable = discoverable.toMap(),
        saving = saving,
        settingNotice = settingNotice,
        requests = store.requests,
        requestNotice = requestNotice,
        manyRequests = store.manyRequests,
    )

    private val CompanionGroupNearbyCommand.tapped get() = when (this) {
        is CompanionGroupNearbyCommand.Discoverable -> action != CompanionGroupNearbyAction.READ
        is CompanionGroupNearbyCommand.Search, is CompanionGroupNearbyCommand.Ask, is CompanionGroupNearbyCommand.Approve,
        is CompanionGroupNearbyCommand.Deny -> true
        else -> false
    }

    /** False: it cannot go now, and nothing was kept of it. */
    fun submit(action: V1GroupNearbyAction, laneFree: Boolean = true): Boolean {
        if (!active) return false
        val taken = when (action) {
            V1GroupNearbyAction.Look -> if (searching || store.fresh || store.ask != null || taps.isNotEmpty() ||
                !store.maySearch()) return true else search()
            V1GroupNearbyAction.Search -> search()
            V1GroupNearbyAction.Poll -> {
                poll()
                true
            }
            is V1GroupNearbyAction.Ask -> ask(action)
            V1GroupNearbyAction.Close -> close(store.ask)
            is V1GroupNearbyAction.Discoverable -> {
                if (saving != null) return false
                saving = action.groupId to action.on
                settingNotice = null
                tap(CompanionGroupNearbyCommand.Discoverable(action.groupId,
                    if (action.on) CompanionGroupNearbyAction.ON else CompanionGroupNearbyAction.OFF))
            }
            is V1GroupNearbyAction.Approve -> {
                val name = action.name.orEmpty()
                if (name.isNotEmpty() && !CompanionGroupNearbyCodec.nameValid(name)) {
                    requestNotice = action.request to V1GroupNearbyNotice.MEMBER_NAME
                    true
                } else answer(action.request, CompanionGroupNearbyCommand.Approve(action.request, name))
            }
            is V1GroupNearbyAction.Deny -> answer(action.request, CompanionGroupNearbyCommand.Deny(action.request))
        }
        if (!taken) return false
        if (action != V1GroupNearbyAction.Poll) changed()
        if (laneFree && !busy) next()
        return true
    }

    private fun tap(command: CompanionGroupNearbyCommand): Boolean = taps.add(command)

    private fun search(): Boolean {
        if (searching || taps.any { it is CompanionGroupNearbyCommand.Search } || store.ask?.step?.open == true) return false
        searchNotice = if (store.maySearch()) null else V1GroupNearbyNotice.SEARCH_LATER
        return searchNotice != null || tap(CompanionGroupNearbyCommand.Search(true))
    }

    private fun ask(action: V1GroupNearbyAction.Ask): Boolean {
        if (store.ask?.step?.let { it.open || it == V1GroupAskStep.JOINING } == true) return false
        store.ask = V1GroupAsk(V1GroupAskStep.SENDING, action.group.name, action.group.locationRule, action.share,
            action.group.token)
        searchNotice = null
        return tap(CompanionGroupNearbyCommand.Ask(action.group.token))
    }

    private fun close(ask: V1GroupAsk?): Boolean {
        ask ?: return false
        store.ask = null
        // One that has not left the phone needs no ending.
        if (!taps.removeAll { it is CompanionGroupNearbyCommand.Ask }) {
            store.closeDue = true
            closeTried = false
        }
        return true
    }

    private fun answer(request: ULong, command: CompanionGroupNearbyCommand): Boolean {
        if (store.requests.none { it.request == request } || taps.any { it.answers } || pending?.command?.answers == true) return false
        requestNotice = null
        return tap(command)
    }

    private val CompanionGroupNearbyCommand.answers get() =
        this is CompanionGroupNearbyCommand.Approve || this is CompanionGroupNearbyCommand.Deny

    private fun poll() {
        if (searching && foundNext == null) readFound()
        if (store.ask?.step?.let { it == V1GroupAskStep.ASKING || it == V1GroupAskStep.CODE } == true) statusDue = true
        if (discoverable.values.any { it.on } && requestNext == null) readRequests()
    }

    /** The regular questions fall due: what is awaited, the requests, and once a minute each group's setting. */
    fun tick() {
        if (!active) return
        closeTried = false
        poll()
        if (store.ask?.step == V1GroupAskStep.SENDING && taps.isEmpty()) statusDue = true
        val listed = groups() ?: return
        discoverable.keys.retainAll(listed.toSet())
        asked.retainAll(listed.toSet())
        val now = store.nowMillis()
        if (nextRound.let { it == null || now >= it || it - now > ROUND_MS }) {
            nextRound = now + ROUND_MS
            settingsDue.addAll(listed)
        } else listed.filterTo(settingsDue) { it !in asked }
        asked.addAll(listed)
        if (noneOn(listed)) store.waiting(emptyList())
    }

    /** Every group was read, and nobody can ask to join any of them. */
    private fun noneOn(listed: List<ULong>) = store.requests.isNotEmpty() && listed.all { discoverable[it]?.on == false }

    private fun readFound() { foundRead.clear(); foundNext = 0 }
    private fun readRequests() { requestsRead.clear(); requestNext = 0 }

    /** One question; each is taken off the list before it goes, so a failed write is not tried in a loop. */
    fun next(): Boolean {
        if (busy || !active) return false
        if (closeWaiting) {
            closeTried = true
            return request(CancelAsk)
        }
        taps.removeFirstOrNull()?.let { command ->
            // An ending that got no answer must not end the new request.
            if (command is CompanionGroupNearbyCommand.Ask) store.closeDue = false
            return request(command).also { if (!it) { unanswered(command, sent = false); changed() } }
        }
        return ownQuestion()
    }

    private fun ownQuestion(): Boolean {
        if (statusDue) {
            statusDue = false
            return request(AskStatus)
        }
        foundNext?.let { index ->
            foundNext = null
            return request(ReadFound(index))
        }
        requestNext?.let { index ->
            requestNext = null
            return request(ReadRequest(index))
        }
        settingsDue.firstOrNull()?.let {
            settingsDue.remove(it)
            return request(CompanionGroupNearbyCommand.Discoverable(it, CompanionGroupNearbyAction.READ))
        }
        return false
    }

    fun receive(exchange: UInt, payload: ByteArray): Boolean {
        val request = pending ?: return false
        if (request.exchange != exchange || !isCurrent()) return false
        pending = null
        val result = CompanionGroupNearbyCodec.decodeResult(payload)
            ?.takeIf { CompanionGroupNearbyCodec.matches(request.command, it) }
        if (result == null) unanswered(request.command, sent = true) else answered(request.command, result)
        changed()
        return true
    }

    private fun answered(command: CompanionGroupNearbyCommand, result: CompanionGroupNearbyResult) {
        val ok = result.status == CompanionGroupNearbyStatus.OK
        when (command) {
            is CompanionGroupNearbyCommand.Search -> if (ok) {
                store.searchStarted()
                searching = true
                lastPass = false
                readFound()
            } else searchNotice = V1GroupNearbyNotice.TRY_AGAIN
            is ReadFound -> if (ok) found(result.body as CompanionGroupNearbyBody.Found) else {
                searching = false
                searchNotice = V1GroupNearbyNotice.TRY_AGAIN
            }
            is CompanionGroupNearbyCommand.Ask -> if (ok) {
                store.ask = store.ask?.copy(step = V1GroupAskStep.ASKING)
                searching = false
                statusDue = true
            } else {
                store.ask = null
                if (result.status == CompanionGroupNearbyStatus.STALE) store.forgetFound()
                searchNotice = when (result.status) {
                    CompanionGroupNearbyStatus.STALE -> V1GroupNearbyNotice.GROUP_GONE
                    CompanionGroupNearbyStatus.BUSY -> V1GroupNearbyNotice.JOIN_RUNNING
                    CompanionGroupNearbyStatus.FULL, CompanionGroupNearbyStatus.RECORDS_FULL -> V1GroupNearbyNotice.NO_PLACE
                    CompanionGroupNearbyStatus.INVALID_NAME -> V1GroupNearbyNotice.OWN_NAME
                    else -> V1GroupNearbyNotice.TRY_AGAIN
                }
                // It may be a request of an earlier connection that is still open.
                if (result.status == CompanionGroupNearbyStatus.BUSY) statusDue = true
            }
            AskStatus -> if (ok) asked(result.body as CompanionGroupNearbyBody.Ask)
            CancelAsk -> if (ok) store.closeDue = false
            is CompanionGroupNearbyCommand.Discoverable -> setting(command, result)
            is ReadRequest -> if (ok) waiting(result.body as CompanionGroupNearbyBody.Waiting)
            is CompanionGroupNearbyCommand.Approve, is CompanionGroupNearbyCommand.Deny -> {
                val request = if (command is CompanionGroupNearbyCommand.Approve) command.request
                    else (command as CompanionGroupNearbyCommand.Deny).request
                when (result.status) {
                    CompanionGroupNearbyStatus.OK -> store.answered(request)
                    CompanionGroupNearbyStatus.MISSING -> {
                        store.answered(request)
                        requestNotice = 0uL to V1GroupNearbyNotice.REQUEST_GONE
                    }
                    CompanionGroupNearbyStatus.BUSY -> requestNotice = request to V1GroupNearbyNotice.JOIN_RUNNING
                    CompanionGroupNearbyStatus.FULL -> requestNotice = request to V1GroupNearbyNotice.GROUP_FULL
                    CompanionGroupNearbyStatus.INVALID_NAME -> requestNotice = request to V1GroupNearbyNotice.MEMBER_NAME
                    else -> requestNotice = request to V1GroupNearbyNotice.TRY_AGAIN
                }
                readRequests()
            }
        }
    }

    private fun found(body: CompanionGroupNearbyBody.Found) {
        body.group?.let { foundRead += it }
        if (body.group != null && body.index + 1 < body.count) {
            foundNext = body.index + 1
            return
        }
        // The search ended while the list was being read: a group that answered last may be missing, so it is read once more.
        val ended = !body.searching && lastPass
        store.found(foundRead.toList(), ended)
        if (!body.searching && !ended) readFound()
        lastPass = !body.searching && !ended
        if (ended) searching = false
    }

    /** The device's word on this device's own request. */
    private fun asked(body: CompanionGroupNearbyBody.Ask) {
        val held = store.ask
        val step = groupAskStep(body.state)
        when {
            store.closeDue || held?.step == V1GroupAskStep.SENDING && taps.isNotEmpty() -> Unit
            // The app was closed since. One still open can be ended here; what became of an old one is old news.
            held == null -> if (step?.open == true) store.ask = V1GroupAsk(step, null, body.locationRule, code = body.code,
                endsAtMs = ends(body, null)) else if (step != null) store.closeDue = true
            !held.step.open -> Unit
            // Forgotten: the device restarted, or the phone was away too long.
            step == null -> store.ask = held.copy(step = V1GroupAskStep.FAILED)
            // Still an earlier one: this one never got there.
            held.token != null && held.token != body.token -> {
                store.ask = held.copy(step = V1GroupAskStep.FAILED)
                store.closeDue = true
            }
            else -> {
                store.ask = held.copy(step = step, code = body.code, endsAtMs = ends(body, held),
                    groupId = body.groupId.takeIf { it != 0uL })
                if (step == V1GroupAskStep.JOINING) onJoining(body.groupId)
            }
        }
    }

    private fun ends(body: CompanionGroupNearbyBody.Ask, held: V1GroupAsk?): Long {
        // With the code there, the device waits a little longer than the administrator can answer.
        val grace = if (groupAskStep(body.state) == V1GroupAskStep.CODE) ANSWER_GRACE_SECONDS else 0
        val ends = store.nowMillis() + (body.secondsLeft - grace).coerceAtLeast(0) * 1_000L
        return held?.endsAtMs?.takeIf { ends - it in -2_000L..2_000L } ?: ends
    }

    private fun setting(command: CompanionGroupNearbyCommand.Discoverable, result: CompanionGroupNearbyResult) {
        val group = command.groupId
        val tapped = command.action != CompanionGroupNearbyAction.READ
        if (tapped) saving = null
        if (result.status == CompanionGroupNearbyStatus.OK) {
            val body = result.body as CompanionGroupNearbyBody.Discoverable
            val wasOn = discoverable.put(group, V1GroupDiscoverable(body.on, body.shown))?.on == true
            if (body.on && !wasOn) readRequests()
            // Turned on a moment ago: the device says whether it shows once it has looked at the group.
            if (tapped && body.on && body.shown == CompanionGroupNearbyShown.NO) settingsDue.add(group)
            if (groups()?.let(::noneOn) == true) store.waiting(emptyList())
            return
        }
        if (!tapped) return
        settingNotice = group to when (result.status) {
            CompanionGroupNearbyStatus.INVALID_NAME -> V1GroupNearbyNotice.GROUP_NAME
            CompanionGroupNearbyStatus.UNCERTAIN -> V1GroupNearbyNotice.NOT_SAVED
            else -> V1GroupNearbyNotice.TRY_AGAIN
        }
        settingsDue.add(group)
    }

    private fun waiting(body: CompanionGroupNearbyBody.Waiting) {
        body.request?.let { requestsRead += it }
        if (body.request != null && body.index + 1 < body.count) {
            requestNext = body.index + 1
            return
        }
        store.waiting(requestsRead.toList())
        // That a request is gone needs saying once.
        val old = store.nowMillis() - noticeAt !in 0 until GONE_SHOWN_MS
        if (requestNotice?.let { (id, _) -> if (id == 0uL) old else store.requests.none { it.request == id } } == true) {
            requestNotice = null
        }
    }

    /** What the device did with it is not known. [sent] false: it never left the phone. */
    private fun unanswered(command: CompanionGroupNearbyCommand, sent: Boolean) {
        when (command) {
            is CompanionGroupNearbyCommand.Search -> searchNotice = V1GroupNearbyNotice.TRY_AGAIN
            is CompanionGroupNearbyCommand.Ask -> if (sent) statusDue = true else {
                store.ask = null
                searchNotice = V1GroupNearbyNotice.TRY_AGAIN
            }
            is CompanionGroupNearbyCommand.Discoverable -> if (command.action != CompanionGroupNearbyAction.READ) {
                saving = null
                settingNotice = command.groupId to V1GroupNearbyNotice.TRY_AGAIN
                settingsDue.add(command.groupId)
            }
            is CompanionGroupNearbyCommand.Approve -> requestUnanswered(command.request)
            is CompanionGroupNearbyCommand.Deny -> requestUnanswered(command.request)
            else -> Unit
        }
    }

    private fun requestUnanswered(request: ULong) {
        requestNotice = request to V1GroupNearbyNotice.TRY_AGAIN
        readRequests()
    }

    fun lost(exchange: UInt) {
        val request = pending ?: return
        if (request.exchange != exchange || !isCurrent()) return
        pending = null
        unanswered(request.command, sent = true)
        changed()
    }

    /** What the person tapped never goes on this connection any more. */
    fun dropWaiting() {
        while (true) unanswered(taps.removeFirstOrNull() ?: break, sent = false)
    }

    fun close() {
        dropWaiting()
        closed = true
        pending = null
    }

    private fun request(command: CompanionGroupNearbyCommand): Boolean {
        val payload = CompanionGroupNearbyCodec.encode(command) ?: return false
        val exchange = allocate() ?: return false
        val request = Pending(exchange, command)
        pending = request
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) pending = null
        return written
    }

    companion object {
        const val ROUND_MS = 60_000L
        const val GONE_SHOWN_MS = 20_000L
        /** answer_grace_ms in the firmware's group_nearby.hpp: the device waits this much longer than the administrator can answer. */
        const val ANSWER_GRACE_SECONDS = 15
    }
}
