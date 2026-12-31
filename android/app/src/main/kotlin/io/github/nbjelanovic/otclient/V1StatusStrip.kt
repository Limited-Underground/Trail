package io.github.nbjelanovic.otclient

import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.material3.Icon
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.graphics.graphicsLayer
import android.content.res.Configuration
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.*
import androidx.compose.material3.LocalTextStyle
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
import androidx.compose.ui.text.rememberTextMeasurer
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
    // D-358 (owner, canvas board 8.1): on narrow screens the dBm number drops first, then the needle; the link and
    // the device group always stay. The dBm sits above the link, so it adds height, not width: it drops in the short
    // (landscape) strip and at very large text.
    val widthDp = with(LocalDensity.current) { LocalWindowInfo.current.containerSize.width.toDp().value }
    val showDbm = !landscape && LocalDensity.current.fontScale <= V1_STRIP_DBM_MAX_FONT_SCALE
    val needleAllowed = widthDp >= V1_STRIP_NEEDLE_MIN_WIDTH_DP
    val rssi = session?.phoneSignal?.rssiDbm?.takeIf { metrics.bluetoothConnected }
    val volts = metrics.batteryMillivolts?.let(V1Diagnostics::volts)
    BoxWithConstraints(Modifier.fillMaxWidth()) {
    val (voltage, showNeedle) = if (volts == null) V1VoltagePlace.NONE to needleAllowed
        else rememberVoltagePlace(maxWidth.value, metrics, showDbm && rssi != null, needleAllowed, landscape)
    Row(Modifier.fillMaxWidth().heightIn(min = if (landscape) 28.dp else 48.dp)
        .padding(horizontal = 12.dp, vertical = if (landscape) 2.dp else 8.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
        // D-358: a small north needle from the phone's heading, while the app is in front.
        if (showNeedle) V1NorthNeedle(muted, reduceMotion)
        // D-339 item 1.4 and D-358: this phone and the device, joined by a line that carries dots while data really
        // moves, with the Bluetooth signal the phone reads above the link.
        V1LinkIcon(metrics, active, muted, inactive, reduceMotion, rssi = rssi, showDbm = showDbm)
        Spacer(Modifier.weight(1f))
        // D-221 Q-12: a device that reports no GPS shows no GPS icon. D-339 item 1.3: a satellite, waves once it has
        // satellite readings.
        if (metrics.gps != V1DeviceGpsStatus.UNAVAILABLE) {
            val bars = v1GpsBars(metrics.gps, metrics.satellites)
            val gpsLabel = stringResource(when {
                metrics.gps == V1DeviceGpsStatus.SEARCHING -> R.string.strip_gps_searching
                metrics.gps == V1DeviceGpsStatus.STALE -> R.string.strip_gps_old
                metrics.gps != V1DeviceGpsStatus.CURRENT -> R.string.strip_gps_none
                bars == 3 -> R.string.strip_gps_strong
                bars == 2 -> R.string.strip_gps_good
                else -> R.string.strip_gps_weak
            })
            val satellitesLabel = metrics.satellites?.let { stringResource(R.string.strip_satellites, it) }
                ?: stringResource(R.string.strip_satellites_unavailable)
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(3.dp),
                modifier = Modifier.semantics(mergeDescendants = true) {
                    contentDescription = "$gpsLabel, $satellitesLabel"
                }) {
                V1SatelliteIcon(metrics.gps, bars, active, muted, inactive, reduceMotion)
                Text(metrics.satellites?.toString() ?: "—", fontSize = 12.sp, maxLines = statusMaxLines, color = muted)
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(3.dp),
            modifier = Modifier.semantics(mergeDescendants = true) {
                contentDescription = "Device battery ${metrics.batteryPercent?.let { "$it percent" } ?: "unavailable"}" +
                    (metrics.batteryMillivolts?.let { ", ${V1Diagnostics.volts(it).removeSuffix(" V")} volts" } ?: "") +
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
            val percentText = metrics.batteryPercent?.let { "$it%" } ?: "—"
            // D-517: the voltage beside the percentage, or under it where the line has no room.
            Column(horizontalAlignment = Alignment.End) {
                Text(if (voltage == V1VoltagePlace.BESIDE) "$percentText · $volts" else percentText, fontSize = 12.sp,
                    maxLines = if (voltage == V1VoltagePlace.NONE) statusMaxLines else 1, color = muted,
                    lineHeight = if (voltage == V1VoltagePlace.BELOW) 14.sp else androidx.compose.ui.unit.TextUnit.Unspecified)
                if (voltage == V1VoltagePlace.BELOW) Text(volts.orEmpty(), fontSize = 10.sp, lineHeight = 12.sp,
                    maxLines = 1, color = muted)
            }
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
        // D-080: the build label as a screen reader says it, in the app's language.
        val spokenBuild = stringResource(R.string.strip_build_label, buildLabel)
        Text(buildLabel, fontSize = 11.sp, lineHeight = 13.sp,
            maxLines = 2, overflow = TextOverflow.Ellipsis,
            color = muted,
            modifier = Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, bottom = 4.dp).semantics {
                contentDescription = spokenBuild
            })
    }
    }
}

/** D-517: where the battery voltage goes. */
internal enum class V1VoltagePlace { BESIDE, BELOW, NONE }

/**
 * D-517: the voltage goes beside the percentage where the line has [room] for it, else under it, and then the needle
 * drops before the voltage does. In the short landscape strip nothing goes under anything. All widths in dp, without
 * the needle, which takes [needle].
 */
internal fun v1VoltagePlace(room: Float, beside: Float, below: Float, needle: Float, needleAllowed: Boolean,
                            landscape: Boolean): Pair<V1VoltagePlace, Boolean> {
    val places = listOf(V1VoltagePlace.BESIDE to beside, V1VoltagePlace.BELOW to below)
        .filter { !landscape || it.first == V1VoltagePlace.BESIDE }
    for (shown in listOf(true, false)) {
        if (shown && !needleAllowed) continue
        places.firstOrNull { it.second + (if (shown) needle else 0f) <= room }?.let { return it.first to shown }
    }
    return V1VoltagePlace.NONE to needleAllowed
}

/** Counted with the widest values, so the strip doesn't rearrange itself when a number gets a digit more. */
@Composable
private fun rememberVoltagePlace(room: Float, metrics: V1DeviceStatusStripState, dbm: Boolean, needleAllowed: Boolean,
                                 landscape: Boolean): Pair<V1VoltagePlace, Boolean> {
    val measurer = rememberTextMeasurer()
    val style = LocalTextStyle.current
    val density = LocalDensity.current
    val widestDbm = stringResource(R.string.strip_signal_dbm, "-100")
    val gps = metrics.gps != V1DeviceGpsStatus.UNAVAILABLE
    return remember(room, dbm, needleAllowed, landscape, style, density, widestDbm, gps) {
        fun wide(text: String, size: Int) = with(density) {
            measurer.measure(text, style.copy(fontSize = size.sp), softWrap = false, maxLines = 1).size.width.toDp().value + 1f
        }
        // The strip's margins, the link, the gaps around the free space, and the arrows; then the satellite and battery.
        val others = 24f + maxOf(42f, if (dbm) wide(widestDbm, 10) else 0f) + 20f + wide("↑", 16) + wide("↓", 16) +
            (if (gps) 18f + 3f + wide("99", 12) + 10f else 0f) + 18f + 3f + 3f + wide("+", 12) + 10f
        v1VoltagePlace(room, others + wide("100% · 4.44 V", 12), others + maxOf(wide("100%", 12), wide("4.44 V", 10)),
            needle = 26f, needleAllowed, landscape)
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
                       reduceMotion: Boolean, rssi: Int? = null, showDbm: Boolean = true) {
    val connected = metrics.bluetoothConnected
    val linkWords = stringResource(when {
        connected -> R.string.strip_link_connected
        metrics.linkConnecting -> R.string.strip_link_connecting
        else -> R.string.strip_link_disconnected
    })
    // D-358: the signal in dBm and in words (strong, fair, weak), spoken with the link.
    val label = if (connected && rssi != null) {
        val words = stringResource(when (v1SignalStrength(rssi)) {
            V1SignalStrength.STRONG -> R.string.strip_signal_strong
            V1SignalStrength.FAIR -> R.string.strip_signal_fair
            V1SignalStrength.WEAK -> R.string.strip_signal_weak
        })
        "$linkWords, " + stringResource(R.string.strip_signal_spoken, rssi.toString(), words)
    } else linkWords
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
    Column(horizontalAlignment = Alignment.CenterHorizontally,
        modifier = Modifier.semantics(mergeDescendants = true) { contentDescription = label }) {
    // The number is always muted: it reads as a measurement, not a warning (D-358).
    if (showDbm && rssi != null) Text(stringResource(R.string.strip_signal_dbm, rssi.toString()), fontSize = 10.sp,
        lineHeight = 12.sp, color = muted, maxLines = 1,
        style = androidx.compose.ui.text.TextStyle(fontFeatureSettings = "tnum"))
    Row(verticalAlignment = Alignment.CenterVertically) {
        // D-358: the phone first, then the device.
        Canvas(Modifier.size(10.dp, 16.dp)) {
            val stroke = 1.5.dp.toPx()
            drawRoundRect(colour, topLeft = Offset(stroke / 2, stroke / 2),
                size = androidx.compose.ui.geometry.Size(size.width - stroke, size.height - stroke),
                cornerRadius = androidx.compose.ui.geometry.CornerRadius(2.dp.toPx()), style = Stroke(stroke))
            drawLine(colour, Offset(size.width * .35f, size.height - 3.dp.toPx()),
                Offset(size.width * .65f, size.height - 3.dp.toPx()), stroke)
        }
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
                // Toward the device (right) while the phone sends, toward the phone (left) while it receives.
                val towardPhone = receiving && !sending || (receiving && receivedAt >= sentAt)
                for (i in 0 until 3) {
                    val t = (phase + i / 3f) % 1f
                    val x = if (towardPhone) (1f - t) * size.width else t * size.width
                    drawCircle(colour, radius = 2.dp.toPx(), center = Offset(x, y))
                }
            }
        }
        Icon(V1AppIcons.Device, contentDescription = null, tint = colour, modifier = Modifier.size(16.dp))
    }
    }
}

/** D-358 (canvas board 8.1): the needle's north half. */
private val V1_NEEDLE_NORTH_DARK = Color(0xFFFF5449)
private val V1_NEEDLE_NORTH_LIGHT = Color(0xFFC62828)

/** D-358: below this width the needle drops (the dBm number drops before it). */
internal const val V1_STRIP_NEEDLE_MIN_WIDTH_DP = 216
/** D-358: above this text size the dBm number drops (it adds height above the link). */
internal const val V1_STRIP_DBM_MAX_FONT_SCALE = 1.5f

/** D-358: the Bluetooth signal in words: strong at -67 dBm or better, fair down to -80, weak below. */
internal enum class V1SignalStrength { STRONG, FAIR, WEAK }

internal fun v1SignalStrength(rssiDbm: Int): V1SignalStrength = when {
    rssiDbm >= -67 -> V1SignalStrength.STRONG
    rssiDbm >= -80 -> V1SignalStrength.FAIR
    else -> V1SignalStrength.WEAK
}

/** D-358: where north is from the top of the phone, in words for the spoken label. */
internal fun v1NorthWords(headingDegrees: Float): Int {
    val north = ((360f - headingDegrees) % 360f + 360f) % 360f
    return when {
        north < 45f || north >= 315f -> R.string.strip_north_ahead
        north < 135f -> R.string.strip_north_right
        north < 225f -> R.string.strip_north_behind
        else -> R.string.strip_north_left
    }
}

/**
 * D-358 (canvas board 8.1): a 16 dp north needle, its north half red, its south half muted, turned by the phone's
 * heading (true north, read only while the app is in front, `rememberV1Heading`). It turns smoothly; under Remove
 * animations it jumps to each new heading. Without a compass it is not shown.
 */
@Composable
private fun V1NorthNeedle(muted: Color, reduceMotion: Boolean) {
    val heading = rememberV1Heading(active = true, where = rememberV1LastKnownPosition()) ?: return
    // North on screen is the heading turned back: the needle points where north is from the top of the phone.
    // The angle drawn is kept unwrapped, so the needle never spins a whole turn through north.
    val drawn = remember { FloatArray(1) { -heading.degrees } }
    drawn[0] = V1CompassRules.unwrap(drawn[0], -heading.degrees)
    val target = drawn[0]
    val angle = if (reduceMotion) target else animateFloatAsState(target, tween(250), label = "needle").value
    // The board's north red: brighter than the error colour on Dark, deeper on Light.
    val north = if (MaterialTheme.colorScheme.background.luminance() < 0.5f) V1_NEEDLE_NORTH_DARK else V1_NEEDLE_NORTH_LIGHT
    val hub = MaterialTheme.colorScheme.background
    val words = stringResource(v1NorthWords(heading.degrees))
    Canvas(Modifier.size(16.dp).semantics { contentDescription = words }) {
        // Drawn in the board's 24-unit box: a slim needle, tip to tip 1.5 to 22.5, 5.2 wide at the middle.
        val u = size.minDimension / 24f
        val c = center
        rotate(angle, pivot = c) {
            val up = androidx.compose.ui.graphics.Path().apply {
                moveTo(c.x, c.y - 10.5f * u); lineTo(c.x + 2.6f * u, c.y); lineTo(c.x - 2.6f * u, c.y); close()
            }
            val down = androidx.compose.ui.graphics.Path().apply {
                moveTo(c.x, c.y + 10.5f * u); lineTo(c.x + 2.6f * u, c.y); lineTo(c.x - 2.6f * u, c.y); close()
            }
            drawPath(up, north)
            drawPath(down, muted)
            drawCircle(hub, radius = 1.3f * u, center = c)
        }
    }
}

/**
 * The owner's GPS icon pick (Batch 1 review): signal strength in up to three arcs. With a fix, 3 arcs for 7 or more
 * satellites, 2 for 4 to 6, 1 for fewer; an old fix 1. Null while searching (the arcs cycle); 0 with no GPS data.
 */
internal fun v1GpsBars(gps: V1DeviceGpsStatus, satellites: Int?): Int? = when (gps) {
    V1DeviceGpsStatus.CURRENT -> when {
        satellites != null && satellites >= 7 -> 3
        satellites != null && satellites >= 4 -> 2
        else -> 1
    }
    V1DeviceGpsStatus.STALE -> 1
    V1DeviceGpsStatus.SEARCHING -> null
    else -> 0
}

/** While searching, the arcs step 0, 1, 2, 3, 0… this often. */
internal const val V1_GPS_SEARCH_STEP_MILLIS = 400L

/**
 * The owner's GPS icon pick, 18 dp: a satellite on the diagonal (a long solar-panel bar from upper left to lower right,
 * a square body on it, a dish facing lower left) with up to three signal arcs at the lower left. Primary with a fix,
 * muted for an old fix or while searching, faded with no GPS data. Searching cycles the arcs; under Remove
 * animations it holds two faded arcs instead.
 */
@Composable
internal fun V1SatelliteIcon(gps: V1DeviceGpsStatus, bars: Int?, active: Color, muted: Color, inactive: Color,
                            reduceMotion: Boolean) {
    val colour = when (gps) {
        V1DeviceGpsStatus.CURRENT -> active
        V1DeviceGpsStatus.STALE, V1DeviceGpsStatus.SEARCHING -> muted
        else -> inactive
    }
    var step by remember { mutableIntStateOf(0) }
    val searching = bars == null
    if (searching && !reduceMotion) LaunchedEffect(Unit) {
        while (true) {
            delay(V1_GPS_SEARCH_STEP_MILLIS)
            step = (step + 1) % 4
        }
    }
    val arcs = bars ?: if (reduceMotion) 2 else step
    // Drawn opaque in one layer, faded as a whole, so overlapping parts never show darker.
    val layerAlpha = colour.alpha
    val solid = colour.copy(alpha = 1f)
    val arcColour = if (searching && reduceMotion) solid.copy(alpha = 0.5f) else solid
    Canvas(Modifier.size(18.dp).graphicsLayer {
        alpha = layerAlpha
        compositingStrategy = androidx.compose.ui.graphics.CompositingStrategy.Offscreen
    }) {
        val colour = solid
        // Drawn on an 18-unit plan in a 21-unit box, moved right and down, so the third arc and the panel bar's
        // ends stay whole inside the icon.
        val u = size.minDimension / 21f
        translate(2.6f * u, 0.4f * u) {
        // The solar-panel bar on the diagonal, and the body across it.
        drawLine(colour, Offset(6.5f * u, 1.5f * u), Offset(16.5f * u, 11.5f * u), 2.6f * u)
        rotate(45f, pivot = Offset(11.5f * u, 6.5f * u)) {
            drawRect(colour, topLeft = Offset(9.2f * u, 4.2f * u),
                size = androidx.compose.ui.geometry.Size(4.6f * u, 4.6f * u))
        }
        // The dish on its stem, opening to the lower left.
        drawLine(colour, Offset(11.5f * u, 6.5f * u), Offset(8.6f * u, 9.4f * u), 1.4f * u)
        drawArc(colour, startAngle = 45f, sweepAngle = 180f, useCenter = true,
            topLeft = Offset(5.4f * u, 7.6f * u), size = androidx.compose.ui.geometry.Size(4.4f * u, 4.4f * u))
        // Signal arcs, centred on the dish, towards the lower left.
        val centre = Offset(7.6f * u, 9.8f * u)
        for (i in 1..arcs) {
            val r = (3f + 2.1f * i) * u
            drawArc(arcColour, startAngle = 90f, sweepAngle = 90f, useCenter = false,
                topLeft = Offset(centre.x - r, centre.y - r), size = androidx.compose.ui.geometry.Size(2 * r, 2 * r),
                style = Stroke(1.4f * u, cap = androidx.compose.ui.graphics.StrokeCap.Round))
        }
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

/**
 * D-358: the phone's last known position, only to turn magnetic north into true north for the needle (a degree or
 * two either way doesn't matter). Read from what Android already has; it never turns location on or asks for it.
 */
@Composable
private fun rememberV1LastKnownPosition(): V1PhonePosition? {
    val context = androidx.compose.ui.platform.LocalContext.current
    return remember(context) {
        val permitted = context.checkSelfPermission(android.Manifest.permission.ACCESS_COARSE_LOCATION) ==
            android.content.pm.PackageManager.PERMISSION_GRANTED
        val manager = context.getSystemService(android.location.LocationManager::class.java)
        if (!permitted || manager == null) null
        else try {
            listOf(android.location.LocationManager.PASSIVE_PROVIDER, android.location.LocationManager.NETWORK_PROVIDER,
                android.location.LocationManager.GPS_PROVIDER)
                .firstNotNullOfOrNull { @Suppress("MissingPermission") manager.getLastKnownLocation(it) }
                ?.let { V1PhonePosition(it.latitude, it.longitude) }
        } catch (_: RuntimeException) { null }
    }
}
