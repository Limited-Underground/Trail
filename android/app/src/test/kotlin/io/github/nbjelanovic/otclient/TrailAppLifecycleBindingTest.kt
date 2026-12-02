package io.github.nbjelanovic.otclient

import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import kotlin.test.Test
import kotlin.test.assertEquals

/** I-150 and I-200: which Activity stops end the board link and which keep it. */
class TrailAppLifecycleBindingTest {
    private class Owner : LifecycleOwner {
        val registry = LifecycleRegistry.createUnsafe(this)
        override val lifecycle: Lifecycle get() = registry
        fun event(event: Lifecycle.Event) = registry.handleLifecycleEvent(event)
    }

    private class Controller : TrailLifecycleController {
        val calls = mutableListOf<String>()
        override fun onLifecycleStart() { calls += "start" }
        override fun onLifecycleStop() { calls += "stop" }
        override fun close() { calls += "close" }
    }

    private fun started(scanning: () -> Boolean): Triple<Owner, Controller, TrailAppLifecycleBinding> {
        val owner = Owner()
        val controller = Controller()
        val binding = TrailAppLifecycleBinding(owner.lifecycle, controller, ownScreenOpen = scanning)
        owner.event(Lifecycle.Event.ON_CREATE)
        owner.event(Lifecycle.Event.ON_START)
        owner.event(Lifecycle.Event.ON_RESUME)
        controller.calls.clear()
        return Triple(owner, controller, binding)
    }

    @Test
    fun scannerOpenKeepsTheLinkAndTheResultReturnsToALiveLink() {
        // G5 at the 2026-12-02 bench: Scan invitation with background connection off.
        var scanning = false
        val (owner, controller, binding) = started { scanning }
        scanning = true
        owner.event(Lifecycle.Event.ON_PAUSE)
        owner.event(Lifecycle.Event.ON_STOP)
        assertEquals(emptyList(), controller.calls, "opening the scanner must not stop the link")
        scanning = false  // code read, result delivered
        owner.event(Lifecycle.Event.ON_START)
        binding.ownScreenStopped()  // the scanner stops after MeshTrail is back
        assertEquals(listOf("start"), controller.calls)
    }

    @Test
    fun leavingTheAppFromTheScannerStillStopsTheLink() {
        var scanning = false
        val (owner, controller, binding) = started { scanning }
        scanning = true
        owner.event(Lifecycle.Event.ON_PAUSE)
        owner.event(Lifecycle.Event.ON_STOP)
        binding.ownScreenStopped()  // Home pressed on the scanner screen
        assertEquals(listOf("stop"), controller.calls)
        binding.ownScreenStopped()
        assertEquals(listOf("stop"), controller.calls, "a held stop runs once")
    }

    @Test
    fun goingToTheBackgroundWithoutTheScannerStopsAtOnce() {
        val (owner, controller, binding) = started { false }
        owner.event(Lifecycle.Event.ON_PAUSE)
        owner.event(Lifecycle.Event.ON_STOP)
        assertEquals(listOf("stop"), controller.calls)
        binding.ownScreenStopped()
        assertEquals(listOf("stop"), controller.calls, "nothing was held")
        owner.event(Lifecycle.Event.ON_DESTROY)
        assertEquals(listOf("stop", "close"), controller.calls)
    }

    @Test
    fun rotationStillKeepsTheLink() {
        val owner = Owner()
        val controller = Controller()
        TrailAppLifecycleBinding(owner.lifecycle, controller, changingConfigurations = { true })
        owner.event(Lifecycle.Event.ON_CREATE)
        owner.event(Lifecycle.Event.ON_START)
        owner.event(Lifecycle.Event.ON_STOP)
        owner.event(Lifecycle.Event.ON_DESTROY)
        assertEquals(listOf("start"), controller.calls)
    }
}
