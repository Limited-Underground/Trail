package io.github.nbjelanovic.otclient

import android.os.SystemClock
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * D-339 item 1.4: when this phone last wrote to, or heard from, its device over Bluetooth, on the elapsed clock. The
 * strip's link icon moves its dots only after real traffic (R3). One process holds the app and its connected-device
 * service, so the Bluetooth layer reports here and the strip reads it.
 */
internal object V1LinkActivity {
    /** A burst of frames moves the dots once: at most one update per direction this often. */
    private const val STEP_MILLIS = 250L
    internal var clock: () -> Long = SystemClock::elapsedRealtime
    private val sentAt = MutableStateFlow(0L)
    private val receivedAt = MutableStateFlow(0L)
    val sent: StateFlow<Long> = sentAt.asStateFlow()
    val received: StateFlow<Long> = receivedAt.asStateFlow()

    fun sent() = mark(sentAt)
    fun received() = mark(receivedAt)

    private fun mark(flow: MutableStateFlow<Long>) {
        val now = clock()
        // 0 is "no traffic yet": the first message always counts, however early after boot.
        if (flow.value == 0L || now - flow.value >= STEP_MILLIS) flow.value = now.coerceAtLeast(1L)
    }

    /** Tests start from no traffic. */
    internal fun reset() {
        sentAt.value = 0L
        receivedAt.value = 0L
    }
}
