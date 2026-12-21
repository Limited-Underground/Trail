package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Column
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.StateRestorationTester
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextInput
import io.github.nbjelanovic.otprotocol.CompanionActionRequest
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/**
 * D-219 / G2: what the person typed, and the step they were on, survive turning the phone.
 * Values in Android's saved state are checked with Google's StateRestorationTester. The one-time
 * codes, kept in memory only, are checked with a real Activity rebuild after a configuration change.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
@LooperMode(LooperMode.Mode.PAUSED)
class V1RotationRetentionTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()
    // The robolectric phone's Bluetooth starts off; these screens assume it is on (I-207 has its own test).
    @org.junit.Before fun phoneBluetoothOn() = setTestPhoneBluetoothOn()
    private val host = P1UiController(p1BluetoothState(BleRuntimeState.Ready(
        p1Session().copy(boardPairing = BoardPairingState.Available),
    )))
    private var pairingRequests = 0
    private val controller = object : TrailUiController by host {
        override fun submitBluetoothAction(request: CompanionActionRequest): Boolean {
            pairingRequests++
            return true
        }
    }
    private val app: @Composable () -> Unit = { TrailApp(controller) }

    /** Content set the way the app sets it, so it sits at the same place before and after a rebuild. */
    private fun showInActivity(content: @Composable () -> Unit) {
        ui.activityRule.scenario.onActivity { activity -> activity.setContent { MaterialTheme { content() } } }
        settle()
    }

    /** A real rotation: the configuration changes and Android rebuilds the Activity. */
    private fun rotate(content: @Composable () -> Unit) {
        RuntimeEnvironment.setQualifiers("w800dp-h360dp-land")
        ui.activityRule.scenario.recreate()
        showInActivity(content)
    }

    private fun restorable(content: @Composable () -> Unit): StateRestorationTester =
        StateRestorationTester(ui).also { tester ->
            tester.setContent { MaterialTheme { content() } }
            settle()
        }

    private fun settle() {
        ui.mainClock.advanceTimeBy(2_000)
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

    @Test fun messageBeingWrittenSurvivesRotation() {
        // Task 3: the message is written inside the conversation with the paired device.
        val paired = P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session()))
            .copy(textMessages = V1TextState(V1QuickStatusRecipient())))
        val restoration = restorable { TrailApp(paired) }
        tab("Messages")
        press(V1_PAIRED_CONVERSATION_NAME)
        ui.onNodeWithText("Message").performTextInput("Meet at the hut")
        restoration.emulateSavedInstanceStateRestore()
        settle()
        ui.onNodeWithText("Meet at the hut").assertIsDisplayed()
    }

    @Test fun settingsStayOpenAfterRotation() {
        val restoration = restorable(app)
        tab("Device")
        press("Settings")
        press("Erase device")  // Visual Batch 2 item 2.3: the chip is kept through a rotation too
        ui.onNodeWithText("Review factory reset").assertExists()
        restoration.emulateSavedInstanceStateRestore()
        settle()
        ui.onNodeWithText("Review factory reset").performScrollTo().assertIsDisplayed()
        ui.onNodeWithContentDescription("Back to device").assertIsDisplayed()
    }

    @Test fun pairingCodeBeingTypedSurvivesRotation() {
        showInActivity(app)
        tab("Device")
        press("Join pairing")
        ui.onNodeWithText("6-digit pairing code").performScrollTo().performTextInput("123456")
        rotate(app)
        ui.onNodeWithText("123456").performScrollTo().assertIsDisplayed()
        ui.onNodeWithText("Send to my device").performScrollTo().assertIsDisplayed()
        ui.runOnIdle { assertEquals(0, pairingRequests) }
    }

    @Test fun startedPairingKeepsItsCodeAfterRotation() {
        showInActivity(app)
        tab("Device")
        press("Start pairing")
        val code = shownPairingCode()
        rotate(app)
        ui.onNodeWithText(code).performScrollTo().assertIsDisplayed()
        ui.onNodeWithText("Send to my device").performScrollTo().assertIsDisplayed()
        ui.runOnIdle { assertEquals(0, pairingRequests) }
    }

    @Test fun inviteCodeBeingTypedSurvivesRotation() {
        val join: @Composable () -> Unit = { Column { V1BoardGroupJoin(canChange = true) {} } }
        showInActivity(join)
        ui.onNodeWithText("Invite code").performTextInput("not-yet-checked-invite")
        rotate(join)
        ui.onNodeWithText("not-yet-checked-invite").assertIsDisplayed()
    }

    // The one-time codes are kept in memory for a rotation only, never in the saved-state
    // bundle that Android may keep after the app process has gone.
    @Test fun oneTimeCodesAreNotInTheSavedStateBundle() {
        val restoration = restorable {
            Column {
                V1BoardPairingPanel(BoardPairingState.Available) { true }
                V1BoardGroupJoin(canChange = true) {}
            }
        }
        ui.onNodeWithText("Join pairing").performClick()
        ui.onNodeWithText("6-digit pairing code").performTextInput("123456")
        ui.onNodeWithText("Invite code").performTextInput("not-yet-checked-invite")
        restoration.emulateSavedInstanceStateRestore()
        settle()
        ui.onNodeWithText("123456").assertDoesNotExist()
        ui.onNodeWithText("not-yet-checked-invite").assertDoesNotExist()
        ui.onNodeWithText("Join pairing").assertExists()
    }

    @Test fun leavingTheDeviceTabForgetsAPairingCodeAsBefore() {
        showInActivity(app)
        tab("Device")
        press("Join pairing")
        ui.onNodeWithText("6-digit pairing code").performScrollTo().performTextInput("123456")
        tab("Messages")
        tab("Device")
        ui.onNodeWithText("123456").assertDoesNotExist()
        ui.onNodeWithText("Join pairing").performScrollTo().assertIsDisplayed()
    }

    private fun shownPairingCode(): String {
        val sixDigits = SemanticsMatcher("six-digit starter code") { node ->
            node.config.getOrNull(SemanticsProperties.Text)?.any { it.text.matches(Regex("[0-9]{6}")) } == true
        }
        return ui.onNode(sixDigits).fetchSemanticsNode().config[SemanticsProperties.Text].single().text
    }
}
