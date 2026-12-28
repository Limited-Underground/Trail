package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull

/** D-352, D-353, D-354: the version check's two payloads (kinds 0x0d and 0x91) and the app's rules. */
class CompanionCompatibilityTest {
    private fun hex(text: String) = text.replace(" ", "").chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    @Test
    fun theAppSaysStepOneServesFromStepOneAndEveryV1Feature() {
        assertEquals(0x5bffffuL, CompanionFeature.ALL)
        assertEquals(0x7fffuL, CompanionFeature.BEFORE_VERSION_CHECK)
        assertContentEquals(
            hex("4f544356 01 000000 0100 0100 ffff5b0000000000"),
            CompanionCompatibilityCodec.encodeRequest(),
        )
        assertEquals(CompanionCompatibilityCodec.APP, CompanionCompatibilityCodec.decodeRequest(CompanionCompatibilityCodec.encodeRequest()!!))
    }

    @Test
    fun theDeviceAnswerIsReadLittleEndianAndItsTailIgnored() {
        val reply = hex("4f544356 01 000000 00 0100 0100 0007000000000000")
        assertEquals(
            CompanionCompatibilityReply(CompanionCompatibilityStatus.OK, 1, 1, 0x700uL),
            CompanionCompatibilityCodec.decodeReply(reply),
        )
        assertEquals(CompanionCompatibilityCodec.decodeReply(reply), CompanionCompatibilityCodec.decodeReply(reply + ByteArray(4)))
        assertContentEquals(reply, CompanionCompatibilityCodec.encodeReply(CompanionCompatibilityCodec.decodeReply(reply)!!))
        assertEquals(CompanionCompatibilityStatus.APP_UPDATE_NEEDED,
            CompanionCompatibilityCodec.decodeReply(reply.copyOf().also { it[8] = 1 })?.status)
        assertEquals(CompanionCompatibilityStatus.DEVICE_UPDATE_NEEDED,
            CompanionCompatibilityCodec.decodeReply(reply.copyOf().also { it[8] = 2 })?.status)
    }

    @Test
    fun aWrongHeaderShortPayloadOrUnknownStatusIsRefused() {
        val reply = CompanionCompatibilityCodec.encodeReply(CompanionCompatibilityReply(CompanionCompatibilityStatus.OK, 1, 1, 1uL))!!
        assertNull(CompanionCompatibilityCodec.decodeReply(reply.copyOf(reply.size - 1)))
        assertNull(CompanionCompatibilityCodec.decodeReply(reply.copyOf().also { it[0] = 0 }))
        assertNull(CompanionCompatibilityCodec.decodeReply(reply.copyOf().also { it[4] = 2 }))
        assertNull(CompanionCompatibilityCodec.decodeReply(reply.copyOf().also { it[8] = 3 }))
        assertNull(CompanionCompatibilityCodec.decodeRequest(CompanionCompatibilityCodec.encodeRequest()!!.copyOf(19)))
    }

    @Test
    fun theThreeBytesAfterTheVersionAreIgnored() {
        // I-485: COMPATIBILITY.md keeps them for later; an app that refused them would take the device for one from
        // before the version check.
        val reply = CompanionCompatibilityCodec.encodeReply(CompanionCompatibilityReply(CompanionCompatibilityStatus.OK, 2, 1, 0x700uL))!!
        val request = CompanionCompatibilityCodec.encodeRequest()!!
        for (at in 5..7) for (value in listOf(1, 0x7f, 0xff)) {
            assertEquals(CompanionCompatibilityCodec.decodeReply(reply),
                assertNotNull(CompanionCompatibilityCodec.decodeReply(reply.copyOf().also { it[at] = value.toByte() })))
            assertEquals(CompanionCompatibilityCodec.APP,
                CompanionCompatibilityCodec.decodeRequest(request.copyOf().also { it[at] = value.toByte() }))
        }
        assertContentEquals(ByteArray(3), request.copyOfRange(5, 8), "this app still sends zeros")
    }

    @Test
    fun theFramesTravelOnProfileFiveOnly() {
        val request = CompanionConfigurationFrame(CompanionCompatibilityCodec.REQUEST_KIND, 7u, 9u,
            CompanionCompatibilityCodec.encodeRequest()!!, CompanionPublicProfileCodec.PROFILE)
        val wire = assertNotNull(CompanionConfigurationCodec.encodeFrame(request))
        assertEquals(CompanionCompatibilityCodec.REQUEST_KIND,
            CompanionConfigurationCodec.decodeFrame(wire, CompanionPublicProfileCodec.PROFILE)?.kind)
        assertNull(CompanionConfigurationCodec.encodeFrame(CompanionConfigurationFrame(CompanionCompatibilityCodec.REQUEST_KIND,
            7u, 9u, CompanionCompatibilityCodec.encodeRequest()!!, 3)))
    }

    @Test
    fun theAppDecidesByTheStepsAndKeepsTheSharedFeatures() {
        val app = CompanionCompatibilityCodec.APP
        assertEquals(CompanionCompatibilityVerdict.COMPATIBLE, CompanionCompatibilityRules.verdict(app, 1, 1))
        assertEquals(CompanionCompatibilityVerdict.COMPATIBLE, CompanionCompatibilityRules.verdict(app, 5, 0))
        assertEquals(CompanionCompatibilityVerdict.APP_UPDATE_NEEDED, CompanionCompatibilityRules.verdict(app, 2, 2))
        assertEquals(CompanionCompatibilityVerdict.DEVICE_UPDATE_NEEDED, CompanionCompatibilityRules.verdict(app, 0, 0))
        // A build without the radio has only region, factory reset and GNSS; a bit this app doesn't know is dropped.
        assertEquals(0x700uL, CompanionCompatibilityRules.shared(app, 0x700uL or (1uL shl 40)))
    }
}
