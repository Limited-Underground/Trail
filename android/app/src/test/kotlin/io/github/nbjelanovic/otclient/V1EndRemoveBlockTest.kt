package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionContactsOnlyAction
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionSearchAction
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailReplyToken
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
        val store = V1DirectChatStore { now }.also { it.elapsedMillis = { elapsed } }
        val sent = mutableListOf<Pair<UInt, CompanionDirectCommand>>()
        val removed = mutableListOf<ByteArray>().also { list -> store.contactRemoved = { list += it } }
        private var next = 1u
        val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            sent += id to checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); true
        }, {}, { _, _ -> })

        val last get() = sent.last()
        fun answer(payload: ByteArray) = assertTrue(session.receive(last.first, payload))
        fun drainReads(conversations: Map<Int, ByteArray> = emptyMap()) {
            while (session.waiting) {
                assertTrue(session.poll())
                when (val c = last.second) {
                    is CompanionDirectCommand.Read -> answer(conversations[c.slot] ?: BleDirectSessionTest.readEmpty(c.slot))
                    is CompanionDirectCommand.ReadBlocked -> answer(BleDirectSessionTest.blocked(c.slot, null))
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
            else -> answer(plainOf(operationOf(c), CompanionDirectStatus.BUSY))
        }
    }

    @Test
    fun aContactsChatStartsAgainWithoutAskingAndOnlyForThatContact() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        val contact = h.store.contacts.all().single()
        assertTrue(h.session.submit(V1DirectAction.StartAgain(contact, "Ana")))
        assertEquals(CompanionDirectCommand.Search(CompanionSearchAction.START), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.SEARCH))
        assertIs<V1StartAgain.Looking>(h.session.state().people.again)
        // Two people answer; the phone asks only the one whose token is the contact's key.
        assertEquals(CompanionDirectCommand.ReadHeard(0), h.pollFor<CompanionDirectCommand.ReadHeard>())
        h.answer(heard(0, other, "Ana"))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.ReadHeard(1), h.last.second)
        h.answer(heard(1, peer, "Ana"))
        assertTrue(h.session.poll())
        h.answer(plainOf(CompanionDirectOperation.HEARD, CompanionDirectStatus.BUSY))
        val ask = h.pollFor<CompanionDirectCommand.Ask>()
        assertTrue(ask.again)
        assertTrue(MeshTrailReplyToken.matches(peer, ask.probe, ask.salt, ask.token))
        h.answer(plainOf(CompanionDirectOperation.ASK))
        assertIs<V1StartAgain.Asking>(h.session.state().people.again)
        // The device's start for it: begun at once, as a people-nearby start, no card.
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.ReadStart, h.last.second)
        h.answer(start(CompanionDirectRole.START, again = false))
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
        h.answer(plainOf(CompanionDirectOperation.SEARCH))
        h.pollFor<CompanionDirectCommand.ReadHeard>(); h.answer(heard(0, peer, "Ana"))
        assertTrue(h.session.poll()); h.answer(plainOf(CompanionDirectOperation.HEARD, CompanionDirectStatus.BUSY))
        h.pollFor<CompanionDirectCommand.Ask>(); h.answer(plainOf(CompanionDirectOperation.ASK))
        assertTrue(h.session.poll()); h.answer(start(CompanionDirectRole.START, again = false))
        assertTrue(h.session.poll()); h.answer(plainOf(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll()); h.answer(reviewed(other, scope))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Decline, h.last.second)
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.NOT_CONNECTED), h.store.model.invite)
        assertIs<V1StartAgain.NotReached>(h.session.state().people.again)
    }

    @Test
    fun aContactNotHeardNearbyIsNotReached() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        h.store.contacts.remember(peer, "Ana", MeshTrailContactSource.CODE)
        assertTrue(h.session.submit(V1DirectAction.StartAgain(h.store.contacts.all().single(), "Ana")))
        h.answer(plainOf(CompanionDirectOperation.SEARCH))
        h.pollFor<CompanionDirectCommand.ReadHeard>(); h.answer(heard(0, other, "Bob"))
        assertTrue(h.session.poll()); h.answer(plainOf(CompanionDirectOperation.HEARD, CompanionDirectStatus.BUSY))
        h.elapsed += PEOPLE_SEARCH_MILLIS + 4_000L
        h.session.poll()
        assertEquals(V1StartAgain.NotReached("Ana"), h.session.state().people.again)
        assertTrue(h.sent.none { (it.second as? CompanionDirectCommand.Ask) != null })
        assertTrue(h.session.submit(V1DirectAction.DismissStartAgain))
        assertNull(h.session.state().people.again)
    }

    @Test
    fun theOtherSidesStartAgainRunsWithoutACardAndAFirstTimeStartWaits() {
        val h = Harness()
        h.store.startReads = true
        h.session.connected(); h.drainReads()
        assertEquals(DIRECT_IDLE_POLL_MILLIS, h.session.pollDelayMillis())
        // A first-time start waits for the request cards (S5): nothing is begun.
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.ReadStart, h.last.second)
        h.answer(start(CompanionDirectRole.JOIN, again = false))
        assertFalse(h.session.waiting)
        assertEquals(V1DirectInvite.None, h.store.model.invite)
        // A start again: begun, reviewed and accepted with no card.
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.ReadStart, h.last.second)
        h.answer(start(CompanionDirectRole.JOIN, again = true))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.JOIN, 482913, peopleNearby = true), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.BEGIN))
        assertTrue(h.session.poll()); h.answer(reviewed(peer, scope))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Accept(binding), h.last.second)
    }

    @Test
    fun startReadsAreOffUnlessTheServiceTurnsThemOn() {
        val h = Harness()
        h.session.connected(); h.drainReads()
        assertNull(h.session.pollDelayMillis())
        assertFalse(h.session.poll())
        assertTrue(h.sent.none { it.second == CompanionDirectCommand.ReadStart })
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
    fun aClosedChatStaysWithItsMessagesAndNoComposer() {
        val h = Harness()
        h.session.connected(); h.drainReads(mapOf(0 to read(0, CompanionDirectState.READY, 3uL, scope)))
        assertTrue(h.session.state().chats.single().conversation.composerEnabled)
        assertTrue(h.session.submit(V1DirectAction.Refresh))
        h.drainReads(mapOf(0 to read(0, CompanionDirectState.CLOSED, 0uL, scope)))
        val chat = h.session.state().chats.single()
        assertEquals(CompanionDirectState.CLOSED, chat.conversation.state)
        assertFalse(chat.conversation.composerEnabled)
        assertEquals("You can't send messages in this chat", V1DirectChatRules.stateText(CompanionDirectState.CLOSED))
        assertFalse(V1DirectChatRules.CLOSED_TEXT.contains("block", ignoreCase = true))
        assertFalse(h.session.submit(V1DirectAction.Send(binding, "hi")))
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
    private fun heard(index: Int, key: ByteArray, name: String): ByteArray {
        val probe = byteArrayOf(1, 2, 3, 4)
        val salt = ByteArray(8) { (index * 16 + it).toByte() }
        val token = checkNotNull(MeshTrailReplyToken.of(key, probe, salt))
        return header(8 + 48, CompanionDirectOperation.HEARD).also {
            it[8] = index.toByte(); it[10] = name.length.toByte()
            probe.copyInto(it, 12); salt.copyInto(it, 16); token.copyInto(it, 24)
            name.encodeToByteArray().copyInto(it, 36)
        }
    }
    private fun start(role: CompanionDirectRole, again: Boolean) = header(8 + 32, CompanionDirectOperation.START).also {
        it[8] = role.wire.toByte(); it[9] = 3; it[10] = if (again) 1 else 0
        ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putInt(12, 482913).putInt(16, 60_000)
        "Ana".encodeToByteArray().copyInto(it, 20)
    }
    private fun contactsOnly(on: Boolean) = header(12, CompanionDirectOperation.CONTACTS_ONLY).also { it[8] = if (on) 1 else 0 }

    companion object {
        fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also { "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte() }
        fun plainOf(op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) = header(8, op, status)
        fun operationOf(c: CompanionDirectCommand): CompanionDirectOperation = when (c) {
            is CompanionDirectCommand.Search -> CompanionDirectOperation.SEARCH
            is CompanionDirectCommand.ReadHeard -> CompanionDirectOperation.HEARD
            is CompanionDirectCommand.Ask -> CompanionDirectOperation.ASK
            CompanionDirectCommand.ReadOutgoing -> CompanionDirectOperation.OUTGOING
            CompanionDirectCommand.ReadStart -> CompanionDirectOperation.START
            else -> error("unexpected $c")
        }
    }
}
