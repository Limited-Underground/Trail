package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class CompanionDirectConfigurationTest {
    private data class Row(val name: String, val type: String, val accepted: Boolean, val bytes: ByteArray)

    private val rows: List<Row> by lazy { read("companion_direct_configuration_v1.tsv") }

    private fun read(file: String): List<Row> {
        val stream = assertNotNull(javaClass.getResourceAsStream("/$file"), file)
        return stream.bufferedReader().readLines().filter { it.isNotBlank() && !it.startsWith("#") }.map { line ->
            val f = line.split('\t')
            Row(f[0], f[1], f[2] == "1", f[3].chunked(2).map { it.toInt(16).toByte() }.toByteArray())
        }
    }

    private fun row(name: String) = rows.single { it.name == name }.bytes

    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val scope = ByteArray(32) { (it + 0x41).toByte() }
    private val binding = CompanionDirectBinding(peer, scope)

    @Test
    fun sharedVectorsMatchTheBoardCodec() {
        assertTrue(rows.size >= 115)
        // I-538 and I-539 have files of their own.
        val ended = read("companion_direct_ended_chat_v1.tsv").also { assertTrue(it.size >= 22) }
        val proof = read("companion_direct_code_proof_v1.tsv").also { assertTrue(it.size >= 26) }
        for (r in rows + ended + proof) {
            when (r.type) {
                "command" -> {
                    val decoded = CompanionDirectConfigurationCodec.decodeCommand(r.bytes)
                    assertEquals(r.accepted, decoded != null, r.name)
                    if (decoded != null) {
                        assertContentEquals(r.bytes, CompanionDirectConfigurationCodec.encode(decoded), r.name)
                    }
                }
                "result" -> assertEquals(r.accepted, CompanionDirectConfigurationCodec.decodeResult(r.bytes) != null, r.name)
                else -> error("unknown row type ${r.type}")
            }
        }
    }

    @Test
    fun commandsEncodeExactly() {
        val codec = CompanionDirectConfigurationCodec
        assertContentEquals(row("begin-start"), codec.encode(CompanionDirectCommand.Begin(CompanionDirectRole.START, 123456)))
        // D-271: a begin for a people-nearby start is role 3 (start) or 4 (join).
        assertContentEquals(row("begin-people-start"),
            codec.encode(CompanionDirectCommand.Begin(CompanionDirectRole.START, 123456, peopleNearby = true)))
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.JOIN, 999999, peopleNearby = true),
            codec.decodeCommand(row("begin-people-join")))
        assertContentEquals(row("accept"), codec.encode(CompanionDirectCommand.Accept(binding)))
        assertContentEquals(row("finish"), codec.encode(CompanionDirectCommand.Finish(binding)))
        assertContentEquals(row("block"), codec.encode(CompanionDirectCommand.Block(binding)))
        assertContentEquals(row("unblock"), codec.encode(CompanionDirectCommand.Unblock(peer)))
        assertContentEquals(
            row("send"),
            codec.encode(CompanionDirectCommand.Send(CompanionDirectText(3, 0x0807060504030201uL, 0x0a0b0c0du, "Meet at the ridge"))),
        )
        // The phone's polls: slot, generation and the cursor or message id, no text.
        assertContentEquals(row("received-poll"), codec.encode(CompanionDirectCommand.PollReceived(5, 0x0807060504030201uL, 0x4du)))
        assertContentEquals(row("delivery-poll"), codec.encode(CompanionDirectCommand.PollDelivery(5, 0x0807060504030201uL, 0x4du)))
        assertContentEquals(row("location-poll"), codec.encode(CompanionDirectCommand.PollLocation(5, 0x0807060504030201uL)))
        assertEquals(CompanionDirectCommand.PollLocation(5, 0x0807060504030201uL), codec.decodeCommand(row("location-poll")))
        // I-213: collected names a phone text id (the sender's) in the poll layout.
        assertContentEquals(row("collected"), codec.encode(CompanionDirectCommand.Collected(5, 0x0807060504030201uL, 0x4du)))
        assertContentEquals(
            row("collected-max-id"),
            codec.encode(CompanionDirectCommand.Collected(5, 0x0807060504030201uL, 0x7fffffffu)),
        )
        assertEquals(CompanionDirectCommand.Collected(5, 0x0807060504030201uL, 0x4du), codec.decodeCommand(row("collected")))
        assertNull(codec.encode(CompanionDirectCommand.Collected(5, 1uL, 0u)))
        assertNull(codec.encode(CompanionDirectCommand.Collected(5, 1uL, 0x8000_0001u)))
        assertNull(codec.encode(CompanionDirectCommand.Collected(8, 1uL, 1u)))
        assertNull(codec.encode(CompanionDirectCommand.Collected(5, 0uL, 1u)))
        assertNull(codec.encode(CompanionDirectCommand.PollLocation(8, 1uL)))
        assertNull(codec.encode(CompanionDirectCommand.PollLocation(0, 0uL)))
        assertNull(codec.encode(CompanionDirectCommand.PollDelivery(5, 1uL, 0u)))
        assertNull(codec.encode(CompanionDirectCommand.PollReceived(8, 1uL, 0u)))
        assertNull(codec.encode(CompanionDirectCommand.PollReceived(0, 0uL, 0u)))
        assertNull(codec.encode(CompanionDirectCommand.Begin(CompanionDirectRole.JOIN, 0)))
        assertNull(codec.encode(CompanionDirectCommand.Read(8)))
        assertNull(codec.encode(CompanionDirectCommand.Accept(CompanionDirectBinding(peer, ByteArray(32)))))
        // I-563: the urgent form has its own number and the same body.
        val urgent = CompanionDirectCommand.SendFirst(CompanionDirectText(3, 0x0807060504030201uL, 0x0a0b0c0du, "Meet at the ridge"))
        assertContentEquals(row("send-first"), codec.encode(urgent))
        val decoded = codec.decodeCommand(row("send-first")) as CompanionDirectCommand.SendFirst
        assertContentEquals(row("send-first"), codec.encode(decoded))
        assertEquals(0uL, CompanionFeature.BEFORE_VERSION_CHECK and CompanionFeature.SEND_FIRST.mask)
        assertNull(codec.encode(CompanionDirectCommand.Send(CompanionDirectText(0, 1uL, 1u, ""))))
        assertNull(codec.encode(CompanionDirectCommand.Send(CompanionDirectText(0, 1uL, 1u, "x".repeat(91)))))
        assertNull(codec.encode(CompanionDirectCommand.Send(CompanionDirectText(0, 0uL, 1u, "hi"))))
        // 30 three-byte characters fit; 31 do not.
        assertNotNull(codec.encode(CompanionDirectCommand.Send(CompanionDirectText(0, 1uL, 1u, "€".repeat(30)))))
        assertNull(codec.encode(CompanionDirectCommand.Send(CompanionDirectText(0, 1uL, 1u, "€".repeat(31)))))
    }

    @Test
    fun resultsCarryTheBoardFields() {
        val codec = CompanionDirectConfigurationCodec
        assertEquals(binding, assertIs<CompanionDirectResult.Reviewed>(codec.decodeResult(row("review-ok"))).binding)
        val ready = assertIs<CompanionDirectResult.Conversation>(codec.decodeResult(row("read-ready")))
        assertEquals(2, ready.slot)
        assertEquals(CompanionDirectState.READY, ready.state)
        assertEquals(0x0807060504030201uL, ready.generation)
        assertEquals(binding, ready.binding)
        assertNull(ready.peerName)  // a board on older firmware, or no name held yet
        val empty = assertIs<CompanionDirectResult.Conversation>(codec.decodeResult(row("read-empty")))
        assertNull(empty.binding)
        // D-287: the other device's own name follows the binding on an accepted or Ready chat.
        val named = assertIs<CompanionDirectResult.Conversation>(codec.decodeResult(row("read-ready-name")))
        assertEquals("Ana", named.peerName)
        assertEquals(binding, named.binding)
        assertEquals(0x0807060504030201uL, named.generation)
        assertEquals("Ana", assertIs<CompanionDirectResult.Conversation>(codec.decodeResult(row("read-accepted-name"))).peerName)
        assertEquals("Zoë Ж", assertIs<CompanionDirectResult.Conversation>(codec.decodeResult(row("read-ready-name-utf8"))).peerName)
        assertEquals("x".repeat(44), assertIs<CompanionDirectResult.Conversation>(codec.decodeResult(row("read-ready-name-44"))).peerName)
        assertEquals(44, CompanionDirectConfigurationCodec.PEER_NAME_BYTES)
        for (name in listOf("read-ready-name-45", "read-name-size-short", "read-name-size-long", "read-name-reserved",
                "read-waiting-name", "read-ending-name", "read-name-control", "read-name-bad-utf8")) {
            assertNull(codec.decodeResult(row(name)), name)
        }
        // A name is never written to a log.
        assertTrue("Ana" !in named.toString())
        // Short reads never reach past their end.
        for (size in 8..11) assertNull(codec.decodeResult(row("read-ready").copyOf(size)))
        val busy = assertIs<CompanionDirectResult.Plain>(codec.decodeResult(row("finish-busy")))
        assertEquals(CompanionDirectOperation.FINISH, busy.operation)
        assertEquals(CompanionDirectStatus.BUSY, busy.status)
        val received = assertIs<CompanionDirectResult.Received>(codec.decodeResult(row("received")))
        assertEquals("Meet at the ridge", received.text.text)
        assertEquals(77u, received.text.messageId)
        assertEquals(0x0a0b0c0du, received.senderId)
        assertEquals(0x7fffffffu, assertIs<CompanionDirectResult.Received>(codec.decodeResult(row("received-sender-max"))).senderId)
        assertNull(codec.decodeResult(row("received-sender-0")))
        assertNull(codec.decodeResult(row("received-sender-top-bit")))
        val collected = assertIs<CompanionDirectResult.Delivery>(codec.decodeResult(row("delivery-collected")))
        assertEquals(CompanionDirectDelivery.COLLECTED, collected.phase)
        val held = assertIs<CompanionDirectResult.Plain>(codec.decodeResult(row("collected-ok")))
        assertEquals(CompanionDirectOperation.COLLECTED, held.operation)
        assertEquals(CompanionDirectStatus.OK, held.status)
        assertEquals(CompanionDirectStatus.BUSY, assertIs<CompanionDirectResult.Plain>(codec.decodeResult(row("collected-busy"))).status)
        assertNull(codec.decodeResult(row("collected-ok-with-body")))
        val delivered = assertIs<CompanionDirectResult.Delivery>(codec.decodeResult(row("delivery-delivered")))
        assertEquals(CompanionDirectDelivery.DELIVERED, delivered.phase)
        assertEquals(5, delivered.slot)
        val nothing = assertIs<CompanionDirectResult.Plain>(codec.decodeResult(row("received-status")))
        assertEquals(CompanionDirectOperation.RECEIVED, nothing.operation)
        assertEquals(CompanionDirectStatus.BUSY, nothing.status)
        assertNull(codec.decodeResult(row("received-ok-without-text")))
    }

    @Test
    fun locationResultsCarryThePinAndStayRedacted() {
        val codec = CompanionDirectConfigurationCodec
        val current = assertIs<CompanionDirectResult.Location>(codec.decodeResult(row("location-current")))
        assertEquals(
            CompanionDirectResult.Location(5, 0x0807060504030201uL, true, 42u, 515074, -1278),
            current,
        )
        val stale = assertIs<CompanionDirectResult.Location>(codec.decodeResult(row("location-stale")))
        assertEquals(false, stale.current)
        assertEquals(900u, stale.ageSeconds)
        assertEquals(-337000, stale.latitudeE4)
        assertEquals(1512000, stale.longitudeE4)
        val none = assertIs<CompanionDirectResult.Plain>(codec.decodeResult(row("location-busy")))
        assertEquals(CompanionDirectOperation.LOCATION, none.operation)
        assertEquals(CompanionDirectStatus.BUSY, none.status)
        assertNull(codec.decodeResult(row("location-ok-without-body")))
        val text = current.toString()
        assertTrue("515074" !in text && "1278" !in text && "42" !in text, text)
    }

    @Test
    fun receivedTextMustBeUtf8() {
        val bytes = row("received").copyOf()
        bytes[bytes.size - 1] = 0xff.toByte()
        assertNull(CompanionDirectConfigurationCodec.decodeResult(bytes))
    }

    @Test
    fun checkCodeAndLogsStayRedacted() {
        assertEquals("T9ZJ 6GH3 W2SK F2G6", binding.peerCheckCode())
        assertEquals("CompanionDirectBinding(redacted)", binding.toString())
        assertTrue("Meet" !in CompanionDirectText(0, 1uL, 1u, "Meet").toString())
    }

    @Test
    fun d295RemoveContactsOnlyAndD296Again() {
        val codec = CompanionDirectConfigurationCodec
        assertContentEquals(row("forget"), codec.encode(CompanionDirectCommand.Forget(peer)))
        assertEquals(CompanionDirectCommand.Forget(peer), codec.decodeCommand(row("forget")))
        assertNull(codec.encode(CompanionDirectCommand.Forget(ByteArray(32))))
        assertContentEquals(row("contacts-only-on"),
            codec.encode(CompanionDirectCommand.ContactsOnly(CompanionContactsOnlyAction.ON)))
        assertContentEquals(row("contacts-only-read"),
            codec.encode(CompanionDirectCommand.ContactsOnly(CompanionContactsOnlyAction.READ)))
        assertEquals(CompanionDirectResult.ContactsOnly(true), codec.decodeResult(row("contacts-only-ok-on")))
        assertEquals(CompanionDirectResult.ContactsOnly(false), codec.decodeResult(row("contacts-only-ok-off")))
        // D-296: start again with a contact, by its key alone.
        assertContentEquals(row("again"), codec.encode(CompanionDirectCommand.Again(peer)))
        assertEquals(CompanionDirectCommand.Again(peer), codec.decodeCommand(row("again")))
        assertNull(codec.encode(CompanionDirectCommand.Again(ByteArray(32))))
        assertNull(codec.decodeCommand(row("ask-byte-22")))
        val start = assertIs<CompanionDirectResult.PairingStart>(codec.decodeResult(row("start-again")))
        assertTrue(start.again)
        val asker = assertIs<CompanionDirectResult.PairingStart>(codec.decodeResult(row("start-again-asker")))
        assertTrue(asker.again)
        assertEquals("", asker.name)
        assertNull(codec.decodeResult(row("start-nameless")))
        assertNull(codec.decodeResult(row("read-state-5")))
        assertEquals(false, assertIs<CompanionDirectResult.PairingStart>(codec.decodeResult(row("start-ok-starts"))).again)
        assertEquals("Forget(redacted)", CompanionDirectCommand.Forget(peer).toString())
        assertEquals("Again(redacted)", CompanionDirectCommand.Again(peer).toString())
        // D-309 (I-340): block by key.
        assertContentEquals(row("block-key"), codec.encode(CompanionDirectCommand.BlockKey(peer)))
        assertEquals(CompanionDirectCommand.BlockKey(peer), codec.decodeCommand(row("block-key")))
        assertNull(codec.encode(CompanionDirectCommand.BlockKey(ByteArray(32))))
        assertNull(codec.decodeCommand(row("block-key-binding")))
        assertEquals("BlockKey(redacted)", CompanionDirectCommand.BlockKey(peer).toString())
    }
}
