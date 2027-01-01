package io.github.nbjelanovic.otclient

import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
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
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.isRoot
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.unit.DpRect
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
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
 * I-337, I-336 (CHOSEN.md section 8, D-219): the chat's title bar, Chat options with its confirmations, Contacts and
 * the contact pages at 360 and 320 dp, 100 % and 200 % text, in Dark and Light. Every control and every text can be
 * scrolled into view and is then shown whole: inside the window, not clipped, its words not cut off. Host Compose
 * geometry, as in [V1ScreenSizeMatrixTest]; not a screenshot or phone check.
 */
@RunWith(ParameterizedRobolectricTestRunner::class)
@Config(sdk = [35])
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@LooperMode(LooperMode.Mode.PAUSED)
class V1ChatOptionsLayoutTest(private val window: String, private val fontScale: Float, private val look: MeshTrailLook) {
    private val ui = createComposeRule()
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
        @ParameterizedRobolectricTestRunner.Parameters(name = "{0} font {1} {2}")
        fun sizes(): List<Array<Any>> = listOf("w360dp-h640dp-port", "w320dp-h568dp-port").flatMap { window ->
            listOf(1.0f, 2.0f).flatMap { font -> MeshTrailLook.entries.map { arrayOf<Any>(window, font, it) } }
        }
    }

    private fun key(seed: Int) = ByteArray(32) { (seed + it).toByte() }
    // Long names: the longest a person is likely to give their device.
    private val longName = "Alexandra Kovacevic-Petrovic"
    private val contacts = listOf(
        MeshTrailContact(key(10), longName, 1_000L, MeshTrailContactSource.CODE),
        MeshTrailContact(key(20), "Jovana from the mountain hut", 1_000L, MeshTrailContactSource.NEARBY),
        MeshTrailContact(key(30), "Luka", 1_000L, MeshTrailContactSource.QR),
    )
    private val chat = V1DirectChatEntry(
        V1DirectConversation(0, CompanionDirectState.READY, 3uL, CompanionDirectBinding(key(10), ByteArray(32) { (0x41 + it).toByte() })),
        listOf(V1DirectMessage(1u, false, "Leaving the hut now, see you at the second bridge before dark", null, 1_000L)),
        peerLocation = V1DirectPeerLocation(451_000, 190_000, 200, 1_000L, 3uL))
    private val state = V1DirectChatState(available = true, chats = listOf(chat),
        blocked = listOf(V1DirectBlockedPeer(0, key(30)), V1DirectBlockedPeer(1, key(90))))

    @Composable
    private fun Shown(openChat: Boolean) {
        val prefs = MemoryV1ContactPrefs()
        CompositionLocalProvider(
            LocalV1ContactBook provides MemoryV1ContactBook(contacts),
            LocalV1ContactPrefs provides prefs,
            LocalV1PhoneGps provides { _ -> V1PhoneGpsReading(V1PhoneGpsState.ALLOW) },
        ) {
            TrailTheme(look) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, directChat = state, onDirectAction = { true },
                    connected = true, openRequest = if (openChat) 1 else 0, openTarget = chat.key.key)
            }
        }
    }

    @Test fun chatAndChatOptionsKeepEverythingWhole() {
        ui.setContent { Shown(openChat = true) }
        ui.waitForIdle()
        // The messages are the chat's own (D-219 matrix); here every control, the title bar's name and options included.
        checkScreen("Chat", texts = false)
        pressDescription(V1ChatOptionsText.OPTIONS)
        checkScreen("Chat options")
        // Visual Batch 2 item 2.5 (D-349): each tab, whole; End chat and Block under every one. Contact last.
        listOf("Location", "Chat", "Details", "Contact").forEach { if (press(it)) checkScreen("Chat options, $it tab") }
        if (press(V1ChatOptionsText.SET_NICKNAME)) checkScreen("Nickname")
        if (press(V1ChatOptionsText.CANCEL)) Unit
        if (press(V1ChatOptionsText.END)) {
            checkScreen("End chat confirmation", dialog = true)
            pressInDialog(V1ChatOptionsText.KEEP)
        }
        if (press(V1ChatOptionsText.BLOCK)) {
            checkScreen("Block confirmation", dialog = true)
            pressInDialog(V1ChatOptionsText.CANCEL)
        }
        assertNoProblems()
    }

    @Test fun contactsAndContactPagesKeepEverythingWhole() {
        ui.setContent { Shown(openChat = false) }
        ui.waitForIdle()
        checkScreen("Messages")
        pressDescription(V1ContactsText.TITLE)
        checkScreen("Contacts")
        if (press("Jovana from the mountain hut")) {
            checkScreen("Contact, no chat")
            if (press(V1ChatOptionsText.REMOVE)) {
                checkScreen("Remove confirmation", dialog = true)
                pressInDialog(V1ChatOptionsText.CANCEL)
            }
            pressDescription("Back")
        }
        if (press("Luka")) {
            checkScreen("Contact, blocked")
            pressDescription("Back")
        }
        assertNoProblems()
    }

    private fun press(text: String): Boolean = try {
        val node = ui.onNode(hasText(text) and !hasAnyAncestor(isDialog()))
        if (hasAnyAncestor(hasScrollAction()).matches(node.fetchSemanticsNode())) node.performScrollTo()
        node.performClick()
        ui.waitForIdle()
        true
    } catch (error: AssertionError) {
        problems += "Could not press '$text': ${error.message?.lineSequence()?.first()}"
        false
    }

    private fun pressDescription(description: String) {
        val node = ui.onNodeWithContentDescription(description)
        if (hasAnyAncestor(hasScrollAction()).matches(node.fetchSemanticsNode())) node.performScrollTo()
        node.performClick()
        ui.waitForIdle()
    }

    private fun pressInDialog(text: String) {
        ui.onNode(hasText(text) and hasAnyAncestor(isDialog())).performClick()
        ui.waitForIdle()
    }

    private fun assertNoProblems() {
        assertTrue("At $window, font ${fontScale}x, $look:\n" + problems.joinToString("\n"), problems.isEmpty())
    }

    /** Every control and every text of the screen (or of the open dialog) is reachable and shown whole. */
    private fun checkScreen(screen: String, dialog: Boolean = false, texts: Boolean = true) {
        val inDialog = hasAnyAncestor(isDialog())
        val scope = if (dialog) inDialog else !inDialog
        val kinds = if (texts) hasClickAction() or SemanticsMatcher.keyIsDefined(SemanticsProperties.Text) else hasClickAction()
        val shown = kinds and scope
        val count = ui.onAllNodes(shown, useUnmergedTree = true).fetchSemanticsNodes().size
        if (count == 0) problems += "$screen: nothing found"
        val rootBounds = ui.onAllNodes(isRoot())[0].getBoundsInRoot()
        for (index in 0 until count) {
            val node = ui.onAllNodes(shown, useUnmergedTree = true)[index]
            val label = "$screen: '${labelOf(node.fetchSemanticsNode())}'"
            try {
                if (hasAnyAncestor(hasScrollAction()).matches(node.fetchSemanticsNode())) node.performScrollTo()
                ui.waitForIdle()
                // I-642: beside Need assistance and Edit a quick message can be longer than the room for it, and scrolls.
                val quick = hasAnyAncestor(androidx.compose.ui.test.hasTestTag(V1_QUICK_MESSAGES_TAG)).matches(node.fetchSemanticsNode())
                val seen = node.getBoundsInRoot()
                if (!quick || seen.right - seen.left < 24.dp || seen.bottom - seen.top < 16.dp) checkWhole(label, node, rootBounds)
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
        // A text taller than its scrolling view (a long confirmation at 200 % on 320 dp) is read by scrolling it;
        // it must still fit across.
        val scrollsDown = !hasClickAction().matches(node.fetchSemanticsNode()) &&
            hasAnyAncestor(hasScrollAction()).matches(node.fetchSemanticsNode()) &&
            whole.bottom - whole.top > shown.bottom - shown.top + slack
        if (whole.left < shown.left - slack || whole.right > shown.right + slack ||
            (!scrollsDown && (whole.top < shown.top - slack || whole.bottom > shown.bottom + slack))
        ) problems += "$label is cut off by its container: shown $shown of $whole"
        if (whole.left < root.left - slack || whole.top < root.top - slack ||
            whole.right > root.right + slack || whole.bottom > root.bottom + slack
        ) problems += "$label runs outside the window: $whole in $root"
        textLayouts(node.fetchSemanticsNode()).forEach { (text, layout) ->
            val last = layout.lineCount - 1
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
