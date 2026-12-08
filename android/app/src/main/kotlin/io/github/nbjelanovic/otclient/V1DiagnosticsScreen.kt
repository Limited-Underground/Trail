package io.github.nbjelanovic.otclient

import android.os.SystemClock
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay

/** Debug and V1-Test builds only (BuildConfig.DEBUG); the release build has no entry to it. */
internal val V1_DIAGNOSTICS_AVAILABLE: Boolean get() = BuildConfig.DEBUG

/** Ages count up once a second; UI tests turn the endless ticker off and step on state changes. */
internal val LocalV1DiagnosticsTicking = staticCompositionLocalOf { true }

/**
 * I-242 step 1: live readings for bench work. While this screen is shown, the app asks the device
 * for its readings every few seconds and reads this phone's Bluetooth signal; leaving the screen
 * returns to the normal pace. Ages are on the same clock the connection service uses.
 */
@Composable
internal fun V1DiagnosticsScreen(
    state: TrailAppUiState,
    onActiveChange: (Boolean) -> Unit,
    onBack: () -> Unit,
    clockMillis: () -> Long = SystemClock::elapsedRealtime,
) {
    val activeChange by rememberUpdatedState(onActiveChange)
    DisposableEffect(Unit) {
        activeChange(true)
        onDispose { activeChange(false) }
    }
    var now by remember { mutableLongStateOf(clockMillis()) }
    val ticking = LocalV1DiagnosticsTicking.current
    // A new reading also refreshes the ages, so they stay right even without the ticker.
    LaunchedEffect(state) { now = clockMillis() }
    if (ticking) LaunchedEffect(Unit) {
        while (true) {
            delay(1_000)
            now = clockMillis()
        }
    }
    val sections = V1Diagnostics.sections(state, now)
    Column(
        modifier = Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        TextButton(onClick = onBack) { Text("Back to settings") }
        Text("Diagnostics", style = MaterialTheme.typography.headlineMedium,
            modifier = Modifier.semantics { heading() })
        Text("Test build only. Readings update every few seconds while this page is open.",
            style = MaterialTheme.typography.bodyMedium)
        for (section in sections) {
            V1SettingsCard(section.title) {
                for (row in section.rows) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        Text(row.label, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
                        Text(row.value, style = MaterialTheme.typography.bodyMedium, textAlign = TextAlign.End,
                            modifier = Modifier.weight(1f))
                    }
                }
            }
        }
    }
}
