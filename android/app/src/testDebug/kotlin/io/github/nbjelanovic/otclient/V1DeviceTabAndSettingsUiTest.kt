package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-144 task 2 (D-220, D-221 Q-5, Q-11): Device tab, one Settings page, setup steps, Help & support. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1DeviceTabAndSettingsUiTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()
    // The robolectric phone's Bluetooth starts off; these screens assume it is on (I-207 has its own test).
    @org.junit.Before fun phoneBluetoothOn() = setTestPhoneBluetoothOn()

    private class Recording(initial: TrailAppUiState, private val base: P1UiController = P1UiController(initial)) :
        TrailUiController by base {
        val sent = mutableListOf<String>()
        override fun readDeviceName(): Boolean { sent += "readName"; return true }
        override fun writeDeviceName(name: String): Boolean { sent += "writeName:$name"; return true }
        override fun readRadioRegion(): Boolean { sent += "readRegion"; return true }
        override fun writeRadioRegion(selectionId: Int): Boolean { sent += "writeRegion:$selectionId"; return true }
        override fun readPublicProfile(): Boolean { sent += "readProfile"; return true }
        override fun writePublicProfile(name: String, visible: Boolean): Boolean {
            sent += "writeProfile:$name:$visible"; return true
        }
        override fun savePersonName(name: String, visible: Boolean?): Boolean { sent += "saveName:$name:$visible"; return true }
    }

    private fun open(state: TrailAppUiState): Recording {
        val controller = Recording(state)
        ui.setContent { TrailTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        return controller
    }

    private fun ready(configuration: BleConfigurationState? = null) = p1BluetoothState(
        BleRuntimeState.Ready(if (configuration == null) p1Session() else p1Session().copy(configuration = configuration)),
    )

    private fun device() = ui.onAllNodesWithText("Device", useUnmergedTree = true).onLastTab().performClick()

    private fun androidx.compose.ui.test.SemanticsNodeInteractionCollection.onLastTab() =
        get(fetchSemanticsNodes().size - 1)

    private fun absent(text: String) = ui.onNodeWithText(text, substring = true).assertDoesNotExist()

    @Test fun connectedDeviceTabShowsStatusOnly() {
        open(ready())
        device()
        ui.onNodeWithText("Connected to Camp board").assertExists()
        listOf("Device status", "Radio: unknown", "Battery: not reported", "Last heard: not yet").forEach {
            ui.onNodeWithText(it).assertExists()
        }
        ui.onNodeWithText("Settings").performScrollTo()
        ui.onNodeWithText("Disconnect").performScrollTo()
        listOf("Quick status", "Need help", "Share location", "Device settings", "Prepare setup choices",
            "Edit saved name or region", "Show group locations", "Last device result", "Step 3 of 5",
            "App settings").forEach(::absent)
    }

    @Test fun groupTabShowsWherePeopleAreAsAListNotCoordinates() {
        // Task 4 (D-221 Q-6b): the old coordinate list is gone; V1BoardGroupPanelUiTest covers the new list.
        open(ready())
        ui.onAllNodesWithText("Group", useUnmergedTree = true).onLastTab().performClick()
        ui.onNodeWithText("Groups").assertExists()
        ui.onNodeWithText("Show group locations").assertDoesNotExist()
    }

    @Test fun settingsHoldsThisDeviceAndThisApp() {
        open(ready())
        device()
        ui.onNodeWithText("Settings").performScrollTo().performClick()
        // Visual Batch 2 items 2.2 and 2.3: tabs This device | This phone; under This device, one card per chip.
        ui.onNodeWithText("This device").assertIsSelected()
        listOf("Your name" to "Your name", "People nearby" to "People nearby", "Radio region" to "Radio region",
            "Device clock" to "Device clock", "Erase device" to "Erase this device").forEach { (chip, card) ->
            ui.onAllNodesWithText(chip)[0].performScrollTo().performClick()
            ui.onAllNodesWithText(card).fetchSemanticsNodes().isNotEmpty().let { assertTrue(card, it) }
        }
        ui.onNodeWithText("Radio region").performScrollTo().performClick()
        ui.onNodeWithText("Saved: United States · 915 MHz (US915)").assertExists()
        // Every catalog region, with its plain name (D-220).
        V1RadioRegion.entries.forEach { ui.onNodeWithText(it.label).performScrollTo() }
        absent(org.robolectric.RuntimeEnvironment.getApplication().getString(R.string.ds_region_without_profile))
        ui.onNodeWithText(V1RadioRegion.EU868.label).performScrollTo().performClick()
        ui.onNodeWithText(org.robolectric.RuntimeEnvironment.getApplication().getString(R.string.ds_region_without_profile)).performScrollTo()
        ui.onNodeWithText("This phone").performClick()
        ui.onNodeWithText("Language").performScrollTo()
        ui.onNodeWithContentDescription("Back to device").performClick()
        ui.onNodeWithText("Device status").assertExists()
    }

    @Test fun settingsWithoutADeviceStillOffersTheAppPart() {
        open(p1BluetoothState(BleRuntimeState.Idle))
        device()
        ui.onNodeWithText("Settings").performScrollTo().performClick()
        ui.onNodeWithText("Connect your device to change its name, region and visibility.").assertExists()
        // D-349: the same tabs with no device.
        ui.onNodeWithText("This phone").performClick()
        ui.onNodeWithText("Language").performScrollTo()
        absent("Erase this device")
    }

    @Test fun firstRunOffersSettingsForTheLanguage() {
        open(TrailAppUiState.ChooseMode)
        ui.onNodeWithText("Settings").performScrollTo().performClick()
        ui.onNodeWithText("This phone").performClick()
        ui.onNodeWithText("Language").performScrollTo()
    }

    @Test fun eraseIsReviewedFromSettings() {
        open(ready())
        device()
        ui.onNodeWithText("Settings").performScrollTo().performClick()
        ui.onNodeWithText("Erase device").performScrollTo().performClick()
        ui.onNodeWithText("Review factory reset").performScrollTo().performClick()
        ui.onNodeWithText("Erase Camp board?").assertExists()
    }

    @Test fun theNameIsReadByItselfBeforeAnyStepShows() {
        val controller = open(ready(BleConfigurationState(available = true, editorSessionId = 1)))
        ui.waitForIdle()
        // I-605: no setup step before the device said it has no name.
        absent("Step 3 of 5 · Your name")
        ui.runOnIdle { assertEquals(listOf("readName"), controller.sent) }
    }

    @Test fun nameStepHasOneMainButton() {
        val controller = open(ready(BleConfigurationState(available = true, editorSessionId = 1, nameRevision = 0u)))
        ui.onNodeWithText("Step 3 of 5 · Your name").assertExists()
        ui.onNodeWithText("Save and continue").assertExists()
        absent("Check saved")
        absent("Set clock from phone")
        ui.runOnIdle { assertTrue(controller.sent.isEmpty()) }
    }

    @Test fun regionStepListsEveryRegion() {
        val controller = open(ready(BleConfigurationState(
            available = true, editorSessionId = 1, deviceName = "Camp", nameRevision = 1u,
            regionAvailable = true, regionRevision = 0u,
        )))
        ui.onNodeWithText("Step 4 of 5 · Your radio region").assertExists()
        V1RadioRegion.entries.forEach { ui.onNodeWithText(it.label).performScrollTo() }
        ui.onNodeWithText(V1RadioRegion.KR920.label).performScrollTo().performClick()
        ui.onNodeWithText("Save region").performScrollTo().assertIsEnabled().performClick()
        ui.runOnIdle { assertTrue(controller.sent.toString(), "writeRegion:10" in controller.sent) }
    }

    @Test fun lastStepReusesTheNameFromStepThree() {
        val controller = open(ready(BleConfigurationState(
            available = true, editorSessionId = 1, deviceName = "Camp", nameRevision = 1u,
            regionAvailable = true, regionSelectionId = 2, regionRevision = 1u,
            publicProfileAvailable = true, publicRevision = 0u,
        )))
        ui.onNodeWithText("Step 5 of 5 · Who can find you").assertExists()
        absent("Your name for people nearby")
        ui.onNodeWithText("Finish setup").performScrollTo().performClick()
        ui.runOnIdle { assertTrue(controller.sent.toString(), "saveName:Camp:true" in controller.sent) }
    }

    @Test fun problemReportGoesToTheSupportAddress() {
        open(p1BluetoothState(BleRuntimeState.Idle))
        device()
        ui.onNodeWithText("Help & support").performClick()
        listOf("Pairing your phone", "The top strip", "Lost or replaced phone", "Versions", "Report a problem").forEach {
            ui.onNodeWithText(it).performScrollTo()
        }
        listOf("Share operation log", "Save operation log", "Save text file", "Share / Email").forEach(::absent)
        ui.onNodeWithText("Send a problem report").performScrollTo().performClick()
        // The operation log is read off the main thread first; then the share sheet opens. The intent
        // itself (address, subject, both files) is checked in V1SupportShareFailureTest, which has the
        // host file-path fixture this Robolectric run needs on Windows.
        ui.waitUntil(5_000) {
            ui.onAllNodesWithText("The report goes to $V1_SUPPORT_EMAIL", substring = true).fetchSemanticsNodes().isNotEmpty() ||
                ui.onAllNodesWithText("The report could not be sent", substring = true).fetchSemanticsNodes().isNotEmpty()
        }
    }
}
