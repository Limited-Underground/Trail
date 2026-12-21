package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import kotlin.test.assertEquals

/** I-442 (2026-12-21 bench, A10 R7) on screen: with this phone's device off, Send stays on in a Ready chat. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1DirectSendWhileOffUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)

    private val binding = CompanionDirectBinding(ByteArray(32) { (10 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })

    @Test fun sendStaysOnWhileTheDeviceIsOffAndSaysTheTextGoesWhenItIsBack() {
        val chat = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding), emptyList())
        val sent = mutableListOf<V1DirectAction>()
        ui.setContent {
            MaterialTheme {
                V1DirectConversationScreen(chat, V1DirectChatState(available = true),
                    onAction = { sent += it; true }, onBack = {}, nowMillis = { 0L }, choices = listOf("On my way"),
                    draft = "r3", onDraftChange = {}, connected = false, personName = "Ana")
            }
        }
        ui.onNodeWithText(V1DirectChatRules.SENDS_WHEN_BACK).assertExists()
        ui.onNodeWithText("Send").assertIsEnabled().performClick()
        assertEquals(listOf<V1DirectAction>(V1DirectAction.Send(binding, "r3")), sent)
    }
}
