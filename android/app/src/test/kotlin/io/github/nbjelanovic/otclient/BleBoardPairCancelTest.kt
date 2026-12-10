package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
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
 * I-267: a "Pair two devices" attempt cancelled on this phone. The runtime answers the device's approval
 * request with Reject by itself, with no screen open, until the device takes it or the window ends.
 */
class BleBoardPairCancelTest {
    private val attempt = ByteArray(16) { (0xa1 + it).toByte() }
    private val local = ByteArray(32) { (0x01 + it).toByte() }
    private val peer = ByteArray(32) { (0x41 + it).toByte() }

    private class Harness {
        var clock = 10_000L
        val store = V1DirectChatStore { 1_000L }.also { it.elapsedMillis = { clock } }
        val sent = mutableListOf<Pair<UInt, CompanionDirectCommand>>()
        private var next = 1u
        val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            sent += id to checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); true
        }, {})
        val last get() = sent.last()
        fun answer(payload: ByteArray) = assertTrue(session.receive(last.first, payload))
        /** Polls until something is sent, as the runtime's timer does. */
        fun nextCommand(): CompanionDirectCommand {
            repeat(4) { if (session.poll()) return last.second }
            error("nothing sent")
        }
    }

    private val cancel = V1BoardPairCancel(exchangeId = 41, sessionNonce = 77, deadlineMillis = 310_000L)

    private fun slotBytes(): ByteArray {
        val out = ByteArray(128)
        "OTDC".encodeToByteArray().copyInto(out); out[4] = 1; out[5] = 16
        attempt.copyInto(out, 8); out[24] = 7
        ByteBuffer.wrap(out).order(ByteOrder.LITTLE_ENDIAN).putInt(28, 120_000)
        local.copyInto(out, 32); peer.copyInto(out, 64)
        return out
    }
    private fun plain(op: Int, status: CompanionDirectStatus) =
        "OTDC".encodeToByteArray() + byteArrayOf(1, op.toByte(), status.wire.toByte(), 0)

    @Test
    fun withNoScreenOpenTheRequestIsRejectedAndRetriedUntilTheDeviceTakesIt() {
        val h = Harness()
        assertNull(h.session.pollDelayMillis())
        assertTrue(h.session.submit(V1DirectAction.CancelBoardPair(cancel)))
        assertEquals(cancel, h.session.state().boardPairCancel)
        // No screen watches approvals, yet the runtime keeps asking.
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())

        // The devices find each other: the request is read, never shown, and answered Reject.
        assertEquals(CompanionDirectCommand.ReadApproval, h.nextCommand())
        h.answer(slotBytes())
        assertNull(h.session.state().approval)
        // The device refuses the Reject again and again (lane trouble on its side): the phone keeps answering.
        repeat(12) {
            val reject = assertIs<CompanionDirectCommand.Reject>(h.nextCommand())
            assertContentEquals(attempt, reject.attempt)
            h.answer(plain(18, CompanionDirectStatus.REFUSED))
            h.clock += 1_000
            assertEquals(CompanionDirectCommand.ReadApproval, h.nextCommand())
            h.answer(slotBytes())
        }
        assertFalse(h.sent.any { it.second is CompanionDirectCommand.Approve })
        assertIs<CompanionDirectCommand.Reject>(h.nextCommand())
        h.answer(plain(18, CompanionDirectStatus.OK))
        assertEquals(cancel.copy(rejected = true), h.session.state().boardPairCancel)
        // Done: nothing more to ask for this attempt.
        assertNull(h.session.pollDelayMillis())
    }

    @Test
    fun theRuntimeStopsAtTheEndOfThePairingWindow() {
        val h = Harness()
        h.session.submit(V1DirectAction.CancelBoardPair(cancel))
        assertEquals(CompanionDirectCommand.ReadApproval, h.nextCommand())
        h.answer(plain(16, CompanionDirectStatus.BUSY))
        h.clock = cancel.deadlineMillis
        assertNull(h.session.pollDelayMillis())
        val before = h.sent.size
        repeat(4) { assertFalse(h.session.poll()) }
        assertEquals(before, h.sent.size)
    }

    @Test
    fun aNewPairingRequestIsNeverAnsweredByAnEarlierCancel() {
        val h = Harness()
        h.session.submit(V1DirectAction.CancelBoardPair(cancel))
        h.store.boardPairStarted()
        assertNull(h.session.state().boardPairCancel)
        assertNull(h.session.pollDelayMillis())
        // A screen watching the new attempt shows its request as a card again.
        h.session.submit(V1DirectAction.WatchApprovals(true))
        assertEquals(CompanionDirectCommand.ReadApproval, h.nextCommand())
        h.answer(slotBytes())
        assertContentEquals(attempt, h.session.state().approval?.attempt)
        assertFalse(h.session.poll() && h.last.second is CompanionDirectCommand.Reject)
    }

    @Test
    fun aCancelIsTakenEvenWhileThePersonsLastRequestIsStillOnItsWay() {
        val h = Harness()
        h.session.submit(V1DirectAction.WatchApprovals(true))
        assertTrue(h.session.poll())
        // A request is pending; Cancel is still kept, and the poll answers once the lane is free.
        assertTrue(h.session.submit(V1DirectAction.CancelBoardPair(cancel)))
        assertEquals(cancel, h.store.boardPairCancel)
        h.answer(slotBytes())
        assertNull(h.session.state().approval)
        assertIs<CompanionDirectCommand.Reject>(h.nextCommand())
    }
}
