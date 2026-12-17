package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import io.github.nbjelanovic.otprotocol.CompanionRequestAnswer
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-415 (2026-12-17 pm bench): a chat request the device holds shows on Messages with Accept, Not now and Mute. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h640dp-port")
class V1ChatRequestCardUiTest {
    @get:Rule val ui = createComposeRule()

    @Test fun theCardShowsTheClaimedNameAndEachButtonAnswersIt() {
        val actions = mutableListOf<V1DirectAction>()
        val card = V1ChatRequestCard(7u, "camp a")
        ui.setContent {
            MaterialTheme {
                V1MessagesScreen(connectionStatus = "Connected", onConnect = {},
                    directChat = V1DirectChatState(available = true, requests = listOf(card)),
                    onDirectAction = { actions += it; true }, connected = true)
            }
        }
        ui.onNodeWithText("Someone using the name camp a wants to chat").assertExists()
        ui.onNodeWithText("Not now").performClick()
        ui.onNodeWithText("Mute").performClick()
        ui.onNodeWithText("Accept").performClick()
        assertEquals(listOf(
            V1DirectAction.AnswerRequest(card, CompanionRequestAnswer.NOT_NOW),
            V1DirectAction.AnswerRequest(card, CompanionRequestAnswer.MUTE),
            V1DirectAction.AnswerRequest(card, CompanionRequestAnswer.ACCEPT),
        ), actions)
    }
}
