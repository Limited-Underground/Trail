package io.github.nbjelanovic.otclient

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNotSame
import kotlin.test.assertNull
import kotlin.test.assertSame
import kotlin.test.assertTrue

class V1TextOutboxTest {
    @Test
    fun savedTextWaitsForItsRecipientAfterProcessRestart() {
        val storage = MemoryStorage()
        val first = V1TextOutbox(storage) { 0L }
        assertTrue(first.bindRecipient(RECIPIENT))
        val recipient = assertNotNull(first.recipient)
        assertTrue(first.enqueue(recipient, "See you at camp"))
        assertEquals(V1TextOutboxPhase.WAITING, first.entries.single().state)

        val restored = V1TextOutbox(storage) { 0L }
        assertEquals("See you at camp", restored.entries.single().text)
        val recoveredRecipient = assertNotNull(restored.recipient)
        assertTrue(restored.bindRecipient(RECIPIENT))
        assertSame(recoveredRecipient, restored.recipient)
        assertFalse(restored.enqueue(recipient, "Old process token"))
        val attempt = assertNotNull(restored.beginAttempt())
        assertEquals(1, attempt.attempts)
        assertEquals(V1TextOutboxPhase.IN_FLIGHT, storage.snapshot?.entries?.single()?.state)
        restored.finishAttempt(attempt.id, V1TextOutboxResult.SENT)
        assertEquals(V1TextOutboxPhase.SENT, restored.entries.single().state)
        assertEquals(restored.entries, storage.snapshot?.entries)
        assertNull(restored.beginAttempt())
    }

    /** Task 3: each message keeps the phone time it was written or arrived; each new arrival is heard once. */
    @Test
    fun messagesKeepTheirTimeAndEachNewArrivalIsHeardOnce() {
        val storage = MemoryStorage()
        val heard = mutableListOf<V1ReceivedTextEntry>()
        var wall = 1_764_500_000_000L
        val outbox = V1TextOutbox(storage, heard::add, { wall }) { 0L }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), "Leaving now"))
        assertEquals(1_764_500_000_000L, outbox.entries.single().atMillis)
        wall += 60_000
        assertTrue(outbox.receive(RECIPIENT, 4097u, 1uL, "Late 8"))
        assertTrue(outbox.receive(RECIPIENT, 4097u, 1uL, "Late 8"))
        wall += 60_000
        assertTrue(outbox.receiveStatus(RECIPIENT, io.github.nbjelanovic.otprotocol.CompanionQuickStatus.NEED_ASSISTANCE))
        assertEquals(listOf("Late 8", "Need assistance"), heard.map { it.text })
        assertEquals(listOf(0, 2), heard.map { it.status })
        assertEquals(listOf(1_764_500_060_000L, 1_764_500_120_000L), outbox.received.map { it.atMillis })
        assertEquals(outbox.received, V1TextOutbox(storage) { 0L }.received)
    }

    @Test
    fun aStatusThatCannotBeSavedIsNotHeard() {
        val storage = MemoryStorage()
        val heard = mutableListOf<V1ReceivedTextEntry>()
        val outbox = V1TextOutbox(storage, heard::add) { 0L }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        storage.accepting = false
        assertFalse(outbox.receiveStatus(RECIPIENT, io.github.nbjelanovic.otprotocol.CompanionQuickStatus.OK))
        assertTrue(heard.isEmpty())
    }

    @Test
    fun explicitRetryableRefusalsWaitFiveThenFifteenSecondsAndStopAtThreeAttempts() {
        var now = 10_000L
        val outbox = V1TextOutbox(MemoryStorage()) { now }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), "One message"))

        val first = assertNotNull(outbox.beginAttempt())
        assertEquals(1, first.attempts)
        assertNull(outbox.beginAttempt())
        outbox.finishAttempt(first.id, V1TextOutboxResult.RETRYABLE)
        assertEquals(V1TextOutboxPhase.WAITING, outbox.entries.single().state)
        assertEquals(5_000L, outbox.nextDelayMillis())
        now += 4_999L
        assertNull(outbox.beginAttempt())
        now += 1L

        val second = assertNotNull(outbox.beginAttempt())
        assertEquals(first.id, second.id)
        assertEquals(2, second.attempts)
        outbox.finishAttempt(second.id, V1TextOutboxResult.RETRYABLE)
        assertEquals(15_000L, outbox.nextDelayMillis())
        now += 14_999L
        assertNull(outbox.beginAttempt())
        now += 1L

        val third = assertNotNull(outbox.beginAttempt())
        assertEquals(first.id, third.id)
        assertEquals(3, third.attempts)
        outbox.finishAttempt(third.id, V1TextOutboxResult.RETRYABLE)
        assertEquals(V1TextOutboxPhase.FAILED, outbox.entries.single().state)
        assertNull(outbox.nextDelayMillis())
        assertNull(outbox.beginAttempt())
    }

    @Test
    fun restartPreservesPriorRefusalsAndRestartsTheirBackoff() {
        val storage = MemoryStorage()
        var now = 0L
        val outbox = V1TextOutbox(storage) { now }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), "Still waiting"))
        val first = assertNotNull(outbox.beginAttempt())
        outbox.finishAttempt(first.id, V1TextOutboxResult.RETRYABLE)

        now += 1_000L
        val restored = V1TextOutbox(storage) { now }
        assertTrue(restored.bindRecipient(RECIPIENT))
        assertEquals(5_000L, restored.nextDelayMillis())
        assertNull(restored.beginAttempt())
        now += 5_000L
        val retried = assertNotNull(restored.beginAttempt())
        assertEquals(first.id, retried.id)
        assertEquals(2, retried.attempts)
    }

    @Test
    fun rejectsTextOverTheUtf8LimitWithoutTruncation() {
        val storage = MemoryStorage()
        val outbox = V1TextOutbox(storage) { 0L }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        val recipient = assertNotNull(outbox.recipient)
        assertFalse(outbox.enqueue(recipient, ""))
        assertFalse(outbox.enqueue(recipient, "é".repeat(44)), "88 bytes: over the 86-byte send limit (D-309)")
        assertTrue(outbox.entries.isEmpty())
        val atLimit = "é".repeat(43)
        assertTrue(outbox.enqueue(recipient, atLimit))
        assertEquals(atLimit, assertNotNull(storage.snapshot).entries.single().text)
    }

    @Test
    fun processLossAfterAttemptStartsLeavesUnconfirmedAndDoesNotResend() {
        val storage = MemoryStorage()
        val first = V1TextOutbox(storage) { 0L }
        assertTrue(first.bindRecipient(RECIPIENT))
        assertTrue(first.enqueue(assertNotNull(first.recipient), "First"))
        assertTrue(first.enqueue(assertNotNull(first.recipient), "Second"))
        val interrupted = assertNotNull(first.beginAttempt())

        val restored = V1TextOutbox(storage) { 0L }
        assertTrue(restored.bindRecipient(RECIPIENT))
        assertEquals(V1TextOutboxPhase.UNCONFIRMED, restored.entries.first().state)
        assertEquals(V1TextOutboxPhase.UNCONFIRMED, storage.snapshot?.entries?.first()?.state)
        val next = assertNotNull(restored.beginAttempt())
        assertEquals("Second", next.text)
        restored.finishAttempt(interrupted.id, V1TextOutboxResult.SENT)
        assertEquals(V1TextOutboxPhase.UNCONFIRMED, restored.entries.first().state)
        restored.finishAttempt(next.id, V1TextOutboxResult.UNCONFIRMED)
        assertEquals(V1TextOutboxPhase.UNCONFIRMED, restored.entries.last().state)
        assertNull(restored.beginAttempt())
    }

    @Test
    fun differentRecipientInvalidatesOldTokenAndDoesNotSendItsWaitingText() {
        val outbox = V1TextOutbox(MemoryStorage()) { 0L }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        val oldRecipient = assertNotNull(outbox.recipient)
        assertTrue(outbox.enqueue(oldRecipient, "Only for the first device"))

        assertTrue(outbox.bindRecipient(RECIPIENT))
        assertSame(oldRecipient, outbox.recipient)
        assertTrue(outbox.bindRecipient(OTHER_RECIPIENT))
        val currentRecipient = assertNotNull(outbox.recipient)
        assertNotSame(oldRecipient, currentRecipient)
        assertFalse(outbox.enqueue(oldRecipient, "Stale composer"))
        assertEquals(V1TextOutboxPhase.FAILED, outbox.entries.single().state)
        assertNull(outbox.beginAttempt())

        assertTrue(outbox.enqueue(currentRecipient, "Only for the second device"))
        val attempt = assertNotNull(outbox.beginAttempt())
        assertEquals("Only for the second device", attempt.text)
        outbox.finishAttempt(attempt.id, V1TextOutboxResult.FAILED)
        assertEquals(V1TextOutboxPhase.FAILED, outbox.entries.last().state)
        assertNull(outbox.beginAttempt())
    }

    @Test
    fun storageRefusalAtAttemptStartPreventsSendingAndLatches() {
        val storage = MemoryStorage()
        val outbox = V1TextOutbox(storage) { 0L }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        val recipient = assertNotNull(outbox.recipient)
        assertTrue(outbox.enqueue(recipient, "Saved while disconnected"))

        storage.accepting = false
        assertNull(outbox.beginAttempt())
        assertTrue(outbox.unavailable)
        val persisted = assertNotNull(storage.snapshot).entries.single()
        assertEquals(V1TextOutboxPhase.WAITING, persisted.state)
        assertEquals(0, persisted.attempts)

        storage.accepting = true
        assertNull(outbox.beginAttempt())
        assertFalse(outbox.enqueue(recipient, "Must fail until reloaded"))
        val restored = V1TextOutbox(storage) { 0L }
        assertTrue(restored.bindRecipient(RECIPIENT))
        assertEquals(persisted.id, assertNotNull(restored.beginAttempt()).id)
    }

    @Test
    fun storageRefusalAtCompletionLeavesDurableAttemptUnconfirmedOnReload() {
        val storage = MemoryStorage()
        val outbox = V1TextOutbox(storage) { 0L }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), "Keep attempt evidence"))
        val sent = assertNotNull(outbox.beginAttempt())

        storage.accepting = false
        outbox.finishAttempt(sent.id, V1TextOutboxResult.SENT)
        assertTrue(outbox.unavailable)
        assertEquals(V1TextOutboxPhase.IN_FLIGHT, storage.snapshot?.entries?.single()?.state)

        storage.accepting = true
        val restored = V1TextOutbox(storage) { 0L }
        assertTrue(restored.bindRecipient(RECIPIENT))
        assertEquals(V1TextOutboxPhase.UNCONFIRMED, restored.entries.single().state)
        assertNull(restored.beginAttempt())
    }

    @Test
    fun fullQueueRejectsNewTextUntilAnOldTerminalEntryCanBeEvicted() {
        val outbox = V1TextOutbox(MemoryStorage()) { 0L }
        assertTrue(outbox.bindRecipient(RECIPIENT))
        val recipient = assertNotNull(outbox.recipient)
        repeat(V1_TEXT_OUTBOX_LIMIT) { index ->
            assertTrue(outbox.enqueue(recipient, "Message $index"))
        }
        assertFalse(outbox.enqueue(recipient, "Rejected while full"))
        val first = assertNotNull(outbox.beginAttempt())
        assertFalse(outbox.enqueue(recipient, "Rejected while in flight"))
        outbox.finishAttempt(first.id, V1TextOutboxResult.SENT)
        val second = assertNotNull(outbox.beginAttempt())
        outbox.finishAttempt(second.id, V1TextOutboxResult.FAILED)

        assertTrue(outbox.enqueue(recipient, "Message 20"))
        assertEquals(20, outbox.entries.size)
        assertEquals((1..20).map { "Message $it" }, outbox.entries.map { it.text })
        assertEquals(V1TextOutboxPhase.FAILED, outbox.entries.first().state)
        assertEquals(V1TextOutboxPhase.WAITING, outbox.entries.last().state)
    }

    /** I-148: received texts survive a restart, are kept once per radio message and are bounded. */
    @Test
    fun receivedTextsSurviveRestartAreKeptOnceAndDropTheOldestPastTheLimit() {
        val storage = MemoryStorage()
        val outbox = V1TextOutbox(storage) { 0L }
        assertTrue(outbox.receive(RECIPIENT, 7u, 1uL, "Late 8"))
        assertTrue(outbox.receive(RECIPIENT, 7u, 1uL, "Late 8"))
        assertEquals(listOf("Late 8"), outbox.received.map { it.text })
        assertNotNull(outbox.recipient)
        assertTrue(outbox.enqueue(assertNotNull(outbox.recipient), "Reply"))
        assertTrue(outbox.entries.single().id > outbox.received.single().id)

        val restored = V1TextOutbox(storage) { 0L }
        assertEquals(listOf("Late 8"), restored.received.map { it.text })
        assertTrue(restored.receive(RECIPIENT, 7u, 1uL, "Late 8"))
        assertEquals(1, restored.received.size)
        repeat(V1_TEXT_RECEIVED_LIMIT) { index ->
            assertTrue(restored.receive(RECIPIENT, 8u + index.toUInt(), 1uL, "Text $index"))
        }
        assertEquals(V1_TEXT_RECEIVED_LIMIT, restored.received.size)
        assertEquals((0 until V1_TEXT_RECEIVED_LIMIT).map { "Text $it" }, restored.received.map { it.text })
        assertEquals("Reply", restored.entries.single().text)
        assertEquals(restored.received, storage.snapshot?.received)
        assertEquals(restored.received.map { it.id }.sorted(), restored.received.map { it.id })
    }

    @Test
    fun receivedTextKeepsHistoryWhenTheRecipientChangesAndIsRefusedWhenStorageFails() {
        val storage = MemoryStorage()
        val outbox = V1TextOutbox(storage) { 0L }
        assertTrue(outbox.receive(RECIPIENT, 1u, 1uL, "First"))
        assertTrue(outbox.receive(OTHER_RECIPIENT, 1u, 2uL, "Second"))
        assertEquals(listOf("First", "Second"), outbox.received.map { it.text })
        assertEquals(OTHER_RECIPIENT, storage.snapshot?.recipient)
        assertFalse(outbox.receive(OTHER_RECIPIENT, 1u, 3uL, ""))
        storage.accepting = false
        assertFalse(outbox.receive(OTHER_RECIPIENT, 1u, 4uL, "Not saved"))
        assertTrue(outbox.unavailable)
        assertEquals(listOf("First", "Second"), storage.snapshot?.received?.map { it.text })
    }

    /** I-257: an F6 bench status is kept in the history without entering the send queue. */
    @Test
    fun sentStatusIsKeptOutsideTheQueueAndAnUnsentOneLeavesNoEntry() {
        val storage = MemoryStorage()
        val outbox = V1TextOutbox(storage) { 0L }
        val ok = io.github.nbjelanovic.otprotocol.CompanionQuickStatus.OK
        val first = assertNotNull(outbox.recordSentStatus(RECIPIENT, ok))
        assertEquals("I'm OK", outbox.entries.single().text)
        assertEquals(V1TextOutboxPhase.IN_FLIGHT, storage.snapshot?.entries?.single()?.state)
        assertNull(outbox.beginAttempt())
        outbox.finishAttempt(first, V1TextOutboxResult.SENT)
        val second = assertNotNull(outbox.recordSentStatus(RECIPIENT, ok))
        outbox.finishAttempt(second, V1TextOutboxResult.FAILED)
        assertEquals(listOf(V1TextOutboxPhase.SENT, V1TextOutboxPhase.FAILED), outbox.entries.map { it.state })
        // Only a reserved entry that never reached the board can be dropped.
        outbox.discardAttempt(first)
        assertEquals(2, outbox.entries.size)
        val unsent = assertNotNull(outbox.recordSentStatus(RECIPIENT, ok))
        outbox.discardAttempt(unsent)
        assertEquals(listOf(first, second), outbox.entries.map { it.id })
        assertEquals(outbox.entries, V1TextOutbox(storage) { 0L }.entries)
        assertNull(outbox.nextDelayMillis())
        storage.accepting = false
        assertNull(outbox.recordSentStatus(RECIPIENT, ok))
    }

    /** I-257: an F6 status carries the board's message id and counter; a re-delivery is kept once. */
    @Test
    fun receivedStatusWithBoardIdentityIsKeptOnce() {
        val heard = mutableListOf<V1ReceivedTextEntry>()
        val outbox = V1TextOutbox(MemoryStorage(), heard::add) { 0L }
        val help = io.github.nbjelanovic.otprotocol.CompanionQuickStatus.NEED_ASSISTANCE
        assertTrue(outbox.receiveStatus(RECIPIENT, help, 4097u, 1uL))
        assertTrue(outbox.receiveStatus(RECIPIENT, help, 4097u, 1uL))
        assertTrue(outbox.receiveStatus(RECIPIENT, help, 4097u, 2uL))
        assertEquals(listOf(1uL, 2uL), outbox.received.map { it.counter })
        assertEquals(listOf("Need assistance", "Need assistance"), heard.map { it.text })
        assertEquals(listOf(2, 2), outbox.received.map { it.status })
    }

    private class MemoryStorage : V1TextOutboxStorage {
        var snapshot: V1TextOutboxSnapshot? = V1TextOutboxSnapshot()
            private set
        var accepting = true

        override fun load(): V1TextOutboxSnapshot? = snapshot

        override fun save(snapshot: V1TextOutboxSnapshot): Boolean {
            if (!accepting) return false
            this.snapshot = snapshot
            return true
        }
    }

    private companion object {
        val RECIPIENT = "01".repeat(32)
        val OTHER_RECIPIENT = "23".repeat(32)
    }
}
