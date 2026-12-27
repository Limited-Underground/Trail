package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactNames
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailPeopleNearby
import io.github.nbjelanovic.otprotocol.MeshTrailPersonMark
import io.github.nbjelanovic.otprotocol.MeshTrailReplyToken
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-423 (I-555): a contact takes its device's new name; the key stays the identity and nobody passes for another. */
class V1ChangedNameTest {
    private val a = ByteArray(32) { (it + 1).toByte() }
    private val b = ByteArray(32) { (it + 0x40).toByte() }
    private val chatA = CompanionDirectBinding(a, ByteArray(32) { 7 })
    private var now = 1_000L

    /** The contact file as the phone keeps it: written and read back as bytes. */
    private class Disk : V1ContactStorage {
        var bytes: ByteArray? = null
        override fun read() = bytes?.let(V1ContactCodec::decode) ?: V1ContactLoad.Empty
        override fun write(contacts: List<MeshTrailContact>): Boolean { bytes = V1ContactCodec.encode(contacts); return true }
        override fun keep() = true
    }

    private fun memory(disk: Disk = Disk()) = V1ContactMemory { now }.also { it.attach(disk) }
    private fun V1ContactMemory.add(key: ByteArray, name: String) = assertTrue(remember(key, name, MeshTrailContactSource.CODE))
    private fun V1ContactMemory.take(key: ByteArray, name: String, nickname: (ByteArray) -> String? = { null }): V1DirectNameLine? {
        var line: V1DirectNameLine? = null
        now += 1
        return if (takeName(key, name, nickname) { line = it }) line else null
    }
    private fun V1ContactMemory.shown(key: ByteArray, prefs: V1ContactPrefs? = null) = V1ContactNames.personName(key, all(), prefs)

    @Test
    fun aNewNameAndItsWarningSurviveARestart() {
        val disk = Disk()
        val first = memory(disk)
        first.add(a, "Board A")
        first.add(b, "Ana")
        assertEquals("Board A is now Megan", V1DirectChatRules.nameChanged(assertNotNull(first.take(a, "Megan"))))
        assertEquals("Megan", memory(disk).shown(a))
        assertEquals("Ana", assertNotNull(first.take(a, "\u0410NA")).lookalike)  // a Cyrillic A
        val later = memory(disk)
        assertEquals("Megan (now \u0410NA)", later.shown(a))
        assertEquals("Ana", V1ContactNames.lookalike(a, later.all(), null))
        assertEquals(first.all(), later.all())
        assertEquals("Ana", later.shown(b))
    }

    @Test
    fun aFileFromBeforeNameChangesReadsAsItWas() {
        val old = listOf(MeshTrailContact(a, "Board A", 5L, MeshTrailContactSource.QR))
        val text = V1ContactCodec.encode(old).toString(Charsets.US_ASCII)
        assertEquals(5, text.lines()[1].split('\t').size, "no new columns before a change")
        assertEquals(old, assertIs<V1ContactLoad.Loaded>(V1ContactCodec.decode(text.toByteArray())).contacts)
        // Broken change columns: that line alone is skipped.
        for (bad in listOf("\t\t1", "\tQQ==\t", "\tQQ==\tx", "\tQQ==,QQ==,QQ==,QQ==\t1")) {
            val load = assertIs<V1ContactLoad.Loaded>(V1ContactCodec.decode((text.trimEnd() + bad + "\n").toByteArray()))
            assertEquals(1, load.skipped, bad)
        }
    }

    @Test
    fun aFullContactListWhereEveryoneChangedNamesStillFits() {
        val long = "\u017D".repeat(22)  // 44 bytes, the most a device sends
        val change = io.github.nbjelanovic.otprotocol.MeshTrailNameChange(List(3) { long }, List(5) { 1_800_000_000_000L })
        val all = List(V1ContactMemory.MAX_CONTACTS) { i ->
            MeshTrailContact(ByteArray(32) { if (it == 0) (i + 1).toByte() else 9 }, long, 1_800_000_000_000L, MeshTrailContactSource.NEARBY, change)
        }
        assertTrue(V1ContactCodec.encode(all).size <= V1ContactCodec.MAX_BYTES)
    }

    @Test
    fun twoPeopleMayShareANameFromTheStartButNobodyChangesIntoAnother() {
        val m = memory()
        m.add(a, "David"); m.add(b, "David")
        assertEquals("David", m.shown(a)); assertEquals("David", m.shown(b))  // D-290
        m.take(a, "Dave")
        assertEquals("Dave", m.shown(a))
        // Back to the name the person knew this device by.
        assertNull(assertNotNull(m.take(a, "David")).lookalike)
        assertEquals("David", m.shown(a))
    }

    @Test
    fun aNameAnotherContactHadBeforeWarnsToo() {
        val m = memory()
        m.add(a, "Ana"); m.add(b, "Mallory")
        m.take(a, "Annie")
        // The person may still know Annie as Ana.
        assertEquals("Ana", assertNotNull(m.take(b, "Ana")).lookalike)
        assertEquals("Mallory (now Ana)", m.shown(b))
        assertEquals("Annie", m.shown(a))
        // The next, clear name is shown plainly; the borrowed one never counts as a name it was known by.
        assertNull(assertNotNull(m.take(b, "Mia")).lookalike)
        assertEquals("Mia", m.shown(b))
        assertEquals("Ana", assertNotNull(m.take(b, "Ana")).lookalike)
        assertEquals("Mia (now Ana)", m.shown(b))
    }

    @Test
    fun theFirstNameIsNeverForgottenHoweverOftenItChanges() {
        val m = memory()
        m.add(a, "Ana"); m.add(b, "Mallory")
        for (name in listOf("One", "Two", "Three", "Four", "Five")) assertNotNull(m.take(a, name))
        assertEquals("Ana", assertNotNull(m.take(b, "Ana")).lookalike)
    }

    @Test
    fun theFormThisAppShowsCannotBeBorrowed() {
        val m = memory()
        m.add(a, "Ana"); m.add(b, "Mallory")
        assertEquals("Ana", assertNotNull(m.take(b, "Ana (now Kim)")).lookalike)
        assertEquals("Mallory (now Ana (now Kim))", m.shown(b))
    }

    @Test
    fun aNicknameWinsIsKeptAndIsProtected() {
        val m = memory()
        val prefs = MemoryV1ContactPrefs()
        m.add(a, "Board A"); m.add(b, "Mallory")
        prefs.setNickname(a, "Mum")
        m.take(a, "Megan", prefs::nickname)
        assertEquals("Mum", m.shown(a, prefs))
        assertEquals("Mum", prefs.nickname(a))
        assertEquals("Megan", V1ContactNames.deviceName(a, m.all(), prefs))
        // Another device takes the nickname as its name: compared too.
        assertEquals("Mum", assertNotNull(m.take(b, "Mum", prefs::nickname)).lookalike)
        assertEquals("Mallory (now Mum)", m.shown(b, prefs))
        // With a nickname of its own there is nothing to mistake.
        prefs.setNickname(b, "Neighbour")
        assertEquals("Neighbour", m.shown(b, prefs))
        assertNull(V1ContactNames.lookalike(b, m.all(), prefs))
    }

    @Test
    fun onlyFiveChangesADayAreTakenAndTheNewestComesLater() {
        val m = memory()
        m.add(a, "Name 0")
        for (i in 1..MeshTrailContactNames.PER_DAY) assertNotNull(m.take(a, "Name $i"))
        assertNull(m.take(a, "Name 6"))
        assertNull(m.take(a, "Name 7"))
        assertEquals("Name 5", m.shown(a))
        now += MeshTrailContactNames.DAY_MILLIS
        assertEquals("Name 5 is now Name 7", V1DirectChatRules.nameChanged(assertNotNull(m.take(a, "Name 7"))))
        // A clock set back never locks the name for good.
        now -= 40 * MeshTrailContactNames.DAY_MILLIS
        assertNotNull(m.take(a, "Name 8"))
    }

    @Test
    fun noNameAndTheSameNameChangeNothing() {
        val m = memory()
        m.add(a, "Board A")
        assertNull(m.take(a, ""))
        assertNull(m.take(a, "Board A"))
        assertNull(m.take(b, "Nobody"))
        assertNull(m.all().single().change)
    }

    @Test
    fun addAPersonWarnsAboutAContactThatTookAnothersName() {
        val m = memory()
        m.add(a, "Mallory"); m.add(b, "Ana")
        m.take(a, "Ana")
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), MeshTrailPeopleNearby.mark(heard(a, "Ana"), m.all()))
        assertEquals(MeshTrailPersonMark.Known("Ana"), MeshTrailPeopleNearby.mark(heard(b, "Ana"), m.all()))
        // A stranger with a name a contact had before.
        m.take(b, "Annie")
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), MeshTrailPeopleNearby.mark(heard(ByteArray(32) { 3 }, "Ana"), m.all()))
        assertEquals(MeshTrailPersonMark.Known("Annie"), MeshTrailPeopleNearby.mark(heard(b, "Annie"), m.all()))
    }

    private class ChatDisk(var kept: V1DirectChatSnapshot = V1DirectChatSnapshot()) : V1DirectChatStorage {
        override fun load() = V1DirectChatLoad.Found(kept)
        override fun save(snapshot: V1DirectChatSnapshot): Boolean {
            kept = checkNotNull(V1DirectChatSnapshotCodec.decode(checkNotNull(V1DirectChatSnapshotCodec.encode(snapshot))))
            return true
        }
        override fun keepAside() = true
    }

    private fun model(disk: ChatDisk) = V1DirectConversations({ now }, 1u).also { it.attach(disk) }
    private fun V1DirectConversations.lists(chat: CompanionDirectBinding?, state: CompanionDirectState = CompanionDirectState.READY) {
        for (slot in 0 until 8) onResult(CompanionDirectResult.Conversation(slot,
            if (slot == 0 && chat != null) state else CompanionDirectState.EMPTY,
            if (slot == 0 && chat != null) 5uL else 0uL, chat.takeIf { slot == 0 }))
    }

    @Test
    fun theLineStaysWithTheChatAcrossARestartAndNewKeysAndGoesWithIt() {
        val disk = ChatDisk()
        val line = V1DirectNameLine("Board A", "Megan", 1_000L)
        val warned = V1DirectNameLine("Megan", "Ana", 1_001L, "Ana")
        model(disk).run {
            lists(chatA)
            nameChanged(chatA, line)
            nameChanged(chatA, line)  // the app stopped before the contact was saved: said once
            nameChanged(chatA, warned)
            assertEquals(listOf(line, warned), names(chatA))
        }
        val again = CompanionDirectBinding(a, ByteArray(32) { 8 })
        model(disk).run {
            lists(chatA)
            assertEquals(listOf(line, warned), names(chatA))
            // Started again with the same device, under new keys.
            lists(null)
            lists(again)
            assertEquals(listOf(line, warned), names(again))
            // The person ends the chat: its lines go with its texts.
            end(again)
            lists(null)
            assertTrue(names(again).isEmpty())
        }
        assertTrue(disk.kept.chats.all { it.names.isEmpty() })
    }

    @Test
    fun aChatNeverKeepsMoreThanTwentyNameLines() {
        val model = model(ChatDisk())
        model.lists(chatA)
        for (i in 1..50) model.nameChanged(chatA, V1DirectNameLine("N$i", "N${i + 1}", i.toLong()))
        assertEquals(DIRECT_NAME_LINES, model.names(chatA).size)
        assertEquals("N51", model.names(chatA).last().new)
    }

    @Test
    fun filesWithoutNameLinesStayAsEarlierAppsWroteThem() {
        val text = V1DirectMessage(1u, false, "hi", null, 5L, senderId = 9u)
        val hex = { it: ByteArray -> it.joinToString("") { b -> "%02x".format(b) } }
        val chat = V1DirectSavedChat(hex(a), hex(chatA.scope), listOf(text))
        val plain = checkNotNull(V1DirectChatSnapshotCodec.encode(V1DirectChatSnapshot(1u, listOf(chat))))
        assertEquals(1, plain[0].toInt())
        val named = V1DirectChatSnapshot(1u, listOf(chat.copy(names = listOf(V1DirectNameLine("A", "B", 6L, "C")))))
        val bytes = checkNotNull(V1DirectChatSnapshotCodec.encode(named))
        assertEquals(2, bytes[0].toInt())
        assertEquals(named, V1DirectChatSnapshotCodec.decode(bytes))
        assertNull(V1DirectChatSnapshotCodec.decode(bytes.copyOf(bytes.size - 1)))
    }

    @Test
    fun theLineSitsWhereTheChangeHappened() {
        val texts = listOf(1L, 5L).map { V1DirectMessage(it.toUInt(), false, "t$it", null, it) }
        val rows = V1DirectChatRules.history(texts, listOf(V1DirectNameLine("A", "B", 3L), V1DirectNameLine("B", "C", 9L)))
        assertEquals(listOf(1L, 3L, 5L, 9L), rows.map { it.atMillis })
        assertFalse(rows[1] is V1DirectHistoryItem.Text)
        assertEquals(1, V1DirectChatRules.history(emptyList(), listOf(V1DirectNameLine("A", "B", 3L))).size)
    }

    private fun heard(key: ByteArray, name: String): CompanionDirectResult.Heard {
        val probe = byteArrayOf(1, 2, 3, 4)
        val salt = ByteArray(8) { 5 }
        return CompanionDirectResult.Heard(0, 0, probe, salt, checkNotNull(MeshTrailReplyToken.of(key, probe, salt)), name)
    }
}
