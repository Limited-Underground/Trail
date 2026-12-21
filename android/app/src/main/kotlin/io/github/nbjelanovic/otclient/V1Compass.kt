package io.github.nbjelanovic.otclient

import android.content.Context
import android.hardware.GeomagneticField
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.view.Surface
import android.view.WindowManager
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringArrayResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * D-350: a compass toward a person whose position is shown. The bearing is the one the app already works out from
 * the phone's own GPS ([V1GroupLocationRules.bearingDegrees]); the heading comes from the phone's own sensors. Nothing
 * is sent anywhere, and nothing changes in the device or the protocol.
 */
internal object V1CompassRules {
    /** Closer than this, a direction says nothing (as "Within 20 m" in [V1GroupLocationRules.fromYou]). */
    const val NEARBY_M = 20.0

    /** Where the other person is, from the way the phone faces: 0 straight ahead, clockwise, 0..360. */
    fun relative(bearing: Double, heading: Float): Float = (((bearing - heading) % 360.0 + 360.0) % 360.0).toFloat()

    /** One of eight: 0 ahead, 1 ahead and to the right, 2 to the right, ... 7 ahead and to the left. */
    fun eighth(degrees: Double): Int = (((degrees % 360.0 + 360.0) % 360.0 + 22.5) / 45.0).toInt() % 8

    /** Bearing and distance from this phone to [coordinate]; null when too close for a direction. */
    fun toward(phone: V1PhonePosition, coordinate: GroupLocationCoordinate): Pair<Double, Double>? {
        val lat = coordinate.latitudeDegrees()
        val lon = coordinate.longitudeDegrees()
        val meters = V1GroupLocationRules.distanceMeters(phone.latitude, phone.longitude, lat, lon)
        if (meters < NEARBY_M) return null
        return V1GroupLocationRules.bearingDegrees(phone.latitude, phone.longitude, lat, lon) to meters
    }

    /**
     * One smoothing step toward a new [reading] (both in degrees): the way through north is taken the short way, so
     * 359 to 1 moves 2 degrees. [weight] 1 takes the reading as it is.
     */
    fun smooth(previous: Float?, reading: Float, weight: Float): Float {
        if (previous == null) return (reading % 360f + 360f) % 360f
        val delta = ((reading - previous + 540f) % 360f) - 180f
        return ((previous + delta * weight) % 360f + 360f) % 360f
    }

    /** A step that moves the drawn arrow the short way round, so it never spins a whole turn at north. */
    fun unwrap(drawn: Float, target: Float): Float = drawn + (((target - drawn) % 360f + 540f) % 360f - 180f)
}

/** The way the top of the phone faces, true north 0, clockwise; and whether the sensor says it needs calibrating. */
internal class V1Heading(val degrees: Float, val needsCalibration: Boolean)

/** Tests supply a fixed heading; the app reads the phone's sensors. */
internal val LocalV1Heading = staticCompositionLocalOf<(@Composable (Boolean) -> V1Heading?)?> { null }

/**
 * The phone's heading, read only while [active] and the screen is started (shown); null when the phone has no
 * compass or before the first reading. Rotation vector first; the accelerometer with the magnetometer otherwise.
 * [where] turns magnetic north into true north, as the bearing is.
 */
@Composable
internal fun rememberV1Heading(active: Boolean, where: V1PhonePosition?): V1Heading? {
    LocalV1Heading.current?.let { return it(active) }
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var heading by remember { mutableStateOf<V1Heading?>(null) }
    // A degree or two either way doesn't matter; the declination is worked out once per place.
    val declination = remember(where?.latitude?.roundToInt(), where?.longitude?.roundToInt()) {
        where?.let { GeomagneticField(it.latitude.toFloat(), it.longitude.toFloat(), 0f, System.currentTimeMillis()).declination } ?: 0f
    }
    DisposableEffect(active, lifecycleOwner, context, declination) {
        val manager = context.getSystemService(SensorManager::class.java)
        val reader = if (active && manager != null) V1HeadingReader(context, manager, declination) { heading = it } else null
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_START -> reader?.start()
                Lifecycle.Event.ON_STOP -> reader?.stop()
                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        if (!active) heading = null
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
            reader?.stop()
        }
    }
    return heading
}

/** Listens to the sensors and reports a smoothed heading, at most one per degree of change. */
private class V1HeadingReader(
    private val context: Context,
    private val manager: SensorManager,
    private val declination: Float,
    private val onHeading: (V1Heading) -> Unit,
) : SensorEventListener {
    private val rotation = manager.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)
    private val gravity = manager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)
    private val magnet = manager.getDefaultSensor(Sensor.TYPE_MAGNETIC_FIELD)
    private val gravityValues = FloatArray(3)
    private val magnetValues = FloatArray(3)
    private var haveGravity = false
    private var haveMagnet = false
    private val matrix = FloatArray(9)
    private val remapped = FloatArray(9)
    private val angles = FloatArray(3)
    private var smoothed: Float? = null
    private var reported: Float? = null
    private var accuracy = SensorManager.SENSOR_STATUS_ACCURACY_HIGH
    private var listening = false

    fun start() {
        if (listening) return
        listening = true
        if (rotation != null) manager.registerListener(this, rotation, SensorManager.SENSOR_DELAY_UI)
        else if (gravity != null) manager.registerListener(this, gravity, SensorManager.SENSOR_DELAY_UI)
        // The magnetometer also tells how well the compass is calibrated.
        if (magnet != null) manager.registerListener(this, magnet, SensorManager.SENSOR_DELAY_UI)
    }

    fun stop() {
        if (!listening) return
        listening = false
        manager.unregisterListener(this)
    }

    override fun onAccuracyChanged(sensor: Sensor, accuracy: Int) {
        if (sensor.type == Sensor.TYPE_MAGNETIC_FIELD) this.accuracy = accuracy
    }

    override fun onSensorChanged(event: SensorEvent) {
        when (event.sensor.type) {
            Sensor.TYPE_ROTATION_VECTOR -> SensorManager.getRotationMatrixFromVector(matrix, event.values)
            Sensor.TYPE_ACCELEROMETER -> { event.values.copyInto(gravityValues, endIndex = 3); haveGravity = true; return }
            Sensor.TYPE_MAGNETIC_FIELD -> {
                accuracy = event.accuracy
                if (rotation != null) return
                event.values.copyInto(magnetValues, endIndex = 3); haveMagnet = true
                if (!haveGravity || !SensorManager.getRotationMatrix(matrix, null, gravityValues, magnetValues)) return
            }
            else -> return
        }
        val raw = azimuth() + declination
        // About a third of the way to each new reading: steady in the hand, still quick to follow a turn.
        smoothed = V1CompassRules.smooth(smoothed, raw, if (smoothed == null) 1f else 0.3f)
        val now = smoothed ?: return
        val calibrate = accuracy == SensorManager.SENSOR_STATUS_UNRELIABLE ||
            accuracy == SensorManager.SENSOR_STATUS_ACCURACY_LOW
        val last = reported
        if (last == null || abs(((now - last + 540f) % 360f) - 180f) >= 1f || calibrate != lastCalibrate) {
            reported = now
            lastCalibrate = calibrate
            onHeading(V1Heading(now, calibrate))
        }
    }

    private var lastCalibrate = false

    /** The way the top of the screen faces, allowing for the screen's rotation and a phone held upright. */
    private fun azimuth(): Float {
        @Suppress("DEPRECATION")
        val turn = runCatching { context.getSystemService(WindowManager::class.java).defaultDisplay.rotation }
            .getOrDefault(Surface.ROTATION_0)
        val (x, y) = when (turn) {
            Surface.ROTATION_90 -> SensorManager.AXIS_Y to SensorManager.AXIS_MINUS_X
            Surface.ROTATION_180 -> SensorManager.AXIS_MINUS_X to SensorManager.AXIS_MINUS_Y
            Surface.ROTATION_270 -> SensorManager.AXIS_MINUS_Y to SensorManager.AXIS_X
            else -> SensorManager.AXIS_X to SensorManager.AXIS_Y
        }
        SensorManager.remapCoordinateSystem(matrix, x, y, remapped)
        SensorManager.getOrientation(remapped, angles)
        // Held up in front of you (portrait), the flat reading turns unsteady: use the way the back of the phone faces.
        if (turn == Surface.ROTATION_0 && abs(angles[1]) > UPRIGHT_RADIANS) {
            SensorManager.remapCoordinateSystem(matrix, SensorManager.AXIS_X, SensorManager.AXIS_Z, remapped)
            SensorManager.getOrientation(remapped, angles)
        }
        return Math.toDegrees(angles[0].toDouble()).toFloat()
    }

    private companion object {
        const val UPRIGHT_RADIANS = 1.1f
    }
}

/**
 * D-350: a small arrow, in a ring, that points toward a person: [relativeDegrees] 0 is straight ahead (up), clockwise.
 * [description] is what TalkBack says, e.g. "Ana is ahead and to the right, 350 m". Reused by Where people are.
 */
@Composable
internal fun V1CompassArrow(relativeDegrees: Float, description: String, modifier: Modifier = Modifier, size: Dp = 36.dp) {
    // Turn the short way round, so crossing north never spins the arrow a whole turn.
    val turned = remember { floatArrayOf(relativeDegrees) }
    val drawn = V1CompassRules.unwrap(turned[0], relativeDegrees).also { turned[0] = it }
    val ring = MaterialTheme.colorScheme.outlineVariant
    val arrow = MaterialTheme.colorScheme.primary
    Canvas(modifier.size(size).semantics { contentDescription = description }) {
        val r = this.size.minDimension / 2f
        val c = Offset(this.size.width / 2f, this.size.height / 2f)
        drawCircle(ring, radius = r - 1.dp.toPx(), center = c, style = Stroke(1.5.dp.toPx()))
        rotate(drawn, c) {
            val path = Path().apply {
                moveTo(c.x, c.y - r * 0.72f)
                lineTo(c.x + r * 0.42f, c.y + r * 0.5f)
                lineTo(c.x, c.y + r * 0.22f)
                lineTo(c.x - r * 0.42f, c.y + r * 0.5f)
                close()
            }
            drawPath(path, arrow)
        }
    }
}

/**
 * The arrow toward one person, with its spoken label, from this phone's [phone] position to [coordinate]; nothing when
 * there is no heading, no phone position, or the person is within 20 m. [name] null says "They are …".
 */
@Composable
internal fun V1PersonCompass(
    heading: V1Heading?,
    phone: V1PhonePosition?,
    coordinate: GroupLocationCoordinate?,
    name: String?,
    modifier: Modifier = Modifier,
) {
    if (heading == null || phone == null || coordinate == null) return
    val (bearing, meters) = V1CompassRules.toward(phone, coordinate) ?: return
    val relative = V1CompassRules.relative(bearing, heading.degrees)
    val where = stringArrayResource(R.array.compass_relative)[V1CompassRules.eighth(relative.toDouble())]
    val distance = V1GroupLocationRules.distanceText(meters)
    val spoken = if (name != null) stringResource(R.string.compass_spoken, name, where, distance)
        else stringResource(R.string.compass_spoken_unnamed, where, distance)
    V1CompassArrow(relative, spoken, modifier)
}

/** "Facing NE 45°", and the figure-eight hint when the compass says it is not calibrated. Once per screen. */
@Composable
internal fun V1HeadingReadout(heading: V1Heading?) {
    if (heading == null) return
    val point = stringArrayResource(R.array.compass_points)[V1CompassRules.eighth(heading.degrees.toDouble())]
    Text(stringResource(R.string.compass_facing, point, heading.degrees.roundToInt() % 360),
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    if (heading.needsCalibration) Text(stringResource(R.string.compass_calibrate),
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
}
