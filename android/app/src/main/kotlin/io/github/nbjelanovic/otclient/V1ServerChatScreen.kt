package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.wrapContentWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Badge
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.currentStateAsState
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCodec

/** The words for what became of a sent text: the app's own for private chats. "Delivered" is the server's device. */
internal val V1ServerTextState.shown: Int get() = when (this) {
    V1ServerTextState.SENDING, V1ServerTextState.WAITING -> R.string.direct_sending
    V1ServerTextState.DELIVERED -> R.string.direct_delivered
    V1ServerTextState.NOT_SENT, V1ServerTextState.FAILED, V1ServerTextState.UNKNOWN -> R.string.direct_failed
}

/** The words of a notification: that it comes from the server, and the text. */
internal fun v1ServerNotificationText(context: Context, text: String): String =
    context.getString(R.string.server_chat_notification, text)

/** Why nothing can be written now; null when it can, or will in a moment. */
internal fun v1ServerChatNote(chat: V1ServerChat, connected: Boolean): Int? = when {
    !chat.live -> R.string.server_chat_ended
    chat.off -> R.string.server_chat_off_note
    !connected -> R.string.server_chat_connect
    !chat.on -> R.string.server_chat_not_taking
    chat.waiting >= CompanionServerDirectCodec.MAX_WAITING -> R.string.server_chat_full
    else -> null
}

/** D-426: the chat with a group's server in the Messages list, marked as one: the group's own chat has the same name. */
@Composable
internal fun V1ServerChatCard(chat: V1ServerChat, name: String, nowMillis: () -> Long, onOpen: () -> Unit) {
    val last = chat.messages.lastOrNull()
    val unread = chat.unread.size
    val preview = when {
        last == null -> stringResource(R.string.direct_no_messages_preview)
        last.incoming -> last.text
        else -> stringResource(R.string.direct_preview_you, last.text)
    }
    val unreadLabel = pluralStringResource(R.plurals.direct_unread, unread, unread)
    Card(onClick = onOpen, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(name, style = MaterialTheme.typography.titleMedium,
                    fontWeight = if (unread > 0) FontWeight.Bold else null, modifier = Modifier.weight(1f))
                if (unread > 0) Badge(Modifier.semantics { contentDescription = unreadLabel }) { Text("$unread") }
            }
            Text(stringResource(R.string.server_chat_mark), style = MaterialTheme.typography.bodySmall)
            val time = last?.let { V1ConversationRules.timeLabel(it.atMillis, nowMillis()) }.orEmpty()
            Text(listOf(preview, time).filter { it.isNotEmpty() }.joinToString(" · "),
                style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

/**
 * D-426: the chat with a group's server. There is no queue on the phone here: a text goes to the device at once, which
 * holds up to four for up to 24 hours. Nothing is sent again without the person.
 */
@Composable
internal fun V1ServerChatScreen(
    chat: V1ServerChat,
    /** The group's name. */
    name: String,
    /** The device described this chat on this connection. */
    known: Boolean,
    connected: Boolean,
    notKept: Boolean,
    onAction: (V1ServerChatAction) -> Boolean,
    onBack: () -> Unit,
    nowMillis: () -> Long,
    draft: String,
    onDraftChange: (String) -> Unit,
) {
    val conversation = V1ConversationKey.Server(chat.groupId)
    val key = conversation.key
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    DisposableEffect(lifecycle, key) {
        val observer = LifecycleEventObserver { _, _ ->
            V1ConversationOnScreen.openKey = key.takeIf { lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED) }
        }
        lifecycle.addObserver(observer)
        V1ConversationOnScreen.openKey = key.takeIf { lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED) }
        onDispose {
            lifecycle.removeObserver(observer)
            if (V1ConversationOnScreen.openKey == key) V1ConversationOnScreen.openKey = null
        }
    }
    LaunchedEffect(key, connected) { if (connected) onAction(V1ServerChatAction.Opened(chat.groupId)) }
    val lifecycleState by lifecycle.currentStateAsState()
    val context = LocalContext.current
    val newest = chat.messages.lastOrNull { it.incoming }?.id ?: 0L
    LaunchedEffect(key, newest, lifecycleState) {
        if (lifecycleState.isAtLeast(Lifecycle.State.RESUMED)) {
            if (newest > chat.seenId) onAction(V1ServerChatAction.Seen(chat.groupId, newest))
            AndroidV1MessageNotifications(context).clear(conversation)
        }
    }
    var options by rememberSaveable(key) { mutableStateOf(false) }
    BackHandler(enabled = options) { options = false }
    if (options) {
        V1ServerChatOptions(chat, name, onAction) { options = false }
        return
    }
    val historyScroll = rememberScrollState()
    var followNewest by remember { mutableStateOf(true) }
    LaunchedEffect(historyScroll) {
        snapshotFlow { historyScroll.value }.collect { value ->
            val max = historyScroll.maxValue
            if (max in 1 until Int.MAX_VALUE) followNewest = value >= max - 4
        }
    }
    val last = chat.messages.lastOrNull()?.id
    LaunchedEffect(last) { followNewest = true }
    LaunchedEffect(last, historyScroll.maxValue, followNewest) {
        val max = historyScroll.maxValue
        if (followNewest && max < Int.MAX_VALUE && historyScroll.value != max) historyScroll.scrollTo(max)
    }
    val canSend = connected && known && chat.sendable
    var refused by remember(key) { mutableStateOf(false) }
    fun send(text: String, replaces: Long? = null): Boolean =
        onAction(V1ServerChatAction.Send(chat.groupId, text, replaces)).also { refused = !it }
    // One that may have arrived is sent again only when the person says so.
    var asking by rememberSaveable(key) { mutableStateOf<Long?>(null) }
    asking?.let { id -> chat.messages.firstOrNull { it.id == id } }?.let { message ->
        AlertDialog(onDismissRequest = { asking = null },
            title = { Text(stringResource(R.string.server_chat_again_title)) },
            text = { Text(stringResource(R.string.server_chat_again_body)) },
            confirmButton = { TextButton(enabled = canSend, onClick = { asking = null; send(message.text, message.id) }) {
                Text(stringResource(R.string.server_chat_again)) } },
            dismissButton = { TextButton(onClick = { asking = null }) { Text(stringResource(R.string.direct_cancel)) } })
    }

    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            V1BackArrowButton(stringResource(R.string.back_label_messages), onBack)
            Column(Modifier.weight(1f)) {
                Text(name, style = MaterialTheme.typography.titleLarge)
                Text(stringResource(R.string.server_chat_mark), style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            IconButton(onClick = { options = true }) {
                Icon(V1ChatIcons.Info, contentDescription = stringResource(R.string.server_chat_options))
            }
        }
        // Always in view, not only in a new chat or at the top of a long one.
        Text(stringResource(R.string.server_chat_who_reads), style = MaterialTheme.typography.bodySmall,
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
        Column(Modifier.weight(1f).fillMaxWidth().testTag(V1_CONVERSATION_HISTORY_TAG).verticalScroll(historyScroll)
            .padding(horizontal = 16.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            if (chat.messages.isEmpty()) Text(stringResource(if (canSend) R.string.direct_empty_chat
                else R.string.direct_empty), style = MaterialTheme.typography.bodyMedium)
            chat.messages.forEachIndexed { index, message ->
                if (index > 0 && chat.messages[index - 1].tag != message.tag) ServerChatLine(stringResource(R.string.server_chat_new))
                if (message.skipped > 0) ServerChatLine(
                    pluralStringResource(R.plurals.server_chat_skipped, message.skipped, message.skipped))
                val again: () -> Unit = {
                    if (message.state == V1ServerTextState.NOT_SENT) send(message.text, message.id) else asking = message.id
                }
                ServerBubble(message, nowMillis(), again.takeIf { canSend })
            }
            v1ServerChatNote(chat, connected)?.let {
                Text(stringResource(it), style = MaterialTheme.typography.bodySmall)
            }
            if (refused) Text(V1DirectChatRules.NOT_SENT, style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error)
            if (notKept) Text(stringResource(R.string.group_chat_not_kept), style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error)
        }
        // An ended chat is for reading only.
        if (chat.live) Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            val valid = CompanionServerDirectCodec.textValid(draft)
            val refusal = if (valid || draft.isEmpty()) null else V1GroupChatRules.refusal(draft)
            OutlinedTextField(value = draft,
                onValueChange = { onDraftChange(V1TextLimit.cap(it, V1TextLimit.SERVER)) },
                label = { Text(stringResource(R.string.direct_message)) },
                minLines = 1, maxLines = 4, isError = refusal != null, modifier = Modifier.weight(1f),
                supportingText = refusal?.let { { Text(it) } })
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Button(onClick = { if (send(draft)) onDraftChange("") }, enabled = canSend && valid,
                    modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.direct_send)) }
                Text("${draft.encodeToByteArray().size}/${V1TextLimit.SERVER}", style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

@Composable
private fun ServerChatLine(text: String) = Text(text, Modifier.fillMaxWidth().padding(vertical = 4.dp),
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    textAlign = TextAlign.Center)

@Composable
private fun ServerBubble(message: V1ServerMessage, nowMillis: Long, onAgain: (() -> Unit)?) {
    val failed = !message.incoming && message.state.shown == R.string.direct_failed
    val side = if (message.incoming) Alignment.Start else Alignment.End
    Box(Modifier.fillMaxWidth(), contentAlignment = if (message.incoming) Alignment.CenterStart else Alignment.CenterEnd) {
        Box(Modifier.fillMaxWidth(0.85f).wrapContentWidth(side)) {
            Surface(shape = RoundedCornerShape(12.dp), color = if (message.incoming) MaterialTheme.colorScheme.surfaceVariant
                else MaterialTheme.colorScheme.primaryContainer) {
                Column(Modifier.padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(message.text, style = MaterialTheme.typography.bodyLarge)
                    val meta = listOfNotNull(
                        V1ConversationRules.timeLabel(message.atMillis, nowMillis).takeIf { it.isNotEmpty() },
                        stringResource(message.state.shown).takeIf { !message.incoming },
                    ).joinToString(" · ")
                    if (meta.isNotEmpty()) Text(meta, style = MaterialTheme.typography.bodySmall,
                        color = if (failed) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
                    if (failed && onAgain != null) {
                        val spoken = stringResource(R.string.server_chat_again_spoken, message.text)
                        TextButton(onAgain, Modifier.heightIn(min = 48.dp).semantics { contentDescription = spoken },
                            contentPadding = PaddingValues(horizontal = 8.dp)) { Text(stringResource(R.string.server_chat_again)) }
                    }
                }
            }
        }
    }
}

/** The switch for private texts, and Delete once the chat has ended. */
@Composable
private fun V1ServerChatOptions(chat: V1ServerChat, name: String, onAction: (V1ServerChatAction) -> Boolean, onBack: () -> Unit) {
    var deleting by rememberSaveable { mutableStateOf(false) }
    if (deleting) AlertDialog(onDismissRequest = { deleting = false },
        title = { Text(stringResource(R.string.server_chat_delete_title)) },
        text = { Text(stringResource(R.string.server_chat_delete_body)) },
        confirmButton = { TextButton(onClick = { deleting = false; onAction(V1ServerChatAction.Delete(chat.groupId)) }) {
            Text(stringResource(R.string.direct_delete)) } },
        dismissButton = { TextButton(onClick = { deleting = false }) { Text(stringResource(R.string.direct_cancel)) } })
    Column(Modifier.fillMaxSize()) {
        V1PageHeader(stringResource(R.string.server_chat_options), stringResource(R.string.chat_options_back), onBack,
            Modifier.padding(start = 16.dp, end = 16.dp, top = 8.dp))
        Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp)) {
            Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(name, style = MaterialTheme.typography.headlineSmall)
                Text(stringResource(R.string.server_chat_mark), style = MaterialTheme.typography.bodyMedium)
            }
            Text(stringResource(R.string.server_chat_who_reads), style = MaterialTheme.typography.bodyMedium)
            if (chat.live) Card(Modifier.fillMaxWidth()) {
                // The whole row is the switch, so it is spoken and tapped as one.
                Row(Modifier.fillMaxWidth().toggleable(!chat.off, role = Role.Switch) {
                    onAction(V1ServerChatAction.Turn(chat.groupId, it))
                }.padding(16.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Column(Modifier.weight(1f)) {
                        Text(stringResource(R.string.server_chat_switch))
                        Text(stringResource(R.string.server_chat_switch_help), style = MaterialTheme.typography.bodySmall)
                        if (chat.turnDue) Text(stringResource(R.string.server_chat_switch_due),
                            style = MaterialTheme.typography.bodySmall)
                    }
                    Switch(checked = !chat.off, onCheckedChange = null)
                }
            } else {
                Text(stringResource(R.string.server_chat_ended))
                OutlinedButton(onClick = { deleting = true }, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(stringResource(R.string.server_chat_delete))
                }
            }
        }
    }
}
