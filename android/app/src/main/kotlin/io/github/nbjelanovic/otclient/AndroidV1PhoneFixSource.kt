package io.github.nbjelanovic.otclient

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Bundle
import android.os.Handler
import android.os.Looper

/**
 * D-287: this phone's GPS for its own device, owned by the connected-device service so it keeps going while MeshTrail
 * is closed (with "Allow all the time"). The runtime starts it only while the device shares and has no GPS fix of its
 * own. Fixes go only to the runtime, which sends them to the device; nothing is stored or logged.
 */
internal class AndroidV1PhoneFixSource(context: Context) : V1PhoneFixSource {
    private val app = context.applicationContext
    private val gps = app.getSystemService(LocationManager::class.java)
    private val main = Handler(Looper.getMainLooper())
    private var listener: LocationListener? = null

    @SuppressLint("MissingPermission")
    override fun start(onFix: (latitude: Double, longitude: Double, capturedAtMs: Long) -> Unit): Boolean {
        if (listener != null) return true
        val manager = gps ?: return false
        if (app.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) return false
        val next = object : LocationListener {
            override fun onLocationChanged(location: Location) {
                if (listener !== this || location.provider != LocationManager.GPS_PROVIDER) return
                onFix(location.latitude, location.longitude, location.elapsedRealtimeNanos / 1_000_000)
            }

            // Location turned off and on again: the request stays registered and fixes come again; nothing to stop.
            override fun onProviderDisabled(provider: String) = Unit
            override fun onProviderEnabled(provider: String) = Unit

            @Deprecated("Required by the location listener on older Android versions")
            override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) = Unit
        }
        listener = next
        return try {
            manager.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1_000L, 0f, next, main.looper)
            true
        } catch (_: SecurityException) {
            listener = null
            false
        } catch (_: IllegalArgumentException) {
            listener = null
            false
        }
    }

    override fun stop() {
        val current = listener ?: return
        listener = null
        runCatching { gps?.removeUpdates(current) }
    }
}
