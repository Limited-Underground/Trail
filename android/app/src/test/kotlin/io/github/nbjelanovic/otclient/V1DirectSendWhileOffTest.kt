package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * I-442 (2026-12-21 bench, A10 R7): with phone A's own device off, Send was turned off, so `r3` could not be written.
 * D-264: the phone keeps the text, shows "Not delivered yet. Trying again." and sends it by itself, once, with its id,
 * when the chat is back.
 */
class V1DirectSendWhileOffTest {
    private val alice = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })
    private var now = 0L
    private val model = V1DirectConversations({ now }, 100u).also {
        it.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 5uL, alice))
    }

    @Test
    fun aTextWrittenWhileTheDeviceIsOffIsKeptAndGoesOnceWhenItIsBack() {
        // Board A off: nothing can reach it, but the chat was Ready.
        assertTrue(model.sendLater(alice, "r3"))
        val kept = model.messages(alice).single()
        assertTrue(kept.outgoing)
        assertEquals(CompanionDirectDelivery.FAILED, kept.delivery)
        assertEquals("Not delivered yet. Trying again.", V1DirectChatRules.deliveryText(kept))
        assertFalse(model.pause(alice).paused, "a text that never left the phone says nothing about the other device")

        // About a minute later board A is back and lists the chat again (same keys).
        now += 60_000L
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 5uL, alice))
        val sent = assertNotNull(model.resendDue(alice) as? CompanionDirectCommand.Send)
        assertEquals("r3", sent.text.text)
        assertEquals(kept.messageId, sent.text.messageId, "the same id, so the other phone shows it once")
        model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        assertNull(model.resendDue(alice), "it goes once, not again at once")
        model.onResult(CompanionDirectResult.Delivery(0, 5uL, sent.text.messageId, CompanionDirectDelivery.DELIVERED))
        assertEquals("Delivered to the device", V1DirectChatRules.deliveryText(model.messages(alice).single()))
    }

    @Test
    fun aChatThatIsNotReadyKeepsNothing() {
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.ACCEPTED, 0uL, alice))
        var refused: V1DirectSendGuard? = null
        assertFalse(model.sendLater(alice, "r3") { refused = it })
        assertEquals(V1DirectSendGuard.CHAT_NOT_READY, refused)
        assertTrue(model.messages(alice).isEmpty())
    }
}
