package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-276: the sender-side pause in the paired-device queue and chats outside a group. */
class V1SendPauseTest {
    private val help = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)
    private val ok = V1QuickStatusComposer.label(CompanionQuickStatus.OK)

    @Test
    fun pausesOnlyAfterTwoUnansweredWithNothingHeardSince() {
        fun paused(vararg newestFirst: V1SendPause.Outcome) = V1SendPause.paused(newestFirst.asSequence())
        val (ack, heard, missed, open) = listOf(V1SendPause.Outcome.ACKNOWLEDGED, V1SendPause.Outcome.HEARD,
            V1SendPause.Outcome.UNANSWERED, V1SendPause.Outcome.OPEN)
        assertFalse(paused())
        assertFalse(paused(missed))
        assertTrue(paused(missed, missed))
        assertTrue(paused(open, missed, open, missed), "messages still on their way don't count either way")
        assertFalse(paused(missed, ack, missed), "an acknowledgement in between")
        assertFalse(paused(heard, missed, missed), "heard from them since")
        assertTrue(V1SendPauseState(paused = true).allows(help))
        assertTrue(CompanionQuickStatus.entries.all { V1SendPauseState(paused = true).allows(V1QuickStatusComposer.label(it)) },
            "every quick status is exempt")
        assertFalse(V1SendPauseState(paused = true).allows("On my way"))
        assertTrue(V1SendPauseState().allows("On my way"))
    }

    // ---- Paired device (A10 queue) ----

    @Test
    fun pairedQueuePausesAfterTwoUnconfirmedAndHoldsWaitingTexts() {
        val outbox = pairedOutbox()
        val recipient = assertNotNull(outbox.recipient)
        sendPaired(outbox, "One", V1TextOutboxResult.UNCONFIRMED)
        assertFalse(outbox.pause.paused, "one unanswered message is not enough")
        assertTrue(outbox.enqueue(recipient, "Two"))
        assertTrue(outbox.enqueue(recipient, "Three"))
        outbox.finishAttempt(assertNotNull(outbox.beginAttempt()).id, V1TextOutboxResult.UNCONFIRMED)

        // D-309 (I-354): Try again is the oldest unanswered text.
        assertEquals(V1SendPauseState(paused = true, trying = false, retryText = "One"), outbox.pause)
        assertNull(outbox.nextDelayMillis(), "the saved third text waits while paused")
        assertNull(outbox.beginAttempt())
        assertFalse(outbox.enqueue(recipient, "Four"), "new texts are not taken while paused")
        assertEquals(listOf("One", "Two", "Three"), outbox.entries.map { it.text })
    }

    @Test
    fun pairedFailedOrRefusedSendsNeverWentOnAirAndDontCount() {
        val outbox = pairedOutbox()
        sendPaired(outbox, "One", V1TextOutboxResult.UNCONFIRMED)
        sendPaired(outbox, "Two", V1TextOutboxResult.FAILED)
        assertFalse(outbox.pause.paused)
        sendPaired(outbox, "Three", V1TextOutboxResult.UNCONFIRMED)
        assertTrue(outbox.pause.paused, "a failed send in between doesn't reset the count")
    }

    @Test
    fun pairedTryAgainSendsTheOldestUnansweredTextOnceAndAnAckLiftsThePause() {
        val outbox = pairedOutbox()
        val recipient = assertNotNull(outbox.recipient)
        sendPaired(outbox, "One", V1TextOutboxResult.UNCONFIRMED)
        assertTrue(outbox.enqueue(recipient, "Two"))
        assertTrue(outbox.enqueue(recipient, "Waiting"), "typed before the pause")
        outbox.finishAttempt(assertNotNull(outbox.beginAttempt()).id, V1TextOutboxResult.UNCONFIRMED)
        // D-309 (I-354): Try again sends the oldest unanswered text, so held texts keep their order.
        assertFalse(outbox.enqueue(recipient, "Two"), "only the oldest unanswered text is Try again")
        assertTrue(outbox.enqueue(recipient, "One"))
        assertTrue(outbox.pause.trying)
        assertFalse(outbox.enqueue(recipient, "One"), "one Try again at a time")

        val probe = assertNotNull(outbox.beginAttempt())
        assertEquals("One", probe.text, "Try again goes ahead of the held text")
        outbox.finishAttempt(probe.id, V1TextOutboxResult.UNCONFIRMED)
        assertEquals(V1SendPauseState(paused = true, trying = false, retryText = "One"), outbox.pause)

        assertTrue(outbox.enqueue(recipient, "One"))
        val second = assertNotNull(outbox.beginAttempt())
        outbox.finishAttempt(second.id, V1TextOutboxResult.SENT)
        assertFalse(outbox.pause.paused, "an acknowledgement lifts the pause")
        assertEquals("Waiting", assertNotNull(outbox.beginAttempt()).text, "the held text goes now")
    }

    @Test
    fun pairedMessageHeardFromThemLiftsThePause() {
        val outbox = pairedOutbox()
        sendPaired(outbox, "One", V1TextOutboxResult.UNCONFIRMED)
        sendPaired(outbox, "Two", V1TextOutboxResult.UNCONFIRMED)
        assertTrue(outbox.pause.paused)
        assertTrue(outbox.receive(RECIPIENT, 7u, 1uL, "Here"))
        assertFalse(outbox.pause.paused)

        sendPaired(outbox, "Three", V1TextOutboxResult.UNCONFIRMED)
        sendPaired(outbox, "Four", V1TextOutboxResult.UNCONFIRMED)
        assertTrue(outbox.pause.paused)
        assertTrue(outbox.receiveStatus(RECIPIENT, CompanionQuickStatus.OK), "a quick status counts as heard")
        assertFalse(outbox.pause.paused)
    }

    @Test
    fun pairedPauseFollowsTheSavedHistoryAcrossAnAppRestart() {
        val storage = MemoryStorage()
        val outbox = pairedOutbox(storage)
        sendPaired(outbox, "One", V1TextOutboxResult.UNCONFIRMED)
        sendPaired(outbox, "Two", V1TextOutboxResult.UNCONFIRMED)
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), "One"))
        assertTrue(outbox.pause.trying)

        // The Try again text was never written to the device: after a restart it waits like any other.
        val restarted = V1TextOutbox(storage) { 0L }
        assertTrue(restarted.bindRecipient(RECIPIENT))
        assertEquals(V1SendPauseState(paused = true, trying = false, retryText = "One"), restarted.pause)
        assertNull(restarted.beginAttempt())
        assertTrue(restarted.enqueue(assertNotNull(restarted.recipient), "One"))
        assertEquals(3, restarted.entries.size, "the waiting copy is used, not a second one")
        assertEquals("One", assertNotNull(restarted.beginAttempt()).text)
    }

    @Test
    fun pairingAnotherDeviceStartsUnpausedAlsoAfterARestart() {
        val storage = MemoryStorage()
        val outbox = pairedOutbox(storage)
        sendPaired(outbox, "One", V1TextOutboxResult.UNCONFIRMED)
        sendPaired(outbox, "Two", V1TextOutboxResult.UNCONFIRMED)
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), "One"))
        assertTrue(outbox.pause.trying)

        assertTrue(outbox.bindRecipient(OTHER_RECIPIENT))
        assertEquals(V1SendPauseState(), outbox.pause, "the earlier device's history says nothing about this one")
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), "Hello"))
        assertEquals("Hello", assertNotNull(outbox.beginAttempt()).text)
        val restarted = V1TextOutbox(storage) { 0L }
        assertTrue(restarted.bindRecipient(OTHER_RECIPIENT))
        assertFalse(restarted.pause.paused)
        assertEquals(listOf("One", "Two", "One", "Hello"), restarted.entries.map { it.text }, "the earlier history stays shown")
    }

    @Test
    fun anAcknowledgedQuickStatusLiftsThePairedPause() {
        val storage = MemoryStorage()
        val outbox = pairedOutbox(storage)
        outbox.statusAcknowledged()
        assertFalse(outbox.pause.paused)
        sendPaired(outbox, "One", V1TextOutboxResult.UNCONFIRMED)
        sendPaired(outbox, "Two", V1TextOutboxResult.UNCONFIRMED)
        assertTrue(outbox.pause.paused)
        outbox.statusAcknowledged()
        assertFalse(outbox.pause.paused)
        assertFalse(V1TextOutbox(storage) { 0L }.pause.paused, "kept across a restart")
        sendPaired(outbox, "Three", V1TextOutboxResult.UNCONFIRMED)
        sendPaired(outbox, "Four", V1TextOutboxResult.UNCONFIRMED)
        assertEquals("Three", outbox.pause.retryText, "later silence pauses again; the oldest since the lift")
    }

    // ---- Helpers ----

    private fun pairedOutbox(storage: MemoryStorage = MemoryStorage()): V1TextOutbox {
        val outbox = V1TextOutbox(storage) { 0L }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        return outbox
    }

    private fun sendPaired(outbox: V1TextOutbox, text: String, result: V1TextOutboxResult) {
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), text))
        outbox.finishAttempt(assertNotNull(outbox.beginAttempt()).id, result)
    }

    private class MemoryStorage : V1TextOutboxStorage {
        private var snapshot: V1TextOutboxSnapshot? = V1TextOutboxSnapshot()
        override fun load(): V1TextOutboxSnapshot? = snapshot
        override fun save(snapshot: V1TextOutboxSnapshot): Boolean {
            this.snapshot = snapshot
            return true
        }
    }

    private companion object {
        val RECIPIENT = "01".repeat(32)
        val OTHER_RECIPIENT = "23".repeat(32)
    }
}
