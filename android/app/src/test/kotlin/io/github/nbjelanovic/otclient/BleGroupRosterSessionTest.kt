package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupPairState
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class BleGroupRosterSessionTest {
    private val wire = GroupRosterResponseFixture

    @Test
    fun discoverAndFourSlotReadPublishOnlyTheCompleteCorrelatedRoster() {
        val h = Harness()
        assertTrue(h.session.submit(V1BoardGroupAction.Refresh))
        h.expect(wire.message(wire.DISCOVER))
        assertFalse(h.session.receive(h.last.exchange + 1u, wire.message(wire.DISCOVER)))
        assertEquals(1, h.sent.size)

        h.deliver(wire.message(wire.DISCOVER))
        h.missing(0)
        h.roster(1)
        assertTrue(h.session.state.busy)
        assertTrue(h.session.state.groups.isEmpty())
        h.missing(2)
        h.missing(3)

        val group = h.session.state.groups.single()
        assertEquals(listOf(group.groupId to group.members), h.listed)
        assertEquals(1, group.slot)
        assertEquals(wire.GROUP_ID, group.groupId)
        assertEquals(1u, group.version)
        assertEquals(1, group.locationRule)
        assertEquals(listOf("Admin" to true), group.members.map { it.alias to it.administrator })
        // Task 5: group texts name their sender by the first 8 bytes of its key.
        assertEquals(16, group.members.single().senderTag.length)
        assertFalse(group.distrusted)
        assertTrue(h.session.state.available)
        assertTrue(h.session.state.canCreate)
        assertFalse(h.session.state.busy)
    }

    @Test
    fun createNeedsDiscoverAndPublishesSuccessOnlyAfterRosterReadback() {
        val h = Harness()
        val create = V1BoardGroupAction.Create(locationRule = 1)
        assertFalse(h.session.submit(create))
        assertTrue(h.sent.isEmpty())
        h.emptyRoster()
        assertFalse(h.session.submit(V1BoardGroupAction.Create(locationRule = 3)))
        assertTrue(h.session.submit(create))
        h.expect(wire.message(wire.CREATE) + 1.toByte())
        h.deliver(wire.message(wire.CREATE) + wire.scope())
        assertNull(h.session.state.notice)
        assertTrue(h.session.state.groups.isEmpty())

        h.roster(0)
        h.missing(1)
        h.missing(2)
        assertTrue(h.session.state.groups.isEmpty())
        h.missing(3)
        assertEquals(wire.GROUP_ID, h.session.state.groups.single().groupId)
        assertTrue(assertNotNull(h.session.state.notice).contains("Group created"))
        // The phone keeps the typed name for the group the device created (D-229).
        assertEquals(wire.GROUP_ID, h.session.state.createdGroup)
        h.refresh()
        assertNull(h.session.state.createdGroup)
        assertEquals(1, h.sent.count { it.payload[5] == wire.CREATE.toByte() })
    }

    @Test
    fun stopTrustRequiresTheCurrentScopeAndReadbackOfDistrust() {
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        val old = h.session.state.groups.single()

        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        val current = h.session.state.groups.single()
        assertEquals(old, current)
        assertFalse(h.session.submit(V1BoardGroupAction.StopTrust(old)))
        assertFalse(h.session.submit(V1BoardGroupAction.StopTrust(current.copy(slot = 1))))
        assertTrue(h.session.submit(V1BoardGroupAction.StopTrust(current)))
        h.expect(wire.message(wire.STOP_TRUST) + wire.scope())

        h.deliver(wire.message(wire.STOP_TRUST) + wire.scope())
        assertNull(h.session.state.notice)
        assertTrue(h.session.state.groups.isEmpty())
        h.roster(0, state = wire.DISTRUSTED)
        (1..3).forEach(h::missing)

        val distrusted = h.session.state.groups.single()
        assertTrue(distrusted.distrusted)
        assertTrue(assertNotNull(h.session.state.notice).contains("removed from this device"))
        assertFalse(h.session.submit(V1BoardGroupAction.StopTrust(distrusted)))
        assertEquals(1, h.sent.count { it.payload[5] == wire.STOP_TRUST.toByte() })
    }

    @Test
    fun leaveSendsOperationSeventeenAndTheGroupStaysLeavingUntilTheDeviceReadsItRemoved() {
        // I-425 / D-337: a member's Leave goes to the administrator's device (not Stop Trust), with the same scope.
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        val group = h.session.state.groups.single()
        assertTrue(h.session.submit(V1BoardGroupAction.Leave(group)))
        h.expect(wire.message(wire.LEAVE_GROUP) + wire.scope())
        h.deliver(wire.message(wire.LEAVE_GROUP) + wire.scope())
        h.roster(0)
        (1..3).forEach(h::missing)
        // The device keeps the group until the administrator's new roster arrives.
        val waiting = h.session.state.groups.single()
        assertTrue(waiting.active)
        assertEquals(GROUP_LEAVE_SENT, h.session.state.notice)
        assertEquals(setOf(wire.GROUP_ID), h.session.state.leaving)
        assertFalse(h.session.submit(V1BoardGroupAction.Leave(waiting)), "the leave already waits on the device")
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        assertEquals(setOf(wire.GROUP_ID), h.session.state.leaving)
        // The administrator's roster without this device arrived: the device reports the group removed.
        h.refresh()
        h.roster(0, state = wire.DISTRUSTED)
        (1..3).forEach(h::missing)
        assertTrue(h.session.state.groups.single().distrusted)
        assertTrue(h.session.state.leaving.isEmpty())
        assertEquals(1, h.sent.count { it.payload[5] == wire.LEAVE_GROUP.toByte() })
        assertEquals(0, h.sent.count { it.payload[5] == wire.STOP_TRUST.toByte() })
    }

    @Test
    fun aLeavingGroupCanStillBeStoppedHereAtOnce() {
        // D-340: while the leave waits for the administrator's device, Stop Trust stops messages and sharing here.
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        assertTrue(h.session.submit(V1BoardGroupAction.Leave(h.session.state.groups.single())))
        h.deliver(wire.message(wire.LEAVE_GROUP) + wire.scope())
        h.roster(0)
        (1..3).forEach(h::missing)
        val leaving = h.session.state.groups.single()
        assertEquals(setOf(wire.GROUP_ID), h.session.state.leaving)
        assertTrue(h.session.submit(V1BoardGroupAction.StopTrust(leaving)))
        h.expect(wire.message(wire.STOP_TRUST) + wire.scope())
        h.deliver(wire.message(wire.STOP_TRUST) + wire.scope())
        h.roster(0, state = wire.DISTRUSTED)
        (1..3).forEach(h::missing)
        assertTrue(h.session.state.groups.single().distrusted)
        assertTrue(h.session.state.leaving.isEmpty())
        assertEquals("The group was removed from this device.", h.session.state.notice)
    }

    @Test
    fun aLeaveTheDeviceCannotSendNowSaysWhy() {
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        assertTrue(h.session.submit(V1BoardGroupAction.Leave(h.session.state.groups.single())))
        h.deliver(wire.message(wire.LEAVE_GROUP, status = 1))
        assertEquals(GROUP_LEAVE_UNAVAILABLE, h.session.state.notice)
        assertTrue(h.session.state.leaving.isEmpty())
    }

    @Test
    fun clearForgetsARemovedGroupAndReadsItsPlaceBackFree() {
        // I-199 / D-307: a group removed from the device holds one of its four places until it is cleared.
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        val active = h.session.state.groups.single()
        assertFalse(h.session.submit(V1BoardGroupAction.Forget(active)), "only a removed group is cleared")
        h.refresh()
        h.roster(0, state = wire.DISTRUSTED)
        (1..3).forEach(h::missing)
        val removed = h.session.state.groups.single()
        assertTrue(removed.distrusted)
        assertTrue(h.session.submit(V1BoardGroupAction.Forget(removed)))
        h.expect(wire.message(wire.FORGET_GROUP) + wire.scope())
        h.deliver(wire.message(wire.FORGET_GROUP) + wire.scope())
        assertTrue(h.cleared.isEmpty(), "not before the device reads its place back free")
        (0..3).forEach(h::missing)
        assertEquals(listOf(removed.groupId), h.cleared)
        assertTrue(h.chatsDeleted.isEmpty())
        assertTrue(h.lists.last().isEmpty(), "the chats hear that the group is gone")
        assertTrue(h.session.state.groups.isEmpty() && h.session.state.canCreate)
        assertEquals("Cleared. Its place on this device is free for another group.", h.session.state.notice)
    }

    @Test
    fun clearWithItsChatSaysSoOnlyOnceTheDeviceForgotTheGroup() {
        // I-583: a Clear the device refuses must not take the chat.
        val h = Harness()
        fun removed(): V1BoardGroupSummary {
            h.refresh()
            h.roster(0, state = wire.DISTRUSTED)
            (1..3).forEach(h::missing)
            return h.session.state.groups.single()
        }
        assertTrue(h.session.submit(V1BoardGroupAction.Forget(removed(), deleteChat = true)))
        h.deliver(wire.message(wire.FORGET_GROUP, status = 2))
        assertTrue(h.chatsDeleted.isEmpty())
        assertTrue(h.session.submit(V1BoardGroupAction.Forget(removed(), deleteChat = true)))
        h.deliver(wire.message(wire.FORGET_GROUP) + wire.scope())
        assertTrue(h.chatsDeleted.isEmpty())
        (0..3).forEach(h::missing)
        assertEquals(listOf(wire.GROUP_ID), h.chatsDeleted)
    }

    @Test
    fun endGroupEndsItForEveryoneAndTheEndedGroupIsOnlyCleared() {
        // I-158 / D-231: End group (op 9) on the current scope; the device reads the group back as ended (state 3).
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        val active = h.session.state.groups.single()
        assertTrue(active.active && !active.ended)
        assertTrue(h.session.submit(V1BoardGroupAction.EndGroup(active)))
        h.expect(wire.message(wire.END_GROUP) + wire.scope())
        // I-540: the device answers with the ended roster's own scope (a new version, so a new digest).
        h.deliver(wire.message(wire.END_GROUP) + wire.scopeFor(wire.endedRoster()))
        h.roster(0, state = wire.ENDED, bytes = wire.endedRoster(), scope = wire.scopeFor(wire.endedRoster()))
        (1..3).forEach(h::missing)
        val ended = h.session.state.groups.single()
        assertTrue(ended.ended && !ended.active && !ended.distrusted)
        assertEquals(GROUP_ENDED_NOTICE, h.session.state.notice)
        // Nothing more goes into an ended group; it can only be cleared.
        assertFalse(h.session.submit(V1BoardGroupAction.EndGroup(ended)))
        assertFalse(h.session.submit(V1BoardGroupAction.Invite(ended, "Crew")))
        assertTrue(h.session.submit(V1BoardGroupAction.Forget(ended)))
        h.expect(wire.message(wire.FORGET_GROUP) + wire.scopeFor(wire.endedRoster()))
    }

    @Test
    fun anEndAnswerForAnotherGroupOrAGroupStillLiveIsNotTakenAsEnded() {
        // I-540: only the roster digest may differ in the answer, and the read must find that ended roster.
        val otherGroup = wire.scopeFor(wire.endedRoster()).also { it[32] = 9 }
        val otherAdmin = wire.scopeFor(wire.endedRoster()).also { it[0] = 9 }
        for (answer in listOf(otherGroup, otherAdmin)) {
            val h = Harness()
            h.refresh()
            h.roster(0)
            (1..3).forEach(h::missing)
            assertTrue(h.session.submit(V1BoardGroupAction.EndGroup(h.session.state.groups.single())))
            h.deliver(wire.message(wire.END_GROUP) + answer)
            assertFalse(h.session.state.busy)
            assertEquals("Couldn't read groups from your device. Try refreshing.", h.session.state.notice)
        }
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        assertTrue(h.session.submit(V1BoardGroupAction.EndGroup(h.session.state.groups.single())))
        h.deliver(wire.message(wire.END_GROUP) + wire.scopeFor(wire.endedRoster()))
        repeat(2) {
            h.roster(0)
            (1..3).forEach(h::missing)
        }
        assertFalse(h.session.state.busy)
        assertTrue(h.session.state.notice != GROUP_ENDED_NOTICE)
    }

    @Test
    fun aReadThatFailsRightAfterEndGroupIsReadAgainOnceBeforeAnyError() {
        // I-454 (2026-12-22 bench): right after End group the read that followed failed once and the page said
        // "Couldn't read groups from your device"; Refresh then showed the group ended.
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        assertTrue(h.session.submit(V1BoardGroupAction.EndGroup(h.session.state.groups.single())))
        val endedScope = wire.scopeFor(wire.endedRoster())
        h.deliver(wire.message(wire.END_GROUP) + endedScope)
        // The device answers the first read with a fragment of the roster it is still rewriting.
        h.deliver(wire.rosterResult(slot = 0, offset = 0, state = wire.ENDED, scope = endedScope, bytes = wire.endedRoster()))
        h.deliver(wire.rosterResult(slot = 0, offset = 42))
        assertTrue(h.session.state.busy)
        assertNull(h.session.state.notice)
        h.roster(0, state = wire.ENDED, bytes = wire.endedRoster(), scope = endedScope)
        (1..3).forEach(h::missing)
        assertTrue(h.session.state.groups.single().ended)
        assertEquals(GROUP_ENDED_NOTICE, h.session.state.notice)
        // A lost read is read again once too; a second loss then shows the error.
        h.refresh()
        h.session.lost(h.last.exchange)
        h.expect(wire.readRequest(slot = 0))
        h.session.lost(h.last.exchange)
        assertFalse(h.session.state.busy)
        assertEquals("Couldn't read groups from your device. Try refreshing.", h.session.state.notice)
    }

    @Test
    fun createCarriesTheGroupName() {
        // I-158: the device keeps the name in the signed roster.
        val h = Harness()
        h.emptyRoster()
        assertTrue(h.session.submit(V1BoardGroupAction.Create(1, "Crew")))
        h.expect(assertNotNull(CompanionGroupConfigurationCodec.create(1, "Crew")))
    }

    @Test
    fun clearThatStillReadsTheGroupBackOrIsRefusedSaysSo() {
        val h = Harness()
        h.refresh()
        h.roster(0, state = wire.DISTRUSTED)
        (1..3).forEach(h::missing)
        assertTrue(h.session.submit(V1BoardGroupAction.Forget(h.session.state.groups.single())))
        h.deliver(wire.message(wire.FORGET_GROUP) + wire.scope())
        h.roster(0, state = wire.DISTRUSTED)
        (1..3).forEach(h::missing)
        // I-454: the groups are read once more before the error shows.
        assertTrue(h.session.state.busy)
        h.roster(0, state = wire.DISTRUSTED)
        (1..3).forEach(h::missing)
        assertTrue(assertNotNull(h.session.state.notice).startsWith("Couldn't clear the group"))

        h.refresh()
        h.roster(0, state = wire.DISTRUSTED)
        (1..3).forEach(h::missing)
        assertTrue(h.session.submit(V1BoardGroupAction.Forget(h.session.state.groups.single())))
        h.deliver(wire.message(wire.FORGET_GROUP, status = 2))
        assertEquals("Your device can't clear this group. Refresh groups and try again.", h.session.state.notice)
    }

    @Test
    fun createWithTheDeviceRecordsFullSaysWhyInPlainWords() {
        // I-199: the device keeps message records for groups it held before; when none is left it refuses.
        val h = Harness()
        h.emptyRoster()
        assertTrue(h.session.submit(V1BoardGroupAction.Create(locationRule = 1)))
        h.deliver(wire.message(wire.CREATE, status = wire.RECORDS_FULL))
        assertEquals("This device has kept records of too many groups. A device reset clears them.",
            h.session.state.notice)
        // A device that could not check its storage says so, not that it is full.
        h.emptyRoster()
        assertTrue(h.session.submit(V1BoardGroupAction.Create(locationRule = 1)))
        h.deliver(wire.message(wire.CREATE, status = 1))
        assertEquals("Your device couldn't check its group storage. Restart the device and try again.",
            h.session.state.notice)
    }

    @Test
    fun createReceiptCannotClaimSuccessWithoutTheExpectedSignedRoster() {
        val h = Harness()
        h.emptyRoster()
        assertTrue(h.session.submit(V1BoardGroupAction.Create(locationRule = 1)))
        val differentScope = wire.scope().apply { this[lastIndex] = 1 }
        h.deliver(wire.message(wire.CREATE) + differentScope)
        h.roster(0)
        (1..3).forEach(h::missing)
        // I-454: read once more; the same roster still isn't the one the receipt named.
        h.roster(0)
        (1..3).forEach(h::missing)
        assertTrue(h.session.state.groups.isEmpty())
        assertFalse(h.session.state.canCreate)
        assertTrue(assertNotNull(h.session.state.notice).contains("Couldn't confirm"))
    }

    @Test
    fun changedFragmentSlotStateScopeOrOffsetDiscardsThePartialRoster() {
        val unexpected = listOf(
            wire.rosterResult(slot = 1, offset = 42),
            wire.rosterResult(slot = 0, offset = 42, state = wire.DISTRUSTED),
            wire.rosterResult(slot = 0, offset = 42, scope = wire.scope().apply { this[lastIndex] = 1 }),
            wire.rosterResult(slot = 0, offset = 84),
        )
        for (payload in unexpected) {
            val h = Harness()
            h.refresh()
            h.deliver(wire.rosterResult(slot = 0, offset = 0))
            h.expect(wire.readRequest(slot = 0, offset = 42))
            // I-454: a roster that changed while it was read is read again once, from the start.
            h.deliver(payload)
            h.expect(wire.readRequest(slot = 0))
            assertTrue(h.session.state.busy)
            h.deliver(wire.rosterResult(slot = 0, offset = 0))
            h.expect(wire.readRequest(slot = 0, offset = 42))
            h.deliver(payload)
            // I-619: the other places are read all the same; with no group read the error shows.
            (1..3).forEach(h::missing)
            assertFalse(h.session.state.available)
            assertNotNull(h.session.state.notice)
            assertFalse(h.session.state.busy)
            assertFalse(h.session.state.canCreate)
            assertTrue(h.session.state.groups.isEmpty())
        }
    }

    @Test
    fun changedSignedBytesCannotPassTheProtectedDigest() {
        val h = Harness()
        h.refresh()
        val altered = wire.rosterBytes().apply { this[lastIndex] = 1 }
        h.roster(0, bytes = altered)
        // I-454: read once more; the same bytes still fail.
        h.roster(0, bytes = altered)
        (1..3).forEach(h::missing)
        assertTrue(h.session.state.groups.isEmpty())
        assertFalse(h.session.state.busy)
        assertFalse(h.session.state.available)
        assertNotNull(h.session.state.notice)
    }

    @Test
    fun uncertainAndLostMutationsNeverReplayAndRetirementDropsLateResults() {
        for (timedOut in listOf(false, true)) {
            val h = Harness()
            h.emptyRoster()
            val create = V1BoardGroupAction.Create(locationRule = 1)
            assertTrue(h.session.submit(create))
            val exchange = h.last.exchange
            val count = h.sent.size
            if (timedOut) h.session.lost(exchange) else h.deliver(wire.message(wire.CREATE, wire.UNCERTAIN))
            assertFalse(h.session.state.busy)
            assertFalse(h.session.submit(create))
            assertFalse(h.session.receive(exchange, wire.message(wire.CREATE) + wire.scope()))
            assertEquals(count, h.sent.size)

            h.refresh()
            val retired = h.last.exchange
            h.current = false
            assertFalse(h.session.receive(retired, wire.rosterResult(slot = 0, offset = 0)))
            h.session.close()
            assertEquals(V1BoardGroupState(), h.session.state)
            assertFalse(h.session.receive(retired, wire.rosterResult(slot = 0, offset = 0)))
        }
    }

    /**
     * I-159: pair states are read after the roster. D-375 (firmware #627): a member's device accepts an introduced
     * pair by itself; an older device's state 2 (once "needs your OK") reads as waiting, and nothing is sent for it.
     */
    @Test
    fun pairStatesFollowTheRosterAndAnOldNeedsYourOkReadsAsWaiting() {
        val h = Harness()
        val bytes = wire.threeMemberRoster()
        val scope = wire.scopeFor(bytes)
        h.refresh()
        h.roster(0, bytes = bytes, scope = scope)
        (1..3).forEach(h::missing)
        val group = h.session.state.groups.single()
        assertEquals(listOf("Admin", "Bea", "Cal"), group.members.map { it.alias })
        assertTrue(group.members.all { it.pairState == null })
        // A read-only question follows for the three-member group.
        h.expect(wire.message(wire.GROUP_PAIRS) + wire.groupIdBytes())
        h.deliver(wire.message(wire.GROUP_PAIRS) + wire.groupIdBytes() + byteArrayOf(2) +
            ByteArray(8) { 0x23 } + byteArrayOf(1) + ByteArray(8) { 0x55 } + byteArrayOf(2))
        val read = h.session.state.groups.single()
        assertEquals(listOf(CompanionGroupPairState.CONNECTED, null, CompanionGroupPairState.WAITING),
            read.members.map { it.pairState })
        assertFalse(h.session.state.busy)
        assertEquals(0, h.sent.count { it.payload[5] == wire.ACCEPT_MEMBER.toByte() })
        // An older device answers "unavailable": the states stay unknown, nothing fails.
        h.refresh()
        h.roster(0, bytes = bytes, scope = scope)
        (1..3).forEach(h::missing)
        h.expect(wire.message(wire.GROUP_PAIRS) + wire.groupIdBytes())
        h.deliver(wire.message(wire.GROUP_PAIRS, 1))
        assertTrue(h.session.state.groups.single().members.all { it.pairState == null })
        assertEquals(0, h.sent.count { it.payload[5] == wire.ACCEPT_MEMBER.toByte() })
    }

    /** I-505: a group made by another client shows under the name its signed roster carries. */
    @Test
    fun theGroupsSignedNameIsKept() {
        val bytes = wire.namedRoster("Bench_C")
        val h = Harness()
        h.refresh()
        h.roster(0, bytes = bytes, scope = wire.scopeFor(bytes))
        (1..3).forEach(h::missing)
        val group = h.session.state.groups.single()
        assertEquals("Bench_C", group.name)
        val saved = object : V1GroupNameStore {
            override fun name(groupId: ULong) = "boardA"
            override fun administrator(groupId: ULong): Boolean? = null
            override fun save(groupId: ULong, name: String, administrator: Boolean) = true
        }
        // The signed name comes before the name this phone kept; a roster without one keeps the phone's name.
        assertEquals("Bench_C", V1GroupNameRules.shown(group, group.groupId, saved))
        assertEquals("boardA", V1GroupNameRules.shown(group.copy(name = ""), group.groupId, saved))
        assertEquals("boardA", V1GroupNameRules.shown(null, group.groupId, saved))
        assertEquals(V1GroupNameRules.FALLBACK, V1GroupNameRules.shown(null, group.groupId, object : V1GroupNameStore {
            override fun name(groupId: ULong): String? = null
            override fun administrator(groupId: ULong): Boolean? = null
            override fun save(groupId: ULong, name: String, administrator: Boolean) = true
        }))
    }

    /** I-159: the pair states can be read again without a roster read (Refresh). */
    @Test
    fun pairStatesCanBeReadAgainWithoutARosterRead() {
        val h = Harness()
        assertFalse(h.session.submit(V1BoardGroupAction.PairStates))  // no groups read yet
        val bytes = wire.threeMemberRoster()
        h.refresh()
        h.roster(0, bytes = bytes, scope = wire.scopeFor(bytes))
        (1..3).forEach(h::missing)
        h.expect(wire.message(wire.GROUP_PAIRS) + wire.groupIdBytes())
        assertFalse(h.session.submit(V1BoardGroupAction.PairStates))  // the first read is still open
        h.deliver(wire.message(wire.GROUP_PAIRS) + wire.groupIdBytes() + byteArrayOf(1) +
            ByteArray(8) { 0x55 } + byteArrayOf(3))
        val before = h.session.state.groups.single()
        assertEquals(CompanionGroupPairState.WAITING, before.members[2].pairState)
        val sent = h.sent.size
        assertTrue(h.session.submit(V1BoardGroupAction.PairStates))
        assertEquals(sent + 1, h.sent.size)
        h.expect(wire.message(wire.GROUP_PAIRS) + wire.groupIdBytes())
        h.deliver(wire.message(wire.GROUP_PAIRS) + wire.groupIdBytes() + byteArrayOf(1) +
            ByteArray(8) { 0x55 } + byteArrayOf(1))
        val after = h.session.state.groups.single()
        assertEquals(CompanionGroupPairState.CONNECTED, after.members[2].pairState)
        assertEquals(before.members.map { it.alias }, after.members.map { it.alias })  // no roster read
        assertFalse(h.session.state.busy)
    }

    /** I-501: without this phone's own record, only the device knows whether it is the group's administrator. */
    @Test
    fun theDeviceIsAskedWhetherItIsTheAdministratorWhenThePhoneHasNoRecord() {
        val asked = wire.message(wire.GROUP_ADMIN) + wire.groupIdBytes()
        val h = Harness(asksAdministrator = { it == wire.GROUP_ID })
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        h.expect(asked)
        assertFalse(h.session.state.busy)  // the groups stay usable
        // A device that no longer holds the group, or answers for another one, says nothing.
        h.deliver(wire.message(wire.GROUP_ADMIN, wire.MISSING))
        assertTrue(h.session.state.administers.isEmpty())
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        h.expect(asked)
        h.deliver(wire.message(wire.GROUP_ADMIN) + ByteArray(8) { 9 } + 1)
        assertTrue(h.session.state.administers.isEmpty())
        // So the next read asks again; its answer is kept and not asked for again.
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        h.expect(asked)
        h.deliver(asked + 1)
        assertEquals(mapOf(wire.GROUP_ID to true), h.session.state.administers)
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        assertEquals(wire.READ_ROSTER.toByte(), h.last.payload[5])
        assertEquals(mapOf(wire.GROUP_ID to true), h.session.state.administers)
        // It goes with the group.
        h.emptyRoster()
        assertTrue(h.session.state.administers.isEmpty())
    }

    @Test
    fun aMembersDeviceSaysNoAndAKnownGroupIsNeverAsked() {
        val asked = wire.message(wire.GROUP_ADMIN) + wire.groupIdBytes()
        val bytes = wire.threeMemberRoster()
        val h = Harness(asksAdministrator = { true })
        h.refresh()
        h.roster(0, bytes = bytes, scope = wire.scopeFor(bytes))
        (1..3).forEach(h::missing)
        // The members' pair states first, then the administrator.
        h.expect(wire.message(wire.GROUP_PAIRS) + wire.groupIdBytes())
        h.deliver(wire.message(wire.GROUP_PAIRS, 1))
        h.expect(asked)
        h.deliver(asked + 0)
        assertEquals(mapOf(wire.GROUP_ID to false), h.session.state.administers)

        val known = Harness()
        known.refresh()
        known.roster(0)
        (1..3).forEach(known::missing)
        assertTrue(known.sent.none { it.payload[5] == wire.GROUP_ADMIN.toByte() })
        assertTrue(known.session.state.administers.isEmpty())
    }

    @Test
    fun aLostAdministratorAnswerChangesNothing() {
        val h = Harness(asksAdministrator = { true })
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        assertEquals(io.github.nbjelanovic.otprotocol.CompanionFeature.GROUP_ADMIN, h.session.pendingFeature)
        h.session.lost(h.last.exchange)
        assertFalse(h.session.busy)
        assertNull(h.session.state.notice)
        assertEquals(1, h.session.state.groups.size)
        assertTrue(h.session.state.administers.isEmpty())
    }

    @Test
    fun aRosterReadOnceIsKnownByItsFirstPage() {
        // I-550 (2026-12-26 bench): creating, inviting and joining each read every page of every group again, 14 to
        // 20 seconds a time.
        val h = Harness()
        val three = wire.threeMemberRoster()
        fun reads() = h.sent.count { it.payload[5] == wire.READ_ROSTER.toByte() }
        h.refresh()
        h.roster(0, bytes = three, scope = wire.scopeFor(three))
        (1..3).forEach(h::missing)
        assertTrue(reads() > 4)
        while (h.session.busy) h.deliver(wire.message(h.last.payload[5].toInt(), wire.MISSING))
        val before = reads()
        val members = h.session.state.groups.single().members.map { it.alias }
        h.refresh()
        h.deliver(wire.rosterResult(0, 0, state = wire.DISTRUSTED, bytes = three, scope = wire.scopeFor(three)))
        (1..3).forEach(h::missing)
        assertEquals(4, reads() - before, "one question for each place")
        // Everything but the roster is as the device says now.
        assertTrue(h.session.state.groups.single().distrusted)
        assertEquals(members, h.session.state.groups.single().members.map { it.alias })
        // A first page that is not the known roster's is read on and refused by its digest, as before.
        val other = three.copyOf().also { it[16] = 9 }
        h.refresh()
        h.deliver(wire.rosterResult(0, 0, bytes = other, scope = wire.scopeFor(three)))
        h.expect(wire.readRequest(0, 42, scope = wire.scopeFor(three)))
    }

    @Test
    fun theAppsOwnReadKeepsTheGroupsShownAndLetsATappedActionGoFirst() {
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        val shown = h.session.state.groups.single()
        assertTrue(h.session.submit(V1BoardGroupAction.Reread))
        h.expect(wire.readRequest(0))
        assertFalse(h.session.state.busy)
        assertTrue(shown === h.session.state.groups.single() && h.session.state.canCreate)
        assertNotNull(h.session.locationGroup(shown), "its location sharing goes on too")
        // Unchanged: the same group stays, so an open page or dialog keeps it.
        h.deliver(wire.rosterResult(0, 0))
        (1..3).forEach(h::missing)
        assertFalse(h.session.busy)
        assertTrue(shown === h.session.state.groups.single())
        // A read that fails twice changes nothing and says nothing.
        assertTrue(h.session.submit(V1BoardGroupAction.Reread))
        repeat(2) { h.session.lost(h.last.exchange) }
        assertFalse(h.session.busy)
        assertTrue(shown === h.session.state.groups.single() && h.session.state.available)
        assertNull(h.session.state.notice)
        // With the lane taken it waits; it isn't refused.
        val sent = h.sent.size
        assertTrue(h.session.submit(V1BoardGroupAction.Reread, laneFree = false))
        assertTrue(h.sent.size == sent && h.session.rereadDue)
        assertTrue(h.session.reread())
        // A tap during the read goes after the answer that is out; the rest of the read is left.
        assertTrue(h.session.submit(V1BoardGroupAction.EndGroup(shown)))
        assertTrue(h.session.state.busy)
        h.deliver(wire.rosterResult(0, 0))
        assertFalse(h.session.busy)
        assertTrue(h.session.sendWaiting())
        h.expect(wire.message(wire.END_GROUP) + wire.scope())
        assertFalse(h.session.rereadDue)
    }

    @Test
    fun aGroupThatEndedOnTheDeviceShowsAsEndedByItself() {
        // I-551 (2026-12-26 bench): the device learned that the group had ended; the page showed it as live until
        // Refresh was pressed.
        val h = Harness()
        h.refresh()
        h.roster(0)
        (1..3).forEach(h::missing)
        val shown = h.session.state.groups.single()
        // Nothing changed: one question, and nothing else.
        assertTrue(h.session.check())
        h.expect(wire.readRequest(0))
        h.deliver(wire.rosterResult(0, 0))
        assertFalse(h.session.busy || h.session.rereadDue)
        assertTrue(shown === h.session.state.groups.single())
        // No clear answer: nothing changes, the next check asks again.
        assertTrue(h.session.check())
        h.deliver(wire.message(wire.READ_ROSTER, wire.UNCERTAIN))
        assertTrue(h.session.check())
        h.session.lost(h.last.exchange)
        assertFalse(h.session.busy || h.session.rereadDue)
        assertTrue(shown === h.session.state.groups.single())
        // Ended: read again, and the group stays shown until then.
        val ended = wire.endedRoster()
        assertTrue(h.session.check())
        h.deliver(wire.rosterResult(0, 0, state = wire.ENDED, bytes = ended, scope = wire.scopeFor(ended)))
        assertTrue(h.session.rereadDue)
        assertTrue(shown === h.session.state.groups.single())
        assertTrue(h.session.reread())
        for (offset in ended.indices step 42)
            h.deliver(wire.rosterResult(0, offset, state = wire.ENDED, bytes = ended, scope = wire.scopeFor(ended)))
        (1..3).forEach(h::missing)
        assertTrue(h.session.state.groups.single().ended)
        assertNull(h.session.state.notice)
        // An ended group is not asked about any more.
        assertFalse(h.session.check())
        // Removed from this device while shown as live: the same.
        val removed = Harness()
        removed.refresh()
        removed.roster(0)
        (1..3).forEach(removed::missing)
        assertTrue(removed.session.check())
        removed.deliver(wire.rosterResult(0, 0, state = wire.DISTRUSTED))
        assertTrue(removed.session.rereadDue)
    }

    /** I-619: the sample group as another one, with [id] as the last byte of its ID, and its scope. */
    private fun other(id: Int): Pair<ByteArray, ByteArray> {
        val bytes = wire.rosterBytes().also { it[12] = id.toByte() }
        return bytes to wire.scopeFor(bytes).also { it[32] = id.toByte() }
    }

    private fun Harness.other(slot: Int, id: Int) = other(id).let { (bytes, scope) ->
        roster(slot, bytes = bytes, scope = scope)
        read += scope.toList()
    }
    private fun Harness.unread(slot: Int, status: Int = wire.UNCERTAIN) {
        expect(wire.readRequest(slot))
        deliver(wire.message(wire.READ_ROSTER, status))
    }

    @Test
    fun thePagesOwnFirstReadAlwaysEnds() {
        // I-619 (2026-12-30 bench): the first read had failed, the opened page read the groups by itself, that failed
        // too, and "Waiting for your device." stayed with Refresh off for minutes.
        val h = Harness()
        h.refresh()
        repeat(2) { h.session.lost(h.last.exchange) }
        assertFalse(h.session.state.available || h.session.state.busy)
        assertTrue(h.session.submit(V1BoardGroupAction.Reread))
        h.deliver(wire.message(wire.DISCOVER))
        assertTrue(h.session.state.busy)
        repeat(2) { h.session.lost(h.last.exchange) }
        assertFalse(h.session.busy || h.session.state.busy, "Refresh can be tapped again")
        assertEquals("Couldn't read groups from your device. Try refreshing.", h.session.state.notice)
        // And one that works shows the groups, also after it waited for the lane.
        assertTrue(h.session.submit(V1BoardGroupAction.Reread, laneFree = false))
        assertTrue(h.session.state.busy)
        assertTrue(h.session.sendWaiting())
        h.deliver(wire.message(wire.DISCOVER))
        h.roster(0)
        (1..3).forEach(h::missing)
        assertTrue(h.session.state.available && !h.session.state.busy)
        assertEquals(1, h.session.state.groups.size)
    }

    @Test
    fun aGroupTheDeviceCannotReadHidesNoOther() {
        // I-619 (2026-12-30 bench): one ended group the device could not read hid the other two.
        for (status in listOf(wire.UNCERTAIN, 2)) {
            val h = Harness()
            h.refresh()
            h.roster(0)
            h.unread(1, status)
            // I-454: read once more, from the first place.
            h.roster(0)
            h.unread(1, status)
            h.other(2, 9)
            h.missing(3)
            val state = h.session.state
            assertEquals(listOf(0, 2), state.groups.map { it.slot })
            assertEquals(setOf(1), state.unreadable)
            assertTrue(state.available && state.canCreate && !state.busy)
            assertNull(state.notice)
            assertEquals(listOf(false), h.wholeLists, "a group that isn't listed is not gone")
            assertNotNull(h.session.locationGroup(state.groups[1]), "the others are used as always")
            // Once the device can read it, it is a group like the others.
            h.refresh()
            h.roster(0)
            h.other(1, 7)
            h.other(2, 9)
            h.missing(3)
            assertEquals(3, h.session.state.groups.size)
            assertTrue(h.session.state.unreadable.isEmpty() && h.wholeLists.last())
        }
    }

    @Test
    fun withoutOneGroupReadTheErrorShows() {
        val h = Harness()
        h.refresh()
        h.unread(0)
        h.unread(0)
        (1..3).forEach { h.unread(it) }
        assertFalse(h.session.state.busy || h.session.state.available)
        assertEquals("Couldn't read groups from your device. Try refreshing.", h.session.state.notice)
        assertTrue(h.lists.isEmpty())
    }

    @Test
    fun aFullDeviceWithAnUnreadableGroupHasNoPlaceLeft() {
        val h = Harness()
        h.refresh()
        h.unread(0)
        h.unread(0)
        (1..3).forEach { h.other(it, it) }
        assertEquals(3, h.session.state.groups.size)
        assertFalse(h.session.state.canCreate)
    }

    @Test
    fun theAppsOwnReadKeepsAGroupItCannotReadNow() {
        val h = Harness()
        h.refresh()
        h.roster(0)
        h.other(1, 7)
        (2..3).forEach(h::missing)
        val shown = h.session.state.groups
        assertTrue(h.session.submit(V1BoardGroupAction.Reread))
        repeat(2) {
            h.deliver(wire.rosterResult(0, 0))
            h.unread(1)
        }
        h.missing(2)
        h.unread(3)
        assertFalse(h.session.busy)
        assertEquals(shown, h.session.state.groups)
        assertEquals(setOf(3), h.session.state.unreadable)
        // One that can't be read doesn't keep the next from being checked.
        assertTrue(h.session.check())
        h.unread(0)
        h.expect(wire.readRequest(1))
        val (ended, scope) = other(7)
        h.deliver(wire.rosterResult(1, 0, state = wire.ENDED, bytes = ended, scope = scope))
        assertTrue(h.session.rereadDue)
    }

    @Test
    fun clearIsNotConfirmedWhileThePlaceCannotBeRead() {
        val h = Harness()
        h.refresh()
        h.unread(0)
        h.unread(0)
        h.roster(1, state = wire.DISTRUSTED)
        (2..3).forEach(h::missing)
        fun clear() {
            assertTrue(h.session.submit(V1BoardGroupAction.Forget(h.session.state.groups.single(), deleteChat = true)))
            h.deliver(wire.message(wire.FORGET_GROUP) + wire.scope())
            repeat(2) { h.unread(0) }
        }
        clear()
        (1..3).forEach { h.unread(it) }
        assertTrue(h.cleared.isEmpty() && h.chatsDeleted.isEmpty())
        assertTrue(assertNotNull(h.session.state.notice).startsWith("Couldn't clear the group"))
        // The place that could not be read before either says nothing about this group.
        h.refresh()
        repeat(2) { h.unread(0) }
        h.roster(1, state = wire.DISTRUSTED)
        (2..3).forEach(h::missing)
        clear()
        (1..3).forEach(h::missing)
        assertEquals(listOf(wire.GROUP_ID), h.chatsDeleted)
    }

    private class Harness(asksAdministrator: (ULong) -> Boolean = { false }) {
        data class Sent(val exchange: UInt, val payload: ByteArray)
        private var nextExchange = 1u
        var current = true
        val sent = mutableListOf<Sent>()
        val last get() = sent.last()
        val session = BleGroupRosterSession(
            isCurrent = { current },
            allocate = { nextExchange++ },
            send = { exchange, payload -> sent.add(Sent(exchange, payload)) },
            changed = {},
            asksAdministrator = asksAdministrator,
            onCleared = { id, deleteChat -> cleared += id; if (deleteChat) chatsDeleted += id },
            onListed = { groups, complete -> lists += groups; wholeLists += complete; groups.forEach { listed += it.groupId to it.members } },
        )
        /** I-542: the members handed on to name senders later. */
        val listed = mutableListOf<Pair<ULong, List<V1BoardGroupMember>>>()
        /** I-504: the groups whose texts are no longer kept. */
        val cleared = mutableListOf<ULong>()
        /** I-583: the cleared groups whose chat goes too, and every whole list of groups. */
        val chatsDeleted = mutableListOf<ULong>()
        val lists = mutableListOf<List<V1BoardGroupSummary>>()
        /** I-619: whether each of those lists had every group. */
        val wholeLists = mutableListOf<Boolean>()
        val read = mutableSetOf<List<Byte>>()

        fun expect(payload: ByteArray) = assertContentEquals(payload, last.payload)

        fun deliver(payload: ByteArray) {
            assertTrue(session.receive(last.exchange, payload))
        }

        fun refresh() {
            assertTrue(session.submit(V1BoardGroupAction.Refresh))
            expect(GroupRosterResponseFixture.message(GroupRosterResponseFixture.DISCOVER))
            deliver(GroupRosterResponseFixture.message(GroupRosterResponseFixture.DISCOVER))
        }

        fun emptyRoster() {
            refresh()
            (0..3).forEach(::missing)
            assertTrue(session.state.available)
            assertTrue(session.state.canCreate)
        }

        fun missing(slot: Int) {
            expect(GroupRosterResponseFixture.readRequest(slot))
            deliver(GroupRosterResponseFixture.message(GroupRosterResponseFixture.READ_ROSTER, GroupRosterResponseFixture.MISSING))
        }

        fun roster(
            slot: Int,
            state: Int = GroupRosterResponseFixture.ACTIVE,
            bytes: ByteArray = GroupRosterResponseFixture.rosterBytes(),
            scope: ByteArray = GroupRosterResponseFixture.scope(),
        ) {
            // I-550: a roster already read whole on this connection is known by its first page.
            val known = scope.toList() in read
            for (offset in if (known) listOf(0) else bytes.indices.step(42).toList()) {
                expect(GroupRosterResponseFixture.readRequest(slot, offset, state, scope))
                assertTrue(session.state.groups.isEmpty())
                deliver(GroupRosterResponseFixture.rosterResult(slot, offset, state = state, scope = scope, bytes = bytes))
            }
            if (GroupRosterResponseFixture.scopeFor(bytes).contentEquals(scope)) read += scope.toList()
        }
    }
}

/** Matches the firmware's OTGC field layout. The sample OTGR signature is synthetic. */
internal object GroupRosterResponseFixture {
    const val DISCOVER = 1
    const val CREATE = 2
    const val STOP_TRUST = 3
    const val READ_ROSTER = 4
    const val FORGET_GROUP = 16
    const val LEAVE_GROUP = 17
    const val END_GROUP = 9
    const val ENDED = 3
    const val RECORDS_FULL = 6
    const val UNCERTAIN = 4
    const val MISSING = 5
    const val ACTIVE = 1
    const val DISTRUSTED = 2
    const val GROUP_ID = 0xf102030405060708uL

    fun message(operation: Int, status: Int = 0): ByteArray =
        "OTGC".encodeToByteArray() + byteArrayOf(1, operation.toByte(), status.toByte(), 0)

    fun scope(): ByteArray = hex(
        "23".repeat(32) + "08070605040302f1" +
            "86c78b57b4e887d5a5358af1e7e8bd778b5540b8bd37f9f67fc3db0d9e8ff105",
    )

    fun rosterBytes(): ByteArray = hex(
        "4f54475201f10203040506070800000001" + "00".repeat(32) +
            "01010100000001" + "23".repeat(32) + "0541646d696e" + "5a".repeat(64),
    )

    /** Version 2 of the sample group, following version 1. This older layout has no ended mark; the read's state says it. */
    fun endedRoster(): ByteArray = rosterBytes().also {
        it[16] = 2
        scope().copyInto(it, 17, 40)
    }

    /** I-505: the sample group with a [name] in its roster. */
    fun namedRoster(name: String): ByteArray {
        val old = checkNotNull(io.github.nbjelanovic.otprotocol.GroupRosterWire.decode(rosterBytes()))
        return checkNotNull(io.github.nbjelanovic.otprotocol.GroupRosterWire.encode(
            io.github.nbjelanovic.otprotocol.GroupRoster(old.groupId, old.version, old.previous, old.locationRule,
                old.members, old.signature(), label = name)))
    }

    fun readRequest(slot: Int, offset: Int = 0, state: Int = ACTIVE, scope: ByteArray = scope()): ByteArray =
        message(READ_ROSTER) + position(slot, if (offset == 0) 0 else state, offset) +
            if (offset == 0) byteArrayOf() else scope

    // I-159: Accept Member and Group Pairs.
    const val ACCEPT_MEMBER = 14
    const val GROUP_PAIRS = 15
    // I-501: Group Admin.
    const val GROUP_ADMIN = 19

    fun groupIdBytes(): ByteArray = hex("08070605040302f1")

    /** Version 3 of the sample group: Admin (0x23...), Bea (0x44...) and Cal (0x55...). */
    fun threeMemberRoster(): ByteArray = hex(
        "4f54475201f10203040506070800000003" + "11".repeat(32) + "0103" +
            "0100000001" + "23".repeat(32) + "0541646d696e" +
            "0200000002" + "44".repeat(32) + "03426561" +
            "0200000003" + "55".repeat(32) + "0343616c" + "5a".repeat(64),
    )

    /** The scope the device returns for [bytes]: admin key, group, roster digest. */
    fun scopeFor(bytes: ByteArray): ByteArray {
        val digest = java.security.MessageDigest.getInstance("SHA-256")
            .apply { update("OpenTrail group roster digest v1".encodeToByteArray()) }.digest(bytes)
        return hex("23".repeat(32)) + groupIdBytes() + digest
    }

    /** What a device holding only the sample group, live in its first place, answers to a roster read. */
    fun rosterAnswer(request: ByteArray): ByteArray = if (request[8].toInt() != 0) message(READ_ROSTER, MISSING)
        else rosterResult(0, (request[10].toInt() and 0xff) or (request[11].toInt() and 0xff shl 8))

    fun rosterResult(
        slot: Int,
        offset: Int,
        state: Int = ACTIVE,
        scope: ByteArray = scope(),
        bytes: ByteArray = rosterBytes(),
    ): ByteArray = message(READ_ROSTER) + position(slot, state, offset) +
        littleEndian16(bytes.size) + scope + bytes.copyOfRange(offset, minOf(bytes.size, offset + 42))

    private fun position(slot: Int, state: Int, offset: Int): ByteArray =
        byteArrayOf(slot.toByte(), state.toByte()) + littleEndian16(offset)

    private fun littleEndian16(value: Int): ByteArray =
        byteArrayOf(value.toByte(), (value ushr 8).toByte())

    private fun hex(value: String): ByteArray =
        value.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
}
