package io.github.nbjelanovic.otclient

import android.app.Application
import org.junit.Assert.assertArrayEquals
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
 * #467 review (I-236): the chat file's three answers on the phone's own storage class. The host has no Android
 * Keystore, so a well-formed file reads as "failed this time" here, which is the transient case.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], manifest = Config.NONE, application = Application::class)
class AndroidV1DirectChatStorageTest {
    private lateinit var context: Application
    private val dir get() = context.noBackupFilesDir
    private val main get() = dir.resolve("v1-direct-chats.bin")
    private val bad get() = dir.resolve("v1-direct-chats.bin.bad")

    @Before fun clean() {
        context = RuntimeEnvironment.getApplication()
        dir.listFiles()?.filter { it.name.startsWith("v1-direct-chats") }?.forEach { it.delete() }
    }

    /** The file's form: version byte, 12-byte IV, ciphertext with its 16-byte tag. */
    private fun wellFormed() = ByteArray(1 + 12 + 16 + 40) { (it * 7).toByte() }.also { it[0] = 1 }

    @Test fun noFileIsAnEmptySnapshot() {
        assertEquals(V1DirectChatLoad.Found(V1DirectChatSnapshot()), AndroidV1DirectChatStorage(context).load())
    }

    @Test fun aLeftOverUnfinishedWriteIsStillNoFile() {
        dir.resolve("v1-direct-chats.bin.new").writeBytes(byteArrayOf(1, 2, 3))
        assertEquals(V1DirectChatLoad.Found(V1DirectChatSnapshot()), AndroidV1DirectChatStorage(context).load())
    }

    @Test fun aFileOfAnotherVersionOrSizeIsUnreadableForGood() {
        val storage = AndroidV1DirectChatStorage(context)
        main.writeBytes(wellFormed().also { it[0] = 2 })
        assertEquals(V1DirectChatLoad.Unreadable, storage.load())
        main.writeBytes(byteArrayOf(1, 2, 3))
        assertEquals(V1DirectChatLoad.Unreadable, storage.load())
    }

    @Test fun aKeystoreErrorIsAFailureThisTimeAndLeavesTheFileAlone() {
        val storage = AndroidV1DirectChatStorage(context)
        val kept = wellFormed()
        main.writeBytes(kept)
        assertEquals(V1DirectChatLoad.Failed, storage.load())
        assertArrayEquals(kept, main.readBytes())
        assertFalse(bad.exists())
    }

    @Test fun anUnreadableFileIsMovedAsideAsItIsAndAnOlderCopyIsReplaced() {
        val storage = AndroidV1DirectChatStorage(context)
        val first = byteArrayOf(2, 9, 9, 9)
        main.writeBytes(first)
        assertTrue(storage.keepAside())
        assertArrayEquals(first, bad.readBytes())
        assertFalse(main.exists())
        assertEquals(V1DirectChatLoad.Found(V1DirectChatSnapshot()), storage.load())
        val second = byteArrayOf(3, 8, 8)
        main.writeBytes(second)
        assertTrue(storage.keepAside())
        assertArrayEquals("one copy: the newest unreadable file", second, bad.readBytes())
        assertTrue("nothing to move is fine", storage.keepAside())
    }
}
