package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import java.nio.ByteBuffer
import java.nio.ByteOrder
import io.github.nbjelanovic.otprotocol.CompanionFeature
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** Task 6: the phone side of chats outside a group over the protected board connection (OTDC v1). */
class BleDirectSessionTest {
    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val scope = ByteArray(32) { (it + 0x41).toByte() }
    private val binding = CompanionDirectBinding(peer, scope)

    private class Harness(code: Int = 123456, proof: Boolean = true) {
        var now = 1_000L
        // A-10: the elapsed clock (resends) moves with the test's clock.
        val store = V1DirectChatStore { now }.also { it.elapsedMillis = { now } }
        val sent = mutableListOf<Pair<UInt, CompanionDirectCommand>>()
        val received = mutableListOf<V1DirectMessage>()
        var current = true
        var writes = true
        /** I-563: the device said it can send an urgent text before the ones it holds. */
        var sendFirst = false
        /** Times the session told the screen its state changed. */
        var changes = 0
        /** I-330: the checks that turned a Send away, by name. */
        val refused = mutableListOf<V1DirectSendGuard>().also { list -> store.sendRefused = { list += it } }
        private var next = 1u
        val session = BleDirectSession(store, { current }, { next++ }, { id, bytes ->
            check(sent.size < 20_000) { "never ends, last ${sent.takeLast(5)}" }  // a loop in a test fails instead of hanging
            sent += id to checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); writes
        }, { changes++ }, { _, m -> received += m }, { code }, { (proof && it == CompanionFeature.CODE_PROOF) || (sendFirst && it == CompanionFeature.SEND_FIRST) })

        val last get() = sent.last()
        fun answer(payload: ByteArray) = assertTrue(session.receive(last.first, payload))
        /** Answer every queued read: empty conversations and no blocked devices. */
        fun drainReads(conversations: Map<Int, ByteArray> = emptyMap()) {
            while (session.waiting) {
                assertTrue(session.poll())
                when (val c = last.second) {
                    is CompanionDirectCommand.Read -> answer(conversations[c.slot] ?: readEmpty(c.slot))
                    is CompanionDirectCommand.ReadBlocked -> answer(blocked(c.slot, null))
                    else -> error("unexpected $c")
                }
            }
        }
    }

    @Test
    fun connectReadsChatsAndBlockedDevicesThenMarksAvailable() {
        val h = Harness()
        h.session.connected()
        assertNull(h.store.available)
        h.drainReads()
        assertEquals(8, h.sent.count { it.second is CompanionDirectCommand.Read })
        assertEquals(16, h.sent.count { it.second is CompanionDirectCommand.ReadBlocked })
        assertEquals(true, h.store.available)
        assertNull(h.session.pollDelayMillis(), "nothing to ask about without chats or an invitation")
    }

    @Test
    fun deviceWithoutChatsStopsAsking() {
        val h = Harness()
        h.session.connected()
        assertTrue(h.session.poll())
        h.answer(plain(CompanionDirectOperation.READ, CompanionDirectStatus.UNAVAILABLE))
        assertEquals(false, h.store.available)
        assertFalse(h.session.waiting)
        assertFalse(h.session.poll())
        assertFalse(h.session.submit(V1DirectAction.StartChat))
    }

    @Test
    fun startShowsCodeThenReviewAcceptFinishAndReadsTheNewChat() {
        val h = Harness(code = 482913)
        h.session.connected(); h.drainReads()
        assertTrue(h.session.submit(V1DirectAction.StartChat))
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.START, 482913), h.last.second)
        assertTrue(h.session.state().busy)
        h.answer(plain(CompanionDirectOperation.BEGIN))
        val waiting = assertIs<V1DirectInvite.Waiting>(h.store.model.invite)
        assertEquals(482913, waiting.code)
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())

        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Review, h.last.second)
        h.answer(plain(CompanionDirectOperation.REVIEW, CompanionDirectStatus.BUSY))
        assertIs<V1DirectInvite.Waiting>(h.store.model.invite)
        assertTrue(h.session.poll())
        h.answer(bindingResult(CompanionDirectOperation.REVIEW))
        assertIs<V1DirectInvite.Review>(h.store.model.invite)

        // I-539: the code is proven, so the app accepts by itself.
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Accept(binding), h.last.second)
        h.answer(plain(CompanionDirectOperation.ACCEPT))
        assertTrue(h.session.waiting, "Finish goes out at once")
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Finish(binding), h.last.second)
        h.answer(plain(CompanionDirectOperation.FINISH, CompanionDirectStatus.BUSY))
        assertIs<V1DirectInvite.Finishing>(h.store.model.invite)
        assertTrue(h.session.poll())
        h.answer(plain(CompanionDirectOperation.FINISH))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.CONNECTED, binding), h.store.model.invite)
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.ACCEPTED, 0uL)))
        assertEquals(1, h.session.state().chats.size)
        assertFalse(h.session.state().chats.single().conversation.composerEnabled)
        assertTrue(h.session.submit(V1DirectAction.DismissOutcome))
        assertEquals(V1DirectInvite.None, h.store.model.invite)
    }

    @Test
    fun enterCodeUsesJoinAndARefusedBeginExplainsBoardPair() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        assertTrue(h.session.submit(V1DirectAction.EnterCode(654321)))
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.JOIN, 654321), h.last.second)
        h.answer(plain(CompanionDirectOperation.BEGIN, CompanionDirectStatus.REFUSED))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.REFUSED), h.store.model.invite)
        assertTrue(V1DirectChatRules.outcomeText(V1DirectOutcome.REFUSED).contains("Pair two boards"))
    }

    @Test
    fun anAcceptRefusedAfterTheAttemptEndedNeverSaysPairTwoBoards() {
        // 2026-12-17 night bench (step 7): the attempt ended on the device (it ran out of time, or the other side
        // stopped) and the Accept was refused; the phone said "Pair two boards", which only a refused Begin means.
        val h = Harness()
        h.session.connected(); h.drainReads()
        assertTrue(h.session.submit(V1DirectAction.EnterCode(654321))); h.answer(plain(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll()); h.answer(bindingResult(CompanionDirectOperation.REVIEW))
        assertIs<V1DirectInvite.Review>(h.store.model.invite)
        assertTrue(h.session.poll())
        h.answer(plain(CompanionDirectOperation.ACCEPT, CompanionDirectStatus.REFUSED))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.ENDED_EARLY), h.store.model.invite)
        val text = V1DirectChatRules.outcomeText(V1DirectOutcome.ENDED_EARLY)
        assertFalse(text.contains("Pair two boards"))
        assertTrue(text.contains("ran out of time"))
        // A refusal that means something else keeps its own words.
        assertEquals("The code ran out of time. Start again with a new code.", V1DirectChatRules.outcomeText(V1DirectOutcome.EXPIRED))
    }

    @Test
    fun withoutTheProofNoChatByCodeIsBegunOrAccepted() {
        // I-539: a device that cannot prove the code would name whoever answered it.
        for (action in listOf(V1DirectAction.StartChat, V1DirectAction.EnterCode(654321))) {
            val h = Harness(proof = false)
            h.session.connected(); h.drainReads()
            val before = h.sent.size
            assertFalse(h.session.submit(action))
            assertFalse(h.session.poll())
            assertEquals(before, h.sent.size, "nothing went to the device")
            assertEquals(V1DirectInvite.Ended(V1DirectOutcome.NEEDS_UPDATE), h.store.model.invite)
        }
        assertTrue("your device needs an update" in V1DirectChatRules.outcomeText(V1DirectOutcome.NEEDS_UPDATE).lowercase())
    }

    @Test
    fun aCodeThatIsNotProvenIsNeverAccepted() {
        for ((status, outcome) in listOf(CompanionDirectStatus.WRONG_CODE to V1DirectOutcome.WRONG_CODE,
            CompanionDirectStatus.OTHER_NEEDS_UPDATE to V1DirectOutcome.OTHER_NEEDS_UPDATE)) {
            val h = Harness()
            h.session.connected(); h.drainReads()
            h.session.submit(V1DirectAction.EnterCode(654321)); h.answer(plain(CompanionDirectOperation.BEGIN))
            h.session.poll(); h.answer(plain(CompanionDirectOperation.REVIEW, status))
            assertEquals(V1DirectInvite.Ended(outcome), h.store.model.invite)
            assertFalse(h.session.poll())
            assertTrue(h.sent.none { it.second is CompanionDirectCommand.Accept })
        }
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.session.submit(V1DirectAction.EnterCode(654321))
        h.answer(plain(CompanionDirectOperation.BEGIN, CompanionDirectStatus.TRY_LATER))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.TRY_LATER), h.store.model.invite)
        // The other device can also find out after this phone's Accept.
        h.session.submit(V1DirectAction.EnterCode(654321)); h.answer(plain(CompanionDirectOperation.BEGIN))
        h.session.poll(); h.answer(bindingResult(CompanionDirectOperation.REVIEW))
        h.session.poll(); h.answer(plain(CompanionDirectOperation.ACCEPT))
        h.session.poll(); h.answer(plain(CompanionDirectOperation.FINISH, CompanionDirectStatus.WRONG_CODE))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.WRONG_CODE), h.store.model.invite)
    }

    @Test
    fun blockingADeviceRereadsBlocked() {
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 4uL)))
        assertTrue(h.session.submit(V1DirectAction.Block(binding)))
        assertEquals(CompanionDirectCommand.Block(binding), h.last.second)
        h.answer(plain(CompanionDirectOperation.BLOCK))
        val before = h.sent.size
        while (h.session.waiting) {
            h.session.poll()
            when (val c = h.last.second) {
                is CompanionDirectCommand.Read -> h.answer(readEmpty(c.slot))
                is CompanionDirectCommand.ReadBlocked -> h.answer(blocked(c.slot, if (c.slot == 0) peer else null))
                else -> error("unexpected")
            }
        }
        assertTrue(h.sent.size - before >= 24)
        val listed = h.session.state().blocked.single()
        assertTrue(listed.peer.contentEquals(peer))
        assertTrue(h.session.submit(V1DirectAction.Unblock(listed)))
        assertIs<CompanionDirectCommand.Unblock>(h.last.second)
    }

    @Test
    fun readyChatSendsPollsTextsAndDeliveryAndNotifiesOnce() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(2 to readResult(2, CompanionDirectState.READY, 7uL)))
        val chat = h.session.state().chats.single()
        assertTrue(chat.conversation.composerEnabled)
        assertEquals(DIRECT_POLL_MILLIS, h.session.pollDelayMillis())

        assertFalse(h.session.submit(V1DirectAction.Send(binding, " ")), "blank refused on the phone")
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "hello B")))
        val send = assertIs<CompanionDirectCommand.Send>(h.last.second)
        assertEquals(2, send.text.slot); assertEquals(7uL, send.text.generation)
        h.answer(plain(CompanionDirectOperation.SEND))
        assertEquals(CompanionDirectDelivery.QUEUED, h.store.model.messages(binding).single().delivery)

        // Received and delivery take turns.
        val asked = mutableListOf<CompanionDirectOperation>()
        fun answer() = when (val c = h.last.second) {
            is CompanionDirectCommand.PollReceived -> { asked += CompanionDirectOperation.RECEIVED
                if (c.after == 0u) h.answer(text(2, 7uL, 1u, "hello A")) else h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)) }
            is CompanionDirectCommand.PollDelivery -> { asked += CompanionDirectOperation.DELIVERY
                h.answer(delivery(2, 7uL, c.messageId, CompanionDirectDelivery.DELIVERED)) }
            is CompanionDirectCommand.PollLocation -> h.answer(plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY))
            is CompanionDirectCommand.Collected -> h.answer(plain(CompanionDirectOperation.COLLECTED))
            is CompanionDirectCommand.Read -> h.answer(readResult(c.slot, if (c.slot == 2) CompanionDirectState.READY else CompanionDirectState.EMPTY, if (c.slot == 2) 7uL else 0uL))
            else -> error("unexpected $c")
        }
        repeat(4) {
            assertTrue(h.session.poll()); answer()
            // What the turn still asks follows at once (I-527); it ends.
            var follow = 0
            while (h.session.waiting) { assertTrue(++follow < 50); assertTrue(h.session.poll()); answer() }
        }
        assertTrue(CompanionDirectOperation.RECEIVED in asked && CompanionDirectOperation.DELIVERY in asked)
        val messages = h.store.model.messages(binding)
        assertEquals(listOf("hello B", "hello A"), messages.map { it.text })
        assertEquals(CompanionDirectDelivery.DELIVERED, messages.first().delivery)
        assertEquals(listOf("hello A"), h.received.map { it.text }, "one notification per new text")
    }

    @Test
    fun unansweredSendIsNotRepeatedAtOnceButGoesAgainLaterWithTheSameId() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "are you there")))
        h.session.lost(h.last.first)
        assertEquals(CompanionDirectDelivery.UNCONFIRMED, h.store.model.messages(binding).single().delivery)
        assertTrue(h.session.state().notice!!.contains("didn't confirm"))
        val sends = h.sent.count { it.second is CompanionDirectCommand.Send }
        repeat(3) { if (h.session.poll()) h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)) }
        assertEquals(sends, h.sent.count { it.second is CompanionDirectCommand.Send })
        // D-264: a minute later it goes again by itself, same id, and says nothing on screen.
        val first = h.sent.last { it.second is CompanionDirectCommand.Send }.second as CompanionDirectCommand.Send
        h.store.notice = null
        h.now += DIRECT_RESEND_FIRST_MILLIS
        assertTrue(h.session.poll())
        val again = assertIs<CompanionDirectCommand.Send>(h.last.second)
        assertEquals(first.text.messageId, again.text.messageId)
        h.answer(plain(CompanionDirectOperation.SEND, CompanionDirectStatus.BUSY))
        assertNull(h.session.state().notice, "an automatic copy shows no notice")
        assertEquals(CompanionDirectDelivery.UNCONFIRMED, h.store.model.messages(binding).single().delivery)
    }

    @Test
    fun receiptForATextThatCameAgainGoesBeforeOtherPollsAndNotifiesOnce() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        fun step(answer: (CompanionDirectCommand) -> ByteArray) { assertTrue(h.session.poll()); h.answer(answer(h.last.second)) }
        // Wait for the first received poll.
        while (true) {
            assertTrue(h.session.poll())
            val c = h.last.second
            if (c is CompanionDirectCommand.PollReceived) { h.answer(text(0, 3uL, 1u, "hi", 900u)); break }
            h.answer(when (c) {
                is CompanionDirectCommand.PollLocation -> plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
                is CompanionDirectCommand.Read -> readResult(c.slot, if (c.slot == 0) CompanionDirectState.READY else CompanionDirectState.EMPTY, if (c.slot == 0) 3uL else 0uL)
                else -> error("unexpected $c")
            })
        }
        // I-527: the receipt goes at once, then more is asked for; the same text came again under a new serial.
        step { assertEquals(CompanionDirectCommand.Collected(0, 3uL, 900u), it); plain(CompanionDirectOperation.COLLECTED, CompanionDirectStatus.BUSY) }
        step { assertIs<CompanionDirectCommand.PollReceived>(it); text(0, 3uL, 2u, "hi", 900u) }
        step { assertIs<CompanionDirectCommand.PollReceived>(it); plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY) }
        assertEquals(listOf("hi"), h.received.map { it.text }, "one notification")
        assertEquals(1, h.store.model.messages(binding).size)
        // A busy board is asked again after a short pause; other polls run meanwhile.
        fun other(c: CompanionDirectCommand) = when (c) {
            is CompanionDirectCommand.PollLocation -> plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.PollReceived -> plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
            else -> error("unexpected $c")
        }
        step { assertTrue(it !is CompanionDirectCommand.Collected, "paused"); other(it) }
        h.now += DIRECT_BUSY_RETRY_MILLIS
        while (true) {
            assertTrue(h.session.poll())
            val c = h.last.second
            if (c is CompanionDirectCommand.Collected) { assertEquals(CompanionDirectCommand.Collected(0, 3uL, 900u), c); h.answer(plain(CompanionDirectOperation.COLLECTED)); break }
            h.answer(other(c))
        }
        assertNull(h.store.model.pollCollected(binding))
    }

    /**
     * I-527: a board with one Ready chat, asked at the app's own pace. Each request takes [requestMillis]; what a turn
     * still asks goes at once, as the runtime does it.
     */
    private inner class Paced(private val requestMillis: Long = 120L) {
        val h = Harness()
        val asked = mutableListOf<Pair<Long, CompanionDirectCommand>>()
        /** Texts the board holds for this phone: serial (also the sender's id), and when it got them. */
        val inbox = mutableListOf<Pair<UInt, Long>>()
        /** When the other phone has collected this phone's texts; null: not yet. */
        var collectedAt: Long? = null
        val receipts = mutableMapOf<UInt, Long>()
        /** When all of this phone's texts first showed Delivered, to the request. */
        var shownAt: Long? = null

        init {
            h.store.startReads = true  // as the service sets it
            h.session.connected()
            h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        }

        fun answer() {
            h.now += requestMillis
            val c = h.last.second
            asked += h.now to c
            h.answer(when (c) {
                is CompanionDirectCommand.Read -> if (c.slot == 0) readResult(0, CompanionDirectState.READY, 3uL) else readEmpty(c.slot)
                is CompanionDirectCommand.Send -> plain(CompanionDirectOperation.SEND)
                is CompanionDirectCommand.PollDelivery -> delivery(0, 3uL, c.messageId, collectedAt.let {
                    if (it != null && h.now >= it) CompanionDirectDelivery.COLLECTED else CompanionDirectDelivery.DELIVERED })
                is CompanionDirectCommand.PollReceived -> inbox.firstOrNull { it.first > c.after && it.second <= h.now }
                    ?.let { text(0, 3uL, it.first, "text ${it.first}", it.first) }
                    ?: plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
                is CompanionDirectCommand.Collected -> { receipts[c.messageId] = h.now; plain(CompanionDirectOperation.COLLECTED) }
                is CompanionDirectCommand.PollLocation -> position(0, 3uL, ageSeconds = 5u)
                CompanionDirectCommand.ReadStart -> plain(CompanionDirectOperation.START, CompanionDirectStatus.BUSY)
                is CompanionDirectCommand.ReadRequest -> plain(CompanionDirectOperation.REQUESTS, CompanionDirectStatus.BUSY)
                else -> error("unexpected $c")
            })
            val sent = h.store.model.messages(binding).filter { it.outgoing }
            if (shownAt == null && sent.isNotEmpty() && sent.all { it.delivery == CompanionDirectDelivery.COLLECTED }) shownAt = h.now
        }

        /** When the runtime's timer next asks (0: not set yet). It is set as soon as a poll's first request is out. */
        private var timer = 0L
        private var steps = 0
        private fun delay() = checkNotNull(h.session.pollDelayMillis())
        /** A mistake in a test or in the session fails here instead of running for ever. */
        private fun count() = check(++steps <= 20_000) { "never ends: $steps steps, last ${asked.takeLast(5)}" }

        /** The timer fired: one poll, then what its turn still asks. One that fires meanwhile asks once more. */
        private fun fire() {
            var due = true
            var first = true
            while (due || h.session.waiting) {
                count()
                due = false
                val out = h.session.poll()
                if (first) { timer = h.now + delay(); first = false }
                if (!out) return
                answer()
                if (timer <= h.now) { due = true; timer = h.now + delay() }
            }
        }

        /** Runs at the app's own pace until [end]; the clock is at [end] or, in the middle of a turn, just past it. */
        fun runUntil(end: Long) {
            if (timer == 0L) timer = h.now + delay()
            while (timer < end) { h.now = maxOf(h.now, timer); fire() }
            h.now = maxOf(h.now, end)
        }
    }

    @Test
    fun aCollectedTextShowsDeliveredWithinSeconds() {
        // I-527 (2026-12-23 bench): the board had both receipts, and the phone showed the second more than 25 s later.
        val waits = (0L until 30_000L step 700L).map { offset ->
            val p = Paced()
            assertTrue(p.h.session.submit(V1DirectAction.Send(binding, "R1"))); p.answer()
            val collected = p.h.now + 20_000L + offset
            p.collectedAt = collected
            p.runUntil(collected + 60_000L)
            checkNotNull(p.shownAt) { "not shown within a minute" } - collected
        }
        assertTrue(waits.max() <= 8_000L, "at worst ${waits.max()} ms: $waits")
    }

    @Test
    fun textsWaitingOnTheDeviceAreReadAndTheirReceiptsGoTogether() {
        val p = Paced()
        val at = p.h.now + 10_000L
        (1u..3u).forEach { p.inbox += it to at }
        p.runUntil(at + 8_000L)
        assertEquals(setOf(1u, 2u, 3u), p.receipts.keys, "read and reported within 8 s")
        assertTrue(p.receipts.values.max() - p.receipts.values.min() < 1_000L, "one after the other, at once: ${p.receipts}")
        val turn = p.asked.map { it.second }.dropWhile { it !is CompanionDirectCommand.Collected }.take(5)
        assertEquals(listOf(true, false, true, false, true), turn.map { it is CompanionDirectCommand.Collected }, "$turn")
        assertEquals(listOf("text 1", "text 2", "text 3"), p.h.received.map { it.text })
    }

    @Test
    fun textTurnsLeaveTheRoutineReadsTheirShare() {
        // Texts keep coming and one sent text is never collected, for two minutes.
        val p = Paced()
        assertTrue(p.h.session.submit(V1DirectAction.Send(binding, "R1"))); p.answer()
        val start = p.h.now
        (1u..60u).forEach { p.inbox += it to start + it.toLong() * 2_000L }
        p.runUntil(start + 120_000L)
        fun longestGap(match: (CompanionDirectCommand) -> Boolean): Long {
            val times = listOf(start) + p.asked.filter { match(it.second) }.map { it.first } + (start + 120_000L)
            return times.zipWithNext { a, b -> b - a }.max()
        }
        val location = longestGap { it is CompanionDirectCommand.PollLocation }
        val begin = longestGap { it is CompanionDirectCommand.ReadStart }
        val chat = longestGap { it == CompanionDirectCommand.Read(0) }
        val received = longestGap { it is CompanionDirectCommand.PollReceived }
        val delivery = longestGap { it is CompanionDirectCommand.PollDelivery }
        assertTrue(location <= 15_000L, "position every $location ms at worst")
        assertTrue(begin <= 15_000L, "the device's start every $begin ms at worst")
        assertTrue(chat <= 40_000L, "the chats every $chat ms at worst")
        assertTrue(received <= 8_000L, "new texts every $received ms at worst")
        assertTrue(delivery <= 8_000L, "delivery every $delivery ms at worst")
    }

    @Test
    fun everyUncollectedTextOfEveryChatIsAskedAbout() {
        // One text the other person never collects must not hide the others, in its chat or in another one.
        val h = Harness()
        val other = CompanionDirectBinding(ByteArray(32) { (it + 0x71).toByte() }, scope)
        fun chat(slot: Int) = readResult(slot, CompanionDirectState.READY, 3uL).also {
            if (slot == 1) other.peer.copyInto(it, 20)
        }
        h.session.connected()
        h.drainReads(mapOf(0 to chat(0), 1 to chat(1)))
        fun answer() {
            check(h.sent.size < 2_000) { "never ends" }
            when (val c = h.last.second) {
                is CompanionDirectCommand.Read -> h.answer(if (c.slot < 2) chat(c.slot) else readEmpty(c.slot))
                is CompanionDirectCommand.Send -> h.answer(plain(CompanionDirectOperation.SEND))
                is CompanionDirectCommand.PollDelivery -> h.answer(delivery(c.slot, 3uL, c.messageId, CompanionDirectDelivery.DELIVERED))
                is CompanionDirectCommand.PollReceived -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.PollLocation -> h.answer(plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY))
                else -> error("unexpected $c")
            }
        }
        for (chat in listOf(binding, other)) {
            assertTrue(h.session.submit(V1DirectAction.Send(chat, "text"))); answer()
        }
        val ids = h.sent.mapNotNull { (it.second as? CompanionDirectCommand.Send)?.text?.messageId }.toSet()
        assertEquals(2, ids.size)
        repeat(12) { if (h.session.poll()) answer(); while (h.session.waiting && h.session.poll()) answer() }
        val before = h.sent.size
        repeat(12) { if (h.session.poll()) answer(); while (h.session.waiting && h.session.poll()) answer() }
        assertEquals(ids, h.sent.drop(before).mapNotNull { (it.second as? CompanionDirectCommand.PollDelivery)?.messageId }.toSet())
    }

    @Test
    fun lateTextsAreAskedAboutLastAndDoNotSlowNewerOnes() {
        // I-528: five texts past their 24 hours, never collected, and one just delivered.
        // An app before D-428 gave them up; they are in the file it left.
        val p = Paced()
        fun hex(bytes: ByteArray) = bytes.joinToString("") { "%02x".format(it) }
        val texts = (1u..5u).map { V1DirectMessage(it, true, "old $it", CompanionDirectDelivery.DELIVERED,
            atMillis = p.h.now - DIRECT_RESEND_WINDOW_MILLIS, generation = 3uL, gaveUp = true) }
        val file = V1DirectChatSnapshot(6u, listOf(V1DirectSavedChat(hex(binding.peer), hex(binding.scope), texts)))
        p.h.store.model.attach(object : V1DirectChatStorage {
            override fun load() = V1DirectChatLoad.Found(file)
            override fun save(snapshot: V1DirectChatSnapshot) = true
            override fun keepAside() = true
        })
        val old = p.h.store.model.messages(binding).map { it.messageId }.toSet()
        assertTrue(p.h.store.model.messages(binding).all { it.gaveUp && it.delivery == CompanionDirectDelivery.DELIVERED })
        p.h.session.connected()
        p.h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(p.h.session.submit(V1DirectAction.Send(binding, "new"))); p.answer()
        val new = p.h.store.model.messages(binding).last().messageId
        val start = p.h.now
        val from = p.asked.size
        p.runUntil(start + 4 * 60_000L)
        val asked = p.asked.drop(from)
        fun question(c: CompanionDirectCommand) = (c as? CompanionDirectCommand.PollDelivery)?.messageId
        assertEquals(old, asked.mapNotNull { question(it.second) }.filter { it != new }.toSet())
        assertEquals(5, asked.count { question(it.second) in old }, "each once on this connection, not again within five minutes")
        // Each comes after the newer text's question, and that one keeps its pace.
        asked.indices.filter { question(asked[it].second) in old }.forEach { assertEquals(new, question(asked[it - 1].second)) }
        val times = listOf(start) + asked.filter { question(it.second) == new }.map { it.first }
        // The late questions are all out within half a minute, and the newer text's wait is as short as ever then.
        val lastLate = asked.last { question(it.second) in old }.first
        assertTrue(lastLate - start <= 30_000L, "the last after ${lastLate - start} ms")
        assertTrue(times.filter { it <= lastLate + 8_000L }.zipWithNext { a, b -> b - a }.max() <= 5_000L, "$times")
        // Over the four minutes it is no worse than without old texts, whichever turn its own copy takes after a minute.
        fun longest(t: List<Long>) = t.zipWithNext { a, b -> b - a }.max()
        val alone = (0L..9_000L step 1_000L).maxOf { offset ->
            val q = Paced()
            q.runUntil(q.h.now + offset)
            assertTrue(q.h.session.submit(V1DirectAction.Send(binding, "new"))); q.answer()
            val sentAt = q.h.now
            q.runUntil(sentAt + 4 * 60_000L)
            longest(listOf(sentAt) + q.asked.filter { it.second is CompanionDirectCommand.PollDelivery }.map { it.first })
        }
        assertTrue(longest(times) <= alone + 200L, "${longest(times)} ms, alone $alone ms; last late question after ${lastLate - start} ms")
        // Then every five minutes.
        val later = p.asked.size
        p.runUntil(start + 9 * 60_000L)
        assertEquals(5, p.asked.drop(later).count { question(it.second) in old })
    }

    @Test
    fun askingAgainAboutADeliveredTextIsNotHearingTheOtherDevice() {
        // One text is on the other device, uncollected; then that device is off and a second text waits behind the
        // first. The answer about the first stays the same however often it is asked; only a copy that does not reach
        // the other device says it is not answering.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        h.now += 1_000L
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")))
        h.answer(plain(CompanionDirectOperation.SEND))
        val first = h.store.model.messages(binding).single().messageId
        fun phase(phase: CompanionDirectDelivery) = h.store.model.onResult(
            io.github.nbjelanovic.otprotocol.CompanionDirectResult.Delivery(0, 3uL, first, phase))
        fun since() = V1DirectChatRules.notAnsweringSince(h.session.state().chats.single(), h.now)
        phase(CompanionDirectDelivery.DELIVERED)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "two")))
        h.now += DIRECT_RESEND_FIRST_MILLIS
        repeat(20) { h.now += 6_000L; phase(CompanionDirectDelivery.DELIVERED) }
        assertNull(since(), "nothing is known about the other device")
        val copyAt = h.now
        assertEquals(first, (h.store.model.resendDue(binding) as CompanionDirectCommand.Send).text.messageId)
        h.store.model.sendAnswered(binding, first, CompanionDirectStatus.OK)
        phase(CompanionDirectDelivery.QUEUED)
        h.now += 30_000L
        phase(CompanionDirectDelivery.FAILED)
        h.now += DIRECT_NOT_ANSWERING_MILLIS
        assertEquals(copyAt, since())
        assertTrue(h.store.model.headUnanswered(binding), "the chat may be gone there: it can be started again (D-306)")
        assertEquals("Sending\u2026", V1DirectChatRules.deliveryText(h.store.model.messages(binding).first()), "their device has it")
        // A copy that arrives is news, and so is the receipt.
        phase(CompanionDirectDelivery.QUEUED)
        phase(CompanionDirectDelivery.DELIVERED)
        assertNull(since())
        assertFalse(h.store.model.headUnanswered(binding))
    }

    @Test
    fun newKeysLeaveOldPendingTextsUnconfirmed() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        h.session.submit(V1DirectAction.Send(binding, "one")); h.answer(plain(CompanionDirectOperation.SEND))
        h.session.submit(V1DirectAction.Refresh)
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 4uL)))
        assertEquals(CompanionDirectDelivery.UNCONFIRMED, h.store.model.messages(binding).single().delivery)
    }

    @Test
    fun aTapWhileAPollIsOutGoesNextAndReconnectKeepsChatsUntilReadAgain() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(1 to readResult(1, CompanionDirectState.READY, 9uL)))
        assertTrue(h.session.poll(), "a poll holds the lane")
        val polled = h.last
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "first")))
        assertTrue(h.session.state().busy)
        // D-428: a second text is queued; it goes once the first is on the other phone.
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "second")))
        h.session.receive(polled.first, plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
        assertTrue(h.session.waiting)
        assertTrue(h.session.poll())
        assertEquals("first", assertIs<CompanionDirectCommand.Send>(h.last.second).text.text)
        h.answer(plain(CompanionDirectOperation.SEND))
        val (first, second) = h.store.model.messages(binding).map { it.messageId }
        val queue = h.session.state().chats.single().queue
        assertEquals(V1DirectQueueState(first, 1), queue)
        var collected = false
        var polls = 0
        while (!collected) { if (h.session.poll()) {
            assertTrue(++polls < 50)
            assertTrue(h.last.second !is CompanionDirectCommand.Send, "the second waits")
            when (val c = h.last.second) {
                is CompanionDirectCommand.PollDelivery -> {
                    collected = polls > 10
                    h.answer(delivery(1, 9uL, c.messageId,
                        if (collected) CompanionDirectDelivery.COLLECTED else CompanionDirectDelivery.DELIVERED))
                }
                is CompanionDirectCommand.PollLocation -> h.answer(plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.PollReceived -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.Read -> h.answer(readResult(c.slot, CompanionDirectState.READY, 9uL).takeIf { c.slot == 1 } ?: readEmpty(c.slot))
                else -> error("unexpected $c")
            }
        } }
        assertTrue(h.session.waiting, "at once")
        assertTrue(h.session.poll())
        assertEquals(second, assertIs<CompanionDirectCommand.Send>(h.last.second).text.messageId)
        h.answer(plain(CompanionDirectOperation.SEND))

        // The link drops and comes back: the chat stays listed until the board is read again.
        h.session.connected()
        assertEquals(1, h.session.state().chats.size)
        h.drainReads()
        assertTrue(h.session.state().chats.isEmpty(), "an empty slot on the board ends it")
    }

    @Test
    fun withTheOtherDeviceOffNeedAssistanceIsOfferedUntilTakenAndGoesFirst() {
        // I-322/I-320, 2026-12-11 bench: the other device was off; this device kept the first text queued and answered
        // every later send "busy" ("Your device is still sending"). Need assistance must still go.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        var boardFree = false
        val taken = mutableListOf<String>()
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            is CompanionDirectCommand.Send -> if (boardFree || taken.isEmpty()) plain(CompanionDirectOperation.SEND)
                .also { taken += c.text.text } else plain(CompanionDirectOperation.SEND, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.PollDelivery -> delivery(0, 3uL, c.messageId, CompanionDirectDelivery.QUEUED)
            is CompanionDirectCommand.PollReceived -> plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.PollLocation -> plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.Read -> if (c.slot == 0) readResult(0, CompanionDirectState.READY, 3uL) else readEmpty(c.slot)
            // D-306: the chat is a contact's (remembered when Ready), so its unanswered text asks to restart it;
            // the other device is off, so the request goes unanswered.
            is CompanionDirectCommand.Again -> plain(CompanionDirectOperation.AGAIN)
            CompanionDirectCommand.ReadOutgoing -> plain(CompanionDirectOperation.OUTGOING, CompanionDirectStatus.BUSY)
            CompanionDirectCommand.ReadStart -> plain(CompanionDirectOperation.START, CompanionDirectStatus.BUSY)
            else -> error("unexpected $c")
        }
        // One poll a second (the runtime's timer), plus the follow-ups it asks for at once.
        fun runFor(millis: Long) {
            val end = h.now + millis
            while (h.now < end) {
                h.now += 1_000L
                if (h.session.poll()) h.answer(board(h.last.second))
                while (h.session.waiting && h.session.poll()) h.answer(board(h.last.second))
            }
        }
        val help = V1DirectChatRules.assistanceLabel
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(board(h.last.second))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "two")))
        // Need assistance goes ahead of both.
        assertTrue(h.session.submit(V1DirectAction.Send(binding, help)))
        assertTrue(h.session.state().busy)
        assertEquals(help, assertIs<CompanionDirectCommand.Send>(h.last.second).text.text, "it goes at once")
        h.answer(board(h.last.second))

        runFor(55_000L)
        assertEquals(listOf("one"), taken)
        assertTrue(h.session.state().chats.single().queue.urgent)
        assertTrue(h.sent.count { (it.second as? CompanionDirectCommand.Send)?.text?.text == help } > 5,
            "Need assistance keeps being offered to the device")

        // The device frees up: Need assistance is the first thing it takes, and nothing else goes until it arrived.
        boardFree = true
        runFor(100_000L)
        assertEquals(setOf(help), taken.drop(1).toSet())
    }

    @Test
    fun aQuickStatusWaitingWhenTheLinkClosesGoesOnceTheChatIsBack() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, V1DirectChatRules.assistanceLabel)))
        // I-334: a typed text waits for the first answer too.
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "two")))
        h.session.close()
        val waiting = h.store.model.messages(binding).drop(1)
        assertEquals(listOf(V1DirectChatRules.assistanceLabel, "two"), waiting.map { it.text })
        waiting.forEach {
            assertTrue(it.onPhone, "never left the phone")
            assertFalse(it.missedAck, "says nothing about the other device")
            assertTrue(it.nextAttemptMillis <= h.now, "goes when its turn comes")
        }
    }

    @Test
    fun textsTypedWhileAnEarlierSendIsOutAreQueuedAndGoOneByOne() {
        // I-334, 2026-12-11 bench: Send was greyed out for a few seconds while the app was busy; a tap did nothing.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "first")))
        val out = h.sent.size
        val typed = (1..V1DirectQueue.LIMIT).map { "next $it" }
        typed.forEach { assertTrue(h.session.submit(V1DirectAction.Send(binding, it)), "$it is queued") }
        assertEquals(out, h.sent.size, "nothing more is written while the first is out")
        assertTrue(h.session.submit(V1DirectAction.Send(binding, V1DirectChatRules.assistanceLabel)))
        assertFalse(h.session.submit(V1DirectAction.Send(binding, "too many")))
        assertEquals("Queue is full", h.session.state().noticeFor(binding))
        assertEquals(listOf(V1DirectSendGuard.QUEUE_FULL), h.refused)
        h.answer(plain(CompanionDirectOperation.SEND))
        // The other phone has each a moment after it went.
        val order = mutableListOf<String>()
        repeat(200) {
            if (!h.session.poll()) { h.now += 1_000L; return@repeat }
            when (val c = h.last.second) {
                is CompanionDirectCommand.Send -> { order += c.text.text; h.answer(plain(CompanionDirectOperation.SEND)) }
                is CompanionDirectCommand.PollDelivery -> h.answer(delivery(0, 3uL, c.messageId, CompanionDirectDelivery.COLLECTED))
                is CompanionDirectCommand.PollReceived -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.PollLocation -> h.answer(plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.Read -> h.answer(if (c.slot == 0) readResult(0, CompanionDirectState.READY, 3uL) else readEmpty(c.slot))
                CompanionDirectCommand.ReadStart -> h.answer(plain(CompanionDirectOperation.START, CompanionDirectStatus.BUSY))
                else -> error("unexpected $c")
            }
        }
        assertEquals(listOf(V1DirectChatRules.assistanceLabel) + typed, order)
        assertEquals(V1DirectQueueState(), h.session.state().chats.single().queue)
    }

    @Test
    fun severalChatsThatDoNotAnswerLeaveTheTurnsForPositionsAndReads() {
        // D-428: every chat has a failing message; the positions are asked for as often as without them.
        fun asked(failing: Boolean): Pair<Int, List<Long>> {
            val h = Harness()
            h.session.connected()
            h.drainReads((0 until 8).associateWith { slot -> readResult(slot, CompanionDirectState.READY, 3uL).also { it[20] = slot.toByte() } })
            val chats = h.store.model.conversations.map { it.binding }
            assertEquals(8, chats.size)
            val sends = mutableListOf<Long>()
            var positions = 0
            fun reply() = when (val c = h.last.second) {
                is CompanionDirectCommand.Send -> { sends += h.now; h.answer(plain(CompanionDirectOperation.SEND)) }
                is CompanionDirectCommand.PollDelivery -> h.answer(delivery(c.slot, 3uL, c.messageId, CompanionDirectDelivery.FAILED))
                is CompanionDirectCommand.PollLocation -> { positions++; h.answer(plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)) }
                is CompanionDirectCommand.PollReceived -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.Read -> h.answer(readResult(c.slot, CompanionDirectState.READY, 3uL).also { it[20] = c.slot.toByte() })
                else -> h.session.lost(h.last.first)
            }
            if (failing) chats.forEach { assertTrue(h.session.submit(V1DirectAction.Send(it, "hello"))); reply() }
            repeat(100) { h.now += 3_000; if (h.session.poll()) reply() }  // the first copies fail
            sends.clear(); positions = 0
            repeat(400) { h.now += 3_000; if (h.session.poll()) reply() }
            return positions to sends
        }
        val (quiet, none) = asked(failing = false)
        val (busy, sends) = asked(failing = true)
        assertTrue(none.isEmpty())
        assertTrue(sends.size > 20, "they do go again: ${sends.size}")
        assertTrue(sends.zipWithNext().all { (a, b) -> b - a >= DIRECT_REPEAT_GAP_MILLIS }, "$sends")
        assertTrue(quiet > 0 && busy * 4 >= quiet * 3, "positions $busy, without waiting chats $quiet")
    }

    private val help = V1DirectChatRules.assistanceLabel

    @Test
    fun needAssistanceIsSentFirstOnADeviceThatCan() {
        val h = Harness().apply { sendFirst = true }
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")))
        assertIs<CompanionDirectCommand.Send>(h.last.second)
        assertNull(h.session.pendingFeature)
        h.answer(plain(CompanionDirectOperation.SEND))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, help)))
        val urgent = assertIs<CompanionDirectCommand.SendFirst>(h.last.second).text
        assertEquals(help, urgent.text)
        assertEquals(CompanionFeature.SEND_FIRST, h.session.pendingFeature)
        h.answer(plain(CompanionDirectOperation.SEND_FIRST))
        fun sent() = h.store.model.messages(binding).single { it.messageId == urgent.messageId }
        assertEquals(CompanionDirectDelivery.QUEUED, sent().delivery, "its answer counts as any send's")
        // Not answered for a minute: the same id again, still first.
        h.now += DIRECT_RESEND_FIRST_MILLIS
        val before = h.sent.size
        repeat(20) { if (h.session.poll()) when (val c = h.last.second) {
            is CompanionDirectCommand.SendFirst -> h.answer(plain(CompanionDirectOperation.SEND_FIRST))
            is CompanionDirectCommand.PollDelivery -> h.answer(delivery(0, 3uL, c.messageId, CompanionDirectDelivery.QUEUED))
            else -> h.session.lost(h.last.first)
        } }
        val again = h.sent.drop(before).map { it.second }
        assertEquals(listOf(urgent.messageId), again.filterIsInstance<CompanionDirectCommand.SendFirst>().map { it.text.messageId })
        assertTrue(again.none { it is CompanionDirectCommand.Send }, "no regular one until it arrived")
    }

    @Test
    fun needAssistanceUsesTheOrdinarySendOnADeviceThatCannot() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, help)))
        assertEquals(help, assertIs<CompanionDirectCommand.Send>(h.last.second).text.text)
        assertNull(h.session.pendingFeature)
        h.answer(plain(CompanionDirectOperation.SEND))
        assertEquals(CompanionDirectDelivery.QUEUED, h.store.model.messages(binding).single().delivery)
    }

    @Test
    fun anotherDeviceInBetweenGetsTheSendItKnowsWithTheSameId() {
        val h = Harness().apply { sendFirst = true }
        val reads = mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL))
        h.session.connected()
        h.drainReads(reads)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, help)))
        val id = assertIs<CompanionDirectCommand.SendFirst>(h.last.second).text.messageId
        fun next(): CompanionDirectCommand {
            h.now += DIRECT_RESEND_FIRST_MILLIS
            repeat(60) {
                if (h.session.poll()) when (val c = h.last.second) {
                    is CompanionDirectCommand.Send, is CompanionDirectCommand.SendFirst -> return c
                    is CompanionDirectCommand.Read -> h.answer(reads[c.slot] ?: readEmpty(c.slot))
                    is CompanionDirectCommand.ReadBlocked -> h.answer(blocked(c.slot, null))
                    else -> h.session.lost(h.last.first)
                }
            }
            error("not sent again")
        }
        // No answer, and the next device (or the same one before its version answer) can't do it.
        h.session.lost(h.last.first)
        h.sendFirst = false
        h.session.connected()
        assertEquals(id, assertIs<CompanionDirectCommand.Send>(next()).text.messageId)
        h.session.lost(h.last.first)
        h.sendFirst = true
        h.session.connected()
        assertEquals(id, assertIs<CompanionDirectCommand.SendFirst>(next()).text.messageId)
        h.answer(plain(CompanionDirectOperation.SEND_FIRST))
        assertEquals(1, h.store.model.messages(binding).size)
    }

    @Test
    fun aQueuedMessageIsChangedOrDeletedWithoutTheDevice() {
        // D-428: only this phone has it, so neither waits for the request that is out.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        listOf("one", "two", "three").forEach { assertTrue(h.session.submit(V1DirectAction.Send(binding, it))) }
        val ids = h.store.model.messages(binding).map { it.messageId }
        val out = h.sent.size
        assertTrue(h.session.submit(V1DirectAction.EditQueued(binding, ids[1], "two, changed")))
        assertFalse(h.session.submit(V1DirectAction.EditQueued(binding, ids[1], " ")), "nothing to send")
        assertFalse(h.session.submit(V1DirectAction.EditQueued(binding, ids[0], "too late")))
        assertTrue(h.session.submit(V1DirectAction.DeleteQueued(binding, ids[2])))
        assertEquals(listOf("one", "two, changed"), h.session.state().chats.single().messages.map { it.text })
        assertEquals(out, h.sent.size)
        // The one on its way fails and is deleted: the next goes by itself.
        h.answer(plain(CompanionDirectOperation.SEND))
        h.store.model.onResult(io.github.nbjelanovic.otprotocol.CompanionDirectResult.Delivery(0, 3uL, ids[0], CompanionDirectDelivery.FAILED))
        assertTrue(h.session.submit(V1DirectAction.DeleteQueued(binding, ids[0])))
        assertTrue(h.session.poll())
        assertEquals("two, changed", assertIs<CompanionDirectCommand.Send>(h.last.second).text.text)
    }

    @Test
    fun everySendTurnedAwaySaysWhyInItsChatAndLogsTheCheck() {
        // I-330, 2026-12-11 PM bench: a typed text and Send did nothing, with no notice and nothing in the log.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.ACCEPTED, 0uL)))
        fun refusedWith(guard: V1DirectSendGuard, text: String = "hello", notice: String = guard.notice) {
            val before = h.refused.size
            assertFalse(h.session.submit(V1DirectAction.Send(binding, text)))
            assertEquals(notice, h.session.state().noticeFor(binding), guard.name)
            assertEquals(listOf(guard), h.refused.drop(before), "logged by name")
        }
        refusedWith(V1DirectSendGuard.CHAT_NOT_READY)

        h.session.submit(V1DirectAction.Refresh)
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        refusedWith(V1DirectSendGuard.INVALID_TEXT, " ", "Enter a message before sending.")
        // A poll is out: the text waits for the lane (I-334: the limit of waiting texts is in its own test).
        assertTrue(h.session.poll())
        val poll = h.last
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")))
        h.session.receive(poll.first, plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
        assertTrue(h.session.poll())
        h.session.lost(h.last.first)
        // D-428: ten messages wait already; an eleventh is turned away and says so.
        repeat(V1DirectQueue.LIMIT) { assertTrue(h.session.submit(V1DirectAction.Send(binding, "queued $it"))) }
        refusedWith(V1DirectSendGuard.QUEUE_FULL, "four")
        // Need assistance still goes.
        assertTrue(h.session.submit(V1DirectAction.Send(binding, V1DirectChatRules.assistanceLabel)))
        // The link changed under the tap.
        h.current = false
        refusedWith(V1DirectSendGuard.LINK_CHANGED)
        assertTrue(h.sent.none { (it.second as? CompanionDirectCommand.Send)?.text?.text == "four" })
    }

    @Test
    fun aMinuteWithoutAnswerTellsTheScreenAtOnce() {
        // I-320: a text the device still calls queued after a minute counts as unanswered; the poll that marks it tells
        // the screen there and then.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plain(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        val before = h.changes
        assertTrue(h.session.poll())
        assertTrue(h.changes > before, "told before the device answers this poll")
        assertTrue(h.session.state().chats.single().messages.single().missedAck)
    }

    @Test
    fun aTextWaitingForTheLaneWhenTheLinkClosesNeverCountsTowardThePause() {
        // I-330: a text tapped while the shared lane is held waits on this phone. If the link closes first it never
        // went on air: it goes once the chat is back and says nothing about the other device.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "waiting"), laneFree = false))
        assertTrue(h.session.state().busy)
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.Send }, "not sent while the lane is held")
        h.session.close()
        val waiting = h.store.model.messages(binding).single()
        assertTrue(waiting.onPhone, "never left the phone")
        assertFalse(waiting.missedAck, "says nothing about the other device")
        assertTrue(waiting.nextAttemptMillis <= h.now, "goes once the chat is back")
    }

    @Test
    fun anActionTappedWhileTheLaneIsHeldWaitsItsTurnAndASecondOneSaysWhy() {
        // I-332: End chat, Block, Accept and the like were turned away with no word while the shared lane was held.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.End(binding), laneFree = false), "kept to go next, not turned away")
        assertTrue(h.session.state().busy)
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.End }, "not sent while the lane is held")
        // Only one waits: a second action is told the device is still answering.
        assertFalse(h.session.submit(V1DirectAction.Block(binding), laneFree = false))
        assertEquals(V1DirectSendGuard.REQUEST_OUT.notice, h.session.state().notice)
        // The lane is free: it goes before any poll.
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.End(binding), h.last.second)
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.Block })
    }

    @Test
    fun anEndOrBlockTheLinkDroppedSaysNotSentAndLeavesTheChatAsItWas() {
        // I-388: a queued End or Block marked the chat ended here when tapped; the link dropped before the device
        // took it, and close() dropped it with no word while the mark stayed.
        val queued = Harness()
        queued.session.connected()
        queued.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(queued.session.submit(V1DirectAction.End(binding), laneFree = false))
        assertTrue(queued.store.model.endedHere(binding))
        queued.session.close()
        assertTrue(queued.sent.none { it.second is CompanionDirectCommand.End }, "never went to the device")
        assertFalse(queued.store.model.endedHere(binding), "the chat is not marked as ended here")
        assertEquals(V1DirectChatRules.END_NOT_SENT, queued.session.state().noticeFor(binding))

        // A Block already out when the link drops: the device never confirmed it.
        val inFlight = Harness()
        inFlight.session.connected()
        inFlight.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(inFlight.session.submit(V1DirectAction.Block(binding)))
        assertEquals(CompanionDirectCommand.Block(binding), inFlight.last.second)
        assertTrue(inFlight.store.model.endedHere(binding))
        val changes = inFlight.changes
        inFlight.session.close()
        assertFalse(inFlight.store.model.endedHere(binding))
        assertEquals(V1DirectChatRules.BLOCK_NOT_SENT, inFlight.session.state().noticeFor(binding))
        assertTrue(inFlight.changes > changes, "the screen hears of it")

        // The device refuses the End: the chat stays, not marked either.
        val refused = Harness()
        refused.session.connected()
        refused.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(refused.session.submit(V1DirectAction.End(binding)))
        refused.answer(plain(CompanionDirectOperation.END, CompanionDirectStatus.REFUSED))
        assertFalse(refused.store.model.endedHere(binding))
    }

    @Test
    fun aWaitingApproveGoesOnlyWhileItsCardIsStillOpen() {
        // I-332: an Approve that waited its turn answers the card the person tapped, never a request that changed.
        fun slot(seed: Int) = io.github.nbjelanovic.otprotocol.CompanionDirectResult.ApprovalSlot(
            ByteArray(16) { (seed + it).toByte() }, io.github.nbjelanovic.otprotocol.CompanionApprovalKind.BOARD_PAIR, 200_000u,
            ByteArray(32) { (0x01 + it).toByte() }, ByteArray(32) { (0x41 + it).toByte() }, ByteArray(32))
        val tapped = slot(0xa1)

        val same = Harness()
        same.session.connected(); same.drainReads()
        same.store.approvalWatch = true
        same.store.approval = tapped
        assertTrue(same.session.submit(V1DirectAction.Approve(tapped), laneFree = false))
        assertTrue(same.sent.none { it.second is CompanionDirectCommand.Approve })
        assertTrue(same.session.poll())
        assertIs<CompanionDirectCommand.Approve>(same.last.second)

        val changed = Harness()
        changed.session.connected(); changed.drainReads()
        changed.store.approvalWatch = true
        changed.store.approval = tapped
        assertTrue(changed.session.submit(V1DirectAction.Approve(tapped), laneFree = false))
        changed.store.approval = slot(0x11)  // the device's request changed while the Approve waited
        changed.session.poll()
        assertTrue(changed.sent.none { it.second is CompanionDirectCommand.Approve }, "never sent for another request")
        assertEquals(V1DirectChatRules.APPROVAL_CHANGED, changed.session.state().notice)
        assertFalse(changed.session.state().busy)
    }

    @Test
    fun aMessageNoticeStaysInItsChatAndGoesWhenTheChatDoes() {
        // I-328, 2026-12-11 bench: after both devices were erased, "still sending" was still on Start a chat.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")))
        h.answer(plain(CompanionDirectOperation.SEND, CompanionDirectStatus.BUSY))
        val state = h.session.state()
        assertEquals("Your device is still sending. MeshTrail will send it in a moment.", state.noticeFor(binding))
        assertNull(state.generalNotice, "not shown on Start a chat or Blocked devices")
        // The device's chats go away (erased): the notice goes with its chat.
        h.session.submit(V1DirectAction.Refresh)
        h.drainReads()
        assertTrue(h.session.state().chats.isEmpty())
        assertNull(h.session.state().notice)
        // A notice about the device itself still shows on Start a chat.
        h.writes = false
        assertFalse(h.session.submit(V1DirectAction.StartChat))
        assertEquals("Your device didn't answer. Try again.", h.session.state().generalNotice)
    }

    /** I-627: a ready chat whose device answered "busy" to the text "one"; the text's id. */
    private fun stillSending(h: Harness): UInt {
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")))
        val id = assertIs<CompanionDirectCommand.Send>(h.last.second).text.messageId
        h.answer(plain(CompanionDirectOperation.SEND, CompanionDirectStatus.BUSY))
        assertEquals(V1DirectChatRules.STILL_SENDING, h.session.state().noticeFor(binding))
        return id
    }

    /** One poll a second, each answered by [board], until [done]. */
    private fun Harness.runUntil(board: (CompanionDirectCommand) -> ByteArray, done: () -> Boolean) {
        repeat(60) {
            if (done()) return
            now += 1_000L
            if (session.poll()) answer(board(last.second))
        }
        assertTrue(done(), "never came; last ${last.second}")
    }

    private fun quietBoard(c: CompanionDirectCommand, send: CompanionDirectStatus): ByteArray = when (c) {
        is CompanionDirectCommand.Send -> plain(CompanionDirectOperation.SEND, send)
        is CompanionDirectCommand.PollReceived -> plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
        is CompanionDirectCommand.PollLocation -> plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
        is CompanionDirectCommand.PollDelivery -> delivery(0, 3uL, c.messageId, CompanionDirectDelivery.QUEUED)
        is CompanionDirectCommand.Read -> if (c.slot == 0) readResult(0, CompanionDirectState.READY, 3uL) else readEmpty(c.slot)
        CompanionDirectCommand.ReadOutgoing -> plain(CompanionDirectOperation.OUTGOING, CompanionDirectStatus.BUSY)
        CompanionDirectCommand.ReadStart -> plain(CompanionDirectOperation.START, CompanionDirectStatus.BUSY)
        else -> error("unexpected $c")
    }

    @Test
    fun stillSendingGoesOnceTheDeviceTakesTheText() {
        // I-627, 2026-12-31 bench: the text was delivered and the red warning was still there.
        val h = Harness()
        val id = stillSending(h)
        // Busy again: the warning is still true.
        val sends = { h.sent.count { (it.second as? CompanionDirectCommand.Send)?.text?.messageId == id } }
        h.runUntil({ quietBoard(it, CompanionDirectStatus.BUSY) }) { sends() == 3 }
        assertEquals(V1DirectChatRules.STILL_SENDING, h.session.state().noticeFor(binding))
        h.runUntil({ quietBoard(it, CompanionDirectStatus.OK) }) { sends() == 4 }
        assertNull(h.session.state().notice)
        assertNull(h.session.state().noticeChat)
    }

    @Test
    fun stillSendingGoesWhenTheTextArrivedOrWasDeleted() {
        val arrived = Harness()
        val id = stillSending(arrived)
        arrived.store.model.onResult(io.github.nbjelanovic.otprotocol.CompanionDirectResult.Delivery(0, 3uL, id,
            CompanionDirectDelivery.DELIVERED))
        // The device's next answer, whatever it is about, takes the warning away.
        val before = arrived.sent.size
        arrived.runUntil({ quietBoard(it, CompanionDirectStatus.BUSY) }) { arrived.sent.size > before }
        assertNull(arrived.session.state().notice)

        val deleted = Harness()
        val gone = stillSending(deleted)
        assertTrue(deleted.session.submit(V1DirectAction.DeleteQueued(binding, gone)))
        assertNull(deleted.session.state().notice)
    }

    @Test
    fun otherNoticesStayWhenTheDeviceTakesAText() {
        val h = Harness()
        stillSending(h)
        h.store.refuse(V1DirectSendGuard.NOT_CONNECTED, binding)
        var taken = false
        h.runUntil({ c -> if (c is CompanionDirectCommand.Send) taken = true; quietBoard(c, CompanionDirectStatus.OK) }) { taken }
        assertEquals(V1DirectSendGuard.NOT_CONNECTED.notice, h.session.state().noticeFor(binding))
    }

    @Test
    fun watchingForApprovalsIsNeverTurnedAwayWhileARequestIsOut() {
        // I-327: the screen asks while this phone's own pairing request, or another request, is still out.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")), "a request of the person's is out")
        assertTrue(h.session.submit(V1DirectAction.WatchApprovals(true)))
        assertTrue(h.store.approvalWatch)
        assertNull(h.session.state().notice, "no \"try again\" for it")
        h.answer(plain(CompanionDirectOperation.SEND))
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
        assertTrue(h.session.submit(V1DirectAction.WatchApprovals(false)))
        assertFalse(h.store.approvalWatch)
    }

    @Test
    fun aBeginThatNeverReachedTheBoardEndsTheInvitation() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.writes = false
        assertFalse(h.session.submit(V1DirectAction.StartChat))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.UNAVAILABLE), h.store.model.invite)
    }

    @Test
    fun aChatSaysNotAnsweringOnlyAfterATextWentTwoMinutesWithNothingHeard() {
        // D-324 (I-394, 2026-12-16 bench L3): the chat stays usable and says "Not answering since <time>" after about
        // two minutes with nothing heard from the other board; it clears as soon as that board is heard again.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        fun chat() = h.session.state().chats.single()
        fun model(bytes: ByteArray) = h.store.model.onResult(checkNotNull(CompanionDirectConfigurationCodec.decodeResult(bytes)))
        assertNull(chat().waitingSince, "a quiet chat is never called not answering")
        h.now += 600_000
        assertNull(V1DirectChatRules.notAnsweringSince(chat(), h.now))

        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")))
        h.answer(plain(CompanionDirectOperation.SEND))
        val sentAt = h.now
        assertEquals(sentAt, chat().waitingSince)
        h.now += DIRECT_NOT_ANSWERING_MILLIS - 1
        assertNull(V1DirectChatRules.notAnsweringSince(chat(), h.now), "not before two minutes")
        h.now += 1
        assertEquals(sentAt, V1DirectChatRules.notAnsweringSince(chat(), h.now))
        assertTrue(V1DirectChatRules.statusText(chat(), V1DirectInvite.None, h.now).startsWith("Not answering since "))
        assertTrue(chat().conversation.composerEnabled, "still usable")
        // A new connection to this phone's own device is not the other device heard.
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertEquals(sentAt, V1DirectChatRules.notAnsweringSince(chat(), h.now))
        // Heard again (its receipt): cleared at once.
        val id = (h.sent.last { it.second is CompanionDirectCommand.Send }.second as CompanionDirectCommand.Send).text.messageId
        model(delivery(0, 3uL, id, CompanionDirectDelivery.DELIVERED))
        assertNull(chat().waitingSince)
        assertEquals("Connected", V1DirectChatRules.statusText(chat(), V1DirectInvite.None, h.now))

        model(delivery(0, 3uL, id, CompanionDirectDelivery.COLLECTED))
        // A text from the other device clears it too.
        h.now += 1_000
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "two")))
        h.answer(plain(CompanionDirectOperation.SEND))
        h.now += DIRECT_NOT_ANSWERING_MILLIS
        assertNotNull(V1DirectChatRules.notAnsweringSince(chat(), h.now))
        model(text(0, 3uL, 1u, "here"))
        assertNull(chat().waitingSince)

        model(delivery(0, 3uL, h.store.model.messages(binding).last { it.outgoing }.messageId, CompanionDirectDelivery.COLLECTED))
        // So does a position it sent after the text, counted back by its age; an older one does not.
        h.now += 1_000
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "three")))
        h.answer(plain(CompanionDirectOperation.SEND))
        h.now += DIRECT_NOT_ANSWERING_MILLIS
        var answered = 0
        repeat(V1DirectChatRules.LOCATION_EVERY_TICKS * 9) {  // a text turn is up to three requests (I-527)
            if (answered == 2 || !h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.PollLocation -> {
                    // First: sent before the text (older than two minutes); then: just now.
                    h.answer(position(0, 3uL, ageSeconds = if (answered == 0) 200u else 5u))
                    if (answered == 0) assertNotNull(chat().waitingSince, "an older position is not an answer")
                    answered++
                }
                is CompanionDirectCommand.Read -> h.answer(if (c.slot == 0) readResult(0, CompanionDirectState.READY, 3uL) else readEmpty(c.slot))
                else -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY).also {
                    it[5] = CompanionDirectConfigurationCodec.encode(c)!![5]
                })
            }
        }
        assertEquals(2, answered)
        assertNull(chat().waitingSince)
    }

    @Test
    fun aRequestLocationIsASendThatWaitsForAnAnswer() {
        // D-324 (owner, 2026-12-16: "Only after you sent something"): a Request location the device took counts as
        // a send; the position that answers it clears "Not answering".
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        fun chat() = h.session.state().chats.single()
        h.now += 10_000
        val askedAt = h.now
        h.store.model.requested(binding)
        assertEquals(askedAt, chat().waitingSince)
        h.now += DIRECT_NOT_ANSWERING_MILLIS
        assertEquals(askedAt, V1DirectChatRules.notAnsweringSince(chat(), h.now))
        h.store.model.heard(binding, h.now - 1_000)  // the answer, a position one second old
        assertNull(chat().waitingSince)
    }

    @Test
    fun theNotConnectedNoteGoesWhenTheDeviceIsBack() {
        // I-406 (2026-12-16 bench): End chat with the board off said "Your device isn't connected. Try again when it
        // is." in the chat, and the note stayed after the board reconnected.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        h.store.notice = V1DirectChatRules.ACTION_NOT_CONNECTED
        h.store.noticeChat = binding
        assertEquals(V1DirectChatRules.ACTION_NOT_CONNECTED, h.session.state().noticeFor(binding))
        h.session.connected()
        assertNull(h.session.state().notice)
        assertNull(h.session.state().noticeFor(binding))
        // Any other note stays: it is not about the connection.
        h.store.notice = V1DirectChatRules.APPROVAL_CHANGED
        h.session.connected()
        assertEquals(V1DirectChatRules.APPROVAL_CHANGED, h.session.state().notice)
    }

    @Test
    fun aTextJustSentIsFollowedEverySecondUntilItIsDelivered() {
        // I-395 (2026-12-16 bench): "Sent to your device" stayed a while before Delivered.
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 3uL)))
        assertEquals(DIRECT_POLL_MILLIS, h.session.pollDelayMillis())
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one")))
        h.answer(plain(CompanionDirectOperation.SEND))
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
        val id = (h.sent.last { it.second is CompanionDirectCommand.Send }.second as CompanionDirectCommand.Send).text.messageId
        h.store.model.onResult(io.github.nbjelanovic.otprotocol.CompanionDirectResult.Delivery(0, 3uL, id, CompanionDirectDelivery.DELIVERED))
        assertEquals(DIRECT_POLL_MILLIS, h.session.pollDelayMillis(), "delivered: the usual pace")
        h.store.model.onResult(io.github.nbjelanovic.otprotocol.CompanionDirectResult.Delivery(0, 3uL, id, CompanionDirectDelivery.COLLECTED))
        // One that never gets there: a minute at most.
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "two")))
        h.answer(plain(CompanionDirectOperation.SEND))
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
        h.now += DIRECT_FRESH_SEND_MILLIS
        assertTrue(h.session.poll())
        assertIs<CompanionDirectCommand.Again>(h.last.second)  // the chat may be gone there (D-306)
        h.answer(plain(CompanionDirectOperation.AGAIN, CompanionDirectStatus.STALE))
        assertTrue(h.session.poll())
        assertIs<CompanionDirectCommand.Send>(h.last.second)  // its copy is due (D-428)
        h.answer(plain(CompanionDirectOperation.SEND))
        assertEquals(DIRECT_POLL_MILLIS, h.session.pollDelayMillis())
    }

    @Test
    fun readyChatAsksForTheOtherPositionAndAgesItOut() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 4uL)))
        var location: CompanionDirectCommand.PollLocation? = null
        repeat(V1DirectChatRules.LOCATION_EVERY_TICKS) {
            assertTrue(h.session.poll())
            when (val c = h.last.second) {
                is CompanionDirectCommand.PollLocation -> { location = c; h.answer(position(0, 4uL, ageSeconds = 20u)) }
                is CompanionDirectCommand.PollReceived -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.Read -> h.answer(readResult(c.slot, CompanionDirectState.READY, 4uL))
                else -> error("unexpected $c")
            }
        }
        assertEquals(CompanionDirectCommand.PollLocation(0, 4uL), location)
        val pin = h.session.state().chats.single().peerLocation!!
        assertEquals(20L, pin.ageSeconds(h.now))
        assertFalse(pin.stale(h.now))
        // I-343: the device's ages, current below 750 s and gone at 1200 s (no longer 150 and 240 s).
        h.now += 130_000
        assertFalse(pin.stale(h.now))
        h.now += 600_000
        assertTrue(pin.stale(h.now))
        assertNotNull(h.session.state().chats.single().peerLocation)
        h.now += 450_000
        assertNull(h.session.state().chats.single().peerLocation, "gone by 1200 s")
    }

    @Test
    fun thePositionIsAskedForWhileTheServiceReadsTheDevicesStart() {
        // I-393 (2026-12-16 bench): board B held A's position, but the S24 said "Their location: Not shared". With
        // the service running, the device's start was read on the same ticks as the position, and took every turn.
        val h = Harness()
        h.store.startReads = true
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 4uL)))
        var asked = 0
        repeat(V1DirectChatRules.LOCATION_EVERY_TICKS * 4) {
            if (!h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.PollLocation -> { asked++; h.answer(position(0, 4uL, ageSeconds = 30u)) }
                is CompanionDirectCommand.PollReceived -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.Read ->
                    h.answer(if (c.slot == 0) readResult(0, CompanionDirectState.READY, 4uL) else readEmpty(c.slot))
                CompanionDirectCommand.ReadStart -> h.answer(plain(CompanionDirectOperation.START, CompanionDirectStatus.BUSY))
                else -> h.answer(plain(CompanionDirectOperation.DELIVERY, CompanionDirectStatus.BUSY))
            }
        }
        assertTrue(asked >= 2, "asked $asked times")
        assertTrue(h.sent.any { it.second == CompanionDirectCommand.ReadStart }, "the start is still read")
        assertEquals(30L, h.session.state().chats.single().peerLocation?.ageSeconds(h.now))
    }

    @Test
    fun aBoardWithoutLocationIsNotAskedAgainOnThisLink() {
        val h = Harness()
        h.session.connected()
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 4uL)))
        var asked = 0
        repeat(V1DirectChatRules.LOCATION_EVERY_TICKS * 3) {
            if (!h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.PollLocation -> { asked++; h.session.lost(h.last.first) }
                is CompanionDirectCommand.PollReceived -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.Read -> h.answer(readResult(c.slot, CompanionDirectState.READY, 4uL))
                else -> h.answer(plain(CompanionDirectOperation.DELIVERY, CompanionDirectStatus.BUSY))
            }
        }
        assertEquals(DIRECT_LOCATION_FAILURES_BEFORE_OFF, asked, "one lost reply is not enough to stop asking")
    }

    @Test
    fun shareChosenWithTheInvitationFollowsTheChatItStarted() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        assertTrue(h.session.submit(V1DirectAction.ShareWhenStarted(true)))
        assertTrue(h.session.state().shareChoice)
        h.session.submit(V1DirectAction.StartChat); h.answer(plain(CompanionDirectOperation.BEGIN))
        h.session.poll(); h.answer(bindingResult(CompanionDirectOperation.REVIEW))
        h.session.poll(); h.answer(plain(CompanionDirectOperation.ACCEPT))
        h.session.poll(); h.answer(plain(CompanionDirectOperation.FINISH))
        assertFalse(h.session.state().shareChoice, "used up by this invitation")
        h.drainReads(mapOf(0 to readResult(0, CompanionDirectState.READY, 2uL)))
        assertTrue(h.session.state().chats.single().shareWhenReady)
        h.session.submit(V1DirectAction.ShareChoiceUsed(binding))
        assertFalse(h.session.state().chats.single().shareWhenReady)

        // A declined invitation carries nothing over.
        h.session.submit(V1DirectAction.ShareWhenStarted(true))
        h.session.submit(V1DirectAction.EnterCode(222222)); h.answer(plain(CompanionDirectOperation.BEGIN))
        h.session.submit(V1DirectAction.Decline); h.answer(plain(CompanionDirectOperation.DECLINE))
        assertFalse(h.session.state().shareChoice)
    }

    @Test
    fun replyForAnotherExchangeIsNotTaken() {
        val h = Harness()
        h.session.connected()
        assertTrue(h.session.poll())
        assertFalse(h.session.receive(h.last.first + 5u, readEmpty(0)))
        assertTrue(h.session.busy)
    }

    @Test
    fun codesAreSixDigits() {
        assertEquals(123456, V1DirectChatRules.parseCode("123 456"))
        assertNull(V1DirectChatRules.parseCode("12345"))
        assertNull(V1DirectChatRules.parseCode("012345"))
        assertEquals("482 913", V1DirectChatRules.showCode(482913))
        assertEquals("direct:" + V1DirectChatRules.tag(peer), V1ConversationKey.parse("direct:" + V1DirectChatRules.tag(peer))?.key)
        assertNull(V1ConversationKey.parse("direct:xyz"))
    }

    // Board results (firmware OTDC v1 layout, mirrored by the Kotlin codec).
    private fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        ByteArray(size).also { "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte() }
    private fun plain(op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) = header(8, op, status)
    private fun bindingResult(op: CompanionDirectOperation) = header(8 + 64, op).also { peer.copyInto(it, 8); scope.copyInto(it, 40) }
    private fun readResult(slot: Int, state: CompanionDirectState, generation: ULong) =
        header(8 + 12 + 64, CompanionDirectOperation.READ).also {
            it[8] = slot.toByte(); it[9] = state.wire.toByte()
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong())
            if (state != CompanionDirectState.EMPTY) { peer.copyInto(it, 20); scope.copyInto(it, 52) }
        }
    private fun text(slot: Int, generation: ULong, id: UInt, body: String, senderId: UInt = 0x1000u + id): ByteArray {
        val bytes = body.encodeToByteArray()
        return header(28 + bytes.size, CompanionDirectOperation.RECEIVED).also {
            it[8] = slot.toByte()
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong()).putInt(20, id.toInt())
                .putInt(24, senderId.toInt())
            bytes.copyInto(it, 28)
        }
    }
    private fun position(slot: Int, generation: ULong, ageSeconds: UInt) =
        header(32, CompanionDirectOperation.LOCATION).also {
            it[8] = slot.toByte(); it[9] = 1
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong())
                .putInt(20, ageSeconds.toInt()).putInt(24, 451_234).putInt(28, -1_221_234)
        }
    private fun delivery(slot: Int, generation: ULong, id: UInt, phase: CompanionDirectDelivery) =
        header(24, CompanionDirectOperation.DELIVERY).also {
            it[8] = slot.toByte(); it[9] = phase.wire.toByte()
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong()).putInt(20, id.toInt())
        }

    companion object {
        private fun h8(op: CompanionDirectOperation, size: Int) = ByteArray(size).also {
            "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte()
        }
        fun readEmpty(slot: Int) = h8(CompanionDirectOperation.READ, 8 + 12 + 64).also { it[8] = slot.toByte() }
        fun blocked(slot: Int, peer: ByteArray?) = h8(CompanionDirectOperation.READ_BLOCKED, 8 + 4 + 32).also {
            it[8] = slot.toByte(); peer?.copyInto(it, 12)
        }
    }
}
