package io.github.nbjelanovic.otclient

import android.content.Context
import android.util.AtomicFile
import io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailReplyToken
import java.io.FileNotFoundException
import java.util.Base64

/**
 * D-271 (DESIGN.md 5.1): the phone's contact memory. Every board this phone completed a chat with: its identity
 * key, the device's own name (D-287), when it was first seen and how it was added. It lives on the phone only and
 * survives ending a chat, so a later Add a person list can mark the board Known (by its reply token) and warn when
 * another board uses a contact's name. There is no Verified (D-289).
 */
internal class V1ContactMemory(private val nowMillis: () -> Long = System::currentTimeMillis) {
    private var storage: V1ContactStorage? = null
    private val contacts = ArrayList<MeshTrailContact>()
    /** The stored file could not be read whole: it is kept as it is and never written over. */
    var readOnly = false
        private set
    /** Raised after each change, for the screens. */
    var revision = 0
        private set

    /**
     * Reads the stored contacts once; later calls keep what is in memory. A line that cannot be read is skipped on
     * its own; the file as it was is first kept aside ([V1ContactStorage.keep]), and if that fails, or the file
     * cannot be read at all (an unknown version, damage), nothing is ever written over it.
     */
    @Synchronized
    fun attach(storage: V1ContactStorage) {
        if (this.storage != null) return
        this.storage = storage
        val loaded = when (val load = storage.read()) {
            V1ContactLoad.Empty -> emptyList()
            V1ContactLoad.Unreadable -> { readOnly = true; storage.keep(); emptyList() }
            is V1ContactLoad.Loaded -> {
                if (load.skipped > 0 && !storage.keep()) readOnly = true
                load.contacts
            }
        }
        // A contact remembered in this process before the file was read stays.
        val merged = (loaded + contacts).distinctBy { it.key.toList() }
        contacts.clear()
        contacts += merged
        while (contacts.size > MAX_CONTACTS && evictOne()) Unit
        revision++
    }

    @Synchronized
    fun all(): List<MeshTrailContact> = contacts.toList()

    @Synchronized
    fun find(key: ByteArray): MeshTrailContact? = contacts.firstOrNull { it.sameKey(key) }

    /**
     * Remembers a board this phone completed a chat with. An existing contact keeps its first-seen date and its name;
     * [name] is set only where none is stored yet. Past [MAX_CONTACTS] the oldest contact gives way (D-289).
     *
     * D-287: [name] is the device's own name, sent inside the chat's authenticated session; the first one is kept.
     * A later, different name from the same device never replaces it: otherwise a device could rename itself to
     * another contact's name and then be shown, and marked Known in Add a person, under that name, where the lookalike
     * warning (DESIGN.md 5.1) now catches it. Names are not unique (D-290): two contacts may both be called David, and
     * the person tells them apart with a nickname kept beside this memory. Taking a changed name needs the person
     * (the post-handshake card, DESIGN.md 3.4, not built yet).
     */
    @Synchronized
    fun remember(key: ByteArray, name: String = "", source: MeshTrailContactSource): Boolean {
        if (key.size != MeshTrailReplyToken.KEY_BYTES || key.all { it == 0.toByte() } || !nameFits(name)) return false
        val index = contacts.indexOfFirst { it.sameKey(key) }
        if (index >= 0) {
            val old = contacts[index]
            if (name.isEmpty() || old.name.isNotEmpty()) return false
            contacts[index] = old.copy(name = name)
        } else {
            if (contacts.size >= MAX_CONTACTS && !evictOne()) return false
            contacts += MeshTrailContact(key, name, nowMillis(), source)
        }
        save()
        return true
    }

    /** The person renamed a contact themselves. */
    @Synchronized
    fun rename(key: ByteArray, name: String): Boolean {
        if (!nameFits(name)) return false
        val index = contacts.indexOfFirst { it.sameKey(key) }
        if (index < 0 || name == contacts[index].name) return false
        contacts[index] = contacts[index].copy(name = name)
        save()
        return true
    }

    /**
     * I-336 (D-285 item 8): Remove from contacts. The screens offer it only while this phone has no chat with that
     * device ([V1ContactsRules.canRemove]); the device's blocked list is the device's own and is not changed here.
     */
    @Synchronized
    fun remove(key: ByteArray): Boolean {
        val index = contacts.indexOfFirst { it.sameKey(key) }
        if (index < 0) return false
        contacts.removeAt(index)
        save()
        return true
    }

    /** The oldest contact gives way; false only when there is none. */
    private fun evictOne(): Boolean {
        val oldest = contacts.withIndex().minByOrNull { it.value.firstSeenMillis } ?: return false
        contacts.removeAt(oldest.index)
        return true
    }

    private fun save() {
        revision++
        // Never a file the next start would refuse: the oldest contacts give way first; if it still does not fit,
        // nothing is written (the change stays in memory).
        while (V1ContactCodec.encode(contacts).size > V1ContactCodec.MAX_BYTES && evictOne()) Unit
        val bytes = V1ContactCodec.encode(contacts)
        if (!readOnly && bytes.size <= V1ContactCodec.MAX_BYTES) storage?.write(contacts.toList())
    }

    companion object {
        const val MAX_CONTACTS = 200
        /** The longest name the device keeps (its public profile limit). */
        const val MAX_NAME_BYTES = CompanionPublicProfileCodec.MAX_NAME_BYTES

        fun nameFits(name: String) = name.toByteArray(Charsets.UTF_8).size <= MAX_NAME_BYTES &&
            !name.codePoints().anyMatch { it in 0xd800..0xdfff }
    }
}

internal sealed interface V1ContactLoad {
    /** No file yet. */
    data object Empty : V1ContactLoad
    /** The contacts read; [skipped] lines could not be read and were left out. */
    data class Loaded(val contacts: List<MeshTrailContact>, val skipped: Int = 0) : V1ContactLoad
    /** A file this app cannot read (another version, damage): keep it, never write over it. */
    data object Unreadable : V1ContactLoad
}

internal interface V1ContactStorage {
    fun read(): V1ContactLoad
    fun write(contacts: List<MeshTrailContact>): Boolean
    /**
     * Keeps a copy of the file as it is now before it is written over or set aside. A copy of the same bytes counts;
     * a different damaged file gets its own copy, never written over an older one. False when no copy could be made
     * (then the file is never written over).
     */
    fun keep(): Boolean
}

/**
 * The stored form: a "MTC1" line, then one line per contact: key (hex), first seen (ms), a 0/1 column, source,
 * name (Base64 of UTF-8). A line that cannot be read is skipped on its own; another first line is another version.
 * The 0/1 column held Verified, dropped by D-289: it is always written 0 (so earlier app builds still read the file)
 * and read and ignored, so a file that still says 1 loads as before.
 */
internal object V1ContactCodec {
    private const val HEADER = "MTC1"
    const val MAX_BYTES = 64 * 1024

    fun encode(contacts: List<MeshTrailContact>): ByteArray = buildString {
        append(HEADER).append('\n')
        contacts.forEach { c ->
            append(c.key.joinToString("") { "%02x".format(it.toInt() and 0xff) }).append('\t')
            append(c.firstSeenMillis).append('\t')
            append('0').append('\t')  // the former Verified column (D-289)
            append(c.source.name).append('\t')
            append(Base64.getEncoder().encodeToString(c.name.toByteArray(Charsets.UTF_8))).append('\n')
        }
    }.toByteArray(Charsets.US_ASCII)

    fun decode(bytes: ByteArray): V1ContactLoad {
        if (bytes.size > MAX_BYTES) return V1ContactLoad.Unreadable
        val lines = bytes.toString(Charsets.US_ASCII).split('\n').filter { it.isNotEmpty() }
        if (lines.firstOrNull() != HEADER) return V1ContactLoad.Unreadable
        val contacts = ArrayList<MeshTrailContact>()
        var skipped = 0
        for (line in lines.drop(1)) {
            val contact = line(line)
            if (contact == null || contacts.any { it.sameKey(contact.key) }) skipped++ else contacts += contact
        }
        return V1ContactLoad.Loaded(contacts, skipped)
    }

    private fun line(line: String): MeshTrailContact? {
        val f = line.split('\t')
        if (f.size != 5 || f[0].length != MeshTrailReplyToken.KEY_BYTES * 2) return null
        val key = f[0].chunked(2).map { it.toIntOrNull(16)?.toByte() ?: return null }.toByteArray()
        if (key.all { it == 0.toByte() }) return null
        val seen = f[1].toLongOrNull() ?: return null
        if (f[2] != "0" && f[2] != "1") return null  // the former Verified column (D-289): read, ignored
        val source = MeshTrailContactSource.entries.firstOrNull { it.name == f[3] } ?: return null
        val name = try {
            Charsets.UTF_8.newDecoder().decode(java.nio.ByteBuffer.wrap(Base64.getDecoder().decode(f[4]))).toString()
        } catch (_: Exception) { return null }
        return MeshTrailContact(key, name, seen, source)
    }
}

/** App-private, not backed up (the same place as the inbox). Identity keys are public, the list is private. */
internal class AndroidV1ContactStorage(context: Context) : V1ContactStorage {
    private val file = AtomicFile(context.noBackupFilesDir.resolve(FILE_NAME))
    private val kept = (1..KEPT_COPIES).map { AtomicFile(file.baseFile.resolveSibling(KEPT_NAME + it)) }

    /**
     * I-336, I-337: the file beside the contacts that holds this phone's nicknames (D-290) and muted chats (D-285
     * item 7), in the same private folder, not backed up ([V1ContactPrefsCodec]).
     */
    val prefs: V1ContactPrefsStorage = object : V1ContactPrefsStorage {
        private val prefsFile = AtomicFile(file.baseFile.resolveSibling(PREFS_NAME))

        override fun read(): ByteArray? = synchronized(LOCK) {
            try {
                // The size is checked before anything is read.
                if (prefsFile.baseFile.length() > V1ContactPrefsCodec.MAX_BYTES) null else prefsFile.readFully()
            } catch (_: FileNotFoundException) {
                ByteArray(0)
            } catch (_: Exception) {
                null
            }
        }

        override fun write(bytes: ByteArray): Boolean = synchronized(LOCK) {
            bytes.size <= V1ContactPrefsCodec.MAX_BYTES && commit(prefsFile, bytes)
        }
    }

    override fun read(): V1ContactLoad = synchronized(LOCK) {
        try {
            // The size is checked before anything is read.
            if (file.baseFile.length() > V1ContactCodec.MAX_BYTES) V1ContactLoad.Unreadable
            else V1ContactCodec.decode(file.readFully())
        } catch (_: FileNotFoundException) {
            V1ContactLoad.Empty
        } catch (_: Exception) {
            V1ContactLoad.Unreadable
        }
    }

    override fun write(contacts: List<MeshTrailContact>): Boolean = synchronized(LOCK) {
        val bytes = V1ContactCodec.encode(contacts)
        bytes.size <= V1ContactCodec.MAX_BYTES && commit(file, bytes)
    }

    override fun keep(): Boolean = synchronized(LOCK) {
        if (file.baseFile.length() > V1ContactCodec.MAX_BYTES) return@synchronized false
        val bytes = try { file.readFully() } catch (_: Exception) { return@synchronized false }
        for (copy in kept) {
            if (!copy.baseFile.exists()) return@synchronized commit(copy, bytes)
            val old = try { copy.readFully() } catch (_: Exception) { null }
            if (old != null && old.contentEquals(bytes)) return@synchronized true
        }
        false  // every copy holds an older damaged file: keep them all, write nothing
    }

    private fun commit(target: AtomicFile, bytes: ByteArray): Boolean {
        val stream = try { target.startWrite() } catch (_: Exception) { return false }
        return try {
            stream.write(bytes)
            stream.fd.sync()
            target.finishWrite(stream)
            true
        } catch (_: Exception) {
            try { target.failWrite(stream) } catch (_: Exception) { /* nothing more to do */ }
            false
        }
    }

    private companion object {
        const val FILE_NAME = "v1-contacts"
        /** "v1-contacts.kept1" to "v1-contacts.kept4". */
        const val KEPT_NAME = "v1-contacts.kept"
        const val KEPT_COPIES = 4
        /** I-336, I-337: nicknames and muted chats ([prefs]). */
        const val PREFS_NAME = "v1-contact-prefs"
        val LOCK = Any()
    }
}
