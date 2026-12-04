package io.github.nbjelanovic.otclient

import android.app.Notification

/**
 * I-221: which conversation a posted message notification belongs to, kept in the notification itself (no
 * storage), so opening that conversation can clear it.
 */
internal object V1NotificationConversation {
    const val EXTRA_KEY = "io.github.nbjelanovic.otclient.extra.NOTIFICATION_CONVERSATION"

    fun mark(notification: Notification, conversation: V1ConversationKey) {
        notification.extras.putString(EXTRA_KEY, conversation.key)
    }

    fun of(notification: Notification): String? = notification.extras.getString(EXTRA_KEY)
}
