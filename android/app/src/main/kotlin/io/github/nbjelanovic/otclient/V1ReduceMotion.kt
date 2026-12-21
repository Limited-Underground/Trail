package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalContext

/** R1 (APP-VISUAL-CHANGES.md): Android's "Remove animations" (animator duration scale 0) stops the app's motion. */
@Composable
internal fun rememberReduceMotion(): Boolean {
    val context = LocalContext.current
    return remember(context) { reduceMotion(context) }
}

internal fun reduceMotion(context: Context): Boolean = try {
    android.provider.Settings.Global.getFloat(context.contentResolver,
        android.provider.Settings.Global.ANIMATOR_DURATION_SCALE, 1f) == 0f
} catch (_: Exception) {
    false
}
