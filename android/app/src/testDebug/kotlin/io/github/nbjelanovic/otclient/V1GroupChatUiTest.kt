package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.longClick
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.test.onLast
import androidx.compose.ui.test.onFirst
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextClearance
import androidx.compose.ui.test.performTextInput
import android.Manifest
import android.app.NotificationManager
import androidx.compose.ui.test.performTouchInput
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** Task 5 (F8 member messages): the group conversation in Messages, and Open group chat on the Group tab. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h640dp-port")
class V1GroupChatUiTest {
    @get:Rule val ui = createComposeRule()
    private val app get() = RuntimeEnvironment.getApplication()
    private val earlier = System.currentTimeMillis() - 600_000L

    private val names = object : V1GroupNameStore {
        override fun name(groupId: ULong) = if (groupId == GROUP) "Crew" else null
        override fun administrator(groupId: ULong) = if (groupId == GROUP) true else null
        override fun save(groupId: ULong, name: String, administrator: Boolean) = false
    }
    private val group = V1BoardGroupSummary(0, GROUP, 2u, 1, listOf(
        V1BoardGroupMember("Admin", true, ADMIN), V1BoardGroupMember("Member 2", false, MEMBER),
    ), distrusted = false)
    private val groups = V1BoardGroupState(supported = true, available = true, groups = listOf(group))
    private val incoming = V1GroupChatMessage(1, GROUP, true, MEMBER, "Late 8", earlier, 3u)
    private val mine = V1GroupChatMessage(2, GROUP, false, "", "Camp at 6", earlier, 9u,
        CompanionGroupDelivery(GROUP, 9u, total = 1, noPair = 0, delivered = 1), deliveryFinal = true)
    private val help = V1GroupChatMessage(3, GROUP, true, MEMBER, "Need assistance", earlier, 4u)

    @Before fun isolated() {
        check(app.getSharedPreferences("v1-conversation-read", 0).edit().clear().commit())
        check(app.getSharedPreferences("v1-local-templates", 0).edit().clear().commit())
        check(app.getSharedPreferences(V1CallMarks.FILE, 0).edit().clear().putLong("since", 1L).commit())
        V1GroupChatReadMarks.seen.value = emptyMap()
        V1ConversationOpenRequests.consume()
        V1ConversationOnScreen.openKey = null
    }

    @After fun closed() {
        V1ConversationOnScreen.openKey = null
        V1GroupChatReadMarks.seen.value = emptyMap()
    }

    private fun messages(chat: V1GroupChatState, sent: MutableList<Pair<ULong, String>> = mutableListOf(),
        accept: Boolean = true) {
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) {
                MaterialTheme {
                    V1MessagesScreen("Device connected", {}, groupChat = chat, groups = groups,
                        onSubmitGroupText = { id, text -> sent += id to text; accept })
                }
            }
        }
    }

    @Test fun groupConversationShowsSendersTimesAndDelivery() {
        messages(V1GroupChatState(available = true, messages = listOf(incoming, mine)))
        ui.onNodeWithText("No conversations yet").assertDoesNotExist()
        ui.onNodeWithText("Crew").assertExists()
        ui.onNodeWithText("You: Camp at 6", substring = true).assertExists()
        ui.onNodeWithContentDescription("1 unread").assertExists()
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText("Member 2").assertExists()
        ui.onNodeWithText("Late 8").assertExists()
        ui.onNodeWithText("You").assertExists()
        ui.onNodeWithText("Sent", substring = true).assertExists()
        ui.onNodeWithText(V1GroupChatRules.reachText(true)).assertExists()
        ui.runOnIdle {
            assertEquals(mapOf(GROUP to 1L), V1GroupChatReadMarks.seen.value)
            assertEquals(V1ConversationKey.Group(GROUP).key, V1ConversationOnScreen.openKey)
        }
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.onNodeWithContentDescription("1 unread").assertDoesNotExist()
    }

    /** I-542 (2026-12-26 bench): with the device off, a member's text said "Someone in the group". */
    @Test fun aSenderKeepsTheirNameWhileTheDeviceIsNotConnected() {
        check(app.getSharedPreferences("v1-group-names", 0).edit().clear().commit())
        val kept = AndroidV1GroupNames(app)
        kept.save(GROUP, "Crew", administrator = false)
        kept.keepMembers(GROUP, group.members)
        val state = androidx.compose.runtime.mutableStateOf(groups)
        val texts = listOf(incoming, V1GroupChatMessage(2, GROUP, true, ADMIN, "Hello", earlier, 4u))
        ui.setContent {
            // A new store each time, as after an app restart.
            CompositionLocalProvider(LocalV1GroupNames provides AndroidV1GroupNames(app)) {
                MaterialTheme {
                    V1MessagesScreen("Device connected", {}, groupChat = V1GroupChatState(available = true, messages = texts),
                        groups = state.value)
                }
            }
        }
        ui.onNodeWithText("Admin · Administrator: Hello", substring = true).assertExists()
        ui.runOnIdle { state.value = V1BoardGroupState() }
        ui.onNodeWithText("Admin · Administrator: Hello", substring = true).assertExists()
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText("Admin · Administrator").assertExists()
        ui.onNodeWithText("Member 2").assertExists()
        ui.onNodeWithText("Someone in the group").assertDoesNotExist()
        // Sending still needs the device.
        ui.onNodeWithText("Connect to your device to send to this group.").assertExists()
        // A cleared group's members are forgotten.
        kept.keepMembers(GROUP, emptyList())
        assertEquals(emptyList<V1BoardGroupMember>(), AndroidV1GroupNames(app).members(GROUP))
    }

    /** I-583: a group this device is no longer in, seen with and without a connection. */
    @Test fun anOldGroupsChatIsOnlyForReadingAndIsDeletedAfterAQuestion() {
        val chat = androidx.compose.runtime.mutableStateOf(V1GroupChatState(available = true,
            messages = listOf(incoming, mine), left = mapOf(GROUP to V1GroupLeft.GONE)))
        val state = androidx.compose.runtime.mutableStateOf(groups.copy(groups = emptyList()))
        val deleted = mutableListOf<ULong>()
        var groupTab = 0
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) {
                MaterialTheme {
                    V1MessagesScreen("Device connected", {}, groupChat = chat.value, groups = state.value,
                        onOpenGroupTab = { groupTab++ },
                        onDeleteGroupChat = { deleted += it; chat.value = V1GroupChatState(available = true); true })
                }
            }
        }
        ui.onNodeWithText("No longer in this group").assertExists()
        ui.onNodeWithText("Crew").performClick()
        val note = "You are no longer in this group. You can still read its messages."
        fun reading(words: String) {
            ui.onNodeWithText("Crew").assertExists()
            ui.onNodeWithText("Late 8").assertExists()
            ui.onNodeWithText(words).assertExists()
            listOf("Message", "Send", "Edit", "Connect to your device to send to this group.",
                V1GroupChatRules.reachText(true)).forEach { ui.onNodeWithText(it).assertDoesNotExist() }
            ui.onNodeWithContentDescription("Send: Need assistance").assertDoesNotExist()
        }
        reading(note)
        ui.runOnIdle { state.value = V1BoardGroupState() }
        reading(note)
        // An ended group, still on the device or not.
        val ended = "This group has ended. You can still read its messages."
        ui.runOnIdle { chat.value = chat.value.copy(left = mapOf(GROUP to V1GroupLeft.ENDED)) }
        reading(ended)
        ui.runOnIdle { state.value = groups.copy(groups = listOf(group.copy(ended = true))); chat.value = chat.value.copy(left = emptyMap()) }
        reading(ended)

        ui.onNodeWithContentDescription("Chat options").performClick()
        ui.onNodeWithText("Delete chat").performClick()
        ui.onNodeWithText("Delete this chat?").assertExists()
        ui.onNodeWithText("Cancel").performClick()
        assertTrue(deleted.isEmpty())
        ui.onNodeWithText("Delete chat").performClick()
        ui.onNodeWithText("Delete").performClick()
        ui.waitForIdle()
        assertEquals(listOf(GROUP), deleted)
        assertEquals(0, groupTab)
        // Back on the list; the ended group without messages is not there any more.
        ui.onNodeWithText("Messages").assertExists()
        ui.onNodeWithText("Crew").assertDoesNotExist()
    }

    /** I-583: the group's own name is kept on the phone, and nothing else about the group changes with it. */
    @Test fun theGroupsOwnNameReplacesTheInvitationsLabel() {
        check(app.getSharedPreferences("v1-group-names", 0).edit().clear().commit())
        val kept = AndroidV1GroupNames(app)
        kept.save(GROUP, "Bench gateway", administrator = false)
        kept.keepName(GROUP, "Home")
        kept.keepName(GROUP, "")
        assertEquals("Home", AndroidV1GroupNames(app).name(GROUP))
        assertEquals(false, AndroidV1GroupNames(app).administrator(GROUP))
        kept.keepName(OTHER_GROUP, "Ridge")
        assertEquals("Ridge", AndroidV1GroupNames(app).name(OTHER_GROUP))
        assertEquals("the device is still asked who runs it", null, AndroidV1GroupNames(app).administrator(OTHER_GROUP))
    }

    @Test fun sendingFromTheBoxAndFromAQuickMessage() {
        val sent = mutableListOf<Pair<ULong, String>>()
        messages(V1GroupChatState(available = true), sent)
        ui.onNodeWithText("Group chat · no messages yet").assertExists()
        ui.onNodeWithText("Crew").performClick()
        // I-395: the box stops at the group limit instead of taking more.
        ui.onNodeWithText("Message").performTextInput("x".repeat(81))
        ui.onNodeWithText("80/80").assertExists()
        ui.onNodeWithText("Shorten your message before sending.").assertDoesNotExist()
        ui.onNodeWithText("Message").performTextClearance()
        ui.onNodeWithText("Message").performTextInput("Camp at 6")
        ui.onNodeWithText("Send").performClick()
        ui.onNodeWithContentDescription("Send: Need assistance").performClick()
        ui.runOnIdle {
            assertEquals(listOf(GROUP to "Camp at 6", GROUP to "Need assistance"), sent)
        }
        ui.onNodeWithText("9/80").assertDoesNotExist()
        ui.onNodeWithText("0/80").assertExists()
    }

    /** I-601: a long press, then the menu. */
    private fun choose(action: String, text: String) {
        val item = hasText(action) and !androidx.compose.ui.test.hasContentDescription("Edit quick messages")
        ui.onNode(item).assertDoesNotExist()
        ui.onNodeWithText(text).performScrollTo().performTouchInput { longClick() }
        ui.onNode(item).performClick()
    }

    /** D-481: the button says Queue only while nobody has the text before; texts still on this phone have buttons. */
    /** I-603: their messages said "Someone in the group" right above "Megan left the group". */
    @Test fun somebodyWhoLeftKeepsTheirNameOnTheirMessages() {
        val gone = "cc00000000000000"
        messages(V1GroupChatState(true, listOf(V1GroupChatMessage(1, GROUP, true, gone, "At the ford", earlier, 3u)),
            lines = listOf(V1GroupChatLine(2, GROUP, V1GroupLineKind.LEFT, "Megan", gone, 3u, earlier))))
        ui.onNodeWithText("Megan: At the ford", substring = true).assertExists()
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText("Megan").assertExists()
        ui.onNodeWithText("Someone in the group").assertDoesNotExist()
    }

    /** I-619: with the device connected, the chat said "Connect to your device to send to this group." */
    @Test fun aChatWhoseGroupTheDeviceDidNotReadSaysWhy() {
        val connect = "Connect to your device to send to this group."
        val unread = "Your device couldn't read this group. Try refreshing your groups."
        val now = androidx.compose.runtime.mutableStateOf(V1BoardGroupState(supported = true, available = true, unreadable = setOf(1)))
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme {
                V1MessagesScreen("Device connected", {}, groups = now.value, groupChat = V1GroupChatState(true, listOf(
                    V1GroupChatMessage(1, GROUP, true, "cc00000000000000", "At the ford", earlier, 3u))))
            } }
        }
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText(unread).assertExists()
        ui.onNodeWithText(connect).assertDoesNotExist()
        fun shows(groups: V1BoardGroupState, text: String) {
            ui.runOnIdle { now.value = groups }
            ui.onNodeWithText(text).assertExists()
        }
        shows(V1BoardGroupState(supported = true, notice = "Couldn't read groups"), unread)
        shows(V1BoardGroupState(supported = true, busy = true), "Reading groups from your device.")
        shows(V1BoardGroupState(supported = true), "Reading groups from your device.")
        shows(V1BoardGroupState(), connect)
    }

    /** I-603: Edit and Save must not send a second call for help while a newer one is on its way. */
    @Test fun savingAnOldCallForHelpWhileANewerOneGoesSaysWhy() {
        val state = V1GroupChatState(true, listOf(
            V1GroupChatMessage(1, GROUP, false, "", "Need assistance", earlier, 0u, hold = V1GroupHold.STOPPED),
            V1GroupChatMessage(2, GROUP, false, "", "Need assistance", earlier, 0u, hold = V1GroupHold.QUEUED)))
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme {
                V1MessagesScreen("Device connected", {}, groupChat = state, groups = groups, onGroupQueue = { false })
            } }
        }
        ui.onNodeWithText("Crew").performClick()
        ui.onAllNodesWithText("Need assistance").onFirst().performScrollTo().performTouchInput { longClick() }
        // The menu's, not the quick messages' Edit.
        ui.onNode(hasText("Edit") and !androidx.compose.ui.test.hasContentDescription("Edit quick messages")).performClick()
        ui.onNodeWithText("Save").performClick()
        ui.onNodeWithText("Need assistance is already on its way, so it wasn't sent a second time.").assertExists()
        ui.onNodeWithText("This message was already being sent, so it wasn't changed.").assertDoesNotExist()
        ui.onNodeWithText("Save").assertDoesNotExist()
    }

    @Test fun aQueuedTextIsEditedAndAnUnconfirmedOneIsSentAgainOnlyAfterTheQuestion() {
        val done = mutableListOf<V1GroupQueueAction>()
        val chat = androidx.compose.runtime.mutableStateOf(V1GroupChatState(true, listOf(
            V1GroupChatMessage(1, GROUP, false, "", "Lunch", earlier, 0u, hold = V1GroupHold.UNCONFIRMED),
            V1GroupChatMessage(2, GROUP, false, "", "Left path", earlier, 0u, hold = V1GroupHold.QUEUED))))
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme {
                V1MessagesScreen("Device connected", {}, groupChat = chat.value, groups = groups,
                    onGroupQueue = { done += it; true })
            } }
        }
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText("Queue").assertExists()
        ui.onNodeWithContentDescription("Queue: I'm OK").assertExists()
        ui.onNodeWithContentDescription("Send: Need assistance").assertExists()
        // The device may have it, so there is nothing to edit or delete.
        ui.onNodeWithText("Lunch").performScrollTo().performTouchInput { longClick() }
        ui.onNodeWithText("Delete").assertDoesNotExist()
        ui.onNodeWithContentDescription("Send again: Lunch").performScrollTo().performClick()
        ui.runOnIdle { assertEquals(emptyList<V1GroupQueueAction>(), done) }
        ui.onNodeWithText("Your device may already have it. The group could then get it twice.").assertExists()
        ui.onNodeWithText("Cancel").performClick()
        ui.onNodeWithContentDescription("Send again: Lunch").performScrollTo().performClick()
        ui.onAllNodesWithText("Send again").onLast().performClick()
        choose("Edit", "Left path")
        ui.onNode(hasSetTextAction()).performTextReplacement("Right path")
        ui.onNodeWithText("Save").performClick()
        choose("Delete", "Left path")
        ui.runOnIdle {
            assertEquals(listOf(V1GroupQueueAction.SendAgain(GROUP, 1), V1GroupQueueAction.Edit(GROUP, 2, "Right path"),
                V1GroupQueueAction.Delete(GROUP, 2)), done)
            chat.value = V1GroupChatState(true, listOf(mine))
        }
        ui.onNodeWithText("Send").assertExists()
        ui.onNodeWithText("Queue").assertDoesNotExist()
    }

    /** I-601: the device may have its first copy, so a text sent again has no menu while it reads Queued. */
    @Test fun aTextSentAgainHasNoMenu() {
        fun queued(id: Long, text: String, again: Boolean) =
            V1GroupChatMessage(id, GROUP, false, "", text, earlier, 0u, hold = V1GroupHold.QUEUED, again = again)
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme {
                V1MessagesScreen("Device connected", {}, groups = groups,
                    groupChat = V1GroupChatState(true, listOf(queued(1, "Lunch", true), queued(2, "Left path", false))))
            } }
        }
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText("Lunch").performScrollTo().performTouchInput { longClick() }
        ui.onNodeWithText("Delete").assertDoesNotExist()
        ui.onNodeWithText("Left path").performScrollTo().performTouchInput { longClick() }
        ui.onNodeWithText("Delete").assertExists()
    }

    /** An older Need assistance has no Send again while a newer one is on its way; an open question closes. */
    @Test fun anOlderNeedAssistanceHasNoSendAgainWhileANewerOneIsOnItsWay() {
        fun call(id: Long, hold: V1GroupHold?) = V1GroupChatMessage(id, GROUP, false, "", "Need assistance", earlier, 0u, hold = hold)
        val old = listOf(call(1, V1GroupHold.STOPPED), call(2, V1GroupHold.UNCONFIRMED))
        val chat = androidx.compose.runtime.mutableStateOf(V1GroupChatState(true, old))
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme {
                V1MessagesScreen("Device connected", {}, groupChat = chat.value, groups = groups)
            } }
        }
        ui.onNodeWithText("Crew").performClick()
        val question = "Your device may already have it. The group could then get it twice."
        ui.onNodeWithContentDescription("Try again: Need assistance").assertExists()
        ui.onNodeWithContentDescription("Send again: Need assistance").performScrollTo().performClick()
        ui.onNodeWithText(question).assertExists()
        ui.runOnIdle { chat.value = V1GroupChatState(true, old + call(3, V1GroupHold.SENDING)) }
        ui.onNodeWithText(question).assertDoesNotExist()
        ui.onNodeWithContentDescription("Try again: Need assistance").assertDoesNotExist()
        ui.onNodeWithContentDescription("Send again: Need assistance").assertDoesNotExist()
        ui.onAllNodes(hasText("Need assistance") and SemanticsMatcher("offers Edit and Delete") { node ->
            node.config.getOrNull(SemanticsActions.CustomActions).orEmpty().map { it.label } == listOf("Edit", "Delete")
        }).assertCountEquals(1)
        ui.runOnIdle { chat.value = V1GroupChatState(true, old + call(3, V1GroupHold.UNCONFIRMED)) }
        ui.onNodeWithContentDescription("Try again: Need assistance").assertExists()
        ui.onAllNodesWithContentDescription("Send again: Need assistance").assertCountEquals(2)
    }

    /** D-481: with a stopped text, the chat says what the queued ones wait for; unconfirmed ones hold up nothing (I-601). Need assistance still sends. */
    @Test fun theChatSaysWhatQueuedTextsWaitFor() {
        val stopped = "Queued messages wait until you try again or delete the one that wasn't sent."
        fun held(id: Long, text: String, hold: V1GroupHold) = V1GroupChatMessage(id, GROUP, false, "", text, earlier, 0u, hold = hold)
        val chat = androidx.compose.runtime.mutableStateOf(V1GroupChatState(true, listOf(
            held(1, "Lunch", V1GroupHold.STOPPED), held(2, "Left path", V1GroupHold.QUEUED))))
        val sent = mutableListOf<String>()
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme {
                V1MessagesScreen("Device connected", {}, groupChat = chat.value, groups = groups,
                    onSubmitGroupText = { _, text -> sent += text; true })
            } }
        }
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText(stopped).assertExists()
        ui.onNodeWithContentDescription("Try again: Lunch").assertExists()
        ui.onNodeWithContentDescription("Send: Need assistance").performClick()
        ui.runOnIdle { chat.value = V1GroupChatState(true, listOf(held(1, "Lunch", V1GroupHold.UNCONFIRMED),
            held(2, "Left path", V1GroupHold.UNCONFIRMED), held(3, "Ice", V1GroupHold.QUEUED))) }
        ui.onNodeWithText("Queued messages wait", substring = true).assertDoesNotExist()
        ui.onNodeWithText(stopped).assertDoesNotExist()
        ui.onNodeWithContentDescription("Send: Need assistance").performClick()
        ui.runOnIdle {
            assertEquals(listOf("Need assistance", "Need assistance"), sent)
            chat.value = V1GroupChatState(true, listOf(held(1, "Lunch", V1GroupHold.STOPPED)))
        }
        ui.onNodeWithText(stopped).assertDoesNotExist()
    }

    @Test fun groupChatShowsOnlyWhenTheDeviceHasIt() {
        val chat = androidx.compose.runtime.mutableStateOf(V1GroupChatState())
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) {
                MaterialTheme { V1MessagesScreen("Device connected", {}, groupChat = chat.value, groups = groups) }
            }
        }
        ui.onNodeWithText("Crew").assertDoesNotExist()
        ui.onNodeWithText("No conversations yet").assertExists()
        ui.runOnIdle { chat.value = V1GroupChatState(available = false) }
        ui.onNodeWithText("Crew").assertDoesNotExist()
        ui.runOnIdle { chat.value = V1GroupChatState(available = true) }
        ui.onNodeWithText("Crew").assertExists()
    }

    @Test fun notSentNoticeShowsInItsConversation() {
        messages(V1GroupChatState(available = true, notice = "Not sent: your device refused this message.", noticeGroup = GROUP))
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText("Not sent: your device refused this message.").assertExists()
    }

    @Test fun needAssistanceInAGroupShowsTheBannerAndOpensThatGroup() {
        val controller = P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())).copy(
            groupRoster = groups, groupChat = V1GroupChatState(available = true, messages = listOf(help))))
        ui.setContent { CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme { TrailApp(controller) } } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
        ui.onNodeWithContentDescription(V1_UNREAD_MESSAGES_DESCRIPTION, useUnmergedTree = true).assertExists()
        ui.onNodeWithText("Open").assertIsDisplayed().performClick()
        ui.waitForIdle()
        ui.onNodeWithContentDescription("Back to Messages").assertIsDisplayed()
        ui.onNodeWithText("Crew").assertIsDisplayed()
        // I-635: in its chat the call stays on top until it is answered or hidden.
        ui.onNodeWithText("Member 2 needs assistance").assertIsDisplayed()
        ui.onNodeWithText("Open").assertDoesNotExist()
        ui.onNodeWithContentDescription(V1_UNREAD_MESSAGES_DESCRIPTION, useUnmergedTree = true).assertDoesNotExist()
    }

    /** I-221: opening the chat from the Need assistance strip clears its notification, not other chats'. */
    @Test fun openingAGroupFromTheStripClearsItsNotificationsOnly() {
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS)
        val manager = app.getSystemService(NotificationManager::class.java)
        val notifications = AndroidV1MessageNotifications(app)
        val other = V1GroupChatMessage(8, OTHER_GROUP, true, MEMBER, "Late 8", earlier, 5u)
        notifications.showGroup(help, groups, names)
        notifications.showGroup(V1GroupChatMessage(4, GROUP, true, MEMBER, "Need assistance", earlier, 6u), groups, names)
        notifications.showGroup(other, groups, names)
        assertEquals(3, manager.activeNotifications.size)
        val controller = P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())).copy(
            groupRoster = groups, groupChat = V1GroupChatState(available = true, messages = listOf(help))))
        ui.setContent { CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme { TrailApp(controller) } } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
        assertEquals(3, manager.activeNotifications.size)
        ui.onNodeWithText("Open").assertIsDisplayed().performClick()
        ui.waitForIdle()
        ui.onNodeWithContentDescription("Back to Messages").assertIsDisplayed()
        ui.runOnIdle {
            val left = manager.activeNotifications.toList()
            assertEquals(1, left.size)
            assertEquals(V1ConversationKey.Group(OTHER_GROUP).key,
                V1NotificationConversation.of(left.single().notification))
        }
    }

    @Test fun openGroupChatFromTheGroupTab() {
        val controller = P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())).copy(
            groupRoster = groups, groupChat = V1GroupChatState(available = true)))
        ui.setContent { CompositionLocalProvider(LocalV1GroupNames provides names) { MaterialTheme { TrailApp(controller) } } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
        ui.onNode(SemanticsMatcher.expectValue(SemanticsProperties.Role, Role.Tab) and hasText("Group")).performClick()
        // Visual Batch 2 item 2.6: the group's row opens its page, where Open group chat is.
        ui.onNodeWithText("Crew").performClick()
        ui.onNodeWithText("Group rule: location sharing preferred").assertExists()
        ui.onNodeWithText("Open group chat").performScrollTo().performClick()
        ui.waitForIdle()
        ui.onNodeWithContentDescription("Back to Messages").assertIsDisplayed()
        ui.onNodeWithText("No messages yet. Write the first one below.").assertExists()
    }

    @Test fun groupNotificationNamesTheGroupAndSender() {
        val content = V1MessageNotificationContent.of(help, "Crew", "Member 2")
        assertEquals("Crew", content.title)
        assertEquals("Member 2: Need assistance", content.text)
        assertEquals("Member 2: Need assistance", content.lockScreenText) // I-222
        assertEquals("Member 2", content.sender)
        assertTrue(content.urgent)
        assertEquals("New message", V1MessageNotificationContent.of(incoming, "Crew", "Member 2").lockScreenText)
    }

    private companion object {
        const val GROUP = 0x107uL
        const val OTHER_GROUP = 0x208uL
        const val ADMIN = "aa00000000000000"
        const val MEMBER = "bb00000000000000"
    }
}
