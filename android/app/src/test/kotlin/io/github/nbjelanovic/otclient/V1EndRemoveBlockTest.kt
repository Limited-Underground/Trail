package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionContactsOnlyAction
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionOutgoingState
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * D-295 on the phone: a chat started again from Contacts (no code, no Add a person, no Accept, and only for the
 * contact asked), the other side's start run without a card, Remove asking the device first, contacts-only, the
 * offer after Block, a closed chat, and messages that continue when the same device's chat comes back.
 */
class V1EndRemoveBlockTest {
    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val other = ByteArray(32) { (it + 0x61).toByte() }
    private val scope = ByteArray(32) { (it + 0x41).toByte() }
    private val scope2 = ByteArray(32) { (it + 0x21).toByte() }
    private val binding = CompanionDirectBinding(peer, scope)

    private class Harness {
        var now = 1_000L
        var elapsed = 10_000L
        // A-10: resends run on the elapsed clock; here it moves with either test clock.
        val store = V1DirectChatStore { now }.also { it.elapsedMillis = { elapsed + now } }
        val sent = mutableListOf<Pair<UInt, CompanionDirectCommand>>()
        val removed = mutableListOf<ByteArray>().also { list -> store.contactRemoved = { list += it } }
        private var next = 1u
        val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            sent += id to checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); true
        }, {}, { _, _ -> })

        val last get() = sent.last()
        fun answer(payload: ByteArray) = assertTrue(session.receive(last.first, payload))
        fun drainReads(conversations: Map<Int, ByteArray> = emptyMap(), blocked: Map<Int, ByteArray> = emptyMap()) {
            while (session.waiting) {
                assertTrue(session.poll())
                when (val c = last.second) {
                    is CompanionDirectCommand.Read -> answer(conversations[c.slot] ?: BleDirectSessionTest.readEmpty(c.slot))
                    is CompanionDirectCommand.ReadBlocked -> answer(BleDirectSessionTest.blocked(c.slot, blocked[c.slot]))
                    else -> error("unexpected $c")
                }
            }
        }
        /** Polls until a command of type T goes out. */
        inline fun <reified T : CompanionDirectCommand> pollFor(limit: Int = 10): T {
            repeat(limit) {
                assertTrue(session.poll())
                val c = last.second
                if (c is T) return c
                answerQuietly(c)
            }
            error("no ${T::class.simpleName}")
        }
        fun answerQuietly(c: CompanionDirectCommand) = when (c) {
            is CompanionDirectCommand.Read -> answer(BleDirectSessionTest.readEmpty(c.slot))
            CompanionDirectCommand.ReadStart -> answer(plainOf(CompanionDirectOperation.START, CompanionDirectStatus.BUSY))
            else -> answer(plainOf(wireOperation(c), CompanionDirectStatus.BUSY))
        }
        fun wireOperation(c: CompanionDirectCommand): CompanionDirectOperation {
            val bytes = checkNotNull(CompanionDirectConfigurationCodec.encode(c))
            return CompanionDirectOperation.entries.first { it.wire == bytes[5].toInt() }
        }
    }

    /** I-511: a quiet restart reads the chat once more before it begins the start; here it is still silent. */
    private fun Harness.stillSilent() {
        assertTrue(session.poll())
        assertEquals(CompanionDirectCommand.Read(0), last.second)
        answer(read(0, CompanionDirectState.READY, 3uL, scope))
    }

    @Test
    fun aContactsUnansweredTextRestartsTheChatByItselfWithNothingShown() {
        // D-306: the other person ended the chat; this phone's text goes unanswered. As they are a contact, the chat
        // starts again by itself (no button, no Accept), nothing shows, and the
        // window continues under the new keys with the text going again.
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        val again = h.pollFor<CompanionDirectCommand.Again>(20)
        assertContentEquals(peer, again.peer)
        assertNull(h.session.state().people.again)
        assertTrue(h.session.state().chats.single().queue.waits)
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        // D-328, D-406: asked and not answered (they are away, or removed this phone): the text is being retried. One on
        // the other device already is still on its way to their phone.
        val asked = h.session.state().chats.single()
        assertTrue(asked.awaitingAccept)
        val waiting = asked.messages.single()
        for (phase in listOf(CompanionDirectDelivery.QUEUED, CompanionDirectDelivery.FAILED, CompanionDirectDelivery.UNCONFIRMED))
            assertEquals("Failed sending. Retrying.",
                V1DirectChatRules.deliveryText(waiting.copy(delivery = phase), asked.awaitingAccept), "$phase")
        assertEquals("Sending…", V1DirectChatRules.deliveryText(
            waiting.copy(delivery = CompanionDirectDelivery.DELIVERED), asked.awaitingAccept))
        h.pollFor<CompanionDirectCommand.ReadStart>(20); h.answer(startAsker())
        h.stillSilent()
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.START, 482913, peopleNearby = true), h.last.second)
        // They accepted: the chat is being set up, so the text no longer waits for an Accept.
        assertFalse(h.session.state().chats.single().awaitingAccept)
        h.answer(plainOf(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll()); h.answer(reviewed(peer, scope2))
        val renewed = CompanionDirectBinding(peer, scope2)
        assertTrue(h.session.poll()); assertEquals(CompanionDirectCommand.Accept(renewed), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.ACCEPT))
        assertTrue(h.session.poll()); assertEquals(CompanionDirectCommand.Finish(renewed), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.FINISH))
        assertNull(h.session.state().people.again)  // nothing shows when it worked either
        // The device lists the new chat in place of the old one: the window continues with the text.
        h.session.submit(V1DirectAction.Refresh)
        h.drainReads(mapOf(1 to read(1, CompanionDirectState.READY, 4uL, scope2)))
        val chat = h.session.state().chats.single()
        assertEquals(renewed, chat.binding)
        assertEquals(listOf("one"), chat.messages.map { it.text })
        // D-306 review: the unanswered text goes again exactly once under the new keys.
        val before = h.sent.count { (it.second as? CompanionDirectCommand.Send)?.text?.text == "one" }
        repeat(30) {
            if (!h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.Read -> h.answer(read(c.slot, CompanionDirectState.READY, 4uL, scope2).takeIf { c.slot == 1 }
                    ?: BleDirectSessionTest.readEmpty(c.slot))
                is CompanionDirectCommand.Send -> h.answer(plainOf(CompanionDirectOperation.SEND))
                else -> h.answerQuietly(c)
            }
        }
        assertEquals(before + 1, h.sent.count { (it.second as? CompanionDirectCommand.Send)?.text?.text == "one" })
    }

    /**
     * The range walk of 2026-12-23: a contact's chat whose other device goes out of range and comes back. This phone's
     * device lists the chat as Ready all along; back in range, the devices agree new keys.
     */
    private inner class Walk {
        val h = Harness()
        val steps = mutableListOf<V1RestartStep>().also { list -> h.store.people.step = { list += it } }
        var inRange = false
            set(value) { field = value; if (value) { generation++; backAt = h.now } }
        var request = CompanionOutgoingState.WAITING
        /** The texts the device sent on once the other one was back, in order. */
        val went = mutableListOf<String>()
        /** Seconds from being back in range until each of them went. */
        val wentAfter = mutableListOf<Long>()
        private var backAt = 0L
        private val ids = mutableSetOf<UInt>()
        private var generation = 3uL
        private fun chat() = read(0, CompanionDirectState.READY, generation, scope)

        init {
            h.store.startReads = true  // as the service sets it: the device's start is read now and then
            h.session.connected(); h.drainReads(mapOf(0 to chat()))
            h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        }

        /** [taken]: this phone's own device takes the text, whether or not the other one is there. */
        fun type(text: String, taken: Boolean = false) {
            val before = h.sent.size
            assertTrue(h.session.submit(V1DirectAction.Send(binding, text)))
            if (h.sent.size == before) return  // queued behind the one on its way (D-428)
            if (taken) h.answer(plainOf(CompanionDirectOperation.SEND)) else answer()
        }

        private fun answer() {
            val c = h.last.second
            // The device refuses a command that still names the keys before the ones it has now.
            val asked = when (c) {
                is CompanionDirectCommand.Send -> c.text.generation
                is CompanionDirectCommand.PollDelivery -> c.generation
                is CompanionDirectCommand.PollReceived -> c.generation
                else -> generation
            }
            if (asked != generation) h.answer(plainOf(h.wireOperation(c), CompanionDirectStatus.STALE)) else answer(c)
        }

        private fun answer(c: CompanionDirectCommand) = when (c) {
            is CompanionDirectCommand.Read -> h.answer(if (c.slot == 0) chat() else BleDirectSessionTest.readEmpty(c.slot))
            is CompanionDirectCommand.Send -> {
                if (inRange) { went += c.text.text; wentAfter += (h.now - backAt) / 1_000L; ids += c.text.messageId }
                h.answer(plainOf(CompanionDirectOperation.SEND, if (inRange) CompanionDirectStatus.OK else CompanionDirectStatus.BUSY))
            }
            is CompanionDirectCommand.PollDelivery -> h.answer(delivery(c,
                if (c.messageId in ids) CompanionDirectDelivery.COLLECTED else CompanionDirectDelivery.QUEUED))
            is CompanionDirectCommand.Again -> h.answer(plainOf(CompanionDirectOperation.AGAIN))
            // The old request's start comes only now.
            CompanionDirectCommand.ReadStart -> if (inRange) h.answer(startAsker()) else h.answerQuietly(c)
            CompanionDirectCommand.ReadOutgoing -> h.answer(outgoing(request.wire))
            else -> h.answerQuietly(c)
        }

        /** Runs at the app's own pace, so the times are the real ones. */
        fun run(seconds: Int) {
            val end = h.now + seconds * 1_000L
            while (h.now < end) {
                h.now += h.session.pollDelayMillis() ?: 1_000L
                if (h.session.poll()) answer()
            }
        }

        val asked get() = h.sent.count { it.second is CompanionDirectCommand.Again }
        val begun get() = h.sent.count { it.second is CompanionDirectCommand.Begin }
    }

    @Test
    fun aDeviceBackInRangeGetsTheWaitingTextsInOrderAndTheRestartIsDropped() {
        // I-511: texts waited while the other device was out of range and a quiet restart was asked for. Back in
        // range, its start was begun anyway, which closed the chat's radio for 5 minutes, and nothing went.
        val walk = Walk()
        walk.type("one", taken = true)
        listOf("two", "three", "four").forEach { walk.type(it) }
        walk.run(100)
        assertEquals(1, walk.asked)
        assertTrue(walk.went.isEmpty())
        walk.inRange = true
        walk.run(30)
        assertEquals(listOf("one", "two", "three", "four"), walk.went, "all within 30 seconds, in order; went after ${walk.wentAfter} s")
        assertTrue(V1RestartStep.CHAT_BACK in walk.steps)
        walk.run(600)
        assertEquals(4, walk.went.size, "each once")
        assertEquals(0, walk.begun)
        assertEquals(1, walk.asked)
    }

    @Test
    fun theWalksOldRestartRequestIsDroppedWhenItsStartComesAfterTheChatWorksAgain() {
        // I-511, the 13:52 case, step by step: a quiet restart ends without an answer, a later status asks for another
        // one, the chat works again with new keys, and only then the device offers the start of that old request.
        val walk = Walk()
        walk.type("walk test 6", taken = true)
        walk.run(90)
        assertEquals(1, walk.asked)
        walk.type("walk test 7")
        walk.request = CompanionOutgoingState.NO_ANSWER
        walk.run(15)
        assertTrue(V1RestartStep.NOT_CONNECTED in walk.steps)
        walk.request = CompanionOutgoingState.WAITING
        walk.run(120)
        assertEquals(1, walk.asked, "the text typed while the first ran asks for no second one")
        // Need assistance goes ahead of the waiting texts, as on the walk.
        walk.type("Need assistance")
        walk.run(90)
        assertEquals(2, walk.asked)
        assertTrue(walk.h.store.people.quietAskingKey != null)
        walk.inRange = true
        walk.run(60)
        assertEquals(0, walk.begun)
        assertTrue(V1RestartStep.CHAT_BACK in walk.steps)
        assertEquals(listOf("Need assistance", "walk test 6", "walk test 7"), walk.went, "went after ${walk.wentAfter} s")
        assertEquals(2, walk.asked)
    }

    @Test
    fun anOlderUnansweredTextDoesNotRestartTheChatTheMomentANewOneIsSent() {
        // I-511 (2026-12-23, 14:02): one ordinary text restarted the chat at once.
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "old"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.store.model.noteUnanswered(binding))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "new"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        fun poll(times: Int) = repeat(times) {
            if (!h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.Read -> h.answer(read(0, CompanionDirectState.READY, 3uL, scope)
                    .takeIf { c.slot == 0 } ?: BleDirectSessionTest.readEmpty(c.slot))
                is CompanionDirectCommand.Send -> h.answer(plainOf(CompanionDirectOperation.SEND))
                is CompanionDirectCommand.Again -> h.answer(plainOf(CompanionDirectOperation.AGAIN, CompanionDirectStatus.BUSY))
                else -> h.answerQuietly(c)
            }
        }
        poll(20)
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.Again })
        // The new text goes unanswered too: now once, and a busy device's refusal is not asked again.
        h.now += DIRECT_NO_ANSWER_MILLIS
        poll(60)
        assertEquals(1, h.sent.count { it.second is CompanionDirectCommand.Again })
    }

    @Test
    fun aTextSentWhileARestartRunsDoesNotAllowAnotherStraightAfterIt() {
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.pollFor<CompanionDirectCommand.Again>(20); h.answer(plainOf(CompanionDirectOperation.AGAIN))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "Need assistance")))
        h.answer(plainOf(CompanionDirectOperation.SEND))
        assertEquals(1, h.store.restartAllowed.size)
        h.pollFor<CompanionDirectCommand.ReadOutgoing>(20); h.answer(outgoing(CompanionOutgoingState.NO_ANSWER.wire))
        assertTrue(h.store.restartAllowed.isEmpty())
        // The next text the person sends allows one again (D-381).
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "I'm OK")))
        assertEquals(1, h.store.restartAllowed.size)
    }

    @Test
    fun aTextToSomeoneWhoRemovedThisPhoneSaysItWillRetryAsWhenTheyAreAway() {
        // D-406: the other person removed this phone. Their device does not take the text and nobody accepts the chat
        // asked for, which is all this phone sees when they are away too. It cannot tell the two apart, so both say
        // "Will retry" (it does go again, D-264), though here only a chat started again gets the text through.
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        val id = h.session.state().chats.single().messages.single().messageId
        h.store.model.onResult(CompanionDirectResult.Delivery(0, 3uL, id, CompanionDirectDelivery.FAILED))
        fun words() = h.session.state().chats.single().let { V1DirectChatRules.deliveryText(it.messages.single(), it.awaitingAccept) }
        assertEquals("Failed sending. Will retry.", words())
        // The ask is out, then ends unanswered; from then on nothing asks again by itself (D-381).
        h.pollFor<CompanionDirectCommand.Again>(20); h.answer(plainOf(CompanionDirectOperation.AGAIN))
        assertEquals("Failed sending. Retrying.", words())
        h.pollFor<CompanionDirectCommand.ReadOutgoing>(20); h.answer(outgoing(CompanionOutgoingState.NO_ANSWER.wire))
        assertTrue(h.store.restartAllowed.isEmpty())
        assertEquals("Failed sending. Will retry.", words())
    }

    @Test
    fun aRestartedChatsWaitingTextGoesOnceItIsReadyAndItsReceiptIsFollowedClosely() {
        // I-419 (2026-12-17 pm bench): after the quiet restart the waiting text went 26 s after the new chat was Ready
        // (reads went one every 3 s), and Delivered showed about 60 s after the device had the receipt (a text sent
        // again was not followed closely). Now the new chat is read on every tick until it is Ready, reads go one a
        // second, the text goes at once, and its receipt is asked for every second.
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.pollFor<CompanionDirectCommand.Again>(20); h.answer(plainOf(CompanionDirectOperation.AGAIN))
        h.pollFor<CompanionDirectCommand.ReadStart>(20); h.answer(startAsker())
        h.stillSilent()
        assertTrue(h.session.poll()); h.answer(plainOf(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll()); h.answer(reviewed(peer, scope2))
        assertTrue(h.session.poll()); h.answer(plainOf(CompanionDirectOperation.ACCEPT))
        assertTrue(h.session.poll()); assertIs<CompanionDirectCommand.Finish>(h.last.second)
        h.answer(plainOf(CompanionDirectOperation.FINISH))
        // The device lists the new chat, not Ready yet (the radio opens a few seconds later).
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
        h.drainReads(mapOf(1 to read(1, CompanionDirectState.ACCEPTED, 0uL, scope2)))
        assertEquals(1, h.store.model.conversations.single().slot)
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
        // It is read again within a tick or two, and once Ready the waiting text goes on the next poll.
        var polls = 0
        while (true) {
            assertTrue(h.session.poll()); polls++
            val c = h.last.second
            if (c is CompanionDirectCommand.Read && c.slot == 1) break
            h.answerQuietly(c)
        }
        assertTrue(polls <= 2, "read again after $polls polls")
        h.answer(read(1, CompanionDirectState.READY, 4uL, scope2))
        val send = h.pollFor<CompanionDirectCommand.Send>(4)
        assertEquals("one", send.text.text)
        h.answer(plainOf(CompanionDirectOperation.SEND))
        // Sent again and taken by the device: its receipt is asked for every second.
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
    }

    @Test
    fun aQuietRestartThatWorkedDoesNotHoldBackTheNextOne() {
        // I-419 (2026-12-17 night bench): a quiet restart that worked used up the contact's 10 minutes; when the other
        // person then removed this phone, its text waited about 7 min before the next restart went. Only a restart
        // that did not get the chat going counts.
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.pollFor<CompanionDirectCommand.Again>(20); h.answer(plainOf(CompanionDirectOperation.AGAIN))
        h.pollFor<CompanionDirectCommand.ReadStart>(20); h.answer(startAsker())
        h.stillSilent()
        assertTrue(h.session.poll()); h.answer(plainOf(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll()); h.answer(reviewed(peer, scope2))
        assertTrue(h.session.poll()); h.answer(plainOf(CompanionDirectOperation.ACCEPT))
        assertTrue(h.session.poll()); assertIs<CompanionDirectCommand.Finish>(h.last.second)
        h.answer(plainOf(CompanionDirectOperation.FINISH))
        h.drainReads(mapOf(1 to read(1, CompanionDirectState.ACCEPTED, 0uL, scope2)))
        while (true) {
            assertTrue(h.session.poll())
            val c = h.last.second
            if (c is CompanionDirectCommand.Read && c.slot == 1) break
            h.answerQuietly(c)
        }
        h.answer(read(1, CompanionDirectState.READY, 4uL, scope2))
        h.pollFor<CompanionDirectCommand.Send>(4); h.answer(plainOf(CompanionDirectOperation.SEND))
        assertEquals(1, h.sent.count { it.second is CompanionDirectCommand.Again }, "not again at once: the text sent again has its minute")
        // The other person removes this phone: the text goes unanswered and the next restart goes a minute or so
        // later, without waiting out the 10 minutes.
        val binding2 = CompanionDirectBinding(peer, scope2)
        h.elapsed += 60_000L
        assertTrue(h.session.submit(V1DirectAction.Send(binding2, "two"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        var again = 0
        repeat(40) {
            if (!h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.Again -> { again++; h.answer(plainOf(CompanionDirectOperation.AGAIN, CompanionDirectStatus.STALE)) }
                is CompanionDirectCommand.Read -> h.answer(read(1, CompanionDirectState.READY, 4uL, scope2).takeIf { c.slot == 1 }
                    ?: BleDirectSessionTest.readEmpty(c.slot))
                else -> h.answerQuietly(c)
            }
        }
        assertEquals(1, again)
        // D-381: that restart used up the text "two" sent; the next needs a new text.
        assertTrue(h.store.restartAllowed.isEmpty())
    }

    @Test
    fun aTextSentBeforeTheChatCameBackReadyGoesAgainAsSoonAsItIsReadyAndOnlyOnce() {
        // I-419 (2026-12-18 bench, S24): a text went before the chat was Ready again (its device had restarted), the
        // chat was Ready 17 s later, and the text went again only on its timer, 13 s after that. Now it goes on the
        // change to Ready, oldest first (D-309), and its timer does not send it a second time.
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "two")), "queued behind it")
        val sent = mutableListOf<String>()
        fun readAs(state: CompanionDirectState, generation: ULong) {
            repeat(40) {
                if (!h.session.poll()) return@repeat
                when (val c = h.last.second) {
                    is CompanionDirectCommand.Read -> {
                        h.answer(read(c.slot, state, generation, scope).takeIf { c.slot == 0 } ?: BleDirectSessionTest.readEmpty(c.slot))
                        if (c.slot == 0) return
                    }
                    is CompanionDirectCommand.Send -> { sent += c.text.text; h.answer(plainOf(CompanionDirectOperation.SEND)) }
                    else -> h.answerQuietly(c)
                }
            }
            error("chat not read")
        }
        // The device lists the chat not Ready (reconnecting its radio), then Ready again under the same keys.
        readAs(CompanionDirectState.ACCEPTED, 0uL)
        h.now += 17_000L
        readAs(CompanionDirectState.READY, 3uL)
        assertTrue(sent.isEmpty())
        repeat(12) {
            if (!h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.Send -> { sent += c.text.text; h.answer(plainOf(CompanionDirectOperation.SEND)) }
                is CompanionDirectCommand.Read -> h.answer(read(c.slot, CompanionDirectState.READY, 3uL, scope).takeIf { c.slot == 0 }
                    ?: BleDirectSessionTest.readEmpty(c.slot))
                else -> h.answerQuietly(c)
            }
        }
        // The oldest goes at once; the newer one follows once it reached the other device (I-351, D-309 order).
        assertEquals(listOf("one"), sent, "the oldest again at once, once; ${h.store.model.messages(binding).map { "${it.text}:${it.delivery}:${it.nextAttemptMillis}:${it.generation}:${it.missedAck}" }} now=${h.now} cmds=${h.sent.takeLast(12).map { it.second::class.simpleName }}")
        // Their timers (DIRECT_RESEND_FIRST_MILLIS from the first send) do not add a copy now.
        h.now += 45_000L
        repeat(12) {
            if (!h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.Send -> { sent += c.text.text; h.answer(plainOf(CompanionDirectOperation.SEND)) }
                is CompanionDirectCommand.Read -> h.answer(read(c.slot, CompanionDirectState.READY, 3uL, scope).takeIf { c.slot == 0 }
                    ?: BleDirectSessionTest.readEmpty(c.slot))
                else -> h.answerQuietly(c)
            }
        }
        assertEquals(listOf("one"), sent)
    }

    @Test
    fun aQuietRestartBeginsOnceTheOtherDeviceAnswersWhileTheServiceReadsStarts() {
        // I-373 / I-391 (2026-12-16 bench, R1): board B sent the restart and board A answered at once, but board B
        // never got the people-nearby Begin. Here as in the app: the service reads the device's start on its own
        // ticks, and the device says "waiting" for some seconds before the answer comes.
        val h = Harness()
        h.store.startReads = true
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.pollFor<CompanionDirectCommand.Again>(40)
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        var polls = 0
        var begin: CompanionDirectCommand.Begin? = null
        while (begin == null && polls < 60) {
            polls++
            if (!h.session.poll()) continue
            val answered = polls > 12  // A's answer reaches board B after a dozen polls
            when (val c = h.last.second) {
                CompanionDirectCommand.ReadOutgoing -> h.answer(outgoing(if (answered) 2 else 1))
                CompanionDirectCommand.ReadStart ->
                    if (answered) h.answer(startAsker()) else h.answer(plainOf(CompanionDirectOperation.START, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.Read -> h.answer(read(0, CompanionDirectState.READY, 3uL, scope).takeIf { c.slot == 0 }
                    ?: BleDirectSessionTest.readEmpty(c.slot))
                is CompanionDirectCommand.Begin -> begin = c
                else -> h.answerQuietly(c)
            }
        }
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.START, 482913, peopleNearby = true), begin)
        assertTrue(polls < 30, "began $polls polls in")
    }

    @Test
    fun aQuietRestartCutShortByANewConnectionGoesAgainOnIt() {
        // I-373 (2026-12-16 bench, R1): the restart was asked and answered, but the phone never began the pairing.
        // A new connection (D-309's quiet reconnect after a slow request) ends the phone's restart and the device
        // forgets the request; the next try waited 10 minutes. Now it goes again on the new connection, and each
        // step is logged by name.
        val h = Harness()
        val steps = mutableListOf<V1RestartStep>()
        h.store.people.step = { steps += it }
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.pollFor<CompanionDirectCommand.Again>(40)
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        assertEquals(listOf(V1RestartStep.ASKED, V1RestartStep.ASK_TAKEN), steps)
        // The link drops and comes back before the start was read.
        h.elapsed += 5_000
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        assertEquals(V1RestartStep.LINK_CHANGED, steps[2])
        assertEquals(V1RestartStep.NOT_CONNECTED, steps[3])
        val again = h.pollFor<CompanionDirectCommand.Again>(40)
        assertContentEquals(peer, again.peer)
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        h.pollFor<CompanionDirectCommand.ReadStart>(20); h.answer(startAsker())
        h.stillSilent()
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.START, 482913, peopleNearby = true), h.last.second)
        assertTrue(V1RestartStep.START_READ in steps)
        assertNull(h.session.state().people.again, "still nothing shown")
    }

    @Test
    fun aQuietRestartTheOtherDeviceNeverAnsweredWaitsItsTenMinutes() {
        // D-306: a person only away is asked again at most every 10 minutes; a new connection does not change that.
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.pollFor<CompanionDirectCommand.Again>(40)
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        h.pollFor<CompanionDirectCommand.ReadOutgoing>(20); h.answer(outgoing(3))  // no answer
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        repeat(40) { if (h.session.poll()) keepChat(h) }
        assertEquals(1, h.sent.count { it.second is CompanionDirectCommand.Again })
    }

    @Test
    fun noQuietRestartBeforeTheBlockedListIsReadNorForABlockedDevice() {
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        // As if the blocked list had not been read yet on this connection.
        h.store.blockedKnown = false
        repeat(30) { if (h.session.poll()) keepChat(h) }
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.Again })
        // Read, with this device on it: still nothing.
        h.store.blocked[0] = peer
        h.store.blockedKnown = true
        repeat(30) { if (h.session.poll()) keepChat(h) }
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.Again })
        // Not blocked: now it goes.
        h.store.blocked[0] = null
        repeat(30) { if (h.session.poll()) keepChat(h) }
        assertEquals(1, h.sent.count { it.second is CompanionDirectCommand.Again })
    }

    @Test
    fun aTapTakesOverAQuietRestartAndTheLimitHoldsAcrossAReconnect() {
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.pollFor<CompanionDirectCommand.Again>(20)
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        assertNull(h.session.state().people.again)  // quiet
        // The person taps Start a chat for that contact: the same restart shows now, nothing new is sent.
        val sent = h.sent.size
        assertTrue(h.session.submit(V1DirectAction.StartAgain(h.store.contacts.all().single(), "Ana")))
        assertIs<V1StartAgain.Asking>(h.session.state().people.again)
        assertEquals(sent, h.sent.size)
        // It ends unanswered: now it says so (no longer quiet).
        h.pollFor<CompanionDirectCommand.ReadOutgoing>(20)
        h.answer(outgoing(3))
        assertEquals(V1StartAgain.NotReached("Ana"), h.session.state().people.again)
        assertTrue(h.session.submit(V1DirectAction.DismissStartAgain))
        // A reconnect does not start the 10 minutes again.
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        repeat(30) { if (h.session.poll()) keepChat(h) }
        assertEquals(1, h.sent.count { it.second is CompanionDirectCommand.Again })
    }

    private fun keepChat(h: Harness) {
        when (val c = h.last.second) {
            is CompanionDirectCommand.Read -> h.answer(read(c.slot, CompanionDirectState.READY, 3uL, scope).takeIf { c.slot == 0 }
                ?: BleDirectSessionTest.readEmpty(c.slot))
            is CompanionDirectCommand.ReadBlocked -> h.answer(BleDirectSessionTest.blocked(c.slot, null))
            is CompanionDirectCommand.Again -> h.answer(plainOf(CompanionDirectOperation.AGAIN, CompanionDirectStatus.STALE))
            else -> h.answerQuietly(c)
        }
    }

    @Test
    fun aQuietRestartThatGetsNoAnswerShowsNothingAndOnlyANewTextStartsTheNext() {
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "one"))); h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        h.pollFor<CompanionDirectCommand.Again>(20)
        h.answer(plainOf(CompanionDirectOperation.AGAIN, CompanionDirectStatus.STALE))
        assertNull(h.session.state().people.again)  // no "can't be reached", no "chat once more"
        // Not again by itself (the chat stays listed meanwhile).
        fun keepPolling(times: Int) = repeat(times) {
            if (!h.session.poll()) return@repeat
            when (val c = h.last.second) {
                is CompanionDirectCommand.Read -> h.answer(read(c.slot, CompanionDirectState.READY, 3uL, scope).takeIf { c.slot == 0 }
                    ?: BleDirectSessionTest.readEmpty(c.slot))
                is CompanionDirectCommand.Again -> h.answer(plainOf(CompanionDirectOperation.AGAIN, CompanionDirectStatus.STALE))
                else -> h.answerQuietly(c)
            }
        }
        keepPolling(30)
        assertEquals(1, h.sent.count { it.second is CompanionDirectCommand.Again })
        // D-381 (I-463): no restart on a timer, however long the chat stays unanswered, across a reconnect too.
        h.elapsed += 60L * 60_000L
        h.now += 60L * 60_000L
        keepPolling(30)
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        keepPolling(30)
        assertEquals(1, h.sent.count { it.second is CompanionDirectCommand.Again })
        // A new text the person sends allows one more, also one queued behind another (D-428).
        val before = h.sent.size
        assertTrue(h.session.submit(V1DirectAction.Send(binding, "two")))
        if (h.sent.size > before) h.answer(plainOf(CompanionDirectOperation.SEND))
        h.now += DIRECT_NO_ANSWER_MILLIS
        keepPolling(30)
        assertEquals(2, h.sent.count { it.second is CompanionDirectCommand.Again })
    }

    @Test
    fun blockFromContactsSendsTheKeyAndSaysWhyWhenRefused() {
        // D-309 (I-340): Block on the contact page, with no open chat.
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        val contact = h.store.contacts.all().single()
        assertTrue(h.session.submit(V1DirectAction.BlockContact(contact)))
        assertContentEquals(peer, assertIs<CompanionDirectCommand.BlockKey>(h.last.second).peer)
        h.answer(plainOf(CompanionDirectOperation.BLOCK_KEY, CompanionDirectStatus.REFUSED))
        assertEquals("Your device doesn't know this device. Start a chat with it first.", h.session.state().notice)
        // #462 review: the answer belongs to that device's contact page only.
        assertEquals(h.session.state().notice, h.session.state().noticeForPeer(peer))
        assertEquals(null, h.session.state().generalNotice)
        assertEquals(null, h.session.state().noticeForPeer(ByteArray(32) { 0x7f }))
        assertTrue(h.session.submit(V1DirectAction.BlockContact(contact)))
        h.answer(plainOf(CompanionDirectOperation.BLOCK_KEY, CompanionDirectStatus.FULL))
        assertEquals("Your device's block list is full. Unblock a device first.", h.session.state().notice)
        // Blocked: the blocked list is read again (the row shows) and the one-tap offers come.
        assertTrue(h.session.submit(V1DirectAction.BlockContact(contact)))
        h.answer(plainOf(CompanionDirectOperation.BLOCK_KEY))
        assertTrue(h.session.state().afterBlock)
        h.drainReads(blocked = mapOf(0 to peer))
        assertContentEquals(peer, h.session.state().blocked.single().peer)
    }

    @Test
    fun unblockSendsItsCommandAndTheRowUpdates() {
        // I-373 (bench 2026-12-14): Unblock goes to the device, and the blocked row goes once the device says OK.
        val h = Harness()
        h.session.connected(); h.drainReads(blocked = mapOf(0 to peer))
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        val row = h.session.state().blocked.single()
        assertContentEquals(peer, row.peer)
        // The device could not save it: the row stays, and the person is told.
        assertTrue(h.session.submit(V1DirectAction.Unblock(row)))
        val unblock = assertIs<CompanionDirectCommand.Unblock>(h.last.second)
        assertContentEquals(peer, unblock.peer)
        h.answer(plainOf(CompanionDirectOperation.UNBLOCK, CompanionDirectStatus.UNAVAILABLE))
        assertEquals("Your device didn't unblock it. Try again.", h.session.state().notice)
        assertEquals(1, h.session.state().blocked.size)
        // Saved: the blocked list is read again, and the row is gone.
        assertTrue(h.session.submit(V1DirectAction.Unblock(row)))
        assertIs<CompanionDirectCommand.Unblock>(h.last.second)
        h.answer(plainOf(CompanionDirectOperation.UNBLOCK))
        h.drainReads()
        assertTrue(h.session.state().blocked.isEmpty())
        // D-296 (bench 2026-12-15): a newly discovered device, not a contact: no Start a chat, no stale "Chat started".
        // (#457 review: only that device's start-again state is cleared; see aTapTakesOver… for another's.)
        assertTrue(h.store.contacts.all().none { it.sameKey(peer) })
        assertContentEquals(peer, h.removed.single())
        assertNull(h.session.state().people.again)
    }

    @Test
    fun aContactsChatStartsAgainWithNoSearchWithoutAskingAndOnlyForThatContact() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        val contact = h.store.contacts.all().single()
        assertTrue(h.session.submit(V1DirectAction.StartAgain(contact, "Ana")))
        // D-296: straight to the contact's device by its key: no search, so it works while either is hidden.
        assertEquals(CompanionDirectCommand.Again(peer), h.last.second)
        assertIs<V1StartAgain.Asking>(h.session.state().people.again)
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.Search })
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        assertIs<V1StartAgain.Asking>(h.session.state().people.again)
        // The device's start for it (no name: this phone has it): begun at once, as a people-nearby start.
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.ReadStart, h.last.second)
        h.answer(startAsker())
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.START, 482913, peopleNearby = true), h.last.second)
        assertIs<V1StartAgain.Connecting>(h.session.state().people.again)
        h.answer(plainOf(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Review, h.last.second)
        h.answer(reviewed(peer, scope))
        // Accepted without asking: the reviewed key is the contact's.
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Accept(binding), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.ACCEPT))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Finish(binding), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.FINISH))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.CONNECTED, binding), h.store.model.invite)
        assertIs<V1StartAgain.Started>(h.session.state().people.again)
    }

    @Test
    fun aStartThatReachesAnotherKeyIsDeclined() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.StartAgain(h.store.contacts.all().single(), "Ana")))
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        h.pollFor<CompanionDirectCommand.ReadStart>(); h.answer(startAsker())
        assertTrue(h.session.poll()); h.answer(plainOf(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll()); h.answer(reviewed(other, scope))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Decline, h.last.second)
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.NOT_CONNECTED), h.store.model.invite)
        assertIs<V1StartAgain.NotReached>(h.session.state().people.again)
    }

    @Test
    fun aContactTheDeviceCantStartAgainWithOrThatDoesNotAnswerIsNotReached() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        val contact = h.store.contacts.all().single()
        // STALE: the device holds no contact secret with it (or it is not a contact there any more).
        assertTrue(h.session.submit(V1DirectAction.StartAgain(contact, "Ana")))
        h.answer(plainOf(CompanionDirectOperation.AGAIN, CompanionDirectStatus.STALE))
        assertEquals(V1StartAgain.NotReached("Ana"), h.session.state().people.again)
        assertTrue(h.session.submit(V1DirectAction.DismissStartAgain))
        assertNull(h.session.state().people.again)
        // UNAVAILABLE: a contact the devices haven't exchanged what starting again needs with yet: its own message.
        assertTrue(h.session.submit(V1DirectAction.StartAgain(contact, "Ana")))
        h.answer(plainOf(CompanionDirectOperation.AGAIN, CompanionDirectStatus.UNAVAILABLE))
        val needs = h.session.state().people.again
        assertEquals(V1StartAgain.NeedsChat("Ana"), needs)
        assertTrue(V1ChatOptionsText.againText(needs!!).contains("chat with Ana once more"))
        assertTrue(h.session.submit(V1DirectAction.DismissStartAgain))
        assertNull(h.session.state().people.again)
        // Out, but no answer within the request's time: not reached (never more than that).
        assertTrue(h.session.submit(V1DirectAction.StartAgain(contact, "Ana")))
        h.answer(plainOf(CompanionDirectOperation.AGAIN))
        h.pollFor<CompanionDirectCommand.ReadOutgoing>()
        h.answer(outgoing(3))
        assertEquals(V1StartAgain.NotReached("Ana"), h.session.state().people.again)
        // A start the device says is this phone's own, while this phone asked nobody: never run by itself.
        assertTrue(h.session.submit(V1DirectAction.DismissStartAgain))
        h.store.startReads = true
        h.pollFor<CompanionDirectCommand.ReadStart>()
        h.answer(startAsker())
        repeat(3) { if (h.session.poll()) h.answerQuietly(h.last.second) }
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.Begin })
    }

    @Test
    fun theOtherSidesStartAgainRunsWithoutACardAndAFirstTimeStartWaits() {
        val h = Harness()
        h.store.startReads = true
        h.session.connected(); h.drainReads()
        assertEquals(DIRECT_IDLE_POLL_MILLIS, h.session.pollDelayMillis())
        // A first-time start the person did not accept on a request card (I-415) is not begun. The device's
        // waiting requests are read in turn with its start.
        h.pollFor<CompanionDirectCommand.ReadStart>()
        h.answer(start(CompanionDirectRole.JOIN, again = false))
        assertFalse(h.session.waiting)
        assertEquals(V1DirectInvite.None, h.store.model.invite)
        // A start again: begun, reviewed and accepted with no card.
        h.pollFor<CompanionDirectCommand.ReadStart>()
        h.answer(start(CompanionDirectRole.JOIN, again = true))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.JOIN, 482913, peopleNearby = true), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll()); h.answer(reviewed(peer, scope))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Accept(binding), h.last.second)
    }

    /** Asks what goes before the group reads, as the runtime does while the lane is free; the questions, in order. */
    private fun Harness.first(groupsWaiting: Boolean, answer: (CompanionDirectCommand) -> Unit): List<CompanionDirectCommand> {
        val from = sent.size
        while (session.goesFirst(groupsWaiting)) {
            check(sent.size - from < 200) { "never ends: ${sent.takeLast(5)}" }
            if (session.pollFirst(groupsWaiting)) answer(last.second)
        }
        return sent.drop(from).map { it.second }
    }

    @Test
    fun afterAReconnectTheChatRestartGoesFirstThenTheChatsThenTheirTexts() {
        // I-511 (2026-12-25 bench): the app read the groups and the rest first, and began its half 25 s late.
        val h = Harness()
        h.store.startReads = true
        h.session.connected()
        val asked = h.first(groupsWaiting = true) { c -> when (c) {
            is CompanionDirectCommand.Read -> h.answer(if (c.slot == 0) read(0, CompanionDirectState.READY, 3uL, scope)
                else BleDirectSessionTest.readEmpty(c.slot))
            is CompanionDirectCommand.ReadBlocked -> h.answer(BleDirectSessionTest.blocked(c.slot, null))
            else -> h.answerQuietly(c)
        } }
        assertEquals(CompanionDirectCommand.ReadStart, asked[1], "as soon as the device answered at all")
        val lastRead = asked.indexOfLast { it is CompanionDirectCommand.Read }
        val texts = asked.indexOfFirst { it is CompanionDirectCommand.PollReceived }
        val blocked = asked.indexOfFirst { it is CompanionDirectCommand.ReadBlocked }
        assertTrue(lastRead in 0 until texts && texts < blocked, "$asked")
        assertTrue(h.store.blockedKnown)
        // Then the groups; the device's start is asked for again every three seconds, one question at a time.
        assertFalse(h.session.goesFirst(true))
        h.now += DIRECT_START_CHECK_MILLIS
        assertEquals(listOf<CompanionDirectCommand>(CompanionDirectCommand.ReadStart), h.first(false) { h.answerQuietly(it) })
        // The restart the other side began meanwhile runs step by step, before the groups.
        h.now += DIRECT_START_CHECK_MILLIS
        assertEquals(listOf(CompanionDirectCommand.ReadStart,
            CompanionDirectCommand.Begin(CompanionDirectRole.JOIN, 482913, peopleNearby = true),
        ), h.first(false) { c -> when (c) {
            CompanionDirectCommand.ReadStart -> h.answer(start(CompanionDirectRole.JOIN, again = true))
            is CompanionDirectCommand.Begin -> h.answer(plainOf(CompanionDirectOperation.BEGIN))
            else -> h.answerQuietly(c)
        } })
        assertFalse(h.session.goesFirst(false), "the groups get the lane between two steps")
        h.now += DIRECT_POLL_FAST_MILLIS
        assertEquals(listOf(CompanionDirectCommand.Review, CompanionDirectCommand.Accept(binding)), h.first(false) { c ->
            if (c == CompanionDirectCommand.Review) h.answer(reviewed(peer, scope)) else h.answer(plainOf(CompanionDirectOperation.ACCEPT))
        }.take(2))
    }

    @Test
    fun theEarlyStartCheckEndsAfterAMinuteOrWhenTheDeviceHasNone() {
        fun connected() = Harness().also { h ->
            h.store.startReads = true
            h.session.connected()
            h.first(true) { c -> when (c) {
                is CompanionDirectCommand.Read -> h.answer(BleDirectSessionTest.readEmpty(c.slot))
                is CompanionDirectCommand.ReadBlocked -> h.answer(BleDirectSessionTest.blocked(c.slot, null))
                else -> h.answerQuietly(c)
            } }
        }
        val h = connected()
        var checks = 0
        repeat(120) { h.now += 1_000L; checks += h.first(false) { c -> h.answerQuietly(c) }.size }
        assertEquals(19, checks, "every three seconds for the first minute")
        // An older device refuses it, or stays silent: not asked early again.
        for (silent in listOf(false, true)) {
            val old = connected()
            old.now += DIRECT_START_CHECK_MILLIS
            old.first(false) { if (silent) old.session.lost(old.last.first)
                else old.answer(plainOf(CompanionDirectOperation.START, CompanionDirectStatus.REFUSED)) }
            old.now += DIRECT_START_CHECK_MILLIS
            assertFalse(old.session.goesFirst(false))
        }
        // Without the service nothing is asked early.
        val off = Harness()
        off.session.connected(); off.drainReads()
        assertFalse(off.session.goesFirst(false))
    }

    @Test
    fun theFirstChatReadsHoldTheGroupsForTenSecondsAtMost() {
        val h = Harness()
        h.session.connected()
        assertTrue(h.session.goesFirst(true))
        assertFalse(h.session.goesFirst(false), "only the connection's first group read waits for them")
        h.now += DIRECT_OPENING_MILLIS
        assertFalse(h.session.goesFirst(true))
    }

    @Test
    fun startReadsAreOffUnlessTheServiceTurnsThemOn() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        assertNull(h.session.pollDelayMillis())
        assertFalse(h.session.poll())
        assertTrue(h.sent.none { it.second == CompanionDirectCommand.ReadStart })
    }

    /** D-346: the phone's memory of whom it shares with, kept in memory for the test. */
    private class SharingInMemory : V1RememberedSharingStorage {
        var lines: Set<String> = emptySet()
        override fun load() = lines
        override fun save(lines: Set<String>): Boolean { this.lines = lines; return true }
    }

    @Test
    fun removeAndBlockFromContactsForgetTheRememberedSharing() {
        V1RememberedSharing.reset()
        try {
            V1RememberedSharing.attach(SharingInMemory())
            val h = Harness()
            h.session.connected(); h.drainReads()
            h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
            V1RememberedSharing.remember(peer)
            assertTrue(h.session.submit(V1DirectAction.RemoveContact(peer)))
            // Refused: nothing changes.
            h.answer(plainOf(CompanionDirectOperation.FORGET, CompanionDirectStatus.REFUSED))
            assertTrue(V1RememberedSharing.shares(peer))
            assertTrue(h.session.submit(V1DirectAction.RemoveContact(peer)))
            h.answer(plainOf(CompanionDirectOperation.FORGET))
            assertFalse(V1RememberedSharing.shares(peer))

            h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
            V1RememberedSharing.remember(peer)
            assertTrue(h.session.submit(V1DirectAction.BlockContact(h.store.contacts.all().single())))
            h.answer(plainOf(CompanionDirectOperation.BLOCK_KEY))
            assertFalse(V1RememberedSharing.shares(peer))
        } finally {
            V1RememberedSharing.reset()
        }
    }

    @Test
    fun removeAsksTheDeviceFirst() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.RemoveContact(peer)))
        val forget = assertIs<CompanionDirectCommand.Forget>(h.last.second)
        assertContentEquals(peer, forget.peer)
        // Refused while a chat is on the device: the phone keeps the contact.
        h.answer(plainOf(CompanionDirectOperation.FORGET, CompanionDirectStatus.REFUSED))
        assertEquals(1, h.store.contacts.all().size)
        assertEquals("End the chat with this device first.", h.session.state().notice)
        assertTrue(h.removed.isEmpty())
        assertTrue(h.session.submit(V1DirectAction.RemoveContact(peer)))
        h.answer(plainOf(CompanionDirectOperation.FORGET))
        assertTrue(h.store.contacts.all().isEmpty())
        assertContentEquals(peer, h.removed.single())
    }

    @Test
    fun contactsOnlyIsReadAndSetOnTheDevice() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        assertNull(h.session.state().contactsOnly)
        assertTrue(h.session.submit(V1DirectAction.ReadContactsOnly))
        assertEquals(CompanionDirectCommand.ContactsOnly(CompanionContactsOnlyAction.READ), h.last.second)
        h.answer(contactsOnly(false))
        assertEquals(false, h.session.state().contactsOnly)
        assertTrue(h.session.submit(V1DirectAction.SetContactsOnly(true)))
        assertEquals(CompanionDirectCommand.ContactsOnly(CompanionContactsOnlyAction.ON), h.last.second)
        h.answer(contactsOnly(true))
        assertEquals(true, h.session.state().contactsOnly)
        assertTrue(h.session.submit(V1DirectAction.SetContactsOnly(false)))
        h.answer(plainOf(CompanionDirectOperation.CONTACTS_ONLY, CompanionDirectStatus.UNAVAILABLE))
        assertEquals(true, h.session.state().contactsOnly)
        assertEquals("Your device didn't save that. Try again.", h.session.state().notice)
    }

    /** I-558: the switch was turned away while another tapped action was out; now it waits, shows so, and says a failure. */
    @Test
    fun contactsOnlyWaitsForAnotherActionAndSaysWhenItFailed() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        assertTrue(h.session.submit(V1DirectAction.ReadContactsOnly)); h.answer(contactsOnly(false))
        assertTrue(h.session.submit(V1DirectAction.RemoveContact(peer)))
        assertTrue(h.session.submit(V1DirectAction.SetContactsOnly(true)))
        assertEquals(true, h.session.state().contactsOnlySaving)
        assertEquals(false, h.session.state().contactsOnly)
        h.answer(plainOf(CompanionDirectOperation.FORGET))
        assertTrue(h.session.waiting); assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.ContactsOnly(CompanionContactsOnlyAction.ON), h.last.second)
        h.answer(contactsOnly(true))
        assertEquals(true, h.session.state().contactsOnly)
        assertNull(h.session.state().contactsOnlySaving); assertFalse(h.session.state().contactsOnlyFailed)
        // The shared lane is held; then the device does not answer.
        assertTrue(h.session.submit(V1DirectAction.SetContactsOnly(false), laneFree = false))
        assertTrue(h.session.poll())
        h.session.lost(h.last.first)
        assertEquals(true, h.session.state().contactsOnly)
        assertNull(h.session.state().contactsOnlySaving); assertTrue(h.session.state().contactsOnlyFailed)
    }

    @Test
    fun blockOffersHidingAndContactsOnlyOnce() {
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        assertTrue(h.session.submit(V1DirectAction.Block(binding)))
        h.answer(plainOf(CompanionDirectOperation.BLOCK))
        assertTrue(h.session.state().afterBlock)
        assertTrue(h.session.submit(V1DirectAction.DismissAfterBlock))
        assertFalse(h.session.state().afterBlock)
    }

    @Test
    fun aBlockedSidesChatStaysOrdinaryWithItsComposer() {
        // D-296: Block on the other side changes nothing here: the chat stays as it was, the box stays usable,
        // and a text that goes unanswered says only that it did not get through.
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        assertTrue(h.session.state().chats.single().conversation.composerEnabled)
        assertTrue(h.session.submit(V1DirectAction.Refresh))
        h.drainReads(mapOf(0 to read(0, CompanionDirectState.ACCEPTED, 0uL, scope)))
        val chat = h.session.state().chats.single()
        assertEquals(CompanionDirectState.ACCEPTED, chat.conversation.state)
        assertTrue(CompanionDirectState.entries.none { it.name == "CLOSED" })
        assertTrue(listOf(CompanionDirectState.READY, CompanionDirectState.ACCEPTED, CompanionDirectState.ENDING)
            .none { V1DirectChatRules.stateText(it).contains("block", ignoreCase = true) })
    }

    @Test
    fun messagesContinueWhenTheSameDevicesChatComesBackUnderNewKeys() {
        var now = 1_000L
        val model = V1DirectConversations({ now }, firstMessageId = 1u)
        model.onResult(conversation(0, CompanionDirectState.READY, 3uL, peer, scope))
        model.onResult(received(0, 3uL, 1u, "Hello"))
        assertEquals(1, model.messages(binding).size)
        // The device dropped the chat by itself (started again), then lists the same device under new keys.
        model.onResult(conversation(0, CompanionDirectState.EMPTY, 0uL, null, null))
        now += 2_000L
        val renewed = CompanionDirectBinding(peer, scope2)
        model.onResult(conversation(1, CompanionDirectState.ACCEPTED, 0uL, peer, scope2))
        assertEquals(listOf("Hello"), model.messages(renewed).map { it.text })
        // Another device's chat never takes them.
        val model2 = V1DirectConversations({ now }, firstMessageId = 1u)
        model2.onResult(conversation(0, CompanionDirectState.READY, 3uL, peer, scope))
        model2.onResult(received(0, 3uL, 1u, "Hello"))
        model2.onResult(conversation(0, CompanionDirectState.EMPTY, 0uL, null, null))
        model2.onResult(conversation(1, CompanionDirectState.ACCEPTED, 0uL, other, scope2))
        assertTrue(model2.messages(CompanionDirectBinding(other, scope2)).isEmpty())
        // Too late: the messages are gone.
        now += DIRECT_CARRY_MILLIS + 1L
        model2.onResult(conversation(2, CompanionDirectState.ACCEPTED, 0uL, peer, scope2))
        assertTrue(model2.messages(CompanionDirectBinding(peer, scope2)).isEmpty())
    }

    @Test
    fun aChatTheDeviceStartsAgainStaysOpenSayingSo() {
        // I-419 (2026-12-17 bench): during the D-306 restart the S24 dropped from the chat to the Messages list, because
        // the device no longer listed the old chat and did not list the new one yet. The open chat stays meanwhile.
        val h = Harness()
        val model = h.store.model
        model.onResult(conversation(0, CompanionDirectState.READY, 3uL, peer, scope))
        model.onResult(received(0, 3uL, 1u, "Hello"))
        val key = checkNotNull(h.store.state().chats.single()).key.key
        model.onResult(conversation(0, CompanionDirectState.EMPTY, 0uL, null, null))
        val during = h.store.state()
        assertTrue(during.chats.isEmpty())
        val open = checkNotNull(during.openChat(key))
        assertTrue(open.restarting)
        assertFalse(open.conversation.composerEnabled)
        assertEquals(listOf("Hello"), open.messages.map { it.text })
        assertEquals(V1DirectChatRules.RESTARTING, V1DirectChatRules.statusText(open, during.invite, h.now))
        assertEquals(V1DirectChatRules.RESTARTING, V1DirectChatRules.stateText(open, during.invite))
        // The new chat is listed: it is the one shown, with the messages, and nothing is restarting any more.
        model.onResult(conversation(1, CompanionDirectState.ACCEPTED, 0uL, peer, scope2))
        val after = h.store.state()
        assertTrue(after.restarting.isEmpty())
        val renewed = checkNotNull(after.openChat(key))
        assertFalse(renewed.restarting)
        assertEquals(CompanionDirectBinding(peer, scope2), renewed.binding)
        assertEquals(listOf("Hello"), renewed.messages.map { it.text })
        // A chat this phone ended is not kept open.
        val ended = Harness()
        ended.store.model.onResult(conversation(0, CompanionDirectState.READY, 3uL, peer, scope))
        ended.store.model.end(binding)
        ended.store.model.onResult(conversation(0, CompanionDirectState.EMPTY, 0uL, null, null))
        assertNull(ended.store.state().openChat(key))
    }

    @Test
    fun aChatThisPhoneEndedStartsNewWhenItComesBack() {
        val model = V1DirectConversations({ 1_000L }, firstMessageId = 1u)
        model.onResult(conversation(0, CompanionDirectState.READY, 3uL, peer, scope))
        model.onResult(received(0, 3uL, 1u, "Hello"))
        assertEquals(CompanionDirectCommand.End(binding), model.end(binding))
        model.onResult(conversation(0, CompanionDirectState.EMPTY, 0uL, null, null))
        model.onResult(conversation(0, CompanionDirectState.ACCEPTED, 0uL, peer, scope2))
        assertTrue(model.messages(CompanionDirectBinding(peer, scope2)).isEmpty())
        assertTrue(model.messages(binding).isEmpty())
    }

    // Board results (firmware OTDC v1 layout).
    private fun reviewed(key: ByteArray, s: ByteArray) =
        header(8 + 64, CompanionDirectOperation.REVIEW).also { key.copyInto(it, 8); s.copyInto(it, 40) }
    private fun read(slot: Int, state: CompanionDirectState, generation: ULong, s: ByteArray) =
        header(8 + 12 + 64, CompanionDirectOperation.READ).also {
            it[8] = slot.toByte(); it[9] = state.wire.toByte()
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong())
            peer.copyInto(it, 20); s.copyInto(it, 52)
        }
    private fun conversation(slot: Int, state: CompanionDirectState, generation: ULong, key: ByteArray?, s: ByteArray?) =
        checkNotNull(CompanionDirectConfigurationCodec.decodeResult(
            header(8 + 12 + 64, CompanionDirectOperation.READ).also {
                it[8] = slot.toByte(); it[9] = state.wire.toByte()
                ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong())
                key?.copyInto(it, 20); s?.copyInto(it, 52)
            }))
    private fun received(slot: Int, generation: ULong, id: UInt, body: String) = checkNotNull(
        CompanionDirectConfigurationCodec.decodeResult(body.encodeToByteArray().let { bytes ->
            header(28 + bytes.size, CompanionDirectOperation.RECEIVED).also {
                it[8] = slot.toByte()
                ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong()).putInt(20, id.toInt())
                    .putInt(24, 0x1000 + id.toInt())
                bytes.copyInto(it, 28)
            }
        }))
    private fun start(role: CompanionDirectRole, again: Boolean) = header(8 + 32, CompanionDirectOperation.START).also {
        it[8] = role.wire.toByte(); it[9] = 3; it[10] = if (again) 1 else 0
        ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putInt(12, 482913).putInt(16, 60_000)
        "Ana".encodeToByteArray().copyInto(it, 20)
    }
    // D-296: the start the asking side's device gives: again, no name.
    private fun startAsker() = header(8 + 32, CompanionDirectOperation.START).also {
        it[8] = CompanionDirectRole.START.wire.toByte(); it[9] = 0; it[10] = 1
        ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putInt(12, 482913).putInt(16, 60_000)
    }
    private fun delivery(c: CompanionDirectCommand.PollDelivery, phase: CompanionDirectDelivery) =
        header(24, CompanionDirectOperation.DELIVERY).also {
            it[8] = c.slot.toByte(); it[9] = phase.wire.toByte()
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, c.generation.toLong()).putInt(20, c.messageId.toInt())
        }
    private fun outgoing(state: Int) = header(12, CompanionDirectOperation.OUTGOING).also { it[8] = state.toByte() }
    private fun contactsOnly(on: Boolean) = header(12, CompanionDirectOperation.CONTACTS_ONLY).also { it[8] = if (on) 1 else 0 }

    companion object {
        fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also { "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte() }
        fun plainOf(op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) = header(8, op, status)
        fun operationOf(c: CompanionDirectCommand): CompanionDirectOperation = when (c) {
            is CompanionDirectCommand.Search -> CompanionDirectOperation.SEARCH
            is CompanionDirectCommand.ReadHeard -> CompanionDirectOperation.HEARD
            is CompanionDirectCommand.Ask -> CompanionDirectOperation.ASK
            is CompanionDirectCommand.Again -> CompanionDirectOperation.AGAIN
            CompanionDirectCommand.ReadOutgoing -> CompanionDirectOperation.OUTGOING
            CompanionDirectCommand.ReadStart -> CompanionDirectOperation.START
            else -> error("unexpected $c")
        }
    }
}
