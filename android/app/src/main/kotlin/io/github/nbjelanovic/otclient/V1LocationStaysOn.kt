package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionLocationFlags
import io.github.nbjelanovic.otprotocol.CompanionLocationOperation
import io.github.nbjelanovic.otprotocol.CompanionLocationReply
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import kotlin.math.roundToInt

/** The device takes a phone fix while it is under 15 s old (V1_LOCATION_SHARING.md). */
internal const val PHONE_FIX_FRESH_MS = 15_000L
/** While the device shares and has no fix of its own, this phone sends its fix this often. */
internal const val PHONE_POSITION_EVERY_MS = 5_000L
/** Every chat's and group's sharing is read again this often; a screen showing one asks sooner. */
internal const val LOCATION_STATE_EVERY_MS = 30_000L
/** One Request location at a time: the next may go 60 s later, answered or not (D-288). */
internal const val LOCATION_REQUEST_AGAIN_MS = 60_000L
/** A Share off the device did not take goes again this long after (off always wins). */
internal const val LOCATION_OFF_RETRY_MS = 2_000L

/** Labels for the older Group and People screens. Sharing itself is now held by the device (D-286). */
enum class PhoneLocationState(val label: String) {
    OFF("Off"),
    ALLOW_PHONE_LOCATION("Allow phone location"),
    TURN_ON_PHONE_LOCATION("Turn on phone location"),
    WAITING_FOR_FIX("Waiting for phone GPS"),
    SHARING("Sharing"),
    PAUSED("Paused"),
}

internal enum class LocationAudienceKind { GROUP, DIRECT }

/** Only a protected roster or active direct-conversation owner supplies this identity. */
internal data class LocationAudience(
    val kind: LocationAudienceKind,
    val scopeId: Long,
    val generation: Long,
    private val rosterAuthority: Any? = null,
) {
    init { require(scopeId != 0L && generation > 0) }
    val key: V1LocationKey get() = V1LocationKey(kind, scopeId)
    override fun toString() = "LocationAudience(redacted)"
}

internal data class LocationBinding(val audience: LocationAudience, val attachment: Long) {
    init { require(attachment > 0) }
    override fun toString() = "LocationBinding(redacted)"
}

/** One chat or group the device may share with: its kind and scope ID, as the device keeps the choice. */
internal data class V1LocationKey(val kind: LocationAudienceKind, val scopeId: Long) {
    override fun toString() = "V1LocationKey($kind, redacted)"
}

internal class PhoneLocationFix(
    val latitudeE4: Int,
    val longitudeE4: Int,
    val capturedAtMs: Long,
    val ageMs: Long,
) {
    override fun toString() = "PhoneLocationFix(redacted)"
}

/** Where this phone's sharing in one chat or group stands, from the device's own answer. */
internal enum class V1MySharing {
    /** Not read from the device yet. */
    UNKNOWN,
    OFF,
    /** On, and the device's own GPS has a fix. */
    DEVICE_GPS,
    /** On, and the device holds this phone's fix (it has none of its own). */
    PHONE_GPS,
    /** On, but neither has a fix right now: nothing goes until one does. */
    NO_FIX,
}

/** One chat's or group's location state for the screens. */
internal data class V1LocationScopeStatus(
    val sharing: V1MySharing,
    /** Sharing is on and the device's own GPS has no fix, so this phone's position is needed. */
    val phoneNeeded: Boolean,
    /** A chat only: the other person shares with this device. */
    val peerShares: Boolean,
    /** A chat only: Request location may be tapped now (D-288: they share, none in the last 60 s). */
    val canRequest: Boolean,
    /** A chat only: a request went less than 60 s ago. */
    val requestOut: Boolean,
    /** I-412, a chat only: the other device answered the last request with "no position right now". */
    val peerNoFix: Boolean = false,
) {
    val on: Boolean get() = sharing == V1MySharing.DEVICE_GPS || sharing == V1MySharing.PHONE_GPS ||
        sharing == V1MySharing.NO_FIX

    companion object {
        val UNKNOWN = V1LocationScopeStatus(V1MySharing.UNKNOWN, false, false, false, false)
    }
}

/**
 * The phone's side of location that stays on (D-286 to D-291). The device keeps each choice and sends the
 * positions; this only (1) remembers the device's last answer for each chat and group, (2) says when to read them
 * again, (3) feeds the device this phone's fix while the device shares and has no GPS fix of its own, and (4)
 * applies the 60 s Request location rule on this side as well. Coordinates stay in RAM; nothing is stored.
 * Called on the runtime's owner thread only.
 */
internal class V1LocationStaysOn(private val nowMs: () -> Long) {
    sealed interface Work {
        data class State(val key: V1LocationKey) : Work
        class Phone(val fix: PhoneLocationFix) : Work
    }

    private class Fix(val latE4: Int, val lonE4: Int, val capturedAt: Long)

    /**
     * Read every chat's and group's sharing every [LOCATION_STATE_EVERY_MS] by itself. On only where this phone can
     * feed its device (the connected-device service attaches its GPS); otherwise only a screen's [refresh] asks.
     */
    var rounds = false

    private val answers = HashMap<V1LocationKey, Int>()
    /** Turned off on this phone and not yet confirmed by the device: no late answer may show it on again. */
    private val offPending = HashSet<V1LocationKey>()
    private val asked = LinkedHashSet<V1LocationKey>()
    private val requestedAt = HashMap<V1LocationKey, Long>()
    private var lastRound: Long? = null
    /** The device's own GPS, from its latest answer of any kind; null before one. */
    private var boardFix: Boolean? = null
    private var latestFix: Fix? = null
    private var sentSample = 0L
    private var sentAt: Long? = null

    /** The device shares at least one chat or group that exists now, as last read ([retain] keeps it current). */
    val sharesAny: Boolean get() = answers.values.any { it and CompanionLocationFlags.SHARING != 0 }

    /**
     * Forgets every chat and group that is gone (ended, blocked, left, rule set to Off). Called before the phone GPS is
     * decided on, so a scope that went away never keeps the GPS or the location service type running (D-287).
     */
    fun retain(scopes: Collection<V1LocationKey>) {
        val live = scopes as? Set<V1LocationKey> ?: scopes.toSet()
        answers.keys.retainAll(live)
        offPending.retainAll(live)
        requestedAt.keys.retainAll(live)
        asked.retainAll(live)
        if (!phoneWanted) latestFix = null
    }

    /** This phone's GPS should run: the device shares and has said its own GPS has no fix. */
    val phoneWanted: Boolean get() = sharesAny && boardFix == false

    fun status(key: V1LocationKey): V1LocationScopeStatus {
        val flags = answers[key] ?: return V1LocationScopeStatus.UNKNOWN
        val on = flags and CompanionLocationFlags.SHARING != 0
        val sharing = when {
            !on -> V1MySharing.OFF
            flags and CompanionLocationFlags.BOARD_FIX != 0 -> V1MySharing.DEVICE_GPS
            flags and CompanionLocationFlags.PHONE_FIX != 0 -> V1MySharing.PHONE_GPS
            else -> V1MySharing.NO_FIX
        }
        val chat = key.kind == LocationAudienceKind.DIRECT
        val peer = chat && flags and CompanionLocationFlags.PEER_SHARES != 0
        val now = nowMs()
        val localOut = requestedAt[key]?.let { now >= it && now - it < LOCATION_REQUEST_AGAIN_MS } == true
        val out = chat && (localOut || flags and CompanionLocationFlags.REQUEST_OUT != 0)
        return V1LocationScopeStatus(sharing, on && boardFix == false, peer, peer && !out, out,
            chat && flags and CompanionLocationFlags.PEER_NO_FIX != 0)
    }

    /** A screen showing this chat or group wants its answer soon. */
    fun refresh(key: V1LocationKey) { asked.add(key) }

    /** The device answered a command for [key] (null: a Phone position). A missing answer changes nothing. */
    fun answered(key: V1LocationKey?, reply: CompanionLocationReply?) {
        if (reply == null) return
        val now = nowMs()
        boardFix = reply.flags and CompanionLocationFlags.BOARD_FIX != 0
        // The fix bits are the device's, not one chat's: every remembered answer takes the latest.
        val fixBits = CompanionLocationFlags.BOARD_FIX or CompanionLocationFlags.PHONE_FIX
        for (entry in answers.entries) entry.setValue(entry.value and fixBits.inv() or (reply.flags and fixBits))
        if (key == null) return
        var flags = reply.flags
        if (key in offPending) {
            // A Share on or State answered before the Share off went: it must not show sharing on again. The device's
            // final word on the off (taken, or refused) ends the wait; a refused off shows what the device says, and
            // the state is read again. Only "unavailable" keeps the off waiting (it goes again).
            if (reply.operation == CompanionLocationOperation.SHARE_OFF &&
                reply.status != CompanionLocationStatus.UNAVAILABLE) {
                offPending.remove(key)
                if (reply.status != CompanionLocationStatus.OK) asked.add(key)
            } else {
                flags = flags and CompanionLocationFlags.SHARING.inv()
            }
        }
        answers[key] = flags
        if (reply.operation == CompanionLocationOperation.REQUEST && reply.status == CompanionLocationStatus.OK) {
            requestedAt[key] = now
        }
    }

    /** Turning sharing off acts at once on this side too, before the device's answer. */
    fun turnedOff(key: V1LocationKey) {
        offPending.add(key)
        val previous = answers[key] ?: return
        answers[key] = previous and CompanionLocationFlags.SHARING.inv()
    }

    /** Share on tapped again: the device's next answer counts as it is. */
    fun turnedOn(key: V1LocationKey) { offPending.remove(key) }

    /** A fix from this phone's GPS. Kept only while fresh, and only while the device needs it. */
    fun phoneFix(latitude: Double, longitude: Double, capturedAtMs: Long) {
        if (!phoneWanted || latitude !in -90.0..90.0 || longitude !in -180.0..180.0 ||
            capturedAtMs <= (latestFix?.capturedAt ?: 0L) || !fresh(capturedAtMs, nowMs())) return
        latestFix = Fix((latitude * 10_000).roundToInt(), (longitude * 10_000).roundToInt(), capturedAtMs)
    }

    /** Something is due now for the chats and groups that exist ([scopes]); [next] would return it. */
    fun due(scopes: Collection<V1LocationKey>): Boolean {
        val now = nowMs()
        return phoneDue(now) || asked.any { it in scopes } || scopes.isNotEmpty() && roundDue(now)
    }

    /**
     * The next command for the device, given the chats and groups that exist now ([scopes]); null when nothing is due.
     * A returned item counts as done: a lost answer is not retried before its next turn.
     */
    fun next(scopes: Collection<V1LocationKey>): Work? {
        val now = nowMs()
        val live = scopes.toSet()
        retain(live)
        if (phoneDue(now)) {
            val fix = checkNotNull(latestFix)
            sentSample = fix.capturedAt
            sentAt = now
            return Work.Phone(PhoneLocationFix(fix.latE4, fix.lonE4, fix.capturedAt, now - fix.capturedAt))
        }
        if (live.isNotEmpty() && roundDue(now)) {
            lastRound = now
            asked.addAll(live)
        }
        val key = asked.firstOrNull() ?: return null
        asked.remove(key)
        return Work.State(key)
    }

    /** The link to the device ended: nothing is known until it answers again. */
    fun reset() {
        answers.clear()
        offPending.clear()
        asked.clear()
        requestedAt.clear()
        lastRound = null
        boardFix = null
        latestFix = null
        sentSample = 0L
        sentAt = null
    }

    private fun roundDue(now: Long): Boolean =
        rounds && lastRound.let { it == null || now < it || now - it >= LOCATION_STATE_EVERY_MS }

    private fun phoneDue(now: Long): Boolean {
        val fix = latestFix
        if (fix != null && (!phoneWanted || !fresh(fix.capturedAt, now))) latestFix = null
        val current = latestFix ?: return false
        return current.capturedAt > sentSample &&
            sentAt.let { it == null || now < it || now - it >= PHONE_POSITION_EVERY_MS }
    }

    private fun fresh(capturedAt: Long, now: Long): Boolean =
        capturedAt > 0 && now >= capturedAt && now - capturedAt < PHONE_FIX_FRESH_MS
}

/**
 * One chat's or group's location sharing on the device, for the screens. Every call is on the owner (main) thread
 * and belongs to the exact protected attachment it came from. A null result: the device did not answer.
 */
internal interface LocationScopeBoard {
    /** The device's last answer for this chat or group. */
    fun status(): V1LocationScopeStatus
    /** D-286: on until the person turns it off; the device keeps it across restarts (D-291). */
    fun shareOn(result: (CompanionLocationStatus?) -> Unit)
    /**
     * Off always wins: it waits its turn if the link is busy and is never dropped for that. False: the chat or group
     * cannot take it now (I-380: not connected), so nothing was sent.
     */
    fun shareOff(): Boolean
    /** A chat only (D-291): ask the other device for a fresh position. */
    fun request(result: (CompanionLocationStatus?) -> Unit)
    /** Read this chat's or group's state again soon (a screen shows it). */
    fun refresh()
}

/**
 * Opaque access from an Activity to one current verified group roster or chat. [binding] is null for a chat the
 * device lists that is not Ready now (I-380): its sharing can be read and turned off, not turned on.
 */
class V1GroupLocationAuthority internal constructor(
    internal val binding: LocationBinding?,
    internal val board: LocationScopeBoard,
    internal val isCurrent: () -> Boolean,
)

/** This phone's GPS, for the device when it has no fix of its own. Coordinates never leave the phone otherwise. */
internal interface V1PhoneFixSource {
    /** Starts the GPS; [onFix] runs on the owner thread. False: it cannot start now (permission, GPS off). */
    fun start(onFix: (latitude: Double, longitude: Double, capturedAtMs: Long) -> Unit): Boolean
    fun stop()
}

/**
 * The location taps waiting for the lane, one per chat or group (D-286: a busy moment never turns one away). Off always
 * wins: only a new Share on replaces a waiting Share off, and a Request never replaces a waiting Share on or off (it is
 * answered "not sent" instead). A Share off that got no answer, or the device's "unavailable", waits
 * [LOCATION_OFF_RETRY_MS] and goes again, unless the person tapped Share on meanwhile.
 */
internal class V1LocationTaps(private val nowMs: () -> Long) {
    class Tap(val operation: CompanionLocationOperation, val result: (CompanionLocationStatus?) -> Unit,
        val notBefore: Long = 0L)

    private val taps = linkedMapOf<V1LocationKey, Tap>()

    val isEmpty: Boolean get() = taps.isEmpty()

    fun queue(key: V1LocationKey, operation: CompanionLocationOperation, result: (CompanionLocationStatus?) -> Unit) {
        val waiting = taps[key]
        if (waiting != null && operation == CompanionLocationOperation.REQUEST &&
            waiting.operation != CompanionLocationOperation.REQUEST) return result(null)
        // A newer tap replaces an older one; the older one is simply not sent (its screen shows the device's state).
        taps.remove(key)
        taps[key] = Tap(operation, result)
    }

    fun ready(): Boolean { val now = nowMs(); return taps.values.any { now >= it.notBefore } }

    /** The oldest tap whose time has come, taken off the queue. */
    fun take(): Pair<V1LocationKey, Tap>? {
        val now = nowMs()
        val (key, tap) = taps.entries.firstOrNull { now >= it.value.notBefore } ?: return null
        taps.remove(key)
        return key to tap
    }

    /** A Share off the device did not take goes again later; a Share on tapped since wins, a Request gives way. */
    fun again(key: V1LocationKey, off: Tap) {
        val waiting = taps[key]
        if (waiting?.operation == CompanionLocationOperation.SHARE_ON || waiting?.operation == CompanionLocationOperation.SHARE_OFF) return
        taps.remove(key)?.result?.invoke(null)
        taps[key] = Tap(off.operation, off.result, nowMs() + LOCATION_OFF_RETRY_MS)
    }

    /** The link ended: every waiting tap is answered "not sent". */
    fun clear() { taps.values.toList().also { taps.clear() }.forEach { runCatching { it.result(null) } } }
}
