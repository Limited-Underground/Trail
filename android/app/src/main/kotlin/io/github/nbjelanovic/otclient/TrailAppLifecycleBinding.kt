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
 */
class TrailAppLifecycleBinding(
    private val lifecycle: Lifecycle,
    private val controller: TrailLifecycleController,
    private val changingConfigurations: () -> Boolean = { false },
) : DefaultLifecycleObserver, AutoCloseable {
    private var closed = false

    init {
        lifecycle.addObserver(this)
    }

    override fun onStart(owner: LifecycleOwner) = controller.onLifecycleStart()

    override fun onStop(owner: LifecycleOwner) {
        if (!changingConfigurations()) controller.onLifecycleStop()
    }

    override fun onDestroy(owner: LifecycleOwner) = close()

    override fun close() {
        if (closed) return
        closed = true
        lifecycle.removeObserver(this)
        if (!changingConfigurations()) controller.close()
    }
}
