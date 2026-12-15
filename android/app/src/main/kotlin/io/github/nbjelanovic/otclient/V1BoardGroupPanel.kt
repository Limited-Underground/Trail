@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package io.github.nbjelanovic.otclient

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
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
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.compose.LocalLifecycleOwner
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
    var removing by remember(state, connected) { mutableStateOf<V1BoardGroupSummary?>(null) }
    // I-199 (D-307): a removed group's Clear asks first, on the same terms.
    var clearing by remember(state, connected) { mutableStateOf<V1BoardGroupSummary?>(null) }
    var actionDidNotStart by remember(state, connected) { mutableStateOf(false) }
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var location by remember(context, lifecycleOwner) { mutableStateOf<BoardGroupLocationSelection?>(null) }
    var permissionRequest by remember { mutableStateOf<BoardGroupLocationSelection?>(null) }
    var locationRefused by remember { mutableStateOf<V1BoardGroupSummary?>(null) }
    val permissionLauncher = if (locationAuthority != null) {
        rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
            val requested = permissionRequest
            permissionRequest = null
            if (requested != null && location === requested && requested.authority.isCurrent()) {
                requested.adapter.refresh()
            }
        }
    } else null

    val selection = location
    val selected = selection?.takeIf { current ->
        groups.any { it === current.group } && current.authority.isCurrent()
    }
    LaunchedEffect(selection, selected) {
        if (selection != null && selected == null && location === selection) {
            location = null
            permissionRequest = null
            selection.adapter.close()
        }
    }
    DisposableEffect(context, lifecycleOwner) {
        onDispose {
            location?.adapter?.close()
            location = null
            permissionRequest = null
        }
    }

    fun selectLocation(group: V1BoardGroupSummary) {
        if (!canChange || location != null || group.distrusted || group.locationRule !in 1..2 ||
            groups.none { it === group }
        ) return
        val authority = locationAuthority?.invoke(group)?.takeIf { it.isCurrent() }
        if (authority == null) {
            locationRefused = group
            return
        }
        locationRefused = null
        val picked = BoardGroupLocationSelection(group, authority, context, lifecycleOwner)
        location = picked
        picked.adapter.chooseShare()
    }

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
    LaunchedEffect(shareAfterJoin, groups, canChange, selection) {
        val id = shareAfterJoin ?: return@LaunchedEffect
        val group = groups.firstOrNull { it.groupId.toLong() == id && !it.distrusted } ?: return@LaunchedEffect
        if (canChange && selection == null) {
            shareAfterJoin = null
            selectLocation(group)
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
        state.joinProgress?.takeIf { currentRoster }?.let { V1BoardGroupJoinProgressCard(it) }
        state.invite?.takeIf { currentRoster }?.let { V1BoardGroupInviteCard(it) }
        groups.forEach { group ->
            V1BoardGroupRoster(
                group,
                nameOf(group),
                administrator = known[group.groupId]?.administrator,
                canChange = canChange,
                onInvite = { send(V1BoardGroupAction.Invite(group, nameOf(group))) },
                onAccept = { member ->
                    send(V1BoardGroupAction.AcceptMember(group, member))
                    if (!actionDidNotStart) watchPair = group.groupId to member.senderTag
                },
                onRemove = { removing = group },
                onClear = { clearing = group },
                onOpenChat = onOpenChat?.let { open -> { open(group) } },
            ) {
                if (!group.distrusted && group.locationRule in 1..2) {
                    if (selected != null && selected.group === group) {
                        BoardGroupLocationControls(
                            state = selected.state,
                            canRequestPermission = permissionLauncher != null && permissionRequest == null,
                            onShare = selected.adapter::chooseShare,
                            onResume = selected.adapter::resumeSharing,
                            onPermission = {
                                if (permissionLauncher != null && permissionRequest == null &&
                                    location === selected && selected.authority.isCurrent()
                                ) {
                                    selected.adapter.askPermission { permissions ->
                                        permissionRequest = selected
                                        permissionLauncher.launch(permissions)
                                    }
                                }
                            },
                            onSettings = {
                                if (location === selected && selected.authority.isCurrent()) {
                                    try {
                                        context.startActivity(Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS))
                                    } catch (_: ActivityNotFoundException) {
                                        selected.settingsUnavailable = true
                                    }
                                }
                            },
                            settingsUnavailable = selected.settingsUnavailable,
                            onStop = {
                                selected.adapter.stopSharing()
                                selected.adapter.close()
                                if (location === selected) location = null
                                if (permissionRequest === selected) permissionRequest = null
                            },
                        )
                    } else if (locationAuthority != null && selection == null) {
                        if (locationRefused === group) Text("Location sharing is unavailable for this group.")
                        OutlinedButton(onClick = { selectLocation(group) }, enabled = canChange) {
                            Text("Share my location")
                        }
                    }
                }
            }
        }
        if (locations != null && groups.any { !it.distrusted && it.locationRule in 1..2 }) {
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
                    send(V1BoardGroupAction.Create(rule.wireValue))
                },
            ) { Text("Create group") }
        }
        GroupScreenVariantContent()
    }

    removing?.takeIf { group -> canChange && !group.distrusted && groups.any { it === group } }?.let { group ->
        val name = nameOf(group)
        val delete = known[group.groupId]?.administrator == true
        AlertDialog(
            onDismissRequest = { removing = null },
            title = { Text(if (delete) "Delete $name?" else "Leave $name?") },
            text = {
                V1DialogText(
                    if (delete) "This removes the group from this device only. The other members keep it until " +
                        "they leave. You can't undo this."
                    else "Your device stops using this group and stops sharing your location with it. To come " +
                        "back, ask the administrator for a new invitation.",
                )
            },
            confirmButton = {
                TextButton(onClick = {
                    removing = null
                    send(V1BoardGroupAction.StopTrust(group))
                }) { Text(if (delete) "Delete group" else "Leave group") }
            },
            dismissButton = { TextButton(onClick = { removing = null }) { Text("Cancel") } },
        )
    }
    clearing?.takeIf { group -> canChange && group.distrusted && groups.any { it === group } }?.let { group ->
        AlertDialog(
            onDismissRequest = { clearing = null },
            title = { Text("Clear ${nameOf(group)}?") },
            text = { V1DialogText(GROUP_CLEAR_TEXT) },
            confirmButton = {
                TextButton(onClick = {
                    clearing = null
                    send(V1BoardGroupAction.Forget(group))
                }) { Text("Clear") }
            },
            dismissButton = { TextButton(onClick = { clearing = null }) { Text("Cancel") } },
        )
    }
}

/** I-199 (D-307): what Clear does, in the confirmation. */
internal const val GROUP_CLEAR_TEXT = "Your device forgets this group and frees its place for another group."

private class V1GroupNameEntry(val name: String?, val administrator: Boolean?)

private class BoardGroupLocationSelection(
    val group: V1BoardGroupSummary,
    val authority: V1GroupLocationAuthority,
    context: Context,
    lifecycleOwner: LifecycleOwner,
) {
    var state by mutableStateOf(PhoneLocationState.OFF)
        private set
    var settingsUnavailable by mutableStateOf(false)

    val adapter = AndroidV1ForegroundLocation(
        context,
        lifecycleOwner,
        boardBinding = { authority.binding.takeIf { authority.isCurrent() } },
        board = authority.board,
        onStateChanged = { state = it },
    )
}

@Composable
private fun BoardGroupLocationControls(
    state: PhoneLocationState,
    canRequestPermission: Boolean,
    onShare: () -> Unit,
    onResume: () -> Unit,
    onPermission: () -> Unit,
    onSettings: () -> Unit,
    settingsUnavailable: Boolean,
    onStop: () -> Unit,
) {
    FlowRow(
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        when (state) {
            PhoneLocationState.OFF -> OutlinedButton(onClick = onShare) { Text("Share my location") }
            PhoneLocationState.ALLOW_PHONE_LOCATION ->
                OutlinedButton(onClick = onPermission, enabled = canRequestPermission) { Text(state.label) }
            PhoneLocationState.TURN_ON_PHONE_LOCATION ->
                OutlinedButton(onClick = onSettings) { Text(state.label) }
            PhoneLocationState.PAUSED -> OutlinedButton(onClick = onResume) { Text("Resume sharing") }
            else -> Unit
        }
        TextButton(onClick = onStop) { Text("Stop sharing") }
    }
    when {
        settingsUnavailable && state == PhoneLocationState.TURN_ON_PHONE_LOCATION ->
            Text("Open phone settings to turn on location.")
        state == PhoneLocationState.PAUSED || state == PhoneLocationState.WAITING_FOR_FIX ||
            state == PhoneLocationState.SHARING -> Text(state.label)
    }
}

private enum class V1BoardGroupLocation(val wireValue: Int, val label: String, val description: String) {
    OFF(0, "Off", "Nobody shares their location."),
    PREFERRED(1, "Preferred", "People choose when they join, and can change it later."),
    REQUIRED(2, "Required", "Everyone shares their location to join."),
}

/** One line per member. The device keeps no public names yet (D-229), so members show as the device lists them. */
internal fun groupMemberLine(member: V1BoardGroupMember, thisPhoneAdministers: Boolean?): String = when {
    member.administrator && thisPhoneAdministers == true -> "You · Administrator"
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
    onInvite: () -> Unit,
    onAccept: (V1BoardGroupMember) -> Unit,
    onRemove: () -> Unit,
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
            OutlinedButton(enabled = canChange, onClick = onRemove) {
                Text(if (administrator == true) "Delete group" else "Leave group")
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
    val state = groups.firstOrNull { it.groupId == groupId && !it.distrusted }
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
        state.groups.none { it.groupId == progress.groupId && !it.distrusted }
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
    CompanionGroupJoinStep.CANCELLED -> "The join was cancelled. Nobody was added."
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

/** What joining means under the group's location rule (requirement 6). */
internal fun joinRuleText(rule: Int): String = when (rule) {
    0 -> "Location sharing is off in this group."
    1 -> "People in this group are asked to share their location. You can join either way and change it later."
    2 -> "This group requires location sharing. Your location is shared with the group while MeshTrail is open. " +
        "To join, agree and let your phone find its GPS position."
    else -> "This group's location rule is unknown."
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
                Text(joinRuleText(invite.locationRule))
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
