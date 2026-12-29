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

    /**
     * I-589: the person confirmed Disconnect on a connected device, and no device has connected since. Together with
     * [load] the app then says so and offers Connect. It stays set while Connect looks for the device, so stopping
     * that search doesn't look like a lost link.
     */
    fun fromDevice(): Boolean = false
    fun saveFromDevice(on: Boolean) = Unit

    /** I-593: the person stopped the search for a device this phone has used, and none has connected since. */
    fun stoppedSearch(): Boolean = false
    fun saveStoppedSearch(on: Boolean) = Unit
}

/** Nothing kept (tests and composition that keep nothing). */
object NoSavedStayDisconnected : StayDisconnectedChoice {
    override fun load() = false
    override fun save(on: Boolean) = Unit
}

// The one private store of this file, opened in one place. The store and its keys are spelled out:
// the release admission test admits exactly this file and these keys.
private fun connectionChoiceStore(context: Context) =
    context.applicationContext.getSharedPreferences("v1-background-connection", Context.MODE_PRIVATE)

/** One more flag in the same private store as the background choice; no device, message or location data. */
class AndroidStayDisconnectedChoice(context: Context) : StayDisconnectedChoice {
    private val preferences = connectionChoiceStore(context)
    override fun load(): Boolean =
        runCatching { preferences.getBoolean("stay-disconnected", false) }.getOrDefault(false)
    override fun save(on: Boolean) {
        // Written at once: Disconnect followed by a phone restart must still find it. If that write
        // fails, the choice still holds for as long as the app runs.
        if (load() != on) {
            val edit = preferences.edit().putBoolean("stay-disconnected", on)
            if (!edit.commit()) edit.apply()
        }
    }
    override fun fromDevice(): Boolean =
        runCatching { preferences.getBoolean("disconnected-device", false) }.getOrDefault(false)
    override fun saveFromDevice(on: Boolean) {
        if (fromDevice() != on) {
            val edit = preferences.edit().putBoolean("disconnected-device", on)
            if (!edit.commit()) edit.apply()
        }
    }
    override fun stoppedSearch(): Boolean =
        runCatching { preferences.getBoolean("stopped-search", false) }.getOrDefault(false)
    override fun saveStoppedSearch(on: Boolean) {
        if (stoppedSearch() != on) {
            val edit = preferences.edit().putBoolean("stopped-search", on)
            if (!edit.commit()) edit.apply()
        }
    }
}

/** One flag in the app's private storage; no device, message or location data. */
class AndroidBackgroundConnectionChoice(context: Context) : BackgroundConnectionChoice {
    private val preferences = connectionChoiceStore(context)
    override fun load(): Boolean = runCatching { preferences.getBoolean("on", false) }.getOrDefault(false)
    override fun save(on: Boolean) {
        if (load() != on) preferences.edit().putBoolean("on", on).apply()
    }

    internal companion object {
        const val FILE = "v1-background-connection"
        const val KEY_ON = "on"
    }
}
