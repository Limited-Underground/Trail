package io.github.nbjelanovic.otclient

import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.wrapContentWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Badge
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.Checkbox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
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
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.onLongClick
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.currentStateAsState
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionFeature
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow

internal const val V1_DIRECT_CODE_TAG = "direct-code"

/** Which chat texts the person has seen, per chat: the time of the newest one seen. While the app runs. */
internal object V1DirectChatReadMarks {
    val seen = MutableStateFlow<Map<String, Long>>(emptyMap())
    /** I-617: keeps the marks with the texts, so an app restart shows no read text as new. */
    internal var changed: () -> Unit = {}

    fun mark(key: String, atMillis: Long) {
        val current = seen.value
        if ((current[key] ?: 0L) < atMillis) {
            seen.value = current + (key to atMillis)
            changed()
        }
    }

    fun unread(chat: V1DirectChatEntry, seen: Map<String, Long>): List<V1DirectMessage> =
        chat.messages.filter { !it.outgoing && it.atMillis > (seen[chat.key.key] ?: 0L) }
}

/**
 * The Messages list's way in: Add a person, start a chat or enter a code. The blocked devices are at the bottom of
 * Contacts (D-285 item 4).
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun V1DirectChatButtons(
    state: V1DirectChatState,
    onAddPerson: () -> Unit,
    onStart: () -> Unit,
    onEnterCode: () -> Unit,
) {
    if (state.available != true) return
    V1FeatureGate(CompanionFeature.PEOPLE_NEARBY) {
        Button(onClick = onAddPerson, modifier = Modifier.heightIn(min = 48.dp)) { Text(V1PeopleNearbyText.TITLE) }
    }
    // Wraps at large text and on narrow phones (D-219: 320 dp, 200 %).
    // D-488, I-605: people nearby is the first way; a code is the backup.
    V1FeatureGate(CompanionFeature.DIRECT_MESSAGES_PAIRING) {
        Text(stringResource(R.string.direct_by_code), style = MaterialTheme.typography.titleSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.semantics { heading() })
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = onStart, modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.direct_start)) }
            OutlinedButton(onClick = onEnterCode, modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.direct_enter_code)) }
        }
    }
}

/** [name]: the nickname or the device's own name when one is known (D-287, D-290), else the chat's name. */
@Composable
internal fun V1DirectChatCard(
    chat: V1DirectChatEntry,
    seen: Map<String, Long>,
    nowMillis: () -> Long,
    name: String = chat.name,
    invite: V1DirectInvite = V1DirectInvite.None,
    /** D-423: the contact this one looks like since it changed its name; null: none. */
    lookalike: String? = null,
    onOpen: () -> Unit,
) {
    val last = chat.messages.lastOrNull()
    val unread = V1DirectChatReadMarks.unread(chat, seen)
    val urgent = unread.any { it.text == V1DirectChatRules.assistanceLabel }
    val preview = when {
        last == null -> if (chat.conversation.state == CompanionDirectState.READY) stringResource(R.string.direct_no_messages_preview)
            else V1DirectChatRules.stateText(chat, invite)
        !last.outgoing -> last.text
        else -> stringResource(R.string.direct_preview_you, last.text)
    }
    // One form per quantity the language needs (Serbian, Croatian, Russian and Ukrainian have several).
    val unreadLabel = pluralStringResource(R.plurals.direct_unread, unread.size, unread.size)
    Card(onClick = onOpen, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(name, style = MaterialTheme.typography.titleMedium,
                    fontWeight = if (unread.isNotEmpty()) FontWeight.Bold else null, modifier = Modifier.weight(1f))
                if (unread.isNotEmpty()) {
                    Badge(Modifier.semantics { contentDescription = unreadLabel }) { Text("${unread.size}") }
                }
            }
            lookalike?.let { V1LookalikeWarning(it) }
            val time = last?.let { V1ConversationRules.timeLabel(it.atMillis, nowMillis()) }.orEmpty()
            Text(listOf(preview, time).filter { it.isNotEmpty() }.joinToString(" · "),
                style = MaterialTheme.typography.bodyMedium,
                color = if (urgent) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

/**
 * Start a chat (this phone shows a code) or Enter code (this phone types the other one), then the chat opens by
 * itself: typing the code is the agreement (D-417). [enterCode] picks the first page when nothing is under way.
 */
@Composable
internal fun V1DirectStartScreen(
    state: V1DirectChatState,
    enterCode: Boolean,
    connected: Boolean,
    onAction: (V1DirectAction) -> Boolean,
    onBack: () -> Unit,
    onOpenChats: () -> Unit,
    /** I-326: open this chat (the one just started, or the one already held with that device, I-325). */
    onOpenChat: (V1DirectChatEntry) -> Unit = {},
) {
    // I-417 (2026-12-17 bench): Enter code first showed "Chat started" from an earlier chat. An outcome left from
    // before this screen opened is put away once, as it opens; one that comes while it is open stays.
    var opened by rememberSaveable { mutableStateOf(false) }
    LaunchedEffect(Unit) {
        if (!opened && state.invite is V1DirectInvite.Ended) onAction(V1DirectAction.DismissOutcome)
        opened = true
    }
    // I-417: the keyboard does not cover Connect; the page scrolls above it.
    Column(Modifier.fillMaxSize().imePadding().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)) {
        val invite = state.invite.takeUnless { !opened && it is V1DirectInvite.Ended } ?: V1DirectInvite.None
        V1PageHeader(stringResource(when (invite) {
            is V1DirectInvite.Waiting -> if (invite.role == CompanionDirectRole.START) R.string.direct_start else R.string.direct_enter_code
            is V1DirectInvite.Review, is V1DirectInvite.Finishing ->
                if (enterCode) R.string.direct_enter_code else R.string.direct_start
            is V1DirectInvite.Ended -> if (invite.outcome == V1DirectOutcome.CONNECTED) R.string.direct_title_started
                else R.string.direct_title_not_started
            V1DirectInvite.None -> if (enterCode) R.string.direct_enter_code else R.string.direct_start
        }), stringResource(R.string.back_label_messages), onBack)  // Visual Batch 2 item 2.10
        when {
            !connected -> Text(stringResource(R.string.direct_connect_first))
            state.available == false -> Text(stringResource(R.string.direct_unavailable))
            else -> when (invite) {
                // I-539: a device that cannot prove a code starts no chat by code, and the page says what to do.
                V1DirectInvite.None -> if (LocalV1DeviceCompatibility.current.lacks(CompanionFeature.CODE_PROOF))
                    DirectCard(stringResource(R.string.version_update_device_title)) {
                        Text(stringResource(R.string.direct_code_needs_update))
                    }
                else if (enterCode) EnterCodeCard(state, onAction) else StartCard(state, onAction)
                is V1DirectInvite.Waiting -> WaitingCard(invite, state, onAction)
                is V1DirectInvite.Review, is V1DirectInvite.Finishing ->
                    DirectCard(stringResource(R.string.direct_found_title)) { Text(stringResource(R.string.direct_found_body)) }
                is V1DirectInvite.Ended -> EndedCard(invite, state, onAction, onOpenChats, onOpenChat)
            }
        }
        // I-328: a notice about a message in a chat stays in that chat; this screen starts something new.
        state.generalNotice?.let { Text(it, color = MaterialTheme.colorScheme.error) }
    }
}

/**
 * The invitation's end. I-326: a started chat opens by itself once the device lists it (still setting up its
 * secure connection, its screen says so). I-325: an existing chat with that device can be opened from here.
 */
@Composable
private fun EndedCard(
    invite: V1DirectInvite.Ended,
    state: V1DirectChatState,
    onAction: (V1DirectAction) -> Boolean,
    onOpenChats: () -> Unit,
    onOpenChat: (V1DirectChatEntry) -> Unit,
) {
    val chat = invite.binding?.let { binding -> state.chats.firstOrNull { it.binding == binding } }
    val started = invite.outcome == V1DirectOutcome.CONNECTED
    if (started && chat != null) LaunchedEffect(chat.key.key) {
        onAction(V1DirectAction.DismissOutcome)
        onOpenChat(chat)
    }
    DirectCard(stringResource(if (started) R.string.direct_done else R.string.direct_not_started)) {
        Text(if (invite.outcome == V1DirectOutcome.FULL) V1DirectChatRules.fullText(state.endedSharing.map { it.name })
            else V1DirectChatRules.outcomeText(invite.outcome))
        Button(onClick = {
            onAction(V1DirectAction.DismissOutcome)
            when {
                chat != null -> onOpenChat(chat)
                started -> onOpenChats()
            }
        }, modifier = Modifier.heightIn(min = 48.dp)) {
            Text(stringResource(when {
                chat != null -> R.string.direct_open_chat
                started -> R.string.direct_go_messages
                else -> R.string.direct_ok
            }))
        }
    }
}

@Composable
private fun StartCard(state: V1DirectChatState, onAction: (V1DirectAction) -> Boolean) {
    DirectCard(stringResource(R.string.direct_meet_title)) {
        Text(stringResource(R.string.direct_meet_body))
        Text(stringResource(R.string.direct_code_note))
        V1FeatureGate(CompanionFeature.TIMED_LOCATION_SHARING) {
            ShareChoice(stringResource(R.string.direct_share_on_accept), state, onAction)
        }
        Button(onClick = { onAction(V1DirectAction.StartChat) }, enabled = !state.busy,
            modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.direct_show_code)) }
    }
}

@Composable
private fun EnterCodeCard(state: V1DirectChatState, onAction: (V1DirectAction) -> Boolean) {
    // Not saved with the screen's state: the code is only for this moment.
    var value by remember { mutableStateOf("") }
    val code = V1DirectChatRules.parseCode(value)
    DirectCard(stringResource(R.string.direct_type_code_title)) {
        Text(stringResource(R.string.direct_type_code_body))
        Text(stringResource(R.string.direct_type_code_note))
        ShareChoice(stringResource(R.string.direct_share_back), state, onAction)
        OutlinedTextField(value, { next -> if (next.count { it.isDigit() } <= V1DirectChatRules.CODE_DIGITS) value = next.filter { it.isDigit() } },
            label = { Text(stringResource(R.string.direct_code_label)) }, singleLine = true,
            // I-417: Done connects once the 6 digits are in, so Connect is never out of reach behind the keyboard.
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.NumberPassword, imeAction = ImeAction.Done),
            keyboardActions = KeyboardActions(onDone = {
                if (!state.busy) code?.let { if (onAction(V1DirectAction.EnterCode(it))) value = "" }
            }),
            modifier = Modifier.fillMaxWidth().testTag(V1_DIRECT_CODE_TAG))
        Button(onClick = { code?.let { if (onAction(V1DirectAction.EnterCode(it))) value = "" } },
            enabled = code != null && !state.busy, modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.direct_connect)) }
    }
}

@Composable
private fun WaitingCard(invite: V1DirectInvite.Waiting, state: V1DirectChatState, onAction: (V1DirectAction) -> Boolean) {
    // I-254: a code that matches no device nearby (a typing slip) kept "looking" until it ran out, with no hint.
    // After a minute without a find, the screen says so. A chat started again from Contacts has no code to check.
    var notFound by remember(invite) { mutableStateOf(false) }
    LaunchedEffect(invite) {
        if (invite.again) return@LaunchedEffect
        delay(V1_CODE_NOT_FOUND_MILLIS)
        notFound = true
    }
    if (invite.role == CompanionDirectRole.START) {
        DirectCard(stringResource(R.string.direct_your_code)) {
            val spoken = stringResource(R.string.direct_code_spoken, invite.code.toString().toList().joinToString(" "))
            Text(V1DirectChatRules.showCode(invite.code), style = MaterialTheme.typography.displayMedium,
                modifier = Modifier.semantics { contentDescription = spoken })
            Text(stringResource(R.string.direct_your_code_body))
        }
    } else {
        DirectCard(stringResource(R.string.direct_connecting)) { Text(stringResource(R.string.direct_connecting_body)) }
    }
    // D-271: nothing to press on the devices; the chat opens once they find each other (D-417).
    DirectCard(stringResource(R.string.direct_keep_close_title)) {
        Text(stringResource(R.string.direct_keep_close_body))
        if (notFound) Text(
            if (invite.role == CompanionDirectRole.START) V1DirectChatRules.CODE_NOT_FOUND_SHOWN
            else V1DirectChatRules.CODE_NOT_FOUND_TYPED,
            color = MaterialTheme.colorScheme.error,
            modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite })
    }
    OutlinedButton(onClick = { onAction(V1DirectAction.Decline) }, enabled = !state.busy,
        modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.direct_cancel)) }
}

/**
 * Requirement 7: a choice made with the invitation, off by default. Sharing starts only once the chat
 * is Ready and open on screen, and either person can turn it off at any time.
 */
@Composable
internal fun ShareChoice(label: String, state: V1DirectChatState, onAction: (V1DirectAction) -> Boolean) {
    Row(Modifier.fillMaxWidth().toggleable(value = state.shareChoice, role = Role.Checkbox,
        onValueChange = { onAction(V1DirectAction.ShareWhenStarted(it)) }),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Checkbox(checked = state.shareChoice, onCheckedChange = null)
        Text(label)
    }
}

/**
 * One chat outside a group: history both ways and the composer once the chat is Ready. I-337 (D-285): the title bar
 * has the name, a line while anyone shares location and the Chat options button; location, End chat and Block are
 * on Chat options.
 */
@Composable
internal fun V1DirectConversationScreen(
    chat: V1DirectChatEntry,
    state: V1DirectChatState,
    onAction: (V1DirectAction) -> Boolean,
    onBack: () -> Unit,
    nowMillis: () -> Long,
    choices: List<String>,
    draft: String,
    onDraftChange: (String) -> Unit,
    connected: Boolean = true,
    /** The nickname or the device's own name (D-287, D-290); null when neither is known. */
    personName: String? = null,
    /** This phone shares its location in this chat (the scope over the chat and its options, I-337). */
    sharingMine: Boolean = false,
    /** D-423: the contact this one looks like since it changed its name; null: none. */
    lookalike: String? = null,
    onOptions: () -> Unit = {},
    /** I-642: opens the quick message editor; [templatesReadable] false: the saved ones can't be read. */
    onCustomize: () -> Unit = {},
    templatesReadable: Boolean = true,
    /** I-640: a made-up chat. Nothing of it is kept or counts as read, and the quick messages are off. */
    practice: V1PracticeChat? = null,
) {
    val key = chat.key.key
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    DisposableEffect(lifecycle, key) {
        val observer = LifecycleEventObserver { _, _ ->
            V1ConversationOnScreen.openKey = key.takeIf { practice == null && lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED) }
        }
        lifecycle.addObserver(observer)
        V1ConversationOnScreen.openKey = key.takeIf { practice == null && lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED) }
        onDispose {
            lifecycle.removeObserver(observer)
            if (V1ConversationOnScreen.openKey == key) V1ConversationOnScreen.openKey = null
        }
    }
    val lifecycleState by lifecycle.currentStateAsState()
    val newest = chat.messages.filter { !it.outgoing }.maxOfOrNull { it.atMillis } ?: 0L
    LaunchedEffect(newest, lifecycleState) {
        if (practice == null && lifecycleState.isAtLeast(Lifecycle.State.RESUMED) && newest > 0L) V1DirectChatReadMarks.mark(key, newest)
    }
    val context = LocalContext.current
    LaunchedEffect(key, lifecycleState, newest) {
        if (practice == null && lifecycleState.isAtLeast(Lifecycle.State.RESUMED)) AndroidV1MessageNotifications(context).clear(chat.key)
    }
    val historyScroll = rememberScrollState()
    var followNewest by remember { mutableStateOf(true) }
    LaunchedEffect(historyScroll) {
        snapshotFlow { historyScroll.value }.collect { value ->
            val max = historyScroll.maxValue
            if (max in 1 until Int.MAX_VALUE) followNewest = value >= max - 4
        }
    }
    val rows = chat.messages.size + chat.names.size
    LaunchedEffect(rows) { followNewest = true }
    LaunchedEffect(rows, historyScroll.maxValue, followNewest) {
        val max = historyScroll.maxValue
        if (followNewest && max < Int.MAX_VALUE && historyScroll.value != max) historyScroll.scrollTo(max)
    }
    // I-334: Send stays on while the app is busy; a text tapped while an earlier request is out waits its turn.
    // I-442 (D-264): with the device off, a text in a Ready chat is kept and goes by itself once the device is back.
    val canSend = chat.conversation.composerEnabled
    // D-428: with an earlier message still to arrive, a new one is queued behind it, and the button says so. The queue
    // is the one the send path itself reads (I-330: the chat's whole history).
    val queue = chat.queue
    var editing by rememberSaveable(key) { mutableStateOf<Long?>(null) }
    var editText by rememberSaveable(key) { mutableStateOf("") }
    var editMissed by remember(key) { mutableStateOf(false) }
    val edited = editing?.let { id -> chat.messages.firstOrNull { it.outgoing && it.messageId.toLong() == id } }
    val editable = edited != null && edited.onPhone && queue.queued(edited)
    // D-428: one that already went out may have arrived, so Delete says so first.
    var deleting by rememberSaveable(key) { mutableStateOf<Long?>(null) }
    val asked = deleting?.let { id -> chat.messages.firstOrNull { it.outgoing && it.messageId.toLong() == id } }
        ?.takeIf { it.retrying && V1DirectChatRules.mayDelete(it, V1DirectChatRules.delivery(it, chat.awaitingAccept, queue, deviceOff = !connected)) }
    LaunchedEffect(deleting, asked == null) { if (asked == null) deleting = null }
    if (asked != null) AlertDialog(onDismissRequest = { deleting = null },
        title = { Text(stringResource(R.string.direct_delete_title)) },
        text = { Text(stringResource(R.string.direct_delete_sent)) },
        confirmButton = { TextButton(onClick = {
            deleting = null
            onAction(V1DirectAction.DeleteQueued(chat.binding, asked.messageId))
        }) { Text(stringResource(R.string.direct_delete)) } },
        dismissButton = { TextButton(onClick = { deleting = null }) { Text(stringResource(R.string.direct_cancel)) } })
    /** Its turn came while it was being changed: it goes as it was, and the new words are kept for the next message. */
    fun missed() {
        if (editText != edited?.text && draft.isEmpty()) onDraftChange(editText)
        editing = null
        editMissed = true
    }
    LaunchedEffect(editing, editable) { if (editing != null && !editable) missed() }
    // I-330: a Send the app turns away always says why; with no reason from the app, a short one is shown here.
    var sendRefused by remember(key) { mutableStateOf(false) }
    fun send(text: String): Boolean = onAction(V1DirectAction.Send(chat.binding, text)).also { sendRefused = !it; editMissed = false }

    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            V1BackArrowButton(stringResource(R.string.back_label_messages), onBack)  // Visual Batch 2 item 2.10
            // Tapping the name opens Chat options too (PROPOSAL.md section 3).
            Column(Modifier.weight(1f).heightIn(min = 48.dp)
                .clickable(enabled = practice == null, onClickLabel = V1ChatOptionsText.OPTIONS, role = Role.Button, onClick = onOptions),
                verticalArrangement = Arrangement.Center) {
                Text(personName ?: chat.name, style = MaterialTheme.typography.titleLarge)
                lookalike?.let { V1LookalikeWarning(it) }
                // D-324 (I-394): the chat stays usable; it says the other device has not answered.
                rememberV1NotAnsweringSince(chat, nowMillis)?.takeIf { connected }?.let {
                    Text(V1DirectChatRules.notAnswering(it, nowMillis()), style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.error, modifier = Modifier.testTag(V1_NOT_ANSWERING_TAG))
                }
                V1DirectLocationRules.titleLine(personName, sharingMine, chat.peerLocation != null)?.let {
                    Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
            if (practice == null) IconButton(onClick = onOptions) { Icon(V1ChatIcons.Info, contentDescription = V1ChatOptionsText.OPTIONS) }
        }
        val marks = practice?.marks ?: rememberV1CallMarks()
        val seen by V1DirectChatReadMarks.seen.collectAsState()
        val calls = V1Calls.of(V1Calls.lines(chat, personName ?: chat.name, seen), marks)
        if (practice == null) V1CallBars(calls, canSend, nowMillis = nowMillis(), onSend = ::send)
        // The answer is sent by the practice itself, together with its step.
        else V1CallBars(calls, canSend, nowMillis = nowMillis(), onSend = { if (V1Calls.ok(it)) send(it) else true },
            onAnswered = practice.onAnswer, onHidden = practice.onHide)
        Column(Modifier.weight(1f).fillMaxWidth().testTag(V1_CONVERSATION_HISTORY_TAG).verticalScroll(historyScroll)
            .padding(horizontal = 16.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            // While Connected the title bar is enough (Chat options says "Connected"); otherwise this says why Send is off.
            if (!connected || chat.conversation.state != CompanionDirectState.READY) {
                Text(if (connected) V1DirectChatRules.stateText(chat, state.invite)
                    else V1DirectChatRules.SENDS_WHEN_BACK, style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            if (chat.messages.isEmpty()) Text(stringResource(if (canSend) R.string.direct_empty_chat
                else R.string.direct_empty), style = MaterialTheme.typography.bodyMedium)
            V1DirectChatRules.history(chat.messages, chat.names).forEach { row ->
                when (row) {
                    is V1DirectHistoryItem.Text -> {
                        val message = row.message
                        val shown = V1DirectChatRules.delivery(message, chat.awaitingAccept, queue, deviceOff = !connected)
                        val changeable = editing == null && message.outgoing && message.retrying
                        DirectBubble(message, nowMillis(), shown,
                            onEdit = { editText = message.text; editing = message.messageId.toLong(); editMissed = false }
                                .takeIf { changeable && message.onPhone && queue.queued(message) },
                            onDelete = {
                                if (message.onPhone) onAction(V1DirectAction.DeleteQueued(chat.binding, message.messageId))
                                else deleting = message.messageId.toLong()
                                Unit
                            }
                                .takeIf { changeable && V1DirectChatRules.mayDelete(message, shown) })
                    }
                    is V1DirectHistoryItem.Name -> DirectNameLine(row.line)
                }
            }
            V1DirectChatRules.notice(state, chat.binding, sendRefused)?.let {
                Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            if (editMissed) Text(stringResource(R.string.direct_edit_missed), style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error)
        }
        // D-428: Need assistance always goes, ahead of the queue; the other quick messages are queued like a text.
        V1QuickRow(choices, queue.waits,
            // A real call can't be made from the practice, so its button doesn't look as if it could.
            enabled = { practice == null && canSend && queue.allows(it) && V1DirectChatRules.refusal(it) == null },
            onSend = { send(it) }, onEdit = { V1Tips.done(V1Tip.EDIT); onCustomize() }, editable = templatesReadable,
            chat = key, tips = calls.takeIf { practice == null })
        val written = if (editing != null) editText else draft
        val refusal = V1DirectChatRules.refusal(written).takeIf { written.isNotEmpty() }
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
                    V1TextLimit.cap(value, V1TextLimit.DIRECT).let { if (editing != null) editText = it else onDraftChange(it) }
                },
                label = { Text(stringResource(R.string.direct_message)) },
                minLines = 1, maxLines = 4, isError = refusal != null, modifier = Modifier.weight(1f),
                supportingText = (refusal ?: stringResource(R.string.direct_queue_full).takeIf { full })?.let { { Text(it) } })
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                val change = editing
                if (change != null) Button(onClick = {
                    if (onAction(V1DirectAction.EditQueued(chat.binding, change.toUInt(), editText))) editing = null else missed()
                }, enabled = V1DirectChatRules.refusal(editText) == null,
                    modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.direct_save)) }
                else Button(onClick = { if (send(draft)) onDraftChange("") },
                    enabled = canSend && V1DirectChatRules.refusal(draft) == null && queue.allows(draft),
                    modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(stringResource(if (queue.waits && !V1DirectQueue.urgent(draft)) R.string.direct_queue else R.string.direct_send))
                }
                Text(V1DirectChatRules.counter(written), style = MaterialTheme.typography.bodySmall,
                    color = if (refusal != null) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

/** D-423: "Board A is now Megan", in the middle of the chat; with the warning when the new name looks like a contact's. */
@Composable
private fun DirectNameLine(line: V1DirectNameLine) {
    Column(Modifier.fillMaxWidth().padding(vertical = 4.dp), horizontalAlignment = Alignment.CenterHorizontally) {
        Text(V1DirectChatRules.nameChanged(line), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center)
        line.lookalike?.let { V1LookalikeWarning(it) }
    }
}

/** The lookalike warning of Add a person (DESIGN.md 5.1), for a contact that changed its name (D-423). */
@Composable
internal fun V1LookalikeWarning(contact: String) = Text(V1PeopleNearbyText.lookalike(contact),
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)

@Composable
private fun DirectBubble(message: V1DirectMessage, nowMillis: Long, shown: V1DirectDeliveryText,
    onEdit: (() -> Unit)? = null, onDelete: (() -> Unit)? = null) {
    val urgent = !message.outgoing && message.text == V1DirectChatRules.assistanceLabel
    // Shown as failed only once MeshTrail has stopped trying again (D-264).
    val failed = message.outgoing && shown == V1DirectDeliveryText.FAILED
    val side = if (!message.outgoing) Alignment.Start else Alignment.End
    Box(Modifier.fillMaxWidth(), contentAlignment = if (!message.outgoing) Alignment.CenterStart else Alignment.CenterEnd) {
        V1BubbleMenu(message.messageId, onEdit, onDelete, Modifier.fillMaxWidth(0.85f).wrapContentWidth(side)) { press ->
            Surface(press, shape = RoundedCornerShape(12.dp), color = when {
                urgent -> MaterialTheme.colorScheme.errorContainer
                !message.outgoing -> MaterialTheme.colorScheme.surfaceVariant
                else -> MaterialTheme.colorScheme.primaryContainer
            }) {
                Column(Modifier.padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(message.text, style = MaterialTheme.typography.bodyLarge, fontWeight = if (urgent) FontWeight.Bold else null)
                    val meta = listOfNotNull(
                        V1ConversationRules.timeLabel(message.atMillis, nowMillis).takeIf { it.isNotEmpty() },
                        stringResource(shown.resource).takeIf { message.outgoing },
                    ).joinToString(" · ")
                    if (meta.isNotEmpty()) Text(meta, style = MaterialTheme.typography.bodySmall,
                        color = if (failed) MaterialTheme.colorScheme.error
                            else if (urgent) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        }
    }
}

/**
 * I-601, D-495: a long press on a sent message that can still be changed opens a menu with Edit and Delete; a screen
 * reader has both as actions of the message. [bubble] gets the modifier that takes the press. The menu closes by itself
 * when what may be done with the message changes, as when it goes out, or when another message ([id]) takes its place.
 */
@Composable
internal fun V1BubbleMenu(id: Any, onEdit: (() -> Unit)?, onDelete: (() -> Unit)?, modifier: Modifier = Modifier,
    bubble: @Composable (Modifier) -> Unit) {
    val any = onEdit != null || onDelete != null
    var open by remember(id, onEdit != null, onDelete != null) { mutableStateOf(false) }
    val haptics = LocalHapticFeedback.current
    val edit = stringResource(R.string.direct_edit)
    val delete = stringResource(R.string.direct_delete)
    val both = stringResource(R.string.direct_edit_or_delete)
    val press = if (!any) Modifier else Modifier
        .pointerInput(id, onEdit != null, onDelete != null) {
            detectTapGestures(onLongPress = {
                haptics.performHapticFeedback(HapticFeedbackType.LongPress)
                open = true
            })
        }
        .semantics(mergeDescendants = true) {
            onLongClick(if (onEdit == null) delete else if (onDelete == null) edit else both) { open = true; true }
            customActions = listOfNotNull(
                onEdit?.let { CustomAccessibilityAction(edit) { it(); true } },
                onDelete?.let { CustomAccessibilityAction(delete) { it(); true } })
        }
    Box(modifier) {
        bubble(press)
        DropdownMenu(expanded = open && any, onDismissRequest = { open = false }) {
            onEdit?.let { DropdownMenuItem(text = { Text(edit) }, onClick = { open = false; it() }) }
            onDelete?.let { DropdownMenuItem(text = { Text(delete) }, onClick = { open = false; it() }) }
        }
    }
}

/** A button under a message, spoken with the message it is about. */
@Composable
internal fun DirectBubbleButton(label: Int, spoken: Int, text: String, onClick: () -> Unit) {
    val description = stringResource(spoken, text)
    TextButton(onClick, Modifier.heightIn(min = 48.dp).semantics { contentDescription = description },
        contentPadding = PaddingValues(horizontal = 8.dp)) { Text(stringResource(label)) }
}

@Composable
internal fun DirectCard(title: String, content: @Composable () -> Unit) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text(title, style = MaterialTheme.typography.titleMedium)
            content()
        }
    }
}

internal const val V1_NOT_ANSWERING_TAG = "v1-not-answering"

/**
 * D-324 (I-394): since when [chat] is not answering, or null. It turns on by itself once the text has waited
 * [DIRECT_NOT_ANSWERING_MILLIS], with no other change needed on screen, and off as soon as the other device is heard.
 */
@Composable
internal fun rememberV1NotAnsweringSince(chat: V1DirectChatEntry, nowMillis: () -> Long): Long? {
    val waiting = chat.waitingSince
    val since by produceState(V1DirectChatRules.notAnsweringSince(chat, nowMillis()), waiting) {
        value = V1DirectChatRules.notAnsweringSince(chat, nowMillis())
        if (waiting != null && value == null) {
            delay((waiting + DIRECT_NOT_ANSWERING_MILLIS - nowMillis()).coerceAtLeast(0L))
            value = waiting
        }
    }
    return since
}
