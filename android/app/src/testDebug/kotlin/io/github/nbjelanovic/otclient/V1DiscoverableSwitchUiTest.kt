package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.SemanticsNodeInteraction
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.assertIsOff
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.hasAnySibling
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isToggleable
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionRadioState
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/**
 * I-407 (2026-12-16 bench): Settings showed Discoverable on while the device logged discoverable=0 (its state had been
 * erased, so it had no name). The switch shows what the device reports and is read again on every connection.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1DiscoverableSwitchUiTest {
    @get:Rule val ui = createComposeRule()
    @org.junit.Before fun phoneBluetoothOn() = setTestPhoneBluetoothOn()

    private var observer: ((TrailAppUiState) -> Unit)? = null

    @Test fun theSwitchShowsTheDeviceAndIsReadAgainOnEveryConnection() {
        // A device with no saved profile (erased): not discoverable, so the switch is off.
        show(device(nonce = 42, revision = 0u, name = null, discoverable = false))
        openSettings()
        discoverable().assertIsOff().assertIsEnabled()
        // And it says why, instead of leaving it to the switch (every reflash erases the name).
        ui.onNodeWithText(org.robolectric.RuntimeEnvironment.getApplication().getString(R.string.ds_not_discoverable_no_name)).performScrollTo().assertExists()
        // A device that is discoverable shows on.
        update(device(nonce = 42, revision = 3u, name = "Trail Person", discoverable = true))
        discoverable().assertIsOn()
        ui.onNodeWithText(org.robolectric.RuntimeEnvironment.getApplication().getString(R.string.ds_not_discoverable_no_name)).assertDoesNotExist()
        // An unsaved change lasts only for this connection: after a reconnect the device's value is shown again.
        discoverable().performClick()
        discoverable().assertIsOff()
        update(device(nonce = 43, revision = 3u, name = "Trail Person", discoverable = true))
        discoverable().assertIsOn()
        // Until the device has answered on a connection, the switch waits and is off.
        update(device(nonce = 44, revision = null, name = null, discoverable = null))
        discoverable().assertIsOff().assertIsNotEnabled()
    }

    private fun discoverable(): SemanticsNodeInteraction =
        ui.onNode(isToggleable() and hasAnySibling(hasText("Discoverable"))).performScrollTo()

    private fun openSettings() {
        ui.onNode(hasText("Device") and SemanticsMatcher.expectValue(SemanticsProperties.Role, Role.Tab)).performClick()
        ui.onNodeWithText("Settings").performScrollTo().performClick()
        ui.mainClock.advanceTimeBy(1_000)
        ui.onNodeWithText("People nearby").performScrollTo().performClick()  // Visual Batch 2 item 2.3
        ui.mainClock.advanceTimeBy(1_000)
    }

    private fun device(nonce: Long, revision: ULong?, name: String?, discoverable: Boolean?): TrailAppUiState {
        val snapshot = CompanionStatusSnapshot(
            1, CompanionRadioState.UNAVAILABLE, CompanionGnssState.UNKNOWN,
            CompanionPowerState.UNKNOWN, CompanionPositionSharingState.STOPPED, 0,
        )
        val session = BleActiveSession(
            BleDiscoveredCompanion("fixture-board", "Fixture board"), nonce, snapshot,
            CompanionProtocolInfo(capabilities = 0xff),
            checkNotNull(GroupLocationSnapshot.authoritativeUnavailable(1, snapshot.positionSharing)),
            configuration = BleConfigurationState(
                available = true, editorSessionId = 1, deviceName = "My board", nameRevision = 1u,
                regionAvailable = true, regionSelectionId = 1, regionRevision = 1u,
                publicProfileAvailable = true, publicName = name, publiclyDiscoverable = discoverable,
                publicRevision = revision,
            ),
        )
        return TrailAppUiState.BluetoothDevice(
            BleRuntimeState.Ready(session), NearbyDevicesPermissionState.GRANTED,
            false, false, DeviceAuthorizationUiState.None,
            serviceState = ConnectedDeviceServiceUiState.BOUND_ONLY,
        )
    }

    private fun keep(next: ((TrailAppUiState) -> Unit)?) { observer = next }

    private fun update(screen: TrailAppUiState) {
        ui.runOnIdle { observer?.invoke(screen) }
        ui.mainClock.advanceTimeBy(1_000)
    }

    private fun show(screen: TrailAppUiState) {
        val owner = TrailActivityController(
            localController = CompanionAppController(UnavailableProductionLocalTransport),
            permissionReader = NearbyDevicesPermissionReader { NearbyDevicesPermissionState.GRANTED },
            notificationPermissionReader = NotificationPermissionReader { NotificationPermissionState.NOT_REQUIRED },
            serviceConnector = object : ConnectedDeviceServiceConnector {
                override fun startFromVisibleUserAction() = error("Unexpected service start")
                override fun bind(observer: (ConnectedDeviceServiceConnection) -> Unit) = error("Unexpected bind")
                override fun stopService() = Unit
                override fun close() = Unit
            },
            serviceStartupScheduler = BleRuntimeScheduler { _, _ -> error("Unexpected scheduling") },
        )
        var current = screen
        val controller = object : TrailUiController by owner {
            override val state get() = current
            override fun observe(observer: ((TrailAppUiState) -> Unit)?) {
                keep(observer?.let { o -> { s: TrailAppUiState -> current = s; o(s) } })
                observer?.invoke(current)
            }
        }
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
    }
}
