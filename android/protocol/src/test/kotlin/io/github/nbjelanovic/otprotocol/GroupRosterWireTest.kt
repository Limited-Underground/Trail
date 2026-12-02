package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull

/** I-158: roster format 2 carries the group's name and member names up to 32 bytes; format 1 still reads. */
class GroupRosterWireTest {
    private fun hex(value: String) = value.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
    private val adminKey = ByteArray(32) { 0x23 }
    private val memberKey = ByteArray(32) { 0x45 }
    private val signature = ByteArray(64) { 0x5a }

    private fun roster(
        label: String = "",
        format: Int = GroupRosterWire.FORMAT_VERSION,
        memberAlias: String? = null,
        adminAlias: String = "Admin",
    ): GroupRoster {
        val members = mutableListOf(GroupRosterMember(GroupRosterRole.ADMIN, 1u, adminKey, adminAlias))
        if (memberAlias != null) members += GroupRosterMember(GroupRosterRole.MEMBER, 2u, memberKey, memberAlias)
        val version = if (memberAlias == null) 1u else 2u
        val previous = GroupDigest(ByteArray(32) { if (version == 1u) 0 else 0x11 })
        return GroupRoster(0xf102030405060708uL, version, previous, GroupLocationRule.PREFERRED, members, signature,
            label, format)
    }

    @Test
    fun formatTwoMatchesTheFirmwareLayout() {
        val bytes = assertNotNull(GroupRosterWire.encode(roster(label = "Lake")))
        // Same offsets as tests/host/group_roster_tests.cpp test_literal_encoding_and_full_size.
        assertContentEquals(hex("4f54475202f102030405060708" + "00000001"), bytes.copyOfRange(0, 17))
        assertEquals(1, bytes[49].toInt())                     // location rule
        assertEquals(0, bytes[50].toInt())                     // flags
        assertEquals(4, bytes[51].toInt())                     // name length
        assertContentEquals("Lake".encodeToByteArray(), bytes.copyOfRange(52, 56))
        assertEquals(1, bytes[56].toInt())                     // member count
        assertEquals(51 + 2 + 4 + 38 + 5 + 64, bytes.size)
        val decoded = assertNotNull(GroupRosterWire.decode(bytes))
        assertEquals("Lake", decoded.label)
        assertEquals(GroupRosterWire.FORMAT_VERSION, decoded.format)
        assertEquals(roster(label = "Lake"), decoded)
    }

    @Test
    fun formatOneStillReadsWithoutAName() {
        val bytes = assertNotNull(GroupRosterWire.encode(roster(format = GroupRosterWire.LEGACY_FORMAT_VERSION)))
        assertEquals(1, bytes[4].toInt())
        assertEquals(51 + 38 + 5 + 64, bytes.size)
        val decoded = assertNotNull(GroupRosterWire.decode(bytes))
        assertEquals("", decoded.label)
        assertEquals(GroupRosterWire.LEGACY_FORMAT_VERSION, decoded.format)
        // Format 1 keeps its limits: no name, member names up to 16 bytes.
        assertNull(GroupRosterWire.encode(roster(label = "Lake", format = GroupRosterWire.LEGACY_FORMAT_VERSION)))
        assertNull(GroupRosterWire.encode(roster(format = GroupRosterWire.LEGACY_FORMAT_VERSION,
            adminAlias = "seventeen-bytes!!")))
    }

    @Test
    fun namesFollowTheDisplayTextRules() {
        val longest = "y".repeat(32)
        val full = assertNotNull(GroupRosterWire.encode(roster(label = "n".repeat(47), memberAlias = longest)))
        assertEquals(longest, assertNotNull(GroupRosterWire.decode(full)).members[1].alias)
        assertNull(GroupRosterWire.encode(roster(memberAlias = "y".repeat(33))))
        assertNull(GroupRosterWire.encode(roster(label = "n".repeat(48))))
        assertNull(GroupRosterWire.encode(roster(label = "a\tb")))
        // Reserved flags and an unknown format are refused.
        val bytes = assertNotNull(GroupRosterWire.encode(roster(label = "Lake")))
        assertNull(GroupRosterWire.decode(bytes.copyOf().also { it[50] = 1 }))
        assertNull(GroupRosterWire.decode(bytes.copyOf().also { it[4] = 3 }))
        assertNull(GroupRosterWire.decode(bytes.copyOf().also { it[51] = 48 }))
        assertEquals(584, GroupRosterWire.MAX_ROSTER_BYTES)
    }

    @Test
    fun endedRosterAndEndGroupCommand() {
        val base = roster(label = "Lake", memberAlias = "bob")
        val ended = GroupRoster(base.groupId, 3u, GroupDigest(ByteArray(32) { 0x22 }), base.locationRule, base.members,
            signature, "Lake", GroupRosterWire.FORMAT_VERSION, ended = true)
        val bytes = assertNotNull(GroupRosterWire.encode(ended))
        assertEquals(1, bytes[50].toInt())
        assertEquals(true, assertNotNull(GroupRosterWire.decode(bytes)).ended)
        // Version 1 or format 1 cannot be an ended roster.
        assertNull(GroupRosterWire.encode(roster().let {
            GroupRoster(it.groupId, 1u, it.previous, it.locationRule, it.members, signature, ended = true)
        }))
        val admin = ByteArray(32) { 0x23 }
        val scope = CompanionGroupScope(admin, 0xf102030405060708uL, ByteArray(32) { 0x44 })
        val command = assertNotNull(CompanionGroupConfigurationCodec.endGroup(scope))
        assertEquals(8 + 72, command.size)
        assertEquals(9, command[5].toInt())
    }
}
