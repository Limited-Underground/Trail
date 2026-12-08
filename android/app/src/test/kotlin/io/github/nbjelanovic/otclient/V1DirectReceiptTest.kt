package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-264 (I-213): a sent text goes again until the other phone has collected it; the receiver shows it once. */
class V1DirectReceiptTest {
    private val alice = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })
    private var now = 1_000_000L
    private fun model(firstId: UInt = 7u) = V1DirectConversations({ now }, firstId).also {
        it.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 8uL, alice))
    }
    private fun received(serial: UInt, sender: UInt, text: String, generation: ULong = 8uL) =
        CompanionDirectResult.Received(CompanionDirectText(0, generation, serial, text), sender)
    private fun delivery(id: UInt, phase: CompanionDirectDelivery, generation: ULong = 8uL) =
        CompanionDirectResult.Delivery(0, generation, id, phase)
    private fun fields(t: CompanionDirectText) = listOf(t.slot, t.generation, t.messageId, t.text)

    @Test
    fun deliveredToTheDeviceUntilCollectedThenDelivered() {
        val m = model()
        val send = m.send(alice, "hi") as CompanionDirectCommand.Send
        m.sendAnswered(alice, send.text.messageId, CompanionDirectStatus.OK)
        m.onResult(delivery(send.text.messageId, CompanionDirectDelivery.DELIVERED))
        assertEquals("Delivered to the device", V1DirectChatRules.deliveryText(m.messages(alice).single()))
        assertTrue(m.messages(alice).single().retrying)
        m.onResult(delivery(send.text.messageId, CompanionDirectDelivery.COLLECTED))
        val done = m.messages(alice).single()
        assertEquals("Delivered", V1DirectChatRules.deliveryText(done))
        assertFalse(done.retrying)
        // A late answer never takes it back.
        m.onResult(delivery(send.text.messageId, CompanionDirectDelivery.DELIVERED))
        m.onResult(delivery(send.text.messageId, CompanionDirectDelivery.QUEUED))
        assertEquals(CompanionDirectDelivery.COLLECTED, m.messages(alice).single().delivery)
        now += DIRECT_RESEND_WINDOW_MILLIS
        assertNull(m.resendDue(alice), "a collected text never goes again")
    }

    @Test
    fun uncollectedTextGoesAgainWithTheSameIdAndBacksOff() {
        val m = model()
        val send = m.send(alice, "ping") as CompanionDirectCommand.Send
        m.sendAnswered(alice, send.text.messageId, CompanionDirectStatus.OK)
        assertNull(m.resendDue(alice), "a queued text waits for its delivery answer")
        m.onResult(delivery(send.text.messageId, CompanionDirectDelivery.DELIVERED))
        assertNull(m.resendDue(alice), "not due yet")
        now += DIRECT_RESEND_FIRST_MILLIS
        val again = m.resendDue(alice) as CompanionDirectCommand.Send
        assertEquals(fields(send.text), fields(again.text), "same slot, generation, id and text")
        m.sendAnswered(alice, again.text.messageId, CompanionDirectStatus.OK)
        assertEquals(CompanionDirectDelivery.DELIVERED, m.messages(alice).single().delivery, "not taken back to queued")
        // The board restarted and no longer knows it: still not taken back.
        m.deliveryUnknown(alice, send.text.messageId)
        m.onResult(delivery(send.text.messageId, CompanionDirectDelivery.FAILED))
        assertEquals(CompanionDirectDelivery.DELIVERED, m.messages(alice).single().delivery)
        assertNull(m.resendDue(alice))
        now += DIRECT_RESEND_FIRST_MILLIS
        assertNull(m.resendDue(alice), "second wait is twice as long")
        now += DIRECT_RESEND_FIRST_MILLIS
        assertEquals(send.text.messageId, (m.resendDue(alice) as CompanionDirectCommand.Send).text.messageId)
        assertEquals(3, m.messages(alice).single().attempts)
    }

    @Test
    fun newKeysSendTheSameTextUnderTheNewGeneration() {
        val m = model()
        val send = m.send(alice, "ping") as CompanionDirectCommand.Send
        m.sendAnswered(alice, send.text.messageId, CompanionDirectStatus.OK)
        m.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 9uL, alice))
        assertEquals(CompanionDirectDelivery.UNCONFIRMED, m.messages(alice).single().delivery)
        assertEquals("Not confirmed yet. Trying again.", V1DirectChatRules.deliveryText(m.messages(alice).single()))
        now += DIRECT_RESEND_FIRST_MILLIS
        val again = m.resendDue(alice) as CompanionDirectCommand.Send
        assertEquals(9uL, again.text.generation)
        assertEquals(send.text.messageId, again.text.messageId)
        m.sendAnswered(alice, again.text.messageId, CompanionDirectStatus.OK)
        assertEquals(CompanionDirectDelivery.QUEUED, m.messages(alice).single().delivery)
        assertEquals(CompanionDirectCommand.PollDelivery(0, 9uL, send.text.messageId), m.pollDelivery(alice))
    }

    @Test
    fun refusedTextIsRetriedAndStopsAfterTheWindow() {
        val m = model()
        val send = m.send(alice, "ping") as CompanionDirectCommand.Send
        m.sendAnswered(alice, send.text.messageId, CompanionDirectStatus.BUSY)
        assertEquals("Not delivered yet. Trying again.", V1DirectChatRules.deliveryText(m.messages(alice).single()))
        now += DIRECT_RESEND_FIRST_MILLIS
        val again = m.resendDue(alice) as CompanionDirectCommand.Send
        m.sendAnswered(alice, again.text.messageId, CompanionDirectStatus.BUSY)
        assertEquals(CompanionDirectDelivery.FAILED, m.messages(alice).single().delivery)
        now += DIRECT_RESEND_WINDOW_MILLIS
        assertNull(m.resendDue(alice))
        val gone = m.messages(alice).single()
        assertTrue(gone.gaveUp)
        assertEquals("Not delivered", V1DirectChatRules.deliveryText(gone))
    }

    @Test
    fun aBusyBoardIsAskedAgainSoonNotAfterTheFullWait() {
        val m = model()
        val send = m.send(alice, "reply") as CompanionDirectCommand.Send
        // The board is still sending a receipt for a text it just received.
        m.sendAnswered(alice, send.text.messageId, CompanionDirectStatus.BUSY)
        assertNull(m.resendDue(alice))
        now += DIRECT_BUSY_RETRY_MILLIS
        assertEquals(fields(send.text), fields((m.resendDue(alice) as CompanionDirectCommand.Send).text))
    }

    @Test
    fun aTextThatReachedTheDeviceIsStillAskedAboutAfterNewKeys() {
        val m = model()
        val send = m.send(alice, "ping") as CompanionDirectCommand.Send
        m.sendAnswered(alice, send.text.messageId, CompanionDirectStatus.OK)
        m.onResult(delivery(send.text.messageId, CompanionDirectDelivery.DELIVERED))
        m.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 9uL, alice))
        assertEquals(CompanionDirectDelivery.DELIVERED, m.messages(alice).single().delivery)
        assertEquals(CompanionDirectCommand.PollDelivery(0, 9uL, send.text.messageId), m.pollDelivery(alice))
        m.onResult(delivery(send.text.messageId, CompanionDirectDelivery.COLLECTED, 9uL))
        assertEquals("Delivered", V1DirectChatRules.deliveryText(m.messages(alice).single()))
    }

    @Test
    fun aTextThatCameAgainIsShownOnceAndCollectedAgain() {
        val m = model()
        m.onResult(received(1u, 500u, "hello"))
        assertEquals(CompanionDirectCommand.Collected(0, 8uL, 500u), m.pollCollected(alice))
        m.collectedAnswered(alice, 500u, keep = false)
        assertNull(m.pollCollected(alice))
        // The other phone had no receipt yet and sent it again (a new board serial, the same sender id).
        m.onResult(received(2u, 500u, "hello"))
        assertEquals(listOf("hello"), m.messages(alice).map { it.text })
        assertEquals(500u, m.messages(alice).single().senderId)
        assertEquals(CompanionDirectCommand.Collected(0, 8uL, 500u), m.pollCollected(alice), "the receipt goes again")
        m.collectedAnswered(alice, 500u, keep = true)
        assertNull(m.pollCollected(alice), "busy board: other polls go first")
        now += DIRECT_BUSY_RETRY_MILLIS
        assertEquals(CompanionDirectCommand.Collected(0, 8uL, 500u), m.pollCollected(alice), "busy board: asked again")
        // After the board restarts its serials start again, under new keys too.
        m.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 9uL, alice))
        m.onResult(received(1u, 500u, "hello", 9uL))
        m.onResult(received(2u, 501u, "next", 9uL))
        assertEquals(listOf("hello", "next"), m.messages(alice).map { it.text })
        assertEquals(CompanionDirectCommand.Collected(0, 9uL, 500u), m.pollCollected(alice))
    }

    @Test
    fun idsStartWhereAskedAndStayInTheTextSpace() {
        val m = model(firstId = TEXT_ID_MAX)
        val a = m.send(alice, "a") as CompanionDirectCommand.Send
        val b = m.send(alice, "b") as CompanionDirectCommand.Send
        assertEquals(TEXT_ID_MAX, a.text.messageId)
        assertEquals(1u, b.text.messageId)
        val first = V1DirectConversations({ now }).send(alice, "x")
        assertNull(first)
        val ids = (1..4).map { V1DirectConversations({ now }).also {
            it.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 8uL, alice))
        }.send(alice, "x") as CompanionDirectCommand.Send }.map { it.text.messageId }
        assertTrue(ids.all { it in 1u..TEXT_ID_MAX })
        assertNotEquals(1, ids.toSet().size, "a restarted app does not start from the same id")
    }
}
