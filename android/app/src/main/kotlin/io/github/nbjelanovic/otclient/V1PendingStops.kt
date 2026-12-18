package io.github.nbjelanovic.otclient

import android.content.Context
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding

/** Where the waiting Stops are kept across an app restart (one line per Stop). */
internal interface V1PendingStopStorage {
    fun load(): Set<String>
    fun save(lines: Set<String>): Boolean
}

internal class AndroidV1PendingStopStorage(context: Context) : V1PendingStopStorage {
    private val preferences = context.applicationContext.getSharedPreferences("v1-pending-stops", Context.MODE_PRIVATE)
    override fun load(): Set<String> = preferences.getStringSet(KEY, emptySet()).orEmpty().toSet()
    override fun save(lines: Set<String>): Boolean = preferences.edit().putStringSet(KEY, lines).commit()

    private companion object {
        const val KEY = "stops"
    }
}

/**
 * I-380 (2026-12-17 pm bench): a Stop sharing the device could not take (the chat was not listed on a live link, as
 * while its device restarted) waits here, by the chat's or group's location key, until the connected-device service
 * can send it, whatever screen is open. Kept across an app restart; after [KEEP_MILLIS] it is let go (a chat that
 * never came back cannot share either: the device ends a chat's sharing with the chat).
 */
internal object V1PendingStops {
    const val KEEP_MILLIS = 24L * 60L * 60_000L

    private val stops = LinkedHashMap<V1LocationKey, Long>()
    private var storage: V1PendingStopStorage? = null
    internal var nowMillis: () -> Long = System::currentTimeMillis

    /** The service attaches its storage once; the Stops it kept come back. */
    @Synchronized
    fun attach(storage: V1PendingStopStorage) {
        this.storage = storage
        runCatching { storage.load() }.getOrDefault(emptySet()).forEach { line -> parse(line)?.let { (key, at) ->
            stops.putIfAbsent(key, at)
        } }
        expire()
    }

    @Synchronized
    fun add(key: V1LocationKey) {
        stops[key] = nowMillis()
        save()
    }

    @Synchronized
    fun remove(key: V1LocationKey) {
        if (stops.remove(key) != null) save()
    }

    @Synchronized
    operator fun contains(key: V1LocationKey): Boolean = key in stops

    @Synchronized
    fun isEmpty(): Boolean = stops.isEmpty()

    /** The waiting Stops whose chat or group the device lists now ([live]); they are taken (sent once). */
    @Synchronized
    fun take(live: Collection<V1LocationKey>): List<V1LocationKey> {
        expire()
        val due = stops.keys.filter { it in live }
        if (due.isEmpty()) return due
        due.forEach(stops::remove)
        save()
        return due
    }

    /** Tests start empty. */
    @Synchronized
    internal fun reset() {
        stops.clear()
        storage = null
    }

    private fun expire() {
        val now = nowMillis()
        if (stops.values.removeAll { now - it !in 0 until KEEP_MILLIS }) save()
    }

    private fun save() {
        val lines = stops.entries.map { (key, at) -> "${key.kind.name}:${key.scopeId}:$at" }.toSet()
        runCatching { storage?.save(lines) }
    }

    private fun parse(line: String): Pair<V1LocationKey, Long>? {
        val parts = line.split(':')
        if (parts.size != 3) return null
        val kind = LocationAudienceKind.entries.firstOrNull { it.name == parts[0] } ?: return null
        val id = parts[1].toLongOrNull()?.takeIf { it != 0L } ?: return null
        val at = parts[2].toLongOrNull() ?: return null
        return V1LocationKey(kind, id) to at
    }

    /** A chat's location key: the first 8 bytes of its scope, little-endian (as the device keeps it). */
    fun directKey(chat: CompanionDirectBinding): V1LocationKey? {
        val scope = chat.scope
        if (scope.size < 8) return null
        var id = 0L
        for (i in 7 downTo 0) id = (id shl 8) or (scope[i].toLong() and 0xff)
        return id.takeIf { it != 0L }?.let { V1LocationKey(LocationAudienceKind.DIRECT, it) }
    }
}
