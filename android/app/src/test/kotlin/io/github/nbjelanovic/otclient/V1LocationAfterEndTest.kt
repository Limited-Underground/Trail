package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionFeature
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.AfterTest
import kotlin.test.BeforeTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue
import org.junit.Rule
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** I-538: location sharing goes on after End chat, until it is stopped, or the person is removed or blocked. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1LocationAfterEndTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val scope = ByteArray(32) { (it + 0x41).toByte() }
    private val binding = CompanionDirectBinding(peer, scope)
    private val ana = MeshTrailContact(peer, "Ana", 1L, MeshTrailContactSource.CODE)

    /** A board with one chat; [row] is what it reports for place 0. */
    private inner class Board(has: Boolean = true) {
        var now = 1_000L
        val store = V1DirectChatStore { now }.also { it.elapsedMillis = { now } }
        val sent = mutableListOf<CompanionDirectCommand>()
        var row = conversation(CompanionDirectState.READY, 7uL)
        private var id = 0u
        private var next = 1u
        val received = mutableListOf<String>()
        val session = BleDirectSession(store, { true }, { next++ }, { exchange, bytes ->
            id = exchange
            sent += checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); true
        }, {}, { _, m -> received += m.text }, { 123456 }, { has && (it == CompanionFeature.LOCATION_AFTER_END || it == CompanionFeature.CODE_PROOF) })

        fun answer(payload: ByteArray) = assertTrue(session.receive(id, payload))
        /** Answers the reads that wait. */
        fun reads() {
            while (session.waiting) {
                assertTrue(session.poll())
                automatic()
            }
        }
        fun automatic() = when (val c = sent.last()) {
            is CompanionDirectCommand.Read -> answer(if (c.slot == 0) row else empty(c.slot))
            is CompanionDirectCommand.ReadBlocked -> answer(header(44, CompanionDirectOperation.READ_BLOCKED).also { it[8] = c.slot.toByte() })
            is CompanionDirectCommand.PollReceived -> answer(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
            is CompanionDirectCommand.PollLocation -> answer(position())
            is CompanionDirectCommand.Collected -> answer(plain(CompanionDirectOperation.COLLECTED))
            else -> error("unexpected $c")
        }
        fun polls(count: Int) = repeat(count) { now += 3_000L; if (session.poll()) automatic() }
        fun connect() { session.connected(); reads() }
        fun text(serial: Int, body: String) { textAgain(serial, serial, body); reads() }
        /** [sentAs]: the sender's own number of the text, the same on every copy. */
        fun textAgain(serial: Int, sentAs: Int, body: String) {
            while (sent.last() !is CompanionDirectCommand.PollReceived || !session.busy) {
                if (session.busy) automatic()
                now += 3_000L
                check(sent.size < 500)
                session.poll()
            }
            answer(textResult(serial, sentAs, body))
        }
        fun end() {
            assertTrue(session.submit(V1DirectAction.End(binding)))
            answer(plain(if ((sent.last() as CompanionDirectCommand.End).keepLocation) CompanionDirectOperation.END_CHAT
                else CompanionDirectOperation.END))
        }
    }

    @BeforeTest @AfterTest fun clean() { V1PendingStops.reset(); V1RememberedSharing.reset() }

    @Test fun endKeepsThePersonForLocationAndIsNoChat() {
        val b = Board(); b.connect(); b.text(1, "Before the end")
        assertEquals(1, b.session.state().chats.single().messages.size)
        b.row = conversation(CompanionDirectState.ENDED, 7uL)
        b.end()
        assertEquals(CompanionDirectCommand.End(binding, keepLocation = true), b.sent.last { it is CompanionDirectCommand.End })
        b.reads()
        val state = b.session.state()
        assertTrue(state.chats.isEmpty())
        assertEquals(binding, state.endedWith(peer)?.binding)
        assertEquals(listOf(binding), b.session.listedBindings(), "its sharing can still be read and stopped")
        assertNotNull(b.session.readyConversation(binding))
        // Their position is still read and shown.
        b.polls(12)
        assertTrue(b.sent.any { it is CompanionDirectCommand.PollLocation })
        assertNotNull(b.session.state().endedSharing.single().peerLocation)
        assertNotNull(b.session.pollDelayMillis())
    }

    @Test fun anOlderDeviceIsToldTheOldEnd() {
        val b = Board(has = false); b.connect()
        b.row = empty(0)
        b.end(); b.reads()
        assertEquals(CompanionDirectCommand.End(binding), b.sent.last { it is CompanionDirectCommand.End })
        assertTrue(b.session.state().let { it.chats.isEmpty() && it.endedSharing.isEmpty() })
    }

    @Test fun whatTheOtherPersonWritesNextIsANewChatWithoutTheOldTexts() {
        val b = Board(); b.connect(); b.text(1, "Before the end")
        b.row = conversation(CompanionDirectState.ENDED, 7uL)
        b.end(); b.reads()
        b.row = conversation(CompanionDirectState.READY, 7uL)
        b.polls(6)
        // Read again soon, and held back until its first text is here.
        assertTrue(b.session.state().chats.isEmpty())
        assertEquals(CompanionDirectState.ENDED, b.session.state().endedSharing.single().conversation.state)
        // The old text is not asked for again.
        val before = b.sent.size
        b.text(2, "Hello again")
        assertEquals(1u, b.sent.drop(before).filterIsInstance<CompanionDirectCommand.PollReceived>().first().after)
        assertEquals(listOf("Hello again"), b.session.state().chats.single().messages.map { it.text })
        // It is a chat like any other: dropped by the device later, it is not one ended here.
        assertFalse(b.store.model.endedHere(binding))
    }

    @Test fun anOldTextThatComesAgainOpensNoChat() {
        // The sender had no receipt for it, so its device sent it again and this one opened the ended chat.
        val b = Board(); b.connect(); b.text(1, "Before the end")
        b.row = conversation(CompanionDirectState.ENDED, 7uL)
        b.end(); b.reads()
        b.row = conversation(CompanionDirectState.READY, 7uL)
        b.polls(6)
        val before = b.sent.size
        val told = b.received.size
        b.textAgain(serial = 2, sentAs = 1, "Before the end")
        val ends = { b.sent.drop(before).filterIsInstance<CompanionDirectCommand.End>() }
        for (i in 1..20) {
            if (ends().isNotEmpty()) break
            if (!b.session.busy) { b.now += 1_000L; b.session.poll() }
            assertTrue(b.session.state().chats.isEmpty())
            if (b.session.busy && b.sent.last() !is CompanionDirectCommand.End) b.automatic()
        }
        assertEquals(listOf(CompanionDirectCommand.End(binding, keepLocation = true)), ends())
        val collected = b.sent.indexOfLast { it is CompanionDirectCommand.Collected }
        assertTrue(collected in before until b.sent.lastIndex, "the receipt goes first")
        b.row = conversation(CompanionDirectState.ENDED, 7uL)
        b.answer(plain(CompanionDirectOperation.END_CHAT)); b.reads()
        assertTrue(b.session.state().chats.isEmpty())
        assertEquals(1, b.session.state().endedSharing.size)
        assertEquals(told, b.received.size, "not announced")
        assertNull(b.session.state().notice)
    }

    @Test fun aChatOpenedWithoutATextIsShownAfterAWhileOrWhenAskedFor() {
        for (asked in listOf(true, false)) {
            val b = Board(); b.connect()
            b.row = conversation(CompanionDirectState.ENDED, 7uL)
            b.end(); b.reads()
            b.row = conversation(CompanionDirectState.READY, 7uL)
            b.polls(6)
            assertTrue(b.session.state().chats.isEmpty())
            if (asked) assertTrue(b.session.submit(V1DirectAction.StartAgain(ana, "Ana")))
            else b.now += DIRECT_HELD_MILLIS
            assertEquals(1, b.session.state().chats.size)
            assertTrue(b.session.state().endedSharing.isEmpty())
            assertTrue(b.sent.none { it is CompanionDirectCommand.Reopen })
        }
    }

    @Test fun aChatByCodeWithSomeoneWhoseChatEndedShowsAtOnce() {
        // I-539: the proven code is accepted by itself, and the new chat is not held back for its first text.
        val b = Board(); b.connect()
        b.row = conversation(CompanionDirectState.ENDED, 7uL)
        b.end(); b.reads()
        assertTrue(b.session.submit(V1DirectAction.EnterCode(654321)))
        b.answer(plain(CompanionDirectOperation.BEGIN))
        assertTrue(b.session.poll())
        b.answer(header(72, CompanionDirectOperation.REVIEW).also { peer.copyInto(it, 8); scope.copyInto(it, 40) })
        if (!b.session.busy) assertTrue(b.session.poll())
        assertEquals(CompanionDirectCommand.Accept(binding), b.sent.last())
        b.answer(plain(CompanionDirectOperation.ACCEPT))
        if (!b.session.busy) assertTrue(b.session.poll())
        assertEquals(CompanionDirectCommand.Finish(binding), b.sent.last())
        b.row = conversation(CompanionDirectState.READY, 8uL)
        b.answer(plain(CompanionDirectOperation.FINISH)); b.reads()
        assertEquals(binding, b.session.state().chats.single().binding)
        assertTrue(b.session.state().endedSharing.isEmpty())
        assertFalse(b.store.model.endedHere(binding))
    }

    @Test fun startAChatOpensTheEndedOneWithoutPairing() {
        val b = Board(); b.connect()
        b.row = conversation(CompanionDirectState.ENDED, 7uL)
        b.end(); b.reads()
        assertTrue(b.session.submit(V1DirectAction.StartAgain(ana, "Ana")))
        assertEquals(CompanionDirectCommand.Reopen(binding), b.sent.last())
        b.row = conversation(CompanionDirectState.READY, 7uL)
        b.answer(plain(CompanionDirectOperation.REOPEN))
        assertEquals(1, b.session.state().chats.size)
        b.reads()
        assertTrue(b.session.state().chats.single().conversation.composerEnabled)
    }

    @Test fun aLinkThatIsGoneStartsTheChatAsWithAnyContact() {
        val b = Board(); b.connect()
        b.row = conversation(CompanionDirectState.ENDED, 0uL)
        b.end(); b.reads()
        assertTrue(b.session.submit(V1DirectAction.StartAgain(ana, "Ana")))
        b.answer(plain(CompanionDirectOperation.REOPEN, CompanionDirectStatus.STALE))
        assertTrue(b.session.poll())
        assertIs<CompanionDirectCommand.Again>(b.sent.last())
    }

    @Test fun removeAndBlockStopItAtOnce() {
        for (action in listOf(V1DirectAction.RemoveContact(peer), V1DirectAction.BlockContact(ana))) {
            V1PendingStops.reset()
            val b = Board(); b.connect()
            b.row = conversation(CompanionDirectState.ENDED, 7uL)
            b.end(); b.reads()
            V1PendingStops.addChat(binding)
            assertTrue(b.session.submit(action))
            b.answer(plain(if (action is V1DirectAction.RemoveContact) CompanionDirectOperation.FORGET else CompanionDirectOperation.BLOCK_KEY))
            assertTrue(b.session.state().endedSharing.isEmpty(), "$action")
            assertFalse(V1PendingStops.waitingFor(peer))
        }
    }

    @Test fun aStopDoesNotWaitForALinkTheDeviceLetGo() {
        val b = Board(); b.connect()
        b.row = conversation(CompanionDirectState.ENDED, 7uL)
        b.end(); b.reads()
        V1PendingStops.addChat(binding)
        b.row = empty(0)
        b.polls(6)
        assertTrue(b.session.state().endedSharing.isEmpty())
        assertFalse(V1PendingStops.waitingFor(peer))
        assertTrue(b.session.state().restarting.isEmpty(), "not shown as a chat being started again")
    }

    // The list of whom I share with.
    private fun state(state: CompanionDirectState) = V1DirectConversation(0, state, 7uL, binding).let {
        val entry = V1DirectChatEntry(it, emptyList())
        if (it.ended) V1DirectChatState(endedSharing = listOf(entry)) else V1DirectChatState(chats = listOf(entry))
    }
    private val on = V1LocationScopeStatus.UNKNOWN.copy(sharing = V1MySharing.DEVICE_GPS)
    private val off = V1LocationScopeStatus.UNKNOWN.copy(sharing = V1MySharing.OFF)
    private fun list(state: V1DirectChatState, status: V1LocationScopeStatus?, connected: Boolean = true,
        remembered: Boolean = false, stopping: Boolean = false) =
        V1SharingRules.people(state, listOf(ana), null, connected, { status }, { remembered }, { stopping })

    @Test fun theListHasChatsAndEndedChatsISharedIn() {
        for (s in listOf(CompanionDirectState.READY, CompanionDirectState.ENDED)) {
            val person = list(state(s), on).single()
            assertEquals("Ana", person.name)
            assertEquals(binding, person.chat)
            assertEquals(if (s == CompanionDirectState.ENDED) V1SharingText.CHAT_ENDED else V1SharingText.IN_CHAT,
                V1SharingRules.line(person, true))
            assertTrue(list(state(s), off, remembered = true).isEmpty(), "the device's word counts")
        }
    }

    @Test fun theOpenListFollowsTheChatsAsTheDeviceReportsThem() {
        // I-548: the list on screen went on showing the chats as they were when Messages was opened.
        V1RememberedSharing.attach(object : V1RememberedSharingStorage {
            override fun load() = emptySet<String>()
            override fun save(lines: Set<String>) = true
        })
        V1RememberedSharing.remember(peer)
        val b = Board(); b.connect()
        var state by mutableStateOf(b.session.state())
        var people = emptyList<V1SharedPerson>()
        compose.setContent {
            MaterialTheme {
                people = rememberV1SharedPeople(state, listOf(ana), null, true, null)
                V1SharingScreen(people, true, null, onBack = {})
            }
        }
        fun show() {
            state = b.session.state()
            compose.waitForIdle()
            compose.mainClock.advanceTimeBy(2_000)
            compose.waitForIdle()
        }
        show()
        compose.onNodeWithText(V1SharingText.IN_CHAT).assertExists()
        b.row = conversation(CompanionDirectState.ENDED, 7uL)
        b.end(); b.reads(); show()
        compose.onNodeWithText(V1SharingText.CHAT_ENDED).assertExists()
        compose.onNodeWithText(V1SharingText.IN_CHAT).assertDoesNotExist()
        // The device let the link go: nothing is left to stop there, only the next chat.
        b.row = empty(0)
        b.polls(6); show()
        assertNull(people.single().chat)
        // A new chat with the same person, under new keys: Stop goes to that one.
        val other = CompanionDirectBinding(peer, ByteArray(32) { (it + 0x61).toByte() })
        b.row = conversation(CompanionDirectState.READY, 8uL).also { other.scope.copyInto(it, 52) }
        b.session.connected(); b.reads(); show()
        assertEquals(other, people.single().chat)
        compose.onNodeWithText(V1SharingText.IN_CHAT).assertExists()
    }

    @Test fun whileTheDeviceHasNotSaidWhomIRememberCounts() {
        assertEquals(V1PersonSharing.ON, list(state(CompanionDirectState.ENDED), null, false, remembered = true).single().sharing)
        assertTrue(list(state(CompanionDirectState.ENDED), null, false).isEmpty())
        val none = V1DirectChatState()
        assertEquals(V1PersonSharing.NEXT_CHAT, list(none, null, remembered = true).single().sharing)
        val offline = list(none, null, false, remembered = true).single()
        assertEquals(V1SharingText.NOT_CONNECTED, V1SharingRules.line(offline, false))
    }

    @Test fun aStopNotTakenYetIsSaid() {
        val person = list(state(CompanionDirectState.ENDED), off, stopping = true).single()
        assertEquals(V1SharingText.STOPPING, V1SharingRules.line(person, true))
        assertEquals(V1SharingText.STOPPING_OFFLINE, V1SharingRules.line(person, false))
    }

    @Test fun aStopForAPersonWithoutAKnownChatGoesToTheirNextOne() {
        V1PendingStops.addPeer(peer)
        assertTrue(V1PendingStops.waitingFor(binding))
        val key = assertNotNull(V1PendingStops.directKey(binding))
        assertEquals(listOf(key), V1PendingStops.due(listOf(binding), listOf(key)).map { it.second })
    }

    @Test fun theEndTextIsTrueWhetherOrNotLocationIsShared() {
        val sharing = V1ChatOptionsText.endText("Ana", mine = true)
        assertTrue("You still share your location with Ana until you stop it." in sharing)
        assertFalse("location" in V1ChatOptionsText.endText("Ana"))
        assertTrue("Ana's location" in V1ChatOptionsText.endText("Ana", theirs = true))
        assertTrue("If you share" in V1ChatOptionsText.endText("Ana", mine = null))
        assertTrue("isn't sent" in V1ChatOptionsText.endText("Ana", mine = true, goesOn = false))
        assertFalse("keys" in sharing)
    }

    @Test fun allPlacesInUseNamesWhomLocationIsSharedWith() {
        assertTrue("Ana, Marko" in V1DirectChatRules.fullText(listOf("Ana", "Marko")))
        assertEquals(V1DirectChatRules.outcomeText(V1DirectOutcome.FULL), V1DirectChatRules.fullText(emptyList()))
        assertNull(state(CompanionDirectState.READY).endedWith(peer))
    }

    // Board answers (OTDC version 1).
    private fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        ByteArray(size).also { "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte() }
    private fun plain(op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) = header(8, op, status)
    private fun empty(slot: Int) = header(84, CompanionDirectOperation.READ).also { it[8] = slot.toByte() }
    private fun conversation(state: CompanionDirectState, generation: ULong) = header(87, CompanionDirectOperation.READ).also {
        it[9] = state.wire.toByte(); it[10] = 3
        ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong())
        peer.copyInto(it, 20); scope.copyInto(it, 52); "Ana".encodeToByteArray().copyInto(it, 84)
    }
    private fun position() = header(32, CompanionDirectOperation.LOCATION).also {
        it[9] = 1
        ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, 7).putInt(20, 10).putInt(24, 451_234).putInt(28, 191_234)
    }
    private fun textResult(serial: Int, sentAs: Int, body: String): ByteArray {
        val bytes = body.encodeToByteArray()
        return header(28 + bytes.size, CompanionDirectOperation.RECEIVED).also {
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, 7).putInt(20, serial).putInt(24, 0x1000 + sentAs)
            bytes.copyInto(it, 28)
        }
    }
}
