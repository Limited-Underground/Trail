package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionFeature
import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupInvite
import io.github.nbjelanovic.otprotocol.CompanionGroupJoinSide
import io.github.nbjelanovic.otprotocol.CompanionGroupJoinStep
import io.github.nbjelanovic.otprotocol.CompanionGroupOperation
import io.github.nbjelanovic.otprotocol.CompanionGroupResult
import io.github.nbjelanovic.otprotocol.CompanionGroupRosterState
import io.github.nbjelanovic.otprotocol.CompanionGroupScope
import io.github.nbjelanovic.otprotocol.CompanionGroupStatus

private const val MAX_MEMBERS = 6
/** I-550: while a joined group is awaited, every fifth read is of all groups, should it take another place. */
private const val JOINED_FULL_READ = 5
/** Shown when a kept group action no longer fits once its turn comes (I-202); the same words as a refused tap. */
internal const val GROUP_ACTION_NOT_STARTED = "The group request could not start. Try refreshing again."
/** D-354: a group action tapped while the version check was out, when it found an update is needed. */
internal const val GROUP_ACTION_UPDATE_NEEDED = "Not done: the app or your device needs an update first."
/** I-199 (D-307): Create or Join when the device has no message records left for another group. */
internal const val GROUP_RECORDS_FULL = "This device has kept records of too many groups. A device reset clears them."
/** I-199: Create or Join when the device could not check or read its group storage. */
internal const val GROUP_STORAGE_UNAVAILABLE = "Your device couldn't check its group storage. Restart the device and try again."
/** I-425: the device took the Leave; the group stays until the administrator's device takes this one off it. */
internal const val GROUP_LEAVE_SENT = "Your device will tell the administrator's device that you left. " +
    "The group shows as removed once that device takes you off it."
/** I-425: the device couldn't take the Leave: no pair with the administrator's device yet, or a leave already waits. */
internal const val GROUP_LEAVE_UNAVAILABLE = "Your device can't send a leave for this group now. It needs a " +
    "connection with the administrator's device, and a leave already sent waits until it arrives."

/** Runs on the protected configuration owner. A mutation is never repeated. */
internal class BleGroupRosterSession(
    private val isCurrent: () -> Boolean,
    private val allocate: () -> UInt?,
    private val send: (UInt, ByteArray) -> Boolean,
    private val changed: () -> Unit,
    private val now: () -> Long = System::currentTimeMillis,
    /** I-501: the device can say whether it administers this group, and the phone has no record of its own. */
    private val asksAdministrator: (ULong) -> Boolean = { false },
    /** I-504: the device confirmed that it forgot this group (Clear); I-583: true when its chat goes too. */
    private val onCleared: (ULong, Boolean) -> Unit = { _, _ -> },
    /** I-542, I-583: the groups the device just listed; false when it holds others it could not read (I-619). */
    private val onListed: (List<V1BoardGroupSummary>, Boolean) -> Unit = { _, _ -> },
    /** I-511: something more urgent waits for the lane; a read of all groups lets it go between two places. */
    private val lanePressed: () -> Boolean = { false },
) {
    private data class Pending(val exchange: UInt, val operation: CompanionGroupOperation)
    private data class Readback(
        val scope: CompanionGroupScope,
        val state: CompanionGroupRosterState,
        val bytes: ByteArray,
        var used: Int = 0,
    )
    internal class Group(val scope: CompanionGroupScope, val summary: V1BoardGroupSummary)

    private var pending: Pending? = null
    /** I-202: the person's tapped action, kept while a background read holds the lane. */
    private var waiting: V1BoardGroupAction? = null
    private var intent: V1BoardGroupAction? = null
    private var expectedScope: CompanionGroupScope? = null
    private var confirmed = emptyList<Group>()
    private val discovered = mutableListOf<Group>()
    /** I-619: the places whose group the device could not read, in this read. */
    private val unreadable = mutableSetOf<Int>()
    private var slot = 0
    private var readback: Readback? = null
    // I-454: the operation last asked of the device, and whether this transaction already read the groups again once.
    private var lastOperation: CompanionGroupOperation? = null
    private var readAgainUsed = false
    /**
     * I-550 (2026-12-26 bench): each read of all groups took 14 to 20 s, page by page, also for groups that had not
     * changed. The scope names the roster by its digest, so a roster read whole and checked on this connection is
     * known again by its first page.
     */
    private val rosters = HashMap<CompanionGroupScope, ByteArray>()
    /** I-550, I-551: the groups are to be read again once the lane is free ([reread]). */
    private var rereadWanted = false
    /** I-551: the live groups still to be checked. */
    private val checkQueue = ArrayDeque<Group>()
    /**
     * I-550 (2026-12-26 bench): a join is under way, or done and its group not listed yet. The joined device lists the
     * group only once the administrator's device has sent it the roster, 13 s after "Joined" on the bench; meanwhile
     * the phone kept asking about every group while the two devices were talking.
     */
    var joinRunning = false
        private set
    private var joinedReads = 0
    /** The one place being read: where a joined group will be. Null for all of them. */
    private var onlySlot: Int? = null
    private var beforeJoin = emptyList<Group>()
    // F8 Invite readback and Join upload, one at a time.
    private class InviteBytes(val id: ByteArray?, val bytes: ByteArray, var used: Int = 0)
    private var inviteRead: InviteBytes? = null
    private var joinUpload: InviteBytes? = null
    private var joinReview: CompanionGroupInvite? = null
    private var issued: V1BoardGroupInvite? = null
    // I-159: groups whose members' pair states are still to be read.
    private val pairsQueue = ArrayDeque<ULong>()
    // I-501: groups the device is still to be asked about (is it their administrator), after the pair states.
    private val administratorQueue = ArrayDeque<ULong>()
    private var administratorAsked: ULong? = null
    // I-425: groups whose Leave the device took on this connection, until a read shows them no longer live.
    private val leaving = mutableSetOf<ULong>()
    // I-432: the "accepted the invitation" note, until the device says how the join ended.
    private var joinNotice: String? = null

    var state = V1BoardGroupState(supported = true)
        private set
    val busy get() = intent != null
    /** I-511: the rest of a background read of the groups, held while something more urgent uses the lane. */
    private var held: (() -> Unit)? = null
    val readHeld get() = held != null
    /** A held read keeps the groups busy, but not the shared lane. */
    val laneBusy get() = pending != null || busy && held == null

    private fun orHold(step: () -> Unit) { if (lanePressed()) held = step else step() }

    /** Goes on with the held read. */
    fun resumeRead() {
        val step = held ?: return
        held = null
        if (isCurrent()) step()
    }
    val pendingExchange get() = pending?.exchange
    /** OT-0632: the feature behind the request now out, should the board say it doesn't have it; null for the basics. */
    internal val pendingFeature: CompanionFeature? get() = when (pending?.operation) {
        CompanionGroupOperation.INVITE, CompanionGroupOperation.READ_INVITE, CompanionGroupOperation.JOIN,
        CompanionGroupOperation.JOIN_PROGRESS -> CompanionFeature.QR_INVITE_JOIN
        CompanionGroupOperation.LEAVE_GROUP -> CompanionFeature.MEMBER_LEAVE
        CompanionGroupOperation.END_GROUP, CompanionGroupOperation.FORGET_GROUP -> CompanionFeature.END_FORGET_GROUP
        CompanionGroupOperation.GROUP_DELIVERY -> CompanionFeature.GROUP_END_PROGRESS
        CompanionGroupOperation.GROUP_ADMIN -> CompanionFeature.GROUP_ADMIN
        else -> null
    }

    /**
     * I-424 (2026-12-18 bench G4): after a Required join the Group tab reads the join's progress every 2 s and the
     * members' pair states, and while either read was out every group's sharing was unreachable: "checking with your
     * device…" stayed for minutes and the share chosen with the join never went. Those reads change no group, so the
     * confirmed groups stay usable for location during them; only a change of the person's own (or a full read)
     * holds location back.
     */
    fun locationGroup(selected: V1BoardGroupSummary): Group? =
        if (!isCurrent() || (busy && !backgroundRead())) null else confirmed.firstOrNull {
            it.summary === selected && selected.active && selected.locationRule in 1..2
        }

    /**
     * I-202 (2026-12-02 bench): a Join tapped while the Group tab's own 2-second Join Progress read (or another
     * background question) was out was refused with "The group request could not start". A tapped action that finds
     * only a background read out, or [laneFree] false, is now checked, kept and sent once the lane is free
     * ([sendWaiting]). One waits at a time; the read-only questions themselves are still skipped while busy.
     */
    fun submit(tapped: V1BoardGroupAction, laneFree: Boolean = true): Boolean {
        if (!isCurrent()) return false
        // Before a first good read there is nothing to keep, so the groups are read as for Refresh. I-619 (2026-12-30
        // bench): sent as the app's own read, its end never reached the page, which said "Waiting for your device."
        // with Refresh off until the next connection.
        val action = if (tapped == V1BoardGroupAction.Reread && !state.available) V1BoardGroupAction.Refresh else tapped
        val readOnly = action == V1BoardGroupAction.JoinProgress || action == V1BoardGroupAction.PairStates ||
            action is V1BoardGroupAction.EndProgress || action == V1BoardGroupAction.Check
        if (readOnly) {
            if (busy || waiting != null || !laneFree) return false
            return when (action) {
                V1BoardGroupAction.JoinProgress -> askJoinProgress()
                is V1BoardGroupAction.EndProgress -> askEndProgress(action.groupId)
                V1BoardGroupAction.Check -> check()
                else -> askPairStates()
            }
        }
        if (waiting != null) return false
        if (action == V1BoardGroupAction.Reread) return askReread(laneFree)
        // A held read of the app's own gives way; the action reads the groups itself.
        if (held != null && intent == V1BoardGroupAction.Reread) dropReread()
        if (busy || !laneFree) {
            // A change of the person's own is out: its answer changes the groups, so nothing waits behind it.
            if (busy && !backgroundRead()) return false
            prepare(action) ?: return false
            waiting = action
            state = state.copy(busy = true, notice = null)
            changed()
            return true
        }
        val (operation, payload, target, review) = prepare(action) ?: return false
        if (action is V1BoardGroupAction.Join) {
            joinUpload = InviteBytes(null, action.invite)
            joinReview = review
            beforeJoin = confirmed
        }
        held = null
        rereadWanted = false
        intent = action
        expectedScope = target?.scope
        confirmed = emptyList()
        state = state.copy(busy = true, canCreate = false, groups = emptyList(), notice = null, invite = null,
            createdGroup = null)
        return request(operation, payload, announce = true)
    }

    /** I-202: a person's tapped action is kept until the lane is free. */
    val actionWaiting get() = waiting != null

    /** I-202: sends the kept action. False when it can't go now; one that no longer fits says so. */
    fun sendWaiting(): Boolean {
        val action = waiting ?: return false
        if (busy || !isCurrent()) return false
        waiting = null
        state = state.copy(busy = false)
        if (submit(rebind(action))) return true
        if (!busy) {
            state = state.copy(notice = GROUP_ACTION_NOT_STARTED)
            changed()
        }
        return false
    }

    /**
     * A pair-state read (I-159) replaces the shown groups with copies that differ only in the members' pair states.
     * A kept action follows the same group: same slot, group and roster version, so never a different roster.
     */
    private fun rebind(action: V1BoardGroupAction): V1BoardGroupAction {
        fun current(group: V1BoardGroupSummary) = confirmed.firstOrNull {
            it.summary.slot == group.slot && it.summary.groupId == group.groupId && it.summary.version == group.version
        }?.summary
        return when (action) {
            is V1BoardGroupAction.StopTrust -> current(action.group)?.let { V1BoardGroupAction.StopTrust(it) }
            is V1BoardGroupAction.Leave -> current(action.group)?.let { V1BoardGroupAction.Leave(it) }
            is V1BoardGroupAction.Forget -> current(action.group)?.let { action.copy(group = it) }
            is V1BoardGroupAction.EndGroup -> current(action.group)?.let { V1BoardGroupAction.EndGroup(it) }
            is V1BoardGroupAction.Invite -> current(action.group)?.let { action.copy(group = it) }
            else -> null
        } ?: action
    }

    private fun backgroundRead() = intent == V1BoardGroupAction.JoinProgress || intent == V1BoardGroupAction.PairStates ||
        intent is V1BoardGroupAction.EndProgress || intent == V1BoardGroupAction.Check ||
        intent == V1BoardGroupAction.Reread && state.available

    /** As after Refresh, the last answer's notice, invitation and new group go; the groups stay. */
    private fun askReread(laneFree: Boolean): Boolean {
        if (busy && !backgroundRead()) return false
        state = state.copy(notice = null, invite = null, createdGroup = null)
        joinNotice = null
        rereadWanted = true
        if (laneFree) reread()
        changed()
        return true
    }

    /** I-550: the groups wait to be read again. */
    val rereadDue get() = rereadWanted && !busy && waiting == null && isCurrent()

    fun reread(): Boolean {
        if (!rereadDue) return false
        rereadWanted = false
        intent = V1BoardGroupAction.Reread
        onlySlot = joinedSlot()
        slot = onlySlot ?: 0
        readSlot()
        return pending != null
    }

    /** Where a joined group that isn't listed yet will be: the place it had before, else the first free one. */
    private fun joinedSlot(): Int? {
        if (!joinRunning || !joinedGroupMissing(state) || ++joinedReads % JOINED_FULL_READ == 0) return null
        val group = state.joinProgress?.groupId
        return confirmed.firstOrNull { it.summary.groupId == group }?.summary?.slot
            ?: (0 until CompanionGroupConfigurationCodec.SLOT_COUNT).firstOrNull { free ->
                free !in state.unreadable && confirmed.none { it.summary.slot == free } }
    }

    private fun followJoin() {
        val progress = state.joinProgress
        joinRunning = when {
            progress == null -> false
            // The administrator's device may wait minutes for someone to scan the invitation.
            progress.active -> !progress.admin || progress.step != CompanionGroupJoinStep.WAITING
            else -> joinRunning && joinedGroupMissing(state)
        }
    }

    /** D-398: the administrator approved this device's request, so it joins; the phone never saw the invitation. */
    fun nearbyJoinStarted() {
        joinRunning = true
        joinedReads = 0
        // An earlier join's result says nothing about the one that starts now.
        state = state.copy(joinProgress = state.joinProgress?.takeUnless { it.finished })
    }

    private fun dropReread() {
        held = null
        clearTransaction()
    }

    /**
     * I-551 (2026-12-26 bench): the device had learned that the group ended, and the page showed it as live until
     * Refresh. The first page of each live group tells whether it is still the one shown: one short question each.
     */
    fun check(): Boolean {
        if (busy || waiting != null || rereadWanted || !state.available || !isCurrent()) return false
        checkQueue.clear()
        confirmed.filterTo(checkQueue) { it.summary.active }
        return askCheck()
    }

    private fun askCheck(): Boolean {
        intent = null
        // A tapped action reads the groups itself.
        if (waiting != null) checkQueue.clear()
        val next = checkQueue.firstOrNull() ?: return false
        val payload = CompanionGroupConfigurationCodec.readRoster(next.summary.slot) ?: return false
        val exchange = allocate() ?: return false
        val request = Pending(exchange, CompanionGroupOperation.READ_ROSTER)
        intent = V1BoardGroupAction.Check
        pending = request
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            intent = null
        }
        return written
    }

    private fun checked(result: CompanionGroupResult?) {
        intent = null
        val shown = checkQueue.removeFirstOrNull() ?: return
        val answered = result?.operation == CompanionGroupOperation.READ_ROSTER &&
            (result.status == CompanionGroupStatus.OK || result.status == CompanionGroupStatus.MISSING)
        // No clear answer: the next check asks again. I-619: a group the device can't read doesn't keep the others
        // from being checked.
        if (!answered) {
            if (result == null || result.status == CompanionGroupStatus.UNAVAILABLE) return checkQueue.clear()
            return orHold { if (!busy) askCheck() }
        }
        if (result?.scope != shown.scope || result.chunk?.state != CompanionGroupRosterState.ACTIVE) {
            checkQueue.clear()
            rereadWanted = true
            return
        }
        orHold { if (!busy) askCheck() }
    }

    private data class Prepared(
        val operation: CompanionGroupOperation,
        val payload: ByteArray,
        val target: Group?,
        val review: CompanionGroupInvite?,
    )

    /** The checks a tapped action must pass, and what it sends. Null when it can't go. */
    private fun prepare(action: V1BoardGroupAction): Prepared? {
        val selected = when (action) {
            is V1BoardGroupAction.StopTrust -> action.group
            is V1BoardGroupAction.Leave -> action.group
            is V1BoardGroupAction.Forget -> action.group
            is V1BoardGroupAction.EndGroup -> action.group
            is V1BoardGroupAction.Invite -> action.group
            else -> null
        }
        // I-199: only a group already removed from the device (or, I-158, ended) is cleared; every other action
        // needs a live one.
        val removedOnly = action is V1BoardGroupAction.Forget
        val target = selected?.let { group ->
            confirmed.firstOrNull { it.summary === group && it.summary.active != removedOnly } ?: return null
        }
        if (action is V1BoardGroupAction.Invite &&
            checkNotNull(target).summary.members.size >= MAX_MEMBERS) return null
        val review = (action as? V1BoardGroupAction.Join)?.let { join ->
            if (!state.available || !state.canCreate) return null
            CompanionGroupConfigurationCodec.decodeInvite(join.invite) ?: return null
        }
        val (operation, payload) = when (action) {
            V1BoardGroupAction.JoinProgress, V1BoardGroupAction.PairStates, is V1BoardGroupAction.EndProgress,
            V1BoardGroupAction.Check -> return null
            V1BoardGroupAction.Refresh, V1BoardGroupAction.Reread ->
                CompanionGroupOperation.DISCOVER to CompanionGroupConfigurationCodec.discover()
            is V1BoardGroupAction.Create -> {
                if (!state.canCreate) return null
                CompanionGroupOperation.CREATE to
                    (CompanionGroupConfigurationCodec.create(action.locationRule, action.name) ?: return null)
            }
            is V1BoardGroupAction.EndGroup ->
                CompanionGroupOperation.END_GROUP to (CompanionGroupConfigurationCodec.endGroup(checkNotNull(target).scope) ?: return null)
            is V1BoardGroupAction.StopTrust ->
                CompanionGroupOperation.STOP_TRUST to (CompanionGroupConfigurationCodec.stopTrust(checkNotNull(target).scope) ?: return null)
            is V1BoardGroupAction.Leave -> {
                // A leave the device already took waits there; the administrator's device refuses its own (it ends).
                if (checkNotNull(target).summary.groupId in leaving) return null
                CompanionGroupOperation.LEAVE_GROUP to (CompanionGroupConfigurationCodec.leaveGroup(target.scope) ?: return null)
            }
            is V1BoardGroupAction.Forget ->
                CompanionGroupOperation.FORGET_GROUP to
                    (CompanionGroupConfigurationCodec.forgetGroup(checkNotNull(target).scope) ?: return null)
            is V1BoardGroupAction.Invite ->
                CompanionGroupOperation.INVITE to
                    (CompanionGroupConfigurationCodec.invite(checkNotNull(target).scope, action.label) ?: return null)
            is V1BoardGroupAction.Join ->
                CompanionGroupOperation.JOIN to (CompanionGroupConfigurationCodec.joinPage(action.invite, 0) ?: return null)
        }
        return Prepared(operation, payload, target, review)
    }

    fun receive(exchange: UInt, payload: ByteArray): Boolean {
        val request = pending ?: return false
        if (request.exchange != exchange || !isCurrent()) return false
        pending = null
        val result = CompanionGroupConfigurationCodec.decodeResult(payload)
        if (intent == V1BoardGroupAction.Check) {
            checked(result)
            return true
        }
        if (request.operation == CompanionGroupOperation.JOIN_PROGRESS) {
            joinProgressRead(result)
            return true
        }
        if (request.operation == CompanionGroupOperation.GROUP_PAIRS) {
            pairsRead(result)
            return true
        }
        if (request.operation == CompanionGroupOperation.GROUP_ADMIN) {
            administratorRead(result)
            return true
        }
        if (request.operation == CompanionGroupOperation.GROUP_DELIVERY) {
            endProgressRead(result)
            return true
        }
        when {
            result == null || result.operation != request.operation ->
                if (request.operation == CompanionGroupOperation.READ_ROSTER) unread() else fail()
            result.operation == CompanionGroupOperation.READ_ROSTER -> read(result)
            result.status != CompanionGroupStatus.OK -> fail(result.status)
            result.operation == CompanionGroupOperation.DISCOVER -> readSlot()
            result.operation == CompanionGroupOperation.READ_INVITE -> readInvitePage(result)
            result.operation == CompanionGroupOperation.JOIN -> joined(result)
            else -> {
                val scope = result.scope
                if (scope == null || expectedScope?.let { !answers(result.operation, it, scope) } == true) fail()
                else if (result.operation == CompanionGroupOperation.INVITE) startInviteRead(result)
                else {
                    expectedScope = scope
                    readSlot()
                }
            }
        }
        return true
    }

    /**
     * I-540 (2026-12-26 bench): the device answers End group with the ended roster's scope, whose digest is new. The app
     * wanted the scope it had sent, so every End group showed "Couldn't read groups" although the device had ended it.
     * The read that follows must then find exactly that scope, ended.
     */
    private fun answers(operation: CompanionGroupOperation, asked: CompanionGroupScope, answered: CompanionGroupScope) =
        if (operation == CompanionGroupOperation.END_GROUP) answered.groupId == asked.groupId &&
            answered.adminFingerprint.contentEquals(asked.adminFingerprint)
        else answered == asked

    fun lost(exchange: UInt) {
        if (pending?.exchange != exchange || !isCurrent()) return
        if (intent == V1BoardGroupAction.Check) {
            pending = null
            intent = null
            checkQueue.clear()
            return
        }
        if (pending?.operation == CompanionGroupOperation.GROUP_PAIRS ||
            pending?.operation == CompanionGroupOperation.GROUP_ADMIN) {
            // A lost pair-state or administrator read changes nothing; the next refresh asks again.
            pending = null
            intent = null
            pairsQueue.clear()
            administratorQueue.clear()
            return
        }
        if (pending?.operation == CompanionGroupOperation.JOIN_PROGRESS ||
            pending?.operation == CompanionGroupOperation.GROUP_DELIVERY) {
            // A lost progress read changes nothing; the next read asks again.
            pending = null
            intent = null
            return
        }
        fail()
    }

    /**
     * I-158 / D-231: how far an ended group's end went, asked of the administrator's device (Group Delivery with number
     * 0). Read-only: it never disturbs the roster view or reports a failure of its own. A device that has no count for
     * it (a member's device, or a group not ended) answers missing, and nothing is shown.
     */
    private fun askEndProgress(groupId: ULong): Boolean {
        val payload = CompanionGroupConfigurationCodec.groupEndProgress(groupId) ?: return false
        val exchange = allocate() ?: return false
        val request = Pending(exchange, CompanionGroupOperation.GROUP_DELIVERY)
        intent = V1BoardGroupAction.EndProgress(groupId)
        pending = request
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            intent = null
        }
        return written
    }

    private fun endProgressRead(result: CompanionGroupResult?) {
        val asked = (intent as? V1BoardGroupAction.EndProgress)?.groupId
        intent = null
        val delivery = result?.takeIf { it.status == CompanionGroupStatus.OK }?.delivery ?: return
        if (asked == null || delivery.groupId != asked || delivery.number != 0u) return
        val progress = V1GroupEndProgress(delivery.delivered, delivery.total + delivery.noPair)
        if (state.endProgress[asked] == progress) return
        state = state.copy(endProgress = state.endProgress + (asked to progress))
        changed()
    }

    // F8 step 2e: a read-only question that never disturbs the roster view
    // or reports a failure of its own.
    private fun askJoinProgress(): Boolean {
        val exchange = allocate() ?: return false
        val request = Pending(exchange, CompanionGroupOperation.JOIN_PROGRESS)
        intent = V1BoardGroupAction.JoinProgress
        pending = request
        val written = try { send(exchange, CompanionGroupConfigurationCodec.joinProgress()) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            intent = null
        }
        return written
    }

    private fun joinProgressRead(result: CompanionGroupResult?) {
        intent = null
        val progress = result?.takeIf { it.status == CompanionGroupStatus.OK }?.progress ?: return
        val shown = if (progress.step == CompanionGroupJoinStep.NONE) null
        else V1BoardGroupJoinProgress(progress.step, progress.side == CompanionGroupJoinSide.ADMIN, progress.groupId)
        // I-432 (2026-12-20 bench): a join the devices stopped left "Joining finishes when…" on screen. Once the device
        // says the join ended (joined, stopped or failed), that note goes and the join card says what happened.
        val ended = shown?.let { !it.active && it.step != CompanionGroupJoinStep.NONE } == true
        val notice = if (ended && joinNotice != null && state.notice == joinNotice) null else state.notice
        if (ended) joinNotice = null
        if (shown != state.joinProgress || notice != state.notice) {
            state = state.copy(joinProgress = shown, notice = notice)
            followJoin()
            changed()
        } else followJoin()
    }

    // I-159: after each roster read, a read-only question per group with at
    // least three members (only then can two members pair with each other):
    // which other members this device has a pair with now. A refusal or an
    // older device that doesn't know the question leaves the states unknown.
    private fun startPairs(only: Int? = null) {
        pairsQueue.clear()
        // I-550: they wait until the join is over.
        if (joinRunning) return
        confirmed.filter { (only == null || it.summary.slot == only) && it.summary.active && it.summary.members.size >= 3 }
            .forEach { pairsQueue.addLast(it.summary.groupId) }
        askPairs()
    }

    // I-159 (D-260 part 4): the Group tab reads the pair states again by itself
    // after an Accept. Read-only: the groups stay as shown.
    private fun askPairStates(): Boolean {
        if (state.busy || confirmed.isEmpty()) return false
        startPairs()
        return intent == V1BoardGroupAction.PairStates
    }

    private fun askPairs() {
        val group = pairsQueue.removeFirstOrNull() ?: return askAdministrator()
        val payload = CompanionGroupConfigurationCodec.groupPairs(group) ?: return askPairs()
        val exchange = allocate() ?: return pairsQueue.clear()
        val request = Pending(exchange, CompanionGroupOperation.GROUP_PAIRS)
        intent = V1BoardGroupAction.PairStates
        pending = request
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            intent = null
            pairsQueue.clear()
        }
    }

    private fun pairsRead(result: CompanionGroupResult?) {
        intent = null
        val pairs = result?.takeIf { it.status == CompanionGroupStatus.OK }?.pairs
        if (pairs != null) {
            val states = pairs.members.associate { V1GroupChatRules.tag(it.member) to it.state }
            confirmed = confirmed.map { group ->
                if (group.summary.groupId != pairs.groupId) group
                else Group(group.scope, group.summary.copy(members = group.summary.members.map { member ->
                    member.copy(pairState = states[member.senderTag])
                }))
            }
            state = state.copy(groups = confirmed.map { it.summary })
            changed()
        }
        // I-202: a tapped action goes before the remaining reads; the roster read after it asks for them again.
        if (waiting != null) pairsQueue.clear() else orHold { if (!busy) askPairs() }
    }

    /**
     * I-501: without this phone's own record (app data cleared, a new phone) only the device knows whether it is the
     * group's administrator. Read-only, like the pair states; no answer leaves it unknown until the next roster read.
     */
    private fun askAdministrator() {
        val group = administratorQueue.removeFirstOrNull() ?: return
        val payload = CompanionGroupConfigurationCodec.groupAdmin(group) ?: return askAdministrator()
        val exchange = allocate() ?: return administratorQueue.clear()
        val request = Pending(exchange, CompanionGroupOperation.GROUP_ADMIN)
        intent = V1BoardGroupAction.PairStates
        administratorAsked = group
        pending = request
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request) {
            pending = null
            intent = null
            administratorQueue.clear()
        }
    }

    private fun administratorRead(result: CompanionGroupResult?) {
        intent = null
        val answer = result?.takeIf { it.status == CompanionGroupStatus.OK }?.admin
        if (answer != null && answer.groupId == administratorAsked) {
            state = state.copy(administers = state.administers + (answer.groupId to answer.administrator))
            changed()
        }
        // A tapped action goes first; the roster read after it asks about the remaining groups again.
        if (waiting != null) administratorQueue.clear() else askAdministrator()
    }

    /** #581 review: the kept action never goes; the notice says why. */
    fun dropWaiting(notice: String) {
        if (waiting == null) return
        waiting = null
        state = state.copy(busy = busy, notice = notice)
        changed()
    }

    fun close() {
        held = null
        rereadWanted = false
        checkQueue.clear()
        rosters.clear()
        pairsQueue.clear()
        administratorQueue.clear()
        waiting = null
        joinRunning = false
        clearTransaction()
        confirmed = emptyList()
        state = V1BoardGroupState()
    }

    private fun startInviteRead(result: CompanionGroupResult) {
        val page = result.invite ?: return fail()
        val id = page.inviteId ?: return fail()
        inviteRead = InviteBytes(id, ByteArray(page.totalBytes))
        readInviteNext()
    }

    private fun readInviteNext() {
        val read = inviteRead ?: return fail()
        val payload = CompanionGroupConfigurationCodec.readInvite(checkNotNull(read.id), read.used) ?: return fail()
        request(CompanionGroupOperation.READ_INVITE, payload)
    }

    private fun readInvitePage(result: CompanionGroupResult) {
        val read = inviteRead
        val page = result.invite
        if (read == null || page == null || page.inviteId?.contentEquals(read.id) != true ||
            page.offset != read.used || page.totalBytes != read.bytes.size ||
            page.bytes.isEmpty() || page.bytes.size > read.bytes.size - read.used
        ) return fail()
        page.bytes.copyInto(read.bytes, read.used)
        read.used += page.bytes.size
        if (read.used < read.bytes.size) return readInviteNext()
        val scope = expectedScope ?: return fail()
        val invite = CompanionGroupConfigurationCodec.decodeInvite(read.bytes)
        if (invite == null || invite.groupId != scope.groupId || !invite.adminKey.contentEquals(scope.adminFingerprint) ||
            !invite.inviteId.contentEquals(read.id)
        ) return fail()
        issued = V1BoardGroupInvite(invite.groupId, invite.label, V1InviteCodeText.encode(read.bytes), now())
        inviteRead = null
        readSlot()
    }

    private fun joined(result: CompanionGroupResult) {
        val upload = joinUpload
        val page = result.invite
        if (upload == null || page == null || page.offset != upload.used || page.totalBytes != upload.bytes.size) return fail()
        upload.used += minOf(CompanionGroupConfigurationCodec.INVITE_PAGE_BYTES, upload.bytes.size - upload.used)
        if (upload.used < upload.bytes.size) {
            if (result.scope != null) return fail()
            val payload = CompanionGroupConfigurationCodec.joinPage(upload.bytes, upload.used) ?: return fail()
            request(CompanionGroupOperation.JOIN, payload)
            return
        }
        val review = joinReview ?: return fail()
        val scope = result.scope
        if (scope == null || scope.groupId != review.groupId || !scope.adminFingerprint.contentEquals(review.adminKey) ||
            page.inviteId?.contentEquals(review.inviteId) != true
        ) return fail()
        joinUpload = null
        // I-550: an accepted invitation changes no group yet, so the ones read before still hold; reading them all again
        // took the device's time just as it met the other one.
        discovered += beforeJoin
        unreadable += state.unreadable
        joinRunning = true
        joinedReads = 0
        finish()
    }

    private fun readSlot() {
        val current = readback
        val payload = CompanionGroupConfigurationCodec.readRoster(slot, current?.used ?: 0, current?.scope, current?.state)
        if (payload == null) fail()
        else request(CompanionGroupOperation.READ_ROSTER, payload)
    }

    private fun read(result: CompanionGroupResult) {
        if (result.status == CompanionGroupStatus.MISSING && readback == null) {
            nextSlot()
            return
        }
        val scope = result.scope
        val chunk = result.chunk
        if (result.status != CompanionGroupStatus.OK || scope == null || chunk == null || chunk.slot != slot) {
            unread(result.status)
            return
        }
        val assembled = readback ?: Readback(scope, chunk.state, ByteArray(chunk.totalBytes)).also { readback = it }
        if (assembled.scope != scope || assembled.state != chunk.state ||
            assembled.bytes.size != chunk.totalBytes || assembled.used != chunk.offset ||
            chunk.bytes.isEmpty() || chunk.bytes.size > assembled.bytes.size - assembled.used
        ) {
            unread()
            return
        }
        chunk.bytes.copyInto(assembled.bytes, assembled.used)
        assembled.used += chunk.bytes.size
        rosters[scope]?.takeIf { known ->
            chunk.offset == 0 && known.size == assembled.bytes.size && chunk.bytes.indices.all { chunk.bytes[it] == known[it] }
        }?.let { known ->
            known.copyInto(assembled.bytes)
            assembled.used = known.size
        }
        if (assembled.used < assembled.bytes.size) {
            readSlot()
            return
        }
        val roster = CompanionGroupConfigurationCodec.decodeRoster(assembled.bytes, scope)
        if (roster == null || discovered.any {
                it.scope.groupId == scope.groupId && it.scope.adminFingerprint.contentEquals(scope.adminFingerprint)
            }) {
            unread()
            return
        }
        rosters[scope] = assembled.bytes
        val summary = V1BoardGroupSummary(
            slot = slot,
            groupId = scope.groupId,
            version = roster.version,
            locationRule = roster.locationRule,
            name = roster.name,
            members = roster.members.map {
                V1BoardGroupMember(it.alias, it.administrator,
                    V1GroupChatRules.tag(it.fingerprint.copyOf(CompanionGroupConfigurationCodec.SENDER_TAG_BYTES)))
            },
            distrusted = chunk.state == CompanionGroupRosterState.DISTRUSTED,
            ended = chunk.state == CompanionGroupRosterState.ENDED,
        )
        discovered += Group(scope, summary)
        nextSlot()
    }

    /**
     * I-619 (2026-12-30 bench): the device could not read one of its groups, and none of them showed. After the second
     * try (I-454) only that place is marked, and the read goes on with the next one.
     */
    private fun unread(status: CompanionGroupStatus? = null) {
        if (!readAgainUsed || status == CompanionGroupStatus.UNAVAILABLE) return fail(status)
        unreadable += slot
        nextSlot()
    }

    private fun nextSlot() {
        slot++
        readback = null
        when {
            // The tapped action goes now, and reads the groups after it.
            intent == V1BoardGroupAction.Reread && waiting != null -> dropReread()
            onlySlot != null || slot >= CompanionGroupConfigurationCodec.SLOT_COUNT -> finish()
            intent == V1BoardGroupAction.Refresh || intent == V1BoardGroupAction.Reread -> orHold { readSlot() }
            else -> readSlot()
        }
    }

    /** The app's own read is done: only the groups change. A group still as shown stays the same one. */
    private fun reread(found: List<Group>) {
        val only = onlySlot
        // I-619: a group shown before stays as it was when only its own read failed.
        val kept = confirmed.filter { shown -> (only != null && shown.summary.slot != only || shown.summary.slot in unreadable) &&
            (only != null || found.none { it.summary.groupId == shown.summary.groupId }) }
        val groups = (kept + found).sortedBy { it.summary.slot }
        val missed = (if (only == null) unreadable.toSet() else state.unreadable - only + unreadable) -
            groups.map { it.summary.slot }.toSet()
        if (only != null && groups.distinctBy { it.summary.groupId }.size != groups.size) {
            // It moved: only a read of all groups tells.
            dropReread()
            rereadWanted = true
            return
        }
        confirmed = groups.map { group ->
            val shown = confirmed.firstOrNull { it.summary.slot == group.summary.slot && it.scope == group.scope }
            val pairs = shown?.summary?.members.orEmpty().associate { it.senderTag to it.pairState }
            val summary = group.summary.copy(members = group.summary.members.map { it.copy(pairState = pairs[it.senderTag]) })
            if (shown?.summary == summary) shown else Group(group.scope, summary)
        }
        rosters.keys.retainAll(confirmed.map { it.scope }.toSet())
        onListed(confirmed.map { it.summary }, missed.isEmpty())
        clearTransaction()
        val administers = state.administers.filterKeys { id -> confirmed.any { it.summary.groupId == id } }
        state = state.copy(canCreate = confirmed.size + missed.size < CompanionGroupConfigurationCodec.SLOT_COUNT,
            groups = confirmed.map { it.summary }, unreadable = missed, leaving = stillLeaving(), administers = administers,
            invite = state.invite?.takeIf { invite -> confirmed.any { it.summary.groupId == invite.groupId && it.summary.active } })
        if (joinRunning) followJoin()
        administratorQueue.clear()
        confirmed.map { it.summary.groupId }.filterTo(administratorQueue) { it !in administers && asksAdministrator(it) }
        changed()
        startPairs(only)
    }

    private fun finish() {
        if (intent == V1BoardGroupAction.Reread) return reread(discovered.toList())
        // Not one group could be read: the page says so, as before.
        if (intent == V1BoardGroupAction.Refresh && discovered.isEmpty() && unreadable.isNotEmpty()) return fail()
        val expected = expectedScope
        val match = discovered.firstOrNull { it.scope == expected }?.summary
        val message = when (val action = intent) {
            is V1BoardGroupAction.Create -> {
                if (match == null || !match.active || match.locationRule != action.locationRule) return fail()
                "Group created. Your device confirmed it."
            }
            is V1BoardGroupAction.EndGroup -> {
                if (match?.ended != true) return fail()
                GROUP_ENDED_NOTICE
            }
            is V1BoardGroupAction.StopTrust -> {
                if (match?.distrusted != true) return fail()
                "The group was removed from this device."
            }
            is V1BoardGroupAction.Leave -> {
                // The device keeps the group until the administrator's new roster arrives (I-425).
                if (match == null) return fail()
                if (match.active) leaving += match.groupId
                GROUP_LEAVE_SENT
            }
            is V1BoardGroupAction.Forget -> {
                // I-199: the device read back no group under that scope: its place is free.
                if (match != null) return fail()
                // I-619: a place that could be read before and can't be now may still hold it.
                if (!state.unreadable.containsAll(unreadable)) return fail()
                onCleared(action.group.groupId, action.deleteChat)
                "Cleared. Its place on this device is free for another group."
            }
            is V1BoardGroupAction.Invite -> {
                if (match == null || !match.active || issued == null) return fail()
                "Invitation ready. It works once, for 3 minutes."
            }
            is V1BoardGroupAction.Join -> {
                val accepted = joinReview ?: return fail()
                "Your device accepted the invitation to ${accepted.label}. Joining finishes when " +
                    "your device reaches the group's administrator device."
            }
            else -> null
        }
        confirmed = discovered.toList()
        rosters.keys.retainAll(confirmed.map { it.scope }.toSet())
        val missed = unreadable.toSet()
        onListed(confirmed.map { it.summary }, missed.isEmpty())
        val startsJoin = intent is V1BoardGroupAction.Join
        if (startsJoin) joinNotice = message
        val invite = issued.takeIf { intent is V1BoardGroupAction.Invite }
        val created = match?.groupId?.takeIf { intent is V1BoardGroupAction.Create }
        clearTransaction()
        // I-501: what the device said stays while it holds the group. It administers a group it just created.
        val administers = (state.administers + listOfNotNull(created?.let { it to true }))
            .filterKeys { id -> confirmed.any { it.summary.groupId == id } }
        state = V1BoardGroupState(
            supported = true,
            available = true,
            canCreate = confirmed.size + missed.size < CompanionGroupConfigurationCodec.SLOT_COUNT,
            groups = confirmed.map { it.summary },
            unreadable = missed,
            notice = message,
            invite = invite,
            // An earlier join's result says nothing about the one that starts now.
            joinProgress = state.joinProgress?.takeUnless { startsJoin && it.finished },
            createdGroup = created,
            leaving = stillLeaving(),
            administers = administers,
        )
        administratorQueue.clear()
        confirmed.map { it.summary.groupId }.filterTo(administratorQueue) { it !in administers && asksAdministrator(it) }
        if (state.joinProgress != null) followJoin()
        changed()
        startPairs()
    }

    private fun fail(status: CompanionGroupStatus? = null) {
        // I-454 (2026-12-22 bench): right after End group the read that follows failed once (the device was still
        // rewriting the group's roster) and the page said "Couldn't read groups". A failed read of the groups, after
        // the change itself went through, is read again once from the first slot before the error shows. A refusal
        // from the device (UNAVAILABLE) is not read again.
        if (!readAgainUsed && intent != null && status != CompanionGroupStatus.UNAVAILABLE &&
            lastOperation == CompanionGroupOperation.READ_ROSTER
        ) {
            readAgainUsed = true
            pending = null
            discovered.clear()
            unreadable.clear()
            slot = onlySlot ?: 0
            readback = null
            readSlot()
            return
        }
        // The groups shown stay as they were; the next check or read asks again.
        if (intent == V1BoardGroupAction.Reread) return dropReread()
        val notice = when {
            intent is V1BoardGroupAction.Invite && status == CompanionGroupStatus.REFUSED ->
                "Your device can't invite to this group now. Only the administrator's device invites, " +
                    "and a group holds six people."
            intent is V1BoardGroupAction.Invite && status == CompanionGroupStatus.STALE ->
                "The group changed. Refresh groups and try again."
            intent is V1BoardGroupAction.Invite -> "Couldn't create the invitation. Refresh groups before trying again."
            // I-199: the device keeps message records for groups it held before, so a later rejoin stays safe.
            (intent is V1BoardGroupAction.Join || intent is V1BoardGroupAction.Create) &&
                status == CompanionGroupStatus.RECORDS_FULL -> GROUP_RECORDS_FULL
            // I-199 review: the device could not check its group storage (not the same as being full).
            (intent is V1BoardGroupAction.Join || intent is V1BoardGroupAction.Create) &&
                status == CompanionGroupStatus.UNAVAILABLE -> GROUP_STORAGE_UNAVAILABLE
            intent is V1BoardGroupAction.Forget && status == CompanionGroupStatus.REFUSED ->
                "Your device can't clear this group. Refresh groups and try again."
            intent is V1BoardGroupAction.Forget ->
                "Couldn't clear the group. Refresh groups and try again. If it still fails, update your device's software."
            intent is V1BoardGroupAction.Join && status == CompanionGroupStatus.STALE ->
                "This invitation was already used, has expired, or is for a group this device already has. " +
                    "Ask for a new one."
            intent is V1BoardGroupAction.Join && status == CompanionGroupStatus.REFUSED ->
                "Your device refused this invitation. It may be damaged or your own, or this device " +
                    "already has four groups."
            intent is V1BoardGroupAction.Join -> "Couldn't confirm the invitation. Refresh groups before trying again."
            intent is V1BoardGroupAction.Leave && status == CompanionGroupStatus.UNAVAILABLE -> GROUP_LEAVE_UNAVAILABLE
            intent is V1BoardGroupAction.Leave && status == CompanionGroupStatus.STALE ->
                "The group changed. Refresh groups and try again."
            intent is V1BoardGroupAction.Leave ->
                "Couldn't leave the group. Refresh groups and try again. If it still fails, update your device's software."
            intent is V1BoardGroupAction.Create || intent is V1BoardGroupAction.StopTrust ->
                "Couldn't confirm the group change. Refresh groups before trying again."
            status == CompanionGroupStatus.UNAVAILABLE ->
                "Your device can't manage groups right now."
            else -> "Couldn't read groups from your device. Try refreshing."
        }
        clearTransaction()
        joinRunning = false
        confirmed = emptyList()
        state = V1BoardGroupState(supported = true, notice = notice, administers = state.administers)
        changed()
    }

    /** I-425: a left group stays marked until a read shows it removed (or gone) from the device. */
    private fun stillLeaving(): Set<ULong> {
        leaving.retainAll { id -> confirmed.any { it.summary.groupId == id && it.summary.active } }
        return leaving.toSet()
    }

    private fun clearTransaction() {
        pending = null
        intent = null
        expectedScope = null
        discovered.clear()
        unreadable.clear()
        slot = 0
        readback = null
        lastOperation = null
        readAgainUsed = false
        inviteRead = null
        joinUpload = null
        joinReview = null
        beforeJoin = emptyList()
        onlySlot = null
        issued = null
    }


    private fun request(operation: CompanionGroupOperation, payload: ByteArray, announce: Boolean = false): Boolean {
        lastOperation = operation
        val exchange = allocate()
        if (exchange == null) {
            fail()
            return false
        }
        val request = Pending(exchange, operation)
        pending = request
        if (announce) changed()
        if (pending !== request || !isCurrent()) return false
        val written = try { send(exchange, payload) } catch (_: Exception) { false }
        if (!written && pending === request && isCurrent()) fail()
        return written
    }
}
