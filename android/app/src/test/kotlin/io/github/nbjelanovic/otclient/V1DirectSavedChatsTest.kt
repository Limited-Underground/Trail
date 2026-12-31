package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import kotlinx.coroutines.flow.MutableStateFlow
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * I-236: chats outside a group are kept on the phone. After the app was stopped the history is back, and a sent
 * text the other phone had not collected goes again with its id (D-264).
 */
class V1DirectSavedChatsTest {
    private fun binding(seed: Int) =
        CompanionDirectBinding(ByteArray(32) { (seed + it).toByte() }, ByteArray(32) { (seed + 0x40 + it).toByte() })
    private val alice = binding(1)
    private val bob = binding(9)
    private var now = 1_000_000L

    /**
     * Keeps the encoded bytes, as the phone's file does, so every save and load goes through the codec. [bytes] null:
     * no file. Bytes that don't decode: unreadable for good. [failLoads]: the next loads fail this time (Keystore).
     */
    private class Disk : V1DirectChatStorage {
        var bytes: ByteArray? = V1DirectChatSnapshotCodec.encode(V1DirectChatSnapshot())
        var aside: ByteArray? = null
        var saves = 0
        var loads = 0
        var failing = false
        var failLoads = 0
        var asideFails = false
        override fun load(): V1DirectChatLoad {
            loads++
            if (failLoads > 0) { failLoads--; return V1DirectChatLoad.Failed }
            val kept = bytes ?: return V1DirectChatLoad.Found(V1DirectChatSnapshot())
            return V1DirectChatSnapshotCodec.decode(kept)?.let { V1DirectChatLoad.Found(it) } ?: V1DirectChatLoad.Unreadable
        }
        override fun save(snapshot: V1DirectChatSnapshot): Boolean {
            if (failing) return false
            bytes = V1DirectChatSnapshotCodec.encode(snapshot) ?: return false
            saves++
            return true
        }
        override fun keepAside(): Boolean {
            if (asideFails) return false
            aside = bytes
            bytes = null
            return true
        }
        /** As an app before D-428 left them: given up after 24 hours. */
        fun giveUp() {
            val kept = V1DirectChatSnapshotCodec.decode(checkNotNull(bytes))!!
            bytes = V1DirectChatSnapshotCodec.encode(kept.copy(chats = kept.chats.map { c -> c.copy(messages = c.messages.map {
                if (it.outgoing) it.copy(gaveUp = true, onPhone = false) else it }) }))
        }
        fun texts() = bytes?.let(V1DirectChatSnapshotCodec::decode)?.chats.orEmpty().flatMap { c -> c.messages.map { it.text } }
    }

    private fun app(disk: Disk, firstId: UInt = 7u) = V1DirectConversations({ now }, firstId).also { it.attach(disk) }
    private fun listed(m: V1DirectConversations, slot: Int, b: CompanionDirectBinding?, generation: ULong = 8uL) =
        m.onResult(CompanionDirectResult.Conversation(slot, if (b == null) CompanionDirectState.EMPTY else CompanionDirectState.READY,
            if (b == null) 0uL else generation, b))
    /** The device reports all its places: [chats] by place, the rest empty. */
    private fun read(m: V1DirectConversations, vararg chats: Pair<Int, CompanionDirectBinding>, generation: ULong = 8uL) {
        for (slot in 0 until CompanionDirectConfigurationCodec.CONVERSATIONS) {
            listed(m, slot, chats.firstOrNull { it.first == slot }?.second, generation)
        }
    }
    private fun received(serial: UInt, sender: UInt, text: String, slot: Int = 0) =
        CompanionDirectResult.Received(CompanionDirectText(slot, 8uL, serial, text), sender)
    private fun delivery(id: UInt, phase: CompanionDirectDelivery, generation: ULong = 8uL) =
        CompanionDirectResult.Delivery(0, generation, id, phase)
    private fun send(m: V1DirectConversations, b: CompanionDirectBinding, text: String) =
        assertTrue(m.write(b, text)).let { m.resendDue(b); m.messages(b).last().messageId }

    @Test
    fun historyIsBackAfterTheAppWasStopped() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        val id = send(first, alice, "hello")
        first.sendAnswered(alice, id, CompanionDirectStatus.OK)
        first.onResult(delivery(id, CompanionDirectDelivery.DELIVERED))
        first.onResult(delivery(id, CompanionDirectDelivery.COLLECTED))
        first.onResult(received(1u, 55u, "hi back"))
        now += 60_000

        val second = app(disk, firstId = 900u)
        assertTrue(second.conversations.isEmpty(), "chats show once the device lists them")
        read(second, 0 to alice)
        val history = second.messages(alice)
        assertEquals(listOf("hello", "hi back"), history.map { it.text })
        assertEquals(listOf(true, false), history.map { it.outgoing })
        assertEquals(CompanionDirectDelivery.COLLECTED, history[0].delivery)
        assertEquals("Delivered", V1DirectChatRules.deliveryText(history[0]))
        assertNull(second.resendDue(alice), "a collected text never goes again")
    }

    @Test
    fun readTextsStayReadAfterTheAppWasClosed() {
        // I-617 (2026-12-30 bench): the app was force-closed with the chat open, and its read texts were new again.
        val disk = Disk()
        val key = V1ConversationKey.Direct(V1DirectChatRules.tag(alice.peer)).key
        fun run(marks: MutableStateFlow<Map<String, Long>>) = V1DirectConversations({ now }, 7u).also { it.attach(disk, marks) }
        fun unread(m: V1DirectConversations, marks: MutableStateFlow<Map<String, Long>>) =
            m.messages(alice).count { !it.outgoing && it.atMillis > (marks.value[key] ?: 0L) }
        // As the screen marks them.
        val seen = V1DirectChatReadMarks.seen.also { it.value = emptyMap() }
        val first = run(seen)
        V1DirectChatReadMarks.changed = first::marksChanged
        read(first, 0 to alice)
        first.onResult(received(1u, 55u, "one"))
        now += 1_000
        first.onResult(received(2u, 56u, "two"))
        assertEquals(2, unread(first, seen))
        V1DirectChatReadMarks.mark(key, now)
        V1DirectChatReadMarks.changed = {}
        now += 1_000
        first.onResult(received(3u, 57u, "three"))

        val again = MutableStateFlow<Map<String, Long>>(emptyMap())
        val second = run(again)
        read(second, 0 to alice)
        assertEquals(listOf("one", "two", "three"), second.messages(alice).map { it.text })
        assertEquals(1, unread(second, again), "only the one that came later is new")
        // Nothing read since: nothing is written, and the mark stays.
        val saves = disk.saves
        second.marksChanged()
        assertEquals(saves, disk.saves)
        // A chat that ended leaves no mark for the next one with the same person.
        second.chatEnded(alice)
        assertFalse(V1DirectChatSnapshotCodec.decode(checkNotNull(disk.bytes))!!.chats.any { it.readAt != 0L })
    }

    @Test
    fun aTextNotCollectedYetGoesAgainWithItsIdAfterARestart() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        val id = send(first, alice, "are you there")
        first.sendAnswered(alice, id, CompanionDirectStatus.OK)
        first.onResult(delivery(id, CompanionDirectDelivery.DELIVERED))
        assertTrue(first.messages(alice).single().retrying)

        // The app is stopped for a while; the device restarted too (new keys).
        now += DIRECT_RESEND_FIRST_MILLIS
        val second = app(disk, firstId = 900u)
        assertNull(second.resendDue(alice), "nothing goes before the chat is Ready")
        read(second, 0 to alice, generation = 9uL)
        val again = second.resendDue(alice) as CompanionDirectCommand.Send
        assertEquals(id, again.text.messageId, "the same id, so the other phone shows it once")
        assertEquals("are you there", again.text.text)
        assertEquals(9uL, again.text.generation)
        second.sendAnswered(alice, id, CompanionDirectStatus.OK)
        second.onResult(delivery(id, CompanionDirectDelivery.COLLECTED, 9uL))
        assertFalse(second.messages(alice).single().retrying)

        // The receipt is kept too.
        val third = app(disk)
        read(third, 0 to alice, generation = 9uL)
        assertEquals(CompanionDirectDelivery.COLLECTED, third.messages(alice).single().delivery)
    }

    @Test
    fun aTextCollectedAfterItsDayStillTurnsToDeliveredAlsoAfterAnAppRestart() {
        // I-528: the app stopped asking after 24 hours, so a text collected later stayed "Sending…" for good.
        val disk = Disk()
        val earlier = app(disk)
        read(earlier, 0 to alice)
        val id = send(earlier, alice, "see you there")
        earlier.sendAnswered(alice, id, CompanionDirectStatus.OK)
        earlier.onResult(delivery(id, CompanionDirectDelivery.DELIVERED))
        assertNull(earlier.pollLateDelivery(alice), "still asked about the usual way")
        now += DIRECT_RESEND_WINDOW_MILLIS
        disk.giveUp()
        val first = app(disk)
        read(first, 0 to alice)
        assertNull(first.resendDue(alice), "it no longer goes again")
        assertNull(first.pollDelivery(alice))
        val ask = CompanionDirectCommand.PollDelivery(0, 8uL, id)
        assertEquals(ask, first.pollLateDelivery(alice))
        assertNull(first.pollLateDelivery(alice), "once, then every five minutes")
        now += DIRECT_LATE_ASK_MILLIS - 1
        assertNull(first.pollLateDelivery(alice))
        now += 1
        assertEquals(ask, first.pollLateDelivery(alice))
        // A device without a record of it (its receipt can still come) does not end the questions.
        first.deliveryUnknown(alice, id)
        assertEquals("Sending…", V1DirectChatRules.deliveryText(first.messages(alice).single()))
        // A new connection asks at once.
        first.linkChanged()
        assertEquals(ask, first.pollLateDelivery(alice))

        // Three days later the app starts again, and the device has new keys.
        now += 3 * DIRECT_RESEND_WINDOW_MILLIS
        val second = app(disk)
        assertNull(second.pollLateDelivery(alice), "not before the chat is Ready")
        read(second, 0 to alice, generation = 9uL)
        assertNull(second.resendDue(alice))
        assertEquals(CompanionDirectCommand.PollDelivery(0, 9uL, id), second.pollLateDelivery(alice))
        second.onResult(delivery(id, CompanionDirectDelivery.COLLECTED, 9uL))
        assertEquals("Delivered", V1DirectChatRules.deliveryText(second.messages(alice).single()))
        second.linkChanged()
        assertNull(second.pollLateDelivery(alice))
        assertEquals(CompanionDirectDelivery.COLLECTED, app(disk).messages(alice).single().delivery, "kept")
    }

    @Test
    fun aLateTextIsAskedAboutForSevenDaysAcrossAppRestarts() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        val id = send(first, alice, "one")
        first.sendAnswered(alice, id, CompanionDirectStatus.OK)
        first.onResult(delivery(id, CompanionDirectDelivery.DELIVERED))
        // Never reached the other device: never asked about late.
        val failed = send(first, alice, V1DirectChatRules.assistanceLabel)
        first.sendAnswered(alice, failed, CompanionDirectStatus.OK)
        first.onResult(delivery(failed, CompanionDirectDelivery.FAILED))
        disk.giveUp()
        now += DIRECT_LATE_WINDOW_MILLIS - 2
        val second = app(disk)
        read(second, 0 to alice)
        assertNull(second.resendDue(alice), "an earlier app gave both up")
        assertEquals(CompanionDirectCommand.PollDelivery(0, 8uL, id), second.pollLateDelivery(alice))
        assertNull(second.pollLateDelivery(alice))
        now += 1
        val third = app(disk)
        read(third, 0 to alice)
        assertNull(third.resendDue(alice))
        assertEquals(CompanionDirectCommand.PollDelivery(0, 8uL, id), third.pollLateDelivery(alice), "a restart does not start the days again")
        now += 1
        val fourth = app(disk)
        read(fourth, 0 to alice)
        assertNull(fourth.resendDue(alice))
        assertNull(fourth.pollLateDelivery(alice), "the seven days are over")
        assertEquals("Sending…", V1DirectChatRules.deliveryText(fourth.messages(alice).first()))
    }

    @Test
    fun aTextTheDeviceNeverAnsweredForGoesAgain() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        val unanswered = send(first, alice, "one")  // stopped before the device answered the send

        val second = app(disk, firstId = 900u)
        read(second, 0 to alice)
        val again = second.resendDue(alice) as CompanionDirectCommand.Send
        assertEquals(unanswered, again.text.messageId)
        second.sendAnswered(alice, unanswered, CompanionDirectStatus.OK)
        assertEquals(CompanionDirectDelivery.QUEUED, second.messages(alice).single().delivery)
        assertEquals(1, second.messages(alice).single().attempts)
    }

    @Test
    fun aTextTheDeviceHadTakenIsAskedAboutAndFreesTheOrderAfterAMinute() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        val id = send(first, alice, "one")
        first.sendAnswered(alice, id, CompanionDirectStatus.OK)

        val second = app(disk)
        read(second, 0 to alice)
        assertEquals(CompanionDirectCommand.PollDelivery(0, 8uL, id), second.pollDelivery(alice))
        now += DIRECT_NO_ANSWER_MILLIS
        assertTrue(second.noteUnanswered(alice), "left without an answer it counts toward the pause (I-320)")
    }

    @Test
    fun newTextsNeverReuseAKeptId() {
        val disk = Disk()
        val first = app(disk, firstId = 7u)
        read(first, 0 to alice)
        assertEquals(7u, send(first, alice, "one"))
        assertEquals(8u, send(first, alice, "two"))

        val second = app(disk, firstId = 7u)
        read(second, 0 to alice)
        assertEquals(9u, send(second, alice, "three"))
        assertEquals(listOf(7u, 8u, 9u), second.messages(alice).map { it.messageId })
    }

    @Test
    fun aReceivedTextIsShownOnceAndItsReceiptStillGoes() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        first.onResult(received(1u, 55u, "ping"))
        assertEquals(CompanionDirectCommand.Collected(0, 8uL, 55u), first.pollCollected(alice))

        val second = app(disk)
        read(second, 0 to alice)
        assertEquals(CompanionDirectCommand.PollReceived(0, 8uL, 1u), second.pollReceived(alice), "the place in the device's texts is kept")
        assertEquals(CompanionDirectCommand.Collected(0, 8uL, 55u), second.pollCollected(alice), "the receipt the device had not taken")
        // The other phone sends it again (it has no receipt yet): still shown once.
        second.onResult(received(2u, 55u, "ping"))
        assertEquals(listOf("ping"), second.messages(alice).map { it.text })
    }

    @Test
    fun aChatEndedOnThisPhoneIsForgottenAlsoAcrossARestart() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice, 1 to bob)
        send(first, alice, "bye")
        send(first, bob, "stay")
        assertNotNull(first.end(alice))

        // Stopped before the device dropped the chat; the device has dropped it meanwhile.
        val second = app(disk)
        read(second, 1 to bob)
        assertTrue(second.messages(alice).isEmpty())
        assertEquals(listOf("stay"), second.messages(bob).map { it.text })
        // And it does not come back with a new chat with the same device.
        val aliceAgain = CompanionDirectBinding(alice.peer, ByteArray(32) { 0x77 })
        listed(second, 0, aliceAgain)
        assertTrue(second.messages(aliceAgain).isEmpty())
        val third = app(disk)
        read(third, 0 to aliceAgain, 1 to bob)
        assertTrue(third.messages(aliceAgain).isEmpty())
    }

    @Test
    fun aChatStartedAgainWhileTheAppWasStoppedKeepsItsMessages() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        val id = send(first, alice, "before")
        first.sendAnswered(alice, id, CompanionDirectStatus.OK)
        first.onResult(delivery(id, CompanionDirectDelivery.DELIVERED))

        // The same device's chat under new keys (D-295), in another place.
        val aliceAgain = CompanionDirectBinding(alice.peer, ByteArray(32) { 0x77 })
        val second = app(disk)
        read(second, 3 to aliceAgain, generation = 2uL)
        assertEquals(listOf("before"), second.messages(aliceAgain).map { it.text })
        assertTrue(second.messages(alice).isEmpty())
    }

    @Test
    fun theOldChatsMessagesMoveAtOnceToTheSameDevicesNewChat() {
        // I-395 (2026-12-16 bench): right after Accept the new chat said "No messages yet" for a while. The device
        // lists the same device's new chat in another place before it drops the old one; the messages moved only at
        // the new chat's next read.
        val m = app(Disk())
        read(m, 0 to alice)
        send(m, alice, "before")
        val aliceAgain = CompanionDirectBinding(alice.peer, ByteArray(32) { 0x77 })
        listed(m, 3, aliceAgain, generation = 9uL)
        assertEquals(listOf("before"), m.messages(alice).map { it.text }, "both listed: the old chat keeps them")
        listed(m, 0, null)  // the device drops the old chat
        assertEquals(listOf("before"), m.messages(aliceAgain).map { it.text }, "moved without another read")
        assertTrue(m.messages(alice).isEmpty())
        // Another device's chat is never given them.
        val n = app(Disk())
        read(n, 0 to alice, 3 to bob)
        send(n, alice, "mine")
        listed(n, 0, null)
        assertTrue(n.messages(bob).isEmpty())
    }

    @Test
    fun aChatTheDeviceNoLongerListsWaitsTenMinutesThenGoes() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        send(first, alice, "kept")

        val second = app(disk)
        // Not judged before every place has been reported.
        for (slot in 0 until CompanionDirectConfigurationCodec.CONVERSATIONS - 1) listed(second, slot, null)
        assertEquals(listOf("kept"), second.messages(alice).map { it.text })
        listed(second, CompanionDirectConfigurationCodec.CONVERSATIONS - 1, null)
        assertEquals(listOf("kept"), second.messages(alice).map { it.text }, "waits for the same device's new chat (D-295)")
        now += DIRECT_CARRY_MILLIS + 1
        listed(second, 0, null)
        assertTrue(second.messages(alice).isEmpty())
        assertTrue(V1DirectChatSnapshotCodec.decode(disk.bytes!!)!!.chats.isEmpty(), "and leaves the phone's file")
    }

    @Test
    fun onlyChangesAreWrittenAndAFailedWriteIsTriedAgain() {
        val disk = Disk()
        val m = app(disk)
        read(m, 0 to alice)
        assertEquals(0, disk.saves, "nothing to keep yet")
        val id = send(m, alice, "one")
        assertEquals(2, disk.saves, "written, then gone to the device")
        repeat(5) { m.pollReceived(alice); m.pollDelivery(alice); listed(m, 0, alice) }
        assertEquals(2, disk.saves, "polls and unchanged reads write nothing")

        disk.failing = true
        m.sendAnswered(alice, id, CompanionDirectStatus.OK)
        disk.failing = false
        listed(m, 0, alice)
        assertEquals(3, disk.saves)
        assertEquals(CompanionDirectDelivery.QUEUED, V1DirectChatSnapshotCodec.decode(disk.bytes!!)!!.chats.single().messages.single().delivery)
    }

    @Test
    fun noFileStartsEmptyAndSavesTheFirstText() {
        val disk = Disk().apply { bytes = null }
        val m = app(disk)
        read(m, 0 to alice)
        send(m, alice, "first")
        assertEquals(listOf("first"), disk.texts())
        assertNull(disk.aside, "nothing to keep aside")
    }

    @Test
    fun anUnreadableFileIsKeptAsideBeforeTheFirstNewSave() {
        // #467 review: a file that can never be read (bad version or size, failed authentication, key gone).
        val garbage = byteArrayOf(9, 9, 9, 9, 9, 9, 9)
        val disk = Disk().apply { bytes = garbage }
        val m = app(disk)
        assertTrue(disk.aside.contentEquals(garbage), "moved aside before anything is written")
        read(m, 0 to alice)
        send(m, alice, "fresh")
        assertEquals(listOf("fresh"), disk.texts())
        assertTrue(disk.aside.contentEquals(garbage), "the copy aside is kept")
    }

    @Test
    fun anUnreadableFileThatCannotBeSetAsideIsNeverWrittenOver() {
        val garbage = byteArrayOf(9, 9, 9, 9, 9, 9, 9)
        val disk = Disk().apply { bytes = garbage; asideFails = true }
        val m = app(disk)
        read(m, 0 to alice)
        send(m, alice, "fresh")
        assertTrue(disk.bytes.contentEquals(garbage))
        assertEquals(0, disk.saves)
        // Once it can be set aside, the next change writes.
        disk.asideFails = false
        send(m, alice, "second")
        assertTrue(disk.aside.contentEquals(garbage))
        assertEquals(listOf("fresh", "second"), disk.texts())
    }

    @Test
    fun aTransientLoadFailureThenASendDoesNotWipeTheFile() {
        // #467 review: one Keystore hiccup at service start must not let an empty snapshot replace the history.
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        val id = send(first, alice, "kept")
        first.sendAnswered(alice, id, CompanionDirectStatus.OK)
        first.onResult(delivery(id, CompanionDirectDelivery.DELIVERED))
        val history = disk.bytes!!.copyOf()

        disk.failLoads = 1_000  // the read at start and every retry fail for now
        val second = app(disk, firstId = 900u)
        assertTrue(disk.bytes.contentEquals(history), "nothing written at start")
        read(second, 0 to alice)
        send(second, alice, "new")
        assertTrue(disk.bytes.contentEquals(history), "a send while the read keeps failing writes nothing")
        assertNull(disk.aside, "a passing failure never moves the file aside")
        assertTrue(disk.loads > 2, "each change tries the read again")
        // The Keystore answers again. The next change reads it at last: the kept chat and the new text are both
        // there, on the phone and in memory.
        disk.failLoads = 0
        second.onResult(received(1u, 55u, "reply"))
        assertEquals(listOf("kept", "new", "reply"), second.messages(alice).map { it.text })
        assertEquals(listOf("kept", "new", "reply"), disk.texts())
        assertEquals(CompanionDirectDelivery.DELIVERED, second.messages(alice).first().delivery)
    }

    @Test
    fun chatsInMemoryAndInTheFileAreBothKept() {
        val disk = Disk()
        val first = app(disk)
        read(first, 0 to alice)
        send(first, alice, "old")

        val running = V1DirectConversations({ now }, 500u)
        read(running, 0 to alice)
        send(running, alice, "new")
        running.attach(disk)
        assertEquals(listOf("old", "new"), running.messages(alice).map { it.text })
        assertEquals(listOf("old", "new"), disk.texts())
        running.attach(Disk())  // only the first storage counts
        send(running, alice, "more")
        assertEquals(3, disk.texts().size)
        assertEquals(3, running.messages(alice).map { it.messageId }.toSet().size, "no two texts share an id")
    }
}
