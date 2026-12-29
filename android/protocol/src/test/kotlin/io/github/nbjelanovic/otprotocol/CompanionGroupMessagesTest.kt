package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * F8 member messages, operations 10 to 12. The layouts match the firmware codec
 * (companion_configuration_codec.cpp, member_message_codec_round_trips in companion_group_owner_tests.cpp).
 */
class CompanionGroupMessagesTest {
    private val codec = CompanionGroupConfigurationCodec

    @Test
    fun commandsMatchFirmwareLayout() {
        val send = assertNotNull(codec.sendGroupText(0x0102030405060708uL, "abc"))
        assertContentEquals(hex("4f544743010a0000" + "0807060504030201" + "03" + "616263"), send)
        assertTrue(codec.validCommand(send))
        val full = assertNotNull(codec.sendGroupText(5uL, "x".repeat(80)))
        assertEquals(8 + 9 + 80, full.size)
        assertContentEquals(hex("4f544743010b0000" + "4d000000"), codec.readGroupMessages(77u))
        assertTrue(codec.validCommand(codec.readGroupMessages(0u)))
        val delivery = assertNotNull(codec.groupDelivery(5uL, 9u))
        assertContentEquals(hex("4f544743010c0000" + "0500000000000000" + "09000000"), delivery)
        assertTrue(codec.validCommand(delivery))
    }

    @Test
    fun commandsRefuseWhatTheBoardRefuses() {
        assertNull(codec.sendGroupText(0uL, "hi"))
        assertNull(codec.sendGroupText(5uL, ""))
        assertNull(codec.sendGroupText(5uL, "x".repeat(81)))
        // 27 three-byte characters are 81 bytes.
        assertNull(codec.sendGroupText(5uL, "€".repeat(27)))
        assertNotNull(codec.sendGroupText(5uL, "€".repeat(26)))
        assertNull(codec.groupDelivery(0uL, 9u))
        assertNull(codec.groupDelivery(5uL, 0u))
        assertFalse(codec.validCommand(hex("4f544743010a0000" + "0807060504030201" + "04" + "616263")))
        assertFalse(codec.validCommand(hex("4f544743010b0000" + "4d0000")))
    }

    // I-158 / D-231 (firmware OT-0584): Group Delivery with number 0 reads an ended group's end progress.
    @Test
    fun endProgressIsGroupDeliveryWithNumberZero() {
        val asked = assertNotNull(codec.groupEndProgress(5uL))
        assertContentEquals(hex("4f544743010c0000" + "0500000000000000" + "00000000"), asked)
        assertTrue(codec.validCommand(asked))
        assertNull(codec.groupEndProgress(0uL))
        // Two members with a pair, one without; one board took the ended roster.
        val progress = assertNotNull(codec.decodeResult(hex("4f544743010c0000" + "0500000000000000" + "00000000" + "02010100")))
        assertEquals(CompanionGroupDelivery(5uL, 0u, total = 2, noPair = 1, delivered = 1), progress.delivery)
        // Nothing fails in an end count; a send result never has number 0.
        assertNull(codec.decodeResult(hex("4f544743010c0000" + "0500000000000000" + "00000000" + "02010101")))
        assertNull(codec.decodeResult(hex("4f544743010a0000" + "0500000000000000" + "00000000" + "0201")))
        // A member's board, or a group not ended: missing.
        assertEquals(CompanionGroupStatus.MISSING, assertNotNull(codec.decodeResult(hex("4f544743010c0500"))).status)
    }

    @Test
    fun sendAndDeliveryResults() {
        // Group 5, number 9, sent to 2, 1 member with no pair.
        val sent = assertNotNull(codec.decodeResult(hex("4f544743010a0000" + "0500000000000000" + "09000000" + "0201")))
        assertEquals(CompanionGroupStatus.OK, sent.status)
        assertEquals(CompanionGroupDelivery(5uL, 9u, total = 2, noPair = 1), sent.delivery)
        val counts = assertNotNull(codec.decodeResult(hex("4f544743010c0000" + "0500000000000000" + "09000000" + "02010101")))
        assertEquals(CompanionGroupDelivery(5uL, 9u, total = 2, noPair = 1, delivered = 1, failed = 1), counts.delivery)
        // Delivered and failed above the total, or more than five others, are refused.
        assertNull(codec.decodeResult(hex("4f544743010c0000" + "0500000000000000" + "09000000" + "02000201")))
        assertNull(codec.decodeResult(hex("4f544743010a0000" + "0500000000000000" + "09000000" + "0501")))
        assertNull(codec.decodeResult(hex("4f544743010a0000" + "0500000000000000" + "09000000" + "02")))
        // I-564: "stale" is a text the board did not take, "uncertain" one it may still send.
        assertEquals(CompanionGroupStatus.STALE, assertNotNull(codec.decodeResult(hex("4f544743010a0300"))).status)
        assertEquals(CompanionGroupStatus.UNCERTAIN, assertNotNull(codec.decodeResult(hex("4f544743010a0400"))).status)
        // Missing, refused and unavailable carry the header only.
        assertEquals(CompanionGroupStatus.MISSING, assertNotNull(codec.decodeResult(hex("4f544743010a0500"))).status)
        assertEquals(CompanionGroupStatus.REFUSED, assertNotNull(codec.decodeResult(hex("4f544743010a0200"))).status)
        assertEquals(CompanionGroupStatus.UNAVAILABLE, assertNotNull(codec.decodeResult(hex("4f544743010c0100"))).status)
        assertNull(codec.decodeResult(hex("4f544743010c0500" + "00")))
    }

    @Test
    fun receivedMessage() {
        val bytes = hex("4f544743010b0000" + "d4c3b2a1" + "03000000" + "0500000000000000" + "0102030405060708" +
            "21000000" + "01" + "02" + "03" + "616263")
        assertEquals(42, bytes.size)
        val result = assertNotNull(codec.decodeResult(bytes))
        val message = assertNotNull(result.message)
        assertEquals(0xa1b2c3d4u, message.boot)
        assertEquals(3u, message.serial)
        assertEquals(5uL, message.groupId)
        assertContentEquals(hex("0102030405060708"), message.sender)
        assertEquals(33u, message.number)
        assertTrue(message.conflict)
        assertEquals(2, message.missingBefore)
        assertEquals("abc", message.text)
        assertFalse(message.toString().contains("abc"))
        // The conflict flag is 0 or 1; the size must match; text must be UTF-8.
        assertNull(codec.decodeResult(bytes.copyOf().also { it[36] = 2 }))
        assertNull(codec.decodeResult(bytes.copyOf(41)))
        assertNull(codec.decodeResult(bytes.copyOf().also { it[39] = 0xff.toByte() }))
        assertNull(codec.decodeResult(bytes.copyOf().also { it[12] = 0 }))
        val none = assertNotNull(codec.decodeResult(hex("4f544743010b0500")))
        assertEquals(CompanionGroupStatus.MISSING, none.status)
        assertNull(none.message)
    }

    /** I-212 Read Group Locations: the same bytes as group_locations_codec_and_correlation (firmware). */
    @Test
    fun groupLocationsMatchFirmwareLayout() {
        val read = assertNotNull(codec.readGroupLocations(0x1122334455667788uL, 1))
        assertContentEquals(hex("4f544743010d0000" + "8877665544332211" + "01"), read)
        assertTrue(codec.validCommand(read))
        assertNull(codec.readGroupLocations(0uL, 0))
        assertNull(codec.readGroupLocations(5uL, 5))
        assertNull(codec.readGroupLocations(5uL, -1))

        val bytes = hex("4f544743010d0000" + "8877665544332211" + "0002" + "0102030405060708" + "01" +
            "50e5faff" + "e4191100" + "4b000000")
        val result = assertNotNull(codec.decodeResult(bytes))
        assertEquals(CompanionGroupOperation.READ_GROUP_LOCATIONS, result.operation)
        assertEquals(CompanionGroupStatus.OK, result.status)
        val location = assertNotNull(result.location)
        assertEquals(0x1122334455667788uL, location.groupId)
        assertEquals(0, location.index)
        assertEquals(2, location.count)
        assertContentEquals(hex("0102030405060708"), location.member)
        assertTrue(location.stale)
        assertEquals(-334512, location.latitudeE4)
        assertEquals(1120740, location.longitudeE4)
        assertEquals(75L, location.ageSeconds)
        assertFalse(location.toString().contains("334512"))
        // Stale is 0 or 1; the index is below the count; the size is exact; coordinates on the globe.
        assertNull(codec.decodeResult(bytes.copyOf().also { it[26] = 2 }))
        assertNull(codec.decodeResult(bytes.copyOf().also { it[16] = 2 }))
        assertNull(codec.decodeResult(bytes.copyOf(38)))
        assertNull(codec.decodeResult(bytes.copyOf().also { it[30] = 0x7f }))
        val none = assertNotNull(codec.decodeResult(hex("4f544743010d0500")))
        assertEquals(CompanionGroupStatus.MISSING, none.status)
        assertNull(none.location)
    }

    /**
     * I-159 Group Pairs: the same bytes as pair_codec_round_trips (firmware). D-375 (firmware #627): Accept Member
     * (14) is retired and never a valid command; an older device's state 2 is read as waiting.
     */
    @Test
    fun groupPairsMatchFirmwareLayoutAndAcceptMemberIsRetired() {
        assertFalse(codec.validCommand(hex("4f544743010e0000" + "0500000000000000" + "0102030405060708")))
        val pairs = assertNotNull(codec.groupPairs(5uL))
        assertContentEquals(hex("4f544743010f0000" + "0500000000000000"), pairs)
        assertTrue(codec.validCommand(pairs))
        assertNull(codec.groupPairs(0uL))

        val listed = hex("4f544743010f0000" + "0500000000000000" + "02" + "0102030405060708" + "01" +
            "1112131415161718" + "02")
        val result = assertNotNull(codec.decodeResult(listed))
        val members = assertNotNull(result.pairs).members
        assertEquals(listOf(CompanionGroupPairState.CONNECTED, CompanionGroupPairState.WAITING), members.map { it.state })
        assertContentEquals(hex("1112131415161718"), members[1].member)
        assertFalse(members[1].toString().contains("11"))
        // A state above 5, a count that doesn't match the size, or more than five members are refused.
        assertNull(codec.decodeResult(listed.copyOf().also { it[25] = 6 }))
        assertNull(codec.decodeResult(listed.copyOf(listed.size - 1)))
        assertNull(codec.decodeResult(listed.copyOf().also { it[16] = 6 }))
        val empty = assertNotNull(codec.decodeResult(hex("4f544743010f0000" + "0500000000000000" + "00")))
        assertTrue(assertNotNull(empty.pairs).members.isEmpty())
    }

    /** D-377 part 3 Group Coming (18): the Group Pairs layout, each entry's last byte the count (firmware #639). */
    @Test
    fun groupComingUsesThePairsLayoutWithCounts() {
        val coming = assertNotNull(codec.groupComing(5uL))
        assertContentEquals(hex("4f54474301120000" + "0500000000000000"), coming)
        assertTrue(codec.validCommand(coming))
        assertNull(codec.groupComing(0uL))
        val listed = hex("4f54474301120000" + "0500000000000000" + "02" + "0102030405060708" + "00" +
            "1112131415161718" + "ff")
        val result = assertNotNull(codec.decodeResult(listed))
        assertNull(result.pairs)
        val members = assertNotNull(result.coming).members
        assertEquals(listOf(0, 255), members.map { it.count })
        assertContentEquals(hex("1112131415161718"), members[1].member)
        assertFalse(members[1].toString().contains("11"))
        assertNull(codec.decodeResult(listed.copyOf(listed.size - 1)))
        assertNull(codec.decodeResult(listed.copyOf().also { for (i in 17..24) it[i] = 0 }))
        // A device without the feature is never asked: it is not part of what a pre-check device serves.
        assertEquals(0uL, CompanionFeature.BEFORE_VERSION_CHECK and CompanionFeature.GROUP_COMING.mask)
    }

    /** I-501 Group Admin (19): the group in, the same group and one byte out (firmware #665). */
    @Test
    fun groupAdminSaysWhetherTheBoardIsTheAdministrator() {
        val asked = assertNotNull(codec.groupAdmin(5uL))
        assertContentEquals(hex("4f54474301130000" + "0500000000000000"), asked)
        assertTrue(codec.validCommand(asked))
        assertNull(codec.groupAdmin(0uL))
        val yes = hex("4f54474301130000" + "0500000000000000" + "01")
        assertEquals(CompanionGroupAdmin(5uL, true), assertNotNull(codec.decodeResult(yes)).admin)
        assertEquals(CompanionGroupAdmin(5uL, false),
            assertNotNull(codec.decodeResult(yes.copyOf().also { it[16] = 0 })).admin)
        // Any other value or size, and group 0, are refused.
        assertNull(codec.decodeResult(yes.copyOf().also { it[16] = 2 }))
        assertNull(codec.decodeResult(yes.copyOf(16)))
        assertNull(codec.decodeResult(yes + 0))
        assertNull(codec.decodeResult(yes.copyOf().also { it[8] = 0 }))
        // A board that doesn't hold the group.
        val missing = assertNotNull(codec.decodeResult(hex("4f54474301130500")))
        assertEquals(CompanionGroupStatus.MISSING, missing.status)
        assertNull(missing.admin)
        assertEquals(0uL, CompanionFeature.BEFORE_VERSION_CHECK and CompanionFeature.GROUP_ADMIN.mask)
    }

    /** I-496: the same vectors the board and the PC tool are tested with. */
    @Test
    fun sharedVectorsAreJudgedAsOnTheBoard() {
        val rows = assertNotNull(javaClass.getResourceAsStream("/companion_group_messages_v1.tsv"))
            .bufferedReader().readLines().filter { it.isNotBlank() && !it.startsWith("#") }.map { it.split('\t') }
        assertEquals(setOf("command", "result"), rows.map { it[1] }.toSet())
        assertTrue(rows.size >= 40, "${rows.size}")
        val wrong = rows.filter { (_, type, accepted, bytes) ->
            val taken = if (type == "command") codec.validCommand(hex(bytes)) else codec.decodeResult(hex(bytes)) != null
            taken != (accepted == "1")
        }.map { it[0] }
        assertEquals(emptyList(), wrong)
    }

    private fun hex(value: String) = value.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
}
