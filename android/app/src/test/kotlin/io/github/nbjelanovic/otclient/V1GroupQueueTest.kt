package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue
import kotlinx.coroutines.flow.MutableStateFlow

/** D-481 (I-564, I-529): a group's texts wait on this phone, go in order, and none goes twice by itself. */
class V1GroupQueueTest {
    private class Disk : V1GroupChatStorage {
        var bytes: ByteArray? = null
        var full = false
        override fun load(): V1GroupChatLoad = bytes?.let { b ->
            V1GroupChatSnapshotCodec.decode(b)?.let { V1GroupChatLoad.Found(it) } ?: V1GroupChatLoad.Unreadable
        } ?: V1GroupChatLoad.Found(V1GroupChatSnapshot())
        override fun save(snapshot: V1GroupChatSnapshot): Boolean {
            if (full) return false
            bytes = V1GroupChatSnapshotCodec.encode(snapshot)
            return bytes != null
        }
        override fun keepAside() = true
    }

    private val disk = Disk()
    private var now = 1_000_000L
    private var store = V1GroupChatStore { now }.also { it.attach(disk, MutableStateFlow(emptyMap())) }
    private val sent = mutableListOf<String>()
    private var groups = listOf(5uL, 6uL)
    private var writes = true
    private var exchange = 0u
    private var operation = 0
    private var number = 0u
    private var session = connect()
    private val help = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)

    private fun connect() = BleGroupMessageSession(store, { true }, { ++exchange }, { _, payload ->
        operation = payload[5].toInt()
        if (writes && operation == 10) sent += payload.copyOfRange(17, payload.size).decodeToString()
        writes
    }, {}, activeGroups = { groups })

    private fun appRestart() {
        store = V1GroupChatStore { now }.also { it.attach(disk, MutableStateFlow(emptyMap())) }
        session = connect()
    }

    private fun answer(status: Int) {
        val payload = byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 10, status.toByte(), 0)
        assertTrue(session.receive(exchange, CompanionGroupConfigurationCodec.decodeResult(payload)))
    }

    private fun taken(group: ULong = 5uL, total: Int = 3) {
        number++
        val payload = ByteBuffer.allocate(22).order(ByteOrder.LITTLE_ENDIAN)
            .put(byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 10, 0, 0)).putLong(group.toLong()).putInt(number.toInt())
            .put(total.toByte()).put(0).array()
        assertTrue(session.receive(exchange, CompanionGroupConfigurationCodec.decodeResult(payload)))
    }

    private fun got(delivered: Int, failed: Int = 0, of: UInt = number, group: ULong = 5uL) =
        store.delivery(CompanionGroupDelivery(group, of, 3, 0, delivered, failed), group, of)

    private fun line(text: String) = V1GroupChatRules.deliveryText(store.messages.last { it.text == text })
    private fun hold(text: String) = store.messages.last { it.text == text }.hold
    private fun id(text: String) = store.messages.last { it.text == text }.id
    private fun waits() = session.state().queue(5uL).waits

    /** One turn of the app's questions: "no new text" to a read, and [send] to a text that goes. */
    private fun turn(send: () -> Unit) {
        if (!session.poll()) return
        if (operation == 10) return send()
        assertEquals(11, operation)
        assertTrue(session.receive(exchange, CompanionGroupConfigurationCodec.decodeResult(
            byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 11, 5, 0))))
    }

    @Test fun oneMemberIsEnoughForTheNextTextAndTheButtonSaysQueueOnlyUntilThen() {
        assertFalse(waits())
        assertTrue(session.sendText(5uL, "One"))
        taken()
        assertTrue(waits())
        assertTrue(session.sendText(5uL, "Two"))
        assertTrue(session.sendText(5uL, "Three"))
        assertEquals(listOf("Sending…", "Queued", "Queued"), listOf("One", "Two", "Three").map(::line))
        // Another group is not held up.
        assertTrue(session.sendText(6uL, "Other"))
        assertEquals(listOf("One", "Other"), sent)
        taken(6uL)
        got(delivered = 1, of = 1u)
        assertEquals("Sent to 1 of 3. Will retry.", line("One"))
        assertTrue(session.sendWaiting())
        assertEquals("Two", sent.last())
        taken()
        assertFalse(session.waiting, "nobody has Two yet")
        got(delivered = 0, failed = 3)
        assertEquals("Failed sending.", line("Two"))
        assertTrue(session.sendWaiting(), "the device gave up, so the next one goes")
        taken()
        got(delivered = 1)
        assertFalse(waits())
        assertEquals(listOf("One", "Other", "Two", "Three"), sent)
    }

    @Test fun needAssistanceGoesPastEverythingAlsoAFullQueueAndUndecidedTexts() {
        session.sendText(5uL, "One"); taken()
        repeat(V1GroupQueue.LIMIT) { assertTrue(session.sendText(5uL, "Next $it")) }
        assertFalse(session.sendText(5uL, "Too many"))
        assertTrue(session.sendText(5uL, help))
        assertEquals(listOf("One", help), sent)
        taken()
        got(delivered = 0)
        assertFalse(session.waiting, "nobody has it yet")
        assertTrue(V1GroupChatState(messages = store.messages).queue(5uL).let { it.full && it.allows(help) && !it.allows("x") })
    }

    private fun calls() = store.messages.count { it.text == help }

    @Test fun eightQuickPressesOfNeedAssistanceGiveOneText() {
        repeat(8) { assertTrue(session.sendText(5uL, help)) }
        assertEquals(V1GroupHold.SENDING, hold(help))
        taken()
        repeat(8) { assertTrue(session.sendText(5uL, help), "on the device, and nobody has it") }
        assertEquals(1, calls())
        assertEquals(listOf(help), sent)
        // Another group has its own, and a regular text is never taken for a repeat.
        assertTrue(session.sendText(6uL, help))
        assertEquals(2, calls())
        repeat(2) { session.sendText(5uL, "Same") }
        assertEquals(2, store.messages.count { it.text == "Same" })
    }

    @Test fun needAssistanceStillOnThePhoneIsTriedAtOnceInsteadOfAddedAgain() {
        session.sendText(5uL, "One", laneFree = false)
        repeat(3) { assertTrue(session.sendText(5uL, help, laneFree = false)) }
        assertEquals(1, calls(), "queued")
        assertTrue(session.sendWaiting())
        repeat(8) {
            answer(3)
            assertFalse(session.waiting)
            assertTrue(session.sendText(5uL, help))
        }
        assertEquals(1, calls(), "not taken yet")
        assertEquals(List(9) { help }, sent)
        // The presses do not make the next try by itself wait longer.
        answer(3)
        now += 15_000
        assertTrue(session.sendWaiting())
        answer(3)
        repeat(5) { now += 60_000; if (session.sendWaiting()) answer(3) }
        assertEquals(V1GroupHold.REFUSED, hold(help))
        assertTrue(session.sendText(5uL, help))
        assertEquals(1, calls(), "not taken for a while")
        assertEquals(help, sent.last())
    }

    @Test fun aRegularTextDoesNotTakeThePlaceNeedAssistanceWaitsFor() {
        session.sendText(5uL, help); answer(3)
        assertTrue(waits())
        assertTrue(session.sendText(5uL, "One"))
        assertEquals(listOf(help), sent)
        now += 15_000
        assertTrue(session.sendWaiting())
        taken(); got(delivered = 1)
        assertTrue(session.sendWaiting())
        assertEquals(listOf(help, help, "One"), sent)
    }

    @Test fun needAssistanceIsAddedAgainOnceTheEarlierOneIsWithSomeoneOrOver() {
        val over = mapOf<String, () -> Unit>(
            "one member has it" to { taken(); got(delivered = 1) },
            "all have it" to { taken(); got(delivered = 3) },
            "the device gave up" to { taken(); got(delivered = 0, failed = 3) },
            "no clear answer" to { answer(4) },
            "refused for good" to { answer(2) },
        )
        for ((name, end) in over) {
            store = V1GroupChatStore { now }
            session = connect()
            session.sendText(5uL, help)
            end()
            val before = sent.size
            assertTrue(session.sendText(5uL, help), name)
            assertEquals(2, calls(), name)
            assertEquals(listOf(help), sent.drop(before), name)
        }
    }

    /** While a newer Need assistance is on its way, sending the older one again would be a second call. */
    @Test fun anOlderNeedAssistanceIsNotSentAgainWhileANewerOneIsOnItsWay() {
        fun again(id: Long) = store.messages.filter { it.groupId == 5uL }.let { all -> V1GroupQueue.mayGoAgain(all.first { it.id == id }, all) }
        val ends = mapOf<String, () -> Unit>("a member has it" to { taken(); got(delivered = 1) },
            "the device gave up" to { taken(); got(delivered = 0, failed = 3) },
            "no clear answer" to { answer(4) }, "refused for good" to { answer(2) })
        for (older in listOf(4, 2)) for ((name, end) in ends) {
            val case = "$older, $name"
            store = V1GroupChatStore { now }
            session = connect()
            session.sendText(5uL, "Lunch"); answer(4)
            val other = id("Lunch")
            session.sendText(6uL, help); answer(4)
            val elsewhere = id(help)
            session.sendText(5uL, help); answer(older)
            val old = id(help)
            assertTrue(again(old), case)
            session.sendText(5uL, help)
            assertFalse(again(old), "$case: being sent")
            assertFalse(store.act(V1GroupQueueAction.SendAgain(5uL, old)), case)
            assertTrue(again(other), "$case: other texts")
            answer(3)
            assertFalse(again(old), "$case: waits for a place")
            now += 15_000
            assertTrue(session.sendWaiting(), case)
            end()
            assertTrue(again(old), "$case: the newer one is over")
            assertTrue(store.act(V1GroupQueueAction.SendAgain(6uL, elsewhere)), "$case: another group")
            assertTrue(store.act(V1GroupQueueAction.SendAgain(5uL, old)), case)
        }
    }

    @Test fun anOlderNeedAssistanceCanBeDeletedWhileNobodyHasTheNewerOne() {
        session.sendText(5uL, help); answer(2)
        val old = id(help)
        session.sendText(5uL, help); taken()
        assertFalse(store.act(V1GroupQueueAction.SendAgain(5uL, old)), "nobody has it")
        assertTrue(store.act(V1GroupQueueAction.Delete(5uL, old)))
        assertEquals(1, calls())
    }

    @Test fun anEditIsNeverASecondCallForHelp() {
        // I-603: Try again already refused it; Edit and Save queued the older one again.
        session.sendText(5uL, help); answer(2)
        val old = id(help)
        assertEquals(V1GroupHold.STOPPED, hold(help))
        session.sendText(5uL, help); taken()
        assertFalse(store.act(V1GroupQueueAction.Edit(5uL, old, help)))
        assertEquals(V1GroupHold.STOPPED, store.messages.first { it.id == old }.hold)
        assertEquals(help, store.messages.first { it.id == old }.text)
        // With other words it is an ordinary text.
        assertTrue(store.act(V1GroupQueueAction.Edit(5uL, old, "At the ford")))
        assertEquals(V1GroupHold.QUEUED, store.messages.first { it.id == old }.hold)
    }

    @Test fun theOnlyCallForHelpMayBeSavedAsItWas() {
        session.sendText(5uL, help); answer(2)
        assertTrue(store.act(V1GroupQueueAction.Edit(5uL, id(help), help)))
        assertEquals(V1GroupHold.QUEUED, hold(help))
    }

    @Test fun aStoppedNeedAssistanceDoesNotMakeTheButtonSayQueue() {
        session.sendText(5uL, help); answer(2)
        assertEquals(V1GroupHold.STOPPED, hold(help))
        assertFalse(waits())
        assertTrue(session.sendText(5uL, "One"))
        assertEquals(listOf(help, "One"), sent)
    }

    @Test fun aTextNotTakenGoesAgainByItselfLaterEachTimeAndStopsAfterADay() {
        session.sendText(5uL, "One")
        session.sendText(5uL, "Two")
        answer(3)
        assertEquals("Queued", line("One"))
        val at = mutableListOf<Long>()
        val start = now
        while (hold("One") != V1GroupHold.STOPPED) {
            now += 5_000
            if (session.sendWaiting()) { at += (now - start) / 1_000; answer(3) }
            if (now - start == 45_000L) assertEquals("Queued. Your device can't take it yet. Will retry.", line("One"))
        }
        assertEquals(listOf<Long>(15, 45, 105, 225, 525, 1125, 1725), at.take(7))
        assertTrue(now - start in 24 * 3_600_000L..(24 * 3_600_000L + 600_000L), "${now - start}")
        assertEquals("Not sent. Your device didn't take it.", line("One"))
        assertTrue(sent.all { it == "One" }, "the later text keeps its place")
        now += 3_600_000
        assertFalse(session.waiting)
        // Try again starts anew; the text then goes once, and the next one after it.
        assertTrue(store.act(V1GroupQueueAction.SendAgain(5uL, id("One"))))
        assertTrue(session.sendWaiting())
        taken(); got(delivered = 3)
        assertTrue(session.sendWaiting())
        assertEquals("Two", sent.last())
    }

    @Test fun needAssistanceGoesFirstInEveryState() {
        // Each: a text in that state with another one queued behind it. Then Need assistance is sent.
        val states = mapOf<String, () -> Unit>(
            "nobody has it" to { taken() },
            "not taken yet" to { answer(3) },
            "not taken for a day" to { answer(3); repeat(300) { now += 600_000; if (session.sendWaiting()) answer(3) } },
            "refused" to { answer(2) },
            "two unconfirmed" to { answer(4); session.sendWaiting(); answer(4) },
        )
        for ((name, reach) in states) {
            store.messages.map { it.id }.forEach { store.act(V1GroupQueueAction.Delete(5uL, it)) }
            store = V1GroupChatStore { now }
            session = connect()
            listOf("One", "Two", "Three").forEach { assertTrue(session.sendText(5uL, it, laneFree = false), name) }
            assertTrue(session.sendWaiting(), name)
            reach()
            assertFalse(session.waiting, name)
            val queue = session.state().queue(5uL)
            assertTrue(queue.waits && queue.allows(help), name)
            assertEquals(name == "not taken for a day" || name == "refused", queue.stopped, name)
            val before = sent.size
            assertTrue(session.sendText(5uL, help), name)
            assertEquals(listOf(help), sent.drop(before), name)
            // One the device does not take is offered again by itself, still past the others.
            answer(3)
            now += 15_000
            assertTrue(session.sendWaiting(), name)
            assertEquals(help, sent.last(), name)
        }
    }

    @Test fun aNewConnectionTriesAtOnceAndTheTimeWithoutOneDoesNotCount() {
        session.sendText(5uL, "One")
        answer(3)
        assertFalse(session.waiting)
        session.close()
        now += 48 * 3_600_000L
        session = connect()
        assertTrue(session.waiting)
        assertTrue(session.sendWaiting())
        answer(5)  // the group's member list is still missing: not taken either
        assertEquals(V1GroupHold.QUEUED, hold("One"))
        // An app restart keeps the time already waited.
        now += 30_000; session.sendWaiting(); answer(3)
        now += 60_000; session.sendWaiting(); answer(3)
        val waited = store.messages.single().retry?.waitedMs
        assertEquals(90_000L, waited)
        appRestart()
        assertEquals(waited, store.messages.single().retry?.waitedMs)
        assertEquals(V1GroupHold.REFUSED, hold("One"))
        assertTrue(session.waiting)
    }

    @Test fun aTextWithoutAClearAnswerIsNeverSentAgainByItself() {
        listOf<() -> Unit>({ answer(4) }, { session.lost(exchange) }, { session.close() }, { appRestart() }).forEachIndexed { i, end ->
            val text = "Text $i"
            session = connect()
            assertTrue(session.sendText(5uL, text))
            end()
            assertEquals(V1GroupHold.UNCONFIRMED, hold(text), text)
            assertEquals("Your device didn't confirm this message.", line(text))
            appRestart()
            now += 48 * 3_600_000L
            assertFalse(session.waiting)
            assertEquals(1, sent.count { it == text })
            // The device may have it, so it is neither edited nor deleted on this phone alone.
            assertFalse(store.act(V1GroupQueueAction.Delete(5uL, id(text))))
            assertFalse(store.act(V1GroupQueueAction.Edit(5uL, id(text), "Other")))
        }
    }

    @Test fun oneUnconfirmedTextHoldsNothingBackAndSendAgainDoesNotWait() {
        session.sendText(5uL, "One"); answer(4)
        assertFalse(waits(), "the next one is sent, not queued")
        session.sendText(5uL, "Two")
        session.sendText(5uL, "Three")
        answer(4)
        assertFalse(session.waiting)
        assertTrue(waits())
        assertTrue(session.sendText(5uL, help))
        assertEquals(help, sent.last())
        answer(4)
        assertFalse(session.waiting)
        // Send again: it keeps its place, before Three, and goes at once.
        assertTrue(store.act(V1GroupQueueAction.SendAgain(5uL, id("Two"))))
        assertTrue(session.sendWaiting())
        assertEquals("Two", sent.last())
        // The device took it, so the rest goes without a wait.
        taken(); got(delivered = 1)
        assertTrue(session.sendWaiting())
        assertEquals("Three", sent.last())
    }

    /** I-601: when each text goes, in seconds, while the device confirms none. Every turn is 5 seconds. */
    private fun sendTimes(end: () -> Unit): List<Long> {
        val texts = (1..6).map { "Text $it" }
        texts.forEach { assertTrue(session.sendText(5uL, it, laneFree = false)) }
        val start = now
        val at = mutableListOf<Long>()
        repeat(100) {
            turn { at += (now - start) / 1_000; end() }
            now += 5_000
        }
        assertEquals(texts, sent, "each goes once")
        assertTrue(texts.all { hold(it) == V1GroupHold.UNCONFIRMED })
        assertFalse(session.waiting)
        return at
    }

    @Test fun aDeviceThatAnswersQuestionsButConfirmsNoTextGetsOnePerWait() {
        assertEquals(listOf<Long>(0, 5, 20, 50, 110, 230), sendTimes { answer(4) })
    }

    @Test fun aConnectionThatDropsAtEachSendCostsOneTextPerWait() {
        assertEquals(listOf<Long>(0, 5, 20, 50, 110, 230), sendTimes { session.close(); session = connect() })
    }

    @Test fun thePauseNeedsAnAnswerAndEndsWithATextTheDeviceTakes() {
        listOf("One", "Two", "Three", "Four").forEach { session.sendText(5uL, it, laneFree = false) }
        repeat(2) { session.sendWaiting(); answer(4) }
        now += 3_600_000
        assertFalse(session.waiting, "the device has not answered anything")
        turn { throw AssertionError("nothing may go") }
        assertTrue(session.waiting)
        assertTrue(session.sendWaiting())
        taken(); got(delivered = 1)
        assertTrue(session.sendWaiting(), "confirmed, so the next one does not wait")
        assertEquals(listOf("One", "Two", "Three", "Four"), sent)
    }

    /** I-601: the device may have its first copy, so it is never edited, deleted or called "not sent". */
    @Test fun aTextSentAgainCannotBeChangedAndIsUnconfirmedAgainWhenRefused() {
        fun fixed() {
            assertTrue(store.messages.none(V1GroupQueue::mayChange))
            assertFalse(store.act(V1GroupQueueAction.Edit(5uL, id("One"), "First")))
            assertFalse(store.act(V1GroupQueueAction.Delete(5uL, id("One"))))
        }
        session.sendText(5uL, "One"); answer(4)
        assertEquals(3, checkNotNull(disk.bytes)[0].toInt())
        assertTrue(store.act(V1GroupQueueAction.SendAgain(5uL, id("One"))))
        assertEquals(V1GroupHold.QUEUED, hold("One"))
        fixed()
        assertEquals(4, checkNotNull(disk.bytes)[0].toInt())
        appRestart()
        assertEquals(V1GroupHold.QUEUED, hold("One"))
        fixed()
        // Not taken for a day.
        repeat(300) { now += 600_000; if (session.sendWaiting()) answer(3) }
        assertEquals("Your device didn't confirm this message.", line("One"))
        fixed()
        assertTrue(store.act(V1GroupQueueAction.SendAgain(5uL, id("One"))))
        session.sendWaiting(); answer(2)
        assertEquals(V1GroupHold.UNCONFIRMED, hold("One"))
        // Once the device takes it, the file is as before.
        assertTrue(store.act(V1GroupQueueAction.SendAgain(5uL, id("One"))))
        session.sendWaiting(); taken()
        assertNull(hold("One"))
        assertEquals(1, checkNotNull(disk.bytes)[0].toInt())
    }

    @Test fun anUnconfirmedTextLeavesTheHistoryLikeOtherOldOnes() {
        session.sendText(5uL, "One"); answer(4)
        store.restarted(7u)
        repeat(V1GroupChatRules.HISTORY_LIMIT) {
            store.received(7u, (it + 1).toUInt(), 5uL, "0102030405060708", (it + 1).toUInt(), "in $it", 0, false)
        }
        assertEquals(V1GroupChatRules.HISTORY_LIMIT, store.messages.size)
        assertTrue(store.messages.none { it.text == "One" })
    }

    @Test fun aQueuedTextIsEditedAndDeletedButNotOnceItsTurnCame() {
        session.sendText(5uL, "One"); taken()
        session.sendText(5uL, "Two")
        session.sendText(5uL, "Three")
        assertTrue(store.act(V1GroupQueueAction.Edit(5uL, id("Two"), "Second")))
        assertFalse(store.act(V1GroupQueueAction.Edit(5uL, id("Second"), " ")))
        assertTrue(store.act(V1GroupQueueAction.Delete(5uL, id("Three"))))
        got(delivered = 1)
        assertTrue(session.sendWaiting())
        assertEquals("Second", sent.last())
        assertFalse(store.act(V1GroupQueueAction.Edit(5uL, id("Second"), "Late")))
        assertFalse(store.act(V1GroupQueueAction.Delete(5uL, id("Second"))))
        assertFalse(store.act(V1GroupQueueAction.Delete(5uL, id("One"))), "the device has it")
        taken()
        assertNull(hold("Second"))
    }

    /** I-601: a text the device surely refused can be changed, and saving it queues it again in its place. */
    @Test fun aTextThatWasNotSentIsEditedAndGoesAgainBeforeTheLaterOnes() {
        session.sendText(5uL, "One"); answer(2)
        session.sendText(5uL, "Two")
        assertFalse(session.waiting)
        assertFalse(store.act(V1GroupQueueAction.Edit(5uL, id("One"), " ")))
        assertEquals(V1GroupHold.STOPPED, hold("One"))
        assertTrue(store.act(V1GroupQueueAction.Edit(5uL, id("One"), "First")))
        assertEquals(V1GroupHold.QUEUED, hold("First"))
        assertTrue(session.sendWaiting())
        assertEquals("First", sent.last())
        answer(4)
        assertFalse(store.act(V1GroupQueueAction.Edit(5uL, id("First"), "Late")), "the device may have it")
        // Nothing is queued again for a group this device is not in.
        store.groupsListed(emptyList())
        assertEquals(V1GroupHold.STOPPED, hold("Two"))
        assertFalse(store.act(V1GroupQueueAction.Edit(5uL, id("Two"), "Second")))
    }

    @Test fun theQueueOutlivesAnAppRestartAndGoesOnlyToAGroupTheDeviceIsIn() {
        session.sendText(5uL, "One"); taken()
        session.sendText(5uL, "Two")
        appRestart()
        assertEquals(listOf("One", "Two"), store.messages.map { it.text })
        groups = emptyList()
        got(delivered = 1)
        assertFalse(session.waiting, "the groups are not read yet")
        groups = listOf(5uL)
        assertTrue(session.waiting)
        store.groupsListed(emptyList())
        assertEquals(V1GroupHold.STOPPED, hold("Two"))
        assertFalse(session.waiting)
        assertFalse(store.act(V1GroupQueueAction.SendAgain(5uL, id("Two"))))
    }

    @Test fun aRefusedTextStopsAtOnceAndAnUnavailableDeviceIsAskedLater() {
        session.sendText(5uL, "One"); answer(2)
        assertEquals(V1GroupHold.STOPPED, hold("One"))
        store.act(V1GroupQueueAction.Delete(5uL, id("One")))
        session.sendText(5uL, "Two"); answer(1)
        assertEquals(V1GroupHold.QUEUED, hold("Two"))
        assertFalse(session.waiting)
        now += GROUP_UNAVAILABLE_RETRY_MS
        assertTrue(session.sendWaiting())
        assertEquals(listOf("One", "Two", "Two"), sent)
    }

    @Test fun aWriteThatFailsKeepsTheTextAndLetsOtherQuestionsGo() {
        writes = false
        assertTrue(session.sendText(5uL, "One"))
        assertEquals(V1GroupHold.QUEUED, hold("One"))
        assertFalse(session.waiting, "not at once again")
        writes = true
        now += 15_000
        assertTrue(session.sendWaiting())
        assertEquals(listOf("One"), sent)
    }

    @Test fun aTextTheFileWouldSendAgainWaitsWhileThePhoneCannotSaveButNeedAssistanceGoes() {
        session.sendText(5uL, "One"); taken()
        session.sendText(5uL, "Two")
        disk.full = true
        got(delivered = 1)
        assertFalse(session.sendWaiting())
        assertEquals(V1GroupHold.QUEUED, hold("Two"))
        assertFalse(session.waiting, "other questions go on")
        assertTrue(session.sendText(5uL, help))
        assertEquals(listOf("One", help), sent)
        taken(); got(delivered = 1)
        disk.full = false
        now += 15_000
        assertTrue(session.sendWaiting())
        assertEquals("Two", sent.last())
    }

    @Test fun needAssistanceTheDeviceCouldNotTakeGoesAgainAlsoWhenThePhoneCannotSave() {
        session.sendText(5uL, help); answer(3)
        disk.full = true
        now += 15_000
        assertTrue(session.sendWaiting())
        assertEquals(listOf(help, help), sent)
    }

    @Test fun aTextQueuedLongAgoIsNotCalledFailedTheMomentItGoes() {
        session.sendText(5uL, "One"); taken()
        session.sendText(5uL, "Two")
        now += 3_600_000
        got(delivered = 1)
        session.sendWaiting(); taken()
        store.pendingDelivery()
        assertEquals("Sending…", line("Two"))
        now += V1GroupChatRules.DELIVERY_WATCH_MS + 1
        store.pendingDelivery()
        assertEquals("Failed sending. Will retry.", line("Two"))
    }

    @Test fun textsStillWaitingAreNotAmongThoseTheHistoryLeavesOut() {
        session.sendText(5uL, "One"); taken()
        session.sendText(5uL, "Two")
        store.restarted(7u)
        repeat(V1GroupChatRules.HISTORY_LIMIT + 5) {
            store.received(7u, (it + 1).toUInt(), 5uL, "0102030405060708", (it + 1).toUInt(), "in $it", 0, false)
        }
        assertEquals(V1GroupChatRules.HISTORY_LIMIT, store.messages.size)
        assertEquals("Two", store.messages.first().text)
    }

    @Test fun aFileWithNothingWaitingStaysReadableForAnOlderAppAndABadHoldIsRefused() {
        store.sent(5uL, "One", CompanionGroupDelivery(5uL, 1u, 1, 0))
        assertEquals(1, checkNotNull(disk.bytes)[0].toInt())
        store.queue(5uL, "Two")
        val bytes = checkNotNull(disk.bytes)
        assertEquals(3, bytes[0].toInt())
        assertNull(V1GroupChatSnapshotCodec.decode(bytes.copyOf().also { it[it.size - 9] = 9 }))
        assertNull(V1GroupChatSnapshotCodec.decode(bytes.copyOf(bytes.size - 1)))
    }

    /** D-557: answers and "I'm OK" go before the other waiting texts, also past one that waits for the person. */
    @Test fun anAnswerGoesBeforeTheOthersThatWait() {
        session.sendText(5uL, "One")
        taken()
        session.sendText(5uL, "Two")
        session.sendText(5uL, V1Calls.ON_MY_WAY)
        session.sendText(6uL, "Other group")
        taken(6uL)
        assertEquals(listOf("One", "Other group"), sent)
        got(1, of = 1u)
        assertTrue(session.sendWaiting())
        assertEquals(V1Calls.ON_MY_WAY, sent[2])
        assertFalse("Two" in sent)
    }

    @Test fun aFullGroupQueueTakesAnAnswerOnce() {
        session.sendText(5uL, "First")
        taken()
        repeat(V1GroupQueue.LIMIT) { assertTrue(session.sendText(5uL, "Text $it")) }
        assertFalse(session.sendText(5uL, "One more"))
        repeat(3) { assertTrue(session.sendText(5uL, V1Calls.OK)) }
        assertEquals(1, store.messages.count { it.text == V1Calls.OK })
    }

    /** It would arrive after the new call as if it were about it, also after an app restart. */
    @Test fun anImOkThatNeverLeftIsTakenBackByANewCall() {
        session.sendText(5uL, help)
        taken()
        session.sendText(5uL, V1Calls.OK)
        assertEquals(V1GroupHold.QUEUED, hold(V1Calls.OK))
        assertTrue(session.sendText(5uL, help))
        assertEquals(listOf(help), store.messages.map { it.text }, "the first one is still on its way")
        appRestart()
        assertEquals(listOf(help), store.messages.map { it.text })
    }

    @Test fun afterAnImOkThatLeftAnotherCallIsANewOne() {
        session.sendText(5uL, help)
        taken()
        got(1)
        session.sendText(5uL, V1Calls.OK)
        taken()
        assertTrue(session.sendText(5uL, help))
        assertEquals(listOf(help, V1Calls.OK, help), sent)
    }
}
