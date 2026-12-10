package io.github.nbjelanovic.otclient

import android.content.Context

/** Phone-local presentation only. Does not share the device or template stores. */
internal class AppDisplayPreferences(context: Context) {
    private val preferences = context.getSharedPreferences("v1-app-settings", Context.MODE_PRIVATE)

    fun showBuildLabel(): Boolean = preferences.getBoolean("show-build-label", true)

    fun setShowBuildLabel(show: Boolean): Boolean =
        preferences.edit().putBoolean("show-build-label", show).commit()

    /** D-274: Dark (the default) or Light. */
    fun look(): MeshTrailLook = MeshTrailLook.fromStored(preferences.getString("look", null))

    /** Whether the person went through "Choose how MeshTrail looks" (shown once, on first open). */
    fun lookChosen(): Boolean = preferences.getBoolean("look-chosen", false)

    fun setLook(look: MeshTrailLook, chosen: Boolean = true): Boolean =
        preferences.edit().putString("look", look.storedValue).putBoolean("look-chosen", chosen).commit()
}
