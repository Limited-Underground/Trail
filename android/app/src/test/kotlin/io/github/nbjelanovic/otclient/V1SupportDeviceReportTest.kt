package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDeviceParametersCodec
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionRadioState
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * I-250: while connected, the problem report carries the firmware version (build id), the device's own
 * readings and, once read, the radio region, instead of "Not available".
 */
class V1SupportDeviceReportTest {
    @Test fun connectedReportCarriesFirmwareVersionAndTheDeviceReadings() {
        val state = ready(record(generation = 0, power = 1)) // battery only, development build
        assertEquals("6712b1d9 (development build)", V1SupportDeviceProjector.firmware(state).value)
        assertEquals("Not reported by the device", V1SupportDeviceProjector.device(state).value)

        val text = report(state, power = V1SupportPowerHealth.UNKNOWN)
        assertTrue(text.contains("Firmware: 6712b1d9 (development build)\n"), text)
        assertTrue(text.contains("Device: Not reported by the device\n"), text)
        // The bench board's status said UNKNOWN; its power reading says battery with an estimate.
        assertTrue(text.contains("Power: BATTERY_ESTIMATE_AVAILABLE (from the device's power reading; its status says UNKNOWN)\n"), text)
        assertTrue(text.contains("Radio: UNAVAILABLE\n"), text)
        assertTrue(text.contains("Device readings, as the device last reported them:\n"), text)
        assertTrue(text.contains("- Power source: BATTERY_ONLY\n"), text)
        assertTrue(text.contains("- Battery: 3700 mV, 42 %\n"), text)
        assertTrue(text.contains("- Radio: 9 sent of 10 attempts, 1234 received, 1 receive errors, 3 send refused\n"), text)
        assertTrue(text.contains("- Last packet received: -87 dBm, SNR 7.25 dB, 915000000 Hz, 10 s old\n"), text)
        assertTrue(text.contains("- GPS: FIX, 7 satellites\n"), text)
        assertTrue(text.contains("- Last restart: POWER_ON\n"), text)
        assertTrue(text.contains("- Running for: 3723 s\n"), text)
        assertTrue(text.indexOf("Device readings") < text.indexOf("[Excluded from automatic diagnostics]"))
    }

    @Test fun aReleaseBuildNamesItsReleaseAndAKnownStatusIsKept() {
        val state = ready(record(generation = 3, power = 2))
        assertEquals("6712b1d9 (release 3)", V1SupportDeviceProjector.firmware(state).value)
        val text = report(state, power = V1SupportPowerHealth.NORMAL)
        assertTrue(text.contains("Power: NORMAL\n"), text)
        assertTrue(text.contains("- Power source: EXTERNAL\n"), text)
    }

    @Test fun notConnectedSaysNotAvailableAndHasNoReadings() {
        val state = TrailAppUiState.ChooseMode
        assertEquals("Not available", V1SupportDeviceProjector.firmware(state).value)
        assertEquals("Not available", V1SupportDeviceProjector.device(state).value)
        assertNull(V1SupportDeviceProjector.readings(state))
        val noReadings = ready(null)
        assertEquals("Not available", V1SupportDeviceProjector.firmware(noReadings).value)
        assertFalse(report(noReadings, power = V1SupportPowerHealth.UNKNOWN).contains("Device readings"))
    }

    @Test fun aVersionTheReportMayNotShowIsNamedAsHidden() {
        // A long hex string looks like an identifier; the report leaves it out rather than guess.
        val state = ready(record(generation = 0, power = 1, version = "6712b1d9c0ffee12"))
        assertEquals("Reported but not shown (development build)", V1SupportDeviceProjector.firmware(state).value)
    }

    @Test fun helpAndSupportReadsTheNameThenTheRegionOnce() {
        val start = BleConfigurationState(available = true, regionAvailable = true)
        assertEquals(V1OnboardingCommand.ReadName, V1SupportDeviceProjector.nextRead(start, askedName = false, askedRegion = false))
        assertNull(V1SupportDeviceProjector.nextRead(start, askedName = true, askedRegion = false))
        val named = start.copy(deviceName = "Base", nameRevision = 1uL)
        assertEquals(V1OnboardingCommand.ReadRegion, V1SupportDeviceProjector.nextRead(named, askedName = true, askedRegion = false))
        assertNull(V1SupportDeviceProjector.nextRead(named, askedName = true, askedRegion = true))
        assertNull(V1SupportDeviceProjector.nextRead(named.copy(busy = true), askedName = true, askedRegion = false))
        assertNull(V1SupportDeviceProjector.nextRead(named.copy(regionRevision = 2uL, regionSelectionId = 1),
            askedName = true, askedRegion = false))
        assertNull(V1SupportDeviceProjector.nextRead(named.copy(regionAvailable = false), askedName = true, askedRegion = false))
        assertNull(V1SupportDeviceProjector.nextRead(null, askedName = false, askedRegion = false))
    }

    private fun report(state: TrailAppUiState, power: V1SupportPowerHealth): String {
        val snapshot = V1SafeDiagnosticSnapshot(
            appVersion = label("1.0.0-test"),
            firmwareVersion = V1SupportDeviceProjector.firmware(state),
            phoneModel = label("Android test phone"),
            androidVersion = label("13"),
            deviceModel = V1SupportDeviceProjector.device(state),
            radioRegion = null,
            phoneConnectionState = V1SupportPhoneConnection.READY,
            radioState = V1SupportRadioHealth.UNAVAILABLE,
            gpsState = V1SupportGpsHealth.UNKNOWN,
            powerState = power,
            reconnectCount = null,
            lastSupportCode = null,
            deviceReadings = V1SupportDeviceProjector.readings(state),
        )
        return assertNotNull(V1SupportReportGenerator.create(snapshot, "a8 log check")).text
    }

    private fun label(value: String) = requireNotNull(V1PublicDiagnosticLabel.create(value))

    private fun ready(record: ByteArray?) = TrailAppUiState.BluetoothDevice(
        runtimeState = BleRuntimeState.Ready(BleActiveSession(
            companion = BleDiscoveredCompanion("opaque-test-token", "Test companion"),
            sessionNonce = 1,
            snapshot = CompanionStatusSnapshot(
                revision = 1,
                radio = CompanionRadioState.UNAVAILABLE,
                gnss = CompanionGnssState.UNKNOWN,
                power = CompanionPowerState.UNKNOWN,
                positionSharing = CompanionPositionSharingState.STOPPED,
                queuedActionCount = 0,
            ),
            protocolInfo = CompanionProtocolInfo(capabilities = 0),
            groupLocation = requireNotNull(
                GroupLocationSnapshot.authoritativeUnavailable(1, CompanionPositionSharingState.STOPPED)),
            deviceParameters = record?.let {
                BleDeviceParameterReading(checkNotNull(CompanionDeviceParametersCodec.decode(it)), requestedAtMillis = 1)
            },
        )),
        permissionState = NearbyDevicesPermissionState.GRANTED,
        permissionRequestInFlight = false,
        permissionWasDenied = false,
        authorizationState = DeviceAuthorizationUiState.None,
    )

    /** An OTDP record laid out like the I-242 Diagnostics test's full record. */
    private fun record(generation: Int, power: Int, version: String = "6712b1d9"): ByteArray =
        ByteBuffer.allocate(212).order(ByteOrder.LITTLE_ENDIAN).apply {
            put(byteArrayOf(0x4f, 0x54, 0x44, 0x50, 1, 0))
            putShort(6, 212)
            putInt(8, 7)
            putInt(12, 500)
            putLong(16, 3_723_000L)
            putInt(24, 0xfff)
            putShort(36, 3700); put(38, 42)
            put(44, power.toByte())
            putInt(48, 10_000); putShort(52, (-87).toShort()); putShort(54, 29); putInt(56, 915_000_000)
            listOf(10, 9, 1_234, 1, 2, 3, 4, 5).forEachIndexed { i, v -> putInt(64 + 4 * i, v) }
            putInt(100, 6)
            put(108, 3); put(109, 7); put(110, 1)
            put(116, 1)
            putInt(124, 150_000); putInt(128, 120_000)
            putInt(136, 2_048)
            putInt(144, 1_024)
            putInt(152, 12); putInt(156, 618); putInt(160, 630)
            val bytes = version.toByteArray(Charsets.US_ASCII)
            putInt(168, generation); put(172, bytes.size.toByte()); putInt(176, 0x10000)
            bytes.forEachIndexed { i, b -> put(180 + i, b) }
        }.array()
}
