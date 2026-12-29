package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-596: while it looks for the device, the Device page says which one, in plain words. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1OwnDeviceNameUiTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()
    @Before fun start() {
        setTestPhoneBluetoothOn()
        V1OwnDeviceName.kept = null
    }

    /** What Android's scan calls a paired device. */
    private val paired = BleDiscoveredCompanion("saved-board", "Authorized device 1")
    private val scanned = BleDiscoveredCompanion("new-board", "Trail-23ABCD")

    private fun open(runtime: BleRuntimeState): P1UiController {
        val controller = P1UiController(p1BluetoothState(runtime))
        ui.setContent { TrailTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.onAllNodesWithText("Device", useUnmergedTree = true).let { it[it.fetchSemanticsNodes().size - 1] }.performClick()
        return controller
    }

    private fun P1UiController.show(runtime: BleRuntimeState) {
        ui.runOnIdle { publish(p1BluetoothState(runtime)) }
        ui.waitForIdle()
    }

    private fun says(text: String) = ui.onNodeWithText(text).assertExists()
    private fun neverTheScansName() =
        assertEquals(0, ui.onAllNodesWithText("Authorized device", substring = true).fetchSemanticsNodes().size)

    @Test fun aLostDeviceIsLookedForByItsName() {
        val controller = open(BleRuntimeState.Ready(p1Session(name = "Board B")))
        controller.show(BleRuntimeState.Reconnecting(paired, 1, 3))
        says("Looking for Board B…")
        neverTheScansName()
        assertEquals(0, ui.onAllNodesWithText("Attempt", substring = true).fetchSemanticsNodes().size)
        controller.show(BleRuntimeState.Reconnecting(paired, 3, 3, periodic = true))
        says("Keep MeshTrail open as it tries Board B again every 15 seconds.")
        neverTheScansName()
        assertEquals("Board B", V1OwnDeviceName.kept)
    }

    @Test fun aScreenBuiltAnewStillKnowsTheName() {
        V1OwnDeviceName.kept = "Board B"
        val controller = open(BleRuntimeState.Connecting(paired))
        says("Connecting to Board B.")
        controller.show(BleRuntimeState.Reconnecting(paired, 1, 3))
        says("Looking for Board B…")
    }

    @Test fun withoutAKnownNameItSaysYourDevice() {
        val controller = open(BleRuntimeState.Connecting(paired))
        says("Connecting to your device.")
        controller.show(BleRuntimeState.Reconnecting(paired, 1, 3))
        says("Looking for your device…")
        controller.show(BleRuntimeState.Reconnecting(paired, 3, 3, periodic = true))
        says("Keep MeshTrail open as it tries your device again every 15 seconds.")
        neverTheScansName()
    }

    @Test fun addingAnotherDeviceShowsItsCodeAndForgetsTheOldName() {
        V1OwnDeviceName.kept = "Board B"
        val controller = open(BleRuntimeState.Connecting(scanned))
        says("Connecting to Trail-23ABCD.")
        controller.show(BleRuntimeState.Reconnecting(scanned, 1, 3))
        says("Looking for Trail-23ABCD…")
        assertNull(V1OwnDeviceName.kept)
        // Once it told its name, that is used, also for the rest of this first connection.
        controller.show(BleRuntimeState.Ready(p1Session(name = "Board C")))
        controller.show(BleRuntimeState.Reconnecting(scanned, 1, 3))
        says("Looking for Board C…")
    }

    @Test fun aResetDeviceAndOneWithoutANameAreNotCalledByTheOldName() {
        val session = p1Session()
        val named = BleRuntimeState.Ready(session)
        val unread = BleRuntimeState.Ready(session.copy(configuration = BleConfigurationState()))
        val unnamed = BleRuntimeState.Ready(session.copy(
            configuration = session.configuration.copy(deviceName = null)))
        assertEquals("Camp board", V1OwnDeviceName.after(named, "Board B"))
        assertEquals("Board B", V1OwnDeviceName.after(unread, "Board B"))
        assertNull(V1OwnDeviceName.after(unnamed, "Board B"))
        assertNull(V1OwnDeviceName.after(BleRuntimeState.FactoryResetComplete(false), "Board B"))
        assertEquals("Board B", V1OwnDeviceName.after(BleRuntimeState.Idle, "Board B"))
        assertEquals("Board B", V1OwnDeviceName.after(null, "Board B"))
    }
}
