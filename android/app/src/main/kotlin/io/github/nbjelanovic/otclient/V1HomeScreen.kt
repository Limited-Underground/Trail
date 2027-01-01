package io.github.nbjelanovic.otclient

import android.os.Build
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.Saver
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

/** The real entry shell. Missing transport capabilities remain visibly unavailable. */
@Composable
internal fun V1HomeScreen(
    state: TrailAppUiState,
    liveRuntime: () -> BleRuntimeState?,
    onRefreshGroupConfirmation: () -> Boolean = { false },
    onConfirmGroupConfirmation: (V1GroupConfirmationOffer) -> Boolean = { false },
    onCancelGroupConfirmation: (V1GroupConfirmationOffer) -> Boolean = { false },
    additionalDeviceTools: @Composable () -> Unit = {},
    /** I-642: counts up when Settings asks for the quick message editor. */
    quickEditorRequest: Int = 0,
    onQuickEditorClosed: () -> Unit = {},
    onSubmitQuickStatus: (V1QuickStatusRecipient, io.github.nbjelanovic.otprotocol.CompanionQuickStatus) -> Boolean = { _, _ -> false },
    onSubmitText: (V1QuickStatusRecipient, String) -> Boolean = { _, _ -> false },
    onBoardGroupAction: (V1BoardGroupAction) -> Boolean = { false },
    /** D-398: groups nearby and requests to join. */
    onGroupNearby: (V1GroupNearbyAction) -> Boolean = { false },
    onSubmitGroupText: (ULong, String) -> Boolean = { _, _ -> false },
    onDeleteGroupChat: (ULong) -> Boolean = { false },
    onGroupQueue: (V1GroupQueueAction) -> Boolean = { false },
    onDirectAction: (V1DirectAction) -> Boolean = { false },
    onServerChatAction: (V1ServerChatAction) -> Boolean = { false },
    boardGroupLocationAuthority: ((V1BoardGroupSummary) -> V1GroupLocationAuthority?)? = null,
    directLocationAuthority: ((io.github.nbjelanovic.otprotocol.CompanionDirectBinding) -> V1GroupLocationAuthority?)? = null,
    /** I-250: reads the device name or radio region for the problem report ([V1OnboardingCommand.ReadName], ReadRegion). */
    onReadDeviceSetting: (V1OnboardingCommand) -> Boolean = { false },
    /** D-295: writes the name people nearby see and Discoverable (after a Block: hide). */
    onWritePublicProfile: (String, Boolean) -> Boolean = { _, _ -> false },
    onReadPublicProfile: () -> Boolean = { false },
    /** D-339 item 1.2: the phone's Bluetooth for the launch check; null when unknown. */
    phoneBluetoothOn: Boolean? = null,
    deviceContent: @Composable (onSetupComplete: (V1OnboardingScope) -> Unit, onSetUpLater: () -> Unit) -> Unit,
) {
    val launchSaver=remember { Saver<V1HomeLaunchState,Any>(
        save={ it.save() },restore={ V1HomeLaunchState.restore(it) }) }
    var navigation by rememberSaveable(stateSaver=launchSaver) {
        mutableStateOf(V1HomeLaunchState.initial(state))
    }
    val currentRuntime by rememberUpdatedState(liveRuntime)
    if (navigation.awaitingSetupReadback) {
        LaunchedEffect(state) { navigation = navigation.resolveInitialSetup(state) }
    }
    // I-433 (2026-12-20 bench): after an update the Note20 opened straight on the Device tab. The logo's "done" was in
    // saved state, which Android restores when it reopens the app's task in a new process, so the logo was skipped.
    // With the activity's launch it now follows the process; without one (single screens in tests) saved state as before.
    val launch = LocalV1Launch.current
    var savedFinished by rememberSaveable { mutableStateOf(false) }
    var splashFinished by remember(launch) { mutableStateOf(launch?.alreadyShown ?: savedFinished) }
    if (!splashFinished) {
        // D-339 item 1.2: the logo with what the app checks now, 1.8 to 5 s.
        V1LaunchScreen(state, phoneBluetoothOn) { splashFinished = true; savedFinished = true }
        return
    }
    val destination = navigation.destination
    val retainedPages = rememberSaveableStateHolder()
    val bluetooth = state as? TrailAppUiState.BluetoothDevice
    val runtime = bluetooth?.runtimeState
    val readySession = (runtime as? BleRuntimeState.Ready)?.session
    val connected = readySession != null
    val confirmation = if (connected) bluetooth?.groupConfirmation ?: V1GroupConfirmationState.Unsupported
        else V1GroupConfirmationState.Unsupported
    val refreshGroupConfirmation by rememberUpdatedState(onRefreshGroupConfirmation)
    LaunchedEffect(destination, readySession?.companion?.endpointToken, readySession?.sessionNonce) {
        if (destination == V1AppDestination.GROUP && readySession != null) {
            refreshGroupConfirmation()
        }
    }
    // Task 3: which received message was last seen, the Need assistance banner and the unread dot.
    val context = LocalContext.current
    val readMark = remember(context) { V1ConversationReadMark(context) }
    var seenThrough by remember { mutableLongStateOf(readMark.load()) }
    val markSeen: (Long) -> Unit = { id -> if (id != seenThrough && readMark.save(id)) seenThrough = id }
    val history = bluetooth?.textMessages?.history.orEmpty()
    // Task 5: group texts count for the unread dot and the Need assistance banner too.
    val groupChat = bluetooth?.groupChat ?: V1GroupChatState()
    val groupSeen by V1GroupChatReadMarks.seen.collectAsState()
    val directChat = bluetooth?.directChat ?: V1DirectChatState()
    val serverChat = bluetooth?.serverChat ?: V1ServerChatState()
    val directSeen by V1DirectChatReadMarks.seen.collectAsState()
    val unreadMessages = V1ConversationRules.unread(history, seenThrough).isNotEmpty() ||
        V1GroupChatUnread.unread(groupChat.messages, groupSeen).isNotEmpty() ||
        directChat.chats.any { V1DirectChatReadMarks.unread(it, directSeen).isNotEmpty() } ||
        serverChat.shown.any { it.unread.isNotEmpty() }
    val assistance = V1ConversationRules.pendingAssistance(history, seenThrough)
    // I-635: every other open call, from groups and private chats, until it is answered or hidden in its chat.
    val calls = rememberV1CallsElsewhere(groupChat, bluetooth?.groupRoster ?: V1BoardGroupState(), directChat, groupSeen, directSeen) +
        listOfNotNull(assistance?.let { V1CallElsewhere(V1ConversationKey.Paired, null, V1_PAIRED_CONVERSATION_NAME, it.atMillis) })
    var openConversationRequest by rememberSaveable { mutableIntStateOf(0) }
    var openConversationTarget by rememberSaveable { mutableStateOf(V1ConversationKey.Paired.key) }
    // I-640: over every page, and gone once a real chat is opened.
    var practice by rememberAcrossRotation<V1Practice?> { null }
    val displayPreferences = remember(context) { AppDisplayPreferences(context) }
    var practiceOffered by remember { mutableStateOf(v1PracticeOffered(displayPreferences, launch?.kind)) }
    fun startPractice() { displayPreferences.setPracticeOffer("closed"); practiceOffered = false; practice = V1Practice() }
    fun openConversation(target: V1ConversationKey) {
        practice = null
        // D-398: a request to join is answered on the Group tab.
        if (target == V1ConversationKey.GroupRequests) {
            navigation = navigation.select(V1AppDestination.GROUP)
            return
        }
        navigation = navigation.select(V1AppDestination.MESSAGES)
        openConversationTarget = target.key
        openConversationRequest++
    }
    val notificationOpen by V1ConversationOpenRequests.pending.collectAsState()
    LaunchedEffect(notificationOpen) { V1ConversationOpenRequests.consume()?.let { openConversation(it) } }
    val status = when (runtime) {
        is BleRuntimeState.Ready -> "Device connected"
        is BleRuntimeState.Reconnecting, BleRuntimeState.FindingReturningOwner -> "Reconnecting to device"
        is BleRuntimeState.Connecting, is BleRuntimeState.Negotiating -> "Connecting to device"
        is BleRuntimeState.AwaitingAuthorization -> "Let this phone connect"
        else -> if (bluetooth?.savedBoardRetryPending == true) "Waiting for device" else "No device connected"
    }
    // I-440: screens hide a feature the device lacks ("Update your device to use this").
    CompositionLocalProvider(LocalV1DeviceCompatibility provides readySession?.configuration?.compatibility) {
    Column(Modifier.fillMaxSize()) {
    // D-354: the app or the device must be updated first; messages stay readable.
    V1UpdateNeededBanner(readySession?.configuration?.compatibility)
    var handledEditorRequest by rememberSaveable { mutableIntStateOf(0) }
    LaunchedEffect(quickEditorRequest) {
        if (quickEditorRequest > handledEditorRequest) {
            navigation = navigation.select(V1AppDestination.MESSAGES)
            openConversationTarget = V1_OPEN_QUICK_EDITOR
            openConversationRequest++
        }
        handledEditorRequest = quickEditorRequest
    }
    V1CallStrip(calls, System.currentTimeMillis(), practicing = practice != null, onOpen = ::openConversation)
    practice?.let { now ->
        V1PracticeScreen(now, onChange = { practice = it }, onClose = { practice = null })
        return@Column
    }
    V1AppShell(
        state = V1AppNavigationState.empty().select(destination),
        onDestinationSelected = { navigation = navigation.select(it) },
        unreadMessages = unreadMessages,
        messages = { retainedPages.SaveableStateProvider("messages") {
            V1MessagesScreen(status, onConnect = { navigation = navigation.beginSetup(currentRuntime()) },
                quickStatus = bluetooth?.quickStatus ?: V1QuickStatusState(), onSubmitQuickStatus = onSubmitQuickStatus,
                textMessages = bluetooth?.textMessages ?: V1TextState(), onSubmitText = onSubmitText,
                seenThrough = seenThrough, onSeen = markSeen, openRequest = openConversationRequest,
                openTarget = openConversationTarget, groupChat = groupChat,
                groups = bluetooth?.groupRoster ?: V1BoardGroupState(), onSubmitGroupText = onSubmitGroupText,
                onDeleteGroupChat = onDeleteGroupChat,
                onGroupQueue = onGroupQueue,
                directChat = directChat, onDirectAction = onDirectAction, connected = connected,
                serverChat = serverChat, onServerChatAction = onServerChatAction,
                directLocationAuthority = directLocationAuthority,
                publicName = readySession?.configuration?.publicName,
                discoverable = readySession?.configuration?.publiclyDiscoverable,
                onReadPublicProfile = onReadPublicProfile,
                practiceOffer = if (practiceOffered) { {
                    V1PracticeOffer(onStart = ::startPractice, onNo = { displayPreferences.setPracticeOffer("closed"); practiceOffered = false })
                } } else null,
                onOpenGroupTab = { navigation = navigation.select(V1AppDestination.GROUP) },
                // I-642: the editor was opened from Settings, so it goes back there.
                onSettingsEditorClosed = {
                    navigation = navigation.select(V1AppDestination.DEVICE)
                    onQuickEditorClosed()
                },
                // D-295: Discoverable off, keeping the name people nearby see.
                onHideFromNearby = {
                    readySession?.configuration?.publicName?.let { onWritePublicProfile(it, false) } ?: false
                })
        } },
        group = { retainedPages.SaveableStateProvider("group") {
            V1BoardGroupPanel(
                state = bluetooth?.groupRoster ?: V1BoardGroupState(),
                connected = connected,
                onAction = onBoardGroupAction,
                nearby = bluetooth?.groupNearby?.takeIf { connected } ?: V1GroupNearbyState(),
                onNearby = onGroupNearby,
                ownName = readySession?.configuration?.publicName,
                locationAuthority = boardGroupLocationAuthority,
                // Where people are: a list from the device's group locations (task 4, D-221 Q-6b).
                // I-212: with the members' positions the device received.
                locations = V1GroupLocationPeers.snapshot(bluetooth?.groupRoster ?: V1BoardGroupState(),
                    readySession?.groupLocation),
                // Task 5: each group's chat opens in Messages.
                onOpenChat = if (groupChat.available == true) { group ->
                    openConversation(V1ConversationKey.Group(group.groupId))
                } else null,
                ready = if (groupChat.available == true) V1ReadyMessages({ groupChat }, System::currentTimeMillis, onSubmitGroupText) else null,
                // I-583: Clear offers to delete the group's chat when this phone has one.
                hasChat = { group -> groupChat.messages.any { it.groupId == group } },
                // Visual Batch 2 item 2.9 (D-349 Q4): a member's page opens their chat, or else their contact page.
                directChats = directChat.chats,
                onOpenDirectChat = { key -> openConversation(key) },
                // I-158: "Ended for n of m" only from a device that can answer it.
                endProgressSupported = readySession?.configuration?.compatibility?.readsEndProgress == true,
                onOpenContact = { tag ->
                    navigation = navigation.select(V1AppDestination.MESSAGES)
                    openConversationTarget = V1_OPEN_CONTACT_PREFIX + tag
                    openConversationRequest++
                },
            ) {
                if (confirmation != V1GroupConfirmationState.Unsupported) {
                    V1DeviceGroupConfirmation(confirmation) { action ->
                        when (action) {
                            V1GroupUiAction.RefreshDeviceOffer -> if (connected) onRefreshGroupConfirmation()
                            is V1GroupUiAction.ConfirmDeviceOffer -> if (connected) onConfirmGroupConfirmation(action.offer)
                            is V1GroupUiAction.CancelDeviceOffer -> if (connected) onCancelGroupConfirmation(action.offer)
                            else -> Unit
                        }
                    }
                }
            }
        } },
        device = { retainedPages.SaveableStateProvider("device") {
            var support by rememberSaveable { mutableStateOf(false) }
            // Keep the report draft while Support is temporarily replaced by Device.
            val retainedDevicePages = rememberSaveableStateHolder()
            androidx.activity.compose.BackHandler(enabled = support) { support = false }
            // I-250: the problem report names the radio region; ask the device once per connection.
            val configuration = readySession?.configuration
            var askedName by remember(readySession?.sessionNonce) { mutableStateOf(false) }
            var askedRegion by remember(readySession?.sessionNonce) { mutableStateOf(false) }
            LaunchedEffect(support, configuration) {
                if (!support) return@LaunchedEffect
                when (val read = V1SupportDeviceProjector.nextRead(configuration, askedName, askedRegion)) {
                    V1OnboardingCommand.ReadName -> { askedName = true; onReadDeviceSetting(read) }
                    V1OnboardingCommand.ReadRegion -> { askedRegion = true; onReadDeviceSetting(read) }
                    else -> Unit
                }
            }
            if (support) {
                Column(Modifier.fillMaxSize()) {
                    retainedDevicePages.SaveableStateProvider("support") {
                        V1SupportScreen(v1SupportSnapshot(state), deviceReading = readySession?.deviceParameters,
                            connectionCode = runtime.connectionSupportCode(), onBack = { support = false },
                            compatibility = configuration?.compatibility, onPractice = ::startPractice)
                    }
                }
            } else {
                Column(Modifier.fillMaxSize()) {
                    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp),
                        verticalAlignment = Alignment.CenterVertically) {
                        Text("Device", style = MaterialTheme.typography.headlineMedium, modifier = Modifier.weight(1f))
                        TextButton(onClick = { support = true }) { Text("Help & support") }
                        additionalDeviceTools()
                    }
                    Box(Modifier.weight(1f)) {
                        CompositionLocalProvider(LocalV1StartPractice provides ::startPractice) {
                            deviceContent(
                                { scope -> navigation = navigation.finish(scope, currentRuntime) },
                                { navigation = navigation.select(V1AppDestination.MESSAGES) },
                            )
                        }
                    }
                }
            }
        } },
    )
    }
    }
}

@Composable
internal fun v1SupportSnapshot(state: TrailAppUiState): V1SafeDiagnosticSnapshot {
    val context = LocalContext.current
    fun label(value: String) = V1PublicDiagnosticLabel.create(value) ?: V1PublicDiagnosticLabel.create("Not available")!!
    val version = remember { context.packageManager.getPackageInfo(context.packageName, 0).versionName ?: "Not available" }
    val health = V1SupportHealthProjector.from(state)
    // I-250: firmware version and the device's readings come from the connected device itself.
    return V1SafeDiagnosticSnapshot(label(version), V1SupportDeviceProjector.firmware(state), label(Build.MODEL),
        label(Build.VERSION.RELEASE), V1SupportDeviceProjector.device(state), V1SupportRegionProjector.from(state),
        health.connection, health.radio, health.gps, health.power, null, health.lastCode,
        V1SupportDeviceProjector.readings(state))
}

/** The last connection problem as a fixed support code, shown only in Help & support (D-221 Q-9). */
internal fun BleRuntimeState?.connectionSupportCode(): String? = when (this) {
    is BleRuntimeState.Reconnecting -> connectionDiagnostic?.supportCode()
    is BleRuntimeState.Failed -> connectionDiagnostic?.supportCode()
    else -> null
}
