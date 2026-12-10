package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.KeyguardManager
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp

/**
 * I-222: a received "Need assistance" must be readable on a locked phone without a tap. Besides the
 * notification (whole on the lock screen), it raises this full-screen alert, which lights the screen and shows
 * over the lock screen. It shows only the fixed status, who sent it, the conversation name and the time:
 * never free text (D-221 Q-8). Android 14+ may refuse full-screen alerts to an app; the notification then
 * stays the alert.
 */
internal object V1NeedAssistanceAlert {
    private const val EXTRA_TITLE = "io.github.nbjelanovic.otclient.extra.ALERT_TITLE"
    private const val EXTRA_SENDER = "io.github.nbjelanovic.otclient.extra.ALERT_SENDER"
    private const val EXTRA_CONVERSATION = "io.github.nbjelanovic.otclient.extra.ALERT_CONVERSATION"
    private const val EXTRA_AT = "io.github.nbjelanovic.otclient.extra.ALERT_AT"
    private const val EXTRA_TAG = "io.github.nbjelanovic.otclient.extra.ALERT_TAG"
    private const val EXTRA_ID = "io.github.nbjelanovic.otclient.extra.ALERT_ID"

    /** What the alert shows and which notification and conversation it belongs to. */
    data class Content(
        val title: String,
        val sender: String?,
        val conversation: String,
        val atMillis: Long,
        val notificationTag: String,
        val notificationId: Int,
    ) {
        /** "From Member 2" for a group, the conversation itself for the paired device. */
        val from: String get() = when {
            sender != null -> "From $sender in $title"
            title == V1_PAIRED_CONVERSATION_NAME -> "From your paired device"
            else -> "From $title"
        }
    }

    /** Whether Android lets this app raise a full-screen alert (Android 14+ makes it a per-app setting). */
    fun fullScreenAllowed(context: Context, manager: NotificationManager): Boolean = fullScreenAllowed(
        Build.VERSION.SDK_INT,
        // Each Android call stays behind its own version check (lint InlinedApi/NewApi).
        canUseFullScreenIntent = { Build.VERSION.SDK_INT >= 34 && manager.canUseFullScreenIntent() },
        permissionGranted = {
            Build.VERSION.SDK_INT >= 29 &&
                context.checkSelfPermission(Manifest.permission.USE_FULL_SCREEN_INTENT) == PackageManager.PERMISSION_GRANTED
        },
    )

    /** The same rule with Android's answers passed in, so each Android version's branch can be tested. */
    internal fun fullScreenAllowed(sdk: Int, canUseFullScreenIntent: () -> Boolean, permissionGranted: () -> Boolean) =
        runCatching {
            when {
                sdk >= 34 -> canUseFullScreenIntent()
                sdk >= 29 -> permissionGranted()
                else -> true
            }
        }.getOrDefault(false) // A refused check must never cost the notification itself.

    fun intent(context: Context, content: Content): Intent =
        Intent(context.applicationContext, V1NeedAssistanceAlertActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP or
                Intent.FLAG_ACTIVITY_NO_USER_ACTION
            putExtra(EXTRA_TITLE, content.title)
            putExtra(EXTRA_SENDER, content.sender)
            putExtra(EXTRA_CONVERSATION, content.conversation)
            putExtra(EXTRA_AT, content.atMillis)
            putExtra(EXTRA_TAG, content.notificationTag)
            putExtra(EXTRA_ID, content.notificationId)
        }

    /**
     * One request code per posted notification, from its tag and id: a paired-device and a group notification
     * can share an id, and a shared code would let a newer alert replace an older one's extras.
     */
    fun requestCode(content: Content): Int = 31 * content.notificationTag.hashCode() + content.notificationId

    fun pendingIntent(context: Context, content: Content): PendingIntent =
        PendingIntent.getActivity(context.applicationContext, requestCode(content), intent(context, content),
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE)

    fun from(intent: Intent?): Content? {
        val title = intent?.getStringExtra(EXTRA_TITLE) ?: return null
        val conversation = intent.getStringExtra(EXTRA_CONVERSATION)?.takeIf { V1ConversationKey.parse(it) != null }
            ?: return null
        return Content(title, intent.getStringExtra(EXTRA_SENDER), conversation, intent.getLongExtra(EXTRA_AT, 0L),
            intent.getStringExtra(EXTRA_TAG).orEmpty(), intent.getIntExtra(EXTRA_ID, 0))
    }
}

/** The full-screen Need assistance alert (I-222). It holds no board link; Open chat goes to the app. */
class V1NeedAssistanceAlertActivity : ComponentActivity() {
    private var content by mutableStateOf<V1NeedAssistanceAlert.Content?>(null)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        showOverLockScreen()
        val look = AppDisplayPreferences(applicationContext).look()  // D-274
        configureTrailWindow(this, look)
        content = V1NeedAssistanceAlert.from(intent) ?: run { finish(); return }
        setContent {
            TrailTheme(look) {
                content?.let { V1NeedAssistanceAlertScreen(it, onOpen = ::openChat, onDismiss = ::finish) }
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        V1NeedAssistanceAlert.from(intent)?.let { content = it }
    }

    private fun showOverLockScreen() {
        if (Build.VERSION.SDK_INT >= 27) {
            setShowWhenLocked(true)
            setTurnScreenOn(true)
        } else {
            @Suppress("DEPRECATION")
            window.addFlags(WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED or
                WindowManager.LayoutParams.FLAG_TURN_SCREEN_ON)
        }
    }

    /** Opening the chat needs the phone unlocked: ask for it, then open the conversation in the app. */
    private fun openChat() {
        val key = content?.conversation ?: return finish()
        val keyguard = getSystemService(KeyguardManager::class.java)
        if (keyguard == null || !keyguard.isKeyguardLocked) return startConversation(key)
        keyguard.requestDismissKeyguard(this, object : KeyguardManager.KeyguardDismissCallback() {
            override fun onDismissSucceeded() = startConversation(key)
        })
    }

    private fun startConversation(key: String) {
        startActivity(V1ConversationOpenRequests.intent(this, key).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
        finish()
    }
}

@Composable
internal fun V1NeedAssistanceAlertScreen(
    content: V1NeedAssistanceAlert.Content,
    onOpen: () -> Unit,
    onDismiss: () -> Unit,
    nowMillis: Long = System.currentTimeMillis(),
) {
    val colors = MaterialTheme.colorScheme
    Column(
        modifier = Modifier.fillMaxSize().background(colors.errorContainer).windowInsetsPadding(WindowInsets.safeDrawing)
            .verticalScroll(rememberScrollState()).padding(24.dp)
            .semantics { liveRegion = LiveRegionMode.Assertive },
        verticalArrangement = Arrangement.spacedBy(16.dp, Alignment.CenterVertically),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text(V1QuickStatusComposer.label(io.github.nbjelanovic.otprotocol.CompanionQuickStatus.NEED_ASSISTANCE),
            style = MaterialTheme.typography.displaySmall, fontWeight = FontWeight.Bold,
            color = colors.onErrorContainer, textAlign = TextAlign.Center, modifier = Modifier.semantics { heading() })
        Text(content.from, style = MaterialTheme.typography.titleLarge, color = colors.onErrorContainer,
            textAlign = TextAlign.Center)
        V1ConversationRules.timeLabel(content.atMillis, nowMillis).takeIf { it.isNotEmpty() }?.let {
            Text(it, style = MaterialTheme.typography.titleMedium, color = colors.onErrorContainer)
        }
        Spacer(Modifier.heightIn(min = 8.dp))
        Button(onClick = onOpen, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp),
            colors = ButtonDefaults.buttonColors(containerColor = colors.error, contentColor = colors.onError)) {
            Text("Open chat", style = MaterialTheme.typography.titleMedium)
        }
        OutlinedButton(onClick = onDismiss, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp)) {
            Text("Dismiss", style = MaterialTheme.typography.titleMedium, color = colors.onErrorContainer)
        }
    }
}
