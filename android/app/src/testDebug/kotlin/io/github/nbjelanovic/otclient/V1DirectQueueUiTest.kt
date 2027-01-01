package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.click
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.isPopup
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.longClick
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.test.performTouchInput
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
    /** The message's menu, not the quick messages' Edit, which has a spoken name of its own. */
    private val menuEdit = androidx.compose.ui.test.hasText("Edit") and
        !androidx.compose.ui.test.hasContentDescription("Edit quick messages")
    private fun sent(id: UInt, text: String, delivery: CompanionDirectDelivery?, onPhone: Boolean = false) =
        V1DirectMessage(id, true, text, delivery, 1_000L * id.toLong(), 3uL, onPhone = onPhone)
    private fun entry(messages: List<V1DirectMessage>) =
        V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding), messages)

    private var messages by mutableStateOf(emptyList<V1DirectMessage>())
    private var draft by mutableStateOf("Hello")
    private val actions = mutableListOf<V1DirectAction>()
    private var accept = true
    private fun show() = compose.setContent {
        MaterialTheme {
            val chat = entry(messages)
            V1DirectConversationScreen(chat, V1DirectChatState(available = true, chats = listOf(chat)),
                onAction = { actions += it; accept }, onBack = {}, nowMillis = { 10_000L },
                choices = listOf("On my way", "Camp here", help), draft = draft, onDraftChange = { draft = it })
        }
    }

    /** What a screen reader offers for the message. */
    private fun offered(text: String) = compose.onNodeWithText(text).fetchSemanticsNode().config
        .getOrNull(SemanticsActions.CustomActions).orEmpty().map { it.label }

    /** I-601: a long press, then the menu. */
    private fun choose(action: String, text: String) {
        compose.onNodeWithText(text).performTouchInput { longClick() }
        compose.onNode(hasText(action) and hasAnyAncestor(isPopup())).performClick()
    }

    @Test fun nothingShowsUnderAQueuedMessageAndALongPressOpensTheMenu() {
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.QUEUED), sent(2u, "At the bridge", null, onPhone = true))
        show()
        compose.onNode(menuEdit).assertDoesNotExist()
        compose.onNodeWithText("Delete").assertDoesNotExist()
        // One that can't be changed any more doesn't react.
        compose.onNodeWithText("Leaving now").performTouchInput { longClick() }
        compose.onNodeWithText("Delete").assertDoesNotExist()
        compose.onNodeWithText("At the bridge").performTouchInput { click() }
        compose.onNodeWithText("Delete").assertDoesNotExist()
        val spoken = compose.onNodeWithText("At the bridge").fetchSemanticsNode().config
        assertEquals("Edit or delete", spoken[SemanticsActions.OnLongClick].label)
        assertEquals(listOf("Edit", "Delete"), offered("At the bridge"))
        compose.onNodeWithText("At the bridge").performTouchInput { longClick() }
        compose.onNode(menuEdit).assertExists()
        compose.onNodeWithText("Delete").assertExists()
        // It goes out while the menu is open: the menu closes, and nothing was changed.
        messages = listOf(messages[0].copy(delivery = CompanionDirectDelivery.COLLECTED),
            messages[1].copy(onPhone = false, delivery = CompanionDirectDelivery.QUEUED))
        compose.onNode(menuEdit).assertDoesNotExist()
        compose.onNodeWithText("Delete").assertDoesNotExist()
        compose.runOnIdle { assertTrue(actions.isEmpty()) }
    }

    @Test fun theMenuNeverMovesToAnotherMessage() {
        messages = listOf(sent(1u, "Leaving now", null, onPhone = true), sent(2u, "At the bridge", null, onPhone = true),
            sent(3u, "Back by six", null, onPhone = true))
        show()
        compose.onNodeWithText("At the bridge").performTouchInput { longClick() }
        compose.onNodeWithText("Delete").assertExists()
        // The first one is gone, so another message stands where the menu was opened.
        messages = messages.drop(1)
        compose.onNodeWithText("Delete").assertDoesNotExist()
        choose("Delete", "Back by six")
        assertEquals(listOf(V1DirectAction.DeleteQueued(binding, 3u)), actions)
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
        compose.onNodeWithContentDescription("Queue: Camp here").assertIsNotEnabled()
        // D-557: an answer to a call is never refused for a full queue.
        compose.onNodeWithContentDescription("Queue: On my way").assertIsEnabled()
        compose.onNodeWithContentDescription("Send: $help").assertIsEnabled()

        messages = messages.map { it.copy(delivery = CompanionDirectDelivery.COLLECTED, onPhone = false) }
        compose.onNodeWithText("Send").assertIsEnabled()
    }

    @Test fun onlyAQueuedMessageOffersEditAndDelete() {
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.QUEUED), sent(2u, "At the bridge", null, onPhone = true))
        show()
        compose.onNodeWithText("Queued", substring = true).assertExists()
        assertEquals(emptyList<String>(), offered("Leaving now"))
        choose("Delete", "At the bridge")
        assertEquals(listOf(V1DirectAction.DeleteQueued(binding, 2u)), actions)
        // The one on its way may go only while it is failing.
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.FAILED))
        assertEquals(listOf("Delete"), offered("Leaving now"))
        choose("Delete", "Leaving now")
        compose.onNodeWithText("It may already have arrived. Deleting it only stops sending it again.").assertExists()
        compose.onNodeWithText("Cancel").performClick()
        assertEquals(1, actions.size)
        choose("Delete", "Leaving now")
        compose.onNode(hasText("Delete") and hasAnyAncestor(isDialog())).performClick()
        assertEquals(V1DirectAction.DeleteQueued(binding, 1u), actions.last())
        // It arrived while the question was open: nothing is left to delete.
        choose("Delete", "Leaving now")
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.COLLECTED))
        compose.onNodeWithText("Delete this message?").assertDoesNotExist()
        assertEquals(2, actions.size)
    }

    @Test fun editingChangesTheQueuedMessageAndKeepsTheDraft() {
        messages = listOf(sent(1u, "Leaving now", CompanionDirectDelivery.QUEUED), sent(2u, "At the bridge", null, onPhone = true))
        show()
        choose("Edit", "At the bridge")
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
        choose("Edit", "At the bridge")
        compose.onNode(hasSetTextAction()).performTextReplacement("At the old bridge")
        messages = listOf(messages[0].copy(delivery = CompanionDirectDelivery.COLLECTED), messages[1].copy(onPhone = false))
        compose.onNodeWithText("This message was already being sent, so it wasn't changed.").assertExists()
        compose.runOnIdle { assertEquals("At the old bridge", draft); assertTrue(actions.isEmpty()) }
    }
}
