package io.github.nbjelanovic.otclient

import kotlin.test.*

class AndroidGattCommandQueueTest {
    private class Fixture {
        val gate = AndroidGattOperationGate()
        val queue = AndroidGattCommandQueue(gate, 8)
        val sent = mutableListOf<ByteArray>()
        var accepted = true
        val write: (ByteArray) -> Boolean = { sent += it.copyOf(); accepted }
        init {
            check(gate.beginConnection()); check(gate.beginDiscovery()); check(gate.acceptProfile())
            check(gate.beginMtuRequest()); check(gate.acceptMtu())
            check(gate.beginProtocolInfoRead()); check(gate.acceptProtocolInfo())
            check(gate.beginIndicationSubscription()); check(gate.acceptIndicationSubscription())
        }
    }

    // #581 bench (2026-12-21): a board on today's main refuses the version check ("selected command refused kind=0x0d
    // reason=3"), answering the write with ATT Insufficient Authorization. That write alone is refused, the queue goes
    // on, and the link stays up; the same error on any other command still fails the link.
    @Test fun aRefusedVersionCheckWriteIsAnOlderDeviceNotAFailedLink() {
        val gate = AndroidGattOperationGate()
        val queue = AndroidGattCommandQueue(gate)
        check(gate.beginConnection()); check(gate.beginDiscovery()); check(gate.acceptProfile())
        check(gate.beginMtuRequest()); check(gate.acceptMtu())
        check(gate.beginProtocolInfoRead()); check(gate.acceptProtocolInfo())
        check(gate.beginIndicationSubscription()); check(gate.acceptIndicationSubscription())
        val sent = mutableListOf<ByteArray>()
        val write: (ByteArray) -> Boolean = { sent += it.copyOf(); true }
        fun frame(kind: Int, payload: ByteArray) = checkNotNull(io.github.nbjelanovic.otprotocol.CompanionConfigurationCodec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(kind, 17u, 1u, payload,
                io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.PROFILE)))
        val check = frame(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.REQUEST_KIND,
            checkNotNull(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.encodeRequest()))
        assertTrue(queue.submit(check, write))
        assertTrue(queue.inFlightVersionCheck)
        val refusal = ANDROID_GATT_INSUFFICIENT_AUTHORIZATION_STATUS
        assertTrue(AndroidVersionCheckRefusalPolicy.refused(refusal, queue.inFlightVersionCheck, true, false))
        assertTrue(AndroidVersionCheckRefusalPolicy.refused(0x80, queue.inFlightVersionCheck, true, false), "any reason")
        assertFalse(AndroidVersionCheckRefusalPolicy.refused(ANDROID_GATT_SUCCESS_STATUS, queue.inFlightVersionCheck, true, false))
        assertFalse(AndroidVersionCheckRefusalPolicy.refused(refusal, queue.inFlightVersionCheck, false, false))
        assertFalse(AndroidVersionCheckRefusalPolicy.refused(refusal, queue.inFlightVersionCheck, true, true))
        // The refused write is acknowledged: the next command goes.
        assertTrue(queue.acknowledge(write))
        assertEquals(AndroidGattStage.READY, gate.stage)
        val name = frame(4, checkNotNull(io.github.nbjelanovic.otprotocol.CompanionNamePayloadCodec.encode(
            io.github.nbjelanovic.otprotocol.CompanionNamePayload(io.github.nbjelanovic.otprotocol.CompanionNameKind.READ, 0u, ""))))
        assertTrue(queue.submit(name, write))
        assertFalse(queue.inFlightVersionCheck)
        assertFalse(AndroidVersionCheckRefusalPolicy.refused(refusal, queue.inFlightVersionCheck, true, false))
        // OT-0632: ATT 0x06 on any other command is "not supported"; 0x08 keeps its meaning.
        assertTrue(AndroidUnsupportedCommandPolicy.refused(ANDROID_GATT_REQUEST_NOT_SUPPORTED_STATUS, queue.inFlightVersionCheck, true, false))
        assertFalse(AndroidUnsupportedCommandPolicy.refused(refusal, queue.inFlightVersionCheck, true, false))
        assertFalse(AndroidUnsupportedCommandPolicy.refused(ANDROID_GATT_REQUEST_NOT_SUPPORTED_STATUS, queue.inFlightVersionCheck, false, false))
        assertFalse(AndroidUnsupportedCommandPolicy.refused(ANDROID_GATT_REQUEST_NOT_SUPPORTED_STATUS, queue.inFlightVersionCheck, true, true))
        assertFalse(AndroidUnsupportedCommandPolicy.refused(ANDROID_GATT_REQUEST_NOT_SUPPORTED_STATUS, true, true, false), "the version check has its own path")
    }

    @Test fun indicationBeforeWriteCallbackQueuesOneOwnedSuccessorAndDrainsOnce() {
        val f = Fixture()
        assertTrue(f.queue.submit(byteArrayOf(1), f.write))
        assertTrue(f.gate.acceptsStreamIndication())
        val successor = byteArrayOf(2)
        assertTrue(f.queue.submit(successor, f.write))
        successor[0] = 99
        assertTrue(f.queue.hasQueued)
        assertFalse(f.queue.submit(byteArrayOf(3), f.write))
        assertEquals(1, f.sent.size)
        assertTrue(f.queue.acknowledge(f.write))
        assertContentEquals(byteArrayOf(2), f.sent.last())
        assertFalse(f.queue.hasQueued)
        assertEquals(AndroidGattStage.COMMAND_WRITE_PENDING, f.gate.stage)
        assertTrue(f.queue.acknowledge(f.write))
        assertEquals(AndroidGattStage.READY, f.gate.stage)
        assertEquals(2, f.sent.size)
    }

    @Test fun writeCallbackBeforeIndicationAllowsImmediateSuccessor() {
        val f = Fixture()
        assertTrue(f.queue.submit(byteArrayOf(1), f.write))
        assertTrue(f.queue.acknowledge(f.write))
        assertTrue(f.queue.submit(byteArrayOf(2), f.write))
        assertEquals(2, f.sent.size)
        assertFalse(f.queue.hasQueued)
    }

    @Test fun immediateOnlyCommandNeverEntersTheDeferredQueue() {
        val f = Fixture()
        assertTrue(f.queue.canWriteImmediately)
        assertTrue(f.queue.submit(byteArrayOf(1), f.write))
        assertFalse(f.queue.canWriteImmediately)
        assertFalse(f.queue.submit(byteArrayOf(2), allowQueue = false, write = f.write))
        assertFalse(f.queue.hasQueued)
        assertTrue(f.queue.acknowledge(f.write))
        assertEquals(1, f.sent.size)
        assertTrue(f.queue.canWriteImmediately)
        assertTrue(f.queue.submit(byteArrayOf(3), allowQueue = false, write = f.write))
        assertContentEquals(byteArrayOf(3), f.sent.last())
    }

    @Test fun closeOrExpiryDiscardsQueuedBytesAndCannotReplay() {
        val f = Fixture()
        f.queue.submit(byteArrayOf(1), f.write)
        f.queue.submit(byteArrayOf(2), f.write)
        f.queue.close()
        assertFalse(f.queue.hasQueued)
        assertFalse(f.queue.acknowledge(f.write))
        assertFalse(f.queue.submit(byteArrayOf(3), f.write))
        assertEquals(1, f.sent.size)
        assertEquals(AndroidGattStage.CLOSED, f.gate.stage)
    }

    @Test fun uncertainDeferredWriteClosesWithoutReplay() {
        val f = Fixture()
        f.queue.submit(byteArrayOf(1), f.write)
        f.queue.submit(byteArrayOf(2), f.write)
        f.accepted = false
        assertFalse(f.queue.acknowledge(f.write))
        f.accepted = true
        assertFalse(f.queue.acknowledge(f.write))
        assertFalse(f.queue.submit(byteArrayOf(2), f.write))
        assertEquals(2, f.sent.size)
        assertFalse(f.queue.hasQueued)
    }

    @Test fun invalidLengthOrStageDoesNotStartOrReplaceAWrite() {
        val f = Fixture()
        assertFalse(f.queue.submit(byteArrayOf(), f.write))
        assertFalse(f.queue.submit(ByteArray(9), f.write))
        assertEquals(AndroidGattStage.READY, f.gate.stage)
        assertTrue(f.queue.submit(ByteArray(8) { 1 }, f.write))
        assertFalse(f.queue.submit(ByteArray(9), f.write))
        assertFalse(f.queue.hasQueued)
        val unopened = AndroidGattCommandQueue(AndroidGattOperationGate())
        assertFalse(unopened.submit(byteArrayOf(1), f.write))
        assertEquals(1, f.sent.size)
    }

    @Test fun duplicateAcknowledgementAndUncertainInitialWriteFailClosed() {
        val f = Fixture()
        assertFalse(f.queue.acknowledge(f.write))
        assertFalse(f.queue.submit(byteArrayOf(1), f.write))
        assertTrue(f.sent.isEmpty())
        val g = Fixture(); g.accepted = false
        assertFalse(g.queue.submit(byteArrayOf(1), g.write))
        assertFalse(g.queue.acknowledge(g.write))
        assertEquals(1, g.sent.size)
    }
}
