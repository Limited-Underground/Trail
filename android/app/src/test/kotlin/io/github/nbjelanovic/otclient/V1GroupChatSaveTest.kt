package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue
import kotlinx.coroutines.flow.MutableStateFlow

/** I-504: the group conversations are kept on the phone across an app restart. */
class V1GroupChatSaveTest {
    /** The file, as bytes: what one run of the app writes and the next one reads. */
    private class Disk : V1GroupChatStorage {
        var bytes: ByteArray? = null
        var fails = false
        /** A full phone: what is there reads fine, nothing new can be written. */
        var full = false
        var writes = 0
        var aside = 0
        override fun load(): V1GroupChatLoad = when {
            fails -> V1GroupChatLoad.Failed
            else -> bytes?.let { b -> V1GroupChatSnapshotCodec.decode(b)?.let { V1GroupChatLoad.Found(it) } ?: V1GroupChatLoad.Unreadable }
                ?: V1GroupChatLoad.Found(V1GroupChatSnapshot())
        }
        override fun save(snapshot: V1GroupChatSnapshot): Boolean {
            if (fails || full) return false
            writes++
            bytes = V1GroupChatSnapshotCodec.encode(snapshot)
            return bytes != null
        }
        override fun keepAside(): Boolean { aside++; bytes = null; return true }
    }

    /** One run of the app. */
    private class Run(val disk: Disk, attach: Boolean = true) {
        val seen = MutableStateFlow<Map<ULong, Long>>(emptyMap())
        val store = V1GroupChatStore { 1_000_000L }
        init { if (attach) attach() }
        fun attach() = store.attach(disk, seen)
        fun receive(serial: UInt, text: String, number: UInt = serial, group: ULong = 5uL, boot: UInt = 7u): V1GroupChatMessage? {
            if (store.boot != boot) store.restarted(boot)
            return store.received(boot, serial, group, SENDER, number, text, 0, false)
        }
        fun texts() = store.messages.map { it.text }
    }

    @Test fun anAppRestartKeepsTheTextsTheirDeliveryAndWhatWasSeen() {
        val disk = Disk()
        val first = Run(disk)
        val hello = assertNotNull(first.receive(1u, "hello from C"))
        // Kept at once: the next read lets the board drop it.
        assertEquals(listOf("hello from C"), Run(disk).texts())
        first.seen.value = mapOf(5uL to hello.id)
        first.receive(2u, "T1")
        first.store.sent(5uL, "Got it", CompanionGroupDelivery(5uL, 9u, total = 2, noPair = 1))
        first.store.delivery(CompanionGroupDelivery(5uL, 9u, total = 2, noPair = 0, delivered = 1), 5uL, 9u)

        val second = Run(disk)
        assertEquals(listOf("hello from C", "T1", "Got it"), second.texts())
        assertEquals(CompanionGroupDelivery(5uL, 9u, 2, 1, 1), second.store.messages.last().delivery)
        assertEquals(listOf("T1"), V1GroupChatUnread.unread(second.store.messages, second.seen.value).map { it.text })
        // The board offers T1 again (the app stopped before it read past it): shown once; the next one is new.
        assertNull(second.receive(2u, "T1"))
        val next = assertNotNull(second.receive(3u, "T2"))
        assertTrue(next.id > second.store.messages[2].id)
        assertEquals(listOf("T1", "T2"), V1GroupChatUnread.unread(second.store.messages, second.seen.value).map { it.text })
    }

    @Test fun nothingIsWrittenWhenNothingKeptChanged() {
        val disk = Disk()
        val run = Run(disk)
        run.store.sent(5uL, "Hi", CompanionGroupDelivery(5uL, 1u, total = 1, noPair = 0))
        val writes = disk.writes
        repeat(3) { run.store.delivery(CompanionGroupDelivery(5uL, 1u, total = 1, noPair = 0), 5uL, 1u) }
        assertEquals(writes, disk.writes)
    }

    @Test fun aNewSetupForgetsTheKeptTextsAndNewOnesAreStillUnread() {
        val disk = Disk()
        val first = Run(disk)
        repeat(3) { first.receive((it + 1).toUInt(), "old $it") }
        first.seen.value = mapOf(5uL to 3L)
        first.store.newBoard()
        val second = Run(disk)
        assertTrue(second.store.messages.isEmpty())
        // I-209: ids go on, so a new text is never below an old read mark.
        assertEquals(4L, assertNotNull(second.receive(1u, "new")).id)
    }

    private fun group(id: ULong, distrusted: Boolean = false, ended: Boolean = false) =
        V1BoardGroupSummary(0, id, 1u, 0, emptyList(), distrusted, ended)

    @Test fun theDevicesListSaysWhichChatsAreOldAndThatIsKept() {
        // I-583: old group chats looked usable and said "Connect to your device".
        val disk = Disk()
        val first = Run(disk)
        (5..8).forEach { first.receive(it.toUInt(), "from $it", group = it.toULong()) }
        assertTrue(first.store.left.isEmpty(), "nothing is said before the device listed its groups")
        assertEquals(1, assertNotNull(disk.bytes)[0].toInt(), "an app before I-583 can still read it")
        first.store.groupsListed(listOf(group(5uL), group(6uL, distrusted = true), group(7uL, ended = true)))
        val old = mapOf(6uL to V1GroupLeft.GONE, 7uL to V1GroupLeft.ENDED, 8uL to V1GroupLeft.GONE)
        assertEquals(old, first.store.left)
        // Without a connection after a restart too.
        val second = Run(disk)
        assertEquals(old, second.store.left)
        assertEquals(4, second.texts().size)
        // An ended group that was cleared still says it ended; one joined again is a live chat.
        second.store.groupsListed(listOf(group(5uL), group(6uL)))
        assertEquals(mapOf(7uL to V1GroupLeft.ENDED, 8uL to V1GroupLeft.GONE), second.store.left)
    }

    @Test fun aGroupTheDeviceCouldNotReadIsNotAnOldChat() {
        // I-619: a list that is not complete says nothing about the groups it lacks.
        val disk = Disk()
        val run = Run(disk)
        (5..7).forEach { run.receive(it.toUInt(), "from $it", group = it.toULong()) }
        run.store.groupsListed(listOf(group(5uL)), complete = false)
        assertTrue(run.store.left.isEmpty())
        run.store.groupsListed(listOf(group(5uL), group(6uL)))
        assertEquals(mapOf(7uL to V1GroupLeft.GONE), run.store.left)
        run.store.groupsListed(listOf(group(5uL)), complete = false)
        assertEquals(mapOf(7uL to V1GroupLeft.GONE), run.store.left, "what was known stays")
        run.store.groupsListed(listOf(group(5uL)))
        assertEquals(setOf(6uL, 7uL), run.store.left.keys)
    }

    @Test fun aDeletedChatStaysDeletedWhenTheBoardOffersItsTextsAgain() {
        val disk = Disk()
        val first = Run(disk)
        val gone = mutableListOf<ULong>()
        first.store.deletedChat = { gone += it }
        first.receive(1u, "A", number = 11u, group = 5uL)
        first.receive(2u, "A2", number = 12u, group = 5uL)
        first.receive(3u, "B", number = 13u, group = 6uL)
        first.store.groupsListed(listOf(group(5uL), group(6uL)))
        assertFalse(first.store.delete(5uL), "a group in use keeps its chat")
        first.store.groupsListed(listOf(group(6uL)))
        assertTrue(first.store.delete(5uL))
        assertEquals(listOf(5uL), gone)
        assertEquals(listOf("B"), first.texts())
        assertTrue(first.store.left.isEmpty())

        val second = Run(disk)
        assertEquals(listOf("B"), second.texts())
        // The board was not restarted: it reads from the start and offers all it still has.
        assertNull(second.receive(1u, "A", number = 11u, group = 5uL))
        assertNull(second.receive(2u, "A2", number = 12u, group = 5uL))
        assertEquals(2u, second.store.lastSerial)
        // In the group again: what comes now is shown.
        assertNotNull(second.receive(4u, "A3", number = 14u, group = 5uL))
        assertEquals(listOf("B", "A3"), second.texts())
        assertEquals(listOf("B", "A3"), Run(disk).texts())
    }

    @Test fun aChatIsNotDeletedWhileTheKeptFileCannotBeRead() {
        val disk = Disk()
        Run(disk).receive(1u, "kept")
        disk.fails = true
        val run = Run(disk)
        run.receive(2u, "new")
        run.store.groupsListed(emptyList())
        assertFalse(run.store.delete(5uL))
        disk.fails = false
        assertTrue(run.store.delete(5uL))
        assertTrue(run.texts().isEmpty() && Run(disk).texts().isEmpty())
    }

    @Test fun aNewSetupForgetsOldAndDeletedChats() {
        val disk = Disk()
        val run = Run(disk)
        run.receive(1u, "A", group = 5uL)
        run.receive(2u, "B", group = 6uL)
        run.store.groupsListed(emptyList())
        run.store.delete(5uL)
        run.store.newBoard()
        assertTrue(run.store.left.isEmpty())
        // Another device: its numbers start low.
        assertNotNull(run.receive(1u, "A", group = 5uL, boot = 9u))
        assertTrue(run.store.left.isEmpty())
    }

    @Test fun onlySoManyDeletedSendersAreRememberedTheNewestOnes() {
        val disk = Disk()
        val run = Run(disk)
        val count = V1GroupChatSnapshotCodec.DELETED_LIMIT + 1
        for (id in 1..count) {
            run.receive(id.toUInt(), "t$id", group = id.toULong())
            run.store.groupsListed(emptyList())
            assertTrue(run.store.delete(id.toULong()))
        }
        val next = Run(disk)
        assertNotNull(next.receive(1u, "t1", group = 1uL))
        assertNull(next.receive(2u, "t2", group = 2uL))
        assertNull(next.receive(count.toUInt(), "last", group = count.toULong()))
    }

    @Test fun aClearedGroupsChatStaysUnlessItGoesToo() {
        val disk = Disk()
        val first = Run(disk)
        first.receive(1u, "A", group = 5uL)
        first.receive(2u, "B", group = 6uL)
        first.store.groupCleared(5uL)
        assertEquals(listOf("A", "B"), first.texts())
        // I-583: what is on screen is also what is kept.
        assertEquals(listOf("A", "B"), Run(disk).texts())
        assertEquals(mapOf(5uL to V1GroupLeft.GONE), Run(disk).store.left)
        first.store.groupCleared(6uL, deleteChat = true)
        assertEquals(listOf("A"), first.texts())
        assertEquals(listOf("A"), Run(disk).texts())
    }

    @Test fun aTextThatCouldNotBeSavedIsNotReadPastSoTheBoardKeepsIt() {
        val disk = Disk()
        val run = Run(disk)
        run.receive(1u, "saved")
        disk.fails = true
        assertNotNull(run.receive(2u, "Need assistance"))
        assertTrue(run.store.holding)
        // The app stops here: the next run reads the board from the start and finds it.
        assertEquals(1u, run.store.lastSerial)
        assertEquals(listOf("saved"), Run(disk.apply { fails = false }).texts())
        disk.fails = true
        assertNull(run.receive(2u, "Need assistance"), "shown once")
        disk.fails = false
        assertNull(run.receive(2u, "Need assistance"))
        assertFalse(run.store.holding)
        assertEquals(2u, run.store.lastSerial)
        assertEquals(listOf("saved", "Need assistance"), run.texts())
        assertEquals(run.texts(), Run(disk).texts())
    }

    @Test fun aFullPhoneStillShowsEveryTextSaysSoAndSavesThemAllOnceThereIsRoom() {
        val disk = Disk()
        val run = Run(disk)
        run.receive(1u, "kept")
        val before = assertNotNull(disk.bytes)
        disk.full = true
        val steps = mutableListOf<Pair<V1GroupReadStep, UInt>>()
        run.store.readStep = { step, serial, _ -> steps += step to serial }
        // Three polls, about 10 seconds: shown at the first, and the board keeps it meanwhile.
        assertNotNull(run.receive(2u, "Need assistance"))
        assertFalse(run.store.notKept)
        assertNull(run.receive(2u, "Need assistance"))
        assertEquals(1u, run.store.lastSerial)
        assertNull(run.receive(2u, "Need assistance"))
        assertEquals(2u, run.store.lastSerial)
        assertTrue(run.store.notKept)
        // The next ones show without that wait, and the person's own text too.
        assertNotNull(run.receive(3u, "At the bridge"))
        assertEquals(3u, run.store.lastSerial)
        run.store.sent(5uL, "Coming", CompanionGroupDelivery(5uL, 1u, total = 1, noPair = 0))
        run.store.readNoneLeft()
        assertEquals(listOf("kept", "Need assistance", "At the bridge", "Coming"), run.texts())
        assertContentEquals(before, disk.bytes)
        assertEquals(listOf(2u), steps.filter { it.first == V1GroupReadStep.NOT_SAVED }.map { it.second })
        assertEquals(listOf(2u, 3u), steps.filter { it.first == V1GroupReadStep.PASSED_UNSAVED }.map { it.second })
        // Room again: the next poll saves all of them with nothing new said, and the note goes.
        disk.full = false
        run.store.readNoneLeft()
        assertFalse(run.store.notKept)
        assertEquals(1, steps.count { it.first == V1GroupReadStep.SAVED_AGAIN })
        assertEquals(run.texts(), Run(disk).texts())
    }

    @Test fun thePersonsOwnTextOnAFullPhoneIsTriedAgainAndTheNoteComesAfterThreePolls() {
        val disk = Disk().apply { full = true }
        val run = Run(disk)
        val steps = mutableListOf<V1GroupReadStep>()
        run.store.readStep = { step, _, _ -> steps += step }
        run.store.sent(5uL, "Hi", CompanionGroupDelivery(5uL, 1u, total = 1, noPair = 0))
        repeat(V1GroupChatStore.SAVE_TRIES - 1) { run.store.readNoneLeft() }
        assertFalse(run.store.notKept)
        run.store.readNoneLeft()
        assertTrue(run.store.notKept)
        assertEquals(1, steps.count { it == V1GroupReadStep.NOT_SAVED })
        disk.full = false
        run.store.readNoneLeft()
        assertFalse(run.store.notKept)
        assertEquals(listOf("Hi"), Run(disk).texts())
    }

    @Test fun aFileThatFailsToReadIsNeverWrittenOverAndIsReadLater() {
        val disk = Disk()
        Run(disk).receive(1u, "kept")
        val before = assertNotNull(disk.bytes)
        disk.fails = true
        val run = Run(disk)
        assertFalse(run.store.opened)
        run.receive(2u, "while it failed")
        run.seen.value = mapOf(5uL to 1L)
        assertContentEquals(before, disk.bytes)
        disk.fails = false
        run.receive(2u, "while it failed")
        run.receive(3u, "after")
        assertEquals(listOf("kept", "while it failed", "after"), run.texts())
        assertEquals(listOf(1L, 2L, 3L), run.store.messages.map { it.id })
        assertEquals(mapOf(5uL to 2L), run.seen.value)
        assertEquals(run.texts(), Run(disk).texts())
    }

    @Test fun aNewSetupWhileTheFileCouldNotBeReadDropsTheEarlierDevicesTexts() {
        val disk = Disk()
        Run(disk).receive(1u, "earlier device")
        disk.fails = true
        val run = Run(disk)
        run.store.newBoard()
        disk.fails = false
        run.receive(1u, "this device")
        assertEquals(listOf("this device"), run.texts())
        assertEquals(listOf("this device"), Run(disk).texts())
    }

    @Test fun anUnreadableFileIsSetAsideAndNewTextsAreKept() {
        val disk = Disk().apply { bytes = byteArrayOf(9, 9, 9) }
        Run(disk).receive(1u, "new")
        assertEquals(1, disk.aside)
        assertEquals(listOf("new"), Run(disk).texts())
    }

    @Test fun theNewestTextsFitAndDamagedFilesAreRefused() {
        val disk = Disk()
        val run = Run(disk)
        val long = "\u0436".repeat(40)  // 80 bytes
        for (n in 1u..205u) run.receive(n, long, group = n.toULong())
        run.seen.value = run.store.messages.associate { it.groupId to it.id }
        run.store.save()
        val bytes = assertNotNull(disk.bytes)
        assertTrue(bytes.size <= V1GroupChatSnapshotCodec.MAX_BYTES)
        assertEquals(V1GroupChatRules.HISTORY_LIMIT, Run(disk).texts().size)
        assertNull(V1GroupChatSnapshotCodec.decode(bytes.copyOf(bytes.size - 1)))
        assertNull(V1GroupChatSnapshotCodec.decode(bytes + 0))
        assertNull(V1GroupChatSnapshotCodec.decode(bytes.copyOf().also { it[0] = 2 }))
    }

    private companion object { const val SENDER = "0102030405060708" }
}
