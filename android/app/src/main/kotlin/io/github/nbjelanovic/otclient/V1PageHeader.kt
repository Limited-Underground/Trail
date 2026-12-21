package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.PrimaryTabRow
import androidx.compose.material3.Tab
import androidx.compose.material3.TabRowDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.path
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

/** A left arrow, 24 dp, drawn for MeshTrail (no icon library). Mirrored for right-to-left layouts by the caller's Icon. */
internal val V1BackArrow: ImageVector = ImageVector.Builder("Back", 24.dp, 24.dp, 24f, 24f, autoMirror = true).path(
    stroke = SolidColor(androidx.compose.ui.graphics.Color.Black),
    strokeLineWidth = 2f,
    strokeLineCap = StrokeCap.Round,
    strokeLineJoin = StrokeJoin.Round,
) {
    moveTo(20f, 12f); lineTo(4f, 12f)
    moveTo(10f, 6f); lineTo(4f, 12f); lineTo(10f, 18f)
}.build()

/**
 * Visual Batch 2 (D-349): a page's heading with a back arrow on its line, in place of a "Back" text button. The 48 dp
 * arrow button is pulled 12 dp left so the arrow lines up with the page edge. [backLabel] is what TalkBack says.
 */
@Composable
internal fun V1PageHeader(title: String, backLabel: String, onBack: () -> Unit, modifier: Modifier = Modifier) {
    Row(modifier, verticalAlignment = Alignment.CenterVertically) {
        IconButton(onClick = onBack, modifier = Modifier.offset(x = (-12).dp).size(48.dp)
            .semantics { contentDescription = backLabel }) {
            Icon(V1BackArrow, contentDescription = null, tint = MaterialTheme.colorScheme.onSurface)
        }
        Text(title, style = MaterialTheme.typography.headlineMedium,
            modifier = Modifier.offset(x = (-8).dp).semantics { heading() })
    }
}

/**
 * Visual Batch 2 (D-349): equal-width underlined tabs under a page's header (Settings, Chat options): 48 dp, label
 * labelLarge, primary label and indicator when selected, onSurfaceVariant otherwise, a divider under the row. As on
 * the canvas, a tab keeps no side padding of its own, so its label may use the tab's whole width.
 *
 * When the widest label does not fit its equal share (four tabs on a narrow phone, a wide font, large text), the tabs
 * wrap into equal rows instead (four become two rows of two, or one per row), so every tab stays in view and no label
 * is cut off. Nothing scrolls sideways.
 */
@OptIn(androidx.compose.material3.ExperimentalMaterial3Api::class)
@Composable
internal fun V1PageTabs(selected: Int, labels: List<String>, onSelect: (Int) -> Unit, modifier: Modifier = Modifier) {
    val style = MaterialTheme.typography.labelLarge
    val measurer = rememberTextMeasurer()
    val density = LocalDensity.current
    BoxWithConstraints(modifier) {
        val widest = with(density) {
            (labels.maxOfOrNull { measurer.measure(it, style, maxLines = 1, softWrap = false).size.width } ?: 0).toDp()
        }
        val perRow = v1TabsPerRow(labels.size) { n -> widest + TAB_LABEL_PADDING * 2 <= maxWidth / n }
        Column {
            labels.indices.chunked(perRow.coerceAtLeast(1)).forEach { row ->
                val here = row.indexOf(selected)
                PrimaryTabRow(selectedTabIndex = here.coerceAtLeast(0),
                    // Only the row holding the selected tab is underlined.
                    indicator = { if (here >= 0) TabRowDefaults.PrimaryIndicator(
                        Modifier.tabIndicatorOffset(here, matchContentSize = true), width = Dp.Unspecified) }) {
                    row.forEach { index ->
                        Tab(selected = selected == index, onClick = { onSelect(index) }, modifier = Modifier.height(48.dp),
                            selectedContentColor = MaterialTheme.colorScheme.primary,
                            unselectedContentColor = MaterialTheme.colorScheme.onSurfaceVariant) {
                            Box(Modifier.fillMaxHeight().padding(horizontal = TAB_LABEL_PADDING),
                                contentAlignment = Alignment.Center) {
                                Text(labels[index], style = style, maxLines = 1, softWrap = false)
                            }
                        }
                    }
                }
            }
        }
    }
}

/**
 * How many of [count] tabs share a row: all of them when [fits] says each label fits a 1/n share, else the largest
 * whole divisor of [count] that fits (rows stay equal), and 1 when nothing does.
 */
internal fun v1TabsPerRow(count: Int, fits: (Int) -> Boolean): Int =
    (count downTo 1).firstOrNull { count % it == 0 && fits(it) } ?: 1

private val TAB_LABEL_PADDING = 4.dp

/** Visual Batch 2 item 2.10 (D-349): the back arrow alone, for a chat's title bar. [label] is what TalkBack says. */
@Composable
internal fun V1BackArrowButton(label: String, onBack: () -> Unit, modifier: Modifier = Modifier) {
    IconButton(onClick = onBack, modifier = modifier.size(48.dp).semantics { contentDescription = label }) {
        Icon(V1BackArrow, contentDescription = null, tint = MaterialTheme.colorScheme.onSurface)
    }
}
