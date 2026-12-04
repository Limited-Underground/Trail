package io.github.nbjelanovic.otclient

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent

/**
 * D-257 (I-225): after a phone restart MeshTrail restores its background connection, but only when the
 * person's saved Background connection switch is On and Nearby devices is still allowed. With the switch
 * Off nothing starts at boot. This is the one exception to "the service starts only from a visible app"
 * (`android/docs/ARCHITECTURE.md` section 6).
 *
 * Android allows a foreground service to start from BOOT_COMPLETED (Android 12+ background-start exemption),
 * and the connectedDevice type is not among the types Android 15 forbids from it; Android 14+ also needs a
 * granted Bluetooth permission for that type, which is checked here and again by the service. The broadcast
 * arrives after the first unlock. With Bluetooth off the service still starts and shows "Bluetooth is off";
 * it looks for the saved device by itself once Bluetooth is turned on (I-207).
 */
class V1BackgroundConnectionBootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent?) {
        if (intent?.action == Intent.ACTION_BOOT_COMPLETED) restore(context)
    }

    internal companion object {
        /** Starts the connection service when the saved choice is On and Nearby devices is allowed. */
        fun restore(
            context: Context,
            choice: BackgroundConnectionChoice = AndroidBackgroundConnectionChoice(context),
            permissions: NearbyDevicesPermissionReader = AndroidNearbyDevicesPermissionReader(context),
        ): Boolean {
            if (!runCatching { choice.load() }.getOrDefault(false) ||
                permissions.current() != NearbyDevicesPermissionState.GRANTED
            ) return false
            return try {
                val app = context.applicationContext
                app.startForegroundService(Intent(app, TrailConnectedDeviceService::class.java).apply {
                    action = TrailConnectedDeviceService.ACTION_RESTORE_SAVED_BACKGROUND_CONNECTION
                })
                true
            } catch (_: RuntimeException) {
                // Android refused the start; opening MeshTrail restores the choice (I-223).
                false
            }
        }
    }
}
