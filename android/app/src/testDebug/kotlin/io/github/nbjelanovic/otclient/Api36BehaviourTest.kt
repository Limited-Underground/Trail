package io.github.nbjelanovic.otclient

import android.content.pm.ActivityInfo
import android.content.pm.PackageManager
import androidx.activity.ComponentActivity
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/**
 * I-147 (D-219 O6): the app targets API 36. These checks guard what the app relies on for the API 36
 * behaviour changes: Back reaches the screens only through the back dispatcher (predictive back;
 * `onBackPressed` and KEYCODE_BACK are no longer delivered), nothing locks orientation, size or aspect
 * ratio (ignored on tablets; D-219 O1/O2), and the theme does not opt out of edge-to-edge (D-219 O5).
 * They run on the Android 15 runtime like the other tests: Robolectric's Android 16 runtime needs
 * Java 21 and does not enforce these platform rules; the phone check covers Android 16 itself.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class Api36BehaviourTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()
    // The robolectric phone's Bluetooth starts off; these screens assume it is on (I-207 has its own test).
    @org.junit.Before fun phoneBluetoothOn() = setTestPhoneBluetoothOn()

    private fun open() {
        ui.setContent { TrailTheme { TrailApp(P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())))) } }
        ui.mainClock.advanceTimeBy(2_000)
    }

    private fun device() = ui.onAllNodesWithText("Device", useUnmergedTree = true).let {
        it[it.fetchSemanticsNodes().size - 1].performClick()
    }

    private fun back() = ui.runOnUiThread { ui.activity.onBackPressedDispatcher.onBackPressed() }

    @Test fun backFromSettingsGoesThroughTheBackDispatcher() {
        open()
        device()
        ui.onNodeWithText("Settings").performScrollTo().performClick()
        // Visual Batch 2 item 2.3: one device card at a time, picked by chips.
        ui.onNodeWithText("Erase device").performScrollTo().performClick()
        ui.onNodeWithText("Erase this device").performScrollTo()
        back()
        ui.waitForIdle()
        ui.onNodeWithText("Erase this device").assertDoesNotExist()
        ui.onNodeWithText("Connected to Camp board").assertExists()
    }

    @Test @Config(qualifiers = "w800dp-h1280dp-port") fun tabletUprightShowsTheApp() {
        open()
        device()
        ui.onNodeWithText("Connected to Camp board").assertExists()
        ui.onNodeWithText("Settings").performScrollTo()
    }

    @Test @Config(qualifiers = "w1280dp-h800dp-land") fun tabletSidewaysShowsTheApp() {
        open()
        device()
        ui.onNodeWithText("Connected to Camp board").assertExists()
        ui.onNodeWithText("Settings").performScrollTo()
    }

    @Test fun noScreenLocksOrientationOrSizeAndBackIsNotTurnedOff() {
        val app = RuntimeEnvironment.getApplication()
        val info = app.packageManager.getPackageInfo(app.packageName, PackageManager.GET_ACTIVITIES)
        val activities = info.activities.orEmpty()
        assertTrue(activities.any { it.name == MainActivity::class.java.name })
        activities.forEach {
            // Android 16 ignores this on tablets; the app must not depend on it anywhere.
            assertEquals(it.name, ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED, it.screenOrientation)
        }
        val manifest = java.io.File("src/main/AndroidManifest.xml").readText()
        // Also ignored on tablets: fixed size and aspect ratio limits.
        listOf("resizeableActivity", "minAspectRatio", "maxAspectRatio").forEach { assertFalse(it, manifest.contains(it)) }
        // Predictive back stays on (the API 36 default): no android:enableOnBackInvokedCallback="false".
        assertFalse(manifest.contains("enableOnBackInvokedCallback"))
    }

    @Test fun themeDoesNotOptOutOfEdgeToEdge() {
        val activity = ui.activity
        val values = activity.theme.obtainStyledAttributes(intArrayOf(android.R.attr.windowOptOutEdgeToEdgeEnforcement))
        try {
            assertFalse(values.getBoolean(0, false))
        } finally {
            values.recycle()
        }
    }
}
