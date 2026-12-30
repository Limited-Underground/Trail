package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionOutgoingState
import io.github.nbjelanovic.otprotocol.CompanionSearchAction
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailPeopleNearby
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
        assertEquals(MeshTrailPersonMark.Known("Ana"), list[0].mark)  // no Verified (D-289)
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

    /** The asker's phone, with "Lea" asked and the request on its way; the search is over. */
    private fun askedLea(share: Boolean = false): Harness {
        val h = Harness()
        h.connect()
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
        h.answer(plain(CompanionDirectOperation.SEARCH))
        h.readList(listOf(heard(0, key(5), "Lea", 9)))
        if (share) assertTrue(h.session.submit(V1DirectAction.ShareWhenStarted(true)))
        assertTrue(h.session.submit(V1DirectAction.AskPerson(h.people.people.single().heard)))
        h.answer(plain(CompanionDirectOperation.ASK))
        h.elapsed += PEOPLE_SEARCH_MILLIS + 5_000
        return h
    }

    /** Polls until [T] goes out. The device's request stays "waiting" until the chat's keys are agreed. */
    private inline fun <reified T : CompanionDirectCommand> Harness.until(): T {
        repeat(12) {
            assertTrue(session.poll())
            val c = last.second
            if (c is T) return c
            quiet(c)
        }
        error("no ${T::class.simpleName}")
    }

    private fun Harness.quiet(c: CompanionDirectCommand) = when (c) {
        CompanionDirectCommand.ReadOutgoing -> answer(outgoing(CompanionOutgoingState.WAITING))
        CompanionDirectCommand.ReadStart -> answer(plain(CompanionDirectOperation.START, CompanionDirectStatus.BUSY))
        is CompanionDirectCommand.Read -> answer(BleDirectSessionTest.readEmpty(c.slot))
        else -> error("unexpected $c")
    }

    @Test
    fun theAcceptedRequestOfThisPhoneBecomesAChat() {
        // I-549 (2026-12-26 bench): the other person accepted and their device paired for 5 minutes. This phone read
        // the start its own device gave it and never began it.
        val h = askedLea(share = true)
        h.until<CompanionDirectCommand.ReadStart>()
        h.answer(start("Lea"))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.START, 482913, peopleNearby = true), h.last.second)
        assertEquals(V1PersonAsk.Answered("Lea"), h.people.ask)
        h.answer(plain(CompanionDirectOperation.BEGIN))
        h.until<CompanionDirectCommand.Review>()
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        h.answer(reviewed(key(5), scope))
        assertTrue(h.session.poll())
        val binding = CompanionDirectBinding(key(5), scope)
        assertEquals(CompanionDirectCommand.Accept(binding), h.last.second)
        h.answer(plain(CompanionDirectOperation.ACCEPT))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Finish(binding), h.last.second)
        h.answer(plain(CompanionDirectOperation.FINISH))
        while (h.session.waiting) {
            assertTrue(h.session.poll())
            val c = h.last.second
            if (c is CompanionDirectCommand.Read && c.slot == 0) h.answer(readResult(0, CompanionDirectState.READY, 7uL, key(5), scope))
            else h.quiet(c)
        }
        val chat = h.session.state().chats.single()
        assertEquals(binding, chat.binding)
        assertTrue(chat.shareWhenReady, "the choice made with the request")
        assertNull(h.people.ask)
        assertEquals(MeshTrailContactSource.NEARBY, assertNotNull(h.store.contacts.find(key(5))).source)
        // A copy of the answer left another start on the device: the request is over, so it is not begun again.
        repeat(12) {
            h.elapsed += 3_000
            if (h.session.poll()) when (val c = h.last.second) {
                CompanionDirectCommand.ReadStart -> h.answer(start("Lea"))
                is CompanionDirectCommand.Read -> h.answer(if (c.slot == 0) readResult(0, CompanionDirectState.READY, 7uL, key(5), scope)
                    else BleDirectSessionTest.readEmpty(c.slot))
                is CompanionDirectCommand.PollReceived -> h.answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                is CompanionDirectCommand.PollLocation -> h.answer(plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY))
                else -> error("unexpected $c")
            }
        }
        assertEquals(1, h.sent.count { it.second is CompanionDirectCommand.Begin })
    }

    /** Lea accepts and the devices set the chat up; the last read says it is still being secured. */
    private fun Harness.leaAccepts(scope: ByteArray): CompanionDirectBinding {
        until<CompanionDirectCommand.ReadStart>(); answer(start("Lea"))
        until<CompanionDirectCommand.Begin>(); answer(plain(CompanionDirectOperation.BEGIN))
        until<CompanionDirectCommand.Review>(); answer(reviewed(key(5), scope))
        until<CompanionDirectCommand.Accept>(); answer(plain(CompanionDirectOperation.ACCEPT))
        until<CompanionDirectCommand.Finish>(); answer(plain(CompanionDirectOperation.FINISH))
        while (session.waiting) {
            assertTrue(session.poll())
            val c = last.second
            if (c is CompanionDirectCommand.Read && c.slot == 0) answer(readResult(0, CompanionDirectState.ACCEPTED, 0uL, key(5), scope))
            else quiet(c)
        }
        return CompanionDirectBinding(key(5), scope)
    }

    @Test
    fun theChatTheyAcceptedOpensFromThisPageUnderTheirName() {
        // I-605 (2026-12-29 clean start): the page stayed on the list, and the chat was called by its Device ID.
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        val h = askedLea()
        assertNull(h.people.startedChat)
        val chat = h.leaAccepts(scope)
        assertEquals(chat, h.people.startedChat)
        val entry = h.session.state().chats.single()
        assertEquals("Lea", entry.name)
        assertEquals("Lea", V1ContactNames.chatTitle(entry, h.store.contacts.all(), null))
        assertNull(h.store.contacts.find(key(5)), "a name they only said is not remembered")
        // Left and opened again: it does not open once more.
        assertTrue(h.store.people.isOpen)
        h.store.people.close()
        assertNull(h.people.startedChat)
        // The person had left the page: nothing opens over what they are doing now.
        val away = askedLea()
        away.store.people.close()
        away.leaAccepts(scope)
        assertNull(away.people.startedChat)
    }

    @Test
    fun aNameThatLooksLikeAnotherContactsIsNotUsedForTheChatBeingSetUp() {
        val h = askedLea()
        h.store.contacts.remember(key(9), "Lea", MeshTrailContactSource.QR)
        h.leaAccepts(ByteArray(32) { (it + 0x41).toByte() })
        assertTrue(h.session.state().chats.single().name.startsWith("Chat with "))
    }

    @Test
    fun tappingSomeoneWithAnOpenChatFindsThatChat() {
        val contacts = listOf(MeshTrailContact(key(5), "Lea", 1L, MeshTrailContactSource.NEARBY))
        val result = CompanionDirectConfigurationCodec.decodeResult(heard(0, key(5), "Lea", 9)) as CompanionDirectResult.Heard
        val lea = MeshTrailPeopleNearby.list(listOf(result), contacts).single()
        fun chat(state: CompanionDirectState, peer: ByteArray = key(5)) = V1DirectChatEntry(
            V1DirectConversation(0, state, 1uL, CompanionDirectBinding(peer, ByteArray(32) { 3 })), emptyList())
        val ready = chat(CompanionDirectState.READY)
        assertEquals(ready, openChatWith(lea, contacts, listOf(chat(CompanionDirectState.READY, key(6)), ready)))
        assertNotNull(openChatWith(lea, contacts, listOf(chat(CompanionDirectState.ACCEPTED))))
        // No chat, one that never finished, or someone this phone does not know: ask as before.
        assertNull(openChatWith(lea, contacts, emptyList()))
        assertNull(openChatWith(lea, contacts, listOf(chat(CompanionDirectState.WAITING_FOR_PEER))))
        assertNull(openChatWith(MeshTrailPeopleNearby.list(listOf(result), emptyList()).single(), emptyList(), listOf(ready)))
    }

    @Test
    fun onlyTheStartOfThisPhonesOwnRequestIsBegun() {
        fun begun(h: Harness, bytes: ByteArray): Boolean {
            h.until<CompanionDirectCommand.ReadStart>()
            h.answer(bytes)
            h.session.poll()
            return h.sent.any { it.second is CompanionDirectCommand.Begin }
        }
        assertFalse(begun(askedLea(), start("Mallory")), "someone else's name")
        assertFalse(begun(askedLea(), start("Lea", CompanionDirectRole.JOIN)), "a request nobody accepted here")
        assertFalse(begun(askedLea().also { it.elapsed += PEOPLE_ASK_MILLIS }, start("Lea")), "too late")
        assertTrue(begun(askedLea(), start("Lea")))
        // Another device than the one behind the person picked: nothing is accepted.
        val h = askedLea()
        assertTrue(begun(h, start("Lea")))
        h.answer(plain(CompanionDirectOperation.BEGIN))
        h.until<CompanionDirectCommand.Review>()
        h.answer(reviewed(key(6), ByteArray(32) { 3 }))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Decline, h.last.second)
        assertTrue(h.sent.none { it.second is CompanionDirectCommand.Accept })
        assertEquals(V1PersonAsk.NoAnswer("Lea"), h.people.ask)
        // A Begin the device never answered does not leave "Your devices are starting the chat" showing.
        val lost = askedLea()
        assertTrue(begun(lost, start("Lea")))
        lost.session.connected()
        assertEquals(V1PersonAsk.NoAnswer("Lea"), lost.people.ask)
    }

    @Test
    fun aPersonFoundLongAgoIsLookedForAgainWhenAsked() {
        // I-549: the other device takes a request for 5 minutes after it answered the search. Asked later, nothing
        // reached it and nothing was said.
        fun old(contact: Boolean): Pair<Harness, CompanionDirectResult.Heard> {
            val h = Harness()
            h.connect()
            if (contact) h.store.contacts.remember(key(5), "Lea", MeshTrailContactSource.CODE)
            assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
            h.answer(plain(CompanionDirectOperation.SEARCH))
            h.readList(listOf(heard(0, key(5), "Lea", 9)))
            val person = h.people.people.single().heard
            h.elapsed += PEOPLE_FRESH_MILLIS
            assertTrue(h.session.submit(V1DirectAction.AskPerson(person)))
            assertEquals(CompanionDirectCommand.Search(CompanionSearchAction.START), h.last.second)
            h.answer(plain(CompanionDirectOperation.SEARCH))
            assertEquals(V1PersonAsk.Sending("Lea"), h.people.ask)
            return h to person
        }
        // A contact is known by their device: asked as soon as it answers, also with the page closed meanwhile.
        for (closed in listOf(false, true)) {
            val (h, person) = old(contact = true)
            if (closed) assertTrue(h.session.submit(V1DirectAction.WatchPeople(false)))
            assertTrue(h.session.poll())
            assertEquals(CompanionDirectCommand.ReadHeard(0), h.last.second)
            h.answer(heard(0, key(5), "Lea", 40))
            assertTrue(h.session.poll())
            val ask = assertIs<CompanionDirectCommand.Ask>(h.last.second)
            assertFalse(person.token.contentEquals(ask.token), "the new answer, not the old one")
            h.answer(plain(CompanionDirectOperation.ASK))
            assertEquals(V1PersonAsk.Waiting("Lea"), h.people.ask)
        }
        // Anyone else: by name, once the search is over, and only if one device uses it.
        for ((again, asked) in listOf(1 to true, 2 to false, 0 to false)) {
            val (h, _) = old(contact = false)
            h.readList(List(again) { heard(it, key(5 + it), "Lea", 40 + it) })
            assertTrue(h.sent.none { it.second is CompanionDirectCommand.Ask })
            h.elapsed += PEOPLE_SEARCH_MILLIS + 3_000
            h.session.poll()
            assertEquals(asked, h.last.second is CompanionDirectCommand.Ask, "$again")
            if (!asked) {
                assertNull(h.people.ask)
                assertEquals("Lea isn't in the list any more. Search again.", h.people.notice)
            }
        }
        // The device searched too often: said, and nothing is left waiting.
        val h = Harness()
        h.connect()
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
        h.answer(plain(CompanionDirectOperation.SEARCH))
        h.readList(listOf(heard(0, key(5), "Lea", 9)))
        h.elapsed += PEOPLE_FRESH_MILLIS
        assertTrue(h.session.submit(V1DirectAction.AskPerson(h.people.people.single().heard)))
        h.answer(plain(CompanionDirectOperation.SEARCH, CompanionDirectStatus.BUSY))
        assertNull(h.people.ask)
        assertEquals("Your device has looked for people many times. Try again in a few minutes.", h.people.notice)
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

    private class FakeFile(var stored: ByteArray? = null, var keepWorks: Boolean = true) : V1ContactStorage {
        var writes = 0
        var kept: ByteArray? = null
        override fun read(): V1ContactLoad = stored?.let(V1ContactCodec::decode) ?: V1ContactLoad.Empty
        override fun write(contacts: List<MeshTrailContact>): Boolean { writes++; stored = V1ContactCodec.encode(contacts); return true }
        override fun keep(): Boolean { if (keepWorks) kept = stored; return keepWorks }
    }

    @Test
    fun contactNamesAreSetOnceAndTheFileRoundTrips() {
        var now = 10L
        val memory = V1ContactMemory { now }
        val file = FakeFile()
        memory.attach(file)
        assertFalse(memory.remember(ByteArray(32), "Zero", MeshTrailContactSource.CODE))
        assertFalse(memory.remember(ByteArray(31) { 1 }, "Short", MeshTrailContactSource.CODE))
        assertTrue(memory.remember(key(1), "", MeshTrailContactSource.CODE))
        now = 20
        assertTrue(memory.remember(key(1), "Ana", MeshTrailContactSource.NEARBY))   // a name where none was stored
        assertFalse(memory.remember(key(1), "Mallory", MeshTrailContactSource.NEARBY))  // never over a stored name
        assertFalse(memory.remember(key(1), "", MeshTrailContactSource.NEARBY))
        assertFalse(memory.remember(key(1), "Eve", MeshTrailContactSource.QR))
        assertTrue(memory.rename(key(1), "Ana K"))                                   // the person's own edit
        assertFalse(memory.rename(key(1), "x".repeat(V1ContactMemory.MAX_NAME_BYTES + 1)))  // too long
        assertFalse(memory.remember(key(9), "y".repeat(V1ContactMemory.MAX_NAME_BYTES + 1), MeshTrailContactSource.CODE))
        val ana = assertNotNull(memory.find(key(1)))
        assertEquals("Ana K", ana.name)
        assertEquals(10L, ana.firstSeenMillis)
        assertEquals(MeshTrailContactSource.CODE, ana.source)
        val again = V1ContactMemory { now }
        again.attach(FakeFile(file.stored))
        assertEquals(memory.all(), again.all())
    }

    @Test
    fun oneBadLineSkipsOnlyItselfAndAnUnreadableFileIsNeverWrittenOver() {
        val good = V1ContactCodec.encode(listOf(
            MeshTrailContact(key(1), "Ana", 1, MeshTrailContactSource.QR),
            MeshTrailContact(key(2), "Bo", 2, MeshTrailContactSource.CODE),
        )).toString(Charsets.US_ASCII).split('\n')
        val mixed = listOf(good[0], good[1], "zz\t1\t0\tCODE\t", good[1], "${"ab".repeat(32)}\tx\t0\tCODE\t", good[2], "")
            .joinToString("\n").toByteArray(Charsets.US_ASCII)
        val decoded = assertIs<V1ContactLoad.Loaded>(V1ContactCodec.decode(mixed))
        assertEquals(listOf("Ana", "Bo"), decoded.contacts.map { it.name })
        assertEquals(3, decoded.skipped)  // a bad key, a repeated key, a bad time
        // D-289: a file an earlier build wrote with Verified (1 in the third column) loads as before.
        val older = good[1].split('\t').toMutableList().also { it[2] = "1" }.joinToString("\t")
        val olderFile = listOf(good[0], older, good[2], "").joinToString("\n").toByteArray(Charsets.US_ASCII)
        val loadedOlder = assertIs<V1ContactLoad.Loaded>(V1ContactCodec.decode(olderFile))
        assertEquals(listOf("Ana", "Bo"), loadedOlder.contacts.map { it.name })
        assertEquals(0, loadedOlder.skipped)
        // ... and is written back with 0 there, so an earlier build still reads it.
        assertEquals("0", V1ContactCodec.encode(loadedOlder.contacts).toString(Charsets.US_ASCII).split('\n')[1].split('\t')[2])
        // Anything else in that column is a damaged line.
        val damaged = good[1].split('\t').toMutableList().also { it[2] = "2" }.joinToString("\t")
        assertEquals(1, assertIs<V1ContactLoad.Loaded>(V1ContactCodec.decode(
            listOf(good[0], damaged, "").joinToString("\n").toByteArray(Charsets.US_ASCII))).skipped)
        assertEquals(V1ContactLoad.Unreadable, V1ContactCodec.decode("MTC9\n".toByteArray()))
        assertEquals(V1ContactLoad.Unreadable, V1ContactCodec.decode(ByteArray(V1ContactCodec.MAX_BYTES + 1)))
        assertEquals(V1ContactLoad.Loaded(emptyList()), V1ContactCodec.decode("MTC1\n".toByteArray()))
        // Skipped lines: the file is kept aside first, then written as usual.
        val kept = FakeFile(mixed)
        val memory = V1ContactMemory { 5L }
        memory.attach(kept)
        assertContentEquals(mixed, kept.kept)
        assertFalse(memory.readOnly)
        assertTrue(memory.remember(key(3), "", MeshTrailContactSource.CODE))
        assertEquals(1, kept.writes)
        // Skipped lines and no copy: never written over.
        val noCopy = FakeFile(mixed, keepWorks = false)
        val careful = V1ContactMemory { 5L }
        careful.attach(noCopy)
        assertTrue(careful.readOnly)
        assertTrue(careful.remember(key(3), "", MeshTrailContactSource.CODE))  // still remembered in memory
        assertEquals(0, noCopy.writes)
        assertContentEquals(mixed, noCopy.stored)
        // Another version (or a file that cannot be read): kept as it is, never written over.
        val other = "MTC2\nsomething newer\n".toByteArray()
        val newer = FakeFile(other)
        val reader = V1ContactMemory { 5L }
        reader.attach(newer)
        assertTrue(reader.readOnly && reader.all().isEmpty())
        assertTrue(reader.remember(key(4), "", MeshTrailContactSource.CODE))
        assertEquals(0, newer.writes)
        assertContentEquals(other, newer.stored)
    }

    @Test
    fun theOldestContactGivesWay() {
        var now = 0L
        val memory = V1ContactMemory { now }
        memory.attach(FakeFile())
        fun k(i: Int) = ByteArray(32) { b -> (b + 1).toByte() }.also { it[0] = (i shr 8).toByte(); it[1] = i.toByte() }
        for (i in 0 until V1ContactMemory.MAX_CONTACTS) {
            now = i.toLong()
            assertTrue(memory.remember(k(i), "P$i", MeshTrailContactSource.CODE))
        }
        now = 1_000
        assertTrue(memory.remember(k(500), "New", MeshTrailContactSource.CODE))
        assertEquals(V1ContactMemory.MAX_CONTACTS, memory.all().size)
        assertNull(memory.find(k(0)))          // the oldest went (D-289: no Verified contact is kept back)
        assertNotNull(memory.find(k(1)))
        now = 1_001
        assertTrue(memory.remember(k(501), "Late", MeshTrailContactSource.CODE))
        assertNull(memory.find(k(1)))
        assertNotNull(memory.find(k(500)))
    }

    @Test
    fun aFullListWithLongNamesStillFitsTheFile() {
        val memory = V1ContactMemory { 1L }
        val file = FakeFile()
        memory.attach(file)
        val longName = "\u00E9".repeat(V1ContactMemory.MAX_NAME_BYTES / 2)  // 96 bytes
        for (i in 0 until V1ContactMemory.MAX_CONTACTS) {
            memory.remember(ByteArray(32) { b -> (b + 1).toByte() }.also { it[0] = (i shr 8).toByte(); it[1] = i.toByte() },
                longName, MeshTrailContactSource.CODE)
        }
        val stored = checkNotNull(file.stored)
        assertTrue(stored.size <= V1ContactCodec.MAX_BYTES)
        assertEquals(V1ContactMemory.MAX_CONTACTS, assertIs<V1ContactLoad.Loaded>(V1ContactCodec.decode(stored)).contacts.size)
    }

    @Test
    fun aStartAgainWaitsForAnAnswerOnlyUntilItComes() {
        // D-328 (I-415): "Retrying" for a text that failed lasts while the device's ask is out and unanswered. It ends when
        // they answer (the chat sets up), or when the ask gets no answer (they were away), so it is never left showing.
        val contact = V1ContactMemory { 1L }.let { it.remember(key(1), "camp b", MeshTrailContactSource.NEARBY); it.all().single() }
        fun asked(): V1PeopleNearby = V1PeopleNearby { 50_000L }.also { people ->
            val again = assertIs<CompanionDirectCommand.Again>(people.startAgain(contact, "camp b", quiet = true))
            assertNull(people.askingKey)  // not taken by the device yet
            people.onResult(again, checkNotNull(CompanionDirectConfigurationCodec.decodeResult(plain(CompanionDirectOperation.AGAIN))))
            assertContentEquals(key(1), people.askingKey)
        }
        fun read(state: CompanionOutgoingState) = checkNotNull(CompanionDirectConfigurationCodec.decodeResult(outgoing(state)))
        val answered = asked()
        answered.onResult(CompanionDirectCommand.ReadOutgoing, read(CompanionOutgoingState.WAITING))
        assertContentEquals(key(1), answered.askingKey)
        answered.onResult(CompanionDirectCommand.ReadOutgoing, read(CompanionOutgoingState.ANSWERED))
        assertNull(answered.askingKey)
        val away = asked()
        away.onResult(CompanionDirectCommand.ReadOutgoing, read(CompanionOutgoingState.NO_ANSWER))
        assertNull(away.askingKey)
    }

    @Test
    fun aHeardNameTheBoardShouldHaveRefusedIsNotShown() {
        val h = Harness()
        h.connect()
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
        h.answer(plain(CompanionDirectOperation.SEARCH))
        h.readList(listOf(heard(0, key(5), "Lea", 1), heard(1, key(6), "A\u202Ena", 2), heard(2, key(7), "Bo", 3)))
        assertEquals(listOf("Lea", "Bo"), h.people.people.map { it.heard.name })
    }

    @Test
    fun theListIsReadWhileAChatIsStartedAgain() {
        // I-416 (2026-12-17 bench): the Note20's quiet D-306 restart with camp b (after an unanswered text) took every
        // read, so people nearby never read its list and camp b, which answered the search, was not shown.
        val people = V1PeopleNearby { 50_000L }
        val contact = V1ContactMemory { 1L }.let { it.remember(key(1), "camp b", MeshTrailContactSource.NEARBY); it.all().single() }
        val again = assertIs<CompanionDirectCommand.Again>(people.startAgain(contact, "camp b", quiet = true))
        assertNull(people.onResult(again, checkNotNull(CompanionDirectConfigurationCodec.decodeResult(
            plain(CompanionDirectOperation.AGAIN)))))
        assertEquals(CompanionDirectCommand.ReadOutgoing, people.poll())
        people.open()
        val reads = List(4) { people.poll() }
        assertEquals(2, reads.count { it == CompanionDirectCommand.ReadHeard(0) })
        assertEquals(2, reads.count { it == CompanionDirectCommand.ReadOutgoing })
        // Before the device took the start again, only the list is read.
        val first = V1PeopleNearby { 50_000L }
        first.startAgain(contact, "camp b", quiet = true)
        first.open()
        assertEquals(CompanionDirectCommand.ReadHeard(0), first.poll())
        // A contact who answers is shown, marked as in your contacts.
        val h = Harness()
        h.connect()
        h.store.contacts.remember(key(1), "camp b", MeshTrailContactSource.NEARBY)
        assertTrue(h.session.submit(V1DirectAction.WatchPeople(true)))
        h.answer(plain(CompanionDirectOperation.SEARCH))
        h.readList(listOf(heard(0, key(1), "camp b", 1)))
        assertEquals(MeshTrailPersonMark.Known("camp b"), h.people.people.single().mark)
        assertEquals("In your contacts", V1PeopleNearbyText.KNOWN)
    }

    // Board results (firmware OTDC v1 layout).
    private fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        ByteArray(size).also { "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte() }

    private fun reviewed(peer: ByteArray, scope: ByteArray) =
        header(8 + 64, CompanionDirectOperation.REVIEW).also { peer.copyInto(it, 8); scope.copyInto(it, 40) }

    private fun start(name: String, role: CompanionDirectRole = CompanionDirectRole.START) =
        header(8 + 32, CompanionDirectOperation.START).also {
            val bytes = name.encodeToByteArray()
            it[8] = role.wire.toByte(); it[9] = bytes.size.toByte()
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putInt(12, 482913).putInt(16, 60_000)
            bytes.copyInto(it, 20)
        }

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
