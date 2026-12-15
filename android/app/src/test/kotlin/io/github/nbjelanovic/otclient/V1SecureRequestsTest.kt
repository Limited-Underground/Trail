package io.github.nbjelanovic.otclient

import android.app.Activity
import android.view.WindowManager
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/**
 * D-308: debug (test) builds never block screenshots or screen reading; release builds set FLAG_SECURE as before.
 * This class runs in both the Debug and the Release unit tests, so each build type checks its own rule.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class V1SecureRequestsTest {
    private fun secure(activity: Activity) =
        activity.window.attributes.flags and WindowManager.LayoutParams.FLAG_SECURE != 0

    @Test
    fun thisBuildTypeBlocksCaptureOnlyInRelease() {
        assertEquals(!BuildConfig.DEBUG, V1SecureRequests.blocksCapture)
        val activity = Robolectric.buildActivity(Activity::class.java).setup().get()
        V1SecureRequests.acquire(activity)
        assertEquals(!BuildConfig.DEBUG, secure(activity))
        V1SecureRequests.release(activity)
        assertFalse(secure(activity))
    }

    @Test
    fun releaseRuleKeepsTheFlagUntilTheLastSecureScreenEnds() {
        val activity = Robolectric.buildActivity(Activity::class.java).setup().get()
        V1SecureRequests.acquire(activity, block = true)
        V1SecureRequests.acquire(activity, block = true)
        assertTrue(secure(activity))
        V1SecureRequests.release(activity, block = true)
        assertTrue("one secure screen still shown", secure(activity))
        V1SecureRequests.release(activity, block = true)
        assertFalse(secure(activity))
    }

    @Test
    fun debugRuleNeverSetsTheFlagButStillCounts() {
        val activity = Robolectric.buildActivity(Activity::class.java).setup().get()
        V1SecureRequests.acquire(activity, block = false)
        V1SecureRequests.acquire(activity, block = false)
        assertFalse(secure(activity))
        V1SecureRequests.release(activity, block = false)
        V1SecureRequests.release(activity, block = false)
        assertFalse(secure(activity))
        // The count is back to zero: a release-rule screen afterwards sets and clears the flag on its own.
        V1SecureRequests.acquire(activity, block = true)
        assertTrue(secure(activity))
        V1SecureRequests.release(activity, block = true)
        assertFalse(secure(activity))
    }
}
