package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.OtxtPayloadCodec
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class V1TextOutboxSnapshotCodecTest {
    private val recipient = "8ed69077".repeat(8)
    private val sample = V1TextOutboxEntry(1, "See you at camp", V1TextOutboxPhase.WAITING, 0)
    private val heard = V1ReceivedTextEntry(2, 4097u, 1uL, "Late 8")

    /** The byte layout of files saved by earlier app versions (1: no received texts; 2: no times or statuses). */
    private fun olderFile(version: Int, entries: List<V1TextOutboxEntry>, received: List<V1ReceivedTextEntry>): ByteArray {
        val buffer = java.io.ByteArrayOutputStream()
        java.io.DataOutputStream(buffer).use { out ->
            out.writeByte(version)
            out.writeByte(64)
            out.write(recipient.toByteArray(Charsets.US_ASCII))
            out.writeByte(entries.size)
            for (entry in entries) {
                out.writeLong(entry.id)
                out.writeByte(1)
                out.writeByte(entry.attempts)
                entry.text.toByteArray(Charsets.UTF_8).let { out.writeByte(it.size); out.write(it) }
            }
            if (version == 2) {
                out.writeByte(received.size)
                for (entry in received) {
                    out.writeLong(entry.id)
                    out.writeInt(entry.messageId.toInt())
                    out.writeLong(entry.counter.toLong())
                    entry.text.toByteArray(Charsets.UTF_8).let { out.writeByte(it.size); out.write(it) }
                }
            }
        }
        return buffer.toByteArray()
    }

    @Test
    fun readsAVersionOneFileSavedBeforeReceivedTextsWereKept() {
        assertEquals(V1TextOutboxSnapshot(recipient, listOf(sample)),
            V1TextOutboxSnapshotCodec.decode(olderFile(1, listOf(sample), emptyList())))
    }

    /** Task 3: an update keeps the history saved before times and statuses were kept; those show no time. */
    @Test
    fun readsAVersionTwoFileSavedBeforeTimesWereKept() {
        assertEquals(V1TextOutboxSnapshot(recipient, listOf(sample), listOf(heard)),
            V1TextOutboxSnapshotCodec.decode(olderFile(2, listOf(sample), listOf(heard))))
    }

    @Test
    fun roundTripsTimesAndReceivedQuickStatuses() {
        val snapshot = V1TextOutboxSnapshot(recipient, listOf(sample.copy(atMillis = 1_764_500_000_000L)), listOf(
            heard.copy(atMillis = 1_764_500_100_000L),
            V1ReceivedTextEntry(3, 0u, 0uL, "Need assistance", 1_764_500_200_000L, status = 2),
            V1ReceivedTextEntry(4, 0u, 0uL, "Need assistance", 1_764_500_300_000L, status = 2),
        ))
        val encoded = checkNotNull(V1TextOutboxSnapshotCodec.encode(snapshot))
        assertEquals(4, encoded[0].toInt())
        assertEquals(snapshot, V1TextOutboxSnapshotCodec.decode(encoded))
    }

    /** D-276: the send-pause start is kept; a version 3 file (saved before it) reads with none. */
    @Test
    fun keepsTheSendPauseStartAndReadsAVersionThreeFileWithout() {
        val snapshot = V1TextOutboxSnapshot(recipient, listOf(sample), listOf(heard), pauseFrom = 2L)
        val encoded = checkNotNull(V1TextOutboxSnapshotCodec.encode(snapshot))
        assertEquals(snapshot, V1TextOutboxSnapshotCodec.decode(encoded))
        val versionThree = encoded.copyOf(encoded.size - 8).apply { this[0] = 3 }
        assertEquals(snapshot.copy(pauseFrom = 0L), V1TextOutboxSnapshotCodec.decode(versionThree))
        assertNull(V1TextOutboxSnapshotCodec.encode(snapshot.copy(pauseFrom = -1L)))
    }

    @Test
    fun rejectsQuickStatusEntriesThatDoNotMatchTheirStatus() {
        val status = V1ReceivedTextEntry(3, 0u, 0uL, "Need assistance", status = 2)
        listOf(
            status.copy(status = 5),
            status.copy(text = "I'm OK"),
            status.copy(messageId = 4097u),
            status.copy(counter = 1uL),
            status.copy(atMillis = -1L),
        ).forEach { assertNull(V1TextOutboxSnapshotCodec.encode(V1TextOutboxSnapshot(recipient, received = listOf(it)))) }
        assertNull(V1TextOutboxSnapshotCodec.encode(V1TextOutboxSnapshot(recipient, listOf(sample.copy(atMillis = -1L)))))
    }

    @Test
    fun roundTripsEmptyAndFullSnapshotsWithUnicodeAndAttemptStates() {
        val phases = listOf(V1TextOutboxPhase.IN_FLIGHT, V1TextOutboxPhase.SENT,
            V1TextOutboxPhase.UNCONFIRMED, V1TextOutboxPhase.FAILED)
        val entries = List(V1_TEXT_OUTBOX_LIMIT) { index ->
            val phase = phases.getOrElse(index) { V1TextOutboxPhase.WAITING }
            val attempts = if (phase == V1TextOutboxPhase.WAITING || phase == V1TextOutboxPhase.FAILED) 0 else 1
            V1TextOutboxEntry(index + 1L, "é".repeat(OtxtPayloadCodec.MAX_TEXT_UTF8_BYTES / 2),
                phase, attempts)
        }
        val received = List(V1_TEXT_RECEIVED_LIMIT) { index ->
            V1ReceivedTextEntry(100L + index, UInt.MAX_VALUE - index.toUInt(), ULong.MAX_VALUE - index.toULong(),
                "界".repeat(OtxtPayloadCodec.MAX_TEXT_UTF8_BYTES / 3))
        }
        for (snapshot in listOf(V1TextOutboxSnapshot(), V1TextOutboxSnapshot(recipient, entries),
            V1TextOutboxSnapshot(recipient, entries, received))) {
            val encoded = checkNotNull(V1TextOutboxSnapshotCodec.encode(snapshot))
            assertEquals(snapshot, V1TextOutboxSnapshotCodec.decode(encoded))
        }
    }

    @Test
    fun rejectsUnboundInvalidOversizedAndDuplicateEntries() {
        val invalid = listOf(
            V1TextOutboxSnapshot(entries = listOf(sample)),
            V1TextOutboxSnapshot("unknown", listOf(sample)),
            V1TextOutboxSnapshot(recipient, listOf(sample, sample)),
            V1TextOutboxSnapshot(recipient, listOf(sample.copy(id = 0))),
            V1TextOutboxSnapshot(recipient, listOf(sample.copy(attempts = V1_TEXT_OUTBOX_MAX_ATTEMPTS + 1))),
            V1TextOutboxSnapshot(recipient, listOf(sample.copy(text = "é".repeat(46)))),
            V1TextOutboxSnapshot(recipient, List(V1_TEXT_OUTBOX_LIMIT + 1) { sample.copy(id = it + 1L) }),
            V1TextOutboxSnapshot(received = listOf(heard)),
            V1TextOutboxSnapshot(recipient, received = listOf(heard, heard.copy(id = 3))),
            V1TextOutboxSnapshot(recipient, received = listOf(heard.copy(id = 3), heard.copy(id = 2, counter = 2uL))),
            V1TextOutboxSnapshot(recipient, listOf(sample.copy(id = 2)), listOf(heard)),
            V1TextOutboxSnapshot(recipient, received = listOf(heard.copy(messageId = 0u))),
            V1TextOutboxSnapshot(recipient, received = listOf(heard.copy(counter = 0uL))),
            V1TextOutboxSnapshot(recipient, received = listOf(heard.copy(text = ""))),
            V1TextOutboxSnapshot(recipient, received = List(V1_TEXT_RECEIVED_LIMIT + 1) {
                heard.copy(id = it + 1L, counter = (it + 1).toULong())
            }),
        )
        invalid.forEach { assertNull(V1TextOutboxSnapshotCodec.encode(it)) }
    }

    @Test
    fun rejectsImpossibleAttemptStatesAndOutOfOrderInFlightEntries() {
        val active = sample.copy(state = V1TextOutboxPhase.IN_FLIGHT, attempts = 1)
        val invalid = listOf(
            listOf(sample.copy(attempts = V1_TEXT_OUTBOX_MAX_ATTEMPTS)),
            listOf(sample.copy(state = V1TextOutboxPhase.IN_FLIGHT)),
            listOf(sample.copy(state = V1TextOutboxPhase.SENT)),
            listOf(sample.copy(state = V1TextOutboxPhase.UNCONFIRMED)),
            listOf(active, active.copy(id = 2)),
            listOf(sample, active.copy(id = 2)),
        )
        invalid.forEach { assertNull(V1TextOutboxSnapshotCodec.encode(V1TextOutboxSnapshot(recipient, it))) }
    }

    @Test
    fun rejectsTruncationUnknownVersionTrailingBytesAndMalformedText() {
        val bytes = checkNotNull(V1TextOutboxSnapshotCodec.encode(V1TextOutboxSnapshot(recipient, listOf(sample), listOf(heard))))
        for (size in bytes.indices) {
            assertNull(V1TextOutboxSnapshotCodec.decode(bytes.copyOf(size)))
        }
        assertNull(V1TextOutboxSnapshotCodec.decode(bytes + 0.toByte()))
        assertNull(V1TextOutboxSnapshotCodec.decode(bytes.copyOf().apply { this[0] = 5 }))
        // The last text byte sits before the 8-byte send-pause start (D-276).
        assertNull(V1TextOutboxSnapshotCodec.decode(bytes.copyOf().apply { this[lastIndex - 8] = 0x80.toByte() }))
    }
}
