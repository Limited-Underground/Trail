package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.DeviceParameterGnssState
import io.github.nbjelanovic.otprotocol.DeviceParameterPowerSource

enum class V1DeviceGpsStatus {
    UNKNOWN,
    UNAVAILABLE,
    SEARCHING,
    CURRENT,
    STALE,
    FAULT,
}

data class V1DeviceStatusStripState(
    val bluetoothConnected: Boolean,
    val gps: V1DeviceGpsStatus,
    val satellites: Int?,
    val batteryPercent: Int?,
    val externalPower: Boolean?,
    /** D-339 item 1.5: the device's LoRa radio sent / received a frame since the reading before; null: no reading. */
    val transmitting: Boolean?,
    val receiving: Boolean?,
    /** D-339 item 1.4: not connected yet, but connecting or reconnecting to the device. */
    val linkConnecting: Boolean = false,
    /** Which reading [transmitting] and [receiving] come from, so the strip lights the arrows once per reading. */
    val radioReading: Long? = null,
    /** D-517: the battery voltage, from the same reading as [batteryPercent]. */
    val batteryMillivolts: Int? = null,
) {
    init {
        require(satellites == null || satellites in 0..99)
        require(batteryPercent == null || batteryPercent in 0..100)
        if (!bluetoothConnected) {
            require(gps == V1DeviceGpsStatus.UNKNOWN)
            require(satellites == null)
            require(batteryPercent == null)
            require(batteryMillivolts == null)
            require(externalPower == null)
            require(transmitting == null)
            require(receiving == null)
        }
    }

    companion object {
        fun disconnected() = V1DeviceStatusStripState(
            bluetoothConnected = false,
            gps = V1DeviceGpsStatus.UNKNOWN,
            satellites = null,
            batteryPercent = null,
            externalPower = null,
            transmitting = null,
            receiving = null,
        )
    }
}

internal object V1DeviceStatusStripProjector {
    fun from(state: TrailAppUiState): V1DeviceStatusStripState {
        val runtime = (state as? TrailAppUiState.BluetoothDevice)?.runtimeState
        val ready = runtime as? BleRuntimeState.Ready
            ?: return V1DeviceStatusStripState.disconnected().copy(linkConnecting = when (runtime) {
                is BleRuntimeState.Connecting, is BleRuntimeState.Negotiating, is BleRuntimeState.Reconnecting,
                BleRuntimeState.FindingReturningOwner, is BleRuntimeState.AwaitingAuthorization -> true
                else -> false
            })
        val reading = ready.session.deviceParameters
        val parameters = reading?.snapshot
        val radio = parameters?.radioCounters?.value
        val before = reading?.previousRadio
        val gnss = parameters?.gnss?.value
        val gps = ready.session.snapshot.gnss.toDeviceStatus()
        return V1DeviceStatusStripState(
            bluetoothConnected = true,
            gps = gps,
            satellites = gnss?.satellites?.takeIf { gnss.state.toDeviceStatus() == gps },
            batteryPercent = parameters?.battery?.value?.percent,
            batteryMillivolts = parameters?.battery?.value?.millivolts,
            externalPower = when (parameters?.power?.value) {
                DeviceParameterPowerSource.EXTERNAL, DeviceParameterPowerSource.CHARGING -> true
                DeviceParameterPowerSource.BATTERY_ONLY -> false
                else -> true.takeIf { ready.session.snapshot.power == CompanionPowerState.EXTERNAL }
            },
            // D-339 item 1.5: completed sends (an attempt can be refused before anything goes on air) and received
            // frames. Any change counts: the 32-bit counters may wrap. The first reading of a link has no baseline.
            transmitting = radio?.let { now -> before != null && now.txCompleted != before.txCompleted },
            receiving = radio?.let { now -> before != null && now.rxFrames != before.rxFrames },
            radioReading = parameters?.sequence?.takeIf { radio != null },
        )
    }

    private fun DeviceParameterGnssState.toDeviceStatus(): V1DeviceGpsStatus = when (this) {
        DeviceParameterGnssState.UNKNOWN -> V1DeviceGpsStatus.UNKNOWN
        DeviceParameterGnssState.UNAVAILABLE -> V1DeviceGpsStatus.UNAVAILABLE
        DeviceParameterGnssState.SEARCHING -> V1DeviceGpsStatus.SEARCHING
        DeviceParameterGnssState.FIX -> V1DeviceGpsStatus.CURRENT
        DeviceParameterGnssState.STALE -> V1DeviceGpsStatus.STALE
        DeviceParameterGnssState.INVALID -> V1DeviceGpsStatus.FAULT
    }

    private fun CompanionGnssState.toDeviceStatus(): V1DeviceGpsStatus = when (this) {
        CompanionGnssState.UNKNOWN -> V1DeviceGpsStatus.UNKNOWN
        CompanionGnssState.UNAVAILABLE -> V1DeviceGpsStatus.UNAVAILABLE
        CompanionGnssState.SEARCHING -> V1DeviceGpsStatus.SEARCHING
        CompanionGnssState.CURRENT -> V1DeviceGpsStatus.CURRENT
        CompanionGnssState.STALE -> V1DeviceGpsStatus.STALE
        CompanionGnssState.FAULT -> V1DeviceGpsStatus.FAULT
    }
}

/** The device status refreshes every 30 s; an age shows only after two refreshes were missed. */
internal const val V1_STATUS_AGE_SHOWN_AFTER_MILLIS = 75_000L

internal fun statusAgeLabel(readAtMillis: Long?, nowMillis: Long): String? {
    if (readAtMillis == null || readAtMillis < 0 || nowMillis < readAtMillis) return null
    val age = nowMillis - readAtMillis
    if (age < V1_STATUS_AGE_SHOWN_AFTER_MILLIS) return null
    val minutes = age / 60_000
    return if (minutes < 2) "Device status updated ${age / 1000} s ago"
    else "Device status updated $minutes min ago"
}
