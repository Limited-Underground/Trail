package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.wrapContentWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Badge
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.isAltPressed
import androidx.compose.ui.input.key.isCtrlPressed
import androidx.compose.ui.input.key.isMetaPressed
import androidx.compose.ui.input.key.isShiftPressed
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.currentStateAsState
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus

/**
 * Task 3 (D-221 Q-1): the conversation list, one conversation, the quick-message editor. Task 6 (D-230):
 * Start a chat and Enter code replace Nearby people. I-337, I-336 (D-285): a chat's Chat options page, Contacts and
 * one contact's page; the blocked devices are at the bottom of Contacts.
 */
internal enum class V1MessagesPage {
    LIST, CONVERSATION, CUSTOMIZE, START_CHAT, ENTER_CODE, ADD_PERSON, CHAT_OPTIONS, CONTACTS, CONTACT, SHARING,
}

internal const val V1_QUICK_MESSAGES_TAG = "quick-messages"
internal const val V1_CONVERSATION_HISTORY_TAG = "conversation-history"

@Composable
internal fun V1MessagesScreen(
    connectionStatus: String,
    onConnect: () -> Unit,
    initiallyEditing: Boolean = false,
    initiallyOpen: Boolean = false,
    quickStatus: V1QuickStatusState = V1QuickStatusState(),
    onSubmitQuickStatus: (V1QuickStatusRecipient, CompanionQuickStatus) -> Boolean = { _, _ -> false },
    textMessages: V1TextState = V1TextState(),
    onSubmitText: (V1QuickStatusRecipient, String) -> Boolean = { _, _ -> false },
    /** The last received message the person saw ([V1ConversationReadMark]). */
    seenThrough: Long = 0L,
    onSeen: (Long) -> Unit = {},
    /** Rises each time a notification or the Need assistance banner asks to open the conversation. */
    openRequest: Int = 0,
    /** Which conversation [openRequest] opens ([V1ConversationKey.key]). */
    openTarget: String = V1ConversationKey.Paired.key,
    nowMillis: () -> Long = System::currentTimeMillis,
    /** Task 5: the group conversations, the groups read from the device, and sending to a group. */
    groupChat: V1GroupChatState = V1GroupChatState(),
    groups: V1BoardGroupState = V1BoardGroupState(),
    onSubmitGroupText: (ULong, String) -> Boolean = { _, _ -> false },
    /** I-583: deletes the chat of a group this device is no longer in. */
    onDeleteGroupChat: (ULong) -> Boolean = { false },
    onGroupQueue: (V1GroupQueueAction) -> Boolean = { false },
    /** Task 6: chats outside a group, and whether the device is connected now. */
    directChat: V1DirectChatState = V1DirectChatState(),
    onDirectAction: (V1DirectAction) -> Boolean = { false },
    connected: Boolean = false,
    /** D-426: the chats with the servers of this person's groups. */
    serverChat: V1ServerChatState = V1ServerChatState(),
    onServerChatAction: (V1ServerChatAction) -> Boolean = { false },
    /** Requirement 7: sharing this phone's position in a Ready chat. */
    directLocationAuthority: ((io.github.nbjelanovic.otprotocol.CompanionDirectBinding) -> V1GroupLocationAuthority?)? = null,
    /** D-271: the name people nearby see, and Discoverable, as the device last reported them (null: not read). */
    publicName: String? = null,
    discoverable: Boolean? = null,
    /** I-349: asks the device for that profile when Add a person opens before it was read. */
    onReadPublicProfile: () -> Boolean = { false },
    /** D-285 item 10: a group chat's options button opens the Group tab. */
    onOpenGroupTab: () -> Unit = {},
    /** D-295: after a Block, "Also hide from people nearby?" turns Discoverable off (false: not sent). */
    onHideFromNearby: () -> Boolean = { false },
    /** I-642: the quick message editor, opened from Settings ([V1_OPEN_QUICK_EDITOR]), was closed. */
    onSettingsEditorClosed: () -> Unit = {},
    /** I-640: on top of the chats, the offer to practice; null: none. */
    practiceOffer: (@Composable () -> Unit)? = null,
) {
    var page by rememberSaveable {
        mutableStateOf(when {
            initiallyEditing -> V1MessagesPage.CUSTOMIZE
            initiallyOpen -> V1MessagesPage.CONVERSATION
            else -> V1MessagesPage.LIST
        })
    }
    var selected by rememberSaveable { mutableStateOf(V1ConversationKey.Paired.key) }
    var selectedContact by rememberSaveable { mutableStateOf("") }
    var handledOpenRequest by rememberSaveable { mutableIntStateOf(0) }
    var editorFromSettings by rememberSaveable { mutableStateOf(false) }
    LaunchedEffect(openRequest) {
        if (openRequest > handledOpenRequest) {
            handledOpenRequest = openRequest
            // I-415: a request notification opens the list, where its card is.
            if (openTarget == V1ConversationKey.Requests.key) {
                page = V1MessagesPage.LIST
            } else if (openTarget == V1_OPEN_QUICK_EDITOR) {
                editorFromSettings = true
                page = V1MessagesPage.CUSTOMIZE
            } else if (openTarget.startsWith(V1_OPEN_CONTACT_PREFIX)) {
                // Visual Batch 2 item 2.9 (D-349 Q4): a group member's "View contact" opens their Contact page.
                selectedContact = openTarget.removePrefix(V1_OPEN_CONTACT_PREFIX)
                page = V1MessagesPage.CONTACT
            } else {
                selected = openTarget
                page = V1MessagesPage.CONVERSATION
            }
        }
    }
    // Task 5: one conversation per group the device holds (when its software has group messages),
    // and per group that already has messages.
    val names = rememberV1GroupNames()
    val groupSeen by V1GroupChatReadMarks.seen.collectAsState()
    val groupEntries = rememberV1GroupEntries(groups, groupChat, names)
    val selectedGroup = (V1ConversationKey.parse(selected) as? V1ConversationKey.Group)?.let { key ->
        groupEntries.firstOrNull { it.groupId == key.groupId }
    }
    fun serverChatName(chat: V1ServerChat) =
        V1GroupNameRules.shown(groups.groups.firstOrNull { it.groupId == chat.groupId }, chat.groupId, names)
    val selectedServerKey = V1ConversationKey.parse(selected) as? V1ConversationKey.Server
    val selectedServer = selectedServerKey?.let { key -> serverChat.shown.firstOrNull { it.groupId == key.groupId } }
    var serverDrafts by rememberAcrossRotation { emptyMap<ULong, String>() }
    // D-219: a group draft survives a rotation in memory; group IDs stay out of the saved state.
    var groupDrafts by rememberAcrossRotation { emptyMap<ULong, String>() }
    val selectedDirectKey = V1ConversationKey.parse(selected) as? V1ConversationKey.Direct
    // I-419: a chat the device is starting again (D-306) stays open meanwhile, saying so.
    val selectedDirect = selectedDirectKey?.let { directChat.openChat(it.key) }
    val directSeen by V1DirectChatReadMarks.seen.collectAsState()
    var directDrafts by rememberAcrossRotation { emptyMap<String, String>() }
    // I-336, I-337: names from the contact memory and this phone's nicknames (D-287, D-290); read again on each change.
    val contactsRevision by V1ContactsRevision.value.collectAsState()
    val contactPrefs = rememberV1ContactPrefs()
    val contactBook = rememberV1ContactBook()
    // A new chat state may carry a newly remembered contact; a removal or a nickname raises the revision.
    val contacts = remember(contactsRevision, directChat) { contactBook.contacts() }
    fun personName(chat: V1DirectChatEntry) = V1ContactNames.chatName(chat, contacts, contactPrefs)
    // Which contact's page is open (the chat's short tag), and where Chat options goes back to.
    var optionsBack by rememberSaveable { mutableStateOf(V1MessagesPage.CONVERSATION) }
    val hasConversation = textMessages.recipient != null || quickStatus.recipient != null ||
        textMessages.history.isNotEmpty() || textMessages.queued.isNotEmpty() || textMessages.received != null
    fun closeEditor() {
        page = if (!editorFromSettings && (hasConversation || selectedGroup != null || selectedDirect != null))
            V1MessagesPage.CONVERSATION else V1MessagesPage.LIST
        if (editorFromSettings) { editorFromSettings = false; onSettingsEditorClosed() }
    }
    androidx.activity.compose.BackHandler(enabled = page != V1MessagesPage.LIST) {
        if (page == V1MessagesPage.CUSTOMIZE) closeEditor() else page = when (page) {
            V1MessagesPage.CHAT_OPTIONS -> optionsBack
            V1MessagesPage.CONTACT -> V1MessagesPage.CONTACTS
            else -> V1MessagesPage.LIST
        }
    }

    // Quick messages: the built-in ones plus up to 12 of the person's own, kept on this phone.
    val context = LocalContext.current
    val preferences = remember { context.getSharedPreferences("v1-local-templates", 0) }
    val loadedTemplates = remember {
        V1QuickMessages.load { index ->
            check(index in (0 until V1QuickMessages.MAX_CUSTOM))
            preferences.getString("template-$index", null)?.let(V1QuickMessages::normalize)
        }
    }
    var templates by remember { mutableStateOf(loadedTemplates.orEmpty()) }
    var saveFailed by rememberSaveable { mutableStateOf(false) }
    fun persist(value: List<String>): Boolean {
        if (loadedTemplates == null) return false
        // Only this dedicated preferences file is replaced; no connection/group state is touched.
        val saved = V1QuickMessages.save(value) { snapshot ->
            preferences.edit().clear().also { editor ->
                snapshot.forEachIndexed { index, text -> editor.putString("template-$index", text) }
            }.commit()
        }
        saveFailed = !saved
        if (saved) templates = value
        return saved
    }

    // D-219: the message being written survives a rotation; one draft per conversation.
    var drafts by rememberSaveable(stateSaver = V1AppNavigationState.draftSaver) {
        mutableStateOf(V1AppNavigationState.empty())
    }
    var submissionNotice by remember(quickStatus.recipient) { mutableStateOf<String?>(null) }
    // Chips and buttons can keep an earlier callback; these always read the latest connection state.
    val currentText by rememberUpdatedState(textMessages)
    val currentStatus by rememberUpdatedState(quickStatus)
    val submitText by rememberUpdatedState(onSubmitText)
    val submitStatus by rememberUpdatedState(onSubmitQuickStatus)
    // I-120: read here, used by the taps below.
    val queueFailed = stringResource(R.string.messages_queue_failed)
    val statusWaiting = stringResource(R.string.messages_status_waiting)
    val statusCheck = stringResource(R.string.messages_status_check)
    fun chooseText(value: String): Boolean {
        val recipient = currentText.recipient
        val refusal = V1TextComposer.refusal(value)
        if (refusal != null || recipient == null) {
            submissionNotice = refusal ?: V1TextComposer.AUTHORITY_UNAVAILABLE
            return false
        }
        val accepted = submitText(recipient, value)
        submissionNotice = if (accepted) null else queueFailed
        return accepted
    }
    fun chooseStatus(value: String) {
        val status = V1QuickStatusComposer.fromTemplate(value)
        val recipient = currentStatus.recipient
        submissionNotice = when {
            status == null -> { chooseText(value); return }
            recipient == null -> V1QuickStatusComposer.AUTHORITY_UNAVAILABLE
            submitStatus(recipient, status) -> statusWaiting
            else -> statusCheck
        }
    }

    // I-538: whom this phone shares its location with, chats and ended chats alike.
    val shared = rememberV1SharedPeople(directChat, contacts, contactPrefs, connected, directLocationAuthority)

    // I-337: the chat and its Chat options page share one location scope, so opening Chat options keeps sharing on.
    val directPage = page == V1MessagesPage.CONVERSATION || page == V1MessagesPage.CHAT_OPTIONS
    if (directPage && selectedDirect != null) {
        val sharing = rememberV1DirectLocationScope(selectedDirect, connected, directLocationAuthority, onDirectAction)
        val name = personName(selectedDirect)
        if (page == V1MessagesPage.CONVERSATION) V1DirectConversationScreen(
            chat = selectedDirect,
            state = directChat,
            onAction = onDirectAction,
            onBack = { page = V1MessagesPage.LIST },
            nowMillis = nowMillis,
            choices = (V1QuickMessages.builtIn + CompanionQuickStatus.entries.map(V1QuickStatusComposer::label) +
                templates).distinct(),
            connected = connected,
            draft = directDrafts[selectedDirect.key.key].orEmpty(),
            onDraftChange = { value ->
                if (value.length <= V1_NAVIGATION_DRAFT_MAX_CHARS) {
                    val k = selectedDirect.key.key
                    directDrafts = if (value.isEmpty()) directDrafts - k else directDrafts + (k to value)
                }
            },
            personName = name,
            sharingMine = sharing.sharing,
            lookalike = V1ContactNames.lookalike(selectedDirect.binding.peer, contacts, contactPrefs),
            onOptions = { optionsBack = V1MessagesPage.CONVERSATION; page = V1MessagesPage.CHAT_OPTIONS },
            onCustomize = { page = V1MessagesPage.CUSTOMIZE },
            templatesReadable = loadedTemplates != null,
        ) else V1ChatOptionsScreen(
            chat = selectedDirect,
            state = directChat,
            sharing = sharing,
            connected = connected,
            contact = contacts.firstOrNull { it.sameKey(selectedDirect.binding.peer) },
            personName = name,
            deviceName = V1ContactNames.deviceNameOf(selectedDirect, contacts, contactPrefs),
            prefs = contactPrefs,
            onAction = onDirectAction,
            onBack = { page = optionsBack },
            nowMillis = nowMillis,
        )
    } else when (page) {
        V1MessagesPage.START_CHAT, V1MessagesPage.ENTER_CODE -> V1DirectStartScreen(
            state = directChat,
            enterCode = page == V1MessagesPage.ENTER_CODE,
            connected = connected,
            onAction = onDirectAction,
            onBack = { page = V1MessagesPage.LIST },
            onOpenChats = { page = V1MessagesPage.LIST },
            onOpenChat = { chat -> selected = chat.key.key; page = V1MessagesPage.CONVERSATION },
        )
        V1MessagesPage.CONTACTS -> {
            val (people, blocked) = V1ContactsRules.rows(contacts, directChat.chats, directChat.blocked, contactPrefs,
                directChat.endedSharing)
            V1ContactsScreen(people, blocked, onBack = { page = V1MessagesPage.LIST }, onOpen = { row ->
                val chat = row.chat
                if (chat != null) {
                    // D-285: tapping a contact with an open chat opens that chat's Chat options.
                    selected = chat.key.key
                    optionsBack = V1MessagesPage.CONTACTS
                    page = V1MessagesPage.CHAT_OPTIONS
                } else {
                    selectedContact = row.tag
                    page = V1MessagesPage.CONTACT
                }
            })
        }
        V1MessagesPage.CONTACT -> {
            val (people, blocked) = V1ContactsRules.rows(contacts, directChat.chats, directChat.blocked, contactPrefs,
                directChat.endedSharing)
            val row = (people + blocked).firstOrNull { it.tag == selectedContact }
            val chat = row?.chat
            when {
                // Removed, unblocked and forgotten, or a chat started meanwhile: back to Contacts.
                row == null || chat != null -> LaunchedEffect(selectedContact, chat) {
                    if (chat != null) {
                        selected = chat.key.key
                        optionsBack = V1MessagesPage.CONTACTS
                        page = V1MessagesPage.CHAT_OPTIONS
                    } else page = V1MessagesPage.CONTACTS
                }
                else -> V1ContactScreen(
                    contact = row.contact,
                    blocked = row.blocked,
                    personName = row.personName,
                    deviceId = row.deviceId,
                    state = directChat,
                    prefs = contactPrefs,
                    onAction = onDirectAction,
                    onStartChat = { page = V1MessagesPage.ADD_PERSON },
                    // D-295: the device forgets the trust first (Remove clears it); this phone follows on its answer.
                    onRemove = {
                        V1ContactsRules.canRemove(row.peer, directChat.chats) && connected &&
                            onDirectAction(V1DirectAction.RemoveContact(row.peer))
                    },
                    onBack = { page = V1MessagesPage.CONTACTS },
                    connected = connected,
                    ended = row.ended,
                    sharing = row.ended?.let { rememberV1DirectLocationScope(it, connected, directLocationAuthority, onDirectAction) },
                    nowMillis = nowMillis,
                )
            }
        }
        V1MessagesPage.SHARING -> V1SharingScreen(shared, connected, directLocationAuthority,
            onBack = { page = V1MessagesPage.LIST })
        V1MessagesPage.ADD_PERSON -> V1AddPersonScreen(
            state = directChat,
            connected = connected,
            publicName = publicName,
            discoverable = discoverable,
            onAction = onDirectAction,
            onBack = { page = V1MessagesPage.LIST },
            onStartByCode = { page = V1MessagesPage.START_CHAT },
            onReadProfile = onReadPublicProfile,
            openChatWith = { person -> openChatWith(person, contacts, directChat.chats) },
            onOpenChat = { chat -> selected = chat.key.key; page = V1MessagesPage.CONVERSATION },
        )
        V1MessagesPage.CUSTOMIZE -> V1QuickMessageEditor(
            templates = templates,
            editable = loadedTemplates != null,
            saveFailed = saveFailed,
            persist = ::persist,
            onDone = ::closeEditor,
        )
        // The chat ended or this device no longer has it.
        V1MessagesPage.CHAT_OPTIONS -> LaunchedEffect(selectedDirectKey) {
            page = if (optionsBack == V1MessagesPage.CONTACTS) V1MessagesPage.CONTACTS else V1MessagesPage.LIST
        }
        V1MessagesPage.CONVERSATION -> if (selectedDirectKey != null) {
            // The chat ended or this device no longer has it.
            LaunchedEffect(selectedDirectKey) { page = V1MessagesPage.LIST }
        } else if (selectedServer != null) V1ServerChatScreen(
            chat = selectedServer,
            name = serverChatName(selectedServer),
            known = selectedServer.groupId in serverChat.known,
            connected = connected,
            notKept = serverChat.notKept,
            onAction = onServerChatAction,
            onBack = { page = V1MessagesPage.LIST },
            nowMillis = nowMillis,
            draft = serverDrafts[selectedServer.groupId].orEmpty(),
            onDraftChange = { value ->
                serverDrafts = if (value.isEmpty()) serverDrafts - selectedServer.groupId
                    else serverDrafts + (selectedServer.groupId to value)
            },
        ) else if (selectedServerKey != null) {
            // The chat was deleted.
            LaunchedEffect(selectedServerKey) { page = V1MessagesPage.LIST }
        } else if (selectedGroup != null) V1GroupConversationScreen(
            entry = selectedGroup,
            chat = groupChat,
            onBack = { page = V1MessagesPage.LIST },
            nowMillis = nowMillis,
            choices = (V1QuickMessages.builtIn + CompanionQuickStatus.entries.map(V1QuickStatusComposer::label) +
                templates).distinct(),
            templatesReadable = loadedTemplates != null,
            onCustomize = { page = V1MessagesPage.CUSTOMIZE },
            draft = groupDrafts[selectedGroup.groupId].orEmpty(),
            onDraftChange = { value ->
                if (value.length <= V1_NAVIGATION_DRAFT_MAX_CHARS) {
                    groupDrafts = if (value.isEmpty()) groupDrafts - selectedGroup.groupId
                        else groupDrafts + (selectedGroup.groupId to value)
                }
            },
            onSend = { value -> onSubmitGroupText(selectedGroup.groupId, value) },
            onQueue = onGroupQueue,
            onOptions = onOpenGroupTab,
            onDelete = {
                val group = selectedGroup.groupId
                if (onDeleteGroupChat(group)) {
                    groupDrafts = groupDrafts - group
                    page = V1MessagesPage.LIST
                }
            },
        ) else V1ConversationScreen(
            onBack = { page = V1MessagesPage.LIST },
            quickStatus = quickStatus,
            textMessages = textMessages,
            seenThrough = seenThrough,
            onSeen = onSeen,
            nowMillis = nowMillis,
            choices = (V1QuickMessages.builtIn + CompanionQuickStatus.entries.map(V1QuickStatusComposer::label) +
                templates).distinct(),
            templatesReadable = loadedTemplates != null,
            onChoose = ::chooseStatus,
            onCustomize = { page = V1MessagesPage.CUSTOMIZE },
            draft = drafts.draftFor(V1MessageDraftRoute.PairedDevice),
            onDraftChange = { value -> drafts.updateDraft(V1MessageDraftRoute.PairedDevice, value)?.let { drafts = it } },
            onSend = { value ->
                if (chooseText(value)) drafts.updateDraft(V1MessageDraftRoute.PairedDevice, "")?.let { drafts = it }
            },
            notice = submissionNotice,
            onTryAgain = { value -> chooseText(value) },
        )
        V1MessagesPage.LIST -> V1ConversationList(
            practiceOffer = practiceOffer,
            connectionStatus = connectionStatus,
            onConnect = onConnect,
            hasConversation = hasConversation,
            textMessages = textMessages,
            seenThrough = seenThrough,
            nowMillis = nowMillis,
            onOpen = { selected = V1ConversationKey.Paired.key; page = V1MessagesPage.CONVERSATION },
            groupEntries = groupEntries,
            groupChat = groupChat,
            groupSeen = groupSeen,
            onOpenGroup = { entry -> selected = entry.key.key; page = V1MessagesPage.CONVERSATION },
            serverChats = serverChat.shown,
            serverChatName = ::serverChatName,
            onOpenServer = { chat ->
                selected = V1ConversationKey.Server(chat.groupId).key
                page = V1MessagesPage.CONVERSATION
            },
            directChat = directChat,
            directSeen = directSeen,
            directName = { chat -> V1ContactNames.chatTitle(chat, contacts, contactPrefs) },
            directLookalike = { chat -> V1ContactNames.lookalike(chat.binding.peer, contacts, contactPrefs) },
            onOpenDirect = { chat -> selected = chat.key.key; page = V1MessagesPage.CONVERSATION },
            onAddPerson = { page = V1MessagesPage.ADD_PERSON },
            onStartChat = { page = V1MessagesPage.START_CHAT },
            onEnterCode = { page = V1MessagesPage.ENTER_CODE },
            onContacts = { page = V1MessagesPage.CONTACTS },
            shared = shared,
            onSharing = { page = V1MessagesPage.SHARING },
            onAnswerRequest = { card, answer -> onDirectAction(V1DirectAction.AnswerRequest(card, answer)) },
        )
    }
    // D-295: right after a Block, one tap each for the two protections that remain.
    if (directChat.afterBlock) V1AfterBlockDialog(
        hide = discoverable == true,
        contactsOnly = directChat.contactsOnly != true,
        onHide = onHideFromNearby,
        onContactsOnly = { onDirectAction(V1DirectAction.SetContactsOnly(true)) },
        onDone = { onDirectAction(V1DirectAction.DismissAfterBlock) },
    )
}

/** D-295: the offer shown right after a Block. Each row is one tap; Done closes it. */
internal object V1AfterBlockText {
    const val TITLE = "Device blocked"
    const val BODY = "It can't start a chat with yours, and your device doesn't answer it."
    const val HIDE = "Also hide from people nearby?"
    const val HIDE_HELP = "Nobody new nearby can find your device by its name. Your contacts can still start a chat with you."
    const val HIDE_BUTTON = "Hide"
    const val ONLY_CONTACTS = "Only let my contacts ask to chat?"
    const val ONLY_CONTACTS_HELP = "Requests from devices you haven't chatted with are ignored. They aren't told."
    const val ONLY_CONTACTS_BUTTON = "Turn on"
    const val DONE = "Done"
}

@Composable
internal fun V1AfterBlockDialog(
    hide: Boolean,
    contactsOnly: Boolean,
    onHide: () -> Boolean,
    onContactsOnly: () -> Boolean,
    onDone: () -> Unit,
) {
    // Nothing left to offer: no dialog.
    if (!hide && !contactsOnly) {
        LaunchedEffect(Unit) { onDone() }
        return
    }
    var hidden by rememberSaveable { mutableStateOf(false) }
    var limited by rememberSaveable { mutableStateOf(false) }
    androidx.compose.material3.AlertDialog(
        onDismissRequest = onDone,
        title = { Text(V1AfterBlockText.TITLE) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
                Text(V1AfterBlockText.BODY)
                if (hide) Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(V1AfterBlockText.HIDE, style = MaterialTheme.typography.titleSmall)
                    Text(V1AfterBlockText.HIDE_HELP, style = MaterialTheme.typography.bodySmall)
                    OutlinedButton(onClick = { hidden = onHide() }, enabled = !hidden,
                        modifier = Modifier.heightIn(min = 48.dp)) { Text(V1AfterBlockText.HIDE_BUTTON) }
                }
                if (contactsOnly) Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(V1AfterBlockText.ONLY_CONTACTS, style = MaterialTheme.typography.titleSmall)
                    Text(V1AfterBlockText.ONLY_CONTACTS_HELP, style = MaterialTheme.typography.bodySmall)
                    OutlinedButton(onClick = { limited = onContactsOnly() }, enabled = !limited,
                        modifier = Modifier.heightIn(min = 48.dp)) { Text(V1AfterBlockText.ONLY_CONTACTS_BUTTON) }
                }
            }
        },
        confirmButton = { TextButton(onClick = onDone, modifier = Modifier.heightIn(min = 48.dp)) { Text(V1AfterBlockText.DONE) } },
    )
}

@Composable
private fun V1ConversationList(
    practiceOffer: (@Composable () -> Unit)?,
    connectionStatus: String,
    onConnect: () -> Unit,
    hasConversation: Boolean,
    textMessages: V1TextState,
    seenThrough: Long,
    nowMillis: () -> Long,
    onOpen: () -> Unit,
    groupEntries: List<V1GroupConversationEntry> = emptyList(),
    groupChat: V1GroupChatState = V1GroupChatState(),
    groupSeen: Map<ULong, Long> = emptyMap(),
    onOpenGroup: (V1GroupConversationEntry) -> Unit = {},
    serverChats: List<V1ServerChat> = emptyList(),
    serverChatName: (V1ServerChat) -> String = { "" },
    onOpenServer: (V1ServerChat) -> Unit = {},
    directChat: V1DirectChatState = V1DirectChatState(),
    directSeen: Map<String, Long> = emptyMap(),
    directName: (V1DirectChatEntry) -> String = { it.name },
    directLookalike: (V1DirectChatEntry) -> String? = { null },
    onOpenDirect: (V1DirectChatEntry) -> Unit = {},
    onAddPerson: () -> Unit = {},
    onStartChat: () -> Unit = {},
    onEnterCode: () -> Unit = {},
    onContacts: () -> Unit = {},
    shared: List<V1SharedPerson> = emptyList(),
    onSharing: () -> Unit = {},
    onAnswerRequest: (V1ChatRequestCard, io.github.nbjelanovic.otprotocol.CompanionRequestAnswer) -> Unit = { _, _ -> },
) {
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)) {
        // D-285 item 3: Contacts in the title bar, beside Add a person (CHOSEN.md section 7).
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text("Messages", style = MaterialTheme.typography.headlineMedium, modifier = Modifier.weight(1f))
            IconButton(onClick = onContacts) { Icon(V1ChatIcons.Contacts, contentDescription = V1ContactsText.TITLE) }
            if (directChat.available == true) IconButton(onClick = onAddPerson) {
                Icon(V1ChatIcons.AddPerson, contentDescription = V1PeopleNearbyText.TITLE)
            }
        }
        TextButton(onClick = onConnect) { Text(connectionStatus) }
        practiceOffer?.invoke()
        if (shared.isNotEmpty()) V1SharingBanner(shared, onSharing)
        // D-271 request cards (I-415): a chat request the device holds for this person.
        directChat.requests.forEach { card -> V1ChatRequestCardView(card, directChat.busy, onAnswerRequest) }
        directChat.generalNotice?.takeIf { it in V1ChatRequestText.NOTICES }?.let { Text(it) }
        if (hasConversation) {
            val history = textMessages.history
            val last = history.lastOrNull()
            val unread = V1ConversationRules.unread(history, seenThrough)
            val urgent = V1ConversationRules.pendingAssistance(history, seenThrough) != null
            val preview = when {
                last == null -> textMessages.received ?: stringResource(R.string.messages_no_messages)
                last.quickStatus != null -> stringResource(R.string.messages_preview_status, last.text)
                last.incoming -> last.text
                else -> stringResource(R.string.messages_preview_you, last.text)
            }
            Card(onClick = onOpen, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp)) {
                Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                        Text(V1_PAIRED_CONVERSATION_NAME, style = MaterialTheme.typography.titleMedium,
                            fontWeight = if (unread.isNotEmpty()) FontWeight.Bold else null, modifier = Modifier.weight(1f))
                        if (unread.isNotEmpty()) {
                            Badge(Modifier.semantics { contentDescription = "${unread.size} unread" }) {
                                Text("${unread.size}")
                            }
                        }
                    }
                    val time = last?.let { V1ConversationRules.timeLabel(it.atMillis, nowMillis()) }.orEmpty()
                    Text(listOf(preview, time).filter { it.isNotEmpty() }.joinToString(" · "),
                        style = MaterialTheme.typography.bodyMedium,
                        color = if (urgent) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        } else if (groupEntries.isEmpty() && directChat.chats.isEmpty() && serverChats.isEmpty()) {
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Text(stringResource(R.string.messages_no_conversations_title), style = MaterialTheme.typography.titleLarge)
                    Text(stringResource(R.string.messages_no_conversations))
                }
            }
        }
        groupEntries.forEach { entry ->
            V1GroupConversationCard(entry, groupChat.conversation(entry.groupId), groupSeen, nowMillis) { onOpenGroup(entry) }
        }
        serverChats.forEach { chat -> V1ServerChatCard(chat, serverChatName(chat), nowMillis) { onOpenServer(chat) } }
        directChat.chats.forEach { chat ->
            V1DirectChatCard(chat, directSeen, nowMillis, name = directName(chat), invite = directChat.invite,
                lookalike = directLookalike(chat)) { onOpenDirect(chat) }
        }
        // D-271: Add a person (people nearby); the code route (task 6, D-230) stays beside it until chats start
        // from people nearby (D-272 item 7: then Debug builds only).
        V1DirectChatButtons(directChat, onAddPerson, onStartChat, onEnterCode)
    }
}

@Composable
private fun V1ConversationScreen(
    onBack: () -> Unit,
    quickStatus: V1QuickStatusState,
    textMessages: V1TextState,
    seenThrough: Long,
    onSeen: (Long) -> Unit,
    nowMillis: () -> Long,
    choices: List<String>,
    templatesReadable: Boolean,
    onChoose: (String) -> Unit,
    onCustomize: () -> Unit,
    draft: String,
    onDraftChange: (String) -> Unit,
    onSend: (String) -> Unit,
    notice: String?,
    onTryAgain: (String) -> Unit = {},
) {
    // No notification for messages the person is reading; mark them seen while the screen is in front.
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    DisposableEffect(lifecycle) {
        val observer = LifecycleEventObserver { _, _ ->
            V1ConversationOnScreen.open = lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)
        }
        lifecycle.addObserver(observer)
        V1ConversationOnScreen.open = lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)
        onDispose {
            lifecycle.removeObserver(observer)
            V1ConversationOnScreen.open = false
        }
    }
    val lifecycleState by lifecycle.currentStateAsState()
    val context = LocalContext.current
    val history = textMessages.history
    val newest = V1ConversationRules.newestIncoming(history)
    LaunchedEffect(lifecycleState, newest) {
        // I-221: an open conversation leaves no old notification behind (strip, Messages or a tap), also
        // one posted just as the conversation opened (the clear runs again for each newer message).
        if (lifecycleState.isAtLeast(Lifecycle.State.RESUMED)) {
            AndroidV1MessageNotifications(context).clear(V1ConversationKey.Paired)
        }
    }
    LaunchedEffect(newest, seenThrough, lifecycleState) {
        if (lifecycleState.isAtLeast(Lifecycle.State.RESUMED) &&
            newest > V1ConversationRules.effectiveSeen(history, seenThrough)) onSeen(newest)
    }

    // I-148: the saved conversation, both ways, oldest first; it stays after the link drops.
    val conversation = history.ifEmpty {
        textMessages.queued.map { V1ConversationText(it.text, it.status, incoming = false) }
    }
    val liveReceived = textMessages.received.takeIf { conversation.none { it.incoming } }
    val historyScroll = rememberScrollState()
    val count = conversation.size + (if (liveReceived != null) 1 else 0)
    // Open at the newest message and follow new ones, also when the keyboard shortens the view,
    // unless the person has scrolled up to read older messages.
    var followNewest by remember { mutableStateOf(true) }
    LaunchedEffect(historyScroll) {
        snapshotFlow { historyScroll.value }.collect { value ->
            val max = historyScroll.maxValue
            if (max in 1 until Int.MAX_VALUE) followNewest = value >= max - 4
        }
    }
    LaunchedEffect(count) { followNewest = true }
    LaunchedEffect(count, historyScroll.maxValue, followNewest) {
        val max = historyScroll.maxValue
        if (followNewest && max < Int.MAX_VALUE && historyScroll.value != max) historyScroll.scrollTo(max)
    }

    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            V1BackArrowButton(stringResource(R.string.back_label_messages), onBack)  // Visual Batch 2 item 2.10
            Text(V1_PAIRED_CONVERSATION_NAME, style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
        }
        Column(Modifier.weight(1f).fillMaxWidth().testTag(V1_CONVERSATION_HISTORY_TAG).verticalScroll(historyScroll)
            .padding(horizontal = 16.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            if (conversation.isEmpty() && liveReceived == null) {
                Text(stringResource(R.string.messages_empty_chat), style = MaterialTheme.typography.bodyMedium)
            }
            conversation.forEach { message -> V1MessageBubble(message, nowMillis()) }
            liveReceived?.let { text -> V1MessageBubble(V1ConversationText(text, "Received", incoming = true), nowMillis()) }
            run {
                // What is happening right now; the history above keeps the lasting state of each message.
                // The connection itself shows in the strip at the top of the app.
                Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    textMessages.outbound?.let {
                        Text(stringResource(if (textMessages.currentAttachment) R.string.messages_status_message
                            else R.string.messages_status_earlier, V1QuickStatusComposer.evidence(it)),
                            style = MaterialTheme.typography.bodySmall)
                        if (textMessages.reason != 0) Text(V1TextComposer.reason(textMessages.reason),
                            style = MaterialTheme.typography.bodySmall)
                    }
                    if (quickStatus.recipient != null) {
                        if (history.none { it.quickStatus != null }) quickStatus.received?.let {
                            Text(stringResource(R.string.messages_received_status, V1QuickStatusComposer.label(it)), style = MaterialTheme.typography.bodySmall,
                                color = if (it == CompanionQuickStatus.NEED_ASSISTANCE) MaterialTheme.colorScheme.error
                                    else MaterialTheme.colorScheme.onSurface)
                        }
                        quickStatus.outbound?.let {
                            Text(stringResource(R.string.messages_preview_status, V1QuickStatusComposer.evidence(it)), style = MaterialTheme.typography.bodySmall)
                        }
                    }
                    notice?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
                    V1SendPauseNotice(textMessages.pause, enabled = textMessages.recipient != null, onTryAgain = onTryAgain)
                    if (textMessages.queueUnavailable) Text(stringResource(R.string.messages_queue_unavailable),
                        style = MaterialTheme.typography.bodySmall)
                    else if (textMessages.recipient == null) Text(V1TextComposer.AUTHORITY_UNAVAILABLE,
                        style = MaterialTheme.typography.bodySmall)
                    if (quickStatus.recipient == null) Text(V1QuickStatusComposer.AUTHORITY_UNAVAILABLE,
                        style = MaterialTheme.typography.bodySmall)
                    // I-453 (2026-12-22 bench): the devices' pair was gone and a text here stayed "Waiting" for hours
                    // with no word. A text still waiting after 2 minutes says what may be wrong and what to do.
                    if (V1ConversationRules.waitingLong(history, nowMillis())) {
                        Text(stringResource(R.string.messages_pair_missing), style = MaterialTheme.typography.bodySmall)
                    }
                    if (!templatesReadable) Text(stringResource(R.string.messages_templates_unreadable),
                        style = MaterialTheme.typography.bodySmall)
                }
            }
        }
        // D-221 Q-2: quick messages as one-tap chips above the box.
        V1QuickRow(choices, waits = false, enabled = { value ->
            if (V1QuickStatusComposer.fromTemplate(value) != null) quickStatus.recipient != null
            else textMessages.recipient != null && V1TextComposer.refusal(value) == null && textMessages.pause.allows(value)
        }, onSend = onChoose, onEdit = { V1Tips.done(V1Tip.EDIT); onCustomize() }, editable = templatesReadable,
            tips = emptyList())
        // D-219 rule 8: the box and Send stay at the bottom, above the keyboard.
        val refusal = V1TextComposer.refusal(draft).takeIf { draft.isNotEmpty() }
        Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            OutlinedTextField(value = draft,
                onValueChange = { onDraftChange(V1TextLimit.cap(it, V1TextLimit.PAIRED_DEVICE)) },
                label = { Text("Message") },
                minLines = 1, maxLines = 4, isError = refusal != null, modifier = Modifier.weight(1f),
                supportingText = refusal?.let { { Text(it) } })
            // The counter sits under Send so the box stays short and the history keeps its room.
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Button(onClick = { onSend(draft) },
                    enabled = textMessages.recipient != null && V1TextComposer.refusal(draft) == null &&
                        textMessages.pause.allows(draft),
                    modifier = Modifier.heightIn(min = 48.dp)) { Text("Send") }
                Text(V1ConversationRules.counter(draft), style = MaterialTheme.typography.bodySmall,
                    color = if (refusal != null) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

@Composable
private fun V1MessageBubble(message: V1ConversationText, nowMillis: Long) {
    val urgent = message.quickStatus == CompanionQuickStatus.NEED_ASSISTANCE
    val failed = !message.incoming && message.status == "Failed"
    val side = if (message.incoming) Alignment.Start else Alignment.End
    Box(Modifier.fillMaxWidth(), contentAlignment = if (message.incoming) Alignment.CenterStart else Alignment.CenterEnd) {
        Box(Modifier.fillMaxWidth(0.85f).wrapContentWidth(side)) {
            Surface(shape = RoundedCornerShape(12.dp), color = when {
                urgent -> MaterialTheme.colorScheme.errorContainer
                message.incoming -> MaterialTheme.colorScheme.surfaceVariant
                else -> MaterialTheme.colorScheme.primaryContainer
            }) {
                Column(Modifier.padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(when {
                        !message.incoming -> "You"
                        message.quickStatus != null -> "$V1_PAIRED_CONVERSATION_NAME · quick status"
                        else -> V1_PAIRED_CONVERSATION_NAME
                    }, style = MaterialTheme.typography.labelMedium)
                    Text(message.text, style = MaterialTheme.typography.bodyLarge,
                        fontWeight = if (urgent) FontWeight.Bold else null)
                    val meta = listOfNotNull(
                        V1ConversationRules.timeLabel(message.atMillis, nowMillis).takeIf { it.isNotEmpty() },
                        message.status.takeIf { !message.incoming },
                    ).joinToString(" · ")
                    if (meta.isNotEmpty()) Text(meta, style = MaterialTheme.typography.bodySmall,
                        color = if (failed) MaterialTheme.colorScheme.error
                            else if (urgent) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        }
    }
}

/** The quick-message editor (I-642): Need assistance, which stays, and up to 12 of the person's own. */
@OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
@Composable
private fun V1QuickMessageEditor(
    templates: List<String>,
    editable: Boolean,
    saveFailed: Boolean,
    persist: (List<String>) -> Boolean,
    onDone: () -> Unit,
) {
    val focusManager = LocalFocusManager.current
    val fieldFocus = remember { FocusRequester() }
    val saveFocus = remember { FocusRequester() }
    val cancelFocus = remember { FocusRequester() }
    var text by rememberSaveable { mutableStateOf("") }
    var editingIndex by rememberSaveable { mutableStateOf<Int?>(null) }
    var editingOriginal by rememberSaveable { mutableStateOf<String?>(null) }
    var editText by rememberSaveable { mutableStateOf("") }
    val index = editingIndex
    val formText = if (index == null) text else editText
    fun candidate(): List<String>? {
        if (editingIndex != index) return null
        return if (index == null) V1QuickMessages.add(templates, text)
            else editingOriginal?.let { V1QuickMessages.edit(templates, index, it, editText) }
    }
    val canSave = editable && candidate() != null
    // Keep actions outside the scrolling content so the IME cannot push them below it.
    Column(Modifier.fillMaxSize()) {
    Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)) {
        V1PageHeader(stringResource(R.string.quick_edit_all), stringResource(R.string.quick_back), onDone)
        Text(stringResource(R.string.messages_quick_body),
            style = MaterialTheme.typography.bodySmall)
        if (!editable) {
            Text(stringResource(R.string.messages_templates_unreadable))
        } else if (saveFailed) {
            Text(stringResource(R.string.messages_draft_kept))
        }
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                V1RedButton(V1Calls.CALL)
                Text(stringResource(R.string.quick_fixed), style = MaterialTheme.typography.bodySmall)
            }
        }
        templates.forEachIndexed { index, template ->
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(12.dp)) {
                    Text(template)
                    // Saved before the limit: kept whole, and marked where it can't be sent.
                    val size = V1QuickMessages.bytes(template)
                    if (size > V1QuickMessages.MAX_BYTES) Text(stringResource(
                        if (V1DirectChatRules.refusal(template) == null) R.string.quick_long_groups else R.string.quick_long, size),
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                    androidx.compose.foundation.layout.FlowRow {
                    TextButton(onClick = {
                        if (editingIndex == null && templates.getOrNull(index) == template) {
                            editingIndex = index
                            editingOriginal = template
                            editText = template
                        }
                    }, enabled = editable && editingIndex == null,
                        modifier = Modifier.semantics { contentDescription = "Edit quick message ${index + 1}" }) {
                        Text("Edit")
                    }
                        TextButton(onClick = {
                            if (editingIndex == null && templates.getOrNull(index) == template)
                                persist(V1QuickMessages.move(templates, index, -1))
                        },
                            enabled = editable && editingIndex == null && index > 0,
                            modifier = Modifier.semantics { contentDescription = "Move quick message ${index + 1} up" }) { Text("Up") }
                        TextButton(onClick = {
                            if (editingIndex == null && templates.getOrNull(index) == template)
                                persist(V1QuickMessages.move(templates, index, 1))
                        },
                            enabled = editable && editingIndex == null && index < templates.lastIndex,
                            modifier = Modifier.semantics { contentDescription = "Move quick message ${index + 1} down" }) { Text("Down") }
                        TextButton(onClick = {
                            if (editingIndex == null && templates.getOrNull(index) == template)
                                persist(templates.filterIndexed { i, _ -> i != index })
                        },
                            enabled = editable && editingIndex == null,
                            modifier = Modifier.semantics { contentDescription = "Remove quick message ${index + 1}" }) { Text("Remove") }
                    }
                }
            }
        }
        val staleEdit = index != null && (index !in templates.indices || templates[index] != editingOriginal)
        OutlinedTextField(value = formText, onValueChange = {
            if (it.length <= V1QuickMessages.MAX_CHARS) {
                if (index == null) text = it else editText = it
            }
        }, enabled = editable,
            label = { Text(stringResource(if (index == null) R.string.messages_quick_label_new else R.string.messages_quick_label_edit)) },
            isError = formText.isNotEmpty() && candidate() == null,
            // Templates reject control characters. Tab is form navigation here, not text,
            // while the field still wraps long messages and keeps normal editing shortcuts.
            keyboardOptions = KeyboardOptions(imeAction = ImeAction.Next),
            keyboardActions = KeyboardActions(onNext = { focusManager.moveFocus(FocusDirection.Next) }),
            modifier = Modifier.fillMaxWidth().focusRequester(fieldFocus)
                .focusProperties {
                    next = if (canSave) saveFocus else if (index != null) cancelFocus else FocusRequester.Default
                }
                .onPreviewKeyEvent { event ->
                    if (event.key == Key.Tab && !event.isCtrlPressed && !event.isAltPressed && !event.isMetaPressed) {
                        if (event.type == KeyEventType.KeyDown) {
                            focusManager.moveFocus(if (event.isShiftPressed) FocusDirection.Previous else FocusDirection.Next)
                        }
                        true
                    } else false
                }, supportingText = {
                val size = V1QuickMessages.bytes(formText)
                Text(when {
                    staleEdit -> stringResource(R.string.messages_quick_stale)
                    size > V1QuickMessages.MAX_BYTES -> stringResource(R.string.quick_counter_long, size, templates.size)
                    formText.isNotEmpty() && candidate() == null -> stringResource(R.string.messages_quick_invalid)
                    else -> stringResource(R.string.messages_quick_counter, size, templates.size)
                })
            })
        // On its own line, so the box still fits a small screen with large text.
        Text(stringResource(R.string.quick_limit), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 16.dp))
    }
    Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        Button(modifier = Modifier.weight(1f).heightIn(min = 48.dp).focusRequester(saveFocus)
            .focusProperties { previous = fieldFocus; next = if (index != null) cancelFocus else FocusRequester.Default },
            onClick = {
                candidate()?.let { value ->
                    if (persist(value)) {
                        if (index == null) text = "" else {
                            editingIndex = null
                            editingOriginal = null
                            editText = ""
                        }
                    }
                }
            }, enabled = canSave) {
            Text(stringResource(if (index == null) R.string.messages_quick_save_new else R.string.messages_quick_save_edit))
        }
        if (index != null) {
            OutlinedButton(modifier = Modifier.weight(1f).heightIn(min = 48.dp).focusRequester(cancelFocus)
                .focusProperties { previous = if (canSave) saveFocus else fieldFocus },
                onClick = {
                    focusManager.clearFocus()
                    editingIndex = null
                    editingOriginal = null
                    editText = ""
                }) { Text(stringResource(R.string.messages_quick_cancel)) }
        }
    }
    }
}

/** D-271 request card (DESIGN 4.1): the claimed name only, no Known or Verified mark (SR-6). */
@Composable
internal fun V1ChatRequestCardView(
    card: V1ChatRequestCard,
    busy: Boolean,
    onAnswer: (V1ChatRequestCard, io.github.nbjelanovic.otprotocol.CompanionRequestAnswer) -> Unit,
) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(card.title, style = MaterialTheme.typography.titleMedium)
            Text(V1ChatRequestText.BODY, style = MaterialTheme.typography.bodyMedium)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(onClick = { onAnswer(card, io.github.nbjelanovic.otprotocol.CompanionRequestAnswer.ACCEPT) },
                    enabled = !busy) { Text(V1ChatRequestText.ACCEPT) }
                TextButton(onClick = { onAnswer(card, io.github.nbjelanovic.otprotocol.CompanionRequestAnswer.NOT_NOW) },
                    enabled = !busy) { Text(V1ChatRequestText.NOT_NOW) }
                TextButton(onClick = { onAnswer(card, io.github.nbjelanovic.otprotocol.CompanionRequestAnswer.MUTE) },
                    enabled = !busy) { Text(V1ChatRequestText.MUTE) }
            }
        }
    }
}

/** [V1MessagesScreen]'s open target for a contact's page: this prefix and [V1DirectChatRules.tag]. */
internal const val V1_OPEN_CONTACT_PREFIX = "contact:"

/** [V1MessagesScreen]'s open target for the quick message editor (I-642). */
internal const val V1_OPEN_QUICK_EDITOR = "quick-messages"

/** Task 5: one conversation per group the device holds, and per group that already has messages. */
@Composable
internal fun rememberV1GroupEntries(groups: V1BoardGroupState, groupChat: V1GroupChatState,
    names: V1GroupNameStore = rememberV1GroupNames()): List<V1GroupConversationEntry> = remember(groups, groupChat, names) {
    val active = groups.groups.filter { !it.distrusted }
    // I-583: an ended group shows only while it has messages, so its chat can be deleted.
    val ids = (if (groupChat.available == true) active.filter { it.active }.map { it.groupId } else emptyList()) +
        groupChat.messages.map { it.groupId }
    ids.distinct().map { id ->
        val group = active.firstOrNull { it.groupId == id }
        V1GroupConversationEntry(id, V1GroupNameRules.shown(group, id, names), group,
            V1GroupNameRules.administrator(id, names, groups),
            lastMembers = if (group == null) names.members(id) else emptyList(),
            left = when {
                group == null -> groupChat.left[id]
                group.ended -> V1GroupLeft.ENDED
                else -> null
            },
            lines = groupChat.lines.filter { it.groupId == id },
            notRead = if (group == null) V1GroupNotRead.of(groups) else null)
    }
}
