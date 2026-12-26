package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Card
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailDeviceId
import kotlinx.coroutines.delay

/** I-538: whom this phone shares its location with, and Stop for each of them. */
internal object V1SharingText {
    const val TITLE = "Location sharing"
    const val INTRO = "People who see your location. It stays on until you stop it, also after a chat ends."
    const val EMPTY = "You don't share your location with anyone in a chat."
    const val GROUPS = "Sharing in a group is turned on and off on the group's page."
    const val STOP = "Stop"
    fun stopFor(name: String) = "Stop sharing with $name"
    const val IN_CHAT = "Chat open"
    const val CHAT_ENDED = "Chat ended, still sharing"
    /** Remembered by this phone (D-346) with no chat on the device now: nothing is sent until there is one. */
    const val NEXT_CHAT = "Starts again with your next chat"
    const val STOPPING = "Not stopped yet. It stops as soon as your device takes it."
    const val STOPPING_OFFLINE = "Not stopped yet. It stops as soon as your device is connected."
    const val NOT_CONNECTED = "Your device isn't connected. It may still be sharing."
    /** On the page of a contact whose chat has ended. */
    const val AFTER_END = "Your chat has ended. Location sharing goes on until it is stopped."

    /** People with whom sharing only starts again in a next chat are not said to see the location now. */
    fun banner(people: List<V1SharedPerson>): String {
        val now = people.filter { it.sharing != V1PersonSharing.NEXT_CHAT }
        val names = now.ifEmpty { people }
        val who = when (names.size) {
            1 -> names[0].name
            2 -> "${names[0].name} and ${names[1].name}"
            else -> "${names.size} people"
        }
        return if (now.isEmpty()) "Location sharing with $who starts again with your next chat"
            else "You share your location with $who"
    }
}

internal enum class V1PersonSharing { ON, STOPPING, NEXT_CHAT }

/** One person this phone shares with. [chat]: the chat, or the ended one, on the device; null: none known now. */
internal class V1SharedPerson(
    peer: ByteArray,
    val name: String,
    val chat: CompanionDirectBinding?,
    val ended: Boolean,
    val sharing: V1PersonSharing,
) {
    private val key = peer.copyOf()
    val peer: ByteArray get() = key.copyOf()
    val tag: String get() = V1DirectChatRules.tag(key)
    override fun equals(other: Any?) = other is V1SharedPerson && key.contentEquals(other.key) && name == other.name &&
        chat == other.chat && ended == other.ended && sharing == other.sharing
    override fun hashCode() = key.contentHashCode()
    override fun toString() = "V1SharedPerson(sharing=$sharing, redacted)"
}

internal object V1SharingRules {
    /**
     * What the device says about a chat counts. While it has not said (not connected, or not read yet), whom this
     * phone remembers sharing with (D-346) counts, so nobody who may still see the location is left out.
     */
    fun people(
        state: V1DirectChatState,
        contacts: List<MeshTrailContact>,
        prefs: V1ContactPrefs?,
        connected: Boolean,
        status: (CompanionDirectBinding) -> V1LocationScopeStatus?,
        remembered: (ByteArray) -> Boolean = V1RememberedSharing::shares,
        stopping: (ByteArray) -> Boolean = V1PendingStops::waitingFor,
    ): List<V1SharedPerson> {
        val entries = state.chats + state.endedSharing
        val listed = entries.mapNotNull { entry ->
            val peer = entry.binding.peer
            val said = status(entry.binding)?.takeIf { it.sharing != V1MySharing.UNKNOWN }
            val sharing = when {
                // A tapped Stop is said until the device took it, whatever was last read.
                stopping(peer) -> V1PersonSharing.STOPPING
                said?.on == false -> return@mapNotNull null
                said == null && !remembered(peer) -> return@mapNotNull null
                else -> V1PersonSharing.ON
            }
            V1SharedPerson(peer, V1ContactNames.chatName(entry, contacts, prefs) ?: entry.binding.peerCheckCode(),
                entry.binding, entry.conversation.ended, sharing)
        }
        val others = contacts.filter { contact -> entries.none { it.binding.peer.contentEquals(contact.key) } }
            .mapNotNull { contact ->
                val sharing = when {
                    stopping(contact.key) -> if (connected) return@mapNotNull null else V1PersonSharing.STOPPING
                    !remembered(contact.key) -> return@mapNotNull null
                    connected -> V1PersonSharing.NEXT_CHAT
                    else -> V1PersonSharing.ON
                }
                V1SharedPerson(contact.key, V1ContactNames.personName(contact.key, contacts, prefs)
                    ?: MeshTrailDeviceId.of(contact.key).orEmpty(), null, false, sharing)
            }
        return (listed + others).distinctBy { it.tag }.sortedBy { it.name.lowercase() }
    }

    /** Under the name in the list. */
    fun line(person: V1SharedPerson, connected: Boolean): String = when (person.sharing) {
        V1PersonSharing.STOPPING -> if (connected) V1SharingText.STOPPING else V1SharingText.STOPPING_OFFLINE
        V1PersonSharing.NEXT_CHAT -> V1SharingText.NEXT_CHAT
        V1PersonSharing.ON -> when {
            !connected -> V1SharingText.NOT_CONNECTED
            person.ended -> V1SharingText.CHAT_ENDED
            else -> V1SharingText.IN_CHAT
        }
    }
}

/** Read each second from what the device last said; it asks the device nothing by itself. */
@Composable
internal fun rememberV1SharedPeople(
    state: V1DirectChatState,
    contacts: List<MeshTrailContact>,
    prefs: V1ContactPrefs?,
    connected: Boolean,
    authority: ((CompanionDirectBinding) -> V1GroupLocationAuthority?)?,
): List<V1SharedPerson> {
    fun read() = V1SharingRules.people(state, contacts, prefs, connected, { chat ->
        runCatching { authority?.invoke(chat)?.takeIf { it.isCurrent() }?.board?.status() }.getOrNull()
    })
    // I-548: a lambda, not ::read. References to a local function are equal whatever they captured, so the first one,
    // with the chats as they were then, was kept.
    val latest by rememberUpdatedState({ read() })
    var people by remember { mutableStateOf(read()) }
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    LaunchedEffect(lifecycle) {
        lifecycle.repeatOnLifecycle(Lifecycle.State.STARTED) {
            while (true) {
                people = latest()
                delay(1_000)
            }
        }
    }
    return people
}

/** On Messages while this phone shares its location with anyone in a chat; opens [V1SharingScreen]. */
@Composable
internal fun V1SharingBanner(people: List<V1SharedPerson>, onOpen: () -> Unit) {
    Card(onClick = onOpen, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
        Row(Modifier.padding(16.dp), verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Text(V1SharingText.banner(people), style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
            Text("\u203A", style = MaterialTheme.typography.titleLarge)
        }
    }
}

@Composable
internal fun V1SharingScreen(
    people: List<V1SharedPerson>,
    connected: Boolean,
    authority: ((CompanionDirectBinding) -> V1GroupLocationAuthority?)?,
    onBack: () -> Unit,
) {
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)) {
        V1PageHeader(V1SharingText.TITLE, stringResource(R.string.back_label_messages), onBack)
        if (people.isEmpty()) Text(V1SharingText.EMPTY) else {
            Text(V1SharingText.INTRO, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Column(Modifier.fillMaxWidth()) {
                people.forEachIndexed { i, person ->
                    if (i > 0) HorizontalDivider()
                    key(person.tag) { SharedPersonRow(person, connected, authority) }
                }
            }
        }
        Text(V1SharingText.GROUPS, style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

@Composable
private fun SharedPersonRow(
    person: V1SharedPerson,
    connected: Boolean,
    authority: ((CompanionDirectBinding) -> V1GroupLocationAuthority?)?,
) {
    val latest by rememberUpdatedState(authority)
    val share = person.chat?.let { chat -> rememberV1LocationShare(chat, chat) { latest?.invoke(chat) } }
    Row(Modifier.fillMaxWidth().heightIn(min = 64.dp).padding(vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
        V1PersonMark(person.name, blocked = false)
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(person.name, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
            Text(V1SharingRules.line(person, connected), style = MaterialTheme.typography.bodySmall,
                color = if (person.sharing == V1PersonSharing.STOPPING) MaterialTheme.colorScheme.error
                    else MaterialTheme.colorScheme.onSurfaceVariant)
        }
        if (person.sharing != V1PersonSharing.STOPPING) OutlinedButton(onClick = {
            V1RememberedSharing.forget(person.peer)
            if (share != null) share.shareOff() else V1PendingStops.addPeer(person.peer)
        }, modifier = Modifier.heightIn(min = 48.dp)
            .semantics { contentDescription = V1SharingText.stopFor(person.name) }) { Text(V1SharingText.STOP) }
    }
}
