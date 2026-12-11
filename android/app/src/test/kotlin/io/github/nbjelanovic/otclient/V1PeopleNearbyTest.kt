package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionOutgoingState
import io.github.nbjelanovic.otprotocol.CompanionSearchAction
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailPersonMark
import io.github.nbjelanovic.otprotocol.MeshTrailReplyToken
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-271 checkpoint 2, slice 4: Add a person on the phone, over the protected board connection (OTDC 19-22). */
class V1PeopleNearbyTest {
    private class Harness {
        var now = 1_000L
        var elapsed = 50_000L
        val store = V1DirectChatStore { now }.also { s -> s.elapsedMillis = { elapsed } }
        val sent = mutableListOf<Pair<UInt, CompanionDirectCommand>>()
        private var next = 1u
        val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            sent += id to checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); true
        }, {})
        val last get() = sent.last()
        fun answer(payload: ByteArray) = assertTrue(session.receive(last.first, payload))
        fun connect(conversations: Map<Int, ByteArray> = emptyMap()) {
            session.connected()
            while (session.waiting) {
                assertTrue(session.poll())
                when (val c = last.second) {
                    is CompanionDirectCommand.Read -> answer(conversations[c.slot] ?: BleDirectSessionTest.readEmpty(c.slot))
                    is CompanionDirectCommand.ReadBlocked -> answer(BleDirectSessionTest.blocked(c.slot, null))
                    else -> error("unexpected $c")
                }
            }
        }
        /** Answers reads of the heard list from [people] until the list is read through. */
        fun readList(people: List<ByteArray>) {
            assertTrue(session.poll())
            while (true) {
                val c = assertIs<CompanionDirectCommand.ReadHeard>(last.second)
                answer(people.getOrNull(c.index) ?: plain(CompanionDirectOperation.HEARD, CompanionDirectStatus.BUSY))
                if (c.index >= people.size) break
                assertTrue(session.waiting)
                assertTrue(session.poll())
            }
        }
        val people get() = session.state().people
    }

    private fun key(seed: Int) = ByteArray(32) { (seed * 7 + it).toByte() }

    @Test
    fun openingSearchesListsWithMarksAndClosingStops() {
        val h = Harness()
        h.connect()
        h.store.contacts.remember(key(1), "Ana", MeshTrailContactSource.QR)
        h.store.contacts.verify(key(1))
        h.store.contacts.remember(key(2), "Marko", MeshTrailContactSource.NEARBY)
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
        assertEquals(CompanionDirectCommand.Search(CompanionSearchAction.START), h.last.second)
        h.answer(plain(CompanionDirectOperation.SEARCH))
        assertTrue(h.people.open && h.people.searching)
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
        h.readList(listOf(heard(0, key(1), "Ana", 1), heard(1, key(2), "Marko", 2), heard(2, key(3), "\u0410na", 3),
            heard(3, key(4), "Lea", 4)))
        val list = h.people.people
        assertEquals(listOf("Ana", "Marko", "\u0410na", "Lea"), list.map { it.heard.name })
        assertEquals(MeshTrailPersonMark.Verified("Ana"), list[0].mark)
        assertEquals(MeshTrailPersonMark.Known("Marko"), list[1].mark)
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), list[2].mark)
        assertEquals(MeshTrailPersonMark.Unknown, list[3].mark)
        // The next poll reads from the top again; a shorter list drops the rest.
        h.readList(listOf(heard(0, key(1), "Ana", 1)))
        assertEquals(1, h.people.people.size)
        // After the search window (and the late-reply margin) nothing more is read, and polling slows down.
        h.elapsed += PEOPLE_SEARCH_MILLIS + 3_001
        assertFalse(h.people.searching)
        assertFalse(h.session.poll())
        assertNull(h.session.pollDelayMillis())
        // Search again starts a new search with an empty list.
        assertTrue(h.session.submit(V1DirectAction.SearchPeople))
        assertEquals(CompanionDirectCommand.Search(CompanionSearchAction.START), h.last.second)
        h.answer(plain(CompanionDirectOperation.SEARCH))
        assertTrue(h.people.people.isEmpty() && h.people.searching)
        // Closing while searching stops the device's search and forgets the list.
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(false)))
        assertEquals(CompanionDirectCommand.Search(CompanionSearchAction.STOP), h.last.second)
        h.answer(plain(CompanionDirectOperation.SEARCH))
        assertFalse(h.people.open)
        assertTrue(h.people.people.isEmpty())
        val count = h.sent.size
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(false)))  // already closed: nothing sent
        assertEquals(count, h.sent.size)
    }

    @Test
    fun theDeviceLimitAndAnUnavailableDeviceAreShownNotRetried() {
        val h = Harness()
        h.connect()
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
        h.answer(plain(CompanionDirectOperation.SEARCH, CompanionDirectStatus.BUSY))
        assertFalse(h.people.searching)
        assertEquals("Your device has looked for people many times. Try again in a few minutes.", h.people.notice)
        assertFalse(h.session.poll())
        // Not connected, or a device without chats: nothing is sent.
        val off = Harness()
        assertFalse(off.session.submit(V1DirectAction.WatchPeople(true)))
        assertTrue(off.sent.isEmpty())
    }

    @Test
    fun askingTheTappedPersonWaitsThenShowsTheAnswer() {
        for (final in listOf(CompanionOutgoingState.ANSWERED, CompanionOutgoingState.NO_ANSWER)) {
            val h = Harness()
            h.connect()
            assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
            h.answer(plain(CompanionDirectOperation.SEARCH))
            val bytes = heard(0, key(5), "Lea", 9)
            h.readList(listOf(bytes))
            val person = h.people.people.single().heard
            // Only a person on the current list can be asked.
            val stranger = assertNotNull(CompanionDirectConfigurationCodec.decodeResult(heard(0, key(6), "Lea", 10)))
            assertFalse(h.session.submit(V1DirectAction.AskPerson(stranger as CompanionDirectResult.Heard)))
            assertTrue(h.session.submit(V1DirectAction.AskPerson(person)))
            val ask = assertIs<CompanionDirectCommand.Ask>(h.last.second)
            assertContentEquals(person.token, ask.token)
            assertContentEquals(person.salt, ask.salt)
            assertContentEquals(person.probe, ask.probe)
            assertEquals(V1PersonAsk.Sending("Lea"), h.people.ask)
            h.answer(plain(CompanionDirectOperation.ASK))
            assertEquals(V1PersonAsk.Waiting("Lea"), h.people.ask)
            // A second ask waits for the first.
            assertFalse(h.session.submit(V1DirectAction.AskPerson(person)))
            assertEquals("You already asked someone. Wait for their answer.", h.people.notice)
            // Closing the screen keeps the request; the phone keeps reading it.
            h.elapsed += PEOPLE_SEARCH_MILLIS + 5_000
            assertTrue(h.session.submit(V1DirectAction.WatchPeople(false)))
            assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
            assertTrue(h.session.poll())
            assertEquals(CompanionDirectCommand.ReadOutgoing, h.last.second)
            h.answer(outgoing(CompanionOutgoingState.WAITING))
            assertEquals(V1PersonAsk.Waiting("Lea"), h.people.ask)
            assertTrue(h.session.poll())
            h.answer(outgoing(final))
            assertEquals(if (final == CompanionOutgoingState.ANSWERED) V1PersonAsk.Answered("Lea") else V1PersonAsk.NoAnswer("Lea"),
                h.people.ask)
            assertFalse(h.session.poll())
            assertTrue(h.session.submit(V1DirectAction.DismissAsk))
            assertNull(h.people.ask)
        }
    }

    @Test
    fun refusedAsksSayWhyAndAReconnectEndsTheWait() {
        val reasons = mapOf(
            CompanionDirectStatus.STALE to "Lea isn't in the list any more. Search again.",
            CompanionDirectStatus.REFUSED to "Set the name people nearby see first, in Settings.",
            CompanionDirectStatus.BUSY to "Your device isn't ready yet. Try again in a moment.",
        )
        for ((status, notice) in reasons) {
            val h = Harness()
            h.connect()
            assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
            h.answer(plain(CompanionDirectOperation.SEARCH))
            h.readList(listOf(heard(0, key(5), "Lea", 9)))
            assertTrue(h.session.submit(V1DirectAction.AskPerson(h.people.people.single().heard)))
            h.answer(plain(CompanionDirectOperation.ASK, status))
            assertNull(h.people.ask)
            assertEquals(notice, h.people.notice)
        }
        // Waiting, then a new connection: the device forgot this phone's request (phone_gone).
        val h = Harness()
        h.connect()
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
        h.answer(plain(CompanionDirectOperation.SEARCH))
        h.readList(listOf(heard(0, key(5), "Lea", 9)))
        assertTrue(h.session.submit(V1DirectAction.AskPerson(h.people.people.single().heard)))
        h.answer(plain(CompanionDirectOperation.ASK))
        h.connect()
        assertEquals(V1PersonAsk.NoAnswer("Lea"), h.people.ask)
        assertTrue(h.people.people.isEmpty())
        // A device that holds no request answers BUSY: no answer.
        val g = Harness()
        g.connect()
        assertTrue(g.session.submit(V1DirectAction.WatchPeople(true)))
        g.answer(plain(CompanionDirectOperation.SEARCH))
        g.readList(listOf(heard(0, key(5), "Lea", 9)))
        assertTrue(g.session.submit(V1DirectAction.AskPerson(g.people.people.single().heard)))
        g.answer(plain(CompanionDirectOperation.ASK))
        g.elapsed += PEOPLE_SEARCH_MILLIS + 5_000
        assertTrue(g.session.poll())
        g.answer(plain(CompanionDirectOperation.OUTGOING, CompanionDirectStatus.BUSY))
        assertEquals(V1PersonAsk.NoAnswer("Lea"), g.people.ask)
    }

    @Test
    fun chatsAreRememberedAsContactsAndKeptAfterTheyEnd() {
        val h = Harness()
        val peer = key(8)
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        h.connect(mapOf(2 to readResult(2, CompanionDirectState.READY, 7uL, peer, scope)))
        val contact = assertNotNull(h.store.contacts.find(peer))
        assertEquals(MeshTrailContactSource.CODE, contact.source)
        assertFalse(contact.verified)
        // The chat ends on the device; the contact stays.
        h.connect()
        assertNotNull(h.store.contacts.find(peer))
        assertEquals(1, h.store.contacts.all().size)
        // A later list marks the board Known.
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
        h.answer(plain(CompanionDirectOperation.SEARCH))
        h.readList(listOf(heard(0, peer, "Bo", 1)))
        assertEquals(MeshTrailPersonMark.Known(""), h.people.people.single().mark)
        assertTrue(CompanionDirectBinding(peer, scope).peer.contentEquals(peer))
    }

    @Test
    fun contactMemoryKeepsItsOrderLimitAndFile() {
        var now = 10L
        val memory = V1ContactMemory { now }
        val file = object : V1ContactStorage {
            var stored: ByteArray? = null
            override fun read() = stored?.let(V1ContactCodec::decode)
            override fun write(contacts: List<MeshTrailContact>): Boolean { stored = V1ContactCodec.encode(contacts); return true }
        }
        memory.attach(file)
        assertFalse(memory.remember(ByteArray(32), "Zero", MeshTrailContactSource.CODE))
        assertFalse(memory.remember(ByteArray(31) { 1 }, "Short", MeshTrailContactSource.CODE))
        assertTrue(memory.remember(key(1), "", MeshTrailContactSource.CODE))
        now = 20
        assertTrue(memory.remember(key(1), "Ana", MeshTrailContactSource.NEARBY))  // a name later
        assertFalse(memory.remember(key(1), "", MeshTrailContactSource.NEARBY))     // an empty name keeps it
        val ana = assertNotNull(memory.find(key(1)))
        assertEquals("Ana", ana.name)
        assertEquals(10L, ana.firstSeenMillis)
        assertEquals(MeshTrailContactSource.CODE, ana.source)
        assertTrue(memory.verify(key(1)) && !memory.verify(key(1)) && !memory.verify(key(2)))
        // Back from the file, exactly.
        val again = V1ContactMemory { now }
        again.attach(file)
        assertEquals(memory.all(), again.all())
        // A damaged file reads as nothing.
        assertNull(V1ContactCodec.decode("MTC1\nzz\t1\t0\tCODE\t\n".toByteArray()))
        assertNull(V1ContactCodec.decode("MTC9\n".toByteArray()))
        assertEquals(emptyList(), V1ContactCodec.decode("MTC1\n".toByteArray()))
        // The oldest gives way past the limit.
        repeat(V1ContactMemory.MAX_CONTACTS + 5) { memory.remember(ByteArray(32) { b -> (b + it * 3 + 100).toByte() }.also { k -> k[0] = 1; k[1] = (it shr 8).toByte(); k[2] = it.toByte() }, "P$it", MeshTrailContactSource.CODE) }
        assertEquals(V1ContactMemory.MAX_CONTACTS, memory.all().size)
        assertNull(memory.find(key(1)))
    }

    // Board results (firmware OTDC v1 layout).
    private fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        ByteArray(size).also { "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte() }

    private fun outgoing(state: CompanionOutgoingState) = header(12, CompanionDirectOperation.OUTGOING).also { it[8] = state.wire.toByte() }

    private fun heard(index: Int, key: ByteArray, name: String, saltByte: Int): ByteArray {
        val probe = byteArrayOf(9, 8, 7, 6)
        val salt = ByteArray(8) { (saltByte + it).toByte() }
        val token = checkNotNull(MeshTrailReplyToken.of(key, probe, salt))
        val nameBytes = name.encodeToByteArray()
        return header(56, CompanionDirectOperation.HEARD).also {
            it[8] = index.toByte(); it[10] = nameBytes.size.toByte()
            probe.copyInto(it, 12); salt.copyInto(it, 16); token.copyInto(it, 24); nameBytes.copyInto(it, 36)
        }
    }

    private fun readResult(slot: Int, state: CompanionDirectState, generation: ULong, peer: ByteArray, scope: ByteArray) =
        header(8 + 12 + 64, CompanionDirectOperation.READ).also {
            it[8] = slot.toByte(); it[9] = state.wire.toByte()
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong())
            peer.copyInto(it, 20); scope.copyInto(it, 52)
        }

    companion object {
        fun plain(op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(8).also { "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte() }
    }
}
