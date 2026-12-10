package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.KeyguardManager
import android.app.Notification
import android.app.NotificationManager
import android.content.Intent
import android.os.Looper
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/**
 * I-248 (D-221 Q-8): a message's text never shows on the lock screen, whatever the phone's own setting.
 * The text is only ever in a VISIBILITY_SECRET notification; while locked the notification says "New message".
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class V1LockScreenTextTest {
    private val app get() = RuntimeEnvironment.getApplication()
    private val manager get() = app.getSystemService(NotificationManager::class.java)
    private val at = System.currentTimeMillis() - 60_000L

    @Before fun allowed() {
        V1ConversationOnScreen.open = false
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS, Manifest.permission.USE_FULL_SCREEN_INTENT)
    }

    private fun notifications(locked: Boolean) = AndroidV1MessageNotifications(app, phoneLocked = { locked })

    private fun groupText(text: String, id: Long = 7L) =
        V1GroupChatMessage(id = id, groupId = 0x2AuL, incoming = true, senderTag = "0102030405060708", text = text,
            atMillis = at, number = id.toUInt())

    private fun postGroup(notifications: AndroidV1MessageNotifications, message: V1GroupChatMessage) {
        val content = V1MessageNotificationContent.of(message, "Crew", "Member 2")
        notifications.post(content, V1ConversationKey.Group(message.groupId),
            AndroidV1MessageNotifications.GROUP_NOTIFICATION_TAG, message.id, message.atMillis)
    }

    private fun broadcast(action: String) {
        app.sendBroadcast(Intent(action))
        shadowOf(Looper.getMainLooper()).idle()
    }

    private fun only(): Notification = shadowOf(manager).allNotifications.single()

    /** Everything a notification carries that a lock screen could draw. */
    private fun shownText(notification: Notification): String = listOfNotNull(
        notification.extras.getCharSequence(Notification.EXTRA_TITLE),
        notification.extras.getCharSequence(Notification.EXTRA_TEXT),
        notification.extras.getCharSequence(Notification.EXTRA_BIG_TEXT),
        notification.publicVersion?.extras?.getCharSequence(Notification.EXTRA_TEXT),
    ).joinToString(" | ")

    private fun assertHidden(notification: Notification) {
        assertEquals(Notification.VISIBILITY_PUBLIC, notification.visibility)
        assertEquals("New message", notification.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
        assertFalse(shownText(notification).contains("Camp at the second bridge"))
    }

    private fun assertText(notification: Notification) {
        assertEquals(Notification.VISIBILITY_SECRET, notification.visibility)
        assertEquals("Member 2: Camp at the second bridge",
            notification.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
    }

    @Test fun aTextReceivedWhileLockedSaysNewMessageUntilUnlockedAndHidesAgainAtScreenOff() {
        postGroup(notifications(locked = true), groupText("Camp at the second bridge"))
        val locked = only()
        assertHidden(locked)
        assertEquals("Crew", locked.extras.getCharSequence(Notification.EXTRA_TITLE).toString())
        assertEquals(V1ConversationOpenRequests.ACTION_OPEN_CONVERSATION, shadowOf(locked.contentIntent).savedIntent.action)

        broadcast(Intent.ACTION_USER_PRESENT)
        val unlocked = only()
        assertText(unlocked)
        assertTrue(unlocked.flags and Notification.FLAG_ONLY_ALERT_ONCE != 0) // no second sound
        assertEquals(V1ConversationKey.Group(0x2AuL).key, V1NotificationConversation.of(unlocked))

        broadcast(Intent.ACTION_SCREEN_OFF)
        assertHidden(only())
    }

    @Test fun aTextReceivedWhileUnlockedIsNeverOnTheLockScreen() {
        postGroup(notifications(locked = false), groupText("Camp at the second bridge"))
        assertText(only())
        broadcast(Intent.ACTION_SCREEN_OFF)
        assertHidden(only())
    }

    @Test fun theScreenTurningOnStaysHiddenWhileTheLockScreenShows() {
        postGroup(notifications(locked = true), groupText("Camp at the second bridge"))
        val keyguard = shadowOf(app.getSystemService(KeyguardManager::class.java))
        keyguard.setKeyguardLocked(true)
        broadcast(Intent.ACTION_SCREEN_ON)
        assertHidden(only())
        keyguard.setKeyguardLocked(false)
        broadcast(Intent.ACTION_SCREEN_ON)
        assertText(only())
    }

    @Test fun aDismissedNotificationIsNotBroughtBackOnUnlock() {
        postGroup(notifications(locked = true), groupText("Camp at the second bridge"))
        manager.cancelAll()
        broadcast(Intent.ACTION_USER_PRESENT)
        assertEquals(0, shadowOf(manager).allNotifications.size)
    }

    @Test fun pairedAndDirectTextsFollowTheSameRule() {
        val locked = notifications(locked = true)
        locked.show(V1ReceivedTextEntry(2, 4097u, 1uL, "Camp at the second bridge", at))
        assertHidden(only())
        manager.cancelAll()
        val direct = V1DirectMessage(messageId = 4u, outgoing = false, text = "Camp at the second bridge", delivery = null, atMillis = at)
        locked.post(V1MessageNotificationContent.of(direct, "Ana"), V1ConversationKey.Direct("0102030405a6"),
            AndroidV1MessageNotifications.DIRECT_NOTIFICATION_TAG, 4L, at)
        assertHidden(only())
    }

    @Test fun needAssistanceStaysReadableOnTheLockScreen() {
        postGroup(notifications(locked = true), groupText("Need assistance"))
        val urgent = only()
        // I-222 / D-256: the fixed status and who sent it, readable without unlocking.
        assertEquals(AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID, urgent.channelId)
        assertEquals(Notification.VISIBILITY_PUBLIC, urgent.visibility)
        assertEquals("Member 2: Need assistance",
            urgent.publicVersion.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
        broadcast(Intent.ACTION_USER_PRESENT)
        assertEquals(Notification.VISIBILITY_PUBLIC, only().visibility)
    }
}
