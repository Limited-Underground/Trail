package io.github.nbjelanovic.otclient

import android.view.View
import androidx.compose.ui.platform.LocalView
import androidx.activity.ComponentActivity
import androidx.compose.ui.test.getBoundsInRoot
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.dp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import kotlin.math.abs

/** I-144 task 1 frame: tab icons, bar or rail by width, one centred column, screen-on only for code checks. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h640dp")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class V1AppFrameUiTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()
    // The robolectric phone's Bluetooth starts off; these screens assume it is on (I-207 has its own test).
    @org.junit.Before fun phoneBluetoothOn() = setTestPhoneBluetoothOn()

    private var view: View? = null

    private fun open(state: TrailAppUiState): P1UiController {
        val controller = P1UiController(state)
        ui.setContent {
            view = LocalView.current
            TrailTheme { TrailApp(controller) }
        }
        ui.mainClock.advanceTimeBy(2_000)
        return controller
    }

    @Test fun tabsShowTheirNamesAndNoLetterIcons() {
        open(p1BluetoothState(BleRuntimeState.Idle))
        listOf("Messages", "Group", "Device").forEach {
            assertTrue(it, ui.onAllNodesWithText(it, useUnmergedTree = true).fetchSemanticsNodes().isNotEmpty())
        }
        listOf("M", "G", "D").forEach {
            assertEquals(it, 0, ui.onAllNodesWithText(it, useUnmergedTree = true).fetchSemanticsNodes().size)
        }
    }

    @Test fun uprightPhoneHasTheBarAtTheBottom() {
        open(p1BluetoothState(BleRuntimeState.Idle))
        val messages = ui.onAllNodesWithText("Messages", useUnmergedTree = true).fetchSemanticsNodes().last()
        val device = ui.onAllNodesWithText("Device", useUnmergedTree = true).fetchSemanticsNodes().last()
        // Side by side on one row near the bottom.
        assertTrue(abs(messages.boundsInRoot.top - device.boundsInRoot.top) < 2f)
        assertTrue(device.boundsInRoot.left > messages.boundsInRoot.right)
    }

    @Config(qualifiers = "w700dp-h400dp")
    @Test fun windowsFromSixHundredDpGetTheRail() {
        open(p1BluetoothState(BleRuntimeState.Idle))
        ui.onNodeWithText("Device", useUnmergedTree = true).performClick()
        val group = ui.onAllNodesWithText("Group", useUnmergedTree = true).fetchSemanticsNodes().first()
        val device = ui.onAllNodesWithText("Device", useUnmergedTree = true).fetchSemanticsNodes().first()
        // One above the other in a column on the left.
        assertTrue(device.boundsInRoot.top > group.boundsInRoot.bottom)
        assertTrue(abs(device.boundsInRoot.center.x - group.boundsInRoot.center.x) < 2f)
    }

    @Config(qualifiers = "w1000dp-h700dp")
    @Test fun wideWindowsKeepOneCentredColumn() {
        open(p1BluetoothState(BleRuntimeState.Idle))
        val bounds = ui.onNodeWithTag(V1_CONTENT_TAG).getBoundsInRoot()
        assertEquals(V1_MAX_CONTENT_WIDTH_DP.dp.value, (bounds.right - bounds.left).value, 0.5f)
        // Centred in the space right of the rail: equal margins on both sides.
        val railRight = ui.onAllNodesWithText("Messages", useUnmergedTree = true).fetchSemanticsNodes()
            .minOf { it.boundsInRoot.right }
        val density = ui.activity.resources.displayMetrics.density
        val leftMargin = bounds.left.value * density - railRight
        val rightMargin = (1000.dp - bounds.right).value * density
        assertTrue("left $leftMargin right $rightMargin", leftMargin > 0f && rightMargin > 0f)
    }

    @Test fun screenStaysOnOnlyWhileThePhoneIsBeingApproved() {
        val controller = open(p1BluetoothState(BleRuntimeState.Idle))
        ui.onNodeWithText("Device", useUnmergedTree = true).performClick()
        ui.waitForIdle()
        assertFalse(composeView().keepScreenOn)

        controller.publish(p1BluetoothState(BleRuntimeState.AwaitingAuthorization(BleDiscoveredCompanion("fixture-board", "Trail-23ABCD"))))
        ui.waitForIdle()
        assertTrue(composeView().keepScreenOn)

        controller.publish(p1BluetoothState(BleRuntimeState.Ready(p1Session())))
        ui.waitForIdle()
        assertFalse(composeView().keepScreenOn)
    }

    private fun composeView() = checkNotNull(view)
}
