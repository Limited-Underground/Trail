package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionServerDirectBody
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCodec
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCommand.Delivery
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCommand.Read
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCommand.Send
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCommand.State
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCommand.Turn
import io.github.nbjelanovic.otprotocol.CompanionServerDirectReason
import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private const val GROUP = 0x0102030405060708uL
private const val OTHER = 0x1112131415161718uL
private const val TAG = 0xA1B2C3D4u

/** D-426: the phone's side of the chats with a group's server, against a small model of the device's records. */
class BleServerChatSessionTest {
    private class Text(val serial: UInt, val group: ULong, val tag: UInt, val number: UInt, val words: String, val skipped: Int = 0)

    /** What the device keeps, by the rules of server_direct_phone.cpp. Answers are bytes, as on the link. */
    private class Board {
        var boot = 100u
        var next = 1u
        val received = mutableListOf<Text>()
        val chats = mutableMapOf(GROUP to Chat())
        val sent = mutableListOf<String>()
        val deliveries = mutableMapOf<Pair<UInt, UInt>, Pair<Int, Int>>()
        var gateway = false
        /** Answers this status instead, for the command it is asked about. */
        var instead: (CompanionServerDirectCommand) -> Int? = { null }

        class Chat(var tag: UInt = TAG, var server: Boolean = true, var on: Boolean = true, var off: Boolean = false,
            var last: UInt = 0u, var waiting: Int = 0)

        fun arrives(words: String, number: UInt, group: ULong = GROUP, tag: UInt = TAG, skipped: Int = 0) {
            received += Text(next++, group, tag, number, words, skipped)
        }

        fun answer(command: CompanionServerDirectCommand): ByteArray {
            val body = ByteArrayOutputStream()
            val status = if (gateway) 2 else instead(command) ?: run(command, DataOutputStream(body))
            return "OTGC".encodeToByteArray() + byteArrayOf(1, command.operation.wire.toByte(), status.toByte(), 0) +
                if (status == 0) body.toByteArray() else ByteArray(0)
        }

        private fun DataOutputStream.u32(value: UInt) = writeInt(Integer.reverseBytes(value.toInt()))
        private fun DataOutputStream.u64(value: ULong) = writeLong(java.lang.Long.reverseBytes(value.toLong()))

        private fun run(command: CompanionServerDirectCommand, out: DataOutputStream): Int {
            when (command) {
                is State -> {
                    val chat = chats[command.groupId] ?: return 5
                    out.u64(command.groupId); out.u32(chat.tag)
                    val open = chat.server && chat.on && !chat.off
                    out.writeByte((if (chat.server) 1 else 0) + (if (chat.on) 2 else 0) + (if (chat.off) 4 else 0) + (if (open) 8 else 0))
                    out.writeByte(chat.waiting); out.u32(chat.last)
                }
                is Turn -> {
                    val chat = chats[command.groupId] ?: return 5
                    chat.off = !command.on
                    out.u64(command.groupId); out.writeByte(if (command.on) 1 else 0)
                }
                is Send -> {
                    val chat = chats[command.groupId] ?: return 5
                    if (chat.tag != command.tag) return 3
                    if (chat.waiting == 4) return 8
                    sent += command.text; chat.waiting++; chat.last++
                    deliveries[chat.tag to chat.last] = 0 to 0
                    out.u64(command.groupId); out.u32(chat.tag); out.u32(chat.last)
                }
                is Read -> {
                    val after = if (command.boot == boot) command.after else 0u
                    if (after >= next) return 3
                    received.removeAll { it.serial <= after }
                    val text = received.firstOrNull() ?: return 5
                    val words = text.words.encodeToByteArray()
                    out.u32(boot); out.u32(text.serial); out.u64(text.group); out.u32(text.tag); out.u32(text.number)
                    out.writeByte(text.skipped); out.writeByte(words.size); out.write(words)
                }
                is Delivery -> {
                    val (state, reason) = deliveries[command.tag to command.number] ?: return 5
                    out.u64(command.groupId); out.u32(command.tag); out.u32(command.number)
                    out.writeByte(state); out.writeByte(reason)
                }
            }
            return 0
        }
    }

    private class Storage : V1ServerChatStorage {
        var bytes: ByteArray? = null
        var fails = false
        var unreadable = false
        var readFails = false
        override fun load(): V1ServerChatLoad = when {
            readFails -> V1ServerChatLoad.Failed
            unreadable -> V1ServerChatLoad.Unreadable
            else -> V1ServerChatLoad.Found(bytes?.let { checkNotNull(V1ServerChatSnapshotCodec.decode(it)) } ?: V1ServerChatSnapshot())
        }
        override fun save(snapshot: V1ServerChatSnapshot): Boolean {
            if (fails) return false
            bytes = checkNotNull(V1ServerChatSnapshotCodec.encode(snapshot))
            return true
        }
        override fun keepAside(): Boolean { unreadable = false; return true }
    }

    private inner class Phone(val board: Board = Board(), val storage: Storage = Storage()) {
        var now = 0L
        var enabled = true
        var groups: List<ULong>? = listOf(GROUP)
        val asked = mutableListOf<CompanionServerDirectCommand>()
        val heard = mutableListOf<String>()
        /** The board does it, but the answer never comes. */
        var loses: (CompanionServerDirectCommand) -> Boolean = { false }
        var writes = true
        private var exchange = 0u
        private var out: Pair<UInt, CompanionServerDirectCommand>? = null
        var store = V1ServerChatStore { 1_000L }.also { it.attach(storage) }
        var session = connect()

        private fun connect() = BleServerChatSession(store, { true }, { ++exchange }, { id, payload ->
            if (writes) {
                val command = checkNotNull(CompanionServerDirectCodec.decodeCommand(payload))
                asked += command
                out = id to command
            }
            writes
        }, {}, { enabled }, { groups }, { _, m -> heard += m.text }, { now })

        fun reconnect() { session.close(); out = null; session = connect() }
        /** The app was closed and started again. */
        fun restart() { store = V1ServerChatStore { 1_000L }.also { it.attach(storage) }; reconnect() }

        /** Answers what is out, then lets everything waiting go. */
        fun settle() {
            repeat(60) {
                val (id, command) = out ?: run { if (!session.waiting || !session.next()) return; out!! }
                out = null
                val answer = board.answer(command)
                if (loses(command)) session.lost(id) else assertTrue(session.receive(id, answer))
            }
            error("never settles")
        }
        fun turn(millis: Long = GROUP_CHAT_POLL_MILLIS) { now += millis; session.tick(); settle() }
        fun say(text: String): Boolean = session.sendText(GROUP, text).also { settle() }
        val chat get() = checkNotNull(store.chat(GROUP))
        val texts get() = chat.messages.map { it.text }
        val last get() = chat.messages.last()
    }

    @Test fun nothingAtAllGoesToADeviceWithoutTheFeature() {
        val phone = Phone().apply { enabled = false }
        repeat(20) { phone.turn() }
        assertFalse(phone.say("Hello"))
        assertFalse(phone.session.waiting || phone.session.pollable)
        assertEquals(emptyList<CompanionServerDirectCommand>(), phone.asked)
    }

    @Test fun textsOfEveryGroupAreReadInOneRowAndKept() {
        val phone = Phone()
        phone.board.arrives("Welcome", 1u)
        phone.board.arrives("For the other group", 1u, OTHER, 7u)
        phone.board.arrives("Gate 2 is open", 4u, skipped = 2)
        phone.turn()
        assertEquals(listOf(Read(0u, 0u), Read(100u, 1u), Read(100u, 2u), Read(100u, 3u)), phone.asked.filterIsInstance<Read>())
        assertEquals(listOf("Welcome", "Gate 2 is open"), phone.texts)
        assertEquals(2, phone.last.skipped)
        assertEquals("For the other group", phone.store.chat(OTHER)?.messages?.single()?.text)
        assertEquals(listOf("Welcome", "For the other group", "Gate 2 is open"), phone.heard)
        assertTrue(phone.board.received.isEmpty())
        phone.restart()
        assertEquals(listOf("Welcome", "Gate 2 is open"), phone.texts)
        phone.turn()
        assertEquals(Read(100u, 3u), phone.asked.filterIsInstance<Read>().last())
        assertEquals(3, phone.heard.size)
    }

    @Test fun aTextIsNotGivenUpByTheDeviceBeforeThePhoneHasStoredIt() {
        val phone = Phone()
        phone.board.arrives("Only copy", 1u)
        phone.storage.fails = true
        repeat(5) { phone.turn() }
        // Shown once, but every read names the old position, so the device keeps it.
        assertEquals(listOf("Only copy"), phone.texts)
        assertEquals(listOf("Only copy"), phone.heard)
        assertTrue(phone.asked.filterIsInstance<Read>().all { it == Read(0u, 0u) })
        assertEquals(1, phone.board.received.size)
        assertTrue(phone.store.notKept)
        // The app dies here: the text is still on the device.
        phone.restart()
        assertNull(phone.store.chat(GROUP))
        phone.storage.fails = false
        phone.turn()
        assertEquals(listOf("Only copy"), phone.texts)
        assertTrue(phone.board.received.isEmpty())
        assertFalse(phone.store.notKept)
    }

    @Test fun aKeptFileThatCannotBeReadIsNotWrittenOverAndNothingIsRead() {
        val storage = Storage().apply { readFails = true }
        val phone = Phone(storage = storage)
        phone.board.arrives("Waits", 1u)
        phone.turn()
        assertTrue(phone.asked.none { it is Read })
        assertNull(storage.bytes)
        storage.readFails = false
        phone.turn()
        assertEquals(listOf("Waits"), phone.texts)
        val bad = Storage().apply { unreadable = true }
        assertEquals(emptyList<V1ServerChat>(), V1ServerChatStore().also { it.attach(bad) }.chats)
        assertFalse(bad.unreadable)
    }

    @Test fun aRestartOfTheDeviceOffersATextAgainAndItIsShownOnce() {
        val phone = Phone()
        phone.board.arrives("Once", 1u)
        // The phone stores it; the read that would delete it on the device never arrives.
        phone.loses = { it is Read && it.after == 1u }
        phone.board.instead = { if (it is Read && it.after == 1u) 1 else null }
        phone.turn()
        phone.board.instead = { null }; phone.loses = { false }
        phone.board.boot = 200u
        phone.reconnect(); phone.turn()
        assertEquals(listOf("Once"), phone.texts)
        assertEquals(listOf("Once"), phone.heard)
        assertEquals(Read(200u, 1u), phone.asked.last { it is Read })
        assertTrue(phone.board.received.isEmpty())
    }

    @Test fun aSerialGivenToAnotherTextAfterARestartIsShownAndNotDeletedUnread() {
        val phone = Phone()
        phone.board.arrives("Before", 1u)
        phone.turn()
        // The device lost its records: serial 1 and number 1 now belong to other words.
        phone.board.boot = 200u; phone.board.next = 1u
        phone.board.arrives("After", 1u)
        phone.reconnect(); phone.turn()
        assertEquals(listOf("Before", "After"), phone.texts)
        assertEquals(listOf("Before", "After"), phone.heard)
    }

    @Test fun aPositionTheDeviceDoesNotKnowIsForgotten() {
        val phone = Phone()
        phone.board.arrives("One", 1u); phone.board.arrives("Two", 2u)
        phone.turn()
        phone.board.next = 1u
        phone.board.arrives("Three", 3u)
        phone.turn()
        assertEquals(listOf(Read(100u, 2u), Read(0u, 0u), Read(100u, 1u)), phone.asked.filterIsInstance<Read>().takeLast(3))
        assertEquals(listOf("One", "Two", "Three"), phone.texts)
        // A device that says "stale" to 0, 0 as well is not asked in a loop.
        phone.board.instead = { if (it is Read) 3 else null }
        phone.turn()
        assertEquals(Read(0u, 0u), phone.asked.last())
    }

    @Test fun aSentTextIsFollowedUntilTheServersDeviceHasIt() {
        val phone = Phone()
        phone.turn()
        assertTrue(phone.say("On my way"))
        assertEquals(V1ServerTextState.WAITING, phone.last.state)
        assertEquals(1u, phone.last.number)
        phone.turn()
        assertEquals(V1ServerTextState.WAITING, phone.last.state)
        phone.board.deliveries[TAG to 1u] = 1 to 0
        phone.turn()
        assertEquals(V1ServerTextState.DELIVERED, phone.last.state)
        assertEquals(0, phone.chat.waiting)
        val before = phone.asked.count { it is Delivery }
        phone.turn()
        assertEquals(before, phone.asked.count { it is Delivery })
        phone.say("Late"); phone.board.deliveries[TAG to 2u] = 2 to 1
        phone.turn()
        assertEquals(V1ServerTextState.FAILED, phone.last.state)
        assertEquals(CompanionServerDirectReason.EXPIRED, phone.last.reason)
        phone.say("Lost"); phone.board.deliveries.clear()
        phone.turn()
        assertEquals(V1ServerTextState.UNKNOWN, phone.last.state)
        assertEquals(listOf("On my way", "Late", "Lost"), phone.board.sent)
    }

    @Test fun aLostAnswerToASendIsClearedUpByTheLastNumberAndNeverSentAgain() {
        // The device took it.
        val taken = Phone()
        taken.turn()
        taken.loses = { it is Send }
        taken.say("Taken")
        assertEquals(V1ServerTextState.WAITING, taken.last.state)
        assertEquals(1u, taken.last.number)
        assertEquals(listOf("Taken"), taken.board.sent)
        // It did not ("uncertain", and the number did not go up).
        val refused = Phone()
        refused.turn()
        refused.board.instead = { if (it is Send) 4 else null }
        refused.say("Not taken")
        assertEquals(V1ServerTextState.NOT_SENT, refused.last.state)
        // The chat started anew meanwhile: nobody can say.
        val anew = Phone()
        anew.turn()
        anew.loses = { (it is Send).also { sent -> if (sent) anew.board.chats[GROUP] = Board.Chat(tag = 9u) } }
        anew.say("Who knows")
        assertEquals(V1ServerTextState.UNKNOWN, anew.last.state)
        listOf(taken, refused, anew).forEach { phone ->
            repeat(30) { phone.turn() }
            assertEquals(1, phone.asked.count { it is Send })
        }
    }

    @Test fun aSendCutOffByTheConnectionOrTheAppIsClearedUpOnTheNextOne() {
        val phone = Phone()
        phone.turn()
        assertTrue(phone.session.sendText(GROUP, "Cut off"))
        phone.board.answer(phone.asked.last())
        phone.restart()
        assertEquals(V1ServerTextState.SENDING, phone.last.state)
        assertFalse("one at a time", phone.session.ready(GROUP))
        phone.turn()
        assertEquals(V1ServerTextState.WAITING, phone.last.state)
        assertEquals(1u, phone.last.number)
        // One that never left the phone was not sent.
        assertTrue(phone.session.sendText(GROUP, "Never left", laneFree = false))
        phone.reconnect()
        assertEquals(V1ServerTextState.NOT_SENT, phone.last.state)
        phone.turn()
        phone.writes = false
        assertTrue(phone.session.sendText(GROUP, "Not written"))
        assertEquals(V1ServerTextState.NOT_SENT, phone.last.state)
        assertEquals(listOf("Cut off"), phone.board.sent)
    }

    @Test fun aStateReadWhileATextWaitsForItsTurnDoesNotCallItNotSent() {
        val phone = Phone()
        phone.session.tick()
        phone.settle()
        phone.session.refresh(GROUP)
        assertTrue(phone.session.next())
        assertTrue(phone.session.sendText(GROUP, "Waits its turn", laneFree = false))
        var before: V1ServerTextState? = null
        phone.board.instead = { if (it is Send) before = phone.last.state; null }
        phone.settle()
        assertEquals(V1ServerTextState.SENDING, before)
        assertEquals(V1ServerTextState.WAITING, phone.last.state)
        assertEquals(listOf("Waits its turn"), phone.board.sent)
    }

    @Test fun nothingIsSentUnderATagTheDeviceHasNotConfirmedNowAndStaleStartsAnew() {
        val phone = Phone()
        assertFalse(phone.say("Too early"))
        phone.turn()
        phone.board.chats[GROUP] = Board.Chat(tag = 9u)
        phone.say("Old chat")
        assertEquals(V1ServerTextState.NOT_SENT, phone.last.state)
        assertEquals(9u, phone.chat.tag)
        phone.say("New chat")
        assertEquals(listOf(TAG, 9u), phone.chat.messages.map { it.tag })
        assertEquals(1u, phone.last.number)
        phone.reconnect()
        assertFalse(phone.say("Too early again"))
    }

    @Test fun fourWaitingTextsAreTheMost() {
        val phone = Phone()
        phone.turn()
        repeat(4) { assertTrue(phone.say("Text $it")) }
        assertFalse(phone.session.ready(GROUP))
        assertFalse(phone.say("Fifth"))
        assertEquals(4, phone.chat.messages.size)
        phone.board.deliveries[TAG to 1u] = 1 to 0
        phone.turn()
        assertTrue(phone.session.ready(GROUP))
        // The device counts for itself, too.
        phone.say("Fifth")
        assertEquals(V1ServerTextState.NOT_SENT, phone.last.state)
        assertEquals(4, phone.chat.waiting)
        assertFalse(phone.say("x".repeat(81)))
    }

    @Test fun offIsKeptOnThePhoneAndSetAgainOnADeviceThatForgotIt() {
        val phone = Phone()
        phone.turn()
        phone.session.turn(GROUP, false); phone.settle()
        assertTrue(phone.board.chats.getValue(GROUP).off)
        assertTrue(phone.chat.off)
        assertFalse(phone.session.ready(GROUP))
        // The device lost its record: first it has no chat, then one that is on.
        phone.board.chats.clear()
        phone.turn(BleServerChatSession.STATE_ROUND_MS)
        assertFalse(phone.chat.live)
        phone.board.chats[GROUP] = Board.Chat(tag = 9u)
        phone.restart()
        phone.turn()
        assertTrue(phone.board.chats.getValue(GROUP).off)
        phone.session.turn(GROUP, true); phone.settle()
        assertFalse(phone.board.chats.getValue(GROUP).off)
        assertFalse(phone.chat.off)
        assertNull(phone.chat.wanted)
        // A device that does not take it is asked once a round, not in a loop.
        phone.board.instead = { if (it is Turn) 1 else null }
        val before = phone.asked.count { it is Turn }
        phone.session.turn(GROUP, false); phone.settle()
        phone.turn(); phone.turn()
        assertTrue(phone.chat.off)
        assertTrue(phone.asked.count { it is Turn } - before <= 2)
    }

    @Test fun leavingKeepsTheTextsStopsSendingAndForgetsOff() {
        val phone = Phone()
        phone.turn(); phone.say("Bye")
        phone.session.turn(GROUP, false); phone.settle()
        phone.groups = emptyList()
        phone.turn()
        assertEquals(listOf("Bye"), phone.texts)
        assertFalse(phone.chat.live)
        assertNull(phone.chat.wanted)
        // What became of the last text is still asked about, and then nothing more.
        phone.board.deliveries[TAG to 1u] = 2 to 4
        phone.turn()
        assertEquals(CompanionServerDirectReason.ENDED, phone.last.reason)
        assertFalse(phone.session.pollable)
        // Joined again: a new membership, which starts as on.
        phone.board.chats[GROUP] = Board.Chat(tag = 9u)
        phone.groups = listOf(GROUP)
        phone.turn()
        assertTrue(phone.session.ready(GROUP))
        assertFalse(phone.chat.off)
    }

    @Test fun aGroupWithoutAServerAndAGatewaysOwnBoardHaveNoChat() {
        val plain = Phone().apply { board.chats[GROUP] = Board.Chat(server = false) }
        plain.turn()
        assertNull(plain.store.chat(GROUP))
        val gateway = Phone().apply { board.gateway = true }
        repeat(30) { gateway.turn() }
        assertNull(gateway.store.chat(GROUP))
        assertEquals(1, gateway.asked.size)
        // While the device has not listed its groups, nothing is asked.
        val early = Phone().apply { groups = null }
        early.turn()
        assertEquals(emptyList<CompanionServerDirectCommand>(), early.asked)
    }

    @Test fun theStateIsAskedOnceAMinuteAndSoonerWhenTheDeviceWasNotReady() {
        val phone = Phone()
        repeat(12) { phone.turn() }
        assertEquals(1, phone.asked.count { it is State })
        phone.turn()
        assertEquals(2, phone.asked.count { it is State })
        phone.groups = listOf(GROUP, OTHER)
        phone.turn()
        assertEquals(State(OTHER), phone.asked.last { it is State })
        val busy = Phone().apply { board.instead = { if (it is State) 1 else null } }
        busy.turn()
        busy.board.instead = { null }
        busy.turn(BleServerChatSession.STATE_RETRY_MS)
        assertTrue(busy.session.ready(GROUP))
    }

    @Test fun anAnswerToSomethingElseIsNotTaken() {
        val phone = Phone()
        phone.session.tick()
        assertTrue(phone.session.next())
        val id = checkNotNull(phone.session.pendingExchange)
        assertFalse(phone.session.receive(id + 1u, phone.board.answer(State(GROUP))))
        assertTrue(phone.session.receive(id, phone.board.apply { chats[OTHER] = Board.Chat() }.answer(State(OTHER))))
        assertNull(phone.store.chat(OTHER))
        assertNull(phone.store.chat(GROUP))
    }

    @Test fun theKeptFileHoldsEverythingAndRefusesWhatDoesNotFit() {
        val phone = Phone()
        phone.board.arrives("Déjà vu", 3u, skipped = 1)
        phone.turn(); phone.say("Sent"); phone.board.deliveries[TAG to 1u] = 2 to 3; phone.turn()
        phone.session.turn(GROUP, false); phone.settle()
        val bytes = checkNotNull(phone.storage.bytes)
        val kept = checkNotNull(V1ServerChatSnapshotCodec.decode(bytes))
        assertEquals(phone.store.chats, kept.chats)
        assertEquals(phone.store.position, kept.position)
        assertNull(V1ServerChatSnapshotCodec.decode(bytes + 0))
        for (size in bytes.indices) assertNull(V1ServerChatSnapshotCodec.decode(bytes.copyOf(size)))
        assertNull(V1ServerChatSnapshotCodec.decode(bytes.copyOf().also { it[0] = 2 }))
        assertFalse(phone.last.toString().contains("Sent"))
    }

    @Test fun aLongHistoryKeepsTheNewestAndAlwaysFitsItsFile() {
        val storage = Storage()
        val store = V1ServerChatStore { Long.MAX_VALUE }.also { it.attach(storage) }
        var serial = 0u
        for (group in 1..V1ServerChatStore.CHAT_LIMIT + 2) for (number in 1..V1ServerChatStore.HISTORY_LIMIT + 1) {
            if (number in 5..V1ServerChatStore.HISTORY_LIMIT - 2 && group > 1) continue
            assertTrue(store.received(CompanionServerDirectBody.Text(1u, ++serial, group.toULong(), 5u, number.toUInt(), 255,
                "x".repeat(80))).kept)
        }
        assertEquals(V1ServerChatStore.CHAT_LIMIT, store.chats.size)
        assertNull(store.chat(1uL))
        assertTrue(checkNotNull(storage.bytes).size <= V1ServerChatSnapshotCodec.MAX_BYTES)
        val full = V1ServerChatStore { 1L }
        for (number in 1..V1ServerChatStore.HISTORY_LIMIT + 1) full.received(
            CompanionServerDirectBody.Text(1u, number.toUInt(), 1uL, 5u, number.toUInt(), 0, "Text $number"))
        assertEquals("Text 2", full.chat(1uL)?.messages?.first()?.text)
        assertNotNull(V1ServerChatSnapshotCodec.encode(V1ServerChatSnapshot(1_000L, chats = full.chats)))
    }
}
