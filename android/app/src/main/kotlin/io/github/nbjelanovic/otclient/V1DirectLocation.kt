package io.github.nbjelanovic.otclient

import android.content.Context
import android.content.Intent
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Card
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.compose.LocalLifecycleOwner
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding

/** Requirement 7 in words: what the other person's shared position says, from this phone. */
internal object V1DirectLocationRules {
    fun peerLine(pin: V1DirectPeerLocation?, phone: V1PhonePosition?, nowMillis: Long): String {
        val coordinate = pin?.coordinate()
        if (pin == null || coordinate == null || pin.gone(nowMillis)) return "Not shared"
        val age = V1GroupLocationRules.ageText(pin.ageSeconds(nowMillis)) + if (pin.stale(nowMillis)) " (old)" else ""
        return if (phone == null) "Location received $age" else V1GroupLocationRules.fromYou(phone, coordinate) + " · " + age
    }
}

/** One chat's location sharing, scoped to this visible chat (V1_LOCATION_SHARING.md). */
private class DirectLocationSelection(
    val chat: CompanionDirectBinding,
    val authority: V1GroupLocationAuthority,
    context: Context,
    lifecycleOwner: LifecycleOwner,
) {
    var state by mutableStateOf(PhoneLocationState.OFF)
        private set
    val adapter = AndroidV1ForegroundLocation(
        context,
        lifecycleOwner,
        boardBinding = { authority.binding.takeIf { authority.isCurrent() } },
        board = authority.board,
        onStateChanged = { state = it },
    )
}

@Composable
internal fun V1DirectLocationSection(
    chat: V1DirectChatEntry,
    connected: Boolean,
    locationAuthority: ((CompanionDirectBinding) -> V1GroupLocationAuthority?)?,
    onAction: (V1DirectAction) -> Boolean,
    nowMillis: () -> Long,
) {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var selection by remember(chat.key.key, context, lifecycleOwner) { mutableStateOf<DirectLocationSelection?>(null) }
    var refused by remember(chat.key.key) { mutableStateOf(false) }
    var settingsUnavailable by remember { mutableStateOf(false) }
    val currentAction by rememberUpdatedState(onAction)
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        selection?.takeIf { it.authority.isCurrent() }?.adapter?.refresh()
    }

    fun share() {
        if (selection != null) return
        val authority = locationAuthority?.invoke(chat.binding)?.takeIf { it.isCurrent() }
        if (authority == null) { refused = true; return }
        refused = false
        val picked = DirectLocationSelection(chat.binding, authority, context, lifecycleOwner)
        selection = picked
        picked.adapter.chooseShare()
    }

    fun stop() {
        selection?.let { it.adapter.stopSharing(); it.adapter.close() }
        selection = null
        currentAction(V1DirectAction.ShareChoiceUsed(chat.binding))
    }

    // The sharer chose with the invitation: start once the chat is Ready and open, then the choice is used.
    LaunchedEffect(chat.key.key, chat.shareWhenReady, connected) {
        if (chat.shareWhenReady && connected && selection == null) {
            share()
            if (selection != null) currentAction(V1DirectAction.ShareChoiceUsed(chat.binding))
        }
    }
    // New keys, a lost link or the chat leaving Ready end this audience: sharing needs a new choice.
    val current = selection
    LaunchedEffect(current, connected, chat.conversation.generation) {
        if (current != null && (!connected || !current.authority.isCurrent())) {
            current.adapter.close()
            selection = null
        }
    }
    DisposableEffect(chat.key.key, context, lifecycleOwner) {
        onDispose {
            // Sharing is scoped to this open chat: leaving it withdraws consent (frees the board's slot);
            // coming back needs a new tap.
            selection?.adapter?.let { it.stopSharing(); it.close() }
            selection = null
        }
    }

    val pin = chat.peerLocation
    val gps = rememberV1PhoneGps(active = pin != null)
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Location", style = MaterialTheme.typography.titleMedium, modifier = Modifier.semantics { heading() })
            Text("Their location: " + V1DirectLocationRules.peerLine(pin, gps.position, nowMillis()))
            if (pin != null && gps.state == V1PhoneGpsState.ALLOW) {
                OutlinedButton(onClick = gps.askPermission) { Text("Allow phone location to see distance") }
            }
            val state = current?.state ?: PhoneLocationState.OFF
            Text("Your location: " + when (state) {
                PhoneLocationState.OFF -> "Not shared"
                else -> state.label
            })
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                when (state) {
                    PhoneLocationState.OFF -> OutlinedButton(onClick = ::share, enabled = connected,
                        modifier = Modifier.heightIn(min = 48.dp)) { Text("Share my location") }
                    PhoneLocationState.ALLOW_PHONE_LOCATION -> OutlinedButton(onClick = {
                        current?.adapter?.askPermission { launcher.launch(it) }
                    }) { Text(state.label) }
                    PhoneLocationState.TURN_ON_PHONE_LOCATION -> OutlinedButton(onClick = {
                        settingsUnavailable = runCatching {
                            context.startActivity(Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS))
                        }.isFailure
                    }) { Text(state.label) }
                    PhoneLocationState.PAUSED -> OutlinedButton(onClick = { current?.adapter?.resumeSharing() }) {
                        Text("Resume sharing")
                    }
                    else -> Unit
                }
                if (current != null) TextButton(onClick = ::stop, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text("Stop sharing")
                }
            }
            if (settingsUnavailable && state == PhoneLocationState.TURN_ON_PHONE_LOCATION) {
                Text("Open phone settings to turn on location.")
            }
            if (refused) Text("Your device can't share location in this chat right now.",
                color = MaterialTheme.colorScheme.error)
            Text("Shared only while this chat is open on your screen. Either of you can stop at any time.",
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}
