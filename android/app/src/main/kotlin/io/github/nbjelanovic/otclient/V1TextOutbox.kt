package io.github.nbjelanovic.otclient

internal const val V1_TEXT_OUTBOX_LIMIT = 20
internal const val V1_TEXT_OUTBOX_MAX_ATTEMPTS = 3
/** I-148: received texts kept in the conversation history; the oldest is dropped first. */
internal const val V1_TEXT_RECEIVED_LIMIT = 20

internal enum class V1TextOutboxPhase { WAITING, IN_FLIGHT, SENT, FAILED, UNCONFIRMED }
internal enum class V1TextOutboxResult { SENT, FAILED, RETRYABLE, UNCONFIRMED }

internal data class V1TextOutboxEntry(
    val id: Long,
    val text: String,
    val state: V1TextOutboxPhase,
    val attempts: Int,
    /** Phone wall-clock time it was written; 0 for messages saved before times were kept. */
    val atMillis: Long = 0L,
) {
    override fun toString() = "V1TextOutboxEntry(state=$state, attempts=$attempts, text=redacted)"
}

/**
 * One received text or quick status. For a text, the board's message id and counter identify a
 * re-delivery of the same radio message. A quick status ([status] 1-4, its wire value) has neither;
 * its [text] is the status label, so it reads the same in the history.
 */
internal data class V1ReceivedTextEntry(
    val id: Long,
    val messageId: UInt,
    val counter: ULong,
    val text: String,
    /** Phone wall-clock time it arrived; 0 for texts saved before times were kept. */
    val atMillis: Long = 0L,
    val status: Int = 0,
) {
    override fun toString() = "V1ReceivedTextEntry(text=redacted)"
}

/** Sent and received entries share one rising id, which is their order in the conversation. */
internal data class V1TextOutboxSnapshot(
    val recipient: String? = null,
    val entries: List<V1TextOutboxEntry> = emptyList(),
    val received: List<V1ReceivedTextEntry> = emptyList(),
    /**
     * D-276: the send pause reads only entries with a higher id: set when a different device is bound
     * (its history says nothing about this one) and when a quick status is acknowledged (statuses take
     * their own lane and are not kept here).
     */
    val pauseFrom: Long = 0L,
) {
    override fun toString() = "V1TextOutboxSnapshot(count=${entries.size}, received=${received.size})"
}

internal interface V1TextOutboxStorage {
    fun load(): V1TextOutboxSnapshot?
    fun save(snapshot: V1TextOutboxSnapshot): Boolean
}

/** Owned by the BLE runtime thread. A durable reservation precedes each possible BLE write. */
internal class V1TextOutbox(
    private val storage: V1TextOutboxStorage,
    /** Called once for each newly saved received text or status (task 3 notifications). */
    private val onReceived: (V1ReceivedTextEntry) -> Unit = {},
    /** Shown next to each message. [nowMillis] is a monotonic clock for retry timing only. */
    private val wallClockMillis: () -> Long = System::currentTimeMillis,
    private val nowMillis: () -> Long,
) {
    private val loaded = storage.load()
    private var snapshot = loaded ?: V1TextOutboxSnapshot()
    var unavailable = loaded == null
        private set
    private var recipientToken = snapshot.recipient?.let { V1QuickStatusRecipient() }
    val recipient: V1QuickStatusRecipient? get() = recipientToken.takeUnless { unavailable }
    val entries: List<V1TextOutboxEntry> get() = snapshot.entries
    val received: List<V1ReceivedTextEntry> get() = snapshot.received
    private var retryReadyAt = 0L
    /** D-276: the one Try again message allowed to go while sending is paused. */
    private var probeId: Long? = null

    /**
     * D-276: read from the saved history since [V1TextOutboxSnapshot.pauseFrom], so it lasts across an
     * app restart as the history does. Only "Delivery unconfirmed" counts as unanswered: a failed or
     * refused send never went on air.
     */
    val pause: V1SendPauseState get() {
        val from = snapshot.pauseFrom
        val paused = !unavailable && V1SendPause.paused((entries.filter { it.id > from }.map { it.id to outcome(it) } +
            received.filter { it.id > from }.map { it.id to V1SendPause.Outcome.HEARD })
            .sortedByDescending { it.first }.asSequence().map { it.second })
        if (!paused) return V1SendPauseState()
        val trying = entries.any {
            it.id == probeId && (it.state == V1TextOutboxPhase.WAITING || it.state == V1TextOutboxPhase.IN_FLIGHT)
        }
        // D-309 (I-354): Try again sends the oldest unanswered text, so held texts keep their order.
        return V1SendPauseState(true, trying,
            entries.firstOrNull { it.id > from && it.state == V1TextOutboxPhase.UNCONFIRMED }?.text)
    }

    /**
     * D-276: a quick status this device sent was acknowledged by the other device. Statuses take their
     * own lane and are never paused; their acknowledgement shows the path works, so it lifts the pause.
     */
    fun statusAcknowledged() {
        if (pause.paused) nextId()?.let { commit(snapshot.copy(pauseFrom = it - 1)) }
    }

    private fun outcome(entry: V1TextOutboxEntry) = when (entry.state) {
        V1TextOutboxPhase.SENT -> V1SendPause.Outcome.ACKNOWLEDGED
        V1TextOutboxPhase.UNCONFIRMED -> V1SendPause.Outcome.UNANSWERED
        else -> V1SendPause.Outcome.OPEN
    }

    init {
        // A process interruption can occur between a write and the terminal board event.
        if (entries.any { it.state == V1TextOutboxPhase.IN_FLIGHT }) {
            commit(snapshot.copy(entries = entries.map {
                if (it.state == V1TextOutboxPhase.IN_FLIGHT) it.copy(state = V1TextOutboxPhase.UNCONFIRMED) else it
            }))
        }
        waitBeforeRetry(waiting()?.attempts ?: 0)
    }

    fun bindRecipient(digest: String): Boolean {
        if (unavailable) return false
        if (digest == snapshot.recipient) return true
        val rebound = snapshot.entries.map {
            when (it.state) {
                V1TextOutboxPhase.WAITING -> it.copy(state = V1TextOutboxPhase.FAILED)
                V1TextOutboxPhase.IN_FLIGHT -> it.copy(state = V1TextOutboxPhase.UNCONFIRMED)
                else -> it
            }
        }
        // D-276: a different device starts unpaused; the earlier history says nothing about it.
        if (!commit(snapshot.copy(recipient = digest, entries = rebound,
                pauseFrom = (nextId() ?: Long.MAX_VALUE) - 1))) return false
        recipientToken = V1QuickStatusRecipient()
        retryReadyAt = 0
        probeId = null
        return true
    }

    fun enqueue(recipient: V1QuickStatusRecipient, text: String): Boolean {
        if (recipient !== this.recipient || V1TextComposer.refusal(text) != null) return false
        // D-276: while paused only Try again (the oldest unanswered text, D-309; once at a time) is taken.
        val pause = pause
        val probe = pause.paused
        if (probe && (pause.trying || text != pause.retryText)) return false
        // A Try again copy left waiting by an app restart is used rather than saved twice.
        if (probe) entries.lastOrNull { it.state == V1TextOutboxPhase.WAITING && it.text == text }?.let {
            probeId = it.id
            return true
        }
        val id = nextId() ?: return false
        val retained = entries.toMutableList()
        if (retained.size >= V1_TEXT_OUTBOX_LIMIT) {
            val oldestFinished = retained.indexOfFirst {
                it.state != V1TextOutboxPhase.WAITING && it.state != V1TextOutboxPhase.IN_FLIGHT
            }
            if (oldestFinished < 0) return false
            retained.removeAt(oldestFinished)
        }
        retained.add(V1TextOutboxEntry(id, text, V1TextOutboxPhase.WAITING, attempts = 0, atMillis = wallClockMillis()))
        if (!commit(snapshot.copy(entries = retained.toList()))) return false
        if (probe) probeId = id
        return true
    }

    /**
     * Keeps a text the board delivered so it stays shown after the link drops and after a restart (I-148).
     * A re-delivery of the same radio message is kept once. Returns true when the text is in the history.
     */
    fun receive(digest: String, messageId: UInt, counter: ULong, text: String): Boolean {
        if (unavailable || !V1TextComposer.readable(text) || !bindRecipient(digest)) return false
        if (received.any { it.messageId == messageId && it.counter == counter }) return true
        return keep(V1ReceivedTextEntry(nextId() ?: return false, messageId, counter, text, wallClockMillis()))
    }

    /**
     * Keeps a quick status the board delivered (task 3), so it shows in the history with its time and a
     * "Need assistance" stays visible until seen. The runtime accepts each status event once.
     */
    fun receiveStatus(
        digest: String, status: io.github.nbjelanovic.otprotocol.CompanionQuickStatus,
        /** The board's message id and counter, when it gives them (the F6 bench carrier, I-257). */
        messageId: UInt = 0u, counter: ULong = 0uL,
    ): Boolean {
        if (unavailable || !bindRecipient(digest)) return false
        if (counter != 0uL && received.any { it.messageId == messageId && it.counter == counter }) return true
        return keep(V1ReceivedTextEntry(nextId() ?: return false, messageId, counter, V1QuickStatusComposer.label(status),
            wallClockMillis(), status.wireValue))
    }

    /**
     * I-257: on the F6 bench link a quick status goes to the board at once, not through this queue. It is
     * still kept in the history, reserved before the write like a queued text, so a later refusal can't
     * hide an earlier status the other device received. Returns the entry id for [finishAttempt].
     */
    fun recordSentStatus(digest: String, status: io.github.nbjelanovic.otprotocol.CompanionQuickStatus): Long? {
        if (unavailable || !bindRecipient(digest)) return null
        val id = nextId() ?: return null
        val retained = entries.toMutableList()
        if (retained.size >= V1_TEXT_OUTBOX_LIMIT) {
            val oldestFinished = retained.indexOfFirst {
                it.state != V1TextOutboxPhase.WAITING && it.state != V1TextOutboxPhase.IN_FLIGHT
            }
            if (oldestFinished < 0) return null
            retained.removeAt(oldestFinished)
        }
        retained.add(V1TextOutboxEntry(id, V1QuickStatusComposer.label(status), V1TextOutboxPhase.IN_FLIGHT,
            attempts = 1, atMillis = wallClockMillis()))
        return id.takeIf { commit(snapshot.copy(entries = retained.toList())) }
    }

    /** Drops a reserved entry that never reached the board (nothing was written). */
    fun discardAttempt(id: Long) {
        if (entries.none { it.id == id && it.state == V1TextOutboxPhase.IN_FLIGHT }) return
        commit(snapshot.copy(entries = entries.filterNot { it.id == id }))
    }

    private fun keep(entry: V1ReceivedTextEntry): Boolean {
        val kept = (received + entry).takeLast(V1_TEXT_RECEIVED_LIMIT)
        if (!commit(snapshot.copy(received = kept))) return false
        onReceived(entry)
        return true
    }

    private fun nextId(): Long? {
        val last = maxOf(entries.lastOrNull()?.id ?: 0L, received.lastOrNull()?.id ?: 0L)
        return if (last == Long.MAX_VALUE) null else last + 1
    }

    fun nextDelayMillis(): Long? {
        if (unavailable || waiting() == null || entries.any { it.state == V1TextOutboxPhase.IN_FLIGHT }) return null
        return (retryReadyAt - nowMillis()).coerceAtLeast(0)
    }

    fun beginAttempt(): V1TextOutboxEntry? {
        if (nextDelayMillis() != 0L) return null
        val entry = waiting() ?: return null
        val attempt = entry.copy(state = V1TextOutboxPhase.IN_FLIGHT, attempts = entry.attempts + 1)
        return attempt.takeIf { replace(attempt) }
    }

    fun finishAttempt(id: Long, result: V1TextOutboxResult) {
        val entry = entries.firstOrNull { it.id == id && it.state == V1TextOutboxPhase.IN_FLIGHT } ?: return
        val phase = when (result) {
            V1TextOutboxResult.SENT -> V1TextOutboxPhase.SENT
            V1TextOutboxResult.FAILED -> V1TextOutboxPhase.FAILED
            V1TextOutboxResult.UNCONFIRMED -> V1TextOutboxPhase.UNCONFIRMED
            V1TextOutboxResult.RETRYABLE -> if (entry.attempts < V1_TEXT_OUTBOX_MAX_ATTEMPTS) {
                V1TextOutboxPhase.WAITING
            } else V1TextOutboxPhase.FAILED
        }
        if (replace(entry.copy(state = phase))) {
            waitBeforeRetry(if (phase == V1TextOutboxPhase.WAITING) entry.attempts else 0)
        }
    }

    private fun waitBeforeRetry(attempts: Int) {
        retryReadyAt = nowMillis() + when (attempts) {
            1 -> 5_000L
            2 -> 15_000L
            else -> 0L
        }
    }

    /** D-276: while paused, saved texts wait; only the Try again text goes. */
    private fun waiting() = if (pause.paused) entries.firstOrNull { it.id == probeId && it.state == V1TextOutboxPhase.WAITING }
        else entries.firstOrNull { it.state == V1TextOutboxPhase.WAITING }

    private fun replace(entry: V1TextOutboxEntry) =
        commit(snapshot.copy(entries = entries.map { if (it.id == entry.id) entry else it }))

    private fun commit(next: V1TextOutboxSnapshot): Boolean {
        if (unavailable || !storage.save(next)) {
            unavailable = true
            return false
        }
        snapshot = next
        return true
    }
}
