package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionApprovalKind
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.MeshTrailDeviceId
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

/** D-271: the phone approves the other device ("Pair two boards"); nothing is pressed on the boards. */
class BleDirectApprovalTest {
    private val attempt = ByteArray(16) { (0xa1 + it).toByte() }
    private val local = ByteArray(32) { (0x01 + it).toByte() }
    private val peer = ByteArray(32) { (0x41 + it).toByte() }

    private class Harness {
        val store = V1DirectChatStore { 1_000L }
        val sent = mutableListOf<Pair<UInt, CompanionDirectCommand>>()
        private var next = 1u
        val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            sent += id to checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); true
        }, {})
        val last get() = sent.last()
        fun answer(payload: ByteArray) = assertTrue(session.receive(last.first, payload))
    }

    private fun slotBytes(remaining: Int = 120_000, a: ByteArray = attempt, kind: Int = 7): ByteArray {
        val out = ByteArray(128)
        "OTDC".encodeToByteArray().copyInto(out); out[4] = 1; out[5] = 16
        a.copyInto(out, 8); out[24] = kind.toByte()
        ByteBuffer.wrap(out).order(ByteOrder.LITTLE_ENDIAN).putInt(28, remaining)
        local.copyInto(out, 32); peer.copyInto(out, 64)
        return out
    }
    private fun plain(op: Int, status: CompanionDirectStatus) =
        "OTDC".encodeToByteArray() + byteArrayOf(1, op.toByte(), status.wire.toByte(), 0)

    @Test
    fun nothingIsAskedUntilAScreenWatches() {
        val h = Harness()
        assertNull(h.session.pollDelayMillis())
        assertFalse(h.session.poll())
        assertTrue(h.session.submit(V1DirectAction.WatchApprovals(true)))
        assertEquals(DIRECT_POLL_FAST_MILLIS, h.session.pollDelayMillis())
        assertTrue(h.session.poll())
        assertEquals(CompanionDirectCommand.ReadApproval, h.last.second)
    }

    @Test
    fun theOpenSlotIsShownAndApprovedExactly() {
        val h = Harness()
        h.session.submit(V1DirectAction.WatchApprovals(true))
        assertTrue(h.session.poll())
        h.answer(slotBytes())
        val slot = assertNotNull(h.session.state().approval)
        assertEquals(CompanionApprovalKind.BOARD_PAIR, slot.kind)
        val lines = assertNotNull(boardPairApprovalLines(slot))
        assertEquals("This device: ${MeshTrailDeviceId.of(local)}", lines.first)
        assertEquals("Other device: ${MeshTrailDeviceId.of(peer)}", lines.second)
        // A later read of the same slot (less time left) keeps the card the person is looking at.
        h.session.poll(); assertTrue(h.session.poll())
        h.answer(slotBytes(remaining = 90_000))
        assertTrue(h.session.state().approval === slot)

        assertTrue(h.session.submit(V1DirectAction.Approve(slot)))
        val approve = assertIs<CompanionDirectCommand.Approve>(h.last.second)
        assertContentEquals(attempt, approve.attempt)
        assertContentEquals(peer, approve.peer)
        assertContentEquals(ByteArray(32), approve.value)
        assertEquals(CompanionApprovalKind.BOARD_PAIR, approve.kind)
        h.answer(plain(17, CompanionDirectStatus.OK))
        assertNull(h.session.state().approval)
        assertNull(h.session.state().notice)
    }

    @Test
    fun aCardThatIsNoLongerTheOpenSlotIsNeverAnswered() {
        val h = Harness()
        h.session.submit(V1DirectAction.WatchApprovals(true))
        h.session.poll(); h.answer(slotBytes())
        val old = assertNotNull(h.session.state().approval)
        h.session.poll(); h.session.poll()
        h.answer(slotBytes(a = ByteArray(16) { 9 }))
        val before = h.sent.size
        assertFalse(h.session.submit(V1DirectAction.Approve(old)))
        assertEquals(before, h.sent.size)
        // No slot open any more: the card goes.
        h.session.poll(); h.session.poll()
        h.answer(plain(16, CompanionDirectStatus.BUSY))
        assertNull(h.session.state().approval)
    }

    @Test
    fun cancelRejectsAndRefusalsAreExplained() {
        val h = Harness()
        h.session.submit(V1DirectAction.WatchApprovals(true))
        h.session.poll(); h.answer(slotBytes())
        val slot = assertNotNull(h.session.state().approval)
        assertTrue(h.session.submit(V1DirectAction.Reject(slot)))
        assertContentEquals(attempt, assertIs<CompanionDirectCommand.Reject>(h.last.second).attempt)
        h.answer(plain(18, CompanionDirectStatus.OK))
        assertNull(h.session.state().approval)

        h.session.poll(); h.session.poll(); h.answer(slotBytes())
        val again = assertNotNull(h.session.state().approval)
        h.session.submit(V1DirectAction.Approve(again))
        h.answer(plain(17, CompanionDirectStatus.EXPIRED))
        assertEquals("The request ran out of time. Start again on both phones.", h.session.state().notice)
    }

    @Test
    fun approvalAnswersDoNotTurnChatsOnOrOff() {
        val h = Harness()
        h.session.submit(V1DirectAction.WatchApprovals(true))
        h.session.poll()
        h.answer(plain(16, CompanionDirectStatus.UNAVAILABLE))
        assertNull(h.store.available)
        h.session.submit(V1DirectAction.WatchApprovals(false))
        assertNull(h.session.state().approval)
        assertNull(h.session.pollDelayMillis())
    }

    @Test
    fun onlyABoardPairingSlotMakesTheCard() {
        val slot = assertIs<CompanionDirectResult.ApprovalSlot>(
            CompanionDirectConfigurationCodec.decodeResult(slotBytes(kind = 1)))
        assertNull(boardPairApprovalLines(slot))
        assertEquals(CompanionDirectOperation.APPROVAL, CompanionDirectOperation.entries.first { it.wire == 16 })
    }
}
