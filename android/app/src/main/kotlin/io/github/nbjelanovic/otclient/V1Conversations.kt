package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.KeyguardManager
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.content.ContextCompat
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import io.github.nbjelanovic.otprotocol.MeshTrailContact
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
    /**
     * I-453: a text to the paired device still "Waiting" [WAITING_LONG_MILLIS] after it was written: the other device
     * hasn't been reached, and the devices' pair may be gone. Only texts with a time count.
     */
    fun waitingLong(history: List<V1ConversationText>, nowMillis: Long): Boolean = history.any {
        !it.incoming && it.status == "Waiting" && it.atMillis > 0L && nowMillis - it.atMillis >= WAITING_LONG_MILLIS
    }

    const val WAITING_LONG_MILLIS = 120_000L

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

    /** Space used, counted the way the device counts it (UTF-8 bytes), e.g. "42/86" (D-309). */
    fun counter(text: String): String =
        "${text.toByteArray(Charsets.UTF_8).size}/${OtxtPayloadCodec.SEND_TEXT_UTF8_BYTES}"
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

    /** I-415: the chat requests on the Messages list (a request notification opens it). */
    data object Requests : V1ConversationKey {
        override val key = "requests"
    }

    /** D-398: someone asks to join a group; the Group tab shows it. */
    data object GroupRequests : V1ConversationKey {
        override val key = "group-requests"
    }

    /** Task 6: a chat outside a group, by the first 6 bytes of the other device's key (hex). */
    data class Direct(val peerTag: String) : V1ConversationKey {
        override val key get() = "direct:$peerTag"
    }

    /** D-426: the chat with a group's server. */
    data class Server(val groupId: ULong) : V1ConversationKey {
        override val key get() = "server:" + groupId.toString(16)
    }

    companion object {
        fun parse(key: String?): V1ConversationKey? = when {
            key == Paired.key -> Paired
            key == Requests.key -> Requests
            key == GroupRequests.key -> GroupRequests
            key != null && key.startsWith("group:") ->
                key.removePrefix("group:").toULongOrNull(16)?.takeIf { it != 0uL }?.let(::Group)
            key != null && key.startsWith("server:") ->
                key.removePrefix("server:").toULongOrNull(16)?.takeIf { it != 0uL }?.let(::Server)
            key != null && key.startsWith("direct:") -> key.removePrefix("direct:")
                .takeIf { tag -> tag.length == 12 && tag.all { it in '0'..'9' || it in 'a'..'f' } }?.let(::Direct)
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

    /** Opens [key] in the installed variant's own launcher activity (V1-Test has its own entry). */
    fun intent(context: Context, key: String): Intent {
        val app = context.applicationContext
        val launcher = runCatching { app.packageManager.getLaunchIntentForPackage(app.packageName)?.component }
            .getOrNull()?.takeIf { it.packageName == app.packageName && it.className.isNotBlank() }
        return Intent(app, MainActivity::class.java).apply {
            if (launcher != null) component = launcher
            action = ACTION_OPEN_CONVERSATION
            putExtra(EXTRA_CONVERSATION, key)
            flags = Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP
        }
    }

    /** The conversation to open, once. */
    fun consume(): V1ConversationKey? {
        val key = pendingRequest.value ?: return null
        pendingRequest.value = null
        return V1ConversationKey.parse(key) ?: V1ConversationKey.Paired
    }
}

/**
 * What one message notification says. Free text stays off the lock screen (D-221 Q-8). A "Need assistance"
 * is a fixed status, not text the sender wrote, so its lock-screen line names it and who sent it (I-222):
 * a safety alert that needs unlocking to read is too late.
 */
internal data class V1MessageNotificationContent(
    val title: String,
    val text: String,
    val lockScreenText: String,
    val urgent: Boolean,
    /** Who sent it, for a group text; the paired device has no separate name. */
    val sender: String? = null,
    /** The title on the lock screen, where [title] itself says too much. */
    val lockScreenTitle: String = title,
) {
    override fun toString() = "V1MessageNotificationContent(title=$title, urgent=$urgent, text=redacted)"

    companion object {
        private val ASSISTANCE = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)

        fun of(entry: V1ReceivedTextEntry): V1MessageNotificationContent {
            val status = CompanionQuickStatus.fromWire(entry.status)
            val urgent = status == CompanionQuickStatus.NEED_ASSISTANCE
            return V1MessageNotificationContent(
                title = V1_PAIRED_CONVERSATION_NAME,
                text = if (status != null) "Quick status: ${entry.text}" else entry.text,
                lockScreenText = if (urgent) ASSISTANCE else "New message",
                urgent = urgent,
            )
        }

        /** A text in a chat outside a group: the chat's name and what it says. */
        fun of(message: V1DirectMessage, chatName: String): V1MessageNotificationContent {
            val urgent = message.text == V1DirectChatRules.assistanceLabel
            return V1MessageNotificationContent(
                title = chatName,
                text = message.text,
                lockScreenText = if (urgent) V1DirectChatRules.assistanceLabel else "New message",
                urgent = urgent,
            )
        }

        /** A group text: the group's name, then who sent it and what it says. */
        fun of(message: V1GroupChatMessage, groupName: String, sender: String) = V1MessageNotificationContent(
            title = groupName,
            text = "$sender: ${message.text}",
            lockScreenText = if (message.assistance) "$sender: $ASSISTANCE" else "New message",
            urgent = message.assistance,
            sender = sender,
        )
    }
}

/** Posts one notification per newly received message or status, from the connected-device service. */
internal class AndroidV1MessageNotifications(
    context: Context,
    /** Whether Android allows a full-screen alert now; a seam so tests can answer "no" on Android 14+. */
    private val fullScreenAllowed: (Context, NotificationManager) -> Boolean = V1NeedAssistanceAlert::fullScreenAllowed,
    /** Whether the lock screen is showing now (I-248); a seam so tests can post while "locked". */
    private val phoneLocked: (Context) -> Boolean = V1LockScreenText::phoneLocked,
) {
    private val app = context.applicationContext

    fun show(entry: V1ReceivedTextEntry) {
        if (V1ConversationOnScreen.openKey == V1ConversationKey.Paired.key) return
        post(V1MessageNotificationContent.of(entry), V1ConversationKey.Paired, NOTIFICATION_TAG, entry.id, entry.atMillis)
    }

    fun showGroup(message: V1GroupChatMessage, groups: V1BoardGroupState, names: V1GroupNameStore) {
        val key = V1ConversationKey.Group(message.groupId)
        if (V1ConversationOnScreen.openKey == key.key) return
        val group = groups.groups.firstOrNull { it.groupId == message.groupId }
        val administers = V1GroupNameRules.administrator(message.groupId, names, groups)
        val content = V1MessageNotificationContent.of(message, V1GroupNameRules.shown(group, message.groupId, names),
            V1GroupChatRules.senderName(message.senderTag, group, administers, names.members(message.groupId)))
        post(content, key, GROUP_NOTIFICATION_TAG, message.id, message.atMillis)
    }

    /** D-426: a text from a group's server, titled with the group's name. */
    fun showServer(groupId: ULong, message: V1ServerMessage, groups: V1BoardGroupState, names: V1GroupNameStore) {
        val key = V1ConversationKey.Server(groupId)
        if (V1ConversationOnScreen.openKey == key.key) return
        val name = V1GroupNameRules.shown(groups.groups.firstOrNull { it.groupId == groupId }, groupId, names)
        post(V1MessageNotificationContent(title = V1ServerChatTitleRules.notification(app, name), text = message.text,
            lockScreenText = "New message", urgent = false), key, SERVER_NOTIFICATION_TAG, message.id, message.atMillis)
    }

    /**
     * I-337: titled with the nickname or the device's own name when one is known (D-287, D-290). A muted chat posts
     * nothing, except Need assistance, which always comes through (D-285 item 7).
     */
    fun showDirect(
        chat: V1DirectChatEntry,
        message: V1DirectMessage,
        prefs: V1ContactPrefs = V1ContactPrefsStore.process(app),
        contacts: List<MeshTrailContact> = V1DirectChatStore.process.contacts.all(),
    ) {
        val key = chat.key
        if (V1ConversationOnScreen.openKey == key.key) return
        val content = V1MessageNotificationContent.of(message, V1ContactNames.chatTitle(chat, contacts, prefs))
        if (!V1ChatMute.notifies(content.urgent, prefs.muted(chat.binding))) return
        post(content, key, DIRECT_NOTIFICATION_TAG,
            (chat.conversation.slot.toLong() shl 24) or (message.messageId.toLong() and 0xff_ffffL), message.atMillis)
    }

    /**
     * I-415 (D-271 request card): "Someone using the name … wants to chat" (the owner: "A gets chat popup from
     * B"). The name is only claimed, so the lock screen says "New chat request". A tap opens the Messages list.
     */
    fun showRequest(card: V1ChatRequestCard) {
        post(V1MessageNotificationContent(title = V1ChatRequestText.NOTIFICATION_TITLE, text = card.title,
            lockScreenText = V1ChatRequestText.LOCK_SCREEN, urgent = false),
            V1ConversationKey.Requests, REQUEST_NOTIFICATION_TAG, card.requestId.toLong(), 0L)
    }

    /** I-415: the request was answered or ended. */
    fun clearRequest(requestId: UInt) {
        try {
            app.getSystemService(NotificationManager::class.java)
                ?.cancel(REQUEST_NOTIFICATION_TAG, (requestId.toLong() and Int.MAX_VALUE.toLong()).toInt())
        } catch (_: RuntimeException) {
        }
    }

    /** D-398: someone nearby asks to join a group this device administers. The names stay off the lock screen. */
    fun showGroupRequest(card: V1GroupJoinCard, groups: V1BoardGroupState, names: V1GroupNameStore) {
        if (V1ConversationOnScreen.openKey == V1ConversationKey.GroupRequests.key) return
        val group = V1GroupNameRules.shown(groups.groups.firstOrNull { it.groupId == card.groupId }, card.groupId, names)
        post(V1MessageNotificationContent(title = app.getString(R.string.group_nearby_wants, card.name, group),
            text = app.getString(R.string.group_nearby_notice_text),
            lockScreenText = app.getString(R.string.group_nearby_notice_locked_text), urgent = false,
            lockScreenTitle = app.getString(R.string.group_nearby_notice_locked)),
            V1ConversationKey.GroupRequests, GROUP_REQUEST_NOTIFICATION_TAG, card.request.toLong(), 0L)
    }

    /** D-398: the request was answered or ended. */
    fun clearGroupRequest(request: ULong) {
        try {
            app.getSystemService(NotificationManager::class.java)
                ?.cancel(GROUP_REQUEST_NOTIFICATION_TAG, (request.toLong() and Int.MAX_VALUE.toLong()).toInt())
        } catch (_: RuntimeException) {
        }
    }

    internal fun post(content: V1MessageNotificationContent, conversation: V1ConversationKey, tag: String, id: Long,
        atMillis: Long) {
        try {
            val manager = app.getSystemService(NotificationManager::class.java) ?: return
            if (!manager.areNotificationsEnabled()) return
            if (Build.VERSION.SDK_INT >= 33 &&
                app.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) return
            createChannels(manager)
            val notificationId = (id and Int.MAX_VALUE.toLong()).toInt()
            if (!content.urgent) {
                // I-248 (D-221 Q-8): message text never goes in a notification the lock screen can show,
                // whatever the phone's "show sensitive content" setting. While locked: "New message" only;
                // the text follows once the phone is unlocked, and leaves again when the screen goes off.
                val held = V1LockScreenText.Held(content, conversation, tag, notificationId, atMillis)
                V1LockScreenText.watch(app)
                val locked = phoneLocked(app)
                manager.notify(tag, notificationId, ordinary(held, locked))
                V1LockScreenText.remember(held, locked)
                return
            }
            val lockScreen = Notification.Builder(app, ASSISTANCE_CHANNEL_ID)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(content.title)
                .setContentText(content.lockScreenText)
                .build()
            // I-222: an alarm-class alert, whole on the lock screen (its text is the fixed status, never
            // text the sender typed), and a full-screen alert that lights a locked phone where Android allows it.
            val builder = Notification.Builder(app, ASSISTANCE_CHANNEL_ID)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(content.title)
                .setContentText(content.text)
                .setStyle(Notification.BigTextStyle().bigText(content.text))
                .setPublicVersion(lockScreen)
                .setContentIntent(openConversation(conversation))
                .setAutoCancel(true)
                .setWhen(atMillis.takeIf { it > 0L } ?: System.currentTimeMillis())
                .setShowWhen(true)
                .setCategory(Notification.CATEGORY_ALARM)
                .setVisibility(Notification.VISIBILITY_PUBLIC)
            if (fullScreenAllowed(app, manager)) {
                builder.setFullScreenIntent(V1NeedAssistanceAlert.pendingIntent(app,
                    V1NeedAssistanceAlert.Content(content.title, content.sender, conversation.key,
                        atMillis, tag, notificationId)), true)
            }
            val notification = builder.build()
            V1NotificationConversation.mark(notification, conversation) // I-221: found again by [clear].
            manager.notify(tag, notificationId, notification)
        } catch (_: RuntimeException) {
            // A notification is a convenience; the message is already saved in the history.
        }
    }

    /**
     * I-248: an ordinary message notification. [hidden]: the title and "New message", shown on the lock
     * screen. Otherwise the text, with [Notification.VISIBILITY_SECRET] so the lock screen never shows it.
     */
    private fun ordinary(held: V1LockScreenText.Held, hidden: Boolean): Notification {
        val content = held.content
        val builder = Notification.Builder(app, MESSAGES_CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_notification)
            .setContentTitle(if (hidden) content.lockScreenTitle else content.title)
            .setContentIntent(openConversation(held.conversation))
            .setAutoCancel(true)
            .setWhen(held.atMillis.takeIf { it > 0L } ?: System.currentTimeMillis())
            .setShowWhen(true)
            .setCategory(Notification.CATEGORY_MESSAGE)
            // Swapping the text in or out on unlock or screen-off makes no second sound.
            .setOnlyAlertOnce(true)
        if (hidden) {
            builder.setContentText(content.lockScreenText).setVisibility(Notification.VISIBILITY_PUBLIC)
        } else {
            builder.setContentText(content.text)
                .setStyle(Notification.BigTextStyle().bigText(content.text))
                .setVisibility(Notification.VISIBILITY_SECRET)
        }
        return builder.build().also { V1NotificationConversation.mark(it, held.conversation) }
    }

    /**
     * I-248: the phone was locked ([locked]) or unlocked: each message notification still listed is posted
     * again without or with its text. A notification the person dismissed is not brought back.
     */
    fun refresh(locked: Boolean) {
        try {
            val manager = app.getSystemService(NotificationManager::class.java) ?: return
            val listed = manager.activeNotifications.map { it.tag to it.id }.toSet()
            V1LockScreenText.update(listed, locked) { held -> manager.notify(held.tag, held.id, ordinary(held, locked)) }
        } catch (_: RuntimeException) {
            // The lock screen still shows no text: a notification with text is always VISIBILITY_SECRET.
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
                val key = V1NotificationConversation.of(posted.notification)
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
            description = "New messages and quick statuses from your paired device, your groups and your chats."
            lockscreenVisibility = Notification.VISIBILITY_PRIVATE
        })
        // I-222: a channel's lock-screen setting cannot change once made, so Need assistance moved to a new
        // channel shown whole on the lock screen; the old one (text hidden there) is removed.
        manager.deleteNotificationChannel(LEGACY_ASSISTANCE_CHANNEL_ID)
        manager.createNotificationChannel(NotificationChannel(ASSISTANCE_CHANNEL_ID, "Need assistance",
            NotificationManager.IMPORTANCE_HIGH).apply {
            description = "A \"Need assistance\" from your paired device or a group. Shown on the lock screen."
            lockscreenVisibility = Notification.VISIBILITY_PUBLIC
            enableVibration(true)
            vibrationPattern = ASSISTANCE_VIBRATION
            enableLights(true)
        })
    }

    private fun openConversation(conversation: V1ConversationKey): PendingIntent {
        val intent = V1ConversationOpenRequests.intent(app, conversation.key)
        // One request code per conversation, so each notification opens its own.
        val request = when (conversation) {
            is V1ConversationKey.Group -> OPEN_CONVERSATION_REQUEST + 1 + (conversation.groupId.toLong() and 0x3fff_ffffL).toInt()
            is V1ConversationKey.Direct -> -2 - (conversation.peerTag.hashCode() and 0x3fff_ffff)
            V1ConversationKey.Requests -> 0
            V1ConversationKey.GroupRequests -> -1
            else -> OPEN_CONVERSATION_REQUEST
        }
        return PendingIntent.getActivity(app, request, intent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE)
    }

    internal companion object {
        const val MESSAGES_CHANNEL_ID = "meshtrail-messages"
        const val ASSISTANCE_CHANNEL_ID = "meshtrail-need-assistance-2"
        const val LEGACY_ASSISTANCE_CHANNEL_ID = "meshtrail-need-assistance"
        val ASSISTANCE_VIBRATION = longArrayOf(0L, 600L, 300L, 600L, 300L, 600L)
        const val NOTIFICATION_TAG = "meshtrail-message"
        const val GROUP_NOTIFICATION_TAG = "meshtrail-group-message"
        const val DIRECT_NOTIFICATION_TAG = "meshtrail-direct-message"
        const val SERVER_NOTIFICATION_TAG = "meshtrail-server-message"
        const val REQUEST_NOTIFICATION_TAG = "meshtrail-chat-request"
        const val GROUP_REQUEST_NOTIFICATION_TAG = "meshtrail-group-request"
        private const val OPEN_CONVERSATION_REQUEST = 1
    }
}

/**
 * I-248 (D-221 Q-8): which message notifications are showing, so their text can follow the lock state.
 * Message text is only ever in a [Notification.VISIBILITY_SECRET] notification, which Android never shows on
 * the lock screen; while the phone is locked the notification says "New message" instead. Kept in memory
 * only: if the app is closed, a hidden notification keeps saying "New message" and still opens the chat.
 */
internal object V1LockScreenText {
    /** One message notification: what it says and where it opens. */
    class Held(
        val content: V1MessageNotificationContent,
        val conversation: V1ConversationKey,
        val tag: String,
        val id: Int,
        val atMillis: Long,
    ) {
        override fun toString() = "V1LockScreenText.Held(tag=$tag, id=$id, text=redacted)"
    }

    private const val LIMIT = 64
    private val shown = LinkedHashMap<Pair<String, Int>, Pair<Held, Boolean>>()
    /** The application context listened on; weak, so no context is held in a static field. */
    private var watching: java.lang.ref.WeakReference<Context>? = null

    /** The lock screen is showing (a locked phone, or the swipe screen before Home). */
    fun phoneLocked(context: Context): Boolean =
        context.getSystemService(KeyguardManager::class.java)?.isKeyguardLocked ?: true

    @Synchronized fun remember(held: Held, hidden: Boolean) {
        val key = held.tag to held.id
        shown.remove(key)
        shown[key] = held to hidden
        while (shown.size > LIMIT) shown.remove(shown.keys.first())
    }

    /** Posts again every notification still [listed] whose text does not match [locked]; forgets the rest. */
    @Synchronized fun update(listed: Set<Pair<String?, Int>>, locked: Boolean, post: (Held) -> Unit) {
        shown.keys.filter { it !in listed }.forEach(shown::remove)
        shown.entries.filter { it.value.second != locked }.forEach { entry ->
            post(entry.value.first)
            entry.setValue(entry.value.first to locked)
        }
    }

    /** Starts listening for lock and unlock, once per process. */
    @Synchronized fun watch(app: Context) {
        if (watching?.get() === app) return
        val filter = IntentFilter().apply {
            addAction(Intent.ACTION_SCREEN_OFF)
            addAction(Intent.ACTION_SCREEN_ON)
            addAction(Intent.ACTION_USER_PRESENT)
        }
        ContextCompat.registerReceiver(app, LockReceiver(), filter, ContextCompat.RECEIVER_NOT_EXPORTED)
        watching = java.lang.ref.WeakReference(app)
    }

    private class LockReceiver : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            val locked = when (intent.action) {
                Intent.ACTION_SCREEN_OFF -> true
                Intent.ACTION_USER_PRESENT -> false
                Intent.ACTION_SCREEN_ON -> phoneLocked(context)
                else -> return
            }
            AndroidV1MessageNotifications(context).refresh(locked)
        }
    }
}
