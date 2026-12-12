package io.github.nbjelanovic.otclient

import android.app.Application
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/**
 * I-336, I-337 (D-290, D-285 item 7): nicknames and muted chats live in one private file beside the contact file,
 * in the folder that is not backed up; a file this app can't read is kept and never written over.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], manifest = Config.NONE, application = Application::class)
class V1ContactPrefsStoreTest {
    private lateinit var context: Application
    private val file get() = context.noBackupFilesDir.resolve("v1-contact-prefs")

    @Before fun clean() {
        context = RuntimeEnvironment.getApplication()
        context.noBackupFilesDir.listFiles()?.filter { it.name.startsWith("v1-contact-prefs") }?.forEach { it.delete() }
    }

    private fun key(seed: Int) = ByteArray(32) { (seed + it).toByte() }
    private fun chat(seed: Int, scope: Int) = CompanionDirectBinding(key(seed), ByteArray(32) { (scope + it).toByte() })
    private fun stored() = StoredV1ContactPrefs(AndroidV1ContactStorage(context).prefs)

    private class MemoryStorage : V1ContactPrefsStorage {
        var bytes = ByteArray(0)
        var writes = 0
        override fun read() = bytes
        override fun write(bytes: ByteArray): Boolean { this.bytes = bytes; writes++; return true }
    }

    @Test fun nicknamesAndMutesComeBackFromTheFile() {
        // The changes, as the screens make them.
        val memory = MemoryStorage()
        val prefs = StoredV1ContactPrefs(memory)
        assertNull(prefs.nickname(key(1)))
        assertTrue(prefs.setNickname(key(1), "David (bike)"))
        assertTrue(prefs.setNickname(key(2), "Ana \u0160"))
        assertTrue(prefs.setMuted(chat(1, 0x41), true))
        assertTrue(prefs.setMuted(chat(2, 0x41), true))
        // Remove from contacts forgets that device only, its mutes included.
        assertTrue(prefs.forget(key(1)))
        assertNull(prefs.nickname(key(1)))
        assertFalse(prefs.muted(chat(1, 0x41)))
        assertEquals(5, memory.writes)
        // Written once to the private file (one write per test: a host on Windows can't replace a file by
        // renaming over it, as AtomicFile does on the phone), then read back as the app does after a restart.
        assertTrue(AndroidV1ContactStorage(context).prefs.write(memory.bytes))
        assertTrue(file.exists())
        val again = stored()
        assertEquals("Ana \u0160", again.nickname(key(2)))
        assertTrue(again.muted(chat(2, 0x41)))
        assertFalse(again.muted(chat(2, 0x51)))
        assertNull(again.nickname(key(1)))
        // Nothing but the header, keys, the nickname in Base64 and the mute keys is written.
        val text = file.readText(Charsets.US_ASCII)
        assertTrue(text.startsWith("MTP1\n"))
        assertFalse(text.contains("Ana"))
    }

    @Test fun aFileThisAppCannotReadIsNeverWrittenOver() {
        val damaged = "MTX9\nsomething else\n".toByteArray()
        file.parentFile?.mkdirs()
        file.writeBytes(damaged)
        val prefs = stored()
        assertNull(prefs.nickname(key(1)))
        assertFalse(prefs.setNickname(key(1), "Ana"))
        assertFalse(prefs.setMuted(chat(1, 0x41), true))
        assertTrue((prefs as StoredV1ContactPrefs).readOnly)
        assertArrayEquals(damaged, file.readBytes())
    }

    @Test fun badLinesAreSkippedAndTheStoreIsBounded() {
        val peer = V1ContactPrefsRules.peerKey(key(1))
        val name = java.util.Base64.getEncoder().encodeToString("Ana".toByteArray())
        val decoded = V1ContactPrefsCodec.decode(
            "MTP1\nN\t$peer\t$name\nN\tnot-a-key\t$name\nM\t$peer\nX\tjunk\nN\t$peer\t!!!\n".toByteArray())!!
        assertEquals(mapOf(peer to "Ana"), decoded.first)
        assertTrue(decoded.second.isEmpty())
        assertNull(V1ContactPrefsCodec.decode("other\n".toByteArray()))

        val prefs = StoredV1ContactPrefs(MemoryStorage())
        fun numbered(n: Int) = ByteArray(32).also { k -> k[0] = (n shr 8).toByte(); k[1] = n.toByte(); k[2] = 1 }
        repeat(V1ContactPrefsCodec.MAX_ENTRIES) { assertTrue(prefs.setNickname(numbered(it), "N$it")) }
        assertFalse(prefs.setNickname(key(200), "One more"))
        assertNull(prefs.nickname(key(200)))
        // Taking one away still works at the limit.
        assertTrue(prefs.setNickname(numbered(0), null))
        assertTrue(prefs.setNickname(key(200), "One more"))
    }
}
