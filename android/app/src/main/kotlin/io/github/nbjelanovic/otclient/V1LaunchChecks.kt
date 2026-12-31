package io.github.nbjelanovic.otclient

import android.content.Context
import android.os.SystemClock
import androidx.annotation.StringRes
import androidx.compose.foundation.Image
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.coroutines.yield

/** D-339 item 1.2: the logo stays at least this long, as before. */
internal const val LAUNCH_MIN_MILLIS = 1_800L
/** D-339 Q5: and at most this long; the checks carry on behind the app after it. */
internal const val LAUNCH_CAP_MILLIS = 5_000L
/** A check that failed stays readable this long, or until a tap. */
internal const val LAUNCH_FAILURE_MILLIS = 3_000L

/** Which launch this is: the heading over the check line. */
internal sealed interface V1LaunchKind {
    /** A new install: "Getting MeshTrail ready". */
    data object First : V1LaunchKind
    /** The first launch of a newer version: "Updated to <version>". */
    data class Updated(val version: String) : V1LaunchKind
    /** Any other launch: no heading. */
    data object Again : V1LaunchKind

    companion object {
        /** [freshInstall] from the package dates; [lastRun] the version the logo last finished for. */
        fun of(freshInstall: Boolean, lastRun: String?, version: String): V1LaunchKind = when {
            freshInstall -> First
            lastRun != version -> Updated(version)
            else -> Again
        }
    }
}

/**
 * D-339 item 1.2: what the logo screen really does, provided by the activity. Where none is provided (UI tests of
 * single screens) the logo shows for [LAUNCH_MIN_MILLIS] with no check line.
 */
internal class V1Launch(
    val kind: V1LaunchKind,
    /** Opens this phone's saved chats and contacts. False when some could not be opened. */
    val openStores: () -> Boolean,
    /** Called once the logo screen closes, so the next launch is not taken for an update. */
    val finished: () -> Unit = {},
    /**
     * I-433: the logo screen already closed in this app process (a rotation rebuilt the screen). A new process, also
     * one Android started to reopen the app's task after an update, shows it again.
     */
    val alreadyShown: Boolean = false,
)

/** I-433: whether this app process already showed the logo screen; kept in memory only, never in saved state. */
internal object V1LaunchShown {
    @Volatile var done = false
}

internal val LocalV1Launch = staticCompositionLocalOf<V1Launch?> { null }

/** One line of the launch check: what runs now, or what failed. */
internal enum class V1LaunchLine(@StringRes val text: Int, val failure: Boolean = false) {
    STORES(R.string.launch_check_stores),
    BLUETOOTH(R.string.launch_check_bluetooth),
    DEVICE(R.string.launch_check_device),
    STORES_FAILED(R.string.launch_failed_stores, failure = true),
    BLUETOOTH_OFF(R.string.launch_failed_bluetooth_off, failure = true),
    NEARBY_OFF(R.string.launch_failed_nearby, failure = true),
}

/** The phone's facts the checks read, taken when each check runs. */
internal data class V1LaunchFacts(
    /** The phone's Bluetooth: null when unknown (no adapter, or not yet read). */
    val bluetoothOn: Boolean?,
    val nearbyAllowed: Boolean,
    /** A device is saved and the app is reconnecting to it (it never waits for the connection). */
    val deviceSaved: Boolean,
)

internal fun v1LaunchFacts(state: TrailAppUiState, bluetoothOn: Boolean?): V1LaunchFacts {
    val bluetooth = state as? TrailAppUiState.BluetoothDevice
    val saved = when (bluetooth?.runtimeState) {
        is BleRuntimeState.Reconnecting, BleRuntimeState.FindingReturningOwner, is BleRuntimeState.Connecting,
        is BleRuntimeState.Negotiating, is BleRuntimeState.AwaitingAuthorization, is BleRuntimeState.Ready -> true
        else -> bluetooth?.savedBoardRetryPending == true
    }
    return V1LaunchFacts(bluetoothOn, bluetooth?.permissionState != NearbyDevicesPermissionState.MISSING, saved)
}

/**
 * Runs the checks in order and shows each line as it starts (R3: only checks the app really does; nothing waits to
 * look busy). Returns the failure to show, if any. Nearby devices access is checked only once a device is saved:
 * before setup it is asked for on the Device tab.
 */
internal suspend fun runV1LaunchChecks(
    launch: V1Launch,
    facts: () -> V1LaunchFacts,
    show: (V1LaunchLine) -> Unit,
): V1LaunchLine? {
    show(V1LaunchLine.STORES)
    yield()
    val storesOpened = runCatching { launch.openStores() }.getOrDefault(false)
    if (!storesOpened) return V1LaunchLine.STORES_FAILED
    show(V1LaunchLine.BLUETOOTH)
    yield()
    val now = facts()
    if (now.bluetoothOn == false) return V1LaunchLine.BLUETOOTH_OFF
    if (now.deviceSaved && !now.nearbyAllowed) return V1LaunchLine.NEARBY_OFF
    if (now.deviceSaved) {
        show(V1LaunchLine.DEVICE)
        yield()
    }
    return null
}

/** The phone's saved chats and contacts, opened the way the connected-device service opens them (first one wins). */
internal object V1PhoneStores {
    fun open(context: Context): Boolean {
        val app = context.applicationContext
        val store = V1DirectChatStore.process
        // The same order as the service: the elapsed clock first (A-10), then contacts, then the chats.
        store.elapsedMillis = SystemClock::elapsedRealtime
        store.contacts.attach(AndroidV1ContactStorage(app))
        openDirect(store, app)
        val groups = V1GroupChatStore.process.also { openGroups(it, app) }
        V1ContactPrefsStore.process(app)
        return !store.contacts.readOnly && store.model.opened && groups.opened
    }

    /** I-236, I-617: the chats outside a group and their read marks. */
    fun openDirect(store: V1DirectChatStore, context: Context) {
        store.model.attach(AndroidV1DirectChatStorage(context), V1DirectChatReadMarks.seen)
        V1DirectChatReadMarks.changed = store.model::marksChanged
    }

    /** I-504: the group conversations and their read marks. */
    fun openGroups(store: V1GroupChatStore, context: Context) {
        store.attach(AndroidV1GroupChatStorage(context), V1GroupChatReadMarks.seen)
        V1GroupChatReadMarks.changed = store::save
    }
}

/** D-339 item 1.2: the logo, and near the bottom the launch heading, the check running now and a thin bar. */
@Composable
internal fun V1LaunchScreen(state: TrailAppUiState, bluetoothOn: Boolean?, onDone: () -> Unit) {
    val launch = LocalV1Launch.current
    val reduceMotion = rememberReduceMotion()
    var line by remember { mutableStateOf<V1LaunchLine?>(null) }
    val waitTap = remember { CompletableDeferred<Unit>() }
    val currentState by rememberUpdatedState(state)
    val currentBluetooth by rememberUpdatedState(bluetoothOn)
    val done by rememberUpdatedState(onDone)
    LaunchedEffect(Unit) {
        coroutineScope {
            val shortest = async { delay(LAUNCH_MIN_MILLIS) }
            if (launch != null) {
                val failure = withTimeoutOrNull(LAUNCH_CAP_MILLIS) {
                    runV1LaunchChecks(launch, { v1LaunchFacts(currentState, currentBluetooth) }) { line = it }
                }
                if (failure != null) {
                    line = failure
                    withTimeoutOrNull(LAUNCH_FAILURE_MILLIS) { waitTap.await() }
                }
            }
            shortest.await()
        }
        launch?.finished?.invoke()
        done()
    }
    val failed = line?.failure == true
    Box(Modifier.fillMaxSize()
        .clickable(enabled = failed, interactionSource = remember { MutableInteractionSource() }, indication = null) {
            waitTap.complete(Unit)
        }) {
        // The owner's review of Batch 1: no box around the logo; on Light, a light version of it (dark wordmark,
        // the mark's dots in the Light look's green). Both are the D-091 artwork with its box made transparent.
        val lightLook = MaterialTheme.colorScheme.background.luminance() > 0.5f
        Image(painterResource(if (lightLook) R.drawable.limited_underground_trail_light
                else R.drawable.limited_underground_trail_dark),
            contentDescription = "Limited Underground MeshTrail",
            modifier = Modifier.fillMaxWidth().padding(24.dp).align(Alignment.Center))
        if (launch != null) Column(
            Modifier.align(Alignment.BottomCenter).fillMaxWidth().padding(start = 16.dp, end = 16.dp, bottom = 32.dp)
                .semantics { liveRegion = LiveRegionMode.Polite },
            verticalArrangement = Arrangement.spacedBy(8.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            when (val kind = launch.kind) {
                V1LaunchKind.First -> Text(stringResource(R.string.launch_heading_first),
                    style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface,
                    textAlign = TextAlign.Center)
                is V1LaunchKind.Updated -> Text(stringResource(R.string.launch_heading_updated, kind.version),
                    style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface,
                    textAlign = TextAlign.Center)
                V1LaunchKind.Again -> Unit
            }
            line?.let {
                Text(stringResource(it.text), style = MaterialTheme.typography.bodySmall,
                    color = if (it.failure) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant,
                    textAlign = TextAlign.Center, maxLines = if (it.failure) 3 else 1, overflow = TextOverflow.Ellipsis)
            }
            if (!failed) {
                val bar = Modifier.width(120.dp).height(4.dp)
                // R1: no motion under Remove animations; a still bar shows instead.
                if (reduceMotion) LinearProgressIndicator(progress = { 1f }, modifier = bar,
                    color = MaterialTheme.colorScheme.primary,
                    trackColor = MaterialTheme.colorScheme.surfaceContainerHighest)
                else LinearProgressIndicator(modifier = bar, color = MaterialTheme.colorScheme.primary,
                    trackColor = MaterialTheme.colorScheme.surfaceContainerHighest)
            }
        }
    }
}
