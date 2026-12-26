package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.COMPANION_FRAGMENT_HEADER_BYTES
import io.github.nbjelanovic.otprotocol.COMPANION_MAX_FRAGMENT_PAYLOAD_BYTES

/** One lease, one in-flight write and at most one successor awaiting its Android callback. */
internal class AndroidGattCommandQueue(
    private val operations: AndroidGattOperationGate,
    private val maximumBytes: Int = COMPANION_FRAGMENT_HEADER_BYTES + COMPANION_MAX_FRAGMENT_PAYLOAD_BYTES,
) {
    private var queued: ByteArray? = null
    /** The write waiting for Android's callback, kept so a busy board can be sent the same bytes again (I-523). */
    private var inFlight: ByteArray? = null
    private var closed = false
    /** #581 bench: whether the write now waiting for Android's callback is the version check (kind 0x0d). */
    var inFlightVersionCheck: Boolean = false
        private set
    /** I-523: whether the write now out asks for the second page of the device's readings, which has little time. */
    var inFlightSecondPage: Boolean = false
        private set
    val hasQueued: Boolean get() = queued != null

    val canWriteImmediately: Boolean get() = !closed && operations.stage == AndroidGattStage.READY

    fun submit(value: ByteArray, write: (ByteArray) -> Boolean): Boolean = submit(value, true, write)

    fun submit(value: ByteArray, allowQueue: Boolean, write: (ByteArray) -> Boolean): Boolean {
        if (closed || value.isEmpty() || value.size > maximumBytes) return false
        return when (operations.stage) {
            AndroidGattStage.READY -> send(value.copyOf(), write)
            AndroidGattStage.COMMAND_WRITE_PENDING -> {
                if (!allowQueue || queued != null) false else {
                    queued = value.copyOf()
                    true
                }
            }
            else -> false
        }
    }

    fun acknowledge(write: (ByteArray) -> Boolean): Boolean {
        if (closed) return false
        if (!operations.acceptCommandWrite()) {
            close()
            return false
        }
        clearInFlight()
        val next = queued ?: return true
        queued = null // Consume before calling the platform; uncertainty must never replay bytes.
        return send(next, write)
    }

    /** I-523: the board was busy and took nothing. The same write goes again; it never left its turn. */
    fun retry(write: (ByteArray) -> Boolean): Boolean {
        val value = inFlight
        if (closed || value == null || operations.stage != AndroidGattStage.COMMAND_WRITE_PENDING) return false
        if (write(value)) return true
        close()
        return false
    }

    private fun clearInFlight() {
        inFlight?.fill(0)
        inFlight = null
    }

    private fun send(value: ByteArray, write: (ByteArray) -> Boolean): Boolean {
        if (!operations.beginCommandWrite()) {
            value.fill(0)
            close()
            return false
        }
        inFlightVersionCheck = isVersionCheck(value)
        inFlightSecondPage = isSecondPage(value)
        inFlight = value
        // Platform adapters contain their own permission/transport exceptions and copy as needed.
        if (write(value)) return true
        value.fill(0)
        close()
        return false
    }

    /** A configuration frame ('OTC0', profile 5) of kind 0x0d. Only the header is looked at, never the payload. */
    private fun isVersionCheck(value: ByteArray): Boolean = value.size > 6 &&
        value[0] == 0x4f.toByte() && value[1] == 0x54.toByte() && value[2] == 0x43.toByte() && value[3] == 0x30.toByte() &&
        value[5].toInt() == io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.PROFILE &&
        (value[6].toInt() and 0xff) == io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.REQUEST_KIND

    /** The page number is the only payload byte looked at. */
    private fun isSecondPage(value: ByteArray): Boolean {
        val page = COMPANION_FRAGMENT_HEADER_BYTES + 5
        return value.size > page &&
            value[0] == 0x4f.toByte() && value[1] == 0x54.toByte() && value[2] == 0x43.toByte() && value[3] == 0x30.toByte() &&
            (value[6].toInt() and 0xff) == io.github.nbjelanovic.otprotocol.CompanionDeviceParameterPages.REQUEST &&
            value[page].toInt() == 1
    }

    fun close() {
        closed = true
        queued?.fill(0)
        queued = null
        clearInFlight()
        operations.close()
    }
}
