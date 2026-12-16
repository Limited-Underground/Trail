package io.github.nbjelanovic.otclient

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

/** Where the look is kept: [AppDisplayPreferences] on the phone. */
internal interface LookStore {
    fun look(): MeshTrailLook
    fun lookChosen(): Boolean
    fun lookAsked(): Boolean
    fun markLookAsked(): Boolean
    fun setLook(look: MeshTrailLook, chosen: Boolean = true): Boolean
}

/**
 * D-274: the person's choice of look, kept phone-local in [LookStore]. The activity provides one
 * through [LocalLookChoice]; where none is provided (UI tests of single screens) the app shows no
 * chooser and no Look setting.
 *
 * The chooser is for a new install only ("the first time they open the app"): [freshInstall] is
 * false for an app updated over an older install or one that ran before, and then the phone keeps
 * Dark with Look in Settings. A new install that closed the chooser before Continue sees it again
 * (showing it marks the phone as asked).
 */
@Stable
internal class MeshTrailLookChoice(private val store: LookStore, freshInstall: Boolean) {
    var look by mutableStateOf(store.look())
        private set
    var chosen by mutableStateOf(store.lookChosen() || !(store.lookAsked() || freshInstall))
        private set
    var saveFailed by mutableStateOf(false)
        private set

    init {
        // Accepted limit: a phone that cannot save this on its first launch is not asked again
        // (it keeps Dark, with Look in Settings); a store that fails here fails every save.
        if (!chosen && !store.lookAsked()) store.markLookAsked()
    }

    /**
     * Applies at once; the screen, typed text and scroll position stay (the theme recomposes). If
     * the phone cannot save it, the look still applies for this session (so a failed save never
     * keeps anyone on the chooser) and the chooser comes back next launch.
     */
    /** A tapped conversation came first: not asked this session; asked again next launch. */
    fun skipThisSession() { chosen = true }

    fun select(next: MeshTrailLook) {
        saveFailed = !store.setLook(next, chosen = true)
        look = next
        chosen = true
    }

    /** I-305 (audit A-21): the person saw that the look was not saved. */
    fun dismissSaveFailed() { saveFailed = false }
}

/**
 * I-305 (audit A-21): the chooser closes on Continue even when the phone could not save the look, so its own note was
 * never seen. The app says it once above the screens until tapped; the look still applies for this session and the
 * chooser asks again next launch. Existing words only (D-211: no new strings before V1).
 */
@Composable
internal fun MeshTrailLookSaveFailedNotice(choice: MeshTrailLookChoice) {
    if (!choice.chosen || !choice.saveFailed) return
    Text(stringResource(R.string.look_title) + ": " + stringResource(R.string.settings_save_failed),
        style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.error,
        modifier = Modifier.fillMaxWidth().clickable(onClick = choice::dismissSaveFailed)
            .padding(horizontal = 16.dp, vertical = 8.dp)
            .semantics { liveRegion = LiveRegionMode.Polite })
}

internal val LocalLookChoice = staticCompositionLocalOf<MeshTrailLookChoice?> { null }

/** First open: "Choose how MeshTrail looks". Shown until Continue; closing the app keeps Dark. */
@Composable
internal fun MeshTrailLookChooser(choice: MeshTrailLookChoice) {
    var selected by rememberSaveable { mutableStateOf(choice.look) }
    BoxWithConstraints(Modifier.fillMaxSize()) {
        // Side by side, stacked under 360 dp or at large text.
        val stacked = maxWidth < 360.dp || LocalDensity.current.fontScale > 1.3f
        Column(
            Modifier.fillMaxWidth().heightIn(min = maxHeight).verticalScroll(rememberScrollState()).padding(24.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            Text(stringResource(R.string.look_choose_title), style = MaterialTheme.typography.headlineSmall,
                modifier = Modifier.semantics { heading() })
            val cards: @Composable (Modifier) -> Unit = { cardModifier ->
                MeshTrailLook.entries.forEach { look ->
                    LookPreviewCard(look, selected == look, cardModifier) { selected = look }
                }
            }
            if (stacked) {
                Column(Modifier.selectableGroup(), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    cards(Modifier.fillMaxWidth())
                }
            } else {
                Row(Modifier.selectableGroup(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    cards(Modifier.weight(1f))
                }
            }
            Button(onClick = { choice.select(selected) }, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
                Text(stringResource(R.string.look_continue))
            }
            Text(stringResource(R.string.look_change_later), style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (choice.saveFailed) Text(stringResource(R.string.settings_save_failed),
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }
    }
}

@Composable
private fun LookPreviewCard(look: MeshTrailLook, selected: Boolean, modifier: Modifier, onSelect: () -> Unit) {
    val title = stringResource(if (look == MeshTrailLook.DARK) R.string.look_dark else R.string.look_light)
    val body = stringResource(if (look == MeshTrailLook.DARK) R.string.look_dark_body else R.string.look_light_body)
    val ink = MaterialTheme.colorScheme.primary
    Column(
        modifier
            .border(BorderStroke(if (selected) 3.dp else 1.dp, if (selected) ink else MaterialTheme.colorScheme.outline),
                RoundedCornerShape(16.dp))
            .selectable(selected = selected, role = Role.RadioButton, onClick = onSelect)
            .padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        // The preview is drawn in its own look whatever the current one (CHOSEN.md section 2).
        TrailTheme(look) { LookSample() }
        Row(verticalAlignment = Alignment.CenterVertically) {
            RadioButton(selected = selected, onClick = null)
            Spacer(Modifier.width(8.dp))
            Text(title, style = MaterialTheme.typography.titleMedium)
        }
        Text(body, style = MaterialTheme.typography.bodyMedium)
    }
}

/** A small picture of the look: a strip, a received and a sent message, a button. */
@Composable
private fun LookSample() {
    val extras = LocalMeshTrailLook.current
    val colors = MaterialTheme.colorScheme
    Surface(color = colors.background, shape = RoundedCornerShape(12.dp), modifier = Modifier.fillMaxWidth()) {
        Column(Modifier.padding(bottom = 10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Box(Modifier.fillMaxWidth().height(14.dp).background(extras.stripBackground))
            Box(Modifier.padding(horizontal = 10.dp).width(80.dp).height(14.dp)
                .background(colors.surfaceContainerHigh, RoundedCornerShape(7.dp)))
            Row(Modifier.fillMaxWidth().padding(horizontal = 10.dp), horizontalArrangement = Arrangement.End) {
                Box(Modifier.width(64.dp).height(14.dp).background(colors.primaryContainer, RoundedCornerShape(7.dp)))
            }
            Box(Modifier.padding(horizontal = 10.dp).fillMaxWidth().height(18.dp)
                .background(colors.primary, MaterialTheme.shapes.small))
        }
    }
}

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
