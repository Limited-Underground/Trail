package io.github.nbjelanovic.otclient

import android.content.Context
import android.util.AtomicFile

/**
 * Where this phone keeps whom it shares its location with, across an app or phone restart: one line per person,
 * "<their device's public key in hex>:1". D-346 (owner, 2026-12-20), kept as D-333 keeps waiting Stops: only the other
 * device's key and the on flag, never a position, message, name or other location data; removed once sharing is
 * stopped.
 */
internal interface V1RememberedSharingStorage {
    fun load(): Set<String>
    fun save(lines: Set<String>): Boolean
}

/** D-346: one app-private file outside Android backups, written whole and atomically, at most [MAX_BYTES]. */
internal class AndroidV1RememberedSharingStorage(context: Context) : V1RememberedSharingStorage {
    private val file = AtomicFile(context.noBackupFilesDir.resolve(FILE_NAME))
    /** The previous file while a new one is written (a rename never replaces a file on every platform). */
    private val previous = file.baseFile.resolveSibling(PREVIOUS_NAME)

    override fun load(): Set<String> = synchronized(LOCK) {
        try {
            val source = if (file.baseFile.exists() || !previous.exists()) file.baseFile else previous
            if (source.length() > MAX_BYTES) return@synchronized emptySet()
            val bytes = if (source === previous) previous.readBytes() else file.readFully()
            val lines = bytes.toString(Charsets.US_ASCII).split('\n')
            if (lines.firstOrNull() != HEADER) return@synchronized emptySet()
            lines.drop(1).filter { it.isNotEmpty() }.take(V1RememberedSharing.MAX_PEOPLE).toSet()
        } catch (_: Exception) {
            emptySet()
        }
    }

    override fun save(lines: Set<String>): Boolean = synchronized(LOCK) {
        if (lines.size > V1RememberedSharing.MAX_PEOPLE || lines.any { it.isEmpty() || '\n' in it }) {
            return@synchronized false
        }
        val bytes = (listOf(HEADER) + lines.sorted()).joinToString("\n").toByteArray(Charsets.US_ASCII)
        if (bytes.size > MAX_BYTES) return@synchronized false
        try {
            if (file.baseFile.exists()) {
                previous.delete()
                if (!file.baseFile.renameTo(previous)) return@synchronized false
            }
        } catch (_: Exception) {
            return@synchronized false
        }
        val stream = try { file.startWrite() } catch (_: Exception) { return@synchronized false }
        try {
            stream.write(bytes)
            stream.fd.sync()
            file.finishWrite(stream)
        } catch (_: Exception) {
            try { file.failWrite(stream) } catch (_: Exception) { /* nothing more to do */ }
            return@synchronized false
        }
        val stored = try { file.readFully().contentEquals(bytes) } catch (_: Exception) { false }
        if (stored) previous.delete()
        stored
    }

    private companion object {
        const val FILE_NAME = "v1-shared-people"
        const val PREVIOUS_NAME = "v1-shared-people.previous"
        const val HEADER = "MTP1"
        /** [V1RememberedSharing.MAX_PEOPLE] lines of 64 + 2 characters, and the header. */
        const val MAX_BYTES = 8 * 1024L
        val LOCK = Any()
    }
}

/**
 * D-346 (I-431, with D-335): End leaves sharing on, and the phone remembers per person (their device's key) that it
 * shares with them. When a new chat with that person is Ready, the connected-device service turns sharing on for it by
 * itself. Stop sharing forgets the person. Turning sharing on in a chat remembers them.
 */
internal object V1RememberedSharing {
    /** At most this many people are remembered; the oldest makes room. */
    const val MAX_PEOPLE = 64

    private val people = LinkedHashSet<String>()
    private var storage: V1RememberedSharingStorage? = null

    /** The service attaches its storage once; the people it kept come back. */
    @Synchronized
    fun attach(storage: V1RememberedSharingStorage) {
        this.storage = storage
        runCatching { storage.load() }.getOrDefault(emptySet()).mapNotNull(::parse).forEach { people += it }
    }

    /** Only once the service attached the storage: a process without it (tests of other parts) remembers no one. */
    @Synchronized
    fun shares(peer: ByteArray): Boolean = storage != null && hex(peer)?.let { it in people } == true

    @Synchronized
    fun remember(peer: ByteArray) {
        if (storage == null) return
        val key = hex(peer) ?: return
        people.remove(key)
        people += key
        while (people.size > MAX_PEOPLE) people.remove(people.first())
        save()
    }

    @Synchronized
    fun forget(peer: ByteArray) {
        if (storage == null) return
        val key = hex(peer) ?: return
        if (people.remove(key)) save()
    }

    /** Tests start with no one remembered and no storage. */
    @Synchronized
    internal fun reset() {
        people.clear()
        storage = null
    }

    private fun save() {
        storage?.save(people.map { "$it:1" }.toSet())
    }

    private fun parse(line: String): String? {
        val parts = line.split(':')
        if (parts.size != 2 || parts[1] != "1") return null
        return parts[0].takeIf { it.length == 64 && it.all { c -> c in '0'..'9' || c in 'a'..'f' } }
    }

    private fun hex(peer: ByteArray): String? =
        peer.takeIf { it.size == 32 }?.joinToString("") { "%02x".format(it) }
}
