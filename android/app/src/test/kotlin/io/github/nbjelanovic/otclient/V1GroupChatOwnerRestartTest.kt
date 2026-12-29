package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * I-209: with background connection off the connection owner closes when MeshTrail leaves the screen
 * and a new owner starts on return. A Need assistance the new owner reads must raise the banner and
 * the urgent notification, and texts already seen must not come back as unread.
 */
class V1GroupChatOwnerRestartTest {
    private val assistance = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)

    /** One connection owner's group session on [store]. */
    private class Owner(store: V1GroupChatStore) {
        val sent = mutableListOf<UInt>()
        val notified = mutableListOf<V1GroupChatMessage>()
        private var next = 1u
        val session = BleGroupMessageSession(store, isCurrent = { true }, allocate = { next++ },
            send = { exchange, _ -> sent += exchange; true }, changed = {}, onReceived = { notified += it },
            activeGroups = { emptyList() })

        fun read(reply: ByteArray) {
            session.poll()
            session.receive(sent.last(), CompanionGroupConfigurationCodec.decodeResult(reply))
        }
    }

    @Test fun needAssistanceReadByANewOwnerRaisesTheBannerAndTheNotification() {
        val store = V1GroupChatStore { 1_000L }
        val first = Owner(store)
        // The board already kept one text when the app first reached it: shown, not notified.
        first.read(message(serial = 1u, text = "test 1 from A"))
        first.read(message(serial = 1u, text = "test 1 from A"))
        first.read(header(status = 5))
        assertTrue(first.notified.isEmpty())
        // The person opened the conversation: everything so far is seen.
        val seen = mapOf(GROUP to store.messages.maxOf { it.id })

        // MeshTrail left the screen; the owner closed. A new owner shares the app's store.
        val second = Owner(store)
        second.read(message(serial = 2u, text = assistance))

        val help = checkNotNull(V1GroupChatUnread.pendingAssistance(store.messages, seen))
        assertEquals(assistance, help.text)
        assertEquals(listOf(help), second.notified)
        // The earlier, already seen text is not unread again.
        assertEquals(listOf(help), V1GroupChatUnread.unread(store.messages, seen))
    }

    @Test fun aStorePerOwnerWouldHideTheAlert() {
        // The fault I-209 saw: a fresh store restarts message numbers below the read mark and treats
        // the new owner's first texts as kept ones.
        val old = V1GroupChatStore { 1_000L }
        Owner(old).apply {
            read(message(serial = 1u, text = "test 1 from A"))
            read(message(serial = 1u, text = "test 1 from A"))
        }
        val seen = mapOf(GROUP to old.messages.maxOf { it.id } + 1)
        val fresh = V1GroupChatStore { 1_000L }
        val second = Owner(fresh)
        second.read(message(serial = 2u, text = assistance))
        second.read(message(serial = 2u, text = assistance))
        assertNull(V1GroupChatUnread.pendingAssistance(fresh.messages, seen))
        assertTrue(second.notified.isEmpty())
    }

    @Test fun theServiceUsesOneStoreForTheProcess() {
        assertSame(V1GroupChatStore.process, V1GroupChatStore.process)
    }

    private fun header(status: Int) = byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 11, status.toByte(), 0)

    private fun message(serial: UInt, text: String): ByteArray {
        val bytes = text.encodeToByteArray()
        val b = java.nio.ByteBuffer.allocate(39 + bytes.size).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        b.put(header(0)).putInt(BOOT.toInt()).putInt(serial.toInt()).putLong(GROUP.toLong())
        b.put(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8)).putInt(serial.toInt() + 10).put(0).put(0).put(bytes.size.toByte()).put(bytes)
        return b.array()
    }

    private companion object {
        const val BOOT = 7u
        const val GROUP = 5uL
    }
}
