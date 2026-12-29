package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource

/**
 * I-589 (D-480): Disconnect asks first, because a stray touch would stop messages and alerts until someone notices.
 * The question belongs to one connection ([sessionNonce]): it goes away when that link ends by itself.
 */
@Composable
internal fun V1DisconnectButton(sessionNonce: Long, onDisconnect: () -> Unit) {
    var asking by rememberSaveable(sessionNonce) { mutableStateOf(false) }
    OutlinedButton(onClick = { asking = true }, modifier = Modifier.fillMaxWidth()) {
        Text(stringResource(R.string.disconnect_button))
    }
    if (asking) AlertDialog(
        onDismissRequest = { asking = false },
        title = { Text(stringResource(R.string.disconnect_question_title)) },
        text = { Text(stringResource(R.string.disconnect_question_body)) },
        confirmButton = {
            TextButton(onClick = { asking = false; onDisconnect() }) { Text(stringResource(R.string.disconnect_button)) }
        },
        dismissButton = { TextButton(onClick = { asking = false }) { Text(stringResource(R.string.action_cancel)) } },
    )
}

/** After the person's Disconnect, also after a restart. A lost link and a phone without a device have their own cards. */
@Composable
internal fun V1DisconnectedCard(controller: TrailUiController) {
    StatusCard(stringResource(R.string.disconnected_title), stringResource(R.string.disconnected_body))
    V1ConnectChoices(controller)
}

/** I-593: after Stop reconnecting, also after a restart. A scan never shows a paired device, so Connect leads back. */
@Composable
internal fun V1SearchStoppedCard(controller: TrailUiController) {
    StatusCard(stringResource(R.string.search_stopped_title), stringResource(R.string.search_stopped_body))
    V1ConnectChoices(controller)
}

/** The person's own device, or a new one when that is lost or broken. */
@Composable
private fun V1ConnectChoices(controller: TrailUiController) {
    Button(onClick = controller::connectSavedDevice, modifier = Modifier.fillMaxWidth()) {
        Text(stringResource(R.string.connect_card_button))
    }
    OutlinedButton(onClick = controller::addNewDevice, modifier = Modifier.fillMaxWidth()) {
        Text(stringResource(R.string.search_stopped_add_device))
    }
}
