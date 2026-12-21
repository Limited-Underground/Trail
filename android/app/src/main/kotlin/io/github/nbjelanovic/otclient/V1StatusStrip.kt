package io.github.nbjelanovic.otclient

import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.material3.Icon
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.res.stringResource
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
    val reduceMotion = rememberReduceMotion()
    Column(Modifier.fillMaxWidth()) {
    Row(Modifier.fillMaxWidth().heightIn(min = if (landscape) 28.dp else 48.dp)
        .padding(horizontal = 12.dp, vertical = if (landscape) 2.dp else 8.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
        // D-339 item 1.4: the device and this phone, joined by a line that carries dots while data really moves.
        V1LinkIcon(metrics, active, muted, inactive, reduceMotion)
        Spacer(Modifier.weight(1f))
        // D-221 Q-12: a device that reports no GPS shows no GPS icon. D-339 item 1.3: a satellite, waves once it has
        // satellite readings.
        if (metrics.gps != V1DeviceGpsStatus.UNAVAILABLE) {
            val gpsLabel = stringResource(when (metrics.gps) {
                V1DeviceGpsStatus.SEARCHING -> R.string.strip_gps_searching
                V1DeviceGpsStatus.CURRENT -> R.string.strip_gps_fix
                V1DeviceGpsStatus.STALE -> R.string.strip_gps_old
                V1DeviceGpsStatus.FAULT -> R.string.strip_gps_fault
                else -> R.string.strip_gps_unknown
            })
            val satellitesLabel = metrics.satellites?.let { stringResource(R.string.strip_satellites, it) }
                ?: stringResource(R.string.strip_satellites_unavailable)
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(3.dp),
                modifier = Modifier.semantics(mergeDescendants = true) {
                    contentDescription = "$gpsLabel; $satellitesLabel"
                }) {
                V1SatelliteIcon(metrics.gps, active, muted, inactive)
                Text(metrics.satellites?.toString() ?: "—", fontSize = 12.sp, maxLines = statusMaxLines, color = muted)
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(3.dp),
            modifier = Modifier.semantics(mergeDescendants = true) {
                contentDescription = "Device battery ${metrics.batteryPercent?.let { "$it percent" } ?: "unavailable"}" +
                    if (metrics.externalPower == true) "; external power" else ""
            }) {
            // The owner's Batch 1 review: the battery fills in proportion to its percentage, in the warning colour at
            // 20 % or less; unknown keeps the empty outline.
            val percent = metrics.batteryPercent
            val fill = if (percent != null && percent <= V1_BATTERY_LOW_PERCENT) MaterialTheme.colorScheme.error else muted
            Canvas(Modifier.size(18.dp, 11.dp)) {
                val stroke = 1.dp.toPx()
                val body = size.width * .85f
                drawRect(muted, size = androidx.compose.ui.geometry.Size(body, size.height), style = Stroke(stroke))
                drawLine(muted, Offset(size.width, size.height * .3f), Offset(size.width, size.height * .7f), 2.dp.toPx())
                if (percent != null && percent > 0) {
                    val inset = stroke + 1.dp.toPx()
                    val inner = body - 2 * inset
                    drawRect(fill, topLeft = Offset(inset, inset),
                        size = androidx.compose.ui.geometry.Size(inner * percent / 100f, size.height - 2 * inset))
                }
            }
            Text(metrics.batteryPercent?.let { "$it%" } ?: "—", fontSize = 12.sp, maxLines = statusMaxLines, color = muted)
            if (metrics.externalPower == true) Text("+", fontSize = 12.sp, maxLines = statusMaxLines, color = muted)
        }
        // D-339 item 1.5: the device's LoRa radio. Each arrow stays lit for the device's own 1.5 s after a reading
        // that saw its counter go up; only the colour changes, so Remove animations changes nothing here.
        val sending = rememberLit(metrics.transmitting == true, metrics.radioReading)
        val hearing = rememberLit(metrics.receiving == true, metrics.radioReading)
        Row(modifier = Modifier.semantics(mergeDescendants = true) {
            contentDescription = "Device sending ${metrics.transmitting?.let { if (sending) "yes" else "no" } ?: "unavailable"}. Receiving ${metrics.receiving?.let { if (hearing) "yes" else "no" } ?: "unavailable"}"
        }) {
            Text("↑", color = if (sending) active else inactive, fontSize = 16.sp, maxLines = statusMaxLines)
            Text("↓", color = if (hearing) active else inactive, fontSize = 16.sp, maxLines = statusMaxLines)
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

/** D-339 item 1.5: the device's own screen keeps its TX/RX arrow lit this long (kLoraActivityVisibleMs). */
internal const val V1_LORA_LIT_MILLIS = 1_500L
/** The battery fill turns the warning colour at or below this percentage. */
internal const val V1_BATTERY_LOW_PERCENT = 20
/** D-339 item 1.4: the dots move this long after each Bluetooth message. */
internal const val V1_LINK_FLOW_MILLIS = 1_000L

/** True for [V1_LORA_LIT_MILLIS] after each new [reading] that had [on]. */
@Composable
private fun rememberLit(on: Boolean, reading: Long?): Boolean {
    var lit by remember { mutableStateOf(false) }
    LaunchedEffect(on, reading) {
        if (!on) { lit = false; return@LaunchedEffect }
        lit = true
        delay(V1_LORA_LIT_MILLIS)
        lit = false
    }
    return lit
}

/** True for [V1_LINK_FLOW_MILLIS] after [at] (elapsed clock); false for no traffic yet (0). */
@Composable
private fun rememberFlowing(at: Long): Boolean {
    var flowing by remember { mutableStateOf(false) }
    LaunchedEffect(at) {
        val left = if (at == 0L) 0L else V1_LINK_FLOW_MILLIS - (V1LinkActivity.clock() - at)
        if (left <= 0) { flowing = false; return@LaunchedEffect }
        flowing = true
        delay(left)
        flowing = false
    }
    return flowing
}

/**
 * D-339 item 1.4, about 48 × 20 dp: the device (the Device tab's drawing), a line and a phone. Not connected: muted,
 * the line broken. Connecting: a dotted line. Connected: primary, a solid line; for about 1 s after a Bluetooth message
 * three dots move along it, toward the device when the phone sends and toward the phone when it receives. Under
 * Remove animations the line brightens instead of carrying dots.
 */
@Composable
private fun V1LinkIcon(metrics: V1DeviceStatusStripState, active: Color, muted: Color, inactive: Color,
                       reduceMotion: Boolean) {
    val connected = metrics.bluetoothConnected
    val label = stringResource(when {
        connected -> R.string.strip_link_connected
        metrics.linkConnecting -> R.string.strip_link_connecting
        else -> R.string.strip_link_disconnected
    })
    val sentAt by V1LinkActivity.sent.collectAsState()
    val receivedAt by V1LinkActivity.received.collectAsState()
    val sending = connected && rememberFlowing(sentAt)
    val receiving = connected && rememberFlowing(receivedAt)
    val moving = (sending || receiving) && !reduceMotion
    val phase = if (moving) {
        val transition = rememberInfiniteTransition(label = "link")
        transition.animateFloat(0f, 1f, infiniteRepeatable(tween(600, easing = LinearEasing)), label = "dots").value
    } else 0f
    val colour = when {
        connected -> active
        metrics.linkConnecting -> muted
        else -> inactive
    }
    val broken = MaterialTheme.colorScheme.error
    Row(verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier.semantics(mergeDescendants = true) { contentDescription = label }) {
        Icon(V1AppIcons.Device, contentDescription = null, tint = colour, modifier = Modifier.size(16.dp))
        Canvas(Modifier.size(16.dp, 20.dp)) {
            val y = size.height / 2
            val stroke = 1.5.dp.toPx()
            val bright = connected && (sending || receiving) && reduceMotion
            // While dots move the line dims, so the dots stand out; under Remove animations it brightens instead.
            val line = when {
                bright -> colour
                moving -> colour.copy(alpha = 0.3f)
                connected -> colour.copy(alpha = 0.6f)
                else -> colour
            }
            when {
                connected -> drawLine(line, Offset(0f, y), Offset(size.width, y), stroke)
                metrics.linkConnecting -> drawLine(line, Offset(0f, y), Offset(size.width, y), stroke,
                    pathEffect = androidx.compose.ui.graphics.PathEffect.dashPathEffect(floatArrayOf(2.dp.toPx(), 2.dp.toPx())))
                else -> {
                    // The owner's Batch 1 review: a solid line with a red ✕ in the middle, the link broken.
                    drawLine(line, Offset(0f, y), Offset(size.width, y), stroke)
                    val arm = 3.dp.toPx()
                    val mid = Offset(size.width / 2, y)
                    val cross = 1.8.dp.toPx()
                    drawLine(broken, Offset(mid.x - arm, mid.y - arm), Offset(mid.x + arm, mid.y + arm), cross)
                    drawLine(broken, Offset(mid.x - arm, mid.y + arm), Offset(mid.x + arm, mid.y - arm), cross)
                }
            }
            if (moving) {
                // Toward the device (left) while the phone sends, toward the phone (right) while it receives.
                val towardPhone = receiving && !sending || (receiving && receivedAt >= sentAt)
                for (i in 0 until 3) {
                    val t = (phase + i / 3f) % 1f
                    val x = if (towardPhone) t * size.width else (1f - t) * size.width
                    drawCircle(colour, radius = 2.dp.toPx(), center = Offset(x, y))
                }
            }
        }
        Canvas(Modifier.size(10.dp, 16.dp)) {
            val stroke = 1.5.dp.toPx()
            drawRoundRect(colour, topLeft = Offset(stroke / 2, stroke / 2),
                size = androidx.compose.ui.geometry.Size(size.width - stroke, size.height - stroke),
                cornerRadius = androidx.compose.ui.geometry.CornerRadius(2.dp.toPx()), style = Stroke(stroke))
            drawLine(colour, Offset(size.width * .35f, size.height - 3.dp.toPx()),
                Offset(size.width * .65f, size.height - 3.dp.toPx()), stroke)
        }
    }
}

/** D-339 item 1.3, 18 dp: a satellite (body and two panels); two waves with a fix, one when the fix is old. */
@Composable
private fun V1SatelliteIcon(gps: V1DeviceGpsStatus, active: Color, muted: Color, inactive: Color) {
    val colour = when (gps) {
        V1DeviceGpsStatus.CURRENT -> active
        V1DeviceGpsStatus.STALE -> muted
        else -> inactive
    }
    val waves = when (gps) {
        V1DeviceGpsStatus.CURRENT -> 2
        V1DeviceGpsStatus.STALE -> 1
        else -> 0
    }
    Canvas(Modifier.size(18.dp)) {
        val stroke = 1.2.dp.toPx()
        val unit = size.minDimension / 18f
        // The satellite lies on the diagonal, lower left; the waves leave its upper-right corner.
        rotate(-45f, pivot = Offset(7 * unit, 11 * unit)) {
            drawRect(colour, topLeft = Offset(5 * unit, 9 * unit),
                size = androidx.compose.ui.geometry.Size(4 * unit, 4 * unit), style = Stroke(stroke))
            drawRect(colour, topLeft = Offset(0f, 9.5f * unit),
                size = androidx.compose.ui.geometry.Size(4 * unit, 3 * unit), style = Stroke(stroke))
            drawRect(colour, topLeft = Offset(10 * unit, 9.5f * unit),
                size = androidx.compose.ui.geometry.Size(4 * unit, 3 * unit), style = Stroke(stroke))
        }
        for (i in 1..waves) {
            val r = (3f + 3f * i) * unit
            drawArc(colour, startAngle = -90f, sweepAngle = 90f, useCenter = false,
                topLeft = Offset(9 * unit - r, 9 * unit - r), size = androidx.compose.ui.geometry.Size(2 * r, 2 * r),
                style = Stroke(stroke))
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
