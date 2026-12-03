package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import io.github.nbjelanovic.otprotocol.OtxtPayloadCodec
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.time.format.FormatStyle
import java.util.Locale
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

/**
 * Task 3 (D-221 Q-1): Messages is a list of conversations. V1 has one today, with the paired device;
 * the group chat (task 5) and direct chats (task 6) join the same list later.
 */
internal const val V1_PAIRED_CONVERSATION_NAME = "Paired device"

internal object V1ConversationRules {
    /**
     * The read mark the history can use. A mark beyond every message means the history was started
     * again (for example after the saved messages could not be read), so everything counts as new.
     */
    fun effectiveSeen(history: List<V1ConversationText>, seenThrough: Long): Long =
        if (seenThrough > (history.maxOfOrNull { it.id } ?: 0L)) 0L else seenThrough

    /** Received messages the person has not seen yet, oldest first. */
    fun unread(history: List<V1ConversationText>, seenThrough: Long): List<V1ConversationText> {
        val seen = effectiveSeen(history, seenThrough)
        return history.filter { it.incoming && it.id > seen }
    }

    /** The newest unseen "Need assistance" (D-221 Q-3): shown across the app until the conversation is opened. */
    fun pendingAssistance(history: List<V1ConversationText>, seenThrough: Long): V1ConversationText? =
        unread(history, seenThrough).lastOrNull { it.quickStatus == CompanionQuickStatus.NEED_ASSISTANCE }

    /** The id to remember once the person has the conversation open. */
    fun newestIncoming(history: List<V1ConversationText>): Long =
        history.filter { it.incoming }.maxOfOrNull { it.id } ?: 0L

    /** "14:05" today, "29 Nov 14:05" on another day; empty when the time is unknown (saved before task 3). */
    fun timeLabel(atMillis: Long, nowMillis: Long, zone: ZoneId = ZoneId.systemDefault(),
        locale: Locale = Locale.getDefault()): String {
        if (atMillis <= 0L) return ""
        val at = Instant.ofEpochMilli(atMillis).atZone(zone)
        val time = at.format(DateTimeFormatter.ofLocalizedTime(FormatStyle.SHORT).withLocale(locale))
        if (at.toLocalDate() == Instant.ofEpochMilli(nowMillis).atZone(zone).toLocalDate()) return time
        return at.format(DateTimeFormatter.ofPattern("d MMM", locale)) + " " + time
    }

    /** Space used, counted the way the device counts it (UTF-8 bytes), e.g. "42/90". */
    fun counter(text: String): String =
        "${text.toByteArray(Charsets.UTF_8).size}/${OtxtPayloadCodec.MAX_TEXT_UTF8_BYTES}"
}

/** Which received message the person last saw. Only a number, kept apart from the message text. */
internal class V1ConversationReadMark(context: Context) {
    private val preferences = context.getSharedPreferences("v1-conversation-read", Context.MODE_PRIVATE)
    fun load(): Long = preferences.getLong("paired-seen-through", 0L).coerceAtLeast(0L)
    fun save(seenThrough: Long): Boolean = preferences.edit().putLong("paired-seen-through", seenThrough).commit()
}

/**
 * Which conversation: the paired device's, or a group's (task 5). Its [key] is a plain string so it can
 * be saved across a rotation and carried in a notification.
 */
internal sealed interface V1ConversationKey {
    val key: String

    data object Paired : V1ConversationKey {
        override val key = "paired"
    }

    data class Group(val groupId: ULong) : V1ConversationKey {
        override val key get() = "group:" + groupId.toString(16)
    }

    companion object {
        fun parse(key: String?): V1ConversationKey? = when {
            key == Paired.key -> Paired
            key != null && key.startsWith("group:") ->
                key.removePrefix("group:").toULongOrNull(16)?.takeIf { it != 0uL }?.let(::Group)
            else -> null
        }
    }
}

/** The conversation open on screen, if any; no notification is posted for what the person is reading. */
internal object V1ConversationOnScreen {
    @Volatile var openKey: String? = null
    var open: Boolean
        get() = openKey != null
        set(value) { openKey = if (value) V1ConversationKey.Paired.key else null }
}

/** A tapped message notification asks the app to open its conversation (task 3, Q-8; task 5 groups). */
internal object V1ConversationOpenRequests {
    const val ACTION_OPEN_CONVERSATION = "io.github.nbjelanovic.otclient.action.OPEN_CONVERSATION"
    const val EXTRA_CONVERSATION = "io.github.nbjelanovic.otclient.extra.CONVERSATION"
    private val pendingRequest = MutableStateFlow<String?>(null)
    val pending: StateFlow<String?> get() = pendingRequest

    fun from(intent: Intent?) {
        if (intent?.action == ACTION_OPEN_CONVERSATION) {
            pendingRequest.value = V1ConversationKey.parse(intent.getStringExtra(EXTRA_CONVERSATION))?.key
                ?: V1ConversationKey.Paired.key
        }
    }

    /** The conversation to open, once. */
    fun consume(): V1ConversationKey? {
        val key = pendingRequest.value ?: return null
        pendingRequest.value = null
        return V1ConversationKey.parse(key) ?: V1ConversationKey.Paired
    }
}

/** What one message notification says. The text stays off the lock screen (D-221 Q-8). */
internal data class V1MessageNotificationContent(
    val title: String,
    val text: String,
    val lockScreenText: String,
    val urgent: Boolean,
) {
    override fun toString() = "V1MessageNotificationContent(title=$title, urgent=$urgent, text=redacted)"

    companion object {
        fun of(entry: V1ReceivedTextEntry): V1MessageNotificationContent {
            val status = CompanionQuickStatus.fromWire(entry.status)
            val urgent = status == CompanionQuickStatus.NEED_ASSISTANCE
            return V1MessageNotificationContent(
                title = V1_PAIRED_CONVERSATION_NAME,
                text = if (status != null) "Quick status: ${entry.text}" else entry.text,
                lockScreenText = if (urgent) "Urgent message" else "New message",
                urgent = urgent,
            )
        }

        /** A group text: the group's name, then who sent it and what it says. */
        fun of(message: V1GroupChatMessage, groupName: String, sender: String) = V1MessageNotificationContent(
            title = groupName,
            text = "$sender: ${message.text}",
            lockScreenText = if (message.assistance) "Urgent message" else "New message",
            urgent = message.assistance,
        )
    }
}

/** Posts one notification per newly received message or status, from the connected-device service. */
internal class AndroidV1MessageNotifications(context: Context) {
    private val app = context.applicationContext

    fun show(entry: V1ReceivedTextEntry) {
        if (V1ConversationOnScreen.openKey == V1ConversationKey.Paired.key) return
        post(V1MessageNotificationContent.of(entry), V1ConversationKey.Paired, NOTIFICATION_TAG, entry.id, entry.atMillis)
    }

    fun showGroup(message: V1GroupChatMessage, groups: V1BoardGroupState, names: V1GroupNameStore) {
        val key = V1ConversationKey.Group(message.groupId)
        if (V1ConversationOnScreen.openKey == key.key) return
        val group = groups.groups.firstOrNull { it.groupId == message.groupId }
        val administers = names.administrator(message.groupId)
        val content = V1MessageNotificationContent.of(message, names.name(message.groupId) ?: V1GroupNameRules.FALLBACK,
            V1GroupChatRules.senderName(message.senderTag, group, administers))
        post(content, key, GROUP_NOTIFICATION_TAG, message.id, message.atMillis)
    }

    private fun post(content: V1MessageNotificationContent, conversation: V1ConversationKey, tag: String, id: Long,
        atMillis: Long) {
        try {
            val manager = app.getSystemService(NotificationManager::class.java) ?: return
            if (!manager.areNotificationsEnabled()) return
            if (Build.VERSION.SDK_INT >= 33 &&
                app.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) return
            createChannels(manager)
            val channel = if (content.urgent) ASSISTANCE_CHANNEL_ID else MESSAGES_CHANNEL_ID
            val lockScreen = Notification.Builder(app, channel)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(content.title)
                .setContentText(content.lockScreenText)
                .build()
            val notification = Notification.Builder(app, channel)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(content.title)
                .setContentText(content.text)
                .setStyle(Notification.BigTextStyle().bigText(content.text))
                .setCategory(Notification.CATEGORY_MESSAGE)
                .setVisibility(Notification.VISIBILITY_PRIVATE)
                .setPublicVersion(lockScreen)
                .setContentIntent(openConversation(conversation))
                .setAutoCancel(true)
                .setWhen(atMillis.takeIf { it > 0L } ?: System.currentTimeMillis())
                .setShowWhen(true)
                .build()
            notification.extras.putString(EXTRA_CONVERSATION_KEY, conversation.key) // I-221: found again by [clear].
            manager.notify(tag, (id and Int.MAX_VALUE.toLong()).toInt(), notification)
        } catch (_: RuntimeException) {
            // A notification is a convenience; the message is already saved in the history.
        }
    }

    /**
     * I-221: once the person has a conversation open (from the Need assistance strip, Messages, Group or the
     * notification itself), its notifications are cleared, so an old alert is not listed next to a new one.
     */
    fun clear(conversation: V1ConversationKey) {
        try {
            val manager = app.getSystemService(NotificationManager::class.java) ?: return
            manager.activeNotifications.filter { posted ->
                val key = posted.notification.extras.getString(EXTRA_CONVERSATION_KEY)
                // Posted before I-221 without the key: the paired device's tag is its conversation.
                key == conversation.key || (key == null && conversation == V1ConversationKey.Paired &&
                    posted.tag == NOTIFICATION_TAG)
            }.forEach { manager.cancel(it.tag, it.id) }
        } catch (_: RuntimeException) {
            // Clearing is a convenience; the conversation is open either way.
        }
    }

    private fun createChannels(manager: NotificationManager) {
        manager.createNotificationChannel(NotificationChannel(MESSAGES_CHANNEL_ID, "Messages",
            NotificationManager.IMPORTANCE_DEFAULT).apply {
            description = "New messages and quick statuses from your paired device and your groups."
            lockscreenVisibility = Notification.VISIBILITY_PRIVATE
        })
        manager.createNotificationChannel(NotificationChannel(ASSISTANCE_CHANNEL_ID, "Need assistance",
            NotificationManager.IMPORTANCE_HIGH).apply {
            description = "A \"Need assistance\" from your paired device or a group."
            lockscreenVisibility = Notification.VISIBILITY_PRIVATE
        })
    }

    private fun openConversation(conversation: V1ConversationKey): PendingIntent {
        // The installed variant's own launcher (V1-Test has its own entry), as the service notification does.
        val launcher = runCatching { app.packageManager.getLaunchIntentForPackage(app.packageName)?.component }
            .getOrNull()?.takeIf { it.packageName == app.packageName && it.className.isNotBlank() }
        val intent = Intent(app, MainActivity::class.java).apply {
            if (launcher != null) component = launcher
            action = V1ConversationOpenRequests.ACTION_OPEN_CONVERSATION
            putExtra(V1ConversationOpenRequests.EXTRA_CONVERSATION, conversation.key)
            flags = Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP
        }
        // One request code per conversation, so each notification opens its own.
        val request = if (conversation is V1ConversationKey.Group) OPEN_CONVERSATION_REQUEST + 1 +
            (conversation.groupId.toLong() and 0x3fff_ffffL).toInt() else OPEN_CONVERSATION_REQUEST
        return PendingIntent.getActivity(app, request, intent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE)
    }

    internal companion object {
        const val MESSAGES_CHANNEL_ID = "meshtrail-messages"
        const val ASSISTANCE_CHANNEL_ID = "meshtrail-need-assistance"
        const val NOTIFICATION_TAG = "meshtrail-message"
        const val GROUP_NOTIFICATION_TAG = "meshtrail-group-message"
        const val EXTRA_CONVERSATION_KEY = "io.github.nbjelanovic.otclient.extra.NOTIFICATION_CONVERSATION"
        private const val OPEN_CONVERSATION_REQUEST = 1
    }
}
