package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-324 (I-394) on screen: "Not answering since <time>" in the chat header, by itself at two minutes. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1NotAnsweringUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)

    private val binding = CompanionDirectBinding(ByteArray(32) { (10 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })

    @Test fun theHeaderSaysNotAnsweringOnceTheTextWaitedTwoMinutes() {
        val sentAt = 1_000_000L
        var now = sentAt + 60_000L
        val chat = V1DirectChatEntry(
            V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding),
            listOf(V1DirectMessage(1u, true, "Still there?", null, sentAt, generation = 3uL)),
            waitingSince = sentAt)
        ui.mainClock.autoAdvance = false
        ui.setContent {
            MaterialTheme {
                V1DirectConversationScreen(chat, V1DirectChatState(available = true),
                    onAction = { true }, onBack = {}, nowMillis = { now }, choices = listOf("On my way"),
                    draft = "", onDraftChange = {}, connected = true, personName = "Ana")
            }
        }
        ui.mainClock.advanceTimeByFrame()
        ui.onNodeWithTag(V1_NOT_ANSWERING_TAG, useUnmergedTree = true).assertDoesNotExist()
        now += 60_000L
        ui.mainClock.advanceTimeBy(61_000L)
        ui.onNodeWithTag(V1_NOT_ANSWERING_TAG, useUnmergedTree = true).assertExists()
        ui.onNodeWithText("Not answering since", substring = true, useUnmergedTree = true).assertExists()
        // The chat stays usable.
        ui.onNodeWithText("Message").assertExists()
    }
}
