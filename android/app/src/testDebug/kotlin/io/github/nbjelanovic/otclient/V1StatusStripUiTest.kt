package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.text.TextLayoutResult
import io.github.nbjelanovic.otprotocol.CompanionDeviceParametersCodec
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.DeviceParameterRadioCounters
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-339 items 1.3 to 1.5: the strip's link icon, satellite and LoRa arrows, by their spoken labels and colours. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1StatusStripUiTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()
    private val dark = MeshTrailPalette.scheme(MeshTrailLook.DARK)

    @Before fun noTraffic() { V1LinkActivity.reset() }
    @After fun clean() { V1LinkActivity.reset() }

    private fun show(initial: TrailAppUiState): (TrailAppUiState) -> Unit {
        var state by mutableStateOf(initial)
        ui.setContent { TrailTheme { V1StatusStrip(state, showBuildLabel = false) } }
        return { state = it }
    }

    @Test fun theLinkIconSaysNotConnectedConnectingAndConnected() {
        val set = show(TrailAppUiState.ChooseMode)
        ui.onNodeWithContentDescription("Device not connected").assertExists()
        set(p1BluetoothState(BleRuntimeState.FindingReturningOwner))
        ui.onNodeWithContentDescription("Connecting to device").assertExists()
        set(p1BluetoothState(BleRuntimeState.Ready(p1Session())))
        ui.onNodeWithContentDescription("Device connected").assertExists()
        // Traffic moves the dots but never changes what is said.
        V1LinkActivity.sent()
        ui.mainClock.advanceTimeBy(300)
        ui.onNodeWithContentDescription("Device connected").assertExists()
    }

    @Test fun theSatelliteSaysItsStateAndCountAndTheCountIsReadable() {
        val session = p1Session().let { it.copy(snapshot = it.snapshot.copy(gnss = CompanionGnssState.CURRENT)) }
        show(p1BluetoothState(BleRuntimeState.Ready(session.copy(deviceParameters = reading(gnssCount = 9)))))
        ui.onNodeWithContentDescription("Device GPS has a fix; satellites 9").assertExists()
        assertEquals(dark.onSurfaceVariant, colourOf("9"))
    }

    @Test fun eachLoraArrowLightsForOneAndAHalfSecondsAfterAReadingThatSawItsCounterGoUp() {
        val base = p1Session()
        val set = show(p1BluetoothState(BleRuntimeState.Ready(base.copy(
            deviceParameters = reading(radio = radio(5, 7), sequence = 1)))))
        assertEquals("Device sending no. Receiving no", arrows())
        ui.waitForIdle()
        ui.mainClock.autoAdvance = false
        set(p1BluetoothState(BleRuntimeState.Ready(base.copy(
            deviceParameters = reading(radio = radio(6, 7), before = radio(5, 7), sequence = 2)))))
        ui.waitForIdle()
        ui.mainClock.advanceTimeBy(100)
        assertEquals("Device sending yes. Receiving no", arrows())
        assertEquals(dark.primary, colourOf("↑"))
        ui.mainClock.advanceTimeBy(1_500)
        assertEquals("Device sending no. Receiving no", arrows())
        assertEquals(dark.onSurfaceVariant.copy(alpha = V1_STRIP_INACTIVE_ALPHA), colourOf("↑"))
        set(p1BluetoothState(BleRuntimeState.Ready(base.copy(
            deviceParameters = reading(radio = radio(6, 9), before = radio(6, 7), sequence = 3)))))
        ui.waitForIdle()
        ui.mainClock.advanceTimeBy(100)
        assertEquals("Device sending no. Receiving yes", arrows())
    }

    @Test fun aDeviceWithoutRadioCountersShowsTheDash() {
        show(p1BluetoothState(BleRuntimeState.Ready(p1Session().copy(deviceParameters = reading()))))
        ui.onNodeWithContentDescription("Device sending unavailable. Receiving unavailable").assertExists()
    }

    private fun arrows(): String = ui.onNode(hasContentDescription("Device sending", substring = true))
        .fetchSemanticsNode().config[SemanticsProperties.ContentDescription].single()

    private fun colourOf(text: String) = ui.onNodeWithText(text, useUnmergedTree = true).fetchSemanticsNode().let {
        val layouts = mutableListOf<TextLayoutResult>()
        it.config[SemanticsActions.GetTextLayoutResult].action?.invoke(layouts)
        layouts.single().layoutInput.style.color
    }

    private fun radio(tx: Long, rx: Long) = DeviceParameterRadioCounters(tx, tx, rx, 0, 0, 0, 0, 0)

    private fun reading(radio: DeviceParameterRadioCounters? = null, before: DeviceParameterRadioCounters? = null,
                        sequence: Int = 1, gnssCount: Int? = null): BleDeviceParameterReading {
        val bytes = java.nio.ByteBuffer.allocate(212).order(java.nio.ByteOrder.LITTLE_ENDIAN).apply {
            put(byteArrayOf(0x4f, 0x54, 0x44, 0x50, 1, 0))
            putShort(6, 212)
            putInt(8, sequence)
            var mask = 0
            if (radio != null) {
                mask = mask or 0b1000
                putInt(64, radio.txAttempts.toInt()); putInt(68, radio.txCompleted.toInt()); putInt(72, radio.rxFrames.toInt())
            }
            if (gnssCount != null) {
                mask = mask or 0b10_0000
                put(108, 3); put(109, gnssCount.toByte()); put(110, 1)
            }
            putInt(24, mask)
        }.array()
        return BleDeviceParameterReading(requireNotNull(CompanionDeviceParametersCodec.decode(bytes)), 0, 0,
            previousRadio = before)
    }
}
