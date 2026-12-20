package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.activity.ComponentActivity
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.test.core.app.ApplicationProvider
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-339 item 1.2: the logo screen's heading, its real checks, and how long it stays. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1LaunchScreenTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()
    private val context get() = ApplicationProvider.getApplicationContext<Context>()

    @Before fun bluetoothOn() { setTestPhoneBluetoothOn() }

    private fun show(launch: V1Launch?, state: TrailAppUiState = TrailAppUiState.ChooseMode,
                     bluetoothOn: Boolean? = true): () -> Boolean {
        var done by mutableStateOf(false)
        ui.setContent {
            CompositionLocalProvider(LocalV1Launch provides launch) {
                TrailTheme { V1LaunchScreen(state, bluetoothOn) { done = true } }
            }
        }
        return { done }
    }

    @Test fun theKindOfLaunchFollowsTheInstallAndTheLastVersionRun() {
        assertEquals(V1LaunchKind.First, V1LaunchKind.of(freshInstall = true, lastRun = null, version = "1.0.1"))
        assertEquals(V1LaunchKind.Updated("1.0.1"), V1LaunchKind.of(false, "1.0.0", "1.0.1"))
        // An install from before this screen kept no version: its first launch since is an update.
        assertEquals(V1LaunchKind.Updated("1.0.1"), V1LaunchKind.of(false, null, "1.0.1"))
        assertEquals(V1LaunchKind.Again, V1LaunchKind.of(false, "1.0.1", "1.0.1"))
    }

    @Test fun aFirstLaunchSaysGettingReadyAndStaysAtLeastTheShortestTime() {
        ui.mainClock.autoAdvance = false
        var finished = 0
        val done = show(V1Launch(V1LaunchKind.First, openStores = { true }, finished = { finished++ }))
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Getting MeshTrail ready").assertExists()
        ui.onNodeWithText("Checking Bluetooth").assertExists()  // no device saved: the last check
        ui.mainClock.advanceTimeBy(1_500)
        assertFalse(done())
        ui.mainClock.advanceTimeBy(400)
        assertTrue(done())
        assertEquals(1, finished)
    }

    @Test fun anUpdateNamesTheVersionAndAnotherLaunchHasNoHeading() {
        ui.mainClock.autoAdvance = false
        show(V1Launch(V1LaunchKind.Updated("1.0.1"), openStores = { true }))
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Updated to 1.0.1").assertExists()
    }

    @Test fun aSavedDeviceIsLookedForWithoutWaitingForIt() {
        ui.mainClock.autoAdvance = false
        val state = p1BluetoothState(BleRuntimeState.FindingReturningOwner)
        val done = show(V1Launch(V1LaunchKind.Again, openStores = { true }), state)
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Looking for your device").assertExists()
        ui.onNodeWithText("Getting MeshTrail ready").assertDoesNotExist()
        ui.mainClock.advanceTimeBy(1_800)
        assertTrue(done())
    }

    @Test fun aFailedCheckSaysWhatAndMovesOnAfterThreeSeconds() {
        ui.mainClock.autoAdvance = false
        val done = show(V1Launch(V1LaunchKind.Again, openStores = { true }), bluetoothOn = false)
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Bluetooth is off. Turn it on from the Device tab.").assertExists()
        ui.mainClock.advanceTimeBy(2_500)
        assertFalse(done())
        ui.mainClock.advanceTimeBy(600)
        assertTrue(done())
    }

    @Test fun aTapMovesOnFromAFailedCheckAtOnce() {
        ui.mainClock.autoAdvance = false
        val tapped = show(V1Launch(V1LaunchKind.Again, openStores = { false }))
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Some saved messages couldn't be opened.").assertExists().performClick()
        ui.mainClock.advanceTimeBy(1_800)
        assertTrue(tapped())
    }

    @Test fun nearbyDevicesAccessIsCheckedOnlyOnceADeviceIsSaved() = runBlocking {
        val launch = V1Launch(V1LaunchKind.Again, openStores = { true })
        val shown = mutableListOf<V1LaunchLine>()
        val fresh = V1LaunchFacts(bluetoothOn = true, nearbyAllowed = false, deviceSaved = false)
        assertNull(runV1LaunchChecks(launch, { fresh }) { shown += it })
        assertEquals(listOf(V1LaunchLine.STORES, V1LaunchLine.BLUETOOTH), shown)
        val saved = fresh.copy(deviceSaved = true)
        assertEquals(V1LaunchLine.NEARBY_OFF, runV1LaunchChecks(launch, { saved }) {})
        shown.clear()
        assertNull(runV1LaunchChecks(launch, { saved.copy(nearbyAllowed = true) }) { shown += it })
        assertEquals(listOf(V1LaunchLine.STORES, V1LaunchLine.BLUETOOTH, V1LaunchLine.DEVICE), shown)
    }

    @Test fun withNoLaunchProvidedTheLogoShowsAloneForTheShortestTime() {
        ui.mainClock.autoAdvance = false
        val done = show(null)
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Checking Bluetooth").assertDoesNotExist()
        ui.mainClock.advanceTimeBy(1_800)
        assertTrue(done())
    }
}
