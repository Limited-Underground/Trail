package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionFeature
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** Start a chat / Enter code: the end of an invitation and its notices. Host Compose only; no phone or device. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1DirectStartScreenTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val peer = ByteArray(32) { (1 + it).toByte() }
    private val started = CompanionDirectBinding(peer, ByteArray(32) { (0x41 + it).toByte() })
    private val again = CompanionDirectBinding(peer, ByteArray(32) { (0x70 + it).toByte() })
    private fun chat(binding: CompanionDirectBinding, state: CompanionDirectState) =
        V1DirectChatEntry(V1DirectConversation(0, state, if (state == CompanionDirectState.READY) 3uL else 0uL, binding), emptyList())

    private var state by mutableStateOf(V1DirectChatState(available = true))
    private val actions = mutableListOf<V1DirectAction>()
    private val opened = mutableListOf<V1DirectChatEntry>()
    private var toMessages = 0

    private var compatibility by mutableStateOf<V1DeviceCompatibility?>(null)

    private fun render() = compose.setContent {
        MaterialTheme {
            CompositionLocalProvider(LocalV1DeviceCompatibility provides compatibility) {
                V1DirectStartScreen(state, enterCode = false, connected = true, onAction = { actions += it; true },
                    onBack = {}, onOpenChats = { toMessages++ }, onOpenChat = { opened += it })
            }
        }
    }

    @Test fun aStartedChatOpensItselfOnceTheDeviceListsIt() {
        // I-326, 2026-12-11 bench: both phones stopped on "Chat started / Done" with Go to Messages.
        state = V1DirectChatState(available = true, invite = V1DirectInvite.Ended(V1DirectOutcome.CONNECTED, started))
        render()
        compose.onNodeWithText("Go to Messages").assertIsDisplayed()
        assertTrue(opened.isEmpty())

        // The device lists it while it still sets up its secure connection: it opens now.
        val listed = chat(started, CompanionDirectState.ACCEPTED)
        state = state.copy(chats = listOf(listed))
        compose.waitForIdle()
        assertEquals(listOf(listed.key.key), opened.map { it.key.key })
        assertTrue(V1DirectAction.DismissOutcome in actions)
        assertEquals(0, toMessages)
    }

    @Test fun aChatStillEndingSaysSoAndOpensTheOneThere() {
        // I-325: not "The other device changed".
        val existing = chat(started, CompanionDirectState.ENDING)
        state = V1DirectChatState(available = true, invite = V1DirectInvite.Ended(V1DirectOutcome.ALREADY, started),
            chats = listOf(existing))
        render()
        compose.onNodeWithText("Your earlier chat with this device is still ending. Try again in a moment.").assertIsDisplayed()
        compose.onNodeWithText("The other device changed", substring = true).assertDoesNotExist()
        assertTrue("it does not open by itself", opened.isEmpty())
        compose.onNodeWithText("Open chat").performClick()
        assertEquals(listOf(existing.key.key), opened.map { it.key.key })
    }

    @Test fun nothingIsAskedOnceTheDevicesFoundEachOther() {
        // I-539 (D-417): typing the code was the agreement.
        for (invite in listOf(V1DirectInvite.Review(again), V1DirectInvite.Finishing(again))) {
            state = V1DirectChatState(available = true, invite = invite)
            if (invite is V1DirectInvite.Review) render() else compose.waitForIdle()
            compose.onNodeWithText("Start a chat").assertIsDisplayed()
            compose.onNodeWithText("The chat opens by itself in a moment.").assertIsDisplayed()
            compose.onAllNodes(hasClickAction() and hasText("", substring = true)).assertCountEquals(0)
        }
    }

    @Test fun aDeviceThatCannotProveACodeSaysItNeedsAnUpdate() {
        compatibility = V1DeviceCompatibility.OLDER_DEVICE
        render()
        compose.onNodeWithText("Update your device").assertIsDisplayed()
        compose.onNodeWithText("Chats by code need newer software on your device. Add a person still works.").assertIsDisplayed()
        compose.onNodeWithText("Show my code").assertDoesNotExist()
        compatibility = V1DeviceCompatibility(V1CompatibilityVerdict.COMPATIBLE, 1, CompanionFeature.ALL)
        compose.onNodeWithText("Show my code").assertIsEnabled()
        compose.onNodeWithText("Share my location when the chat starts").assertIsDisplayed()
    }

    @Test fun aNoticeAboutAMessageIsNotShownOnANewAttempt() {
        // I-328, 2026-12-11 bench: "still sending" from a chat showed on Start a chat after the devices were erased.
        state = V1DirectChatState(available = true,
            notice = "Your device is still sending. MeshTrail will send it in a moment.", noticeChat = started)
        render()
        compose.onNodeWithText("Show my code").assertIsDisplayed()
        compose.onNodeWithText("still sending", substring = true).assertDoesNotExist()
        state = V1DirectChatState(available = true, notice = "Your device didn't answer. Try again.")
        compose.onNodeWithText("Your device didn't answer. Try again.").assertIsDisplayed()
    }
}
