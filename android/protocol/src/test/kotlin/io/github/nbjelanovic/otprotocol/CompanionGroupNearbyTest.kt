package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-398, D-400: group operations 20 to 28, judged by the vectors the board is tested with. */
class CompanionGroupNearbyTest {
    private val codec = CompanionGroupNearbyCodec
    private val token = CompanionGroupNearbyToken(ByteArray(10) { (0x31 + it).toByte() })
    private val rows = assertNotNull(javaClass.getResourceAsStream("/companion_group_nearby_v1.tsv"))
        .bufferedReader().readLines().filter { it.isNotBlank() && !it.startsWith("#") }.map { it.split('\t') }

    private fun hex(value: String) = value.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
    private fun row(name: String) = hex(rows.single { it[0] == name }[3])
    private fun result(name: String) = assertNotNull(codec.decodeResult(row(name)), name)

    @Test
    fun everySharedVectorIsJudgedAsOnTheBoard() {
        assertEquals(99, rows.size)
        val wrong = rows.filter { (_, type, accepted, bytes) ->
            val taken = if (type == "command") codec.decodeCommand(hex(bytes)) != null else codec.decodeResult(hex(bytes)) != null
            taken != (accepted == "1")
        }.map { it[0] }
        assertEquals(emptyList(), wrong)
    }

    @Test
    fun everyAcceptedCommandIsWrittenByteForByte() {
        rows.filter { it[1] == "command" && it[2] == "1" }.forEach { (name, _, _, bytes) ->
            assertContentEquals(hex(bytes), codec.encode(assertNotNull(codec.decodeCommand(hex(bytes)), name)), name)
        }
        assertContentEquals(row("ask"), codec.encode(CompanionGroupNearbyCommand.Ask(token)))
        assertContentEquals(row("search-start"), codec.encode(CompanionGroupNearbyCommand.Search(true)))
    }

    @Test
    fun aCommandTheBoardWouldRefuseIsNotWritten() {
        assertNull(codec.encode(CompanionGroupNearbyCommand.Discoverable(0uL, CompanionGroupNearbyAction.ON)))
        assertNull(codec.encode(CompanionGroupNearbyCommand.Approve(1uL, "x".repeat(33))))
        assertNull(codec.encode(CompanionGroupNearbyCommand.Approve(1uL, "\ud83d")))
        assertNull(codec.encode(CompanionGroupNearbyCommand.Approve(0uL)))
        assertNull(codec.encode(CompanionGroupNearbyCommand.Deny(0uL)))
    }

    @Test
    fun theFieldsAreReadWhereTheBoardPutsThem() {
        val group = assertNotNull((result("found-ok").body as CompanionGroupNearbyBody.Found).group)
        assertEquals(token, group.token)
        assertEquals(1, group.locationRule)
        assertNull((result("found-ok-none").body as CompanionGroupNearbyBody.Found).group)
        val code = result("ask-code").body as CompanionGroupNearbyBody.Ask
        assertEquals(CompanionGroupAskState.CODE_READY, code.state)
        assertEquals("K742", code.code)
        val joining = result("ask-joining").body as CompanionGroupNearbyBody.Ask
        assertEquals(CompanionGroupAskState.JOINING, joining.state)
        assertTrue(joining.groupId != 0uL)
        val request = assertNotNull((result("request-ok").body as CompanionGroupNearbyBody.Waiting).request)
        assertEquals("K742", request.code)
        assertEquals(252, request.secondsLeft)
        assertFalse(request.removedBefore)
        assertTrue(assertNotNull((result("request-ok-removed").body as CompanionGroupNearbyBody.Waiting).request).removedBefore)
        assertTrue(assertNotNull((result("request-ok-member").body as CompanionGroupNearbyBody.Waiting).request).alreadyMember)
        assertEquals(CompanionGroupNearbyShown.GROUP_FULL,
            (result("discoverable-ok-full").body as CompanionGroupNearbyBody.Discoverable).shown)
        assertEquals(CompanionGroupNearbyStatus.INVALID_NAME, result("approve-invalid-name").status)
        assertNull(result("approve-invalid-name").body)
    }

    @Test
    fun anAnswerIsHeldAgainstItsCommand() {
        val request = assertNotNull((result("request-ok").body as CompanionGroupNearbyBody.Waiting).request)
        assertTrue(codec.matches(CompanionGroupNearbyCommand.Approve(request.request), result("approve-ok")))
        assertFalse(codec.matches(CompanionGroupNearbyCommand.Approve(request.request + 1uL), result("approve-ok")))
        assertFalse(codec.matches(CompanionGroupNearbyCommand.Deny(request.request), result("approve-ok")))
        assertTrue(codec.matches(CompanionGroupNearbyCommand.Ask(token), result("ask-ok")))
        assertFalse(codec.matches(CompanionGroupNearbyCommand.Ask(CompanionGroupNearbyToken(ByteArray(10) { 1 })), result("ask-ok")))
        assertTrue(codec.matches(CompanionGroupNearbyCommand.ReadFound(0), result("found-ok")))
        assertFalse(codec.matches(CompanionGroupNearbyCommand.ReadFound(1), result("found-ok")))
        assertFalse(codec.matches(CompanionGroupNearbyCommand.Discoverable(request.groupId, CompanionGroupNearbyAction.ON),
            result("discoverable-ok-off")))
    }

    @Test
    fun theFrameCarriesThemOnlyWhenValid() {
        fun frame(kind: Int, bytes: ByteArray) = CompanionConfigurationCodec.encodeFrame(
            CompanionConfigurationFrame(kind, 7u, 1u, bytes, CompanionPublicProfileCodec.PROFILE))
        assertNotNull(frame(CompanionGroupConfigurationCodec.REQUEST_KIND, row("ask")))
        assertNull(frame(CompanionGroupConfigurationCodec.REQUEST_KIND, row("ask-token-short")))
        assertNotNull(frame(CompanionGroupConfigurationCodec.RESPONSE_KIND, row("request-ok")))
        assertNull(frame(CompanionGroupConfigurationCodec.RESPONSE_KIND, row("request-name-0")))
    }

    @Test
    fun namesAndCodesStayOutOfLogs() {
        assertFalse("K742" in result("ask-code").body.toString())
        assertFalse("K742" in result("request-ok").body.toString())
    }
}
