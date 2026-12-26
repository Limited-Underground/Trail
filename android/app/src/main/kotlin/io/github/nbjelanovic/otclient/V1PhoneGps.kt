package io.github.nbjelanovic.otclient

import android.Manifest
import android.annotation.SuppressLint
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Bundle
import android.os.Looper
import android.os.SystemClock
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner

/**
 * Where the phone's own GPS reading is. This reading is only for the screen (how far away someone is) and is not sent.
 * The position the phone gives its device while sharing is on and the device has no fix goes separately:
 * [BleConfigurationSession.sendPhonePosition].
 */
internal enum class V1PhoneGpsState { OFF, ALLOW, TURN_ON, WAITING, READY }

internal class V1PhonePosition(val latitude: Double, val longitude: Double) {
    override fun toString() = "V1PhonePosition(redacted)"
}

internal class V1PhoneGpsReading(
    val state: V1PhoneGpsState,
    val position: V1PhonePosition? = null,
    val askPermission: () -> Unit = {},
    val openSettings: () -> Unit = {},
)

/** Tests supply a fixed reading; the app reads the phone's GPS. */
internal val LocalV1PhoneGps = staticCompositionLocalOf<(@Composable (Boolean) -> V1PhoneGpsReading)?> { null }

/** Reads phone GPS only while [active] and the screen is shown. Never asks for permission by itself. */
@Composable
internal fun rememberV1PhoneGps(active: Boolean): V1PhoneGpsReading {
    LocalV1PhoneGps.current?.let { return it(active) }
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var checks by remember { mutableIntStateOf(0) }
    var state by remember { mutableStateOf(V1PhoneGpsState.OFF) }
    var position by remember { mutableStateOf<V1PhonePosition?>(null) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { checks++ }
    DisposableEffect(lifecycleOwner) {
        // Coming back from the permission prompt or location settings checks again.
        val observer = LifecycleEventObserver { _, event -> if (event == Lifecycle.Event.ON_RESUME) checks++ }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }
    DisposableEffect(active, checks, context) {
        val manager = context.getSystemService(LocationManager::class.java)
        val permitted = context.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) ==
            PackageManager.PERMISSION_GRANTED
        val enabled = try { manager?.isProviderEnabled(LocationManager.GPS_PROVIDER) == true }
            catch (_: RuntimeException) { false }
        val listener = when {
            !active -> null.also { state = V1PhoneGpsState.OFF; position = null }
            !permitted -> null.also { state = V1PhoneGpsState.ALLOW; position = null }
            manager == null || !enabled -> null.also { state = V1PhoneGpsState.TURN_ON; position = null }
            else -> {
                if (position == null) state = V1PhoneGpsState.WAITING
                listen(manager, onFix = { location ->
                    // A fix older than two minutes doesn't say where the phone is now.
                    val ageMs = (SystemClock.elapsedRealtimeNanos() - location.elapsedRealtimeNanos) / 1_000_000
                    if (ageMs in 0..MAX_FIX_AGE_MS) {
                        position = V1PhonePosition(location.latitude, location.longitude)
                        state = V1PhoneGpsState.READY
                    }
                }, onChange = { checks++ }).also { if (it == null) state = V1PhoneGpsState.TURN_ON }
            }
        }
        onDispose { listener?.let { try { manager?.removeUpdates(it) } catch (_: RuntimeException) { } } }
    }
    return V1PhoneGpsReading(
        state,
        position.takeIf { state == V1PhoneGpsState.READY },
        askPermission = {
            launcher.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
        },
        openSettings = {
            try {
                context.startActivity(Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS))
            } catch (_: ActivityNotFoundException) { }
        },
    )
}

@SuppressLint("MissingPermission")
private fun listen(manager: LocationManager, onFix: (Location) -> Unit, onChange: () -> Unit): LocationListener? {
    val listener = object : LocationListener {
        override fun onLocationChanged(location: Location) {
            if (location.provider == LocationManager.GPS_PROVIDER) onFix(location)
        }
        override fun onProviderEnabled(provider: String) = onChange()
        override fun onProviderDisabled(provider: String) = onChange()

        @Deprecated("Required by the location listener on older Android versions")
        override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) = Unit
    }
    return try {
        manager.requestLocationUpdates(LocationManager.GPS_PROVIDER, 2_000L, 0f, listener, Looper.getMainLooper())
        listener
    } catch (_: SecurityException) {
        null
    } catch (_: IllegalArgumentException) {
        null
    }
}

private const val MAX_FIX_AGE_MS = 120_000L
