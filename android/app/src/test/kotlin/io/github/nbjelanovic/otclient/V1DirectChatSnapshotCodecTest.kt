package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** I-236: the kept form of the chats outside a group: bounded, versioned, read back exactly or not at all. */
class V1DirectChatSnapshotCodecTest {
    private val peer = "01".repeat(32)
    private val scope = "a5".repeat(32)
    private fun sent(id: UInt, text: String = "text $id", delivery: CompanionDirectDelivery? = CompanionDirectDelivery.DELIVERED) =
        V1DirectMessage(id, true, text, delivery, atMillis = 1_000L + id.toLong(), generation = 8uL, attempts = 2,
            nextAttemptMillis = 90_000L, missedAck = delivery == CompanionDirectDelivery.FAILED)
    private fun got(id: UInt, sender: UInt, text: String = "got $id") =
        V1DirectMessage(id, false, text, null, atMillis = 2_000L, senderId = sender)
    private fun chat(messages: List<V1DirectMessage>) =
        V1DirectSavedChat(peer, scope, messages, seen = listOf(55u, 56u), collected = listOf(56u), cursorGeneration = 8uL, cursor = 4u)

    @Test
    fun everythingKeptReadsBackTheSame() {
        val snapshot = V1DirectChatSnapshot(41u, listOf(
            chat(listOf(sent(1u), got(2u, 55u), sent(3u, delivery = null), sent(4u, "Ünïcödé 界", CompanionDirectDelivery.FAILED),
                sent(5u, delivery = CompanionDirectDelivery.COLLECTED).copy(gaveUp = true))),
            V1DirectSavedChat("02".repeat(32), scope, emptyList(), seen = listOf(9u), ended = true),
        ))
        val bytes = assertNotNull(V1DirectChatSnapshotCodec.encode(snapshot))
        assertEquals(snapshot, V1DirectChatSnapshotCodec.decode(bytes))
        assertEquals(V1DirectChatSnapshot(), V1DirectChatSnapshotCodec.decode(V1DirectChatSnapshotCodec.encode(V1DirectChatSnapshot())!!))
    }

    @Test
    fun theLargestSnapshotFitsTheFile() {
        val longest = "x".repeat(90)
        val full = V1DirectChatSnapshot(0x7fff_ffffu, List(DIRECT_SAVED_CHATS) { c ->
            V1DirectSavedChat("%02x".format(c + 1).repeat(32), scope,
                List(DIRECT_SAVED_MESSAGES) { sent((it + 1).toUInt(), longest) },
                seen = List(DIRECT_SEEN_IDS) { (it + 1).toUInt() }, collected = List(DIRECT_COLLECTED_WAITING) { (it + 1).toUInt() },
                cursorGeneration = ULong.MAX_VALUE, cursor = UInt.MAX_VALUE, ended = true,
                names = List(DIRECT_NAME_LINES) { V1DirectNameLine("a".repeat(96), "b".repeat(96), it.toLong(), "c".repeat(96)) }, readAt = Long.MAX_VALUE)
        })
        val bytes = assertNotNull(V1DirectChatSnapshotCodec.encode(full))
        assertEquals(V1DirectChatSnapshotCodec.MAX_BYTES, bytes.size)
        assertEquals(full, V1DirectChatSnapshotCodec.decode(bytes))
    }

    @Test
    fun whatDoesNotFitOrMakeSenseIsNotWritten() {
        fun refused(snapshot: V1DirectChatSnapshot) = assertNull(V1DirectChatSnapshotCodec.encode(snapshot))
        refused(V1DirectChatSnapshot(0x8000_0000u))
        refused(V1DirectChatSnapshot(1u, List(DIRECT_SAVED_CHATS + 1) { V1DirectSavedChat("%02x".format(it + 1).repeat(32), scope, emptyList()) }))
        refused(V1DirectChatSnapshot(1u, listOf(chat(emptyList()), chat(emptyList()))))  // the same chat twice
        refused(V1DirectChatSnapshot(1u, listOf(V1DirectSavedChat("00".repeat(32), scope, emptyList()))))
        refused(V1DirectChatSnapshot(1u, listOf(V1DirectSavedChat("zz".repeat(32), scope, emptyList()))))
        refused(V1DirectChatSnapshot(1u, listOf(chat(List(DIRECT_SAVED_MESSAGES + 1) { sent((it + 1).toUInt()) }))))
        refused(V1DirectChatSnapshot(1u, listOf(chat(listOf(sent(1u, ""))))))
        refused(V1DirectChatSnapshot(1u, listOf(chat(listOf(sent(1u, "x".repeat(91)))))))
        refused(V1DirectChatSnapshot(1u, listOf(chat(listOf(sent(1u, "\uD800"))))))
        refused(V1DirectChatSnapshot(1u, listOf(chat(listOf(sent(0u))))))
        refused(V1DirectChatSnapshot(1u, listOf(chat(listOf(sent(1u).copy(takenAtMillis = 5L))))))
        refused(V1DirectChatSnapshot(1u, listOf(chat(listOf(got(1u, 5u).copy(missedAck = true))))))
        refused(V1DirectChatSnapshot(1u, listOf(chat(emptyList()).copy(seen = listOf(1u, 1u)))))
    }

    @Test
    fun whatWasReadIsKeptAndOtherFilesStayAsTheyWere() {
        // I-617.
        val plain = V1DirectChatSnapshot(41u, listOf(chat(listOf(got(2u, 55u)))))
        assertEquals(1, V1DirectChatSnapshotCodec.encode(plain)!![0].toInt())
        val read = V1DirectChatSnapshot(41u, listOf(chat(listOf(got(2u, 55u), sent(3u).copy(onPhone = true, delivery = null))).copy(readAt = 2_000L),
            V1DirectSavedChat("02".repeat(32), scope, listOf(sent(4u)))))
        val bytes = assertNotNull(V1DirectChatSnapshotCodec.encode(read))
        assertEquals(4, bytes[0].toInt())
        assertEquals(read, V1DirectChatSnapshotCodec.decode(bytes))
        assertNull(V1DirectChatSnapshotCodec.encode(V1DirectChatSnapshot(41u, listOf(chat(emptyList()).copy(readAt = -1L)))))
    }

    @Test
    fun damagedBytesAreNotRead() {
        val bytes = V1DirectChatSnapshotCodec.encode(V1DirectChatSnapshot(41u, listOf(chat(listOf(sent(1u), got(2u, 55u))))))!!
        assertNotNull(V1DirectChatSnapshotCodec.decode(bytes))
        assertNull(V1DirectChatSnapshotCodec.decode(bytes + 0))
        assertNull(V1DirectChatSnapshotCodec.decode(bytes.copyOf(bytes.size - 1)))
        assertNull(V1DirectChatSnapshotCodec.decode(bytes.copyOf().also { it[0] = 2 }), "another version")
        assertNull(V1DirectChatSnapshotCodec.decode(ByteArray(3)))
        assertNull(V1DirectChatSnapshotCodec.decode(ByteArray(V1DirectChatSnapshotCodec.MAX_BYTES + 1)))
        // Every single damaged byte is either refused or reads as a snapshot that can be written again.
        for (i in bytes.indices) {
            val changed = bytes.copyOf().also { it[i] = (it[i].toInt() xor 0x40).toByte() }
            V1DirectChatSnapshotCodec.decode(changed)?.let { assertNotNull(V1DirectChatSnapshotCodec.encode(it)) }
        }
    }

    @Test
    fun theTextIsNotInItsDescription() {
        val snapshot = V1DirectChatSnapshot(1u, listOf(chat(listOf(sent(1u, "private phrase")))))
        assertFalse(snapshot.toString().contains("private phrase"))
        assertFalse(snapshot.chats.single().toString().contains("private phrase"))
        assertTrue(snapshot.toString().contains("redacted"))
    }
}
