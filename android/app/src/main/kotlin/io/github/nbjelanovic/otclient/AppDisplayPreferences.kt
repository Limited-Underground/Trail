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

    /** Whether the person went through "Choose how MeshTrail looks" (Continue). */
    override fun lookChosen(): Boolean = preferences.getBoolean("look-chosen", false)

    /** Whether the chooser was shown on this phone (showing it stores the default look). */
    override fun lookAsked(): Boolean = preferences.contains("look")

    override fun markLookAsked(): Boolean = preferences.edit().putString("look", look().storedValue).commit()

    override fun setLook(look: MeshTrailLook, chosen: Boolean): Boolean =
        preferences.edit().putString("look", look.storedValue).putBoolean("look-chosen", chosen).commit()
}
