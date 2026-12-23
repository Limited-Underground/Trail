package io.github.nbjelanovic.otclient

import androidx.compose.material3.Button
import androidx.compose.material3.Text
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.assertIsDisplayed
import io.github.nbjelanovic.otprotocol.CompanionFeature
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-440 (D-352): a feature the connected device lacks is replaced by "Update your device to use this". */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class V1FeatureGateTest {
    @get:Rule val ui = createComposeRule()

    private val withoutChats = V1DeviceCompatibility(V1CompatibilityVerdict.COMPATIBLE, 3,
        CompanionFeature.ALL and CompanionFeature.DIRECT_MESSAGES_PAIRING.mask.inv())

    @Test fun onlyAnAnsweredCheckHidesAFeature() {
        assertTrue(withoutChats.lacks(CompanionFeature.DIRECT_MESSAGES_PAIRING))
        assertFalse(withoutChats.lacks(CompanionFeature.GROUP_MESSAGES))
        // No device, still checking, or an update needed (the banner says so): nothing hidden here.
        assertFalse((null as V1DeviceCompatibility?).lacks(CompanionFeature.DIRECT_MESSAGES_PAIRING))
        assertFalse(V1DeviceCompatibility.CHECKING.copy(features = 0uL).lacks(CompanionFeature.GROUP_MESSAGES))
        assertFalse(V1DeviceCompatibility(V1CompatibilityVerdict.DEVICE_UPDATE_NEEDED, 1, 0uL)
            .lacks(CompanionFeature.GROUP_MESSAGES))
        // A device from before the version check has every feature up to bit 14, not the later ones.
        assertTrue(V1DeviceCompatibility.OLDER_DEVICE.lacks(CompanionFeature.GROUP_END_PROGRESS))
        assertFalse(V1DeviceCompatibility.OLDER_DEVICE.lacks(CompanionFeature.REQUEST_LOCATION))
    }

    @Test fun theLineTakesTheFeaturesPlace() {
        ui.setContent {
            TrailTheme(MeshTrailLook.DARK) {
                CompositionLocalProvider(LocalV1DeviceCompatibility provides withoutChats) {
                    V1FeatureGate(CompanionFeature.DIRECT_MESSAGES_PAIRING) { Button(onClick = {}) { Text("Start a chat") } }
                    V1FeatureGate(CompanionFeature.GROUP_MESSAGES) { Button(onClick = {}) { Text("Open group chat") } }
                }
            }
        }
        ui.onAllNodesWithText("Start a chat").assertCountEquals(0)
        ui.onNodeWithText("Update your device to use this.").assertIsDisplayed()
        ui.onNodeWithText("Open group chat").assertIsDisplayed()
    }
}
