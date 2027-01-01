package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.Notification
import android.app.NotificationManager
import android.content.Intent
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextInput
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** Task 3 (D-221 Q-1, Q-2, Q-3, Q-8): conversation list, history, composer, banner, unread mark, notifications. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h640dp-port")
class V1MessagesUiTest {
    @get:Rule val ui = createComposeRule()
    private val app get() = RuntimeEnvironment.getApplication()
    private val earlier = System.currentTimeMillis() - 600_000L
    private val history = listOf(
        V1ConversationText("On my way", "Delivered", incoming = false, id = 1, atMillis = earlier),
        V1ConversationText("Late 8", "Received", incoming = true, id = 2, atMillis = earlier),
        V1ConversationText("Need assistance", "Received", incoming = true, id = 3, atMillis = earlier,
            quickStatus = CompanionQuickStatus.NEED_ASSISTANCE),
    )

    @Before fun isolated() {
        check(app.getSharedPreferences("v1-conversation-read", 0).edit().clear().commit())
        check(app.getSharedPreferences("v1-local-templates", 0).edit().clear().commit())
        V1ConversationOpenRequests.consume()
        V1ConversationOnScreen.open = false
    }

    @After fun closed() {
        V1ConversationOnScreen.open = false
    }

    private fun pairedApp(history: List<V1ConversationText> = this.history) = P1UiController(
        p1BluetoothState(BleRuntimeState.Ready(p1Session())).copy(
            textMessages = V1TextState(V1QuickStatusRecipient(), history = history),
            quickStatus = V1QuickStatusState(V1QuickStatusRecipient()),
        ))

    private fun showApp(controller: P1UiController) {
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
    }

    @Test fun listShowsTheConversationWithUnreadCountAndOpeningMarksItSeen() {
        val seen = mutableListOf<Long>()
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {},
            textMessages = V1TextState(V1QuickStatusRecipient(), history = history), onSeen = { seen += it }) } }
        ui.onNodeWithText("Quick status: Need assistance", substring = true).assertExists()
        ui.onNodeWithContentDescription("2 unread").assertExists()
        ui.onNodeWithText(V1_PAIRED_CONVERSATION_NAME).performClick()
        ui.onNodeWithText("Late 8").assertExists()
        ui.runOnIdle { assertEquals(listOf(3L), seen) }
    }

    @Test fun needAssistanceBannerAndUnreadDotStayUntilTheConversationIsOpened() {
        // I-221: the Need assistance notification goes when the conversation is opened from the strip.
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS)
        val manager = app.getSystemService(NotificationManager::class.java)
        AndroidV1MessageNotifications(app).show(V1ReceivedTextEntry(3, 0u, 0uL, "Need assistance", earlier, status = 2))
        assertEquals(1, manager.activeNotifications.size)
        showApp(pairedApp())
        assertEquals(1, manager.activeNotifications.size)
        ui.onNodeWithText("$V1_PAIRED_CONVERSATION_NAME needs assistance").assertIsDisplayed()
        ui.onNodeWithContentDescription(V1_UNREAD_MESSAGES_DESCRIPTION, useUnmergedTree = true).assertExists()
        // The banner shows on every tab.
        ui.onNode(SemanticsMatcher.expectValue(SemanticsProperties.Role, Role.Tab) and
            androidx.compose.ui.test.hasText("Device")).performClick()
        ui.onNodeWithText("Open").assertIsDisplayed()
        ui.onNodeWithText("Open").performClick()
        ui.waitForIdle()
        ui.onNodeWithContentDescription("Back to Messages").assertIsDisplayed()
        ui.onAllNodesWithText("Open").assertCountEquals(0)
        ui.onAllNodesWithContentDescription(V1_UNREAD_MESSAGES_DESCRIPTION, useUnmergedTree = true).assertCountEquals(0)
        assertEquals(3L, V1ConversationReadMark(app).load())
        assertTrue(V1ConversationOnScreen.open)
        ui.runOnIdle { assertEquals(0, manager.activeNotifications.size) }
    }

    /** I-221: a paired-device notification posted before the conversation key existed is cleared too. */
    @Test fun clearingAConversationLeavesOtherConversationsAndClearsOlderPairedNotifications() {
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS)
        val manager = app.getSystemService(NotificationManager::class.java)
        val notifications = AndroidV1MessageNotifications(app)
        notifications.show(V1ReceivedTextEntry(2, 4097u, 1uL, "Late 8", earlier))
        val older = Notification.Builder(app, AndroidV1MessageNotifications.MESSAGES_CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_notification).setContentTitle(V1_PAIRED_CONVERSATION_NAME).build()
        manager.notify(AndroidV1MessageNotifications.NOTIFICATION_TAG, 1, older)
        manager.notify(AndroidV1MessageNotifications.GROUP_NOTIFICATION_TAG, 9, older)
        assertEquals(3, manager.activeNotifications.size)
        notifications.clear(V1ConversationKey.Group(0x107uL))
        assertEquals(3, manager.activeNotifications.size)
        notifications.clear(V1ConversationKey.Paired)
        assertEquals(listOf(AndroidV1MessageNotifications.GROUP_NOTIFICATION_TAG), manager.activeNotifications.map { it.tag })
    }

    @Test fun composerCountsSendsAndClearsTheDraft() {
        val sent = mutableListOf<String>()
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, initiallyOpen = true,
            textMessages = V1TextState(V1QuickStatusRecipient()), onSubmitText = { _, text -> sent += text; true }) } }
        ui.onNodeWithText("0/86").assertExists()
        ui.onNodeWithText("Message").performTextInput("Hello")
        ui.onNodeWithText("5/86").assertExists()
        ui.onNodeWithText("Send").performClick()
        ui.runOnIdle { assertEquals(listOf("Hello"), sent) }
        ui.onNodeWithText("0/86").assertExists()
    }

    @Test fun oneTapOnAQuickMessageChipSendsIt() {
        val statuses = mutableListOf<CompanionQuickStatus>()
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, initiallyOpen = true,
            quickStatus = V1QuickStatusState(V1QuickStatusRecipient()),
            onSubmitQuickStatus = { _, status -> statuses += status; true }) } }
        ui.onNodeWithContentDescription("Send: Need assistance").performClick()
        ui.runOnIdle { assertEquals(listOf(CompanionQuickStatus.NEED_ASSISTANCE), statuses) }
    }

    @Test fun theDraftStaysWithTheConversationWhenGoingBackToTheList() {
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, initiallyOpen = true,
            textMessages = V1TextState(V1QuickStatusRecipient())) } }
        ui.onNodeWithText("Message").performTextInput("Half written")
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.onNodeWithText(V1_PAIRED_CONVERSATION_NAME).performClick()
        ui.onNodeWithText("Half written").assertExists()
    }

    /** I-453 (2026-12-22 bench): the devices' pair was gone and a text stayed "Waiting" for hours with no word. */
    @Test fun aTextStillWaitingAfterTwoMinutesSaysThePairMayBeGone() {
        val waiting = listOf(V1ConversationText("Hello", "Waiting", incoming = false, id = 1L, atMillis = 1_000L))
        val now = androidx.compose.runtime.mutableLongStateOf(1_000L + V1ConversationRules.WAITING_LONG_MILLIS - 1)
        val state = androidx.compose.runtime.mutableStateOf(V1TextState(V1QuickStatusRecipient(), history = waiting))
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, initiallyOpen = true,
            textMessages = state.value, nowMillis = { now.longValue }) } }
        val note = org.robolectric.RuntimeEnvironment.getApplication().getString(R.string.messages_pair_missing)
        ui.onNodeWithText(note).assertDoesNotExist()
        ui.runOnIdle { now.longValue += 1 }
        ui.onNodeWithText(note).assertExists()
        // Once it is delivered, the note goes.
        ui.runOnIdle { state.value = V1TextState(V1QuickStatusRecipient(),
            history = listOf(V1ConversationText("Hello", "Delivered to the device", incoming = false, id = 1L, atMillis = 1_000L))) }
        ui.onNodeWithText(note).assertDoesNotExist()
    }

    @Test fun noConversationYetSaysHowToStartOne() {
        ui.setContent { MaterialTheme { V1MessagesScreen("No device connected", {}) } }
        ui.onNodeWithText("No conversations yet").assertExists()
        ui.onNodeWithText(org.robolectric.RuntimeEnvironment.getApplication().getString(R.string.messages_no_conversations)).assertExists()
        // Task 6: no chat buttons until the device says it can do chats.
        ui.onNodeWithText("Show a code").assertDoesNotExist()
    }

    @Test fun startAChatShowsTheCodeAndEnterCodeTakesSixDigits() {
        val actions = mutableListOf<V1DirectAction>()
        var state by mutableStateOf(V1DirectChatState(available = true))
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, directChat = state,
            onDirectAction = { actions += it; true }, connected = true) } }
        ui.onNodeWithText("Show a code").performClick()
        ui.onNodeWithText("Show my code").performClick()
        ui.runOnIdle { assertEquals(listOf<V1DirectAction>(V1DirectAction.StartChat), actions) }
        state = state.copy(invite = V1DirectInvite.Waiting(io.github.nbjelanovic.otprotocol.CompanionDirectRole.START, 482913))
        ui.onNodeWithText("482 913").assertExists()
        ui.onNodeWithText("Cancel").performScrollTo().performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.Decline, actions.last()) }
        state = V1DirectChatState(available = true)
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.onNodeWithText("Enter code").performClick()
        ui.onNodeWithTag(V1_DIRECT_CODE_TAG).performTextInput("12345")
        ui.onNodeWithText("Connect").assertIsNotEnabled()
        ui.onNodeWithTag(V1_DIRECT_CODE_TAG).performTextInput("6")
        ui.onNodeWithText("Connect").performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.EnterCode(123456), actions.last()) }
    }

    @Test fun aCodeThatFindsNoDeviceSaysSoAfterAMinute() {
        // I-254: a mistyped code kept "looking" until it ran out, with no hint on the phone.
        var state by mutableStateOf(V1DirectChatState(available = true))
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, directChat = state,
            onDirectAction = { true }, connected = true) } }
        ui.onNodeWithText("Show a code").performClick()
        ui.runOnIdle {
            state = state.copy(invite = V1DirectInvite.Waiting(io.github.nbjelanovic.otprotocol.CompanionDirectRole.JOIN, 123456))
        }
        ui.onNodeWithText("Your device is looking for the other device.").assertExists()
        ui.mainClock.advanceTimeBy(V1_CODE_NOT_FOUND_MILLIS - 1_000)
        ui.onNodeWithText(V1DirectChatRules.CODE_NOT_FOUND_TYPED).assertDoesNotExist()
        ui.mainClock.advanceTimeBy(2_000)
        ui.onNodeWithText(V1DirectChatRules.CODE_NOT_FOUND_TYPED).performScrollTo().assertExists()
        // The person who shows the code is told to check what the other person typed.
        ui.runOnIdle {
            state = state.copy(invite = V1DirectInvite.Waiting(io.github.nbjelanovic.otprotocol.CompanionDirectRole.START, 482913))
        }
        ui.onNodeWithText(V1DirectChatRules.CODE_NOT_FOUND_SHOWN).assertDoesNotExist()
        ui.mainClock.advanceTimeBy(V1_CODE_NOT_FOUND_MILLIS + 1_000)
        ui.onNodeWithText(V1DirectChatRules.CODE_NOT_FOUND_SHOWN).performScrollTo().assertExists()
        // A chat started again from Contacts has no code to check.
        ui.runOnIdle {
            state = state.copy(invite = V1DirectInvite.Waiting(io.github.nbjelanovic.otprotocol.CompanionDirectRole.START,
                482913, again = true))
        }
        ui.mainClock.advanceTimeBy(V1_CODE_NOT_FOUND_MILLIS + 1_000)
        ui.onNodeWithText(V1DirectChatRules.CODE_NOT_FOUND_SHOWN).assertDoesNotExist()
    }

    @Test fun aReadyChatIsListedAndOpensWithItsComposer() {
        val binding = io.github.nbjelanovic.otprotocol.CompanionDirectBinding(ByteArray(32) { (it + 1).toByte() },
            ByteArray(32) { (it + 0x41).toByte() })
        val chat = V1DirectChatEntry(V1DirectConversation(0, io.github.nbjelanovic.otprotocol.CompanionDirectState.READY, 5uL, binding),
            listOf(V1DirectMessage(1u, false, "hello A", null, 1_000L)))
        val actions = mutableListOf<V1DirectAction>()
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L },
            directChat = V1DirectChatState(available = true, chats = listOf(chat)),
            onDirectAction = { actions += it; true }, connected = true) } }
        ui.onNodeWithText("Chat with T9ZJ 6GH3 W2SK F2G6").performClick()
        ui.onNodeWithText("hello A").assertExists()
        ui.onNodeWithText("Message").performTextInput("hi B")
        ui.onNodeWithText("Send").performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.Send(binding, "hi B"), actions.last()) }
    }

    /** D-219 rule 8 (G7): with the keyboard open the tab bar steps aside. */
    @Test fun theTabBarStepsAsideWhileTheKeyboardIsOpen() {
        ui.setContent { MaterialTheme { V1AppShell(V1AppNavigationState.empty(), {}, { Text("m") }, { Text("g") },
            { Text("d") }, imeVisible = true) } }
        ui.onAllNodes(SemanticsMatcher.expectValue(SemanticsProperties.Role, Role.Tab)).assertCountEquals(0)
    }

    @Test fun theTabBarShowsWhenTheKeyboardIsClosed() {
        ui.setContent { MaterialTheme { V1AppShell(V1AppNavigationState.empty(), {}, { Text("m") }, { Text("g") },
            { Text("d") }, imeVisible = false) } }
        ui.onAllNodes(SemanticsMatcher.expectValue(SemanticsProperties.Role, Role.Tab)).assertCountEquals(3)
    }

    /** A window shortened by the keyboard (360 x 330 dp) still shows the box and Send at the bottom. */
    @Config(qualifiers = "w360dp-h330dp-port")
    @Test fun theBoxAndSendStayVisibleAboveTheKeyboard() {
        val long = List(12) { index ->
            V1ConversationText("Message number $index on the way down", "Delivered", incoming = index % 2 == 0,
                id = index + 1L, atMillis = earlier)
        }
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, initiallyOpen = true,
            textMessages = V1TextState(V1QuickStatusRecipient(), history = long)) } }
        ui.onNodeWithText("Message").assertIsDisplayed()
        ui.onNodeWithText("Send").assertIsDisplayed()
        ui.onNodeWithText("Message number 11 on the way down").assertIsDisplayed()
    }

    @Test fun aTappedNotificationOpensTheConversation() {
        V1ConversationOpenRequests.from(Intent(V1ConversationOpenRequests.ACTION_OPEN_CONVERSATION))
        showApp(pairedApp(history.take(2)))
        ui.onNodeWithContentDescription("Back to Messages").assertIsDisplayed()
        ui.onNodeWithText("Late 8").assertIsDisplayed()
        org.junit.Assert.assertNull(V1ConversationOpenRequests.pending.value)
    }

    /** I-247: a notification tapped while Settings or Diagnostics is open still opens its conversation. */
    @Test fun aTappedNotificationClosesSettingsAndDiagnosticsAndOpensTheConversation() {
        ui.setContent {
            androidx.compose.runtime.CompositionLocalProvider(LocalV1DiagnosticsTicking provides false) {
                MaterialTheme { TrailApp(pairedApp(history.take(2))) }
            }
        }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
        for (diagnostics in listOf(false, true)) {
            ui.onNodeWithText("Device").performClick()
            ui.onNodeWithText("Settings").performScrollTo().performClick()
            ui.onNodeWithText("This phone").performClick()  // Visual Batch 2 item 2.2
            if (diagnostics) {
                ui.onNodeWithText("Open diagnostics").performScrollTo().performClick()
                ui.onNodeWithText("Diagnostics").assertIsDisplayed()
            } else {
                ui.onNodeWithText("Open diagnostics").performScrollTo().assertIsDisplayed()
            }
            V1ConversationOpenRequests.from(Intent(V1ConversationOpenRequests.ACTION_OPEN_CONVERSATION)
                .putExtra(V1ConversationOpenRequests.EXTRA_CONVERSATION, V1ConversationKey.Paired.key))
            ui.waitForIdle()
            ui.onNodeWithText("Late 8").assertIsDisplayed()
            ui.onAllNodesWithText("Open diagnostics").assertCountEquals(0)
            org.junit.Assert.assertNull(V1ConversationOpenRequests.pending.value)
            ui.onNodeWithContentDescription("Back to Messages").performClick()
            ui.waitForIdle()
        }
    }

    @Test fun eachNewMessagePostsOneNotificationWithTheTextOffTheLockScreen() {
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS)
        val notifications = AndroidV1MessageNotifications(app)
        val manager = app.getSystemService(NotificationManager::class.java)
        notifications.show(V1ReceivedTextEntry(2, 4097u, 1uL, "Late 8", earlier))
        notifications.show(V1ReceivedTextEntry(3, 0u, 0uL, "Need assistance", earlier, status = 2))
        val posted = shadowOf(manager).allNotifications
        assertEquals(2, posted.size)
        val text = posted.single { it.channelId == AndroidV1MessageNotifications.MESSAGES_CHANNEL_ID }
        assertEquals(V1_PAIRED_CONVERSATION_NAME, text.extras.getString(Notification.EXTRA_TITLE))
        assertEquals("Late 8", text.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
        assertEquals(Notification.VISIBILITY_SECRET, text.visibility) // I-248: never on the lock screen
        assertEquals(V1ConversationOpenRequests.ACTION_OPEN_CONVERSATION,
            shadowOf(text.contentIntent).savedIntent.action)
        val urgent = posted.single { it.channelId == AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID }
        assertEquals("Need assistance", urgent.publicVersion.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
        assertEquals(NotificationManager.IMPORTANCE_HIGH,
            manager.getNotificationChannel(AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID).importance)
    }

    @Test fun noNotificationForAConversationOnScreenOrWithoutPermission() {
        val notifications = AndroidV1MessageNotifications(app)
        val manager = app.getSystemService(NotificationManager::class.java)
        shadowOf(app).denyPermissions(Manifest.permission.POST_NOTIFICATIONS)
        notifications.show(V1ReceivedTextEntry(2, 4097u, 1uL, "Late 8", earlier))
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS)
        V1ConversationOnScreen.open = true
        notifications.show(V1ReceivedTextEntry(3, 4098u, 2uL, "Camp at 6", earlier))
        assertEquals(0, shadowOf(manager).allNotifications.size)
    }
}
