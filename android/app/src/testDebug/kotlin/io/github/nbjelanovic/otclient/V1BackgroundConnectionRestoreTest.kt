package io.github.nbjelanovic.otclient

import android.content.Intent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/**
 * I-223: the Background connection choice is kept in the app's storage across process restarts.
 * D-257: after a phone restart it is restored only when the saved switch is On.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class V1BackgroundConnectionRestoreTest {
    private val app get() = RuntimeEnvironment.getApplication()
    private val granted = NearbyDevicesPermissionReader { NearbyDevicesPermissionState.GRANTED }
    private val missing = NearbyDevicesPermissionReader { NearbyDevicesPermissionState.MISSING }

    @Before fun clean() {
        check(app.getSharedPreferences(AndroidBackgroundConnectionChoice.FILE, 0).edit().clear().commit())
        while (shadowOf(app).nextStartedService != null) Unit
    }

    @Test fun theChoiceIsKeptInTheAppsStorage() {
        assertFalse(AndroidBackgroundConnectionChoice(app).load())
        AndroidBackgroundConnectionChoice(app).save(true)
        assertTrue(AndroidBackgroundConnectionChoice(app).load())
        AndroidBackgroundConnectionChoice(app).save(false)
        assertFalse(AndroidBackgroundConnectionChoice(app).load())
    }

    @Test fun aNewInstanceReadsWhatAnEarlierOneSaved() {
        AndroidBackgroundConnectionChoice(app).save(true)
        // A stopped and reopened app reads the same file.
        assertTrue(app.getSharedPreferences(AndroidBackgroundConnectionChoice.FILE, 0)
            .getBoolean(AndroidBackgroundConnectionChoice.KEY_ON, false))
    }

    @Test fun aPhoneRestartStartsTheConnectionWhenTheSavedSwitchIsOn() {
        shadowOf(app).grantPermissions(*AndroidBlePermissionContract.runtimePermissions.toTypedArray())
        AndroidBackgroundConnectionChoice(app).save(true)
        V1BackgroundConnectionBootReceiver().onReceive(app, Intent(Intent.ACTION_BOOT_COMPLETED))
        val started = shadowOf(app).nextStartedService
        assertEquals(TrailConnectedDeviceService.ACTION_RESTORE_SAVED_BACKGROUND_CONNECTION, started?.action)
        assertEquals(TrailConnectedDeviceService::class.java.name, started?.component?.className)
    }

    @Test fun nothingStartsWithTheSwitchOffWithoutNearbyDevicesOrForOtherBroadcasts() {
        assertFalse(V1BackgroundConnectionBootReceiver.restore(app, AndroidBackgroundConnectionChoice(app), granted))
        AndroidBackgroundConnectionChoice(app).save(true)
        assertFalse(V1BackgroundConnectionBootReceiver.restore(app, AndroidBackgroundConnectionChoice(app), missing))
        shadowOf(app).grantPermissions(*AndroidBlePermissionContract.runtimePermissions.toTypedArray())
        // An app update is not a restart (D-257): the choice comes back when MeshTrail is opened.
        V1BackgroundConnectionBootReceiver().onReceive(app, Intent(Intent.ACTION_MY_PACKAGE_REPLACED))
        V1BackgroundConnectionBootReceiver().onReceive(app, Intent(Intent.ACTION_TIME_CHANGED))
        assertNull(shadowOf(app).nextStartedService)
    }

    @Test fun theReceiverIsDeclaredForBootOnly() {
        val boot = app.packageManager.queryBroadcastReceivers(
            Intent(Intent.ACTION_BOOT_COMPLETED).setPackage(app.packageName), 0)
        assertTrue(boot.any { it.activityInfo.name == V1BackgroundConnectionBootReceiver::class.java.name })
        val update = app.packageManager.queryBroadcastReceivers(
            Intent(Intent.ACTION_MY_PACKAGE_REPLACED).setPackage(app.packageName), 0)
        assertFalse(update.any { it.activityInfo.name == V1BackgroundConnectionBootReceiver::class.java.name })
    }

    @Test fun theServiceStopsARestoreWhenTheSwitchWasTurnedOff() {
        shadowOf(app).grantPermissions(*AndroidBlePermissionContract.runtimePermissions.toTypedArray())
        AndroidBackgroundConnectionChoice(app).save(false)
        val service = Robolectric.buildService(TrailConnectedDeviceService::class.java,
            Intent(app, TrailConnectedDeviceService::class.java)
                .setAction(TrailConnectedDeviceService.ACTION_RESTORE_SAVED_BACKGROUND_CONNECTION))
            .create().startCommand(0, 1).get()
        // Promoted first (Android requires startForeground after startForegroundService), then stopped.
        assertTrue(shadowOf(service).lastForegroundNotificationId != 0) // startForeground ran
        assertTrue(shadowOf(service).isStoppedBySelf)
        assertTrue(shadowOf(service).isForegroundStopped)
        service.onDestroy()
    }
}
