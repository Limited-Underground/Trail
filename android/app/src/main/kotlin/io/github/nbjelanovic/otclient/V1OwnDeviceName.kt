package io.github.nbjelanovic.otclient

import androidx.compose.runtime.Composable
import androidx.compose.runtime.SideEffect
import androidx.compose.ui.res.stringResource

/**
 * I-596: the name of this phone's own device, to say which device the app looks for while it is not connected. Android's
 * scan gives no name for a paired device. Kept in memory only, never stored.
 */
internal object V1OwnDeviceName {
    /** The name the device last told; outlives a screen that is built anew. */
    var kept: String? = null

    /** What is known after [runtime], when [kept] was known before it. */
    fun after(runtime: BleRuntimeState?, kept: String?): String? = when (runtime) {
        is BleRuntimeState.Ready -> runtime.session.configuration.let { read ->
            if (read.nameRevision == null) kept else read.deviceName?.let(V1DeviceName::create)?.value
        }
        // Another device is being added.
        is BleRuntimeState.AwaitingAuthorization -> kept.takeIf { setupCode(runtime.companion) == null }
        is BleRuntimeState.Connecting -> kept.takeIf { setupCode(runtime.companion) == null }
        is BleRuntimeState.FactoryResetComplete -> null
        else -> kept
    }

    /** The code on the device's display; only a device found by a setup scan has one. */
    fun setupCode(companion: BleDiscoveredCompanion): String? = V1SetupLabel.create(companion.publicLabel)?.value
}

/** Follows the connection; the name is known until the app itself ends. */
@Composable
internal fun rememberOwnDeviceName(runtime: BleRuntimeState?): String? {
    val name = V1OwnDeviceName.after(runtime, V1OwnDeviceName.kept)
    SideEffect { V1OwnDeviceName.kept = name }
    return name
}

@Composable
internal fun V1ConnectingCard(state: BleRuntimeState.Connecting, ownName: String?) {
    val name = V1OwnDeviceName.setupCode(state.companion) ?: ownName
    StatusCard(stringResource(R.string.connecting_title),
        if (name == null) stringResource(R.string.connecting_body) else stringResource(R.string.connecting_to, name))
}

@Composable
internal fun V1ReconnectingCard(state: BleRuntimeState.Reconnecting, ownName: String?) {
    val name = ownName ?: V1OwnDeviceName.setupCode(state.companion)
    // Support codes stay in the operation log, not on this card (D-221 Q-9).
    if (state.periodic) StatusCard(stringResource(R.string.reconnect_waiting_title),
        if (name == null) stringResource(R.string.reconnect_waiting_body)
        else stringResource(R.string.reconnect_waiting_for, name))
    else StatusCard(stringResource(R.string.reconnecting_title),
        if (name == null) stringResource(R.string.reconnecting_body) else stringResource(R.string.reconnecting_to, name))
}
