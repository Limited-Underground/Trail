package io.github.nbjelanovic.otclient

import android.app.Application
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.longClick
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.test.performTouchInput
import androidx.test.core.app.ApplicationProvider
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-635, I-642: the bar, the strip, the quick row and the editor on the real screens. Host Compose only. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
class V1CallsUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val at = System.currentTimeMillis()
    private val binding = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })
    private val group = V1BoardGroupSummary(0, 5uL, 2u, 0, listOf(V1BoardGroupMember("Luke", true, LUKE),
        V1BoardGroupMember("Megan", false, MEGAN), V1BoardGroupMember("Owen", false, OWEN)), distrusted = false)

    @Before fun fresh() {
        app.getSharedPreferences(V1CallMarks.FILE, 0).edit().clear().putLong("since", 1L).commit()
        app.getSharedPreferences("v1-local-templates", 0).edit().clear().commit()
        V1GroupChatReadMarks.seen.value = emptyMap()
        V1DirectChatReadMarks.seen.value = emptyMap()
        V1ConversationOnScreen.openKey = null
        V1ConversationOpenRequests.consume()
    }
    @After fun closed() {
        V1ConversationOnScreen.openKey = null
        V1GroupChatReadMarks.seen.value = emptyMap()
        V1DirectChatReadMarks.seen.value = emptyMap()
    }

    private val sent = mutableListOf<String>()
    private var texts by mutableStateOf(listOf<Pair<Boolean, String>>())
    private fun chat() = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding),
        texts.mapIndexed { i, (out, text) -> V1DirectMessage((i + 1).toUInt(), out, text, null, at + i, 3uL, senderId = if (out) 0u else (i + 1).toUInt(), onPhone = out) },
        peerName = "Megan")
    private fun direct() = ui.setContent {
        MaterialTheme {
            val chat = chat()
            V1DirectConversationScreen(chat, V1DirectChatState(available = true, chats = listOf(chat)), onAction = { action ->
                (action as? V1DirectAction.Send)?.let { sent += it.text; texts = texts + (true to it.text) }
                true
            }, onBack = {}, nowMillis = { at }, choices = listOf("I'm OK", "Need assistance"), draft = "", onDraftChange = {},
                personName = "Megan")
        }
    }
    private fun call(id: Long, from: String) = V1GroupChatMessage(id, 5uL, true, from, "Need assistance", at + id, id.toUInt())
    private fun group(messages: List<V1GroupChatMessage>, left: V1GroupLeft? = null, slim: Boolean? = null) = ui.setContent {
        MaterialTheme {
            val entry = V1GroupConversationEntry(5uL, "Crew", group, false, left = left)
            if (slim != null) V1CallBars(V1Calls.of(V1Calls.lines(entry, messages, emptyMap()), rememberV1CallMarks()), true,
                nowMillis = at, onSend = { sent += it; true }, slim = slim)
            else V1GroupConversationScreen(entry, V1GroupChatState(true, messages), onBack = {}, nowMillis = { at },
                choices = emptyList(), templatesReadable = true, onCustomize = {}, draft = "", onDraftChange = {}, onSend = { sent += it; true })
        }
    }

    @Test fun aPrivateCallIsAnsweredWithOneTapAndHidden() {
        texts = listOf(false to "Need assistance")
        direct()
        ui.onNodeWithText("Megan needs assistance").assertIsDisplayed().performClick()
        listOf("Help is on the way", "I got your message", "Where are you?", "Hide on this phone").forEach { ui.onNodeWithText(it).assertIsDisplayed() }
        ui.onNodeWithText("What happened?").assertDoesNotExist()
        ui.onNodeWithText("On my way").performClick()
        assertEquals(listOf("On my way"), sent)
        ui.onNodeWithText("You're on the way").assertIsDisplayed()
        ui.onNodeWithText("Megan needs assistance").assertDoesNotExist()
        ui.onNodeWithText("Hide").performClick()
        ui.onNodeWithText("You're on the way").assertDoesNotExist()
        // Kept over an app restart.
        V1CallMarks.open(app)
        assertEquals(1, V1CallMarks.state.value.hidden.size)
        // A hash and the time: nothing kept tells who or which chat.
        app.getSharedPreferences(V1CallMarks.FILE, 0).all.keys.filter { it != "since" }.forEach {
            assertTrue(it, Regex("[ha] [0-9a-f]{16}\\|[0-9]+").matches(it))
        }
    }

    @Test fun withLargeTextEveryAnswerCanStillBeReached() {
        org.robolectric.RuntimeEnvironment.setFontScale(2f)
        texts = listOf(false to "Need assistance")
        direct()
        ui.onNodeWithText("Megan needs assistance").performClick()
        ui.onNodeWithText("Hide on this phone").performScrollTo().assertIsDisplayed().performClick()
        ui.onNodeWithText("Megan needs assistance").assertDoesNotExist()
    }

    @Test fun herImOkLeavesTheBarRedUntilItIsHiddenAndItCanStillBeAnswered() {
        texts = listOf(false to "Need assistance", false to "I'm OK")
        direct()
        ui.onNodeWithText("Megan: I'm OK", substring = true).assertIsDisplayed()
        ui.onNodeWithText("Megan needs assistance").performClick()
        ui.onNodeWithText("Where are you?").assertIsDisplayed()
        ui.onNodeWithText("Hide on this phone").performClick()
        ui.onNodeWithText("Megan needs assistance").assertDoesNotExist()
    }

    @Test fun theSenderEndsTheOwnCallWithTheirOwnWords() {
        texts = listOf(true to "Need assistance")
        direct()
        ui.onNodeWithText("No answer yet", substring = true).assertIsDisplayed()
        ui.onNodeWithText("Sent by mistake").performClick()
        assertEquals(listOf("Sent by mistake. I'm OK."), sent)
        ui.onNodeWithText("You asked for assistance").assertDoesNotExist()
        ui.onNodeWithContentDescription("Send: Need assistance").assertExists()
        texts = texts + (true to "Need assistance")
        ui.onNodeWithText("I'm OK now").performClick()
        assertEquals("I'm OK", sent.last())
    }

    @Test fun threePeopleShareOneBarAndTheKeyboardLeavesOneLine() {
        group(listOf(call(1, MEGAN), call(2, OWEN), call(3, LUKE)))
        ui.onNodeWithText("3 people need assistance").assertIsDisplayed()
        ui.onNodeWithText("Megan, Owen, Luke. First at", substring = true).assertIsDisplayed()
        ui.onNodeWithText("Owen needs assistance").assertDoesNotExist()
        ui.onNodeWithText("Show all").performClick()
        // The administrator's role is not part of the sentence.
        ui.onNodeWithText("Luke needs assistance").assertExists()
        ui.onNodeWithText("Show fewer").performClick()
        ui.onNodeWithText("Owen needs assistance").assertDoesNotExist()
    }

    @Test fun whileTheKeyboardIsOpenTwoPeopleTakeOneLine() {
        group(listOf(call(1, MEGAN), call(2, OWEN)), slim = true)
        ui.onNodeWithText("2 people need assistance").assertIsDisplayed()
        ui.onNodeWithText("Megan needs assistance").assertDoesNotExist()
    }

    @Test fun inAGroupThisDeviceLeftACallCanOnlyBeHidden() {
        group(listOf(call(1, MEGAN)), left = V1GroupLeft.GONE)
        ui.onNodeWithText("Answer").assertDoesNotExist()
        ui.onNodeWithText("Hide").performClick()
        ui.onNodeWithText("Megan needs assistance").assertDoesNotExist()
    }

    @Test fun theStripNamesACallFromAPrivateChatOnEveryPageUntilItIsDealtWith() {
        texts = listOf(false to "Need assistance")
        val chat = chat()
        val controller = P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())).copy(
            directChat = V1DirectChatState(available = true, chats = listOf(chat))))
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
        ui.onNodeWithText("Private chat · ", substring = true).assertIsDisplayed()
        ui.onNodeWithText("Open").performClick()
        ui.waitForIdle()
        ui.onNodeWithText("Open").assertDoesNotExist()
        ui.onNodeWithText("Answer").assertIsDisplayed()
        // Read, but nobody dealt with it.
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.onNodeWithText("Open").assertIsDisplayed().performClick()
        ui.onNodeWithText("Answer").performClick()
        ui.onNodeWithText("Hide on this phone").performClick()
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.onNodeWithText("Open").assertDoesNotExist()
    }

    @Test fun editIsInViewInAPrivateChatAndKeepsAnOlderLongMessageWhole() {
        val long = "x".repeat(94)
        val edge = "y".repeat(82)
        app.getSharedPreferences("v1-local-templates", 0).edit().putString("template-0", long).putString("template-1", edge).commit()
        val chat = chat()
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, connected = true,
            directChat = V1DirectChatState(available = true, chats = listOf(chat)), openRequest = 1, openTarget = chat.key.key) } }
        ui.onNodeWithContentDescription("Send: $long").assertIsNotEnabled()
        ui.onNodeWithContentDescription("Send: I'm OK").performTouchInput { longClick() }
        ui.onNodeWithText("Edit quick messages").performClick()
        ui.onNodeWithText("Always first and always urgent. It can't be changed or removed.").assertIsDisplayed()
        ui.onNodeWithText(long).assertExists()
        ui.onNodeWithText("Too long to send: 94 of 80. Tap Edit to shorten it.").assertExists()
        ui.onNodeWithText("Too long for groups: 82 of 80. It still works in private chats.").assertExists()
        ui.onNodeWithText("0/80 · 2/12 custom messages").assertExists()
        ui.onNodeWithText("Your quick message").performTextInput("ž".repeat(41))
        ui.onNodeWithText("Too long: 82/80 · 2/12 custom messages").assertExists()
        ui.onNodeWithText("Save quick message").assertIsNotEnabled()
        // Moving another one keeps it too.
        ui.onNodeWithContentDescription("Move quick message 2 up").performClick()
        assertEquals(long, app.getSharedPreferences("v1-local-templates", 0).getString("template-1", null))
        ui.onNodeWithContentDescription("Back").performClick()
        ui.onNodeWithContentDescription("Chat options").assertExists()
    }

    @Test fun theEditorOpensFromSettingsAndGoesBackThere() {
        val controller = P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())))
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
        ui.onNodeWithText("Device").performClick()
        ui.onNodeWithText("Settings").performClick()
        ui.onNodeWithText("This phone").performClick()
        ui.onNodeWithText("Edit quick messages").performScrollTo().performClick()
        ui.onNodeWithText("Always first and always urgent. It can't be changed or removed.").assertIsDisplayed()
        ui.onNodeWithContentDescription("Back").performClick()
        ui.onNodeWithText("The buttons above the message box.").assertExists()
    }

    private companion object {
        const val LUKE = "aa00000000000000"
        const val MEGAN = "bb00000000000000"
        const val OWEN = "cc00000000000000"
    }
}
