package io.github.nbjelanovic.otclient

import android.app.NotificationManager
import android.content.Context
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.assertIsOff
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.isToggleable
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextInput
import androidx.test.core.app.ApplicationProvider
import io.github.nbjelanovic.otprotocol.CompanionServerDirectBody
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

private const val WHO = "Private from the group. Anyone who can sign in to this server can read it and answer."

/** D-426: the chat with a group's server. Host Compose only; no phone or device. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1ServerChatScreenTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private var chat by mutableStateOf(V1ServerChat(5uL, 1u, live = true, on = true, canSend = true))
    private var connected by mutableStateOf(true)
    private var known by mutableStateOf(true)
    private var draft by mutableStateOf("")
    private val actions = mutableListOf<V1ServerChatAction>()
    private var accepts = true

    private fun text(id: Long, text: String, incoming: Boolean = true, tag: UInt = 1u,
        state: V1ServerTextState = V1ServerTextState.DELIVERED, skipped: Int = 0) =
        V1ServerMessage(id, tag, incoming, text, 0L, id.toUInt(), state, skipped = skipped)

    private fun show() = compose.setContent {
        MaterialTheme {
            V1ServerChatScreen(chat, "Lake group", known, connected, notKept = false, onAction = { actions += it; accepts },
                onBack = {}, nowMillis = { 0L }, draft = draft, onDraftChange = { draft = it })
        }
    }

    @Test fun itAlwaysSaysWhoCanReadIt() {
        show()
        compose.onNodeWithText(WHO).assertExists()
        chat = chat.copy(messages = (1L..60L).map { text(it, "Message $it") })
        compose.onNodeWithText(WHO).assertExists()
        chat = chat.copy(live = false)
        compose.onNodeWithText(WHO).assertExists()
        compose.onNodeWithText("Lake group · Server").assertExists()
        compose.onNodeWithText("Private chat with the group's server").assertExists()
    }

    @Test fun aSentTextGoesOnceAndTheDraftStaysWhenItCannot() {
        show()
        draft = "On my way"
        accepts = false
        compose.onNodeWithText("Send").performClick()
        compose.waitForIdle()
        assertEquals("On my way", draft)
        compose.onNodeWithText(V1DirectChatRules.NOT_SENT).assertExists()
        accepts = true
        compose.onNodeWithText("Send").performClick()
        compose.waitForIdle()
        assertEquals("", draft)
        assertEquals(V1ServerChatAction.Send(5uL, "On my way"), actions.last())
        compose.onNodeWithText("Message").performTextInput("ž".repeat(60))
        compose.waitForIdle()
        assertEquals("cut at 80 bytes", 40, draft.length)
        compose.onNodeWithText("80/80").assertExists()
    }

    @Test fun theUsualWordsSayWhatBecameOfAText() {
        chat = chat.copy(messages = listOf(text(1, "a", false, state = V1ServerTextState.SENDING),
            text(2, "b", false, state = V1ServerTextState.WAITING), text(3, "c", false),
            text(4, "d", false, state = V1ServerTextState.FAILED), text(5, "e", false, state = V1ServerTextState.UNKNOWN),
            text(6, "f", false, state = V1ServerTextState.NOT_SENT)))
        show()
        compose.onAllNodesWithText("Sending…").assertCountEqualsTo(2)
        compose.onAllNodesWithText("Delivered").assertCountEqualsTo(1)
        compose.onAllNodesWithText("Failed sending.").assertCountEqualsTo(3)
    }

    private fun androidx.compose.ui.test.SemanticsNodeInteractionCollection.assertCountEqualsTo(count: Int) =
        assertEquals(count, fetchSemanticsNodes().size)

    @Test fun aTextThatMayHaveArrivedIsSentAgainOnlyAfterAsking() {
        chat = chat.copy(messages = listOf(text(1, "Maybe", false, state = V1ServerTextState.FAILED),
            text(2, "Not gone", false, state = V1ServerTextState.NOT_SENT)))
        show()
        compose.onNodeWithContentDescription("Send again: Maybe").performClick()
        assertTrue(actions.none { it is V1ServerChatAction.Send })
        compose.onNodeWithText("It wasn't confirmed, so it may already have arrived.").assertExists()
        compose.onNodeWithText("Cancel").performClick()
        assertTrue(actions.none { it is V1ServerChatAction.Send })
        compose.onNodeWithContentDescription("Send again: Not gone").performClick()
        compose.waitForIdle()
        assertEquals(V1ServerChatAction.Send(5uL, "Not gone", 2L), actions.last())
        connected = false
        compose.waitForIdle()
        compose.onNodeWithContentDescription("Send again: Not gone").assertDoesNotExist()
    }

    @Test fun whyNothingCanBeWrittenIsSaid() {
        draft = "Hello"
        show()
        compose.onNodeWithText("Send").assertIsEnabled()
        known = false
        compose.onNodeWithText("Send").assertIsNotEnabled()
        known = true
        fun says(changed: V1ServerChat, words: String) {
            val before = chat
            chat = changed
            compose.onNodeWithText(words).performScrollTo().assertExists()
            if (changed.live) compose.onNodeWithText("Send").assertIsNotEnabled()
            else compose.onNodeWithText("Send").assertDoesNotExist()
            chat = before
        }
        says(chat.copy(waiting = 4), "4 messages are waiting. You can write again when one is delivered.")
        says(chat.copy(turnedOff = true, canSend = false),
            "Private messages from this server are off. You can turn them on in Chat options.")
        says(chat.copy(on = false, canSend = false), "This server doesn't take private messages now.")
        says(chat.copy(live = false, canSend = false), "This chat has ended. You can still read it.")
        connected = false
        says(chat, "Connect your device to write to this server.")
    }

    @Test fun theSwitchTurnsPrivateMessagesOffAndOn() {
        show()
        compose.onNodeWithContentDescription("Chat options").performClick()
        compose.onNode(isToggleable()).assertIsOn().performClick()
        assertEquals(V1ServerChatAction.Turn(5uL, false), actions.last())
        chat = chat.copy(wanted = false)
        compose.onNode(isToggleable()).assertIsOff()
        compose.onNodeWithText("Not on your device yet.", substring = true).assertExists()
        chat = chat.copy(turnedOff = true)
        compose.onNodeWithText("Not on your device yet.", substring = true).assertDoesNotExist()
        compose.onNodeWithText("Delete chat").assertDoesNotExist()
    }

    @Test fun anEndedChatCanBeDeletedAfterAsking() {
        chat = chat.copy(live = false, messages = listOf(text(1, "Bye")))
        show()
        compose.onNodeWithContentDescription("Chat options").performClick()
        compose.onNodeWithText("Delete chat").performClick()
        assertTrue(actions.none { it is V1ServerChatAction.Delete })
        compose.onNodeWithText("Delete").performClick()
        assertEquals(V1ServerChatAction.Delete(5uL), actions.last())
    }

    @Test fun aNewMembershipAndMissingTextsAreSaid() {
        chat = chat.copy(messages = listOf(text(1, "Old"), text(2, "New", tag = 2u), text(3, "Later", tag = 2u, skipped = 2),
            text(4, "Last", tag = 2u, skipped = 1)))
        show()
        compose.onAllNodesWithText("New chat started").assertCountEqualsTo(1)
        compose.onNodeWithText("2 earlier messages didn't arrive.").assertExists()
        compose.onNodeWithText("1 earlier message didn't arrive.").assertExists()
        assertEquals(V1ServerChatAction.Seen(5uL, 4L), actions.last { it is V1ServerChatAction.Seen })
    }

    @Test fun theListMarksTheChatAndOpensIt() {
        val state = V1ServerChatState(listOf(chat.copy(messages = listOf(text(1, "Gate 2 is open"))),
            // A server that takes no private texts, with nothing to read.
            V1ServerChat(6uL, 1u, live = true)), setOf(5uL))
        var shown by mutableStateOf(state)
        compose.setContent {
            MaterialTheme {
                V1MessagesScreen("Device connected", onConnect = {}, serverChat = shown, connected = true,
                    onServerChatAction = { actions += it; true }, nowMillis = { 0L })
            }
        }
        assertEquals(1, state.shown.size)
        compose.onAllNodesWithText("Private chat with the group's server").assertCountEqualsTo(1)
        compose.onNodeWithText("MeshTrail group · Server").assertExists()
        compose.onNodeWithContentDescription("1 unread").assertExists()
        compose.onNodeWithText("Gate 2 is open").performClick()
        compose.onNodeWithText(WHO).assertExists()
        // Deleted: back to the list.
        shown = V1ServerChatState()
        compose.waitForIdle()
        compose.onNodeWithText(WHO).assertDoesNotExist()
        compose.onNodeWithText("No conversations yet").assertExists()
    }

    @Test fun aNewTextIsNotifiedWithoutItsWordsOnTheLockScreen() {
        val context = ApplicationProvider.getApplicationContext<Context>()
        org.robolectric.Shadows.shadowOf(context as android.app.Application)
            .grantPermissions(android.Manifest.permission.POST_NOTIFICATIONS)
        val manager = context.getSystemService(NotificationManager::class.java)
        val names = AndroidV1GroupNames(context)
        fun posted() = manager.activeNotifications.filter { it.tag == AndroidV1MessageNotifications.SERVER_NOTIFICATION_TAG }
        AndroidV1MessageNotifications(context, phoneLocked = { true })
            .showServer(5uL, text(1, "Gate 2 is open"), V1BoardGroupState(), names)
        assertEquals("New message", posted().single().notification.extras.getString("android.text"))
        val open = AndroidV1MessageNotifications(context, phoneLocked = { false })
        open.showServer(5uL, text(2, "Gate 2 is open"), V1BoardGroupState(), names)
        assertTrue(posted().any { it.notification.extras.getString("android.text") == "Gate 2 is open" &&
            it.notification.extras.getString("android.title") == "MeshTrail group · Server" })
        open.clear(V1ConversationKey.Server(5uL))
        assertTrue(posted().isEmpty())
        // Nothing for the chat the person is reading.
        V1ConversationOnScreen.openKey = V1ConversationKey.Server(5uL).key
        try {
            open.showServer(5uL, text(3, "Read already"), V1BoardGroupState(), names)
        } finally {
            V1ConversationOnScreen.openKey = null
        }
        assertTrue(posted().isEmpty())
        assertEquals(V1ConversationKey.Server(5uL), V1ConversationKey.parse("server:5"))
        assertNull(V1ConversationKey.parse("server:0"))
    }

    @Test fun theChatHasItsOwnNameEverywhere() {
        show()
        compose.onNodeWithText("Lake group · Server").assertExists()
        compose.onNodeWithText("Lake group").assertDoesNotExist()
        compose.onNodeWithContentDescription("Chat options").performClick()
        compose.onNodeWithText("Lake group · Server").assertExists()
        compose.onNodeWithText("Private chat with the group's server").assertExists()
    }

    // With the real letter widths.
    @org.robolectric.annotation.GraphicsMode(org.robolectric.annotation.GraphicsMode.Mode.NATIVE)
    @Test fun aLongNameIsShortenedAndTheWordStays() {
        val titled = { name: String -> "$name · Server" }
        assertEquals("Lake · Server", V1ServerChatTitleRules.fitted("Lake", titled) { it.length <= 13 })
        assertEquals("Lak… · Server", V1ServerChatTitleRules.fitted("Lake group", titled) { it.length <= 13 })
        assertEquals("Lake… · Server", V1ServerChatTitleRules.fitted("Lake group", titled) { it.length <= 15 })
        // An emoji is kept whole or left out.
        assertEquals("La… · Server", V1ServerChatTitleRules.fitted("La\uD83D\uDE00ke", titled) { it.length <= 13 })
        assertEquals("… · Server", V1ServerChatTitleRules.fitted("Lake", titled) { false })
        val context = ApplicationProvider.getApplicationContext<Context>()
        val long = "Family trip to Tara and Zlatibor in July"
        val normal = V1ServerChatTitleRules.notification(context, long)
        org.robolectric.RuntimeEnvironment.setFontScale(2f)
        val largest = V1ServerChatTitleRules.notification(ApplicationProvider.getApplicationContext(), long)
        for (title in listOf(normal, largest)) assertTrue(title, title.startsWith("F") && title.endsWith("… · Server"))
        assertTrue(largest.length < normal.length)
    }

    @Test fun theStoreKeepsWhatWasSeenAndDeletesOnlyAnEndedChat() {
        val store = V1ServerChatStore { 1L }
        store.received(CompanionServerDirectBody.Text(1u, 1u, 5uL, 1u, 1u, 0, "One"))
        store.described(CompanionServerDirectBody.State(5uL, 1u, true, true, false, true, 0, 0u))
        val id = checkNotNull(store.chat(5uL)).messages.single().id
        assertEquals(1, store.chat(5uL)?.unread?.size)
        store.seen(5uL, id)
        store.seen(5uL, id - 1)
        assertEquals(0, store.chat(5uL)?.unread?.size)
        assertFalse(store.delete(5uL))
        store.ended(5uL)
        assertTrue(store.delete(5uL))
        assertNull(store.chat(5uL))
        // The same text offered again after a restart stays deleted; another one makes a new chat.
        assertNull(store.received(CompanionServerDirectBody.Text(2u, 1u, 5uL, 1u, 1u, 0, "One")).message)
        assertNotNull(store.received(CompanionServerDirectBody.Text(2u, 2u, 5uL, 1u, 2u, 0, "Two")).message)
    }

    @Test fun onlyABuildWithTheSwitchSaysItHasThem() {
        val bit = io.github.nbjelanovic.otprotocol.CompanionFeature.SERVER_DIRECT.mask
        assertEquals(bit, V1ServerDirect.side(true).features and bit)
        assertEquals(0uL, V1ServerDirect.side(false).features and bit)
        assertEquals(V1ServerDirect.side(BuildConfig.SERVER_DIRECT), V1ServerDirect.appSide)
    }
}
