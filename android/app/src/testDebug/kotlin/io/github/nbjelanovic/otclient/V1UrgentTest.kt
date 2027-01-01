package io.github.nbjelanovic.otclient

import android.app.Application
import androidx.compose.foundation.layout.Column
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.click
import androidx.compose.ui.test.junit4.StateRestorationTester
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performTouchInput
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-560: Need assistance goes out by holding or by two separate taps, never by one tap or a quick double tap. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w411dp-h891dp-port-xhdpi")
class V1UrgentTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val preferences = AppDisplayPreferences(app)
    private val sent = mutableListOf<String>()
    private var chat by mutableStateOf("Megan")
    private var open by mutableStateOf(true)
    private var on by mutableStateOf(true)
    private val owner = object : LifecycleOwner {
        override val lifecycle = LifecycleRegistry(this)
    }

    @Before fun fresh() {
        app.getSharedPreferences("v1-app-settings", 0).edit().clear().commit()
        V1Tips.open(app)
        V1UrgentChoice.open(app)
    }

    private fun show(way: V1UrgentWay, tips: Boolean = false, setting: Boolean = false) {
        preferences.setUrgentWay(way.key)
        ui.runOnUiThread { owner.lifecycle.currentState = Lifecycle.State.RESUMED }
        ui.setContent { Row(tips, setting) }
    }

    @androidx.compose.runtime.Composable
    private fun Row(tips: Boolean, setting: Boolean) = CompositionLocalProvider(LocalLifecycleOwner provides owner) { MaterialTheme { Column {
        if (setting) V1UrgentWaySetting()
        if (open) V1QuickRow(listOf("Need assistance", "I'm OK"), false, { on }, { sent += it }, {}, chat = chat,
            tips = if (tips) emptyList() else null)
    } } }

    private fun red() = ui.onNodeWithContentDescription("Send: Need assistance")
    private fun armed() = ui.onNodeWithContentDescription("Tap again to send.")
    private fun after(ms: Long) { ui.mainClock.advanceTimeBy(ms); ui.waitForIdle() }

    @Test fun holdingUntilRedSendsOnceAndOneTapOnlyExplains() {
        show(V1UrgentWay.HOLD)
        red().performClick()
        ui.onNodeWithText("Hold the red button to ask for assistance.").assertExists()
        red().hold(900)
        assertEquals(emptyList<String>(), sent)
        after(4_100)
        ui.onNodeWithText("Hold the red button to ask for assistance.").assertDoesNotExist()
        red().performTouchInput { down(center); advanceEventTime(500) }
        ui.onNodeWithText("Keep holding to send Need assistance").assertExists()
        red().performTouchInput { advanceEventTime(3_000); up() }
        ui.runOnIdle { assertEquals(listOf("Need assistance"), sent) }
        ui.onNodeWithText("Keep holding to send Need assistance").assertDoesNotExist()
        ui.onNodeWithText("Hold the red button to ask for assistance.").assertDoesNotExist()
    }

    @Test fun aHoldThatSlidesOffOrLosesItsChatSendsNothing() {
        show(V1UrgentWay.HOLD)
        red().performTouchInput { down(center); advanceEventTime(500); moveTo(center.copy(y = -300f)); advanceEventTime(2_000); up() }
        assertEquals(emptyList<String>(), sent)
        listOf({ chat = "Owen" }, { on = false }, { owner.lifecycle.currentState = Lifecycle.State.STARTED }, { open = false }).forEach { change ->
            red().performTouchInput { down(center); advanceEventTime(500) }
            ui.runOnIdle(change)
            after(2_000)
            assertEquals(emptyList<String>(), sent)
            ui.onNodeWithContentDescription("Send: I'm OK").let { if (open) it.performTouchInput { cancel() } }
            ui.runOnIdle { on = true; owner.lifecycle.currentState = Lifecycle.State.RESUMED }
        }
    }

    @Test fun twoSeparateTapsSendAndAQuickDoubleTapDoesNot() {
        show(V1UrgentWay.TWICE)
        red().performTouchInput { click(); advanceEventTime(200); click() }
        ui.onNodeWithText("Tap again to send").assertExists()
        assertEquals(emptyList<String>(), sent)
        // The quick second one doesn't count, and the next one does.
        after(600)
        armed().performTouchInput { click() }
        ui.runOnIdle { assertEquals(listOf("Need assistance"), sent) }
        ui.onNodeWithText("Tap again to send").assertDoesNotExist()
        red().performTouchInput { click() }
        assertEquals(1, sent.size)
    }

    @Test fun afterThreeSecondsTheFirstTapIsForgotten() {
        show(V1UrgentWay.TWICE)
        red().performTouchInput { click() }
        after(2_800)
        armed().assertExists()
        after(400)
        armed().assertDoesNotExist()
        ui.onNodeWithContentDescription("Not sent. Send: Need assistance").performTouchInput { click() }
        armed().assertExists()
        assertEquals(emptyList<String>(), sent)
        after(3_200)
        after(4_100)
        red().assertExists()
    }

    @Test fun aFirstTapDoesNotOutliveItsChatTheAppOrTheSetting() {
        show(V1UrgentWay.TWICE)
        val changes = listOf(
            { chat = "Owen" },
            { owner.lifecycle.currentState = Lifecycle.State.STARTED; owner.lifecycle.currentState = Lifecycle.State.RESUMED },
            { V1UrgentChoice.choose(V1UrgentWay.HOLD); Unit },
        )
        changes.forEach { change ->
            red().performTouchInput { click() }
            armed().assertExists()
            ui.runOnIdle(change)
            armed().assertDoesNotExist()
            after(600)
            red().performTouchInput { click() }
            assertEquals(emptyList<String>(), sent)
            ui.runOnIdle { chat = "Ana"; V1UrgentChoice.choose(V1UrgentWay.TWICE) }
        }
        red().performTouchInput { click() }
        ui.runOnIdle { open = false }
        ui.waitForIdle()
        ui.runOnIdle { open = true }
        red().performTouchInput { click() }
        armed().assertExists()
        assertEquals(emptyList<String>(), sent)
    }

    @Test fun aRotationForgetsTheFirstTap() {
        preferences.setUrgentWay("twice")
        owner.let { ui.runOnUiThread { it.lifecycle.currentState = Lifecycle.State.RESUMED } }
        val restoring = StateRestorationTester(ui)
        restoring.setContent { Row(tips = false, setting = false) }
        red().performTouchInput { click() }
        armed().assertExists()
        restoring.emulateSavedInstanceStateRestore()
        armed().assertDoesNotExist()
        after(600)
        red().performTouchInput { click() }
        assertEquals(emptyList<String>(), sent)
    }

    @Test fun aScreenReaderHoldsWithItsOwnLongPressAndTapsTwice() {
        show(V1UrgentWay.HOLD)
        red().performSemanticsAction(SemanticsActions.OnClick)
        ui.onNodeWithText("Hold the red button to ask for assistance.").assertExists()
        assertEquals(emptyList<String>(), sent)
        red().performSemanticsAction(SemanticsActions.OnLongClick)
        ui.runOnIdle { assertEquals(listOf("Need assistance"), sent) }
        ui.runOnIdle { V1UrgentChoice.choose(V1UrgentWay.TWICE) }
        red().performSemanticsAction(SemanticsActions.OnClick)
        armed().assertExists()
        assertEquals(1, sent.size)
    }

    @Test fun theRulesForTwoTapsAndForAHold() {
        val press = V1UrgentPress(V1UrgentWay.TWICE)
        fun tap(from: Long, to: Long = from + 50, inside: Boolean = true) = press.end(from, to, inside, V1UrgentPress.LIMIT_MS)
        assertFalse(tap(1_000))
        assertFalse("too soon", tap(1_549))
        assertFalse("slid off", tap(1_600, inside = false))
        assertTrue(tap(1_550))
        assertFalse("starts again", tap(1_700))
        assertFalse("too late", tap(4_750))
        assertTrue("and that one is a first tap", tap(5_400))
        // A hold never sends from its end; only a full one does.
        val hold = V1UrgentPress(V1UrgentWay.HOLD)
        hold.begin()
        assertFalse(hold.end(0, 5_000, true, 3_000))
        assertTrue(hold.early)
    }

    @Test fun holdIsTheDefaultAndTheChoiceIsKept() {
        assertEquals(V1UrgentWay.HOLD, V1UrgentWay.stored(null))
        assertEquals(V1UrgentWay.HOLD, V1UrgentWay.stored("something else"))
        show(V1UrgentWay.HOLD, setting = true)
        ui.onNodeWithText("For Need assistance.").assertExists()
        ui.onNodeWithText("Hold the button until it's red").assertIsSelected()
        ui.onNodeWithText("Tap, then tap again").performClick()
        ui.onNodeWithText("Tap, then tap again").assertIsSelected()
        assertEquals("twice", preferences.urgentWay())
        red().performTouchInput { click() }
        armed().assertExists()
    }

    @Test fun theHintFitsTheChosenWayAndGoesOnceItWasUsed() {
        show(V1UrgentWay.TWICE, tips = true)
        ui.onNodeWithText("Tap the red button twice to ask for assistance.").assertExists()
        red().performTouchInput { click() }
        // It stays where it is, so the button doesn't move between the taps.
        ui.onNodeWithText("Tap the red button twice to ask for assistance.").assertExists()
        after(600)
        armed().performTouchInput { click() }
        ui.onNodeWithText("Tap the red button twice to ask for assistance.").assertDoesNotExist()
        ui.onNodeWithText("Tap Edit to make your own buttons.").assertExists()
        ui.runOnIdle { V1UrgentChoice.choose(V1UrgentWay.HOLD) }
        ui.onNodeWithText("Hold the red button to ask for assistance.").assertExists()
        ui.onNodeWithText("Got it").performClick()
        ui.onNodeWithText("Hold the red button to ask for assistance.").assertDoesNotExist()
        assertEquals(setOf("hold", "twice"), preferences.tipsDone())
    }
}
