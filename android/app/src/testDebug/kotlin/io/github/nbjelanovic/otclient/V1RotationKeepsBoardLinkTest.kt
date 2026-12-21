package io.github.nbjelanovic.otclient

import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createEmptyComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import io.github.nbjelanovic.otprotocol.CompanionActionRequest
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.android.controller.ActivityController
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/**
 * I-150 (bench run 3): turning the phone rebuilt the Activity, which unbound the connected-device
 * service. A service the app had bound by itself (reconnecting to the saved board) was then destroyed
 * with its Bluetooth link, the app reconnected with a new session, and the settings page closed.
 * Here the real MainActivity is rebuilt by a configuration change in front of a stand-in service.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
@LooperMode(LooperMode.Mode.PAUSED)
class V1RotationKeepsBoardLinkTest {
    @get:Rule val ui = createEmptyComposeRule()
    private lateinit var screen: ActivityController<RotationLinkActivity>

    @Before fun openApp() {
        RotationLink.reset()
        val app = RuntimeEnvironment.getApplication()
        shadowOf(app).grantPermissions(*AndroidBlePermissionContract.runtimePermissions.toTypedArray())
        AppDisplayPreferences(app).setLook(MeshTrailLook.DARK)
        // D-339 item 1.2: the logo screen checks the phone's Bluetooth; here it is on, as with a live board link.
        setTestPhoneBluetoothOn()
        screen = Robolectric.buildActivity(RotationLinkActivity::class.java).setup()
        settle()
        assertEquals("the app attaches to the running board link once", 1, RotationLink.binds)
    }

    @After fun closeApp() {
        RotationLink.reset()
    }

    @Test fun turningThePhoneKeepsTheBoardLinkAndSettingsOpen() {
        tab("Device")
        press("Settings")
        press("Erase device")  // Visual Batch 2 item 2.3: the chip is kept through a turn too
        ui.onNodeWithText("Review factory reset").performScrollTo().assertIsDisplayed()

        rotate()
        rotate()

        ui.runOnIdle {
            assertEquals("no new binding, so no new board session", 1, RotationLink.binds)
            assertEquals("the binding that keeps the board link is never released", 0, RotationLink.bindingReleases)
            assertEquals(0, RotationLink.serviceStops)
            assertEquals(0, RotationLink.port.disconnects)
            assertEquals(0, RotationLink.port.returningOwnerStarts)
            assertEquals("one observation of the same session", 1, RotationLink.port.observations)
        }
        ui.onNodeWithText("Review factory reset").performScrollTo().assertIsDisplayed()
        ui.onNodeWithContentDescription("Back to device").assertIsDisplayed()
    }

    @Test fun leavingTheAppStillLetsGoOfTheBoardLinkAsBefore() {
        screen.pause().stop()
        settle()
        assertEquals(1, RotationLink.bindingReleases)
        screen.destroy()
        settle()
        assertEquals(1, RotationLink.connectorCloses)
        assertEquals("closing the screen never stops the service", 0, RotationLink.serviceStops)
    }

    @Test fun closingTheScreenAfterATurnLetsGoOfTheBoardLink() {
        rotate()
        assertEquals(0, RotationLink.bindingReleases)
        screen.pause().stop().destroy()
        settle()
        assertEquals(1, RotationLink.bindingReleases)
        assertEquals(1, RotationLink.connectorCloses)
    }

    /** A real rotation: the configuration changes and Android rebuilds the Activity. */
    private fun rotate() {
        val landscape = screen.get().resources.configuration.orientation ==
            android.content.res.Configuration.ORIENTATION_LANDSCAPE
        RuntimeEnvironment.setQualifiers(if (landscape) "w360dp-h800dp-port" else "w800dp-h360dp-land")
        screen.recreate()
        settle()
    }

    private fun settle() {
        shadowOf(android.os.Looper.getMainLooper()).idle()
        ui.mainClock.advanceTimeBy(2_000) // past the opening splash
        ui.waitForIdle()
    }

    private fun tab(label: String) {
        ui.onNode(hasText(label) and SemanticsMatcher.expectValue(SemanticsProperties.Role, Role.Tab)).performClick()
        ui.waitForIdle()
    }

    private fun press(text: String) {
        ui.onNodeWithText(text).performScrollTo().performClick()
        ui.waitForIdle()
    }
}

/** The real app screen, in front of the stand-in connected-device service below. */
class RotationLinkActivity : MainActivity() {
    override fun createConnectedDeviceServiceConnector(): ConnectedDeviceServiceConnector = RotationLink.Connector()
    // The stand-in service keeps no chats: the process-wide stores stay unopened for other tests.
    override fun openPhoneStores(): Boolean = true
}

/** Stand-in for a running connected-device service that holds one live board session. */
internal object RotationLink {
    var binds = 0
    var bindingReleases = 0
    var serviceStops = 0
    var connectorCloses = 0
    var port = Port()

    fun reset() {
        binds = 0
        bindingReleases = 0
        serviceStops = 0
        connectorCloses = 0
        port = Port()
    }

    class Connector : ConnectedDeviceServiceConnector {
        override fun startFromVisibleUserAction(): ConnectedDeviceServiceStartFailure? = null
        override fun bind(observer: (ConnectedDeviceServiceConnection) -> Unit) = attach(observer)
        override fun bindExisting(observer: (ConnectedDeviceServiceConnection) -> Unit) = attach(observer)
        override fun bindForReturningOwner(observer: (ConnectedDeviceServiceConnection) -> Unit) = attach(observer)
        override fun stopService() { serviceStops++ }
        override fun close() { connectorCloses++ }

        private fun attach(observer: (ConnectedDeviceServiceConnection) -> Unit): ConnectedDeviceServiceBinding {
            binds++
            observer(ConnectedDeviceServiceConnection.Connected(port))
            return object : ConnectedDeviceServiceBinding {
                private var released = false
                override fun close() {
                    if (!released) {
                        released = true
                        bindingReleases++
                    }
                }
            }
        }
    }

    class Port : ConnectedDeviceSessionPort {
        var disconnects = 0
        var observations = 0
        var returningOwnerStarts = 0
        override val generation = 7L
        override val state = p1BluetoothState(BleRuntimeState.Ready(p1Session(nonce = 42)))
        override fun observe(
            observer: (TrailAppUiState.BluetoothDevice) -> Unit,
        ): ConnectedDeviceStateObservation {
            observations++
            return ConnectedDeviceStateObservation { }
        }
        override fun activateReturningOwner(): Boolean {
            returningOwnerStarts++
            return true
        }
        override fun refreshPermissionState() = Unit
        override fun scan() = Unit
        override fun authorize(endpointToken: String) = Unit
        override fun disconnect() { disconnects++ }
        override fun submitAction(request: CompanionActionRequest): Boolean = false
    }
}
