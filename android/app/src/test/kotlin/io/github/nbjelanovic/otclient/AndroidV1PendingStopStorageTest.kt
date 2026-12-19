package io.github.nbjelanovic.otclient

import android.app.Application
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/**
 * D-333 (I-380): a Stop sharing that waits for the device is kept in one app-private file, outside backups, across an
 * app restart and a phone restart, and is removed once every chat with that device took it.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], manifest = Config.NONE, application = Application::class)
class AndroidV1PendingStopStorageTest {
    private lateinit var context: Application
    private val file get() = context.noBackupFilesDir.resolve("v1-pending-stops")
    private var now = 1_000_000L

    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val chat = CompanionDirectBinding(peer, ByteArray(32) { (it + 0x41).toByte() })
    private val older = CompanionDirectBinding(peer, ByteArray(32) { (it + 0x61).toByte() })
    private fun key(c: CompanionDirectBinding) = checkNotNull(V1PendingStops.directKey(c))

    @Before fun clean() {
        context = RuntimeEnvironment.getApplication()
        file.delete()
        file.resolveSibling("v1-pending-stops.previous").delete()
        V1PendingStops.reset()
        V1PendingStops.elapsedMillis = { now }
    }

    @After fun restore() {
        V1PendingStops.reset()
        V1PendingStops.elapsedMillis = { System.nanoTime() / 1_000_000L }
    }

    /** The app's process ends and starts again: only what the file holds comes back. */
    private fun restartApp() {
        V1PendingStops.reset()
        V1PendingStops.attach(AndroidV1PendingStopStorage(context))
    }

    @Test fun onlyTheWaitingStopIsWrittenAndItIsGoneOnceTaken() {
        V1PendingStops.attach(AndroidV1PendingStopStorage(context))
        V1PendingStops.addChat(chat)
        val hex = peer.joinToString("") { "%02x".format(it) }
        assertEquals("MTS1\nDIRECT:$hex:${key(chat).scopeId}", file.readText(Charsets.US_ASCII))
        val due = V1PendingStops.due(listOf(chat), listOf(key(chat)))
        V1PendingStops.answered(due.single().first, key(chat), CompanionLocationStatus.OK)
        assertEquals("MTS1", file.readText(Charsets.US_ASCII))
    }

    @Test fun aWaitingStopSurvivesAnAppRestartWhileTheChatReconnects() {
        V1PendingStops.attach(AndroidV1PendingStopStorage(context))
        V1PendingStops.addChat(chat)
        // The app restarts while the device does not list the chat yet (it reconnects): the Stop waits.
        restartApp()
        assertTrue(V1PendingStops.waitingFor(chat))
        assertTrue(V1PendingStops.due(emptyList(), emptyList()).isEmpty())
        // The device lists the chat again, beside an older chat with the same device: the Stop goes to both.
        val due = V1PendingStops.due(listOf(older, chat), listOf(key(older), key(chat)))
        assertEquals(setOf(key(older), key(chat)), due.map { it.second }.toSet())
        // The app restarts again before the answers came: still kept, and it goes again.
        restartApp()
        val again = V1PendingStops.due(listOf(older, chat), listOf(key(older), key(chat)))
        assertEquals(2, again.size)
        again.forEach { V1PendingStops.answered(it.first, it.second, CompanionLocationStatus.OK) }
        assertFalse(V1PendingStops.waitingFor(chat))
        restartApp()
        assertTrue(V1PendingStops.isEmpty())
    }

    @Test fun aWaitingStopSurvivesAPhoneRestart() {
        V1PendingStops.attach(AndroidV1PendingStopStorage(context))
        V1PendingStops.addChat(chat)
        // Sent and refused just before the phone went off: it would have gone again 5 s later.
        val sent = V1PendingStops.due(listOf(chat), listOf(key(chat))).single()
        V1PendingStops.answered(sent.first, sent.second, CompanionLocationStatus.DENIED)
        // The phone restarts: its elapsed clock starts again near zero; the Stop goes as soon as the chat is listed.
        now = 5_000L
        restartApp()
        val due = V1PendingStops.due(listOf(chat), listOf(key(chat)))
        assertEquals(listOf(key(chat)), due.map { it.second })
        V1PendingStops.answered(due.single().first, key(chat), CompanionLocationStatus.OK)
        assertTrue(V1PendingStops.isEmpty())
    }

    @Test fun anUnreadableFileCountsAsEmptyAndIsReplacedWhole() {
        file.parentFile?.mkdirs()
        file.writeText("not a pending-stop file")
        val storage = AndroidV1PendingStopStorage(context)
        assertTrue(storage.load().isEmpty())
        file.writeBytes(ByteArray(9 * 1024))
        assertTrue(storage.load().isEmpty())
        V1PendingStops.attach(storage)
        V1PendingStops.addChat(chat)
        assertTrue(file.readText(Charsets.US_ASCII).startsWith("MTS1\nDIRECT:"))
    }

    @Test fun aWriteCutShortLeavesThePreviousFileToBeRead() {
        val storage = AndroidV1PendingStopStorage(context)
        assertTrue(storage.save(setOf("GROUP:-:7")))
        // As if the phone went off after the old file stepped aside and before the new one was in place.
        file.renameTo(file.resolveSibling("v1-pending-stops.previous"))
        assertEquals(setOf("GROUP:-:7"), storage.load())
        assertTrue(storage.save(setOf("GROUP:-:8")))
        assertEquals(setOf("GROUP:-:8"), storage.load())
        assertFalse(file.resolveSibling("v1-pending-stops.previous").exists())
    }

    @Test fun atMost64StopsAreKept() {
        V1PendingStops.attach(AndroidV1PendingStopStorage(context))
        repeat(70) { i -> V1PendingStops.addChat(CompanionDirectBinding(ByteArray(32) { (it + i + 1).toByte() },
            ByteArray(32) { (it + i + 0x41).toByte() })) }
        assertEquals(64, file.readText(Charsets.US_ASCII).split('\n').size - 1)
        restartApp()
        assertFalse(V1PendingStops.isEmpty())
    }
}
