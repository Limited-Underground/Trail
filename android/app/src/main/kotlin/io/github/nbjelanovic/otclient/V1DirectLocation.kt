package io.github.nbjelanovic.otclient

import android.content.Context
import android.content.Intent
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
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
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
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

    /** I-337 interim (D-286, sharing that stays on, comes later): the chat or its Chat options page keeps it going. */
    const val SCOPE_NOTE = "Shared only while this chat or its options are open on your screen. Either of you can stop at any time."

    /** The chat's title bar line while anyone shares; [name] null when no name is known for the other person. */
    fun titleLine(name: String?, mine: Boolean, theirs: Boolean): String? = when {
        mine && theirs -> if (name != null) "You and $name share location" else "You both share location"
        theirs -> if (name != null) "$name shares location" else "They share location"
        mine -> "You share your location"
        else -> null
    }
}

/** The phone's sharing in one chat, while the person keeps it on (V1_LOCATION_SHARING.md). */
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

/**
 * One chat's location sharing. I-337 (interim until D-286 is built): it covers the chat and its Chat options page,
 * so opening Chat options never stops it; leaving both (back to Messages, another tab) still withdraws consent.
 * [V1DirectLocationCard] shows it on Chat options; the chat's title bar reads [sharing].
 */
@Stable
internal class V1DirectLocationScope internal constructor(
    private val chat: CompanionDirectBinding,
    private val context: Context,
    private val lifecycleOwner: LifecycleOwner,
) {
    private var selection by mutableStateOf<DirectLocationSelection?>(null)
    internal var locationAuthority: ((CompanionDirectBinding) -> V1GroupLocationAuthority?)? = null
    internal var onAction: (V1DirectAction) -> Boolean = { false }
    /** The device refused this chat's sharing just now. */
    var refused by mutableStateOf(false)
        internal set
    var settingsUnavailable by mutableStateOf(false)
        internal set

    /** Off, or how far the phone's sharing got (permission, GPS, sharing). */
    val state: PhoneLocationState get() = selection?.state ?: PhoneLocationState.OFF
    /** The person turned sharing on and has not stopped it. */
    val on: Boolean get() = selection != null
    /** Positions are going (or about to, once the phone has a fix). */
    val sharing: Boolean get() = state == PhoneLocationState.SHARING || state == PhoneLocationState.WAITING_FOR_FIX

    fun share() {
        if (selection != null) return
        val authority = locationAuthority?.invoke(chat)?.takeIf { it.isCurrent() }
        if (authority == null) { refused = true; return }
        refused = false
        val picked = DirectLocationSelection(chat, authority, context, lifecycleOwner)
        selection = picked
        picked.adapter.chooseShare()
    }

    fun stop() {
        selection?.let { it.adapter.stopSharing(); it.adapter.close() }
        selection = null
        onAction(V1DirectAction.ShareChoiceUsed(chat))
    }

    internal fun askPermission(launch: (Array<String>) -> Unit) { selection?.adapter?.askPermission(launch) }
    internal fun resume() { selection?.adapter?.resumeSharing() }
    internal fun permissionAnswered() { selection?.takeIf { it.authority.isCurrent() }?.adapter?.refresh() }

    /**
     * New keys, a lost link or the chat leaving Ready end this audience: sharing needs a new choice. Leaving Ready
     * also withdraws consent, as closing the chat did before (the card left the screen with it).
     */
    internal fun dropIfGone(connected: Boolean, ready: Boolean) {
        val current = selection ?: return
        if (!connected || !ready || !current.authority.isCurrent()) {
            if (connected && !ready) current.adapter.stopSharing()
            current.adapter.close()
            selection = null
        }
    }

    /** Leaving the chat and its options withdraws consent (frees the device's slot); coming back needs a new tap. */
    internal fun close() {
        selection?.adapter?.let { it.stopSharing(); it.close() }
        selection = null
    }
}

/**
 * Called once above the chat and its Chat options page (I-337), so both see the same sharing. The sharer's choice
 * made with the invitation starts it once the chat is Ready.
 */
@Composable
internal fun rememberV1DirectLocationScope(
    chat: V1DirectChatEntry,
    connected: Boolean,
    locationAuthority: ((CompanionDirectBinding) -> V1GroupLocationAuthority?)?,
    onAction: (V1DirectAction) -> Boolean,
): V1DirectLocationScope {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    val scope = remember(chat.key.key, context, lifecycleOwner) { V1DirectLocationScope(chat.binding, context, lifecycleOwner) }
    scope.locationAuthority = locationAuthority
    scope.onAction = onAction
    val ready = chat.conversation.composerEnabled
    // The sharer chose with the invitation: start once the chat is Ready and open, then the choice is used.
    LaunchedEffect(chat.key.key, chat.shareWhenReady, connected, ready) {
        if (chat.shareWhenReady && connected && ready && !scope.on) {
            scope.share()
            if (scope.on) scope.onAction(V1DirectAction.ShareChoiceUsed(chat.binding))
        }
    }
    LaunchedEffect(scope.on, connected, ready, chat.conversation.generation) { scope.dropIfGone(connected, ready) }
    DisposableEffect(scope) { onDispose { scope.close() } }
    return scope
}

/** The Location section of Chat options: the other person's position and this phone's sharing. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun V1DirectLocationCard(
    chat: V1DirectChatEntry,
    scope: V1DirectLocationScope,
    connected: Boolean,
    nowMillis: () -> Long,
) {
    val context = LocalContext.current
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        scope.permissionAnswered()
    }
    val pin = chat.peerLocation
    val gps = rememberV1PhoneGps(active = pin != null)
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Their location: " + V1DirectLocationRules.peerLine(pin, gps.position, nowMillis()))
            if (pin != null && gps.state == V1PhoneGpsState.ALLOW) {
                OutlinedButton(onClick = gps.askPermission, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text("Allow phone location to see distance")
                }
            }
            val state = scope.state
            Text("Your location: " + when (state) {
                PhoneLocationState.OFF -> "Not shared"
                else -> state.label
            })
            // Wraps at large text and on narrow phones (D-219: 320 dp, 200 %).
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                when (state) {
                    PhoneLocationState.OFF -> OutlinedButton(onClick = scope::share, enabled = connected,
                        modifier = Modifier.heightIn(min = 48.dp)) { Text("Share my location") }
                    PhoneLocationState.ALLOW_PHONE_LOCATION -> OutlinedButton(onClick = {
                        scope.askPermission { launcher.launch(it) }
                    }, modifier = Modifier.heightIn(min = 48.dp)) { Text(state.label) }
                    PhoneLocationState.TURN_ON_PHONE_LOCATION -> OutlinedButton(onClick = {
                        scope.settingsUnavailable = runCatching {
                            context.startActivity(Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS))
                        }.isFailure
                    }, modifier = Modifier.heightIn(min = 48.dp)) { Text(state.label) }
                    PhoneLocationState.PAUSED -> OutlinedButton(onClick = scope::resume,
                        modifier = Modifier.heightIn(min = 48.dp)) { Text("Resume sharing") }
                    else -> Unit
                }
                if (scope.on) TextButton(onClick = scope::stop, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text("Stop sharing")
                }
            }
            if (scope.settingsUnavailable && state == PhoneLocationState.TURN_ON_PHONE_LOCATION) {
                Text("Open phone settings to turn on location.")
            }
            if (scope.refused) Text("Your device can't share location in this chat right now.",
                color = MaterialTheme.colorScheme.error)
            Text(V1DirectLocationRules.SCOPE_NOTE, style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}
