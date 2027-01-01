package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-428 (I-563): the message queue of a private chat, one test per rule. */
class V1DirectQueueTest {
    private fun binding(seed: Int) =
        CompanionDirectBinding(ByteArray(32) { (seed + it).toByte() }, ByteArray(32) { (seed + 0x40 + it).toByte() })
    private val alice = binding(1)
    private val bob = binding(9)
    private val help = V1DirectChatRules.assistanceLabel
    private var wall = 1_800_000_000_000L
    private var elapsed = 50_000L
    private fun pass(millis: Long) { wall += millis; elapsed += millis }

    /** The phone's file: every save and load goes through the codec. */
    private class Disk : V1DirectChatStorage {
        var bytes = checkNotNull(V1DirectChatSnapshotCodec.encode(V1DirectChatSnapshot()))
        override fun load() = V1DirectChatSnapshotCodec.decode(bytes)?.let { V1DirectChatLoad.Found(it) } ?: V1DirectChatLoad.Unreadable
        override fun save(snapshot: V1DirectChatSnapshot): Boolean {
            bytes = V1DirectChatSnapshotCodec.encode(snapshot) ?: return false
            return true
        }
        override fun keepAside() = false
    }
    private val disk = Disk()
    private var m = app()

    private fun app(first: UInt = 100u) = V1DirectConversations({ wall }, first, { elapsed }).also { it.attach(disk) }
    private fun ready(generation: ULong = 5uL) {
        for (slot in 0 until CompanionDirectConfigurationCodec.CONVERSATIONS) {
            val b = when (slot) { 0 -> alice; 1 -> bob; else -> null }
            m.onResult(CompanionDirectResult.Conversation(slot, if (b == null) CompanionDirectState.EMPTY else CompanionDirectState.READY,
                if (b == null) 0uL else generation, b))
        }
    }
    init { ready() }

    private fun write(text: String, chat: CompanionDirectBinding = alice): UInt {
        assertTrue(m.write(chat, text), text)
        return m.messages(chat).last { it.outgoing }.messageId
    }
    /** What goes to the device now; it takes it unless [status] says otherwise. */
    private fun goes(chat: CompanionDirectBinding = alice, status: CompanionDirectStatus = CompanionDirectStatus.OK): String? {
        val sent = (m.resendDue(chat) as? CompanionDirectCommand.Send)?.text ?: return null
        m.sendAnswered(chat, sent.messageId, status)
        return sent.text
    }
    private fun phase(id: UInt, phase: CompanionDirectDelivery, slot: Int = 0, generation: ULong = 5uL) =
        m.onResult(CompanionDirectResult.Delivery(slot, generation, id, phase))
    private fun arrives(id: UInt, slot: Int = 0, generation: ULong = 5uL) = phase(id, CompanionDirectDelivery.COLLECTED, slot, generation)
    private fun shown(chat: CompanionDirectBinding = alice) =
        m.messages(chat).filter { it.outgoing }.map { it.text to V1DirectChatRules.deliveryText(it, queue = m.queue(chat)) }

    // ---- The button ----

    @Test
    fun theButtonSaysQueueFromTheFirstWaitingMessageAndSendOnceAllArrived() {
        assertFalse(m.queue(alice).waits)
        val one = write("one")
        assertTrue(m.queue(alice).waits, "at once, not only after a failure")
        goes()
        phase(one, CompanionDirectDelivery.DELIVERED)
        assertTrue(m.queue(alice).waits, "on their device is not on their phone")
        arrives(one)
        assertFalse(m.queue(alice).waits)
        // Removing what waits brings Send back too.
        val two = write("two")
        val three = write("three")
        goes()
        phase(two, CompanionDirectDelivery.FAILED)
        assertTrue(m.delete(alice, three))
        assertTrue(m.queue(alice).waits)
        assertTrue(m.delete(alice, two), "it is failing, nothing is out")
        assertFalse(m.queue(alice).waits)
    }

    @Test
    fun tenMayBeQueuedAndNeedAssistanceStillGoes() {
        val first = write("on its way")
        repeat(V1DirectQueue.LIMIT) { assertFalse(m.queue(alice).full); write("queued $it") }
        assertTrue(m.queue(alice).full)
        var refused: V1DirectSendGuard? = null
        assertFalse(m.write(alice, "one more") { refused = it })
        assertEquals(V1DirectSendGuard.QUEUE_FULL, refused)
        assertEquals("Queue is full", V1DirectSendGuard.QUEUE_FULL.notice)
        assertFalse(m.queue(alice).allows("one more"))
        assertTrue(m.queue(alice).allows(help))
        write(help)
        assertEquals(help, goes())
        arrives(m.messages(alice).last().messageId)
        arrives(first)
        assertFalse(m.queue(alice).full, "one left the queue")
        write("one more")
    }

    // ---- The messages ----

    @Test
    fun oneIsOnItsWayAndTheRestFollowByThemselvesInOrderWithTheirOwnTime() {
        val written = listOf("one", "two", "three").map { text -> write(text).also { pass(10_000L) } }
        val times = m.messages(alice).map { it.atMillis }
        assertEquals("one", goes())
        assertNull(goes())
        assertEquals(listOf("one" to "Sending\u2026", "two" to "Queued", "three" to "Queued"), shown())
        phase(written[0], CompanionDirectDelivery.FAILED)
        assertEquals(listOf("one" to "Failed sending. Will retry.", "two" to "Queued", "three" to "Queued"), shown())
        pass(DIRECT_RESEND_FIRST_MILLIS)
        assertEquals("one", goes(), "the failing one again, never the next")
        phase(written[0], CompanionDirectDelivery.DELIVERED)
        assertNull(goes(), "not before it is on the other phone")
        arrives(written[0])
        assertEquals("two", goes())
        assertEquals(listOf("one" to "Delivered", "two" to "Sending\u2026", "three" to "Queued"), shown())
        arrives(written[1])
        assertEquals("three", goes())
        arrives(written[2])
        assertNull(goes())
        assertEquals(times, m.messages(alice).map { it.atMillis }, "the time each was written")
    }

    @Test
    fun aQueuedMessageCanBeChangedOrDeletedAndTheOneOnItsWayCannot() {
        val one = write("one")
        val two = write("two")
        val three = write("three")
        goes()
        assertFalse(m.edit(alice, one, "changed"))
        assertFalse(m.delete(alice, one), "being sent right now")
        assertTrue(m.edit(alice, two, "two, changed"))
        assertFalse(m.edit(alice, two, "x".repeat(CompanionDirectConfigurationCodec.SEND_TEXT_BYTES + 1)))
        assertTrue(m.delete(alice, three))
        assertFalse(m.delete(alice, three))
        arrives(one)
        assertEquals("two, changed", goes())
        assertFalse(m.edit(alice, two, "too late"))
        assertEquals(two, m.messages(alice).last().messageId, "it kept its place and its id")
        arrives(two)
        assertFalse(m.delete(alice, two), "it arrived")
    }

    @Test
    fun anotherChatIsNeverHeldUp() {
        val one = write("to alice")
        goes()
        phase(one, CompanionDirectDelivery.FAILED)
        write("waits")
        write("to bob", bob)
        assertEquals(1, m.queue(alice).queued)
        assertEquals("to bob", goes(bob))
        assertEquals(0, m.queue(bob).queued)
    }

    // ---- Need assistance ----

    @Test
    fun aMessageThatSaysSendingIsNeverDeletedHoweverLongItTakes() {
        // It is going: only a queued or a failed one can be deleted.
        val one = write("one")
        goes()
        phase(one, CompanionDirectDelivery.DELIVERED)
        pass(3_600_000)
        assertEquals("Sending\u2026", shown().single().second)
        assertFalse(V1DirectChatRules.mayDelete(m.messages(alice).single(), V1DirectDeliveryText.SENDING))
        assertFalse(m.delete(alice, one))
    }

    /** Eight chats, each with a message that failed at the same moment. */
    private fun eightFailing(): List<CompanionDirectBinding> {
        val all = (0 until 8).map { binding(1 + 8 * it) }
        all.forEachIndexed { slot, chat -> m.onResult(CompanionDirectResult.Conversation(slot, CompanionDirectState.READY, 5uL, chat)) }
        all.forEachIndexed { slot, chat ->
            val id = write("to $slot", chat)
            goes(chat)
            phase(id, CompanionDirectDelivery.FAILED, slot)
        }
        return all
    }
    private fun nextOf(chats: List<CompanionDirectBinding>): String? {
        val sent = (m.resendNext(chats) as? CompanionDirectCommand.Send)?.text ?: return null
        m.sendAnswered(chats[sent.slot], sent.messageId, CompanionDirectStatus.OK)
        phase(sent.messageId, CompanionDirectDelivery.FAILED, sent.slot)
        return sent.text
    }

    @Test
    fun severalWaitingChatsRepeatOneAtATimeAndEachGetsItsTurn() {
        val all = eightFailing()
        val went = mutableListOf<Pair<Long, String>>()
        repeat(8 * 60) { pass(1_000); nextOf(all)?.let { went += elapsed to it } }
        assertTrue(went.zipWithNext().all { (a, b) -> b.first - a.first >= DIRECT_REPEAT_GAP_MILLIS }, "$went")
        val turns = went.groupingBy { it.second }.eachCount()
        assertEquals(8, turns.size, "none is left out: $turns")
        assertTrue(turns.values.max() - turns.values.min() <= 1, "$turns")
    }

    @Test
    fun afterAnAppRestartWaitingChatsDoNotAllRepeatAtOnce() {
        val all = eightFailing()
        m = app(500u)
        all.forEachIndexed { slot, chat -> m.onResult(CompanionDirectResult.Conversation(slot, CompanionDirectState.READY, 5uL, chat)) }
        assertNotNull(nextOf(all))
        assertNull(nextOf(all))
        pass(DIRECT_REPEAT_GAP_MILLIS)
        assertNotNull(nextOf(all))
        assertNull(nextOf(all))
    }

    @Test
    fun aRepeatInAnotherChatNeverHoldsUpANewMessageAnAnswerOrNeedAssistance() {
        val all = eightFailing()
        pass(DIRECT_RESEND_FIRST_MILLIS)
        assertEquals("to 0", nextOf(all))
        // The person here writes, the other person writes, Need assistance: each goes at once.
        write("more", all[3])
        assertEquals("to 3", nextOf(all))
        m.onResult(CompanionDirectResult.Received(CompanionDirectText(5, 5uL, 1u, "here"), 77u))
        assertEquals("to 5", nextOf(all))
        write(help, all[6])
        assertEquals(help, nextOf(all))
        assertNull(nextOf(all))
    }

    @Test
    fun needAssistanceGoesAheadAndNothingElseGoesUntilItArrived() {
        val one = write("one")
        val two = write("two")
        goes()
        phase(one, CompanionDirectDelivery.FAILED)
        val urgent = write(help)
        assertEquals(help, goes())
        assertEquals(listOf("one" to "Queued", "two" to "Queued", help to "Sending\u2026"), shown())
        pass(DIRECT_RESEND_FIRST_MILLIS)
        phase(urgent, CompanionDirectDelivery.FAILED)
        assertEquals(help, goes(), "it goes again, not the regular ones")
        phase(urgent, CompanionDirectDelivery.DELIVERED)
        assertNull(goes(), "not before it is on their phone")
        // The one that was failing went out once: it may be taken out, not changed.
        assertFalse(m.edit(alice, one, "changed"))
        arrives(urgent)
        assertEquals("one", goes(), "back at the front of the queue")
        arrives(one)
        assertEquals("two", goes())
        arrives(two)
        assertFalse(m.queue(alice).waits)
    }

    @Test
    fun needAssistancePressedAgainWhileItWaitsAddsNothing() {
        write(help)
        goes()
        write(help)
        assertEquals(listOf(help), m.messages(alice).map { it.text })
        arrives(m.messages(alice).single().messageId)
        write(help)
        assertEquals(2, m.messages(alice).size, "a new one once it arrived")
    }

    @Test
    fun aBusyDeviceIsOfferedNeedAssistanceEveryTwoSeconds() {
        write("one")
        goes()
        write(help)
        assertEquals(help, goes(status = CompanionDirectStatus.BUSY))
        assertNull(goes())
        pass(DIRECT_URGENT_RETRY_MILLIS)
        assertEquals(help, goes())
    }

    // ---- Nothing is lost, sent twice or reordered ----

    @Test
    fun theQueueSurvivesAnAppRestart() {
        val ids = listOf("one", "two", "three").map { write(it) }
        goes()
        pass(5_000L)
        m = app(first = 900u)
        ready()
        assertEquals(ids, m.messages(alice).map { it.messageId })
        assertEquals(listOf("one" to "Sending\u2026", "two" to "Queued", "three" to "Queued"), shown())
        assertTrue(m.edit(alice, ids[1], "two, changed"), "still only on this phone")
        m = app(first = 900u)
        ready()
        arrives(ids[0])
        assertEquals("two, changed", goes())
        arrives(ids[1])
        assertEquals("three", goes())
        assertTrue(write("four") > ids[2])
    }

    @Test
    fun anAppStoppedBeforeTheDeviceAnsweredSendsTheSameIdAgain() {
        val one = write("one")
        write("two")
        val first = assertNotNull(m.resendDue(alice) as? CompanionDirectCommand.Send)
        m = app()
        ready()
        assertFalse(m.edit(alice, one, "changed"), "the device may have it")
        val again = assertNotNull(m.resendDue(alice) as? CompanionDirectCommand.Send)
        assertEquals(first.text.messageId, again.text.messageId, "the other phone shows it once")
        assertEquals(first.text.text, again.text.text)
    }

    @Test
    fun theQueueSurvivesAPhoneRestart() {
        val one = write("one")
        val two = write("two")
        goes()
        phase(one, CompanionDirectDelivery.FAILED)
        // The phone's elapsed clock starts again at zero, and its device has restarted too (new keys).
        wall += 3_600_000L
        elapsed = 1_000L
        m = app()
        ready(generation = 6uL)
        assertEquals("one", goes(), "at once, not when an old timer says")
        assertNull(goes())
        arrives(one, generation = 6uL)
        assertEquals("two", goes())
        arrives(two, generation = 6uL)
        assertFalse(m.queue(alice).waits)
    }

    @Test
    fun aLostBluetoothLinkKeepsTheQueueAndMoreCanBeWritten() {
        val one = write("one")
        assertNotNull(m.resendDue(alice))
        // The link drops before the device answered; the person writes on.
        m.deliveryUnknown(alice, one)
        val two = write("two")
        pass(60_000L)
        ready()
        assertEquals("one", goes())
        arrives(one)
        assertEquals("two", goes())
        arrives(two)
    }

    @Test
    fun aLostConfirmationIsAskedForAgainAndTheNextWaits() {
        val one = write("one")
        write("two")
        goes()
        phase(one, CompanionDirectDelivery.DELIVERED)
        // Their phone has it, but its receipt was lost: the same message goes again, and their phone answers again.
        pass(DIRECT_RESEND_FIRST_MILLIS)
        val copy = assertNotNull(m.resendDue(alice) as? CompanionDirectCommand.Send)
        assertEquals(one, copy.text.messageId)
        m.sendAnswered(alice, one, CompanionDirectStatus.OK)
        assertNull(goes())
        // They write back: they are there, so the receipt is asked for at once.
        pass(DIRECT_RECEIPT_GRACE_MILLIS)
        m.onResult(CompanionDirectResult.Received(CompanionDirectText(0, 5uL, 1u, "hi"), 77u))
        assertEquals("one", goes())
        arrives(one)
        assertEquals("two", goes())
        assertEquals(1, m.messages(alice).count { it.text == "one" })
    }

    @Test
    fun aMessageTheDeviceDidNotTakeCanStillBeChanged() {
        val one = write("one")
        assertEquals("one", goes(status = CompanionDirectStatus.BUSY))
        write(help)
        assertTrue(m.edit(alice, one, "changed"), "behind Need assistance now, and it never left this phone")
    }

    @Test
    fun theChatStartedAgainKeepsItsQueue() {
        val one = write("one")
        write("two")
        goes()
        val renewed = CompanionDirectBinding(alice.peer, bob.scope)
        m.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.EMPTY, 0uL, null))
        m.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 8uL, renewed))
        assertEquals("one", goes(renewed))
        arrives(one, generation = 8uL)
        assertEquals("two", goes(renewed))
    }

    @Test
    fun endingTheChatHereDropsItsQueue() {
        write("one")
        write("two")
        assertNotNull(m.end(alice))
        m.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.EMPTY, 0uL, null))
        m = app()
        assertTrue(V1DirectChatSnapshotCodec.decode(disk.bytes)!!.chats.none { it.messages.isNotEmpty() })
    }

    @Test
    fun aWaitingMessageIsNeverAmongThoseLeftOutOfALongChat() {
        val one = V1DirectMessage(1u, true, "waits", null, onPhone = true)
        val others = (2u..300u).map { V1DirectMessage(it, false, "got", null) }
        val kept = V1DirectQueue.newest(listOf(one) + others, 200)
        assertEquals(200, kept.size)
        assertEquals(one, kept.first())
    }

    @Test
    fun aFileWithoutQueuedMessagesStaysReadableByTheAppBefore() {
        val one = write("one")
        assertEquals(3, disk.bytes[0].toInt(), "with one only on this phone")
        goes()
        arrives(one)
        assertTrue(disk.bytes[0].toInt() < 3)
    }

    // ---- D-557: answers and "I'm OK" ----

    @Test
    fun anAnswerGoesBeforeTheOthersThatWaitAndBehindNeedAssistance() {
        val one = write("one")
        assertEquals("one", goes())
        write("two")
        val answer = write(V1Calls.ON_MY_WAY)
        // The one on its way keeps its turn: one at a time (D-428).
        assertEquals(one, m.queue(alice).current)
        assertNull(goes())
        val call = write(help)
        assertEquals(help, goes())
        arrives(call)
        pass(60_000L)
        assertEquals(one, m.queue(alice).current)
        arrives(one)
        assertEquals(V1Calls.ON_MY_WAY, goes())
        arrives(answer)
        assertEquals("two", goes())
    }

    @Test
    fun aFullQueueTakesAnAnswerOnce() {
        write("first")
        goes()
        repeat(V1DirectQueue.LIMIT) { write("text $it") }
        assertFalse(m.write(alice, "one more"))
        assertTrue(m.queue(alice).allows(V1Calls.OK))
        repeat(3) { assertTrue(m.write(alice, V1Calls.OK)) }
        assertEquals(1, m.messages(alice).count { it.text == V1Calls.OK })
    }

    /** An "I'm OK" written before the next call must not arrive after it. */
    @Test
    fun anImOkThatNeverLeftIsTakenBackByANewCallAndOneThatLeftMakesItANewCall() {
        val call = write(help)
        goes()
        write(V1Calls.OK)
        write(help)
        assertEquals(listOf(help), m.messages(alice).map { it.text }, "the first one is still on its way")
        arrives(call)
        write(V1Calls.OK)
        assertEquals(V1Calls.OK, goes())
        write(help)
        assertEquals(listOf(help, V1Calls.OK, help), m.messages(alice).map { it.text })
        assertEquals(help, goes())
    }
}
