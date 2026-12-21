package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onLast
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionRadioState
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-242 step 1: Settings opens Diagnostics in this (debug) build; the screen asks for fast reads only while shown. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h640dp-port")
class V1DiagnosticsScreenTest {
    @get:Rule val ui = createComposeRule()
    @org.junit.Before fun phoneBluetoothOn() = setTestPhoneBluetoothOn()

    @Test fun settingsOpensDiagnosticsWhichAsksForFastReadsOnlyWhileShown() {
        assertTrue(V1_DIAGNOSTICS_AVAILABLE)
        val requests = mutableListOf<Boolean>()
        val base = P1UiController(connected(BlePhoneSignalReading(-64, Long.MIN_VALUE / 2)))
        val controller = object : TrailUiController by base {
            override fun setDiagnosticsActive(active: Boolean) { requests += active }
        }
        ui.setContent {
            androidx.compose.runtime.CompositionLocalProvider(LocalV1DiagnosticsTicking provides false) {
                MaterialTheme { TrailApp(controller) }
            }
        }
        ui.mainClock.advanceTimeBy(2_000)
        ui.onNodeWithText("Device").performClick()
        ui.onNodeWithText("Settings").performScrollTo().performClick()
        assertEquals(emptyList<Boolean>(), requests)

        ui.onNodeWithText("This phone").performClick()  // Visual Batch 2 item 2.2
        ui.onNodeWithText("Open diagnostics").performScrollTo().performClick()
        ui.onNodeWithText("Diagnostics").assertIsDisplayed()
        // D-358: the strip shows the same reading above its link; this is the Diagnostics row.
        ui.onAllNodesWithText("-64 dBm").onLast().performScrollTo().assertIsDisplayed()
        ui.onNodeWithText("Signal at the device").performScrollTo().assertIsDisplayed()
        assertEquals(listOf(true), requests)

        ui.onNodeWithContentDescription("Back to settings").performClick()
        ui.waitForIdle()
        assertEquals(listOf(true, false), requests)
        ui.onNodeWithText("Open diagnostics").performScrollTo().assertIsDisplayed()
    }

    private fun connected(phoneSignal: BlePhoneSignalReading): TrailAppUiState {
        val snapshot = CompanionStatusSnapshot(
            1, CompanionRadioState.UNAVAILABLE, CompanionGnssState.UNKNOWN,
            CompanionPowerState.UNKNOWN, CompanionPositionSharingState.STOPPED, 0,
        )
        val session = BleActiveSession(
            BleDiscoveredCompanion("fixture-board", "Fixture board"), 42, snapshot,
            CompanionProtocolInfo(capabilities = 0xff),
            checkNotNull(GroupLocationSnapshot.authoritativeUnavailable(1, snapshot.positionSharing)),
            phoneSignal = phoneSignal,
        )
        return TrailAppUiState.BluetoothDevice(
            BleRuntimeState.Ready(session), NearbyDevicesPermissionState.GRANTED,
            false, false, DeviceAuthorizationUiState.None,
            serviceState = ConnectedDeviceServiceUiState.BOUND_ONLY,
        )
    }
}
