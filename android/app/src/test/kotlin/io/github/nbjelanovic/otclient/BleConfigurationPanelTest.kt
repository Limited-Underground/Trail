package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import io.github.nbjelanovic.otprotocol.CompanionConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionNameKind
import io.github.nbjelanovic.otprotocol.CompanionNamePayload
import io.github.nbjelanovic.otprotocol.CompanionNamePayloadCodec
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionRadioState
import io.github.nbjelanovic.otprotocol.CompanionRegionPayload
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode
import java.lang.reflect.Proxy

/**
 * I-348: the setup step "Your radio region" reads the device's saved region by itself, also when the app's lane to
 * the device is held right after a connection. Host Compose only; no phone or device.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class BleConfigurationPanelTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val profile = 5
    private val nonce = 7L
    private var next = 1u
    private val sent = mutableListOf<CompanionConfigurationFrame>()
    private val regionFrames get() = sent.filter { it.kind == 6 }
    /** The app's lane to the device is held (the status read, the first chat and group polls after a connection). */
    private var laneHeld = false
    private var refusedReads = 0
    private val context = V1NameContext(1, 2, 3, 4, 5, 6, nonce.toUInt(), V1SetupLabel.create("Trail-23ABCD"),
        checkNotNull(V1SetupSessionToken.create(ByteArray(16) { 1 })))
    private var configuration by mutableStateOf(BleConfigurationState())
    private val device = BleConfigurationSession(context, { true }, { next++ }, { bytes ->
        sent += checkNotNull(CompanionConfigurationCodec.decodeFrame(bytes, profile)); true
    }, { 0u to 1 }, { configuration = it }, profile)
    private val companion = BleDiscoveredCompanion("opaque-a", "Trail-23ABCD")

    init { configuration = device.state }

    private fun session() = BleActiveSession(companion, nonce,
        CompanionStatusSnapshot(1, CompanionRadioState.UNKNOWN, CompanionGnssState.UNKNOWN,
            CompanionPowerState.UNKNOWN, CompanionPositionSharingState.STOPPED, 0),
        CompanionProtocolInfo(capabilities = 0),
        checkNotNull(GroupLocationSnapshot.authoritativeUnavailable(1, CompanionPositionSharingState.STOPPED)),
        configuration = configuration)

    /** The app's controller as the panel sees it; the region read is turned away while the lane is held. */
    private val controller = Proxy.newProxyInstance(TrailUiController::class.java.classLoader,
        arrayOf(TrailUiController::class.java)) { proxy, method, args ->
        when (method.name) {
            "getState" -> TrailAppUiState.BluetoothDevice(
                runtimeState = BleRuntimeState.Ready(session()),
                permissionState = NearbyDevicesPermissionState.GRANTED,
                permissionRequestInFlight = false,
                permissionWasDenied = false,
                authorizationState = DeviceAuthorizationUiState.None,
            )
            "readRadioRegion" -> if (laneHeld) { refusedReads++; false } else device.readRegion()
            "writeRadioRegion" -> !laneHeld && device.writeRegion(args!![0] as Int)
            "readPublicProfile" -> !laneHeld && device.readPublicProfile()
            "readDeviceName" -> !laneHeld && device.readName()
            "equals" -> proxy === args?.get(0)
            "hashCode" -> System.identityHashCode(proxy)
            "toString" -> "TestController"
            else -> if (method.returnType == java.lang.Boolean.TYPE) false else null
        }
    } as TrailUiController

    private fun named() {
        assertTrue(device.readName())
        assertTrue(device.receive(CompanionConfigurationFrame(0x86, nonce.toUInt(), sent.last().exchangeId,
            checkNotNull(CompanionNamePayloadCodec.encode(CompanionNamePayload(CompanionNameKind.SNAPSHOT, 1u, "Camp"))),
            profile)))
    }

    private fun region(exchange: UInt, kind: Int, revision: ULong, selection: Int) = assertTrue(device.receive(
        CompanionConfigurationFrame(0x88, nonce.toUInt(), exchange, checkNotNull(CompanionConfigurationCodec.encodeRegion(
            CompanionRegionPayload(kind, revision = revision, selectionId = selection))), profile)))

    private fun render() {
        compose.mainClock.autoAdvance = false
        compose.setContent {
            MaterialTheme {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    BleConfigurationPanel(session(), controller, onboarding = true)
                }
            }
        }
        settle()
    }

    private fun settle() {
        compose.waitForIdle()
        compose.mainClock.advanceTimeByFrame()
        compose.waitForIdle()
    }

    private fun waitRetry() {
        compose.mainClock.advanceTimeBy(V1SettingsRead.RETRY_MILLIS + 100)
        settle()
    }

    private fun count(text: String) = compose.onAllNodesWithText(text).fetchSemanticsNodes().size
    private fun showsTryAgain(): Boolean = count("Your device didn't answer yet.") > 0

    /** The region is known, so the panel went on to the last value (I-605: no step until that one is known too). */
    private fun assertLastValueIsRead() {
        assertEquals(1, count("Reading your device's settings…"))
        assertEquals(0, count("Step 4 of 5 · Your radio region"))
    }

    /** One node with [text], clicked (fails with the count instead of printing the whole tree). */
    private fun tap(text: String) {
        assertEquals("nodes with \"$text\"", 1, count(text))
        // The scroll animates: let the clock run for the tap only (no ask is waiting at these points).
        compose.mainClock.autoAdvance = true
        compose.onNodeWithText(text).performScrollTo().performClick()
        compose.waitForIdle()
        compose.mainClock.autoAdvance = false
    }

    @Test fun aRegionReadTurnedAwayRightAfterAConnectionIsAskedAgainByItself() {
        // 2026-12-13 bench (both phones, twice): after the erase and reconnect, board A got the status read, the name
        // read, the clock, the group read and the chat polls, but no region read until Try again about 110 s later.
        named()
        laneHeld = true
        render()
        // I-605: nothing is known of the region yet, so this is no setup step.
        compose.onNodeWithText("Reading your device's settings…").assertExists()
        assertEquals(0, compose.onAllNodesWithText("Step ", substring = true).fetchSemanticsNodes().size)
        assertEquals(1, refusedReads)
        assertTrue(regionFrames.isEmpty())
        assertFalse(showsTryAgain())

        // The status read ends; a moment later the step asks again without a tap.
        laneHeld = false
        waitRetry()
        val read = regionFrames.single()
        region(read.exchangeId, 0x81, 3u, 1)
        settle()
        assertLastValueIsRead()
        assertFalse(showsTryAgain())
    }

    @Test fun aReadTurnedAwayEveryTimeEndsInTryAgainWhichAsksAtOnce() {
        named()
        laneHeld = true
        render()
        repeat(V1SettingsRead.MAX_REFUSED) { waitRetry() }
        assertEquals(V1SettingsRead.MAX_REFUSED, refusedReads)
        assertTrue(showsTryAgain())
        compose.onNodeWithText("Save region").assertIsNotEnabled()

        laneHeld = false
        tap("Try again")
        settle()
        val read = regionFrames.single()
        region(read.exchangeId, 0x81, 3u, 1)
        settle()
        assertLastValueIsRead()
    }

    @Test fun aReadThatGotNoAnswerIsAskedOnceMoreThenTryAgainShows() {
        named()
        render()
        device.lost(regionFrames.single().exchangeId) // the runtime's 6 s answer timeout
        settle()
        assertFalse(showsTryAgain())
        waitRetry()
        assertEquals(2, regionFrames.size)
        device.lost(regionFrames.last().exchangeId)
        settle()
        waitRetry()
        assertEquals(2, regionFrames.size)
        assertTrue(showsTryAgain())

        tap("Try again")
        settle()
        assertEquals(3, regionFrames.size)
        assertFalse(showsTryAgain())
    }

    @Test fun aSavedRegionIsReadBackByItself() {
        named()
        render()
        region(regionFrames.single().exchangeId, 0x81, 0u, 0) // no region saved yet
        settle()
        tap("United States · 915 MHz (US915)")
        settle()
        compose.onNodeWithText("Save region").assertIsEnabled()
        tap("Save region")
        settle()
        val write = regionFrames.last()
        assertEquals(2, regionFrames.size)
        region(write.exchangeId, 0x82, 1u, 1) // saved; the device's answer clears the revision until read back
        settle()

        // Before I-348 the step stopped here on "Your device didn't answer yet." until Try again.
        assertEquals(3, regionFrames.size)
        assertFalse(showsTryAgain())
        region(regionFrames.last().exchangeId, 0x81, 1u, 1)
        settle()
        assertLastValueIsRead()
    }

    @Test fun theReadRulesCountOnlyReadsThatWentOut() {
        var read = V1SettingsRead()
        assertTrue(read.due); assertFalse(read.waitFirst); assertFalse(read.gaveUp)
        repeat(V1SettingsRead.MAX_REFUSED - 1) { read = read.after(asked = false) }
        assertTrue(read.due); assertTrue(read.waitFirst)
        read = read.after(asked = false)
        assertTrue(read.gaveUp)

        read = V1SettingsRead().after(asked = true)
        assertTrue(read.due); assertTrue(read.waitFirst)
        read = read.after(asked = true)
        assertTrue(read.gaveUp)
    }
}
