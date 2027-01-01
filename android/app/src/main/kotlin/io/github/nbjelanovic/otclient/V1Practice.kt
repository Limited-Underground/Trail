package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.isImeVisible
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import kotlinx.coroutines.flow.MutableStateFlow

/** What works with today's device software. An own urgent text and a reply join once the device carries them. */
internal enum class V1PracticeStep { SEND, OK, ANSWER, DONE }

/**
 * I-640: a made-up chat with a made-up person. It lives in memory only and holds nothing that can send: every button
 * in it ends here, so nothing can reach the device or the chats.
 */
internal data class V1Practice(
    val step: V1PracticeStep = V1PracticeStep.SEND,
    val messages: List<V1DirectMessage> = emptyList(),
    val marks: V1CallMarkState = V1CallMarkState(),
) {
    private fun add(out: Boolean, text: String, at: Long) = (messages.size + 1).toUInt().let { id ->
        copy(messages = messages + V1DirectMessage(id, out, text, if (out) CompanionDirectDelivery.COLLECTED else null,
            maxOf(at, messages.lastOrNull()?.atMillis ?: 0L), senderId = if (out) 0u else id))
    }

    /** [hi]: what the made-up person answers to the first text. */
    fun send(text: String, hi: String, now: Long): V1Practice = add(true, text, now).let {
        when {
            step == V1PracticeStep.SEND -> it.add(false, hi, now).add(true, V1Calls.CALL, now)
                .add(false, V1Calls.ON_MY_WAY, now).copy(step = V1PracticeStep.OK)
            step == V1PracticeStep.OK && V1Calls.ok(text) -> it.add(false, V1Calls.CALL, now).copy(step = V1PracticeStep.ANSWER)
            else -> it
        }
    }

    fun answered(call: V1OpenCall, text: String) = copy(step = V1PracticeStep.DONE, marks = marks.copy(answers = marks.answers + (call.id to text)))
    fun hidden(call: V1OpenCall) = copy(step = V1PracticeStep.DONE, marks = marks.copy(hidden = marks.hidden + call.ids))

    val chat get() = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 1uL, NOBODY), messages)

    private companion object {
        /** No device has these numbers. */
        val NOBODY = CompanionDirectBinding(ByteArray(32) { 1 }, ByteArray(32) { 2 })
    }
}

/** The private chat's screen shows the practice: its marks stay in memory, and what leads out of it is off. */
internal class V1PracticeChat(val marks: V1CallMarkState, val onAnswer: (V1OpenCall, String) -> Unit, val onHide: (V1OpenCall) -> Unit)

/** Starts the practice from the end of the setup; null where there is none. */
internal val LocalV1StartPractice = staticCompositionLocalOf<(() -> Unit)?> { null }

@Composable
internal fun V1PracticeScreen(practice: V1Practice, onChange: (V1Practice) -> Unit, onClose: () -> Unit,
    nowMillis: () -> Long = System::currentTimeMillis) {
    val context = LocalContext.current
    androidx.activity.compose.BackHandler(onBack = onClose)
    val hello = stringResource(R.string.practice_hello)
    val hi = stringResource(R.string.practice_hi)
    var draft by rememberAcrossRotation { if (practice.step == V1PracticeStep.SEND) hello else "" }
    // What the practice showed needs no hint later.
    LaunchedEffect(practice.step) {
        if (practice.step == V1PracticeStep.DONE) { V1Tips.open(context); V1Tips.done(V1Tip.ANSWER); V1Tips.done(V1Tip.OK) }
    }
    Column(Modifier.fillMaxSize()) {
        PracticeBand(practice.step, onClose)
        Box(Modifier.weight(1f)) {
            val chat = practice.chat
            V1DirectConversationScreen(chat, V1DirectChatState(available = true, chats = listOf(chat)), onAction = { action ->
                if (action is V1DirectAction.Send) onChange(practice.send(action.text, hi, nowMillis()))
                true
            }, onBack = onClose, nowMillis = nowMillis, choices = V1QuickMessages.builtIn, draft = draft, onDraftChange = { draft = it },
                personName = stringResource(R.string.practice_person), templatesReadable = false, practice = V1PracticeChat(practice.marks,
                    // The answer is also a message of the chat, as in a real one.
                    onAnswer = { call, text -> onChange(practice.send(text, hi, nowMillis()).answered(call, text)) },
                    onHide = { call -> onChange(practice.hidden(call)) }))
        }
    }
}

@Composable
private fun PracticeBand(step: V1PracticeStep, onClose: () -> Unit) = Surface(color = MaterialTheme.colorScheme.secondaryContainer,
    contentColor = MaterialTheme.colorScheme.onSecondaryContainer, border = BorderStroke(2.dp, MaterialTheme.colorScheme.primary),
    modifier = Modifier.fillMaxWidth()) {
    val done = step == V1PracticeStep.DONE
    Column(Modifier.heightIn(max = v1WindowHeight() / 3).verticalScroll(rememberScrollState())
        .padding(start = 16.dp, end = 8.dp, top = 4.dp, bottom = 12.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(if (done) stringResource(R.string.practice_done_title)
                else stringResource(R.string.practice_step, step.ordinal + 1, V1PracticeStep.entries.size - 1),
                Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
            TextButton(onClose, Modifier.heightIn(min = 48.dp)) {
                Text(stringResource(if (done) R.string.practice_close else R.string.practice_skip))
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            if (done) Icon(V1ChatIcons.Check, null)
            Text(stringResource(when (step) {
                V1PracticeStep.SEND -> R.string.practice_send
                V1PracticeStep.OK -> R.string.practice_ok
                V1PracticeStep.ANSWER -> R.string.practice_answer
                V1PracticeStep.DONE -> R.string.practice_done
            }), Modifier.padding(end = 8.dp).semantics { liveRegion = LiveRegionMode.Polite }, style = MaterialTheme.typography.bodyLarge)
        }
    }
}

/** Once after the update that brought the practice; a new phone is offered it at the end of the setup instead. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun V1PracticeOffer(onStart: () -> Unit, onNo: () -> Unit) = Card(Modifier.fillMaxWidth(),
    colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.secondaryContainer,
        contentColor = MaterialTheme.colorScheme.onSecondaryContainer)) {
    Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(stringResource(R.string.practice_offer_title), style = MaterialTheme.typography.titleMedium)
        Text(stringResource(R.string.practice_offer), style = MaterialTheme.typography.bodyMedium)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onStart, Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.practice_start)) }
            TextButton(onNo, Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.practice_no)) }
        }
    }
}

/** Whether the offer is still to be shown. Decided at the first start with this version, then kept. */
internal fun v1PracticeOffered(preferences: AppDisplayPreferences, kind: V1LaunchKind?): Boolean {
    preferences.practiceOffer()?.let { return it == "open" }
    if (kind == null) return false
    val open = kind is V1LaunchKind.Updated
    preferences.setPracticeOffer(if (open) "open" else "closed")
    return open
}

/** Hints about what the app has today; the others come with what they are about. */
internal enum class V1Tip(val key: String) { ANSWER("answer"), OK("ok"), EDIT("edit"), HOLD("hold"), TWICE("twice") }

/** The hints that are done with: read, or the thing itself was done. */
internal object V1Tips {
    val seen = MutableStateFlow<Set<String>>(emptySet())
    private var preferences: AppDisplayPreferences? = null

    fun open(context: Context) {
        val opened = AppDisplayPreferences(context.applicationContext)
        preferences = opened
        seen.value = opened.tipsDone()
    }

    fun done(tip: V1Tip) {
        if (tip.key in seen.value) return
        seen.value = seen.value + tip.key
        preferences?.setTipsDone(seen.value)
    }

    /** One at a time, and while a call is open only the one about it. */
    fun next(calls: List<V1OpenCall>, seen: Set<String>, way: V1UrgentWay): V1Tip? = when {
        calls.any { !it.own && !it.calm && it.answer == null } -> V1Tip.ANSWER
        calls.any { it.own } -> V1Tip.OK
        calls.isEmpty() -> (if (way == V1UrgentWay.HOLD) V1Tip.HOLD else V1Tip.TWICE).takeIf { it.key !in seen } ?: V1Tip.EDIT
        else -> null
    }?.takeIf { it.key !in seen }
}

/** Above the message box; not while the keyboard or large text takes the room. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun V1TipLine(calls: List<V1OpenCall>) {
    val context = LocalContext.current
    val store = remember(context) { V1Tips.also { it.open(context) } }
    val seen by store.seen.collectAsState()
    val tip = V1Tips.next(calls, seen, v1UrgentWay()) ?: return
    if (WindowInsets.isImeVisible || v1WindowHeight() / LocalDensity.current.fontScale < 400.dp) return
    V1TipBubble(stringResource(when (tip) {
        V1Tip.ANSWER -> R.string.tip_answer
        V1Tip.OK -> R.string.tip_ok
        V1Tip.EDIT -> R.string.tip_edit
        V1Tip.HOLD -> R.string.urgent_hold_hint
        V1Tip.TWICE -> R.string.urgent_twice_hint
    })) { store.done(tip) }
}

/** With [onGotIt] a hint that stays until then; without, a word about what is happening now. */
@Composable
internal fun V1TipBubble(text: String, onGotIt: (() -> Unit)? = null) =
    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 4.dp), horizontalArrangement = Arrangement.End) {
        Surface(shape = RoundedCornerShape(12.dp), color = MaterialTheme.colorScheme.surfaceContainerHighest,
            contentColor = MaterialTheme.colorScheme.onSurface) {
            Row(Modifier.padding(start = 12.dp, end = if (onGotIt == null) 12.dp else 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(text, Modifier.weight(1f, fill = false).padding(vertical = 8.dp)
                    .semantics { if (onGotIt == null) liveRegion = LiveRegionMode.Polite }, style = MaterialTheme.typography.bodyMedium)
                if (onGotIt != null) TextButton(onGotIt, Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.tip_got_it)) }
            }
        }
    }
