@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package io.github.nbjelanovic.otclient

import androidx.activity.compose.LocalActivity
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.Checkbox
import androidx.compose.material3.HorizontalDivider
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
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LifecycleEventEffect
import io.github.nbjelanovic.otprotocol.CompanionFeature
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
    /** Visual Batch 2 item 2.9 (D-349 Q4): this phone's chats outside a group, so a member's page offers "Message". */
    directChats: List<V1DirectChatEntry> = emptyList(),
    /** Opens a chat outside a group in Messages; null leaves "Message <name>" out. */
    onOpenDirectChat: ((V1ConversationKey.Direct) -> Unit)? = null,
    /** Opens a contact's page in Messages, by [V1DirectChatRules.tag]; null leaves "View contact" out. */
    onOpenContact: ((String) -> Unit)? = null,
    /** I-158: the device can say how far an ended group's end went (feature bit 15); otherwise no count is asked. */
    endProgressSupported: Boolean = false,
    /** I-583: this phone has messages of the group, so Clear offers to delete its chat too. */
    hasChat: (ULong) -> Boolean = { false },
    /** D-398, D-400, D-488: groups nearby and requests to join; not available: nothing of it shows. */
    nearby: V1GroupNearbyState = V1GroupNearbyState(),
    onNearby: (V1GroupNearbyAction) -> Boolean = { false },
    /** The name the administrator sees when this device asks to join. */
    ownName: String? = null,
    /** I-640: the groups' chats, for the Ready check; null while the device can't send group messages. */
    ready: V1ReadyMessages? = null,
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
    val known = remember(groups, state.administers, namesChanged) {
        groups.associate {
            it.groupId to V1GroupNameEntry(names.name(it.groupId), V1GroupNameRules.administrator(it.groupId, names, state))
        }
    }
    // A page that holds its group while the device answers (the groups are empty then) reads the phone's record.
    fun nameOf(group: V1BoardGroupSummary) = group.name.let(V1GroupNameRules::clean)
        ?: (if (group.groupId in known) known[group.groupId]?.name else names.name(group.groupId)) ?: V1GroupNameRules.FALLBACK
    fun administratorOf(group: V1BoardGroupSummary) =
        if (group.groupId in known) known[group.groupId]?.administrator
        else V1GroupNameRules.administrator(group.groupId, names, state)
    var newName by rememberSaveable { mutableStateOf("") }
    var pendingName by rememberSaveable { mutableStateOf<String?>(null) }
    // D-360: whoever creates a Required group agrees to share first, then shares from the start like every member.
    var agreeingToCreate by rememberSaveable { mutableStateOf(false) }
    var shareAfterCreate by rememberSaveable { mutableStateOf(false) }
    // D-489: people nearby can find a new group from the start, unless its creator turns that off first. The device makes
    // every group without it, so it is turned on once the device confirms the group.
    var newFindable by rememberSaveable { mutableStateOf(true) }
    var findableAfterCreate by rememberSaveable { mutableStateOf(false) }
    var makeFindable by rememberSaveable { mutableStateOf<Long?>(null) }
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
    var pageKey by rememberSaveable { mutableStateOf(V1GroupPage.List.key) }
    // I-543: the page a device answer's notice belongs to: where the action was tapped, or where the app went by
    // itself after it. Empty once the person left that page; null for what the app asked without a tap.
    var noticePage by rememberSaveable { mutableStateOf<String?>(null) }
    fun send(action: V1BoardGroupAction) {
        noticePage = pageKey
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
        // D-360: the same start as a member's "Share and join": once the device lists the group, sharing goes on.
        if (id != null && shareAfterCreate) {
            shareAfterJoin = id.toLong()
            shareAfterCreate = false
        }
        if (id != null) {
            if (findableAfterCreate) makeFindable = id.toLong()
            findableAfterCreate = false
            newFindable = true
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
    fun refreshQuietly() = latestAction(V1BoardGroupAction.Reread).also { if (it) noticePage = null }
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
                if (!latestBusy && refreshQuietly()) return@LaunchedEffect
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
                if (!latestBusy && (!read || latestJoinedMissing) && refreshQuietly()) {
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
    // I-550: the device's last word on the join; nothing more to ask.
    val joinFinished = state.joinProgress?.finished == true
    LaunchedEffect(joinFinished) { if (joinFinished) watchJoinUntil = 0L }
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
    // I-446 (2026-12-21 bench): after a Leave the group stayed live on the member's list until someone tapped Refresh.
    // While a Leave waits for the administrator's device, the groups are read again every 10 seconds, so the group
    // shows as removed (with Clear) once that device has taken this one off.
    val waitingForLeave = connected && currentRoster && state.leaving.isNotEmpty()
    LaunchedEffect(waitingForLeave) {
        while (waitingForLeave) {
            delay(LEAVE_POLL_MS)
            val live = latestInvite?.let { System.currentTimeMillis() < it.expiresAtMs } == true
            if (!latestBusy && !live) refreshQuietly()
        }
    }

    // The join check compares codes on two device screens (D-221 Q-13).
    V1KeepScreenOnWhile(watching || readingJoined)

    // Visual Batch 2 items 2.6 and 2.7 (D-349): a list of groups; Join, Create and each group open their own page.
    val page = V1GroupPage.parse(pageKey)
    /** The person goes to [target]: a notice stays behind and is dropped. */
    fun open(target: V1GroupPage) {
        if (noticePage == pageKey || (noticePage == null && state.notice != null)) noticePage = ""
        pageKey = target.key
    }
    /** The app goes to [target] by itself: the notice goes along. */
    fun move(target: V1GroupPage) {
        if (noticePage == pageKey) noticePage = target.key
        pageKey = target.key
    }
    val listed = page.owner?.let { target -> groups.firstOrNull(target::matches) }
    // 2026-12-21 bench: each action (Invite, Accept, Leave, Refresh) empties the groups until the device answers. The
    // page keeps showing its group meanwhile, with every action off, and never closes for that; Invite then left the
    // person on the list with no QR.
    val held = remember(pageKey) { arrayOfNulls<V1BoardGroupSummary>(1) }
    if (listed != null) held[0] = listed
    val opened = listed ?: held[0]?.takeIf { currentRoster && state.busy }
    // A group that left the device (cleared, or the read no longer lists it) closes its pages; a member who left the
    // roster closes theirs; Group settings is only the administrator's, and only while the group is live.
    LaunchedEffect(page, opened, known, currentRoster, state.busy) {
        if (!currentRoster || state.busy) return@LaunchedEffect
        when {
            page.owner != null && opened == null -> move(V1GroupPage.List)
            page is V1GroupPage.Member && opened != null && page.index !in opened.members.indices -> move(page.group)
            (page is V1GroupPage.Settings || page is V1GroupPage.Ready) && opened != null &&
                (!opened.active || known[opened.groupId]?.administrator != true) -> move(page.owner ?: V1GroupPage.List)
        }
    }
    // Create waits on its page for the device's answer, then the new group shows on the list.
    LaunchedEffect(state.createdGroup) {
        if (state.createdGroup != null && page == V1GroupPage.Create) move(V1GroupPage.List)
    }
    // D-418 (I-541): once the join finishes and the device lists the group, its chat opens by itself, once. Only for
    // someone still on the list where Join left them: another page, another tab or leaving the app ends the wait.
    var openAfterJoin by rememberAcrossRotation<ULong?> { null }
    LaunchedEffect(page) { if (page != V1GroupPage.List) openAfterJoin = null }
    val activity = LocalActivity.current
    LifecycleEventEffect(Lifecycle.Event.ON_STOP) {
        if (activity?.isChangingConfigurations != true) openAfterJoin = null
    }
    val latestOpenChat by rememberUpdatedState(onOpenChat)
    val joinedChat = openAfterJoin?.takeIf { joined && state.joinProgress?.admin == false && canChange }?.let { id ->
        groups.firstOrNull { it.groupId == id && it.active && it.groupId == state.joinProgress?.groupId }
    }?.takeIf {
        // "Share and join" starts sharing from this tab first.
        it.locationRule !in 1..2 || shareAfterJoin != it.groupId.toLong()
    }
    LaunchedEffect(joinedChat?.groupId, onOpenChat != null) {
        val openChat = latestOpenChat
        if (joinedChat != null && openChat != null) {
            openAfterJoin = null
            openChat(joinedChat)
        }
    }
    // D-398, D-488: joining starts with the groups nearby. A device in no group shows them on the list itself; the answer
    // to "in no group" is kept while the device is busy, so the list does not come and go.
    var inNoGroup by remember(connected) { mutableStateOf(false) }
    LaunchedEffect(currentRoster, state.busy, groups) { if (currentRoster && !state.busy) inNoGroup = groups.isEmpty() && state.unreadable.isEmpty() }
    // The join an approval started here: the group and its name, until the group's chat opens or the join ends.
    var approvedGroup by rememberSaveable { mutableStateOf<Long?>(null) }
    var approvedName by rememberSaveable { mutableStateOf<String?>(null) }
    val approvedProgress = state.joinProgress?.takeIf { !it.admin && it.groupId.toLong() == approvedGroup }
    val approvedFailed = approvedProgress?.step == CompanionGroupJoinStep.FAILED ||
        approvedProgress?.step == CompanionGroupJoinStep.CANCELLED
    val approvedListed = approvedGroup?.let { id -> groups.any { it.groupId.toLong() == id && it.active } } == true
    LaunchedEffect(approvedListed) { if (approvedListed) approvedGroup = null }
    LaunchedEffect(approvedGroup) {
        if (approvedGroup == null) return@LaunchedEffect
        // The devices end a join themselves well before this.
        delay(JOIN_WATCH_MS)
        approvedGroup = null
    }
    var chosenGroup by rememberAcrossRotation<V1GroupNearby?> { null }
    val chosen = chosenGroup?.takeIf { it in nearby.groups }
    val ask = nearby.ask
    // From the invitation back to where the groups nearby were, and from the question back to the groups.
    val backTarget = if (page == V1GroupPage.Invitation && inNoGroup) V1GroupPage.List else page.parent
    fun back() { if (page == V1GroupPage.Join && chosen != null && ask == null) chosenGroup = null else open(backTarget) }
    BackHandler(enabled = page != V1GroupPage.List) { back() }
    val latestNearby by rememberUpdatedState(onNearby)
    val latestNearbyState by rememberUpdatedState(nearby)
    LaunchedEffect(makeFindable) {
        val id = makeFindable?.toULong() ?: return@LaunchedEffect
        // Tried again through a short Bluetooth drop. What the device can't do, Group settings says.
        for (attempt in 1..FINDABLE_TRIES) {
            val now = latestNearbyState
            val refused = now.settingNotice?.takeIf { it.first == id }?.second
            if (now.discoverable[id]?.on == true || refused == V1GroupNearbyNotice.GROUP_NAME ||
                refused == V1GroupNearbyNotice.NOT_SAVED) break
            if (now.available && now.saving == null) latestNearby(V1GroupNearbyAction.Discoverable(id, true))
            delay(FINDABLE_RETRY_MS)
        }
        makeFindable = null
    }
    LaunchedEffect(ask?.step, ask?.groupId) {
        val id = ask?.groupId
        if (ask?.step != V1GroupAskStep.JOINING || id == null) return@LaunchedEffect
        // Never relabel a group this phone's device administers.
        val name = ask.name
        if (name != null && V1GroupNameRules.administrator(id, names, state) != true &&
            names.save(id, name, administrator = false)) namesChanged++
        shareAfterJoin = if (ask.share) id.toLong() else null
        watchJoinUntil = System.currentTimeMillis() + JOIN_WATCH_MS
        approvedGroup = id.toLong()
        approvedName = name
        chosenGroup = null
        // D-416, D-418: the chat opens by itself for someone who stayed where the request left them.
        if (page == V1GroupPage.Join) move(V1GroupPage.List)
        if (page == V1GroupPage.Join || page == V1GroupPage.List) openAfterJoin = id
        // The device keeps saying "approved" until its request is put away; the join itself goes on.
        latestNearby(V1GroupNearbyAction.Close)
    }
    val joiningNearby = approvedGroup != null || joinedGroupMissing(state) || state.joinProgress?.let { !it.admin && it.active } == true
    val listShowsNearby = nearby.available && page == V1GroupPage.List && inNoGroup && ask == null && !joiningNearby
    val showsNearby = listShowsNearby || nearby.available && page == V1GroupPage.Join && ask == null && chosen == null
    LaunchedEffect(showsNearby) { if (showsNearby) latestNearby(V1GroupNearbyAction.Look) }
    val awaitsNearby = nearby.available && (nearby.searching && showsNearby || ask?.step?.open == true)
    LaunchedEffect(awaitsNearby) {
        while (awaitsNearby) {
            delay(GROUP_NEARBY_POLL_MS)
            latestNearby(V1GroupNearbyAction.Poll)
        }
    }
    val approval = rememberV1GroupApproval(onNearby) { watchJoinUntil = System.currentTimeMillis() + JOIN_WATCH_MS }
    val requests: @Composable () -> Unit = {
        if (nearby.available) V1GroupRequestCards(nearby,
            groupName = { id -> groups.firstOrNull { it.groupId == id }?.let(::nameOf) ?: names.name(id) ?: V1GroupNameRules.FALLBACK },
            canAnswer = connected && !approval.waiting, onApprove = approval.approve,
            onDeny = { onNearby(V1GroupNearbyAction.Deny(it.request)) })
    }
    val nearbyList: @Composable () -> Unit = {
        V1GroupsNearbyList(nearby, canAsk = canChange && state.canCreate,
            onSearch = { onNearby(V1GroupNearbyAction.Search) },
            onChoose = { chosenGroup = it; open(V1GroupPage.Join) },
            onInvitation = { open(V1GroupPage.Invitation) })
    }
    val ownAsk: @Composable () -> Unit = {
        // Once approved, the join's own card says so.
        if (nearby.available) ask?.takeUnless { it.step == V1GroupAskStep.JOINING && approvedGroup != null }?.let {
            V1GroupAskCard(it) { onNearby(V1GroupNearbyAction.Close) }
        }
    }
    fun joinWith(request: V1GroupJoinRequest) {
        // Never relabel a group this phone's device administers.
        if (V1GroupNameRules.administrator(request.invite.groupId, names, state) != true &&
            names.save(request.invite.groupId, request.invite.label, administrator = false)
        ) namesChanged++
        // Each join sets the choice afresh, so an earlier "Share and join" never carries over.
        shareAfterJoin = if (request.share) request.invite.groupId.toLong() else null
        watchJoinUntil = System.currentTimeMillis() + JOIN_WATCH_MS
        approvedGroup = null
        send(V1BoardGroupAction.Join(request.bytes))
        // The join's progress and then the new group show on the list.
        if (!actionDidNotStart) {
            openAfterJoin = request.invite.groupId
            move(V1GroupPage.List)
        }
    }
    // While the groups cannot be read, the reason shows on every page.
    val ownNotice = state.notice?.takeIf { !currentRoster || noticePage == null || noticePage == pageKey }
    val notice = ownNotice ?: when {
        !connected -> "Connect to your device to see groups."
        state.busy -> "Waiting for your device."
        !currentRoster -> "Reading groups from your device."
        readingJoined && joinedGroupMissing(state) -> "Reading the new group from your device."
        groups.isEmpty() && state.unreadable.isEmpty() && page == V1GroupPage.List && !nearby.available ->
            stringResource(R.string.group_list_empty)
        else -> null
    }
    val notices: @Composable () -> Unit = {
        notice?.let { Text(it, style = MaterialTheme.typography.bodyLarge) }
        if (actionDidNotStart) Text(GROUP_ACTION_NOT_STARTED)
    }
    val joinNote: @Composable () -> Unit = {
        // D-398: an approved request says what happens now, or how to ask again.
        if (approvedGroup != null && approvedFailed) V1GroupNearbyFailedCard { approvedGroup = null }
        else if (approvedGroup != null && approvedProgress?.finished != true) V1GroupApprovedCard(approvedName)
        else
        state.joinProgress?.takeIf { currentRoster && joinNoteShown(state, readingJoined) }?.let { V1BoardGroupJoinProgressCard(it) }
    }
    val canJoinCreate = currentRoster && state.canCreate
    // A new invitation shows at the top of the page, so the page scrolls up to it.
    val scroll = rememberScrollState()
    LaunchedEffect(state.invite) { if (state.invite != null) scroll.animateScrollTo(0) }

    Column(
        Modifier.fillMaxSize().verticalScroll(scroll).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        when (page) {
            V1GroupPage.List -> {
                Text("Groups", style = MaterialTheme.typography.headlineMedium, modifier = Modifier.semantics { heading() })
                notices()
                requests()
                ownAsk()
                if (listShowsNearby) {
                    Text(stringResource(R.string.group_nearby_title), style = MaterialTheme.typography.titleSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.semantics { heading() })
                    nearbyList()
                }
                V1GroupListButtons(
                    canRefresh = canRead,
                    showJoinCreate = canJoinCreate,
                    canJoinCreate = canChange,
                    onRefresh = { send(V1BoardGroupAction.Refresh) },
                    onJoin = { open(V1GroupPage.Join) },
                    onCreate = { open(V1GroupPage.Create) },
                    nearby = nearby.available,
                    showJoin = !listShowsNearby,
                )
                confirmationContent()
                // A live invitation's QR shows here too, for whoever comes back to the list.
                state.invite?.takeIf { invite -> currentRoster && groups.any { it.groupId == invite.groupId } }
                    ?.let { V1BoardGroupInviteCard(it) }
                joinNote()
                groups.forEach { group ->
                    // I-446: a left, removed or ended group reads so on the list, not like a live one.
                    val status = when {
                        group.ended -> stringResource(R.string.group_row_ended)
                        group.distrusted -> stringResource(R.string.group_row_removed)
                        group.groupId in state.leaving -> stringResource(R.string.group_row_leaving)
                        else -> null
                    }
                    V1GroupListRow(nameOf(group), status) { open(V1GroupPage.Group(group)) }
                }
                // I-619: the groups the device could not read; the others are used as always.
                if (currentRoster) repeat(state.unreadable.size) {
                    V1GroupListRow(V1GroupNameRules.FALLBACK, stringResource(R.string.group_unreadable), onOpen = null)
                }
            }
            V1GroupPage.Join -> {
                V1PageHeader(stringResource(R.string.group_join_title), stringResource(R.string.group_back_to_groups),
                    onBack = ::back)
                notices()
                joinNote()
                when {
                    !nearby.available -> if (canJoinCreate) V1BoardGroupJoin(canChange, heading = false, onJoin = ::joinWith)
                    ask != null -> ownAsk()
                    chosen != null -> V1GroupAskForm(chosen, ownName, canAsk = canChange && state.canCreate && !nearby.busy,
                        onCancel = { chosenGroup = null }) { share ->
                        chosenGroup = null
                        onNearby(V1GroupNearbyAction.Ask(chosen, share))
                    }
                    canJoinCreate -> nearbyList()
                }
            }
            V1GroupPage.Invitation -> {
                V1PageHeader(stringResource(R.string.group_nearby_invitation), stringResource(R.string.group_back_to_groups),
                    onBack = ::back)
                notices()
                if (canJoinCreate) V1BoardGroupJoin(canChange, heading = false, onJoin = ::joinWith)
            }
            V1GroupPage.Create -> {
                V1PageHeader(stringResource(R.string.group_create_title), stringResource(R.string.group_back_to_groups),
                    onBack = { open(V1GroupPage.List) })
                notices()
                if (canJoinCreate) V1BoardGroupCreate(
                    name = newName,
                    onNameChange = { newName = V1GroupNameRules.limit(it) },
                    rule = rule,
                    onRuleChange = { rule = it },
                    canChange = canChange,
                    findable = newFindable.takeIf { nearby.available },
                    onFindableChange = { newFindable = it },
                ) {
                    findableAfterCreate = nearby.available && newFindable
                    if (rule == V1BoardGroupLocation.REQUIRED) agreeingToCreate = true else {
                        pendingName = V1GroupNameRules.clean(newName)
                        shareAfterCreate = false
                        // I-158: the device keeps the name in the signed roster, so every member sees it.
                        send(V1BoardGroupAction.Create(rule.wireValue, pendingName))
                    }
                }
                if (agreeingToCreate && canJoinCreate && rule == V1BoardGroupLocation.REQUIRED) {
                    V1GroupCreateRequiredDialog(
                        name = V1GroupNameRules.clean(newName) ?: V1GroupNameRules.FALLBACK,
                        canChange = canChange,
                        onDismiss = { agreeingToCreate = false },
                    ) {
                        agreeingToCreate = false
                        pendingName = V1GroupNameRules.clean(newName)
                        shareAfterCreate = true
                        send(V1BoardGroupAction.Create(rule.wireValue, pendingName))
                        if (actionDidNotStart) shareAfterCreate = false
                    }
                }
            }
            is V1GroupPage.Group -> {
                val group = opened
                V1PageHeader(group?.let(::nameOf) ?: names.name(page.groupId) ?: V1GroupNameRules.FALLBACK,
                    stringResource(R.string.group_back_to_groups), onBack = { open(V1GroupPage.List) })
                // What the device said about this group's last action (Invite, Accept, End, Leave) shows here too.
                notices()
                requests()
                if (group != null) {
                    V1BoardGroupScreen(
                        group,
                        administrator = administratorOf(group),
                        canChange = canChange,
                        leaving = group.groupId in state.leaving,
                        invite = state.invite?.takeIf { currentRoster && it.groupId == group.groupId },
                        joinProgress = state.joinProgress?.takeIf {
                            currentRoster && it.admin && it.groupId == group.groupId && joinNoteShown(state, readingJoined)
                        },
                        locations = locations?.let { base ->
                            V1GroupLocationPeers.snapshot(state.copy(groups = listOf(group),
                                locations = state.locations.filter { it.groupId == group.groupId }), base)
                        },
                        onInvite = { send(V1BoardGroupAction.Invite(group, nameOf(group))) },
                        // D-488: Group settings has the switch first and the QR second.
                        onAddPeople = if (nearby.available && administratorOf(group) == true) {
                            { open(V1GroupPage.Settings(page)) }
                        } else null,
                        onRemove = { removingKey = V1GroupDialogKey(group) },
                        // D-340: while the leave waits for the administrator's device, stop here at once (Stop Trust);
                        // the device keeps sending the leave, so the administrator still removes this one when next in range.
                        onStopHere = { send(V1BoardGroupAction.StopTrust(group)) },
                        onClear = { clearingKey = V1GroupDialogKey(group) },
                        onOpenChat = onOpenChat?.let { openChat -> { openChat(group) } },
                        // 2.8: Group settings only on the administrator's phone.
                        onSettings = if (administratorOf(group) == true) {
                            { open(V1GroupPage.Settings(page)) }
                        } else null,
                        onOpenMember = { index -> open(V1GroupPage.Member(page, index)) },
                        // I-158 / D-231: an ended group this device ran says how far its end went, asked while shown.
                        endProgress = state.endProgress[group.groupId]?.takeIf { administratorOf(group) == true },
                        onReadEndProgress = if (endProgressSupported && group.ended && administratorOf(group) == true && currentRoster) {
                            { onAction(V1BoardGroupAction.EndProgress(group.groupId)) }
                        } else null,
                    ) {
                        if (group.active && group.locationRule in 1..2 && locationAuthority != null) {
                            // D-286 to D-291: the device keeps this group's sharing until the person turns it off; an
                            // admin's Off clears it and the person turns it on again.
                            val id = group.groupId
                            val share = rememberV1LocationShare(id) {
                                groups.firstOrNull { it.groupId == id }?.let { locationAuthority(it) }
                            }
                            V1LocationShareControls(share, connected = currentRoster, chat = false,
                                stopNote = V1LocationShareRules.groupStopNote(group.locationRule, administratorOf(group)))
                            HorizontalDivider()
                        }
                    }
                }
            }
            is V1GroupPage.Settings -> {
                val group = opened
                val name = group?.let(::nameOf) ?: names.name(page.group.groupId) ?: V1GroupNameRules.FALLBACK
                V1PageHeader(stringResource(R.string.group_settings), stringResource(R.string.group_back_to, name),
                    onBack = { open(page.group) })
                notices()
                requests()
                if (group != null) V1GroupSettingsScreen(
                    group, name, canChange,
                    invite = state.invite?.takeIf { currentRoster && it.groupId == group.groupId },
                    onInvite = { send(V1BoardGroupAction.Invite(group, name)) },
                    onEnd = { removingKey = V1GroupDialogKey(group) },
                    discoverable = if (nearby.available) {
                        { V1GroupDiscoverableCard(group, nearby) {
                            makeFindable = null
                            onNearby(V1GroupNearbyAction.Discoverable(group.groupId, it))
                        } }
                    } else null,
                    ready = ready?.let { { V1ReadyCard(group, it) { open(V1GroupPage.Ready(page.group)) } } },
                )
            }
            is V1GroupPage.Ready -> {
                V1PageHeader(stringResource(R.string.ready_title),
                    stringResource(R.string.group_back_to, stringResource(R.string.group_settings)), onBack = { open(page.parent) })
                notices()
                requests()
                val group = opened
                if (group != null && ready != null) V1ReadyPage(group, ready) { open(page.parent) }
            }
            is V1GroupPage.Member -> {
                val group = opened
                val member = group?.members?.getOrNull(page.index)
                val name = group?.let(::nameOf) ?: names.name(page.group.groupId) ?: V1GroupNameRules.FALLBACK
                val administrator = group?.let(::administratorOf)
                val you = member != null && member.administrator && administrator == true
                V1PageHeader(
                    when {
                        member == null -> name
                        you -> stringResource(R.string.group_member_you)
                        else -> groupMemberName(member)
                    },
                    stringResource(R.string.group_back_to, name), onBack = { open(page.group) })
                if (group != null && member != null) V1GroupMemberScreen(
                    group, member, you = you, groupName = name,
                    position = groupMemberPosition(state, group, member),
                    share = if (you && group.active && group.locationRule in 1..2 && locationAuthority != null) {
                        val id = group.groupId
                        rememberV1LocationShare(id) { groups.firstOrNull { it.groupId == id }?.let { locationAuthority(it) } }
                    } else null,
                    link = groupMemberLink(member, directChats, contacts = rememberV1ContactBook().contacts(),
                        canMessage = onOpenDirectChat != null, canViewContact = onOpenContact != null),
                    onSettings = if (administrator == true && group.active) {
                        { open(V1GroupPage.Settings(page.group)) }
                    } else null,
                    onMessage = { key -> onOpenDirectChat?.invoke(key) },
                    onViewContact = { tag -> onOpenContact?.invoke(tag) },
                )
            }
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
        var deleteChat by rememberSaveable(group.groupId.toLong()) { mutableStateOf(false) }
        AlertDialog(
            onDismissRequest = { clearingKey = null },
            title = { Text("Clear ${nameOf(group)}?") },
            // #485 review: an ended group this device ran is still being told to members not reached yet.
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Column(Modifier.weight(1f, fill = false)) {
                        V1DialogText(if (group.ended && known[group.groupId]?.administrator == true) GROUP_CLEAR_ENDED_TEXT
                                     else GROUP_CLEAR_TEXT)
                    }
                    // I-583: the chat stays, for reading, unless the person says so. The whole row is the box.
                    if (hasChat(group.groupId)) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp)
                        .toggleable(deleteChat, role = Role.Checkbox) { deleteChat = it },
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        Checkbox(checked = deleteChat, onCheckedChange = null)
                        Text(stringResource(R.string.group_clear_delete_chat), Modifier.weight(1f))
                    }
                }
            },
            confirmButton = {
                TextButton(onClick = {
                    clearingKey = null
                    send(V1BoardGroupAction.Forget(group, deleteChat && hasChat(group.groupId)))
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
    "go near the administrator and ask to join again under Groups nearby, or ask them for an invitation."
internal const val GROUP_ENDED_NOTICE = "Group ended. Each member's device is told when it next reaches yours."
/** On the group's card once it has ended: on the administrator's phone, and on a member's. */
internal const val GROUP_ENDED_BY_YOU = "You ended this group. Members' devices are told when they reach yours. " +
    "Clear it when you no longer need it."
internal const val GROUP_ENDED_BY_ADMIN = "The administrator ended this group."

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
    CompanionGroupPairState.WAITING -> "Not connected yet · waiting for their device"
    CompanionGroupPairState.CONNECTING -> "Connecting"
    CompanionGroupPairState.FAILED -> "Not connected yet · your device keeps trying"
    CompanionGroupPairState.NONE, null -> ""
}

@Composable
private fun V1BoardGroupScreen(
    group: V1BoardGroupSummary,
    administrator: Boolean?,
    canChange: Boolean,
    leaving: Boolean,
    invite: V1BoardGroupInvite?,
    joinProgress: V1BoardGroupJoinProgress?,
    locations: GroupLocationSnapshot?,
    onInvite: () -> Unit,
    onRemove: () -> Unit,
    onStopHere: () -> Unit,
    onClear: () -> Unit,
    onOpenChat: (() -> Unit)?,
    onSettings: (() -> Unit)?,
    onOpenMember: (Int) -> Unit,
    endProgress: V1GroupEndProgress? = null,
    onReadEndProgress: (() -> Unit)? = null,
    onAddPeople: (() -> Unit)? = null,
    locationContent: @Composable () -> Unit,
) {
    if (group.distrusted) {
        Text("Removed from this device.", style = MaterialTheme.typography.bodyLarge)
        // I-199 (D-307): its place on the device is freed for another group.
        OutlinedButton(enabled = canChange, onClick = onClear) { Text("Clear") }
        return
    }
    if (group.ended) {
        // I-158 / D-231: ended for everyone; Clear frees its place (and stops telling the members).
        Text(if (administrator == true) GROUP_ENDED_BY_YOU else GROUP_ENDED_BY_ADMIN, style = MaterialTheme.typography.bodyLarge)
        // I-158 ("reached n of m"): how many members' devices have it, asked of this device every few seconds while
        // the page is open, until it has reached everyone.
        val reading by rememberUpdatedState(onReadEndProgress)
        val done = endProgress?.everyone == true
        LaunchedEffect(group.groupId, reading != null, done) {
            while (reading != null && !done) {
                reading?.invoke()
                delay(END_PROGRESS_POLL_MS)
            }
        }
        endProgress?.let {
            Text(if (it.everyone) stringResource(R.string.group_ended_everyone)
                else pluralStringResource(R.plurals.group_ended_progress, it.members, it.reached, it.members),
                style = MaterialTheme.typography.bodyMedium)
        }
        OutlinedButton(enabled = canChange, onClick = onClear) { Text("Clear") }
        return
    }
    // 2026-12-21 bench: a live invitation's QR and countdown, and then the join under way, come first on either tab,
    // so the person showing the code finds it without scrolling.
    invite?.let { V1BoardGroupInviteCard(it) }
    joinProgress?.let { V1BoardGroupJoinProgressCard(it) }
    // I-151: the group's rule, the new-group choice and this device's status are labelled apart.
    val location = V1BoardGroupLocation.entries.firstOrNull { it.wireValue == group.locationRule }?.label ?: "Unknown"
    Text("Group rule: location sharing ${location.lowercase()}", style = MaterialTheme.typography.bodyLarge)
    if (onOpenChat != null || onSettings != null) {
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            if (onOpenChat != null) V1FeatureGate(CompanionFeature.GROUP_MESSAGES) {
                Button(onClick = onOpenChat) { Text("Open group chat") }
            }
            if (onSettings != null) OutlinedButton(onClick = onSettings) { Text(stringResource(R.string.group_settings)) }
        }
    }
    var tab by rememberSaveable(group.slot, group.groupId) { mutableIntStateOf(0) }
    V1PillTabs(
        selected = tab,
        labels = listOf(stringResource(R.string.group_tab_members), stringResource(R.string.group_tab_location),
            stringResource(R.string.group_tab_map)),
        onSelect = { if (it != GROUP_TAB_MAP) tab = it },
        disabled = setOf(GROUP_TAB_MAP),
        spoken = mapOf(GROUP_TAB_MAP to stringResource(R.string.group_tab_map_spoken)),
    )
    if (tab == GROUP_TAB_LOCATION) {
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                // The sharing block shows only for a group whose rule is Preferred or Required, as before.
                locationContent()
                V1GroupWhereContent(locations, stringResource(R.string.group_location_nobody))
            }
        }
    } else {
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Members (${group.members.size} of $MAX_GROUP_MEMBERS)", style = MaterialTheme.typography.titleSmall)
                group.members.forEachIndexed { index, member ->
                    val pair = groupPairText(member.pairState)
                    // 2.9: each member opens their own page.
                    V1GroupMemberRow(if (pair.isEmpty()) groupMemberLine(member, administrator)
                        else "${groupMemberLine(member, administrator)} · $pair") { onOpenMember(index) }
                }
                // Only the administrator's device can invite; a member's phone hides the button.
                if (administrator != false) {
                    if (group.members.size < MAX_GROUP_MEMBERS && onAddPeople != null) {
                        OutlinedButton(onClick = onAddPeople) { Text("Invite someone") }
                    } else if (group.members.size < MAX_GROUP_MEMBERS) {
                        Button(enabled = canChange, onClick = onInvite) { Text("Invite someone") }
                    } else {
                        Text("This group is full.")
                    }
                }
            }
        }
    }
    // I-425: a leave the device took waits until the administrator's device takes this one off the group.
    if (leaving) {
        Text(stringResource(R.string.group_leaving))
        TextButton(enabled = canChange, onClick = onStopHere) { Text(stringResource(R.string.group_stop_here_now)) }
    } else V1FeatureGate(if (administrator == true) CompanionFeature.END_FORGET_GROUP else CompanionFeature.MEMBER_LEAVE) {
        OutlinedButton(enabled = canChange, onClick = onRemove) {
            Text(if (administrator == true) GROUP_END else "Leave group")
        }
    }
}

/** 2.6: the Create a group page's form, unchanged from the old section. */
@Composable
private fun V1BoardGroupCreate(
    name: String,
    onNameChange: (String) -> Unit,
    rule: V1BoardGroupLocation,
    onRuleChange: (V1BoardGroupLocation) -> Unit,
    canChange: Boolean,
    /** D-489: whether people nearby can find the new group; null: the device has no groups nearby. */
    findable: Boolean? = null,
    onFindableChange: (Boolean) -> Unit = {},
    onCreate: () -> Unit,
) {
    val tooLong = V1GroupNameRules.tooLong(name)
    val typed = name.trim().let { it.codePointCount(0, it.length) }
    OutlinedTextField(
        value = name,
        onValueChange = onNameChange,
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
                    onClick = { onRuleChange(option) },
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
    findable?.let { V1GroupFindableChoice(it, enabled = canChange, onChange = onFindableChange) }
    Text("You will be the group's administrator. A group holds up to six people.")
    Button(enabled = canChange && V1GroupNameRules.clean(name) != null, onClick = onCreate) { Text("Create group") }
}

private const val GROUP_TAB_LOCATION = 1
private const val GROUP_TAB_MAP = 2
internal const val MAX_GROUP_MEMBERS = 6
private const val JOIN_PROGRESS_POLL_MS = 2_000L
/** I-446: how often the groups are read again while a Leave waits for the administrator's device. */
internal const val LEAVE_POLL_MS = 10_000L
/** I-158: an ended group's end progress is asked this often while its page is open. */
private const val END_PROGRESS_POLL_MS = 5_000L
private const val JOIN_WATCH_MS = 300_000L
/** D-489: turning a new group's switch on is tried for two minutes, as long as the device waits for its phone. */
private const val FINDABLE_TRIES = 24
private const val FINDABLE_RETRY_MS = 5_000L
private const val AUTO_REFRESH_TRIES = 5
private const val AUTO_REFRESH_RETRY_MS = 1_000L
private const val JOINED_REFRESH_TRIES = 45
private const val JOINED_REFRESH_PAUSE_MS = 2_000L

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
    // D-352: the two boards are outside each other's version window (the firmware's join steps 9 and 10).
    CompanionGroupJoinStep.UPDATE_THIS_DEVICE -> "Update your device to join this group."
    CompanionGroupJoinStep.UPDATE_OTHER_DEVICE -> "The other person's device needs an update."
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
internal fun V1BoardGroupInviteCard(invite: V1BoardGroupInvite) {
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
internal fun V1BoardGroupJoin(canChange: Boolean, heading: Boolean = true, onJoin: (V1GroupJoinRequest) -> Unit) {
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
    if (heading) Text("Join a group", style = MaterialTheme.typography.titleMedium, modifier = Modifier.semantics { heading() })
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

/** A Required group's phone GPS check, for joining and for creating (D-360). */
@Composable
internal fun V1RequiredShareGps(gps: V1PhoneGpsReading) {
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

/**
 * D-360: creating a Required group asks the creator for the same agreement members give when they join, and the same
 * phone GPS check; the creator then shares from the start like every member.
 */
@Composable
private fun V1GroupCreateRequiredDialog(name: String, canChange: Boolean, onDismiss: () -> Unit, onCreate: () -> Unit) {
    var agreed by remember { mutableStateOf(false) }
    val gps = rememberV1PhoneGps(active = agreed)
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Create $name?") },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                // The members' agreement, with the creator's own last line.
                Text(stringResource(R.string.group_create_rule_required))
                if (agreed) V1RequiredShareGps(gps)
            }
        },
        confirmButton = {
            Column(horizontalAlignment = Alignment.End) {
                if (!agreed) {
                    TextButton(enabled = canChange, onClick = { agreed = true }) { Text("Agree to share") }
                } else {
                    TextButton(enabled = canChange && gps.state == V1PhoneGpsState.READY, onClick = onCreate) {
                        Text("Create group")
                    }
                }
                TextButton(onClick = onDismiss) { Text("Cancel") }
            }
        },
    )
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
                if (required && agreed) V1RequiredShareGps(gps)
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
