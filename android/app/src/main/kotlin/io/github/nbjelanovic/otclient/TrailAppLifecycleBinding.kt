package io.github.nbjelanovic.otclient

import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner

/**
 * Activity lifecycle binding for Local/mode presentation and service observation only.
 *
 * I-150: while Android rebuilds the Activity for a configuration change (turning the phone), the
 * controller keeps its service binding and is handed to the next Activity instead of being stopped
 * and closed. Unbinding there let Android destroy a bound-only service and drop the board link.
 *
 * I-200: the app's own screens that cover MeshTrail for a moment (the invitation QR scanner) are
 * not the app going to the background. While [ownScreenOpen] is true a stop is held, so the board
 * link survives the scanner even with background connection off. If that screen itself goes to
 * the background ([ownScreenStopped] while this Activity is still stopped), the held stop happens
 * then, so leaving the app from the scanner still drops the link as before.
 */
class TrailAppLifecycleBinding(
    private val lifecycle: Lifecycle,
    private val controller: TrailLifecycleController,
    private val changingConfigurations: () -> Boolean = { false },
    private val ownScreenOpen: () -> Boolean = { false },
) : DefaultLifecycleObserver, AutoCloseable {
    private var closed = false
    private var stopHeld = false

    init {
        lifecycle.addObserver(this)
    }

    override fun onStart(owner: LifecycleOwner) {
        stopHeld = false
        controller.onLifecycleStart()
    }

    override fun onStop(owner: LifecycleOwner) {
        when {
            changingConfigurations() -> Unit
            ownScreenOpen() -> stopHeld = true
            else -> controller.onLifecycleStop()
        }
    }

    /** One of the app's own covering screens went to the background (not a rotation of it). */
    fun ownScreenStopped() {
        if (closed || !stopHeld || lifecycle.currentState.isAtLeast(Lifecycle.State.STARTED)) return
        stopHeld = false
        controller.onLifecycleStop()
    }

    override fun onDestroy(owner: LifecycleOwner) = close()

    override fun close() {
        if (closed) return
        closed = true
        stopHeld = false
        lifecycle.removeObserver(this)
        if (!changingConfigurations()) controller.close()
    }
}
