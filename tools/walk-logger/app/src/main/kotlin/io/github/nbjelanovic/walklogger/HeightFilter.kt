package io.github.nbjelanovic.walklogger

import kotlin.math.exp
import kotlin.math.min
import kotlin.math.pow

/**
 * A steadier height from GPS and the barometer. Air pressure shows small height changes well but not the height itself,
 * and it drifts with the weather; GPS height is right on average but jumps by metres. So pressure gives the changes, and
 * the difference to GPS, averaged over minutes, gives the level. Without a barometer the GPS height is only averaged.
 *
 * The result uses the same reference as Android's GPS altitude: metres above the WGS84 ellipsoid, not above sea level.
 */
class HeightFilter {
    private var offset = 0.0
    private var weight = 0.0
    private var smooth: Double? = null
    private var lastMs = 0L

    fun add(utcMs: Long, gpsM: Double?, gpsAccM: Float?, pressureHpa: Double?): Double? {
        val seconds = ((utcMs - lastMs) / 1000.0).coerceIn(0.0, 60.0)
        lastMs = utcMs
        if (pressureHpa != null && pressureHpa in 500.0..1100.0) {
            val air = airHeight(pressureHpa)
            if (gpsM != null) {
                val w = 1 / (gpsAccM ?: 10f).coerceIn(2f, 50f).toDouble().pow(2)
                weight = min(weight * exp(-seconds / LEVEL_SECONDS), 1e6) + w
                offset += (gpsM - air - offset) * w / weight
            }
            if (weight > 0) return (air + offset).also { smooth = it }
        }
        if (gpsM == null) return null
        val before = smooth
        val now = if (before == null) gpsM else before + (gpsM - before) * (1 - exp(-seconds / GPS_SECONDS))
        smooth = now
        return now
    }

    companion object {
        private const val LEVEL_SECONDS = 900.0
        private const val GPS_SECONDS = 15.0

        /** Height in the standard atmosphere, metres. Only differences matter here. */
        fun airHeight(hpa: Double) = 44330.0 * (1 - (hpa / 1013.25).pow(0.190295))
    }
}
