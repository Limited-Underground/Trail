@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupInvite
import io.github.nbjelanovic.otprotocol.CompanionGroupJoinStep
import io.github.nbjelanovic.otprotocol.CompanionGroupPairState
import kotlinx.coroutines.delay

@Composable
internal fun V1BoardGroupPanel(
    state: V1BoardGroupState,
    connected: Boolean,
    onAction: (V1BoardGroupAction) -> Boolean,
    locationAuthority: ((V1BoardGroupSummary) -> V1GroupLocationAuthority?)? = null,
    /** Where group members are, from the device (task 4, D-221 Q-6b). */
    locations: GroupLocationSnapshot? = null,
    /** Task 5: opens the group's chat in Messages; null while the device can't send group messages. */
    onOpenChat: ((V1BoardGroupSummary) -> Unit)? = null,
    confirmationContent: @Composable () -> Unit = {},
) {
    val canRead = connected && !state.busy
    val currentRoster = connected && state.supported && state.available
    val canChange = currentRoster && !state.busy
    val groups = if (currentRoster) state.groups else emptyList()
    var rule by rememberSaveable { mutableStateOf(V1BoardGroupLocation.OFF) }
    // Group names live on this phone until the device can keep them (D-229).
    val names = rememberV1GroupNames()
    var namesChanged by remember { mutableIntStateOf(0) }
    val known = remember(groups, namesChanged) {
        groups.associate { it.groupId to V1GroupNameEntry(names.name(it.groupId), names.administrator(it.groupId)) }
    }
    fun nameOf(group: V1BoardGroupSummary) = known[group.groupId]?.name ?: V1GroupNameRules.FALLBACK
    var newName by rememberSaveable { mutableStateOf("") }
    var pendingName by rememberSaveable { mutableStateOf<String?>(null) }
    // After a join with sharing chosen, sharing starts once the group shows on the device.
    var shareAfterJoin by rememberSaveable { mutableStateOf<Long?>(null) }
    // A confirmation never moves to a different attachment or roster snapshot.
    // I-426, I-425 (2026-12-18 bench): the dialogs were tied to the whole group state, so the join-progress and
    // pair-state reads every few seconds (which change no group) closed them; Clear on an ended group then did
    // nothing. They now follow the group itself (slot, ID and roster version): a read that keeps the group keeps the
    // dialog, a different roster or a new connection still closes it.
    var removingKey by remember(connected) { mutableStateOf<V1GroupDialogKey?>(null) }
    val removing = removingKey?.let { key -> groups.firstOrNull(key::matches) }
    // I-199 (D-307): a removed group's Clear asks first, on the same terms.
    var clearingKey by remember(connected) { mutableStateOf<V1GroupDialogKey?>(null) }
    val clearing = clearingKey?.let { key -> groups.firstOrNull(key::matches) }
    var actionDidNotStart by remember(state, connected) { mutableStateOf(false) }
    fun send(action: V1BoardGroupAction) {
        actionDidNotStart = !onAction(action)
    }

    // The name typed at Create is kept once the device confirms the new group.
    LaunchedEffect(state.createdGroup) {
        val id = state.createdGroup
        val name = pendingName
        if (id != null && name != null) {
            if (names.save(id, name, administrator = true)) newName = ""
            pendingName = null
            namesChanged++
        }
    }
    val latestLocationAuthority by rememberUpdatedState(locationAuthority)
    LaunchedEffect(shareAfterJoin, groups, canChange) {
        val id = shareAfterJoin ?: return@LaunchedEffect
        val group = groups.firstOrNull { it.groupId.toLong() == id && it.active } ?: return@LaunchedEffect
        if (!canChange || group.locationRule !in 1..2) return@LaunchedEffect
        // Asked again each second until the device's link can take it; D-286: the device then keeps it on.
        while (true) {
            val authority = latestLocationAuthority?.invoke(group)?.takeIf { it.isCurrent() }
            if (authority != null) {
                shareAfterJoin = null
                authority.board.shareOn {}
                break
            }
            delay(1_000)
        }
    }

    // The tab reads the device's groups by itself when it opens or the device connects, and again
    // when a join finishes so the new member shows. A read drops a live invitation, so returning to
    // the tab while one is shown leaves it in place.
    val latestAction by rememberUpdatedState(onAction)
    val latestBusy by rememberUpdatedState(state.busy)
    val latestInvite by rememberUpdatedState(state.invite)
    val joined = state.joinProgress?.step == CompanionGroupJoinStep.JOINED
    val latestJoinedMissing by rememberUpdatedState(joinedGroupMissing(state))
    // I-264: while the groups are read again after this device joined, the tab never says it is in no group.
    var readingJoined by remember { mutableStateOf(false) }
    LaunchedEffect(connected, joined) {
        if (!connected) return@LaunchedEffect
        val live = latestInvite?.let { System.currentTimeMillis() < it.expiresAtMs } == true
        if (live && !joined) return@LaunchedEffect
        if (!joined) {
            repeat(AUTO_REFRESH_TRIES) {
                if (!latestBusy && latestAction(V1BoardGroupAction.Refresh)) return@LaunchedEffect
                delay(AUTO_REFRESH_RETRY_MS)
            }
            return@LaunchedEffect
        }
        // I-264: a finished join reads the groups again until the new group shows. Another request may
        // hold the device's lane for a while, and a read may come back before the device lists the group.
        readingJoined = true
        try {
            var read = false
            repeat(JOINED_REFRESH_TRIES) {
                if (read && !latestJoinedMissing) return@LaunchedEffect
                if (!latestBusy && (!read || latestJoinedMissing) && latestAction(V1BoardGroupAction.Refresh)) {
                    read = true
                    delay(JOINED_REFRESH_PAUSE_MS)
                } else delay(AUTO_REFRESH_RETRY_MS)
            }
        } finally {
            readingJoined = false
        }
    }

    // F8 step 2e: while an invite is live, a join was just accepted, or the
    // device reports a join under way, ask the device every 2 seconds.
    var watchJoinUntil by remember { mutableLongStateOf(0L) }
    val invite = state.invite
    val watching = connected && currentRoster &&
        (invite != null || state.joinProgress?.active == true || watchJoinUntil > 0L)
    LaunchedEffect(watching, invite) {
        while (watching) {
            val now = System.currentTimeMillis()
            if (watchJoinUntil in 1 until now) watchJoinUntil = 0L
            if (invite != null && now >= invite.expiresAtMs && state.joinProgress?.active != true &&
                watchJoinUntil == 0L
            ) break
            onAction(V1BoardGroupAction.JoinProgress)
            delay(JOIN_PROGRESS_POLL_MS)
        }
    }
    // I-159 (D-260 part 4): after an Accept, the pair states are read again by
    // themselves: every 3 seconds until that member shows Connected (or
    // Failed), or 30 seconds have passed. Refresh still reads them at any time.
    var watchPair by remember { mutableStateOf<Pair<ULong, String>?>(null) }
    val latestGroups by rememberUpdatedState(groups)
    LaunchedEffect(watchPair, connected) {
        val (groupId, tag) = watchPair ?: return@LaunchedEffect
        if (!connected) return@LaunchedEffect
        val until = System.currentTimeMillis() + PAIR_WATCH_MS
        while (System.currentTimeMillis() < until) {
            delay(PAIR_POLL_MS)
            if (pairWatchDone(latestGroups, groupId, tag)) break
            if (!latestBusy) latestAction(V1BoardGroupAction.PairStates)
        }
        watchPair = null
    }

    // The join check compares codes on two device screens (D-221 Q-13).
    V1KeepScreenOnWhile(watching)

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Text("Groups", style = MaterialTheme.typography.headlineMedium, modifier = Modifier.semantics { heading() })
        val notice = state.notice ?: when {
            !connected -> "Connect to your device to see groups."
            state.busy -> "Waiting for your device."
            !currentRoster -> "Reading groups from your device."
            readingJoined && joinedGroupMissing(state) -> "Reading the new group from your device."
            groups.isEmpty() -> "You're not in a group yet. Create one or join one below."
            else -> null
        }
        notice?.let { Text(it) }
        if (actionDidNotStart) Text(GROUP_ACTION_NOT_STARTED)
        OutlinedButton(onClick = { send(V1BoardGroupAction.Refresh) }, enabled = canRead) {
            Text("Refresh groups")
        }
        confirmationContent()
        state.joinProgress?.takeIf { currentRoster && joinNoteShown(state, readingJoined) }?.let { V1BoardGroupJoinProgressCard(it) }
        state.invite?.takeIf { currentRoster }?.let { V1BoardGroupInviteCard(it) }
        groups.forEach { group ->
            V1BoardGroupRoster(
                group,
                nameOf(group),
                administrator = known[group.groupId]?.administrator,
                canChange = canChange,
                leaving = group.groupId in state.leaving,
                onInvite = { send(V1BoardGroupAction.Invite(group, nameOf(group))) },
                onAccept = { member ->
                    send(V1BoardGroupAction.AcceptMember(group, member))
                    if (!actionDidNotStart) watchPair = group.groupId to member.senderTag
                },
                onRemove = { removingKey = V1GroupDialogKey(group) },
                // D-340: while the leave waits for the administrator's device, stop here at once (Stop Trust); the
                // device keeps sending the leave, so the administrator still removes this one when next in range.
                onStopHere = { send(V1BoardGroupAction.StopTrust(group)) },
                onClear = { clearingKey = V1GroupDialogKey(group) },
                onOpenChat = onOpenChat?.let { open -> { open(group) } },
            ) {
                if (group.active && group.locationRule in 1..2 && locationAuthority != null) {
                    // D-286 to D-291: the device keeps this group's sharing until the person turns it off; an admin's
                    // Off clears it and the person turns it on again.
                    val id = group.groupId
                    val share = rememberV1LocationShare(id) {
                        groups.firstOrNull { it.groupId == id }?.let { locationAuthority(it) }
                    }
                    V1LocationShareControls(share, connected = currentRoster, chat = false)
                }
            }
        }
        if (locations != null && groups.any { it.active && it.locationRule in 1..2 }) {
            V1GroupWhereSection(locations)
        }
        if (currentRoster && state.canCreate) V1BoardGroupJoin(canChange) { request ->
            // Never relabel a group this phone's device administers.
            if (names.administrator(request.invite.groupId) != true &&
                names.save(request.invite.groupId, request.invite.label, administrator = false)
            ) namesChanged++
            // Each join sets the choice afresh, so an earlier "Share and join" never carries over.
            shareAfterJoin = if (request.share) request.invite.groupId.toLong() else null
            watchJoinUntil = System.currentTimeMillis() + JOIN_WATCH_MS
            send(V1BoardGroupAction.Join(request.bytes))
        }
        if (currentRoster && state.canCreate) {
            Text("Create a group", style = MaterialTheme.typography.titleMedium, modifier = Modifier.semantics { heading() })
            val tooLong = V1GroupNameRules.tooLong(newName)
            val typed = newName.trim().let { it.codePointCount(0, it.length) }
            OutlinedTextField(
                value = newName,
                onValueChange = { newName = V1GroupNameRules.limit(it) },
                label = { Text("Group name") },
                supportingText = {
                    Text(if (tooLong) "Use a shorter name." else "$typed/${V1GroupNameRules.MAX_CHARS}")
                },
                isError = tooLong,
                singleLine = true,
                enabled = canChange,
                modifier = Modifier.fillMaxWidth(),
            )
            Text("New group's location rule")
            Column(Modifier.selectableGroup()) {
                V1BoardGroupLocation.entries.forEach { option ->
                    Row(
                        Modifier.fillMaxWidth().selectable(
                            selected = rule == option,
                            enabled = canChange,
                            role = Role.RadioButton,
                            onClick = { rule = option },
                        ).padding(vertical = 6.dp),
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        RadioButton(selected = rule == option, onClick = null, enabled = canChange)
                        Column {
                            Text(option.label)
                            Text(option.description, style = MaterialTheme.typography.bodySmall)
                        }
                    }
                }
            }
            Text("You will be the group's administrator. A group holds up to six people.")
            Button(
                enabled = canChange && V1GroupNameRules.clean(newName) != null,
                onClick = {
                    pendingName = V1GroupNameRules.clean(newName)
                    // I-158: the device keeps the name in the signed roster, so every member sees it.
                    send(V1BoardGroupAction.Create(rule.wireValue, pendingName))
                },
            ) { Text("Create group") }
        }
        GroupScreenVariantContent()
    }

    removing?.takeIf { group -> canChange && group.active }?.let { group ->
        val name = nameOf(group)
        // I-158 / D-231: the administrator ends the group for everyone; a member leaves it.
        val end = known[group.groupId]?.administrator == true
        AlertDialog(
            onDismissRequest = { removingKey = null },
            title = { Text(if (end) "End $name for everyone?" else "Leave $name?") },
            text = { V1DialogText(if (end) GROUP_END_TEXT else GROUP_LEAVE_TEXT) },
            confirmButton = {
                TextButton(onClick = {
                    removingKey = null
                    // I-425 / D-337: a member's Leave goes to the administrator's device, which takes it off the roster.
                    send(if (end) V1BoardGroupAction.EndGroup(group) else V1BoardGroupAction.Leave(group))
                }) { Text(if (end) GROUP_END else "Leave group") }
            },
            dismissButton = { TextButton(onClick = { removingKey = null }) { Text("Cancel") } },
        )
    }
    clearing?.takeIf { group -> canChange && !group.active }?.let { group ->
        AlertDialog(
            onDismissRequest = { clearingKey = null },
            title = { Text("Clear ${nameOf(group)}?") },
            // #485 review: an ended group this device ran is still being told to members not reached yet.
            text = {
                V1DialogText(if (group.ended && known[group.groupId]?.administrator == true) GROUP_CLEAR_ENDED_TEXT
                             else GROUP_CLEAR_TEXT)
            },
            confirmButton = {
                TextButton(onClick = {
                    clearingKey = null
                    send(V1BoardGroupAction.Forget(group))
                }) { Text("Clear") }
            },
            dismissButton = { TextButton(onClick = { clearingKey = null }) { Text("Cancel") } },
        )
    }
}

/** I-426: which group a Leave, End or Clear dialog is about: the same place, group and roster version. */
internal data class V1GroupDialogKey(val slot: Int, val groupId: ULong, val version: UInt) {
    constructor(group: V1BoardGroupSummary) : this(group.slot, group.groupId, group.version)
    fun matches(group: V1BoardGroupSummary) = group.slot == slot && group.groupId == groupId && group.version == version
}

/** I-199 (D-307): what Clear does, in the confirmation. */
internal const val GROUP_CLEAR_TEXT = "Your device forgets this group and frees its place for another group."
/**
 * #485 review: Clear on a group this device ended. Its device tells each member only when they reach it, and the
 * device cannot yet say who was told, so it warns.
 */
internal const val GROUP_CLEAR_ENDED_TEXT = "Members whose devices have not reached yours since you ended the group " +
    "still have it and don't know it has ended. Clearing stops telling them. If you can, wait until each member " +
    "has been near you. Your device then forgets this group and frees its place for another group."

/** I-158 / D-231: the administrator's device ends the group for everyone. */
internal const val GROUP_END = "End group"
internal const val GROUP_END_TEXT = "Every member's device is told the group has ended the next time it reaches yours. " +
    "Messages and location sharing stop for everyone. You can't undo this."
internal const val GROUP_LEAVE_TEXT = "Your device tells the administrator's device that you left, and it takes you " +
    "off the group. Then your device stops using this group and stops sharing your location with it. To come back, " +
    "ask the administrator for a new invitation."
internal const val GROUP_ENDED_NOTICE = "Group ended. Each member's device is told when it next reaches yours."
/** On the group's card once it has ended: on the administrator's phone, and on a member's. */
internal const val GROUP_ENDED_BY_YOU = "You ended this group. Members' devices are told when they reach yours. " +
    "Clear it when you no longer need it."
internal const val GROUP_ENDED_BY_ADMIN = "The administrator ended this group."
/** In the group's chat once it has ended. */
internal const val GROUP_ENDED_CHAT = "The administrator ended this group. Nothing more can be sent."

private class V1GroupNameEntry(val name: String?, val administrator: Boolean?)

private enum class V1BoardGroupLocation(val wireValue: Int, val label: String, val description: String) {
    OFF(0, "Off", "Nobody shares their location."),
    PREFERRED(1, "Preferred", "People choose when they join, and can change it later."),
    REQUIRED(2, "Required", "Everyone shares their location to join."),
}

/** One line per member, by the public name the device keeps in the roster (I-158). */
internal fun groupMemberLine(member: V1BoardGroupMember, thisPhoneAdministers: Boolean?): String = when {
    member.administrator && thisPhoneAdministers == true -> "You · Administrator"
    member.administrator && member.alias.isNotBlank() -> "${member.alias} · Administrator"
    member.administrator -> "Administrator"
    else -> member.alias
}

/**
 * I-159: whether this device can reach a member now, in plain words; empty when the device didn't
 * say (an older device, a group of two, or not read yet).
 */
internal fun groupPairText(state: CompanionGroupPairState?): String = when (state) {
    CompanionGroupPairState.CONNECTED -> "Connected"
    CompanionGroupPairState.NEEDS_YOUR_OK -> "New member · accept to connect your devices"
    CompanionGroupPairState.WAITING -> "Not connected yet · waiting for their device"
    CompanionGroupPairState.CONNECTING -> "Connecting"
    CompanionGroupPairState.FAILED -> "Not connected yet · your device keeps trying"
    CompanionGroupPairState.NONE, null -> ""
}

@Composable
private fun V1BoardGroupRoster(
    group: V1BoardGroupSummary,
    name: String,
    administrator: Boolean?,
    canChange: Boolean,
    leaving: Boolean = false,
    onInvite: () -> Unit,
    onAccept: (V1BoardGroupMember) -> Unit,
    onRemove: () -> Unit,
    onStopHere: () -> Unit = {},
    onClear: () -> Unit,
    onOpenChat: (() -> Unit)?,
    locationContent: @Composable () -> Unit,
) {
    val location = V1BoardGroupLocation.entries.firstOrNull { it.wireValue == group.locationRule }?.label ?: "Unknown"
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(name, style = MaterialTheme.typography.titleMedium, modifier = Modifier.semantics { heading() })
            if (group.distrusted) {
                Text("Removed from this device.")
                // I-199 (D-307): its place on the device is freed for another group.
                OutlinedButton(enabled = canChange, onClick = onClear) { Text("Clear") }
                return@Column
            }
            if (group.ended) {
                // I-158 / D-231: ended for everyone; Clear frees its place (and stops telling the members).
                Text(if (administrator == true) GROUP_ENDED_BY_YOU else GROUP_ENDED_BY_ADMIN)
                OutlinedButton(enabled = canChange, onClick = onClear) { Text("Clear") }
                return@Column
            }
            // I-151: the group's rule, the new-group choice and this device's status are labelled apart.
            Text("Group rule: location sharing ${location.lowercase()}")
            if (onOpenChat != null) Button(onClick = onOpenChat) { Text("Open group chat") }
            Text("Members (${group.members.size} of $MAX_GROUP_MEMBERS)", style = MaterialTheme.typography.titleSmall)
            group.members.forEach { member ->
                val pair = groupPairText(member.pairState)
                Text(if (pair.isEmpty()) groupMemberLine(member, administrator)
                else "${groupMemberLine(member, administrator)} · $pair")
                // I-159 / D-059: one tap lets this device pair with a member who joined after it.
                if (member.pairState == CompanionGroupPairState.NEEDS_YOUR_OK) {
                    OutlinedButton(enabled = canChange, onClick = { onAccept(member) }) { Text("Accept ${member.alias}") }
                }
            }
            // Only the administrator's device can invite; a member's phone hides the button.
            if (administrator != false) {
                if (group.members.size < MAX_GROUP_MEMBERS) {
                    Button(enabled = canChange, onClick = onInvite) { Text("Invite someone") }
                } else {
                    Text("This group is full.")
                }
            }
            locationContent()
            // I-425: a leave the device took waits until the administrator's device takes this one off the group.
            if (leaving) {
                Text(stringResource(R.string.group_leaving))
                TextButton(enabled = canChange, onClick = onStopHere) { Text(stringResource(R.string.group_stop_here_now)) }
            } else OutlinedButton(enabled = canChange, onClick = onRemove) {
                Text(if (administrator == true) GROUP_END else "Leave group")
            }
        }
    }
}

private const val MAX_GROUP_MEMBERS = 6
private const val PAIR_POLL_MS = 3_000L
private const val PAIR_WATCH_MS = 30_000L

/**
 * I-159: the automatic pair-state reads after an Accept stop once that member is connected or failed
 * (an unknown state, or groups still being read, keeps them going until the 30 seconds pass).
 */
internal fun pairWatchDone(groups: List<V1BoardGroupSummary>, groupId: ULong, tag: String): Boolean {
    val state = groups.firstOrNull { it.groupId == groupId && it.active }
        ?.members?.firstOrNull { it.senderTag == tag }?.pairState ?: return false
    return state == CompanionGroupPairState.CONNECTED || state == CompanionGroupPairState.FAILED
}
private const val JOIN_PROGRESS_POLL_MS = 2_000L
private const val JOIN_WATCH_MS = 300_000L
private const val AUTO_REFRESH_TRIES = 5
private const val AUTO_REFRESH_RETRY_MS = 1_000L
private const val JOINED_REFRESH_TRIES = 30
private const val JOINED_REFRESH_PAUSE_MS = 3_000L

/**
 * I-264: this device has joined a group (it is the one joining, not the administrator's device) and the
 * groups read from the device don't list that group yet.
 */
internal fun joinedGroupMissing(state: V1BoardGroupState): Boolean {
    val progress = state.joinProgress ?: return false
    return progress.step == CompanionGroupJoinStep.JOINED && !progress.admin &&
        state.groups.none { it.groupId == progress.groupId && it.active }
}

/**
 * I-395 (2026-12-16 bench): the device keeps reporting its last join as Joined after that group was left and cleared,
 * so the "Joining a group / Joined" note stayed. A Joined note shows while the new group is being read, and after
 * that only while its group is still on the device.
 */
internal fun joinNoteShown(state: V1BoardGroupState, readingJoined: Boolean): Boolean {
    val progress = state.joinProgress ?: return false
    if (progress.step != CompanionGroupJoinStep.JOINED || readingJoined) return true
    return state.groups.any { it.groupId == progress.groupId && !it.distrusted }
}

/** What the person should do now, in plain words. The values to compare stay on the device's screen. */
internal fun joinProgressText(progress: V1BoardGroupJoinProgress): String = when (progress.step) {
    CompanionGroupJoinStep.NONE -> ""
    CompanionGroupJoinStep.WAITING ->
        if (progress.admin) "Waiting for the person joining. Keep the two devices near each other."
        else "Looking for the group administrator's device. Keep the two devices near each other."
    // D-271: the scanned invitation is the consent; the devices check each other by themselves.
    CompanionGroupJoinStep.REVIEW_IDS, CompanionGroupJoinStep.REVIEW_CODE ->
        "The devices are checking each other. Nothing to press. Keep the two devices near each other."
    CompanionGroupJoinStep.WAITING_PEER -> "Checked on this device. Waiting for the other device."
    CompanionGroupJoinStep.JOINED ->
        if (progress.admin) "The new member was added to the group. Check who joined in the member list."
        else "Joined. Your device is now in the group."
    CompanionGroupJoinStep.SAVING -> "Saving the group on your device."
    // I-432 (2026-12-20 bench): the administrator's device had no room for the new pair's keys and stopped the join;
    // the device reports only that it stopped, not why, so the likely reasons and the next step are given.
    CompanionGroupJoinStep.CANCELLED ->
        if (progress.admin) "The join didn't happen. Nobody was added. Your device stopped it: it may have no room " +
            "for another member's keys, or the join was cancelled. Clear an ended or removed group to make room, " +
            "then make a new invitation."
        else "The join didn't happen. You were not added to the group. One of the devices stopped it: the " +
            "administrator's device may have no room for another member, or the join was cancelled. Ask the " +
            "administrator for a new invitation."
    CompanionGroupJoinStep.FAILED -> "The join didn't finish. Ask for a new invitation and try again."
}

@Composable
private fun V1BoardGroupJoinProgressCard(progress: V1BoardGroupJoinProgress) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(if (progress.admin) "Adding a member" else "Joining a group",
                style = MaterialTheme.typography.titleMedium, modifier = Modifier.semantics { heading() })
            Text(joinProgressText(progress))
        }
    }
}

/** "2:41 left" for an invitation that works for three minutes. */
internal fun inviteTimeLeft(remainingMs: Long): String {
    val seconds = ((remainingMs + 999) / 1_000).coerceAtLeast(0)
    return "%d:%02d left".format(java.util.Locale.ROOT, seconds / 60, seconds % 60)
}

@Composable
private fun V1BoardGroupInviteCard(invite: V1BoardGroupInvite) {
    val qr = V1InviteQrBinding.current
    var now by remember(invite) { mutableLongStateOf(System.currentTimeMillis()) }
    LaunchedEffect(invite) {
        while (now < invite.expiresAtMs) {
            delay(1_000)
            now = System.currentTimeMillis()
        }
    }
    val remaining = invite.expiresAtMs - now
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Invitation to ${invite.label}", style = MaterialTheme.typography.titleMedium,
                modifier = Modifier.semantics { heading() })
            if (remaining <= 0) {
                Text("This invitation has expired. Tap Invite someone to make a new one.")
                return@Column
            }
            Text("Works once, while your device stays on. ${inviteTimeLeft(remaining)}")
            val matrix = qr?.matrix(invite.code)
            if (matrix != null) {
                // D-271: the QR is the consent to join; it cannot be screenshotted or recorded.
                V1SecureWhileShown()
                V1InviteQrImage(matrix)
                Text("Let the person joining scan this code. One person can join with it. Nothing to press on the devices.")
            } else {
                Text("Invite code. Send it to the person joining, then they paste it under Join a group.")
                SelectionContainer { Text(invite.code, style = MaterialTheme.typography.bodySmall) }
            }
        }
    }
}

@Composable
private fun V1InviteQrImage(matrix: Array<BooleanArray>) {
    val size = matrix.size
    androidx.compose.foundation.Canvas(Modifier.fillMaxWidth().padding(16.dp).height(240.dp)) {
        val cell = minOf(this.size.width, this.size.height) / (size + 8)
        val left = (this.size.width - cell * size) / 2
        val top = (this.size.height - cell * size) / 2
        drawRect(androidx.compose.ui.graphics.Color.White)
        matrix.forEachIndexed { y, row ->
            row.forEachIndexed { x, dark ->
                if (dark) drawRect(
                    androidx.compose.ui.graphics.Color.Black,
                    topLeft = androidx.compose.ui.geometry.Offset(left + x * cell, top + y * cell),
                    size = androidx.compose.ui.geometry.Size(cell, cell),
                )
            }
        }
    }
}

/** A reviewed invitation and the person's location choice. */
internal class V1GroupJoinRequest(bytes: ByteArray, val invite: CompanionGroupInvite, val share: Boolean) {
    private val owned = bytes.copyOf()
    val bytes: ByteArray get() = owned.copyOf()
    override fun toString() = "V1GroupJoinRequest(share=$share, fields=redacted)"
}

/**
 * What joining means under the group's location rule (requirement 6). I-428 (2026-12-18 bench): the Required text said
 * the location is shared "while MeshTrail is open"; the device keeps sharing while the app is closed (D-286) until the
 * person turns it off or leaves. Now in every language the app has.
 */
@androidx.annotation.StringRes
internal fun joinRuleText(rule: Int): Int = when (rule) {
    0 -> R.string.group_join_rule_off
    1 -> R.string.group_join_rule_preferred
    2 -> R.string.group_join_rule_required
    else -> R.string.group_join_rule_unknown
}

@Composable
internal fun V1BoardGroupJoin(canChange: Boolean, onJoin: (V1GroupJoinRequest) -> Unit) {
    // D-219: a pasted one-time invite code survives a rotation in memory only.
    var text by rememberAcrossRotation { "" }
    var reviewing by remember { mutableStateOf<Pair<ByteArray, CompanionGroupInvite>?>(null) }
    var invalid by remember { mutableStateOf(false) }
    val qr = V1InviteQrBinding.current
    fun review(code: String) {
        val bytes = V1InviteCodeText.decode(code)
        val invite = bytes?.let { CompanionGroupConfigurationCodec.decodeInvite(it) }
        invalid = invite == null
        reviewing = if (bytes != null && invite != null) bytes to invite else null
    }
    Text("Join a group", style = MaterialTheme.typography.titleMedium, modifier = Modifier.semantics { heading() })
    // I-200: the scanned code waits on the scanner binding, not on this card, so it is reviewed
    // even if the card left the screen while the scanner was open.
    val scannedCode = qr?.scanned
    LaunchedEffect(qr, scannedCode) {
        if (scannedCode != null) qr?.takeScanned()?.let(::review)
    }
    if (qr != null) {
        OutlinedButton(enabled = canChange, onClick = { qr.scan { } }) {
            Text("Scan invitation")
        }
    }
    OutlinedTextField(
        value = text,
        onValueChange = { text = it; invalid = false },
        label = { Text("Invite code") },
        // A pasted code is long; one line keeps the field from growing taller than the screen.
        singleLine = true,
        enabled = canChange,
        modifier = Modifier.fillMaxWidth(),
    )
    if (invalid) Text("That isn't a MeshTrail invite code.")
    Button(enabled = canChange && text.isNotBlank(), onClick = { review(text) }) { Text("Review invitation") }
    reviewing?.let { (bytes, invite) ->
        V1GroupJoinDialog(invite, canChange, onDismiss = { reviewing = null }) { share ->
            reviewing = null
            text = ""
            onJoin(V1GroupJoinRequest(bytes, invite, share))
        }
    }
}

/** Joining follows the group's location rule (designed in `V1GroupScreens`): refusing never joins. */
@Composable
private fun V1GroupJoinDialog(
    invite: CompanionGroupInvite,
    canChange: Boolean,
    onDismiss: () -> Unit,
    onJoin: (share: Boolean) -> Unit,
) {
    val required = invite.locationRule == 2
    var agreed by remember(invite) { mutableStateOf(false) }
    val gps = rememberV1PhoneGps(active = required && agreed)
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Join ${invite.label}?") },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(stringResource(joinRuleText(invite.locationRule)))
                if (required && agreed) {
                    when (gps.state) {
                        V1PhoneGpsState.ALLOW -> {
                            Text("Allow phone location to continue.")
                            OutlinedButton(onClick = gps.askPermission) { Text("Allow phone location") }
                        }
                        V1PhoneGpsState.TURN_ON -> {
                            Text("Turn on phone location to continue.")
                            OutlinedButton(onClick = gps.openSettings) { Text("Turn on phone location") }
                        }
                        V1PhoneGpsState.OFF, V1PhoneGpsState.WAITING -> Text("Waiting for phone GPS.")
                        V1PhoneGpsState.READY -> Text("Your phone found its position.")
                    }
                }
            }
        },
        confirmButton = {
            Column(horizontalAlignment = Alignment.End) {
                when (invite.locationRule) {
                    1 -> {
                        TextButton(enabled = canChange, onClick = { onJoin(true) }) { Text("Share and join") }
                        TextButton(enabled = canChange, onClick = { onJoin(false) }) { Text("Join without sharing") }
                    }
                    2 -> if (!agreed) {
                        TextButton(enabled = canChange, onClick = { agreed = true }) { Text("Agree to share") }
                    } else {
                        TextButton(enabled = canChange && gps.state == V1PhoneGpsState.READY, onClick = { onJoin(true) }) {
                            Text("Join group")
                        }
                    }
                    0 -> TextButton(enabled = canChange, onClick = { onJoin(false) }) { Text("Join group") }
                    else -> Unit
                }
                TextButton(onClick = onDismiss) { Text("Cancel") }
            }
        },
    )
}
