package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-271: the OTDC approval operations (16 to 18), against the shared vectors. */
class CompanionApprovalConfigurationTest {
    private val rows: Map<String, ByteArray> by lazy {
        val stream = assertNotNull(javaClass.getResourceAsStream("/companion_direct_configuration_v1.tsv"))
        stream.bufferedReader().readLines().filter { it.isNotBlank() && !it.startsWith("#") }.associate { line ->
            val f = line.split('\t')
            f[0] to f[3].chunked(2).map { it.toInt(16).toByte() }.toByteArray()
        }
    }
    private fun row(name: String) = assertNotNull(rows[name], name)

    private val attempt = ByteArray(16) { (0xa1 + it).toByte() }
    private val local = ByteArray(32) { (0x01 + it).toByte() }
    private val peer = ByteArray(32) { (0x41 + it).toByte() }
    private val value = ByteArray(32) { (0x81 + it).toByte() }
    private val codec = CompanionDirectConfigurationCodec

    @Test
    fun commandsEncodeExactly() {
        assertContentEquals(row("approval-read"), codec.encode(CompanionDirectCommand.ReadApproval))
        assertContentEquals(row("approve"),
            codec.encode(CompanionDirectCommand.Approve(attempt, CompanionApprovalKind.BOARD_PAIR, peer, value)))
        assertContentEquals(row("approve-value-0"),
            codec.encode(CompanionDirectCommand.Approve(attempt, CompanionApprovalKind.BOARD_PAIR, peer, ByteArray(32))))
        assertContentEquals(row("reject"), codec.encode(CompanionDirectCommand.Reject(attempt)))
        // A zero attempt or peer, or a wrong size, is never sent.
        assertNull(codec.encode(CompanionDirectCommand.Approve(ByteArray(16), CompanionApprovalKind.BOARD_PAIR, peer, value)))
        assertNull(codec.encode(CompanionDirectCommand.Approve(attempt, CompanionApprovalKind.BOARD_PAIR, ByteArray(32), value)))
        assertNull(codec.encode(CompanionDirectCommand.Approve(attempt, CompanionApprovalKind.BOARD_PAIR, peer, ByteArray(31))))
        assertNull(codec.encode(CompanionDirectCommand.Reject(ByteArray(16))))
        assertNull(codec.encode(CompanionDirectCommand.Reject(ByteArray(15) { 1 })))
    }

    @Test
    fun anOpenSlotIsReadAndAnsweredWithItsOwnFields() {
        val slot = assertIs<CompanionDirectResult.ApprovalSlot>(codec.decodeResult(row("approval-ok")))
        assertEquals(CompanionApprovalKind.BOARD_PAIR, slot.kind)
        assertEquals(120_000u, slot.remainingMs)
        assertContentEquals(attempt, slot.attempt)
        assertContentEquals(local, slot.local)
        assertContentEquals(peer, slot.peer)
        assertContentEquals(value, slot.value)
        // The answer is built from the card's slot: exactly the bytes the board expects.
        assertContentEquals(row("approve"), codec.encode(slot.approve()))
        assertContentEquals(row("reject"), codec.encode(slot.reject()))
        assertFalse(slot.toString().contains("41"))
        val busy = assertIs<CompanionDirectResult.Plain>(codec.decodeResult(row("approval-busy")))
        assertEquals(CompanionDirectStatus.BUSY, busy.status)
        assertNull(codec.decodeResult(row("approval-ok-empty")))
    }

    @Test
    fun answersAreStatusOnly() {
        for ((name, status) in listOf("approve-ok" to CompanionDirectStatus.OK, "approve-stale" to CompanionDirectStatus.STALE,
            "approve-refused" to CompanionDirectStatus.REFUSED, "approve-expired" to CompanionDirectStatus.EXPIRED,
            "reject-ok" to CompanionDirectStatus.OK, "reject-stale" to CompanionDirectStatus.STALE)) {
            assertEquals(status, assertIs<CompanionDirectResult.Plain>(codec.decodeResult(row(name))).status, name)
        }
        assertNull(codec.decodeResult(row("approve-ok-with-body")))
    }

    @Test
    fun sameSlotIgnoresOnlyTheTimeLeft() {
        val a = assertIs<CompanionDirectResult.ApprovalSlot>(codec.decodeResult(row("approval-ok")))
        val b = assertIs<CompanionDirectResult.ApprovalSlot>(codec.decodeResult(row("approval-remaining-max")))
        assertTrue(a.sameSlot(b))
        val other = assertIs<CompanionDirectResult.ApprovalSlot>(codec.decodeResult(row("approval-value-0")))
        assertFalse(a.sameSlot(other))
    }
}
