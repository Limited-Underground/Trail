package io.github.nbjelanovic.otclient

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.content.Intent
import android.os.Looper
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** I-207 (Bluetooth off) and I-208 (connect card, background connection switch). */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1BluetoothPowerUiTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()

    private class Controller(initial: TrailAppUiState, private val fake: P1UiController = P1UiController(initial)) :
        TrailUiController by fake {
        var turnedOn = 0
        var connects = 0
        val backgroundRequests = mutableListOf<Boolean>()
        var backgroundAnswer = true
        fun publish(state: TrailAppUiState) = fake.publish(state)
        override fun onBluetoothTurnedOn() { turnedOn++ }
        override fun startBluetoothService() { connects++ }
        override fun setBackgroundConnection(on: Boolean): Boolean { backgroundRequests += on; return backgroundAnswer }
    }

    private fun adapter(): BluetoothAdapter {
        val app = RuntimeEnvironment.getApplication()
        return checkNotNull(app.getSystemService(BluetoothManager::class.java)?.adapter)
    }

    private fun bluetooth(on: Boolean) {
        shadowOf(adapter()).setState(if (on) BluetoothAdapter.STATE_ON else BluetoothAdapter.STATE_OFF)
        RuntimeEnvironment.getApplication().sendBroadcast(Intent(BluetoothAdapter.ACTION_STATE_CHANGED)
            .putExtra(BluetoothAdapter.EXTRA_STATE, if (on) BluetoothAdapter.STATE_ON else BluetoothAdapter.STATE_OFF))
        shadowOf(Looper.getMainLooper()).idle()
    }

    @Test fun bluetoothOffAtStartSaysSoOffersToTurnItOnAndLooksAgainWhenOn() {
        shadowOf(RuntimeEnvironment.getApplication()).grantPermissions(Manifest.permission.BLUETOOTH_CONNECT)
        shadowOf(adapter()).setState(BluetoothAdapter.STATE_OFF)
        val controller = Controller(TrailAppUiState.ChooseMode)
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)

        // The banner and the Device tab both say it; no setup, no connect card.
        ui.onAllNodesWithText("Bluetooth is off").assertCountEquals(2)
        ui.onNodeWithText("Find your MeshTrail device").assertDoesNotExist()
        ui.onNodeWithText("Connect to your device").assertDoesNotExist()
        ui.onNodeWithText("Open Bluetooth settings").assertExists()

        ui.onAllNodesWithText("Turn on Bluetooth")[1].performScrollTo().performClick()
        ui.runOnIdle {
            assertEquals(BluetoothAdapter.ACTION_REQUEST_ENABLE, shadowOf(ui.activity).nextStartedActivity.action)
            assertEquals(0, controller.turnedOn)
        }

        bluetooth(on = true)
        ui.waitForIdle()
        ui.onNodeWithText("Bluetooth is off").assertDoesNotExist()
        ui.onNodeWithText("Find your MeshTrail device").assertExists()
        ui.runOnIdle { assertEquals(1, controller.turnedOn) }
    }

    @Test fun withoutNearbyAccessTurnOnOpensBluetoothSettings() {
        shadowOf(RuntimeEnvironment.getApplication()).denyPermissions(Manifest.permission.BLUETOOTH_CONNECT)
        shadowOf(adapter()).setState(BluetoothAdapter.STATE_OFF)
        val controller = Controller(TrailAppUiState.ChooseMode)
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.onAllNodesWithText("Turn on Bluetooth")[0].performClick()
        ui.runOnIdle {
            assertEquals(Settings.ACTION_BLUETOOTH_SETTINGS, shadowOf(ui.activity).nextStartedActivity.action)
        }
    }

    @Test fun bluetoothTurnedOffWhileOpenShowsTheBanner() {
        shadowOf(adapter()).setState(BluetoothAdapter.STATE_ON)
        val controller = Controller(p1BluetoothState(BleRuntimeState.Ready(p1Session())))
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.onNodeWithText("Bluetooth is off").assertDoesNotExist()
        bluetooth(on = false)
        ui.waitForIdle()
        ui.onNodeWithText("Bluetooth is off").assertExists()
        bluetooth(on = true)
        ui.waitForIdle()
        ui.onNodeWithText("Bluetooth is off").assertDoesNotExist()
        ui.runOnIdle { assertEquals(1, controller.turnedOn) }
    }

    @Test fun connectCardSaysThatItStartsTheConnection() {
        shadowOf(adapter()).setState(BluetoothAdapter.STATE_ON)
        val controller = Controller(p1BluetoothState(BleRuntimeState.Idle)
            .copy(serviceState = ConnectedDeviceServiceUiState.START_REQUIRED))
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.onNodeWithText("Device").performClick()
        ui.onNodeWithText("Connect to your device").assertExists()
        ui.onNodeWithText("Connect starts the connection to your device.", substring = true).assertExists()
        ui.onNodeWithText("Turn on background connection").assertDoesNotExist()
        ui.onNodeWithText("Connect").performScrollTo().performClick()
        ui.runOnIdle { assertEquals(1, controller.connects) }
    }

    @Test fun backgroundConnectionSwitchShowsTheRealStateAndChangesIt() {
        shadowOf(adapter()).setState(BluetoothAdapter.STATE_ON)
        val boundOnly = p1BluetoothState(BleRuntimeState.Ready(p1Session()))
            .copy(serviceState = ConnectedDeviceServiceUiState.BOUND_ONLY)
        val controller = Controller(boundOnly)
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.onNodeWithText("Device").performClick()
        ui.onNodeWithText("Background connection").assertExists()
        ui.onNodeWithText("Off: MeshTrail is connected only while it is open.", substring = true).assertExists()

        ui.onNodeWithTag(BACKGROUND_CONNECTION_SWITCH_TAG).performScrollTo().performClick()
        ui.runOnIdle {
            assertEquals(listOf(true), controller.backgroundRequests)
            controller.publish(boundOnly.copy(serviceState = ConnectedDeviceServiceUiState.RUNNING))
        }
        ui.onNodeWithText("On: messages and alerts reach you", substring = true).assertExists()

        ui.onNodeWithTag(BACKGROUND_CONNECTION_SWITCH_TAG).performScrollTo().performClick()
        ui.runOnIdle {
            assertEquals(listOf(true, false), controller.backgroundRequests)
            controller.publish(boundOnly)
            controller.backgroundAnswer = false
        }
        ui.onNodeWithTag(BACKGROUND_CONNECTION_SWITCH_TAG).performScrollTo().performClick()
        ui.onNodeWithText("Couldn't turn on background connection. Try again.").assertExists()
    }

    @Test fun aStartRefusedInsideTheServiceIsSaidAndTheChoiceGoesBackToOff() {
        // I-214: Android took the start, then the service refused it (a permission taken away in between): the
        // switch stayed off with no message, and the saved choice stayed On.
        shadowOf(adapter()).setState(BluetoothAdapter.STATE_ON)
        val boundOnly = p1BluetoothState(BleRuntimeState.Ready(p1Session()))
            .copy(serviceState = ConnectedDeviceServiceUiState.BOUND_ONLY)
        val controller = Controller(boundOnly)
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.onNodeWithText("Device").performClick()

        ui.onNodeWithTag(BACKGROUND_CONNECTION_SWITCH_TAG).performScrollTo().performClick()
        ui.runOnIdle { assertEquals(listOf(true), controller.backgroundRequests) }
        ui.onAllNodesWithText("Couldn't turn on background connection. Try again.").assertCountEquals(0)
        ui.mainClock.advanceTimeBy(BACKGROUND_CONNECTION_START_WAIT_MILLIS + 100)
        ui.onNodeWithText("Couldn't turn on background connection. Try again.").assertExists()
        ui.onNodeWithText("Off: MeshTrail is connected only while it is open.", substring = true).assertExists()
        ui.runOnIdle { assertEquals(listOf(true, false), controller.backgroundRequests) }

        // A start that does come up says nothing, also after the wait.
        ui.onNodeWithTag(BACKGROUND_CONNECTION_SWITCH_TAG).performScrollTo().performClick()
        ui.runOnIdle { controller.publish(boundOnly.copy(serviceState = ConnectedDeviceServiceUiState.RUNNING)) }
        ui.mainClock.advanceTimeBy(BACKGROUND_CONNECTION_START_WAIT_MILLIS + 100)
        ui.onNodeWithText("On: messages and alerts reach you", substring = true).assertExists()
        ui.onAllNodesWithText("Couldn't turn on background connection. Try again.").assertCountEquals(0)
        ui.runOnIdle { assertEquals(listOf(true, false, true), controller.backgroundRequests) }
    }
}
