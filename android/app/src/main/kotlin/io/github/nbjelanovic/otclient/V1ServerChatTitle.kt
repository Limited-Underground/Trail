package io.github.nbjelanovic.otclient

import android.content.Context
import android.text.TextPaint
import android.util.TypedValue
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.text
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.Constraints
import java.text.BreakIterator

/**
 * D-426: the chat with a group's server is called "<group name> · Server" everywhere, so that it is not taken for the
 * group's own chat. When there is no room, the group's name is shortened and the word stays.
 */
internal object V1ServerChatTitleRules {
    /** The longest title that [fits]; the shortest one when none does. */
    fun fitted(name: String, titled: (String) -> String, fits: (String) -> Boolean): String {
        titled(name).let { if (fits(it)) return it }
        // Whole characters only, so that no letter or emoji is cut in two.
        val ends = BreakIterator.getCharacterInstance().run { setText(name); generateSequence { next().takeIf { it != BreakIterator.DONE } }.toList() }
        return ends.dropLast(1).asReversed().asSequence().map { titled(name.substring(0, it).trimEnd() + "…") }
            .firstOrNull(fits) ?: titled("…")
    }

    /** A notification's title is one line that Android cuts at its end, so the name is shortened before. */
    fun notification(context: Context, name: String): String {
        val metrics = context.resources.displayMetrics
        val paint = TextPaint().apply { textSize = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, TITLE_SP, metrics) }
        val room = metrics.widthPixels - TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, BESIDE_TITLE_DP, metrics)
        return fitted(name, { context.getString(R.string.server_chat_title, it) }) { paint.measureText(it) <= room }
    }

    private const val TITLE_SP = 16f
    /** The icon, the time and the margins beside a notification's title. */
    private const val BESIDE_TITLE_DP = 160f
}

/** One line; up to three with larger text, so that more of the name can be read. TalkBack says the whole name. */
@Composable
internal fun V1ServerChatTitle(name: String, style: TextStyle, modifier: Modifier = Modifier) {
    val pattern = stringResource(R.string.server_chat_title, NAME)
    val lines = if (LocalDensity.current.fontScale > 1f) 3 else 1
    val measurer = rememberTextMeasurer()
    BoxWithConstraints(modifier.clearAndSetSemantics { text = AnnotatedString(pattern.replace(NAME, name)) }) {
        val room = Constraints(maxWidth = constraints.maxWidth)
        val shown = remember(name, pattern, style, lines, room, measurer) {
            V1ServerChatTitleRules.fitted(name, { pattern.replace(NAME, it) }) {
                !measurer.measure(it, style, maxLines = lines, constraints = room).hasVisualOverflow
            }
        }
        Text(shown, style = style)
    }
}

/** Stands for the name while the title is measured; a group's name has no control characters. */
private const val NAME = "\u0000"
