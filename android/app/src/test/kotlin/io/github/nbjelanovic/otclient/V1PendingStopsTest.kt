package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import kotlin.test.AfterTest
import kotlin.test.BeforeTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * I-380: Stops sharing that wait for their chat. Kept for the other device (the device carries the sharing choice to a
 * chat started again with it), across an app restart, until the device answers or this phone ends, blocks or removes
 * that device. No time limit.
 */
class V1PendingStopsTest {
    private class Memory(var lines: Set<String> = emptySet()) : V1PendingStopStorage {
        override fun load() = lines
        override fun save(lines: Set<String>): Boolean { this.lines = lines; return true }
    }

    private var now = 1_000_000L
    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val other = ByteArray(32) { (it + 0x61).toByte() }
    private val oldChat = CompanionDirectBinding(peer, ByteArray(32) { (it + 0x11).toByte() })
    private val newChat = CompanionDirectBinding(peer, ByteArray(32) { (it + 0x41).toByte() })
    private val otherChat = CompanionDirectBinding(other, ByteArray(32) { (it + 0x31).toByte() })
    private val group = V1LocationKey(LocationAudienceKind.GROUP, 7L)
    private fun key(chat: CompanionDirectBinding) = checkNotNull(V1PendingStops.directKey(chat))

    @BeforeTest fun clean() { V1PendingStops.reset(); V1PendingStops.elapsedMillis = { now } }
    @AfterTest fun restore() { V1PendingStops.reset(); V1PendingStops.elapsedMillis = { System.nanoTime() / 1_000_000L } }

    @Test
    fun aStopGoesToTheChatStartedAgainWithTheSameDevice() {
        V1PendingStops.addChat(oldChat)
        // Only the old chat's key is not listed; the same device's new chat is: the Stop goes there.
        val due = V1PendingStops.due(listOf(newChat, otherChat), listOf(key(newChat), key(otherChat)))
        assertEquals(listOf(key(newChat)), due.map { it.second })
        assertTrue(V1PendingStops.waitingFor(newChat))
        assertFalse(V1PendingStops.waitingFor(otherChat))
        // Handed out once until answered; the device takes it: let go.
        assertTrue(V1PendingStops.due(listOf(newChat), listOf(key(newChat))).isEmpty())
        V1PendingStops.answered(due.single().first, key(newChat), CompanionLocationStatus.OK)
        assertTrue(V1PendingStops.isEmpty())
    }

    @Test
    fun aRefusedStopIsKeptAndGoesAgainOnlyATakenOneIsLetGo() {
        // #526 bench: the device refused a Stop sent while its chat was not Ready, and the refusal let it go.
        V1PendingStops.addChat(oldChat)
        for (refusal in listOf(CompanionLocationStatus.DENIED, CompanionLocationStatus.UNAVAILABLE)) {
            val sent = V1PendingStops.due(listOf(oldChat), listOf(key(oldChat))).single()
            V1PendingStops.answered(sent.first, sent.second, refusal)
            assertTrue(V1PendingStops.waitingFor(oldChat), "$refusal is 'not now'")
            assertTrue(V1PendingStops.due(listOf(oldChat), listOf(key(oldChat))).isEmpty(), "not at once")
            now += V1PendingStops.REFUSED_WAIT_MILLIS
        }
        val last = V1PendingStops.due(listOf(oldChat), listOf(key(oldChat))).single()
        V1PendingStops.answered(last.first, last.second, CompanionLocationStatus.OK)
        assertTrue(V1PendingStops.isEmpty())
    }

    @Test
    fun aStopTheScreenSendsAtOnceIsStillKeptUntilTaken() {
        V1PendingStops.addChat(oldChat)
        val id = assertNotNull(V1PendingStops.claim(key(oldChat)))
        // Sent by the screen: not handed out again while it is out.
        assertTrue(V1PendingStops.due(listOf(oldChat), listOf(key(oldChat))).isEmpty())
        V1PendingStops.answered(id, key(oldChat), CompanionLocationStatus.DENIED)
        now += V1PendingStops.REFUSED_WAIT_MILLIS
        assertEquals(1, V1PendingStops.due(listOf(oldChat), listOf(key(oldChat))).size, "refused: the service sends it again")
        assertNull(V1PendingStops.claim(key(otherChat)))
    }

    @Test
    fun aStopGoesToEveryChatWithThatDeviceAndIsLetGoOnlyOnceEachTookIt() {
        // 2026-12-18 bench: an older chat with the same device, still listed, took the Stop (nothing to turn off there)
        // and it was let go while the chat on screen kept sharing.
        val older = CompanionDirectBinding(oldChat.peer, ByteArray(32) { (it + 0x61).toByte() })
        V1PendingStops.addChat(newChat)
        val due = V1PendingStops.due(listOf(older, newChat), listOf(key(older), key(newChat)))
        assertEquals(setOf(key(older), key(newChat)), due.map { it.second }.toSet())
        V1PendingStops.answered(due.first { it.second == key(older) }.first, key(older), CompanionLocationStatus.OK)
        assertTrue(V1PendingStops.waitingFor(newChat), "the chat on screen has not taken it yet")
        V1PendingStops.answered(due.first { it.second == key(newChat) }.first, key(newChat), CompanionLocationStatus.OK)
        assertTrue(V1PendingStops.isEmpty())
    }

    @Test
    fun aStopTheScreenSentToItsChatStillGoesToTheOtherChatsWithThatDevice() {
        val older = CompanionDirectBinding(oldChat.peer, ByteArray(32) { (it + 0x61).toByte() })
        V1PendingStops.addChat(newChat)
        val id = assertNotNull(V1PendingStops.claim(key(newChat)))
        V1PendingStops.answered(id, key(newChat), CompanionLocationStatus.OK)
        assertTrue(V1PendingStops.waitingFor(newChat))
        val due = V1PendingStops.due(listOf(older, newChat), listOf(key(older), key(newChat)))
        assertEquals(2, due.size)
        due.forEach { V1PendingStops.answered(it.first, it.second, CompanionLocationStatus.OK) }
        assertTrue(V1PendingStops.isEmpty())
    }

    @Test
    fun aStopNotAnsweredGoesAgainAndIsNeverLetGoByTime() {
        V1PendingStops.addChat(oldChat)
        // Nothing lists it for a long time: it stays.
        now += 7L * 24 * 60 * 60_000L
        assertTrue(V1PendingStops.due(emptyList(), emptyList()).isEmpty())
        assertTrue(V1PendingStops.waitingFor(oldChat))
        // Sent, the link goes (no answer): it waits to go again.
        val first = V1PendingStops.due(listOf(oldChat), listOf(key(oldChat))).single()
        V1PendingStops.answered(first.first, first.second, null)
        assertEquals(listOf(key(oldChat)), V1PendingStops.due(listOf(oldChat), listOf(key(oldChat))).map { it.second })
        // Sent and never answered at all: it goes again after a while.
        now += V1PendingStops.ANSWER_WAIT_MILLIS
        assertEquals(1, V1PendingStops.due(listOf(oldChat), listOf(key(oldChat))).size)
    }

    @Test
    fun endingBlockingOrRemovingTheDeviceLetsItGo() {
        V1PendingStops.addChat(oldChat)
        V1PendingStops.cancel(newChat)  // the same device's chat ended or blocked on this phone
        assertFalse(V1PendingStops.waitingFor(oldChat))
        V1PendingStops.addChat(oldChat)
        V1PendingStops.cancelPeer(peer)  // removed from contacts, or blocked by key
        assertTrue(V1PendingStops.isEmpty())
    }

    @Test
    fun theStopsSurviveARestartAndTheirNewScopeIsKept() {
        val disk = Memory()
        V1PendingStops.attach(disk)
        V1PendingStops.addChat(oldChat)
        V1PendingStops.addScope(group)
        V1PendingStops.due(listOf(newChat), listOf(key(newChat)))  // moved to the new chat, not answered
        // The app restarts: both come back, waiting (a send not answered before the restart goes again).
        V1PendingStops.reset()
        V1PendingStops.attach(disk)
        assertTrue(V1PendingStops.waitingFor(newChat) && V1PendingStops.waitingFor(group))
        assertEquals(listOf(group), V1PendingStops.due(emptyList(), listOf(group)).map { it.second })
        assertEquals(listOf(key(newChat)), V1PendingStops.due(listOf(newChat), listOf(key(newChat))).map { it.second })
    }

    @Test
    fun unreadableLinesAreIgnored() {
        val hex = peer.joinToString("") { "%02x".format(it) }
        V1PendingStops.attach(Memory(setOf("nonsense", "DIRECT:-:5", "DIRECT:abc:5", "OTHER:-:5", "GROUP:-:0",
            "GROUP:-:x", "DIRECT:$hex:5")))
        assertTrue(V1PendingStops.waitingFor(oldChat))
        assertFalse(V1PendingStops.waitingFor(V1LocationKey(LocationAudienceKind.GROUP, 5L)))
        V1PendingStops.cancelPeer(peer)
        assertTrue(V1PendingStops.isEmpty())
    }
}
