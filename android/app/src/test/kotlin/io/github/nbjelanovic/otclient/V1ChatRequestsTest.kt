package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otclient.V1EndRemoveBlockTest.Companion.header
import io.github.nbjelanovic.otclient.V1EndRemoveBlockTest.Companion.plainOf
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionRequestAnswer
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * D-271 request cards on the phone (I-415, D-328): the device's waiting chat requests are read while the service
 * runs, shown with the claimed name only, and answered; after Accept the device's start runs with no second tap.
 */
class V1ChatRequestsTest {
    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val scope = ByteArray(32) { (it + 0x41).toByte() }

    private class Harness {
        var elapsed = 10_000L
        val store = V1DirectChatStore { 1_000L }.also { it.elapsedMillis = { elapsed }; it.startReads = true }
        val sent = mutableListOf<Pair<UInt, CompanionDirectCommand>>()
        private var next = 1u
        val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            sent += id to checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); true
        }, {}, { _, _ -> })

        val last get() = sent.last()
        fun answer(payload: ByteArray) = assertTrue(session.receive(last.first, payload))
        fun connect() {
            session.connected()
            while (session.waiting) {
                assertTrue(session.poll())
                when (val c = last.second) {
                    is CompanionDirectCommand.Read -> answer(BleDirectSessionTest.readEmpty(c.slot))
                    is CompanionDirectCommand.ReadBlocked -> answer(BleDirectSessionTest.blocked(c.slot, null))
                    else -> error("unexpected $c")
                }
            }
        }
        /** Polls until a command of type T goes out; anything else gets "nothing". */
        inline fun <reified T : CompanionDirectCommand> pollFor(limit: Int = 10): T {
            repeat(limit) {
                assertTrue(session.poll())
                val c = last.second
                if (c is T) return c
                answer(plainOf(operation(c), CompanionDirectStatus.BUSY))
            }
            error("no ${T::class.simpleName}")
        }
        fun operation(c: CompanionDirectCommand): CompanionDirectOperation {
            val bytes = checkNotNull(CompanionDirectConfigurationCodec.encode(c))
            return CompanionDirectOperation.entries.first { it.wire == bytes[5].toInt() }
        }
        /** Shows the device's one waiting request ("camp a", id 7). */
        fun showRequest() {
            assertEquals(CompanionDirectCommand.ReadRequest(0), pollFor<CompanionDirectCommand.ReadRequest>())
            answer(request(0, 7u, "camp a"))
            assertEquals(CompanionDirectCommand.ReadRequest(1), pollFor<CompanionDirectCommand.ReadRequest>())
            answer(plainOf(CompanionDirectOperation.REQUESTS, CompanionDirectStatus.BUSY))
        }
    }

    @Test
    fun aRemovedContactsRequestShowsAsACardAndAcceptStartsTheChat() {
        // I-415 (2026-12-17 pm bench): the S24's device held camp a's request (they had been removed from contacts),
        // but the phone never read it, so nothing showed. Now it is a card; Accept answers it, and the start the
        // device then gives this phone runs without another tap.
        val h = Harness()
        h.connect()
        h.showRequest()
        val card = h.session.state().requests.single()
        assertEquals("Someone using the name camp a wants to chat", card.title)
        assertTrue(h.session.submit(V1DirectAction.AnswerRequest(card, CompanionRequestAnswer.ACCEPT)))
        assertEquals(CompanionDirectCommand.Answer(7u, CompanionRequestAnswer.ACCEPT), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.ANSWER))
        assertTrue(h.session.state().requests.isEmpty())
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
        // The device's start for this phone is asked for at once, and begun.
        assertTrue(h.session.poll()); assertEquals(CompanionDirectCommand.ReadStart, h.last.second)
        h.answer(start(CompanionDirectRole.JOIN))
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.JOIN, 482913, peopleNearby = true), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.BEGIN))
        // No second Accept: the review the device reaches is accepted (it checks the other side, SR-6).
        assertTrue(h.session.poll()); assertEquals(CompanionDirectCommand.Review, h.last.second)
        h.answer(reviewed())
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.Accept(CompanionDirectBinding(peer, scope)), h.last.second)
        // I-605: until the device has sent its name inside the chat, the chat has the name on the card.
        h.answer(plainOf(CompanionDirectOperation.ACCEPT))
        h.pollFor<CompanionDirectCommand.Finish>(); h.answer(plainOf(CompanionDirectOperation.FINISH))
        h.pollFor<CompanionDirectCommand.Read>(); h.answer(ready(scope))
        assertEquals("camp a", h.session.state().chats.single().name)
    }

    @Test
    fun acceptStartsTheChatWhileAnOldOneWithThatDeviceIsStillThere() {
        // I-549 (2026-12-26 bench): the asker had ended the chat and removed the contact; this phone still had it.
        val h = Harness()
        val old = ByteArray(32) { (it + 0x11).toByte() }
        h.session.connected()
        while (h.session.waiting) {
            assertTrue(h.session.poll())
            val c = h.last.second
            h.answer(if (c is CompanionDirectCommand.Read) if (c.slot == 0) ready(old) else BleDirectSessionTest.readEmpty(c.slot)
                else BleDirectSessionTest.blocked((c as CompanionDirectCommand.ReadBlocked).slot, null))
        }
        h.pollFor<CompanionDirectCommand.ReadRequest>(40)
        h.answer(request(0, 7u, "camp a"))
        val card = h.session.state().requests.single()
        assertTrue(h.session.submit(V1DirectAction.AnswerRequest(card, CompanionRequestAnswer.ACCEPT)))
        h.answer(plainOf(CompanionDirectOperation.ANSWER))
        h.pollFor<CompanionDirectCommand.ReadStart>()
        h.answer(start(CompanionDirectRole.JOIN))
        h.pollFor<CompanionDirectCommand.Begin>(); h.answer(plainOf(CompanionDirectOperation.BEGIN))
        h.pollFor<CompanionDirectCommand.Review>(); h.answer(reviewed())
        h.pollFor<CompanionDirectCommand.Accept>(); h.answer(plainOf(CompanionDirectOperation.ACCEPT))
        h.pollFor<CompanionDirectCommand.Finish>(); h.answer(plainOf(CompanionDirectOperation.FINISH))
        h.pollFor<CompanionDirectCommand.Read>(); h.answer(ready(scope))
        assertEquals(CompanionDirectBinding(peer, scope), h.session.state().chats.single().binding)
    }

    @Test
    fun notNowSendsTheAnswerAndALaterStartIsNotTaken() {
        // SR-6: Not now and Mute tell the asker nothing (the device sends nothing); a start the person did not
        // accept is never begun by itself.
        val h = Harness()
        h.connect()
        h.showRequest()
        val card = h.session.state().requests.single()
        assertTrue(h.session.submit(V1DirectAction.AnswerRequest(card, CompanionRequestAnswer.NOT_NOW)))
        assertEquals(CompanionDirectCommand.Answer(7u, CompanionRequestAnswer.NOT_NOW), h.last.second)
        h.answer(plainOf(CompanionDirectOperation.ANSWER))
        assertTrue(h.session.state().requests.isEmpty())
        h.pollFor<CompanionDirectCommand.ReadStart>()
        h.answer(start(CompanionDirectRole.JOIN))
        repeat(4) { if (h.session.poll()) assertFalse(h.last.second is CompanionDirectCommand.Begin) else return@repeat
            h.answer(plainOf(h.operation(h.last.second), CompanionDirectStatus.BUSY)) }
    }

    @Test
    fun aCardGoesWhenItsTimeRunsOutOrTheDeviceNoLongerHasIt() {
        val requests = V1ChatRequests { elapsed }
        assertEquals(CompanionDirectCommand.ReadRequest(0), requests.poll())
        assertNull(requests.onResult(CompanionDirectCommand.ReadRequest(0), result(request(0, 7u, "camp a", 60_000))))
        assertEquals(CompanionDirectCommand.ReadRequest(1), requests.poll())
        assertNull(requests.onResult(CompanionDirectCommand.ReadRequest(1), result(request(1, 8u, "Lea", 300_000))))
        assertEquals(listOf("camp a", "Lea"), requests.cards().map { it.name })
        elapsed += 60_000
        assertEquals(listOf("Lea"), requests.cards().map { it.name })
        // Answered after the device let it go: the card goes and the person is told.
        val card = requests.cards().single()
        val answer = checkNotNull(requests.answer(card.requestId, CompanionRequestAnswer.ACCEPT))
        assertEquals(V1ChatRequestText.ENDED,
            requests.onResult(answer, result(plainOf(CompanionDirectOperation.ANSWER, CompanionDirectStatus.STALE))))
        assertTrue(requests.cards().isEmpty())
        assertFalse(requests.accepted)
        // A card no longer shown is never answered.
        assertNull(requests.answer(8u, CompanionRequestAnswer.ACCEPT))
        // Nothing at index 0: every card goes.
        requests.onResult(CompanionDirectCommand.ReadRequest(0), result(request(0, 9u, "Bo")))
        requests.onResult(CompanionDirectCommand.ReadRequest(0),
            result(plainOf(CompanionDirectOperation.REQUESTS, CompanionDirectStatus.BUSY)))
        assertTrue(requests.cards().isEmpty())
        assertEquals(CompanionDirectCommand.ReadRequest(0), requests.poll())
    }

    @Test
    fun anAcceptTheDeviceCannotTakeNowSaysSoAndKeepsTheCard() {
        val requests = V1ChatRequests { elapsed }
        requests.onResult(CompanionDirectCommand.ReadRequest(0), result(request(0, 7u, "camp a")))
        val answer = checkNotNull(requests.answer(7u, CompanionRequestAnswer.ACCEPT))
        assertEquals(V1ChatRequestText.BUSY,
            requests.onResult(answer, result(plainOf(CompanionDirectOperation.ANSWER, CompanionDirectStatus.BUSY))))
        assertEquals(1, requests.cards().size)
        assertFalse(requests.accepted)
        val again = checkNotNull(requests.answer(7u, CompanionRequestAnswer.ACCEPT))
        assertNull(requests.onResult(again, result(plainOf(CompanionDirectOperation.ANSWER))))
        assertTrue(requests.accepted)
        elapsed += V1ChatRequests.ACCEPTED_START_MILLIS
        assertFalse(requests.accepted)
    }

    private var elapsed = 10_000L

    private fun result(bytes: ByteArray) = checkNotNull(CompanionDirectConfigurationCodec.decodeResult(bytes))
    private fun ready(s: ByteArray) = header(8 + 12 + 64, CompanionDirectOperation.READ).also {
        it[9] = CompanionDirectState.READY.wire.toByte()
        ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, 7L)
        peer.copyInto(it, 20); s.copyInto(it, 52)
    }
    private fun reviewed() =
        header(8 + 64, CompanionDirectOperation.REVIEW).also { peer.copyInto(it, 8); scope.copyInto(it, 40) }
    private fun start(role: CompanionDirectRole) = header(8 + 32, CompanionDirectOperation.START).also {
        it[8] = role.wire.toByte(); it[9] = 6; it[10] = 0
        ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putInt(12, 482913).putInt(16, 60_000)
        "camp a".encodeToByteArray().copyInto(it, 20)
    }

    companion object {
        // OTDC 23: index, name size, 2 reserved, request ID, remaining ms, the claimed name (13), 3 reserved.
        fun request(index: Int, id: UInt, name: String, remaining: Int = 300_000) =
            header(8 + 28, CompanionDirectOperation.REQUESTS).also {
                val bytes = name.encodeToByteArray()
                it[8] = index.toByte(); it[9] = bytes.size.toByte()
                ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putInt(12, id.toInt()).putInt(16, remaining)
                bytes.copyInto(it, 20)
            }
    }
}
