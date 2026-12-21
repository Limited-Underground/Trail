@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.Saver
import kotlinx.coroutines.delay
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec

// UI restoration epoch only: never an identity, protocol field, or persisted preference.
private val nameEditorProcessEpoch=java.util.UUID.randomUUID().toString()

/** Shown when the chosen region has no radio profile in this device software (D-135, D-220). */
internal const val V1_REGION_WITHOUT_PROFILE_TEXT =
    "This device software can only send on the United States 915 MHz plan. " +
        "In other regions your device stays silent until an update adds that region."

/**
 * The device's own settings. In setup ([onboarding]) it shows one step at a time (steps 3 to 5 of
 * 5) with one main button; it reads the device's saved values by itself instead of offering
 * "Check saved" buttons. Outside setup it is the "This device" part of Settings.
 * One person name (D-221 Q-5): setup asks for it once and uses it on the device and for people nearby.
 */
@Composable
internal fun BleConfigurationPanel(session: BleActiveSession, controller: TrailUiController, onboarding: Boolean = false,
    /** Visual Batch 2 item 2.3: in Settings, only this card shows; null shows every card (tests, older callers). */
    settingsCard: V1SettingsChip? = null,
    onSetupComplete: (V1OnboardingScope) -> Unit = {}) {
    val state=session.configuration
    if(!state.available) {
        Text(if(onboarding) "Step 3 of 5 · Your device can't share its settings yet."
            else "Your device can't share its settings yet.")
        return
    }
    val scope=remember(session.companion.endpointToken,session.sessionNonce,state.editorSessionId) {
        V1OnboardingScope.from(session)
    }
    val binding=remember(controller) { V1OnboardingBinding(
        runtime={ (controller.state as? TrailAppUiState.BluetoothDevice)?.runtimeState },
        send={ command -> when(command) {
            V1OnboardingCommand.ReadName -> controller.readDeviceName()
            is V1OnboardingCommand.WriteName -> controller.writeDeviceName(command.value)
            V1OnboardingCommand.ReadRegion -> controller.readRadioRegion()
            is V1OnboardingCommand.WriteRegion -> controller.writeRadioRegion(command.selectionId)
            V1OnboardingCommand.ReadPublicProfile -> controller.readPublicProfile()
            is V1OnboardingCommand.WritePublicProfile -> controller.writePublicProfile(command.name,command.visible)
        } },
    ) }
    val stage=V1OnboardingProjection.stage(BleRuntimeState.Ready(session))
    val completeSetup by rememberUpdatedState(onSetupComplete)
    LaunchedEffect(scope,onboarding,stage,state.busy) {
        if(onboarding && stage==V1SetupStage.COMPLETE && !state.busy) completeSetup(scope)
    }
    fun submit(command: V1OnboardingCommand): Boolean = binding.submit(scope,command,onboarding)

    // Read each saved value by itself (the device answers one request at a time). A write
    // needs a fresh readback first; "Try again" appears only when the reads asked by themselves
    // did not answer (I-348: a read the app turned away is asked again, see V1SettingsRead).
    var nameRead by remember(scope) { mutableStateOf(V1SettingsRead()) }
    var regionRead by remember(scope) { mutableStateOf(V1SettingsRead()) }
    var publicRead by remember(scope) { mutableStateOf(V1SettingsRead()) }
    // A value that came back starts the next read's asks over (a saved region is read back by itself).
    LaunchedEffect(state.nameRevision) { if(state.nameRevision!=null) nameRead=V1SettingsRead() }
    LaunchedEffect(state.regionRevision) { if(state.regionRevision!=null) regionRead=V1SettingsRead() }
    LaunchedEffect(state.publicRevision) { if(state.publicRevision!=null) publicRead=V1SettingsRead() }
    LaunchedEffect(scope,onboarding,stage,state.busy,state.nameRevision,state.regionRevision,state.publicRevision,
        nameRead,regionRead,publicRead) {
        if(state.busy) return@LaunchedEffect
        val wantsName = !onboarding || stage==V1SetupStage.NAME_DEVICE
        val wantsRegion = state.regionAvailable && V1OnboardingProjection.nameVerified(state) &&
            (!onboarding || stage==V1SetupStage.CONFIRM_RADIO_REGION)
        val wantsPublic = state.publicProfileAvailable &&
            (!onboarding || stage==V1SetupStage.PUBLIC_PROFILE)
        when {
            wantsName && state.nameRevision==null && nameRead.due -> {
                if(nameRead.waitFirst) delay(V1SettingsRead.RETRY_MILLIS)
                nameRead=nameRead.after(submit(V1OnboardingCommand.ReadName))
            }
            wantsRegion && state.regionRevision==null && regionRead.due -> {
                if(regionRead.waitFirst) delay(V1SettingsRead.RETRY_MILLIS)
                regionRead=regionRead.after(submit(V1OnboardingCommand.ReadRegion))
            }
            wantsPublic && state.publicRevision==null && publicRead.due -> {
                if(publicRead.waitFirst) delay(V1SettingsRead.RETRY_MILLIS)
                publicRead=publicRead.after(submit(V1OnboardingCommand.ReadPublicProfile))
            }
        }
    }
    if(onboarding && stage==V1SetupStage.COMPLETE) return

    val editorScope="$nameEditorProcessEpoch:${state.editorSessionId}"
    val editorSaver=remember(editorScope) {
        Saver<BleDeviceNameEditor,Any>(
            save={ listOf(editorScope,it.text,it.edited,it.suggestion.orEmpty()) },
            restore={ BleDeviceNameEditor.restore(it,editorScope,"") })
    }
    var editor by rememberSaveable(state.editorSessionId,stateSaver=editorSaver) {
        mutableStateOf(BleDeviceNameEditor(""))
    }
    LaunchedEffect(state.editorSessionId, state.suggestedDeviceName, state.deviceName) {
        editor=editor.suggest(state.suggestedDeviceName, state.deviceName)
        // In Settings the field starts with the saved name, ready to change.
        if(!onboarding && !editor.edited && editor.text.isEmpty()) state.deviceName?.let { editor=editor.copy(text=it) }
    }
    val name=editor.text
    var regionChoice by rememberSaveable(session.sessionNonce) { mutableStateOf<Int?>(null) }
    // I-407 (2026-12-16 bench): Settings showed Discoverable on while the device was not. The switch starts off and
    // shows what the device reports, read again on every connection (the device may have been erased meanwhile) and
    // after every save; an unsaved change lasts only for this connection. During first setup, a device with no
    // saved profile yet offers Discoverable on as the person's choice.
    var publicText by rememberSaveable(editorScope,session.sessionNonce) { mutableStateOf("") }
    var publicVisible by rememberSaveable(editorScope,session.sessionNonce) { mutableStateOf(false) }
    var publicEdited by rememberSaveable(editorScope,session.sessionNonce) { mutableStateOf(false) }
    var publicTaken by rememberSaveable(editorScope,session.sessionNonce) { mutableStateOf<String?>(null) }
    LaunchedEffect(editorScope,session.sessionNonce,state.publicRevision,state.publicName,state.publiclyDiscoverable) {
        val revision=state.publicRevision ?: return@LaunchedEffect
        // No saved profile (revision 0) is not discoverable, whatever else the state says.
        val discoverable=state.publiclyDiscoverable ?: if(revision==0uL) false else return@LaunchedEffect
        // A new answer from the device (a read or a confirmed save) replaces what is shown.
        val answer="$revision:${state.publicName}:$discoverable"
        if(publicEdited && answer==publicTaken) return@LaunchedEffect
        publicTaken=answer
        publicEdited=false
        if(state.publicName!=null) publicText=state.publicName
        publicVisible=if(onboarding && revision==0uL) true else discoverable
    }
    val nameWritable = !state.busy && state.nameRevision!=null && state.nameRevision!=ULong.MAX_VALUE &&
        V1DeviceName.create(name.trim())!=null
    val regionWritable = !state.busy && state.regionRevision!=null && state.regionRevision!=ULong.MAX_VALUE
    val publicWritable = !state.busy && state.publicRevision!=null && state.publicRevision!=ULong.MAX_VALUE
    fun validPublic(value: String) = V1PublicName.create(value)!=null && CompanionPublicProfileCodec.validName(value)
    val busyNotice: @Composable () -> Unit = {
        if(state.busy) LinearProgressIndicator(Modifier.fillMaxWidth())
        // The session's default text describes a session without settings; this panel only runs with them.
        if(state.notice.isNotBlank() && state.notice!=BleConfigurationState().notice)
            Text(state.notice, style=MaterialTheme.typography.bodySmall)
    }

    if(onboarding) {
        V1SetupStepCard(when(stage) {
            V1SetupStage.NAME_DEVICE -> "Step 3 of 5 · Your name"
            V1SetupStage.CONFIRM_RADIO_REGION -> "Step 4 of 5 · Your radio region"
            else -> "Step 5 of 5 · Who can find you"
        }) {
            busyNotice()
            when(stage) {
                V1SetupStage.NAME_DEVICE -> {
                    Text("Your name is shown on your device's screen and to people nearby.")
                    OutlinedTextField(value=name,onValueChange={ editor=editor.edit(it) },label={ Text("Your name") },
                        enabled=!state.busy,singleLine=true,modifier=Modifier.fillMaxWidth())
                    Button(onClick={ submit(V1OnboardingCommand.WriteName(name.trim())) },enabled=nameWritable,
                        modifier=Modifier.fillMaxWidth()) { Text("Save and continue") }
                    RetryRead(state.nameRevision==null && nameRead.gaveUp && !state.busy) { nameRead=V1SettingsRead() }
                }
                V1SetupStage.CONFIRM_RADIO_REGION -> {
                    if(!state.regionAvailable) {
                        Text("Your device needs an update before you can choose its radio region.")
                    } else {
                        Text("Choose the region where you use your device. It follows the radio rules of that region.")
                        V1RegionChoices(regionChoice,!state.busy) { regionChoice=it.catalogId }
                        Button(onClick={ regionChoice?.let { submit(V1OnboardingCommand.WriteRegion(it)) } },
                            enabled=regionWritable && regionChoice!=null,modifier=Modifier.fillMaxWidth()) { Text("Save region") }
                        RetryRead(state.regionRevision==null && regionRead.gaveUp && !state.busy) { regionRead=V1SettingsRead() }
                    }
                }
                else -> {
                    if(!state.publicProfileAvailable) {
                        Text("Your device needs an update to finish this step.")
                    } else {
                        // One name per person: reuse the name from step 3 when it is valid here too.
                        val deviceName = state.deviceName?.trim().orEmpty()
                        val useDeviceName = validPublic(deviceName)
                        val publicName = if(useDeviceName) deviceName else publicText.trim()
                        Text("People nearby can find you by your name and ask to chat. They can't see your location or your group.")
                        if(!useDeviceName) {
                            OutlinedTextField(value=publicText,onValueChange={ publicText=it;publicEdited=true },
                                label={ Text("Your name for people nearby") },enabled=!state.busy,singleLine=true,
                                modifier=Modifier.fillMaxWidth())
                            if(publicText.isNotEmpty() && !validPublic(publicText.trim()))
                                Text("Use a shorter name with letters, numbers and ordinary name punctuation.")
                        }
                        VisibilitySwitch(publicVisible,!state.busy && state.publicRevision!=null) { publicVisible=it;publicEdited=true }
                        Button(onClick={ submit(V1OnboardingCommand.WritePublicProfile(publicName,publicVisible)) },
                            enabled=publicWritable && validPublic(publicName),modifier=Modifier.fillMaxWidth()) { Text("Finish setup") }
                        RetryRead(state.publicRevision==null && publicRead.gaveUp && !state.busy) { publicRead=V1SettingsRead() }
                    }
                }
            }
        }
        return
    }

    // Settings: "This device".
    Column(verticalArrangement=Arrangement.spacedBy(16.dp)) {
        busyNotice()
        fun shown(chip: V1SettingsChip) = settingsCard == null || settingsCard == chip
        if (shown(V1SettingsChip.NAME)) V1SettingsCard("Your name") {
            Text("Shown on your device's screen.")
            state.deviceName?.let { Text("Saved: $it") }
            OutlinedTextField(value=name,onValueChange={ editor=editor.edit(it) },label={ Text("Your name") },
                enabled=!state.busy,singleLine=true,modifier=Modifier.fillMaxWidth())
            Button(onClick={ submit(V1OnboardingCommand.WriteName(name.trim())) },enabled=nameWritable) { Text("Save name") }
            RetryRead(state.nameRevision==null && nameRead.gaveUp && !state.busy) { nameRead=V1SettingsRead() }
        }
        if (shown(V1SettingsChip.NEARBY)) V1SettingsCard("Name people nearby see") {
            if(state.publicProfileAvailable) {
                Text("People nearby can find you by this name and ask to chat. They can't see your location or your group.")
                // I-407: a device whose state was erased (a reflash, a factory reset) has no name; it is hidden until
                // one is saved. Said here, not left to the switch.
                if(state.publicRevision!=null && state.publicName==null)
                    Text(V1_NOT_DISCOVERABLE_NO_NAME,color=MaterialTheme.colorScheme.error)
                OutlinedTextField(value=publicText,onValueChange={ publicText=it;publicEdited=true },
                    label={ Text("Name people nearby see") },enabled=!state.busy,singleLine=true,modifier=Modifier.fillMaxWidth())
                if(publicText.isNotEmpty() && !validPublic(publicText.trim()))
                    Text("Use a shorter name with letters, numbers and ordinary name punctuation.")
                VisibilitySwitch(publicVisible,!state.busy && state.publicRevision!=null) { publicVisible=it;publicEdited=true }
                Button(onClick={ submit(V1OnboardingCommand.WritePublicProfile(publicText.trim(),publicVisible)) },
                    enabled=publicWritable && validPublic(publicText.trim())) { Text("Save") }
                RetryRead(state.publicRevision==null && publicRead.gaveUp && !state.busy) { publicRead=V1SettingsRead() }
            } else Text("Your device needs an update to change this.")
            // D-295: kept by the device (a device on older firmware has no such setting: not shown).
            val contactsOnly=(controller.state as? TrailAppUiState.BluetoothDevice)?.directChat?.contactsOnly
            LaunchedEffect(session.sessionNonce) { if(contactsOnly==null) controller.submitDirectAction(V1DirectAction.ReadContactsOnly) }
            if(contactsOnly!=null) ContactsOnlySwitch(contactsOnly) { controller.submitDirectAction(V1DirectAction.SetContactsOnly(it)) }
        }
        if (shown(V1SettingsChip.REGION)) V1SettingsCard("Radio region") {
            if(state.regionAvailable && V1OnboardingProjection.nameVerified(state)) {
                Text("Saved: ${V1RadioRegion.fromSelectionId(state.regionSelectionId)?.label
                    ?: if(state.regionRevision==0uL) "Not chosen yet" else "Not checked yet"}")
                V1RegionChoices(regionChoice ?: state.regionSelectionId,!state.busy) { regionChoice=it.catalogId }
                Button(onClick={ regionChoice?.let { submit(V1OnboardingCommand.WriteRegion(it)) } },
                    enabled=regionWritable && regionChoice!=null) { Text("Save region") }
                RetryRead(state.regionRevision==null && regionRead.gaveUp && !state.busy) { regionRead=V1SettingsRead() }
            } else if(!state.regionAvailable) {
                Text("Your device needs an update before you can choose its radio region.")
            } else {
                Text("Save your name first.")
            }
        }
        if (shown(V1SettingsChip.CLOCK)) V1SettingsCard("Device clock") {
            Text("Your device clock follows your phone's time and format.")
            OutlinedButton(onClick={ controller.synchronizeDisplayTime() },enabled=!state.busy) { Text("Set clock from phone") }
        }
    }
}

@Composable
private fun V1SetupStepCard(title: String, content: @Composable ColumnScope.() -> Unit) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp),verticalArrangement=Arrangement.spacedBy(12.dp)) {
            Text(title,style=MaterialTheme.typography.titleLarge,modifier=Modifier.semantics { heading() })
            content()
        }
    }
}

/** Visual Batch 2 item 2.3 (D-349): Settings › This device shows one card at a time, picked by these chips. */
internal enum class V1SettingsChip(@androidx.annotation.StringRes val label: Int) {
    NAME(R.string.settings_chip_name),
    NEARBY(R.string.settings_chip_nearby),
    REGION(R.string.settings_chip_region),
    CLOCK(R.string.settings_chip_clock),
    ERASE(R.string.settings_chip_erase),
}

@Composable
internal fun V1SettingsCard(title: String, content: @Composable ColumnScope.() -> Unit) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp),verticalArrangement=Arrangement.spacedBy(8.dp)) {
            Text(title,style=MaterialTheme.typography.titleMedium,modifier=Modifier.semantics { heading() })
            content()
        }
    }
}

/**
 * I-348 (2026-12-13 bench, both phones twice): after a board's settings were erased and the phone reconnected, setup
 * stopped on "Step 4 of 5 · Your radio region" with Save region greyed and "Your device didn't answer yet.", though the
 * board had kept its region; Try again cleared it at once. The board's log shows no region read until Try again: the
 * screen asked while the app's lane to the device was held (the status read, the first chat and group polls after a
 * connection), the app turned the read away without sending it, and the screen counted it as asked.
 *
 * Now only a read that went out counts. One turned away is asked again after [RETRY_MILLIS], up to [MAX_REFUSED] times;
 * one that went out and got no answer is asked once more ([MAX_UNANSWERED]). Try again shows only after that, and
 * starts these asks over.
 */
internal data class V1SettingsRead(val sent: Int = 0, val refused: Int = 0) {
    /** The screen asks for the value (after [RETRY_MILLIS] when [waitFirst]). */
    val due: Boolean get() = sent <= MAX_UNANSWERED && refused < MAX_REFUSED
    /** An earlier ask was turned away or went unanswered: wait a moment first. */
    val waitFirst: Boolean get() = sent > 0 || refused > 0
    /** The asks made by themselves are used up: "Your device didn't answer yet." with Try again. */
    val gaveUp: Boolean get() = !due
    /** [asked]: the read went out to the device (false: the app turned it away). */
    fun after(asked: Boolean) = if(asked) copy(sent=sent+1) else copy(refused=refused+1)

    companion object {
        const val RETRY_MILLIS = 1_500L
        const val MAX_REFUSED = 10
        const val MAX_UNANSWERED = 1
    }
}

@Composable
private fun RetryRead(visible: Boolean, retry: () -> Unit) {
    if(!visible) return
    Text("Your device didn't answer yet.",style=MaterialTheme.typography.bodySmall)
    OutlinedButton(onClick=retry) { Text("Try again") }
}

/** D-295: "Only my contacts can ask to chat", saved on the device at once. */
internal object V1ContactsOnlyText {
    const val TITLE = "Only my contacts can ask to chat"
    const val HELP = "Requests from devices you haven't chatted with are ignored. They aren't told."
}

@Composable
private fun ContactsOnlySwitch(checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(12.dp)) {
        Column(Modifier.weight(1f)) {
            Text(V1ContactsOnlyText.TITLE)
            Text(V1ContactsOnlyText.HELP,style=MaterialTheme.typography.bodySmall)
        }
        Switch(checked=checked,onCheckedChange=onChange)
    }
}

@Composable
private fun VisibilitySwitch(checked: Boolean, enabled: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(12.dp)) {
        // D-271 (DESIGN.md 4.1): Settings > Discoverable.
        Column(Modifier.weight(1f)) {
            Text("Discoverable")
            Text("Let people nearby find this device by its name.",style=MaterialTheme.typography.bodySmall)
        }
        Switch(checked=checked,onCheckedChange=onChange,enabled=enabled)
    }
}

/** All catalog regions (D-220) with plain names; a region without a radio profile says so. */
@Composable
private fun V1RegionChoices(selectedId: Int?, enabled: Boolean, onSelect: (V1RadioRegion) -> Unit) {
    Column(Modifier.selectableGroup()) {
        V1RadioRegion.entries.forEach { region ->
            Row(
                Modifier.fillMaxWidth().heightIn(min=48.dp).selectable(
                    selected=selectedId==region.catalogId,enabled=enabled,role=Role.RadioButton,
                    onClick={ onSelect(region) },
                ),
                verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp),
            ) {
                RadioButton(selected=selectedId==region.catalogId,onClick=null,enabled=enabled)
                Text(region.label)
            }
        }
    }
    val selected=V1RadioRegion.entries.firstOrNull { it.catalogId==selectedId }
    if(selected!=null && selected !in V1_RADIO_REGIONS_WITH_FIRMWARE_PROFILE) {
        Text(V1_REGION_WITHOUT_PROFILE_TEXT,style=MaterialTheme.typography.bodySmall)
    }
}

/** I-407: the device has no name for people nearby (its state was erased), so it is not discoverable. */
internal const val V1_NOT_DISCOVERABLE_NO_NAME =
    "Not discoverable: no name set on your device. Enter the name people nearby see and save it."
