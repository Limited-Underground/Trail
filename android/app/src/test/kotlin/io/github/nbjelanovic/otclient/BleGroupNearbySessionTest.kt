package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyAction
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.Approve
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.Ask
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.AskStatus
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.CancelAsk
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.Deny
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.Discoverable
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.ReadFound
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.ReadRequest
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCommand.Search
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyShown
import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private const val GROUP = 0x0102030405060708uL
private const val CABIN = 0x1112131415161718uL

/** D-398, D-400: the phone's side of groups nearby, against a small model of what the device answers. */
class BleGroupNearbySessionTest {
    private class Found(val seed: Int, val name: String, val rule: Int = 1) { val token = ByteArray(10) { (seed + it).toByte() } }
    private class Request(val id: ULong, val name: String, val flags: Int = 0, val group: ULong = GROUP, var left: Int = 290)

    /** The device, by the rules of group_nearby_board.cpp. Answers are bytes, as on the link. */
    private class Board {
        var searching = false
        val found = mutableListOf<Found>()
        val on = mutableMapOf(GROUP to false)
        var shown = 1
        var ask = 0
        var askToken = ByteArray(10)
        var requests = listOf<Request>()
        val log = mutableListOf<CompanionGroupNearbyCommand>()
        var instead: (CompanionGroupNearbyCommand) -> Int? = { null }

        fun answer(command: CompanionGroupNearbyCommand): ByteArray {
            log += command
            val body = ByteArrayOutputStream()
            val status = instead(command) ?: run(command, DataOutputStream(body))
            return "OTGC".encodeToByteArray() + byteArrayOf(1, command.operation.wire.toByte(), status.toByte(), 0) +
                if (status == 0) body.toByteArray() else ByteArray(0)
        }

        private fun DataOutputStream.u16(value: Int) = writeShort(java.lang.Short.reverseBytes(value.toShort()).toInt())
        private fun DataOutputStream.u64(value: ULong) = writeLong(java.lang.Long.reverseBytes(value.toLong()))
        private fun DataOutputStream.name(value: String) { val b = value.encodeToByteArray(); writeByte(b.size); write(b) }

        private fun run(command: CompanionGroupNearbyCommand, out: DataOutputStream): Int {
            when (command) {
                is Discoverable -> {
                    if (command.action != CompanionGroupNearbyAction.READ) {
                        if (command.groupId !in on) return 5
                        on[command.groupId] = command.action == CompanionGroupNearbyAction.ON
                    }
                    val now = on[command.groupId] == true
                    out.u64(command.groupId); out.writeByte(if (now) 1 else 0); out.writeByte(if (now) shown else 0)
                }
                is Search -> { searching = command.on; out.writeByte(if (command.on) 1 else 0) }
                is ReadFound -> {
                    val group = found.getOrNull(command.index)
                    out.writeByte(command.index); out.writeByte(found.size); out.writeByte(if (searching) 1 else 0)
                    out.writeByte(if (group != null) 1 else 0)
                    if (group != null) { out.write(group.token); out.writeByte(group.rule); out.name(group.name) }
                }
                is Ask -> { ask = 1; searching = false; askToken = command.token.bytes; out.write(askToken) }
                AskStatus -> {
                    val open = ask == 1 || ask == 2
                    out.writeByte(ask); out.writeByte(if (ask == 0) 0 else 1)
                    out.write(if (ask == 2) "K742".encodeToByteArray() else ByteArray(4))
                    out.write(if (ask == 0) ByteArray(10) else askToken)
                    out.u16(if (open) 280 else 0); out.u64(if (ask == 3) CABIN else 0uL)
                    out.write(if (ask == 3) ByteArray(32) { 9 } else ByteArray(32))
                }
                CancelAsk -> ask = 0
                is ReadRequest -> {
                    val request = requests.getOrNull(command.index)
                    out.writeByte(command.index); out.writeByte(requests.size); out.writeByte(if (request != null) 1 else 0)
                    out.writeByte(request?.flags ?: 0)
                    if (request != null) {
                        out.u64(request.id); out.u64(request.group)
                        out.write("K742".encodeToByteArray()); out.u16(request.left); out.name(request.name)
                    }
                }
                is Approve, is Deny -> {
                    val id = if (command is Approve) command.request else (command as Deny).request
                    val request = requests.firstOrNull { it.id == id } ?: return 5
                    requests = requests - request
                    out.u64(id); out.u64(request.group)
                }
            }
            return 0
        }
    }

    private var now = 1_000_000L
    private val store = V1GroupNearbyStore { now }
    private val board = Board()
    private val pending = ArrayDeque<Pair<UInt, ByteArray>>()
    private var exchange = 0u
    private var enabled = true
    private var groups: List<ULong>? = listOf(GROUP)
    private val joining = mutableListOf<ULong>()
    private val shown = mutableListOf<ULong>()
    private val gone = mutableListOf<ULong>()
    private var writes = true
    private var session = connect()

    private fun connect() = BleGroupNearbySession(store, isCurrent = { true }, allocate = { ++exchange },
        send = { id, bytes -> if (writes) pending.addLast(id to bytes); writes }, changed = {}, enabled = { enabled },
        groups = { groups }, onJoining = { joining += it }).also {
        store.shown = { card -> shown += card.request }
        store.gone = { id -> gone += id }
    }

    private fun answerOne() {
        val (id, bytes) = pending.removeFirst()
        assertTrue(session.receive(id, board.answer(assertNotNullCommand(bytes))))
    }
    private fun assertNotNullCommand(bytes: ByteArray): CompanionGroupNearbyCommand {
        val command = CompanionGroupNearbyCodec.decodeCommand(bytes)
        assertNotNull(command)
        return command!!
    }

    /** Everything that is due goes, one at a time. */
    private fun run() {
        repeat(60) {
            if (pending.isEmpty() && !session.next()) return
            if (pending.isNotEmpty()) answerOne()
        }
        throw AssertionError("It never stops asking: ${board.log.takeLast(6)}")
    }
    private fun tap(action: V1GroupNearbyAction) { assertTrue(session.submit(action)); run() }
    private fun poll() { session.submit(V1GroupNearbyAction.Poll); run() }
    private fun tick() { session.tick(); run() }
    private fun foundGroup() = session.state().groups.single()

    private fun ask(share: Boolean = false) {
        board.found += Found(1, "Cedar Ridge cabin")
        tap(V1GroupNearbyAction.Look)
        tap(V1GroupNearbyAction.Ask(foundGroup(), share))
    }

    @Test fun withoutTheFeatureNothingIsSentAndNothingShows() {
        enabled = false
        assertFalse(session.submit(V1GroupNearbyAction.Look))
        session.tick()
        assertFalse(session.next())
        assertFalse(session.waiting || session.pollable || session.tapWaiting)
        assertEquals(V1GroupNearbyState(), session.state())
        assertTrue(pending.isEmpty())
    }

    @Test fun theListFillsWhileSearchingAndEndsWithEveryGroup() {
        board.found += Found(1, "Cedar Ridge cabin")
        tap(V1GroupNearbyAction.Look)
        assertTrue(session.state().searching)
        assertFalse(session.state().searched)
        assertEquals(listOf("Cedar Ridge cabin"), session.state().groups.map { it.name })
        board.found += Found(40, "Sunday trail crew", rule = 2)
        board.searching = false
        poll()
        assertEquals(listOf(1, 2), session.state().groups.map { it.locationRule })
        assertFalse(session.state().searching)
        assertTrue(session.state().searched)
        // What was found is still good: looking again asks nothing.
        val asked = board.log.size
        tap(V1GroupNearbyAction.Look)
        assertEquals(asked, board.log.size)
    }

    @Test fun lookAlikeNamesAreMarked() {
        board.found += Found(1, "Cedar cabin"); board.found += Found(40, "Cedar cabin"); board.found += Found(80, "Trail crew")
        tap(V1GroupNearbyAction.Look)
        assertEquals(listOf(true, true, false), session.state().groups.map { it.sharesName })
    }

    @Test fun aThirdSearchInTenMinutesSaysWhenInstead() {
        repeat(2) {
            tap(V1GroupNearbyAction.Search)
            board.searching = false
            poll()
        }
        tap(V1GroupNearbyAction.Search)
        assertEquals(V1GroupNearbyNotice.SEARCH_LATER, session.state().searchNotice)
        assertEquals(2, board.log.count { it is Search })
        now += V1GroupNearbyStore.LIMIT_MS
        tap(V1GroupNearbyAction.Search)
        assertNull(session.state().searchNotice)
        assertEquals(3, board.log.count { it is Search })
    }

    @Test fun aRequestGoesFromTheTapToTheCodeToTheJoin() {
        ask(share = true)
        assertEquals(V1GroupAskStep.ASKING, session.state().ask?.step)
        board.ask = 2
        poll()
        val ask = session.state().ask!!
        assertEquals("K742", ask.code)
        assertEquals("K7-42", groupCodeText(ask.code))
        // The administrator's clock: the device itself waits 15 s longer.
        assertEquals(now + 265_000L, ask.endsAtMs)
        board.ask = 3
        poll()
        assertEquals(V1GroupAskStep.JOINING, session.state().ask?.step)
        assertEquals(CABIN, session.state().ask?.groupId)
        assertTrue(session.state().ask!!.share)
        assertEquals(listOf(CABIN), joining)
        // The screen took it over: the device's record is put away, once.
        tap(V1GroupNearbyAction.Close)
        tick()
        assertNull(session.state().ask)
        assertEquals(1, board.log.count { it == CancelAsk })
        assertEquals(listOf(CABIN), joining)
    }

    @Test fun aRefusedRequestSaysWhy() {
        listOf(3 to V1GroupNearbyNotice.GROUP_GONE, 7 to V1GroupNearbyNotice.JOIN_RUNNING, 8 to V1GroupNearbyNotice.NO_PLACE,
            9 to V1GroupNearbyNotice.OWN_NAME, 2 to V1GroupNearbyNotice.TRY_AGAIN).forEach { (status, notice) ->
            session = connect()
            board.found.clear(); board.found += Found(1, "Cedar Ridge cabin")
            now += V1GroupNearbyStore.LIMIT_MS
            tap(V1GroupNearbyAction.Look)
            board.instead = { if (it is Ask) status else null }
            tap(V1GroupNearbyAction.Ask(foundGroup(), false))
            assertNull(session.state().ask)
            assertEquals(notice, session.state().searchNotice)
            assertEquals(status == 3, session.state().groups.isEmpty())
            board.instead = { null }
        }
    }

    @Test fun denialNoAnswerAndACancelEnd() {
        listOf(4 to V1GroupAskStep.NOT_APPROVED, 5 to V1GroupAskStep.NO_ANSWER, 6 to V1GroupAskStep.FAILED,
            7 to V1GroupAskStep.ALREADY_MEMBER, 8 to V1GroupAskStep.NO_PLACE, 0 to V1GroupAskStep.FAILED).forEach { (wire, step) ->
            store.ask = null
            now += V1GroupNearbyStore.LIMIT_MS
            board.found.clear()
            ask()
            board.ask = wire
            poll()
            assertEquals(step, session.state().ask?.step)
            tap(V1GroupNearbyAction.Close)
            assertNull(session.state().ask)
            assertEquals(CancelAsk, board.log.last())
        }
        assertTrue(joining.isEmpty())
    }

    @Test fun aRequestSurvivesAReconnectAndIsNotSentTwice() {
        ask()
        session.close()
        session = connect()
        board.ask = 2
        run()
        assertEquals("K742", session.state().ask?.code)
        assertEquals("Cedar Ridge cabin", session.state().ask?.name)
        assertEquals(1, board.log.count { it is Ask })
        assertFalse(board.log.contains(CancelAsk))
    }

    @Test fun anAskWithNoAnswerIsReadNotRepeated() {
        board.found += Found(1, "Cedar Ridge cabin")
        tap(V1GroupNearbyAction.Look)
        session.submit(V1GroupNearbyAction.Ask(foundGroup(), false))
        val (id, bytes) = pending.removeFirst()
        board.answer(assertNotNullCommand(bytes))
        session.lost(id)
        run()
        assertEquals(V1GroupAskStep.ASKING, session.state().ask?.step)
        assertEquals(1, board.log.count { it is Ask })
    }

    @Test fun afterTheAppRestartedAnOpenRequestShowsAndAnOldOneIsPutAway() {
        board.ask = 2; board.askToken = ByteArray(10) { 5 }
        run()
        assertEquals("K742", session.state().ask?.code)
        assertNull(session.state().ask?.name)
        store.ask = null
        board.ask = 3
        session = connect()
        run()
        assertNull(session.state().ask)
        assertTrue(joining.isEmpty())
        assertEquals(0, board.ask)
    }

    @Test fun aFailedCancelIsTriedAgainLaterNotInALoop() {
        ask()
        writes = false
        session.submit(V1GroupNearbyAction.Close)
        repeat(5) { session.next() }
        assertNull(session.state().ask)
        assertFalse(session.tapWaiting)
        writes = true
        tick()
        assertEquals(0, board.ask)
    }

    @Test fun theSwitchIsReadSetAndRefused() {
        tick()
        assertEquals(V1GroupDiscoverable(false, CompanionGroupNearbyShown.NO), session.state().discoverable[GROUP])
        assertTrue(session.submit(V1GroupNearbyAction.Discoverable(GROUP, true)))
        assertEquals(GROUP to true, session.state().saving)
        run()
        assertNull(session.state().saving)
        assertEquals(V1GroupDiscoverable(true, CompanionGroupNearbyShown.YES), session.state().discoverable[GROUP])
        board.instead = { if (it is Discoverable && it.action != CompanionGroupNearbyAction.READ) 4 else null }
        tap(V1GroupNearbyAction.Discoverable(GROUP, false))
        assertEquals(GROUP to V1GroupNearbyNotice.NOT_SAVED, session.state().settingNotice)
        assertTrue(session.state().discoverable[GROUP]!!.on)
    }

    @Test fun requestsAreReadOnlyWhileAGroupCanBeFound() {
        repeat(3) { tick() }
        assertFalse(board.log.any { it is ReadRequest })
        // Each group's switch is read once a minute, not each time.
        assertEquals(1, board.log.count { it is Discoverable })
        board.on[GROUP] = true
        now += BleGroupNearbySession.ROUND_MS
        board.requests = listOf(Request(7uL, "Megan"), Request(8uL, "Megan"), Request(9uL, "Luka", flags = 1))
        tick()
        assertEquals(listOf(7uL, 8uL, 9uL), session.state().requests.map { it.request })
        assertEquals(listOf(true, true, false), session.state().requests.map { it.sharesName })
        assertTrue(session.state().requests[2].removedBefore)
        assertTrue(session.state().manyRequests)
        assertEquals(listOf(7uL, 8uL, 9uL), shown)
        // Reading them again is no news; one that ended is.
        board.requests = board.requests.drop(1)
        tick()
        assertEquals(3, shown.size)
        assertEquals(listOf(7uL), gone)
    }

    private fun oneRequest() {
        board.on[GROUP] = true
        board.requests = listOf(Request(7uL, "Megan"))
        tick()
    }

    @Test fun approveAndDenyAnswerExactlyThatRequest() {
        oneRequest()
        tap(V1GroupNearbyAction.Approve(7uL, null))
        assertTrue(board.log.contains(Approve(7uL)))
        assertTrue(session.state().requests.isEmpty())
        assertEquals(listOf(7uL), gone)
        board.requests = listOf(Request(8uL, "Megan"))
        tick()
        tap(V1GroupNearbyAction.Approve(8uL, "Megan K"))
        assertTrue(board.log.contains(Approve(8uL, "Megan K")))
        board.requests = listOf(Request(9uL, "Luka"))
        tick()
        tap(V1GroupNearbyAction.Deny(9uL))
        assertTrue(board.log.contains(Deny(9uL)))
        // Nothing is approved that is not on the list, as after an unlock that took too long.
        assertFalse(session.submit(V1GroupNearbyAction.Approve(7uL, null)))
    }

    @Test fun whatStopsAnApprovalStaysOnItsCard() {
        listOf(7 to V1GroupNearbyNotice.JOIN_RUNNING, 8 to V1GroupNearbyNotice.GROUP_FULL, 9 to V1GroupNearbyNotice.MEMBER_NAME,
            1 to V1GroupNearbyNotice.TRY_AGAIN).forEach { (status, notice) ->
            oneRequest()
            board.instead = { if (it is Approve) status else null }
            tap(V1GroupNearbyAction.Approve(7uL, null))
            assertEquals(7uL to notice, session.state().requestNotice)
            assertEquals(1, session.state().requests.size)
            board.instead = { null }
        }
        board.requests = emptyList()
        tap(V1GroupNearbyAction.Approve(7uL, null))
        assertEquals(0uL to V1GroupNearbyNotice.REQUEST_GONE, session.state().requestNotice)
        now += BleGroupNearbySession.GONE_SHOWN_MS
        tick()
        assertNull(session.state().requestNotice)
    }

    @Test fun anUnusableNameNeverLeavesThePhone() {
        oneRequest()
        tap(V1GroupNearbyAction.Approve(7uL, "x".repeat(33)))
        assertEquals(7uL to V1GroupNearbyNotice.MEMBER_NAME, session.state().requestNotice)
        assertFalse(board.log.any { it is Approve })
    }

    @Test fun anotherDeviceStartsClean() {
        store.connected("one")
        ask()
        store.connected("one")
        assertNotNull(store.ask)
        store.connected("two")
        assertNull(store.ask)
        assertTrue(store.groups.isEmpty())
        assertTrue(store.maySearch())
    }

    @Test fun aTapWaitsForTheSharedLane() {
        assertTrue(session.submit(V1GroupNearbyAction.Search, laneFree = false))
        assertTrue(pending.isEmpty())
        assertTrue(session.tapWaiting)
        assertTrue(session.state().searching)
        run()
        assertEquals(1, board.log.count { it is Search })
    }
}
