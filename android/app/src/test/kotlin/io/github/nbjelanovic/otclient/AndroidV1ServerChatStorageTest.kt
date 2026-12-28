package io.github.nbjelanovic.otclient

import android.app.Application
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/** D-426: the chats with group servers have a file of their own, with the same three answers. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], manifest = Config.NONE, application = Application::class)
class AndroidV1ServerChatStorageTest {
    @Test fun theServerChatFileIsSeparateAndNeverWrittenOverUnread() {
        val context = RuntimeEnvironment.getApplication()
        val main = context.noBackupFilesDir.resolve("v1-server-chats.bin")
        val bad = context.noBackupFilesDir.resolve("v1-server-chats.bin.bad")
        val group = context.noBackupFilesDir.resolve("v1-group-chats.bin")
        listOf(main, bad, group).forEach { it.delete() }
        val storage = AndroidV1ServerChatStorage(context)
        group.writeBytes(byteArrayOf(9))
        assertTrue((storage.load() as V1ServerChatLoad.Found).snapshot.chats.isEmpty())
        // The host has no Android Keystore: a well-formed file fails this time and is left alone.
        val kept = ByteArray(1 + 12 + 16 + 40) { (it * 7).toByte() }.also { it[0] = 1 }
        main.writeBytes(kept)
        assertEquals(V1ServerChatLoad.Failed, storage.load())
        assertArrayEquals(kept, main.readBytes())
        main.writeBytes(byteArrayOf(2, 9, 9))
        assertEquals(V1ServerChatLoad.Unreadable, storage.load())
        assertTrue(storage.keepAside())
        assertArrayEquals(byteArrayOf(2, 9, 9), bad.readBytes())
        assertFalse(main.exists())
        assertArrayEquals(byteArrayOf(9), group.readBytes())
    }
}
