package io.github.nbjelanovic.otclient

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailDeviceId

internal object V1ContactsText {
    const val TITLE = "Contacts"
    const val INTRO = "People your device has had a chat with. Kept on this phone only."
    const val EMPTY = "No contacts yet. People you have a chat with are added here."
    const val BLOCKED = "Blocked"
    const val CHAT_OPEN = "Known, chat open"
    const val NO_CHAT = "Known, no chat"
    /** I-538: the chat has ended; one of the two still shares location. */
    const val STILL_SHARING = "Known, no chat. Location still shared"
    const val BLOCKED_BEFORE_CHAT = "Blocked before a chat started"
}

/** One row of Contacts: a remembered device, a blocked one, or both. */
internal class V1ContactRow(
    peer: ByteArray,
    /** The nickname or the device's own name; null when neither is known (the device ID is shown). */
    val personName: String?,
    val deviceId: String,
    val contact: MeshTrailContact?,
    val chat: V1DirectChatEntry?,
    val blocked: V1DirectBlockedPeer?,
    /** I-538: the ended chat with them whose location sharing goes on. */
    val ended: V1DirectChatEntry? = null,
    /** D-423: the contact this one looks like since its device changed its name; null: none. */
    val lookalike: String? = null,
) {
    private val key = peer.copyOf()
    val peer: ByteArray get() = key.copyOf()
    /** The same short tag a chat is keyed by; what the screen keeps to find the row again. */
    val tag: String get() = V1DirectChatRules.tag(key)
    val title: String get() = personName ?: deviceId
    val line: String get() = when {
        blocked != null -> if (contact == null) V1ContactsText.BLOCKED_BEFORE_CHAT else V1ContactsText.BLOCKED
        chat != null -> V1ContactsText.CHAT_OPEN
        ended != null -> V1ContactsText.STILL_SHARING
        else -> V1ContactsText.NO_CHAT
    }
    override fun toString() = "V1ContactRow(contact=${contact != null}, chat=${chat != null}, blocked=${blocked != null})"
}

/** I-336 (D-285 items 3, 4, 8): who is listed in Contacts, in which order, and when Remove is allowed. */
internal object V1ContactsRules {
    /**
     * Every contact the phone remembers ([V1ContactMemory.all]), by name; then the blocked devices at the bottom,
     * contacts or not (D-285 item 4). Everyone listed has had a chat with this phone, so two may share a name without
     * a warning (D-290); one that changed its name to look like another gets it (D-423).
     */
    fun rows(
        contacts: List<MeshTrailContact>,
        chats: List<V1DirectChatEntry>,
        blocked: List<V1DirectBlockedPeer>,
        prefs: V1ContactPrefs?,
        endedSharing: List<V1DirectChatEntry> = emptyList(),
    ): Pair<List<V1ContactRow>, List<V1ContactRow>> {
        fun blockOf(peer: ByteArray) = blocked.firstOrNull { it.peer.contentEquals(peer) }
        fun chatOf(peer: ByteArray) = chats.firstOrNull { it.binding.peer.contentEquals(peer) }
        fun row(peer: ByteArray, contact: MeshTrailContact?): V1ContactRow {
            val chat = chatOf(peer)
            // The same name the chat shows (nickname, contact memory, the reported name), else the Device ID.
            val name = chat?.let { V1ContactNames.chatName(it, contacts, prefs) } ?: V1ContactNames.personName(peer, contacts, prefs)
            return V1ContactRow(peer, name, MeshTrailDeviceId.of(peer).orEmpty(), contact, chat, blockOf(peer),
                endedSharing.firstOrNull { it.binding.peer.contentEquals(peer) },
                V1ContactNames.lookalike(peer, contacts, prefs))
        }
        val people = contacts.map { row(it.key, it) }
        val byName = compareBy<V1ContactRow>({ it.personName == null }, { it.title.lowercase() }, { it.deviceId })
        val shown = people.filter { it.blocked == null }.sortedWith(byName)
        val blockedRows = people.filter { it.blocked != null } +
            blocked.filter { peer -> contacts.none { it.sameKey(peer.peer) } }.map { row(it.peer, null) }
        return shown to blockedRows.sortedWith(byName)
    }

    /** D-285 item 8: Remove from contacts only while this phone has no chat with that device. */
    fun canRemove(peer: ByteArray, chats: List<V1DirectChatEntry>): Boolean =
        chats.none { it.binding.peer.contentEquals(peer) }

    /** Removes the contact, its nickname and its mutes; refused (false) while a chat with it is open. */
    fun remove(peer: ByteArray, chats: List<V1DirectChatEntry>, book: V1ContactBook, prefs: V1ContactPrefs): Boolean {
        if (!canRemove(peer, chats)) return false
        val removed = book.remove(peer)
        prefs.forget(peer)
        return removed
    }
}

/**
 * I-336: Contacts, from the Messages title bar (D-285 item 3). Tapping a person opens their page: Chat options when
 * a chat is open, otherwise the contact page. Blocked devices sit at the bottom with a clear mark (D-285 item 4).
 */
@Composable
internal fun V1ContactsScreen(
    people: List<V1ContactRow>,
    blocked: List<V1ContactRow>,
    onOpen: (V1ContactRow) -> Unit,
    onBack: () -> Unit,
) {
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)) {
        V1PageHeader(V1ContactsText.TITLE, stringResource(R.string.back_label_messages), onBack) // Visual Batch 2 item 2.10 (D-349)
        Text(V1ContactsText.INTRO, color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (people.isEmpty() && blocked.isEmpty()) Text(V1ContactsText.EMPTY)
        if (people.isNotEmpty()) Column(Modifier.fillMaxWidth()) {
            people.forEachIndexed { i, row ->
                if (i > 0) HorizontalDivider()
                ContactRow(row) { onOpen(row) }
            }
        }
        if (blocked.isNotEmpty()) {
            Text(V1ContactsText.BLOCKED, style = MaterialTheme.typography.titleSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.semantics { heading() })
            Column(Modifier.fillMaxWidth()) {
                blocked.forEachIndexed { i, row ->
                    if (i > 0) HorizontalDivider()
                    ContactRow(row) { onOpen(row) }
                }
            }
        }
    }
}

@Composable
private fun ContactRow(row: V1ContactRow, onClick: () -> Unit) {
    val blocked = row.blocked != null
    Row(Modifier.fillMaxWidth().heightIn(min = 64.dp).clickable(role = Role.Button, onClick = onClick)
        .padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(16.dp)) {
        V1PersonMark(row.personName, blocked)
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            if (row.personName != null) {
                Text(row.personName, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
            } else {
                val look = LocalMeshTrailLook.current
                Text(row.deviceId, style = MaterialTheme.typography.titleMedium, fontFamily = look.monoFamily,
                    fontWeight = look.monoWeight)
            }
            row.lookalike?.let { V1LookalikeWarning(it) }
            Text(row.line, style = MaterialTheme.typography.bodySmall,
                color = if (blocked) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant,
                fontWeight = if (blocked) FontWeight.SemiBold else null)
        }
        Text("›", style = MaterialTheme.typography.titleLarge)
    }
}
