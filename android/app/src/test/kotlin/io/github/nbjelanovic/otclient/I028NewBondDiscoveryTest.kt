package io.github.nbjelanovic.otclient

import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothGattService
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanRecord
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.pm.PackageManager
import android.os.Looper
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.time.Duration
import java.util.UUID
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.annotation.Implementation
import org.robolectric.annotation.Implements
import org.robolectric.annotation.LooperMode
import org.robolectric.shadow.api.Shadow
import org.robolectric.shadows.ShadowBluetoothGatt
import org.robolectric.shadows.ShadowLooper
import org.robolectric.util.ReflectionHelpers
import org.robolectric.util.ReflectionHelpers.ClassParameter

/**
 * I-028 (2026-11-12 bench): 30 ms after a new bond Android answered the app's service discovery with an empty list, and
 * the first connection failed. The app now gives Android's own discovery a second first. Whether a second is enough can
 * only be seen on a phone; here: when the app asks, how often, and what happens in between.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], shadows = [I028CountingGattShadow::class])
@LooperMode(LooperMode.Mode.PAUSED)
class I028NewBondDiscoveryTest {
    private class Link(val device: BluetoothDevice, val gatt: BluetoothGatt, val shadow: I028CountingGattShadow,
        val main: ShadowLooper, val lease: BleGattLease, val events: List<BleGattEvent>) {
        fun state(state: Int) = assertNotNull(shadow.gattCallback).onConnectionStateChange(gatt, BluetoothGatt.GATT_SUCCESS, state)
        /** The person pairs; Android reports the new bond. */
        fun bond() {
            shadowOf(device).setBondState(BluetoothDevice.BOND_BONDING)
            main.idleFor(Duration.ofMillis(ANDROID_SYSTEM_BOND_POLL_INTERVAL_MILLIS))
            shadowOf(device).setBondState(BluetoothDevice.BOND_BONDED)
            main.idleFor(Duration.ofMillis(ANDROID_SYSTEM_BOND_POLL_INTERVAL_MILLIS))
        }
    }

    @Test
    fun afterANewBondTheServicesAreAskedForOnceASecondLater() = withLink(bonded = false) { link ->
        link.state(BluetoothProfile.STATE_CONNECTED)
        assertEquals(0, link.shadow.discoveries)
        link.bond()
        link.main.idleFor(Duration.ofMillis(ANDROID_NEW_BOND_SETTLE_MILLIS - 200L))
        assertEquals(0, link.shadow.discoveries, "Android's own discovery may still run")
        // Neither a second connected report nor Android's note that the services changed asks early or twice.
        link.state(BluetoothProfile.STATE_CONNECTED)
        assertNotNull(link.shadow.gattCallback).onServiceChanged(link.gatt)
        link.main.idle()
        assertEquals(0, link.shadow.discoveries)
        link.main.idleFor(Duration.ofMillis(300L))
        assertEquals(1, link.shadow.discoveries)
        link.main.idleFor(Duration.ofSeconds(5))
        assertEquals(1, link.shadow.discoveries)
        assertTrue(BleGattEvent.ProfileReady in link.events, "${link.events}")
    }

    @Test
    fun aLinkThatEndsMeanwhileAsksNothing() = withLink(bonded = false) { link ->
        link.state(BluetoothProfile.STATE_CONNECTED)
        link.bond()
        link.lease.close()
        link.main.idleFor(Duration.ofSeconds(5))
        assertEquals(0, link.shadow.discoveries)
    }

    @Test
    fun aDeviceBondedBeforeIsAskedAtOnce() = withLink(bonded = true) { link ->
        link.state(BluetoothProfile.STATE_CONNECTED)
        link.main.idle()
        assertEquals(1, link.shadow.discoveries)
    }

    @Suppress("DEPRECATION") // This deprecated constructor is limited to the synthetic scan result.
    private fun withLink(bonded: Boolean, check: (Link) -> Unit) {
        val app = RuntimeEnvironment.getApplication()
        shadowOf(app).grantPermissions(*AndroidBlePermissionContract.runtimePermissions.toTypedArray())
        shadowOf(app.packageManager).setSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE, true)
        val adapter = assertNotNull(app.getSystemService(BluetoothManager::class.java)?.adapter)
        shadowOf(adapter).setState(BluetoothAdapter.STATE_ON)
        val device = adapter.getRemoteDevice((0..5).joinToString(":") { "%02X".format(it + 48) })
        shadowOf(device).setCreatedBond(true)
        shadowOf(device).setBondState(if (bonded) BluetoothDevice.BOND_BONDED else BluetoothDevice.BOND_NONE)
        val main = shadowOf(Looper.getMainLooper())
        val platform = AndroidBluetoothGattFacade(app)
        try {
            val found = mutableListOf<BleScanEvent>()
            val scan = assertNotNull(platform.createScan { found += it })
            assertTrue(scan.start())
            shadowOf(assertNotNull(adapter.bluetoothLeScanner)).scanCallbacks.single().onScanResult(
                ScanSettings.CALLBACK_TYPE_ALL_MATCHES, ScanResult(device, setupAdvertisement(), -42, 1L))
            main.idle()
            val token = found.filterIsInstance<BleScanEvent.Candidate>().single().companion.endpointToken
            scan.close()
            val events = mutableListOf<BleGattEvent>()
            val lease = assertNotNull(platform.createConnection(token, BleConnectionPurpose.INITIAL_AUTHORIZATION) { events += it })
            assertTrue(lease.start())
            val gatt = shadowOf(device).bluetoothGatts.single()
            val shadow = Shadow.extract<I028CountingGattShadow>(gatt)
            shadow.addDiscoverableService(service())
            check(Link(device, gatt, shadow, main, lease, events))
        } finally {
            platform.close()
        }
    }

    private fun service() = BluetoothGattService(UUID.fromString(AndroidBlePlatformPlan.GATT_SERVICE_UUID),
        BluetoothGattService.SERVICE_TYPE_PRIMARY).also { service ->
        fun add(uuid: String, properties: Int) = BluetoothGattCharacteristic(UUID.fromString(uuid), properties,
            BluetoothGattCharacteristic.PERMISSION_READ).also { service.addCharacteristic(it) }
        add(CompanionGattV0Contract.PROTOCOL_INFO_UUID, BluetoothGattCharacteristic.PROPERTY_READ)
        add(CompanionGattV0Contract.COMMAND_UUID, BluetoothGattCharacteristic.PROPERTY_WRITE)
        add(CompanionGattV0Contract.STREAM_UUID, BluetoothGattCharacteristic.PROPERTY_INDICATE).addDescriptor(
            BluetoothGattDescriptor(UUID.fromString("00002902-0000-1000-8000-00805f9b34fb"), BluetoothGattDescriptor.PERMISSION_WRITE))
    }

    private fun setupAdvertisement(): ScanRecord {
        val uuid = UUID.fromString(AndroidBlePlatformPlan.PAIRABLE_ADVERTISING_UUID)
        val data = ByteBuffer.allocate(18 + 8).order(ByteOrder.LITTLE_ENDIAN)
            .put(17).put(7).putLong(uuid.leastSignificantBits).putLong(uuid.mostSignificantBits)
            .put(7).put(9).put("23ABCD".encodeToByteArray()).array()
        return assertNotNull(ReflectionHelpers.callStaticMethod(
            ScanRecord::class.java, "parseFromBytes", ClassParameter.from(ByteArray::class.java, data)))
    }
}

/** Counts the app's service discoveries. */
@Implements(BluetoothGatt::class)
class I028CountingGattShadow : ShadowBluetoothGatt() {
    var discoveries = 0
        private set

    @Implementation
    override fun discoverServices(): Boolean {
        discoveries++
        return super.discoverServices()
    }
}
