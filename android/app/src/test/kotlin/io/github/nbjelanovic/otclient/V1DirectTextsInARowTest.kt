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
 * I-632: several texts in a row between two phones, each with a simulated device. The device follows the firmware
 * (DirectTextSession, DirectConversationRadio): one frame waits for its ACK at a time (busy meanwhile), three tries
 * four seconds apart, a receipt goes when nothing else waits, and it only answers when its phone asks. The phone's side
 * is the app's own session, asked as BleCompanionRuntime asks it. The times are those of the simulation, not of a radio.
 */
class V1DirectTextsInARowTest {
    private class Kept(val serial: UInt, val id: UInt, val text: String)
    private class Frame(val id: UInt, val receipt: Boolean, val text: String)

    /** One phone with its device. */
    private inner class Side(val name: String, seed: Int, val random: Random) {
        lateinit var other: Side
        val binding = CompanionDirectBinding(ByteArray(32) { (it + seed).toByte() }, ByteArray(32) { (it + 0x41).toByte() })
        val store = V1DirectChatStore { now }.also { it.elapsedMillis = { now } }
        val shown = mutableListOf<String>()
        var busyAnswers = 0
        private var next = 1u
        private var pending: Triple<Long, UInt, ByteArray>? = null
        private var timer: Long? = null
        private var due = false
        private val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            val command = checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes))
            pending = Triple(now + LINK_MILLIS + random.nextLong(60L), id, answer(command)); true
        }, {}, { _, m -> shown += m.text })

        // ---- The device ----
        private val inbox = ArrayDeque<Kept>()
        private var serial = 0u
        private val phases = HashMap<UInt, CompanionDirectDelivery>()
        private val receipts = ArrayDeque<UInt>()
        private var out: Frame? = null
        private var tries = 0
        private var tryAt = 0L
        private var ackAt: Pair<Long, Frame>? = null
        private val taken = HashSet<Pair<UInt, Boolean>>()
        /** On the air until then: it hears nothing meanwhile. */
        var airUntil = 0L

        private fun answer(c: CompanionDirectCommand): ByteArray = when (c) {
            is CompanionDirectCommand.Read -> chat(c.slot, binding.takeIf { c.slot == 0 })
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            is CompanionDirectCommand.Send -> when {
                phases[c.text.messageId] == CompanionDirectDelivery.COLLECTED -> plain(CompanionDirectOperation.SEND)
                out != null -> { busyAnswers++; plain(CompanionDirectOperation.SEND, CompanionDirectStatus.BUSY) }
                else -> {
                    put(Frame(c.text.messageId, false, c.text.text)); phases[c.text.messageId] = CompanionDirectDelivery.QUEUED
                    plain(CompanionDirectOperation.SEND)
                }
            }
            is CompanionDirectCommand.PollReceived -> {
                inbox.removeAll { it.serial <= c.after }
                inbox.firstOrNull()?.let { text(it.serial, it.id, it.text) }
                    ?: plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
            }
            is CompanionDirectCommand.Collected -> {
                if (c.messageId !in receipts) receipts += c.messageId
                plain(CompanionDirectOperation.COLLECTED)
            }
            is CompanionDirectCommand.PollDelivery -> phases[c.messageId]?.let { delivered(c.messageId, it) }
                ?: plain(CompanionDirectOperation.DELIVERY, CompanionDirectStatus.REFUSED)
            is CompanionDirectCommand.PollLocation -> plain(CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            CompanionDirectCommand.ReadStart -> plain(CompanionDirectOperation.START, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.ReadRequest -> plain(CompanionDirectOperation.REQUESTS, CompanionDirectStatus.BUSY)
            else -> error("$name: unexpected $c")
        }

        private fun put(frame: Frame) { out = frame; tries = 0; tryAt = now + pass() }
        /** The device's main loop comes round to it. */
        private fun pass() = random.nextLong(100L, 900L)

        fun device() {
            ackAt?.let { (at, of) ->
                if (now >= at && now >= airUntil) { ackAt = null; airUntil = now + AIR_MILLIS; onAir += Air(this, of, true, airUntil) }
            }
            if (out == null) receipts.firstOrNull()?.let { put(Frame(it, true, "")) }
            val frame = out ?: return
            if (now < tryAt || now < airUntil) return
            if (tries == TRIES) {
                if (!frame.receipt) phases[frame.id] = CompanionDirectDelivery.FAILED
                out = null
                return
            }
            tries++
            tryAt = now + TRY_MILLIS + pass() / 2  // when its loop comes round, so two devices don't keep colliding
            airUntil = now + AIR_MILLIS
            onAir += Air(this, frame, false, airUntil)
        }

        /** [frame] arrived whole, or the ACK of it. */
        fun hears(frame: Frame, ack: Boolean) {
            if (ack) {
                val mine = out?.takeIf { it === frame } ?: return
                if (mine.receipt) receipts.remove(mine.id) else if (phases[mine.id] != CompanionDirectDelivery.COLLECTED)
                    phases[mine.id] = CompanionDirectDelivery.DELIVERED
                out = null
                return
            }
            ackAt = now + pass() to frame
            if (frame.receipt) phases[frame.id] = CompanionDirectDelivery.COLLECTED
            else if (taken.add(frame.id to false)) { check(inbox.size < 8); inbox += Kept(++serial, frame.id, frame.text) }
        }

        // ---- The phone ----
        fun open() { session.connected() }
        fun write(text: String) { session.submit(V1DirectAction.Send(binding, text)) }
        fun ready() = store.model.conversations.any { it.composerEnabled }
        fun allArrived() = store.model.messages(binding).none { it.retrying }

        fun phone() {
            pending?.let { (at, id, bytes) -> if (now >= at) { pending = null; check(session.receive(id, bytes)) } else return }
            timer?.let { if (now >= it) { timer = null; due = true } }
            while (!session.busy && (due || session.waiting)) { due = false; if (!session.poll() && !session.busy) break }
            if (timer == null) timer = session.pollDelayMillis()?.let { now + it }
        }
    }

    private class Air(val from: Side, val frame: Frame, val ack: Boolean, val until: Long)
    private var now = 1_000_000L
    private val onAir = mutableListOf<Air>()

    private fun step(a: Side, b: Side) {
        now += STEP_MILLIS
        listOf(a, b).forEach { it.phone(); it.device() }
        val ended = onAir.filter { now >= it.until }
        onAir -= ended.toSet()
        // One that was on the air itself at any time during the frame did not hear it.
        ended.forEach { air ->
            val to = air.from.other
            if (to.airUntil <= air.until - AIR_MILLIS) to.hears(air.frame, air.ack)
        }
    }

    private class Run(val seconds: Double, val busy: Int)

    private fun run(seed: Int, both: Boolean): Run {
        onAir.clear()
        val random = Random(seed)
        val a = Side("a", 1, random)
        val b = Side("b", 2, random)
        a.other = b; b.other = a
        // Two phones never ask their devices in step.
        a.open()
        repeat(random.nextInt(150)) { step(a, b) }
        b.open()
        repeat(2_000) { if (!a.ready() || !b.ready() || it < 400) step(a, b) }
        check(a.ready() && b.ready())
        repeat(random.nextInt(60)) { step(a, b) }
        val written = (1..5).map { "text $it" }
        val from = now
        written.forEach { a.write(it) }
        if (both) { repeat(random.nextInt(50)) { step(a, b) }; written.forEach { b.write(it) } }
        val each = if (both) 5 else 0
        while (!(a.allArrived() && b.allArrived() && b.shown.size >= 5 && a.shown.size >= each)) {
            step(a, b)
            assertTrue(now - from < 600_000L, "seed $seed: never all there")
        }
        assertEquals(written, b.shown, "seed $seed: each once, in the order written")
        assertEquals(if (both) written else emptyList(), a.shown, "seed $seed: each once, in the order written")
        return Run((now - from) / 1000.0, a.busyAnswers + b.busyAnswers)
    }

    private fun average(both: Boolean): Double {
        val runs = (1..40).map { run(it, both) }
        val seconds = runs.map { it.seconds }.average()
        println("I-632 both=$both: average %.1f s, longest %.1f s, busy answers %.1f".format(
            seconds, runs.maxOf { it.seconds }, runs.map { it.busy }.average()))
        return seconds
    }

    @Test
    fun fiveTextsInARowArriveSoonAndInOrder() {
        val seconds = average(both = false)
        assertTrue(seconds < ONE_SIDE_SECONDS, "$seconds s")
    }

    @Test
    fun fiveFromBothSidesAtOnceArriveSoonAndInOrder() {
        val seconds = average(both = true)
        assertTrue(seconds < BOTH_SIDES_SECONDS, "$seconds s")
    }

    // The device's answers (OTDC v1).
    private fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN).put("OTDC".encodeToByteArray()).put(1).put(op.wire.toByte())
            .put(status.wire.toByte())
    private fun plain(op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK): ByteArray =
        header(8, op, status).array()
    private fun chat(slot: Int, binding: CompanionDirectBinding?): ByteArray {
        if (binding == null) return BleDirectSessionTest.readEmpty(slot)
        val out = header(84, CompanionDirectOperation.READ).put(8, slot.toByte()).put(9, CompanionDirectState.READY.wire.toByte())
            .putLong(12, 5L).array()
        binding.peer.copyInto(out, 20)
        binding.scope.copyInto(out, 52)
        return out
    }
    private fun text(serial: UInt, sender: UInt, text: String): ByteArray {
        val bytes = text.encodeToByteArray()
        val out = header(28 + bytes.size, CompanionDirectOperation.RECEIVED).putLong(12, 5L).putInt(20, serial.toInt())
            .putInt(24, sender.toInt()).array()
        bytes.copyInto(out, 28)
        return out
    }
    private fun delivered(id: UInt, phase: CompanionDirectDelivery): ByteArray =
        header(24, CompanionDirectOperation.DELIVERY).put(9, phase.wire.toByte()).putLong(12, 5L).putInt(20, id.toInt()).array()

    companion object {
        const val STEP_MILLIS = 20L
        /** One question to the device and its answer over Bluetooth. */
        const val LINK_MILLIS = 120L
        const val AIR_MILLIS = 100L
        const val TRIES = 3
        const val TRY_MILLIS = 4_000L
        /** Before I-632 28.7 s and 45.9 s on average. */
        const val ONE_SIDE_SECONDS = 25.0
        const val BOTH_SIDES_SECONDS = 40.0
    }
}
