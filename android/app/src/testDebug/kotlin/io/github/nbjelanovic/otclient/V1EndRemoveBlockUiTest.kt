package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-295 on screen: the greyed text box of a closed chat (no mention of a block) and the offer after Block. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1EndRemoveBlockUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)

    private val binding = CompanionDirectBinding(ByteArray(32) { (10 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })
    private fun chat(state: CompanionDirectState, generation: ULong) = V1DirectChatEntry(
        V1DirectConversation(0, state, generation, binding),
        listOf(V1DirectMessage(1u, false, "At the trailhead now.", null, 1_000L)))

    @Test fun aClosedChatKeepsItsMessagesWithTheTextBoxGreyed() {
        ui.setContent {
            MaterialTheme {
                V1DirectConversationScreen(chat(CompanionDirectState.CLOSED, 0uL), V1DirectChatState(available = true),
                    onAction = { true }, onBack = {}, nowMillis = { 2_000L }, choices = listOf("On my way"),
                    draft = "", onDraftChange = {}, connected = true, personName = "Ana")
            }
        }
        ui.onNodeWithText("At the trailhead now.").assertExists()
        ui.onNodeWithTag(V1_DIRECT_TEXT_BOX_TAG).assertIsNotEnabled()
        ui.onNodeWithText("You can't send messages in this chat").assertExists()
        ui.onNodeWithText("Send").assertIsNotEnabled()
        ui.onAllNodesWithText("block", substring = true, ignoreCase = true).fetchSemanticsNodes().let {
            assertTrue("a closed chat never mentions a block", it.isEmpty())
        }
    }

    @Test fun aReadyChatsTextBoxStaysOpen() {
        ui.setContent {
            MaterialTheme {
                V1DirectConversationScreen(chat(CompanionDirectState.READY, 3uL), V1DirectChatState(available = true),
                    onAction = { true }, onBack = {}, nowMillis = { 2_000L }, choices = emptyList(),
                    draft = "", onDraftChange = {}, connected = true)
            }
        }
        ui.onNodeWithTag(V1_DIRECT_TEXT_BOX_TAG).assertIsEnabled()
        ui.onNodeWithText("You can't send messages in this chat").assertDoesNotExist()
    }

    @Test fun afterBlockOneTapEachThenDone() {
        val taps = mutableListOf<String>()
        ui.setContent {
            MaterialTheme {
                V1AfterBlockDialog(hide = true, contactsOnly = true,
                    onHide = { taps += "hide"; true }, onContactsOnly = { taps += "contacts"; true }, onDone = { taps += "done" })
            }
        }
        ui.onNodeWithText(V1AfterBlockText.HIDE).assertExists()
        ui.onNodeWithText(V1AfterBlockText.ONLY_CONTACTS).assertExists()
        ui.onNode(hasText(V1AfterBlockText.HIDE_BUTTON) and hasAnyAncestor(isDialog())).performClick()
        ui.onNode(hasText(V1AfterBlockText.HIDE_BUTTON) and hasAnyAncestor(isDialog())).assertIsNotEnabled()
        ui.onNode(hasText(V1AfterBlockText.ONLY_CONTACTS_BUTTON) and hasAnyAncestor(isDialog())).performClick()
        ui.onNode(hasText(V1AfterBlockText.DONE) and hasAnyAncestor(isDialog())).performClick()
        assertEquals(listOf("hide", "contacts", "done"), taps)
    }

    @Test fun afterBlockOffersOnlyWhatIsStillOff() {
        val done = mutableListOf<Boolean>()
        ui.setContent {
            MaterialTheme {
                V1AfterBlockDialog(hide = false, contactsOnly = true, onHide = { true }, onContactsOnly = { true },
                    onDone = { done += true })
            }
        }
        ui.onNodeWithText(V1AfterBlockText.HIDE).assertDoesNotExist()
        ui.onNodeWithText(V1AfterBlockText.ONLY_CONTACTS).assertExists()
        assertTrue(done.isEmpty())
    }

    @Test fun nothingLeftToOfferClosesAtOnce() {
        val done = mutableListOf<Boolean>()
        ui.setContent {
            MaterialTheme {
                V1AfterBlockDialog(hide = false, contactsOnly = false, onHide = { true }, onContactsOnly = { true },
                    onDone = { done += true })
            }
        }
        ui.waitForIdle()
        ui.onNodeWithText(V1AfterBlockText.TITLE).assertDoesNotExist()
        assertEquals(1, done.size)
    }
}
