package io.github.nbjelanovic.otclient

import android.content.Context
import android.os.SystemClock
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameMillis
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.pointer.changedToUp
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.LayoutCoordinates
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.LocalAccessibilityManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.disabled
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.onLongClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LifecycleEventEffect
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow

/** D-560: how a call for assistance leaves this phone; one tap is never enough. */
internal enum class V1UrgentWay(val key: String, val label: Int) {
    HOLD("hold", R.string.urgent_way_hold), TWICE("twice", R.string.urgent_way_twice);

    companion object {
        fun stored(value: String?) = entries.firstOrNull { it.key == value } ?: HOLD
    }
}

/** The choice from Settings, kept on this phone only. */
internal object V1UrgentChoice {
    val way = MutableStateFlow(V1UrgentWay.HOLD)
    private var preferences: AppDisplayPreferences? = null

    fun open(context: Context) {
        val opened = AppDisplayPreferences(context.applicationContext)
        preferences = opened
        way.value = V1UrgentWay.stored(opened.urgentWay())
    }

    /** False when it couldn't be saved; then the old way stays. */
    fun choose(next: V1UrgentWay): Boolean {
        if (preferences?.setUrgentWay(next.key) == false) return false
        way.value = next
        return true
    }
}

@Composable
internal fun v1UrgentWay(): V1UrgentWay {
    val context = LocalContext.current
    return remember(context) { V1UrgentChoice.also { it.open(context) } }.way.collectAsState().value
}

/**
 * One red button's hold or first tap. It lives only while its chat is on screen and is never saved, so a call can't
 * leave because of a tap from before.
 */
internal class V1UrgentPress(val way: V1UrgentWay) {
    var holding by mutableStateOf(false)
    /** How much of the button the hold has filled. */
    var part by mutableStateOf(0f)
    /** When the first tap ended. */
    var armedAt by mutableStateOf<Long?>(null)
    /** Let go too early, or only tapped. */
    var early by mutableStateOf(false)
    /** The second tap didn't come. */
    var lapsed by mutableStateOf(false)

    fun begin() {
        if (way == V1UrgentWay.HOLD) { part = 0f; early = false; holding = true }
    }

    /** The finger or key is up, or slid off when not [inside]. True: send now. */
    fun end(pressedAt: Long, releasedAt: Long, inside: Boolean, limitMs: Long): Boolean {
        if (way == V1UrgentWay.HOLD) {
            if (holding) early = true
            holding = false
            return false
        }
        if (!inside) return false
        val first = armedAt
        if (first == null || pressedAt - first >= limitMs) {
            lapsed = false
            armedAt = releasedAt
            return false
        }
        if (pressedAt - first < PAUSE_MS) return false
        armedAt = null
        return true
    }

    fun reset() {
        holding = false
        armedAt = null
        early = false
        lapsed = false
    }

    companion object {
        /** As in the Windows app. */
        const val HOLD_MS = 1_000L
        const val LIMIT_MS = 3_000L
        /** Android counts two taps within 300 ms as one double tap; a second one this soon isn't a decision. */
        const val PAUSE_MS = 500L
        const val LINE_MS = 4_000L
    }
}

/** Need assistance as a button: hold it until it is red, or tap it and then tap it again. */
@Composable
internal fun V1UrgentButton(text: String, press: V1UrgentPress, modifier: Modifier, enabled: Boolean, spoken: String, onSend: () -> Unit) {
    val way = press.way
    val haptics = LocalHapticFeedback.current
    // Whoever set Android to give more time for messages gets it here too.
    val patience = LocalAccessibilityManager.current
    fun time(ms: Long) = patience?.calculateRecommendedTimeoutMillis(ms, containsText = true, containsControls = true) ?: ms
    val limit = time(V1UrgentPress.LIMIT_MS)
    val send by rememberUpdatedState {
        haptics.performHapticFeedback(HapticFeedbackType.LongPress)
        V1Tips.done(if (way == V1UrgentWay.HOLD) V1Tip.HOLD else V1Tip.TWICE)
        onSend()
    }
    LaunchedEffect(press, press.holding) {
        if (!press.holding) return@LaunchedEffect
        // Not an animation: with animations switched off in Android one would be over at once, and the call would leave.
        val start = withFrameMillis { it }
        while (press.part < 1f) press.part = ((withFrameMillis { it } - start).toFloat() / V1UrgentPress.HOLD_MS).coerceAtMost(1f)
        press.holding = false
        send()
    }
    LaunchedEffect(press, press.armedAt) {
        if (press.armedAt == null) return@LaunchedEffect
        delay(limit)
        press.lapsed = true
        press.armedAt = null
    }
    LaunchedEffect(press, press.early) { if (press.early) { delay(time(V1UrgentPress.LINE_MS)); press.early = false } }
    LaunchedEffect(press, press.lapsed) { if (press.lapsed) { delay(V1UrgentPress.LINE_MS); press.lapsed = false } }
    LifecycleEventEffect(Lifecycle.Event.ON_PAUSE) { press.reset() }
    val focused = LocalWindowInfo.current.isWindowFocused
    LaunchedEffect(press, focused, enabled) { if (!focused || !enabled) press.reset() }

    var place by remember { mutableStateOf<LayoutCoordinates?>(null) }
    var keyAt by remember(press) { mutableStateOf<Long?>(null) }
    val armed = press.armedAt != null
    val tapAgain = stringResource(R.string.urgent_tap_again)
    val says = when {
        armed -> stringResource(R.string.urgent_tap_again_spoken)
        press.lapsed -> stringResource(R.string.urgent_not_sent) + " " + spoken
        else -> spoken
    }
    val holdLabel = stringResource(R.string.urgent_way_hold)
    val open = armed || press.holding
    val colors = MaterialTheme.colorScheme
    val red = colors.errorContainer
    Surface(
        modifier.alpha(if (enabled) 1f else 0.5f)
            .semantics(mergeDescendants = true) {
                role = Role.Button
                contentDescription = says
                if (armed || press.lapsed) liveRegion = LiveRegionMode.Polite
                if (!enabled) disabled()
                onClick {
                    val now = SystemClock.uptimeMillis()
                    if (enabled) { press.begin(); if (press.end(now, now, true, limit)) send() }
                    enabled
                }
                // A screen reader's own long press; it can't show how far a hold has come.
                if (way == V1UrgentWay.HOLD) onLongClick(holdLabel) { if (enabled) send(); enabled }
            }
            .onKeyEvent { event ->
                if (!enabled || event.key != Key.Enter && event.key != Key.NumPadEnter && event.key != Key.DirectionCenter) return@onKeyEvent false
                val at = event.nativeKeyEvent.eventTime
                // A key kept down repeats; that is still one press.
                if (event.type == KeyEventType.KeyDown) { if (keyAt == null) { keyAt = at; press.begin() } }
                else if (event.type == KeyEventType.KeyUp) keyAt?.let { keyAt = null; if (press.end(it, at, true, limit)) send() }
                true
            }
            .focusable(enabled)
            .onGloballyPositioned { place = it }
            .pointerInput(press, enabled, limit) {
                if (!enabled) return@pointerInput
                awaitEachGesture {
                    val down = awaitFirstDown()
                    down.consume()
                    // The line under the row moves the button while it is held, so the finger is compared on the screen.
                    val area = place?.boundsInRoot()?.inflate(8.dp.toPx())
                    var up: Long? = null
                    press.begin()
                    try {
                        while (true) {
                            val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                            if (change.isConsumed) break
                            val at = place?.takeIf { it.isAttached }?.localToRoot(change.position)
                            if (area == null || at == null || at !in area) break
                            if (change.changedToUp()) up = change.uptimeMillis
                            change.consume()
                            if (up != null) break
                        }
                    } finally {
                        if (press.end(down.uptimeMillis, up ?: down.uptimeMillis, up != null, limit)) send()
                    }
                }
            }
            .minimumInteractiveComponentSize(),
        shape = RoundedCornerShape(8.dp), color = if (open) colors.surface else red,
        border = BorderStroke(2.dp, red).takeIf { open },
    ) {
        Box {
            V1RedLabel(if (armed) tapAgain else text, if (open) colors.onSurface else colors.onErrorContainer)
            if (press.holding) Box(Modifier.matchParentSize().clearAndSetSemantics {}.drawWithContent {
                clipRect(right = size.width * press.part) { drawRect(red); this@drawWithContent.drawContent() }
            }) { V1RedLabel(text, colors.onErrorContainer) }
        }
    }
}

/** What to do with the red button, under its row. False: nothing to say. */
@Composable
internal fun V1UrgentLine(press: V1UrgentPress): Boolean {
    val line = when {
        press.holding -> R.string.urgent_keep_holding
        press.early -> R.string.urgent_hold_hint
        else -> return false
    }
    V1TipBubble(stringResource(line))
    return true
}

/** Settings, This phone. */
@Composable
internal fun V1UrgentWaySetting() {
    val way = v1UrgentWay()
    var failed by remember { mutableStateOf(false) }
    V1SettingsCard(stringResource(R.string.urgent_way_title)) {
        Column(Modifier.fillMaxWidth().selectableGroup()) {
            V1UrgentWay.entries.forEach { each ->
                Row(Modifier.fillMaxWidth().heightIn(min = 48.dp)
                    .selectable(way == each, role = Role.RadioButton) { failed = !V1UrgentChoice.choose(each) },
                    verticalAlignment = Alignment.CenterVertically) {
                    RadioButton(selected = way == each, onClick = null)
                    Spacer(Modifier.width(12.dp))
                    Text(stringResource(each.label))
                }
            }
        }
        Text(stringResource(R.string.urgent_way_for), style = MaterialTheme.typography.bodySmall)
        if (failed) Text(stringResource(R.string.settings_save_failed), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.error)
    }
}
