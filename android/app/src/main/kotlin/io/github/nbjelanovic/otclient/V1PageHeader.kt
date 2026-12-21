package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.PrimaryTabRow
import androidx.compose.material3.Tab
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
import androidx.compose.ui.semantics.semantics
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
 * labelLarge, primary label and indicator when selected, onSurfaceVariant otherwise, a divider under the row.
 */
@OptIn(androidx.compose.material3.ExperimentalMaterial3Api::class)
@Composable
internal fun V1PageTabs(selected: Int, labels: List<String>, onSelect: (Int) -> Unit, modifier: Modifier = Modifier) {
    PrimaryTabRow(selectedTabIndex = selected, modifier = modifier) {
        labels.forEachIndexed { index, label ->
            Tab(selected = selected == index, onClick = { onSelect(index) },
                text = { Text(label, style = MaterialTheme.typography.labelLarge, maxLines = 1) },
                selectedContentColor = MaterialTheme.colorScheme.primary,
                unselectedContentColor = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}
