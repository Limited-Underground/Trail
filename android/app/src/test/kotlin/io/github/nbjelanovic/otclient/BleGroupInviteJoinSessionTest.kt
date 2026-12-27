package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupJoinStep
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** F8 live Invite and Join on the protected profile 5 group lane. */
class BleGroupInviteJoinSessionTest {
    private val wire = GroupRosterResponseFixture
    private val inviteId = ByteArray(16) { (0xa0 + it).toByte() }
    private val label = "Crew"

    private fun descriptor(group: String = "f102030405060708", admin: String = "23".repeat(32), id: ByteArray = inviteId) = hex(
        "4f54475101010200" + admin + group + "00000001" +
            "86c78b57b4e887d5a5358af1e7e8bd778b5540b8bd37f9f67fc3db0d9e8ff105" +
            id.joinToString("") { "%02x".format(it) } + "0101" + "04" + "43726577" + "5c".repeat(64),
    )

    @Test
    fun inviteReadsTheSignedInviteBackThenConfirmsTheRoster() {
        val h = Harness(nowMs = 5_000L)
        val group = h.oneGroup()
        assertTrue(h.session.submit(V1BoardGroupAction.Invite(group, label)))
        h.expect(wire.message(INVITE) + wire.scope() + byteArrayOf(4) + label.encodeToByteArray())
        assertNull(h.session.state.invite)
        val invite = descriptor()
        h.deliver(wire.message(INVITE) + wire.scope() + inviteId + le16(invite.size))
        for (offset in invite.indices step 96) {
            h.expect(wire.message(READ_INVITE) + inviteId + le16(offset))
            h.deliver(wire.message(READ_INVITE) + inviteId + le16(offset) + le16(invite.size) +
                invite.copyOfRange(offset, minOf(invite.size, offset + 96)))
        }
        assertNull(h.session.state.invite)
        h.roster(0)
        (1..3).forEach(h::missing)
        val issued = assertNotNull(h.session.state.invite)
        assertEquals(wire.GROUP_ID, issued.groupId)
        assertEquals(label, issued.label)
        assertEquals(185_000L, issued.expiresAtMs)
        assertContentEquals(invite, V1InviteCodeText.decode(issued.code))
        assertTrue(assertNotNull(h.session.state.notice).contains("Invitation ready"))
        assertEquals(1, h.sent.count { it.payload[5] == INVITE.toByte() })
    }

    @Test
    fun inviteForAnotherGroupOrBrokenPagingFails() {
        val h = Harness()
        val group = h.oneGroup()
        assertTrue(h.session.submit(V1BoardGroupAction.Invite(group, label)))
        val other = descriptor(group = "f102030405060709")
        h.deliver(wire.message(INVITE) + wire.scope() + inviteId + le16(other.size))
        h.deliver(wire.message(READ_INVITE) + inviteId + le16(0) + le16(other.size) + other.copyOfRange(0, 96))
        h.deliver(wire.message(READ_INVITE) + inviteId + le16(96) + le16(other.size) + other.copyOfRange(96, other.size))
        assertNull(h.session.state.invite)
        assertTrue(assertNotNull(h.session.state.notice).contains("Couldn't create the invitation"))

        val again = h.oneGroup()
        assertTrue(h.session.submit(V1BoardGroupAction.Invite(again, label)))
        val invite = descriptor()
        h.deliver(wire.message(INVITE) + wire.scope() + inviteId + le16(invite.size))
        // A page at the wrong offset ends the transaction.
        h.deliver(wire.message(READ_INVITE) + inviteId + le16(96) + le16(invite.size) + invite.copyOfRange(96, invite.size))
        assertNull(h.session.state.invite)
        assertFalse(h.session.state.busy)
    }

    @Test
    fun inviteRefusalExplainsAdminAndSizeLimits() {
        val h = Harness()
        val group = h.oneGroup()
        assertTrue(h.session.submit(V1BoardGroupAction.Invite(group, label)))
        h.deliver(wire.message(INVITE, REFUSED))
        assertTrue(assertNotNull(h.session.state.notice).contains("Only the administrator"))
        // An empty label never reaches the board. The six-member limit is the board's (host tests).
        val sentBefore = h.sent.size
        val current = h.oneGroup()
        assertFalse(h.session.submit(V1BoardGroupAction.Invite(current, "")))
        assertEquals(sentBefore + 5, h.sent.size)  // refresh and roster reads only
    }

    @Test
    fun joinUploadsPagesInOrderAndNeedsTheMatchingScope() {
        val h = Harness()
        val invite = descriptor()
        assertFalse(h.session.submit(V1BoardGroupAction.Join(invite)))  // needs a confirmed refresh first
        h.emptyRoster()
        assertFalse(h.session.submit(V1BoardGroupAction.Join(byteArrayOf(1, 2, 3))))
        assertTrue(h.session.submit(V1BoardGroupAction.Join(invite)))
        h.expect(wire.message(JOIN) + le16(0) + le16(invite.size) + invite.copyOfRange(0, 96))
        h.deliver(wire.message(JOIN) + le16(0) + le16(invite.size))
        h.expect(wire.message(JOIN) + le16(96) + le16(invite.size) + invite.copyOfRange(96, invite.size))
        h.deliver(wire.message(JOIN) + le16(96) + le16(invite.size) + wire.scope() + inviteId)
        assertTrue(assertNotNull(h.session.state.notice).contains("accepted the invitation to Crew"))
        assertNull(h.session.state.invite)
        assertEquals(2, h.sent.count { it.payload[5] == JOIN.toByte() })
    }

    @Test
    fun aJoinTheDevicesStoppedNoLongerSaysJoiningFinishesLater() {
        // I-432 (2026-12-20 bench): the administrator's device had no room for the pair's keys and both devices stopped
        // the join, but the joining phone still said "Joining finishes when your device reaches…".
        val h = Harness()
        val invite = descriptor()
        h.emptyRoster()
        assertTrue(h.session.submit(V1BoardGroupAction.Join(invite)))
        h.deliver(wire.message(JOIN) + le16(0) + le16(invite.size))
        h.deliver(wire.message(JOIN) + le16(96) + le16(invite.size) + wire.scope() + inviteId)
        assertTrue(assertNotNull(h.session.state.notice).contains("Joining finishes"))
        // Still under way: the note stays.
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.deliver(wire.message(JOIN_PROGRESS) + byteArrayOf(4, 1, 0, 0) + le64(0x1122334455667788))
        assertTrue(assertNotNull(h.session.state.notice).contains("Joining finishes"))
        // The device reports the join stopped: the note goes, and the join card says it didn't happen.
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.deliver(wire.message(JOIN_PROGRESS) + byteArrayOf(7, 1, 0, 0) + le64(0x1122334455667788))
        assertNull(h.session.state.notice)
        val progress = assertNotNull(h.session.state.joinProgress)
        assertEquals(CompanionGroupJoinStep.CANCELLED, progress.step)
        val text = joinProgressText(progress)
        assertTrue(text.startsWith("The join didn't happen. You were not added"), text)
        assertTrue(text.contains("no room") && text.contains("new invitation"), text)
    }

    @Test
    fun aJoinedGroupIsReadFirstAndAloneAndTheJoinItselfReadsNothing() {
        // I-550 (2026-12-26 bench): the chat opened 20 s after "Joined". The device lists the group only once the
        // administrator's device has sent it the roster; the phone kept reading every group meanwhile.
        val h = Harness()
        val otherRoster = wire.threeMemberRoster().also { it[12] = 9 }
        val otherScope = wire.scopeFor(otherRoster).also { it[32] = 9 }
        h.refresh()
        for (offset in otherRoster.indices step 42)
            h.deliver(wire.rosterResult(0, offset, bytes = otherRoster, scope = otherScope))
        (1..3).forEach(h::missing)
        while (h.session.busy) h.deliver(wire.message(h.last.payload[5].toInt(), wire.MISSING))
        val other = h.session.state.groups.single()
        fun progress(step: Int) {
            assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
            h.deliver(wire.message(JOIN_PROGRESS) + byteArrayOf(step.toByte(), 1, 0, 0) + wire.groupIdBytes())
        }

        val invite = descriptor()
        assertTrue(h.session.submit(V1BoardGroupAction.Join(invite)))
        h.deliver(wire.message(JOIN) + le16(0) + le16(invite.size))
        var sent = h.sent.size
        h.deliver(wire.message(JOIN) + le16(96) + le16(invite.size) + wire.scope() + inviteId)
        assertEquals(sent, h.sent.size, "nothing is asked: the groups are as they were")
        assertFalse(h.session.busy || h.session.state.busy)
        assertTrue(other === h.session.state.groups.single())
        assertTrue(h.session.joinRunning)
        progress(4)
        assertTrue(h.session.joinRunning)
        progress(6)
        assertTrue(h.session.joinRunning && joinedGroupMissing(h.session.state))

        // Not listed yet: one question for the first free place, and the groups stay.
        sent = h.sent.size
        assertTrue(h.session.submit(V1BoardGroupAction.Reread))
        h.missing(1)
        assertEquals(sent + 1, h.sent.size)
        assertFalse(h.session.busy)
        assertTrue(other === h.session.state.groups.single())

        // Listed: only that group is read, and it shows before anything else is asked.
        sent = h.sent.size
        assertTrue(h.session.submit(V1BoardGroupAction.Reread))
        h.roster(1)
        assertEquals(sent + (wire.rosterBytes().size + 41) / 42, h.sent.size)
        assertEquals(listOf(other.groupId, wire.GROUP_ID), h.session.state.groups.map { it.groupId })
        assertTrue(other === h.session.state.groups.first())
        assertFalse(h.session.joinRunning || joinedGroupMissing(h.session.state))

        // From now on a read is of all groups again, with the members' pair states after it.
        assertTrue(h.session.submit(V1BoardGroupAction.Reread))
        h.deliver(wire.rosterResult(0, 0, bytes = otherRoster, scope = otherScope))
        h.roster(1)
        (2..3).forEach(h::missing)
        assertEquals(wire.GROUP_PAIRS, h.last.payload[5].toInt())
    }

    @Test
    fun aJoinedGroupElsewhereIsFoundByAFullReadAndAStoppedJoinEndsTheWait() {
        val h = Harness()
        val invite = descriptor()
        fun join() {
            assertTrue(h.session.submit(V1BoardGroupAction.Join(invite)))
            h.deliver(wire.message(JOIN) + le16(0) + le16(invite.size))
            h.deliver(wire.message(JOIN) + le16(96) + le16(invite.size) + wire.scope() + inviteId)
        }
        fun progress(step: Int) {
            assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
            h.deliver(wire.message(JOIN_PROGRESS) + byteArrayOf(step.toByte(), 1, 0, 0) + wire.groupIdBytes())
        }
        h.emptyRoster()
        join()
        progress(4)
        progress(7)
        assertFalse(h.session.joinRunning)
        // A new join: the old one's result is gone until the device speaks of this one.
        join()
        assertNull(h.session.state.joinProgress)
        assertTrue(h.session.joinRunning)
        progress(6)
        repeat(4) {
            assertTrue(h.session.submit(V1BoardGroupAction.Reread))
            h.missing(0)
            assertFalse(h.session.busy)
        }
        assertTrue(h.session.submit(V1BoardGroupAction.Reread))
        (0..1).forEach(h::missing)
        h.roster(2)
        h.missing(3)
        assertEquals(2, h.session.state.groups.single().slot)
        assertFalse(h.session.joinRunning)
    }

    @Test
    fun joinWithAMismatchedReceiptOrStaleInviteFails() {
        val h = Harness()
        h.emptyRoster()
        val invite = descriptor()
        assertTrue(h.session.submit(V1BoardGroupAction.Join(invite)))
        h.deliver(wire.message(JOIN) + le16(0) + le16(invite.size))
        val otherScope = wire.scope().also { it[0] = 0x24 }
        h.deliver(wire.message(JOIN) + le16(96) + le16(invite.size) + otherScope + inviteId)
        assertTrue(assertNotNull(h.session.state.notice).contains("Couldn't confirm the invitation"))

        h.emptyRoster()
        assertTrue(h.session.submit(V1BoardGroupAction.Join(invite)))
        h.deliver(wire.message(JOIN, STALE))
        assertTrue(assertNotNull(h.session.state.notice).contains("already used"))
        assertEquals(3, h.sent.count { it.payload[5] == JOIN.toByte() })
    }

    @Test
    fun inviteCodeTextRoundTripsAndRejectsOtherText() {
        val invite = descriptor()
        val code = V1InviteCodeText.encode(invite)
        assertTrue(code.startsWith("MESHTRAIL-INVITE-1:"))
        assertContentEquals(invite, V1InviteCodeText.decode("  $code\n"))
        assertNull(V1InviteCodeText.decode(code.removePrefix("MESHTRAIL-INVITE-1:")))
        assertNull(V1InviteCodeText.decode(code + "="))
        assertNull(V1InviteCodeText.decode(code.replace('A', '+')))
        assertNull(V1InviteCodeText.decode("MESHTRAIL-INVITE-1:"))
        assertNull(V1InviteCodeText.decode(V1InviteCodeText.encode(ByteArray(288))))
    }

    // I-158 / D-231 ("reached n of m"): the administrator's device says how far an ended group's end went.
    @Test
    fun endProgressReadsHowFarAnEndedGroupsEndWent() {
        val h = Harness()
        val group = h.oneGroup()
        val delivery = 12
        fun answer(groupId: Long, total: Int, noPair: Int, delivered: Int) = wire.message(delivery) +
            le64(groupId) + ByteArray(4) + byteArrayOf(total.toByte(), noPair.toByte(), delivered.toByte(), 0)
        assertTrue(h.session.submit(V1BoardGroupAction.EndProgress(7uL)))
        assertFalse(h.session.state.busy, "a background read")
        h.deliver(answer(7, total = 2, noPair = 1, delivered = 1))
        assertEquals(V1GroupEndProgress(reached = 1, members = 3), h.session.state.endProgress[7uL])
        assertFalse(h.session.state.endProgress[7uL]!!.everyone)
        assertEquals(listOf(group), h.session.state.groups)
        assertTrue(h.session.submit(V1BoardGroupAction.EndProgress(7uL)))
        h.deliver(answer(7, total = 3, noPair = 0, delivered = 3))
        assertTrue(h.session.state.endProgress[7uL]!!.everyone)
        // Missing (a member's device, or a group not ended) and an answer for another group change nothing.
        assertTrue(h.session.submit(V1BoardGroupAction.EndProgress(8uL)))
        h.deliver(wire.message(delivery, 5))
        assertTrue(h.session.submit(V1BoardGroupAction.EndProgress(8uL)))
        h.deliver(answer(9, total = 1, noPair = 0, delivered = 1))
        assertNull(h.session.state.endProgress[8uL])
        // A lost read changes nothing either.
        assertTrue(h.session.submit(V1BoardGroupAction.EndProgress(7uL)))
        h.session.lost(h.last.exchange)
        assertFalse(h.session.busy)
        assertTrue(h.session.state.endProgress[7uL]!!.everyone)
    }

    @Test
    fun joinProgressReadsTheBoardStepWithoutDisturbingTheRosterView() {
        val h = Harness()
        val group = h.oneGroup()
        val notice = h.session.state.notice
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.expect(wire.message(JOIN_PROGRESS))
        assertFalse(h.session.state.busy)
        assertTrue(h.session.busy)
        // The board shows the code; the app shows only the step.
        h.deliver(wire.message(JOIN_PROGRESS) + byteArrayOf(3, 1, 0, 0) + le64(0x1122334455667788))
        val progress = assertNotNull(h.session.state.joinProgress)
        assertEquals(CompanionGroupJoinStep.REVIEW_CODE, progress.step)
        assertFalse(progress.admin)
        assertEquals(0x1122334455667788uL, progress.groupId)
        assertTrue(progress.active)
        // D-271: nothing to press on the devices.
        assertTrue(joinProgressText(progress).contains("Nothing to press"))
        assertEquals(listOf(group), h.session.state.groups)
        assertEquals(notice, h.session.state.notice)
        assertFalse(h.session.busy)

        // Admin side, finished: kept until the board stops reporting it.
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.deliver(wire.message(JOIN_PROGRESS) + byteArrayOf(6, 2, 0, 0) + le64(0x1122334455667788))
        val done = assertNotNull(h.session.state.joinProgress)
        assertTrue(done.admin && done.finished && !done.active)
        assertEquals("The new member was added to the group. Check who joined in the member list.", joinProgressText(done))
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.deliver(wire.message(JOIN_PROGRESS) + ByteArray(12))
        assertNull(h.session.state.joinProgress)

        // A refusal, a malformed answer or a lost exchange changes nothing and reports nothing.
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.deliver(wire.message(JOIN_PROGRESS) + byteArrayOf(2, 1, 0, 0) + le64(9))
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.deliver(wire.message(JOIN_PROGRESS, 1))
        assertEquals(CompanionGroupJoinStep.REVIEW_IDS, h.session.state.joinProgress?.step)
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.deliver(wire.message(JOIN_PROGRESS) + byteArrayOf(11, 1, 0, 0) + le64(9))  // an unknown step
        assertEquals(CompanionGroupJoinStep.REVIEW_IDS, h.session.state.joinProgress?.step)
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        h.session.lost(h.last.exchange)
        assertFalse(h.session.busy)
        assertEquals(listOf(group), h.session.state.groups)
        assertEquals(notice, h.session.state.notice)

        // A roster refresh keeps the last step it knew.
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        assertEquals(CompanionGroupJoinStep.REVIEW_IDS, h.session.state.joinProgress?.step)
    }

    @Test
    fun aJoinTappedWhileAJoinProgressReadIsOutIsSentOnceTheReadIsAnswered() {
        // I-202, 2026-12-02 bench: Join showed "The group request could not start" and never reached board B; the
        // Group tab's own 2-second Join Progress read was out when the person tapped.
        val h = Harness()
        h.emptyRoster()
        val invite = descriptor()
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        val read = h.last
        assertTrue(h.session.submit(V1BoardGroupAction.Join(invite)), "kept, not refused")
        assertEquals(read, h.last, "nothing more is written while the read is out")
        assertTrue(h.session.actionWaiting)
        assertTrue(h.session.state.busy, "the Group tab says it is waiting for the device")
        assertFalse(h.session.submit(V1BoardGroupAction.JoinProgress), "background reads wait behind the tap")
        assertFalse(h.session.submit(V1BoardGroupAction.Refresh), "one tapped action waits at a time")
        h.deliver(wire.message(JOIN_PROGRESS) + ByteArray(12))
        assertTrue(h.session.sendWaiting())
        assertFalse(h.session.actionWaiting)
        h.expect(wire.message(JOIN) + le16(0) + le16(invite.size) + invite.copyOfRange(0, 96))
        h.deliver(wire.message(JOIN) + le16(0) + le16(invite.size))
        h.deliver(wire.message(JOIN) + le16(96) + le16(invite.size) + wire.scope() + inviteId)
        assertTrue(assertNotNull(h.session.state.notice).contains("accepted the invitation to Crew"))

        // A read lost on the way frees the lane the same way.
        val lost = Harness()
        lost.emptyRoster()
        assertTrue(lost.session.submit(V1BoardGroupAction.JoinProgress))
        assertTrue(lost.session.submit(V1BoardGroupAction.Join(invite)))
        lost.session.lost(lost.last.exchange)
        assertTrue(lost.session.sendWaiting())
        lost.expect(wire.message(JOIN) + le16(0) + le16(invite.size) + invite.copyOfRange(0, 96))
    }

    @Test
    fun aKeptActionIsCheckedWhenTappedAndAgainWhenItsTurnComes() {
        val h = Harness()
        // A tap that could never go is still refused at once, also while a read is out.
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        assertFalse(h.session.submit(V1BoardGroupAction.Join(descriptor())), "needs a confirmed refresh first")
        h.deliver(wire.message(JOIN_PROGRESS) + ByteArray(12))
        h.emptyRoster()
        assertTrue(h.session.submit(V1BoardGroupAction.JoinProgress))
        assertFalse(h.session.submit(V1BoardGroupAction.Join(byteArrayOf(1, 2, 3))))
        assertFalse(h.session.actionWaiting)
        h.deliver(wire.message(JOIN_PROGRESS) + ByteArray(12))
        // A change of the person's own is out: nothing waits behind it (its answer changes the groups).
        assertTrue(h.session.submit(V1BoardGroupAction.Refresh))
        assertFalse(h.session.submit(V1BoardGroupAction.Join(descriptor())))
        assertFalse(h.session.actionWaiting)
        h.deliver(wire.message(wire.DISCOVER))
        (0..3).forEach(h::missing)
        // The runtime's lane held (the board's status read): the tap waits; closing the link drops it.
        assertTrue(h.session.submit(V1BoardGroupAction.Refresh, laneFree = false))
        assertTrue(h.session.actionWaiting)
        val writes = h.sent.size
        h.session.close()
        assertFalse(h.session.actionWaiting)
        assertFalse(h.session.sendWaiting())
        assertEquals(writes, h.sent.size)
    }

    @Test
    fun everyJoinStepHasPlainWords() {
        for (step in CompanionGroupJoinStep.entries) for (admin in listOf(false, true)) {
            val text = joinProgressText(V1BoardGroupJoinProgress(step, admin, 7uL))
            assertEquals(step == CompanionGroupJoinStep.NONE, text.isEmpty(), "$step")
            assertFalse(text.contains("Noise") || text.contains("receipt") || text.contains("transcript"), text)
            // D-271: no step asks for a button press on the device.
            assertFalse(text.contains("button") || text.contains("hold"), text)
        }
    }

    // D-352 (firmware OT-0575): a join stopped by the version window is final and says which device to update.
    @Test
    fun aJoinStoppedByTheVersionWindowIsFinalAndSaysWhichDeviceToUpdate() {
        val mine = V1BoardGroupJoinProgress(CompanionGroupJoinStep.UPDATE_THIS_DEVICE, false, 7uL)
        val theirs = V1BoardGroupJoinProgress(CompanionGroupJoinStep.UPDATE_OTHER_DEVICE, true, 7uL)
        assertTrue(mine.finished && !mine.active)
        assertTrue(theirs.finished && !theirs.active)
        assertEquals("Update your device to join this group.", joinProgressText(mine))
        assertEquals("The other person's device needs an update.", joinProgressText(theirs))
    }

    private inner class Harness(nowMs: Long = 0L) {
        inner class Sent(val exchange: UInt, val payload: ByteArray)
        private var nextExchange = 1u
        val sent = mutableListOf<Sent>()
        val last get() = sent.last()
        private var rosterKnown = false
        val session = BleGroupRosterSession(
            isCurrent = { true },
            allocate = { nextExchange++ },
            send = { exchange, payload -> sent.add(Sent(exchange, payload)) },
            changed = {},
            now = { nowMs },
        )

        fun expect(payload: ByteArray) = assertContentEquals(payload, last.payload)
        fun deliver(payload: ByteArray) = assertTrue(session.receive(last.exchange, payload))

        fun refresh() {
            assertTrue(session.submit(V1BoardGroupAction.Refresh))
            deliver(wire.message(wire.DISCOVER))
        }

        fun emptyRoster() {
            refresh()
            (0..3).forEach(::missing)
        }

        fun oneGroup(): V1BoardGroupSummary {
            refresh()
            roster(0)
            (1..3).forEach(::missing)
            return session.state.groups.single()
        }

        fun missing(slot: Int) {
            expect(wire.readRequest(slot))
            deliver(wire.message(wire.READ_ROSTER, wire.MISSING))
        }

        fun roster(slot: Int) {
            val bytes = wire.rosterBytes()
            // I-550: read whole once; then its first page is enough.
            for (offset in if (rosterKnown) listOf(0) else bytes.indices.step(42).toList()) {
                expect(wire.readRequest(slot, offset))
                deliver(wire.rosterResult(slot, offset, bytes = bytes))
            }
            rosterKnown = true
        }
    }

    private fun le16(value: Int) = byteArrayOf(value.toByte(), (value ushr 8).toByte())
    private fun le64(value: Long) = ByteArray(8) { (value ushr (8 * it)).toByte() }
    private fun hex(value: String) = value.chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    private companion object {
        const val INVITE = 5
        const val READ_INVITE = 6
        const val JOIN = 7
        const val JOIN_PROGRESS = 8
        const val REFUSED = 2
        const val STALE = 3
    }
}
