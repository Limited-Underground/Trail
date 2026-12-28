package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-276: the sender-side pause in the paired-device queue, group chats and chats outside a group. */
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

    // ---- Group chat ----

    @Test
    fun groupPausesOnlyWhenNoMemberAcknowledged() {
        val h = GroupHarness()
        h.sent("One", total = 2, delivered = 1)
        h.sent("Two", total = 2, delivered = 1)
        assertFalse(h.pause().paused, "one member away does not pause the group")
        h.sent("Three", total = 0)
        h.sent("Four", total = 0)
        assertFalse(h.pause().paused, "nobody connected: nothing went on air")
        h.sent("Five", total = 2, failed = 2)
        h.sent("Six", total = 2, delivered = 0, final = true)
        // D-309 (I-354): the oldest message no member acknowledged.
        assertEquals(V1SendPauseState(paused = true, trying = false, retryText = "Five"), h.pause())
        assertEquals(h.pause(), V1GroupChatState(messages = h.store.messages).pause(GROUP), "the screen reads the same")
        assertFalse(V1GroupChatState(messages = h.store.messages).pause(OTHER_GROUP).paused, "per group")
    }

    @Test
    fun groupWhilePausedOnlyNeedAssistanceAndOneTryAgainGo() {
        val h = GroupHarness()
        h.sent("One", total = 2, delivered = 0, final = true)
        h.sent("Two", total = 2, delivered = 0, final = true)
        assertFalse(h.session.sendText(GROUP, "On my way"))
        assertFalse(h.session.sendText(GROUP, "Two"), "only the oldest unanswered text (D-309)")
        assertTrue(h.session.sendText(OTHER_GROUP, "On my way"), "another group is not paused")
        h.session.lost(h.exchange)
        assertTrue(h.session.sendText(GROUP, help), "Need assistance is never paused")
        h.session.lost(h.exchange)
        assertTrue(h.session.sendText(GROUP, ok), "nor any other quick status")
        h.session.lost(h.exchange)
        assertTrue(h.session.sendText(GROUP, "One"), "Try again")
        h.session.lost(h.exchange)

        h.sent("One", total = 2, delivered = 0, final = false)
        assertTrue(h.pause().trying)
        assertFalse(h.session.sendText(GROUP, "One"), "one Try again at a time")
        assertTrue(h.session.sendText(GROUP, help), "Need assistance still goes while trying")
        h.session.lost(h.exchange)

        h.store.delivery(CompanionGroupDelivery(GROUP, h.number, 2, 0, delivered = 1), GROUP, h.number)
        assertFalse(h.pause().paused, "one member's acknowledgement lifts it")
    }

    @Test
    fun groupAQuickStatusAcceptedWhileTryAgainIsOutDoesNotAllowASecondTryAgain() {
        // I-305 (audit A-5): "trying" looked at the newest sent entry. A quick status the device took after the Try
        // again probe hid the probe, so Try again could be tapped again before the first one had an answer.
        val h = GroupHarness()
        h.sent("One", total = 2, delivered = 0, final = true)
        h.sent("Two", total = 2, delivered = 0, final = true)
        h.sent("One", total = 2, delivered = 0, final = false)  // the Try again probe, still on its way
        assertTrue(h.pause().trying)
        h.sent(help, total = 2, delivered = 0, final = false)   // a quick status the device took after it
        val pause = h.pause()
        assertTrue(pause.paused)
        assertTrue(pause.trying, "the probe is still out")
        assertFalse(h.session.sendText(GROUP, "One"), "one Try again at a time")
    }

    @Test
    fun groupLateAcknowledgementOfAnOlderMessageLiftsThePause() {
        val h = GroupHarness()
        h.sent("One", total = 2)
        val one = h.number
        h.sent("Two", total = 2, delivered = 0, final = true)
        h.sent("Three", total = 2, delivered = 0, final = true)
        assertTrue(h.pause().paused)
        h.store.delivery(CompanionGroupDelivery(GROUP, one, 2, 0, delivered = 1), GROUP, one)
        assertFalse(h.pause().paused)
        h.sent("Four", total = 2, failed = 2)
        assertFalse(h.pause().paused, "the earlier silence no longer counts")
        h.sent("Five", total = 2, failed = 2)
        assertTrue(h.pause().paused, "new silence does")
    }

    @Test
    fun groupMessageFromAnyMemberLiftsThePauseAndARestartClearsIt() {
        val h = GroupHarness()
        h.sent("One", total = 3, failed = 3)
        h.sent("Two", total = 3, failed = 3)
        assertTrue(h.pause().paused)
        h.store.restarted(4u)
        assertNotNull(h.store.received(4u, 1u, GROUP, "0102030405060708", 1u, "Back in range", 0, false))
        assertFalse(h.pause().paused)

        h.sent("Three", total = 3, failed = 3)
        h.sent("Four", total = 3, failed = 3)
        assertTrue(h.pause().paused)
        // Group history lives in the app's memory: a new process starts unpaused.
        assertFalse(V1GroupChatRules.pause(V1GroupChatStore().messages).paused)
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

    private class GroupHarness {
        val store = V1GroupChatStore { 1_000L }
        var exchange = 0u
        var number = 0u
        val session = BleGroupMessageSession(store, isCurrent = { true }, allocate = { ++exchange },
            send = { _, _ -> true }, changed = {})

        fun sent(text: String, total: Int, delivered: Int = 0, failed: Int = 0, final: Boolean = false) {
            val d = CompanionGroupDelivery(GROUP, ++number, total, 0, delivered, failed)
            store.sent(GROUP, text, d)
            if (final) store.delivery(null, GROUP, number) else store.delivery(d, GROUP, number)
        }

        fun pause() = V1GroupChatRules.pause(store.messages.filter { it.groupId == GROUP })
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
        const val GROUP = 5uL
        const val OTHER_GROUP = 6uL
    }
}
