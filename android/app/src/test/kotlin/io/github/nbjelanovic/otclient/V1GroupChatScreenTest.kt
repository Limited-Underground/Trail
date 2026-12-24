package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** The group chat screen's Send (I-331). Host Compose only; no phone or device. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1GroupChatScreenTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val group = V1BoardGroupSummary(0, 5uL, 1u, 0, emptyList(), distrusted = false)
    private val entry = V1GroupConversationEntry(5uL, "Trail group", group, administrator = true)
    private val statuses = CompanionQuickStatus.entries.map(V1QuickStatusComposer::label)

    @Test
    fun aGroupSendTurnedAwayAlwaysSaysWhyAndKeepsTheText() {
        // I-331: the group chat kept the text and said nothing when the app turned a Send away.
        var draft = "Camp at 6"
        var chat by mutableStateOf(V1GroupChatState(available = true))
        compose.setContent {
            MaterialTheme {
                V1GroupConversationScreen(entry, chat, onBack = {}, nowMillis = { 0L }, choices = statuses,
                    templatesReadable = true, onCustomize = {}, draft = draft, onDraftChange = { draft = it },
                    onSend = { false })
            }
        }
        compose.onNodeWithText("Send").performClick()
        compose.onNodeWithText(V1DirectChatRules.NOT_SENT).assertExists()
        assertEquals("Camp at 6", draft)
        // The app's own reason, when it gave one for this group, is shown instead.
        chat = chat.copy(notice = V1GroupSendGuard.NOT_CONNECTED.notice, noticeGroup = 5uL)
        compose.onNodeWithText(V1GroupSendGuard.NOT_CONNECTED.notice).assertExists()
        compose.onNodeWithText(V1DirectChatRules.NOT_SENT).assertDoesNotExist()
        // A notice about another group stays there.
        chat = chat.copy(noticeGroup = 6uL)
        compose.onNodeWithText(V1GroupSendGuard.NOT_CONNECTED.notice).assertDoesNotExist()
        compose.onNodeWithText(V1DirectChatRules.NOT_SENT).assertExists()
    }

    @Test
    fun aPhoneThatCannotSaveSaysNewMessagesMayNotBeKept() {
        val note = "New messages may not be kept after MeshTrail closes. Check that this phone has free storage."
        var chat by mutableStateOf(V1GroupChatState(available = true, notKept = true))
        compose.setContent {
            MaterialTheme {
                V1GroupConversationScreen(entry, chat, onBack = {}, nowMillis = { 0L }, choices = statuses,
                    templatesReadable = true, onCustomize = {}, draft = "", onDraftChange = {}, onSend = { true })
            }
        }
        compose.onNodeWithText(note).assertExists()
        chat = chat.copy(notKept = false)
        compose.onNodeWithText(note).assertDoesNotExist()
    }

    @Test
    fun quickStatusesStayOnWhileATextIsOnItsWay() {
        // I-331 (D-276): a quick status, Need assistance included, always sends; one tapped while a text is on its
        // way waits its turn. Other choices and Send wait for the text.
        val sent = mutableListOf<String>()
        compose.setContent {
            MaterialTheme {
                V1GroupConversationScreen(entry, V1GroupChatState(available = true, sending = true), onBack = {},
                    nowMillis = { 0L }, choices = listOf("On my way") + statuses, templatesReadable = true,
                    onCustomize = {}, draft = "Hello", onDraftChange = {}, onSend = { sent += it; true })
            }
        }
        statuses.forEach { compose.onNodeWithContentDescription("Send: $it").assertIsEnabled() }
        // I-334: typed texts and quick messages stay on too; they wait their turn behind the earlier request.
        compose.onNodeWithContentDescription("Send: On my way").assertIsEnabled()
        compose.onNodeWithText("Send").assertIsEnabled()
        compose.onNodeWithContentDescription("Send: Need assistance").performClick()
        compose.onNodeWithText("Send").performClick()
        assertEquals(listOf("Need assistance", "Hello"), sent)
    }
}
