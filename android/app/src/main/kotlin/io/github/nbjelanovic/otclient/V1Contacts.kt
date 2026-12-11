package io.github.nbjelanovic.otclient

import android.content.Context
import android.util.AtomicFile
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailReplyToken
import java.io.FileNotFoundException
import java.util.Base64

/**
 * D-271 (DESIGN.md 5.1): the phone's contact memory. Every board this phone completed a chat with: its identity
 * key, the name the person knows it by, when it was first seen, Verified, and how it was added. It lives on the
 * phone only and survives ending a chat, so a later Add a person list can mark the board Known (by its reply
 * token) and warn when another board uses a contact's name.
 */
internal class V1ContactMemory(private val nowMillis: () -> Long = System::currentTimeMillis) {
    private var storage: V1ContactStorage? = null
    private val contacts = ArrayList<MeshTrailContact>()
    /** Raised after each change, for the screens. */
    var revision = 0
        private set

    /** Reads the stored contacts once; later calls keep what is in memory. */
    @Synchronized
    fun attach(storage: V1ContactStorage) {
        if (this.storage != null) return
        this.storage = storage
        val loaded = storage.read() ?: return
        // A contact remembered in this process before the file was read stays.
        val merged = (loaded + contacts).distinctBy { it.key.toList() }
        contacts.clear()
        contacts += merged.takeLast(MAX_CONTACTS)
        revision++
    }

    @Synchronized
    fun all(): List<MeshTrailContact> = contacts.toList()

    @Synchronized
    fun find(key: ByteArray): MeshTrailContact? = contacts.firstOrNull { it.sameKey(key) }

    /**
     * Remembers a board this phone completed a chat with. An existing contact keeps its first-seen date and
     * Verified; a non-empty [name] replaces the stored one. The oldest contact gives way past [MAX_CONTACTS].
     */
    @Synchronized
    fun remember(key: ByteArray, name: String = "", source: MeshTrailContactSource): Boolean {
        if (key.size != MeshTrailReplyToken.KEY_BYTES || key.all { it == 0.toByte() }) return false
        val index = contacts.indexOfFirst { it.sameKey(key) }
        if (index >= 0) {
            val old = contacts[index]
            if (name.isEmpty() || name == old.name) return false
            contacts[index] = old.copy(name = name)
        } else {
            contacts += MeshTrailContact(key, name, nowMillis(), verified = false, source)
            while (contacts.size > MAX_CONTACTS) contacts.removeAt(0)
        }
        save()
        return true
    }

    @Synchronized
    fun verify(key: ByteArray): Boolean {
        val index = contacts.indexOfFirst { it.sameKey(key) }
        if (index < 0 || contacts[index].verified) return false
        contacts[index] = contacts[index].copy(verified = true)
        save()
        return true
    }

    private fun save() {
        revision++
        storage?.write(contacts.toList())
    }

    companion object {
        const val MAX_CONTACTS = 200
    }
}

internal interface V1ContactStorage {
    /** Null when nothing could be read (no file, or a damaged one): the memory starts empty. */
    fun read(): List<MeshTrailContact>?
    fun write(contacts: List<MeshTrailContact>): Boolean
}

/**
 * The stored form: a "MTC1" line, then one line per contact: key (hex), first seen (ms), verified (0/1), source,
 * name (Base64 of UTF-8). A damaged file reads as nothing rather than as part of a list.
 */
internal object V1ContactCodec {
    private const val HEADER = "MTC1"
    private const val MAX_BYTES = 64 * 1024

    fun encode(contacts: List<MeshTrailContact>): ByteArray = buildString {
        append(HEADER).append('\n')
        contacts.forEach { c ->
            append(c.key.joinToString("") { "%02x".format(it.toInt() and 0xff) }).append('\t')
            append(c.firstSeenMillis).append('\t')
            append(if (c.verified) '1' else '0').append('\t')
            append(c.source.name).append('\t')
            append(Base64.getEncoder().encodeToString(c.name.toByteArray(Charsets.UTF_8))).append('\n')
        }
    }.toByteArray(Charsets.US_ASCII)

    fun decode(bytes: ByteArray): List<MeshTrailContact>? {
        if (bytes.size > MAX_BYTES) return null
        val lines = bytes.toString(Charsets.US_ASCII).split('\n').filter { it.isNotEmpty() }
        if (lines.firstOrNull() != HEADER) return null
        return lines.drop(1).map { line ->
            val f = line.split('\t')
            if (f.size != 5 || f[0].length != MeshTrailReplyToken.KEY_BYTES * 2) return null
            val key = f[0].chunked(2).map { it.toIntOrNull(16)?.toByte() ?: return null }.toByteArray()
            val seen = f[1].toLongOrNull() ?: return null
            val verified = when (f[2]) { "1" -> true; "0" -> false; else -> return null }
            val source = MeshTrailContactSource.entries.firstOrNull { it.name == f[3] } ?: return null
            val name = try { String(Base64.getDecoder().decode(f[4]), Charsets.UTF_8) } catch (_: IllegalArgumentException) { return null }
            MeshTrailContact(key, name, seen, verified, source)
        }
    }
}

/** App-private, not backed up (the same place as the inbox). Identity keys are public, the list is private. */
internal class AndroidV1ContactStorage(context: Context) : V1ContactStorage {
    private val file = AtomicFile(context.noBackupFilesDir.resolve(FILE_NAME))

    override fun read(): List<MeshTrailContact>? = synchronized(LOCK) {
        try {
            V1ContactCodec.decode(file.readFully())
        } catch (_: FileNotFoundException) {
            null
        } catch (_: Exception) {
            null
        }
    }

    override fun write(contacts: List<MeshTrailContact>): Boolean = synchronized(LOCK) {
        val stream = try { file.startWrite() } catch (_: Exception) { return@synchronized false }
        try {
            stream.write(V1ContactCodec.encode(contacts))
            stream.fd.sync()
            file.finishWrite(stream)
            true
        } catch (_: Exception) {
            try { file.failWrite(stream) } catch (_: Exception) { /* nothing more to do */ }
            false
        }
    }

    private companion object {
        const val FILE_NAME = "v1-contacts"
        val LOCK = Any()
    }
}
