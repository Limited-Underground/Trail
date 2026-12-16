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

    // ---- Chats outside a group (F9) ----

    @Test
    fun directChatPausesAfterTwoUnansweredAndTryAgainResendsTheSameMessage() {
        val d = DirectHarness()
        val one = d.send("One")
        d.delivery(one, CompanionDirectDelivery.UNCONFIRMED)
        assertFalse(d.model.pause(alice).paused)
        val two = d.send("Two")
        d.delivery(two, CompanionDirectDelivery.FAILED)
        assertEquals(V1SendPauseState(paused = true, trying = false, retryText = "One"), d.model.pause(alice))
        assertEquals(d.model.pause(alice), V1DirectChatPause.of(d.model.messages(alice)), "the screen reads the same")

        assertNull(d.model.send(alice, "On my way"))
        // D-309 (I-354): Try again is the oldest unanswered text.
        assertNull(d.model.send(alice, "Two"))
        val retry = assertNotNull(d.model.send(alice, "One") as? CompanionDirectCommand.Send)
        assertEquals(one, retry.text.messageId, "same id: the other phone shows it once (D-264)")
        assertEquals(2, d.model.messages(alice).count { it.outgoing }, "no new message")
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        assertTrue(d.model.pause(alice).trying)
        assertNull(d.model.send(alice, "One"), "one Try again at a time")

        d.delivery(one, CompanionDirectDelivery.DELIVERED)
        assertFalse(d.model.pause(alice).paused, "its acknowledgement lifts the pause")
    }

    @Test
    fun directChatNeedAssistanceAlwaysGoesAndAMessageFromThemLiftsThePause() {
        val d = DirectHarness()
        d.delivery(d.send("One"), CompanionDirectDelivery.UNCONFIRMED)
        d.delivery(d.send("Two"), CompanionDirectDelivery.UNCONFIRMED)
        assertTrue(d.model.pause(alice).paused)
        val urgent = assertNotNull(d.model.send(alice, help) as? CompanionDirectCommand.Send)
        assertEquals(help, urgent.text.text)
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        assertTrue(d.model.pause(alice).paused, "a message still on its way changes nothing")

        d.model.onResult(CompanionDirectResult.Received(CompanionDirectText(0, GENERATION, 1u, "I'm here"), 77u))
        assertFalse(d.model.pause(alice).paused)
    }

    @Test
    fun directChatLateAcknowledgementOfAnOlderMessageLiftsThePause() {
        val d = DirectHarness()
        // No one-at-a-time rule here: all three go before any answer, then all three are unanswered.
        val one = d.send("One")
        val two = d.send("Two")
        val three = d.send("Three")
        d.delivery(one, CompanionDirectDelivery.UNCONFIRMED)
        d.delivery(two, CompanionDirectDelivery.UNCONFIRMED)
        d.delivery(three, CompanionDirectDelivery.FAILED)
        assertTrue(d.model.pause(alice).paused)
        // The D-264 resend of the first one is collected: the other device can be reached.
        d.delivery(one, CompanionDirectDelivery.COLLECTED)
        assertFalse(d.model.pause(alice).paused)
        assertTrue(d.model.send(alice, "Four") != null)
    }

    @Test
    fun directChatTryAgainAfterTheResendWindowKeepsTheIdAndGoesOnce() {
        val d = DirectHarness()
        val one = d.send("One")
        d.delivery(one, CompanionDirectDelivery.UNCONFIRMED)
        val two = d.send("Two")
        d.delivery(two, CompanionDirectDelivery.UNCONFIRMED)
        d.now += DIRECT_RESEND_WINDOW_MILLIS
        assertNull(d.model.resendDue(alice))
        assertTrue(d.model.messages(alice).all { !it.outgoing || it.gaveUp })
        assertEquals("One", d.model.pause(alice).retryText, "the oldest (D-309)")

        val retry = assertNotNull(d.model.send(alice, "One") as? CompanionDirectCommand.Send)
        assertEquals(one, retry.text.messageId)
        assertNull(d.model.send(alice, "One"), "not again while the first copy waits for the device")
        assertEquals(2, d.model.messages(alice).count { it.outgoing }, "never a new message")
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        assertTrue(d.model.pause(alice).trying)
        assertNull(d.model.send(alice, "One"))
        assertNull(d.model.resendDue(alice), "the resend timer adds no copy")
        d.delivery(one, CompanionDirectDelivery.UNCONFIRMED)
        assertFalse(d.model.pause(alice).trying)
        assertEquals(one, (d.model.send(alice, "One") as CompanionDirectCommand.Send).text.messageId)
    }

    @Test
    fun directChatTimerResendAndTryAgainNeverPutTwoCopiesInFlight() {
        val d = DirectHarness()
        val one = d.send("One")
        d.delivery(one, CompanionDirectDelivery.UNCONFIRMED)
        d.now += 30_000L
        val two = d.send("Two")
        d.delivery(two, CompanionDirectDelivery.FAILED)
        // The first one's timer copy goes and is unanswered again; its next copy is two minutes away.
        d.now += 30_000L
        assertEquals(one, (d.model.resendDue(alice) as CompanionDirectCommand.Send).text.messageId)
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        assertTrue(d.model.pause(alice).trying)
        d.delivery(one, CompanionDirectDelivery.UNCONFIRMED)
        // The second one's own minute is up, but the first has not reached the other device: it waits (I-351).
        d.now += 30_000L
        assertNull(d.model.resendDue(alice), "the newer text never goes before the older one")
        assertFalse(d.model.pause(alice).trying)
        // Try again (D-276) is the person's choice: the oldest once (D-309); before the device answers it adds no copy.
        assertNull(d.model.send(alice, "Two"), "the newer text is not Try again")
        assertEquals(one, (d.model.send(alice, "One") as CompanionDirectCommand.Send).text.messageId)
        assertNull(d.model.send(alice, "One"), "the Try again copy waits for the device")
        assertNull(d.model.resendDue(alice), "nor does the timer")
        assertTrue(d.model.send(alice, ok) != null, "a quick status still goes")
    }

    @Test
    fun directChatRefusalsByThisDeviceAndNewKeysAreHandled() {
        val d = DirectHarness()
        // Busy: the device didn't take it, nothing went on air.
        d.model.send(alice, "One")
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.BUSY))
        d.model.send(alice, "Two")
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.REFUSED))
        assertFalse(d.model.pause(alice).paused)

        // New keys while two were still on their way: the device can't answer for them any more.
        val three = d.send("Three")
        val four = d.send("Four")
        d.model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, GENERATION + 1uL, alice))
        assertTrue(d.model.pause(alice).paused)
        assertTrue(d.model.messages(alice).filter { it.messageId == three || it.messageId == four }.all { it.missedAck })

        // A D-264 resend that reaches the other device lifts it like any acknowledgement.
        d.model.onResult(CompanionDirectResult.Delivery(0, GENERATION + 1uL, four, CompanionDirectDelivery.COLLECTED))
        assertFalse(d.model.pause(alice).paused)
    }

    @Test
    fun directChatBenchSequenceWithTheOtherDeviceOffPausesAfterAMinute() {
        // I-320, 2026-12-11 bench: the other device was off. The first text ended "Not confirmed yet" (the device could
        // no longer answer for it); the second, and every copy after it, was refused as busy because the device was
        // still sending ("Your device is still sending"). Only the first counted, so the pause never came.
        val d = DirectHarness()
        val one = d.send("One")
        d.model.deliveryUnknown(alice, one)
        val two = assertNotNull(d.model.send(alice, "Two") as? CompanionDirectCommand.Send).text.messageId
        d.busy()
        assertEquals(listOf("Not confirmed yet. Trying again.", "Not delivered yet. Trying again."),
            d.model.messages(alice).map(V1DirectChatRules::deliveryText), "what the Note20 showed")
        var seconds = 0
        while (seconds < 55) {
            d.now += DIRECT_BUSY_RETRY_MILLIS; seconds += 5
            // I-351: the busy one waits behind the first, which has not reached the other device either.
            assertNull(d.model.resendDue(alice), "after $seconds s: nothing goes before the first one's own copy")
            d.model.noteUnanswered(alice)
            assertFalse(d.model.pause(alice).paused, "after $seconds s: a short busy spell says nothing yet")
        }
        d.now += DIRECT_BUSY_RETRY_MILLIS
        // The first one's D-264 copy is due; the device refuses it as busy as well.
        assertEquals(one, (d.model.resendDue(alice) as CompanionDirectCommand.Send).text.messageId)
        d.busy()
        d.model.noteUnanswered(alice)
        assertEquals(V1SendPauseState(paused = true, trying = false, retryText = "One"), d.model.pause(alice))
        assertNull(d.model.send(alice, "On my way"))
        assertNotNull(d.model.send(alice, help), "Need assistance still goes")
    }

    @Test
    fun directChatPausesWhenTheDeviceKeepsTheFirstQueuedAndRefusesTheRest() {
        // I-320/I-322: a device that never ends an unanswered text (fixed in firmware separately) keeps reporting it
        // queued and refuses everything after it as busy.
        val d = DirectHarness()
        val one = d.send("One")
        d.model.send(alice, "Two")
        d.busy()
        repeat(12) { tick ->
            d.now += DIRECT_BUSY_RETRY_MILLIS
            d.delivery(one, CompanionDirectDelivery.QUEUED)
            // I-351: the second waits behind the first, which the device still has on its way, until the device has
            // kept that one queued for a whole minute.
            if (tick < 11) assertNull(d.model.resendDue(alice)) else { assertNotNull(d.model.resendDue(alice)); d.busy() }
            d.model.noteUnanswered(alice)
            assertEquals(tick == 11, d.model.pause(alice).paused, "paused once both waited a minute")
        }
        // The device still calls the first one queued: it is still trying, so Try again has nothing to add.
        assertEquals(V1SendPauseState(paused = true, trying = true, retryText = "One"), d.model.pause(alice))
        assertEquals(CompanionDirectDelivery.QUEUED, d.model.messages(alice).first().delivery, "shown as the device says")
        // A late acknowledgement still lifts it, and the minute of the one still held back starts again.
        d.delivery(one, CompanionDirectDelivery.DELIVERED)
        assertFalse(d.model.pause(alice).paused)
        d.model.noteUnanswered(alice)
        assertFalse(d.model.messages(alice).last().missedAck)
    }

    @Test
    fun directChatShortBusySpellsAndPromptAnswersNeverCount() {
        val d = DirectHarness()
        // Busy for a few seconds (a receipt on its way), then taken and acknowledged.
        val one = assertNotNull(d.model.send(alice, "One") as? CompanionDirectCommand.Send).text.messageId
        d.busy()
        d.now += DIRECT_BUSY_RETRY_MILLIS
        assertNotNull(d.model.resendDue(alice))
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        d.now += 50_000L
        d.model.noteUnanswered(alice)
        assertFalse(d.model.messages(alice).single().missedAck, "taken 50 s ago: still within its minute")
        d.delivery(one, CompanionDirectDelivery.COLLECTED)
        d.now += DIRECT_NO_ANSWER_MILLIS
        d.model.noteUnanswered(alice)
        assertFalse(d.model.messages(alice).single().missedAck, "acknowledged texts never count")

        // Held back 55 s, then taken: the held time ends when the device takes it.
        val two = assertNotNull(d.model.send(alice, "Two") as? CompanionDirectCommand.Send).text.messageId
        d.busy()
        repeat(10) {
            d.now += DIRECT_BUSY_RETRY_MILLIS
            assertEquals(two, (d.model.resendDue(alice) as CompanionDirectCommand.Send).text.messageId)
            d.busy()
        }
        d.now += DIRECT_BUSY_RETRY_MILLIS
        assertNotNull(d.model.resendDue(alice))
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        d.now += 30_000L
        d.model.noteUnanswered(alice)
        val held = d.model.messages(alice).single { it.messageId == two }
        assertFalse(held.missedAck)
        assertEquals(1, held.attempts, "busy refusals are not copies: its D-264 wait starts at one minute")
        assertEquals(d.now - 30_000L + DIRECT_RESEND_FIRST_MILLIS, held.nextAttemptMillis)
    }

    @Test
    fun directChatHeldQuickStatusGoesBeforeOtherTexts() {
        // I-322: when the device frees up, Need assistance is the first thing it takes.
        val d = DirectHarness()
        d.model.send(alice, "One"); d.busy()
        d.model.send(alice, "Two"); d.busy()
        val urgent = assertNotNull(d.model.send(alice, help) as? CompanionDirectCommand.Send).text.messageId
        d.busy()
        repeat(4) {
            d.now += DIRECT_BUSY_RETRY_MILLIS
            assertEquals(urgent, (d.model.resendDue(alice) as CompanionDirectCommand.Send).text.messageId)
            d.busy()
        }
        d.now += DIRECT_BUSY_RETRY_MILLIS
        assertEquals(urgent, (d.model.resendDue(alice) as CompanionDirectCommand.Send).text.messageId)
        d.model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
        assertEquals("One", (d.model.resendDue(alice) as CompanionDirectCommand.Send).text.text, "then the others, oldest first")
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

    private val alice = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() })

    private inner class DirectHarness {
        var now = 1_000L
        val model = V1DirectConversations(nowMillis = { now }, firstMessageId = 100u)

        init {
            model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, GENERATION, alice))
        }

        /** A sent message the device took; returns its id. */
        fun send(text: String): UInt {
            val command = assertNotNull(model.send(alice, text) as? CompanionDirectCommand.Send)
            model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.OK))
            return command.text.messageId
        }

        fun delivery(id: UInt, phase: CompanionDirectDelivery) =
            model.onResult(CompanionDirectResult.Delivery(0, GENERATION, id, phase))

        /** The device refused the copy just sent: it is still sending ("Your device is still sending"). */
        fun busy() = model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, CompanionDirectStatus.BUSY))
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
        const val GENERATION = 9uL
    }
}
