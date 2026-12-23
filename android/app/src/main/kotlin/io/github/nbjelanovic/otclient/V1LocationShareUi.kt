package io.github.nbjelanovic.otclient

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.location.LocationManager
import android.net.Uri
import android.os.Build
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.StringRes
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.heightIn
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionFeature
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import kotlinx.coroutines.delay

/** What the phone itself allows, for the step it still needs while the device has no GPS fix (D-287). */
internal data class V1PhoneLocationAccess(
    val precise: Boolean,
    /** "Allow all the time" (always true before Android 10, where foreground access covers it). */
    val allTheTime: Boolean,
    val gpsOn: Boolean,
    /** Background connection keeps the link while MeshTrail is closed (D-257). */
    val backgroundConnection: Boolean,
)

/** The one thing to ask of the person next so this phone can feed its device. */
internal enum class V1PhoneLocationStep { NONE, ALLOW_PRECISE, TURN_ON_GPS, ALLOW_ALL_THE_TIME, BACKGROUND_CONNECTION }

/** The words and the next step for location that stays on (D-286 to D-291), kept apart from Compose for tests. */
internal object V1LocationShareRules {
    /**
     * D-393 (I-500, requirement 6): a member of a group whose sharing is Required can't stop sharing and stay; the
     * note to leave the group takes Stop sharing's place. D-395: the administrator (who shares from the start, D-360)
     * is told to end the group instead. Null: Stop sharing shows.
     */
    @StringRes
    fun groupStopNote(locationRule: Int, administrator: Boolean?): Int? = when {
        locationRule != 2 -> null
        administrator == true -> R.string.location_group_requires_sharing_admin
        else -> R.string.location_group_requires_sharing
    }

    @StringRes
    fun mine(status: V1LocationScopeStatus): Int = when (status.sharing) {
        V1MySharing.UNKNOWN -> R.string.location_mine_unknown
        V1MySharing.OFF -> R.string.location_mine_off
        V1MySharing.DEVICE_GPS -> R.string.location_mine_device_gps
        V1MySharing.PHONE_GPS -> R.string.location_mine_phone_gps
        V1MySharing.NO_FIX -> R.string.location_mine_no_fix
    }

    /** Asked only while sharing is on and the device's GPS has no fix: precise first, then GPS, then all the time. */
    fun step(status: V1LocationScopeStatus, access: V1PhoneLocationAccess): V1PhoneLocationStep = when {
        !status.on || !status.phoneNeeded -> V1PhoneLocationStep.NONE
        !access.precise -> V1PhoneLocationStep.ALLOW_PRECISE
        !access.gpsOn -> V1PhoneLocationStep.TURN_ON_GPS
        !access.allTheTime -> V1PhoneLocationStep.ALLOW_ALL_THE_TIME
        !access.backgroundConnection -> V1PhoneLocationStep.BACKGROUND_CONNECTION
        else -> V1PhoneLocationStep.NONE
    }

    /** After Share on. */
    @StringRes
    fun shareResult(result: CompanionLocationStatus?): Int? = when (result) {
        CompanionLocationStatus.OK -> null
        CompanionLocationStatus.DENIED -> R.string.location_share_refused
        CompanionLocationStatus.UNAVAILABLE, null -> R.string.location_share_failed
    }

    /** After Request location; [status] is the device's answer that came with it. */
    @StringRes
    fun requestResult(result: CompanionLocationStatus?, status: V1LocationScopeStatus): Int = when (result) {
        CompanionLocationStatus.OK -> R.string.location_request_sent
        CompanionLocationStatus.DENIED ->
            if (status.peerShares) R.string.location_request_too_soon else R.string.location_request_not_sharing
        CompanionLocationStatus.UNAVAILABLE, null -> R.string.location_request_failed
    }
}

/** This chat's or group's sharing as the device last said, read again while it is on screen. */
@Stable
internal class V1LocationShare internal constructor(
    /** I-380: the chat, so a Stop that waits is kept for its device ([V1PendingStops]); null: a group's scope. */
    private val chat: io.github.nbjelanovic.otprotocol.CompanionDirectBinding? = null,
    private val authority: () -> V1GroupLocationAuthority?,
) {
    internal constructor(authority: () -> V1GroupLocationAuthority?) : this(null, authority)

    var status by mutableStateOf(V1LocationScopeStatus.UNKNOWN)
        private set
    /** The last thing a tap here led to (refused, sent, failed), until the next tap. */
    @get:StringRes
    var message by mutableStateOf<Int?>(null)
        internal set
    var waiting by mutableStateOf(false)
        private set

    internal fun current(): V1GroupLocationAuthority? = runCatching(authority).getOrNull()?.takeIf { it.isCurrent() }

    /** The exact scope's key, the last time there was one (a group's, while the link is down). */
    private var lastKey: V1LocationKey? = null
    private fun key(): V1LocationKey? = current()?.binding?.audience?.key ?: lastKey
    private fun stopWaitingNow(): Boolean = chat?.let(V1PendingStops::waitingFor) ?: key()?.let(V1PendingStops::waitingFor) ?: false
    private fun cancelStop() { chat?.let(V1PendingStops::cancel) ?: key()?.let(V1PendingStops::cancel) }
    /** False: nothing to keep the Stop for. */
    private fun keepStop(): Boolean {
        chat?.let { V1PendingStops.addChat(it); return true }
        val key = key() ?: return false
        V1PendingStops.addScope(key)
        return true
    }

    /**
     * I-380 (2026-12-17 pm bench): Stop sharing tapped while the chat was not connected (its device restarting) was
     * dropped with no word, and sharing stayed on. Such a Stop now waits in [V1PendingStops]: the connected-device
     * service sends it as soon as the device lists a chat with that device again (the same one, or the one started
     * again), whatever screen is open while the app runs, and keeps it until the device takes it. Until then this
     * says it has not stopped yet.
     */
    val stopWaiting: Boolean get() = stopPending

    private var stopPending by mutableStateOf(chat != null && V1PendingStops.waitingFor(chat))

    fun read() {
        current()?.binding?.audience?.key?.let { lastKey = it }
        // The service sends it and lets it go once the device answered; this only says whether it still waits.
        stopPending = stopWaitingNow()
        if (!stopPending && message == R.string.location_stop_not_yet) message = null
        if (stopPending && message == null && current() == null) message = R.string.location_stop_not_yet
        status = current()?.board?.status() ?: V1LocationScopeStatus.UNKNOWN
    }
    fun refresh() { current()?.board?.refresh() }

    /** Each tap's number: an answer to an older tap (a Share on that Stop replaced) changes nothing on screen. */
    private var tap = 0

    fun shareOn() {
        val board = current()?.board ?: run { message = R.string.location_share_failed; return }
        // A Stop still waiting gives way to the newer tap.
        cancelStop()
        stopPending = false
        message = null
        waiting = true
        val mine = ++tap
        board.shareOn { result ->
            if (mine != tap) return@shareOn
            waiting = false
            message = V1LocationShareRules.shareResult(result)
            read()
        }
    }

    fun shareOff() {
        tap++
        waiting = false
        // #526 bench: every Stop is kept until the device took it (a refusal, as for a chat not Ready, is "not now").
        // Sent now when the device can take it; otherwise, and after a refusal, the service sends it.
        val kept = keepStop()
        val sent = current()?.board?.shareOff() == true
        stopPending = kept
        message = when {
            sent -> null
            kept -> R.string.location_stop_not_yet
            // Nothing to keep it for: said plainly, never dropped silently.
            else -> R.string.location_stop_failed
        }
        read()
    }

    fun request() {
        val board = current()?.board ?: run { message = R.string.location_request_failed; return }
        message = null
        waiting = true
        val mine = ++tap
        board.request { result ->
            if (mine != tap) return@request
            waiting = false
            read()
            message = V1LocationShareRules.requestResult(result, status)
        }
    }
}

/**
 * Polls the device's answer each second (and asks it again every 5 s) while the controls are on screen and the app is
 * started; in the background the service's own 30 s reads are enough.
 */
@Composable
internal fun rememberV1LocationShare(
    key: Any,
    /** I-380: the chat, for a Stop that waits for its device. */
    chat: io.github.nbjelanovic.otprotocol.CompanionDirectBinding? = null,
    authority: () -> V1GroupLocationAuthority?,
): V1LocationShare {
    val latest by rememberUpdatedState(authority)
    val share = remember(key) { V1LocationShare(chat) { latest() } }
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    LaunchedEffect(share, lifecycle) {
        lifecycle.repeatOnLifecycle(Lifecycle.State.STARTED) {
            var tick = 0
            while (true) {
                if (tick++ % 5 == 0) share.refresh()
                share.read()
                delay(1_000)
            }
        }
    }
    return share
}

internal fun Context.phoneLocationAccess(): V1PhoneLocationAccess {
    val precise = checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
    val always = Build.VERSION.SDK_INT < 29 ||
        checkSelfPermission(Manifest.permission.ACCESS_BACKGROUND_LOCATION) == PackageManager.PERMISSION_GRANTED
    val gps = runCatching {
        getSystemService(LocationManager::class.java)?.isProviderEnabled(LocationManager.GPS_PROVIDER) == true
    }.getOrDefault(false)
    return V1PhoneLocationAccess(precise, always, gps, AndroidBackgroundConnectionChoice(this).load())
}

/**
 * I-380: a chat that is not Ready now (reconnecting, renewing its keys). Sharing the device still keeps for it is
 * said and can be turned off; turning it on waits for the chat. Nothing shows while the device shares nothing.
 */
@Composable
internal fun V1LocationStopOnly(share: V1LocationShare) {
    val status = share.status
    // I-380: a Stop that waits for the chat says so, whatever the last read said.
    if (share.stopWaiting) {
        Text(stringResource(R.string.location_stop_not_yet), color = MaterialTheme.colorScheme.error)
        return
    }
    share.message?.takeIf { it == R.string.location_stop_failed }?.let {
        Text(stringResource(it), color = MaterialTheme.colorScheme.error)
    }
    if (!status.on) return
    Text(stringResource(V1LocationShareRules.mine(status)))
    TextButton(onClick = share::shareOff, modifier = Modifier.heightIn(min = 48.dp)) {
        Text(stringResource(R.string.location_stop_sharing))
    }
}

/**
 * My sharing in one chat or group: the line, Share my location or Stop sharing, the one step the phone still needs
 * while the device has no GPS fix, and (chats only, D-288) Request location while the other person shares.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun V1LocationShareControls(share: V1LocationShare, connected: Boolean, chat: Boolean,
    @StringRes stopNote: Int? = null) {
    // I-440: sharing in a chat and in a group are separate device features.
    V1FeatureGate(if (chat) CompanionFeature.TIMED_LOCATION_SHARING else CompanionFeature.GROUP_LOCATIONS) {
        V1LocationShareControlsShown(share, connected, chat, stopNote)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun V1LocationShareControlsShown(share: V1LocationShare, connected: Boolean, chat: Boolean, @StringRes stopNote: Int?) {
    val context = LocalContext.current
    var access by remember { mutableStateOf(context.phoneLocationAccess()) }
    var explain by remember { mutableStateOf(false) }
    var settingsUnavailable by remember { mutableStateOf(false) }
    // Android asks "Allow all the time" only so often; after a refusal it is chosen in the app's settings.
    var alwaysRefused by remember { mutableStateOf(false) }
    val precise = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        access = context.phoneLocationAccess()
    }
    val always = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        access = context.phoneLocationAccess()
        alwaysRefused = !granted && !access.allTheTime
    }
    val status = share.status
    // Read again as the status is (each second): a permission changed in Android settings shows on return.
    LaunchedEffect(status) { access = context.phoneLocationAccess() }
    Text(stringResource(V1LocationShareRules.mine(status)))
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (status.on && stopNote != null) {
            // D-393: a Required group's member stops sharing only by leaving the group.
            Text(stringResource(stopNote), style = MaterialTheme.typography.bodyMedium)
        } else if (status.on) {
            TextButton(onClick = share::shareOff, modifier = Modifier.heightIn(min = 48.dp)) {
                Text(stringResource(R.string.location_stop_sharing))
            }
        } else {
            // Until the device has answered (UNKNOWN) the button shows but waits: sharing may already be on.
            OutlinedButton(onClick = share::shareOn,
                enabled = connected && !share.waiting && status.sharing == V1MySharing.OFF,
                modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.location_share_my_location)) }
        }
        when (V1LocationShareRules.step(status, access)) {
            V1PhoneLocationStep.ALLOW_PRECISE -> OutlinedButton(onClick = {
                precise.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
            }, modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.location_allow_phone)) }
            V1PhoneLocationStep.TURN_ON_GPS -> OutlinedButton(onClick = {
                settingsUnavailable = runCatching {
                    context.startActivity(Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS))
                }.isFailure
            }, modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.location_turn_on_phone_gps)) }
            V1PhoneLocationStep.ALLOW_ALL_THE_TIME -> if (alwaysRefused) OutlinedButton(onClick = {
                runCatching { context.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                    Uri.fromParts("package", context.packageName, null))) }
            }, modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.location_open_app_settings)) }
            else OutlinedButton(onClick = { explain = true },
                modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.location_allow_all_the_time)) }
            V1PhoneLocationStep.BACKGROUND_CONNECTION, V1PhoneLocationStep.NONE -> Unit
        }
        if (chat && status.peerShares) V1FeatureGate(CompanionFeature.REQUEST_LOCATION) {
            OutlinedButton(onClick = share::request, enabled = connected && status.canRequest && !share.waiting,
                modifier = Modifier.heightIn(min = 48.dp)) { Text(stringResource(R.string.location_request)) }
        }
    }
    val step = V1LocationShareRules.step(status, access)
    // I-412: the other device had no fresh position for the request; said instead of nothing.
    if (chat && status.peerNoFix) Text(stringResource(R.string.location_request_no_fix),
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    if (status.on && status.phoneNeeded) Text(stringResource(R.string.location_phone_sends),
        style = MaterialTheme.typography.bodySmall)
    if (step == V1PhoneLocationStep.BACKGROUND_CONNECTION) Text(stringResource(R.string.location_needs_background_connection),
        style = MaterialTheme.typography.bodySmall)
    if (alwaysRefused && step == V1PhoneLocationStep.ALLOW_ALL_THE_TIME) Text(stringResource(R.string.location_all_the_time_in_settings),
        style = MaterialTheme.typography.bodySmall)
    if (settingsUnavailable && step == V1PhoneLocationStep.TURN_ON_GPS) Text(stringResource(R.string.location_open_settings))
    share.message?.let { Text(stringResource(it), color = if (it == R.string.location_request_sent)
        MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.error) }
    Text(stringResource(R.string.location_stays_on_note), style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant)
    if (explain) {
        // Prominent disclosure before Android's "Allow all the time" (Google Play background location policy).
        AlertDialog(
            onDismissRequest = { explain = false },
            title = { Text(stringResource(R.string.location_all_the_time_title)) },
            text = { Text(stringResource(R.string.location_all_the_time_body)) },
            confirmButton = {
                TextButton(onClick = {
                    explain = false
                    if (Build.VERSION.SDK_INT >= 29) {
                        val asked = runCatching { always.launch(Manifest.permission.ACCESS_BACKGROUND_LOCATION) }.isSuccess
                        if (!asked) runCatching {
                            context.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                                Uri.fromParts("package", context.packageName, null)))
                        }
                    }
                }) { Text(stringResource(R.string.location_all_the_time_continue)) }
            },
            dismissButton = {
                TextButton(onClick = { explain = false }) { Text(stringResource(R.string.location_not_now)) }
            },
        )
    }
}
