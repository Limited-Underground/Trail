package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.SemanticsNodeInteraction
import androidx.compose.ui.test.getBoundsInRoot
import androidx.compose.ui.test.getUnclippedBoundsInRoot
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasScrollAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isRoot
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextReplacement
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
    // The robolectric phone's Bluetooth starts off; these screens assume it is on (I-207 has its own test).
    @org.junit.Before fun phoneBluetoothOn() = setTestPhoneBluetoothOn()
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
        val earlier = System.currentTimeMillis() - 3_600_000L
        // Task 3: a conversation with a long message both ways and an unseen Need assistance (banner shown).
        val history = listOf(
            V1ConversationText("Leaving the hut now, see you at the second bridge before dark", "Delivered",
                incoming = false, id = 1, atMillis = earlier),
            V1ConversationText("Late 8, the river is higher than expected", "Received", incoming = true, id = 2,
                atMillis = earlier),
            V1ConversationText("Need assistance", "Received", incoming = true, id = 3, atMillis = earlier,
                quickStatus = io.github.nbjelanovic.otprotocol.CompanionQuickStatus.NEED_ASSISTANCE),
        )
        val controller = P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())).copy(
            textMessages = V1TextState(V1QuickStatusRecipient(), history = history),
            quickStatus = V1QuickStatusState(V1QuickStatusRecipient()),
        ))
        show(controller)
        tab("Messages")
        checkActions("Messages")
        if (press(V1_PAIRED_CONVERSATION_NAME)) {
            checkActions("Conversation")
            if (press("Edit")) {
                checkActions("Quick messages")
                pressBack("Back")
            }
            pressBack("Back to Messages")
        }
        tab("Group")
        checkActions("Group")
        tab("Device")
        checkActions("Device")
        if (press("Help & support")) checkActions("Help & support")
        if (pressBack("Back to device") && press("Settings")) {
            checkActions("Settings")
            // Visual Batch 2: the phone's part on its tab, the erase card on its chip.
            if (press("This phone")) checkActions("Settings › This phone")
            // The chip row scrolls sideways; its click action picks the chip wherever the row is scrolled.
            if (press("This device") && runCatching {
                    ui.onNodeWithText("Erase device").performSemanticsAction(SemanticsActions.OnClick); ui.waitForIdle()
                }.isSuccess && press("Review factory reset"))
                checkActions("Erase confirmation")
        }
        assertNoProblems()
    }

    @Test fun groupScreensKeepEveryActionReachable() {
        // Task 4: an administrator's group with a live invitation, a member's group, where people are,
        // the create form, Delete, and joining under the Preferred and Required location rules.
        val names = object : V1GroupNameStore {
            val saved = mapOf(1uL to ("Ridge crew on the long weekend trip" to true), 2uL to ("Valley friends" to false))
            override fun name(groupId: ULong) = saved[groupId]?.first
            override fun administrator(groupId: ULong) = saved[groupId]?.second
            override fun save(groupId: ULong, name: String, administrator: Boolean) = false
        }
        fun group(id: ULong, slot: Int) = V1BoardGroupSummary(slot, id, 2u, 1, listOf(
            V1BoardGroupMember("Admin", true), V1BoardGroupMember("Member 2", false),
            V1BoardGroupMember("Member 3", false),
        ), distrusted = false)
        val position = GroupLocationPosition.available(
            GroupPositionState.CURRENT, GroupLocationCoordinate.create(451_000_000, 190_000_000)!!, 120, null,
        )!!
        val snapshot = GroupLocationSnapshot.create(
            GroupLocationProvenance.DEVICE_AUTHORITATIVE_SNAPSHOT, 1, CompanionPositionSharingState.ACTIVE,
            GroupLocationPosition.unavailable(), listOf(GroupLocationPeer.create("Member 2", position)!!),
        )!!
        val state = V1BoardGroupState(
            supported = true, available = true, canCreate = true, groups = listOf(group(1uL, 0), group(2uL, 1)),
            invite = V1BoardGroupInvite(1uL, "Ridge crew on the long weekend trip",
                "MESHTRAIL-INVITE-1:" + "A".repeat(200), System.currentTimeMillis()),
        )
        ui.setContent {
            CompositionLocalProvider(
                LocalV1GroupNames provides names,
                LocalV1PhoneGps provides { active ->
                    V1PhoneGpsReading(if (active) V1PhoneGpsState.ALLOW else V1PhoneGpsState.OFF)
                },
            ) {
                MaterialTheme { V1BoardGroupPanel(state, connected = true, onAction = { false }, locations = snapshot) }
            }
        }
        ui.waitForIdle()
        checkActions("Group")
        // Visual Batch 2 (D-349): each group, Join and Create are pages of their own.
        if (press("Ridge crew on the long weekend trip")) {
            checkActions("Administrator's group, Members")
            // I-158 / D-231: the administrator ends the group for everyone.
            if (press(GROUP_END)) {
                checkActions(GROUP_END)
                press("Cancel")
            }
            if (press("Location")) checkActions("Administrator's group, Location")
            back()
        }
        if (press("Valley friends")) {
            checkActions("Member's group")
            back()
        }
        if (press("Create group")) {
            checkActions("Create a group")
            back()
        }
        if (press("Join group")) for (rule in 1..2) {
            ui.onNodeWithText("Invite code").performScrollTo().performTextReplacement(V1InviteCodeText.encode(invite(rule)))
            if (press("Review invitation")) {
                if (rule == 2) press("Agree to share")
                checkActions("Join, location rule $rule")
                press("Cancel")
            }
        }
        assertNoProblems()
    }

    @Test fun groupChatKeepsEveryActionReachable() {
        // Task 5: a group conversation with long texts both ways, delivery lines and a Need assistance.
        val names = object : V1GroupNameStore {
            override fun name(groupId: ULong) = "Ridge crew on the long weekend trip"
            override fun administrator(groupId: ULong) = false
            override fun save(groupId: ULong, name: String, administrator: Boolean) = false
        }
        val earlier = System.currentTimeMillis() - 3_600_000L
        val group = V1BoardGroupSummary(0, 5uL, 2u, 1, listOf(V1BoardGroupMember("Admin", true, "aa00000000000000"),
            V1BoardGroupMember("Member 2", false, "bb00000000000000")), distrusted = false)
        val chat = V1GroupChatState(available = true, messages = listOf(
            V1GroupChatMessage(1, 5uL, true, "aa00000000000000", "Leaving the hut now, see you at the bridge", earlier, 1u,
                missingBefore = 2),
            V1GroupChatMessage(2, 5uL, false, "", "Late 8, the river is higher than expected here", earlier, 2u,
                io.github.nbjelanovic.otprotocol.CompanionGroupDelivery(5uL, 2u, 1, 1, 0, 0)),
            V1GroupChatMessage(3, 5uL, true, "aa00000000000000", "Need assistance", earlier, 3u),
        ))
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) {
                MaterialTheme {
                    V1MessagesScreen("Device connected", {}, groupChat = chat,
                        groups = V1BoardGroupState(supported = true, available = true, groups = listOf(group)))
                }
            }
        }
        ui.waitForIdle()
        checkActions("Messages with a group")
        if (press("Ridge crew on the long weekend trip")) checkActions("Group conversation")
        assertNoProblems()
    }

    private fun invite(rule: Int): ByteArray = (
        "4f54475101010200" + "23".repeat(32) + "f102030405060708" + "00000001" + "86".repeat(32) +
            "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf" + "%02x01".format(rule) + "04" + "43726577" + "5c".repeat(64)
        ).chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    /** Scrolls to a button and presses it; records a problem when that is not possible. */
    /** The page's back arrow (D-349). */
    private fun back() {
        try {
            ui.onNodeWithContentDescription("Back to groups").performScrollTo().performClick()
            ui.waitForIdle()
        } catch (error: AssertionError) {
            problems += "Could not go back: ${error.message?.lineSequence()?.first()}"
        }
    }

    /** Visual Batch 2 item 2.10: a page's back arrow, by what it says. */
    private fun pressBack(label: String): Boolean = try {
        val node = ui.onNodeWithContentDescription(label)
        // On a page that scrolls, the arrow is on the heading line at the top.
        if (hasAnyAncestor(hasScrollAction()).matches(node.fetchSemanticsNode())) node.performScrollTo()
        node.performClick()
        ui.waitForIdle()
        true
    } catch (error: AssertionError) {
        problems += "Could not press '$label': ${error.message?.lineSequence()?.first()}"
        false
    }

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

    @Test fun addPersonKeepsEveryActionReachable() {
        // D-271 checkpoint 2: Add a person with long names and every mark, then the Ask sheet of a lookalike.
        fun heard(i: Int, name: String) = io.github.nbjelanovic.otprotocol.CompanionDirectResult.Heard(i, 0,
            byteArrayOf(1, 2, 3, 4), ByteArray(8) { (i + it).toByte() }, ByteArray(10) { (i * 3 + it + 1).toByte() }, name)
        val people = listOf(
            io.github.nbjelanovic.otprotocol.MeshTrailNearbyPerson(heard(0, "Ana Kovacevic-Petrov"),
                io.github.nbjelanovic.otprotocol.MeshTrailPersonMark.Known("Ana Kovacevic-Petrov"), false),
            io.github.nbjelanovic.otprotocol.MeshTrailNearbyPerson(heard(1, "Marko from the hut"),
                io.github.nbjelanovic.otprotocol.MeshTrailPersonMark.Known("Marko Horvat", renamed = true), false),
            io.github.nbjelanovic.otprotocol.MeshTrailNearbyPerson(heard(2, "Ana Kovacevic-Petrow"),
                io.github.nbjelanovic.otprotocol.MeshTrailPersonMark.Lookalike("Ana Kovacevic-Petrov"), false),
        )
        val state = V1DirectChatState(available = true, people = V1PeopleNearbyState(open = true, searching = false, people = people))
        ui.setContent { MaterialTheme { V1AddPersonScreen(state, connected = true, publicName = "Alexandra Lee",
            discoverable = true, onAction = { false }, onBack = {}, onStartByCode = {}) } }
        ui.waitForIdle()
        checkActions("Add a person")
        if (press("Ana Kovacevic-Petrow")) checkActions("Ask to chat (lookalike)")
        assertNoProblems()
    }

    @Test fun messagesChatButtonsKeepEveryActionReachable() {
        // Task 6 and D-271: Add a person, Start a chat, Enter code and the blocked devices on the Messages list.
        val blocked = V1DirectBlockedPeer(0, ByteArray(32) { (it + 1).toByte() })
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {},
            directChat = V1DirectChatState(available = true, blocked = listOf(blocked)), connected = true) } }
        ui.waitForIdle()
        checkActions("Messages with chats")
        assertNoProblems()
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
                // I-642: beside Need assistance and Edit a quick message can be longer than the room for it, and scrolls.
                val quick = androidx.compose.ui.test.hasAnyAncestor(androidx.compose.ui.test.hasTestTag(V1_QUICK_MESSAGES_TAG))
                    .matches(node.fetchSemanticsNode())
                val seen = node.getBoundsInRoot()
                if (!quick || seen.right - seen.left < 64.dp || seen.bottom - seen.top < 32.dp) checkWhole(label, node, rootBounds)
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
