package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailPeopleNearby
import io.github.nbjelanovic.otprotocol.MeshTrailPersonMark
import io.github.nbjelanovic.otprotocol.MeshTrailReplyToken
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * D-287: a chat is named by the other device's own name, which the two devices send each other inside the chat's
 * authenticated session; the board reports it in the chat read (OTDC 6). A device on older firmware sends none and
 * the chat keeps its Device ID.
 */
class V1DirectChatNameTest {
    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val scope = ByteArray(32) { (it + 0x41).toByte() }
    private val binding = CompanionDirectBinding(peer, scope)
    private val deviceIdName = "Chat with ${binding.peerCheckCode()}"

    private class Harness {
        var now = 1_000L
        val store = V1DirectChatStore { now }
        val sent = mutableListOf<Pair<UInt, CompanionDirectCommand>>()
        /** The chat name each received text was announced under. */
        val announced = mutableListOf<String>()
        private var next = 1u
        val session = BleDirectSession(store, { true }, { next++ }, { id, bytes ->
            sent += id to checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(bytes)); true
        }, {}, { chat, _ -> announced += chat.name })
        val last get() = sent.last()
        fun answer(payload: ByteArray) = assertTrue(session.receive(last.first, payload))
        /** Answers every queued read: [chat] in slot 0, nothing else, no blocked devices. */
        fun reads(chat: ByteArray) {
            while (session.waiting) {
                assertTrue(session.poll())
                when (val c = last.second) {
                    is CompanionDirectCommand.Read -> answer(if (c.slot == 0) chat else BleDirectSessionTest.readEmpty(c.slot))
                    is CompanionDirectCommand.ReadBlocked -> answer(BleDirectSessionTest.blocked(c.slot, null))
                    is CompanionDirectCommand.PollReceived ->
                        answer(header(8, CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY))
                    is CompanionDirectCommand.PollLocation ->
                        answer(header(8, CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY))
                    else -> error("unexpected $c")
                }
            }
        }
        /** The chat in slot 0 is read again (as every tenth poll does). */
        fun reread(chat: ByteArray) {
            assertTrue(session.submit(V1DirectAction.Refresh))
            reads(chat)
        }
        val chat get() = session.state().chats.single()
    }

    @Test
    fun aChatStartedWithAPersonNearbyAddsTheContactAsFromPeopleNearby() {
        // I-342: every chat was added to Contacts as "Added by code", also one started from Add a person.
        val h = Harness()
        h.store.elapsedMillis = { h.now }
        h.session.connected()
        h.store.nearbyStart()  // this phone's request to a person nearby was answered, or it accepted theirs
        h.reads(read(CompanionDirectState.READY, 5uL, "Ana"))
        assertEquals(MeshTrailContactSource.NEARBY, h.store.contacts.find(peer)?.source)
        assertEquals(0L, h.store.nearbyStartUntil, "used by the one contact it made")
    }

    @Test
    fun aNearbyStartLongAgoDoesNotMarkALaterCodeChat() {
        val h = Harness()
        h.store.elapsedMillis = { h.now }
        h.session.connected()
        h.store.nearbyStart()
        h.now += NEARBY_START_WINDOW_MILLIS
        h.reads(read(CompanionDirectState.READY, 5uL, "Ana"))
        assertEquals(MeshTrailContactSource.CODE, h.store.contacts.find(peer)?.source)
    }

    @Test
    fun aChatIsNamedByTheOtherDevicesOwnNameOnceItCame() {
        val h = Harness()
        h.session.connected()
        // Before the devices sent their names (or from a device that sends none): the Device ID, as before.
        h.reads(read(CompanionDirectState.READY, 5uL))
        assertEquals(deviceIdName, h.chat.name)
        assertNull(h.chat.deviceName)
        assertEquals("", h.store.contacts.find(peer)?.name)  // remembered by key
        // The board now holds the name the other device sent inside the session.
        h.reread(read(CompanionDirectState.READY, 5uL, "Ana"))
        assertEquals("Ana", h.chat.name)
        assertEquals("Ana", h.chat.deviceName)
        assertEquals("Ana", h.store.contacts.find(peer)?.name)
        assertEquals(MeshTrailContactSource.CODE, h.store.contacts.find(peer)?.source)
        // The board restarted and has none to report yet: the chat keeps its name.
        h.reread(read(CompanionDirectState.READY, 6uL))
        assertEquals("Ana", h.chat.name)
        assertEquals("Ana", h.chat.deviceName)
        // A received text is announced under that name.
        while (true) {
            assertTrue(h.session.poll())
            val c = h.last.second
            if (c is CompanionDirectCommand.PollReceived) { h.answer(text(6uL, 1u, "hi", 900u)); break }
            h.answer(when (c) {
                is CompanionDirectCommand.PollLocation ->
                    header(8, CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
                is CompanionDirectCommand.Read ->
                    if (c.slot == 0) read(CompanionDirectState.READY, 6uL) else BleDirectSessionTest.readEmpty(c.slot)
                else -> error("unexpected $c")
            })
        }
        assertEquals(listOf("Ana"), h.announced)
    }

    @Test
    fun aLaterDifferentNameIsTakenAndTheChatSaysSo() {
        val h = Harness()
        h.session.connected()
        h.reads(read(CompanionDirectState.READY, 5uL, "Ana"))
        assertEquals("Ana", h.chat.name)
        assertTrue(h.chat.names.isEmpty())  // the first name is no change
        // D-423: the device now calls itself something else: the chat and the contact follow, and the chat says so
        // once, however often the board reports it.
        h.reread(read(CompanionDirectState.READY, 5uL, "Bob"))
        h.reread(read(CompanionDirectState.READY, 5uL, "Bob"))
        assertEquals("Bob", h.chat.name)
        assertEquals("Bob", h.store.contacts.find(peer)?.name)
        assertEquals(listOf("Ana is now Bob"), h.chat.names.map(V1DirectChatRules::nameChanged))
        // It is no message: nothing unread, no notification.
        assertTrue(h.chat.messages.isEmpty())
        assertTrue(h.announced.isEmpty())
        // A board that restarted, or one on older firmware, reports no name: nothing changes.
        h.reread(read(CompanionDirectState.READY, 6uL))
        assertEquals("Bob", h.chat.name)
        assertEquals(1, h.chat.names.size)
    }

    @Test
    fun aDeviceOnOlderFirmwareKeepsItsDeviceId() {
        val h = Harness()
        h.session.connected()
        h.reads(read(CompanionDirectState.READY, 5uL))
        h.reread(read(CompanionDirectState.ACCEPTED, 0uL))
        h.reread(read(CompanionDirectState.READY, 7uL))
        assertEquals(deviceIdName, h.chat.name)
        assertNull(h.chat.deviceName)
        assertEquals("", h.store.contacts.find(peer)?.name)
    }

    @Test
    fun twoContactsMayShareANameAndTheWarningStaysForOtherDevices() {
        val h = Harness()
        val ana = ByteArray(32) { (it + 0x70).toByte() }
        h.store.contacts.remember(ana, "Ana", MeshTrailContactSource.QR)
        h.session.connected()
        // A second person called Ana (D-290: names are not unique; a nickname tells them apart).
        h.reads(read(CompanionDirectState.READY, 5uL, "Ana"))
        assertEquals("Ana", h.chat.name)
        assertEquals("Ana", h.store.contacts.find(peer)?.name)
        // Each is Known by its own key; a device that is not a contact using the name gets the warning.
        val contacts = h.store.contacts.all()
        assertEquals(MeshTrailPersonMark.Known("Ana"), MeshTrailPeopleNearby.mark(heard(peer, "Ana"), contacts))
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), MeshTrailPeopleNearby.mark(heard(ByteArray(32) { 3 }, "\u0410na"), contacts))
    }

    @Test
    fun aContactThatRenamesItselfToAnotherContactsNameStillGetsTheWarning() {
        val h = Harness()
        val ana = ByteArray(32) { (it + 0x70).toByte() }
        h.store.contacts.remember(ana, "Ana", MeshTrailContactSource.QR)
        h.session.connected()
        h.reads(read(CompanionDirectState.READY, 5uL, "Mallory"))
        assertEquals("Mallory", h.chat.name)
        // The device now calls itself Ana (D-423): it is never shown as plain "Ana", and the chat says what happened.
        h.reread(read(CompanionDirectState.READY, 5uL, "Ana"))
        assertEquals("Mallory (now Ana)", h.chat.name)
        assertEquals("Ana", h.store.contacts.find(peer)?.name)
        val line = h.chat.names.single()
        assertEquals("Mallory is now Ana", V1DirectChatRules.nameChanged(line))
        assertEquals("Ana", line.lookalike)
        assertEquals("Ana", V1ContactNames.lookalike(peer, h.store.contacts.all(), null))
        assertNull(V1ContactNames.lookalike(ana, h.store.contacts.all(), null), "the one who had the name first")
        // In Add a person it is not the device known as Ana.
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), MeshTrailPeopleNearby.mark(heard(peer, "Ana"), h.store.contacts.all()))
    }

    @Test
    fun aNameOutsideThePublicNameRulesIsNotTaken() {
        val model = V1DirectConversations({ 1L }, 1u)
        // The board never reports one; if a read did, the app does not show it.
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 5uL, binding, "A\u200Bna"))
        assertNull(model.conversations.single().deviceName)
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 5uL, binding, " Ana"))
        assertNull(model.conversations.single().deviceName)
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 5uL, binding, "Ana"))
        assertEquals("Ana", model.conversations.single().deviceName)
        // Another device in the slot never inherits it.
        val other = CompanionDirectBinding(ByteArray(32) { 9 }, scope)
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, 5uL, other))
        assertNull(model.conversations.single().deviceName)
    }

    @Test
    fun theNameRule() {
        val contact = { key: ByteArray, name: String -> MeshTrailContact(key, name, 1L, MeshTrailContactSource.CODE) }
        val other = ByteArray(32) { 9 }
        assertEquals(deviceIdName, V1DirectChatRules.name(binding))
        assertEquals(deviceIdName, V1DirectChatRules.name(binding, ""))
        assertEquals("Ana", V1DirectChatRules.name(binding, "Ana"))
        assertNull(V1DirectChatRules.peerName(binding, null, emptyList()))
        assertEquals("Ana", V1DirectChatRules.peerName(binding, "Ana", emptyList()))
        // The contact's name wins over what the device calls itself now.
        assertEquals("Ana", V1DirectChatRules.peerName(binding, "Bob", listOf(contact(peer, "Ana"))))
        assertEquals("Ana", V1DirectChatRules.peerName(binding, null, listOf(contact(peer, "Ana"))))
        // A contact remembered by key only: the device's name.
        assertEquals("Bob", V1DirectChatRules.peerName(binding, "Bob", listOf(contact(peer, ""))))
        // Names are not unique (D-290): another contact's name is still this device's own name.
        assertEquals("Ana", V1DirectChatRules.peerName(binding, "Ana", listOf(contact(other, "Ana"))))
        assertEquals("An\u0430", V1DirectChatRules.peerName(binding, "An\u0430", listOf(contact(other, "Ana"))))
    }

    @Test
    fun rememberFillsAnEmptyNameOnceAndNeverReplacesIt() {
        val memory = V1ContactMemory { 10L }
        val ana = ByteArray(32) { (it + 0x70).toByte() }
        val bob = ByteArray(32) { (it + 0x30).toByte() }
        assertTrue(memory.remember(ana, "", MeshTrailContactSource.CODE))
        assertTrue(memory.remember(ana, "Ana", MeshTrailContactSource.CODE))        // fills the empty name
        assertFalse(memory.remember(ana, "Ana", MeshTrailContactSource.CODE))       // nothing changes
        assertFalse(memory.remember(ana, "Anna", MeshTrailContactSource.CODE))      // a later name is takeName's
        assertEquals("Ana", memory.find(ana)?.name)
        // Another device with the same name keeps it too (D-290).
        assertTrue(memory.remember(bob, "Ana", MeshTrailContactSource.CODE))
        assertEquals("Ana", memory.find(bob)?.name)
        assertFalse(memory.remember(bob, "Bob", MeshTrailContactSource.CODE))
        assertEquals("Ana", memory.find(bob)?.name)
    }

    private fun heard(key: ByteArray, name: String): CompanionDirectResult.Heard {
        val probe = byteArrayOf(1, 2, 3, 4)
        val salt = ByteArray(8) { 5 }
        return CompanionDirectResult.Heard(0, 0, probe, salt, checkNotNull(MeshTrailReplyToken.of(key, probe, salt)), name)
    }

    // Board results (firmware OTDC v1 layout): read with the other device's name after the binding (D-287).
    private fun read(state: CompanionDirectState, generation: ULong, name: String? = null): ByteArray {
        val bytes = name?.encodeToByteArray() ?: ByteArray(0)
        return header(8 + 12 + 64 + bytes.size, CompanionDirectOperation.READ).also {
            it[8] = 0
            it[9] = state.wire.toByte()
            it[10] = bytes.size.toByte()
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong())
            peer.copyInto(it, 20)
            scope.copyInto(it, 52)
            bytes.copyInto(it, 84)
        }
    }

    private fun text(generation: ULong, id: UInt, body: String, senderId: UInt): ByteArray {
        val bytes = body.encodeToByteArray()
        return header(28 + bytes.size, CompanionDirectOperation.RECEIVED).also {
            ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putLong(12, generation.toLong()).putInt(20, id.toInt())
                .putInt(24, senderId.toInt())
            bytes.copyInto(it, 28)
        }
    }

    private companion object {
        fun header(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
    }
}
