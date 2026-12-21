package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.junit4.StateRestorationTester
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/**
 * I-433 (2026-12-20 bench): after an update the app opened on the Device tab with no logo screen. Saved state that
 * Android restores into a new process no longer skips the logo; only a logo already shown in this process does.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1LaunchAfterRestoreTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()

    @Before fun bluetoothOn() { setTestPhoneBluetoothOn() }

    @Test fun savedStateRestoredIntoANewProcessShowsTheLogoAgain() {
        val restore = StateRestorationTester(ui)
        // A new process: its launch says the logo was not shown yet.
        var launch by mutableStateOf(V1Launch(V1LaunchKind.Updated("1.0.1"), openStores = { true }))
        restore.setContent {
            CompositionLocalProvider(LocalV1Launch provides launch) {
                TrailTheme { TrailApp(P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())))) }
            }
        }
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Updated to 1.0.1").assertExists()
        ui.mainClock.advanceTimeBy(2_500)
        ui.onNodeWithText("Updated to 1.0.1").assertDoesNotExist()
        // The app's task is reopened in a new process with the old saved state.
        launch = V1Launch(V1LaunchKind.Updated("1.0.2"), openStores = { true })
        restore.emulateSavedInstanceStateRestore()
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Updated to 1.0.2").assertExists()
    }

    @Test fun aRebuiltScreenInTheSameProcessDoesNotShowTheLogoAgain() {
        val restore = StateRestorationTester(ui)
        var launch by mutableStateOf(V1Launch(V1LaunchKind.First, openStores = { true }))
        restore.setContent {
            CompositionLocalProvider(LocalV1Launch provides launch) {
                TrailTheme { TrailApp(P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())))) }
            }
        }
        ui.mainClock.advanceTimeBy(2_500)
        // A rotation: the activity's new launch knows this process showed the logo.
        launch = V1Launch(V1LaunchKind.First, openStores = { true }, alreadyShown = true)
        restore.emulateSavedInstanceStateRestore()
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Getting MeshTrail ready").assertDoesNotExist()
    }
}
