package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDeviceParametersCodec
import io.github.nbjelanovic.otprotocol.DeviceParameterGnssState
import io.github.nbjelanovic.otprotocol.DeviceParameterPowerSource
import io.github.nbjelanovic.otprotocol.DeviceParameterResetReason
import io.github.nbjelanovic.otprotocol.DeviceParameterSample
import java.util.Locale

internal data class V1DiagnosticsRow(val label: String, val value: String)
internal data class V1DiagnosticsSection(val title: String, val rows: List<V1DiagnosticsRow>)

/**
 * I-242 step 1: what the test-build Diagnostics screen shows, from data the app already has: the
 * board's own readings (F11 device parameters) and the phone's link signal. Plain labels with
 * units; a missing value says "Not available". Readings from other boards (I-242 step 2) need
 * firmware and protocol changes and are not here.
 */
internal object V1Diagnostics {
    const val NOT_AVAILABLE = "Not available"

    fun sections(state: TrailAppUiState, nowMillis: Long): List<V1DiagnosticsSection> {
        val runtime = (state as? TrailAppUiState.BluetoothDevice)?.runtimeState
        val session = (runtime as? BleRuntimeState.Ready)?.session
        val reading = session?.deviceParameters
        val parameters = reading?.snapshot
        // Time since the board answered, on the runtime clock; added to the board's own ages.
        val sinceReceived = reading?.let { (nowMillis - it.receivedAtMillis).coerceAtLeast(0) }
        fun <T> DeviceParameterSample<T>.age(): Long? = parameters?.let {
            val total = ageMillis(it.snapshotAgeMillis) + checkNotNull(sinceReceived)
            total.coerceAtMost(CompanionDeviceParametersCodec.MAX_AGE_MILLIS)
        }
        val phone = session?.phoneSignal
        val packet = parameters?.lastPacket
        val radio = parameters?.radioCounters?.value
        val battery = parameters?.battery?.value
        val gnss = parameters?.gnss?.value
        val heap = parameters?.heap?.value
        val storage = parameters?.storage?.value
        val firmware = parameters?.firmware?.value

        return listOf(
            V1DiagnosticsSection("Connection", listOf(
                V1DiagnosticsRow("Connection", connectionLabel(runtime)),
                V1DiagnosticsRow("Device readings received",
                    reading?.let { ago(it.snapshot.snapshotAgeMillis + checkNotNull(sinceReceived)) } ?: NOT_AVAILABLE),
            )),
            V1DiagnosticsSection("Phone to device (Bluetooth)", listOf(
                V1DiagnosticsRow("Signal at this phone", phone?.let { dbm(it.rssiDbm) } ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Measured", phone?.let { ago((nowMillis - it.readAtMillis).coerceAtLeast(0)) }
                    ?: NOT_AVAILABLE),
            )),
            V1DiagnosticsSection("Last radio packet received by the device (LoRa)", listOf(
                V1DiagnosticsRow("Signal at the device", packet?.let { dbm(it.value.rssiDbm) } ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Signal-to-noise ratio", packet?.let { snr(it.value.snrQuarterDb) } ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Frequency", packet?.let { megahertz(it.value.frequencyHz) } ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Received", packet?.age()?.let(::ago) ?: NOT_AVAILABLE),
            )),
            V1DiagnosticsSection("Device radio counters", listOf(
                V1DiagnosticsRow("Send attempts", count(radio?.txAttempts)),
                V1DiagnosticsRow("Sent", count(radio?.txCompleted)),
                V1DiagnosticsRow("Received", count(radio?.rxFrames)),
                V1DiagnosticsRow("Receive errors", count(radio?.rxErrors)),
                V1DiagnosticsRow("Received but dropped", count(radio?.rxDropped)),
                V1DiagnosticsRow("Send refused", count(radio?.txRefused)),
                V1DiagnosticsRow("Not sent, channel busy", count(radio?.txBusyDropped)),
                V1DiagnosticsRow("Not sent, dropped before sending", count(radio?.txPrelaunchDropped)),
                V1DiagnosticsRow("Waits for a clear channel", count(parameters?.cadDeferrals?.value)),
            )),
            V1DiagnosticsSection("Device battery", listOf(
                V1DiagnosticsRow("Voltage", battery?.let { volts(it.millivolts) } ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Charge (approximate)", battery?.let { "${it.percent} %" } ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Power source", parameters?.power?.value?.let(::powerLabel) ?: NOT_AVAILABLE),
            )),
            V1DiagnosticsSection("Device GPS", listOf(
                V1DiagnosticsRow("State", gnss?.state?.let(::gnssLabel) ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Satellites", gnss?.satellites?.toString() ?: NOT_AVAILABLE),
            )),
            V1DiagnosticsSection("Device memory and storage", listOf(
                V1DiagnosticsRow("Free memory", bytes(heap?.freeBytes)),
                V1DiagnosticsRow("Lowest free memory", bytes(heap?.minimumFreeBytes)),
                V1DiagnosticsRow("Main task stack headroom", bytes(parameters?.mainStack?.value)),
                V1DiagnosticsRow("Bluetooth task stack headroom", bytes(parameters?.bleStack?.value)),
                V1DiagnosticsRow("Storage entries used", storage?.let {
                    "${grouped(it.usedEntries)} of ${grouped(it.totalEntries)}"
                } ?: NOT_AVAILABLE),
            )),
            V1DiagnosticsSection("Device firmware", listOf(
                V1DiagnosticsRow("Version", firmware?.version ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Release number", firmware?.releaseGeneration?.let(::grouped) ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Last restart", parameters?.reset?.value?.let(::resetLabel) ?: NOT_AVAILABLE),
                V1DiagnosticsRow("Running for", parameters?.let {
                    duration(it.collectionUptimeMillis.toLong().coerceAtLeast(0) + it.snapshotAgeMillis)
                } ?: NOT_AVAILABLE),
            )),
        )
    }

    fun connectionLabel(runtime: BleRuntimeState?): String = when (runtime) {
        is BleRuntimeState.Ready -> "Connected"
        is BleRuntimeState.Reconnecting, BleRuntimeState.FindingReturningOwner -> "Reconnecting"
        is BleRuntimeState.Connecting, is BleRuntimeState.Negotiating -> "Connecting"
        is BleRuntimeState.AwaitingAuthorization -> "Waiting for approval on the device"
        else -> "Not connected"
    }

    fun dbm(value: Int): String = "$value dBm"

    /** The board reports signal-to-noise in quarter decibels. */
    fun snr(quarterDb: Int): String {
        val text = String.format(Locale.ROOT, "%.2f", quarterDb / 4.0).trimEnd('0').trimEnd('.')
        return "${if (text == "-0") "0" else text} dB"
    }

    fun megahertz(hertz: Long): String = String.format(Locale.ROOT, "%.3f MHz", hertz / 1_000_000.0)

    fun volts(millivolts: Int): String = String.format(Locale.ROOT, "%.2f V", millivolts / 1_000.0)

    fun count(value: Long?): String = value?.let(::grouped) ?: NOT_AVAILABLE

    fun bytes(value: Long?): String = value?.let { "${grouped(it)} bytes" } ?: NOT_AVAILABLE

    fun grouped(value: Long): String = String.format(Locale.ROOT, "%,d", value)

    /** A coarse age: "just now", "12 s ago", "3 min ago", "2 h ago", "4 days ago". */
    fun ago(ageMillis: Long): String {
        if (ageMillis >= CompanionDeviceParametersCodec.MAX_AGE_MILLIS) return "more than 49 days ago"
        val seconds = ageMillis.coerceAtLeast(0) / 1_000
        return when {
            seconds < 1 -> "just now"
            seconds < 60 -> "$seconds s ago"
            seconds < 3_600 -> "${seconds / 60} min ago"
            seconds < 86_400 -> "${seconds / 3_600} h ago"
            else -> "${seconds / 86_400} days ago"
        }
    }

    /** "45 s", "3 min 5 s", "2 h 4 min", "3 days 1 h". */
    fun duration(millis: Long): String {
        val seconds = millis.coerceAtLeast(0) / 1_000
        return when {
            seconds < 60 -> "$seconds s"
            seconds < 3_600 -> "${seconds / 60} min ${seconds % 60} s"
            seconds < 86_400 -> "${seconds / 3_600} h ${seconds % 3_600 / 60} min"
            else -> "${seconds / 86_400} days ${seconds % 86_400 / 3_600} h"
        }
    }

    fun powerLabel(source: DeviceParameterPowerSource): String = when (source) {
        DeviceParameterPowerSource.UNKNOWN -> "Unknown"
        DeviceParameterPowerSource.BATTERY_ONLY -> "Battery"
        DeviceParameterPowerSource.EXTERNAL -> "External power"
        DeviceParameterPowerSource.CHARGING -> "Charging"
        DeviceParameterPowerSource.FAULT -> "Fault"
    }

    fun gnssLabel(state: DeviceParameterGnssState): String = when (state) {
        DeviceParameterGnssState.UNKNOWN -> "Unknown"
        DeviceParameterGnssState.UNAVAILABLE -> "No GPS"
        DeviceParameterGnssState.SEARCHING -> "Searching"
        DeviceParameterGnssState.FIX -> "Position fixed"
        DeviceParameterGnssState.STALE -> "Position is old"
        DeviceParameterGnssState.INVALID -> "Fault"
    }

    fun resetLabel(reason: DeviceParameterResetReason): String = when (reason) {
        DeviceParameterResetReason.UNKNOWN -> "Unknown"
        DeviceParameterResetReason.POWER_ON -> "Power on"
        DeviceParameterResetReason.EXTERNAL -> "Reset button or pin"
        DeviceParameterResetReason.SOFTWARE -> "Software restart"
        DeviceParameterResetReason.PANIC -> "Crash"
        DeviceParameterResetReason.WATCHDOG -> "Watchdog"
        DeviceParameterResetReason.DEEP_SLEEP -> "Woke from deep sleep"
        DeviceParameterResetReason.BROWNOUT -> "Low voltage"
        DeviceParameterResetReason.OTHER -> "Other"
    }
}
