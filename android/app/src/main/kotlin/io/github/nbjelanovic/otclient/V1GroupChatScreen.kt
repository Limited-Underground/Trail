package io.github.nbjelanovic.otclient

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.wrapContentWidth
import androidx.compose.foundation.rememberScrollState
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
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.platform.LocalResources
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.currentStateAsState
import kotlinx.coroutines.flow.MutableStateFlow

/** Which group texts the person has seen, per group. Kept as long as the texts are (I-504). */
internal object V1GroupChatReadMarks {
    val seen = MutableStateFlow<Map<ULong, Long>>(emptyMap())
    /** Keeps the marks with the texts, so an app restart shows no read text as new. */
    internal var changed: () -> Unit = {}

    fun mark(groupId: ULong, id: Long) {
        val current = seen.value
        if ((current[groupId] ?: 0L) < id) {
            seen.value = current + (groupId to id)
            changed()
        }
    }
}

internal object V1GroupChatUnread {
    fun unread(messages: List<V1GroupChatMessage>, seen: Map<ULong, Long>): List<V1GroupChatMessage> =
        messages.filter { it.incoming && it.id > (seen[it.groupId] ?: 0L) }

    fun pendingAssistance(messages: List<V1GroupChatMessage>, seen: Map<ULong, Long>): V1GroupChatMessage? =
        unread(messages, seen).lastOrNull { it.assistance }
}

/** I-619: a connected device's group that this phone has no answer about. */
internal enum class V1GroupNotRead {
    READING, FAILED;

    companion object {
        fun of(groups: V1BoardGroupState): V1GroupNotRead? = when {
            !groups.supported -> null
            groups.busy || !groups.available && groups.notice == null -> READING
            !groups.available || groups.unreadable.isNotEmpty() -> FAILED
            else -> null
        }
    }
}

/** One group in the Messages list (D-221 Q-1). */
internal class V1GroupConversationEntry(
    val groupId: ULong,
    val name: String,
    val group: V1BoardGroupSummary?,
    val administrator: Boolean?,
    /** I-542: the members as last read, used while [group] is not known. */
    private val lastMembers: List<V1BoardGroupMember> = emptyList(),
    /** I-583: set when this device is no longer in the group (or it ended): the chat is only for reading. */
    val left: V1GroupLeft? = null,
    /** Who joined and left this group (I-598): the names of those no longer in it. */
    private val lines: List<V1GroupChatLine> = emptyList(),
    /** I-619: the device is connected, and why [group] is not known all the same. */
    val notRead: V1GroupNotRead? = null,
) {
    val key get() = V1ConversationKey.Group(groupId)
    fun senderName(tag: String) = V1GroupChatRules.senderName(tag, group, administrator, lastMembers, lines)
    /** [senderName] without the role, for a sentence. */
    fun plainName(tag: String) = senderName(tag).removeSuffix(" · Administrator")
    fun administers(tag: String) = tag.isNotEmpty() && (group?.members ?: lastMembers).any { it.administrator && it.senderTag == tag }
}

@Composable
internal fun V1GroupConversationCard(
    entry: V1GroupConversationEntry,
    messages: List<V1GroupChatMessage>,
    seen: Map<ULong, Long>,
    nowMillis: () -> Long,
    onOpen: () -> Unit,
) {
    val last = messages.lastOrNull()
    val unread = V1GroupChatUnread.unread(messages, seen)
    val urgent = V1GroupChatUnread.pendingAssistance(messages, seen) != null
    val preview = when {
        last == null -> "Group chat · no messages yet"
        last.incoming -> entry.senderName(last.senderTag) + ": " + last.text
        else -> "You: ${last.text}"
    }
    Card(onClick = onOpen, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(entry.name, style = MaterialTheme.typography.titleMedium,
                    fontWeight = if (unread.isNotEmpty()) FontWeight.Bold else null, modifier = Modifier.weight(1f))
                if (unread.isNotEmpty()) {
                    Badge(Modifier.semantics { contentDescription = "${unread.size} unread" }) { Text("${unread.size}") }
                }
            }
            val time = last?.let { V1ConversationRules.timeLabel(it.atMillis, nowMillis()) }.orEmpty()
            Text(listOf(preview, time).filter { it.isNotEmpty() }.joinToString(" · "),
                style = MaterialTheme.typography.bodyMedium,
                color = if (urgent) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
            entry.left?.let {
                Text(stringResource(if (it == V1GroupLeft.ENDED) R.string.group_row_ended else R.string.group_left_row),
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

/** I-583: Chat options of an old group's chat: what it is now, and Delete chat with a question first. */
@Composable
private fun V1OldGroupChatOptions(entry: V1GroupConversationEntry, onDelete: () -> Unit, onBack: () -> Unit) {
    var deleting by rememberSaveable { mutableStateOf(false) }
    if (deleting) AlertDialog(onDismissRequest = { deleting = false },
        title = { Text(stringResource(R.string.server_chat_delete_title)) },
        text = { Text(stringResource(R.string.server_chat_delete_body)) },
        confirmButton = { TextButton(onClick = { deleting = false; onDelete() }) {
            Text(stringResource(R.string.direct_delete)) } },
        dismissButton = { TextButton(onClick = { deleting = false }) { Text(stringResource(R.string.direct_cancel)) } })
    Column(Modifier.fillMaxSize()) {
        V1PageHeader(stringResource(R.string.server_chat_options), stringResource(R.string.chat_options_back), onBack,
            Modifier.padding(start = 16.dp, end = 16.dp, top = 8.dp))
        Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp)) {
            Text(entry.name, style = MaterialTheme.typography.headlineSmall)
            entry.left?.let { Text(stringResource(it.note)) }
            OutlinedButton(onClick = { deleting = true }, modifier = Modifier.heightIn(min = 48.dp)) {
                Text(stringResource(R.string.server_chat_delete))
            }
        }
    }
}

private val V1GroupLeft.note get() =
    if (this == V1GroupLeft.ENDED) R.string.group_left_ended_chat else R.string.group_left_chat

/** Task 5: one group's conversation. Quick messages go to the group as text. */
@Composable
internal fun V1GroupConversationScreen(
    entry: V1GroupConversationEntry,
    chat: V1GroupChatState,
    onBack: () -> Unit,
    nowMillis: () -> Long,
    choices: List<String>,
    templatesReadable: Boolean,
    onCustomize: () -> Unit,
    draft: String,
    onDraftChange: (String) -> Unit,
    onSend: (String) -> Boolean,
    /** D-285 item 10: the options button opens the Group tab; no group page of its own yet. */
    onOptions: () -> Unit = {},
    /** I-583: deletes this chat; offered only once the device is no longer in the group. */
    onDelete: () -> Unit = {},
    /** D-481: edits, deletes or sends a text still on this phone; false when its turn came meanwhile. */
    onQueue: (V1GroupQueueAction) -> Boolean = { false },
) {
    val key = entry.key.key
    val left = entry.left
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
    val lifecycleState by lifecycle.currentStateAsState()
    val messages = chat.conversation(entry.groupId)
    val newest = messages.filter { it.incoming }.maxOfOrNull { it.id } ?: 0L
    LaunchedEffect(newest, lifecycleState) {
        if (lifecycleState.isAtLeast(Lifecycle.State.RESUMED) && newest > 0L) V1GroupChatReadMarks.mark(entry.groupId, newest)
    }
    val context = androidx.compose.ui.platform.LocalContext.current
    LaunchedEffect(key, lifecycleState, newest) {
        // I-221: an open conversation leaves no old notification behind (strip, Messages, Group or a tap),
        // also one posted just as it opened (the clear runs again for each newer message).
        if (lifecycleState.isAtLeast(Lifecycle.State.RESUMED)) AndroidV1MessageNotifications(context).clear(entry.key)
    }
    var options by rememberSaveable(key) { mutableStateOf(false) }
    BackHandler(enabled = options && left != null) { options = false }
    if (options && left != null) {
        V1OldGroupChatOptions(entry, onDelete) { options = false }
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
    LaunchedEffect(messages.size) { followNewest = true }
    LaunchedEffect(messages.size, historyScroll.maxValue, followNewest) {
        val max = historyScroll.maxValue
        if (followNewest && max < Int.MAX_VALUE && historyScroll.value != max) historyScroll.scrollTo(max)
    }
    val canSend = chat.available != false && entry.group != null && entry.group.active
    // D-481: with a text nobody has yet, a new one is queued behind it, and the button says so.
    val queue = chat.queue(entry.groupId)
    var editing by rememberSaveable(key) { mutableStateOf<Long?>(null) }
    var editText by rememberSaveable(key) { mutableStateOf("") }
    var editMissed by remember(key) { mutableStateOf(false) }
    var secondCall by remember(key) { mutableStateOf(false) }
    val edited = editing?.let { id -> messages.firstOrNull { it.id == id } }
    val editable = edited?.let(V1GroupQueue::mayChange) == true
    /** Its turn came while it was being changed: it goes as it was, and the new words are kept for the next message. */
    fun missed() {
        if (editText != edited?.text && draft.isEmpty()) onDraftChange(editText)
        editing = null
        editMissed = true
        secondCall = false
    }
    LaunchedEffect(editing, editable) { if (editing != null && !editable) missed() }
    // An unconfirmed text may have gone, so Send again says what can happen first.
    var again by rememberSaveable(key) { mutableStateOf<Long?>(null) }
    val asked = again?.let { id -> messages.firstOrNull { it.id == id && it.hold == V1GroupHold.UNCONFIRMED && V1GroupQueue.mayGoAgain(it, messages) } }
    LaunchedEffect(again, asked == null) { if (asked == null) again = null }
    if (asked != null) AlertDialog(onDismissRequest = { again = null },
        title = { Text(stringResource(R.string.group_send_again_title)) },
        text = { Text(stringResource(R.string.group_send_again_body)) },
        confirmButton = { TextButton(onClick = {
            again = null
            onQueue(V1GroupQueueAction.SendAgain(entry.groupId, asked.id))
        }) { Text(stringResource(R.string.group_send_again)) } },
        dismissButton = { TextButton(onClick = { again = null }) { Text(stringResource(R.string.direct_cancel)) } })
    // I-331: a group Send the app turns away always says why; with no reason from the app, a short one is shown here.
    var sendRefused by remember(key) { mutableStateOf(false) }
    fun send(text: String): Boolean = onSend(text).also { sendRefused = !it }

    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            V1BackArrowButton(stringResource(R.string.back_label_messages), onBack)  // Visual Batch 2 item 2.10
            Text(entry.name, style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
            IconButton(onClick = { if (left != null) options = true else onOptions() }) {
                Icon(V1ChatIcons.Info, contentDescription = V1ChatOptionsText.OPTIONS)
            }
        }
        val marks = rememberV1CallMarks()
        val seen by V1GroupChatReadMarks.seen.collectAsState()
        val calls = V1Calls.of(V1Calls.lines(entry, messages, seen), marks).filter { left == null || !it.own }
        V1CallBars(calls, canSend,
            readOnly = left != null, nowMillis = nowMillis(), onSend = ::send)
        // I-640: an administrator's question about being ready, until it is answered.
        if (left == null && entry.administrator != true) V1ReadyCheck.asked(messages, entry::administers, nowMillis())?.let {
            V1ReadyQuestion(it, entry.plainName(it.senderTag), canSend && queue.allows(V1ReadyCheck.READY), nowMillis()) { send(V1ReadyCheck.READY) }
        }
        Column(Modifier.weight(1f).fillMaxWidth().testTag(V1_CONVERSATION_HISTORY_TAG).verticalScroll(historyScroll)
            .padding(horizontal = 16.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            if (left == null) Text(V1GroupChatRules.reachText(entry.administrator), style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
            val lines = chat.lines.filter { it.groupId == entry.groupId }
            var told = 0
            messages.forEach { message ->
                while (told < lines.size && lines[told].id < message.id) V1GroupLine(lines[told++])
                val held = message.hold.takeIf { left == null && editing == null }
                V1GroupMessageBubble(message, entry, nowMillis(),
                    onEdit = { editText = message.text; editing = message.id; editMissed = false; secondCall = false }
                        .takeIf { held != null && V1GroupQueue.mayChange(message) },
                    onAgain = {
                        if (message.hold == V1GroupHold.UNCONFIRMED) again = message.id
                        else onQueue(V1GroupQueueAction.SendAgain(entry.groupId, message.id))
                        Unit
                    }.takeIf { held != null && V1GroupQueue.mayGoAgain(message, messages) },
                    onDelete = { onQueue(V1GroupQueueAction.Delete(entry.groupId, message.id)); Unit }
                        .takeIf { held != null && V1GroupQueue.mayChange(message) })
            }
            while (told < lines.size) V1GroupLine(lines[told++])
            if (messages.isEmpty() && left == null) Text("No messages yet. Write the first one below.", style = MaterialTheme.typography.bodyMedium)
            // D-377 part 3: texts from a member the device knows were sent but has not received yet.
            chat.coming[entry.groupId]?.takeIf { left == null }?.forEach { (tag, count) ->
                Text(pluralStringResource(R.plurals.group_texts_coming, count, count,
                    entry.senderName(tag)),
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            V1GroupChatRules.notice(chat, entry.groupId, sendRefused)?.let {
                Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            // I-504: the texts still show; only keeping them fails.
            if (chat.notKept) Text(stringResource(R.string.group_chat_not_kept), style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error)
            if (left == null && queue.stopped) Text(stringResource(R.string.group_queue_stopped),
                style = MaterialTheme.typography.bodySmall)
            if (left == null && secondCall) Text(stringResource(R.string.group_edit_second_call),
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            if (left == null && editMissed) Text(stringResource(R.string.direct_edit_missed),
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            when {
                left != null -> Text(stringResource(left.note), style = MaterialTheme.typography.bodySmall)
                chat.available == false -> Text("This device's software can't send group messages.",
                    style = MaterialTheme.typography.bodySmall)
                entry.notRead == V1GroupNotRead.READING ->
                    Text("Reading groups from your device.", style = MaterialTheme.typography.bodySmall)
                entry.notRead == V1GroupNotRead.FAILED ->
                    Text(stringResource(R.string.group_unreadable), style = MaterialTheme.typography.bodySmall)
                entry.group == null || entry.group.distrusted ->
                    Text("Connect to your device to send to this group.", style = MaterialTheme.typography.bodySmall)
            }
            if (!templatesReadable && left == null) Text("MeshTrail couldn’t read your saved quick messages.",
                style = MaterialTheme.typography.bodySmall)
        }
        // An old group's chat is for reading only (I-158 / D-231 for one that ended).
        if (left != null) return@Column
        // Quick messages go to the group as ordinary text (statuses in groups come later).
        // D-481: Need assistance always goes, ahead of the queue; the other quick messages are queued like a text.
        V1QuickRow(choices, queue.waits,
            enabled = { canSend && queue.allows(it) && V1GroupChatRules.refusal(it) == null },
            onSend = { send(it) }, onEdit = { V1Tips.done(V1Tip.EDIT); onCustomize() }, editable = templatesReadable,
            chat = key, tips = calls)
        val written = if (editing != null) editText else draft
        val refusal = V1GroupChatRules.refusal(written).takeIf { written.isNotEmpty() }
        val full = editing == null && canSend && queue.full
        if (editing != null) Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Text(stringResource(R.string.direct_editing), Modifier.weight(1f), style = MaterialTheme.typography.titleSmall)
            TextButton(onClick = { editing = null }) { Text(stringResource(R.string.direct_cancel)) }
        }
        Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            OutlinedTextField(value = written,
                onValueChange = { value ->
                    V1TextLimit.cap(value, V1TextLimit.GROUP).let { if (editing != null) editText = it else onDraftChange(it) }
                },
                label = { Text("Message") },
                minLines = 1, maxLines = 4, isError = refusal != null, modifier = Modifier.weight(1f),
                supportingText = (refusal ?: stringResource(R.string.direct_queue_full).takeIf { full })?.let { { Text(it) } })
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                val change = editing
                if (change != null) Button(onClick = {
                    val second = V1GroupQueue.secondCall(change, editText, messages)
                    if (onQueue(V1GroupQueueAction.Edit(entry.groupId, change, editText))) editing = null else {
                        missed()
                        if (second) { editMissed = false; secondCall = true }
                    }
                }, enabled = V1GroupChatRules.refusal(editText) == null,
                    modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.direct_save)) }
                else Button(onClick = { if (send(draft)) onDraftChange("") },
                    enabled = canSend && V1GroupChatRules.refusal(draft) == null && queue.allows(draft),
                    modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(stringResource(if (queue.waits && !V1GroupQueue.urgent(draft)) R.string.direct_queue
                        else R.string.direct_send))
                }
                Text(V1GroupChatRules.counter(written), style = MaterialTheme.typography.bodySmall,
                    color = if (refusal != null) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

/** I-598, D-493: "Megan joined the group", as the name lines of a private chat look. */
@Composable
private fun V1GroupLine(line: V1GroupChatLine) {
    val name = line.name.ifEmpty { stringResource(R.string.group_line_someone) }
    Text(when (line.kind) {
        V1GroupLineKind.JOINED -> stringResource(R.string.group_line_joined, name)
        V1GroupLineKind.LEFT -> stringResource(R.string.group_line_left, name)
        V1GroupLineKind.YOU_JOINED -> stringResource(R.string.group_line_you_joined)
    }, Modifier.fillMaxWidth().padding(vertical = 4.dp), style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center)
}

@Composable
private fun V1GroupMessageBubble(message: V1GroupChatMessage, entry: V1GroupConversationEntry, nowMillis: Long,
    onEdit: (() -> Unit)? = null, onAgain: (() -> Unit)? = null, onDelete: (() -> Unit)? = null) {
    val urgent = message.assistance
    val failed = !message.incoming && V1GroupChatRules.failed(message)
    val side = if (message.incoming) Alignment.Start else Alignment.End
    Box(Modifier.fillMaxWidth(), contentAlignment = if (message.incoming) Alignment.CenterStart else Alignment.CenterEnd) {
        V1BubbleMenu(message.id, onEdit, onDelete, Modifier.fillMaxWidth(0.85f).wrapContentWidth(side)) { press ->
            Surface(press, shape = RoundedCornerShape(12.dp), color = when {
                urgent -> MaterialTheme.colorScheme.errorContainer
                message.incoming -> MaterialTheme.colorScheme.surfaceVariant
                else -> MaterialTheme.colorScheme.primaryContainer
            }) {
                Column(Modifier.padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(if (message.incoming) entry.senderName(message.senderTag)
                        else "You", style = MaterialTheme.typography.labelMedium)
                    Text(message.text, style = MaterialTheme.typography.bodyLarge, fontWeight = if (urgent) FontWeight.Bold else null)
                    val meta = listOfNotNull(
                        V1ConversationRules.timeLabel(message.atMillis, nowMillis).takeIf { it.isNotEmpty() },
                        V1GroupChatRules.deliveryText(message, V1GroupDeliveryWords.AndroidResources(
                            LocalResources.current)).takeIf { !message.incoming },
                    ).joinToString(" · ")
                    if (meta.isNotEmpty()) Text(meta, style = MaterialTheme.typography.bodySmall,
                        color = if (failed) MaterialTheme.colorScheme.error
                            else if (urgent) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onSurfaceVariant)
                    onAgain?.let {
                        if (message.hold == V1GroupHold.STOPPED)
                            DirectBubbleButton(R.string.group_try_again, R.string.group_try_again_spoken, message.text, it)
                        else DirectBubbleButton(R.string.group_send_again, R.string.group_send_again_spoken, message.text, it)
                    }
                    if (message.missingBefore > 0) Text(
                        if (message.missingBefore == 1) "1 earlier message from this person didn't arrive."
                        else "${message.missingBefore} earlier messages from this person didn't arrive.",
                        style = MaterialTheme.typography.bodySmall)
                    if (message.conflict) Text("This message may not match what was sent. Check with the sender.",
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                }
            }
        }
    }
}
