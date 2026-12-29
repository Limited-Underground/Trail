package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.heightIn
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus

internal const val V1_SEND_PAUSE_TAG = "v1-send-pause"

/**
 * D-276: the sender-side pause of the paired-device chat (private and group chats have a queue: [V1DirectQueue], [V1GroupQueue]). After the last [THRESHOLD] finished messages to one person or group went
 * unanswered, with nothing heard from them since, the app stops adding messages to that chat. Any
 * acknowledgement or any message heard from them lifts it, also a late one for an older message (each
 * model then clears the unanswered mark on the messages sent before it); Try again sends the oldest
 * unanswered message once (D-309), so held messages keep their order; quick statuses (Need assistance
 * and the other three) are never paused. The
 * pause is read from the chat's own history, so it lasts exactly as long as that history does.
 * Research and reasons: Portfolio/requirements/MESHTRAIL-SEND-PAUSE.md.
 */
internal object V1SendPause {
    const val THRESHOLD = 2
    const val NOTICE = "Messages aren't getting through. Sending is paused."
    const val NOTICE_DETAIL = "Need assistance and the other quick statuses still send."
    const val TRYING = "Trying again…"
    const val TRY_AGAIN = "Try again"

    /** One entry of a chat's history, as the pause sees it. */
    enum class Outcome {
        /** The other side acknowledged a sent message. */
        ACKNOWLEDGED,
        /** Something arrived from the other side. */
        HEARD,
        /** A sent message went out and no acknowledgement came. */
        UNANSWERED,
        /** Still on its way, or never went on air (refused before sending): says nothing either way. */
        OPEN,
    }

    /** [newestFirst]: the chat's history from the newest entry back. */
    fun paused(newestFirst: Sequence<Outcome>): Boolean {
        var unanswered = 0
        for (outcome in newestFirst) when (outcome) {
            Outcome.ACKNOWLEDGED, Outcome.HEARD -> return false
            Outcome.UNANSWERED -> if (++unanswered >= THRESHOLD) return true
            Outcome.OPEN -> Unit
        }
        return false
    }

    /**
     * Quick statuses (Need assistance and the other three) are tiny safety signals and never held back.
     * In groups and chats outside a group they go as text with their label.
     */
    fun alwaysSent(text: String) = CompanionQuickStatus.entries.any { text == V1QuickStatusComposer.label(it) }
}

/** What a chat shows about the pause. [retryText] is what Try again sends. */
data class V1SendPauseState(
    val paused: Boolean = false,
    /** A Try again message is on its way. */
    val trying: Boolean = false,
    val retryText: String? = null,
) {
    /** Whether the chat may send [text] now (the composer and quick messages). */
    fun allows(text: String) = !paused || V1SendPause.alwaysSent(text)
    override fun toString() = "V1SendPauseState(paused=$paused, trying=$trying)"
}

/** D-276: the chat's status line while sending is paused, with Try again. */
@Composable
internal fun V1SendPauseNotice(pause: V1SendPauseState, enabled: Boolean, onTryAgain: (String) -> Unit) {
    if (!pause.paused) return
    Column(Modifier.testTag(V1_SEND_PAUSE_TAG), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(V1SendPause.NOTICE, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        Text(V1SendPause.NOTICE_DETAIL, style = MaterialTheme.typography.bodySmall)
        val retry = pause.retryText
        if (pause.trying) Text(V1SendPause.TRYING, style = MaterialTheme.typography.bodySmall)
        else if (retry != null) OutlinedButton(onClick = { onTryAgain(retry) }, enabled = enabled,
            modifier = Modifier.heightIn(min = 48.dp)) { Text(V1SendPause.TRY_AGAIN) }
    }
}
