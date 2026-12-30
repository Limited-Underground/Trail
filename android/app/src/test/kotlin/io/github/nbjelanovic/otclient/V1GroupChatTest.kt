package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import org.junit.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** Task 5 (F8 member messages): the phone side of the group conversation. */
class V1GroupChatTest {
    /** [shared] stands for the runtime's store, which outlives each connection's session. */
    private class Harness(shared: V1GroupChatStore? = null, val comingGroups: MutableList<ULong> = mutableListOf()) {
        var now = 1_000_000L
        val store = shared ?: V1GroupChatStore { now }
        val sent = mutableListOf<Pair<UInt, ByteArray>>()
        val received = mutableListOf<V1GroupChatMessage>()
        var changes = 0
        var next = 1u
        var writes = true
        var more = false
        var current = true
        /** I-331: the checks that turned a group Send away, by name. */
        val refused = mutableListOf<V1GroupSendGuard>().also { list -> store.sendRefused = { list += it } }
        val session = BleGroupMessageSession(store, isCurrent = { current }, allocate = { next++ },
            send = { exchange, payload -> sent += exchange to payload; writes }, changed = { changes++ },
            onReceived = { received += it }, comingGroups = { comingGroups }, activeGroups = { listOf(5uL, 6uL) })

        fun reply(payload: ByteArray) = session.receive(sent.last().first,
            CompanionGroupConfigurationCodec.decodeResult(payload)) { more = it }
        fun lastOperation() = sent.last().second[5].toInt()
        /** The sent text a delivery question names. */
        fun asked() = java.nio.ByteBuffer.wrap(sent.last().second, 16, 4).order(java.nio.ByteOrder.LITTLE_ENDIAN).int.toUInt()
        /** I-590: after a question about a sent text or a count, the device is asked for new texts at once. */
        fun readNothingNew() {
            assertTrue(more)
            assertTrue(session.poll())
            assertEquals(11, lastOperation())
            more = false
            reply(byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 11, 5, 0))
            assertFalse(more)
        }
    }

    @Test fun readsReceivedTextsInOrderAndStartsAgainAfterABoardRestart() {
        val h = Harness()
        assertTrue(h.session.poll())
        assertEquals(11, h.lastOperation())
        assertEquals(0, after(h.sent.last().second))
        // First answer: learn the boot, then read again from the start of that boot.
        assertTrue(h.reply(message(boot = 7u, serial = 1u, text = "Hi")))
        assertTrue(h.more)
        assertTrue(h.store.messages.isEmpty())
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        h.session.poll()
        assertEquals(1, after(h.sent.last().second))
        h.reply(message(boot = 7u, serial = 2u, text = "On my way"))
        // The same serial again (a repeated answer) is shown once.
        h.session.poll()
        h.reply(message(boot = 7u, serial = 2u, text = "On my way"))
        assertEquals(listOf("Hi", "On my way"), h.store.messages.map { it.text })
        // Texts the board already kept when the app first reached it are shown, not notified.
        assertTrue(h.received.isEmpty())
        assertEquals("0102030405060708", h.store.messages.first().senderTag)
        // Nothing newer: wait for the next poll.
        h.session.poll()
        h.more = false
        h.reply(header(11, 5))
        assertFalse(h.more)
        // The board restarted: its serials start again.
        h.session.poll()
        h.reply(message(boot = 8u, serial = 1u, text = "Back", number = 13u))
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 8u, serial = 1u, text = "Back", number = 13u))
        assertEquals(listOf("Hi", "On my way", "Back"), h.store.messages.map { it.text })
        // After a board restart the texts are new: notified.
        assertEquals(listOf("Back"), h.received.map { it.text })
    }

    /**
     * I-210 (bench 2026-12-03): board B restarted, the S24 reconnected, and B received one text. The
     * app still asked "after serial 2" of the old boot, B answered "nothing newer" (which names no
     * boot), and the text showed only after the app was reopened.
     */
    @Test fun aReconnectAfterABoardRestartReadsTheNewBootFromTheStart() {
        val store = V1GroupChatStore { 1_000_000L }
        val before = Harness(store)
        before.session.poll()
        before.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        before.session.poll()
        before.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        before.session.poll()
        before.reply(message(boot = 7u, serial = 2u, text = "On my way"))
        before.session.poll()
        assertEquals(2, after(before.sent.last().second))
        before.reply(header(11, 5))

        // The board restarted: the link dropped and a new connection makes a new session.
        val h = Harness(store)
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        // Restarted with nothing received yet: keep asking from the start.
        h.reply(header(11, 5))
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 8u, serial = 1u, text = "after restart", number = 13u))
        assertTrue(h.more)
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 8u, serial = 1u, text = "after restart", number = 13u))
        assertEquals(listOf("Hi", "On my way", "after restart"), store.messages.map { it.text })
        // A text after a board restart is new: notified without reopening the app.
        assertEquals(listOf("after restart"), h.received.map { it.text })
        h.session.poll()
        assertEquals(1, after(h.sent.last().second))
    }

    /** A reconnect to the same boot (no restart) shows nothing twice and goes on after the last serial. */
    /** I-504: every read answer is logged with what became of it, by step, serial and number only. */
    @Test fun eachReadAnswerIsLoggedWithWhatBecameOfIt() {
        val h = Harness()
        val steps = mutableListOf<String>()
        h.store.readStep = { step, serial, number -> steps += "$step $serial $number" }
        h.session.poll()
        h.reply(message(boot = 7u, serial = 1u, text = "Hi", number = 4u))
        h.session.poll()
        h.reply(message(boot = 7u, serial = 1u, text = "Hi", number = 4u))
        h.session.poll()
        h.reply(header(11, 5))
        // Asked again with nothing new: not logged a second time.
        h.session.poll()
        h.reply(header(11, 5))
        // Serial 1 again is old; serial 2 repeats the sender and number 4 (a text already shown).
        h.session.poll()
        h.reply(message(boot = 7u, serial = 1u, text = "Hi", number = 4u))
        h.session.poll()
        h.reply(message(boot = 7u, serial = 2u, text = "Hi", number = 4u))
        h.session.poll()
        h.reply(message(boot = 7u, serial = 3u, text = "Later", number = 5u))
        h.store.newBoard()
        assertEquals(listOf("NEW_BOOT 0 0", "SHOWN_QUIETLY 1 4", "NONE_LEFT 1 0", "OLD_SERIAL 1 4", "SAME_TEXT 2 4",
            "SHOWN 3 5", "CLEARED_NEW_SETUP 0 0"), steps)
        // The support log takes exactly these and never a text.
        val kind = MeshTrailLogKind.GROUP_READ
        assertTrue(V1GroupReadStep.entries.all { kind.accepts("$it serial=4294967295 number=0") })
        assertFalse(kind.accepts("SHOWN serial=3 number=5 Later"))
    }

    @Test fun aReconnectToTheSameBootShowsNothingTwice() {
        val store = V1GroupChatStore { 1_000_000L }
        val before = Harness(store)
        before.session.poll()
        before.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        before.session.poll()
        before.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        before.session.poll()
        before.reply(message(boot = 7u, serial = 2u, text = "On my way"))
        before.session.poll()
        before.reply(header(11, 5))

        val h = Harness(store)
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        assertTrue(h.more)
        h.session.poll()
        assertEquals(2, after(h.sent.last().second))
        h.reply(message(boot = 7u, serial = 3u, text = "Later"))
        assertEquals(listOf("Hi", "On my way", "Later"), store.messages.map { it.text })
        assertEquals(listOf("Later"), h.received.map { it.text })
    }

    @Test fun sendingRecordsTheTextAndFollowsItsDelivery() {
        val h = Harness()
        assertFalse(h.session.sendText(5uL, ""))
        assertFalse(h.session.sendText(5uL, "x".repeat(81)))
        assertTrue(h.session.sendText(5uL, "Camp at 6"))
        assertEquals(10, h.lastOperation())
        assertEquals("Sending…", V1GroupChatRules.deliveryText(h.store.messages.single()))
        h.reply(sendResult(group = 5uL, number = 9u, total = 2, noPair = 1))
        val mine = h.store.messages.single()
        assertFalse(mine.incoming)
        assertEquals("Sending… · 1 member not connected yet", V1GroupChatRules.deliveryText(mine))
        // The next poll asks for its delivery before reading new texts.
        h.session.poll()
        assertEquals(12, h.lastOperation())
        h.reply(deliveryResult(5uL, 9u, total = 2, noPair = 1, delivered = 1, failed = 0))
        assertEquals("Sent to 1 of 2. Will retry. · 1 member not connected yet",
            V1GroupChatRules.deliveryText(h.store.messages.single()))
        // I-590: new texts are read before it is asked about again.
        h.readNothingNew()
        h.now += GROUP_CHAT_POLL_MILLIS
        h.session.poll()
        h.reply(deliveryResult(5uL, 9u, total = 2, noPair = 1, delivered = 2, failed = 0))
        val done = h.store.messages.single()
        assertTrue(done.deliveryFinal)
        assertEquals("Sent to all 2 · 1 member not connected yet", V1GroupChatRules.deliveryText(done))
        h.session.poll()
        assertEquals(11, h.lastOperation())
    }

    @Test fun aDeliveryTheBoardNoLongerKeepsEndsAsNotDelivered() {
        val h = Harness()
        h.session.sendText(5uL, "Hi")
        h.reply(sendResult(5uL, 9u, total = 2, noPair = 0))
        h.session.poll()
        h.reply(deliveryResult(5uL, 9u, total = 2, noPair = 0, delivered = 1, failed = 0))
        h.readNothingNew()
        h.now += GROUP_CHAT_POLL_MILLIS
        h.session.poll()
        // D-377 part 2: "missing" means the device evicted the text; the member still waiting did not get it.
        h.reply(header(12, 5))
        val m = h.store.messages.single()
        assertTrue(m.deliveryFinal)
        assertEquals("Sent to 1 of 2. 1 did not get it.", V1GroupChatRules.deliveryText(m))
        assertTrue(V1GroupChatRules.failed(m))
        // A text with no member to go to is final at once.
        h.session.sendText(5uL, "Hello?")
        h.reply(sendResult(5uL, 10u, total = 0, noPair = 2))
        assertEquals("Not sent: no member is connected with your device yet",
            V1GroupChatRules.deliveryText(h.store.messages.last()))
        // I-446: every other member has left; nobody to connect with, so it says there's no one else.
        h.session.sendText(5uL, "Anyone?")
        h.reply(sendResult(5uL, 20u, total = 0, noPair = 0))
        assertEquals("Not sent: there's no one else in this group", V1GroupChatRules.deliveryText(h.store.messages.last()))
    }

    @Test fun aTextPastTheWatchWaitsForItsMembersAndIsAskedAboutNowAndThen() {
        // D-377 part 2: the device keeps the text and sends it again when the member is heard. It is not given up.
        val h = Harness()
        h.session.sendText(5uL, "Late")
        h.reply(sendResult(5uL, 11u, total = 2, noPair = 0))
        h.now += V1GroupChatRules.DELIVERY_WATCH_MS + 1
        h.session.poll()
        assertEquals(12, h.lastOperation())
        h.reply(deliveryResult(5uL, 11u, total = 2, noPair = 0, delivered = 0, failed = 0))
        val waiting = h.store.messages.single()
        assertTrue(waiting.waiting)
        assertFalse(waiting.deliveryFinal)
        assertEquals("Failed sending. Will retry.", V1GroupChatRules.deliveryText(waiting))
        assertFalse(V1GroupChatRules.failed(waiting))
        // Until the next recheck the polls read new texts.
        h.session.poll()
        assertEquals(11, h.lastOperation())
        h.reply(header(11, 5))
        h.now += V1GroupChatRules.DELIVERY_RECHECK_MS
        h.session.poll()
        assertEquals(12, h.lastOperation())
        h.reply(deliveryResult(5uL, 11u, total = 2, noPair = 0, delivered = 1, failed = 0))
        assertEquals("Sent to 1 of 2. Will retry.", V1GroupChatRules.deliveryText(h.store.messages.single()))
        h.readNothingNew()
        h.now += V1GroupChatRules.DELIVERY_RECHECK_MS
        h.session.poll()
        // 24 h of the device's running time later it says failed.
        h.reply(deliveryResult(5uL, 11u, total = 2, noPair = 0, delivered = 1, failed = 1))
        val done = h.store.messages.single()
        assertTrue(done.deliveryFinal)
        assertEquals("Sent to 1 of 2. 1 did not get it.", V1GroupChatRules.deliveryText(done))
        h.now += V1GroupChatRules.DELIVERY_RECHECK_MS
        h.session.poll()
        assertEquals(11, h.lastOperation())
    }

    /**
     * I-590 (walk 2026-12-28): one member was out of reach, several texts were sent, and the others' texts waited up to
     * 7.5 minutes, because every turn asked about a sent text the far member had not confirmed.
     */
    @Test fun aMemberOutOfReachDoesNotHoldUpTheOthersTexts() {
        val h = Harness(comingGroups = mutableListOf(5uL))
        h.session.poll()
        h.reply(message(boot = 7u, serial = 1u, text = "Hi", number = 30u))
        h.session.poll()
        h.reply(message(boot = 7u, serial = 1u, text = "Hi", number = 30u))
        h.readNothingNew()
        var serial = 1u
        repeat(6) { n ->
            h.session.sendText(5uL, "Mine $n")
            h.reply(sendResult(5uL, 11u + n.toUInt(), total = 2, noPair = 0))
            // A minute until the next text, so one is always still being watched.
            repeat(12) { tick ->
                h.now += GROUP_CHAT_POLL_MILLIS
                if (tick == 3) serial++
                var asked = 0
                do {
                    assertTrue(h.session.poll())
                    // At most a text nobody has, a waiting one and a young one (I-595), a read after each, and the new text.
                    assertTrue(++asked <= 7, "$asked questions")
                    h.more = false
                    when (h.lastOperation()) {
                        12 -> h.reply(deliveryResult(5uL, h.asked(), total = 2, noPair = 0, delivered = 1, failed = 0))
                        18 -> h.reply(coming(5uL, listOf(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8) to 0)))
                        else -> if (after(h.sent.last().second) < serial.toInt()) {
                            h.reply(message(boot = 7u, serial = serial, text = "Theirs $serial", number = 30u + serial))
                        } else h.reply(header(11, 5))
                    }
                } while (h.more)
                // Read in the same turn it reached the device.
                assertEquals(serial.toInt() - 1, h.received.size)
            }
        }
        assertEquals((2..7).map { "Theirs $it" }, h.received.map { it.text })
        // The sent texts are still followed.
        assertTrue(h.sent.count { it.second[5].toInt() == 12 } > 60)
    }

    @Test fun aLostAnswerAboutASentTextStillLetsTheTextsBeReadNextAndTheOwnTextGoesFirst() {
        val h = Harness()
        h.session.sendText(5uL, "One")
        h.reply(sendResult(5uL, 1u, total = 1, noPair = 0))
        h.session.poll()
        assertEquals(12, h.lastOperation())
        // Need assistance tapped meanwhile goes before the read that is due.
        assertTrue(h.session.sendText(5uL, V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE), laneFree = false))
        h.session.lost(h.sent.last().first)
        h.session.poll()
        assertEquals(10, h.lastOperation())
        h.reply(sendResult(5uL, 2u, total = 1, noPair = 0))
        h.session.poll()
        assertEquals(11, h.lastOperation())
        h.reply(header(11, 5))
        h.session.poll()
        assertEquals(12, h.lastOperation())
    }

    /**
     * A device whose members in reach have each text [reachedAfter] ms after it was taken, on the timer the app uses.
     * It notes how long after the device knew the phone knew it too.
     */
    private inner class Bench(val h: Harness, val members: Int = 2, val inReach: MutableMap<ULong, Int> = mutableMapOf()) {
        val takenAt = mutableMapOf<UInt, Long>()
        val group = mutableMapOf<UInt, ULong>()
        var questions = 0
        val reachedAfter = 2_000L
        var number = 0u

        private fun answer() {
            val payload = h.sent.last().second
            when (h.lastOperation()) {
                10 -> {
                    val to = java.nio.ByteBuffer.wrap(payload, 8, 8).order(java.nio.ByteOrder.LITTLE_ENDIAN).long.toULong()
                    takenAt[++number] = h.now
                    group[number] = to
                    h.reply(sendResult(to, number, total = members, noPair = 0))
                }
                12 -> {
                    questions++
                    val asked = h.asked()
                    val to = group.getValue(asked)
                    val got = if (h.now - takenAt.getValue(asked) >= reachedAfter) inReach[to] ?: 0 else 0
                    h.reply(deliveryResult(to, asked, total = members, noPair = 0, delivered = got, failed = 0))
                }
                else -> h.reply(header(11, 5))
            }
        }

        /** The app's timer comes every [GROUP_CHAT_POLL_MILLIS]; what waits goes at once in the same turn. */
        fun turn(session: BleGroupMessageSession = h.session) {
            h.now += GROUP_CHAT_POLL_MILLIS
            var asked = 0
            do {
                h.more = false
                if (!session.poll()) return
                assertTrue(++asked < 30, "a turn ends")
                answer()
            } while (h.more || session.waiting)
        }
    }

    private val help = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)
    private fun Harness.line(text: String) = V1GroupChatRules.deliveryText(store.messages.last { it.text == text })

    /**
     * I-595 (bench 2026-12-29): one of two members was out of reach. The phone asked only about the oldest text still
     * open, so the next one said Sending for up to 90 seconds after the other member had it, and the queue waited.
     */
    @Test fun aTextOneMemberMissesDoesNotHoldBackTheNewsAboutTheNextOnes() {
        val h = Harness()
        val bench = Bench(h, inReach = mutableMapOf(5uL to 1))
        val texts = listOf("Creek", "Bridge", "Ridge")
        texts.forEach { h.session.sendText(5uL, it, laneFree = false) }
        // Each turn is 5 seconds: a text is with the member 2 s after it went, and the next turn shows it and sends the next.
        bench.turn()
        texts.forEachIndexed { n, text ->
            assertEquals("Sending…", h.line(text))
            assertEquals(n + 1, bench.takenAt.size)
            bench.turn()
            assertEquals("Sent to 1 of 2. Will retry.", h.line(text))
        }
        h.session.sendText(5uL, help, laneFree = false)
        bench.turn()
        bench.turn()
        assertEquals("Sent to 1 of 2. Will retry.", h.line(help))
        // The missing member comes back: all four are known soon, though they take turns.
        bench.inReach[5uL] = 2
        repeat(4) { bench.turn() }
        (texts + help).forEach { assertEquals("Sent to all 2", h.line(it)) }
    }

    /** I-595: nobody in one group, one of two in the other, also with a Need assistance nobody has. */
    @Test fun aGroupNobodyIsInReachOfDoesNotHoldBackAnotherGroup() {
        val h = Harness()
        val bench = Bench(h, inReach = mutableMapOf(6uL to 1))
        h.session.sendText(5uL, "Far", laneFree = false)
        h.session.sendText(5uL, help, laneFree = false)
        bench.turn()
        listOf("One", "Two", "Three").forEach { h.session.sendText(6uL, it, laneFree = false) }
        bench.turn()
        listOf("One", "Two", "Three").forEach {
            bench.turn()
            assertEquals("Sent to 1 of 2. Will retry.", h.line(it))
        }
        assertEquals("Sending…", h.line(help))
        assertEquals("Queued", h.line("Far"))
        // Also once the first group's texts are past their watch.
        h.now += V1GroupChatRules.DELIVERY_WATCH_MS
        bench.turn()
        assertEquals("Failed sending. Will retry.", h.line(help))
        h.session.sendText(6uL, "Four", laneFree = false)
        bench.turn()
        bench.turn()
        assertEquals("Sent to 1 of 2. Will retry.", h.line("Four"))
        // And back again: its waiting texts are found within their recheck while the other group keeps sending.
        bench.inReach[5uL] = 2
        h.session.sendText(6uL, "Five", laneFree = false)
        repeat(2) { bench.turn() }
        assertEquals("Sent to all 2", h.line(help))
        // Its queued text went as soon as that was known.
        bench.turn()
        assertEquals("Sent to all 2", h.line("Far"))
    }

    @Test fun withNobodyInReachTheQueueWaitsAndTheQuestionsStayFew() {
        val h = Harness()
        val bench = Bench(h)
        h.session.sendText(5uL, "First", laneFree = false)
        h.session.sendText(5uL, "Second", laneFree = false)
        repeat(18) { bench.turn() }
        assertEquals("Sending…", h.line("First"))
        assertEquals("Queued", h.line("Second"))
        assertEquals(1, bench.takenAt.size)
        assertTrue(bench.questions <= 18, "once a turn")
        // Past the watch only every 10 seconds.
        repeat(2) { bench.turn() }
        bench.questions = 0
        repeat(12) { bench.turn() }
        assertEquals(6, bench.questions)
        bench.inReach[5uL] = 1
        repeat(2) { bench.turn() }
        assertEquals("Sent to 1 of 2. Will retry.", h.line("First"))
        assertEquals(2, bench.takenAt.size)
    }

    @Test fun afterAnAppRestartTheLaterTextsAreAskedAboutToo() {
        val h = Harness()
        // As read back from the phone's file: open texts, and no memory of which were asked about.
        listOf(1u, 2u, 3u).forEach { h.store.sent(5uL, "Text $it", CompanionGroupDelivery(5uL, it, 2, 0, if (it == 3u) 0 else 1)) }
        val bench = Bench(h, inReach = mutableMapOf(5uL to 1))
        listOf(1u, 2u, 3u).forEach { bench.group[it] = 5uL; bench.takenAt[it] = 0L }
        bench.turn()
        assertEquals("Sent to 1 of 2. Will retry.", h.line("Text 3"))
        bench.inReach[5uL] = 2
        repeat(3) { bench.turn() }
        listOf(1, 2, 3).forEach { assertEquals("Sent to all 2", h.line("Text $it")) }
    }

    @Test fun needAssistanceIsAskedAboutFirst() {
        val h = Harness()
        h.store.sent(5uL, "Older", CompanionGroupDelivery(5uL, 1u, 2, 0))
        h.store.sent(6uL, help, CompanionGroupDelivery(6uL, 2u, 2, 0))
        h.session.poll()
        assertEquals(2u, h.asked())
        h.reply(deliveryResult(6uL, 2u, total = 2, noPair = 0, delivered = 0, failed = 0))
        // The other one follows in the same turn, after a read (I-590).
        h.session.poll()
        assertEquals(11, h.lastOperation())
        h.reply(header(11, 5))
        assertTrue(h.more)
        h.session.poll()
        assertEquals(1u, h.asked())
    }

    @Test fun waitingTextsAreAskedAboutInTurn() {
        val h = Harness()
        h.session.sendText(5uL, "One")
        h.reply(sendResult(5uL, 1u, total = 1, noPair = 0))
        h.store.sent(5uL, "Two", CompanionGroupDelivery(5uL, 2u, 1, 0))
        h.now += V1GroupChatRules.DELIVERY_WATCH_MS + 1
        h.session.poll()
        h.reply(deliveryResult(5uL, 1u, total = 1, noPair = 0, delivered = 0, failed = 0))
        h.session.poll()
        assertEquals(11, h.lastOperation())  // one waiting question per recheck interval
        h.reply(header(11, 5))
        h.now += V1GroupChatRules.DELIVERY_RECHECK_MS
        h.session.poll()
        // The second text is asked about next (the first was asked last time); its answer is taken for it.
        h.reply(deliveryResult(5uL, 2u, total = 1, noPair = 0, delivered = 1, failed = 0))
        assertEquals("Sent", V1GroupChatRules.deliveryText(h.store.messages.last()))
        assertEquals("Failed sending. Will retry.", V1GroupChatRules.deliveryText(h.store.messages.first()))
    }

    @Test fun everyGroupSendTurnedAwaySaysWhyInItsChatAndLogsTheCheck() {
        // I-331: the group chat kept the text and said nothing, and nothing reached any log.
        val h = Harness()
        fun refusedWith(guard: V1GroupSendGuard, text: String = "hello", group: ULong = 5uL,
            notice: String = guard.notice) {
            val before = h.refused.size
            assertFalse(h.session.sendText(group, text))
            assertEquals(notice, h.session.state().notice, guard.name)
            assertEquals(group, h.session.state().noticeGroup)
            assertEquals(listOf(guard), h.refused.drop(before), "logged by name")
        }
        refusedWith(V1GroupSendGuard.INVALID_TEXT, " ", notice = "Enter a message before sending.")
        refusedWith(V1GroupSendGuard.NOT_ENCODABLE, group = 0uL)
        // D-481: ten texts wait behind the first; one more is turned away.
        assertTrue(h.session.sendText(5uL, "On its way"))
        repeat(V1GroupQueue.LIMIT) { assertTrue(h.session.sendText(5uL, "Next $it")) }
        refusedWith(V1GroupSendGuard.QUEUE_FULL)
        // The link changed under the tap.
        h.current = false
        refusedWith(V1GroupSendGuard.LINK_CHANGED, V1QuickStatusComposer.label(CompanionQuickStatus.OK))
        h.current = true
        // The device's software has no group messages.
        h.store.available = false
        refusedWith(V1GroupSendGuard.UNAVAILABLE)
        assertTrue(h.sent.none { sentText(it.second) == "hello" })
    }

    // D-377 part 1 (firmware #626): a text the phone read but had not yet confirmed to the board before it restarted
    // is offered again after the restart. The same group, sender and number is shown once and not notified again.
    @Test fun aTextOfferedAgainAfterABoardRestartIsShownOnce() {
        val store = V1GroupChatStore { 1_000_000L }
        store.restarted(7u)
        store.catchingUp = false
        assertNotNull(store.received(7u, 1u, 5uL, "0102030405060708", 11u, "Hi", 0, false))
        store.restarted(8u)
        assertNull(store.received(8u, 1u, 5uL, "0102030405060708", 11u, "Hi", 0, false), "already shown")
        // The read goes on past it: the next text is new.
        assertNotNull(store.received(8u, 2u, 5uL, "0102030405060708", 12u, "On my way", 0, false))
        // Another sender, or the same number in another group, is a different text.
        assertNotNull(store.received(8u, 3u, 5uL, "1112131415161718", 11u, "Me too", 0, false))
        assertNotNull(store.received(8u, 4u, 6uL, "0102030405060708", 11u, "Other group", 0, false))
        assertEquals(listOf("Hi", "On my way", "Me too", "Other group"), store.messages.map { it.text })
    }

    @Test fun aDeviceSetUpAnewIsReadFromTheStartWithoutNotifying() {
        // I-214: with one store per app process, the texts another device had kept were notified as new when the
        // phone was set up with that device in the same app run.
        val store = V1GroupChatStore()
        store.restarted(4u)
        assertTrue(store.catchingUp, "the first device's kept texts are old news")
        assertNotNull(store.received(4u, 1u, 5uL, "0102030405060708", 1u, "from the first device", 0, false))
        store.catchingUp = false
        store.refuse(V1GroupSendGuard.NOT_CONNECTED, 5uL)
        // The same device restarting keeps the conversation, and its new texts are news.
        store.restarted(5u)
        assertFalse(store.catchingUp)
        assertEquals(1, store.messages.size)

        store.newBoard()
        assertNull(store.boot)
        assertTrue(store.messages.isEmpty(), "the earlier device's conversation leaves the screen")
        assertNull(store.notice)
        assertNull(store.received(5u, 2u, 5uL, "0102030405060708", 2u, "not before its first answer", 0, false))
        store.restarted(9u)
        assertTrue(store.catchingUp, "the new device's kept texts are shown, not notified")
        assertNotNull(store.received(9u, 1u, 7uL, "0102030405060708", 1u, "kept by the new device", 0, false))
        assertEquals(listOf("kept by the new device"), store.messages.map { it.text })
    }

    @Test fun aTextTakenBehindAPendingSendClearsItsGroupsOldNotice() {
        // #450 review: the notice still listed a text the person had just sent again while another send was out.
        val h = Harness()
        h.store.refuse(V1GroupSendGuard.NOT_CONNECTED, 5uL)
        h.store.refuse(V1GroupSendGuard.NO_GROUP, 6uL, "other group")
        assertTrue(h.session.sendText(5uL, "first"))
        assertTrue(h.session.sendText(5uL, "X"), "waits behind the send that is out")
        assertNull(V1GroupChatRules.notice(h.session.state(), 5uL, false))
        assertEquals("other group", V1GroupChatRules.notice(h.session.state(), 6uL, false))
    }

    @Test fun anUnavailableAnswerWaitsAndThenAsksAgain() {
        val h = Harness()
        h.session.poll()
        h.reply(header(11, 1))
        assertEquals(false, h.session.state().available)
        assertFalse(h.session.poll())
        assertFalse(h.session.sendText(5uL, "Hi"))
        // 2026-12-22 night bench: the answer was only for that moment (the device busy right after a join), and group
        // chat stayed off for the whole app run. It is asked again GROUP_UNAVAILABLE_RETRY_MS later.
        h.now += GROUP_UNAVAILABLE_RETRY_MS - 1
        assertFalse(h.session.poll())
        h.now += 1
        assertTrue(h.session.poll())
        assertEquals(11, h.lastOperation())
        h.reply(header(11, 5))  // nothing kept: group texts work after all
        assertEquals(true, h.session.state().available)
        assertTrue(h.session.sendText(5uL, "Hi"))
    }

    @Test fun aNewConnectionAsksAgainAtOnceAfterAnUnavailableAnswer() {
        val h = Harness()
        h.session.poll()
        h.reply(header(11, 1))
        assertFalse(h.session.poll())
        val next = Harness(h.store)
        assertTrue(next.session.poll())
        next.reply(header(11, 1))  // an older device keeps saying so: asked once more each connection or 30 s
        assertEquals(false, next.session.state().available)
        assertFalse(next.session.poll())
    }

    @Test fun rules() {
        assertEquals("Shorten your message before sending.", V1GroupChatRules.refusal("é".repeat(41)))
        assertNull(V1GroupChatRules.refusal("é".repeat(40)))
        assertEquals("80/80", V1GroupChatRules.counter("é".repeat(40)))
        val group = V1BoardGroupSummary(0, 5uL, 2u, 1, listOf(
            V1BoardGroupMember("Admin", true, "aa00000000000000"),
            V1BoardGroupMember("Member 2", false, "bb00000000000000"),
        ), distrusted = false)
        // I-158: the administrator by the public name the device keeps in the roster.
        assertEquals("Admin · Administrator", V1GroupChatRules.senderName("aa00000000000000", group, false))
        assertEquals("Member 2", V1GroupChatRules.senderName("bb00000000000000", group, true))
        assertEquals("Someone in the group", V1GroupChatRules.senderName("cc00000000000000", group, true))
        assertEquals("Someone in the group", V1GroupChatRules.senderName("aa00000000000000", null, true))
        // I-603: somebody who left keeps the name they last had in the group.
        fun line(id: Long, kind: V1GroupLineKind, name: String, tag: String = "cc00000000000000") =
            V1GroupChatLine(id, 5uL, kind, name, tag, 1u, 0L)
        val lines = listOf(line(1, V1GroupLineKind.JOINED, "Meg"), line(2, V1GroupLineKind.LEFT, "Megan"), line(3, V1GroupLineKind.LEFT, "Paul", "dd"))
        assertEquals("Megan", V1GroupChatRules.senderName("cc00000000000000", group, true, lines = lines))
        assertEquals("Member 2", V1GroupChatRules.senderName("bb00000000000000", group, true, lines = listOf(line(1, V1GroupLineKind.LEFT, "Old", "bb00000000000000"))))
        assertEquals("Someone in the group", V1GroupChatRules.senderName("cc00000000000000", group, true, lines = listOf(line(1, V1GroupLineKind.LEFT, ""))))
        assertTrue(V1GroupChatRules.reachText(false).contains("administrator"))
        val sent = V1GroupChatMessage(1, 5uL, false, "", "x", 0L, 1u, CompanionGroupDelivery(5uL, 1u, 3, 0, 1, 2), true)
        assertEquals("Sent to 1 of 3. 2 did not get it.", V1GroupChatRules.deliveryText(sent))
        assertEquals("Failed sending.", V1GroupChatRules.deliveryText(
            sent.with(CompanionGroupDelivery(5uL, 1u, 1, 0, 0, 1), true)))
        assertEquals("Sent", V1GroupChatRules.deliveryText(sent.with(CompanionGroupDelivery(5uL, 1u, 1, 0, 1, 0), true)))
        // Every delivery line comes from strings_group_delivery.xml; in English.
        fun line(d: CompanionGroupDelivery?, final: Boolean) =
            V1GroupChatRules.deliveryText(if (d == null) V1GroupChatMessage(1, 5uL, false, "", "x", 0L, 1u) else sent.with(d, final))
        assertEquals("Sending…", line(null, false))
        assertEquals("Not sent: no member is connected with your device yet", line(CompanionGroupDelivery(5uL, 1u, 0, 2), true))
        assertEquals("Sent to all 3", line(CompanionGroupDelivery(5uL, 1u, 3, 0, 3, 0), true))
        assertEquals("Failed sending.", line(CompanionGroupDelivery(5uL, 1u, 3, 0, 0, 0), true))
        assertEquals("Sent to 1 of 3. 2 did not get it.", line(CompanionGroupDelivery(5uL, 1u, 3, 0, 1, 0), true))
        assertEquals("Sent to 1 of 3. Will retry.", line(CompanionGroupDelivery(5uL, 1u, 3, 0, 1, 0), false))
        assertEquals("Sending… · 2 members not connected yet", line(CompanionGroupDelivery(5uL, 1u, 3, 2), false))
        val help = V1GroupChatMessage(2, 5uL, true, "aa00000000000000", "Need assistance", 0L, 2u)
        assertTrue(help.assistance)
        assertEquals(help, V1GroupChatUnread.pendingAssistance(listOf(help), emptyMap()))
        assertNull(V1GroupChatUnread.pendingAssistance(listOf(help), mapOf(5uL to 2L)))
    }

    @Test fun conversationKeys() {
        assertEquals(V1ConversationKey.Paired, V1ConversationKey.parse("paired"))
        assertEquals(V1ConversationKey.Group(0x107uL), V1ConversationKey.parse(V1ConversationKey.Group(0x107uL).key))
        assertNull(V1ConversationKey.parse("group:0"))
        assertNull(V1ConversationKey.parse("group:zz"))
        assertNull(V1ConversationKey.parse(null))
    }

    /** The text of a Send Group Text command (after its header, group id and length). */
    private fun sentText(command: ByteArray) = command.copyOfRange(17, command.size).decodeToString()

    private fun after(command: ByteArray) =
        java.nio.ByteBuffer.wrap(command, 8, 4).order(java.nio.ByteOrder.LITTLE_ENDIAN).int

    @Test fun theDeviceIsAskedWhatIsStillComingNowAndThen() {
        // D-377 part 3: only a device with Group Coming is asked; a group whose count is 0 shows nothing.
        val h = Harness(comingGroups = mutableListOf(5uL))
        // The texts are read first after connecting; the first question goes a little later.
        assertTrue(h.session.poll())
        assertEquals(11, h.lastOperation())
        h.reply(header(11, 5))
        h.now += GROUP_COMING_MS
        assertTrue(h.session.poll())
        assertEquals(18, h.lastOperation())
        h.reply(coming(5uL, listOf(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8) to 3, byteArrayOf(9, 9, 9, 9, 9, 9, 9, 9) to 0)))
        assertEquals(mapOf(5uL to mapOf("0102030405060708" to 3)), h.session.state().coming)
        // The texts are read between the questions.
        h.session.poll()
        assertEquals(11, h.lastOperation())
        h.reply(header(11, 5))
        h.now += GROUP_COMING_MS
        h.session.poll()
        assertEquals(18, h.lastOperation())
        h.reply(coming(5uL, listOf(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8) to 0)))
        assertTrue(h.session.state().coming.isEmpty())
        h.readNothingNew()
        // An answer other than OK changes nothing else: group chat stays available.
        h.now += GROUP_COMING_MS
        h.session.poll()
        h.reply(header(18, 1))
        assertTrue(h.session.state().coming.isEmpty())
        assertTrue(h.store.askable())
        h.readNothingNew()
        // A new connection drops the last device's counts.
        h.now += GROUP_COMING_MS
        h.session.poll()
        h.reply(coming(5uL, listOf(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8) to 2)))
        assertEquals(1, h.session.state().coming.size)
        val next = Harness(h.store)
        assertTrue(next.session.state().coming.isEmpty())
        // Without the feature (no groups to ask about) it is never asked.
        next.session.poll()
        assertEquals(11, next.lastOperation())
    }

    private fun coming(group: ULong, members: List<Pair<ByteArray, Int>>): ByteArray {
        val b = java.nio.ByteBuffer.allocate(17 + members.size * 9).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        b.put(header(18, 0)).putLong(group.toLong()).put(members.size.toByte())
        members.forEach { (tag, count) -> b.put(tag).put(count.toByte()) }
        return b.array()
    }

    private fun header(operation: Int, status: Int) =
        byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, operation.toByte(), status.toByte(), 0)

    private fun message(boot: UInt, serial: UInt, text: String, group: ULong = 5uL, number: UInt = serial + 10u): ByteArray {
        val bytes = text.encodeToByteArray()
        val b = java.nio.ByteBuffer.allocate(39 + bytes.size).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        b.put(header(11, 0)).putInt(boot.toInt()).putInt(serial.toInt()).putLong(group.toLong())
        b.put(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8)).putInt(number.toInt()).put(0).put(0).put(bytes.size.toByte()).put(bytes)
        return b.array()
    }

    private fun sendResult(group: ULong, number: UInt, total: Int, noPair: Int): ByteArray =
        java.nio.ByteBuffer.allocate(22).order(java.nio.ByteOrder.LITTLE_ENDIAN).put(header(10, 0))
            .putLong(group.toLong()).putInt(number.toInt()).put(total.toByte()).put(noPair.toByte()).array()

    private fun deliveryResult(group: ULong, number: UInt, total: Int, noPair: Int, delivered: Int, failed: Int) =
        java.nio.ByteBuffer.allocate(24).order(java.nio.ByteOrder.LITTLE_ENDIAN).put(header(12, 0))
            .putLong(group.toLong()).putInt(number.toInt()).put(total.toByte()).put(noPair.toByte())
            .put(delivered.toByte()).put(failed.toByte()).array()
}
