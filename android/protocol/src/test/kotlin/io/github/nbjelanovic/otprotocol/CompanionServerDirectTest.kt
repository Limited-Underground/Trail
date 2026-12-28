package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-426: group operations 29 to 33, judged by the vectors the board is tested with. */
class CompanionServerDirectTest {
    private val codec = CompanionServerDirectCodec
    private val group = 0x0807060504030201uL
    private val tag = 0xa1b2c3d4u
    private val boot = 0x5eed0b07u
    private val text = "Déjà at the gate"
    private val rows = assertNotNull(javaClass.getResourceAsStream("/companion_server_direct_v1.tsv"))
        .bufferedReader().readLines().filter { it.isNotBlank() && !it.startsWith("#") }.map { it.split('\t') }

    private fun hex(value: String) = value.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
    private fun row(name: String) = hex(rows.single { it[0] == name }[3])
    private fun result(name: String) = assertNotNull(codec.decodeResult(row(name)))

    @Test
    fun everySharedVectorIsJudgedAsOnTheBoard() {
        assertEquals(80, rows.size)
        val wrong = rows.filter { (_, type, accepted, bytes) ->
            val taken = if (type == "command") codec.decodeCommand(hex(bytes)) != null else codec.decodeResult(hex(bytes)) != null
            taken != (accepted == "1")
        }.map { it[0] }
        assertEquals(emptyList(), wrong)
    }

    @Test
    fun everyAcceptedCommandIsWrittenByteForByte() {
        rows.filter { it[1] == "command" && it[2] == "1" }.forEach { (name, _, _, bytes) ->
            assertContentEquals(hex(bytes), codec.encode(assertNotNull(codec.decodeCommand(hex(bytes)))), name)
        }
        assertContentEquals(row("send"), codec.encode(CompanionServerDirectCommand.Send(group, tag, text)))
        assertContentEquals(row("read-after"), codec.encode(CompanionServerDirectCommand.Read(boot, 42u)))
    }

    @Test
    fun aCommandTheBoardWouldRefuseIsNotWritten() {
        assertNull(codec.encode(CompanionServerDirectCommand.State(0uL)))
        assertNull(codec.encode(CompanionServerDirectCommand.Send(group, 0u, text)))
        assertNull(codec.encode(CompanionServerDirectCommand.Send(group, tag, "")))
        assertNull(codec.encode(CompanionServerDirectCommand.Send(group, tag, "x".repeat(81))))
        assertNull(codec.encode(CompanionServerDirectCommand.Send(group, tag, "\ud83d")))
        assertNull(codec.encode(CompanionServerDirectCommand.Read(0u, 1u)))
        assertNull(codec.encode(CompanionServerDirectCommand.Delivery(group, tag, 0u)))
    }

    @Test
    fun theFieldsAreReadWhereTheBoardPutsThem() {
        assertEquals(CompanionServerDirectBody.State(group, tag, server = true, on = true, turnedOff = false, canSend = true,
            waiting = 4, lastSent = 9u), result("state-waiting").body)
        assertEquals(CompanionServerDirectBody.Sent(group, tag, 7u), result("send-ok").body)
        assertEquals(CompanionServerDirectBody.Text(boot, 2u, group, tag, 9u, 2, text), result("read-ok-skipped").body)
        assertEquals(CompanionServerDirectBody.Delivery(group, tag, 7u, CompanionServerDirectDelivery.FAILED,
            CompanionServerDirectReason.REMOVED), result("delivery-failed-removed").body)
        assertEquals(CompanionServerDirectStatus.FULL, result("send-full").status)
        assertNull(result("send-full").body)
    }

    @Test
    fun anAnswerIsHeldAgainstItsCommand() {
        val read = result("read-ok")
        val body = read.body as CompanionServerDirectBody.Text
        assertTrue(codec.matches(CompanionServerDirectCommand.Read(body.boot, 1u), read))
        assertFalse(codec.matches(CompanionServerDirectCommand.Read(body.boot, 2u), read))
        // After a restart the serials start again: a lower one is the first answer, not an old one.
        assertTrue(codec.matches(CompanionServerDirectCommand.Read(body.boot + 1u, 42u), read))
        assertTrue(codec.matches(CompanionServerDirectCommand.Send(group, tag, text), result("send-ok")))
        assertFalse(codec.matches(CompanionServerDirectCommand.Send(group, tag + 1u, text), result("send-ok")))
        assertFalse(codec.matches(CompanionServerDirectCommand.State(group + 1u), result("state-open")))
        assertFalse(codec.matches(CompanionServerDirectCommand.Turn(group, true), result("turn-ok-off")))
        assertFalse(codec.matches(CompanionServerDirectCommand.Delivery(group, tag, 8u), result("delivery-waiting")))
        assertFalse(codec.matches(CompanionServerDirectCommand.State(group), result("send-stale")))
    }

    @Test
    fun theFrameCarriesThemOnlyWhenValidAndOtherGroupPayloadsStayApart() {
        fun frame(kind: Int, bytes: ByteArray) = CompanionConfigurationCodec.encodeFrame(
            CompanionConfigurationFrame(kind, 7u, 1u, bytes, CompanionPublicProfileCodec.PROFILE))
        assertNotNull(frame(CompanionGroupConfigurationCodec.REQUEST_KIND, row("send")))
        assertNull(frame(CompanionGroupConfigurationCodec.REQUEST_KIND, row("send-81")))
        assertNotNull(frame(CompanionGroupConfigurationCodec.RESPONSE_KIND, row("read-ok-80")))
        assertNull(frame(CompanionGroupConfigurationCodec.RESPONSE_KIND, row("read-boot-0")))
        assertFalse(codec.owns(CompanionGroupConfigurationCodec.discover()))
        assertNull(CompanionGroupConfigurationCodec.decodeResult(row("state-open")))
    }

    @Test
    fun aNormalAppDoesNotSayItHasThem() {
        assertEquals(21, CompanionFeature.SERVER_DIRECT.bit)
        assertEquals(0uL, CompanionFeature.ALL and CompanionFeature.SERVER_DIRECT.mask)
        assertEquals(0uL, CompanionFeature.BEFORE_VERSION_CHECK and CompanionFeature.SERVER_DIRECT.mask)
    }
}
