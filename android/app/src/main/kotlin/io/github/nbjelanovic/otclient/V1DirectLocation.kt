package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Card
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding

/** Requirement 7 in words: what the other person's shared position says, from this phone. */
internal object V1DirectLocationRules {
    fun peerLine(pin: V1DirectPeerLocation?, phone: V1PhonePosition?, nowMillis: Long): String {
        val coordinate = pin?.coordinate()
        if (pin == null || coordinate == null || pin.gone(nowMillis)) return "Not shared"
        val age = V1GroupLocationRules.ageText(pin.ageSeconds(nowMillis)) + if (pin.stale(nowMillis)) " (old)" else ""
        return if (phone == null) "Location received $age" else V1GroupLocationRules.fromYou(phone, coordinate) + " · " + age
    }

    /** The chat's title bar line while anyone shares; [name] null when no name is known for the other person. */
    fun titleLine(name: String?, mine: Boolean, theirs: Boolean): String? = when {
        mine && theirs -> if (name != null) "You and $name share location" else "You both share location"
        theirs -> if (name != null) "$name shares location" else "They share location"
        mine -> "You share your location"
        else -> null
    }
}

/**
 * One chat's location sharing (D-286 to D-291). The device keeps it on until the person turns it off, also while
 * MeshTrail is closed; this reads the device's answer for the chat and its Chat options page.
 */
@Stable
internal class V1DirectLocationScope internal constructor(
    private val chat: CompanionDirectBinding,
    internal val share: V1LocationShare,
) {
    internal var onAction: (V1DirectAction) -> Boolean = { false }

    /** My sharing is on, as the device last said. */
    val sharing: Boolean get() = share.status.on

    /** The invitation's Share choice: turned on once the chat is Ready and the device can take it; then it is used. */
    internal fun shareChoice(): Boolean {
        if (share.current() == null) return false
        share.shareOn()
        onAction(V1DirectAction.ShareChoiceUsed(chat))
        return true
    }

    /** End chat and Block: the device ends the chat's sharing itself; off first makes it certain at once. */
    internal fun close() { if (sharing) share.shareOff() }
}

/** Called once above the chat and its Chat options page (I-337), so both read the same sharing. */
@Composable
internal fun rememberV1DirectLocationScope(
    chat: V1DirectChatEntry,
    connected: Boolean,
    locationAuthority: ((CompanionDirectBinding) -> V1GroupLocationAuthority?)?,
    onAction: (V1DirectAction) -> Boolean,
): V1DirectLocationScope {
    val latestAuthority by rememberUpdatedState(locationAuthority)
    val binding = chat.binding
    // I-380: a Stop that waits is kept for the chat's device, so the service sends it whatever screen is open.
    val share = rememberV1LocationShare(chat.key.key, binding) { latestAuthority?.invoke(binding) }
    val scope = androidx.compose.runtime.remember(chat.key.key, share) { V1DirectLocationScope(binding, share) }
    scope.onAction = onAction
    val ready = chat.conversation.composerEnabled
    // The sharer chose with the invitation: turn it on in the device once the chat is Ready (asked again each second
    // until the device's chat can take it).
    LaunchedEffect(chat.key.key, chat.shareWhenReady, connected, ready) {
        while (chat.shareWhenReady && connected && ready && !scope.shareChoice()) kotlinx.coroutines.delay(1_000)
    }
    return scope
}

/** The Location section of Chat options: the other person's position and this phone's sharing. */
@Composable
internal fun V1DirectLocationCard(
    chat: V1DirectChatEntry,
    scope: V1DirectLocationScope,
    connected: Boolean,
    nowMillis: () -> Long,
    /** The person's name for the compass's spoken label (D-350); null says "They are …". */
    name: String? = null,
) {
    val pin = chat.peerLocation
    val gps = rememberV1PhoneGps(active = pin != null)
    // D-350: the compass listens only while a direction can be shown, on this tab, with the screen shown.
    val coordinate = pin?.takeUnless { it.gone(nowMillis()) }?.coordinate()
    val heading = rememberV1Heading(active = coordinate != null && gps.position != null, where = gps.position)
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Text("Their location: " + V1DirectLocationRules.peerLine(pin, gps.position, nowMillis()),
                    modifier = Modifier.weight(1f))
                V1PersonCompass(heading, gps.position, coordinate, name)
            }
            if (coordinate != null && gps.position != null) V1HeadingReadout(heading)
            if (pin != null && gps.state == V1PhoneGpsState.ALLOW) {
                OutlinedButton(onClick = gps.askPermission, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text("Allow phone location to see distance")
                }
            }
            V1LocationShareControls(scope.share, connected, chat = true)
        }
    }
}
