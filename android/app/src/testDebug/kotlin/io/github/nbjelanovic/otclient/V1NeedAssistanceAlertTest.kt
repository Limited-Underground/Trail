package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Intent
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** I-222: a received Need assistance is readable on a locked phone without a tap. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [33], qualifiers = "w360dp-h640dp-port")
class V1NeedAssistanceAlertTest {
    @get:Rule val ui = createComposeRule()
    private val app get() = RuntimeEnvironment.getApplication()
    private val manager get() = app.getSystemService(NotificationManager::class.java)
    private val at = System.currentTimeMillis() - 60_000L

    @Before fun allowed() {
        V1ConversationOnScreen.open = false
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS, Manifest.permission.USE_FULL_SCREEN_INTENT)
    }

    private fun groupMessage(text: String, id: Long = 7L) =
        V1GroupChatMessage(id = id, groupId = 0x2AuL, incoming = true, senderTag = "0102030405060708", text = text,
            atMillis = at, number = id.toUInt())

    private fun postGroup(message: V1GroupChatMessage) {
        val content = V1MessageNotificationContent.of(message, "Bench Required", "Member 2")
        assertTrue(content.urgent == message.assistance)
        AndroidV1MessageNotifications(app).post(content, V1ConversationKey.Group(message.groupId),
            AndroidV1MessageNotifications.GROUP_NOTIFICATION_TAG, message.id, message.atMillis)
    }

    @Test fun aGroupNeedAssistanceIsWholeOnTheLockScreenWithAFullScreenAlert() {
        postGroup(groupMessage("Need assistance"))
        val urgent = shadowOf(manager).allNotifications.single()
        assertEquals(AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID, urgent.channelId)
        assertEquals(Notification.CATEGORY_ALARM, urgent.category)
        assertEquals(Notification.VISIBILITY_PUBLIC, urgent.visibility)
        assertEquals("Bench Required", urgent.extras.getString(Notification.EXTRA_TITLE))
        assertEquals("Member 2: Need assistance", urgent.publicVersion.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
        assertNotNull(urgent.fullScreenIntent)
        val alert = shadowOf(urgent.fullScreenIntent).savedIntent
        assertEquals(V1NeedAssistanceAlertActivity::class.java.name, alert.component?.className)
        val content = V1NeedAssistanceAlert.from(alert)!!
        assertEquals("From Member 2 in Bench Required", content.from)
        assertEquals(V1ConversationKey.Group(0x2AuL).key, content.conversation)
        assertEquals(at, content.atMillis)
    }

    @Test fun theNewChannelIsHighAndPublicOnTheLockScreenAndTheOldOneIsRemoved() {
        manager.createNotificationChannel(NotificationChannel(AndroidV1MessageNotifications.LEGACY_ASSISTANCE_CHANNEL_ID,
            "Need assistance", NotificationManager.IMPORTANCE_HIGH))
        postGroup(groupMessage("Need assistance"))
        val channel = manager.getNotificationChannel(AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID)
        assertEquals(NotificationManager.IMPORTANCE_HIGH, channel.importance)
        assertEquals(Notification.VISIBILITY_PUBLIC, channel.lockscreenVisibility)
        assertTrue(channel.shouldVibrate())
        assertTrue(shadowOf(manager).isChannelDeleted(AndroidV1MessageNotifications.LEGACY_ASSISTANCE_CHANNEL_ID))
    }

    @Test fun anOrdinaryTextKeepsItsTextOffTheLockScreenAndRaisesNoAlert() {
        postGroup(groupMessage("Camp at the second bridge"))
        val text = shadowOf(manager).allNotifications.single()
        assertEquals(AndroidV1MessageNotifications.MESSAGES_CHANNEL_ID, text.channelId)
        assertEquals(Notification.CATEGORY_MESSAGE, text.category)
        assertEquals(Notification.VISIBILITY_PRIVATE, text.visibility)
        assertEquals("New message", text.publicVersion.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
        assertNull(text.fullScreenIntent)
    }

    @Test fun thePairedDeviceNeedAssistanceRaisesTheAlertToo() {
        AndroidV1MessageNotifications(app).show(V1ReceivedTextEntry(3, 0u, 0uL, "Need assistance", at, status = 2))
        val urgent = shadowOf(manager).allNotifications.single()
        assertEquals("Need assistance", urgent.publicVersion.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
        val content = V1NeedAssistanceAlert.from(shadowOf(urgent.fullScreenIntent).savedIntent)!!
        assertEquals("From your paired device", content.from)
        assertEquals(V1ConversationKey.Paired.key, content.conversation)
    }

    @Test fun withoutFullScreenPermissionTheNotificationStillPosts() {
        shadowOf(app).denyPermissions(Manifest.permission.USE_FULL_SCREEN_INTENT)
        postGroup(groupMessage("Need assistance"))
        val urgent = shadowOf(manager).allNotifications.single()
        assertEquals(AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID, urgent.channelId)
        assertNull(urgent.fullScreenIntent)
    }

    /** Android 14+ said no to full-screen alerts: the plain high-priority alarm notification still posts. */
    @Config(sdk = [35])
    @Test fun whenAndroid14PlusRefusesFullScreenTheHighPriorityNotificationStillPosts() {
        val notifications = AndroidV1MessageNotifications(app) { _, _ -> false }
        val content = V1MessageNotificationContent.of(groupMessage("Need assistance"), "Bench Required", "Member 2")
        notifications.post(content, V1ConversationKey.Group(0x2AuL), AndroidV1MessageNotifications.GROUP_NOTIFICATION_TAG, 7L, at)
        val urgent = shadowOf(manager).allNotifications.single()
        assertNull(urgent.fullScreenIntent)
        assertEquals(AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID, urgent.channelId)
        assertEquals(NotificationManager.IMPORTANCE_HIGH,
            manager.getNotificationChannel(AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID).importance)
        assertEquals(Notification.CATEGORY_ALARM, urgent.category)
        assertEquals(Notification.VISIBILITY_PUBLIC, urgent.visibility)
        assertEquals("Member 2: Need assistance", urgent.publicVersion.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
    }

    @Test fun eachAndroidVersionUsesItsOwnFullScreenRule() {
        val yes = { true }
        val no = { false }
        assertFalse(V1NeedAssistanceAlert.fullScreenAllowed(34, canUseFullScreenIntent = no, permissionGranted = yes))
        assertFalse(V1NeedAssistanceAlert.fullScreenAllowed(35, canUseFullScreenIntent = no, permissionGranted = yes))
        assertTrue(V1NeedAssistanceAlert.fullScreenAllowed(35, canUseFullScreenIntent = yes, permissionGranted = no))
        assertTrue(V1NeedAssistanceAlert.fullScreenAllowed(33, canUseFullScreenIntent = no, permissionGranted = yes))
        assertFalse(V1NeedAssistanceAlert.fullScreenAllowed(33, canUseFullScreenIntent = yes, permissionGranted = no))
        assertTrue(V1NeedAssistanceAlert.fullScreenAllowed(28, canUseFullScreenIntent = no, permissionGranted = no))
        assertFalse(V1NeedAssistanceAlert.fullScreenAllowed(35, canUseFullScreenIntent = { error("refused") },
            permissionGranted = yes))
    }

    /** A paired-device and a group alert with the same id keep their own content (review of #379). */
    @Test fun alertsWithTheSameIdUnderDifferentTagsKeepTheirOwnContent() {
        AndroidV1MessageNotifications(app).show(V1ReceivedTextEntry(7, 0u, 0uL, "Need assistance", at, status = 2))
        postGroup(groupMessage("Need assistance", id = 7L))
        val alerts = shadowOf(manager).allNotifications.map { V1NeedAssistanceAlert.from(shadowOf(it.fullScreenIntent).savedIntent)!! }
        assertEquals(setOf(V1ConversationKey.Paired.key, V1ConversationKey.Group(0x2AuL).key), alerts.map { it.conversation }.toSet())
        val paired = alerts.single { it.conversation == V1ConversationKey.Paired.key }
        val group = alerts.single { it.conversation != V1ConversationKey.Paired.key }
        assertEquals("From your paired device", paired.from)
        assertEquals("From Member 2 in Bench Required", group.from)
        assertTrue(V1NeedAssistanceAlert.requestCode(paired) != V1NeedAssistanceAlert.requestCode(group))
    }

    @Config(sdk = [35])
    @Test fun theAlertScreenShowsTheStatusSenderAndBothChoices() {
        var opened = 0
        var dismissed = 0
        val content = V1NeedAssistanceAlert.Content("Bench Required", "Member 2", "group:2a", at, "t", 7)
        ui.setContent { TrailTheme { V1NeedAssistanceAlertScreen(content, { opened++ }, { dismissed++ }) } }
        ui.onNodeWithText("Need assistance").assertIsDisplayed()
        ui.onNodeWithText("From Member 2 in Bench Required").assertIsDisplayed()
        ui.onNodeWithText("Open chat").performClick()
        ui.onNodeWithText("Dismiss").performClick()
        ui.runOnIdle { assertEquals(1, opened); assertEquals(1, dismissed) }
    }

    @Test fun theAlertActivityShowsOverTheLockScreenAndOpenChatOpensTheConversation() {
        val content = V1NeedAssistanceAlert.Content("Bench Required", "Member 2", "group:2a", at, "t", 7)
        val controller = Robolectric.buildActivity(V1NeedAssistanceAlertActivity::class.java,
            V1NeedAssistanceAlert.intent(app, content)).setup()
        val activity = controller.get()
        assertFalse(activity.isFinishing)
        assertTrue(shadowOf(activity).showWhenLocked)
        assertTrue(shadowOf(activity).turnScreenOn)
    }

    @Test fun anAlertIntentWithoutAConversationClosesAtOnce() {
        val activity = Robolectric.buildActivity(V1NeedAssistanceAlertActivity::class.java,
            Intent(app, V1NeedAssistanceAlertActivity::class.java)).setup().get()
        assertTrue(activity.isFinishing)
    }
}
