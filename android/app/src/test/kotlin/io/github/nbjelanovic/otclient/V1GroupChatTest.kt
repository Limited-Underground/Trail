package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Task 5 (F8 member messages): the phone side of the group conversation. */
class V1GroupChatTest {
    /** [shared] stands for the runtime's store, which outlives each connection's session. */
    private class Harness(shared: V1GroupChatStore? = null) {
        var now = 1_000_000L
        val store = shared ?: V1GroupChatStore { now }
        val sent = mutableListOf<Pair<UInt, ByteArray>>()
        val received = mutableListOf<V1GroupChatMessage>()
        var changes = 0
        var next = 1u
        var writes = true
        var more = false
        val session = BleGroupMessageSession(store, isCurrent = { true }, allocate = { next++ },
            send = { exchange, payload -> sent += exchange to payload; writes }, changed = { changes++ },
            onReceived = { received += it })

        fun reply(payload: ByteArray) = session.receive(sent.last().first,
            CompanionGroupConfigurationCodec.decodeResult(payload)) { more = it }
        fun lastOperation() = sent.last().second[5].toInt()
    }

    @Test fun readsReceivedTextsInOrderAndStartsAgainAfterABoardRestart() {
        val h = Harness()
        assertTrue(h.session.poll())
        assertEquals(11, h.lastOperation())
        assertEquals(0, after(h.sent.last().second))
        // First answer: learn the boot, then read again from the start of that boot.
        assertTrue(h.reply(message(boot = 7u, serial = 1u, text = "Hi")))
        assertTrue(h.more)
        assertTrue(h.store.messages.isEmpty())
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        h.session.poll()
        assertEquals(1, after(h.sent.last().second))
        h.reply(message(boot = 7u, serial = 2u, text = "On my way"))
        // The same serial again (a repeated answer) is shown once.
        h.session.poll()
        h.reply(message(boot = 7u, serial = 2u, text = "On my way"))
        assertEquals(listOf("Hi", "On my way"), h.store.messages.map { it.text })
        // Texts the board already kept when the app first reached it are shown, not notified.
        assertTrue(h.received.isEmpty())
        assertEquals("0102030405060708", h.store.messages.first().senderTag)
        // Nothing newer: wait for the next poll.
        h.session.poll()
        h.more = false
        h.reply(header(11, 5))
        assertFalse(h.more)
        // The board restarted: its serials start again.
        h.session.poll()
        h.reply(message(boot = 8u, serial = 1u, text = "Back"))
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 8u, serial = 1u, text = "Back"))
        assertEquals(listOf("Hi", "On my way", "Back"), h.store.messages.map { it.text })
        // After a board restart the texts are new: notified.
        assertEquals(listOf("Back"), h.received.map { it.text })
    }

    /**
     * I-210 (bench 2026-12-03): board B restarted, the S24 reconnected, and B received one text. The
     * app still asked "after serial 2" of the old boot, B answered "nothing newer" (which names no
     * boot), and the text showed only after the app was reopened.
     */
    @Test fun aReconnectAfterABoardRestartReadsTheNewBootFromTheStart() {
        val store = V1GroupChatStore { 1_000_000L }
        val before = Harness(store)
        before.session.poll()
        before.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        before.session.poll()
        before.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        before.session.poll()
        before.reply(message(boot = 7u, serial = 2u, text = "On my way"))
        before.session.poll()
        assertEquals(2, after(before.sent.last().second))
        before.reply(header(11, 5))

        // The board restarted: the link dropped and a new connection makes a new session.
        val h = Harness(store)
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        // Restarted with nothing received yet: keep asking from the start.
        h.reply(header(11, 5))
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 8u, serial = 1u, text = "after restart"))
        assertTrue(h.more)
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 8u, serial = 1u, text = "after restart"))
        assertEquals(listOf("Hi", "On my way", "after restart"), store.messages.map { it.text })
        // A text after a board restart is new: notified without reopening the app.
        assertEquals(listOf("after restart"), h.received.map { it.text })
        h.session.poll()
        assertEquals(1, after(h.sent.last().second))
    }

    /** A reconnect to the same boot (no restart) shows nothing twice and goes on after the last serial. */
    @Test fun aReconnectToTheSameBootShowsNothingTwice() {
        val store = V1GroupChatStore { 1_000_000L }
        val before = Harness(store)
        before.session.poll()
        before.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        before.session.poll()
        before.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        before.session.poll()
        before.reply(message(boot = 7u, serial = 2u, text = "On my way"))
        before.session.poll()
        before.reply(header(11, 5))

        val h = Harness(store)
        h.session.poll()
        assertEquals(0, after(h.sent.last().second))
        h.reply(message(boot = 7u, serial = 1u, text = "Hi"))
        assertTrue(h.more)
        h.session.poll()
        assertEquals(2, after(h.sent.last().second))
        h.reply(message(boot = 7u, serial = 3u, text = "Later"))
        assertEquals(listOf("Hi", "On my way", "Later"), store.messages.map { it.text })
        assertEquals(listOf("Later"), h.received.map { it.text })
    }

    @Test fun sendingRecordsTheTextAndFollowsItsDelivery() {
        val h = Harness()
        assertFalse(h.session.sendText(5uL, ""))
        assertFalse(h.session.sendText(5uL, "x".repeat(81)))
        assertTrue(h.session.sendText(5uL, "Camp at 6"))
        assertEquals(10, h.lastOperation())
        assertTrue(h.session.state().sending)
        assertFalse(h.session.sendText(5uL, "again"))  // one request at a time
        h.reply(sendResult(group = 5uL, number = 9u, total = 2, noPair = 1))
        val mine = h.store.messages.single()
        assertFalse(mine.incoming)
        assertEquals("Sending to 2 · 1 member not connected yet", V1GroupChatRules.deliveryText(mine))
        // The next poll asks for its delivery before reading new texts.
        h.session.poll()
        assertEquals(12, h.lastOperation())
        h.reply(deliveryResult(5uL, 9u, total = 2, noPair = 1, delivered = 1, failed = 0))
        assertEquals("Delivered to 1 of 2, still sending · 1 member not connected yet",
            V1GroupChatRules.deliveryText(h.store.messages.single()))
        h.session.poll()
        h.reply(deliveryResult(5uL, 9u, total = 2, noPair = 1, delivered = 2, failed = 0))
        val done = h.store.messages.single()
        assertTrue(done.deliveryFinal)
        assertEquals("Delivered to all 2 · 1 member not connected yet", V1GroupChatRules.deliveryText(done))
        h.session.poll()
        assertEquals(11, h.lastOperation())
    }

    @Test fun aSendTheBoardCannotPlaceSaysSoAndIsNeverRepeated() {
        val h = Harness()
        h.session.sendText(5uL, "Hi")
        h.reply(header(10, 5))
        assertTrue(h.session.state().notice!!.contains("member list"))
        assertEquals(5uL, h.session.state().noticeGroup)
        h.session.sendText(5uL, "Hi")
        h.reply(header(10, 2))
        assertEquals("Not sent: your device refused this message.", h.session.state().notice)
        h.session.sendText(5uL, "Hi")
        h.session.lost(h.sent.last().first)
        assertTrue(h.session.state().notice!!.contains("didn't confirm"))
        assertEquals(3, h.sent.size)
        assertTrue(h.store.messages.isEmpty())
        // A write that never left the phone is refused at once.
        h.writes = false
        assertFalse(h.session.sendText(5uL, "Hi"))
        assertFalse(h.session.busy)
    }

    @Test fun aDeliveryTheBoardNoLongerKeepsEndsAsNotConfirmed() {
        val h = Harness()
        h.session.sendText(5uL, "Hi")
        h.reply(sendResult(5uL, 9u, total = 2, noPair = 0))
        h.session.poll()
        h.reply(header(12, 5))
        val m = h.store.messages.single()
        assertTrue(m.deliveryFinal)
        assertEquals("Delivery not confirmed", V1GroupChatRules.deliveryText(m))
        assertTrue(V1GroupChatRules.failed(m))
        // A text with no member to go to is final at once.
        h.session.sendText(5uL, "Hello?")
        h.reply(sendResult(5uL, 10u, total = 0, noPair = 2))
        assertEquals("Not sent: no member is connected with your device yet",
            V1GroupChatRules.deliveryText(h.store.messages.last()))
        // Old sends stop being asked about.
        h.session.sendText(5uL, "Late")
        h.reply(sendResult(5uL, 11u, total = 1, noPair = 0))
        h.now += V1GroupChatRules.DELIVERY_WATCH_MS + 1
        h.session.poll()
        assertEquals(11, h.lastOperation())
        assertTrue(h.store.messages.last().deliveryFinal)
    }

    @Test fun softwareWithoutGroupMessagesStopsTheQuestions() {
        val h = Harness()
        h.session.poll()
        h.reply(header(11, 1))
        assertEquals(false, h.session.state().available)
        assertFalse(h.session.poll())
        assertFalse(h.session.sendText(5uL, "Hi"))
    }

    @Test fun rules() {
        assertEquals("Shorten your message before sending.", V1GroupChatRules.refusal("é".repeat(41)))
        assertNull(V1GroupChatRules.refusal("é".repeat(40)))
        assertEquals("80/80", V1GroupChatRules.counter("é".repeat(40)))
        val group = V1BoardGroupSummary(0, 5uL, 2u, 1, listOf(
            V1BoardGroupMember("Admin", true, "aa00000000000000"),
            V1BoardGroupMember("Member 2", false, "bb00000000000000"),
        ), distrusted = false)
        assertEquals("Administrator", V1GroupChatRules.senderName("aa00000000000000", group, false))
        assertEquals("Member 2", V1GroupChatRules.senderName("bb00000000000000", group, true))
        assertEquals("Someone in the group", V1GroupChatRules.senderName("cc00000000000000", group, true))
        assertEquals("Someone in the group", V1GroupChatRules.senderName("aa00000000000000", null, true))
        assertTrue(V1GroupChatRules.reachText(false).contains("administrator"))
        val sent = V1GroupChatMessage(1, 5uL, false, "", "x", 0L, 1u, CompanionGroupDelivery(5uL, 1u, 3, 0, 1, 2), true)
        assertEquals("Delivered to 1 of 3 · 2 not delivered", V1GroupChatRules.deliveryText(sent))
        assertEquals("Not delivered", V1GroupChatRules.deliveryText(
            sent.with(CompanionGroupDelivery(5uL, 1u, 1, 0, 0, 1), true)))
        assertEquals("Delivered", V1GroupChatRules.deliveryText(sent.with(CompanionGroupDelivery(5uL, 1u, 1, 0, 1, 0), true)))
        val help = V1GroupChatMessage(2, 5uL, true, "aa00000000000000", "Need assistance", 0L, 2u)
        assertTrue(help.assistance)
        assertEquals(help, V1GroupChatUnread.pendingAssistance(listOf(help), emptyMap()))
        assertNull(V1GroupChatUnread.pendingAssistance(listOf(help), mapOf(5uL to 2L)))
    }

    @Test fun conversationKeys() {
        assertEquals(V1ConversationKey.Paired, V1ConversationKey.parse("paired"))
        assertEquals(V1ConversationKey.Group(0x107uL), V1ConversationKey.parse(V1ConversationKey.Group(0x107uL).key))
        assertNull(V1ConversationKey.parse("group:0"))
        assertNull(V1ConversationKey.parse("group:zz"))
        assertNull(V1ConversationKey.parse(null))
    }

    private fun after(command: ByteArray) =
        java.nio.ByteBuffer.wrap(command, 8, 4).order(java.nio.ByteOrder.LITTLE_ENDIAN).int

    private fun header(operation: Int, status: Int) =
        byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, operation.toByte(), status.toByte(), 0)

    private fun message(boot: UInt, serial: UInt, text: String, group: ULong = 5uL): ByteArray {
        val bytes = text.encodeToByteArray()
        val b = java.nio.ByteBuffer.allocate(39 + bytes.size).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        b.put(header(11, 0)).putInt(boot.toInt()).putInt(serial.toInt()).putLong(group.toLong())
        b.put(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8)).putInt(serial.toInt() + 10).put(0).put(0).put(bytes.size.toByte()).put(bytes)
        return b.array()
    }

    private fun sendResult(group: ULong, number: UInt, total: Int, noPair: Int): ByteArray =
        java.nio.ByteBuffer.allocate(22).order(java.nio.ByteOrder.LITTLE_ENDIAN).put(header(10, 0))
            .putLong(group.toLong()).putInt(number.toInt()).put(total.toByte()).put(noPair.toByte()).array()

    private fun deliveryResult(group: ULong, number: UInt, total: Int, noPair: Int, delivered: Int, failed: Int) =
        java.nio.ByteBuffer.allocate(24).order(java.nio.ByteOrder.LITTLE_ENDIAN).put(header(12, 0))
            .putLong(group.toLong()).putInt(number.toInt()).put(total.toByte()).put(noPair.toByte())
            .put(delivered.toByte()).put(failed.toByte()).array()
}
