package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Column
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshots.Snapshot
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createComposeRule
import io.github.nbjelanovic.otprotocol.*
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** I-267: Cancel on the Pair two devices waiting screen. Host Compose only; no phone or device. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1BoardPairingCancelTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val now = 1_000_000L
    private val deadline = now + BOARD_PAIRING_WINDOW_MILLIS - 6_000L
    private val slot = CompanionDirectResult.ApprovalSlot(
        ByteArray(16) { (0xa1 + it).toByte() }, CompanionApprovalKind.BOARD_PAIR, 200_000u,
        ByteArray(32) { (0x01 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() }, ByteArray(32),
    )
    private var state by mutableStateOf<BoardPairingState>(BoardPairingState.Ready(deadline))
    private var approval by mutableStateOf<CompanionDirectResult.ApprovalSlot?>(null)
    private val directActions = mutableListOf<V1DirectAction>()
    private val submitted = mutableListOf<CompanionActionRequest>()

    private fun render() {
        compose.mainClock.autoAdvance = false
        compose.setContent {
            MaterialTheme {
                Column {
                    V1BoardPairingPanel(
                        state,
                        clockMillis = { now },
                        approval = approval,
                        onDirectAction = { directActions += it; true },
                    ) { submitted += it; true }
                }
            }
        }
        compose.mainClock.advanceTimeBy(100)
    }

    private fun rejects() = directActions.filterIsInstance<V1DirectAction.Reject>()

    @Test fun waitingScreenOffersCancelAndRejectsTheDeviceRequestWhenItComes() {
        render()
        compose.onNodeWithText("Keep the devices close.", substring = true).assertIsDisplayed()
        compose.onNodeWithText("Pairing window:", substring = true).assertIsDisplayed()
        compose.onNodeWithText("Cancel").performClick()
        compose.mainClock.advanceTimeBy(100)

        compose.onNodeWithText("Pairing cancelled on this phone.").assertIsDisplayed()
        compose.onNodeWithText("Cancel").assertDoesNotExist()
        compose.onNodeWithText("Start pairing").assertDoesNotExist()
        assertTrue("nothing to answer before the devices find each other", rejects().isEmpty())

        // The device finds the other device and asks for approval: this phone answers Cancel at once.
        approval = slot
        Snapshot.sendApplyNotifications()
        compose.mainClock.advanceTimeBy(100)
        compose.onNodeWithText("Approve").assertDoesNotExist()
        assertEquals(1, rejects().size)
        assertSame(slot, rejects().single().slot)
        assertTrue(directActions.none { it is V1DirectAction.Approve })

        // The device's attempt ends refused: the phone says it was cancelled and offers a new start.
        approval = null
        state = BoardPairingState.Result(CompanionPairingResult(
            CompanionPairingState.FAILED, reason = CompanionPairingReason.TIMED_OUT,
            originExchangeId = 1, originSessionNonce = 2, revision = 3,
        ))
        Snapshot.sendApplyNotifications()
        compose.mainClock.advanceTimeBy(100)
        compose.onNodeWithText("Pairing was cancelled.").assertIsDisplayed()
        compose.onNodeWithText("Pairing timed out.").assertDoesNotExist()
        compose.onNodeWithText("Start pairing").assertIsDisplayed()
        assertEquals(1, rejects().size)
        assertTrue(submitted.isEmpty())
    }

    @Test fun approvalCardCancelSendsOneReject() {
        approval = slot
        render()
        compose.onNodeWithText("Approve the other device").assertIsDisplayed()
        compose.onNodeWithText("Cancel").performClick()
        compose.mainClock.advanceTimeBy(100)
        assertEquals(1, rejects().size)
        compose.onNodeWithText("Pairing cancelled on this phone.").assertIsDisplayed()
        compose.mainClock.advanceTimeBy(5_000)
        assertEquals(1, rejects().size)
    }

    @Test fun anAttemptThatEndsAfterCancelSaysCancelledNotUnavailable() {
        var clock = now
        compose.mainClock.autoAdvance = false
        compose.setContent {
            MaterialTheme {
                Column {
                    V1BoardPairingPanel(state, clockMillis = { clock }, approval = null,
                        onDirectAction = { directActions += it; true }) { true }
                }
            }
        }
        compose.mainClock.advanceTimeBy(100)
        compose.onNodeWithText("Cancel").performClick()
        clock = deadline
        compose.mainClock.advanceTimeBy(2_000)
        compose.onNodeWithText("Pairing was cancelled.").assertIsDisplayed()
        compose.onNodeWithText("Pairing result unavailable.").assertDoesNotExist()
    }
}
