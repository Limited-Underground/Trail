package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** Chats outside a group: the chat screen's controls. Host Compose only; no phone or device. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1DirectChatScreensTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val binding = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })
    private val chat = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding), emptyList())
    private val statuses = CompanionQuickStatus.entries.map(V1QuickStatusComposer::label)

    @Test
    fun quickStatusesStayOnWhileAnEarlierRequestIsOut() {
        // I-322: the person's earlier send is still on its way to the device (the state's busy).
        val sent = mutableListOf<String>()
        compose.setContent {
            MaterialTheme {
                V1DirectConversationScreen(chat, V1DirectChatState(available = true, chats = listOf(chat), busy = true),
                    onAction = { (it as? V1DirectAction.Send)?.let { s -> sent += s.text }; true }, onBack = {},
                    nowMillis = { 0L }, choices = listOf("On my way") + statuses, draft = "Hello", onDraftChange = {})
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

    @Test
    fun aSendTurnedAwayAlwaysSaysWhyAndKeepsTheText() {
        // I-330, 2026-12-11 PM bench: Send did nothing, twice; the text stayed with no word on screen.
        var draft = "after a restart from note20"
        var state by mutableStateOf(V1DirectChatState(available = true, chats = listOf(chat)))
        compose.setContent {
            MaterialTheme {
                V1DirectConversationScreen(chat, state, onAction = { false }, onBack = {}, nowMillis = { 0L },
                    choices = statuses, draft = draft, onDraftChange = { draft = it })
            }
        }
        compose.onNodeWithText("Send").performClick()
        compose.onNodeWithText(V1DirectChatRules.NOT_SENT).assertExists()
        assertEquals("after a restart from note20", draft)
        // The app's own reason, when it gave one, is shown instead.
        state = state.copy(notice = V1DirectSendGuard.CHAT_NOT_READY.notice, noticeChat = binding)
        compose.onNodeWithText(V1DirectSendGuard.CHAT_NOT_READY.notice).assertExists()
        compose.onNodeWithText(V1DirectChatRules.NOT_SENT).assertDoesNotExist()
    }

    @Test
    fun theScreenShowsThePauseTheSendPathReads() {
        // I-330: the chat entry carries the pause worked out from the chat's whole history; the screen uses it as given.
        val paused = V1DirectChatEntry(chat.conversation, emptyList(), pause = V1SendPauseState(true, false, "board b off 2"))
        compose.setContent {
            MaterialTheme {
                V1DirectConversationScreen(paused, V1DirectChatState(available = true, chats = listOf(paused)),
                    onAction = { true }, onBack = {}, nowMillis = { 0L }, choices = statuses, draft = "Hello",
                    onDraftChange = {})
            }
        }
        compose.onNodeWithText(V1SendPause.NOTICE).assertExists()
        compose.onNodeWithText("Send").assertIsNotEnabled()
        compose.onNodeWithContentDescription("Send: Need assistance").assertIsEnabled()
    }

    @Test
    fun aLeftoverHalfFinishedChatSaysWhatToDo() {
        // I-252, bench 2026-12-09: an attempt dropped after this device accepted; the chat stayed, "Waiting for the
        // other device", and nothing was ever going to finish it.
        val half = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.WAITING_FOR_PEER, 0uL, binding), emptyList())
        val other = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x61 + it).toByte() })
        val waiting = V1DirectChatRules.stateText(CompanionDirectState.WAITING_FOR_PEER)
        assertEquals(V1DirectChatRules.NOT_FINISHED, V1DirectChatRules.stateText(half, V1DirectInvite.None))
        assertEquals(V1DirectChatRules.NOT_FINISHED,
            V1DirectChatRules.stateText(half, V1DirectInvite.Ended(V1DirectOutcome.STALE)))
        // A new attempt with the same device has other keys: the old chat is still a leftover.
        assertEquals(V1DirectChatRules.NOT_FINISHED, V1DirectChatRules.stateText(half, V1DirectInvite.Finishing(other)))
        // Its own invitation is still on this phone: it really is waiting.
        assertEquals(waiting, V1DirectChatRules.stateText(half, V1DirectInvite.Finishing(binding)))
        assertEquals(waiting, V1DirectChatRules.stateText(half, V1DirectInvite.Review(binding)))
        // Every other state reads as before.
        CompanionDirectState.entries.filter { it != CompanionDirectState.WAITING_FOR_PEER }.forEach {
            val entry = V1DirectChatEntry(V1DirectConversation(0, it, 3uL, binding), emptyList())
            assertEquals(V1DirectChatRules.stateText(it), V1DirectChatRules.stateText(entry, V1DirectInvite.None))
        }
        var state by mutableStateOf(V1DirectChatState(available = true, chats = listOf(half)))
        compose.setContent {
            MaterialTheme {
                V1DirectConversationScreen(half, state, onAction = { true }, onBack = {}, nowMillis = { 0L },
                    choices = statuses, draft = "", onDraftChange = {})
            }
        }
        compose.onNodeWithText(V1DirectChatRules.NOT_FINISHED).assertExists()
        compose.onNodeWithText(waiting).assertDoesNotExist()
        compose.onNodeWithText("Send").assertIsNotEnabled()
        state = state.copy(invite = V1DirectInvite.Finishing(binding))
        compose.onNodeWithText(waiting).assertExists()
        compose.onNodeWithText(V1DirectChatRules.NOT_FINISHED).assertDoesNotExist()
    }
}
