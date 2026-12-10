package io.github.nbjelanovic.otclient

import android.content.res.Configuration
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.*
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.text.style.TextOverflow
import kotlinx.coroutines.delay

/**
 * D-219 O5: Android's status and navigation bars stay visible. The app draws edge to edge and
 * [TrailApp] keeps every screen clear of the bars, the camera cut-out and the keyboard.
 */
internal fun configureTrailWindow(activity: ComponentActivity, look: MeshTrailLook = MeshTrailLook.DARK) {
    // D-274: light bar icons on Dark, dark bar icons on Light.
    val transparent = android.graphics.Color.TRANSPARENT
    val style = if (look == MeshTrailLook.LIGHT) SystemBarStyle.light(transparent, transparent)
        else SystemBarStyle.dark(transparent)
    activity.enableEdgeToEdge(statusBarStyle = style, navigationBarStyle = style)
}

/** Icons that are off use this strength of the muted colour: about 6:1 against the app background. */
internal const val V1_STRIP_INACTIVE_ALPHA = 0.7f

/** Device metrics are never substituted with the phone's GPS, battery, or network activity. */
@Composable
internal fun V1StatusStrip(
    state: TrailAppUiState,
    showBuildLabel: Boolean = true,
    buildLabel: String = BuildConfig.APP_BUILD_LABEL,
) {
    val landscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE
    val statusMaxLines = if (landscape) 1 else Int.MAX_VALUE
    val metrics = V1DeviceStatusStripProjector.from(state)
    val session = ((state as? TrailAppUiState.BluetoothDevice)?.runtimeState as? BleRuntimeState.Ready)?.session
    val readAt = session?.statusReadAtMillis
    val active = MaterialTheme.colorScheme.primary
    val muted = MaterialTheme.colorScheme.onSurfaceVariant
    val inactive = muted.copy(alpha = V1_STRIP_INACTIVE_ALPHA)
    // Android's own status bar shows the phone's time, so this strip shows only the device (D-219 O5).
    Column(Modifier.fillMaxWidth()) {
    Row(Modifier.fillMaxWidth().heightIn(min = if (landscape) 28.dp else 48.dp)
        .padding(horizontal = 12.dp, vertical = if (landscape) 2.dp else 8.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
        Canvas(Modifier.size(15.dp, 20.dp).semantics {
            contentDescription = if (metrics.bluetoothConnected) "Bluetooth connected" else "Bluetooth disconnected"
        }) {
            val path = Path().apply {
                moveTo(size.width * .45f, 0f); lineTo(size.width * .45f, size.height)
                lineTo(size.width, size.height * .72f); lineTo(0f, size.height * .23f)
                moveTo(0f, size.height * .77f); lineTo(size.width, size.height * .28f)
                lineTo(size.width * .45f, 0f)
            }
            drawPath(path, if (metrics.bluetoothConnected) active else inactive, style = Stroke(1.5.dp.toPx()))
        }
        Spacer(Modifier.weight(1f))
        // D-221 Q-12: a device that reports no GPS shows no GPS icon.
        if (metrics.gps != V1DeviceGpsStatus.UNAVAILABLE) Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(3.dp),
            modifier = Modifier.semantics(mergeDescendants = true) {
                contentDescription = "Device GPS ${metrics.gps.name.lowercase()}; satellites ${metrics.satellites ?: "unavailable"}"
            }) {
            Canvas(Modifier.size(16.dp)) {
                val color = if (metrics.gps == V1DeviceGpsStatus.CURRENT) active else inactive
                drawCircle(color, radius = size.minDimension * .28f, style = Stroke(1.dp.toPx()))
                drawLine(color, Offset(size.width / 2, 0f), Offset(size.width / 2, size.height * .2f), 1.dp.toPx())
                drawLine(color, Offset(size.width / 2, size.height * .8f), Offset(size.width / 2, size.height), 1.dp.toPx())
                drawLine(color, Offset(0f, size.height / 2), Offset(size.width * .2f, size.height / 2), 1.dp.toPx())
                drawLine(color, Offset(size.width * .8f, size.height / 2), Offset(size.width, size.height / 2), 1.dp.toPx())
            }
            Text(metrics.satellites?.toString() ?: "—", fontSize = 12.sp, maxLines = statusMaxLines)
        }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(3.dp),
            modifier = Modifier.semantics(mergeDescendants = true) {
                contentDescription = "Device battery ${metrics.batteryPercent?.let { "$it percent" } ?: "unavailable"}" +
                    if (metrics.externalPower == true) "; external power" else ""
            }) {
            Canvas(Modifier.size(18.dp, 11.dp)) {
                drawRect(muted, size = androidx.compose.ui.geometry.Size(size.width * .85f, size.height), style = Stroke(1.dp.toPx()))
                drawLine(muted, Offset(size.width, size.height * .3f), Offset(size.width, size.height * .7f), 2.dp.toPx())
            }
            Text(metrics.batteryPercent?.let { "$it%" } ?: "—", fontSize = 12.sp, maxLines = statusMaxLines)
            if (metrics.externalPower == true) Text("+", fontSize = 12.sp, maxLines = statusMaxLines)
        }
        Row(modifier = Modifier.semantics(mergeDescendants = true) {
            contentDescription = "Device sending ${metrics.transmitting?.let { if (it) "yes" else "no" } ?: "unavailable"}. Receiving ${metrics.receiving?.let { if (it) "yes" else "no" } ?: "unavailable"}"
        }) {
            Text("↑", color = if (metrics.transmitting == true) active else inactive, fontSize = 16.sp, maxLines = statusMaxLines)
            Text("↓", color = if (metrics.receiving == true) active else inactive, fontSize = 16.sp, maxLines = statusMaxLines)
            if (metrics.transmitting == null && metrics.receiving == null) Text("—", fontSize = 12.sp, maxLines = statusMaxLines, color = muted)
        }
    }
    if (readAt != null) key(readAt) {
        val statusAge by produceState(statusAgeLabel(readAt, android.os.SystemClock.elapsedRealtime())) {
            while (true) {
                value = statusAgeLabel(readAt, android.os.SystemClock.elapsedRealtime())
                delay(1_000)
            }
        }
        statusAge?.let {
            Text(it, fontSize = 11.sp, lineHeight = 13.sp, color = muted,
                modifier = Modifier.padding(start = 12.dp, end = 12.dp))
        }
    }
    if (showBuildLabel) {
        Text(buildLabel, fontSize = 11.sp, lineHeight = 13.sp,
            maxLines = 2, overflow = TextOverflow.Ellipsis,
            color = muted,
            modifier = Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, bottom = 4.dp).semantics {
                contentDescription = "App build $buildLabel"
            })
    }
    }
}

/** The connected device at a glance (D-221 Q-11): radio, GPS when it has one, battery, last heard. */
@Composable
internal fun DeviceStatusSummary(session: BleActiveSession) {
    // A clock tick only: the age is recomputed from the latest reading on every tick.
    val now by produceState(initialValue = android.os.SystemClock.elapsedRealtime()) {
        while (true) {
            value = android.os.SystemClock.elapsedRealtime()
            delay(1_000)
        }
    }
    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Text("Device status", style = MaterialTheme.typography.titleMedium)
        deviceStatusLines(session, now).forEach { Text(it, style = MaterialTheme.typography.bodyMedium) }
    }
}

internal fun deviceStatusLines(session: BleActiveSession, nowMillis: Long): List<String> {
    val strip = V1DeviceStatusStripProjector.from(
        TrailAppUiState.BluetoothDevice(
            BleRuntimeState.Ready(session), NearbyDevicesPermissionState.GRANTED, false, false,
            DeviceAuthorizationUiState.None,
        ),
    )
    val snapshot = session.snapshot
    return buildList {
        add("Radio: " + when (snapshot.radio) {
            io.github.nbjelanovic.otprotocol.CompanionRadioState.UNAVAILABLE -> "not reported"
            else -> snapshot.radio.publicLabel()
        })
        if (strip.gps != V1DeviceGpsStatus.UNAVAILABLE) add("GPS: ${snapshot.gnss.publicLabel()}")
        add("Battery: " + (strip.batteryPercent?.let { "$it%" } ?: "not reported") +
            if (strip.externalPower == true) " · on external power" else "")
        add("Last heard: " + (session.statusReadAtMillis?.let { lastHeardLabel(nowMillis - it) } ?: "not yet"))
    }
}

internal fun lastHeardLabel(ageMillis: Long): String = when {
    ageMillis < 60_000 -> "just now"
    ageMillis < 120_000 -> "1 minute ago"
    else -> "${ageMillis / 60_000} minutes ago"
}
