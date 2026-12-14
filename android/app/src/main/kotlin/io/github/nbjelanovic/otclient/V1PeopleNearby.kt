package io.github.nbjelanovic.otclient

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

/** This phone's request to a person nearby (DESIGN.md 4.1, 4.3). */
sealed interface V1PersonAsk {
    val name: String
    data class Sending(override val name: String) : V1PersonAsk
    data class Waiting(override val name: String) : V1PersonAsk
    /** The pairing reached the person picked; the chat starts (S5). */
    data class Answered(override val name: String) : V1PersonAsk
    /** Not answered within 5 minutes, or "Not now" (never shown as declined, SR-6). */
    data class NoAnswer(override val name: String) : V1PersonAsk
}

/**
 * D-295: starting a chat again with a contact (Contacts > Start a chat). The device searches, the phone finds the
 * contact by its reply token, asks to start again, and both devices set the chat up without asking anyone.
 */
sealed interface V1StartAgain {
    val name: String
    data class Looking(override val name: String) : V1StartAgain
    data class Asking(override val name: String) : V1StartAgain
    /** The devices are setting the chat up. */
    data class Connecting(override val name: String) : V1StartAgain
    /** Not found nearby, or no answer: never more than that (it may be off, away, or not accepting). */
    data class NotReached(override val name: String) : V1StartAgain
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
) {
    override fun toString() = "V1PeopleNearbyState(open=$open, searching=$searching, people=${people.size}, ask=${ask != null})"
}

internal const val PEOPLE_SEARCH_MILLIS = 12_000L

/**
 * D-271 (DESIGN.md 4.1, 4.2): Add a person on the phone. The device searches only while the screen is open (at
 * most 3 probes a search, 6 per 10 minutes, its own limits); the phone reads the people heard, and asks the one
 * the person taps. Every command and answer goes through [BleDirectSession]. Pure state, no Android.
 */
internal class V1PeopleNearby(private val elapsedMillis: () -> Long) {
    private var open = false
    private var searchUntil = 0L
    private val heard = arrayOfNulls<CompanionDirectResult.Heard>(CompanionDirectConfigurationCodec.HEARD_ENTRIES)
    private var ask: V1PersonAsk? = null
    var notice: String? = null
        private set
    private var turn = 0
    /** D-295: the contact this phone is starting a chat again with, and how far it got. */
    private var againContact: MeshTrailContact? = null
    private var again: V1StartAgain? = null
    private var againAsked = false

    val isOpen get() = open
    val searching get() = open && elapsedMillis() < searchUntil
    /** The phone should ask the device often (1 s): a search or a request is under way. */
    val active get() = searching || ask is V1PersonAsk.Sending || ask is V1PersonAsk.Waiting || againActive
    /** D-295: a chat is being started again with a contact (search, ask or setup). */
    val againActive get() = again is V1StartAgain.Looking || again is V1StartAgain.Asking || again is V1StartAgain.Connecting
    /** D-295: the contact's key, while this phone's request to start again waits for the devices. */
    val againKey: ByteArray? get() = againContact?.key?.takeIf { again is V1StartAgain.Asking || again is V1StartAgain.Connecting }

    fun state(contacts: List<MeshTrailContact>) = V1PeopleNearbyState(
        open = open,
        searching = searching,
        people = if (open) MeshTrailPeopleNearby.list(heard.filterNotNull(), contacts) else emptyList(),
        ask = ask,
        notice = notice,
        again = again,
    )

    /**
     * D-295: start a chat again with [contact]: a search of its own (the Add a person screen stays closed), then
     * the ask once the contact's reply is heard. Null while another request is out.
     */
    fun startAgain(contact: MeshTrailContact, name: String): CompanionDirectCommand? {
        if (againActive || ask is V1PersonAsk.Sending || ask is V1PersonAsk.Waiting) return null
        againContact = contact
        again = V1StartAgain.Looking(name)
        againAsked = false
        heard.fill(null)
        searchUntil = elapsedMillis() + PEOPLE_SEARCH_MILLIS
        return CompanionDirectCommand.Search(CompanionSearchAction.START)
    }

    /** D-295: the devices set the chat up (the start reached this phone), or it is in the list now. */
    fun againConnecting() {
        again?.let { if (it is V1StartAgain.Asking) again = V1StartAgain.Connecting(it.name) }
    }

    fun againEnded(started: Boolean) {
        val name = again?.name ?: return
        again = if (started) V1StartAgain.Started(name) else V1StartAgain.NotReached(name)
        againContact = null
    }

    fun dismissAgain() {
        if (again is V1StartAgain.NotReached || again is V1StartAgain.Started) again = null
    }

    // The heard list has the contact (its reply token is from the contact's key): ask it to start again.
    private fun askAgain(): CompanionDirectCommand? {
        val contact = againContact ?: return null
        if (again !is V1StartAgain.Looking || againAsked) return null
        val person = heard.filterNotNull().firstOrNull { contact.recognises(it.probe, it.salt, it.token) } ?: return null
        againAsked = true
        return person.askAgain()
    }

    /** The screen opened: a new search. */
    fun open(): CompanionDirectCommand {
        open = true
        notice = null
        return search()
    }

    /** "Search again". */
    fun search(): CompanionDirectCommand {
        heard.fill(null)
        searchUntil = elapsedMillis() + PEOPLE_SEARCH_MILLIS
        return CompanionDirectCommand.Search(CompanionSearchAction.START)
    }

    /** The screen closed: the list goes (it named people only for this search); a request keeps waiting. */
    fun close(): CompanionDirectCommand? {
        val wasSearching = searching
        open = false
        searchUntil = 0L
        heard.fill(null)
        notice = null
        return if (wasSearching) CompanionDirectCommand.Search(CompanionSearchAction.STOP) else null
    }

    /** Ask exactly the person on the card tapped (its one-time commitment). */
    fun ask(person: CompanionDirectResult.Heard): CompanionDirectCommand? {
        if (!open || heard.none { it == person }) return null
        if (ask is V1PersonAsk.Sending || ask is V1PersonAsk.Waiting) {
            notice = "You already asked someone. Wait for their answer."
            return null
        }
        notice = null
        ask = V1PersonAsk.Sending(person.name)
        return person.ask()
    }

    fun dismissAnswer() {
        if (ask is V1PersonAsk.NoAnswer || ask is V1PersonAsk.Answered) ask = null
    }

    /** One automatic read: the list while searching, then this phone's request. */
    fun poll(): CompanionDirectCommand? {
        if (again is V1StartAgain.Looking) {
            askAgain()?.let { return it }
            // The search ended without the contact's reply: not reached (never more than that).
            if (elapsedMillis() >= searchUntil + LATE_REPLY_MILLIS) { againEnded(false); return null }
            return CompanionDirectCommand.ReadHeard(0)
        }
        if (again is V1StartAgain.Asking) return CompanionDirectCommand.ReadOutgoing
        val listing = searching || (open && elapsedMillis() < searchUntil + LATE_REPLY_MILLIS)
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
                // D-295: starting again needs this search; without it the contact can't be found now.
                if (status != CompanionDirectStatus.OK && again is V1StartAgain.Looking) againEnded(false)
            }
            is CompanionDirectCommand.ReadHeard -> {
                if (!open && again !is V1StartAgain.Looking) return null
                val index = command.index
                if (result is CompanionDirectResult.Heard && result.index == index) {
                    // The phone checks the name again (no invisible, bidi or control characters): an entry
                    // with a name the board should have refused is not shown.
                    heard[index] = result.takeIf { MeshTrailPublicName.valid(it.name) }
                    if (index + 1 < heard.size) return CompanionDirectCommand.ReadHeard(index + 1)
                } else if (status == CompanionDirectStatus.BUSY) {
                    // No entry here: the list ends (a new search on the device starts it again).
                    for (i in index until heard.size) heard[i] = null
                }
            }
            is CompanionDirectCommand.Ask -> if (command.again) {
                val name = again?.name ?: return null
                if (status == CompanionDirectStatus.OK) again = V1StartAgain.Asking(name)
                else againEnded(false)
            } else {
                val name = ask?.name ?: return null
                when (status) {
                    CompanionDirectStatus.OK -> ask = V1PersonAsk.Waiting(name)
                    else -> {
                        ask = null
                        notice = when (status) {
                            CompanionDirectStatus.STALE -> "$name isn't in the list any more. Search again."
                            CompanionDirectStatus.REFUSED -> "Set the name people nearby see first, in Settings."
                            CompanionDirectStatus.BUSY -> "Your device isn't ready yet. Try again in a moment."
                            else -> "Your device didn't send the request. Try again."
                        }
                    }
                }
            }
            CompanionDirectCommand.ReadOutgoing -> if (again is V1StartAgain.Asking) {
                // Answered: the start follows (the session reads it). No answer: not reached.
                when {
                    result is CompanionDirectResult.Outgoing && result.state == CompanionOutgoingState.NO_ANSWER ->
                        againEnded(false)
                    result !is CompanionDirectResult.Outgoing && status == CompanionDirectStatus.BUSY -> againEnded(false)
                    else -> Unit
                }
            } else {
                val name = ask?.name ?: return null
                if (ask !is V1PersonAsk.Waiting) return null
                ask = when {
                    result is CompanionDirectResult.Outgoing && result.state == CompanionOutgoingState.WAITING -> ask
                    result is CompanionDirectResult.Outgoing && result.state == CompanionOutgoingState.ANSWERED ->
                        V1PersonAsk.Answered(name)
                    result is CompanionDirectResult.Outgoing -> V1PersonAsk.NoAnswer(name)
                    // The device holds no request (it restarted, or forgot it with this phone's last connection).
                    status == CompanionDirectStatus.BUSY -> V1PersonAsk.NoAnswer(name)
                    else -> ask
                }
            }
            else -> Unit
        }
        return null
    }

    /** A command that got no answer. */
    fun lost(command: CompanionDirectCommand) {
        if (command is CompanionDirectCommand.Ask && command.again && again is V1StartAgain.Looking) {
            againEnded(false)
            return
        }
        if (command is CompanionDirectCommand.Ask && ask is V1PersonAsk.Sending) {
            ask = null
            notice = "Your device didn't answer. Try again."
        }
    }

    /** A new connection: the device forgot this phone's list and request (BoardDiscovery::phone_gone). */
    fun linkChanged() {
        searchUntil = 0L
        heard.fill(null)
        if (ask is V1PersonAsk.Sending || ask is V1PersonAsk.Waiting) ask = ask?.name?.let(V1PersonAsk::NoAnswer)
        if (againActive) againEnded(false)
    }

    private companion object {
        /** Replies that arrive just after the search window still make the list. */
        const val LATE_REPLY_MILLIS = 3_000L
    }
}
