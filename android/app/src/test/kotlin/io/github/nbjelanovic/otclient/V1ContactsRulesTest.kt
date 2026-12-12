package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailDeviceId
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** I-336, I-337 (D-285, D-289, D-290): Contacts rows, Remove, mute and names. Host only; no phone or device. */
class V1ContactsRulesTest {
    private fun key(seed: Int) = ByteArray(32) { (seed + it).toByte() }
    private fun contact(seed: Int, name: String) = MeshTrailContact(key(seed), name, 1_000L + seed,
        MeshTrailContactSource.CODE)
    private fun chat(seed: Int, scope: Int = 0x41) = V1DirectChatEntry(
        V1DirectConversation(0, CompanionDirectState.READY, 3uL, CompanionDirectBinding(key(seed), ByteArray(32) { (scope + it).toByte() })),
        emptyList())

    @Test fun contactsAreListedByNameWithBlockedDevicesAtTheBottom() {
        val contacts = listOf(contact(30, "Marko"), contact(10, "ana"), contact(20, "Jovana"), contact(40, ""), contact(50, "Luka"))
        val blocked = listOf(V1DirectBlockedPeer(0, key(50)), V1DirectBlockedPeer(1, key(90)))
        val (people, blockedRows) = V1ContactsRules.rows(contacts, listOf(chat(30)), blocked, MemoryV1ContactPrefs())
        // A device with no name yet comes last, shown by its device ID.
        assertEquals(listOf("ana", "Jovana", "Marko", MeshTrailDeviceId.of(key(40))), people.map { it.title })
        assertEquals(listOf(V1ContactsText.NO_CHAT, V1ContactsText.NO_CHAT, V1ContactsText.CHAT_OPEN, V1ContactsText.NO_CHAT),
            people.map { it.line })
        // D-285 item 4: blocked at the bottom, the contact by name, a device blocked before any chat by its ID.
        assertEquals(listOf("Luka", MeshTrailDeviceId.of(key(90))), blockedRows.map { it.title })
        assertEquals(listOf(V1ContactsText.BLOCKED, V1ContactsText.BLOCKED_BEFORE_CHAT), blockedRows.map { it.line })
        assertNull(blockedRows[1].contact)
    }

    @Test fun twoContactsWithTheSameNameAreBothListedPlainly() {
        // D-290: names are not unique; no lookalike warning between two contacts. The nickname tells them apart.
        val prefs = MemoryV1ContactPrefs()
        val contacts = listOf(contact(10, "David"), contact(20, "David"))
        assertTrue(prefs.setNickname(key(20), "  David (bike) "))
        val (people, _) = V1ContactsRules.rows(contacts, emptyList(), emptyList(), prefs)
        assertEquals(listOf("David", "David (bike)"), people.map { it.title })
        assertEquals("David", V1ContactNames.deviceName(key(20), contacts))
    }

    @Test fun aChatIsNamedInOneOrderEverywhere() {
        // Nickname (D-290), then the contact memory's name, then the name the board reports now (D-287), then the
        // Device ID: the same in the title, Messages, Contacts and notifications.
        val prefs = MemoryV1ContactPrefs()
        val contacts = listOf(contact(20, "David"))
        fun named(seed: Int, reported: String?) = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 3uL,
            CompanionDirectBinding(key(seed), ByteArray(32) { (0x41 + it).toByte() }), reported), emptyList())
        assertEquals("David", V1ContactNames.chatTitle(named(20, "Dave"), contacts, prefs))
        assertEquals("Dave", V1ContactNames.deviceNameOf(named(70, "Dave"), contacts))
        assertEquals("Dave", V1ContactNames.chatTitle(named(70, "Dave"), contacts, prefs))
        assertEquals("Chat with ${MeshTrailDeviceId.of(key(70))}", V1ContactNames.chatTitle(named(70, null), contacts, prefs))
        assertNull(V1ContactNames.chatName(named(70, null), contacts, prefs))
        prefs.setNickname(key(20), "David (bike)")
        assertEquals("David (bike)", V1ContactNames.chatTitle(named(20, "Dave"), contacts, prefs))
        assertEquals("David", V1ContactNames.deviceNameOf(named(20, "Dave"), contacts))
        val (people, _) = V1ContactsRules.rows(contacts, listOf(named(20, "Dave"), named(70, "Dave")), emptyList(), prefs)
        assertEquals(listOf("David (bike)"), people.map { it.title })
    }

    @Test fun removeIsRefusedWhileAChatIsOpen() {
        // D-285 item 8: Remove from contacts only with no open chat.
        val book = MemoryV1ContactBook(listOf(contact(10, "Ana"), contact(20, "Marko")))
        val prefs = MemoryV1ContactPrefs()
        prefs.setNickname(key(10), "Ana K")
        assertFalse(V1ContactsRules.canRemove(key(10), listOf(chat(10))))
        assertFalse(V1ContactsRules.remove(key(10), listOf(chat(10)), book, prefs))
        assertEquals(2, book.contacts().size)
        assertEquals("Ana K", prefs.nickname(key(10)))
        // With the chat ended it goes, and its nickname with it; the other contact stays.
        assertTrue(V1ContactsRules.remove(key(10), emptyList(), book, prefs))
        assertEquals(listOf("Marko"), book.contacts().map { it.name })
        assertNull(prefs.nickname(key(10)))
        assertFalse(V1ContactsRules.remove(key(10), emptyList(), book, prefs))
    }

    @Test fun theContactMemoryForgetsOnlyTheRemovedDevice() {
        val stored = mutableListOf<List<MeshTrailContact>>()
        val memory = V1ContactMemory { 5L }
        memory.attach(object : V1ContactStorage {
            override fun read() = V1ContactLoad.Empty
            override fun write(contacts: List<MeshTrailContact>) = stored.add(contacts)
            override fun keep() = true
        })
        memory.remember(key(1), "Ana", MeshTrailContactSource.CODE)
        memory.remember(key(2), "Marko", MeshTrailContactSource.QR)
        assertTrue(memory.remove(key(1)))
        assertEquals(listOf("Marko"), memory.all().map { it.name })
        assertEquals(listOf("Marko"), stored.last().map { it.name })
        assertFalse(memory.remove(key(1)))
    }

    @Test fun muteKeepsNeedAssistance() {
        // D-285 item 7: a muted chat posts nothing, except Need assistance.
        assertTrue(V1ChatMute.notifies(urgent = true, muted = true))
        assertFalse(V1ChatMute.notifies(urgent = false, muted = true))
        assertTrue(V1ChatMute.notifies(urgent = false, muted = false))
    }

    @Test fun muteBelongsToOneChat() {
        val prefs = MemoryV1ContactPrefs()
        val first = chat(10, scope = 0x41).binding
        val later = chat(10, scope = 0x51).binding
        prefs.setMuted(first, true)
        assertTrue(prefs.muted(first))
        // A new chat with the same device starts with notifications on.
        assertFalse(prefs.muted(later))
        prefs.forget(key(10))
        assertFalse(prefs.muted(first))
    }

    @Test fun nicknamesAreCheckedLikeNames() {
        assertNull(V1ContactPrefsRules.clean("   "))
        assertNull(V1ContactPrefsRules.clean("Ana\u0007"))
        assertEquals("Ana", V1ContactPrefsRules.clean(" Ana "))
        assertEquals(32, V1ContactPrefsRules.limit("x".repeat(40)).length)
        assertEquals("AnaB", V1ContactPrefsRules.limit("Ana\nB"))
        val prefs = MemoryV1ContactPrefs()
        assertFalse(prefs.setNickname(key(1), "Bad\u0001"))
        assertTrue(prefs.setNickname(key(1), "Ana"))
        assertTrue(prefs.setNickname(key(1), ""))
        assertNull(prefs.nickname(key(1)))
    }

    @Test fun theChatTitleLineSaysWhoShares() {
        assertEquals("You and Ana share location", V1DirectLocationRules.titleLine("Ana", mine = true, theirs = true))
        assertEquals("Ana shares location", V1DirectLocationRules.titleLine("Ana", mine = false, theirs = true))
        assertEquals("You share your location", V1DirectLocationRules.titleLine("Ana", mine = true, theirs = false))
        assertEquals("They share location", V1DirectLocationRules.titleLine(null, mine = false, theirs = true))
        assertNull(V1DirectLocationRules.titleLine("Ana", mine = false, theirs = false))
    }

    @Test fun theInitialIsOneLetter() {
        assertEquals("A", V1ContactNames.initial(" ana"))
        assertEquals("Š", V1ContactNames.initial("šime"))
        assertEquals("?", V1ContactNames.initial(" "))
    }
}
