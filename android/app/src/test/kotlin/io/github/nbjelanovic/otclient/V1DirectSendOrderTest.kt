package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull

/**
 * I-351 (bench 2026-12-13, Trail main a5684ad4): two texts sent while the other device was off ("offline 1" at
 * 16:40:57, "offline 2" at 16:41:35) reached it in reverse order. "offline 1" had already gone again once at 16:42:03,
 * while the other device was still starting, so its own next copy was two minutes away; "offline 2" was due a minute
 * after it was sent and went first. Texts that have not reached the other device now go again in the order they were
 * sent, and all of them go as soon as the chat has new keys.
 */
class V1DirectSendOrderTest {
    private val alice = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })
    private var now = 0L
    private val model = V1DirectConversations({ now }, 100u).also {
        it.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 5uL, alice))
    }

    private fun at(minute: Int, second: Int) { now = (minute * 60L + second) * 1_000L }
    private fun answered(status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, status))
    private fun delivery(id: UInt, phase: CompanionDirectDelivery, generation: ULong) =
        model.onResult(CompanionDirectResult.Delivery(0, generation, id, phase))
    private fun send(text: String): UInt {
        val id = assertNotNull(model.send(alice, text) as? CompanionDirectCommand.Send).text.messageId
        answered()
        return id
    }
    private fun resent(): UInt? = (model.resendDue(alice) as? CompanionDirectCommand.Send)?.text?.messageId

    @Test
    fun heldTextsReachTheOtherDeviceInTheOrderTheyWereSent() {
        // 16:40:57 and 16:41:35 (the clock is minutes:seconds after 16:00): both unanswered, the other device off.
        at(40, 57)
        val one = send("offline 1")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(41, 35)
        val two = send("offline 2")
        delivery(two, CompanionDirectDelivery.FAILED, 5uL)
        // 16:41:57: the first one's own copy (one minute) goes and is unanswered again.
        at(41, 57)
        assertEquals(one, resent())
        answered()
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        // 16:42:35: the second one's own minute is up, but the first has not reached the other device: it waits.
        at(42, 35)
        assertNull(resent(), "the newer text never goes before the older one")
        // 16:43:57: the first one's next copy (two minutes) gets through; the second follows at once.
        at(43, 57)
        assertEquals(one, resent())
        answered()
        assertNull(resent(), "the newer text waits while the older one is on its way")
        delivery(one, CompanionDirectDelivery.DELIVERED, 5uL)
        assertEquals(two, resent(), "then the newer one")
    }

    @Test
    fun whileTheOtherDeviceIsAwayOnlyTheOldestProbesAndBacksOff() {
        at(0, 0)
        val one = send("first")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        val two = send("second")
        delivery(two, CompanionDirectDelivery.FAILED, 5uL)
        val copies = mutableListOf<Pair<UInt, Long>>()
        while (now < 10 * 60_000L) {
            now += 1_000L
            val id = resent() ?: continue
            copies += id to now / 1_000L
            answered()
            delivery(id, CompanionDirectDelivery.FAILED, 5uL)
        }
        // D-264's back-off (1, 2, 4 minutes) stands; the newer text adds no copies.
        assertEquals(listOf(one to 60L, one to 180L, one to 420L), copies)
    }

    @Test
    fun aTextFromTheOtherDeviceSendsTheHeldTextsInOrder() {
        at(50, 0)
        val one = send("first")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        val two = send("second")
        delivery(two, CompanionDirectDelivery.FAILED, 5uL)
        at(50, 10)
        assertNull(resent())
        model.onResult(CompanionDirectResult.Received(CompanionDirectText(0, 5uL, 1u, "back"), 77u))
        assertEquals(one, resent(), "heard from it: the held texts go now, the oldest first")
        answered()
        delivery(one, CompanionDirectDelivery.DELIVERED, 5uL)
        assertEquals(two, resent())
    }

    @Test
    fun newKeysSendEveryHeldTextAtOnceInOrder() {
        at(40, 57)
        val one = send("offline 1")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(41, 35)
        val two = send("offline 2")
        delivery(two, CompanionDirectDelivery.FAILED, 5uL)
        at(41, 57)
        assertEquals(one, resent())
        answered()
        // The other device is back: the boards agree new keys while the first copy is still queued on this device.
        at(42, 31)
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 6uL, alice))
        assertEquals(one, resent(), "the first goes at once under the new keys")
        answered()
        delivery(one, CompanionDirectDelivery.DELIVERED, 6uL)
        assertEquals(two, resent(), "the second right after it, not at 16:42:35")
        answered()
        delivery(two, CompanionDirectDelivery.DELIVERED, 6uL)
        assertNull(resent())
    }

    @Test
    fun aBusyRefusalKeepsTheOlderTextFirstAndItsShortWait() {
        at(10, 0)
        val one = send("first")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(10, 10)
        val two = send("second")
        delivery(two, CompanionDirectDelivery.FAILED, 5uL)
        at(11, 10)
        assertEquals(one, resent(), "both are due: the older one goes")
        answered(CompanionDirectStatus.BUSY)
        assertNull(resent(), "the device is still sending: the older one waits its few seconds, the newer one behind it")
        now += DIRECT_BUSY_RETRY_MILLIS
        assertEquals(one, resent())
        answered()
        delivery(one, CompanionDirectDelivery.COLLECTED, 5uL)
        assertEquals(two, resent())
    }

    @Test
    fun aQuickStatusStillGoesFirst() {
        val help = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)
        at(20, 0)
        val one = send("text")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(20, 30)
        val status = send(help)
        delivery(status, CompanionDirectDelivery.FAILED, 5uL)
        // The status is due at 21:30, the text already at 21:00: in order the text goes first...
        at(21, 0)
        assertEquals(one, resent())
        answered()
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        // ...but a held text never holds Need assistance back.
        at(21, 30)
        assertEquals(status, resent())
    }

    @Test
    fun aTextTheDeviceKeepsQueuedForAMinuteNoLongerHoldsTheNextBack() {
        at(10, 0)
        send("first") // the device took it and keeps reporting it queued
        val two = send("second")
        delivery(two, CompanionDirectDelivery.FAILED, 5uL)
        at(10, 59)
        assertNull(resent(), "the first is still on its way")
        at(11, 0)
        assertEquals(two, resent(), "a minute queued: the device is stuck on it, the next one may go")
    }

    @Test
    fun aTextAtTheOtherDeviceKeepsItsOwnTimer() {
        at(30, 0)
        val one = send("reached it")
        delivery(one, CompanionDirectDelivery.DELIVERED, 5uL)
        at(30, 20)
        val two = send("did not")
        delivery(two, CompanionDirectDelivery.FAILED, 5uL)
        at(31, 0)
        assertEquals(one, resent(), "a receipt copy of a text already there is not held back")
        answered()
        at(31, 20)
        assertEquals(two, resent())
    }
}
