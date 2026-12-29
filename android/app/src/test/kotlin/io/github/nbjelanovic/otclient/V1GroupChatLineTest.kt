package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.getUnclippedBoundsInRoot
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import kotlinx.coroutines.flow.MutableStateFlow
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** I-598, D-493: who joined and left, told in the group chat. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1GroupChatLineTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private class Disk : V1GroupChatStorage {
        var bytes: ByteArray? = null
        override fun load() = bytes?.let { V1GroupChatLoad.Found(checkNotNull(V1GroupChatSnapshotCodec.decode(it))) }
            ?: V1GroupChatLoad.Found(V1GroupChatSnapshot())
        override fun save(snapshot: V1GroupChatSnapshot): Boolean {
            bytes = V1GroupChatSnapshotCodec.encode(snapshot)
            return bytes != null
        }
        override fun keepAside() = false
    }

    /** One run of the app; the members the phone keeps are in [kept], as [V1GroupNameStore] holds them. */
    private class Run(val disk: Disk, val kept: MutableMap<ULong, List<V1BoardGroupMember>>) {
        val store = V1GroupChatStore { 1_000_000L }.also { it.attach(disk, MutableStateFlow(emptyMap())) }

        fun listed(vararg groups: V1BoardGroupSummary, keep: Boolean = true) {
            store.groupsListed(groups.toList()) { kept[it].orEmpty() }
            if (keep) groups.forEach { kept[it.groupId] = it.members }
        }
        fun text(number: UInt) {
            if (store.boot == null) store.restarted(7u)
            assertNotNull(store.received(7u, number, G, MEGAN.senderTag, number, "Text $number", 0, false))
        }
        fun told() = store.lines.map { "${it.kind} ${it.name}".trim() }
    }

    private val disk = Disk()
    private val kept = mutableMapOf<ULong, List<V1BoardGroupMember>>()
    private fun run() = Run(disk, kept)

    @Test fun joiningAndLeavingAreToldOnceInTheirPlaceAndStayAfterARestart() {
        val run = run()
        run.listed(group(1u, ANA, SAM))
        assertTrue("a group read for the first time tells nothing", run.told().isEmpty())
        run.text(1u)
        run.listed(group(2u, ANA, SAM, MEGAN))
        run.listed(group(2u, ANA, SAM, MEGAN))
        run.text(2u)
        run.listed(group(3u, ANA, SAM))
        assertEquals(listOf("JOINED Megan", "LEFT Megan"), run.told())
        val order = (run.store.messages.map { it.id to it.text } + run.store.lines.map { it.id to it.kind.name }).sortedBy { it.first }
        assertEquals(listOf("Text 1", "JOINED", "Text 2", "LEFT"), order.map { it.second })

        val next = run()
        next.listed(group(3u, ANA, SAM))
        assertEquals(listOf("JOINED Megan", "LEFT Megan"), next.told())
        assertEquals(run.store.lines.map { it.id to it.atMillis }, next.store.lines.map { it.id to it.atMillis })
        next.text(3u)
        assertTrue(next.store.messages.last().id > next.store.lines.last().id)
        // Joined once more: a new change.
        next.listed(group(4u, ANA, SAM, MEGAN))
        assertEquals("JOINED Megan", next.told().last())
    }

    @Test fun aChangeWhileTheAppWasClosedIsToldOnceEvenIfTheNewListWasNotKept() {
        run().listed(group(1u, ANA, SAM))
        // The app stops after the line was saved and before the new list was.
        run().listed(group(2u, ANA, SAM, MEGAN), keep = false)
        val next = run()
        next.listed(group(2u, ANA, SAM, MEGAN))
        assertEquals(listOf("JOINED Megan"), next.told())
    }

    @Test fun onlyThisPhonesOwnJoinIsToldForANewGroup() {
        val run = run()
        run.listed()
        // Created here: nobody else is in it yet.
        run.listed(group(1u, ANA, id = 9uL))
        assertTrue(run.told().isEmpty())
        run.listed(group(1u, ANA, id = 9uL), group(5u, ANA, SAM, MEGAN))
        assertEquals(listOf("YOU_JOINED"), run.told())
        assertEquals(G, run.store.lines.single().groupId)
        run.listed(group(1u, ANA, id = 9uL), group(5u, ANA, SAM, MEGAN))
        assertEquals(1, run.told().size)
        // Out of the group and in again: the others' changes meanwhile are not told.
        run.text(1u)
        run.store.groupCleared(G)
        run.listed(group(1u, ANA, id = 9uL), group(8u, ANA, SAM))
        assertEquals(listOf("YOU_JOINED", "YOU_JOINED"), run.told())
    }

    @Test fun linesAreNeitherUnreadNorPartOfTheQueueAndGoWithTheChat() {
        val run = run()
        run.listed(group(1u, ANA, SAM))
        run.listed(group(2u, ANA, SAM, MEGAN))
        assertTrue(V1GroupChatUnread.unread(run.store.messages, emptyMap()).isEmpty())
        assertTrue(run.store.messages.isEmpty())
        // The group is gone and nobody wrote in it: nothing is left to show.
        run.store.groupCleared(G)
        assertTrue(run.told().isEmpty())
        run.listed(group(3u, ANA, SAM, MEGAN))
        run.text(1u)
        run.store.groupCleared(G)
        assertEquals("an old chat keeps its lines", 1, run.told().size)
        assertTrue(run.store.delete(G))
        assertTrue(run.told().isEmpty() && run().told().isEmpty())
    }

    @Test fun anotherDeviceStartsWithoutLines() {
        val run = run()
        run.listed(group(1u, ANA, SAM)); run.listed(group(2u, ANA, SAM, MEGAN))
        run.store.newBoard()
        assertTrue(run.told().isEmpty() && run().told().isEmpty())
        run.listed(group(6u, ANA, SAM, MEGAN))
        assertTrue(run.told().isEmpty())
    }

    @Test fun theFileKeepsItsOldFormWithoutLinesAndRefusesBadOnes() {
        val text = V1GroupChatMessage(1, G, true, MEGAN.senderTag, "Hi", 5L, 1u)
        assertEquals(1, checkNotNull(V1GroupChatSnapshotCodec.encode(V1GroupChatSnapshot(2, listOf(text))))[0].toInt())
        val line = V1GroupChatLine(2, G, V1GroupLineKind.JOINED, "Zoë", MEGAN.senderTag, 4u, 6L)
        val bytes = checkNotNull(V1GroupChatSnapshotCodec.encode(V1GroupChatSnapshot(3, listOf(text), lines = listOf(line))))
        assertEquals(4, bytes[0].toInt())
        val read = checkNotNull(V1GroupChatSnapshotCodec.decode(bytes)).lines.single()
        assertEquals(listOf(2L, G, V1GroupLineKind.JOINED, "Zoë", MEGAN.senderTag, 4u, 6L),
            listOf(read.id, read.groupId, read.kind, read.name, read.tag, read.version, read.atMillis))
        for (cut in 0 until bytes.size) assertNull(V1GroupChatSnapshotCodec.decode(bytes.copyOf(cut)))
        assertNull(V1GroupChatSnapshotCodec.encode(V1GroupChatSnapshot(2, lines = listOf(line))))
        val own = V1GroupChatLine(1, G, V1GroupLineKind.YOU_JOINED, "", MEGAN.senderTag, 4u, 6L)
        assertNull(V1GroupChatSnapshotCodec.encode(V1GroupChatSnapshot(2, lines = listOf(own))))
        val many = List(V1GroupChatSnapshotCodec.LINE_LIMIT) {
            V1GroupChatLine(it + 1L, G, V1GroupLineKind.LEFT, "x".repeat(128), MEGAN.senderTag, 1u, 1L) }
        assertNotNull(V1GroupChatSnapshotCodec.decode(checkNotNull(V1GroupChatSnapshotCodec.encode(V1GroupChatSnapshot(500, lines = many)))))
    }

    @Test fun theChatShowsThemBetweenTheMessages() {
        fun text(id: Long, text: String) = V1GroupChatMessage(id, G, true, MEGAN.senderTag, text, 0L, id.toUInt())
        fun line(id: Long, kind: V1GroupLineKind, name: String = "", group: ULong = G) =
            V1GroupChatLine(id, group, kind, name, "", 1u, 0L)
        val chat = V1GroupChatState(available = true, messages = listOf(text(2, "First"), text(4, "Second")), lines = listOf(
            line(1, V1GroupLineKind.YOU_JOINED), line(3, V1GroupLineKind.JOINED, "Megan"),
            line(5, V1GroupLineKind.LEFT), line(6, V1GroupLineKind.LEFT, "Paul", group = 9uL)))
        compose.setContent {
            MaterialTheme {
                V1GroupConversationScreen(V1GroupConversationEntry(G, "Trail group", group(1u, ANA, SAM), administrator = false), chat,
                    onBack = {}, nowMillis = { 0L }, choices = emptyList(), templatesReadable = true, onCustomize = {},
                    draft = "", onDraftChange = {}, onSend = { true })
            }
        }
        val tops = listOf("You joined the group", "First", "Megan joined the group", "Second", "Someone left the group")
            .map { compose.onNodeWithText(it).getUnclippedBoundsInRoot().top.value }
        assertEquals(tops.sorted(), tops)
        compose.onNodeWithText("Paul left the group").assertDoesNotExist()
    }

    private companion object {
        const val G = 5uL
        val ANA = V1BoardGroupMember("Ana", true, "a1".repeat(8))
        val SAM = V1BoardGroupMember("Sam", false, "b2".repeat(8))
        val MEGAN = V1BoardGroupMember("Megan", false, "c3".repeat(8))
        fun group(version: UInt, vararg members: V1BoardGroupMember, id: ULong = G) =
            V1BoardGroupSummary(0, id, version, 0, members.toList(), distrusted = false)
    }
}
