package io.github.nbjelanovic.otclient

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailNearbyPerson
import io.github.nbjelanovic.otprotocol.MeshTrailPersonMark
import kotlinx.coroutines.delay

internal const val V1_PEOPLE_LIST_TAG = "people-nearby"
/** I-349: how often and how far apart Add a person asks for the device's profile while it is not known. */
internal const val V1_PROFILE_READ_TRIES = 5
internal const val V1_PROFILE_READ_WAIT_MILLIS = 3_000L

/** D-271 (DESIGN.md 4.1, D-274 look): the words of Add a person, in one place for the screen and its tests. */
internal object V1PeopleNearbyText {
    const val TITLE = "Add a person"
    const val INTRO = "Tap the person you want to chat with. They accept on their phone."
    const val LOOKING = "Looking for people nearby"
    const val NOBODY = "No one found yet. People nearby need MeshTrail open on a device that can be found."
    const val SEARCH_AGAIN = "Search again"
    const val OTHER_WAYS = "Other ways"
    const val BY_CODE = "Start a chat by code"
    const val BY_CODE_HELP = "Both phones use a 6-digit code."
    /** I-416: a person in this phone's contacts (D-289: never "Verified"). */
    const val KNOWN = "In your contacts"
    const val TWO_DEVICES = "Two devices use this name"
    fun renamed(contact: String) = "In your contacts as $contact"

    fun lookalike(contact: String) = "Not the device you know as $contact"
    fun lookalikeDetail(contact: String) =
        "Not the device you know as $contact. If $contact reset or replaced their device, check with them before going on."

    /**
     * I-349: null until the device's profile has been read on this connection ([discoverable] is null until
     * then). On the 2026-12-13 bench the footer said no name was set although the device had one: the profile is
     * read again after every reconnect, and until then the name is simply not known yet.
     */
    fun footer(name: String?, discoverable: Boolean?): String? = when {
        discoverable == null -> null
        name.isNullOrEmpty() -> "People nearby can't find you until you save your name in Settings."
        discoverable == false -> "People nearby can't find you. You can turn this on in Settings."
        else -> "People nearby can find you as $name. You can turn this off in Settings."
    }

    fun askTitle(name: String) = "Ask $name to chat?"
    const val ASK = "Ask"
    const val ASK_ANYWAY = "Ask anyway"
    const val CANCEL = "Cancel"
    const val SHARE = "Share my location when they accept"
    fun waiting(name: String) = "Waiting for an answer from $name"
    const val WAITING_HELP = "They have 5 minutes to accept on their phone."
    fun noAnswer(name: String) = "No answer from $name"
    fun answered(name: String) = "$name accepted. Your devices are starting the chat."
}

/**
 * D-271: Add a person. The device looks for people nearby while this screen is open; tapping a person opens
 * "Ask … to chat?". The code route stays under Other ways.
 */
@Composable
internal fun V1AddPersonScreen(
    state: V1DirectChatState,
    connected: Boolean,
    publicName: String?,
    discoverable: Boolean?,
    onAction: (V1DirectAction) -> Boolean,
    onBack: () -> Unit,
    onStartByCode: () -> Unit,
    /** I-349: asks the device for its profile (the name people nearby see, Discoverable); false when it can't go now. */
    onReadProfile: () -> Boolean = { false },
    /** I-605: the open chat with this person, if there is one: tapping them opens it instead of asking again. */
    openChatWith: (MeshTrailNearbyPerson) -> V1DirectChatEntry? = { null },
    onOpenChat: (V1DirectChatEntry) -> Unit = {},
) {
    val people = state.people
    val ready = connected && state.available == true
    // I-349: the profile is otherwise read only by Settings. Asked here while it is not known, a few times in case
    // the device is busy with something else at that moment.
    LaunchedEffect(connected, discoverable == null) {
        if (!connected || discoverable != null) return@LaunchedEffect
        repeat(V1_PROFILE_READ_TRIES) {
            onReadProfile()
            delay(V1_PROFILE_READ_WAIT_MILLIS)
        }
    }
    // The device searches only while this screen is open (DESIGN.md 4.2).
    DisposableEffect(ready) {
        if (ready) onAction(V1DirectAction.WatchPeople(true))
        onDispose { if (ready) onAction(V1DirectAction.WatchPeople(false)) }
    }
    // I-605: they accepted: the chat opens by itself, as a chat by code does (I-326).
    val started = people.startedChat?.let { chat -> state.chats.firstOrNull { it.binding == chat } }
    if (started != null) LaunchedEffect(started.key.key) { onOpenChat(started) }
    var picked by remember { mutableStateOf<MeshTrailNearbyPerson?>(null) }
    // A person who left the list (a new search) can no longer be asked from an open sheet.
    LaunchedEffect(people.people) {
        val shown = picked ?: return@LaunchedEffect
        if (people.people.none { it.heard == shown.heard }) picked = null
    }
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)) {
        V1PageHeader(V1PeopleNearbyText.TITLE, stringResource(R.string.back_label_messages), onBack) // Visual Batch 2 item 2.10 (D-349)
        when {
            !connected -> Text("Connect your device first. Chats go through your device.")
            state.available == false -> Text("Chats outside a group aren't available on your device.")
            else -> {
                // I-549: two people often have this page open together, so a request shows here as on Messages.
                state.requests.forEach { card ->
                    V1ChatRequestCardView(card, state.busy) { c, answer -> onAction(V1DirectAction.AnswerRequest(c, answer)) }
                }
                state.generalNotice?.takeIf { it in V1ChatRequestText.NOTICES }?.let { Text(it) }
                people.ask?.let { AskCard(it, state, onAction) }
                val shown = picked
                if (shown != null && people.ask == null) {
                    AskSheet(shown, state, onAction, onClose = { picked = null })
                } else {
                    Text(V1PeopleNearbyText.INTRO)
                    if (people.searching) Text(V1PeopleNearbyText.LOOKING, color = MaterialTheme.colorScheme.primary)
                    PeopleList(people.people) { person -> openChatWith(person)?.let(onOpenChat) ?: run { picked = person } }
                    if (!people.searching) {
                        if (people.people.isEmpty()) Text(V1PeopleNearbyText.NOBODY)
                        OutlinedButton(onClick = { onAction(V1DirectAction.SearchPeople) }, enabled = !state.busy,
                            modifier = Modifier.heightIn(min = 48.dp)) { Text(V1PeopleNearbyText.SEARCH_AGAIN) }
                    }
                }
            }
        }
        people.notice?.let { Text(it, color = MaterialTheme.colorScheme.error) }
        Text(V1PeopleNearbyText.OTHER_WAYS, style = MaterialTheme.typography.titleSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.semantics { heading() })
        Row(Modifier.fillMaxWidth().heightIn(min = 64.dp).clickable(role = Role.Button, onClick = onStartByCode),
            verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(V1PeopleNearbyText.BY_CODE, style = MaterialTheme.typography.titleMedium)
                Text(V1PeopleNearbyText.BY_CODE_HELP, style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Text("›", style = MaterialTheme.typography.titleLarge)
        }
        V1PeopleNearbyText.footer(publicName, discoverable)?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

/**
 * I-605: the chat with [person] to open instead of asking them: they are the contact they look like (by their device's
 * key), and the chat works or is being set up.
 */
internal fun openChatWith(person: MeshTrailNearbyPerson, contacts: List<MeshTrailContact>, chats: List<V1DirectChatEntry>): V1DirectChatEntry? {
    if (person.mark !is MeshTrailPersonMark.Known) return null
    val contact = contacts.firstOrNull { it.recognises(person.heard.probe, person.heard.salt, person.heard.token) } ?: return null
    return chats.firstOrNull { contact.sameKey(it.binding.peer) && !it.awaitingAccept &&
        (it.conversation.state == CompanionDirectState.READY || it.conversation.state == CompanionDirectState.ACCEPTED) }
}

@Composable
private fun PeopleList(people: List<MeshTrailNearbyPerson>, onPick: (MeshTrailNearbyPerson) -> Unit) {
    if (people.isEmpty()) return
    Column(Modifier.fillMaxWidth().testTag(V1_PEOPLE_LIST_TAG)) {
        people.forEachIndexed { i, person ->
            if (i > 0) HorizontalDivider()
            PersonRow(person) { onPick(person) }
        }
    }
}

@Composable
private fun PersonRow(person: MeshTrailNearbyPerson, onClick: () -> Unit) {
    val mark = person.mark
    val warning = mark is MeshTrailPersonMark.Lookalike
    Row(Modifier.fillMaxWidth().heightIn(min = 64.dp).clickable(role = Role.Button, onClick = onClick)
        .padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(person.heard.name, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold,
                color = if (warning) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface)
            // D-289: no Verified mark; a device this phone has had a chat with is Known.
            when {
                mark is MeshTrailPersonMark.Known -> Text(
                    if (mark.renamed) V1PeopleNearbyText.renamed(mark.contactName) else V1PeopleNearbyText.KNOWN,
                    color = MaterialTheme.colorScheme.onSurfaceVariant, style = MaterialTheme.typography.bodySmall)
                mark is MeshTrailPersonMark.Lookalike -> Text(V1PeopleNearbyText.lookalike(mark.contactName),
                    color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
                mark == MeshTrailPersonMark.Unknown && person.sharesName -> Text(V1PeopleNearbyText.TWO_DEVICES,
                    color = MaterialTheme.colorScheme.onSurfaceVariant, style = MaterialTheme.typography.bodySmall)
            }
        }
        Text("›", style = MaterialTheme.typography.titleLarge)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun AskSheet(
    person: MeshTrailNearbyPerson,
    state: V1DirectChatState,
    onAction: (V1DirectAction) -> Boolean,
    onClose: () -> Unit,
) {
    val name = person.heard.name
    val mark = person.mark
    DirectCard(V1PeopleNearbyText.askTitle(name)) {
        if (mark is MeshTrailPersonMark.Lookalike) {
            Text(V1PeopleNearbyText.lookalikeDetail(mark.contactName), color = MaterialTheme.colorScheme.error)
        }
        ShareChoice(V1PeopleNearbyText.SHARE, state, onAction)
        // Wraps at large text and on narrow phones (D-219: 320 dp, 200 %).
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onClick = { if (onAction(V1DirectAction.AskPerson(person.heard))) onClose() }, enabled = !state.busy,
                modifier = Modifier.heightIn(min = 48.dp)) {
                Text(if (mark is MeshTrailPersonMark.Lookalike) V1PeopleNearbyText.ASK_ANYWAY else V1PeopleNearbyText.ASK)
            }
            OutlinedButton(onClick = onClose, modifier = Modifier.heightIn(min = 48.dp)) { Text(V1PeopleNearbyText.CANCEL) }
        }
    }
}

@Composable
private fun AskCard(ask: V1PersonAsk, state: V1DirectChatState, onAction: (V1DirectAction) -> Boolean) {
    when (ask) {
        is V1PersonAsk.Sending, is V1PersonAsk.Waiting -> DirectCard(V1PeopleNearbyText.waiting(ask.name)) {
            Text(V1PeopleNearbyText.WAITING_HELP)
        }
        is V1PersonAsk.Answered -> DirectCard(V1PeopleNearbyText.answered(ask.name)) {
            Button(onClick = { onAction(V1DirectAction.DismissAsk) }, enabled = !state.busy,
                modifier = Modifier.heightIn(min = 48.dp)) { Text("OK") }
        }
        is V1PersonAsk.NoAnswer -> DirectCard(V1PeopleNearbyText.noAnswer(ask.name)) {
            Button(onClick = { onAction(V1DirectAction.DismissAsk) }, enabled = !state.busy,
                modifier = Modifier.heightIn(min = 48.dp)) { Text("OK") }
        }
    }
}
