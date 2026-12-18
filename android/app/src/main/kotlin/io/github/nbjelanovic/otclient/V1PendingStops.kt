package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus

/**
 * Where the waiting Stops could be kept across an app restart (one line per Stop). Not attached in the app yet: a new
 * phone store needs the owner's approval under the release privacy boundary (#526 CI); until then a Stop waits only
 * while the app runs (the connected-device service keeps it, whatever screen is open).
 */
internal interface V1PendingStopStorage {
    fun load(): Set<String>
    fun save(lines: Set<String>): Boolean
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
        stops[stop.id] = stop
        save()
    }

    /** A group's Stop (or a chat's, by its key alone, when the chat is not known). */
    @Synchronized
    fun addScope(key: V1LocationKey) {
        val stop = Stop(key.kind, null, key.scopeId)
        stops[stop.id] = stop
        save()
    }

    /** A Stop waits for this chat's device. */
    @Synchronized
    fun waitingFor(chat: CompanionDirectBinding): Boolean = "DIRECT:${hex(chat.peer)}" in stops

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
