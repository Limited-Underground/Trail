package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionOutgoingState
import io.github.nbjelanovic.otprotocol.CompanionSearchAction
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailNearbyPerson
import io.github.nbjelanovic.otprotocol.MeshTrailPeopleNearby
import io.github.nbjelanovic.otprotocol.MeshTrailPublicName
import io.github.nbjelanovic.otprotocol.MeshTrailReplyToken

/** This phone's request to a person nearby (DESIGN.md 4.1, 4.3). */
sealed interface V1PersonAsk {
    val name: String
    data class Sending(override val name: String) : V1PersonAsk
    data class Waiting(override val name: String) : V1PersonAsk
    /** They accepted: this phone began the start its device gave for the request (I-549), and the chat is set up. */
    data class Answered(override val name: String) : V1PersonAsk
    /** Not answered within 5 minutes, or "Not now" (never shown as declined, SR-6). */
    data class NoAnswer(override val name: String) : V1PersonAsk
}

/**
 * D-295, D-296: starting a chat again with a contact (Contacts > Start a chat). The device asks the contact's
 * device straight away, with no search (so it works while either of them is not discoverable), and both devices
 * set the chat up without asking anyone.
 */
sealed interface V1StartAgain {
    val name: String
    data class Asking(override val name: String) : V1StartAgain
    /** The devices are setting the chat up. */
    data class Connecting(override val name: String) : V1StartAgain
    /** No answer: never more than that (it may be off, away, or not taking it). */
    data class NotReached(override val name: String) : V1StartAgain
    /**
     * D-304 review: the two devices have not yet exchanged what starting again needs (the device says
     * UNAVAILABLE): they must chat once more, nearby.
     */
    data class NeedsChat(override val name: String) : V1StartAgain
    data class Started(override val name: String) : V1StartAgain
}

data class V1PeopleNearbyState(
    /** The Add a person screen is open. */
    val open: Boolean = false,
    /** The device is searching now (about 10 s per search). */
    val searching: Boolean = false,
    /** The people the search heard, with their marks from the contact memory. */
    val people: List<MeshTrailNearbyPerson> = emptyList(),
    val ask: V1PersonAsk? = null,
    val notice: String? = null,
    /** D-295: starting a chat again with a contact, if under way or just ended. */
    val again: V1StartAgain? = null,
    /** I-605: the chat this phone's request just started, while Add a person is open: it opens by itself. */
    val startedChat: CompanionDirectBinding? = null,
) {
    override fun toString() = "V1PeopleNearbyState(open=$open, searching=$searching, people=${people.size}, ask=${ask != null})"
}

internal const val PEOPLE_SEARCH_MILLIS = 12_000L
/**
 * I-549: the other device takes a request only for 5 minutes after it answered the search. A person found longer ago
 * than this is looked for again first, when asked.
 */
internal const val PEOPLE_FRESH_MILLIS = 4L * 60_000L
/** I-549: a request waits 5 minutes for the person, and the devices then have 2 minutes to start (DESIGN 4.3). */
internal const val PEOPLE_ASK_MILLIS = 7L * 60_000L

/**
 * D-271 (DESIGN.md 4.1, 4.2): Add a person on the phone. The device searches only while the screen is open (at
 * most 3 probes a search, 6 per 10 minutes, its own limits); the phone reads the people heard, and asks the one
 * the person taps. Every command and answer goes through [BleDirectSession]. Pure state, no Android.
 */
/**
 * I-373 (2026-12-16 bench, R1): the steps of a chat started again, for the app's operation log, by name only (no
 * key, name or code). The S24 kept no log of the restart that never began its pairing; the next one will.
 */
internal enum class V1RestartStep {
    ASKED, ASK_TAKEN, ASK_REFUSED, ASK_NEEDS_CHAT, ASK_LOST, ANSWERED, NO_ANSWER, NO_REQUEST,
    START_READ, START_NOT_ASKED, START_BUSY, LINK_CHANGED, CONNECTED, NOT_CONNECTED,
    /** I-511: the other device was heard in the chat before the restart got going, so the restart was dropped. */
    CHAT_BACK,
}

internal class V1PeopleNearby(private val elapsedMillis: () -> Long) {
    /** I-373: where each restart step goes (the operation log in the app). */
    internal var step: (V1RestartStep) -> Unit = {}
    private var answeredLogged = false
    private var open = false
    private var searchUntil = 0L
    private val heard = arrayOfNulls<CompanionDirectResult.Heard>(CompanionDirectConfigurationCodec.HEARD_ENTRIES)
    private var ask: V1PersonAsk? = null
    /** The person [ask] is about, exactly as the device listed them; null once the request ended. */
    private var asked: CompanionDirectResult.Heard? = null
    private var askedAt = 0L
    /** "Share my location when they accept", for this request's chat only. */
    private var askShare = false
    /** I-549: the start of [asked] was begun; their chat is being set up. */
    internal var askRunning = false
        private set
    private var searchedAt = 0L
    /** I-549: [asked] was found too long ago and is looked for again; [key]: their device's, when it is a contact's. */
    private class Refresh(val key: ByteArray?)
    private var refresh: Refresh? = null
    private val looking get() = open || refresh != null
    /** I-605: see [V1PeopleNearbyState.startedChat]. */
    private var startedChat: CompanionDirectBinding? = null
    /** I-342: this phone's request to a person nearby was answered; their chat follows. */
    internal val askAnswered: Boolean get() = ask is V1PersonAsk.Answered
    var notice: String? = null
        private set
    private var turn = 0
    /** D-295: the contact this phone is starting a chat again with, and how far it got. */
    private var againContact: MeshTrailContact? = null
    private var again: V1StartAgain? = null
    /** The device took the request (OTDC 28 answered OK); its state is read from then on. */
    private var againOut = false
    /**
     * D-306: a restart this phone started by itself because a text in an existing chat went unanswered (the
     * other person ended it). It shows nothing anywhere: no Contacts message, and its end leaves no state.
     */
    private var againQuiet = false
    /** The contact the shown start-again state is about (kept after it ended, until it is dismissed). */
    private var againShownKey: ByteArray? = null

    val isOpen get() = open
    val searching get() = looking && elapsedMillis() < searchUntil
    /** The phone should ask the device often (1 s): a search or a request is under way. */
    val active get() = searching || ask is V1PersonAsk.Sending || ask is V1PersonAsk.Waiting || againActive
    /** D-295: a chat is being started again with a contact (ask or setup). */
    val againActive get() = again is V1StartAgain.Asking || again is V1StartAgain.Connecting
    /** D-295: the contact's key, while this phone's request to start again waits for the devices. */
    val againKey: ByteArray? get() = againContact?.key?.takeIf { again is V1StartAgain.Asking || again is V1StartAgain.Connecting }
    /**
     * D-328 (I-415): the contact this phone's device has asked to start the chat again and who has not answered yet.
     * The other person may have removed this phone (their phone shows a chat request) or be away; either way a text
     * waits for them to answer. It ends when they answer (the chat sets up), or when the ask gets no answer.
     */
    val askingKey: ByteArray? get() = againContact?.key?.takeIf { again is V1StartAgain.Asking && againOut && !answeredLogged }
    /** I-373: the contact of a restart this phone runs by itself, while it runs. */
    val quietRestartKey: ByteArray? get() = againContact?.key?.takeIf { againQuiet && againActive }

    /** I-511: the contact of a quiet restart that has not begun setting the chat up yet. */
    val quietAskingKey: ByteArray? get() = againContact?.key?.takeIf { againQuiet && again is V1StartAgain.Asking }
    /** I-511: hears that a quiet restart of the chat with this key ended, however it ended. */
    internal var quietEnded: (ByteArray) -> Unit = {}

    internal fun log(value: V1RestartStep) { runCatching { step(value) } }

    fun state(contacts: List<MeshTrailContact>) = V1PeopleNearbyState(
        open = open,
        searching = searching,
        people = if (open) MeshTrailPeopleNearby.list(heard.filterNotNull(), contacts) else emptyList(),
        ask = ask,
        notice = notice,
        again = again.takeUnless { againQuiet },
        startedChat = startedChat,
    )

    /**
     * D-296: start a chat again with [contact]: the device asks the contact's device straight away (OTDC 28), with
     * no search. Null while another request is out.
     */
    fun startAgain(contact: MeshTrailContact, name: String, quiet: Boolean = false): CompanionDirectCommand? {
        if (againActive || ask is V1PersonAsk.Sending || ask is V1PersonAsk.Waiting) return null
        againContact = contact
        again = V1StartAgain.Asking(name)
        againOut = false
        againQuiet = quiet
        againShownKey = contact.key
        answeredLogged = false
        log(V1RestartStep.ASKED)
        return CompanionDirectCommand.Again(contact.key)
    }

    /** D-295: the devices set the chat up (the start reached this phone), or it is in the list now. */
    fun againConnecting() {
        again?.let { if (it is V1StartAgain.Asking) again = V1StartAgain.Connecting(it.name) }
    }

    fun againEnded(started: Boolean) {
        val name = again?.name ?: return
        log(if (started) V1RestartStep.CONNECTED else V1RestartStep.NOT_CONNECTED)
        if (againQuiet) againContact?.let { quietEnded(it.key) }
        again = if (againQuiet) null else if (started) V1StartAgain.Started(name) else V1StartAgain.NotReached(name)
        againContact = null
        againOut = false
        againQuiet = false
    }

    /**
     * D-306 review: a person's tap on Start a chat while this phone restarts a chat by itself. For that same
     * contact the restart simply shows from now on (true: nothing more to send). For another contact the quiet
     * restart gives way (it ends with nothing shown) and the tap goes on as usual (false).
     */
    fun takeOver(contact: MeshTrailContact): Boolean {
        if (!againQuiet || !againActive) return false
        if (againContact?.sameKey(contact.key) == true) {
            againQuiet = false
            return true
        }
        againEnded(false)
        return false
    }

    /** Clears the start-again state only when it is about [key] (Unblock of that device). */
    fun dismissAgain(key: ByteArray) {
        if (againShownKey?.contentEquals(key) == true) dismissAgain()
    }

    fun dismissAgain() {
        if (again is V1StartAgain.NotReached || again is V1StartAgain.Started || again is V1StartAgain.NeedsChat) again = null
    }

    /** The screen opened: a new search. */
    fun open(): CompanionDirectCommand {
        open = true
        startedChat = null
        notice = null
        return search()
    }

    /** "Search again". */
    fun search(): CompanionDirectCommand {
        heard.fill(null)
        searchedAt = elapsedMillis()
        searchUntil = searchedAt + PEOPLE_SEARCH_MILLIS
        return CompanionDirectCommand.Search(CompanionSearchAction.START)
    }

    /** The screen closed: the list goes (it named people only for this search); a request keeps waiting. */
    fun close(): CompanionDirectCommand? {
        val wasSearching = searching
        open = false
        startedChat = null
        notice = null
        if (refresh != null) return null  // I-549: the person asked is still looked for
        searchUntil = 0L
        heard.fill(null)
        return if (wasSearching) CompanionDirectCommand.Search(CompanionSearchAction.STOP) else null
    }

    /** Ask exactly the person on the card tapped (its one-time commitment). [share]: when they accept. */
    fun ask(person: CompanionDirectResult.Heard, share: Boolean, contacts: List<MeshTrailContact>): CompanionDirectCommand? {
        if (!open || heard.none { it == person }) return null
        if (ask is V1PersonAsk.Sending || ask is V1PersonAsk.Waiting) {
            notice = "You already asked someone. Wait for their answer."
            return null
        }
        notice = null
        ask = V1PersonAsk.Sending(person.name)
        asked = person
        askShare = share
        askRunning = false
        if (elapsedMillis() - searchedAt < PEOPLE_FRESH_MILLIS) return person.ask()
        refresh = Refresh(contacts.firstOrNull { it.recognises(person.probe, person.salt, person.token) }?.key)
        return search()
    }

    /** The request ended, or was never sent. */
    private fun askOver(next: V1PersonAsk?) {
        ask = next
        asked = null
        askShare = false
        askRunning = false
        refresh = null
        if (!open) heard.fill(null)
    }

    /**
     * I-549: the person looked for again, in the new list. A contact by their device's key, at once; anyone else by
     * the same name, once the search is [over] and only one device uses it.
     */
    private fun foundAgain(over: Boolean): CompanionDirectCommand? {
        val old = asked ?: return null
        val key = refresh?.key
        val list = heard.filterNotNull()
        val person = if (key != null) list.firstOrNull { MeshTrailReplyToken.matches(key, it.probe, it.salt, it.token) }
            else if (over) list.filter { it.name == old.name }.singleOrNull() else null
        if (person == null) return null
        asked = person
        refresh = null
        if (!open) heard.fill(null)
        return person.ask()
    }

    val askWaiting get() = ask is V1PersonAsk.Waiting
    internal val askState get() = ask

    /**
     * I-549: the person this phone asked and still waits for, when a start for someone called [name] is theirs. The
     * device keeps the pairing to the key behind the person picked, and the phone checks that key again.
     */
    fun askedFor(name: String): CompanionDirectResult.Heard? =
        asked?.takeIf { askWaiting && it.name == name && elapsedMillis() - askedAt < PEOPLE_ASK_MILLIS }

    /** The start of this phone's request was begun; no other start is begun for it. */
    fun askStarted() {
        ask = ask?.name?.let(V1PersonAsk::Answered)
        askRunning = true
    }

    /** The chat of this phone's request was set up, or not. True: location is to be shared in it. */
    fun askEnded(started: Boolean, chat: CompanionDirectBinding? = null): Boolean {
        startedChat = chat?.takeIf { started && open }
        val share = started && askShare
        askOver(ask?.takeIf { !started }?.name?.let(V1PersonAsk::NoAnswer))
        return share
    }

    fun dismissAnswer() {
        if (ask is V1PersonAsk.NoAnswer || ask is V1PersonAsk.Answered) ask = null
    }

    /** One automatic read: the list while searching, then this phone's request. */
    fun poll(): CompanionDirectCommand? {
        val listing = searching || (looking && elapsedMillis() < searchUntil + LATE_REPLY_MILLIS)
        if (refresh != null && !listing) {
            foundAgain(over = true)?.let { return it }
            val name = asked?.name
            askOver(null)
            notice = "$name isn't in the list any more. Search again."
        }
        // I-416 (2026-12-17 bench): a start again under way (often a quiet D-306 restart after an unanswered text) took
        // every read, so the list was never read and a person who answered the search was not shown. Both go in turn.
        if (again is V1StartAgain.Asking) return when {
            listing && (!againOut || turn++ % 2 == 0) -> CompanionDirectCommand.ReadHeard(0)
            againOut -> CompanionDirectCommand.ReadOutgoing
            else -> null
        }
        val waiting = ask is V1PersonAsk.Waiting
        return when {
            listing && waiting -> if (turn++ % 2 == 0) CompanionDirectCommand.ReadHeard(0) else CompanionDirectCommand.ReadOutgoing
            listing -> CompanionDirectCommand.ReadHeard(0)
            waiting -> CompanionDirectCommand.ReadOutgoing
            else -> null
        }
    }

    /** The device's answer to one of this owner's commands; returns a follow-up read, if any. */
    fun onResult(command: CompanionDirectCommand, result: CompanionDirectResult): CompanionDirectCommand? {
        val status = result.status
        when (command) {
            is CompanionDirectCommand.Search -> if (command.action == CompanionSearchAction.START) {
                if (status != CompanionDirectStatus.OK && refresh != null) askOver(null)
                when (status) {
                    CompanionDirectStatus.OK -> Unit
                    CompanionDirectStatus.BUSY -> {
                        searchUntil = 0L
                        notice = "Your device has looked for people many times. Try again in a few minutes."
                    }
                    else -> {
                        searchUntil = 0L
                        notice = "Your device couldn't look for people nearby."
                    }
                }
            }
            is CompanionDirectCommand.ReadHeard -> {
                if (!looking) return null
                val index = command.index
                if (result is CompanionDirectResult.Heard && result.index == index) {
                    // The phone checks the name again (no invisible, bidi or control characters): an entry
                    // with a name the board should have refused is not shown.
                    heard[index] = result.takeIf { MeshTrailPublicName.valid(it.name) }
                    if (refresh != null) foundAgain(over = false)?.let { return it }
                    if (index + 1 < heard.size) return CompanionDirectCommand.ReadHeard(index + 1)
                } else if (status == CompanionDirectStatus.BUSY) {
                    // No entry here: the list ends (a new search on the device starts it again).
                    for (i in index until heard.size) heard[i] = null
                }
            }
            is CompanionDirectCommand.Again -> if (again is V1StartAgain.Asking && !againOut) {
                // UNAVAILABLE: a contact, but the devices have not exchanged what starting again needs yet.
                // STALE or anything else: not reached (never more than that).
                when (status) {
                    CompanionDirectStatus.OK -> { againOut = true; log(V1RestartStep.ASK_TAKEN) }
                    CompanionDirectStatus.UNAVAILABLE -> {
                        log(V1RestartStep.ASK_NEEDS_CHAT)
                        val name = again?.name?.takeUnless { againQuiet }
                        againEnded(false)
                        if (name != null) again = V1StartAgain.NeedsChat(name)
                    }
                    else -> { log(V1RestartStep.ASK_REFUSED); againEnded(false) }
                }
            }
            is CompanionDirectCommand.Ask -> {
                val name = ask?.name ?: return null
                when (status) {
                    CompanionDirectStatus.OK -> { ask = V1PersonAsk.Waiting(name); askedAt = elapsedMillis() }
                    else -> {
                        askOver(null)
                        notice = when (status) {
                            CompanionDirectStatus.STALE -> "$name isn't in the list any more. Search again."
                            CompanionDirectStatus.REFUSED -> "Set the name people nearby see first, in Settings."
                            CompanionDirectStatus.BUSY -> "Your device isn't ready yet. Try again in a moment."
                            else -> "Your device didn't send the request. Try again."
                        }
                    }
                }
            }
            CompanionDirectCommand.ReadOutgoing -> if (again is V1StartAgain.Asking && againOut) {
                // Answered: the start follows (the session reads it). No answer: not reached.
                when {
                    result is CompanionDirectResult.Outgoing && result.state == CompanionOutgoingState.NO_ANSWER -> {
                        log(V1RestartStep.NO_ANSWER); againEnded(false)
                    }
                    result !is CompanionDirectResult.Outgoing && status == CompanionDirectStatus.BUSY -> {
                        log(V1RestartStep.NO_REQUEST); againEnded(false)
                    }
                    result is CompanionDirectResult.Outgoing && result.state == CompanionOutgoingState.ANSWERED -> {
                        if (!answeredLogged) log(V1RestartStep.ANSWERED)
                        answeredLogged = true
                    }
                    else -> Unit
                }
            } else {
                val name = ask?.name ?: return null
                if (ask !is V1PersonAsk.Waiting) return null
                when {
                    result is CompanionDirectResult.Outgoing && result.state == CompanionOutgoingState.WAITING -> Unit
                    // The device says this only once the chat's keys are agreed; the start came before it.
                    result is CompanionDirectResult.Outgoing && result.state == CompanionOutgoingState.ANSWERED ->
                        askOver(V1PersonAsk.Answered(name))
                    result is CompanionDirectResult.Outgoing -> askOver(V1PersonAsk.NoAnswer(name))
                    // The device holds no request (it restarted, or forgot it with this phone's last connection).
                    status == CompanionDirectStatus.BUSY -> askOver(V1PersonAsk.NoAnswer(name))
                    else -> Unit
                }
            }
            else -> Unit
        }
        return null
    }

    /** A command that got no answer. */
    fun lost(command: CompanionDirectCommand) {
        if (command is CompanionDirectCommand.Again && again is V1StartAgain.Asking && !againOut) {
            log(V1RestartStep.ASK_LOST)
            againEnded(false)
            return
        }
        if (ask is V1PersonAsk.Sending && (command is CompanionDirectCommand.Ask ||
                command is CompanionDirectCommand.Search && refresh != null)) {
            askOver(null)
            notice = "Your device didn't answer. Try again."
        }
    }

    /** A new connection: the device forgot this phone's list and request (BoardDiscovery::phone_gone). */
    fun linkChanged() {
        searchUntil = 0L
        startedChat = null
        heard.fill(null)
        if (ask is V1PersonAsk.Sending || ask is V1PersonAsk.Waiting || askRunning) askOver(ask?.name?.let(V1PersonAsk::NoAnswer))
        if (againActive) { log(V1RestartStep.LINK_CHANGED); againEnded(false) }
    }

    private companion object {
        /** Replies that arrive just after the search window still make the list. */
        const val LATE_REPLY_MILLIS = 3_000L
    }
}
