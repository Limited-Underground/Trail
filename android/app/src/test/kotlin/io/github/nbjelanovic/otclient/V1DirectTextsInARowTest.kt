package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.random.Random
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/**
 * I-632: several texts in a row between phones, each with a simulated device. The device follows the firmware
 * (DirectTextSession, DirectConversationRadio): one frame waits for its ACK at a time (busy meanwhile), three tries
 * four seconds apart, a receipt goes when nothing else waits, and it only answers when its phone asks. A device with
 * several chats has one of them on the radio at a time, for at least 15 seconds while others wait; it holds up to four
 * texts for those, and each change of chat makes new keys. All share the air:
 * each listens before it sends, and frames that overlap are lost. The phone's
 * side is the app's own session, asked as BleCompanionRuntime asks it. The times are those of the simulation, not of a
 * radio.
 */
class V1DirectTextsInARowTest {
    private class Kept(val serial: UInt, val id: UInt, val text: String)
    private enum class Kind { TEXT, RECEIPT, START }
    private class Frame(val from: Side, val to: Side, val kind: Kind, val id: UInt)
    private class Waiting(val chat: Chat, val id: UInt)

    /** One side's end of a chat. */
    private class Chat(val slot: Int, val with: Side) {
        val binding = CompanionDirectBinding(ByteArray(32) { (it + with.seed).toByte() }, ByteArray(32) { (it + 0x41).toByte() })
        val shown = mutableListOf<String>()
        var generation = 5uL
        val inbox = ArrayDeque<Kept>()
        var serial = 0u
        val phases = HashMap<UInt, CompanionDirectDelivery>()
        val texts = HashMap<UInt, String>()
        /** No new turn on the radio for texts waiting here before then. */
        var turnAgainAt = 0L
        var doneAt: Long? = null
    }

    /** One phone with its device. */
    private inner class Side(val name: String, val seed: Int, val random: Random) {
        val chats = mutableListOf<Chat>()
        val store = V1DirectChatStore { now }.also { it.elapsedMillis = { now } }
        var busyAnswers = 0
        /** This phone also follows groups: their questions take their turn on the same connection. */
        var groups = false
        private var groupAt = 0L
        private var next = 1u
        private var pending: Triple<Long, UInt, ByteArray>? = null
        private var laneBusyUntil = 0L
        private var timer: Long? = null
        private var due = false
        private val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            val command = checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes))
            pending = Triple(now + LINK_MILLIS + random.nextLong(60L), id, answer(command)); true
        }, {}, { entry, m -> chats.first { it.binding == entry.conversation.binding }.shown += m.text })

        fun chatWith(side: Side) = chats.first { it.with === side }

        // ---- The device ----
        private val receipts = ArrayDeque<Waiting>()
        private val held = ArrayDeque<Waiting>()
        private var out: Frame? = null
        private var tries = 0
        private var tryAt = 0L
        private var ackAt: Pair<Long, Frame>? = null
        private val taken = HashSet<Frame>()
        private var live: Chat? = null
        private var liveSince = 0L
        /** The keys of a chat that just got the radio are ready then. */
        private var keysAt = 0L
        /** A contact did not answer: this device asks it for new keys. */
        private var startAt: Long? = null
        var airUntil = 0L

        private fun stale(slot: Int, generation: ULong) = chats.getOrNull(slot)?.generation != generation
        private fun answer(c: CompanionDirectCommand): ByteArray = when (c) {
            is CompanionDirectCommand.Read -> chat(c.slot, chats.getOrNull(c.slot))
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            is CompanionDirectCommand.Send -> plain(CompanionDirectOperation.SEND, take(c).also { if (it == CompanionDirectStatus.BUSY) busyAnswers++ })
            is CompanionDirectCommand.PollReceived -> if (stale(c.slot, c.generation)) plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.STALE)
                else chats[c.slot].let { chat ->
                    chat.inbox.removeAll { it.serial <= c.after }
                    chat.inbox.firstOrNull()?.let { text(chat, it) } ?: plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
                }
            is CompanionDirectCommand.Collected -> if (stale(c.slot, c.generation)) plain(CompanionDirectOperation.COLLECTED, CompanionDirectStatus.STALE)
                else {
                    if (receipts.none { it.chat.slot == c.slot && it.id == c.messageId }) receipts += Waiting(chats[c.slot], c.messageId)
                    plain(CompanionDirectOperation.COLLECTED)
                }
            is CompanionDirectCommand.PollDelivery -> if (stale(c.slot, c.generation)) plain(CompanionDirectOperation.DELIVERY, CompanionDirectStatus.STALE)
                else chats[c.slot].let { chat -> chat.phases[c.messageId]?.let { delivered(chat, c.messageId, it) } }
                    ?: plain(CompanionDirectOperation.DELIVERY, CompanionDirectStatus.REFUSED)
            is CompanionDirectCommand.PollLocation -> plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            CompanionDirectCommand.ReadStart -> plain(CompanionDirectOperation.START, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.ReadRequest -> plain(CompanionDirectOperation.REQUESTS, CompanionDirectStatus.BUSY)
            else -> error("$name: unexpected $c")
        }

        private fun take(c: CompanionDirectCommand.Send): CompanionDirectStatus {
            if (stale(c.text.slot, c.text.generation)) return CompanionDirectStatus.STALE
            val chat = chats[c.text.slot]
            val id = c.text.messageId
            if (chat.phases[id] == CompanionDirectDelivery.COLLECTED || held.any { it.chat === chat && it.id == id }) return CompanionDirectStatus.OK
            chat.texts[id] = c.text.text
            if (chat !== live || now < keysAt || held.any { it.chat === chat }) {
                if (held.size == HELD) return CompanionDirectStatus.BUSY
                held += Waiting(chat, id)
            } else {
                if (out != null) return CompanionDirectStatus.BUSY
                put(Frame(this, chat.with, Kind.TEXT, id))
            }
            chat.phases[id] = CompanionDirectDelivery.QUEUED
            return CompanionDirectStatus.OK
        }

        private fun put(frame: Frame) { out = frame; tries = 0; tryAt = now + pass() }
        /** The device's main loop comes round to it. */
        private fun pass() = random.nextLong(100L, 900L)
        private fun maySwitch() = out == null && now >= keysAt && now - liveSince >= DWELL_MILLIS

        /** [chat] gets the radio; seven frames make its new keys. */
        private fun turn(chat: Chat) {
            live = chat
            liveSince = now
            keysAt = now + random.nextLong(4_000L, 7_000L)
            keyFrames += 7
            chat.turnAgainAt = now + DWELL_MILLIS
        }

        private fun keysReady(chat: Chat) {
            chat.generation++
            chat.with.newKeys(this, chat.generation)
        }

        private fun newKeys(from: Side, generation: ULong) {
            chatWith(from).generation = generation
            startAt = null
            out?.takeIf { it.to === from }?.let { lost(it); out = null }
        }

        private fun lost(frame: Frame) {
            if (frame.kind == Kind.TEXT) chatWith(frame.to).phases[frame.id] = CompanionDirectDelivery.FAILED
        }

        private fun air(frame: Frame, ack: Boolean) {
            airUntil = now + AIR_MILLIS
            frames++
            onAir += Air(this, frame, ack, now, airUntil)
        }

        fun device() {
            if (live == null) live = chats.first()
            val chat = checkNotNull(live)
            if (now < airUntil) return
            ackAt?.let { (at, of) -> if (now >= at) { if (quiet()) { ackAt = null; air(of, true) }; return } }
            if (keysAt != 0L) {
                if (now < keysAt) return
                keysAt = 0L
                keysReady(chat)
            }
            if (maySwitch()) (held.firstOrNull { it.chat !== chat && now >= it.chat.turnAgainAt }
                ?: receipts.firstOrNull { it.chat !== chat && now >= it.chat.turnAgainAt })?.let { turn(it.chat); return }
            startAt?.let { if (now >= it && out == null && quiet()) { startAt = now + 3_000L + pass(); air(Frame(this, chat.with, Kind.START, 0u), false); return } }
            if (out == null && startAt == null) {
                val text = held.firstOrNull { it.chat === chat }
                if (text != null) { held -= text; put(Frame(this, chat.with, Kind.TEXT, text.id)) }
                else receipts.firstOrNull { it.chat === chat }?.let { put(Frame(this, chat.with, Kind.RECEIPT, it.id)) }
            }
            val frame = out ?: return
            if (now < tryAt) return
            if (tries == TRIES) { lost(frame); out = null; startAt = now + pass(); return }
            if (!quiet()) { tryAt = now + pass() / 4; return }
            tries++
            tryAt = now + TRY_MILLIS + pass() / 2  // when its loop comes round, so two devices don't keep colliding
            air(frame, false)
        }

        /** [frame] arrived whole, or the ACK of it. */
        fun hears(frame: Frame, ack: Boolean) {
            val from = if (ack) frame.to else frame.from
            val chat = chatWith(from)
            if (frame.kind == Kind.START) {
                if (chat === live) { if (now >= keysAt && out == null) turn(chat) } else if (maySwitch()) turn(chat)
                return
            }
            if (chat !== live || now < keysAt) return  // it has no keys for it now
            startAt = null
            if (ack) {
                val mine = out?.takeIf { it === frame } ?: return
                if (mine.kind == Kind.RECEIPT) receipts.removeAll { it.chat === chat && it.id == mine.id }
                else if (chat.phases[mine.id] != CompanionDirectDelivery.COLLECTED) chat.phases[mine.id] = CompanionDirectDelivery.DELIVERED
                out = null
                return
            }
            ackAt = now + pass() to frame
            if (!taken.add(frame)) return
            if (frame.kind == Kind.RECEIPT) chat.phases[frame.id] = CompanionDirectDelivery.COLLECTED
            else if (chat.inbox.none { it.id == frame.id }) chat.inbox += Kept(++chat.serial, frame.id, checkNotNull(from.chatWith(this).texts[frame.id]))
        }

        // ---- The phone ----
        fun open() { session.connected() }
        fun write(chat: Chat, text: String) { session.submit(V1DirectAction.Send(chat.binding, text)) }
        fun ready() = store.model.conversations.count { it.composerEnabled } == chats.size
        fun arrived(chat: Chat) = store.model.messages(chat.binding).none { it.retrying }

        fun phone() {
            pending?.let { (at, id, bytes) -> if (now >= at) { pending = null; check(session.receive(id, bytes)) } else return }
            timer?.let { if (now >= it) { timer = null; due = true } }
            if (groups && now >= groupAt) { groupAt = now + GROUP_CHAT_POLL_MILLIS; laneBusyUntil = now + 4 * LINK_MILLIS }
            if (now < laneBusyUntil) return
            while (!session.busy && (due || session.waiting)) { due = false; if (!session.poll() && !session.busy) break }
            if (timer == null) timer = session.pollDelayMillis()?.let { now + it }
        }
    }

    private class Air(val from: Side?, val frame: Frame?, val ack: Boolean, val start: Long, val until: Long)
    private var now = 1_000_000L
    private val onAir = mutableListOf<Air>()
    /** Frames the chats put on the air, and those of their key changes. */
    private var frames = 0
    private var keyFrames = 0

    private fun step(sides: List<Side>) {
        now += STEP_MILLIS
        sides.forEach { it.phone(); it.device() }
        onAir.filter { now >= it.until && now - STEP_MILLIS < it.until }.forEach { air ->
            val frame = air.frame ?: return@forEach
            if (onAir.none { it !== air && it.start < air.until && air.start < it.until })
                (if (air.ack) frame.from else frame.to).hears(frame, air.ack)
        }
        onAir.removeAll { now - it.until > 2 * AIR_MILLIS }
    }

    /** A device listens before it sends; two that start at the same moment do not hear each other. */
    private fun quiet() = onAir.none { it.start < now && now < it.until }

    private class Run(val seconds: Double, val busy: Int, val frames: Int, val chats: List<Double>)

    private fun link(a: Side, b: Side) { a.chats += Chat(a.chats.size, b); b.chats += Chat(b.chats.size, a) }

    /** [sides] share the air; [written] says who writes how many to whom. [groupTraffic]: two groups send as well. */
    private fun run(seed: Int, sides: List<Side>, random: Random, groupTraffic: Boolean, written: List<Triple<Side, Side, Int>>): Run {
        // Phones never ask their devices in step.
        sides.forEach { it.open(); repeat(random.nextInt(150)) { step(sides) } }
        repeat(2_000) { if (!sides.all { it.ready() } || it < 400) step(sides) }
        check(sides.all { it.ready() })
        repeat(random.nextInt(60)) { step(sides) }
        frames = 0; keyFrames = 0
        val from = now
        var groupAt = now
        fun texts(from: Side, to: Side, count: Int) = (1..count).map { "${from.name} to ${to.name} $it" }
        written.forEach { (a, b, count) ->
            texts(a, b, count).forEach { a.write(a.chatWith(b), it) }
            repeat(random.nextInt(50)) { step(sides) }
        }
        while (true) {
            var open = false
            written.forEach { (a, b, count) ->
                val chat = a.chatWith(b)
                if (chat.doneAt == null) {
                    if (a.arrived(chat) && b.chatWith(a).shown.size >= count) chat.doneAt = now else open = true
                }
            }
            if (!open) break
            if (groupTraffic && now >= groupAt && quiet()) {
                // A group text or its ACK, from any of the members.
                groupAt = now + random.nextLong(500L, 2_500L)
                onAir += Air(null, null, false, now, now + AIR_MILLIS)
            }
            step(sides)
            assertTrue(now - from < 1_200_000L, "seed $seed: never all there")
        }
        written.forEach { (a, b, count) ->
            assertEquals(texts(a, b, count), b.chatWith(a).shown, "seed $seed: each once, in the order written")
        }
        return Run((now - from) / 1000.0, sides.sumOf { it.busyAnswers }, frames + keyFrames,
            written.map { (a, b, _) -> (checkNotNull(a.chatWith(b).doneAt) - from) / 1000.0 })
    }

    private fun two(seed: Int, both: Boolean): Run {
        onAir.clear()
        val random = Random(seed)
        val a = Side("a", 1, random)
        val b = Side("b", 2, random)
        link(a, b)
        return run(seed, listOf(a, b), random, false, listOfNotNull(Triple(a, b, 5), Triple(b, a, 5).takeIf { both }))
    }

    /** One device with three chats and two groups; everyone writes at once. */
    private fun many(seed: Int): Run {
        onAir.clear()
        val random = Random(seed)
        val hub = Side("hub", 1, random).also { it.groups = true }
        val others = (1..3).map { Side("other $it", 1 + 40 * it, random) }
        others.forEach { link(hub, it) }
        return run(seed, listOf(hub) + others, random, true, others.flatMap { listOf(Triple(hub, it, 3), Triple(it, hub, 3)) })
    }

    private fun measured(what: String, runs: List<Run>): List<Run> = runs.also {
        println("I-632 $what: average %.1f s, longest %.1f s, busy answers %.1f, frames %.1f, first chat done %.1f s, last %.1f s".format(
            runs.map { it.seconds }.average(), runs.maxOf { it.seconds }, runs.map { it.busy }.average(),
            runs.map { it.frames }.average(), runs.map { it.chats.min() }.average(), runs.map { it.chats.max() }.average()))
    }

    @Test
    fun fiveTextsInARowArriveSoonAndInOrder() {
        val seconds = measured("one side", (1..40).map { two(it, both = false) }).map { it.seconds }.average()
        assertTrue(seconds < ONE_SIDE_SECONDS, "$seconds s")
    }

    @Test
    fun fiveFromBothSidesAtOnceArriveSoonAndInOrder() {
        val seconds = measured("both sides", (1..40).map { two(it, both = true) }).map { it.seconds }.average()
        assertTrue(seconds < BOTH_SIDES_SECONDS, "$seconds s")
    }

    @Test
    fun threeChatsAndTwoGroupsAtOnceShareTheAir() {
        // I-632: sooner, with no more frames than before (249.9), and the first chat to finish gains nothing on the others.
        val runs = measured("three chats, two groups", (1..40).map { many(it) })
        val seconds = runs.map { it.seconds }.average()
        val frames = runs.map { it.frames }.average()
        assertTrue(seconds < MANY_SECONDS, "$seconds s")
        assertTrue(frames < MANY_FRAMES, "$frames frames")
    }

    // The device's answers (OTDC v1).
    private fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN).put("OTDC".encodeToByteArray()).put(1).put(op.wire.toByte())
            .put(status.wire.toByte())
    private fun plain(op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK): ByteArray =
        header(8, op, status).array()
    private fun chat(slot: Int, chat: Chat?): ByteArray {
        if (chat == null) return BleDirectSessionTest.readEmpty(slot)
        val out = header(84, CompanionDirectOperation.READ).put(8, slot.toByte()).put(9, CompanionDirectState.READY.wire.toByte())
            .putLong(12, chat.generation.toLong()).array()
        chat.binding.peer.copyInto(out, 20)
        chat.binding.scope.copyInto(out, 52)
        return out
    }
    private fun text(chat: Chat, kept: Kept): ByteArray {
        val bytes = kept.text.encodeToByteArray()
        val out = header(28 + bytes.size, CompanionDirectOperation.RECEIVED).put(8, chat.slot.toByte())
            .putLong(12, chat.generation.toLong()).putInt(20, kept.serial.toInt()).putInt(24, kept.id.toInt()).array()
        bytes.copyInto(out, 28)
        return out
    }
    private fun delivered(chat: Chat, id: UInt, phase: CompanionDirectDelivery): ByteArray =
        header(24, CompanionDirectOperation.DELIVERY).put(8, chat.slot.toByte()).put(9, phase.wire.toByte())
            .putLong(12, chat.generation.toLong()).putInt(20, id.toInt()).array()

    companion object {
        const val STEP_MILLIS = 20L
        /** One question to the device and its answer over Bluetooth. */
        const val LINK_MILLIS = 120L
        const val AIR_MILLIS = 100L
        const val TRIES = 3
        /** Texts a device holds for chats without the radio, and how long one chat keeps it while others wait. */
        const val HELD = 4
        const val DWELL_MILLIS = 15_000L
        const val TRY_MILLIS = 4_000L
        /** Before I-632 26.2 s, 41.7 s and 194.2 s on average. */
        const val ONE_SIDE_SECONDS = 22.5
        const val BOTH_SIDES_SECONDS = 35.0
        const val MANY_SECONDS = 185.0
        const val MANY_FRAMES = 250.0
    }
}
