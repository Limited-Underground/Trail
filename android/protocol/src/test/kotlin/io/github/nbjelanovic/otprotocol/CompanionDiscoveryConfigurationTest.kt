package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNotNull
import kotlin.test.assertNull

/** D-271 checkpoint 2: the OTDC people-nearby operations (19 to 25), against the shared vectors. */
class CompanionDiscoveryConfigurationTest {
    private val rows: Map<String, ByteArray> by lazy {
        val stream = assertNotNull(javaClass.getResourceAsStream("/companion_direct_configuration_v1.tsv"))
        stream.bufferedReader().readLines().filter { it.isNotBlank() && !it.startsWith("#") }.associate { line ->
            val f = line.split('\t')
            f[0] to f[3].chunked(2).map { it.toInt(16).toByte() }.toByteArray()
        }
    }
    private fun row(name: String) = assertNotNull(rows[name], name)

    private val probe = byteArrayOf(1, 2, 3, 4)
    private val salt = ByteArray(8) { (0x11 + it).toByte() }
    private val token = ByteArray(10) { (0x21 + it).toByte() }
    private val codec = CompanionDirectConfigurationCodec

    @Test
    fun commandsEncodeToTheDocumentedLayout() {
        val search = assertNotNull(codec.encode(CompanionDirectCommand.Search(CompanionSearchAction.START)))
        assertEquals(12, search.size)
        assertContentEquals(row("search-start"), search)
        assertContentEquals(row("search-stop"), codec.encode(CompanionDirectCommand.Search(CompanionSearchAction.STOP)))
        assertContentEquals(row("heard-0"), codec.encode(CompanionDirectCommand.ReadHeard(0)))
        assertContentEquals(row("heard-15"), codec.encode(CompanionDirectCommand.ReadHeard(15)))
        val ask = assertNotNull(codec.encode(CompanionDirectCommand.Ask(probe, salt, token)))
        assertEquals(32, ask.size)
        assertContentEquals(row("ask"), ask)
        assertContentEquals(row("outgoing"), codec.encode(CompanionDirectCommand.ReadOutgoing))
        assertContentEquals(row("requests-0"), codec.encode(CompanionDirectCommand.ReadRequest(0)))
        assertContentEquals(row("requests-2"), codec.encode(CompanionDirectCommand.ReadRequest(2)))
        val answer = assertNotNull(codec.encode(CompanionDirectCommand.Answer(7u, CompanionRequestAnswer.ACCEPT)))
        assertEquals(16, answer.size)
        assertContentEquals(row("answer-1"), answer)
        assertContentEquals(row("answer-2"), codec.encode(CompanionDirectCommand.Answer(7u, CompanionRequestAnswer.NOT_NOW)))
        assertContentEquals(row("answer-3"), codec.encode(CompanionDirectCommand.Answer(7u, CompanionRequestAnswer.MUTE)))
        assertContentEquals(row("start"), codec.encode(CompanionDirectCommand.ReadStart))
        // The decoder gives back the same commands.
        assertEquals(CompanionDirectCommand.Search(CompanionSearchAction.STOP), codec.decodeCommand(row("search-stop")))
        assertEquals(CompanionDirectCommand.ReadHeard(15), codec.decodeCommand(row("heard-15")))
        assertEquals(CompanionDirectCommand.Ask(probe, salt, token), codec.decodeCommand(row("ask")))
        assertEquals(CompanionDirectCommand.ReadRequest(2), codec.decodeCommand(row("requests-2")))
        assertEquals(CompanionDirectCommand.Answer(7u, CompanionRequestAnswer.MUTE), codec.decodeCommand(row("answer-3")))
        assertEquals(CompanionDirectCommand.ReadOutgoing, codec.decodeCommand(row("outgoing")))
        assertEquals(CompanionDirectCommand.ReadStart, codec.decodeCommand(row("start")))
    }

    @Test
    fun invalidCommandFieldsAreNeverSent() {
        assertNull(codec.encode(CompanionDirectCommand.ReadHeard(16)))
        assertNull(codec.encode(CompanionDirectCommand.ReadHeard(-1)))
        assertNull(codec.encode(CompanionDirectCommand.ReadRequest(3)))
        assertNull(codec.encode(CompanionDirectCommand.ReadRequest(-1)))
        assertNull(codec.encode(CompanionDirectCommand.Answer(0u, CompanionRequestAnswer.ACCEPT)))
        assertNull(codec.encode(CompanionDirectCommand.Ask(probe, salt, ByteArray(10))))
        assertNull(codec.encode(CompanionDirectCommand.Ask(probe, salt, ByteArray(9) { 1 })))
        assertNull(codec.encode(CompanionDirectCommand.Ask(ByteArray(5), salt, token)))
        assertNull(codec.encode(CompanionDirectCommand.Ask(probe, ByteArray(7), token)))
        // A zero probe or salt is a wire-valid commitment; only the token must be set.
        assertNotNull(codec.encode(CompanionDirectCommand.Ask(ByteArray(4), ByteArray(8), token)))
    }

    @Test
    fun heardCarriesTheCommitmentAndTheClaimedName() {
        val heard = assertIs<CompanionDirectResult.Heard>(codec.decodeResult(row("heard-ok")))
        assertEquals(2, heard.index)
        assertEquals(0, heard.flags)
        assertContentEquals(probe, heard.probe)
        assertContentEquals(salt, heard.salt)
        assertContentEquals(token, heard.token)
        assertEquals("Ana", heard.name)
        // Asking uses exactly the card's commitment.
        assertContentEquals(row("ask"), codec.encode(heard.ask()))
        assertFalse("Ana" in heard.toString())
        val long = assertIs<CompanionDirectResult.Heard>(codec.decodeResult(row("heard-ok-long-name")))
        assertEquals(15, long.index)
        assertEquals(1, long.flags)
        assertEquals("Zo\u00eb \u00c5ngstr\u00f6m-\u00dc 1", long.name)
        assertEquals(CompanionDirectStatus.BUSY, assertIs<CompanionDirectResult.Plain>(codec.decodeResult(row("heard-busy"))).status)
        for (bad in listOf("heard-name-0", "heard-name-21", "heard-name-padding", "heard-name-control",
            "heard-name-bad-utf8", "heard-token-0", "heard-index-16", "heard-reserved", "heard-short")) {
            assertNull(codec.decodeResult(row(bad)), bad)
        }
    }

    @Test
    fun outgoingRequestsAndStartCarryTheirFields() {
        assertEquals(CompanionOutgoingState.WAITING,
            assertIs<CompanionDirectResult.Outgoing>(codec.decodeResult(row("outgoing-ok-1"))).state)
        assertEquals(CompanionOutgoingState.ANSWERED,
            assertIs<CompanionDirectResult.Outgoing>(codec.decodeResult(row("outgoing-ok-2"))).state)
        assertEquals(CompanionOutgoingState.NO_ANSWER,
            assertIs<CompanionDirectResult.Outgoing>(codec.decodeResult(row("outgoing-ok-3"))).state)

        assertEquals(CompanionDirectResult.Request(1, 7u, 250_000u, "Eve"), codec.decodeResult(row("requests-ok")))
        val full = assertIs<CompanionDirectResult.Request>(codec.decodeResult(row("requests-ok-13")))
        assertEquals("A".repeat(13), full.name)
        assertEquals(300_000u, full.remainingMs)
        assertContentEquals(row("answer-1"),
            codec.encode(assertIs<CompanionDirectResult.Request>(codec.decodeResult(row("requests-ok"))).answer(CompanionRequestAnswer.ACCEPT)))
        assertFalse("Eve" in full.toString())

        val starts = assertIs<CompanionDirectResult.PairingStart>(codec.decodeResult(row("start-ok-starts")))
        assertEquals(CompanionDirectResult.PairingStart(CompanionDirectRole.START, 481_207, 119_000u, "Bob"), starts)
        assertEquals(CompanionDirectCommand.Begin(CompanionDirectRole.START, 481_207, peopleNearby = true), starts.begin())
        val joins = assertIs<CompanionDirectResult.PairingStart>(codec.decodeResult(row("start-ok-joins")))
        assertEquals(CompanionDirectResult.PairingStart(CompanionDirectRole.JOIN, 1, 120_000u, "Ana"), joins)
        assertFalse("Bob" in starts.toString())

        for (bad in listOf("outgoing-state-0", "outgoing-state-4", "requests-name-14", "requests-id-0",
            "requests-remaining-over", "requests-index-3", "requests-padding", "start-role-0", "start-role-3",
            "start-code-0", "start-code-high", "start-remaining-over", "start-reserved", "search-ok-with-body")) {
            assertNull(codec.decodeResult(row(bad)), bad)
        }
    }
}
