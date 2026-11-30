package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.SemanticsNodeInteraction
import androidx.compose.ui.test.getBoundsInRoot
import androidx.compose.ui.test.getUnclippedBoundsInRoot
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasScrollAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isRoot
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.unit.DpRect
import androidx.compose.ui.unit.dp
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.rules.TestRule
import org.junit.runner.RunWith
import org.junit.runners.model.Statement
import org.robolectric.ParameterizedRobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import org.robolectric.annotation.LooperMode

/**
 * D-219 / G3: on the agreed window sizes and font scales, every button and control on the main
 * screens can be scrolled into view and is then shown whole: inside the window, not clipped by its
 * container, and with its label not cut off. Host Compose geometry, not a screenshot or phone check.
 */
@RunWith(ParameterizedRobolectricTestRunner::class)
@Config(sdk = [35])
// Real text measurement; the default legacy graphics mode does not measure text width.
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@LooperMode(LooperMode.Mode.PAUSED)
class V1ScreenSizeMatrixTest(private val window: String, private val fontScale: Float) {
    private val ui = createComposeRule()
    // Window size and font scale are set before the host activity starts, as on a phone.
    private val device = TestRule { base, _ ->
        object : Statement() {
            override fun evaluate() {
                RuntimeEnvironment.setQualifiers(window)
                RuntimeEnvironment.setFontScale(fontScale)
                base.evaluate()
            }
        }
    }
    @get:Rule val host: RuleChain = RuleChain.outerRule(device).around(withRobolectricComposeHost(ui))
    private val problems = mutableListOf<String>()

    companion object {
        @JvmStatic
        @ParameterizedRobolectricTestRunner.Parameters(name = "{0} font {1}")
        fun sizes(): List<Array<Any>> = listOf(
            arrayOf("w320dp-h568dp-port", 1.0f),
            arrayOf("w320dp-h568dp-port", 2.0f),
            arrayOf("w360dp-h640dp-port", 1.0f),
            arrayOf("w360dp-h640dp-port", 1.3f),
            arrayOf("w360dp-h640dp-port", 2.0f),
            arrayOf("w640dp-h360dp-land", 1.0f),
            arrayOf("w640dp-h360dp-land", 2.0f),
        )
    }

    @Test fun connectedScreensKeepEveryActionReachable() {
        val controller = P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())))
        show(controller)
        tab("Messages")
        checkActions("Messages")
        tab("Group")
        checkActions("Group")
        tab("Device")
        checkActions("Device")
        if (press("Help & support")) checkActions("Help & support")
        if (press("Back to Device") && press("Device settings")) {
            checkActions("Device settings")
            if (press("Review factory reset")) checkActions("Erase confirmation")
        }
        assertNoProblems()
    }

    /** Scrolls to a button and presses it; records a problem when that is not possible. */
    private fun press(text: String): Boolean = try {
        val node = ui.onNodeWithText(text)
        if (hasAnyAncestor(hasScrollAction()).matches(node.fetchSemanticsNode())) node.performScrollTo()
        node.performClick()
        ui.waitForIdle()
        true
    } catch (error: AssertionError) {
        problems += "Could not press '$text': ${error.message?.lineSequence()?.first()}"
        false
    }

    @Test fun setupStartKeepsEveryActionReachable() {
        show(P1UiController(TrailAppUiState.ChooseMode))
        tab("Device")
        checkActions("Setup start")
        assertNoProblems()
    }

    private fun show(controller: P1UiController) {
        ui.setContent { MaterialTheme { TrailApp(controller) } }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
    }

    private fun tab(label: String) {
        ui.onNode(hasText(label) and SemanticsMatcher.expectValue(SemanticsProperties.Role, Role.Tab))
            .performClick()
        ui.waitForIdle()
    }

    private fun assertNoProblems() {
        assertTrue("At $window, font ${fontScale}x:\n" + problems.joinToString("\n"), problems.isEmpty())
    }

    /** Checks every clickable node of the screen now shown. */
    private fun checkActions(screen: String) {
        val clickable = hasClickAction()
        val count = ui.onAllNodes(clickable, useUnmergedTree = true).fetchSemanticsNodes().size
        if (count == 0) problems += "$screen: no actions found"
        val rootBounds = ui.onAllNodes(isRoot())[0].getBoundsInRoot()
        for (index in 0 until count) {
            val node = ui.onAllNodes(clickable, useUnmergedTree = true)[index]
            val label = "$screen: '${labelOf(node.fetchSemanticsNode())}'"
            try {
                if (hasAnyAncestor(hasScrollAction()).matches(node.fetchSemanticsNode())) node.performScrollTo()
                ui.waitForIdle()
                checkWhole(label, node, rootBounds)
            } catch (error: AssertionError) {
                problems += "$label: ${error.message?.lineSequence()?.first()}"
            }
        }
    }

    private fun checkWhole(label: String, node: SemanticsNodeInteraction, root: DpRect) {
        val shown = node.getBoundsInRoot()
        val whole = node.getUnclippedBoundsInRoot()
        val slack = 1.dp
        if (whole.right - whole.left <= 0.dp || whole.bottom - whole.top <= 0.dp) {
            problems += "$label has no size"
            return
        }
        if (whole.left < shown.left - slack || whole.top < shown.top - slack ||
            whole.right > shown.right + slack || whole.bottom > shown.bottom + slack
        ) problems += "$label is cut off by its container: shown $shown of $whole"
        if (whole.left < root.left - slack || whole.top < root.top - slack ||
            whole.right > root.right + slack || whole.bottom > root.bottom + slack
        ) problems += "$label runs outside the window: $whole in $root"
        textLayouts(node.fetchSemanticsNode()).forEach { (text, layout) ->
            val last = layout.lineCount - 1
            // Whole pixels, as in AppLanguageLayoutTest: the text width is a float, the box is rounded.
            val width = (0..last).maxOf { layout.getLineRight(it) - layout.getLineLeft(it) }
            if (width > layout.size.width + 1f || layout.didOverflowHeight || layout.isLineEllipsized(last) ||
                layout.getLineEnd(last, visibleEnd = true) < text.length
            ) problems += "$label text '$text' is cut off"
        }
    }

    private fun textLayouts(node: SemanticsNode): List<Pair<String, TextLayoutResult>> {
        val own = node.config.getOrNull(SemanticsActions.GetTextLayoutResult)?.action?.let { action ->
            val layouts = mutableListOf<TextLayoutResult>()
            action(layouts)
            layouts.map { it.layoutInput.text.text to it }
        }.orEmpty()
        return own + node.children.flatMap(::textLayouts)
    }

    private fun labelOf(node: SemanticsNode): String {
        val own = node.config.getOrNull(SemanticsProperties.Text)?.joinToString(" ") { it.text }
            ?: node.config.getOrNull(SemanticsProperties.EditableText)?.text?.takeIf { it.isNotEmpty() }
            ?: node.config.getOrNull(SemanticsProperties.ContentDescription)?.joinToString(" ")
        return own ?: node.children.map(::labelOf).filter { it.isNotEmpty() }.joinToString(" ")
    }
}
