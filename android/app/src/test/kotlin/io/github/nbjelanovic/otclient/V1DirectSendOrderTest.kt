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
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * I-351 (bench 2026-12-13, Trail main a5684ad4): two texts sent while the other device was off ("offline 1" at
 * 16:40:57, "offline 2" at 16:41:35) reached it in reverse order. "offline 1" had already gone again once at 16:42:03,
 * while the other device was still starting, so its own next copy was two minutes away; "offline 2" was due a minute
 * after it was sent and went first. Texts that have not reached the other device now go again in the order they were
 * sent (D-428: each once the one before it is on the other phone), and the first of them as soon as the chat has new keys.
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
    /** Written; what goes to the device now, if anything, is taken by it. Returns the new message's id. */
    private fun send(text: String): UInt {
        assertTrue(model.write(alice, text))
        if (resent() != null) answered()
        return model.messages(alice).last().messageId
    }
    private fun resent(): UInt? = (model.resendDue(alice) as? CompanionDirectCommand.Send)?.text?.messageId

    @Test
    fun heldTextsReachTheOtherDeviceInTheOrderTheyWereSent() {
        // 16:40:57 and 16:41:35 (the clock is minutes:seconds after 16:00), the other device off.
        at(40, 57)
        val one = send("offline 1")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(41, 35)
        val two = send("offline 2")
        // Writing the second one tries the first again (D-428); the second waits behind it.
        assertEquals(CompanionDirectDelivery.QUEUED, model.messages(alice).first().delivery)
        assertTrue(model.messages(alice).last().onPhone)
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(42, 34)
        assertNull(resent(), "the newer text never goes before the older one")
        at(42, 35)
        assertEquals(one, resent())
        answered()
        delivery(one, CompanionDirectDelivery.DELIVERED, 5uL)
        assertNull(resent(), "on their device, not on their phone yet")
        delivery(one, CompanionDirectDelivery.COLLECTED, 5uL)
        assertEquals(two, resent(), "then the newer one")
    }

    @Test
    fun whileTheOtherDeviceIsAwayOnlyTheOldestIsTriedOnceAMinute() {
        at(0, 0)
        val one = send("first")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        send("second")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        val copies = mutableListOf<Pair<UInt, Long>>()
        while (now < 4 * 60_000L) {
            now += 1_000L
            val id = resent() ?: continue
            copies += id to now / 1_000L
            answered()
            delivery(id, CompanionDirectDelivery.FAILED, 5uL)
        }
        assertEquals(listOf(one to 60L, one to 120L, one to 180L, one to 240L), copies)
    }

    @Test
    fun aTextFromTheOtherDeviceSendsTheHeldOneAtOnce() {
        at(50, 0)
        val one = send("first")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        val two = send("second")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(50, 10)
        assertNull(resent())
        model.onResult(CompanionDirectResult.Received(CompanionDirectText(0, 5uL, 1u, "back"), 77u))
        assertEquals(one, resent(), "heard from it: the held text goes now")
        answered()
        delivery(one, CompanionDirectDelivery.COLLECTED, 5uL)
        assertEquals(two, resent())
    }

    @Test
    fun newKeysSendTheHeldTextAtOnceAndTheNextRightAfterIt() {
        at(40, 57)
        val one = send("offline 1")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(41, 35)
        val two = send("offline 2")
        // The other device is back: the boards agree new keys while a copy is still queued on this device.
        at(42, 31)
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 6uL, alice))
        assertEquals(one, resent(), "the first goes at once under the new keys")
        answered()
        delivery(one, CompanionDirectDelivery.COLLECTED, 6uL)
        assertEquals(two, resent(), "the second right after it")
        answered()
        delivery(two, CompanionDirectDelivery.COLLECTED, 6uL)
        assertNull(resent())
    }

    @Test
    fun aBusyRefusalKeepsTheOlderTextFirstAndItsShortWait() {
        at(10, 0)
        val one = send("first")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        send("second")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        at(11, 10)
        assertEquals(one, resent())
        answered(CompanionDirectStatus.BUSY)
        assertNull(resent(), "the device is still sending: the older one waits its few seconds, the newer one behind it")
        now += DIRECT_BUSY_SOON_MILLIS
        assertEquals(one, resent())
    }

    @Test
    fun aBusyDeviceIsOfferedTheTextSoonAtFirstAndThenLessOften() {
        // I-632 (2026-12-31 bench): a text refused as busy went again after 7 to 16 s.
        at(10, 0)
        assertTrue(model.write(alice, "first"))
        val one = resent()
        answered(CompanionDirectStatus.BUSY)
        val start = now
        val offers = mutableListOf<Long>()
        while (now - start < 40_000L) {
            now += 500L
            assertTrue(model.heldBack(), "asked at the fast pace")
            if (resent() == one) { offers += now - start; answered(CompanionDirectStatus.BUSY) }
        }
        assertTrue(offers.first() <= 2_000L, "$offers")
        val (soon, later) = offers.zipWithNext { a, b -> a to b - a }.partition { it.first < DIRECT_BUSY_SOON_FOR_MILLIS }
        assertTrue(soon.all { it.second == DIRECT_BUSY_SOON_MILLIS }, "$offers")
        assertTrue(later.isNotEmpty() && later.all { it.second == DIRECT_BUSY_RETRY_MILLIS }, "$offers")
        now += DIRECT_BUSY_RETRY_MILLIS
        assertEquals(one, resent())
        answered()
        assertFalse(model.heldBack())
    }

    @Test
    fun aFailedTextTheirPhoneHasAllTheSameLetsTheNextOneGo() {
        // I-632: its receipt came after the device gave up; only the next copy, a minute later, asked about it.
        at(10, 0)
        val one = send("first")
        model.write(alice, "second")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        assertNull(resent())
        now += 5_000L
        assertEquals(one, (model.pollDelivery(alice) as? CompanionDirectCommand.PollDelivery)?.messageId)
        delivery(one, CompanionDirectDelivery.COLLECTED, 5uL)
        assertEquals("second", (model.resendDue(alice) as? CompanionDirectCommand.Send)?.text?.text)
    }

    @Test
    fun aFailedTextIsNotAskedAboutForLong() {
        at(10, 0)
        val one = send("first")
        model.write(alice, "second")
        delivery(one, CompanionDirectDelivery.FAILED, 5uL)
        now += DIRECT_RECEIPT_GRACE_MILLIS
        assertNull(model.pollDelivery(alice))
    }

    @Test
    fun aTextTheDeviceKeepsQueuedForAMinuteIsGivenAgainAndStillHoldsTheNextBack() {
        at(10, 0)
        val one = send("first") // the device took it and keeps reporting it queued
        send("second")
        at(10, 59)
        assertNull(resent(), "the first is still on its way")
        at(11, 0)
        assertEquals(one, resent(), "a minute queued: the same one again, never the next")
    }
}
