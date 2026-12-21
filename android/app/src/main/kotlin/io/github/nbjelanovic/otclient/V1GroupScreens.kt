package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

// I-430 (2026-12-21): the old group screen (V1GroupScreen) was never shown and is removed. What stays is the
// device-confirmation card the Group tab shows, its actions and the scrolling dialog text other screens use.

/** What the device-confirmation card asks of the caller. */
sealed interface V1GroupUiAction {
    data object RefreshDeviceOffer : V1GroupUiAction
    data class ConfirmDeviceOffer(val offer: V1GroupConfirmationOffer) : V1GroupUiAction
    data class CancelDeviceOffer(val offer: V1GroupConfirmationOffer) : V1GroupUiAction
}

@Composable
internal fun V1DeviceGroupConfirmation(
    state: V1GroupConfirmationState,
    onAction: (V1GroupUiAction) -> Unit,
) {
    // The offer belongs to the current device session. Never retain or save a copy here.
    V1GroupCard("Confirm someone nearby") {
        when (state) {
            V1GroupConfirmationState.Unsupported -> {
                Text("You can't confirm group changes with this connection.")
                Button(onClick = {}, enabled = false, modifier = Modifier.fillMaxWidth()) {
                    Text("Confirm matching details")
                }
            }
            V1GroupConfirmationState.Idle -> {
                Text("Waiting for your device to ask for confirmation.")
                OutlinedButton(
                    onClick = { onAction(V1GroupUiAction.RefreshDeviceOffer) },
                    modifier = Modifier.fillMaxWidth(),
                ) { Text("Check your device") }
            }
            is V1GroupConfirmationState.Review -> {
                val offer = state.offer
                Text(if (offer.role == V1GroupConfirmationRole.INVITER)
                    "Check who wants to join." else "Check who invited you.")
                Text("Compare these details with the other person before confirming.")
                Text("Device check code", style = MaterialTheme.typography.labelLarge)
                Text(offer.peerFingerprint)
                Text("Confirmation", style = MaterialTheme.typography.labelLarge)
                Text(offer.confirmation)
                Button(
                    onClick = { onAction(V1GroupUiAction.ConfirmDeviceOffer(offer)) },
                    modifier = Modifier.fillMaxWidth(),
                ) { Text("Confirm matching details") }
                OutlinedButton(
                    onClick = { onAction(V1GroupUiAction.CancelDeviceOffer(offer)) },
                    modifier = Modifier.fillMaxWidth(),
                ) { Text("Cancel confirmation") }
            }
            is V1GroupConfirmationState.Submitted -> {
                Text(if (state.decision == V1GroupConfirmationDecision.CONFIRM)
                    "MeshTrail asked your device to confirm.\nJoining is still pending."
                    else "MeshTrail asked your device to cancel.\nWait for it to confirm.")
            }
            is V1GroupConfirmationState.DeviceResult -> Text(when (state.outcome) {
                V1GroupConfirmationDeviceOutcome.LOCAL_CONFIRMED -> "Your device confirmed this step.\nJoining is still pending."
                V1GroupConfirmationDeviceOutcome.CANCELLED -> "Your device cancelled this confirmation."
                V1GroupConfirmationDeviceOutcome.REFUSED -> "Your device refused the confirmation.\nReconnect before reviewing a new invitation."
            })
            is V1GroupConfirmationState.Closed -> Text(when (state.reason) {
                V1GroupConfirmationCloseReason.EXPIRED -> "This invitation expired.\nReconnect and ask for a new one."
                V1GroupConfirmationCloseReason.SESSION_ENDED -> "The connection ended.\nReconnect to review a new invitation."
                V1GroupConfirmationCloseReason.SUBMISSION_FAILED -> "Couldn't confirm that the request reached your device.\nReconnect to review a new invitation."
                else -> "This confirmation is no longer available.\nReconnect to review a new invitation."
            })
        }
    }
}

@Composable
private fun V1GroupCard(title: String, content: @Composable ColumnScope.() -> Unit) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text(title, style = MaterialTheme.typography.titleLarge, modifier = Modifier.semantics { heading() })
            content()
        }
    }
}

/** D-219: dialog text scrolls, so large text or a phone on its side never hides the dialog buttons. */
@Composable
internal fun V1DialogText(text: String) {
    Column(Modifier.verticalScroll(rememberScrollState())) { Text(text) }
}
