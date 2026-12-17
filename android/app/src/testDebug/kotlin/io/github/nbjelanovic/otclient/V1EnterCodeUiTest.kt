package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performImeAction
import androidx.compose.ui.test.performTextInput
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-417 (2026-12-17 bench): Enter code starts fresh, and Done connects once the code is in. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h640dp-port")
class V1EnterCodeUiTest {
    @get:Rule val ui = createComposeRule()

    @Test fun anOldOutcomeIsPutAwayAndDoneConnects() {
        val actions = mutableListOf<V1DirectAction>()
        var state by mutableStateOf(V1DirectChatState(available = true,
            invite = V1DirectInvite.Ended(V1DirectOutcome.CONNECTED)))
        ui.setContent {
            MaterialTheme {
                V1DirectStartScreen(state, enterCode = true, connected = true,
                    onAction = { actions += it; if (it == V1DirectAction.DismissOutcome) state = state.copy(
                        invite = V1DirectInvite.None); true },
                    onBack = {}, onOpenChats = {})
            }
        }
        ui.waitForIdle()
        // The earlier chat's "Chat started" never shows: the screen opens on Enter code.
        assertTrue(V1DirectAction.DismissOutcome in actions)
        ui.onNodeWithText("Chat started").assertDoesNotExist()
        ui.onNodeWithText("Type their code").assertExists()
        // Done on the keyboard connects once the 6 digits are in (Connect may be under the keyboard).
        ui.onNodeWithTag(V1_DIRECT_CODE_TAG).performTextInput("123456")
        ui.onNodeWithTag(V1_DIRECT_CODE_TAG).performImeAction()
        assertEquals(V1DirectAction.EnterCode(123456), actions.last())
        // An outcome that comes while the screen is open stays on it.
        state = state.copy(invite = V1DirectInvite.Ended(V1DirectOutcome.EXPIRED))
        ui.waitForIdle()
        ui.onNodeWithText("No chat started").assertExists()
        assertEquals(1, actions.count { it == V1DirectAction.DismissOutcome })
    }

    @Test fun doneWithTooFewDigitsSendsNothing() {
        val actions = mutableListOf<V1DirectAction>()
        ui.setContent {
            MaterialTheme {
                V1DirectStartScreen(V1DirectChatState(available = true), enterCode = true, connected = true,
                    onAction = { actions += it; true }, onBack = {}, onOpenChats = {})
            }
        }
        ui.onNodeWithTag(V1_DIRECT_CODE_TAG).performTextInput("1234")
        ui.onNodeWithTag(V1_DIRECT_CODE_TAG).performImeAction()
        assertTrue(actions.none { it is V1DirectAction.EnterCode })
    }
}
