package io.github.nbjelanovic.otclient

import android.content.Context
import android.util.AtomicFile
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus

/**
 * Where the waiting Stops are kept across an app or phone restart (one line per Stop: "DIRECT:<other device's public
 * key>:<chat ID>" or "GROUP:-:<group ID>"). D-333 (owner, 2026-12-18): only the waiting Stop itself is kept, and it is
 * removed once the device took it; never a position, message or other location data.
 */
internal interface V1PendingStopStorage {
    fun load(): Set<String>
    fun save(lines: Set<String>): Boolean
}

/**
 * D-333: one app-private file outside Android backups, written whole and atomically, at most [MAX_BYTES]. A file that
 * cannot be read whole counts as empty (a waiting Stop is lost then, as before D-333; the device's state still shows
 * sharing on, so Stop can be tapped again).
 */
internal class AndroidV1PendingStopStorage(context: Context) : V1PendingStopStorage {
    private val file = AtomicFile(context.noBackupFilesDir.resolve(FILE_NAME))
    /**
     * The previous file while a new one is written. A rename never replaces an existing file on every platform the
     * app's tests run on, so the old file steps aside first; a write cut short leaves it to be read instead.
     */
    private val previous = file.baseFile.resolveSibling(PREVIOUS_NAME)

    override fun load(): Set<String> = synchronized(LOCK) {
        try {
            val source = if (file.baseFile.exists() || !previous.exists()) file.baseFile else previous
            if (source.length() > MAX_BYTES) return@synchronized emptySet()
            val bytes = if (source === previous) previous.readBytes() else file.readFully()
            val lines = bytes.toString(Charsets.US_ASCII).split('\n')
            if (lines.firstOrNull() != HEADER) return@synchronized emptySet()
            lines.drop(1).filter { it.isNotEmpty() }.take(V1PendingStops.MAX_STOPS).toSet()
        } catch (_: Exception) {
            emptySet()
        }
    }

    override fun save(lines: Set<String>): Boolean = synchronized(LOCK) {
        if (lines.size > V1PendingStops.MAX_STOPS || lines.any { it.isEmpty() || '\n' in it }) return@synchronized false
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
        // AtomicFile.finishWrite can return after a failed rename, so the stored bytes are checked.
        val stored = try { file.readFully().contentEquals(bytes) } catch (_: Exception) { false }
        if (stored) previous.delete()
        stored
    }

    private companion object {
        const val FILE_NAME = "v1-pending-stops"
        const val PREVIOUS_NAME = "v1-pending-stops.previous"
        const val HEADER = "MTS1"
        /** [V1PendingStops.MAX_STOPS] lines of at most 64 + 30 characters, and the header. */
        const val MAX_BYTES = 8 * 1024L
        val LOCK = Any()
    }
}

/**
 * I-380 (2026-12-17 pm bench): a Stop sharing the device could not take (the chat was not listed on a live link, as
 * while its device restarted) waits here until the connected-device service has sent it and the device has answered,
 * whatever screen is open, while the app runs.
 *
 * #526 review: the device keeps a chat's sharing choice and carries it to the chat started again with the same device
 * (#519, I-413). So a chat's Stop is kept for the other device, not for one chat: it goes to whichever chat with that
 * device the device lists. It is let go only once the device answered it, or once this phone ended, blocked or removed
 * that device (then nothing shares with it). A group's Stop is kept for the group.
 *
 * #526 bench (2026-12-17 night): the device refused a Stop sent while its chat was not Ready, and that refusal let it
 * go, so sharing stayed on. Only a taken Stop (OK, which the device also says when it was not sharing anyway) lets it
 * go now; a refusal or no answer means "not now", and it goes again. Every Stop tapped is kept here, also one the
 * screen sends at once ([claim]).
 *
 * 2026-12-18 bench (#526 merged): the device still listed an older chat with the same device (ended earlier that day,
 * not sharing) in a lower slot. The Stop went only to that chat, the device answered OK (nothing to turn off), and the
 * Stop was let go while the chat on screen kept sharing. A chat's Stop now goes to every chat with that device the
 * device lists, and is let go only once each of them has taken it.
 */
internal object V1PendingStops {
    private class Stop(val kind: LocationAudienceKind, val peer: String?, var scopeId: Long) {
        /** When it may go (again), on the elapsed clock; 0: now. Not kept across a restart. */
        var nextAt = 0L
        /** The keys (scope IDs) it was last sent to and the device has not taken yet. */
        val out = HashSet<Long>()
        /** Sent by the screen to its own chat only: once taken, the service still sends it to every listed chat. */
        var claimed = false
        val id: String get() = peer?.let { "DIRECT:$it" } ?: "GROUP:$scopeId"
        fun line() = "${kind.name}:${peer ?: "-"}:$scopeId"
    }

    /** A Stop handed to the service and not answered this long (the link went, or the chat went meanwhile) waits again. */
    const val ANSWER_WAIT_MILLIS = 60_000L

    /** At most this many Stops wait (one per other device or group); the oldest makes room. */
    const val MAX_STOPS = 64

    /** A Stop the device refused ("not now": the chat not Ready, the device busy) goes again this much later. */
    const val REFUSED_WAIT_MILLIS = 5_000L

    private val stops = LinkedHashMap<String, Stop>()
    private var storage: V1PendingStopStorage? = null
    internal var elapsedMillis: () -> Long = { System.nanoTime() / 1_000_000L }

    /** The service attaches its storage once; the Stops it kept come back. */
    @Synchronized
    fun attach(storage: V1PendingStopStorage) {
        this.storage = storage
        runCatching { storage.load() }.getOrDefault(emptySet()).mapNotNull(::parse).forEach { stops.putIfAbsent(it.id, it) }
    }

    /** A chat's Stop: kept for the other device ([chat]'s peer). */
    @Synchronized
    fun addChat(chat: CompanionDirectBinding) {
        val key = directKey(chat) ?: return
        val stop = Stop(LocationAudienceKind.DIRECT, hex(chat.peer), key.scopeId)
        stops.remove(stop.id)
        stops[stop.id] = stop
        while (stops.size > MAX_STOPS) stops.remove(stops.keys.first())
        save()
    }

    /** I-538: a Stop for a person whose chat this phone does not know now: it goes to any chat with their device. */
    @Synchronized
    fun addPeer(peer: ByteArray) {
        if (peer.size != 32) return
        val stop = Stop(LocationAudienceKind.DIRECT, hex(peer), 0L)
        if (stop.id in stops) return
        stops[stop.id] = stop
        while (stops.size > MAX_STOPS) stops.remove(stops.keys.first())
        save()
    }

    /** A group's Stop (or a chat's, by its key alone, when the chat is not known). */
    @Synchronized
    fun addScope(key: V1LocationKey) {
        val stop = Stop(key.kind, null, key.scopeId)
        stops.remove(stop.id)
        stops[stop.id] = stop
        while (stops.size > MAX_STOPS) stops.remove(stops.keys.first())
        save()
    }

    /** A Stop waits for this chat's device. */
    @Synchronized
    fun waitingFor(chat: CompanionDirectBinding): Boolean = waitingFor(chat.peer)

    @Synchronized
    fun waitingFor(peer: ByteArray): Boolean = "DIRECT:${hex(peer)}" in stops

    @Synchronized
    fun waitingFor(key: V1LocationKey): Boolean = stops.values.any { it.peer == null && it.kind == key.kind && it.scopeId == key.scopeId }

    /** Share on tapped, the screen sent the Stop itself, or this phone ended, blocked or removed the device. */
    @Synchronized
    fun cancel(chat: CompanionDirectBinding) = cancelPeer(chat.peer)

    @Synchronized
    fun cancelPeer(peer: ByteArray) {
        if (stops.remove("DIRECT:${hex(peer)}") != null) save()
    }

    @Synchronized
    fun cancel(key: V1LocationKey) {
        if (stops.values.removeAll { it.peer == null && it.kind == key.kind && it.scopeId == key.scopeId }) save()
    }

    @Synchronized
    fun isEmpty(): Boolean = stops.isEmpty()

    /**
     * The Stops to send now, each to the location keys it goes to: a chat's to every chat with its device that the
     * device lists ([chats] whose key is in [live]), a group's when [live] has it. Each is handed out once until
     * answered (or [ANSWER_WAIT_MILLIS] passed).
     */
    @Synchronized
    fun due(chats: Collection<CompanionDirectBinding>, live: Collection<V1LocationKey>): List<Pair<String, V1LocationKey>> {
        val now = elapsedMillis()
        val out = ArrayList<Pair<String, V1LocationKey>>()
        var moved = false
        for (stop in stops.values) {
            if (now < stop.nextAt) continue
            val keys = if (stop.peer != null) {
                // Every chat with the same device, under its current keys (one started again included: the device
                // carried the choice there, #519), and any older one it still lists.
                chats.filter { hex(it.peer) == stop.peer }.mapNotNull(::directKey).filter { it in live }.distinct()
            } else {
                listOfNotNull(V1LocationKey(stop.kind, stop.scopeId).takeIf { it in live })
            }
            if (keys.isEmpty()) continue
            if (keys.size == 1 && keys[0].scopeId != stop.scopeId) { stop.scopeId = keys[0].scopeId; moved = true }
            stop.nextAt = now + ANSWER_WAIT_MILLIS
            stop.claimed = false
            stop.out.clear()
            keys.forEach { stop.out += it.scopeId; out += stop.id to it }
        }
        if (moved) save()
        return out
    }

    /**
     * The screen sends the Stop for [key] itself, now: the waiting Stop that goes to [key] is marked sent and its id
     * returned, so its answer comes to [answered]; null when none waits for it. The service still sends it to any other
     * chat with that device once that answer is in.
     */
    @Synchronized
    fun claim(key: V1LocationKey): String? {
        val stop = stops.values.firstOrNull { it.kind == key.kind && it.scopeId == key.scopeId } ?: return null
        stop.nextAt = elapsedMillis() + ANSWER_WAIT_MILLIS
        stop.out.clear()
        stop.out += key.scopeId
        stop.claimed = true
        return stop.id
    }

    /**
     * The device answered the Stop [id] sent to [key] (null: no answer, the link went). It is let go once every key
     * it went to has taken it (OK; the device also says OK when it was not sharing there). Refused (DENIED,
     * UNAVAILABLE) means "not now": it goes again [REFUSED_WAIT_MILLIS] later. No answer: at once, once the device
     * lists the chat again.
     */
    @Synchronized
    fun answered(id: String, key: V1LocationKey, status: CompanionLocationStatus?) {
        val stop = stops[id] ?: return
        if (key.scopeId !in stop.out) return
        when (status) {
            CompanionLocationStatus.OK -> {
                stop.out -= key.scopeId
                if (stop.out.isNotEmpty()) return
                if (stop.claimed) {
                    // Sent by the screen to its own chat: the service checks every other chat with that device next.
                    stop.claimed = false
                    stop.nextAt = 0L
                    return
                }
                stops.remove(id); save()
            }
            null -> stop.nextAt = 0L
            else -> stop.nextAt = elapsedMillis() + REFUSED_WAIT_MILLIS
        }
    }

    /** Tests start empty. */
    @Synchronized
    internal fun reset() {
        stops.clear()
        storage = null
    }

    private fun save() {
        runCatching { storage?.save(stops.values.map { it.line() }.toSet()) }
    }

    private fun parse(line: String): Stop? {
        val parts = line.split(':')
        if (parts.size != 3) return null
        val kind = LocationAudienceKind.entries.firstOrNull { it.name == parts[0] } ?: return null
        val peer = parts[1].takeIf { it != "-" }
        if (peer != null && (peer.length != 64 || !peer.all { it in '0'..'9' || it in 'a'..'f' })) return null
        if (kind == LocationAudienceKind.DIRECT && peer == null) return null
        val id = parts[2].toLongOrNull()?.takeIf { it != 0L } ?: return null
        return Stop(kind, peer, id)
    }

    private fun hex(bytes: ByteArray) = bytes.joinToString("") { "%02x".format(it) }

    /** A chat's location key: the first 8 bytes of its scope, little-endian (as the device keeps it). */
    fun directKey(chat: CompanionDirectBinding): V1LocationKey? {
        val scope = chat.scope
        if (scope.size < 8) return null
        var id = 0L
        for (i in 7 downTo 0) id = (id shl 8) or (scope[i].toLong() and 0xff)
        return id.takeIf { it != 0L }?.let { V1LocationKey(LocationAudienceKind.DIRECT, it) }
    }
}
