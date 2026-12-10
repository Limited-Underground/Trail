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

/** I-267: Cancel on the Pair two devices screen. Host Compose only; no phone or device. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1BoardPairingCancelTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val now = 1_000_000L
    private val deadline = now + BOARD_PAIRING_WINDOW_MILLIS - 6_000L
    private val ready = BoardPairingState.Ready(deadline, exchangeId = 41, sessionNonce = 77)
    private val slot = CompanionDirectResult.ApprovalSlot(
        ByteArray(16) { (0xa1 + it).toByte() }, CompanionApprovalKind.BOARD_PAIR, 200_000u,
        ByteArray(32) { (0x01 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() }, ByteArray(32),
    )
    private var state by mutableStateOf<BoardPairingState>(ready)
    private var approval by mutableStateOf<CompanionDirectResult.ApprovalSlot?>(null)
    /** What the runtime keeps (process memory), as `V1DirectChatState.boardPairCancel`. */
    private var runtimeCancel by mutableStateOf<V1BoardPairCancel?>(null)
    private var shown by mutableStateOf(true)
    private var runtimeTakesCancel = true
    private val directActions = mutableListOf<V1DirectAction>()

    private fun onDirect(action: V1DirectAction): Boolean {
        directActions += action
        if (action is V1DirectAction.CancelBoardPair) {
            if (!runtimeTakesCancel) return false
            runtimeCancel = action.attempt
        }
        return true
    }

    private fun render() {
        compose.mainClock.autoAdvance = false
        compose.setContent {
            MaterialTheme {
                Column {
                    if (shown) V1BoardPairingPanel(
                        state,
                        clockMillis = { now },
                        approval = approval,
                        onDirectAction = ::onDirect,
                        boardPairCancel = runtimeCancel,
                    ) { true }
                }
            }
        }
        frame()
    }

    private fun frame() {
        Snapshot.sendApplyNotifications()
        compose.mainClock.advanceTimeBy(100)
    }

    private fun result(state: CompanionPairingState, reason: CompanionPairingReason, exchange: Long = 41) =
        BoardPairingState.Result(CompanionPairingResult(state, reason = reason,
            originExchangeId = exchange, originSessionNonce = 77, revision = 3))

    @Test fun waitingScreenCancelIsHandedToTheRuntimeForThisAttempt() {
        render()
        compose.onNodeWithText("Keep the devices close.", substring = true).assertIsDisplayed()
        compose.onNodeWithText("Cancel").performClick()
        frame()

        assertEquals(listOf(V1BoardPairCancel(41, 77, deadline)),
            directActions.filterIsInstance<V1DirectAction.CancelBoardPair>().map { it.attempt })
        compose.onNodeWithText("Pairing cancelled on this phone.").assertIsDisplayed()
        compose.onNodeWithText("This phone won't approve the other device", substring = true).assertIsDisplayed()
        compose.onNodeWithText("Cancel").assertDoesNotExist()
        compose.onNodeWithText("Start pairing").assertDoesNotExist()
        // The panel never answers the device itself: the runtime does, on screen or not.
        assertTrue(directActions.none { it is V1DirectAction.Reject || it is V1DirectAction.Approve })
    }

    @Test fun leavingAndComingBackKeepsTheCancelAndNoApproveCardAppears() {
        render()
        compose.onNodeWithText("Cancel").performClick()
        frame()
        // The person leaves the screen (a new composition later: another tab, or the Activity was recreated).
        shown = false
        frame()
        compose.onNodeWithText("Pair two devices").assertDoesNotExist()
        shown = true
        frame()
        compose.onNodeWithText("Pairing cancelled on this phone.").assertIsDisplayed()
        compose.onNodeWithText("Keep the devices close.", substring = true).assertDoesNotExist()

        // The devices meet later: still no Approve card for the cancelled attempt.
        approval = slot
        frame()
        compose.onNodeWithText("Approve").assertDoesNotExist()
        compose.onNodeWithText("Approve the other device").assertDoesNotExist()
        compose.onNodeWithText("Pairing cancelled on this phone.").assertIsDisplayed()
        assertTrue(directActions.none { it is V1DirectAction.Approve })
    }

    @Test fun approvalCardCancelUsesTheSameRuntimePath() {
        approval = slot
        render()
        compose.onNodeWithText("Approve the other device").assertIsDisplayed()
        compose.onNodeWithText("Cancel").performClick()
        frame()
        assertEquals(1, directActions.count { it is V1DirectAction.CancelBoardPair })
        compose.onNodeWithText("Pairing cancelled on this phone.").assertIsDisplayed()
        compose.onNodeWithText("Approve").assertDoesNotExist()
    }

    @Test fun aRefusedCancelSaysSoPlainly() {
        runtimeTakesCancel = false
        render()
        compose.onNodeWithText("Cancel").performClick()
        frame()
        compose.onNodeWithText("Couldn't cancel on this phone.", substring = true).assertIsDisplayed()
        compose.onNodeWithText("Pairing cancelled on this phone.").assertDoesNotExist()
    }

    @Test fun onlyTheCancelledAttemptsOwnEndIsCalledCancelled() {
        render()
        compose.onNodeWithText("Cancel").performClick()
        frame()

        // The attempt failed for its own reason before the device took the Reject: the real reason shows.
        state = result(CompanionPairingState.FAILED, CompanionPairingReason.NO_REPLY)
        frame()
        compose.onNodeWithText("The other device didn't answer.").assertIsDisplayed()
        compose.onNodeWithText("Pairing was cancelled.").assertDoesNotExist()

        // Another attempt's failure keeps its reason even after the Reject was taken.
        runtimeCancel = runtimeCancel?.copy(rejected = true)
        state = result(CompanionPairingState.FAILED, CompanionPairingReason.TIMED_OUT, exchange = 40)
        frame()
        compose.onNodeWithText("Pairing timed out.").assertIsDisplayed()

        // This attempt's end after the device took the Reject.
        state = result(CompanionPairingState.FAILED, CompanionPairingReason.TIMED_OUT)
        frame()
        compose.onNodeWithText("Pairing was cancelled.").assertIsDisplayed()
        compose.onNodeWithText("Pairing timed out.").assertDoesNotExist()
        compose.onNodeWithText("Start pairing").assertIsDisplayed()
    }

    @Test fun aCancelledAttemptThatRunsOutSaysCancelled() {
        var clock = now
        compose.mainClock.autoAdvance = false
        compose.setContent {
            MaterialTheme {
                Column {
                    V1BoardPairingPanel(state, clockMillis = { clock }, approval = null,
                        onDirectAction = ::onDirect, boardPairCancel = runtimeCancel) { true }
                }
            }
        }
        frame()
        compose.onNodeWithText("Cancel").performClick()
        clock = deadline
        compose.mainClock.advanceTimeBy(2_000)
        compose.onNodeWithText("Pairing was cancelled.").assertIsDisplayed()
        compose.onNodeWithText("Pairing result unavailable.").assertDoesNotExist()
    }
}
