package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionRequestAnswer

/**
 * D-271 request card (DESIGN 4.1, 4.3; I-415, D-328): a chat request the device holds for this person, read with
 * OTDC 23 (REQUESTS). The name is only what the request claims (SR-6), so the card has no Known or Verified mark.
 */
data class V1ChatRequestCard(val requestId: UInt, val name: String) {
    val title: String get() = V1ChatRequestText.title(name)
    override fun toString() = "V1ChatRequestCard(redacted)"
}

object V1ChatRequestText {
    fun title(name: String) = "Someone using the name $name wants to chat"
    const val ACCEPT = "Accept"
    const val NOT_NOW = "Not now"
    const val MUTE = "Mute"
    const val BODY = "Accept starts the chat. Not now and Mute send nothing back."
    const val ENDED = "That request has already ended."
    const val BUSY = "Another chat is still starting. Try again in a moment."
    const val NOT_TAKEN = "Your device didn't take that. Try again."
    const val NOTIFICATION_TITLE = "Chat request"
    const val LOCK_SCREEN = "New chat request"
    /** The notices an answer can give (the Messages list shows them under the cards). */
    val NOTICES = setOf(ENDED, BUSY, NOT_TAKEN)
}

/**
 * The device's waiting chat requests (up to [CompanionDirectConfigurationCodec.REQUEST_ENTRIES]) and this person's
 * answers to them. The device keeps them in order, so entry i exists only while entries 0..i-1 do: the reads go
 * 0, 1, 2 and stop at the first empty one. Accept is followed by the device's start for this phone, which the
 * phone then runs without a second tap ([accepted]).
 */
internal class V1ChatRequests(private val elapsedMillis: () -> Long) {
    private class Entry(val card: V1ChatRequestCard, val until: Long)

    private val entries = arrayOfNulls<Entry>(CompanionDirectConfigurationCodec.REQUEST_ENTRIES)
    private var next = 0
    private var acceptedUntil = 0L
    private var answering: CompanionDirectCommand.Answer? = null
    private val announced = ArrayDeque<UInt>()

    /** A request seen for the first time (the service posts a notification, I-415). */
    var shown: (V1ChatRequestCard) -> Unit = {}
    /** A request answered or no longer held (its notification goes). */
    var gone: (UInt) -> Unit = {}

    /** The cards to show, oldest first; a card whose time ran out is gone. */
    fun cards(): List<V1ChatRequestCard> {
        val now = elapsedMillis()
        return entries.mapNotNull { e -> e?.takeIf { now < it.until }?.card }
    }

    /** True for [ACCEPTED_START_MILLIS] after the device took an Accept: its start is this person's. */
    val accepted: Boolean get() = acceptedUntil != 0L && elapsedMillis() < acceptedUntil

    /** The start the Accept made was taken (or ended). */
    fun started() { acceptedUntil = 0L }

    /** The next read of the device's waiting requests. */
    fun poll(): CompanionDirectCommand = CompanionDirectCommand.ReadRequest(next)

    /** The answer for the card the person tapped; null when that card is no longer shown. */
    fun answer(requestId: UInt, answer: CompanionRequestAnswer): CompanionDirectCommand? {
        if (cards().none { it.requestId == requestId }) return null
        return CompanionDirectCommand.Answer(requestId, answer).also { answering = it }
    }

    /** The device lost this phone (a new connection reads everything again). */
    fun disconnected() {
        entries.fill(null)
        next = 0
        acceptedUntil = 0L
        answering = null
    }

    /** The device's answer to [command]; returns a notice for the person, if any. */
    fun onResult(command: CompanionDirectCommand, result: CompanionDirectResult): String? {
        when (command) {
            is CompanionDirectCommand.ReadRequest -> {
                val index = command.index
                if (result is CompanionDirectResult.Request && result.index == index) {
                    val card = V1ChatRequestCard(result.requestId, result.name)
                    entries[index] = Entry(card, elapsedMillis() + result.remainingMs.toLong())
                    if (card.requestId !in announced) {
                        announced.addLast(card.requestId)
                        if (announced.size > ANNOUNCED_KEPT) announced.removeFirst()
                        runCatching { shown(card) }
                    }
                    next = if (index + 1 < entries.size) index + 1 else 0
                } else {
                    // Nothing at this place: none after it either.
                    for (i in index until entries.size) entries[i]?.let { runCatching { gone(it.card.requestId) } }
                    for (i in index until entries.size) entries[i] = null
                    next = 0
                }
                return null
            }
            is CompanionDirectCommand.Answer -> {
                if (answering != command) return null
                answering = null
                return when (result.status) {
                    CompanionDirectStatus.OK -> {
                        remove(command.requestId)
                        if (command.answer == CompanionRequestAnswer.ACCEPT) {
                            acceptedUntil = elapsedMillis() + ACCEPTED_START_MILLIS
                        }
                        null
                    }
                    CompanionDirectStatus.STALE, CompanionDirectStatus.EXPIRED -> {
                        remove(command.requestId)
                        V1ChatRequestText.ENDED
                    }
                    CompanionDirectStatus.BUSY -> V1ChatRequestText.BUSY
                    else -> V1ChatRequestText.NOT_TAKEN
                }
            }
            else -> return null
        }
    }

    private fun remove(requestId: UInt) {
        runCatching { gone(requestId) }
        for (i in entries.indices) if (entries[i]?.card?.requestId == requestId) entries[i] = null
        // The device closes the gap: read from the start again.
        val left = entries.filterNotNull()
        entries.fill(null)
        left.forEachIndexed { i, e -> entries[i] = e }
        next = 0
    }

    companion object {
        /** DESIGN 4.3 (OD-6): the devices finish within 2 minutes of the answer. */
        const val ACCEPTED_START_MILLIS = 120_000L
        /** Request IDs already announced (the device holds at most 3 at a time). */
        private const val ANNOUNCED_KEPT = 16
    }
}
