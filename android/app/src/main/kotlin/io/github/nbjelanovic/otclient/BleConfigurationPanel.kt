@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package io.github.nbjelanovic.otclient

import androidx.compose.ui.res.stringResource
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.Saver
import kotlinx.coroutines.delay
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec

// UI restoration epoch only: never an identity, protocol field, or persisted preference.
private val nameEditorProcessEpoch=java.util.UUID.randomUUID().toString()

/**
 * The device's own settings. In setup ([onboarding]) it shows one step at a time (steps 3 to 5 of
 * 5) with one main button; it reads the device's saved values by itself instead of offering
 * "Check saved" buttons. Outside setup it is the "This device" part of Settings.
 * One person name (D-221 Q-5, D-423): setup and Settings ask for it once; it is saved on the device and as the name
 * others see. Discoverable is saved on its own.
 */
@Composable
internal fun BleConfigurationPanel(session: BleActiveSession, controller: TrailUiController, onboarding: Boolean = false,
    /** Visual Batch 2 item 2.3: in Settings, only this card shows; null shows every card (tests, older callers). */
    settingsCard: V1SettingsChip? = null,
    onSetupComplete: (V1OnboardingScope) -> Unit = {}) {
    val state=session.configuration
    if(!state.available) {
        Text(stringResource(if(onboarding) R.string.ds_unavailable_setup else R.string.ds_unavailable))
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
            is V1OnboardingCommand.SaveName -> controller.savePersonName(command.name,command.visible)
        } },
    ) }
    val stage=V1OnboardingProjection.stage(BleRuntimeState.Ready(session))
    val completeSetup by rememberUpdatedState(onSetupComplete)
    LaunchedEffect(scope,onboarding,stage,state.busy) {
        if(onboarding && stage==V1SetupStage.COMPLETE && !state.busy) completeSetup(scope)
    }
    fun submit(command: V1OnboardingCommand): Boolean = binding.submit(scope,command,onboarding)
    // I-558: a save waits for the device by itself. One the app can't take at all is said where it was pressed.
    var refused by remember(scope) { mutableStateOf<V1SettingsItem?>(null) }
    val focus=LocalFocusManager.current
    fun save(item: V1SettingsItem, command: V1OnboardingCommand) {
        focus.clearFocus()
        refused=item.takeIf { !submit(command) }
    }
    val idle=state.saving==null
    fun failed(item: V1SettingsItem) = idle && (state.saveFailed==item || refused==item)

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
    LaunchedEffect(scope,onboarding,stage,state.busy,state.saving,state.nameRevision,state.regionRevision,state.publicRevision,
        nameRead,regionRead,publicRead) {
        if(state.busy || state.saving!=null) return@LaunchedEffect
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
    LaunchedEffect(state.editorSessionId, state.suggestedDeviceName, state.deviceName, state.publicRevision, state.publicName) {
        editor=editor.suggest(state.suggestedDeviceName, state.deviceName)
        // In Settings the field starts with the name others see (D-423), ready to change.
        if(!onboarding && !editor.edited) V1PersonName.shown(state)?.let { editor=editor.copy(text=it) }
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
    val nameWritable = idle && state.nameRevision!=null && state.nameRevision!=ULong.MAX_VALUE &&
        V1PersonName.valid(name.trim())
    val regionWritable = idle && state.regionRevision!=null && state.regionRevision!=ULong.MAX_VALUE
    val publicWritable = idle && state.publicRevision!=null && state.publicRevision!=ULong.MAX_VALUE
    // I-558: the open keyboard covers the button, so its Done saves too.
    val nameReady = nameWritable && (publicWritable || !state.publicProfileAvailable)
    fun saveName() = save(V1SettingsItem.NAME,V1OnboardingCommand.SaveName(name.trim()))
    fun saveSetupName() = save(V1SettingsItem.NAME,V1OnboardingCommand.WriteName(name.trim()))
    fun validPublic(value: String) = V1PublicName.create(value)!=null && CompanionPublicProfileCodec.validName(value)
    val busyNotice: @Composable () -> Unit = {
        if(state.busy || !idle) LinearProgressIndicator(Modifier.fillMaxWidth())
        // The session's default text describes a session without settings; this panel only runs with them.
        // D-423: a read after a failed save says "confirmed"; the failure is what counts and is said at the name.
        if(state.notice.isNotBlank() && state.notice!=BleConfigurationState().notice && state.saveFailed==null &&
            state.nameSave!=V1NameSave.FAILED && state.nameSave!=V1NameSave.HALF)
            Text(state.notice, style=MaterialTheme.typography.bodySmall)
    }

    // I-605: after every reconnect the values are read again. Until they are known this is no setup step, and a device
    // whose setup is finished shows none while the app is busy with it.
    if(onboarding && state.saving==null) {
        val reading=when(stage) {
            V1SetupStage.NAME_DEVICE -> state.nameRevision==null && !nameRead.gaveUp
            V1SetupStage.CONFIRM_RADIO_REGION -> state.regionAvailable && state.regionRevision==null && !regionRead.gaveUp
            else -> state.publicProfileAvailable && state.publicRevision==null && !publicRead.gaveUp
        }
        if(reading) {
            Text(stringResource(R.string.ds_reading),style=MaterialTheme.typography.bodyMedium)
            LinearProgressIndicator(Modifier.fillMaxWidth())
            return
        }
        if(stage==V1SetupStage.PUBLIC_PROFILE && V1OnboardingProjection.publicVerified(state)) return
    }
    if(onboarding) {
        V1SetupStepCard(stringResource(when(stage) {
            V1SetupStage.NAME_DEVICE -> R.string.ds_step_name
            V1SetupStage.CONFIRM_RADIO_REGION -> R.string.ds_step_region
            else -> R.string.ds_step_profile
        })) {
            busyNotice()
            when(stage) {
                V1SetupStage.NAME_DEVICE -> {
                    Text(stringResource(R.string.ds_name_body_setup))
                    OutlinedTextField(value=name,onValueChange={ editor=editor.edit(it) },label={ Text(stringResource(R.string.ds_name_label)) },
                        enabled=idle,singleLine=true,modifier=Modifier.fillMaxWidth(),
                        keyboardOptions=KeyboardOptions(imeAction=ImeAction.Done),keyboardActions=KeyboardActions(onDone={ if(nameWritable) saveSetupName() }))
                    if(name.isNotEmpty() && !V1PersonName.valid(name.trim())) Text(stringResource(R.string.ds_public_invalid))
                    NameSaveProblem(null,failed(V1SettingsItem.NAME))
                    SaveButton(R.string.ds_save_continue,state.saving==V1SettingsItem.NAME,nameWritable,Modifier.fillMaxWidth()) { saveSetupName() }
                    RetryRead(state.nameRevision==null && nameRead.gaveUp && !state.busy) { nameRead=V1SettingsRead() }
                }
                V1SetupStage.CONFIRM_RADIO_REGION -> {
                    if(!state.regionAvailable) {
                        Text(stringResource(R.string.ds_region_needs_update))
                    } else {
                        Text(stringResource(R.string.ds_region_body))
                        V1RegionChoices(regionChoice,idle) { regionChoice=it.catalogId }
                        SaveProblem(failed(V1SettingsItem.REGION))
                        SaveButton(R.string.ds_save_region,state.saving==V1SettingsItem.REGION,regionWritable && regionChoice!=null,
                            Modifier.fillMaxWidth()) { regionChoice?.let { save(V1SettingsItem.REGION,V1OnboardingCommand.WriteRegion(it)) } }
                        RetryRead(state.regionRevision==null && regionRead.gaveUp && !state.busy) { regionRead=V1SettingsRead() }
                    }
                }
                else -> {
                    if(!state.publicProfileAvailable) {
                        Text(stringResource(R.string.ds_profile_needs_update))
                    } else {
                        // One name per person: reuse the name from step 3 when it is valid here too.
                        val deviceName = state.deviceName?.trim().orEmpty()
                        val useDeviceName = V1PersonName.valid(deviceName)
                        val publicName = if(useDeviceName) deviceName else publicText.trim()
                        val finishReady=publicWritable && V1PersonName.valid(publicName)
                        fun finishSetup() = save(V1SettingsItem.NAME,V1OnboardingCommand.SaveName(publicName,publicVisible))
                        Text(stringResource(R.string.ds_profile_body_setup))
                        if(!useDeviceName) {
                            OutlinedTextField(value=publicText,onValueChange={ publicText=it;publicEdited=true },
                                label={ Text(stringResource(R.string.ds_name_label)) },enabled=idle,singleLine=true,
                                modifier=Modifier.fillMaxWidth(),keyboardOptions=KeyboardOptions(imeAction=ImeAction.Done),
                                keyboardActions=KeyboardActions(onDone={ if(finishReady) finishSetup() }))
                            if(publicText.isNotEmpty() && !V1PersonName.valid(publicText.trim()))
                                Text(stringResource(R.string.ds_public_invalid))
                        }
                        NameSaveProblem(state.nameSave.takeIf { idle },failed(V1SettingsItem.NAME))
                        VisibilitySwitch(publicVisible,idle && state.publicRevision!=null) { publicVisible=it;publicEdited=true }
                        // D-423: a name from step 3 is on the device already; another one is saved in both places.
                        SaveButton(R.string.ds_finish,state.saving==V1SettingsItem.NAME,finishReady,Modifier.fillMaxWidth()) { finishSetup() }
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
        if (shown(V1SettingsChip.NAME)) V1SettingsCard(stringResource(R.string.ds_name_label)) {
            Text(stringResource(R.string.ds_name_body))
            Text(stringResource(R.string.ds_name_groups))
            V1PersonName.shown(state)?.let { Text(stringResource(R.string.ds_saved, it)) }
            // D-423: the two names were different before, or only half was saved. Nothing changes until Save.
            if(state.nameSave!=V1NameSave.FAILED && state.nameSave!=V1NameSave.HALF) V1PersonName.differing(state)?.let { Text(stringResource(R.string.ds_name_differs, it)) }
            OutlinedTextField(value=name,onValueChange={ editor=editor.edit(it) },label={ Text(stringResource(R.string.ds_name_label)) },
                enabled=idle,singleLine=true,modifier=Modifier.fillMaxWidth(),
                keyboardOptions=KeyboardOptions(imeAction=ImeAction.Done),keyboardActions=KeyboardActions(onDone={ if(nameReady) saveName() }))
            if(name.isNotEmpty() && !V1PersonName.valid(name.trim())) Text(stringResource(R.string.ds_public_invalid))
            NameSaveProblem(state.nameSave.takeIf { idle },failed(V1SettingsItem.NAME))
            SaveButton(R.string.ds_save_name,state.saving==V1SettingsItem.NAME,nameReady) { saveName() }
            val nameGaveUp=state.nameRevision==null && nameRead.gaveUp
            val publicGaveUp=state.publicProfileAvailable && state.publicRevision==null && publicRead.gaveUp
            RetryRead((nameGaveUp || publicGaveUp) && !state.busy) {
                if(nameGaveUp) nameRead=V1SettingsRead()
                if(publicGaveUp) publicRead=V1SettingsRead()
            }
        }
        if (shown(V1SettingsChip.NEARBY)) V1SettingsCard(stringResource(R.string.ds_nearby_title)) {
            if(state.publicProfileAvailable) {
                Text(stringResource(R.string.ds_nearby_body))
                // I-407: a device whose state was erased (a reflash, a factory reset) has no name; it is hidden until
                // one is saved. Said here, not left to the switch.
                if(state.publicRevision!=null && state.publicName==null)
                    Text(stringResource(R.string.ds_not_discoverable_no_name),color=MaterialTheme.colorScheme.error)
                VisibilitySwitch(publicVisible,idle && state.publicRevision!=null) { publicVisible=it;publicEdited=true }
                SaveProblem(failed(V1SettingsItem.NEARBY))
                SaveButton(R.string.ds_save,state.saving==V1SettingsItem.NEARBY,publicWritable && state.publicName?.let(::validPublic)==true) {
                    state.publicName?.let { save(V1SettingsItem.NEARBY,V1OnboardingCommand.WritePublicProfile(it,publicVisible)) }
                }
                RetryRead(state.publicRevision==null && publicRead.gaveUp && !state.busy) { publicRead=V1SettingsRead() }
            } else Text(stringResource(R.string.ds_change_needs_update))
            // D-295: kept by the device (a device on older firmware has no such setting: not shown).
            val direct=(controller.state as? TrailAppUiState.BluetoothDevice)?.directChat
            LaunchedEffect(session.sessionNonce) {
                if(direct?.contactsOnly!=null) return@LaunchedEffect
                // I-558: a read turned away because another action waits is asked again; before, the switch stayed away.
                repeat(V1SettingsRead.MAX_REFUSED) {
                    if(controller.submitDirectAction(V1DirectAction.ReadContactsOnly)) return@LaunchedEffect
                    delay(V1SettingsRead.RETRY_MILLIS)
                }
            }
            if(direct?.contactsOnly!=null) {
                var contactsRefused by remember(session.sessionNonce) { mutableStateOf(false) }
                ContactsOnlySwitch(direct.contactsOnlySaving ?: direct.contactsOnly,direct.contactsOnlySaving==null) {
                    contactsRefused=!controller.submitDirectAction(V1DirectAction.SetContactsOnly(it))
                }
                if(direct.contactsOnlySaving!=null) Text(stringResource(R.string.ds_saving),style=MaterialTheme.typography.bodySmall)
                SaveProblem(direct.contactsOnlySaving==null && (direct.contactsOnlyFailed || contactsRefused))
            }
        }
        if (shown(V1SettingsChip.REGION)) V1SettingsCard(stringResource(R.string.ds_region_title)) {
            if(state.regionAvailable && V1OnboardingProjection.nameVerified(state)) {
                val notYet = stringResource(R.string.ds_region_not_chosen).takeIf { state.regionRevision==0uL } ?: stringResource(R.string.ds_region_not_checked)
                Text(stringResource(R.string.ds_saved, V1RadioRegion.fromSelectionId(state.regionSelectionId)?.label ?: notYet))
                V1RegionChoices(regionChoice ?: state.regionSelectionId,idle) { regionChoice=it.catalogId }
                SaveProblem(failed(V1SettingsItem.REGION))
                SaveButton(R.string.ds_save_region,state.saving==V1SettingsItem.REGION,regionWritable && regionChoice!=null) {
                    regionChoice?.let { save(V1SettingsItem.REGION,V1OnboardingCommand.WriteRegion(it)) }
                }
                RetryRead(state.regionRevision==null && regionRead.gaveUp && !state.busy) { regionRead=V1SettingsRead() }
            } else if(!state.regionAvailable) {
                Text(stringResource(R.string.ds_region_needs_update))
            } else {
                Text(stringResource(R.string.ds_name_first))
            }
        }
        if (shown(V1SettingsChip.CLOCK)) V1SettingsCard(stringResource(R.string.ds_clock_title)) {
            Text(stringResource(R.string.ds_clock_body))
            SaveProblem(failed(V1SettingsItem.CLOCK))
            OutlinedButton(onClick={ refused=V1SettingsItem.CLOCK.takeIf { !controller.synchronizeDisplayTime() } },enabled=idle) {
                Text(stringResource(if(state.saving==V1SettingsItem.CLOCK) R.string.ds_saving else R.string.ds_clock_button))
            }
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
    Text(stringResource(R.string.ds_no_answer),style=MaterialTheme.typography.bodySmall)
    OutlinedButton(onClick=retry) { Text(stringResource(R.string.ds_try_again)) }
}

/** D-423: the device did not confirm the name in both places; it stays until a save (or a later read) shows it did. */
@Composable
private fun NameSaveProblem(save: V1NameSave?, failed: Boolean) {
    val text=when {
        save==V1NameSave.HALF -> R.string.ds_name_half_saved
        save==V1NameSave.FAILED || failed -> R.string.ds_name_not_saved
        else -> return
    }
    Text(stringResource(text),color=MaterialTheme.colorScheme.error)
}

/** I-558: the device did not confirm this card's save. */
@Composable
private fun SaveProblem(visible: Boolean) {
    if(visible) Text(stringResource(R.string.ds_not_saved),color=MaterialTheme.colorScheme.error)
}

/** I-558: one press is enough; the button says so until the device has answered. */
@Composable
private fun SaveButton(@androidx.annotation.StringRes label: Int, saving: Boolean, enabled: Boolean, modifier: Modifier=Modifier, onClick: () -> Unit) {
    Button(onClick=onClick,enabled=enabled && !saving,modifier=modifier) { Text(stringResource(if(saving) R.string.ds_saving else label)) }
}

@Composable
private fun ContactsOnlySwitch(checked: Boolean, enabled: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(12.dp)) {
        Column(Modifier.weight(1f)) {
            // D-295: "Only my contacts can ask to chat", saved on the device at once.
            Text(stringResource(R.string.ds_contacts_only_title))
            Text(stringResource(R.string.ds_contacts_only_help),style=MaterialTheme.typography.bodySmall)
        }
        Switch(checked=checked,onCheckedChange=onChange,enabled=enabled)
    }
}

@Composable
private fun VisibilitySwitch(checked: Boolean, enabled: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(12.dp)) {
        // D-271 (DESIGN.md 4.1): Settings > Discoverable.
        Column(Modifier.weight(1f)) {
            Text(stringResource(R.string.ds_discoverable))
            Text(stringResource(R.string.ds_discoverable_body),style=MaterialTheme.typography.bodySmall)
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
        // D-135, D-220: the chosen region has no radio profile in this device software.
        Text(stringResource(R.string.ds_region_without_profile),style=MaterialTheme.typography.bodySmall)
    }
}
