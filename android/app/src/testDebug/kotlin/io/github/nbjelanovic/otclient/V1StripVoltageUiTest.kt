package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionDeviceParametersCodec
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** A connected device: signal, satellites, battery (null: no reading) and whether it is on external power. */
internal fun stripState(rssi: Int, satellites: Int, percent: Int?, millivolts: Int?, external: Boolean): TrailAppUiState {
    val bytes = java.nio.ByteBuffer.allocate(212).order(java.nio.ByteOrder.LITTLE_ENDIAN).apply {
        put(byteArrayOf(0x4f, 0x54, 0x44, 0x50, 1, 0))
        putShort(6, 212)
        putInt(8, 1)
        var mask = 0b10_1000
        put(108, 3); put(109, satellites.toByte()); put(110, 1)
        if (percent != null && millivolts != null) {
            mask = mask or 1
            putShort(36, millivolts.toShort()); put(38, percent.toByte())
        }
        putInt(24, mask)
    }.array()
    val reading = BleDeviceParameterReading(requireNotNull(CompanionDeviceParametersCodec.decode(bytes)), 0, 0, previousRadio = null)
    val session = p1Session()
    return p1BluetoothState(BleRuntimeState.Ready(session.copy(deviceParameters = reading,
        phoneSignal = BlePhoneSignalReading(rssi, 1), snapshot = session.snapshot.copy(gnss = CompanionGnssState.CURRENT,
            power = if (external) CompanionPowerState.EXTERNAL else CompanionPowerState.NORMAL))))
}

/** D-517 (I-621): the battery voltage in the strip, measured with real fonts. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w480dp-h900dp-xhdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class V1StripVoltageUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)
    private var width by mutableIntStateOf(360)
    private var font by mutableFloatStateOf(1f)
    private var look by mutableStateOf(MeshTrailLook.DARK)
    private var state by mutableStateOf(stripState(-58, 9, 79, 4_010, false))

    private fun show() = ui.setContent {
        CompositionLocalProvider(LocalV1Heading provides { _: Boolean -> V1Heading(0f, false) },
            LocalDensity provides Density(LocalDensity.current.density, font)) {
            TrailTheme(look) { Surface { Box(Modifier.width(width.dp).testTag("strip")) { V1StatusStrip(state, showBuildLabel = false) } } }
        }
    }

    @Test fun theVoltageIsBesideThePercentageAndSpoken() {
        show()
        ui.onNodeWithText("79% · 4.01 V", useUnmergedTree = true).assertExists()
        ui.onNodeWithContentDescription("Device battery 79 percent, 4.01 volts").assertExists()
        state = stripState(-58, 9, 79, 4_010, true)
        ui.waitForIdle()
        ui.onNodeWithContentDescription("Device battery 79 percent, 4.01 volts; external power").assertExists()
        // No reading: as before.
        state = stripState(-58, 9, null, null, false)
        ui.waitForIdle()
        ui.onNodeWithContentDescription("Device battery unavailable").assertExists()
        ui.onAllNodes(hasText(" V", substring = true), useUnmergedTree = true).assertCountEquals(0)
    }

    @Test fun nothingIsCutOffWithTheLongestValuesAtAnyTextSize() {
        state = stripState(-100, 99, 100, 4_400, true)
        show()
        val noNeedle = mutableListOf<String>()
        for (l in listOf(MeshTrailLook.DARK, MeshTrailLook.LIGHT)) for (w in listOf(320, 360, 411)) for (f in listOf(1f, 1.15f, 1.3f, 1.5f, 1.8f, 2f)) {
            look = l; width = w; font = f
            ui.waitForIdle()
            val at = "$l, $w dp, text $f"
            if (ui.onAllNodesWithContentDescription("North is ahead").fetchSemanticsNodes().isEmpty()) noNeedle += at
            val strip = ui.onNodeWithTag("strip").fetchSemanticsNode().boundsInRoot
            val texts = ui.onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult), useUnmergedTree = true)
                .fetchSemanticsNodes()
            val shown = texts.map { node ->
                val layout = mutableListOf<TextLayoutResult>()
                node.config[SemanticsActions.GetTextLayoutResult].action?.invoke(layout)
                val text = layout.single().layoutInput.text.text
                assertEquals("$text in one line at $at", 1, layout.single().lineCount)
                // The text's own width against the room it was given. The overflow flags read here belong to a layout
                // made again for semantics, with the widest room allowed, so they say "overflow" for whole texts too.
                val needs = layout.single().let { it.getLineRight(0) - it.getLineLeft(0) }
                assertTrue("$text whole at $at: needs $needs, has ${node.size.width}", needs <= node.size.width + 1)
                assertTrue("$text inside at $at", node.boundsInRoot.right <= strip.right - 1 && node.boundsInRoot.width > 0)
                text
            }
            assertTrue("$shown at $at", shown.any { "4.40 V" in it } && "↓" in shown && "+" in shown && "99" in shown)
            val row = texts.map { it.boundsInRoot }.sortedBy { it.left }
            assertTrue("arrows last at $at", row.last().right <= strip.right - 11 * ui.density.density)
        }
        // The needle gives way only here.
        assertEquals(listOf("LIGHT, 320 dp, text 2.0"), noNeedle)
    }
}
