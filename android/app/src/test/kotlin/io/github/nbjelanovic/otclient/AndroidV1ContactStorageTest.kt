package io.github.nbjelanovic.otclient

import android.app.Application
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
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

/** D-271 (DESIGN.md 5.1): the contact file on the phone; damaged files are kept, never written over. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], manifest = Config.NONE, application = Application::class)
class AndroidV1ContactStorageTest {
    private lateinit var context: Application
    private val dir get() = context.noBackupFilesDir
    private val main get() = dir.resolve("v1-contacts")
    private fun kept(n: Int) = dir.resolve("v1-contacts.kept$n")

    @Before fun clean() {
        context = RuntimeEnvironment.getApplication()
        dir.listFiles()?.filter { it.name.startsWith("v1-contacts") }?.forEach { it.delete() }
    }

    private fun key(i: Int) = ByteArray(32) { (it + 1).toByte() }.also { it[0] = i.toByte() }

    @Test fun contactsRoundTripThroughTheFile() {
        val storage = AndroidV1ContactStorage(context)
        assertEquals(V1ContactLoad.Empty, storage.read())
        val list = listOf(MeshTrailContact(key(1), "Ana", 5, verified = true, MeshTrailContactSource.QR))
        assertTrue(storage.write(list))
        assertEquals(V1ContactLoad.Loaded(list), storage.read())
    }

    @Test fun eachDifferentDamagedFileGetsItsOwnCopy() {
        val storage = AndroidV1ContactStorage(context)
        val first = "MTC1\nbroken line one\n".toByteArray()
        main.writeBytes(first)
        assertTrue(storage.keep())
        assertArrayEquals(first, kept(1).readBytes())
        assertTrue(storage.keep())                    // the same bytes: no second copy
        assertFalse(kept(2).exists())
        val second = "MTC1\nbroken line two\n".toByteArray()
        main.writeBytes(second)
        assertTrue(storage.keep())                    // a different damaged file: its own copy
        assertArrayEquals(first, kept(1).readBytes())
        assertArrayEquals(second, kept(2).readBytes())
        for (n in 3..4) { main.writeBytes("MTC1\nbroken $n\n".toByteArray()); assertTrue(storage.keep()) }
        main.writeBytes("MTC1\nbroken 5\n".toByteArray())
        assertFalse(storage.keep())                   // every copy is taken: nothing is written over
        assertArrayEquals(first, kept(1).readBytes())
        // Then the memory never writes over that file.
        val memory = V1ContactMemory { 1L }
        memory.attach(storage)
        assertTrue(memory.readOnly)
        assertTrue(memory.remember(key(2), "", MeshTrailContactSource.CODE))
        assertArrayEquals("MTC1\nbroken 5\n".toByteArray(), main.readBytes())
    }

    @Test fun anOversizedFileIsUnreadableAndNeverWrittenOver() {
        val storage = AndroidV1ContactStorage(context)
        val big = ByteArray(V1ContactCodec.MAX_BYTES + 1) { 'A'.code.toByte() }
        main.writeBytes(big)
        assertEquals(V1ContactLoad.Unreadable, storage.read())
        assertFalse(storage.keep())
        val memory = V1ContactMemory { 1L }
        memory.attach(storage)
        assertTrue(memory.readOnly)
        memory.remember(key(3), "", MeshTrailContactSource.CODE)
        assertEquals(big.size.toLong(), main.length())
    }
}
