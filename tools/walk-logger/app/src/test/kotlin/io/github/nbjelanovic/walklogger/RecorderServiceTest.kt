package io.github.nbjelanovic.walklogger

import android.Manifest
import android.app.Application
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.PermissionInfo
import android.content.pm.ShortcutManager
import android.location.Location
import android.location.LocationManager
import android.os.SystemClock
import android.widget.RadioButton
import android.widget.TextView
import java.io.File
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.shadows.ShadowLooper

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class RecorderServiceTest {
    private val app: Application = RuntimeEnvironment.getApplication()
    private val location = app.getSystemService(LocationManager::class.java)

    /** Every live recorder thread: which one belongs to the newest service is not visible from here. */
    private fun idle() = repeat(2) {
        ShadowLooper.idleMainLooper()
        ShadowLooper.getAllLoopers().filter { it.thread.name == "walk-recorder" && it.thread.isAlive }.forEach {
            try {
                shadowOf(it).idle()
            } catch (e: IllegalStateException) {
                // A destroyed service ends its thread, sometimes between the check above and here.
                val ended = e.message == "Looper is quitting" || e.message.orEmpty().endsWith("Is handler thread dead?")
                if (!ended) throw e
            }
        }
    }

    private fun files(end: String) = RecorderService.folder(app).listFiles { f: File -> f.name.endsWith(end) }!!.toList()

    private fun point() = shadowOf(location).simulateLocation(Location(LocationManager.GPS_PROVIDER).apply {
        latitude = 1.5; longitude = 2.5; accuracy = 4f; altitude = 210.0; time = System.currentTimeMillis()
        elapsedRealtimeNanos = SystemClock.elapsedRealtimeNanos()
    })

    private fun textEvent() = Intent(TextEvent.ACTION).setPackage(app.packageName).putExtra("v", 1).putExtra("event", "sent")
        .putExtra("chat", "group").putExtra("n", 3).putExtra("utc_ms", System.currentTimeMillis()).putExtra("text", "SECRET")

    @Test fun `records points and texts, and writes a gpx at stop`() {
        shadowOf(app).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION, TextEvent.PERMISSION)
        shadowOf(location).setProviderEnabled(LocationManager.GPS_PROVIDER, true)
        val service = Robolectric.buildService(RecorderService::class.java, Intent(RecorderService.START)).create().startCommand(0, 1)
        idle()
        assertNotNull(shadowOf(service.get()).lastForegroundNotification)
        point(); idle()
        app.sendBroadcast(textEvent(), TextEvent.PERMISSION); idle()
        val s = RecorderService.status!!
        assertEquals(listOf(1, 1, 1), listOf(s.points, s.textsSent, s.textEvents))
        val receiver = shadowOf(app).registeredReceivers.single { it.intentFilter.hasAction(TextEvent.ACTION) }
        assertEquals(TextEvent.PERMISSION, receiver.broadcastPermission)

        service.get().onStartCommand(Intent(RecorderService.STOP), 0, 2); idle()
        assertNull(RecorderService.status)
        val csv = files(".csv").single().readText()
        assertTrue(",sent,group,3," in csv && "SECRET" !in csv)
        assertEquals(1, files(".gpx").size)
        assertEquals(false, RecorderService.interrupted(app))
        service.destroy()
        idle()
    }

    @Test fun `a walk that was not stopped is resumed in the same file`() {
        shadowOf(app).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION)
        val first = Robolectric.buildService(RecorderService::class.java, Intent(RecorderService.START)).create().startCommand(0, 1)
        idle()
        first.destroy()
        idle()
        assertTrue(RecorderService.interrupted(app))
        val second = Robolectric.buildService(RecorderService::class.java, Intent(RecorderService.START)).create().startCommand(0, 1)
        idle()
        assertTrue("resumed" in files(".csv").single().readText())
        assertNotNull(RecorderService.status)
        second.destroy()
        idle()
    }

    @Test fun `an open walk from an older version is left alone`() {
        shadowOf(app).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION)
        val first = Robolectric.buildService(RecorderService::class.java, Intent(RecorderService.START)).create().startCommand(0, 1)
        idle()
        first.destroy()
        idle()
        val old = files(".csv").single()
        val older = old.resolveSibling("walk-2026-01-01-000000.csv")
        assertTrue(old.renameTo(older))
        older.writeText("utc_ms,kind\n1000,start\n")
        app.getSharedPreferences("walk", 0).edit().putString("open_file", older.name).commit()
        val second = Robolectric.buildService(RecorderService::class.java, Intent(RecorderService.START)).create().startCommand(0, 1)
        idle()
        assertEquals("utc_ms,kind\n1000,start\n", older.readText())
        assertEquals(2, files(".csv").size)
        second.destroy()
        idle()
    }

    @Test fun `asks for no more than it needs, and never for the internet`() {
        val info = app.packageManager.getPackageInfo(app.packageName, PackageManager.GET_PERMISSIONS)
        assertEquals(
            setOf("ACCESS_COARSE_LOCATION", "ACCESS_FINE_LOCATION", "FOREGROUND_SERVICE", "FOREGROUND_SERVICE_LOCATION",
                "POST_NOTIFICATIONS", "WAKE_LOCK", "TEXT_EVENT"),
            info.requestedPermissions!!.map { it.substringAfterLast('.') }.toSet(),
        )
        assertEquals(PermissionInfo.PROTECTION_SIGNATURE, info.permissions!!.single { it.name == TextEvent.PERMISSION }.protection)
        assertEquals(0, app.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_ALLOW_BACKUP)
    }

    @Test fun `only a tap changes the leg, not a rebuilt screen`() {
        shadowOf(app).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION)
        val service = Robolectric.buildService(RecorderService::class.java, Intent(RecorderService.START)).create().startCommand(0, 1)
        idle()
        val screen = Robolectric.buildActivity(MainActivity::class.java).setup()
        shadowOf(app).clearStartedServices()
        view(screen.get(), "Front").performClick()
        val tap = shadowOf(app).nextStartedService
        assertEquals(listOf(RecorderService.LEG, "Front"), listOf(tap.action, tap.getStringExtra(RecorderService.VALUE)))
        service.get().onStartCommand(tap, 0, 2)
        service.get().onStartCommand(Intent(RecorderService.TREE).putExtra(RecorderService.VALUE, "some"), 0, 3)
        idle()
        screen.recreate()
        ShadowLooper.idleMainLooper()
        assertNull(shadowOf(app).nextStartedService)
        assertTrue((view(screen.get(), "Front") as RadioButton).isChecked)
        view(screen.get(), "Radio test buttons").performClick()
        assertTrue((view(screen.get(), "some") as RadioButton).isChecked)
        screen.pause()
        service.destroy()
        idle()
    }

    @Test fun `one tap marks a place by name and says how long to stand still`() {
        shadowOf(app).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION)
        val service = Robolectric.buildService(RecorderService::class.java, Intent(RecorderService.START)).create().startCommand(0, 1)
        idle()
        val screen = Robolectric.buildActivity(MainActivity::class.java).setup()
        shadowOf(app).clearStartedServices()
        view(screen.get(), "Switchback").performClick()
        service.get().onStartCommand(shadowOf(app).nextStartedService, 0, 2)
        idle()
        ShadowLooper.idleMainLooper(1, java.util.concurrent.TimeUnit.SECONDS)
        assertTrue("Switchback: STAND STILL" in (view(screen.get(), "STAND STILL") as TextView).text)
        assertTrue(files(".csv").single().readLines().last().endsWith(",M1 Switchback"))
        screen.pause()
        service.destroy()
        idle()
    }

    private fun view(activity: MainActivity, text: String) = ArrayList<android.view.View>()
        .also { activity.window.decorView.findViewsWithText(it, text, android.view.View.FIND_VIEWS_WITH_TEXT) }.first()

    @Test fun `the screen opens and offers Start`() {
        val activity = Robolectric.buildActivity(MainActivity::class.java).setup().get()
        val all = ArrayList<android.view.View>()
        activity.window.decorView.findViewsWithText(all, "Start", android.view.View.FIND_VIEWS_WITH_TEXT)
        assertEquals(1, all.size)
    }

    @Test fun `offers a home screen icon while not recording`() {
        val manager = app.getSystemService(ShortcutManager::class.java)
        shadowOf(manager).setIsRequestPinShortcutSupported(true)
        val screen = Robolectric.buildActivity(MainActivity::class.java).setup()
        view(screen.get(), "Add to home screen").performClick()
        assertEquals("Walk Logger", manager.pinnedShortcuts.single().shortLabel)
        screen.pause().resume()
        ShadowLooper.idleMainLooper()
        val left = ArrayList<android.view.View>()
        screen.get().window.decorView.findViewsWithText(left, "Add to home screen", android.view.View.FIND_VIEWS_WITH_TEXT)
        assertEquals(0, left.size)
        screen.pause()
    }
}
