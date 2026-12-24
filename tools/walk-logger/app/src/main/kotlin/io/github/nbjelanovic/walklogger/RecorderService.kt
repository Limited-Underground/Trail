package io.github.nbjelanovic.walklogger

import android.Manifest
import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.location.altitude.AltitudeConverter
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.PowerManager
import android.os.SystemClock
import java.io.File
import java.io.IOException
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter

/** Records until Stop, with the screen off, with MeshTrail in front, and after this app is swiped away. */
class RecorderService : Service() {
    private val thread = HandlerThread("walk-recorder").apply { start() }
    private val work by lazy { Handler(thread.looper) }
    private var wakeLock: PowerManager.WakeLock? = null

    // Used on the work thread only.
    private var session: WalkSession? = null
    private var csv: File? = null
    private var pressureSum = 0.0
    private var pressureCount = 0

    @delegate:SuppressLint("NewApi") // used only behind the version check in seaLevel()
    private val seaLevelModel by lazy { AltitudeConverter() }

    private val gps = object : LocationListener {
        override fun onLocationChanged(location: Location) = record { it.fix(toFix(location)) }
        override fun onProviderDisabled(provider: String) = record { it.problem("Location is switched off") }
        override fun onProviderEnabled(provider: String) = record { it.problem(null) }
    }

    private val barometer = object : SensorEventListener {
        override fun onSensorChanged(event: SensorEvent) {
            pressureSum += event.values[0]
            pressureCount++
        }

        override fun onAccuracyChanged(sensor: Sensor, accuracy: Int) = Unit
    }

    private val texts = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            val event = TextEvent.from(intent, System.currentTimeMillis()) ?: return
            record { it.text(event) }
        }
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            STOP -> work.post(::finish)
            MARK -> now { s, t -> s.mark(t, intent.getStringExtra(VALUE).orEmpty()) }
            LEG -> now { s, t -> s.leg(t, intent.getStringExtra(VALUE).orEmpty()) }
            TREE -> now { s, _ -> s.trees(intent.getStringExtra(VALUE).orEmpty()) }
            ARRIVE -> now { s, t -> s.arrive(t) }
            LEAVE -> now { s, t -> s.leave(t) }
            else -> if (!goForeground()) return START_NOT_STICKY // START, or Android restarting the service
        }
        return START_STICKY
    }

    private fun goForeground(): Boolean {
        try {
            startForeground(NOTIFICATION_ID, notification(), ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION)
        } catch (e: RuntimeException) {
            // Android may refuse location to a service it restarts by itself. Opening the app resumes the walk.
            stopSelf()
            return false
        }
        work.post(::begin)
        return true
    }

    @SuppressLint("MissingPermission", "UnspecifiedRegisterReceiverFlag")
    private fun begin() {
        if (session != null) return
        val prefs = prefs(this)
        val folder = folder(this)
        if (!folder.isDirectory || checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) {
            stopNow()
            return
        }
        val now = System.currentTimeMillis()
        // A file from an older version has other columns: leave it as it is and start a new one.
        val open = prefs.getString(OPEN_FILE, null)?.let { File(folder, it) }
            ?.takeIf { it.exists() && it.useLines { rows -> rows.firstOrNull() == WalkLog.HEADER } }
        val file = open ?: File(folder, "walk-${LocalDateTime.now().format(DateTimeFormatter.ofPattern("yyyy-MM-dd-HHmmss"))}.csv")
        val sensors = getSystemService(SensorManager::class.java)
        val pressure = sensors.getDefaultSensor(Sensor.TYPE_PRESSURE)
        try {
            val before = open?.useLines { WalkSession.before(it) }
            session = WalkSession(WalkLog(file), now, pressure != null, before)
        } catch (e: IOException) {
            stopNow()
            return
        }
        csv = file
        prefs.edit().putString(OPEN_FILE, file.name).commit()
        wakeLock = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "walklogger:recording")
            .apply { acquire(MAX_WALK_MS) }
        if (pressure != null) sensors.registerListener(barometer, pressure, 500_000, work)
        val filter = IntentFilter(TextEvent.ACTION)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            registerReceiver(texts, filter, TextEvent.PERMISSION, work, RECEIVER_EXPORTED)
        } else {
            registerReceiver(texts, filter, TextEvent.PERMISSION, work)
        }
        val location = getSystemService(LocationManager::class.java)
        if (!location.isProviderEnabled(LocationManager.GPS_PROVIDER)) session?.problem("Location is switched off")
        location.requestLocationUpdates(LocationManager.GPS_PROVIDER, FIX_EVERY_MS, 0f, gps, thread.looper)
        status = session?.status
    }

    private fun toFix(l: Location): Fix {
        // The phone's clock at the moment of the fix, not the satellites' time: MeshTrail's events use the same clock.
        val utc = fixTime(System.currentTimeMillis(), SystemClock.elapsedRealtimeNanos(), l.elapsedRealtimeNanos)
        val pressure = if (pressureCount > 0) pressureSum / pressureCount else null
        pressureSum = 0.0
        pressureCount = 0
        val seaLevel = seaLevel(l)
        return Fix(
            utc, l.latitude, l.longitude, if (l.hasAccuracy()) l.accuracy else null, if (l.hasAltitude()) l.altitude else null,
            if (l.hasVerticalAccuracy()) l.verticalAccuracyMeters else null, if (l.hasSpeed()) l.speed else null, pressure, null, seaLevel,
        )
    }

    /** Android 14 and later can work this out on the phone, without the internet. */
    private fun seaLevel(l: Location): Double? {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE || !l.hasAltitude()) return null
        if (!l.hasMslAltitude()) {
            try {
                seaLevelModel.addMslAltitudeToLocation(this, l)
            } catch (e: IOException) {
                return null
            } catch (e: IllegalArgumentException) {
                return null
            }
        }
        return if (l.hasMslAltitude()) l.mslAltitudeMeters else null
    }

    /** Runs on the work thread. A full disk must show on the screen, not end the recording. */
    private fun record(action: (WalkSession) -> Unit) {
        val s = session ?: return
        try {
            action(s)
        } catch (e: IOException) {
            s.problem("Cannot write the file: ${e.message}")
        }
        status = s.status
    }

    /** The button was pressed now, whenever the work thread gets to it. */
    private fun now(action: (WalkSession, Long) -> Unit) {
        val t = System.currentTimeMillis()
        work.post { record { action(it, t) } }
    }

    private fun finish() {
        val s = session
        if (s != null) {
            stopListening()
            session = null
            var end = "Saved ${s.status.file}"
            try {
                s.end(System.currentTimeMillis())
                csv?.let { WalkLog.writeGpx(it, File(it.path.removeSuffix(".csv") + ".gpx")) }
            } catch (e: IOException) {
                end = "The end of the file could not be written: ${e.message}"
            }
            lastResult = end
        }
        prefs(this).edit().remove(OPEN_FILE).commit()
        stopNow()
    }

    private fun stopNow() {
        status = null
        stopForeground(STOP_FOREGROUND_REMOVE)
        stopSelf()
    }

    private fun stopListening() {
        getSystemService(LocationManager::class.java).removeUpdates(gps)
        getSystemService(SensorManager::class.java).unregisterListener(barometer)
        unregisterReceiver(texts)
        wakeLock?.takeIf { it.isHeld }?.release()
    }

    override fun onDestroy() {
        work.post {
            // Not ended by Stop: keep the walk marked as open, so that opening the app resumes it.
            session?.let {
                stopListening()
                runCatching { it.close() }
            }
            session = null
            status = null
            thread.quitSafely()
        }
        super.onDestroy()
    }

    private fun notification(): Notification {
        getSystemService(NotificationManager::class.java)
            .createNotificationChannel(NotificationChannel(CHANNEL, "Recording", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        return Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.ic_note).setContentTitle("Recording a walk")
            .setContentText("Tap to open").setContentIntent(open).setOngoing(true).setUsesChronometer(true)
            .setForegroundServiceBehavior31().build()
    }

    private fun Notification.Builder.setForegroundServiceBehavior31() = apply {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
    }

    companion object {
        const val START = "start"
        const val STOP = "stop"
        const val MARK = "mark"
        const val LEG = "leg"
        const val TREE = "tree"
        const val ARRIVE = "arrive"
        const val LEAVE = "leave"
        const val VALUE = "value"
        private const val OPEN_FILE = "open_file"
        private const val CHANNEL = "recording"
        private const val NOTIFICATION_ID = 1
        private const val FIX_EVERY_MS = 1000L
        private const val MAX_WALK_MS = 6 * 60 * 60 * 1000L

        /** Null when nothing is being recorded. */
        @Volatile var status: Status? = null
            private set

        @Volatile var lastResult: String? = null
            private set

        /** Private to this app and never backed up. The PC copies it over USB with "run-as", like MeshTrail's own log. */
        fun folder(context: Context) = File(context.noBackupFilesDir, "walks").apply { mkdirs() }

        private fun prefs(context: Context) = context.getSharedPreferences("walk", MODE_PRIVATE)

        /** A walk was started and never stopped with the Stop button. */
        fun interrupted(context: Context) = status == null && prefs(context).contains(OPEN_FILE)

        fun send(context: Context, action: String, value: String? = null) {
            val intent = Intent(context, RecorderService::class.java).setAction(action).putExtra(VALUE, value)
            if (action == START) context.startForegroundService(intent) else context.startService(intent)
        }
    }
}
