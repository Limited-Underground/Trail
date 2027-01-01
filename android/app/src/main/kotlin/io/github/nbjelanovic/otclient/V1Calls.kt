package io.github.nbjelanovic.otclient

import android.content.Context
import android.content.SharedPreferences
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.isImeVisible
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonColors
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import kotlinx.coroutines.flow.MutableStateFlow

/** One message of a chat, as [V1Calls] reads it. */
internal class V1CallLine(
    /** The same for this message for as long as the phone keeps it. */
    val id: String,
    /** Who wrote it; null: this phone. */
    val from: String?,
    val name: String,
    val text: String,
    val atMillis: Long,
    /** Received: the person had it on screen. */
    val seen: Boolean = true,
    /** Sent: it is on its way, waits for its turn, or arrived. */
    val goes: Boolean = true,
)

/** A "Need assistance" that is still open on this phone. */
internal data class V1OpenCall(
    val id: String,
    /** This call and the same person's earlier ones: hiding it hides them all. */
    val ids: List<String>,
    val name: String,
    val atMillis: Long,
    /** This phone asked. */
    val own: Boolean,
    /** What this phone answered; null: nothing, or that answer never left. */
    val answer: String? = null,
    /** Words that came after it and may be about it: who (null: this phone) and what. They change nothing (D-557). */
    val words: Pair<String?, String>? = null,
    /** [words] are the caller's own "I'm OK". */
    val saysOk: Boolean = false,
) {
    /** This phone is on it, so the bar is no longer red here. */
    val calm: Boolean get() = answer == V1Calls.ON_MY_WAY || answer == V1Calls.HELP_COMES
}

/** What this phone hid and answered, and since when it keeps count. */
internal data class V1CallMarkState(
    val hidden: Set<String> = emptySet(),
    val answers: Map<String, String> = emptyMap(),
    val since: Long = 0L,
)

/**
 * I-635, D-557: which "Need assistance" of a chat are still open. Words never close or calm one: a message can wait for
 * hours while a call overtakes it, so an "I'm OK" written before an accident can arrive after the call. Until a reply
 * can name the call it answers, each phone hides it for itself. Only this phone's own answer counts at once, here.
 */
internal object V1Calls {
    val CALL = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)
    // Sent as they are, in every language, like the built-in quick messages: other phones know them by their words.
    const val ON_MY_WAY = "On my way"
    const val HELP_COMES = "Help is on the way"
    const val OK = "I'm OK"
    const val MISTAKE = "Sent by mistake. I'm OK."
    val ANSWERS = listOf(ON_MY_WAY, HELP_COMES, "I got your message", "Where are you?")
    private val fine = setOf(OK, MISTAKE)

    /** D-557: these go ahead of the other waiting texts, behind Need assistance. */
    fun prompt(text: String) = text in ANSWERS || text in fine
    fun ok(text: String) = text in fine
    /** What goes first: Need assistance, then [prompt], then the rest. */
    fun rank(text: String) = if (text == CALL) 0 else if (prompt(text)) 1 else 2

    /** [lines]: one chat, oldest first. This phone's own call first, then the red ones, the oldest first. */
    fun of(lines: List<V1CallLine>, marks: V1CallMarkState): List<V1OpenCall> {
        val calls = lines.withIndex().filter { (_, it) ->
            it.text == CALL && it.id !in marks.hidden &&
                // From before this version, and dealt with under its rules.
                !(it.atMillis < marks.since && it.seen)
        }.groupBy { it.value.from }.filter { (from, all) ->
            from != null || lines.drop(all.last().index + 1).none { it.from == null && it.goes && ok(it.text) }
        }
        val single = calls.size == 1
        return calls.map { (from, all) ->
            val call = all.last().value
            val later = lines.drop(all.last().index + 1)
            val answer = marks.answers[call.id]?.takeIf { a -> later.any { it.from == null && it.goes && it.text == a } }
            val okay = later.lastOrNull { from != null && it.from == from && ok(it.text) }
            // With two calls open nobody can tell which one somebody else's words are about.
            val said = okay ?: later.lastOrNull {
                if (it.from == null) from != null && it.text == answer else single && it.from != from && it.text in ANSWERS
            }
            V1OpenCall(call.id, all.map { it.value.id }, call.name, call.atMillis, from == null, answer,
                said?.let { (if (it.from == null) null else it.name) to it.text }, okay != null)
        }.sortedWith(compareBy({ !it.own }, { it.calm }, { it.atMillis }))
    }

    fun lines(chat: V1DirectChatEntry, name: String, seen: Map<String, Long>): List<V1CallLine> {
        val key = chat.key.key
        val read = seen[key] ?: 0L
        return chat.messages.map {
            if (it.outgoing) V1CallLine("$key|o|${it.messageId}|${it.atMillis}", null, "", it.text, it.atMillis, goes = !it.gaveUp)
            else V1CallLine("$key|i|${it.senderId}|${it.messageId}|${it.atMillis}", name, name, it.text, it.atMillis, it.atMillis <= read)
        }
    }

    /** The device numbers a sent text only once it takes it, so a sent one goes by its time. */
    fun lines(entry: V1GroupConversationEntry, messages: List<V1GroupChatMessage>, seen: Map<ULong, Long>): List<V1CallLine> {
        val key = entry.key.key
        val read = seen[entry.groupId] ?: 0L
        return messages.map {
            if (!it.incoming) V1CallLine("$key|o|${it.atMillis}", null, "", it.text, it.atMillis, goes = it.hold != V1GroupHold.STOPPED)
            else V1CallLine("$key|i|${it.senderTag}|${it.number}|${it.atMillis}", it.senderTag, entry.plainName(it.senderTag),
                it.text, it.atMillis, it.id <= read)
        }
    }
}

/** Kept on this phone, so a hidden or answered call stays so after an app restart. */
internal object V1CallMarks {
    private const val HIDDEN = "h "
    private const val ANSWER = "a "
    private const val SINCE = "since"
    private const val LIMIT = 300
    const val FILE = "v1-calls"
    val state = MutableStateFlow(V1CallMarkState())
    private var file: SharedPreferences? = null

    fun open(context: Context) {
        val prefs = context.applicationContext.getSharedPreferences(FILE, Context.MODE_PRIVATE)
        file = prefs
        val now = System.currentTimeMillis()
        // Never ahead of the phone's clock: one that was set back must not make new calls look old.
        val since = minOf(prefs.getLong(SINCE, now), now)
        if (since != prefs.getLong(SINCE, 0L)) prefs.edit().putLong(SINCE, since).apply()
        read(prefs)
    }

    fun hide(call: V1OpenCall) = write { call.ids.forEach { putBoolean(HIDDEN + it, true) } }
    fun answer(call: V1OpenCall, text: String) = write { putString(ANSWER + call.id, text) }

    private fun write(change: SharedPreferences.Editor.() -> Unit) {
        val prefs = file ?: return
        prefs.edit().also { editor ->
            val marks = prefs.all.keys.filter { it != SINCE }
            // The oldest go; each id ends with its message's time.
            if (marks.size >= LIMIT) marks.sortedBy { it.substringAfterLast('|').toLongOrNull() ?: 0L }.take(LIMIT / 3).forEach(editor::remove)
            editor.change()
        }.apply()
        read(prefs)
    }

    private fun read(prefs: SharedPreferences) {
        val all = prefs.all
        state.value = V1CallMarkState(
            all.keys.filter { it.startsWith(HIDDEN) }.mapTo(HashSet()) { it.removePrefix(HIDDEN) },
            all.filterKeys { it.startsWith(ANSWER) }.entries.associate { it.key.removePrefix(ANSWER) to it.value.toString() },
            minOf(prefs.getLong(SINCE, 0L), System.currentTimeMillis()))
    }
}

@Composable
internal fun rememberV1CallMarks(): V1CallMarkState {
    val context = LocalContext.current
    remember(context) { V1CallMarks.open(context) }
    val marks by V1CallMarks.state.collectAsState()
    return marks
}

internal const val V1_CALL_BAR_TAG = "call-bar"

/** A phone lying on its side. */
private val LOW_WINDOW = 480.dp

@Composable
private fun windowHeight() = with(LocalDensity.current) { LocalWindowInfo.current.containerSize.height.toDp() }

/** The open calls of one chat, on top of it until each is answered or hidden. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun V1CallBars(
    calls: List<V1OpenCall>,
    /** The chat takes messages now. */
    canSend: Boolean,
    /** The chat is only for reading, so a call can only be hidden. */
    readOnly: Boolean = false,
    nowMillis: Long,
    onSend: (String) -> Boolean,
    /** The keyboard is open: one line each, so what is being written and the last messages stay in view. */
    slim: Boolean = WindowInsets.isImeVisible,
) {
    if (calls.isEmpty()) return
    var open by rememberAcrossRotation { "" }
    var all by rememberAcrossRotation { false }
    val focus = LocalFocusManager.current
    val others = calls.filter { !it.own }
    // What is left of the page stays usable; the bars scroll.
    val most = windowHeight().let { if (it < LOW_WINDOW) it / 3 else it / 2 }
    Column(Modifier.fillMaxWidth().testTag(V1_CALL_BAR_TAG).heightIn(max = most).verticalScroll(rememberScrollState())
        .padding(horizontal = 8.dp, vertical = 2.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        calls.firstOrNull { it.own }?.let { OwnCall(it, canSend, nowMillis, slim, onSend) }
        val many = others.size >= if (slim) 2 else 3
        if (many) {
            val title = pluralStringResource(R.plurals.call_people, others.size, others.size)
            val first = V1ConversationRules.timeLabel(others.minOf { it.atMillis }, nowMillis)
            CallBar(title, if (slim) "" else stringResource(R.string.call_names_first, others.joinToString { it.name }, first),
                calm = others.all { it.calm }, slim = slim, end = { ink ->
                CallOutlined(stringResource(if (all && !slim) R.string.call_show_fewer else R.string.call_show_all), ink) {
                    if (slim) { focus.clearFocus(); all = true } else all = !all
                }
            })
        }
        if (!many || all && !slim) others.forEach { call ->
            OtherCall(call, canSend, readOnly, nowMillis, slim, expanded = open == call.id && !slim,
                onToggle = { if (slim) focus.clearFocus(); open = if (open == call.id && !slim) "" else call.id },
                onAnswer = { text -> if (onSend(text)) { V1CallMarks.answer(call, text); open = "" } },
                onHide = { V1CallMarks.hide(call); open = "" })
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun OtherCall(call: V1OpenCall, canSend: Boolean, readOnly: Boolean, nowMillis: Long, slim: Boolean, expanded: Boolean,
    onToggle: () -> Unit, onAnswer: (String) -> Unit, onHide: () -> Unit) {
    val time = V1ConversationRules.timeLabel(call.atMillis, nowMillis)
    val words = call.words?.let { (who, text) -> (who ?: stringResource(R.string.call_you)) + ": " + text }
    val title = when {
        !call.calm -> stringResource(R.string.call_needs, call.name)
        call.answer == V1Calls.ON_MY_WAY -> stringResource(R.string.call_you_go)
        else -> stringResource(R.string.call_you_help)
    }
    val sub = listOfNotNull(if (call.calm) stringResource(R.string.call_asked, call.name, time) else time.takeIf { it.isNotEmpty() },
        words.takeIf { !call.calm || call.saysOk }).joinToString(" · ")
    val hideFirst = call.calm || call.saysOk || readOnly
    CallBar(title, if (slim) "" else sub, call.calm, slim, onToggle.takeIf { !readOnly }, end = { ink ->
        when {
            expanded -> Unit
            hideFirst -> if (!slim) CallPlain(stringResource(R.string.call_hide), ink, onHide)
            slim -> CallOutlined(stringResource(R.string.call_answer), ink, onClick = onToggle)
            // The whole bar is the button.
            else -> Text(stringResource(R.string.call_answer), style = MaterialTheme.typography.labelLarge)
        }
    }) { ink ->
        if (expanded) {
            Spacer(Modifier.height(8.dp))
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                V1Calls.ANSWERS.forEachIndexed { i, text ->
                    if (i == 0) Button({ onAnswer(text) }, Modifier.heightIn(min = 48.dp), enabled = canSend,
                        colors = callButton(call.calm), contentPadding = PaddingValues(horizontal = 10.dp)) { Text(text) }
                    else CallOutlined(text, ink, canSend) { onAnswer(text) }
                }
            }
            CallPlain(stringResource(R.string.call_hide_here), ink, onHide)
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun OwnCall(call: V1OpenCall, canSend: Boolean, nowMillis: Long, slim: Boolean, onSend: (String) -> Boolean) {
    val time = V1ConversationRules.timeLabel(call.atMillis, nowMillis)
    val said = call.words?.let { (who, text) -> "$who: $text" } ?: stringResource(R.string.call_no_answer)
    CallBar(stringResource(R.string.call_you_asked), if (slim) "" else listOf(time, said).filter { it.isNotEmpty() }.joinToString(" · "),
        calm = false, slim = slim, end = { ink ->
            if (slim) CallOutlined(stringResource(R.string.call_ok_now), ink, canSend) { onSend(V1Calls.OK) }
        }) { ink ->
        if (!slim) FlowRow(Modifier.padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Button({ onSend(V1Calls.OK) }, Modifier.heightIn(min = 48.dp), enabled = canSend, colors = callButton(false)) {
                Text(stringResource(R.string.call_ok_now))
            }
            CallOutlined(stringResource(R.string.call_mistake), ink, canSend) { onSend(V1Calls.MISTAKE) }
        }
    }
}

@Composable
private fun CallBar(title: String, sub: String, calm: Boolean, slim: Boolean, onClick: (() -> Unit)? = null,
    end: @Composable (Color) -> Unit = {}, more: @Composable (Color) -> Unit = {}) {
    val ink = if (calm) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onErrorContainer
    val answer = stringResource(R.string.call_answer)
    Surface(color = if (calm) MaterialTheme.colorScheme.surfaceContainerHighest else MaterialTheme.colorScheme.errorContainer,
        contentColor = ink, shape = RoundedCornerShape(12.dp), modifier = Modifier.fillMaxWidth(),
        border = if (calm) BorderStroke(1.dp, MaterialTheme.colorScheme.primary) else null) {
        Column(Modifier.then(if (onClick == null) Modifier else Modifier.clickable(onClickLabel = answer, role = Role.Button, onClick = onClick))
            .padding(horizontal = 12.dp, vertical = if (slim) 0.dp else 8.dp)) {
            Row(Modifier.heightIn(min = if (slim) 48.dp else 40.dp), verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Column(Modifier.weight(1f).semantics { if (!calm) liveRegion = LiveRegionMode.Assertive }) {
                    Text(title, style = MaterialTheme.typography.titleMedium)
                    if (sub.isNotEmpty()) Text(sub, style = MaterialTheme.typography.bodySmall)
                }
                end(ink)
            }
            more(ink)
        }
    }
}

@Composable
private fun CallOutlined(text: String, ink: Color, enabled: Boolean = true, onClick: () -> Unit) =
    OutlinedButton(onClick, Modifier.heightIn(min = 48.dp), enabled = enabled, border = BorderStroke(1.dp, ink),
        colors = ButtonDefaults.outlinedButtonColors(contentColor = ink, disabledContentColor = ink.copy(alpha = 0.6f)),
        contentPadding = PaddingValues(horizontal = 12.dp)) { Text(text) }

@Composable
private fun CallPlain(text: String, ink: Color, onClick: () -> Unit) =
    TextButton(onClick, Modifier.heightIn(min = 48.dp), colors = ButtonDefaults.textButtonColors(contentColor = ink),
        contentPadding = PaddingValues(0.dp)) { Text(text) }

@Composable
private fun callButton(calm: Boolean): ButtonColors = if (calm) ButtonDefaults.buttonColors() else ButtonDefaults.buttonColors(
    containerColor = MaterialTheme.colorScheme.onErrorContainer, contentColor = MaterialTheme.colorScheme.errorContainer,
    disabledContainerColor = MaterialTheme.colorScheme.onErrorContainer.copy(alpha = 0.6f),
    disabledContentColor = MaterialTheme.colorScheme.errorContainer)

/** A call in another chat than the one on screen. */
internal class V1CallElsewhere(val chat: V1ConversationKey, val place: String?, val name: String, val atMillis: Long)

/** On every other page, until each call is answered or hidden in its chat. */
@Composable
internal fun V1CallStrip(calls: List<V1CallElsewhere>, nowMillis: Long, onOpen: (V1ConversationKey) -> Unit) {
    val first = calls.minByOrNull { it.atMillis } ?: return
    val title = if (calls.size == 1) stringResource(R.string.call_needs, first.name)
        else pluralStringResource(R.plurals.call_people, calls.size, calls.size)
    val sub = if (calls.size == 1) listOfNotNull(first.place, V1ConversationRules.timeLabel(first.atMillis, nowMillis)
        .takeIf { it.isNotEmpty() }).joinToString(" · ") else calls.joinToString { it.name }
    Surface(color = MaterialTheme.colorScheme.errorContainer, contentColor = MaterialTheme.colorScheme.onErrorContainer,
        modifier = Modifier.fillMaxWidth()) {
        Row(Modifier.padding(horizontal = 16.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Icon(V1ChatIcons.Warning, contentDescription = null)
            Column(Modifier.weight(1f).semantics { liveRegion = LiveRegionMode.Assertive }) {
                // One line in a low window, so it leaves room for the page; the chat shows who and when.
                val low = windowHeight() < LOW_WINDOW
                Text(title, style = MaterialTheme.typography.titleMedium, maxLines = if (low) 1 else 2, overflow = TextOverflow.Ellipsis)
                if (sub.isNotEmpty() && !low) Text(sub, style = MaterialTheme.typography.bodySmall, maxLines = 2,
                    overflow = TextOverflow.Ellipsis)
            }
            Button({ onOpen(first.chat) }, Modifier.heightIn(min = 48.dp), colors = callButton(false)) {
                Text(stringResource(R.string.call_open))
            }
        }
    }
}

/** The red calls of all chats except the one on screen. */
@Composable
internal fun rememberV1CallsElsewhere(groupChat: V1GroupChatState, groups: V1BoardGroupState, directChat: V1DirectChatState,
    groupSeen: Map<ULong, Long>, directSeen: Map<String, Long>): List<V1CallElsewhere> {
    val marks = rememberV1CallMarks()
    val onScreen by V1ConversationOnScreen.key.collectAsState()
    val entries = rememberV1GroupEntries(groups, groupChat)
    val revision by V1ContactsRevision.value.collectAsState()
    val prefs = rememberV1ContactPrefs()
    val book = rememberV1ContactBook()
    val private = stringResource(R.string.call_private)
    return remember(groupChat, entries, directChat, groupSeen, directSeen, marks, onScreen, revision, private) {
        fun red(calls: List<V1OpenCall>, chat: V1ConversationKey, place: String) =
            if (chat.key == onScreen) emptyList() else calls.filter { !it.own && !it.calm }
                .map { V1CallElsewhere(chat, place, it.name, it.atMillis) }
        val contacts = if (directChat.chats.isEmpty()) emptyList() else book.contacts()
        (entries.flatMap { red(V1Calls.of(V1Calls.lines(it, groupChat.conversation(it.groupId), groupSeen), marks), it.key, it.name) } +
            directChat.chats.flatMap {
                val name = V1ContactNames.chatName(it, contacts, prefs) ?: it.name
                red(V1Calls.of(V1Calls.lines(it, name, directSeen), marks), it.key, private)
            }).sortedBy { it.atMillis }
    }
}
