package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import java.nio.ByteBuffer
import java.nio.ByteOrder
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** I-212: the phone reads the members' positions its board received and lists them. */
class V1GroupLocationReaderTest {
    private class Harness {
        val sent = mutableListOf<Pair<UInt, ByteArray>>()
        var changes = 0
        var next = 1u
        var more = false
        val session = BleGroupLocationSession(isCurrent = { true }, allocate = { next++ },
            send = { exchange, payload -> sent += exchange to payload; true }, changed = { changes++ })

        fun reply(payload: ByteArray) = session.receive(sent.last().first,
            CompanionGroupConfigurationCodec.decodeResult(payload)) { more = it }
        fun lastGroup() = ByteBuffer.wrap(sent.last().second, 8, 8).order(ByteOrder.LITTLE_ENDIAN).long.toULong()
        fun lastIndex() = sent.last().second[16].toInt()
    }

    @Test fun readsEveryPositionOfAGroupThenTheNextGroup() {
        val h = Harness()
        assertTrue(h.session.poll(listOf(7uL, 9uL)))
        assertEquals(13, h.sent.last().second[5].toInt())
        assertEquals(7uL, h.lastGroup())
        assertEquals(0, h.lastIndex())
        assertTrue(h.session.busy)
        assertTrue(h.reply(location(7uL, 0, 2, 1, 334512, -1120740, 12)))
        assertTrue(h.more)
        assertTrue(h.session.locations.isEmpty())
        h.session.poll(listOf(7uL, 9uL))
        assertEquals(1, h.lastIndex())
        h.reply(location(7uL, 1, 2, 2, 334000, -1120000, 30))
        assertEquals(2, h.session.locations.size)
        assertEquals("0101010101010101", h.session.locations[0].memberTag)
        assertEquals(334512, h.session.locations[0].latitudeE4)
        assertFalse(h.session.locations[0].toString().contains("334512"))
        // Next group: none there.
        h.session.poll(listOf(7uL, 9uL))
        assertEquals(9uL, h.lastGroup())
        h.reply(missing())
        assertEquals(2, h.session.locations.size)
        // Group 7 again, now one position: the list is replaced.
        h.session.poll(listOf(7uL, 9uL))
        assertEquals(7uL, h.lastGroup())
        h.reply(location(7uL, 0, 1, 2, 334100, -1120100, 5))
        assertEquals(1, h.session.locations.size)
        assertEquals(334100, h.session.locations[0].latitudeE4)
        // A group that stops sharing loses its positions.
        h.session.poll(listOf(9uL))
        assertTrue(h.session.locations.isEmpty())
    }

    @Test fun aWrongAnswerIsDroppedAndAnOldBoardIsNotAskedAgain() {
        val h = Harness()
        h.session.poll(listOf(7uL))
        h.reply(location(8uL, 0, 1, 1, 1, 1, 1))  // another group
        assertTrue(h.session.locations.isEmpty())
        // Not ready yet: asked again.
        h.session.poll(listOf(7uL))
        h.reply(header(1))
        assertFalse(h.session.unsupported)
        // One missed answer is not enough to give up; three in a row are.
        h.session.poll(listOf(7uL))
        h.session.lost(h.sent.last().first)
        assertFalse(h.session.unsupported)
        h.session.poll(listOf(7uL))
        h.session.lost(h.sent.last().first)
        h.session.poll(listOf(7uL))
        h.session.lost(h.sent.last().first)
        assertTrue(h.session.unsupported)
        val before = h.sent.size
        assertFalse(h.session.poll(listOf(7uL)))
        assertEquals(before, h.sent.size)
    }

    @Test fun whereSectionNamesMembersFromTheRoster() {
        val group = V1BoardGroupSummary(0, 7uL, 2u, 2, listOf(
            V1BoardGroupMember("Camp A", administrator = true, senderTag = "0101010101010101"),
            V1BoardGroupMember("Camp B", administrator = false, senderTag = "0202020202020202"),
        ), distrusted = false)
        val state = V1BoardGroupState(groups = listOf(group), locations = listOf(
            V1GroupMemberLocation(7uL, "0101010101010101", false, 334512, -1120740, 75),
            V1GroupMemberLocation(7uL, "0202020202020202", true, 334000, -1120000, 200),
            V1GroupMemberLocation(8uL, "0303030303030303", false, 1, 1, 1),  // not a group here
        ))
        val base = checkNotNull(GroupLocationSnapshot.authoritativeUnavailable(3, CompanionPositionSharingState.STOPPED))
        val snapshot = checkNotNull(V1GroupLocationPeers.snapshot(state, base))
        // 2026-12-21 bench: the administrator by name too; the row adds "Administrator" under it.
        assertEquals(listOf("Camp A", "Camp B"), snapshot.peers.map { it.displayAlias.value })
        assertEquals(listOf(true, false), snapshot.peers.map { it.administrator })
        val first = snapshot.peers[0].position
        assertEquals(GroupPositionState.CURRENT, first.state)
        assertEquals(75L, first.ageSeconds)
        assertEquals(33.4512, checkNotNull(first.coordinate).latitudeDegrees(), 1e-9)
        assertEquals("Location received 1 min ago", V1GroupLocationRules.line(first, null))
        // I-343: current or old is the device's word (old from 12.5 minutes, not the app's old 5).
        assertEquals(GroupPositionState.STALE, snapshot.peers[1].position.state)
        val older = state.copy(locations = listOf(V1GroupMemberLocation(7uL, "0101010101010101", false, 1, 1, 700)))
        assertEquals(GroupPositionState.CURRENT,
            checkNotNull(V1GroupLocationPeers.snapshot(older, base)).peers.single().position.state)
        // Not connected: no section.
        assertEquals(null, V1GroupLocationPeers.snapshot(state, null))
        // A group whose rule is off lists nobody.
        val off = state.copy(groups = listOf(group.copy(locationRule = 0)))
        assertTrue(checkNotNull(V1GroupLocationPeers.snapshot(off, base)).peers.isEmpty())
    }

    private fun header(status: Int) = byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 13, status.toByte(), 0)
    private fun missing() = header(5)
    private fun location(group: ULong, index: Int, count: Int, tag: Int, lat: Int, lon: Int, age: Int): ByteArray {
        val b = ByteBuffer.allocate(39).order(ByteOrder.LITTLE_ENDIAN)
        b.put(header(0))
        b.putLong(group.toLong())
        b.put(index.toByte())
        b.put(count.toByte())
        repeat(8) { b.put(tag.toByte()) }
        b.put(0)
        b.putInt(lat)
        b.putInt(lon)
        b.putInt(age)
        return b.array()
    }
}
