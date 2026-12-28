package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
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

/** D-295, D-296 on screen: the blocked side sees an ordinary chat; the offer after Block. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1EndRemoveBlockUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)

    private val binding = CompanionDirectBinding(ByteArray(32) { (10 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })

    // D-296: Block is silent. The blocked side's chat looks like any chat whose texts do not get through:
    // its box stays usable, and nothing on screen mentions a block or a closed chat.
    @Test fun theBlockedSidesChatLooksOrdinary() {
        val unanswered = V1DirectChatEntry(
            V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding),
            listOf(V1DirectMessage(1u, false, "At the trailhead now.", null, 1_000L),
                V1DirectMessage(2u, true, "Still there?", CompanionDirectDelivery.FAILED, 1_500L)))
        ui.setContent {
            MaterialTheme {
                V1DirectConversationScreen(unanswered, V1DirectChatState(available = true),
                    onAction = { true }, onBack = {}, nowMillis = { 2_000L }, choices = listOf("On my way"),
                    draft = "Hello?", onDraftChange = {}, connected = true, personName = "Ana")
            }
        }
        ui.onNodeWithText("At the trailhead now.").assertExists()
        ui.onNodeWithText("Failed sending. Will retry.", substring = true).assertExists()
        ui.onNodeWithText("Queue").assertIsEnabled()  // D-428: the one above still waits
        ui.onAllNodesWithText("can't send messages", substring = true, ignoreCase = true).fetchSemanticsNodes().let {
            assertTrue("no greyed box", it.isEmpty())
        }
        ui.onAllNodesWithText("block", substring = true, ignoreCase = true).fetchSemanticsNodes().let {
            assertTrue("never mentions a block", it.isEmpty())
        }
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
