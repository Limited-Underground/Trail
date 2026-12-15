package io.github.nbjelanovic.otclient

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import android.view.View
import android.view.WindowManager
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.widthIn
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.PathBuilder
import androidx.compose.ui.graphics.vector.path
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.dp

/** Content never grows wider than this; wider windows centre it (D-219 rule 3). */
internal const val V1_MAX_CONTENT_WIDTH_DP = 600

/** Test tag of the centred content column. */
internal const val V1_CONTENT_TAG = "v1-content"

/** One centred column of at most [V1_MAX_CONTENT_WIDTH_DP]; full width on a phone held upright. */
@Composable
internal fun V1CenteredContent(content: @Composable () -> Unit) {
    Box(Modifier.fillMaxSize(), contentAlignment = Alignment.TopCenter) {
        Box(Modifier.widthIn(max = V1_MAX_CONTENT_WIDTH_DP.dp).fillMaxWidth().fillMaxSize()
            .testTag(V1_CONTENT_TAG)) { content() }
    }
}

/**
 * Keeps the phone screen on only while [active] (D-221 Q-13): during phone pairing, pairing two
 * devices and a group join check, where the person reads codes from the device and the phone.
 * Otherwise the phone's normal screen timeout applies.
 */
@Composable
internal fun V1KeepScreenOnWhile(active: Boolean) {
    if (!active) return
    val view = LocalView.current
    DisposableEffect(view) {
        V1ScreenOnRequests.acquire(view)
        onDispose { V1ScreenOnRequests.release(view) }
    }
}

/**
 * D-271 (DESIGN.md 6, 7.1): while a one-time secret is on screen (a group invitation QR), the window is secure:
 * no screenshots, no screen recording, hidden in the recent-apps preview.
 */
@Composable
internal fun V1SecureWhileShown() {
    val activity = LocalContext.current.findActivity() ?: return
    DisposableEffect(activity) {
        V1SecureRequests.acquire(activity)
        onDispose { V1SecureRequests.release(activity) }
    }
}

private tailrec fun Context.findActivity(): Activity? = when (this) {
    is Activity -> this
    is ContextWrapper -> baseContext.findActivity()
    else -> null
}

/**
 * Counts overlapping secure screens per activity so one ending does not drop another's. Main thread only.
 *
 * D-308: debug (test) builds never block screenshots or screen reading, so the bench operator can see every screen,
 * the invitation QR included. Release builds set FLAG_SECURE exactly as before. The counting is the same in both.
 */
internal object V1SecureRequests {
    /** True in release builds: secure screens block screenshots and screen reading. */
    val blocksCapture: Boolean = !BuildConfig.DEBUG
    private val counts = java.util.WeakHashMap<Activity, Int>()

    fun acquire(activity: Activity, block: Boolean = blocksCapture) {
        counts[activity] = (counts[activity] ?: 0) + 1
        if (block) activity.window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
    }

    fun release(activity: Activity, block: Boolean = blocksCapture) {
        val count = ((counts[activity] ?: 1) - 1).coerceAtLeast(0)
        if (count == 0) {
            counts.remove(activity)
            if (block) activity.window.clearFlags(WindowManager.LayoutParams.FLAG_SECURE)
        } else {
            counts[activity] = count
        }
    }
}

/** Counts overlapping requests per view so one screen ending does not switch off another's. Main thread only. */
internal object V1ScreenOnRequests {
    private val counts = java.util.WeakHashMap<View, Int>()

    fun acquire(view: View) {
        counts[view] = (counts[view] ?: 0) + 1
        view.keepScreenOn = true
    }

    fun release(view: View) {
        val count = ((counts[view] ?: 1) - 1).coerceAtLeast(0)
        if (count == 0) {
            counts.remove(view)
            view.keepScreenOn = false
        } else {
            counts[view] = count
        }
    }
}

/** Tab icons drawn for MeshTrail (24 dp outlines, tinted by the tab). */
internal object V1AppIcons {
    private fun outline(name: String, block: PathBuilder.() -> Unit): ImageVector =
        ImageVector.Builder(name, 24.dp, 24.dp, 24f, 24f).path(
            stroke = SolidColor(Color.Black),
            strokeLineWidth = 2f,
            strokeLineCap = StrokeCap.Round,
            strokeLineJoin = StrokeJoin.Round,
            pathBuilder = block,
        ).build()

    /** A speech bubble. */
    val Messages: ImageVector = outline("Messages") {
        moveTo(4f, 5f); lineTo(20f, 5f); lineTo(20f, 16f); lineTo(10f, 16f)
        lineTo(6f, 20f); lineTo(6f, 16f); lineTo(4f, 16f); close()
    }

    /** Two people. */
    val Group: ImageVector = outline("Group") {
        moveTo(12f, 8.5f)
        arcToRelative(3f, 3f, 0f, true, true, -6f, 0f)
        arcToRelative(3f, 3f, 0f, true, true, 6f, 0f)
        moveTo(3f, 20f); curveTo(3f, 16f, 5.5f, 14f, 9f, 14f); curveTo(12.5f, 14f, 15f, 16f, 15f, 20f)
        moveTo(14.5f, 5.8f); arcToRelative(2.6f, 2.6f, 0f, true, true, 0.5f, 5.2f)
        moveTo(17f, 14f); curveTo(19.5f, 14.4f, 21f, 16.5f, 21f, 20f)
    }

    /** The radio device: a body with an antenna. */
    val Device: ImageVector = outline("Device") {
        moveTo(7f, 10f); lineTo(17f, 10f); lineTo(17f, 21f); lineTo(7f, 21f); close()
        moveTo(14f, 10f); lineTo(14f, 3f)
        moveTo(10f, 14f); lineTo(14f, 14f)
        moveTo(10f, 17.5f); lineTo(14f, 17.5f)
    }
}
