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
 * I-305 (audit A-10): resends and the 24-hour resend window ran on the phone's clock. Set back after a Send, the next
 * copy waited the extra time and the window grew; set forward, the text could be given up at once. They now run on the
 * elapsed clock; the phone's clock is only for the time shown.
 */
class V1DirectResendClockTest {
    private val alice = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })
    private var wall = 1_800_000_000_000L
    private var elapsed = 50_000L
    private val model = V1DirectConversations({ wall }, 100u, elapsedMillis = { elapsed }).also {
        it.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 5uL, alice))
    }

    private fun sendFailed(text: String): UInt {
        val id = assertNotNull(model.send(alice, text) as? CompanionDirectCommand.Send).text.messageId
        model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        model.onResult(CompanionDirectResult.Delivery(0, 5uL, id, CompanionDirectDelivery.FAILED))
        return id
    }
    private fun resent(): UInt? = (model.resendDue(alice) as? CompanionDirectCommand.Send)?.text?.messageId
    private fun pass(millis: Long, clockChange: Long = 0L) { elapsed += millis; wall += millis + clockChange }

    @Test
    fun aClockSetBackAfterSendDoesNotDelayTheNextCopy() {
        val id = sendFailed("one")
        // The phone's clock goes back an hour (a time-zone or network correction); a minute passes.
        pass(DIRECT_RESEND_FIRST_MILLIS, clockChange = -3_600_000L)
        assertEquals(id, resent(), "the copy goes after a minute, as without the change")
    }

    @Test
    fun aClockSetForwardDoesNotRushCopiesOrEndTheWindow() {
        val id = sendFailed("one")
        // The phone's clock jumps a day ahead within the first second.
        pass(1_000L, clockChange = DIRECT_RESEND_WINDOW_MILLIS)
        assertNull(resent(), "not early")
        assertFalse(model.messages(alice).single().gaveUp, "the 24 hours have not passed")
        pass(DIRECT_RESEND_FIRST_MILLIS)
        assertEquals(id, resent())
        // The slower pace after 24 hours counts on the elapsed clock too.
        pass(DIRECT_RESEND_FIRST_MILLIS)
        assertEquals(id, resent(), "still every minute")
        pass(DIRECT_RESEND_WINDOW_MILLIS)
        assertEquals(id, resent())
        pass(DIRECT_RESEND_FIRST_MILLIS)
        assertNull(resent())
        pass(DIRECT_RESEND_MAX_MILLIS)
        assertEquals(id, resent())
    }

    @Test
    fun theTimeShownIsStillThePhonesClock() {
        sendFailed("one")
        assertEquals(wall, model.messages(alice).single().atMillis)
    }
}
