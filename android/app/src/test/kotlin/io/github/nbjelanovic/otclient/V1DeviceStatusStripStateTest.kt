package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDeviceParametersCodec
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.DeviceParameterRadioCounters
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionRadioState
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class V1DeviceStatusStripStateTest {
    @Test fun ageIsBasedOnLastAcceptedMonotonicRead() {
        // Fresh readings (refreshed every 30 s) show no age; only a missed refresh shows one.
        assertNull(statusAgeLabel(10_000, 22_999))
        assertNull(statusAgeLabel(12_000, 12_000))
        assertNull(statusAgeLabel(10_000, 84_999))
        assertEquals("Device status updated 75 s ago", statusAgeLabel(10_000, 85_000))
        assertEquals("Device status updated 119 s ago", statusAgeLabel(0, 119_999))
        assertEquals("Device status updated 2 min ago", statusAgeLabel(0, 120_000))
        assertEquals("Device status updated 61 min ago", statusAgeLabel(0, 3_660_000))
        assertNull(statusAgeLabel(null, 12_000))
        assertNull(statusAgeLabel(12_000, 11_999))
    }

    @Test
    fun readyMapsOnlyObservedConnectionAndGnss() {
        val state = V1DeviceStatusStripProjector.from(bluetooth(ready(CompanionGnssState.CURRENT)))
        assertTrue(state.bluetoothConnected)
        assertEquals(V1DeviceGpsStatus.CURRENT, state.gps)
        assertNull(state.satellites)
        assertNull(state.batteryPercent)
        assertEquals(true, state.externalPower)
        assertNull(state.transmitting)
        assertNull(state.receiving)
    }

    @Test
    fun everyAuthoritativeGnssStateMapsExactly() {
        assertEquals(
            V1DeviceGpsStatus.entries,
            CompanionGnssState.entries.map {
                V1DeviceStatusStripProjector.from(bluetooth(ready(it))).gps
            },
        )
    }

    @Test
    fun onlyExplicitExternalPowerProjectsAPlugIndicator() {
        assertEquals(
            true,
            V1DeviceStatusStripProjector.from(
                bluetooth(ready(CompanionGnssState.UNKNOWN, CompanionPowerState.EXTERNAL)),
            ).externalPower,
        )
        listOf(
            CompanionPowerState.UNKNOWN,
            CompanionPowerState.NORMAL,
            CompanionPowerState.LOW,
            CompanionPowerState.CRITICAL,
            CompanionPowerState.FAULT,
        ).forEach { power ->
            assertNull(
                V1DeviceStatusStripProjector.from(
                    bluetooth(ready(CompanionGnssState.UNKNOWN, power)),
                ).externalPower,
            )
        }
    }

    @Test
    fun reconnectAndOtherNonReadyStatesDiscardOldMetrics() {
        listOf(
            TrailAppUiState.ChooseMode,
            bluetooth(BleRuntimeState.Reconnecting(companion, 1, 3)),
            bluetooth(BleRuntimeState.Failed(BleRuntimeFailure.RECONNECT_EXHAUSTED)),
        ).forEach { appState ->
            val state = V1DeviceStatusStripProjector.from(appState)
            assertFalse(state.bluetoothConnected)
            assertEquals(V1DeviceGpsStatus.UNKNOWN, state.gps)
            assertNull(state.satellites)
            assertNull(state.batteryPercent)
            assertNull(state.externalPower)
            assertNull(state.transmitting)
            assertNull(state.receiving)
        }
    }

    // The owner's GPS icon: signal arcs by satellites with a fix, one for an old fix, cycling while searching, none
    // with no GPS data.
    @Test
    fun gpsArcsFollowTheFixAndItsSatellites() {
        assertEquals(3, v1GpsBars(V1DeviceGpsStatus.CURRENT, 7))
        assertEquals(3, v1GpsBars(V1DeviceGpsStatus.CURRENT, 12))
        assertEquals(2, v1GpsBars(V1DeviceGpsStatus.CURRENT, 6))
        assertEquals(2, v1GpsBars(V1DeviceGpsStatus.CURRENT, 4))
        assertEquals(1, v1GpsBars(V1DeviceGpsStatus.CURRENT, 3))
        assertEquals(1, v1GpsBars(V1DeviceGpsStatus.CURRENT, null))
        assertEquals(1, v1GpsBars(V1DeviceGpsStatus.STALE, 9))
        assertNull(v1GpsBars(V1DeviceGpsStatus.SEARCHING, 2))
        assertEquals(0, v1GpsBars(V1DeviceGpsStatus.UNKNOWN, null))
        assertEquals(0, v1GpsBars(V1DeviceGpsStatus.FAULT, null))
    }

    // D-339 item 1.4: the link icon tells connecting apart from not connected.
    @Test
    fun connectingStatesShowTheLinkConnecting() {
        assertTrue(V1DeviceStatusStripProjector.from(bluetooth(BleRuntimeState.Reconnecting(companion, 1, 3))).linkConnecting)
        assertTrue(V1DeviceStatusStripProjector.from(bluetooth(BleRuntimeState.FindingReturningOwner)).linkConnecting)
        assertFalse(V1DeviceStatusStripProjector.from(bluetooth(BleRuntimeState.Idle)).linkConnecting)
        assertFalse(V1DeviceStatusStripProjector.from(TrailAppUiState.ChooseMode).linkConnecting)
        assertFalse(V1DeviceStatusStripProjector.from(bluetooth(ready(CompanionGnssState.CURRENT))).linkConnecting)
    }

    // D-339 item 1.5: the LoRa arrows from the radio counters of two readings on one link.
    @Test
    fun loraArrowsFollowCompletedSendsAndReceivedFrames() {
        fun strip(now: DeviceParameterRadioCounters?, before: DeviceParameterRadioCounters?, sequence: Int = 2) =
            V1DeviceStatusStripProjector.from(bluetooth(withParameters(now, before, sequence)))
        // The device reports no radio counters: no reading (the strip shows its dash).
        strip(null, null).let { assertNull(it.transmitting); assertNull(it.receiving); assertNull(it.radioReading) }
        // The first reading of a link has no baseline: nothing lit.
        strip(radio(tx = 5, rx = 7), null).let { assertEquals(false, it.transmitting); assertEquals(false, it.receiving) }
        strip(radio(tx = 6, rx = 7), radio(tx = 5, rx = 7)).let {
            assertEquals(true, it.transmitting); assertEquals(false, it.receiving); assertEquals(2L, it.radioReading)
        }
        strip(radio(tx = 5, rx = 9), radio(tx = 5, rx = 7)).let {
            assertEquals(false, it.transmitting); assertEquals(true, it.receiving)
        }
        // An attempt that never went on air lights nothing.
        strip(radio(tx = 5, rx = 7, attempts = 9), radio(tx = 5, rx = 7, attempts = 8)).let {
            assertEquals(false, it.transmitting)
        }
        // The 32-bit counters wrap: a smaller value is still activity.
        strip(radio(tx = 1, rx = 0), radio(tx = 0xffff_ffffL, rx = 0xffff_fffeL)).let {
            assertEquals(true, it.transmitting); assertEquals(true, it.receiving)
        }
    }

    // D-517: beside the percentage, else under it; the needle drops before the voltage does.
    @Test
    fun theVoltageTakesTheRoomThereIs() {
        fun place(room: Float, needle: Boolean = true, landscape: Boolean = false) =
            v1VoltagePlace(room, beside = 300f, below = 250f, needle = 26f, needleAllowed = needle, landscape = landscape)
        assertEquals(V1VoltagePlace.BESIDE to true, place(326f))
        assertEquals(V1VoltagePlace.BELOW to true, place(325f))
        assertEquals(V1VoltagePlace.BELOW to false, place(275f))
        assertEquals(V1VoltagePlace.NONE to true, place(249f))
        assertEquals(V1VoltagePlace.BESIDE to false, place(300f, needle = false))
        assertEquals(V1VoltagePlace.BESIDE to false, place(300f, landscape = true))
        assertEquals(V1VoltagePlace.NONE to true, place(299f, landscape = true))
    }

    // D-358: the link's signal in words.
    @Test
    fun signalWordsFollowTheOwnersThresholds() {
        assertEquals(V1SignalStrength.STRONG, v1SignalStrength(-40))
        assertEquals(V1SignalStrength.STRONG, v1SignalStrength(-67))
        assertEquals(V1SignalStrength.FAIR, v1SignalStrength(-68))
        assertEquals(V1SignalStrength.FAIR, v1SignalStrength(-80))
        assertEquals(V1SignalStrength.WEAK, v1SignalStrength(-81))
    }

    @Test
    fun metricRangesFailClosed() {
        listOf(-1, 100).forEach { invalid ->
            assertFailsWith<IllegalArgumentException> { connected(satellites = invalid) }
        }
        listOf(-1, 101).forEach { invalid ->
            assertFailsWith<IllegalArgumentException> { connected(batteryPercent = invalid) }
        }
        connected(satellites = 0, batteryPercent = 0)
        connected(satellites = 99, batteryPercent = 100)
    }

    @Test
    fun disconnectedStateCannotCarryStaleTelemetry() {
        assertFailsWith<IllegalArgumentException> {
            V1DeviceStatusStripState.disconnected().copy(gps = V1DeviceGpsStatus.STALE)
        }
        assertFailsWith<IllegalArgumentException> {
            V1DeviceStatusStripState.disconnected().copy(batteryPercent = 50)
        }
        assertFailsWith<IllegalArgumentException> {
            V1DeviceStatusStripState.disconnected().copy(batteryMillivolts = 4_010)
        }
    }

    private fun connected(
        satellites: Int? = null,
        batteryPercent: Int? = null,
    ) = V1DeviceStatusStripState(
        bluetoothConnected = true,
        gps = V1DeviceGpsStatus.UNKNOWN,
        satellites = satellites,
        batteryPercent = batteryPercent,
        externalPower = null,
        transmitting = null,
        receiving = null,
    )

    private fun ready(
        gnss: CompanionGnssState,
        power: CompanionPowerState = CompanionPowerState.EXTERNAL,
    ) = BleRuntimeState.Ready(
        BleActiveSession(
            companion = companion,
            sessionNonce = 1,
            snapshot = CompanionStatusSnapshot(
                revision = 1,
                radio = CompanionRadioState.READY,
                gnss = gnss,
                power = power,
                positionSharing = CompanionPositionSharingState.STOPPED,
                queuedActionCount = 99,
            ),
            protocolInfo = CompanionProtocolInfo(capabilities = 0),
            groupLocation = requireNotNull(
                GroupLocationSnapshot.authoritativeUnavailable(
                    1,
                    CompanionPositionSharingState.STOPPED,
                ),
            ),
        ),
    )

    private fun radio(tx: Long, rx: Long, attempts: Long = tx) =
        DeviceParameterRadioCounters(attempts, tx, rx, 0, 0, 0, 0, 0)

    /** A Ready link whose latest parameter reading has [now] radio counters (or none), after [before]. */
    private fun withParameters(now: DeviceParameterRadioCounters?, before: DeviceParameterRadioCounters?,
                               sequence: Int): BleRuntimeState.Ready {
        val bytes = java.nio.ByteBuffer.allocate(212).order(java.nio.ByteOrder.LITTLE_ENDIAN).apply {
            put(byteArrayOf(0x4f, 0x54, 0x44, 0x50, 1, 0))
            putShort(6, 212)
            putInt(8, sequence)
            if (now != null) {
                putInt(24, 0b1000)
                putInt(64, now.txAttempts.toInt()); putInt(68, now.txCompleted.toInt()); putInt(72, now.rxFrames.toInt())
            }
        }.array()
        val record = requireNotNull(CompanionDeviceParametersCodec.decode(bytes))
        val ready = ready(CompanionGnssState.CURRENT)
        return BleRuntimeState.Ready(ready.session.copy(
            deviceParameters = BleDeviceParameterReading(record, 0, 0, previousRadio = before)))
    }

    private fun bluetooth(runtime: BleRuntimeState) = TrailAppUiState.BluetoothDevice(
        runtimeState = runtime,
        permissionState = NearbyDevicesPermissionState.GRANTED,
        permissionRequestInFlight = false,
        permissionWasDenied = false,
        authorizationState = DeviceAuthorizationUiState.None,
    )

    private companion object {
        val companion = BleDiscoveredCompanion("opaque-test-token", "Test companion")
    }
}
