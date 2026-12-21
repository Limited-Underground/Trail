package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.assertIsNotSelected
import androidx.compose.ui.test.isHeading
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.hasScrollAction
import androidx.compose.ui.test.getUnclippedBoundsInRoot
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.text.TextLayoutResult
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.robolectric.RuntimeEnvironment
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Visual Batch 2 (D-349): the shared page header with its back arrow, and the underlined page tabs. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w390dp-h844dp")
// Real text widths: the tabs choose between equal and scrolling by measuring their labels.
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class V1PageHeaderTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()

    @Test fun theArrowSaysWhereItGoesAndGoesBack() {
        var backs = 0
        ui.setContent { TrailTheme { V1PageHeader("Settings", "Back to device", onBack = { backs++ }) } }
        ui.onNode(hasText("Settings") and isHeading()).assertExists()
        ui.onNodeWithContentDescription("Back to device").performClick()
        ui.runOnIdle { assertEquals(1, backs) }
    }

    @Test fun theTabsSelectOneAtATime() {
        var selected by mutableIntStateOf(0)
        ui.setContent {
            TrailTheme { Column { V1PageTabs(selected, listOf("This device", "This phone"), { selected = it }) } }
        }
        ui.onNodeWithText("This device").assertIsSelected()
        ui.onNodeWithText("This phone").assertIsNotSelected().performClick()
        ui.runOnIdle { assertEquals(1, selected) }
        ui.onNodeWithText("This phone").assertIsSelected()
    }

    /** The label's text is laid out whole: one line, nothing cut off or ellipsized. */
    private fun assertWhole(label: String) {
        val layouts = mutableListOf<TextLayoutResult>()
        ui.onNodeWithText(label, useUnmergedTree = true).fetchSemanticsNode()
            .config[SemanticsActions.GetTextLayoutResult].action!!(layouts)
        val layout = layouts.single()
        assertTrue("$label is cut off", layout.getLineRight(0) - layout.getLineLeft(0) <= layout.size.width + 1f &&
            !layout.isLineEllipsized(0) && layout.getLineEnd(0, visibleEnd = true) == label.length)
    }

    @Test @Config(qualifiers = "w360dp-h640dp")
    fun labelsThatFitShareTheRowEqually() {
        ui.setContent { TrailTheme { Column { V1PageTabs(0, listOf("This device", "This phone"), {}) } } }
        val widths = listOf("This device", "This phone").map {
            assertWhole(it)
            ui.onNodeWithText(it).getUnclippedBoundsInRoot().let { b -> b.right - b.left }
        }
        assertEquals(180f, widths[0].value, 1f)
        assertEquals(widths[0].value, widths[1].value, 1f)
        ui.onNode(hasScrollAction()).assertDoesNotExist()
    }

    @Test @Config(qualifiers = "w320dp-h568dp")
    fun labelsThatDoNotFitWrapIntoEqualRowsAndStayWhole() {
        RuntimeEnvironment.setFontScale(2f)
        val labels = listOf("Details", "Location", "Contact", "Chat")
        var selected by mutableIntStateOf(0)
        ui.setContent { TrailTheme { Column { V1PageTabs(selected, labels, { selected = it }) } } }
        labels.forEach { assertWhole(it) }
        // Two rows of two, each tab half the width; nothing scrolls.
        val bounds = labels.map { ui.onNodeWithText(it).getUnclippedBoundsInRoot() }
        bounds.forEach { assertEquals(160f, (it.right - it.left).value, 1f) }
        assertEquals(bounds[0].top, bounds[1].top)
        assertTrue(bounds[2].top >= bounds[0].bottom)
        ui.onNode(hasScrollAction()).assertDoesNotExist()
        ui.onNodeWithText("Chat").performClick()
        ui.runOnIdle { assertEquals(3, selected) }
        ui.onNodeWithText("Chat").assertIsSelected()
        ui.onNodeWithText("Details").assertIsNotSelected()
    }

    @Test fun rowsStayEqual() {
        assertEquals(4, v1TabsPerRow(4) { true })
        assertEquals(2, v1TabsPerRow(4) { it <= 3 })
        assertEquals(1, v1TabsPerRow(4) { false })
        assertEquals(1, v1TabsPerRow(2) { it == 1 })
    }
}
