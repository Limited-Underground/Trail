package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectRole
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class V1DirectConversationsTest {
    private fun binding(seed: Int) = CompanionDirectBinding(ByteArray(32) { (seed + it).toByte() }, ByteArray(32) { (seed + 0x40 + it).toByte() })
    private val alice = binding(1)
    private val bob = binding(9)
    private fun plain(op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        CompanionDirectResult.Plain(op, status)
    private fun read(slot: Int, state: CompanionDirectState, b: CompanionDirectBinding?, generation: ULong = 0uL) =
        CompanionDirectResult.Conversation(slot, state, generation, b)

    private fun connect(model: V1DirectConversations, b: CompanionDirectBinding = alice) {
        assertNotNull(model.start(CompanionDirectRole.START, 123456))
        model.onResult(plain(CompanionDirectOperation.BEGIN))
        model.onResult(plain(CompanionDirectOperation.REVIEW, CompanionDirectStatus.BUSY))
        assertTrue(model.invite is V1DirectInvite.Waiting)
        model.onResult(CompanionDirectResult.Reviewed(b))
        assertEquals(CompanionDirectCommand.Accept(b), model.accept())
        assertEquals(CompanionDirectCommand.Finish(b), model.onResult(plain(CompanionDirectOperation.ACCEPT)))
    }

    @Test
    fun inviteAcceptFinishThenComposerOpensOnlyWhenReady() {
        val model = V1DirectConversations()
        connect(model)
        assertTrue(model.invite is V1DirectInvite.Finishing)
        model.onResult(plain(CompanionDirectOperation.FINISH, CompanionDirectStatus.BUSY))
        assertTrue(model.invite is V1DirectInvite.Finishing, "busy keeps Finishing connection")
        model.onResult(plain(CompanionDirectOperation.FINISH))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.CONNECTED, alice), model.invite, "names the chat to open (I-326)")

        model.keepDraft(alice, "hello")
        model.onResult(read(0, CompanionDirectState.ACCEPTED, alice))
        assertFalse(model.conversation(alice)!!.composerEnabled)
        assertNull(model.draft(alice), "draft held until Ready")
        assertNull(model.send(alice, "hello"))

        model.onResult(read(0, CompanionDirectState.READY, alice, 5uL))
        assertEquals("hello", model.draft(alice))
        val send = model.send(alice, "hello") as CompanionDirectCommand.Send
        assertEquals(0, send.text.slot)
        assertEquals(5uL, send.text.generation)
        assertNull(model.draft(alice), "sent draft is released")
    }

    @Test
    fun aFailedAttemptEndsTheInviteAtOnce() {
        // D-271 bench: the device's attempt ended; its review answer is "refused".
        val waiting = V1DirectConversations()
        assertNotNull(waiting.start(CompanionDirectRole.START, 123456))
        waiting.onResult(plain(CompanionDirectOperation.BEGIN))
        waiting.onResult(plain(CompanionDirectOperation.REVIEW, CompanionDirectStatus.BUSY))
        assertTrue(waiting.invite is V1DirectInvite.Waiting)
        waiting.onResult(plain(CompanionDirectOperation.REVIEW, CompanionDirectStatus.REFUSED))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.NOT_CONNECTED), waiting.invite)
        assertNull(waiting.pollReview())

        // After this phone accepted, before the other device's commit was proven.
        val finishing = V1DirectConversations()
        connect(finishing)
        finishing.onResult(plain(CompanionDirectOperation.FINISH, CompanionDirectStatus.REFUSED))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.NOT_CONNECTED), finishing.invite)

        // A refused start keeps its own meaning.
        val begin = V1DirectConversations()
        assertNotNull(begin.start(CompanionDirectRole.START, 123456))
        begin.onResult(plain(CompanionDirectOperation.BEGIN, CompanionDirectStatus.REFUSED))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.REFUSED), begin.invite)
        assertTrue(V1DirectChatRules.outcomeText(V1DirectOutcome.NOT_CONNECTED).startsWith("The devices couldn't connect."))
    }

    @Test
    fun checkCodeIsShownForReview() {
        val model = V1DirectConversations()
        model.start(CompanionDirectRole.JOIN, 42)
        model.onResult(CompanionDirectResult.Reviewed(alice))
        assertEquals("T9ZJ 6GH3 W2SK F2G6", (model.invite as V1DirectInvite.Review).checkCode)
    }

    @Test
    fun declineBlockedFullAndExpiredEndTheInvite() {
        val model = V1DirectConversations()
        model.start(CompanionDirectRole.JOIN, 42)
        model.onResult(CompanionDirectResult.Reviewed(alice))
        assertEquals(CompanionDirectCommand.Decline, model.decline())
        model.onResult(plain(CompanionDirectOperation.DECLINE))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.DECLINED), model.invite)

        for ((status, outcome) in listOf(
            CompanionDirectStatus.BLOCKED to V1DirectOutcome.BLOCKED,
            CompanionDirectStatus.FULL to V1DirectOutcome.FULL,
            CompanionDirectStatus.EXPIRED to V1DirectOutcome.EXPIRED,
        )) {
            model.clearOutcome()
            model.start(CompanionDirectRole.START, 7)
            model.onResult(CompanionDirectResult.Reviewed(bob))
            model.accept()
            assertNull(model.onResult(plain(CompanionDirectOperation.ACCEPT, status)))
            assertEquals(V1DirectInvite.Ended(outcome), model.invite)
            assertNull(model.conversation(bob), "no conversation without consent")
        }
    }

    @Test
    fun theOtherSidesDeclineIsSaidAtOnce() {
        // I-414 (2026-12-17 bench): the asking phone sat on "Waiting for … to accept too" (or on the review) and after
        // about 3½ minutes said "The code ran out of time". The board now answers "declined" once the other one does.
        val waiting = V1DirectConversations()
        waiting.start(CompanionDirectRole.START, 123456)
        waiting.onResult(plain(CompanionDirectOperation.REVIEW, CompanionDirectStatus.DECLINED))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.THEY_DECLINED), waiting.invite)
        val finishing = V1DirectConversations()
        finishing.start(CompanionDirectRole.JOIN, 123456)
        finishing.onResult(CompanionDirectResult.Reviewed(bob))
        finishing.accept()
        assertEquals(CompanionDirectCommand.Finish(bob), finishing.onResult(plain(CompanionDirectOperation.ACCEPT)))
        assertNull(finishing.onResult(plain(CompanionDirectOperation.FINISH, CompanionDirectStatus.DECLINED)))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.THEY_DECLINED), finishing.invite)
        assertNull(finishing.conversation(bob), "no conversation without consent")
        assertEquals("They declined. No chat was started.", V1DirectChatRules.outcomeText(V1DirectOutcome.THEY_DECLINED))
    }

    @Test
    fun aChatStillEndingSaysSoAndNamesTheChat() {
        // I-325; since the 2026-12-15 bench the device replaces a chat it still has, and "stale" for a second chat
        // with the same device means its earlier chat is still ending.
        val again = CompanionDirectBinding(ByteArray(32) { (1 + it).toByte() }, ByteArray(32) { (0x70 + it).toByte() })
        val model = V1DirectConversations()
        model.onResult(read(3, CompanionDirectState.ENDING, alice, 0uL))
        model.start(CompanionDirectRole.START, 123456)
        model.onResult(CompanionDirectResult.Reviewed(again))
        model.accept()
        assertNull(model.onResult(plain(CompanionDirectOperation.ACCEPT, CompanionDirectStatus.STALE)))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.ALREADY, alice), model.invite)
        assertEquals("Your earlier chat with this device is still ending. Try again in a moment.",
            V1DirectChatRules.outcomeText(V1DirectOutcome.ALREADY))
        // A ready chat with that device refused as "stale" (an older device) keeps stale's own meaning.
        val ready = V1DirectConversations()
        ready.onResult(read(3, CompanionDirectState.READY, alice, 4uL))
        ready.start(CompanionDirectRole.START, 123456)
        ready.onResult(CompanionDirectResult.Reviewed(again))
        ready.accept()
        ready.onResult(plain(CompanionDirectOperation.ACCEPT, CompanionDirectStatus.STALE))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.STALE), ready.invite)

        // The same answer at Finish (the other device refused it) says the same.
        model.clearOutcome()
        connect(model, again)
        model.onResult(plain(CompanionDirectOperation.FINISH, CompanionDirectStatus.STALE))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.ALREADY, alice), model.invite)

        // Without a chat with that device, "stale" keeps its own meaning, and so does another device's chat.
        val other = V1DirectConversations()
        other.onResult(read(0, CompanionDirectState.READY, bob, 4uL))
        connect(other)
        other.onResult(plain(CompanionDirectOperation.FINISH, CompanionDirectStatus.STALE))
        assertEquals(V1DirectInvite.Ended(V1DirectOutcome.STALE), other.invite)
    }

    @Test
    fun noSecondInviteWhileOneIsOpenAndBadCodesAreRefused() {
        val model = V1DirectConversations()
        assertNull(model.start(CompanionDirectRole.START, 0))
        assertNull(model.start(CompanionDirectRole.START, 1_000_000))
        assertNotNull(model.start(CompanionDirectRole.START, 1))
        assertNull(model.start(CompanionDirectRole.START, 2))
        assertNull(model.accept(), "accept needs a reviewed peer")
    }

    @Test
    fun aDifferentPeerInTheSlotDropsDraftsAndHistory() {
        val model = V1DirectConversations()
        model.onResult(read(2, CompanionDirectState.READY, alice, 3uL))
        model.keepDraft(alice, "draft")
        model.send(alice, "sent")
        model.keepDraft(alice, "draft")
        model.onResult(read(2, CompanionDirectState.WAITING_FOR_PEER, bob))
        assertNull(model.conversation(alice))
        model.onResult(read(2, CompanionDirectState.READY, alice, 4uL))
        assertNull(model.draft(alice))
        assertTrue(model.messages(alice).isEmpty())
    }

    @Test
    fun endedSlotClearsAndBlockOrEndNeedTheExactBinding() {
        val model = V1DirectConversations()
        model.onResult(read(1, CompanionDirectState.READY, alice, 3uL))
        assertEquals(CompanionDirectCommand.End(alice), model.end(alice))
        assertNull(model.end(bob))
        assertEquals(CompanionDirectCommand.Block(alice), model.block(alice))
        model.onResult(read(1, CompanionDirectState.EMPTY, null))
        assertTrue(model.conversations.isEmpty())
        assertNull(model.send(alice, "late"))
    }

    @Test
    fun receivedAndDeliveryOnlyCountForTheCurrentGeneration() {
        val model = V1DirectConversations()
        model.onResult(read(0, CompanionDirectState.READY, alice, 8uL))
        val sent = model.send(alice, "out") as CompanionDirectCommand.Send
        model.onResult(CompanionDirectResult.Received(CompanionDirectText(0, 7uL, 1u, "old session"), 11u))
        model.onResult(CompanionDirectResult.Received(CompanionDirectText(0, 8uL, 2u, "in"), 12u))
        model.onResult(CompanionDirectResult.Delivery(0, 7uL, sent.text.messageId, CompanionDirectDelivery.FAILED))
        model.onResult(CompanionDirectResult.Delivery(0, 8uL, sent.text.messageId, CompanionDirectDelivery.DELIVERED))
        val list = model.messages(alice)
        assertEquals(listOf("out", "in"), list.map { it.text })
        assertEquals(CompanionDirectDelivery.DELIVERED, list[0].delivery)
    }

    @Test
    fun pollsFollowTheBoardCursorAndTheSendOutcome() {
        val model = V1DirectConversations()
        assertNull(model.pollReceived(alice))
        model.onResult(read(0, CompanionDirectState.READY, alice, 8uL))
        assertEquals(CompanionDirectCommand.PollReceived(0, 8uL, 0u), model.pollReceived(alice))
        model.onResult(CompanionDirectResult.Received(CompanionDirectText(0, 8uL, 1u, "one"), 21u))
        assertEquals(CompanionDirectCommand.PollReceived(0, 8uL, 1u), model.pollReceived(alice))
        // A repeat of the same serial is not shown twice.
        model.onResult(CompanionDirectResult.Received(CompanionDirectText(0, 8uL, 1u, "one"), 21u))
        assertEquals(listOf("one"), model.messages(alice).map { it.text })
        model.onResult(plain(CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
        assertNull(model.pollDelivery(alice))
        val first = model.send(alice, "out") as CompanionDirectCommand.Send
        model.onResult(plain(CompanionDirectOperation.SEND))
        assertEquals(CompanionDirectDelivery.QUEUED, model.messages(alice).last().delivery)
        assertEquals(CompanionDirectCommand.PollDelivery(0, 8uL, first.text.messageId), model.pollDelivery(alice))
        model.onResult(CompanionDirectResult.Delivery(0, 8uL, first.text.messageId, CompanionDirectDelivery.DELIVERED))
        // D-264: reached the other device; asked again until the other phone has collected it.
        assertEquals(CompanionDirectCommand.PollDelivery(0, 8uL, first.text.messageId), model.pollDelivery(alice))
        model.onResult(CompanionDirectResult.Delivery(0, 8uL, first.text.messageId, CompanionDirectDelivery.COLLECTED))
        assertNull(model.pollDelivery(alice))
        model.send(alice, "refused")
        model.onResult(plain(CompanionDirectOperation.SEND, CompanionDirectStatus.BUSY))
        assertEquals(CompanionDirectDelivery.FAILED, model.messages(alice).last().delivery)
        // A new traffic generation starts the cursor again.
        model.onResult(read(0, CompanionDirectState.READY, alice, 9uL))
        assertEquals(CompanionDirectCommand.PollReceived(0, 9uL, 0u), model.pollReceived(alice))
        model.onResult(read(0, CompanionDirectState.ACCEPTED, alice))
        assertNull(model.pollReceived(alice))
    }

    @Test
    fun disconnectForgetsBoardStateAndOpenInvites() {
        val model = V1DirectConversations()
        model.onResult(read(0, CompanionDirectState.READY, alice, 8uL))
        model.start(CompanionDirectRole.START, 5)
        model.disconnected()
        assertTrue(model.conversations.isEmpty())
        assertEquals(V1DirectInvite.None, model.invite)
        assertNull(model.send(alice, "x"))
    }

    @Test
    fun oversizedTextIsNotQueued() {
        val model = V1DirectConversations()
        model.onResult(read(0, CompanionDirectState.READY, alice, 8uL))
        assertNull(model.send(alice, "x".repeat(91)))
        // D-309 (I-030): 86 bytes fit one radio frame; 87 is refused although the wire would take 90.
        assertNull(model.send(alice, "x".repeat(87)))
        assertTrue(model.messages(alice).isEmpty())
        assertNotNull(model.send(alice, "x".repeat(86)))
        assertEquals(1, model.messages(alice).size)
    }
}
