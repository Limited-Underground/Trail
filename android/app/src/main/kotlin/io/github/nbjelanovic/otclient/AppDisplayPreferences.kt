package io.github.nbjelanovic.otclient

import android.content.Context

/** Phone-local presentation only. Does not share the device or template stores. */
internal class AppDisplayPreferences(context: Context) : LookStore {
    private val preferences = context.getSharedPreferences("v1-app-settings", Context.MODE_PRIVATE)

    fun showBuildLabel(): Boolean = preferences.getBoolean("show-build-label", true)

    fun setShowBuildLabel(show: Boolean): Boolean =
        preferences.edit().putBoolean("show-build-label", show).commit()

    /** D-274: Dark (the default) or Light. */
    override fun look(): MeshTrailLook = MeshTrailLook.fromStored(preferences.getString("look", null))

    override fun setLook(look: MeshTrailLook): Boolean =
        preferences.edit().putString("look", look.storedValue).commit()

    /** D-339 item 1.2: the app version the logo screen last finished for, so an update says "Updated to". */
    fun lastVersionRun(): String? = preferences.getString("last-version-run", null)

    fun setLastVersionRun(version: String): Boolean =
        preferences.edit().putString("last-version-run", version).commit()
}
