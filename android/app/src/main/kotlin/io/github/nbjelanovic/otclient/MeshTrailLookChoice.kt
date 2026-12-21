package io.github.nbjelanovic.otclient

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp

/** Where the look is kept: [AppDisplayPreferences] on the phone. */
internal interface LookStore {
    fun look(): MeshTrailLook
    fun setLook(look: MeshTrailLook): Boolean
}

/**
 * D-274 / D-339: the person's look, kept phone-local in [LookStore]. A new install opens in Dark; Light is in
 * Settings › This app › Look. The activity provides one through [LocalLookChoice]; where none is provided (UI tests
 * of single screens) the app shows no Look setting.
 */
@Stable
internal class MeshTrailLookChoice(private val store: LookStore) {
    var look by mutableStateOf(store.look())
        private set
    var saveFailed by mutableStateOf(false)
        private set

    /** Applies at once; the screen, typed text and scroll position stay (the theme recomposes). */
    fun select(next: MeshTrailLook) {
        saveFailed = !store.setLook(next)
        look = next
    }
}

internal val LocalLookChoice = staticCompositionLocalOf<MeshTrailLookChoice?> { null }

/** Settings › This app › Look: two radio rows with a small preview; applies at once. */
@Composable
internal fun LookSetting(choice: MeshTrailLookChoice) {
    Column(Modifier.fillMaxWidth().selectableGroup()) {
        Text(stringResource(R.string.look_title), style = MaterialTheme.typography.bodyMedium,
            modifier = Modifier.padding(top = 12.dp, bottom = 4.dp))
        MeshTrailLook.entries.forEach { look ->
            val title = stringResource(if (look == MeshTrailLook.DARK) R.string.look_dark else R.string.look_light)
            Row(
                Modifier.fillMaxWidth().heightIn(min = 48.dp)
                    .selectable(selected = choice.look == look, role = Role.RadioButton) { choice.select(look) },
                verticalAlignment = Alignment.CenterVertically,
            ) {
                RadioButton(selected = choice.look == look, onClick = null)
                Spacer(Modifier.width(12.dp))
                Text(title, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
                val scheme = MeshTrailPalette.scheme(look)
                Box(Modifier.size(width = 40.dp, height = 24.dp)
                    .background(scheme.background, RoundedCornerShape(6.dp))
                    .border(1.dp, MaterialTheme.colorScheme.outline, RoundedCornerShape(6.dp)),
                    contentAlignment = Alignment.Center) {
                    Box(Modifier.size(width = 24.dp, height = 8.dp).background(scheme.primary, RoundedCornerShape(4.dp)))
                }
            }
        }
    }
}
