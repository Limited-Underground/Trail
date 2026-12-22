package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Column
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performImeAction
import androidx.compose.ui.test.performTextReplacement
import io.github.nbjelanovic.otprotocol.CompanionActionRejectReason
import io.github.nbjelanovic.otprotocol.CompanionActionRequest
import io.github.nbjelanovic.otprotocol.CompanionEnrollmentRole
import io.github.nbjelanovic.otprotocol.CompanionPairingResult
import io.github.nbjelanovic.otprotocol.CompanionPairingState
import io.github.nbjelanovic.otprotocol.CompanionPairingReason
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w411dp-h891dp")
class V1BoardPairingUiTest {
    @get:Rule val ui = createComposeRule()
    private val state = mutableStateOf<BoardPairingState?>(BoardPairingState.Available)
    private var submitted: CompanionActionRequest? = null
    private var now = 100L

    private fun show() {
        ui.setContent {
            MaterialTheme {
                Column {
                    state.value?.let { status ->
                        V1BoardPairingPanel(status, generateCode = { 42 }, clockMillis = { now }) {
                            submitted = it
                            state.value = BoardPairingState.Waiting
                            true
                        }
                    }
                }
            }
        }
    }

    @Test fun startCodeStaysVisibleUntilThePairingWindowEnds() {
        show()
        ui.onNodeWithText("Start pairing").performClick()
        ui.onNodeWithText("000042").assertExists()
        ui.runOnIdle { assertNull(submitted) }
        ui.onNodeWithText("Send to my device").performClick()
        ui.onNodeWithText("000042").assertExists()
        ui.onNodeWithText("Waiting for your device to answer.").assertExists()
        ui.runOnIdle {
            assertEquals(CompanionEnrollmentRole.INITIATOR, submitted?.enrollmentRole)
            assertEquals(42, submitted?.pairingCode)
        }

        ui.runOnIdle { state.value = BoardPairingState.Ready(now + BOARD_PAIRING_WINDOW_MILLIS) }
        ui.onNodeWithText("Pairing window: 5:00 left").assertExists()  // D-110
        ui.onNodeWithText(BOARD_PAIRING_WINDOW_NOTE).assertExists()  // I-056
        ui.onNodeWithText("000042").assertExists()
        ui.onNodeWithText("Start pairing").assertDoesNotExist()
        ui.runOnIdle { now += BOARD_PAIRING_WINDOW_MILLIS }
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText("Pairing result unavailable.").assertExists()
        ui.onNodeWithText("Check your MeshTrail device screen.").assertExists()
        ui.onNodeWithText(BOARD_PAIRING_WINDOW_NOTE).assertDoesNotExist()
        ui.onNodeWithText("000042").assertDoesNotExist()
        ui.onNodeWithText("Start pairing").assertExists()
    }

    @Test fun boardResultPreemptsCountdownAndShowsConfirmedPeerSuffix() {
        show()
        ui.onNodeWithText("Start pairing").performClick()
        ui.onNodeWithText("Send to my device").performClick()
        ui.runOnIdle { state.value = BoardPairingState.Ready(now + BOARD_PAIRING_WINDOW_MILLIS) }
        val result = CompanionPairingResult(
            CompanionPairingState.PAIRED_LOCAL, peerShortId = 0x000a,
            originExchangeId = 1, originSessionNonce = 2, revision = 1,
        )
        ui.runOnIdle { state.value = BoardPairingState.Result(result) }
        ui.onNodeWithText("Paired with device 000A").assertExists()
        ui.onNodeWithText("Saved on this device. Check the result on the other device.").assertExists()
        ui.onNodeWithText("000042").assertDoesNotExist()
        ui.onNodeWithText("Pairing window: 5:00 left").assertDoesNotExist()
        ui.runOnIdle { state.value = BoardPairingState.Result(result.copy(state = CompanionPairingState.PAIRED_BOTH)) }
        ui.onNodeWithText("Both devices paired").assertExists()
    }

    @Test fun failedNoReplyShowsCodeHintAndRetainedIncompleteBlocksAnotherAttempt() {
        val result = CompanionPairingResult(
            CompanionPairingState.FAILED, CompanionPairingReason.NO_REPLY,
            originExchangeId = 1, originSessionNonce = 2, revision = 1,
        )
        state.value = BoardPairingState.Result(result)
        show()
        ui.onNodeWithText("The other device didn't answer.").assertExists()
        ui.onNodeWithText("Bring the devices closer and check that both phones used the same pairing code.").assertExists()
        ui.runOnIdle { state.value = BoardPairingState.Result(result.copy(
            state = CompanionPairingState.INCOMPLETE, reason = CompanionPairingReason.NONE,
        ), historical = true) }
        ui.onNodeWithText("Last pairing attempt").assertExists()
        ui.onNodeWithText("Pairing incomplete.").assertExists()
        ui.onNodeWithText("Start pairing").assertDoesNotExist()
        ui.onNodeWithText("Join pairing").assertDoesNotExist()
    }

    @Test fun starterCodeClearsOnRefusalOrCancel() {
        show()
        ui.onNodeWithText("Start pairing").performClick()
        ui.onNodeWithText("Cancel").performClick()
        ui.onNodeWithText("000042").assertDoesNotExist()
        ui.runOnIdle { assertNull(submitted) }

        ui.onNodeWithText("Start pairing").performClick()
        ui.onNodeWithText("Send to my device").performClick()
        ui.onNodeWithText("000042").assertExists()
        ui.runOnIdle { state.value = BoardPairingState.Rejected(CompanionActionRejectReason.POLICY_DENIED) }
        ui.onNodeWithText("000042").assertDoesNotExist()

        ui.onNodeWithText("Start pairing").performClick()
        ui.onNodeWithText("Send to my device").performClick()
        ui.onNodeWithText("000042").assertExists()
        ui.runOnIdle { state.value = null }
        ui.onNodeWithText("000042").assertDoesNotExist()
    }

    /** I-453 (2026-12-22 bench): the keyboard hid Send to my device; its own Send key sends the code. */
    @Test fun theKeyboardsSendKeySendsAFullCode() {
        show()
        ui.onNodeWithText("Join pairing").performClick()
        val field = ui.onNodeWithText("6-digit pairing code")
        field.performTextReplacement("12345")
        field.performImeAction()
        ui.runOnIdle { assertNull(submitted) }
        field.performTextReplacement("000019")
        field.performImeAction()
        ui.runOnIdle {
            assertEquals(CompanionEnrollmentRole.RESPONDER, submitted?.enrollmentRole)
            assertEquals(19, submitted?.pairingCode)
        }
    }

    /** I-453: a request that finds the device's lane held waits for it, then says which check turned it away. */
    @Test fun aRequestWhileTheLaneIsHeldWaitsAndThenSaysWhy() {
        var accept = false
        ui.setContent { MaterialTheme { Column {
            V1BoardPairingPanel(BoardPairingState.Available, clockMillis = { ui.mainClock.currentTime }) { request ->
                if (accept) { submitted = request; true } else V1ActionRefusals.refuse(V1ActionGuard.TEXT_SENDING)
            }
        } } }
        ui.onNodeWithText("Join pairing").performClick()
        ui.onNodeWithText("6-digit pairing code").performTextReplacement("000019")
        ui.mainClock.autoAdvance = false
        ui.onNodeWithText("Send to my device").performClick()
        ui.mainClock.advanceTimeBy(100)
        ui.onNodeWithText("Waiting for your device to finish another request.").assertExists()
        ui.mainClock.advanceTimeBy(2_000)
        ui.runOnIdle { assertNull(submitted); accept = true }
        ui.mainClock.advanceTimeBy(1_000)
        ui.runOnIdle { assertEquals(19, submitted?.pairingCode) }
        ui.mainClock.advanceTimeByFrame()
        ui.onNodeWithText("Waiting for your device to finish another request.").assertDoesNotExist()
    }

    /** I-453: held for the whole wait, it says what holds the device. */
    @Test fun aRequestHeldForTheWholeWaitSaysWhatHoldsTheDevice() {
        ui.setContent { MaterialTheme { Column {
            V1BoardPairingPanel(BoardPairingState.Available, clockMillis = { ui.mainClock.currentTime }) {
                V1ActionRefusals.refuse(V1ActionGuard.TEXT_SENDING)
            }
        } } }
        ui.onNodeWithText("Join pairing").performClick()
        ui.onNodeWithText("6-digit pairing code").performTextReplacement("000019")
        ui.mainClock.autoAdvance = false
        ui.onNodeWithText("Send to my device").performClick()
        ui.mainClock.advanceTimeByFrame()
        ui.mainClock.advanceTimeBy(BOARD_PAIRING_SEND_WAIT_MS + 1_000)
        ui.onNodeWithText(boardPairingSendRefusal(V1ActionGuard.TEXT_SENDING)).assertExists()
        ui.runOnIdle { assertNull(submitted) }
    }

    @Test fun joinRequiresSixDigitsAndShowsExplicitRefusalOrDisconnect() {
        show()
        ui.onNodeWithText("Join pairing").performClick()
        val field = ui.onNodeWithText("6-digit pairing code")
        val send = ui.onNodeWithText("Send to my device")
        field.performTextReplacement("12345")
        send.assertIsNotEnabled()
        field.performTextReplacement("000000")
        send.assertIsNotEnabled()
        field.performTextReplacement("000019")
        send.assertIsEnabled().performClick()
        ui.runOnIdle {
            assertEquals(CompanionEnrollmentRole.RESPONDER, submitted?.enrollmentRole)
            assertEquals(19, submitted?.pairingCode)
            state.value = BoardPairingState.Rejected(CompanionActionRejectReason.POLICY_DENIED)
        }
        ui.onNodeWithText("Your device did not allow pairing.").assertExists()
        ui.runOnIdle { state.value = BoardPairingState.Rejected(CompanionActionRejectReason.BUSY) }
        ui.onNodeWithText("Your device already has a pairing request. Wait before trying again.").assertExists()
        ui.runOnIdle { state.value = BoardPairingState.Rejected(CompanionActionRejectReason.UNAVAILABLE) }
        ui.onNodeWithText("Your device is unavailable for pairing right now.").assertExists()
        ui.onNodeWithText("000019").assertDoesNotExist()
        ui.runOnIdle { state.value = null }
        ui.onNodeWithText("Join pairing").assertDoesNotExist()
    }
}
