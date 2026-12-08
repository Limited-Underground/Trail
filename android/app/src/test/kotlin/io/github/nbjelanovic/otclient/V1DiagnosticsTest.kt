package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDeviceParametersCodec
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionRadioState
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import io.github.nbjelanovic.otprotocol.DeviceParameterGnssState
import io.github.nbjelanovic.otprotocol.DeviceParameterPowerSource
import io.github.nbjelanovic.otprotocol.DeviceParameterResetReason
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** I-242 step 1: the test-build Diagnostics screen's rows, labels and units. */
class V1DiagnosticsTest {
    @Test fun fullReadingShowsEveryValueWithUnitsAndAges() {
        val reading = BleDeviceParameterReading(
            checkNotNull(CompanionDeviceParametersCodec.decode(fullRecord())),
            requestedAtMillis = 9_800, receivedAtMillis = 10_000,
        )
        val rows = rows(ready(reading, BlePhoneSignalReading(-58, 11_000)), nowMillis = 12_000)

        assertEquals("Connected", rows.getValue("Connection" to "Connection"))
        // Board snapshot age 500 ms + 2 s since it arrived.
        assertEquals("2 s ago", rows.getValue("Connection" to "Device readings received"))
        assertEquals("-58 dBm", rows.getValue(PHONE to "Signal at this phone"))
        assertEquals("1 s ago", rows.getValue(PHONE to "Measured"))
        assertEquals("-87 dBm", rows.getValue(LORA to "Signal at the device"))
        assertEquals("7.25 dB", rows.getValue(LORA to "Signal-to-noise ratio"))
        assertEquals("915.000 MHz", rows.getValue(LORA to "Frequency"))
        // Packet source age 10 s + snapshot age 0.5 s + 2 s since it arrived.
        assertEquals("12 s ago", rows.getValue(LORA to "Received"))
        assertEquals("10", rows.getValue(COUNTERS to "Send attempts"))
        assertEquals("9", rows.getValue(COUNTERS to "Sent"))
        assertEquals("1,234", rows.getValue(COUNTERS to "Received"))
        assertEquals("1", rows.getValue(COUNTERS to "Receive errors"))
        assertEquals("2", rows.getValue(COUNTERS to "Received but dropped"))
        assertEquals("3", rows.getValue(COUNTERS to "Send refused"))
        assertEquals("4", rows.getValue(COUNTERS to "Not sent, channel busy"))
        assertEquals("5", rows.getValue(COUNTERS to "Not sent, dropped before sending"))
        assertEquals("6", rows.getValue(COUNTERS to "Waits for a clear channel"))
        assertEquals("3.70 V", rows.getValue("Device battery" to "Voltage"))
        assertEquals("42 %", rows.getValue("Device battery" to "Charge (approximate)"))
        assertEquals("External power", rows.getValue("Device battery" to "Power source"))
        assertEquals("Position fixed", rows.getValue("Device GPS" to "State"))
        assertEquals("7", rows.getValue("Device GPS" to "Satellites"))
        assertEquals("150,000 bytes", rows.getValue(MEMORY to "Free memory"))
        assertEquals("120,000 bytes", rows.getValue(MEMORY to "Lowest free memory"))
        assertEquals("2,048 bytes", rows.getValue(MEMORY to "Main task stack headroom"))
        assertEquals("1,024 bytes", rows.getValue(MEMORY to "Bluetooth task stack headroom"))
        assertEquals("12 of 630", rows.getValue(MEMORY to "Storage entries used"))
        assertEquals("0.4.1-dev", rows.getValue("Device firmware" to "Version"))
        assertEquals("3", rows.getValue("Device firmware" to "Release number"))
        assertEquals("Power on", rows.getValue("Device firmware" to "Last restart"))
        assertEquals("1 h 2 min", rows.getValue("Device firmware" to "Running for"))
    }

    @Test fun missingValuesSayNotAvailable() {
        // Disconnected: every reading is unavailable, nothing is carried over.
        val disconnected = rows(bluetooth(BleRuntimeState.Idle), nowMillis = 1_000)
        assertEquals("Not connected", disconnected.getValue("Connection" to "Connection"))
        assertTrue(disconnected.filterKeys { it != ("Connection" to "Connection") }.values
            .all { it == V1Diagnostics.NOT_AVAILABLE })

        // Connected, but the board sent only its battery (and no packet received yet).
        val reading = BleDeviceParameterReading(
            checkNotNull(CompanionDeviceParametersCodec.decode(batteryOnlyRecord())), 0, 0)
        val partial = rows(ready(reading, phoneSignal = null), nowMillis = 1_000)
        assertEquals("3.70 V", partial.getValue("Device battery" to "Voltage"))
        assertEquals(V1Diagnostics.NOT_AVAILABLE, partial.getValue(PHONE to "Signal at this phone"))
        assertEquals(V1Diagnostics.NOT_AVAILABLE, partial.getValue(LORA to "Signal at the device"))
        assertEquals(V1Diagnostics.NOT_AVAILABLE, partial.getValue(LORA to "Received"))
        assertEquals(V1Diagnostics.NOT_AVAILABLE, partial.getValue(COUNTERS to "Sent"))
        assertEquals(V1Diagnostics.NOT_AVAILABLE, partial.getValue("Device battery" to "Power source"))
        assertEquals(V1Diagnostics.NOT_AVAILABLE, partial.getValue("Device firmware" to "Version"))
        assertEquals(V1Diagnostics.NOT_AVAILABLE, partial.getValue("Device GPS" to "Satellites"))
    }

    @Test fun connectionStatesUsePlainWords() {
        assertEquals("Not connected", V1Diagnostics.connectionLabel(null))
        assertEquals("Not connected", V1Diagnostics.connectionLabel(BleRuntimeState.Idle))
        assertEquals("Reconnecting", V1Diagnostics.connectionLabel(BleRuntimeState.FindingReturningOwner))
        assertEquals("Connected", V1Diagnostics.connectionLabel(ready(null, null).runtimeState))
    }

    @Test fun formattingKeepsUnitsAndRounding() {
        assertEquals("0 dB", V1Diagnostics.snr(0))
        assertEquals("-0.25 dB", V1Diagnostics.snr(-1))
        assertEquals("-32 dB", V1Diagnostics.snr(-128))
        assertEquals("31.75 dB", V1Diagnostics.snr(127))
        assertEquals("2.5 dB", V1Diagnostics.snr(10))
        assertEquals("868.125 MHz", V1Diagnostics.megahertz(868_125_000))
        assertEquals("4.20 V", V1Diagnostics.volts(4_200))
        assertEquals("just now", V1Diagnostics.ago(999))
        assertEquals("59 s ago", V1Diagnostics.ago(59_999))
        assertEquals("1 min ago", V1Diagnostics.ago(60_000))
        assertEquals("2 h ago", V1Diagnostics.ago(7_200_000))
        assertEquals("3 days ago", V1Diagnostics.ago(3 * 86_400_000L))
        assertEquals("more than 49 days ago", V1Diagnostics.ago(CompanionDeviceParametersCodec.MAX_AGE_MILLIS))
        assertEquals("45 s", V1Diagnostics.duration(45_000))
        assertEquals("3 min 5 s", V1Diagnostics.duration(185_000))
        assertEquals("2 days 3 h", V1Diagnostics.duration(2 * 86_400_000L + 3 * 3_600_000L))
        assertEquals("4,294,967,295", V1Diagnostics.count(0xffff_ffffL))
    }

    @Test fun everyBoardStateHasALabel() {
        DeviceParameterPowerSource.entries.forEach { assertTrue(V1Diagnostics.powerLabel(it).isNotBlank()) }
        DeviceParameterGnssState.entries.forEach { assertTrue(V1Diagnostics.gnssLabel(it).isNotBlank()) }
        DeviceParameterResetReason.entries.forEach { assertTrue(V1Diagnostics.resetLabel(it).isNotBlank()) }
    }

    private fun rows(state: TrailAppUiState, nowMillis: Long): Map<Pair<String, String>, String> =
        V1Diagnostics.sections(state, nowMillis).flatMap { section ->
            section.rows.map { (section.title to it.label) to it.value }
        }.toMap()

    private fun ready(reading: BleDeviceParameterReading?, phoneSignal: BlePhoneSignalReading?) = bluetooth(
        BleRuntimeState.Ready(BleActiveSession(
            companion = BleDiscoveredCompanion("opaque-test-token", "Test companion"),
            sessionNonce = 1,
            snapshot = CompanionStatusSnapshot(
                revision = 1,
                radio = CompanionRadioState.READY,
                gnss = CompanionGnssState.CURRENT,
                power = CompanionPowerState.EXTERNAL,
                positionSharing = CompanionPositionSharingState.STOPPED,
                queuedActionCount = 0,
            ),
            protocolInfo = CompanionProtocolInfo(capabilities = 0),
            groupLocation = requireNotNull(
                GroupLocationSnapshot.authoritativeUnavailable(1, CompanionPositionSharingState.STOPPED)),
            deviceParameters = reading,
            phoneSignal = phoneSignal,
        )),
    )

    private fun bluetooth(runtime: BleRuntimeState) = TrailAppUiState.BluetoothDevice(
        runtimeState = runtime,
        permissionState = NearbyDevicesPermissionState.GRANTED,
        permissionRequestInFlight = false,
        permissionWasDenied = false,
        authorizationState = DeviceAuthorizationUiState.None,
    )

    private fun header(mask: Int): ByteBuffer = ByteBuffer.allocate(212).order(ByteOrder.LITTLE_ENDIAN).apply {
        put(byteArrayOf(0x4f, 0x54, 0x44, 0x50, 1, 0))
        putShort(6, 212)
        putInt(8, 7)
        putInt(12, 500)
        putLong(16, 3_723_000L)
        putInt(24, mask)
    }

    private fun batteryOnlyRecord(): ByteArray = header(1).apply {
        putShort(36, 3700)
        put(38, 42)
    }.array()

    private fun fullRecord(): ByteArray = header(0xfff).apply {
        putShort(36, 3700); put(38, 42)
        put(44, 2)
        putInt(48, 10_000); putShort(52, (-87).toShort()); putShort(54, 29); putInt(56, 915_000_000)
        listOf(10, 9, 1_234, 1, 2, 3, 4, 5).forEachIndexed { i, v -> putInt(64 + 4 * i, v) }
        putInt(100, 6)
        put(108, 3); put(109, 7); put(110, 1)
        put(116, 1)
        putInt(124, 150_000); putInt(128, 120_000)
        putInt(136, 2_048)
        putInt(144, 1_024)
        putInt(152, 12); putInt(156, 618); putInt(160, 630)
        val version = "0.4.1-dev".toByteArray(Charsets.US_ASCII)
        putInt(168, 3); put(172, version.size.toByte()); putInt(176, 0x10000)
        version.forEachIndexed { i, b -> put(180 + i, b) }
    }.array()

    private companion object {
        const val PHONE = "Phone to device (Bluetooth)"
        const val LORA = "Last radio packet received by the device (LoRa)"
        const val COUNTERS = "Device radio counters"
        const val MEMORY = "Device memory and storage"
    }
}
