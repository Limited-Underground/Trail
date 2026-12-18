package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.Notification
import android.app.NotificationManager
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/**
 * I-415 (the owner: "A gets chat popup from B"): a chat request the device holds comes as a notification. The
 * claimed name stays off the lock screen, a tap opens the Messages list, and the notification goes once answered.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class V1ChatRequestNotificationTest {
    private val app get() = RuntimeEnvironment.getApplication()
    private val manager get() = app.getSystemService(NotificationManager::class.java)

    @Before fun allowed() {
        V1ConversationOnScreen.open = false
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS)
    }

    @Test fun aRequestIsNotifiedOnceOpensTheListAndGoesWhenAnswered() {
        val notifications = AndroidV1MessageNotifications(app, phoneLocked = { false })
        val elapsed = 10_000L
        val requests = V1ChatRequests { elapsed }.also {
            it.shown = notifications::showRequest
            it.gone = notifications::clearRequest
        }
        val read = checkNotNull(io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec.decodeResult(
            V1ChatRequestsTest.request(0, 7u, "camp a")))
        requests.onResult(io.github.nbjelanovic.otprotocol.CompanionDirectCommand.ReadRequest(0), read)
        // Read again (the device still holds it): no second notification.
        requests.onResult(io.github.nbjelanovic.otprotocol.CompanionDirectCommand.ReadRequest(0), read)
        val posted = shadowOf(manager).allNotifications.single()
        assertEquals("Chat request", posted.extras.getCharSequence(Notification.EXTRA_TITLE).toString())
        assertEquals("Someone using the name camp a wants to chat",
            posted.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
        assertEquals(Notification.VISIBILITY_SECRET, posted.visibility)
        val intent = shadowOf(posted.contentIntent).savedIntent
        assertEquals(V1ConversationOpenRequests.ACTION_OPEN_CONVERSATION, intent.action)
        assertEquals(V1ConversationKey.Requests.key, intent.getStringExtra(V1ConversationOpenRequests.EXTRA_CONVERSATION))
        assertEquals(V1ConversationKey.Requests, V1ConversationKey.parse(V1ConversationKey.Requests.key))
        // Answered: the notification goes.
        val answer = checkNotNull(requests.answer(7u, io.github.nbjelanovic.otprotocol.CompanionRequestAnswer.NOT_NOW))
        requests.onResult(answer, checkNotNull(io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
            .decodeResult(V1EndRemoveBlockTest.plainOf(io.github.nbjelanovic.otprotocol.CompanionDirectOperation.ANSWER))))
        assertEquals(0, shadowOf(manager).allNotifications.size)
    }

    @Test fun whileLockedTheNotificationSaysOnlyNewChatRequest() {
        AndroidV1MessageNotifications(app, phoneLocked = { true }).showRequest(V1ChatRequestCard(9u, "camp a"))
        val posted = shadowOf(manager).allNotifications.single()
        assertEquals("New chat request", posted.extras.getCharSequence(Notification.EXTRA_TEXT).toString())
    }
}
