package io.github.nbjelanovic.otclient

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshots.Snapshot
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotDisplayed
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionApprovalKind
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/**
 * I-327, 2026-12-11 bench: on the Device screen the Pair two devices card sat below the visible area (its Cancel
 * and the Approve card). Host Compose only; no phone or device.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1BoardPairingInViewTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val now = 1_000_000L
    private val ready = BoardPairingState.Ready(now + 120_000L, exchangeId = 41, sessionNonce = 77)
    private val slot = CompanionDirectResult.ApprovalSlot(
        ByteArray(16) { (0xa1 + it).toByte() }, CompanionApprovalKind.BOARD_PAIR, 100_000u,
        ByteArray(32) { (0x01 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() }, ByteArray(32),
    )
    private var state by mutableStateOf<BoardPairingState>(BoardPairingState.Available)
    private var approval by mutableStateOf<CompanionDirectResult.ApprovalSlot?>(null)
    private val directActions = mutableListOf<V1DirectAction>()
    private lateinit var scroll: ScrollState

    private fun render() {
        compose.mainClock.autoAdvance = false
        compose.setContent {
            MaterialTheme {
                scroll = rememberScrollState()
                // The Device screen: the connection and status cards above, settings below.
                Column(Modifier.fillMaxSize().verticalScroll(scroll)) {
                    Spacer(Modifier.height(1_200.dp))
                    V1BoardPairingPanel(state, clockMillis = { now }, approval = approval,
                        onDirectAction = { directActions += it; true }) { true }
                    Spacer(Modifier.height(1_200.dp))
                }
            }
        }
        frame()
    }

    private fun frame(millis: Long = 100) {
        Snapshot.sendApplyNotifications()
        compose.mainClock.advanceTimeBy(millis)
    }

    @Test fun theAttemptAndThenItsApproveCardComeIntoView() {
        render()
        compose.onNodeWithText("Start pairing").assertIsNotDisplayed()

        // Send to my device: the device takes the request; Keep the devices close and Cancel come into view.
        state = BoardPairingState.Waiting
        frame()
        state = ready
        frame(1_000)
        compose.onNodeWithText("Cancel").assertIsDisplayed()

        // The person scrolls away; the devices find each other: the Approve card comes into view.
        scroll.dispatchRawDelta(-10_000f)
        frame()
        compose.onNodeWithText("Cancel").assertIsNotDisplayed()
        approval = slot
        frame(1_000)
        compose.onNodeWithText("Approve").assertIsDisplayed()
        compose.onNodeWithText("Approve the other device").assertIsDisplayed()

        // Watching is asked again once the device answered the request (the first ask goes while it is out).
        assertTrue(directActions.count { it == V1DirectAction.WatchApprovals(true) } >= 2)
    }
}
