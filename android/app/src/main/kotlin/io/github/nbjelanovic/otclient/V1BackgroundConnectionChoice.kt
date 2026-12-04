package io.github.nbjelanovic.otclient

import android.content.Context

/**
 * I-223: the person's Background connection choice, kept across app and phone restarts. Without it, a
 * stopped app (Android, an update, a restart) came back with background connection silently off, so
 * messages and Need assistance stopped reaching a locked phone. The choice is applied when MeshTrail is
 * next on screen: the service still starts only from a visible app (no boot receiver, ARCHITECTURE §6).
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
