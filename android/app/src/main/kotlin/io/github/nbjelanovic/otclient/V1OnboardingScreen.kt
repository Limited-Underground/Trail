package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Card
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.movableContentOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

data class V1OnboardingScreenState(
    val stage: V1SetupStage = V1SetupStage.MATCH_DEVICE,
    val setupLabel: String? = null,
    val deviceName: String = "",
    val publicName: String = "",
    val publiclyDiscoverable: Boolean = true,
    val availableRegions: List<V1RadioRegion> = emptyList(),
    val canSubmit: Boolean = false,
    val statusMessage: String? = null,
    val isBusy: Boolean = false,
)

sealed interface V1OnboardingUiAction {
    data class MatchDevice(val label: String) : V1OnboardingUiAction
    data class SaveDeviceName(val name: String) : V1OnboardingUiAction
    data class VerifyRegion(val region: V1RadioRegion) : V1OnboardingUiAction
    data class SavePublicProfile(val name: String, val visible: Boolean) : V1OnboardingUiAction
    data object Finish : V1OnboardingUiAction
    data object Back : V1OnboardingUiAction
}

/**
 * Renders the earliest caller-verified incomplete step. Inputs emit requests;
 * a button press cannot create authorization or device configuration receipts.
 */
@Composable
fun V1OnboardingScreen(
    state: V1OnboardingScreenState,
    onAction: (V1OnboardingUiAction) -> Unit,
    modifier: Modifier = Modifier,
    footer: @Composable () -> Unit = {},
    connectionContent: @Composable () -> Unit = {},
    showStepNumber: Boolean = true,
) {
    val currentState by rememberUpdatedState(state)
    val currentAction by rememberUpdatedState(onAction)
    val currentConnectionContent by rememberUpdatedState(connectionContent)
    // Keep field composition identity stable when the responsive layout moves it.
    val retainedFields = remember {
        movableContentOf { V1OnboardingFields(currentState, currentAction, currentConnectionContent) }
    }
    Column(
        modifier.verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Text(stringResource(R.string.setup_title), style = MaterialTheme.typography.headlineMedium,
            modifier = Modifier.semantics { heading() })
        if (showStepNumber && state.stage != V1SetupStage.COMPLETE) {
            Text(stringResource(R.string.setup_step, state.stage.ordinal + 1, 5))
        }
        BoxWithConstraints(Modifier.fillMaxWidth()) {
            if (maxWidth >= 720.dp) {
                Row(horizontalArrangement = Arrangement.spacedBy(24.dp)) {
                    Column(Modifier.weight(0.8f), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                        V1OnboardingExplanation(state)
                    }
                    Column(Modifier.weight(1.2f), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                        retainedFields()
                    }
                }
            } else {
                Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
                    V1OnboardingExplanation(state)
                    retainedFields()
                }
            }
        }
        footer()
    }
}

@Composable
private fun V1OnboardingExplanation(state: V1OnboardingScreenState) {
    val title = stringResource(when (state.stage) {
        V1SetupStage.MATCH_DEVICE -> R.string.setup_find_title
        V1SetupStage.SECURE_PAIR_AND_AUTHORIZE -> R.string.setup_connect_title
        V1SetupStage.NAME_DEVICE -> R.string.setup_name_title
        V1SetupStage.CONFIRM_RADIO_REGION -> R.string.setup_region_title
        V1SetupStage.PUBLIC_PROFILE -> R.string.setup_profile_title
        V1SetupStage.COMPLETE -> R.string.setup_ready_title
    })
    val explanation = stringResource(when (state.stage) {
        V1SetupStage.MATCH_DEVICE -> R.string.setup_find_body
        V1SetupStage.SECURE_PAIR_AND_AUTHORIZE -> R.string.setup_connect_body
        V1SetupStage.NAME_DEVICE -> R.string.setup_name_body
        V1SetupStage.CONFIRM_RADIO_REGION -> R.string.setup_region_body
        V1SetupStage.PUBLIC_PROFILE -> R.string.setup_profile_body
        V1SetupStage.COMPLETE -> R.string.setup_ready_body
    })
    Text(title, style = MaterialTheme.typography.titleLarge,
        modifier = Modifier.semantics { heading() })
    Text(explanation, color = MaterialTheme.colorScheme.onSurfaceVariant)
    state.statusMessage?.let { Text(it, style = MaterialTheme.typography.bodyMedium) }
    if (state.isBusy) LinearProgressIndicator(Modifier.fillMaxWidth())
}

@Composable
private fun V1OnboardingFields(
    state: V1OnboardingScreenState,
    onAction: (V1OnboardingUiAction) -> Unit,
    connectionContent: @Composable () -> Unit,
) {
    val enabled = state.canSubmit && !state.isBusy
    when (state.stage) {
        V1SetupStage.MATCH_DEVICE -> {
            connectionContent()
            state.setupLabel?.let { label ->
                V1SetupCard {
                    Text(label, style = MaterialTheme.typography.headlineSmall)
                    Text(stringResource(R.string.setup_match_question))
                    Button(
                        onClick = { onAction(V1OnboardingUiAction.MatchDevice(label)) },
                        enabled = enabled && V1SetupLabel.create(label) != null,
                        modifier = Modifier.fillMaxWidth(),
                    ) { Text(stringResource(R.string.setup_match_button)) }
                }
            }
        }
        V1SetupStage.SECURE_PAIR_AND_AUTHORIZE -> {
            state.setupLabel?.let { Text(it, style = MaterialTheme.typography.titleMedium) }
            connectionContent()
            Text(stringResource(R.string.setup_waiting_accept), color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        V1SetupStage.NAME_DEVICE -> {
            var name by rememberSaveable(state.setupLabel) { mutableStateOf(state.deviceName) }
            V1SetupCard {
                OutlinedTextField(
                    value = name,
                    onValueChange = { if (it.length <= V1_DEVICE_NAME_MAX_CHARS) name = it },
                    label = { Text(stringResource(R.string.setup_device_name_label)) },
                    supportingText = { Text("${name.length}/$V1_DEVICE_NAME_MAX_CHARS") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth(),
                )
                Button(
                    onClick = { onAction(V1OnboardingUiAction.SaveDeviceName(name.trim())) },
                    enabled = enabled && V1DeviceName.create(name.trim()) != null,
                    modifier = Modifier.fillMaxWidth(),
                ) { Text(stringResource(R.string.setup_save_name)) }
            }
        }
        V1SetupStage.CONFIRM_RADIO_REGION -> {
            // A region must be deliberately selected; locale never selects it.
            var selectedCode by rememberSaveable(state.setupLabel) { mutableStateOf<String?>(null) }
            V1SetupCard {
                if (state.availableRegions.isEmpty()) {
                    Text(stringResource(R.string.setup_regions_waiting))
                }
                state.availableRegions.forEach { region ->
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                        Column(Modifier.weight(1f)) {
                            Text(region.plainName, style = MaterialTheme.typography.titleMedium)
                            Text(region.publicCode)
                        }
                        RadioButton(selected = selectedCode == region.publicCode,
                            onClick = { selectedCode = region.publicCode }, enabled = !state.isBusy)
                    }
                }
                val selected = state.availableRegions.firstOrNull { it.publicCode == selectedCode }
                Button(
                    onClick = { selected?.let { onAction(V1OnboardingUiAction.VerifyRegion(it)) } },
                    enabled = enabled && selected != null,
                    modifier = Modifier.fillMaxWidth(),
                ) { Text(stringResource(R.string.setup_save_region)) }
            }
        }
        V1SetupStage.PUBLIC_PROFILE -> {
            var name by rememberSaveable(state.setupLabel) { mutableStateOf(state.publicName) }
            var visible by rememberSaveable(state.setupLabel) { mutableStateOf(state.publiclyDiscoverable) }
            V1SetupCard {
                OutlinedTextField(name, { if (it.length <= V1_PUBLIC_NAME_MAX_CHARS) name = it },
                    label = { Text(stringResource(R.string.setup_display_name_label)) }, singleLine = true,
                    modifier = Modifier.fillMaxWidth())
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                    Column(Modifier.weight(1f)) {
                        Text(stringResource(R.string.setup_visible_title), style = MaterialTheme.typography.titleMedium)
                        Text(stringResource(R.string.setup_visible_body))
                    }
                    Switch(checked = visible, onCheckedChange = { visible = it }, enabled = !state.isBusy)
                }
                Button(
                    onClick = { onAction(V1OnboardingUiAction.SavePublicProfile(name.trim(), visible)) },
                    enabled = enabled && V1PublicName.create(name.trim()) != null,
                    modifier = Modifier.fillMaxWidth(),
                ) { Text(stringResource(R.string.setup_save_profile)) }
            }
        }
        V1SetupStage.COMPLETE -> {
            Button(
                onClick = { onAction(V1OnboardingUiAction.Finish) }, enabled = enabled,
                modifier = Modifier.fillMaxWidth(),
            ) { Text(stringResource(R.string.setup_open_messages)) }
            // I-640: Messages open behind it, so that is where the practice ends.
            LocalV1StartPractice.current?.let { practice ->
                OutlinedButton(onClick = { practice(); onAction(V1OnboardingUiAction.Finish) }, enabled = enabled,
                    modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.practice_first)) }
            }
        }
    }
    if (state.stage != V1SetupStage.COMPLETE) {
        TextButton(onClick = { onAction(V1OnboardingUiAction.Back) }, enabled = !state.isBusy) {
            Text(stringResource(R.string.setup_later))
        }
    }
}

@Composable
private fun V1SetupCard(content: @Composable ColumnScope.() -> Unit) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(16.dp), content = content)
    }
}
