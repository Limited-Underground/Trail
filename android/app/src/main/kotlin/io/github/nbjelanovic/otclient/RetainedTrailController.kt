package io.github.nbjelanovic.otclient

import androidx.lifecycle.ViewModel

/**
 * I-150: holds the screen's controller while Android rebuilds the Activity for a configuration
 * change (turning the phone), so its service binding and the board session behind it stay up.
 * Android clears it only when the Activity really closes; the controller then closes too (already
 * done by [TrailAppLifecycleBinding] in that case; closing twice does nothing).
 */
internal class RetainedTrailController : ViewModel() {
    var controller: TrailActivityController? = null

    override fun onCleared() {
        val current = controller
        controller = null
        current?.close()
    }
}
