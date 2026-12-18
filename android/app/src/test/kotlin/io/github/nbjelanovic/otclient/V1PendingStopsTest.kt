package io.github.nbjelanovic.otclient

import kotlin.test.AfterTest
import kotlin.test.BeforeTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** I-380: Stops sharing that wait for their chat, kept across an app restart and let go after a day. */
class V1PendingStopsTest {
    private class Memory(var lines: Set<String> = emptySet()) : V1PendingStopStorage {
        override fun load() = lines
        override fun save(lines: Set<String>): Boolean { this.lines = lines; return true }
    }

    private var now = 1_000_000L
    private val chat = V1LocationKey(LocationAudienceKind.DIRECT, 0x4241L)
    private val group = V1LocationKey(LocationAudienceKind.GROUP, 7L)

    @BeforeTest fun clean() { V1PendingStops.reset(); V1PendingStops.nowMillis = { now } }
    @AfterTest fun restore() { V1PendingStops.reset(); V1PendingStops.nowMillis = System::currentTimeMillis }

    @Test
    fun aWaitingStopSurvivesARestartAndIsTakenOnlyWhenItsChatIsListed() {
        val disk = Memory()
        V1PendingStops.attach(disk)
        V1PendingStops.add(chat)
        V1PendingStops.add(group)
        // The app restarts: the Stops come back from the phone's storage.
        V1PendingStops.reset()
        V1PendingStops.attach(disk)
        assertTrue(chat in V1PendingStops && group in V1PendingStops)
        // Only what the device lists now is taken, once.
        assertEquals(listOf(chat), V1PendingStops.take(listOf(chat)))
        assertEquals(emptyList(), V1PendingStops.take(listOf(chat)))
        assertFalse(chat in V1PendingStops)
        assertEquals(1, disk.lines.size)
    }

    @Test
    fun aStopWhoseChatNeverCameBackIsLetGoAfterADay() {
        val disk = Memory()
        V1PendingStops.attach(disk)
        V1PendingStops.add(chat)
        now += V1PendingStops.KEEP_MILLIS
        assertEquals(emptyList(), V1PendingStops.take(listOf(chat)))
        assertTrue(V1PendingStops.isEmpty())
        assertTrue(disk.lines.isEmpty())
    }

    @Test
    fun unreadableLinesAreIgnored() {
        V1PendingStops.attach(Memory(setOf("nonsense", "DIRECT:0:1", "OTHER:5:1", "DIRECT:x:1", "DIRECT:5:$now")))
        assertEquals(listOf(V1LocationKey(LocationAudienceKind.DIRECT, 5L)),
            V1PendingStops.take(listOf(V1LocationKey(LocationAudienceKind.DIRECT, 5L))))
        assertTrue(V1PendingStops.isEmpty())
    }
}
