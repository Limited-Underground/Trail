package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/** I-589 (D-480): Disconnect asks first, and afterwards the app says so and offers Connect. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1DisconnectUiTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()
    @Before fun phoneBluetoothOn() = setTestPhoneBluetoothOn()

    private class Recording(
        initial: TrailAppUiState,
        override var disconnectedByPerson: Boolean = false,
        override val searchStoppedByPerson: Boolean = false,
        val base: P1UiController = P1UiController(initial),
    ) : TrailUiController by base {
        var disconnects = 0
        var connects = 0
        var scans = 0
        override fun addNewDevice() { scans++ }
        override fun disconnectBluetoothDevice() { disconnects++ }
        override fun connectSavedDevice() { connects++ }
    }

    private val question = "Disconnect from your device?"
    private val said = "You disconnected this device"

    private val stopped = "Your device isn't connected"

    private fun open(state: TrailAppUiState, byPerson: Boolean = false, searchStopped: Boolean = false): Recording {
        val controller = Recording(state, byPerson, searchStopped)
        ui.setContent { TrailTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.onAllNodesWithText("Device", useUnmergedTree = true).let { it[it.fetchSemanticsNodes().size - 1] }.performClick()
        return controller
    }

    private fun tapDisconnect() = ui.onNodeWithText("Disconnect").performScrollTo().performClick()

    @Test fun disconnectAsksFirstAndCancelKeepsTheLink() {
        val controller = open(p1BluetoothState(BleRuntimeState.Ready(p1Session())))
        tapDisconnect()
        ui.onNodeWithText(question).assertExists()
        ui.onNodeWithText("Messages and alerts stop until you connect again.").assertExists()
        assertEquals(0, controller.disconnects)
        ui.onNodeWithText("Cancel").performClick()
        ui.onNodeWithText(question).assertDoesNotExist()
        assertEquals(0, controller.disconnects)
        tapDisconnect()
        ui.onAllNodesWithText("Disconnect").let { it[it.fetchSemanticsNodes().size - 1] }.performClick()
        assertEquals(1, controller.disconnects)
        ui.onNodeWithText(question).assertDoesNotExist()
    }

    @Test fun theQuestionGoesAwayWhenTheLinkEndsByItself() {
        val controller = open(p1BluetoothState(BleRuntimeState.Ready(p1Session())))
        tapDisconnect()
        ui.runOnIdle { controller.base.publish(p1BluetoothState(BleRuntimeState.Idle)) }
        ui.onNodeWithText(question).assertDoesNotExist()
        ui.runOnIdle { controller.base.publish(p1BluetoothState(BleRuntimeState.Ready(p1Session(nonce = 43)))) }
        ui.onNodeWithText(question).assertDoesNotExist()
        assertEquals(0, controller.disconnects)
    }

    @Test fun afterADisconnectConnectGoesToTheSavedDevice() {
        val controller = open(p1BluetoothState(BleRuntimeState.Idle), byPerson = true)
        ui.onNodeWithText(said).assertExists()
        ui.onNodeWithText("Bluetooth disconnected").assertDoesNotExist()
        ui.onNodeWithText("Scan for compatible devices").assertDoesNotExist()
        ui.onNodeWithText("Background connection").assertDoesNotExist()
        ui.onNodeWithText("Connect").performClick()
        assertEquals(1, controller.connects)
    }

    @Test fun afterARestartItIsNotSetup() {
        val controller = open(TrailAppUiState.ChooseMode, byPerson = true)
        ui.onNodeWithText(said).assertExists()
        ui.onNodeWithText("Set up your device").assertDoesNotExist()
        ui.onNodeWithText("Settings").assertExists()
        ui.onNodeWithText("Connect").performClick()
        assertEquals(1 to 0, controller.connects to controller.scans)
        ui.onNodeWithText("Add a new device instead").performClick()
        assertEquals(1 to 1, controller.connects to controller.scans)
    }

    @Test fun whenTheConnectionServiceIsGoneItStillSaysSo() {
        open(p1BluetoothState(BleRuntimeState.Idle).copy(serviceState = ConnectedDeviceServiceUiState.START_REQUIRED),
            byPerson = true)
        ui.onNodeWithText(said).assertExists()
        ui.onNodeWithText("Connect to your device").assertDoesNotExist()
    }

    @Test fun aLostLinkKeepsItsOwnCard() {
        open(p1BluetoothState(BleRuntimeState.Idle))
        ui.onNodeWithText("Bluetooth disconnected").assertExists()
        ui.onNodeWithText("Background connection").assertExists()
        ui.onNodeWithText(said).assertDoesNotExist()
    }

    /** I-593: a scan never shows a paired device, so Stop reconnecting left no way back to it. */
    @Test fun afterStopReconnectingConnectGoesToTheSavedDevice() {
        val controller = open(p1BluetoothState(BleRuntimeState.Idle), searchStopped = true)
        ui.onNodeWithText(stopped).assertExists()
        ui.onNodeWithText("MeshTrail stopped looking for it. You won't get messages or alerts until you connect again.").assertExists()
        ui.onNodeWithText("Bluetooth disconnected").assertDoesNotExist()
        ui.onNodeWithText("Background connection").assertDoesNotExist()
        ui.onNodeWithText("Connect").performClick()
        assertEquals(1 to 0, controller.connects to controller.scans)
        ui.onNodeWithText("Add a new device instead").performClick()
        assertEquals(1 to 1, controller.connects to controller.scans)
    }

    @Test fun afterStopReconnectingAndARestartItIsNotSetup() {
        val controller = open(TrailAppUiState.ChooseMode, searchStopped = true)
        ui.onNodeWithText(stopped).assertExists()
        ui.onNodeWithText("Set up your device").assertDoesNotExist()
        ui.onNodeWithText("Settings").assertExists()
        ui.onNodeWithText("Connect").performClick()
        assertEquals(1 to 0, controller.connects to controller.scans)
        ui.onNodeWithText("Add a new device instead").performClick()
        assertEquals(1 to 1, controller.connects to controller.scans)
    }

    @Test fun afterStopReconnectingAndWithoutTheServiceItStillSaysSo() {
        open(p1BluetoothState(BleRuntimeState.Idle).copy(serviceState = ConnectedDeviceServiceUiState.START_REQUIRED),
            searchStopped = true)
        ui.onNodeWithText(stopped).assertExists()
        ui.onNodeWithText("Connect to your device").assertDoesNotExist()
    }

    @Test fun aFinishedScanCanBeLeft() {
        val controller = open(p1BluetoothState(BleRuntimeState.ScanComplete(emptyList())))
        ui.onNodeWithText("Cancel").performScrollTo().performClick()
        assertEquals(1, controller.disconnects)
    }

    @Test fun aPhoneWithoutADeviceStillShowsSetup() {
        open(TrailAppUiState.ChooseMode)
        ui.onNodeWithText("Set up your device").assertExists()
        ui.onNodeWithText(said).assertDoesNotExist()
    }

    @Test fun theChoiceIsKeptOnThePhoneAndTheLogTakesTheLine() {
        val app = RuntimeEnvironment.getApplication()
        val kept = AndroidStayDisconnectedChoice(app)
        assertFalse(kept.fromDevice())
        kept.saveFromDevice(true)
        assertFalse(kept.load())
        assertTrue(AndroidStayDisconnectedChoice(app).fromDevice())
        kept.saveFromDevice(false)
        assertFalse(AndroidStayDisconnectedChoice(app).fromDevice())
        assertFalse(kept.stoppedSearch())
        kept.saveStoppedSearch(true)
        assertTrue(AndroidStayDisconnectedChoice(app).stoppedSearch())
        assertFalse(kept.fromDevice())
        kept.saveStoppedSearch(false)
        assertFalse(AndroidStayDisconnectedChoice(app).stoppedSearch())
        assertTrue(MeshTrailLogKind.DISCONNECT.accepts("confirmed on screen"))
        assertFalse(MeshTrailLogKind.DISCONNECT.reading)
    }
}
