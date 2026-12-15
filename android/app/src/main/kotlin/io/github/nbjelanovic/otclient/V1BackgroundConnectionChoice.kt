package io.github.nbjelanovic.otclient

import android.content.Context

/**
 * I-223: the person's Background connection choice, kept across app and phone restarts. Without it, a
 * stopped app (Android, an update, a restart) came back with background connection silently off, so
 * messages and Need assistance stopped reaching a locked phone. The choice is applied when MeshTrail is
 * next on screen, and after a phone restart by [V1BackgroundConnectionBootReceiver] (D-257).
 */
interface BackgroundConnectionChoice {
    /** True only when the person turned background connection on and has not turned it off since. */
    fun load(): Boolean
    fun save(on: Boolean)
}

/** No saved choice (tests and composition that keep nothing). */
object NoSavedBackgroundConnection : BackgroundConnectionChoice {
    override fun load() = false
    override fun save(on: Boolean) = Unit
}

/**
 * D-309 (I-249): the person tapped Disconnect and has not asked to connect since. While it is set the app
 * does not look for the saved device by itself: not when it is reopened, not after a phone restart.
 */
interface StayDisconnectedChoice {
    fun load(): Boolean
    fun save(on: Boolean)
}

/** Nothing kept (tests and composition that keep nothing). */
object NoSavedStayDisconnected : StayDisconnectedChoice {
    override fun load() = false
    override fun save(on: Boolean) = Unit
}

/** One more flag in the same private store as the background choice; no device, message or location data. */
class AndroidStayDisconnectedChoice(context: Context) : StayDisconnectedChoice {
    private val preferences = context.applicationContext.getSharedPreferences(
        AndroidBackgroundConnectionChoice.FILE, Context.MODE_PRIVATE)
    override fun load(): Boolean = runCatching { preferences.getBoolean(KEY, false) }.getOrDefault(false)
    override fun save(on: Boolean) {
        // Written at once: Disconnect followed by a phone restart must still find it. If that write
        // fails, the choice still holds for as long as the app runs.
        if (load() != on && !preferences.edit().putBoolean(KEY, on).commit()) {
            preferences.edit().putBoolean(KEY, on).apply()
        }
    }

    internal companion object {
        const val KEY = "stay-disconnected"
    }
}

/** One flag in the app's private storage; no device, message or location data. */
class AndroidBackgroundConnectionChoice(context: Context) : BackgroundConnectionChoice {
    // The store and key are spelled out: the release admission test admits exactly this file and key.
    private val preferences =
        context.applicationContext.getSharedPreferences("v1-background-connection", Context.MODE_PRIVATE)
    override fun load(): Boolean = runCatching { preferences.getBoolean("on", false) }.getOrDefault(false)
    override fun save(on: Boolean) {
        if (load() != on) preferences.edit().putBoolean("on", on).apply()
    }

    internal companion object {
        const val FILE = "v1-background-connection"
        const val KEY_ON = "on"
    }
}
