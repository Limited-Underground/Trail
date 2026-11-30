package io.github.nbjelanovic.otclient

import android.os.Build
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.Saver
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.*
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay

/** The real entry shell. Missing transport capabilities remain visibly unavailable. */
@Composable
internal fun V1HomeScreen(
    state: TrailAppUiState,
    liveRuntime: () -> BleRuntimeState?,
    onRefreshGroupConfirmation: () -> Boolean = { false },
    onConfirmGroupConfirmation: (V1GroupConfirmationOffer) -> Boolean = { false },
    onCancelGroupConfirmation: (V1GroupConfirmationOffer) -> Boolean = { false },
    additionalDeviceTools: @Composable () -> Unit = {},
    onSubmitQuickStatus: (V1QuickStatusRecipient, io.github.nbjelanovic.otprotocol.CompanionQuickStatus) -> Boolean = { _, _ -> false },
    onSubmitText: (V1QuickStatusRecipient, String) -> Boolean = { _, _ -> false },
    onBoardGroupAction: (V1BoardGroupAction) -> Boolean = { false },
    boardGroupLocationAuthority: ((V1BoardGroupSummary) -> V1GroupLocationAuthority?)? = null,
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
    var splashFinished by rememberSaveable { mutableStateOf(false) }
    LaunchedEffect(Unit) { delay(1_800); splashFinished = true }
    if (!splashFinished) {
        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
            Image(painterResource(R.drawable.limited_underground_trail),
                contentDescription = "Limited Underground MeshTrail",
                modifier = Modifier.fillMaxWidth().padding(24.dp))
        }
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
    val status = when (runtime) {
        is BleRuntimeState.Ready -> "Device connected"
        is BleRuntimeState.Reconnecting, BleRuntimeState.FindingReturningOwner -> "Reconnecting to device"
        is BleRuntimeState.Connecting, is BleRuntimeState.Negotiating -> "Connecting to device"
        is BleRuntimeState.AwaitingAuthorization -> "Let this phone connect"
        else -> if (bluetooth?.savedBoardRetryPending == true) "Waiting for device" else "No device connected"
    }
    V1AppShell(
        state = V1AppNavigationState.empty().select(destination),
        onDestinationSelected = { navigation = navigation.select(it) },
        messages = { retainedPages.SaveableStateProvider("messages") {
            V1MessagesScreen(status, onConnect = { navigation = navigation.beginSetup(currentRuntime()) },
                quickStatus = bluetooth?.quickStatus ?: V1QuickStatusState(), onSubmitQuickStatus = onSubmitQuickStatus,
                textMessages = bluetooth?.textMessages ?: V1TextState(), onSubmitText = onSubmitText)
        } },
        group = { retainedPages.SaveableStateProvider("group") {
            V1BoardGroupPanel(
                state = bluetooth?.groupRoster ?: V1BoardGroupState(),
                connected = connected,
                onAction = onBoardGroupAction,
                locationAuthority = boardGroupLocationAuthority,
                // Group locations moved here from the Device tab (D-221 Q-11); task 4 redesigns them.
                locationContent = { readySession?.let { GroupLocationSection(it.groupLocation) } },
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
            if (support) {
                Column(Modifier.fillMaxSize()) {
                    TextButton(onClick = { support = false }) { Text("Back to device") }
                    retainedDevicePages.SaveableStateProvider("support") {
                        V1SupportScreen(v1SupportSnapshot(state), deviceReading = readySession?.deviceParameters,
                            connectionCode = runtime.connectionSupportCode())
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
                        deviceContent(
                            { scope -> navigation = navigation.finish(scope, currentRuntime) },
                            { navigation = navigation.select(V1AppDestination.MESSAGES) },
                        )
                    }
                }
            }
        } },
    )
}

@Composable
internal fun V1MessagesScreen(connectionStatus: String, onConnect: () -> Unit,
    initiallyDirect: Boolean = false, initiallyEditing: Boolean = false,
    quickStatus: V1QuickStatusState = V1QuickStatusState(),
    onSubmitQuickStatus: (V1QuickStatusRecipient, io.github.nbjelanovic.otprotocol.CompanionQuickStatus) -> Boolean = { _, _ -> false },
    textMessages: V1TextState = V1TextState(),
    onSubmitText: (V1QuickStatusRecipient, String) -> Boolean = { _, _ -> false }) {
    val context = LocalContext.current
    var submissionNotice by remember(quickStatus.recipient) { mutableStateOf<String?>(null) }
    // D-219: the message being written survives a rotation.
    var messageDraft by rememberSaveable { mutableStateOf("") }
    fun chooseText(value: String): Boolean {
        val recipient = textMessages.recipient
        val refusal = V1TextComposer.refusal(value)
        if (refusal != null || recipient == null) {
            submissionNotice = refusal ?: V1TextComposer.AUTHORITY_UNAVAILABLE
            return false
        }
        val accepted = onSubmitText(recipient, value)
        submissionNotice = if (accepted) null else "Couldn't queue this message. Your draft is still here."
        return accepted
    }
    fun chooseStatus(value: String) {
        val status = V1QuickStatusComposer.fromTemplate(value)
        val recipient = quickStatus.recipient
        submissionNotice = when {
            status == null -> { chooseText(value); return }
            recipient == null -> V1QuickStatusComposer.AUTHORITY_UNAVAILABLE
            onSubmitQuickStatus(recipient, status) -> "Waiting for the device to confirm your status."
            else -> "Check whether your status arrived before sending it again."
        }
    }
    val preferences = remember { context.getSharedPreferences("v1-local-templates", 0) }
    val loadedTemplates = remember {
        V1QuickMessages.load { index ->
            check(index in (0 until V1QuickMessages.MAX_CUSTOM))
            preferences.getString("template-$index", null)?.let(V1QuickMessages::normalize)
        }
    }
    var templates by remember {
        mutableStateOf(loadedTemplates.orEmpty())
    }
    var saveFailed by rememberSaveable { mutableStateOf(false) }
    fun persist(value: List<String>): Boolean {
        if (loadedTemplates == null) return false
        // Only this dedicated preferences file is replaced; no connection/group state is touched.
        val saved = V1QuickMessages.save(value) { snapshot ->
            preferences.edit().clear().also { editor ->
                snapshot.forEachIndexed { index, text -> editor.putString("template-$index", text) }
            }.commit()
        }
        saveFailed = !saved
        if (saved) templates = value
        return saved
    }
    var direct by rememberSaveable { mutableStateOf(initiallyDirect) }
    var editing by rememberSaveable { mutableStateOf(initiallyEditing) }
    var text by rememberSaveable { mutableStateOf("") }
    var editingIndex by rememberSaveable { mutableStateOf<Int?>(null) }
    var editingOriginal by rememberSaveable { mutableStateOf<String?>(null) }
    var editText by rememberSaveable { mutableStateOf("") }
    var nearby by rememberSaveable { mutableStateOf(false) }
    androidx.activity.compose.BackHandler(enabled = nearby) { nearby = false }
    if (nearby) {
        V1PeopleScreen(V1PeopleScreenState(
            statusMessage = "Finding nearby people needs a device update."),
            onAction = { if (it == V1PeopleUiAction.Back) nearby = false })
        return
    }
    val focusManager = LocalFocusManager.current
    val fieldFocus = remember { FocusRequester() }
    val saveFocus = remember { FocusRequester() }
    val cancelFocus = remember { FocusRequester() }
    val index = editingIndex
    val formText = if (index == null) text else editText
    fun candidate(): List<String>? {
        if (editingIndex != index) return null
        return if (index == null) V1QuickMessages.add(templates, text)
            else editingOriginal?.let { V1QuickMessages.edit(templates, index, it, editText) }
    }
    val canSave = loadedTemplates != null && candidate() != null
    // Keep actions outside the scrolling content so the IME cannot push them below it.
    Column(Modifier.fillMaxSize()) {
    Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)) {
        Text("Messages", style = MaterialTheme.typography.headlineMedium)
        TextButton(onClick = onConnect) { Text(connectionStatus) }
        OutlinedButton(onClick = { nearby = true }) { Text("Nearby people") }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(selected = !direct, onClick = { direct = false }, label = { Text("Group") })
            FilterChip(selected = direct, onClick = { direct = true }, label = { Text("Direct") })
        }
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(if (direct) "No conversations yet" else "No group conversation", style = MaterialTheme.typography.titleLarge)
                Text(if (direct) "People who are visible nearby will appear here.\nThey need to accept your chat request first."
                    else "Use the Group tab to see groups on your device.")
                if (direct) {
                    OutlinedButton(onClick = { nearby = true }) { Text("Find nearby people") }
                    Text("Finding nearby people needs a device update.", style = MaterialTheme.typography.bodySmall)
                }
            }
        }
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text("Quick messages", style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
            TextButton(onClick = { if (editingIndex == null) editing = !editing },
                enabled = loadedTemplates != null && editingIndex == null) {
                Text(if (editing) "Done" else "Customize")
            }
        }
        Text("Quick statuses go to the other paired device.\nSaved messages stay on this phone until you send them.", style = MaterialTheme.typography.bodySmall)
        if (quickStatus.recipient == null) Text(V1QuickStatusComposer.AUTHORITY_UNAVAILABLE)
        submissionNotice?.let { Text(it) }
        if (!editing) {
            Text("Short message", style = MaterialTheme.typography.titleMedium)
            OutlinedTextField(value = messageDraft, onValueChange = { messageDraft = it },
                label = { Text("Write a message") }, minLines = 1, maxLines = 4, modifier = Modifier.fillMaxWidth())
            V1TextComposer.refusal(messageDraft)?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
            if (textMessages.queueUnavailable) Text("Saved messages couldn't be opened or updated.")
            else if (textMessages.recipient == null) Text(V1TextComposer.AUTHORITY_UNAVAILABLE)
            OutlinedButton(onClick = { if (chooseText(messageDraft)) messageDraft = "" },
                enabled = textMessages.recipient != null && V1TextComposer.refusal(messageDraft) == null,
                modifier = Modifier.heightIn(min = 48.dp)) { Text("Send text") }
        }
        // I-148: the saved conversation, both ways, oldest first; it stays after the link drops.
        val conversation = textMessages.history.ifEmpty {
            textMessages.queued.map { V1ConversationText(it.text, it.status, incoming = false) }
        }
        if (conversation.none { it.incoming }) textMessages.received?.let { Text("Received text: " + it) }
        conversation.forEach { message ->
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(12.dp)) {
                    Text(message.text)
                    Text(message.status, style = MaterialTheme.typography.bodySmall)
                }
            }
        }
        textMessages.outbound?.let {
            Text((if (textMessages.currentAttachment) "Message status: " else "Earlier connection: ") + V1QuickStatusComposer.evidence(it))
            if (textMessages.reason != 0) Text(V1TextComposer.reason(textMessages.reason))
        }
        if (quickStatus.recipient != null) {
            quickStatus.received?.let { Text("Received status: " + V1QuickStatusComposer.label(it)) }
            quickStatus.outbound?.let { Text(V1QuickStatusComposer.evidence(it)) }
        }
        if (loadedTemplates == null) {
            Text("MeshTrail couldn’t read your saved quick messages.")
        } else if (saveFailed) {
            Text("Your draft is still here because MeshTrail couldn’t confirm the save.")
        }
        val choices = if (editing) V1QuickMessages.builtIn else
            (V1QuickMessages.builtIn + io.github.nbjelanovic.otprotocol.CompanionQuickStatus.entries.map(V1QuickStatusComposer::label)).distinct()
        choices.forEach { value ->
            if (editing) Text(value) else V1QuickStatusChoice(value, quickStatus.recipient != null, textMessages.recipient != null) { chooseStatus(value) }
        }
        templates.forEachIndexed { index, template ->
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(12.dp)) {
                    Text(template)
                    if (!editing) V1QuickStatusChoice(template, quickStatus.recipient != null, textMessages.recipient != null) { chooseStatus(template) }
                    if (editing) {
                        TextButton(onClick = {
                            if (editingIndex == null && templates.getOrNull(index) == template) {
                                editingIndex = index
                                editingOriginal = template
                                editText = template
                            }
                        }, enabled = loadedTemplates != null && editingIndex == null,
                            modifier = Modifier.semantics { contentDescription = "Edit quick message ${index + 1}" }) {
                            Text("Edit")
                        }
                        Row {
                            TextButton(onClick = {
                                if (editingIndex == null && templates.getOrNull(index) == template)
                                    persist(V1QuickMessages.move(templates, index, -1))
                            },
                                enabled = loadedTemplates != null && editingIndex == null && index > 0,
                                modifier = Modifier.semantics { contentDescription = "Move quick message ${index + 1} up" }) { Text("Up") }
                            TextButton(onClick = {
                                if (editingIndex == null && templates.getOrNull(index) == template)
                                    persist(V1QuickMessages.move(templates, index, 1))
                            },
                                enabled = loadedTemplates != null && editingIndex == null && index < templates.lastIndex,
                                modifier = Modifier.semantics { contentDescription = "Move quick message ${index + 1} down" }) { Text("Down") }
                            TextButton(onClick = {
                                if (editingIndex == null && templates.getOrNull(index) == template)
                                    persist(templates.filterIndexed { i, _ -> i != index })
                            },
                                enabled = loadedTemplates != null && editingIndex == null,
                                modifier = Modifier.semantics { contentDescription = "Remove quick message ${index + 1}" }) { Text("Remove") }
                        }
                    }
                }
            }
        }
        if (editing) {
            val staleEdit = index != null && (index !in templates.indices || templates[index] != editingOriginal)
            OutlinedTextField(value = formText, onValueChange = {
                if (it.length <= V1QuickMessages.MAX_CHARS) {
                    if (index == null) text = it else editText = it
                }
            }, enabled = loadedTemplates != null,
                label = { Text(if (index == null) "Your quick message" else "Edit quick message") },
                isError = formText.isNotEmpty() && candidate() == null,
                // Templates reject control characters. Tab is form navigation here, not text,
                // while the field still wraps long messages and keeps normal editing shortcuts.
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Next),
                keyboardActions = KeyboardActions(onNext = { focusManager.moveFocus(FocusDirection.Next) }),
                modifier = Modifier.fillMaxWidth().focusRequester(fieldFocus)
                    .focusProperties {
                        next = if (canSave) saveFocus else if (index != null) cancelFocus else FocusRequester.Default
                    }
                    .onPreviewKeyEvent { event ->
                        if (event.key == Key.Tab && !event.isCtrlPressed && !event.isAltPressed && !event.isMetaPressed) {
                            if (event.type == KeyEventType.KeyDown) {
                                focusManager.moveFocus(if (event.isShiftPressed) FocusDirection.Previous else FocusDirection.Next)
                            }
                            true
                        } else false
                    }, supportingText = {
                    Text(when {
                        staleEdit -> "This quick message changed. Cancel the edit before choosing it again."
                        formText.isNotEmpty() && candidate() == null -> "Enter a different message with 1–160 characters of plain text."
                        else -> "${formText.length}/160 · ${templates.size}/12 custom messages"
                    })
                })
        }
    }
    if (editing) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Button(modifier = Modifier.weight(1f).heightIn(min = 48.dp).focusRequester(saveFocus)
                .focusProperties { previous = fieldFocus; next = if (index != null) cancelFocus else FocusRequester.Default },
                onClick = {
                candidate()?.let { value ->
                    if (persist(value)) {
                        if (index == null) text = "" else {
                            editingIndex = null
                            editingOriginal = null
                            editText = ""
                        }
                    }
                }
            }, enabled = canSave) {
                Text(if (index == null) "Save quick message" else "Save changes")
            }
            if (index != null) {
                OutlinedButton(modifier = Modifier.weight(1f).heightIn(min = 48.dp).focusRequester(cancelFocus)
                    .focusProperties { previous = if (canSave) saveFocus else fieldFocus },
                    onClick = {
                    focusManager.clearFocus()
                    editingIndex = null
                    editingOriginal = null
                    editText = ""
                }) { Text("Cancel edit") }
            }
        }
    }
    }
}

@Composable
private fun v1SupportSnapshot(state: TrailAppUiState): V1SafeDiagnosticSnapshot {
    val context = LocalContext.current
    fun label(value: String) = V1PublicDiagnosticLabel.create(value) ?: V1PublicDiagnosticLabel.create("Not available")!!
    val version = remember { context.packageManager.getPackageInfo(context.packageName, 0).versionName ?: "Not available" }
    val health = V1SupportHealthProjector.from(state)
    return V1SafeDiagnosticSnapshot(label(version), label("Not available"), label(Build.MODEL),
        label(Build.VERSION.RELEASE), label("Not available"), V1SupportRegionProjector.from(state), health.connection,
        health.radio, health.gps, health.power, null, health.lastCode)
}

/** Exact known labels keep fixed-status semantics; other templates use the strict text lane. */
@Composable
private fun V1QuickStatusChoice(text: String, currentRecipient: Boolean, textRecipient: Boolean, submit: () -> Unit) {
    val mapped = V1QuickStatusComposer.fromTemplate(text) != null
    val refusal = if (mapped) null else V1TextComposer.refusal(text)
    OutlinedButton(onClick = submit, enabled = if (mapped) currentRecipient else textRecipient && refusal == null,
        modifier = Modifier.heightIn(min = 48.dp)) { Text("Send: $text") }
    refusal?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
}

/** The last connection problem as a fixed support code, shown only in Help & support (D-221 Q-9). */
internal fun BleRuntimeState?.connectionSupportCode(): String? = when (this) {
    is BleRuntimeState.Reconnecting -> connectionDiagnostic?.supportCode()
    is BleRuntimeState.Failed -> connectionDiagnostic?.supportCode()
    else -> null
}
