package io.github.nbjelanovic.otclient

/**
 * I-453 (2026-12-22 bench): on the Note20 "Couldn't send the pairing request" came at once and the request never reached
 * the device (board A logged no pairing command). The runtime turned it away before writing, with no word of why. Each
 * check that turns a device action away now has a name; it is logged by name only (as I-330 does for chat sends).
 */
enum class V1ActionGuard {
    APP_BUSY,
    NOT_CONNECTED,
    ACTION_OUT,
    STATUS_READ,
    TEXT_SENDING,
    DEVICE_SETTINGS_BUSY,
    GROUP_BUSY,
    NOT_ALLOWED,
    PAIRING_UNAVAILABLE,
    PAIRING_UNDER_WAY,
    PACKET_PROFILE,
    COUNTER_EXHAUSTED,
    NOT_ENCODED,
    ;

    /** Another request holds the one lane to the device; it frees within seconds. */
    val laneHeld: Boolean get() = this == ACTION_OUT || this == STATUS_READ || this == TEXT_SENDING ||
        this == DEVICE_SETTINGS_BUSY || this == GROUP_BUSY
}

/** The last check that turned a device action away on this phone, and where it is logged. */
internal object V1ActionRefusals {
    @Volatile var last: V1ActionGuard? = null
        private set
    @Volatile var logged: (V1ActionGuard) -> Unit = {}

    /** Records [guard] and returns false, so a check reads `return refuse(...)`. */
    fun refuse(guard: V1ActionGuard): Boolean {
        last = guard
        runCatching { logged(guard) }
        return false
    }

    fun clear() { last = null }
}
