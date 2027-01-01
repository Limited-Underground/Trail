package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

/** What the group's pages need of its chat; null where the device can't send group messages. */
internal class V1ReadyMessages(val of: (ULong) -> V1GroupChatState, val nowMillis: () -> Long, val onSend: (ULong, String) -> Boolean)

/** An open check as this phone's messages tell it. */
internal data class V1ReadyState(
    val askedAtMillis: Long,
    /** Who answered, by sender tag, and when this phone got it. */
    val answers: Map<String, Long>,
)

/**
 * I-640: a Ready check goes by its words, as ordinary group messages, so phones and devices with older software take
 * part too. They can't say who got the question, so nobody is named as reached or not reached, only as answered or not.
 */
internal object V1ReadyCheck {
    // Sent as they are, in every language: other phones know them by their words.
    const val ASK = "Ready to go?"
    const val READY = "I'm ready"
    fun finished(ready: Int, all: Int) = "Ready check finished: $ready of $all ready"
    private val end = Regex("Ready check finished: \\d+ of \\d+ ready")

    /** A check nobody finished doesn't stay open for the next day's. */
    const val OPEN_MS = 12 * 60 * 60_000L
    /** Asked again this soon, it is still the same check, and whose answer surely arrived isn't asked twice. */
    const val AGAIN_MS = 60 * 60_000L
    const val LATE_MS = 15 * 60_000L

    private fun V1GroupChatMessage.goes() = incoming || hold != V1GroupHold.STOPPED

    /** The administrator's view of their own check; null: none is open. */
    fun own(messages: List<V1GroupChatMessage>, nowMillis: Long): V1ReadyState? {
        val mine = messages.drop(messages.indexOfLast { !it.incoming && it.goes() && end.matches(it.text) } + 1)
        val asks = mine.filter { !it.incoming && it.goes() && it.text == ASK }
        val last = asks.lastOrNull()?.takeIf { nowMillis - it.atMillis < OPEN_MS } ?: return null
        var first = last
        for (ask in asks.asReversed()) if (first.atMillis - ask.atMillis < OPEN_MS) first = ask else break
        return V1ReadyState(first.atMillis, mine.drop(mine.indexOf(first) + 1).filter { it.incoming && it.text == READY }
            .groupBy { it.senderTag }.mapValues { (_, all) -> all.first().atMillis })
    }

    /** The question this phone still has to answer; only the administrator's counts. */
    fun asked(messages: List<V1GroupChatMessage>, administrator: (String) -> Boolean, nowMillis: Long): V1GroupChatMessage? {
        val index = messages.indexOfLast { it.incoming && it.text == ASK && administrator(it.senderTag) }
        val ask = messages.getOrNull(index)?.takeIf { nowMillis - it.atMillis < OPEN_MS } ?: return null
        fun ends(it: V1GroupChatMessage) = it.incoming && it.senderTag == ask.senderTag && end.matches(it.text)
        fun answers(it: V1GroupChatMessage) = !it.incoming && it.text == READY
        // An answer on its way is enough here; one that may not have left brings the question back.
        if (messages.drop(index + 1).any { ends(it) || answers(it) && it.goes() && it.hold != V1GroupHold.UNCONFIRMED }) return null
        // Asked again: perhaps because this answer never arrived, so only one that surely did counts.
        val before = messages.take(index)
        if (before.drop(before.indexOfLast(::ends) + 1).any {
            answers(it) && ask.atMillis - it.atMillis < AGAIN_MS && arrived(it) }) return null
        return ask
    }

    /** The counts don't say which member has a text, so it is sure only once every member's device does. */
    private fun arrived(it: V1GroupChatMessage) = it.hold == null &&
        it.delivery?.let { d -> d.total > 0 && d.delivered >= d.total && d.noPair == 0 } == true
}

/** On top of a member's chat until it is answered. */
@Composable
internal fun V1ReadyQuestion(ask: V1GroupChatMessage, name: String, enabled: Boolean, nowMillis: Long, onReady: () -> Unit) =
    Card(Modifier.fillMaxWidth().padding(8.dp), colors = CardDefaults.cardColors(
        containerColor = MaterialTheme.colorScheme.secondaryContainer, contentColor = MaterialTheme.colorScheme.onSecondaryContainer)) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(stringResource(R.string.ready_go), style = MaterialTheme.typography.titleMedium)
            Text(stringResource(R.string.ready_asks, name) + " · " + V1ConversationRules.timeLabel(ask.atMillis, nowMillis),
                style = MaterialTheme.typography.bodyMedium)
            Button(onReady, Modifier.heightIn(min = 48.dp), enabled = enabled) { Text(stringResource(R.string.ready_im)) }
        }
    }

/** Group settings: starts a check, or opens the one that is still running. */
@Composable
internal fun V1ReadyCard(group: V1BoardGroupSummary, ready: V1ReadyMessages, onOpen: () -> Unit) {
    val chat = ready.of(group.groupId)
    val now = ready.nowMillis()
    val open = V1ReadyCheck.own(chat.conversation(group.groupId), now)
    V1SettingsCard(stringResource(R.string.ready_title)) {
        Text(if (open == null) stringResource(R.string.ready_help) else readySummary(group, open, now))
        OutlinedButton(onClick = { if (open != null || ready.onSend(group.groupId, V1ReadyCheck.ASK)) onOpen() },
            enabled = open != null || others(group).isNotEmpty() && chat.queue(group.groupId).allows(V1ReadyCheck.ASK),
            modifier = Modifier.fillMaxWidth()) { Text(stringResource(if (open == null) R.string.ready_start else R.string.call_open)) }
    }
}

private fun others(group: V1BoardGroupSummary) = group.members.filter { !it.administrator }

private fun readyCount(group: V1BoardGroupSummary, open: V1ReadyState) = others(group).count { it.senderTag in open.answers }

@Composable
private fun readySummary(group: V1BoardGroupSummary, open: V1ReadyState, now: Long): String {
    val ago = now - open.askedAtMillis
    val minutes = (ago / 60_000L).toInt()
    return stringResource(R.string.ready_count, readyCount(group, open), others(group).size) + " · " +
        stringResource(R.string.ready_asked, V1ConversationRules.timeLabel(open.askedAtMillis, now)) +
        if (ago >= V1ReadyCheck.LATE_MS) ", " + pluralStringResource(R.plurals.ready_ago, minutes, minutes) else ""
}

/** The administrator's page: who answered and who hasn't, those who haven't first. */
@Composable
internal fun V1ReadyPage(group: V1BoardGroupSummary, ready: V1ReadyMessages, onClose: () -> Unit) {
    val chat = ready.of(group.groupId)
    val now = ready.nowMillis()
    val open = V1ReadyCheck.own(chat.conversation(group.groupId), now)
    if (open == null) {
        Text(stringResource(R.string.ready_help))
        return
    }
    val people = others(group).sortedBy { it.senderTag in open.answers }
    val allows = chat.queue(group.groupId).allows(V1ReadyCheck.ASK)
    Text(readySummary(group, open, now))
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp)) {
            people.forEach { member ->
                val at = open.answers[member.senderTag]
                Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).semantics(mergeDescendants = true) {},
                    horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
                    Icon(if (at == null) V1ChatIcons.Waiting else V1ChatIcons.Check, null, tint = MaterialTheme.colorScheme.primary)
                    Column {
                        Text(V1GroupChatRules.senderName(member.senderTag, group, true), style = MaterialTheme.typography.titleMedium)
                        Text(if (at == null) stringResource(R.string.call_no_answer)
                            else stringResource(R.string.ready_at, V1ConversationRules.timeLabel(at, now)),
                            style = MaterialTheme.typography.bodySmall)
                    }
                }
            }
        }
    }
    V1GroupChatRules.notice(chat, group.groupId, false)?.let {
        Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
    }
    Button({ ready.onSend(group.groupId, V1ReadyCheck.ASK) }, Modifier.fillMaxWidth().heightIn(min = 48.dp),
        enabled = allows && people.any { it.senderTag !in open.answers }) { Text(stringResource(R.string.ready_again)) }
    OutlinedButton({
        if (ready.onSend(group.groupId, V1ReadyCheck.finished(readyCount(group, open), people.size))) onClose()
    }, Modifier.fillMaxWidth().heightIn(min = 48.dp), enabled = allows) { Text(stringResource(R.string.ready_finish)) }
}
