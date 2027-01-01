package io.github.nbjelanovic.otclient

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.PathBuilder
import androidx.compose.ui.graphics.vector.path
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.disabled
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionFeature
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource

/**
 * I-337 (D-285, D-289, D-290): the words of Chat options and the contact page, in one place for the screens and
 * their tests. Design: `D:\LimitedUnderground\Build\trail-app-design\person-page\PROPOSAL.md` section 5.
 */
internal object V1ChatOptionsText {
    const val TITLE = "Chat options"
    /** Spoken for the options button in a chat's title bar. */
    const val OPTIONS = "Chat options"
    const val CONTACT_TITLE = "Contact"
    const val DEVICE_ID = "Device ID"
    const val KNOWN = "Known"
    fun added(source: MeshTrailContactSource) = when (source) {
        MeshTrailContactSource.CODE -> "Added by code"
        MeshTrailContactSource.QR -> "Added by QR"
        MeshTrailContactSource.NEARBY -> "Added from people nearby"
    }
    const val NOT_CONNECTED = "Your device isn't connected."

    const val LOCATION = "Location"
    const val LOCATION_NOT_READY = "Location can be shared once the chat is connected."

    const val CONTACT = "Contact"
    const val NICKNAME = "Nickname"
    /** D-290: kept on this phone only; the other device keeps sending its own name. */
    const val NICKNAME_HELP = "Only on this phone. The other device still sends its own name."
    fun theirName(name: String) = "Their device's name: $name"
    const val SET_NICKNAME = "Set nickname"
    const val CHANGE_NICKNAME = "Change nickname"
    const val REMOVE_NICKNAME = "Remove nickname"
    const val SAVE = "Save"
    const val CANCEL = "Cancel"
    const val MUTE = "Mute notifications"
    const val MUTE_HELP = "Need assistance always comes through."

    const val CONVERSATION = "Conversation"
    const val EXPORT = "Export conversation"
    const val EXPORT_HELP = "Save the messages as a text file."
    const val LATER = "Later"

    const val END = "End chat"
    fun endHelp(who: String?) = "Your device stops this chat." + (who?.let { " $it stays in your contacts." } ?: "")
    const val END_TITLE = "End this chat?"
    /**
     * I-538: true whether location is shared or not. [mine]: I share in this chat; null: the device has not said yet.
     * [theirs]: they share with me. [goesOn]: the device keeps the sharing after End; an older one stops it, and this
     * phone turns it on again in the next chat (D-346).
     */
    fun endText(who: String?, mine: Boolean? = false, theirs: Boolean = false, goesOn: Boolean = true): String {
        val name = who ?: "this person"
        val location = when {
            !goesOn -> if (mine != true) "" else " Your location isn't sent to $name until you have a chat again."
            mine == true -> " You still share your location with $name until you stop it."
            mine == null -> " If you share your location with $name, that stays on until you stop it."
            else -> ""
        } + if (goesOn && theirs) " You still see ${if (who != null) "$who's" else "their"} location while they share it." else ""
        return "This closes the chat." + location + (who?.let { " $it stays in your contacts." } ?: "") +
            " To talk again, start a chat from Contacts."
    }
    const val KEEP = "Keep"
    const val BLOCK = "Block this device"
    const val BLOCK_HELP = "Ends the chat and refuses new chats from it."
    const val BLOCK_HELP_NO_CHAT = "Refuses new chats from it."
    fun blockTitle(name: String?) = if (name != null) "Block $name's device?" else "Block this device?"
    fun blockText(id: String) = "The chat ends, and device $id can't start a new chat with yours. You can unblock it in Contacts."
    const val BLOCK_CONFIRM = "Block"
    /** D-309 (I-340): Block from Contacts, with no open chat. */
    fun blockContactText(id: String, sharing: Boolean = false) = "Device $id can't start a chat with yours. " +
        (if (sharing) "Location sharing with it stops now. " else "") + "You can unblock it in Contacts."

    const val START_CHAT = "Start a chat"
    // D-295: starting a chat again with a contact (no code, no Accept).
    const val START_AGAIN = "Start the chat again"
    const val START_AGAIN_HELP = "Asks their device to set the chat up again. Your messages stay."
    fun againText(again: V1StartAgain): String = when (again) {
        is V1StartAgain.Asking -> "Asking ${again.name}'s device…"
        is V1StartAgain.Connecting -> "Setting up the chat…"
        is V1StartAgain.Started -> "Chat started with ${again.name}."
        is V1StartAgain.NeedsChat ->
            "To start again from Contacts, chat with ${again.name} once more with your devices near each other."
        is V1StartAgain.NotReached ->
            "${again.name}'s device can't be reached right now. It may be away or off."
    }
    const val ADD_PERSON_INSTEAD = "Add a person instead"
    const val CONNECT_TO_REMOVE = "Connect your device to remove this contact."
    const val REMOVE = "Remove from contacts"
    const val REMOVE_HELP = "Your device and this phone forget this device."
    const val REMOVE_HELP_BLOCKED = "Your device and this phone forget this device. It stays blocked."
    fun removeTitle(name: String?) = if (name != null) "Remove $name from contacts?" else "Remove this device from contacts?"
    // D-295: as if the two never talked. The other person is not told.
    const val REMOVE_TEXT = "Your device and this phone forget this device and its nickname, as if you never talked. " +
        "To talk again, start a new chat. They aren't told."
    /** I-538: location was still shared after the chat ended. */
    fun removeText(sharing: Boolean) = if (sharing) "Location sharing with them stops now. $REMOVE_TEXT" else REMOVE_TEXT
    const val REMOVE_CONFIRM = "Remove"
    const val BLOCKED = "Blocked"
    const val BLOCKED_BAND = "Blocked. This device can't start a chat with yours."
    const val UNBLOCK = "Unblock"
}

/** Icons drawn for MeshTrail's chat screens (24 dp outlines, tinted by their button), like [V1AppIcons]. */
internal object V1ChatIcons {
    private fun outline(name: String, block: PathBuilder.() -> Unit): ImageVector =
        ImageVector.Builder(name, 24.dp, 24.dp, 24f, 24f).path(
            stroke = SolidColor(Color.Black),
            strokeLineWidth = 2f,
            strokeLineCap = StrokeCap.Round,
            strokeLineJoin = StrokeJoin.Round,
            pathBuilder = block,
        ).build()

    private fun PathBuilder.circle(cx: Float, cy: Float, r: Float) {
        moveTo(cx - r, cy)
        arcToRelative(r, r, 0f, true, true, 2 * r, 0f)
        arcToRelative(r, r, 0f, true, true, -2 * r, 0f)
    }

    /** An "i" in a circle: Chat options. */
    val Info: ImageVector = outline("Info") {
        circle(12f, 12f, 9f)
        moveTo(12f, 11f); lineTo(12f, 16.5f)
        moveTo(12f, 7.5f); lineTo(12f, 7.6f)
    }

    val Check: ImageVector = outline("Check") { moveTo(4.5f, 12.5f); lineTo(10f, 18f); lineTo(19.5f, 7f) }

    /** A clock: no answer yet. */
    val Waiting: ImageVector = outline("Waiting") {
        circle(12f, 12f, 9f)
        moveTo(12f, 7.5f); lineTo(12f, 12f); lineTo(15f, 14f)
    }

    /** A triangle with "!": Need assistance. */
    val Warning: ImageVector = outline("Warning") {
        moveTo(12f, 3.5f); lineTo(21.5f, 20f); lineTo(2.5f, 20f); close()
        moveTo(12f, 10f); lineTo(12f, 14f)
        moveTo(12f, 17f); lineTo(12f, 17.1f)
    }

    /** A person on a card: Contacts. */
    val Contacts: ImageVector = outline("Contacts") {
        moveTo(5f, 3f); lineTo(19f, 3f); lineTo(19f, 21f); lineTo(5f, 21f); close()
        circle(12f, 10f, 2.6f)
        moveTo(8f, 17f); curveTo(8.5f, 14.8f, 10f, 13.8f, 12f, 13.8f); curveTo(14f, 13.8f, 15.5f, 14.8f, 16f, 17f)
    }

    /** A person with a plus: Add a person. */
    val AddPerson: ImageVector = outline("AddPerson") {
        circle(9f, 8f, 3.5f)
        moveTo(2.5f, 20f); curveTo(3f, 16.2f, 5.5f, 14.2f, 9f, 14.2f); curveTo(12.5f, 14.2f, 15f, 16.2f, 15.5f, 20f)
        moveTo(19f, 8f); lineTo(19f, 14f)
        moveTo(16f, 11f); lineTo(22f, 11f)
    }

    /** A circle with a slash: blocked. */
    val Block: ImageVector = outline("Block") {
        circle(12f, 12f, 9f)
        moveTo(5.6f, 5.6f); lineTo(18.4f, 18.4f)
    }
}

/**
 * D-285 item 1: one Chat options page per chat, laid out as visual Batch 2 items 2.4-2.5 (D-349): a back arrow on the
 * heading line; the mark, the name and the chat's state; tabs Details (the device ID as the check, Known), Location
 * (the sharing as it works today, kept on while this page is open, I-337), Contact (nickname D-290, mute D-285 item 7;
 * no Verify, D-289) and Chat (Export, Later); then, under every tab and set apart in the warning colour, End chat and
 * Block (D-285 item 9).
 */
@Composable
internal fun V1ChatOptionsScreen(
    chat: V1DirectChatEntry,
    state: V1DirectChatState,
    sharing: V1DirectLocationScope,
    connected: Boolean,
    contact: MeshTrailContact?,
    /** The nickname or the device's own name; null when neither is known. */
    personName: String?,
    /** The device's own name (remembered, else as its board reports it), shown beside a nickname. */
    deviceName: String? = null,
    prefs: V1ContactPrefs,
    onAction: (V1DirectAction) -> Boolean,
    onBack: () -> Unit,
    nowMillis: () -> Long,
) {
    // Read here so a nickname, a mute or a removal shows at once.
    val revision = V1ContactsRevision.value.collectAsState().value
    var confirm by rememberSaveable { mutableStateOf<String?>(null) }
    // I-406 (2026-12-17 bench): with the phone's Bluetooth off, End and Block never reached the device's link, so
    // only the general "Bluetooth is off" banner showed. The chat says why nothing happened, until the device is back.
    var notSent by rememberSaveable { mutableStateOf(false) }
    LaunchedEffect(connected) { if (connected) notSent = false }
    val id = chat.binding.peerCheckCode()
    val inContacts = contact != null
    val who = personName.takeIf { inContacts }
    // Visual Batch 2 items 2.4 and 2.5 (D-349): a back arrow on the heading line; the person's name with the chat's
    // state under it; tabs Details | Location | Contact | Chat, one shown at a time (Details first, kept through a
    // rotation); End chat and Block under every tab.
    var tab by rememberSaveable { mutableIntStateOf(0) }
    Column(Modifier.fillMaxSize()) {
        V1PageHeader(V1ChatOptionsText.TITLE, stringResource(R.string.chat_options_back), onBack,
            Modifier.padding(start = 16.dp, end = 16.dp, top = 8.dp))
        Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp)) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                V1PersonMark(personName, blocked = false)
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    personName?.let { Text(it, style = MaterialTheme.typography.headlineSmall) }
                    Text(if (!connected) V1ChatOptionsText.NOT_CONNECTED
                        else rememberV1NotAnsweringSince(chat, nowMillis)?.let { V1DirectChatRules.notAnswering(it, nowMillis()) }
                            ?: V1DirectChatRules.stateText(chat, state.invite),
                        style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface)
                }
            }
            V1PageTabs(tab, listOf(stringResource(R.string.chat_options_tab_details),
                stringResource(R.string.chat_options_tab_location), stringResource(R.string.chat_options_tab_contact),
                stringResource(R.string.chat_options_tab_chat)), onSelect = { tab = it })
            when (tab) {
                0 -> Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        Text(V1ChatOptionsText.DEVICE_ID, style = MaterialTheme.typography.labelMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant)
                        val look = LocalMeshTrailLook.current
                        Text(id, style = MaterialTheme.typography.titleMedium, fontFamily = look.monoFamily,
                            fontWeight = look.monoWeight)
                        // D-289: Known only; no Verified.
                        if (contact != null) Text("${V1ChatOptionsText.KNOWN} \u00B7 ${V1ChatOptionsText.added(contact.source)}",
                            style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
                1 -> if (chat.conversation.composerEnabled) V1DirectLocationCard(chat, sharing, connected, nowMillis, name = personName)
                    else {
                        Text(V1ChatOptionsText.LOCATION_NOT_READY, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        // I-380: the device may still share in this chat while it reconnects; that is said and can be stopped.
                        V1LocationStopOnly(sharing.share)
                    }
                2 -> {
                    if (inContacts) V1NicknameRow(chat.binding.peer, personName, deviceName, prefs, revision)
                    val muted = prefs.muted(chat.binding)
                    Row(Modifier.fillMaxWidth().heightIn(min = 64.dp)
                        .toggleable(value = muted, role = Role.Switch, onValueChange = { prefs.setMuted(chat.binding, it) }),
                        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                            Text(V1ChatOptionsText.MUTE, style = MaterialTheme.typography.titleMedium)
                            Text(V1ChatOptionsText.MUTE_HELP, style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                        Switch(checked = muted, onCheckedChange = null)
                    }
                }
                else -> {
                    // Export comes later (D-285): shown, not usable.
                    Row(Modifier.fillMaxWidth().heightIn(min = 64.dp).semantics(mergeDescendants = true) { disabled() },
                        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                            Text(V1ChatOptionsText.EXPORT, style = MaterialTheme.typography.titleMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant)
                            Text(V1ChatOptionsText.EXPORT_HELP, style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                        Text(V1ChatOptionsText.LATER, style = MaterialTheme.typography.labelLarge,
                            color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
            }

            // D-295: a chat that can't connect (its keys don't work, for example the other side ended it) can be
            // started again with a contact, without a code or an Accept. The messages stay. Under every tab, so it is
            // found where the chat's state is said.
            if (contact != null && chat.conversation.state == CompanionDirectState.ACCEPTED) V1FeatureGate(
                CompanionFeature.START_CHAT_AGAIN) {
                val again = state.people.again
                OutlinedButton(onClick = { onAction(V1DirectAction.StartAgain(contact, personName ?: chat.name)) },
                    enabled = connected && !state.busy && state.people.again.let { it == null ||
                        it is V1StartAgain.NotReached || it is V1StartAgain.Started || it is V1StartAgain.NeedsChat },
                    modifier = Modifier.heightIn(min = 48.dp)) { Text(V1ChatOptionsText.START_AGAIN) }
                Text(again?.let(V1ChatOptionsText::againText) ?: V1ChatOptionsText.START_AGAIN_HELP,
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }

            // Set apart at the bottom, in the warning colour (D-285 item 9).
            Spacer(Modifier.height(8.dp))
            HorizontalDivider()
            V1WarningRow(V1ChatOptionsText.END, V1ChatOptionsText.endHelp(who), enabled = !state.busy) { confirm = "end" }
            V1WarningRow(V1ChatOptionsText.BLOCK, V1ChatOptionsText.BLOCK_HELP, enabled = !state.busy) { confirm = "block" }
            (V1DirectChatRules.notice(state, chat.binding, sendRefused = false)
                ?: V1DirectChatRules.ACTION_NOT_CONNECTED.takeIf { notSent && !connected })?.let {
                Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
        }
    }
    val locationGoesOn = !LocalV1DeviceCompatibility.current.lacks(CompanionFeature.LOCATION_AFTER_END)
    when (confirm) {
        "end" -> V1ConfirmDialog(V1ChatOptionsText.END_TITLE, V1ChatOptionsText.endText(who,
                mine = sharing.share.status.takeIf { it.sharing != V1MySharing.UNKNOWN }?.on,
                theirs = sharing.share.status.peerShares, goesOn = locationGoesOn), V1ChatOptionsText.END,
            V1ChatOptionsText.KEEP, onDismiss = { confirm = null }) {
            confirm = null
            // D-335 (I-431): End only ends the chat. Location sharing is not changed: if it is on, it stays on.
            notSent = !onAction(V1DirectAction.End(chat.binding)) && !connected
        }
        "block" -> V1ConfirmDialog(V1ChatOptionsText.blockTitle(personName), V1ChatOptionsText.blockText(id),
            V1ChatOptionsText.BLOCK_CONFIRM, V1ChatOptionsText.CANCEL, onDismiss = { confirm = null }) {
            confirm = null
            sharing.close()
            notSent = !onAction(V1DirectAction.Block(chat.binding)) && !connected
        }
    }
}

/**
 * I-336: a contact with no open chat (Start a chat, Remove from contacts), or a blocked device (Unblock; Remove when
 * it is also a contact). A contact with an open chat opens [V1ChatOptionsScreen] instead.
 */
@Composable
internal fun V1ContactScreen(
    contact: MeshTrailContact?,
    blocked: V1DirectBlockedPeer?,
    /** The nickname or the device's own name; null when neither is known. */
    personName: String?,
    deviceId: String,
    state: V1DirectChatState,
    prefs: V1ContactPrefs,
    onAction: (V1DirectAction) -> Boolean,
    /** D-271: Add a person (the first-time steps). */
    onStartChat: () -> Unit,
    /** False when this phone refused (an open chat with that device, D-285 item 8) or the device is not connected. */
    onRemove: () -> Boolean,
    onBack: () -> Unit,
    /** D-295: the device is connected (Start a chat and Remove need it). */
    connected: Boolean = true,
    /** I-538: the chat with them ended and location is still shared: their position, and Stop for mine. */
    ended: V1DirectChatEntry? = null,
    sharing: V1DirectLocationScope? = null,
    nowMillis: () -> Long = System::currentTimeMillis,
) {
    // Read here so a nickname, a mute or a removal shows at once.
    val revision = V1ContactsRevision.value.collectAsState().value
    var confirm by rememberSaveable { mutableStateOf(false) }
    var confirmBlock by rememberSaveable { mutableStateOf(false) }
    var removeRefused by rememberSaveable { mutableStateOf(false) }
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)) {
        V1PageHeader(V1ChatOptionsText.CONTACT_TITLE, stringResource(R.string.back_label_plain), onBack) // Visual Batch 2 item 2.10 (D-349)
        V1PersonHeader(personName, deviceId, contact, blocked = blocked != null, state = null)
        if (blocked != null) {
            Card(Modifier.fillMaxWidth(), colors = CardDefaults.cardColors(
                containerColor = MaterialTheme.colorScheme.errorContainer,
                contentColor = MaterialTheme.colorScheme.onErrorContainer)) {
                Row(Modifier.padding(16.dp), verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Icon(V1ChatIcons.Block, contentDescription = null)
                    Text(V1ChatOptionsText.BLOCKED_BAND, modifier = Modifier.weight(1f))
                }
            }
            OutlinedButton(onClick = { onAction(V1DirectAction.Unblock(blocked)) }, enabled = !state.busy,
                modifier = Modifier.heightIn(min = 48.dp)) { Text(V1ChatOptionsText.UNBLOCK) }
            // I-373: a device that could not unblock it says so here, where the person tapped.
            state.notice?.let { Text(it, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodyMedium) }
        } else if (contact != null) V1FeatureGate(CompanionFeature.START_CHAT_AGAIN) {
            // D-295: a contact's chat starts again without a code or an Accept (the first-time steps).
            val again = state.people.again
            val busy = again is V1StartAgain.Asking || again is V1StartAgain.Connecting
            Button(onClick = { onAction(V1DirectAction.StartAgain(contact, personName ?: deviceId)) },
                enabled = connected && !busy && !state.busy,
                modifier = Modifier.heightIn(min = 48.dp)) { Text(V1ChatOptionsText.START_CHAT) }
            again?.let { Text(V1ChatOptionsText.againText(it), style = MaterialTheme.typography.bodyMedium) }
            if (again is V1StartAgain.NotReached || again is V1StartAgain.NeedsChat) {
                TextButton(onClick = { onAction(V1DirectAction.DismissStartAgain); onStartChat() },
                    modifier = Modifier.heightIn(min = 48.dp)) { Text(V1ChatOptionsText.ADD_PERSON_INSTEAD) }
            }
        } else {
            Button(onClick = onStartChat, modifier = Modifier.heightIn(min = 48.dp)) { Text(V1ChatOptionsText.START_CHAT) }
        }
        if (ended != null && sharing != null && blocked == null) {
            Text(V1ChatOptionsText.LOCATION, style = MaterialTheme.typography.titleMedium,
                modifier = Modifier.semantics { heading() })
            Text(V1SharingText.AFTER_END, style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (ended.conversation.locationReady) V1DirectLocationCard(ended, sharing, connected, nowMillis, name = personName)
            else V1LocationStopOnly(sharing.share)
        }
        if (contact != null) {
            V1NicknameRow(contact.key, personName, contact.name.takeIf { it.isNotBlank() }, prefs, revision)
            Spacer(Modifier.height(8.dp))
            HorizontalDivider()
            V1WarningRow(V1ChatOptionsText.REMOVE,
                if (blocked != null) V1ChatOptionsText.REMOVE_HELP_BLOCKED else V1ChatOptionsText.REMOVE_HELP) { confirm = true }
            // D-309 (I-340): Block without an open chat. A later Remove keeps the block.
            if (blocked == null) V1WarningRow(V1ChatOptionsText.BLOCK, V1ChatOptionsText.BLOCK_HELP_NO_CHAT,
                enabled = connected && !state.busy) { confirmBlock = true }
        }
        // #462 review: only what this device's own Block or Unblock answered, never an earlier, unrelated notice.
        (contact?.key ?: blocked?.peer)?.let { state.noticeForPeer(it) }?.let {
            Text(it, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodyMedium)
        }
        if (removeRefused && !connected) Text(V1ChatOptionsText.CONNECT_TO_REMOVE, color = MaterialTheme.colorScheme.error)
    }
    if (confirmBlock && contact != null) V1ConfirmDialog(V1ChatOptionsText.blockTitle(personName),
        V1ChatOptionsText.blockContactText(deviceId, sharing = ended != null), V1ChatOptionsText.BLOCK_CONFIRM, V1ChatOptionsText.CANCEL,
        onDismiss = { confirmBlock = false }) {
        confirmBlock = false
        onAction(V1DirectAction.BlockContact(contact))
    }
    if (confirm) V1ConfirmDialog(V1ChatOptionsText.removeTitle(personName), V1ChatOptionsText.removeText(ended != null),
        V1ChatOptionsText.REMOVE_CONFIRM, V1ChatOptionsText.CANCEL, onDismiss = { confirm = false }) {
        confirm = false
        removeRefused = !onRemove()
    }
}

/** The person at the top of Chat options and the contact page: name, the device ID as the check, the mark. */
@Composable
private fun V1PersonHeader(name: String?, deviceId: String, contact: MeshTrailContact?, blocked: Boolean, state: String?) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(16.dp)) {
        V1PersonMark(name, blocked)
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            name?.let { Text(it, style = MaterialTheme.typography.headlineSmall) }
            Text(V1ChatOptionsText.DEVICE_ID, style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
            val look = LocalMeshTrailLook.current
            Text(deviceId, style = MaterialTheme.typography.titleMedium, fontFamily = look.monoFamily,
                fontWeight = look.monoWeight)
            if (blocked) Text(V1ChatOptionsText.BLOCKED, color = MaterialTheme.colorScheme.error,
                style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.SemiBold)
            // D-289: Known only; no Verified.
            if (contact != null) Text("${V1ChatOptionsText.KNOWN} \u00B7 ${V1ChatOptionsText.added(contact.source)}",
                style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            state?.let { Text(it, style = MaterialTheme.typography.bodyMedium) }
        }
    }
}

/** The round mark beside a person: their initial, a device for a device with no name, the block sign when blocked. */
@Composable
internal fun V1PersonMark(name: String?, blocked: Boolean) {
    val background = if (blocked) MaterialTheme.colorScheme.errorContainer else MaterialTheme.colorScheme.primaryContainer
    val content = if (blocked) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onPrimaryContainer
    Box(Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp).clip(CircleShape).background(background),
        contentAlignment = Alignment.Center) {
        when {
            blocked -> Icon(V1ChatIcons.Block, contentDescription = null, tint = content)
            name == null -> Icon(V1AppIcons.Device, contentDescription = null, tint = content)
            else -> Text(V1ContactNames.initial(name), color = content, style = MaterialTheme.typography.titleMedium,
                modifier = Modifier.padding(4.dp))
        }
    }
}


/** End chat, Block, Remove: a row in the warning colour, with what it does under it. */
@Composable
private fun V1WarningRow(title: String, help: String, enabled: Boolean = true, onClick: () -> Unit) {
    Column(Modifier.fillMaxWidth().heightIn(min = 64.dp).clickable(enabled = enabled, role = Role.Button, onClick = onClick)
        .padding(vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Text(title, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold,
            color = MaterialTheme.colorScheme.error)
        Text(help, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/** A confirmation whose text scrolls while its buttons stay in view; the confirm button is in the warning colour. */
@Composable
private fun V1ConfirmDialog(
    title: String,
    text: String,
    confirmLabel: String,
    dismissLabel: String,
    onDismiss: () -> Unit,
    onConfirm: () -> Unit,
) {
    AlertDialog(onDismissRequest = onDismiss,
        title = { Text(title) },
        text = { Column(Modifier.verticalScroll(rememberScrollState())) { Text(text) } },
        confirmButton = {
            TextButton(onClick = onConfirm, modifier = Modifier.heightIn(min = 48.dp),
                colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.error)) {
                Text(confirmLabel)
            }
        },
        dismissButton = { TextButton(onClick = onDismiss, modifier = Modifier.heightIn(min = 48.dp)) { Text(dismissLabel) } })
}

/**
 * D-290: the person's own name for this device, kept on this phone; the device's own name is shown beside it.
 * Edited on the page itself, so the box and its buttons scroll with the page at large text.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun V1NicknameRow(peer: ByteArray, personName: String?, deviceName: String?, prefs: V1ContactPrefs, revision: Int) {
    // [revision] changes with every nickname saved, so this row reads it again.
    val nickname = remember(revision, peer.contentHashCode()) { prefs.nickname(peer) }
    var editing by rememberSaveable { mutableStateOf(false) }
    var value by rememberSaveable { mutableStateOf("") }
    Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(V1ChatOptionsText.NICKNAME, style = MaterialTheme.typography.titleMedium)
        if (!editing) nickname?.let { Text(it, style = MaterialTheme.typography.bodyLarge) }
        Text(V1ChatOptionsText.NICKNAME_HELP, style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (nickname != null && deviceName != null) Text(V1ChatOptionsText.theirName(deviceName),
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (!editing) {
            OutlinedButton(onClick = { value = nickname ?: personName.orEmpty(); editing = true },
                modifier = Modifier.heightIn(min = 48.dp)) {
                Text(if (nickname == null) V1ChatOptionsText.SET_NICKNAME else V1ChatOptionsText.CHANGE_NICKNAME)
            }
        } else {
            val clean = V1ContactPrefsRules.clean(value)
            OutlinedTextField(value, { value = V1ContactPrefsRules.limit(it) }, singleLine = true,
                label = { Text(V1ChatOptionsText.NICKNAME) },
                keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.Words),
                modifier = Modifier.fillMaxWidth())
            // Wraps at large text and on narrow phones (D-219: 320 dp, 200 %).
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(onClick = { if (clean != null && prefs.setNickname(peer, clean)) editing = false },
                    enabled = clean != null, modifier = Modifier.heightIn(min = 48.dp)) { Text(V1ChatOptionsText.SAVE) }
                OutlinedButton(onClick = { editing = false }, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(V1ChatOptionsText.CANCEL)
                }
                if (nickname != null) TextButton(onClick = { if (prefs.setNickname(peer, null)) editing = false },
                    modifier = Modifier.heightIn(min = 48.dp)) { Text(V1ChatOptionsText.REMOVE_NICKNAME) }
            }
        }
    }
}
