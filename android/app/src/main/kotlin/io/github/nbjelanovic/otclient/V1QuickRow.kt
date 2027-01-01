package io.github.nbjelanovic.otclient

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

/**
 * I-642: the quick messages above the message box. Need assistance is red, first and never scrolls away; Edit stays in
 * view at the end. A long press on any other one leads to the editor too.
 */
@Composable
internal fun V1QuickRow(
    choices: List<String>,
    /** A text is on its way, so a new one is queued behind it. */
    waits: Boolean,
    enabled: (String) -> Boolean,
    onSend: (String) -> Unit,
    onEdit: () -> Unit,
    editable: Boolean = true,
    /** The chat these go to; a hold or a first tap never carries over to another one. */
    chat: Any? = null,
    /** The open calls, for the hint below; null: no hints. */
    tips: List<V1OpenCall>? = null,
) {
    val way = v1UrgentWay()
    val press = remember(chat, way) { V1UrgentPress(way) }
    Column(Modifier.fillMaxWidth()) {
        V1QuickButtons(choices, waits, enabled, onSend, onEdit, editable, press)
        if (!V1UrgentLine(press) && tips != null) V1TipLine(tips)
    }
}

@Composable
private fun V1QuickButtons(choices: List<String>, waits: Boolean, enabled: (String) -> Boolean, onSend: (String) -> Unit,
    onEdit: () -> Unit, editable: Boolean, press: V1UrgentPress) = BoxWithConstraints(Modifier.fillMaxWidth()) {
    @Composable fun spoken(value: String) =
        stringResource(if (waits && value != V1Calls.CALL) R.string.direct_queue_quick else R.string.direct_send_quick, value)
    @Composable fun Call(modifier: Modifier = Modifier) =
        V1UrgentButton(V1Calls.CALL, press, modifier, enabled(V1Calls.CALL), spoken(V1Calls.CALL)) { onSend(V1Calls.CALL) }
    @Composable fun Others(modifier: Modifier) = Row(modifier.testTag(V1_QUICK_MESSAGES_TAG).horizontalScroll(rememberScrollState()),
        horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
        choices.filter { it != V1Calls.CALL }.forEach { value ->
            QuickChip(value, spoken(value), enabled(value), { onSend(value) }, onEdit.takeIf { editable })
        }
    }
    val all = stringResource(R.string.quick_edit_all)
    @Composable fun Edit() = TextButton(onEdit, Modifier.heightIn(min = 48.dp).semantics { contentDescription = all }, enabled = editable,
        contentPadding = PaddingValues(horizontal = 8.dp)) { Text(stringResource(R.string.quick_edit), softWrap = false) }
    // With large text the red button and Edit would leave the others no room, so those get a line of their own.
    if (maxWidth / LocalDensity.current.fontScale < 310.dp) Column(Modifier.padding(start = 16.dp, end = 4.dp)) {
        Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween, Alignment.CenterVertically) {
            Call(Modifier.weight(1f, fill = false))
            Edit()
        }
        Others(Modifier.fillMaxWidth())
    } else Row(Modifier.padding(start = 16.dp, end = 4.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
        Call()
        Others(Modifier.weight(1f))
        Edit()
    }
}

/** Need assistance's picture in the editor. */
@Composable
internal fun V1RedButton(text: String) = Surface(shape = RoundedCornerShape(8.dp), color = MaterialTheme.colorScheme.errorContainer) {
    V1RedLabel(text, MaterialTheme.colorScheme.onErrorContainer)
}

@Composable
internal fun V1RedLabel(text: String, ink: Color) = Row(Modifier.heightIn(min = 40.dp).padding(horizontal = 10.dp),
    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
    Icon(V1ChatIcons.Warning, contentDescription = null, modifier = Modifier.size(18.dp), tint = ink)
    Text(text, color = ink, style = MaterialTheme.typography.labelLarge)
}

/** As a suggestion chip looks; that one takes no long press. */
@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun QuickChip(text: String, spoken: String, enabled: Boolean, onSend: () -> Unit, onEdit: (() -> Unit)?) {
    var menu by remember { mutableStateOf(false) }
    val edit = stringResource(R.string.quick_edit_all)
    val colors = MaterialTheme.colorScheme
    Box {
        Surface(shape = RoundedCornerShape(8.dp), color = Color.Transparent,
            contentColor = if (enabled) colors.onSurfaceVariant else colors.onSurface.copy(alpha = 0.38f),
            border = BorderStroke(1.dp, if (enabled) colors.outline else colors.onSurface.copy(alpha = 0.12f)),
            modifier = Modifier.minimumInteractiveComponentSize().clip(RoundedCornerShape(8.dp))
                .combinedClickable(enabled = enabled, role = Role.Button, onLongClickLabel = edit.takeIf { onEdit != null },
                    onLongClick = onEdit?.let { { menu = true } }, onClick = onSend)
                .semantics { contentDescription = spoken }) {
            Box(Modifier.heightIn(min = 32.dp).padding(horizontal = 16.dp), contentAlignment = Alignment.Center) {
                Text(text, style = MaterialTheme.typography.labelLarge, softWrap = false)
            }
        }
        DropdownMenu(menu, { menu = false }) {
            DropdownMenuItem({ Text(edit) }, { menu = false; onEdit?.invoke() })
        }
    }
}
