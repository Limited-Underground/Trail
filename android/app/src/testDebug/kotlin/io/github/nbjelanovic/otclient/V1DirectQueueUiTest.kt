package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextReplacement
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** D-428: the queue on a private chat's screen. Host Compose only; no phone or device. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1DirectQueueUiTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val binding = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })
    private val help = V1DirectChatRules.assistanceLabel
    private fun sent(id: UInt, text: String, delivery: CompanionDirectDelivery?, onPhone: Boolean = false) =
        V1DirectMessage(id, true, text, delivery, 1_000L * id.toLong(), 3uL, onPhone = onPhone)
    private fun entry(messages: List<V1DirectMessage>) =
        V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding), messages)

    private var messages by mutableStateOf(emptyList<V1DirectMessage>())
    private var draft by mutableStateOf("Hello")
    private val actions = mutableListOf<V1DirectAction>()
    private var accept = true
    private var now = 10_000L
    private fun show() = compose.setContent {
        MaterialTheme {
            val chat = entry(messages)
            V1DirectConversationScreen(chat, V1DirectChatState(available = true, chats = listOf(chat)),
                onAction = { actions += it; accept }, onBack = {}, nowMillis = { now },
                choices = listOf("On my way", help), draft = draft, onDraftChange = { draft = it })
        }
    }

    @Test fun theButtonSaysSendThenQueueThenQueueIsFull() {
        show()
        compose.onNodeWithText("Send").assertIsEnabled()
        compose.onNodeWithContentDescription("Send: On my way").assertIsEnabled()

        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.QUEUED))
        compose.onNodeWithText("Send").assertDoesNotExist()
        compose.onNodeWithText("Queue").assertIsEnabled()
        compose.onNodeWithContentDescription("Queue: On my way").assertIsEnabled()
        compose.onNodeWithContentDescription("Send: $help").assertIsEnabled()

        messages = messages + (2u..11u).map { sent(it, "Text $it", null, onPhone = true) }
        compose.onNodeWithText("Queue").assertIsNotEnabled()
        compose.onNodeWithText("Queue is full").assertExists()
        compose.onNodeWithContentDescription("Queue: On my way").assertIsNotEnabled()
        compose.onNodeWithContentDescription("Send: $help").assertIsEnabled()

        messages = messages.map { it.copy(delivery = CompanionDirectDelivery.COLLECTED, onPhone = false) }
        compose.onNodeWithText("Send").assertIsEnabled()
    }

    @Test fun onlyAQueuedMessageOffersEditAndDelete() {
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.QUEUED), sent(2u, "At the bridge", null, onPhone = true))
        show()
        compose.onNodeWithText("Queued", substring = true).assertExists()
        compose.onNodeWithContentDescription("Edit: Leaving now").assertDoesNotExist()
        compose.onNodeWithContentDescription("Delete: Leaving now").assertDoesNotExist()
        compose.onNodeWithContentDescription("Delete: At the bridge").performClick()
        assertEquals(listOf(V1DirectAction.DeleteQueued(binding, 2u)), actions)
        // The one on its way may go only while it is failing.
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.FAILED))
        compose.onNodeWithContentDescription("Edit: Leaving now").assertDoesNotExist()
        compose.onNodeWithContentDescription("Delete: Leaving now").performClick()
        compose.onNodeWithText("It may already have arrived. Deleting it only stops sending it again.").assertExists()
        compose.onNodeWithText("Cancel").performClick()
        assertEquals(1, actions.size)
        compose.onNodeWithContentDescription("Delete: Leaving now").performClick()
        compose.onNode(hasText("Delete") and hasAnyAncestor(isDialog())).performClick()
        assertEquals(V1DirectAction.DeleteQueued(binding, 1u), actions.last())
        // It arrived while the question was open: nothing is left to delete.
        compose.onNodeWithContentDescription("Delete: Leaving now").performClick()
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.COLLECTED))
        compose.onNodeWithText("Delete this message?").assertDoesNotExist()
        assertEquals(2, actions.size)
    }

    @Test fun aMessageTheirPhoneDoesNotCollectOffersDeleteAfterAMinute() {
        val at = now
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.DELIVERED).copy(reachedAtMillis = at))
        show()
        compose.onNodeWithContentDescription("Delete: Leaving now").assertDoesNotExist()
        now = at + DIRECT_NO_ANSWER_MILLIS
        compose.mainClock.advanceTimeBy(DIRECT_NO_ANSWER_MILLIS + 1_000)
        compose.onNodeWithText("Sending…", substring = true).assertExists()
        compose.onNodeWithContentDescription("Delete: Leaving now").performClick()
        compose.onNodeWithText("It may already have arrived. Deleting it only stops sending it again.").assertExists()
        assertTrue(actions.isEmpty())
        compose.onNode(hasText("Delete") and hasAnyAncestor(isDialog())).performClick()
        assertEquals(listOf(V1DirectAction.DeleteQueued(binding, 1u)), actions)
    }

    @Test fun editingChangesTheQueuedMessageAndKeepsTheDraft() {
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.QUEUED), sent(2u, "At the bridge", null, onPhone = true))
        show()
        compose.onNodeWithContentDescription("Edit: At the bridge").performClick()
        compose.onNodeWithText("Edit queued message").assertExists()
        compose.onNode(hasSetTextAction()).performTextReplacement("At the old bridge")
        compose.onNodeWithText("Save").performClick()
        assertEquals(listOf(V1DirectAction.EditQueued(binding, 2u, "At the old bridge")), actions)
        compose.onNodeWithText("Edit queued message").assertDoesNotExist()
        assertEquals("Hello", draft)
    }

    @Test fun aMessageThatWentWhileBeingChangedSaysSoAndKeepsTheNewWords() {
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.QUEUED), sent(2u, "At the bridge", null, onPhone = true))
        draft = ""
        show()
        compose.onNodeWithContentDescription("Edit: At the bridge").performClick()
        compose.onNode(hasSetTextAction()).performTextReplacement("At the old bridge")
        messages = listOf(messages[0].copy(delivery = CompanionDirectDelivery.COLLECTED), messages[1].copy(onPhone = false))
        compose.onNodeWithText("This message was already being sent, so it wasn't changed.").assertExists()
        compose.runOnIdle { assertEquals("At the old bridge", draft); assertTrue(actions.isEmpty()) }
    }
}
