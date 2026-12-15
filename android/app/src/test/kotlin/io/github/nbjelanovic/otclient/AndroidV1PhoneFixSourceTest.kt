package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.Application
import android.location.Location
import android.location.LocationManager
import android.os.Looper
import android.os.SystemClock
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** Review of #454: the phone GPS for the device survives phone location turned off and on again. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class AndroidV1PhoneFixSourceTest {
    private val app: Application = RuntimeEnvironment.getApplication()
    private val manager = app.getSystemService(LocationManager::class.java)

    private fun fix(latitude: Double) = Location(LocationManager.GPS_PROVIDER).apply {
        this.latitude = latitude
        longitude = 19.0
        time = System.currentTimeMillis()
        elapsedRealtimeNanos = SystemClock.elapsedRealtimeNanos()
    }

    @Test fun startsOnlyWithPreciseLocationAndKeepsGoingAfterLocationIsTurnedOffAndOn() {
        val source = AndroidV1PhoneFixSource(app)
        val fixes = mutableListOf<Double>()
        assertFalse(source.start { latitude, _, _ -> fixes += latitude })
        shadowOf(app).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION)
        shadowOf(manager).setProviderEnabled(LocationManager.GPS_PROVIDER, true)
        assertTrue(source.start { latitude, _, _ -> fixes += latitude })
        shadowOf(manager).simulateLocation(fix(45.0))
        shadowOf(Looper.getMainLooper()).idle()
        assertEquals(listOf(45.0), fixes)

        shadowOf(manager).setProviderEnabled(LocationManager.GPS_PROVIDER, false)
        shadowOf(Looper.getMainLooper()).idle()
        shadowOf(manager).setProviderEnabled(LocationManager.GPS_PROVIDER, true)
        // The request asks for one fix a second: the next one comes later.
        shadowOf(Looper.getMainLooper()).idleFor(java.time.Duration.ofSeconds(2))
        shadowOf(manager).simulateLocation(fix(46.0))
        shadowOf(Looper.getMainLooper()).idle()
        assertEquals(listOf(45.0, 46.0), fixes)

        source.stop()
        shadowOf(Looper.getMainLooper()).idleFor(java.time.Duration.ofSeconds(2))
        shadowOf(manager).simulateLocation(fix(47.0))
        shadowOf(Looper.getMainLooper()).idle()
        assertEquals(listOf(45.0, 46.0), fixes)
    }
}
