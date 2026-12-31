package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.*

data class BleConfigurationState(
    val available: Boolean = false,
    val editorSessionId: Long = 0,
    val suggestedDeviceName: String? = null,
    val busy: Boolean = false,
    val deviceName: String? = null,
    val nameRevision: ULong? = null,
    val regionAvailable: Boolean = false,
    val regionSelectionId: Int? = null,
    val regionRevision: ULong? = null,
    val publicProfileAvailable: Boolean = false,
    val publicName: String? = null,
    val publiclyDiscoverable: Boolean? = null,
    val publicRevision: ULong? = null,
    val notice: String = "Device settings are unavailable.",
    /** D-352: what the version check found; null before it is asked (or on a profile that has none). */
    val compatibility: V1DeviceCompatibility? = null,
    /** D-423: how saving the person's one name went; null: not saved on this connection. */
    val nameSave: V1NameSave? = null,
    /** I-558: the setting being saved: waiting for the app's lane to the device, or out. */
    val saving: V1SettingsItem? = null,
    /** I-558: the last save the device did not confirm; it stays until the next save, or until a read shows it. */
    val saveFailed: V1SettingsItem? = null,
) {
    override fun toString() = "BleConfigurationState(available=$available, busy=$busy, name=redacted)"
}

/**
 * D-423: the person's one name is kept twice on the device: in the public profile (what others see) and as the
 * device's own name (its screen). [SAVED] only once the device confirmed both. [HALF]: others see the new name, the
 * device's own name was not confirmed.
 */
enum class V1NameSave { SAVING, SAVED, FAILED, HALF }

/** I-558: what a person saves in Settings and setup. */
enum class V1SettingsItem { NAME, NEARBY, REGION, CLOCK }

/** I-558: one save. It waits when the app is busy with the device, instead of being dropped. */
internal sealed interface V1SettingsWrite {
    val item: V1SettingsItem
    data class DeviceName(val name: V1DeviceName) : V1SettingsWrite {
        override val item get() = V1SettingsItem.NAME
        override fun toString() = "DeviceName(redacted)"
    }
    data class PersonName(val name: String, val visible: Boolean?) : V1SettingsWrite {
        override val item get() = V1SettingsItem.NAME
        override fun toString() = "PersonName(redacted)"
    }
    data class PublicProfile(val name: String, val visible: Boolean) : V1SettingsWrite {
        override val item get() = V1SettingsItem.NEARBY
        override fun toString() = "PublicProfile(redacted)"
    }
    data class Region(val selectionId: Int) : V1SettingsWrite { override val item get() = V1SettingsItem.REGION }
    data object Clock : V1SettingsWrite { override val item get() = V1SettingsItem.CLOCK }
}

/** One authenticated runtime session supplies this owner; it never establishes authority itself. */
internal class BleConfigurationSession(
    private val context: V1NameContext,
    private val isCurrent: () -> Boolean,
    private val allocate: () -> UInt?,
    private val send: (ByteArray) -> Boolean,
    private val civilSample: () -> Pair<UInt,Int>,
    private val changed: (BleConfigurationState) -> Unit,
    private val minorVersion: Int = 2,
    private val allowProfile06: Boolean = false,
    private val sendImmediateLocation: (ByteArray) -> Boolean = send,
    /** Task 5: the group conversation, kept by the runtime across reconnects. */
    private val groupChat: V1GroupChatStore? = null,
    private val onGroupReceived: (V1GroupChatMessage) -> Unit = {},
    /** Task 6: chats outside a group, kept by the runtime across reconnects. */
    private val directChat: V1DirectChatStore? = null,
    private val onDirectReceived: (V1DirectChatEntry, V1DirectMessage) -> Unit = { _, _ -> },
    /** I-501: this phone's own record says whether its device administers the group; the device is then not asked. */
    private val groupAdministratorKnown: (ULong) -> Boolean = { true },
    /** I-542: a group's members as the device just listed them; empty once the group is cleared. */
    private val groupMembersRead: (ULong, List<V1BoardGroupMember>) -> Unit = { _, _ -> },
    /** I-598: what [groupMembersRead] was last told, also by an earlier run of the app. */
    private val groupMembersKnown: (ULong) -> List<V1BoardGroupMember> = { emptyList() },
    /** I-583: a group's own name, from the roster the device just listed. */
    private val groupNameRead: (ULong, String) -> Unit = { _, _ -> },
    /** D-426: the chats with group servers, kept by the runtime across reconnects; null in a build without them. */
    private val serverChat: V1ServerChatStore? = null,
    private val onServerReceived: (ULong, V1ServerMessage) -> Unit = { _, _ -> },
    /** D-398: groups nearby, kept by the runtime across a short Bluetooth drop. */
    private val groupsNearby: V1GroupNearbyStore? = null,
    /** What this app says about itself in the version check. */
    private val appSide: CompanionCompatibilitySide = V1ServerDirect.appSide,
) {
    private val names = V1NameTransaction(V1NameAuthoritySource {
        V1NameAuthority(if(isCurrent()) V1NamePhase.READY else V1NamePhase.DISCONNECTED,context)
    }, sharedExchangeAllocator=allocate)
    private data class RegionPending(val exchange: UInt, val request: CompanionRegionPayload)
    private var regionPending: RegionPending? = null
    private data class PublicPending(val exchange: UInt, val request: CompanionPublicProfilePayload)
    private var publicPending: PublicPending? = null
    /**
     * A group's verified roster, or (requirement 7) a chat outside a group. [binding]: the exact verified scope (a
     * verified group, a Ready chat). I-380: null for a chat the device lists that is not Ready now (reconnecting,
     * renewing its keys); such a chat is named by its ID alone, which is all Share off and State need.
     */
    private class LocationTarget(val group: V1BoardGroupSummary?, val direct: CompanionDirectBinding?,
        val binding: LocationBinding?, val key: V1LocationKey)
    private fun stillCurrent(target: LocationTarget): Boolean =
        if (target.binding != null) {
            (target.group?.let { groupLocationBinding(it) } ?: target.direct?.let { directLocationBinding(it) }) == target.binding
        } else target.direct?.let { directLocationKey(it) } == target.key
    /** One version 2 location command out; a Phone position names no scope (ID and generation 0). */
    private class LocationPending(
        val exchange: UInt,
        val key: V1LocationKey?,
        val operation: CompanionLocationOperation,
        val scopeId: ULong,
        val generation: ULong,
        val result: (CompanionLocationReply?) -> Unit,
    )
    private var locationPending: LocationPending? = null
    private var namePending: V1NameRequest? = null
    /** D-352: the version check in flight. */
    private var compatibilityExchange: UInt? = null
    private var timeExchange: UInt? = null
    private var challenge: ULong? = null
    private var closed = false
    var state = BleConfigurationState(available=true,editorSessionId=context.device,regionAvailable=(minorVersion in listOf(3,CompanionPublicProfileCodec.PROFILE,CompanionConfirmationCodec.PROFILE) || allowProfile06 && minorVersion==6),publicProfileAvailable=(minorVersion==CompanionPublicProfileCodec.PROFILE || allowProfile06 && minorVersion==6),notice="")
        private set
    private val groups: BleGroupRosterSession? = if (minorVersion == CompanionPublicProfileCodec.PROFILE) BleGroupRosterSession(
        isCurrent = isCurrent,
        allocate = allocate,
        send = { exchange, payload -> transmit(CompanionGroupConfigurationCodec.REQUEST_KIND, exchange, payload) },
        changed = { update(state.copy(busy = busy)) },
        asksAdministrator = { group ->
            val compatibility = state.compatibility
            compatibility != null && compatibility.verdict != V1CompatibilityVerdict.CHECKING &&
                compatibility.has(CompanionFeature.GROUP_ADMIN) && !groupAdministratorKnown(group)
        },
        onCleared = { id, deleteChat ->
            groupChat?.groupCleared(id, deleteChat)
            // I-583: a chat that stays still names its senders.
            if (groupChat?.messages?.any { it.groupId == id } != true) groupMembersRead(id, emptyList())
        },
        onListed = { listed, complete ->
            groupChat?.groupsListed(listed, groupMembersKnown, complete)
            listed.forEach {
                groupMembersRead(it.groupId, it.members)
                groupNameRead(it.groupId, it.name)
            }
        },
        lanePressed = { directGoesFirst(false) },
    ) else null

    private val groupMessages: BleGroupMessageSession? = if (groups != null && groupChat != null) BleGroupMessageSession(
        store = groupChat,
        isCurrent = isCurrent,
        allocate = allocate,
        send = { exchange, payload -> transmit(CompanionGroupConfigurationCodec.REQUEST_KIND, exchange, payload) },
        changed = { update(state.copy(busy = busy)) },
        onReceived = onGroupReceived,
        comingGroups = {
            val compatibility = state.compatibility
            if (compatibility == null || compatibility.verdict == V1CompatibilityVerdict.CHECKING ||
                !compatibility.has(CompanionFeature.GROUP_COMING)) emptyList()
            else boardGroupState().groups.filter { it.active }.map { it.groupId }
        },
        activeGroups = { boardGroupState().groups.filter { it.active }.map { it.groupId } },
    ) else null
    private val direct: BleDirectSession? = if (groups != null && directChat != null) BleDirectSession(
        store = directChat,
        isCurrent = isCurrent,
        allocate = allocate,
        send = { exchange, payload -> transmit(CompanionDirectConfigurationCodec.REQUEST_KIND, exchange, payload) },
        changed = { update(state.copy(busy = busy)) },
        onReceived = onDirectReceived,
        deviceHas = { feature ->
            state.compatibility?.let { it.verdict != V1CompatibilityVerdict.CHECKING && it.has(feature) } == true
        },
    ).also { it.connected() } else null

    fun directChatState(): V1DirectChatState = direct?.state() ?: directChat?.state() ?: V1DirectChatState(available = false)
    /** [laneFree] false: the runtime's shared lane is held for a moment (I-330); the request waits its turn. */
    fun submitDirect(action: V1DirectAction, laneFree: Boolean = true): Boolean =
        !closed && direct?.submit(action, laneFree = laneFree && !busy) == true
    fun pollDirect(): Boolean = !closed && !busy && direct?.poll() == true
    /** Follow-up questions about chats are waiting; the runtime asks again at once. */
    val directWaiting: Boolean get() = direct?.waiting == true
    fun directPollDelayMillis(): Long? = direct?.pollDelayMillis()
    /** I-511: a chat restart, and right after connecting the chats, go before the group reads. */
    fun directGoesFirst(groupsWaiting: Boolean): Boolean = !closed && direct?.goesFirst(groupsWaiting) == true
    fun pollDirectFirst(groupsWaiting: Boolean): Boolean = !closed && !busy && direct?.pollFirst(groupsWaiting) == true
    val directStartingAgain: Boolean get() = direct?.startingAgain == true
    /** The read of the groups that let a chat question go first. */
    val groupReadHeld: Boolean get() = !closed && groups?.readHeld == true
    fun resumeGroupRead() { if (!closed && !busy) groups?.resumeRead() }

    /** Set when the board has more texts waiting; the runtime asks again at once. */
    var groupMessagesWaiting = false
        private set

    private val serverChats: BleServerChatSession? = if (groups != null && serverChat != null) BleServerChatSession(
        store = serverChat,
        isCurrent = isCurrent,
        allocate = allocate,
        send = { exchange, payload -> transmit(CompanionGroupConfigurationCodec.REQUEST_KIND, exchange, payload) },
        changed = { update(state.copy(busy = busy)) },
        enabled = {
            state.compatibility?.let {
                it.verdict != V1CompatibilityVerdict.CHECKING && it.has(CompanionFeature.SERVER_DIRECT)
            } == true
        },
        groups = {
            boardGroupState().takeIf { it.available && !it.busy }?.groups?.filter { it.active }?.map { it.groupId }
        },
        onReceived = onServerReceived,
    ) else null

    /** D-426: the device can be asked about chats with group servers. */
    val serverChatsPollable: Boolean get() = !closed && serverChats?.pollable == true
    val serverChatsWaiting: Boolean get() = !closed && serverChats?.waiting == true
    fun serverChatsTick() { if (!closed) serverChats?.tick() }
    fun serverChatsDescribed(): Set<ULong> = if (closed) emptySet() else serverChats?.described.orEmpty()
    fun sendServerText(groupId: ULong, text: String, laneFree: Boolean): Boolean =
        !closed && serverChats?.sendText(groupId, text, laneFree && !busy) == true
    /** False without the chats on this connection; the store then keeps the choice for the next one. */
    fun turnServerChat(groupId: ULong, on: Boolean): Boolean {
        if (closed) return false
        serverChats?.turn(groupId, on) ?: return false
        return true
    }
    fun refreshServerChat(groupId: ULong) { if (!closed) serverChats?.refresh(groupId) }
    fun pollServerChats(): Boolean = !closed && !busy && serverChats?.next() == true

    private val nearbyGroups: BleGroupNearbySession? = if (groups != null && groupsNearby != null) BleGroupNearbySession(
        store = groupsNearby,
        isCurrent = isCurrent,
        allocate = allocate,
        send = { exchange, payload -> transmit(CompanionGroupConfigurationCodec.REQUEST_KIND, exchange, payload) },
        changed = { update(state.copy(busy = busy)) },
        enabled = {
            state.compatibility?.let {
                it.verdict != V1CompatibilityVerdict.CHECKING && it.has(CompanionFeature.GROUPS_NEARBY)
            } == true
        },
        groups = {
            boardGroupState().takeIf { it.available && !it.busy }?.groups?.filter { it.active }?.map { it.groupId }
        },
        onJoining = { groups.nearbyJoinStarted() },
    ) else null

    fun groupNearbyState(): V1GroupNearbyState = if (closed) V1GroupNearbyState() else nearbyGroups?.state() ?: V1GroupNearbyState()
    /** [laneFree] false: the runtime's shared lane is held for a moment; what was tapped waits its turn. */
    fun submitGroupNearby(action: V1GroupNearbyAction, laneFree: Boolean = true): Boolean =
        !closed && nearbyGroups?.submit(action, laneFree && !busy) == true
    val groupNearbyPollable: Boolean get() = !closed && nearbyGroups?.pollable == true
    val groupNearbyTapWaiting: Boolean get() = !closed && nearbyGroups?.tapWaiting == true
    val groupNearbyWaiting: Boolean get() = !closed && nearbyGroups?.waiting == true
    fun groupNearbyTick() { if (!closed) nearbyGroups?.tick() }
    fun pollGroupNearby(): Boolean = !closed && !busy && nearbyGroups?.next() == true

    // I-212: the members' positions the board received, read while a group shares location.
    private val groupLocations: BleGroupLocationSession? = if (groups != null) BleGroupLocationSession(
        isCurrent = isCurrent,
        allocate = allocate,
        send = { exchange, payload -> transmit(CompanionGroupConfigurationCodec.REQUEST_KIND, exchange, payload) },
        changed = { update(state.copy(busy = busy)) },
    ) else null
    /** Set when the board has more positions of the group being read; the runtime asks again at once. */
    var groupLocationsWaiting = false
        private set
    private fun locationGroupIds() = boardGroupState().groups.filter { it.active && it.locationRule in 1..2 }
        .map { it.groupId }

    /** Positions can be asked for: a group shares location and the board did not refuse. */
    val groupLocationsPollable: Boolean get() = groupLocations != null && !groupLocations.unsupported &&
        locationGroupIds().isNotEmpty()

    fun pollGroupLocations(): Boolean {
        groupLocationsWaiting = false
        return !closed && !busy && groupLocationsPollable && groupLocations?.poll(locationGroupIds()) == true
    }

    val busy: Boolean get() = compatibilityExchange != null || namePending != null || timeExchange != null || regionPending != null ||
        publicPending != null || groups?.laneBusy == true || locationPending != null || groupMessages?.busy == true ||
            groupLocations?.busy == true || direct?.busy == true || serverChats?.busy == true ||
            nearbyGroups?.busy == true

    fun groupChatState(): V1GroupChatState = groupMessages?.state() ?: V1GroupChatState(available = groupChat?.available,
        notice = groupChat?.notice, noticeGroup = groupChat?.noticeGroup,
        notices = groupChat?.noticesByGroup.orEmpty())

    /**
     * Group texts can be asked for: the board has a group. After an "unavailable" answer the poll timer keeps
     * running and the session itself waits before asking again (2026-12-22 night bench).
     */
    val groupChatPollable: Boolean get() = groupMessages != null && boardGroupState().groups.any { it.active }

    /**
     * [laneFree] false: the runtime's shared lane is held for a moment (I-331); the text waits its turn. Another request
     * of this session's (a chat or group poll) makes it wait too. Every refusal says why in the group chat.
     */
    fun sendGroupText(groupId: ULong, text: String, laneFree: Boolean = true): Boolean {
        val messages = groupMessages ?: run { groupChat?.refuse(V1GroupSendGuard.UNAVAILABLE, groupId); return false }
        if (closed) return messages.refuse(groupId, V1GroupSendGuard.LINK_CHANGED)
        if (boardGroupState().groups.none { it.groupId == groupId && it.active }) {
            return messages.refuse(groupId, V1GroupSendGuard.NO_GROUP)
        }
        return messages.sendText(groupId, text, laneFree = laneFree && !busy)
    }

    /** I-331: a text of the person's can go now; the runtime sends it before any automatic question. */
    val groupSendWaiting: Boolean get() = !closed && !updateNeeded && groupMessages?.waiting == true
    fun sendWaitingGroupText(): Boolean = !closed && !busy && groupMessages?.sendWaiting() == true

    fun pollGroupMessages(): Boolean {
        groupMessagesWaiting = false
        return !closed && !busy && groupChatPollable && groupMessages?.poll() == true
    }

    fun boardGroupState(): V1BoardGroupState {
        val state = groups?.state ?: return V1BoardGroupState()
        val locations = groupLocations?.locations.orEmpty()
        return if (locations.isEmpty()) state else state.copy(locations = locations)
    }

    /**
     * [laneFree] false: the runtime's shared lane is held for a moment. I-202: a tapped group action that finds the
     * lane or this session busy with a background question waits its turn; the read-only questions are skipped.
     */
    fun submitBoardGroupAction(action: V1BoardGroupAction, laneFree: Boolean = true): Boolean =
        !closed && groups?.submit(action, laneFree = laneFree && !busy) == true

    /** I-550: the groups wait to be read again, with the ones shown kept meanwhile. */
    val groupRereadDue: Boolean get() = !closed && groups?.rereadDue == true
    fun rereadGroups(): Boolean = !closed && !busy && groups?.reread() == true
    /** I-550: a group join is under way; what can wait does. */
    val groupJoinRunning: Boolean get() = !closed && groups?.joinRunning == true
    /** I-551: asks whether the live groups are still as shown. */
    fun checkGroups(): Boolean = !closed && !busy && groups?.check() == true

    /** I-202: a tapped group action waits for the lane; the runtime sends it as soon as the lane is free. */
    val groupActionWaiting: Boolean get() = !closed && groups?.actionWaiting == true
    fun sendWaitingGroupAction(): Boolean = !closed && !busy && groups?.sendWaiting() == true

    fun groupLocationBinding(group: V1BoardGroupSummary): LocationBinding? {
        if (closed || !isCurrent()) return null
        val current = groups?.locationGroup(group) ?: return null
        return LocationBinding(
            LocationAudience(LocationAudienceKind.GROUP, current.scope.groupId.toLong(),
                group.version.toLong(), rosterAuthority = current),
            context.device,
        )
    }

    /**
     * Requirement 7: a Ready chat's location audience. Scope id: the first 8 bytes of the chat's
     * scope (little-endian); generation: its current traffic generation.
     */
    fun directLocationBinding(chat: CompanionDirectBinding): LocationBinding? {
        if (closed || !isCurrent()) return null
        val conversation = direct?.readyConversation(chat) ?: return null
        val id = directScopeId(chat)
        val generation = conversation.generation.toLong()
        if (id == 0L || generation <= 0L) return null
        return LocationBinding(LocationAudience(LocationAudienceKind.DIRECT, id, generation), context.device)
    }

    private fun directScopeId(chat: CompanionDirectBinding): Long {
        val scope = chat.scope
        var id = 0L
        for (i in 7 downTo 0) id = (id shl 8) or (scope[i].toLong() and 0xff)
        return id
    }

    /**
     * I-380: the location key of any chat the device lists, Ready or not. The device keeps sharing per chat by this
     * ID, and its Share off and State take the ID alone, so sharing can be read and turned off while the chat is
     * reconnecting or renewing its keys.
     */
    fun directLocationKey(chat: CompanionDirectBinding): V1LocationKey? {
        if (closed || !isCurrent() || direct?.listed(chat) != true) return null
        return directScopeId(chat).takeIf { it != 0L }?.let { V1LocationKey(LocationAudienceKind.DIRECT, it) }
    }

    /**
     * Every verified group whose rule allows sharing and every chat the device lists: what the device may share
     * with. A chat that is not Ready now (I-380) has no exact scope: only Share off and State go for it.
     */
    private fun locationTargets(): List<LocationTarget> {
        if (closed || !isCurrent()) return emptyList()
        val groupTargets = boardGroupState().groups.filter { it.active && it.locationRule in 1..2 }
            .mapNotNull { group -> groupLocationBinding(group)?.let { LocationTarget(group, null, it, it.audience.key) } }
        val chatTargets = direct?.listedBindings().orEmpty().mapNotNull { chat ->
            val binding = directLocationBinding(chat)
            val key = binding?.audience?.key ?: directLocationKey(chat) ?: return@mapNotNull null
            LocationTarget(null, chat, binding, key)
        }
        return groupTargets + chatTargets
    }

    private fun locationTarget(key: V1LocationKey): LocationTarget? =
        locationTargets().firstOrNull { it.key == key }

    /** The chats and groups whose location state can be read now. */
    fun locationKeys(): List<V1LocationKey> = locationTargets().map { it.key }

    /**
     * D-286 to D-291, version 2: Share on, Share off, State or Request location for one chat or group the device
     * may share with now. Share on and Request name the exact verified scope; the device checks it again.
     */
    fun sendLocation(key: V1LocationKey, operation: CompanionLocationOperation,
        result: (CompanionLocationReply?) -> Unit): Boolean {
        if (operation == CompanionLocationOperation.PHONE_POSITION || !operation.version2) return false
        if (operation == CompanionLocationOperation.REQUEST && key.kind != LocationAudienceKind.DIRECT) return false
        val target = locationTarget(key) ?: return false
        // I-380: without the exact scope (a chat that is not Ready) only Share off and State go.
        if (target.binding == null && operation != CompanionLocationOperation.SHARE_OFF &&
            operation != CompanionLocationOperation.STATE) return false
        return sendLocation(target, operation, null, result)
    }

    /** This phone's fix for every chat and group the device shares while it has no GPS fix of its own. */
    fun sendPhonePosition(fix: PhoneLocationFix, result: (CompanionLocationReply?) -> Unit): Boolean =
        sendLocation(null, CompanionLocationOperation.PHONE_POSITION, fix, result)

    /** The runtime hears every location answer (null: none came), including a queued Share off's. */
    var onLocationAnswer: (V1LocationKey?, CompanionLocationReply?) -> Unit = { _, _ -> }

    private fun sendLocation(
        target: LocationTarget?,
        operation: CompanionLocationOperation,
        fix: PhoneLocationFix?,
        result: (CompanionLocationReply?) -> Unit,
    ): Boolean {
        if (closed || !isCurrent() || busy) return false
        if (target != null && !stillCurrent(target)) return false
        if (fix != null && (fix.capturedAtMs <= 0L || fix.ageMs !in 0L until PHONE_FIX_FRESH_MS)) return false
        val group = target?.group
        val request = when {
            target == null -> CompanionLocationCodec.phonePosition(
                checkNotNull(fix).capturedAtMs.toULong(), fix.ageMs.toInt(), fix.latitudeE4, fix.longitudeE4)
            group != null -> {
                val scope = groups?.locationGroup(group)?.scope ?: return false
                CompanionLocationRequest(
                    operation = operation, kind = CompanionLocationCodec.GROUP_KIND, slot = group.slot,
                    scopeId = scope.groupId, generation = group.version.toULong(),
                    adminFingerprint = scope.adminFingerprint, rosterDigest = scope.rosterDigest,
                )
            }
            else -> CompanionLocationRequest(
                operation = operation, kind = CompanionLocationCodec.DIRECT_KIND, slot = CompanionLocationCodec.DIRECT_SLOT,
                // I-380: a chat that is not Ready is named by its ID alone (generation 0).
                scopeId = target.key.scopeId.toULong(),
                generation = (target.binding?.audience?.generation ?: 0L).toULong(),
            )
        }
        val payload = CompanionLocationCodec.encode(request) ?: return false
        val exchange = allocate() ?: return false
        if (target != null && !stillCurrent(target)) return false
        val pending = LocationPending(exchange, target?.key, operation, request.scopeId,
            request.generation, result)
        locationPending = pending
        // Keep the coordinate buffer inside this dispatch. No observer runs between admission and the write.
        val write = if (fix == null) send else sendImmediateLocation
        val sent = runCatching { transmit(CompanionLocationCodec.REQUEST_KIND, exchange, payload, write) }
            .getOrDefault(false)
        if (locationPending === pending) {
            if (sent) update(state.copy(busy = true)) else finishLocation(pending, null)
        }
        return true
    }

    private fun finishLocation(pending: LocationPending, reply: CompanionLocationReply?) {
        locationPending = null
        update(state.copy(busy = busy))
        runCatching { onLocationAnswer(pending.key, reply) }
        pending.result(reply)
    }

    /**
     * D-352: the version check, the first command on a profile 5 link. The device answers with its step, the oldest
     * app step it serves and its features; until then the other commands wait.
     */
    fun checkCompatibility(): Boolean {
        if (closed || !isCurrent() || busy || minorVersion != CompanionPublicProfileCodec.PROFILE) return false
        val payload = CompanionCompatibilityCodec.encodeRequest(appSide) ?: return false
        val exchange = allocate() ?: return false
        if (!isCurrent()) return false
        compatibilityExchange = exchange
        update(state.copy(busy = true, compatibility = V1DeviceCompatibility.CHECKING))
        return transmit(CompanionCompatibilityCodec.REQUEST_KIND, exchange, payload)
    }

    /** The version check found the app or the device must be updated: only name, time and status reads go on. */
    val updateNeeded: Boolean get() = state.compatibility?.updateNeeded == true

    private fun finishCompatibility(reply: CompanionCompatibilityReply?) {
        compatibilityExchange = null
        found(V1DeviceCompatibility.from(reply, appSide))
    }

    private fun found(compatibility: V1DeviceCompatibility) {
        update(state.copy(busy = busy, compatibility = compatibility))
        if (compatibility.updateNeeded) dropWaitingForUpdate()
    }

    /**
     * #581 review: what the person tapped while the version check was out never goes once an update is needed. Each
     * says so where it was tapped, as when the link closes; nothing waits for the whole session. A group text stays in
     * its queue on this phone (D-481).
     */
    private fun dropWaitingForUpdate() {
        serverChats?.dropWaiting()
        nearbyGroups?.dropWaiting()
        groups?.dropWaiting(GROUP_ACTION_UPDATE_NEEDED)
        direct?.dropWaiting(V1DirectChatRules.ACTION_UPDATE_NEEDED)
        failWaitingWrite()
        update(state.copy(busy = busy))
    }

    /**
     * #581 review: a version check answer this app can't read (a later version, an unknown status) comes from a device
     * newer than this app: "Update the MeshTrail app", never a dropped link. True when it answered a command of ours.
     */
    /**
     * #581 bench: the device refused the version check's write. A device from before the version check refuses the
     * unknown kind; it is served as before, with every feature, at once (TRANSITION, remove before the V1 release).
     */
    fun compatibilityRefused(): Boolean {
        if (closed || !isCurrent() || compatibilityExchange == null) return false
        finishCompatibility(null)
        return true
    }

    /**
     * I-523: a busy board never took the version check. It says nothing about the board's age, so the runtime asks
     * again. True when the version check was the command out.
     */
    fun compatibilityNotTaken(): Boolean {
        if (closed || !isCurrent() || compatibilityExchange == null) return false
        compatibilityExchange = null
        update(state.copy(busy = busy))
        return true
    }

    /**
     * OT-0632 (firmware #644): the board refused the command now out with ATT 0x06: it lacks that kind or operation.
     * The feature behind it is off for this connection (its controls say "Update your device to use this"), and the
     * command ends as unanswered at once. True when a command of ours was out.
     */
    fun commandNotSupported(): Boolean {
        if (closed || !isCurrent()) return false
        val exchange = pendingExchange() ?: return false
        if (compatibilityExchange == exchange) {
            finishCompatibility(null)
            return true
        }
        val feature = groupMessages?.takeIf { it.pendingExchange == exchange }?.pendingFeature
            ?: groups?.takeIf { it.pendingExchange == exchange }?.pendingFeature
            ?: direct?.takeIf { it.pendingExchange == exchange }?.pendingFeature
            ?: when {
                groupLocations?.pendingExchange == exchange -> CompanionFeature.GROUP_LOCATIONS
                serverChats?.pendingExchange == exchange -> CompanionFeature.SERVER_DIRECT
                nearbyGroups?.pendingExchange == exchange -> CompanionFeature.GROUPS_NEARBY
                regionPending?.exchange == exchange -> CompanionFeature.REGION_CONFIGURATION
                publicPending?.exchange == exchange -> CompanionFeature.PUBLIC_PROFILE_NAME
                else -> null
            }
        val compatibility = state.compatibility
        if (feature != null && compatibility != null && compatibility.verdict != V1CompatibilityVerdict.CHECKING)
            update(state.copy(compatibility = compatibility.without(feature)))
        lost(exchange)
        return true
    }

    fun unreadableCompatibility(exchange: UInt): Boolean {
        if (closed || !isCurrent() || exchange == 0u || pendingExchange() != exchange) return false
        val newer = V1DeviceCompatibility(V1CompatibilityVerdict.APP_UPDATE_NEEDED)
        if (compatibilityExchange == exchange) {
            compatibilityExchange = null
            found(newer)
            return true
        }
        update(state.copy(compatibility = newer))
        lost(exchange)
        dropWaitingForUpdate()
        return true
    }

    // I-558 (2026-12-27 bench): Save name was dropped without a word while the app was busy with the device.
    private var write: V1SettingsWrite? = null
    private var writeSent = false
    private var writeConfirmed = false
    private var writeReads = 0
    private var failedWrite: V1SettingsWrite? = null
    val settingsWriteOut: Boolean get() = write != null
    val settingsWriteWaiting: Boolean get() = !closed && write != null && !writeSent
    private fun take(value: V1SettingsWrite, sent: Boolean) {
        write=value;writeSent=sent;writeConfirmed=false;writeReads=0;failedWrite=null
        state=state.copy(saving=value.item,saveFailed=null)
    }
    /** Sends [value] now, on a free lane. False: not sent. */
    fun sendWrite(value: V1SettingsWrite): Boolean {
        if(closed || !isCurrent() || busy || write!=null) return false
        val before=state
        take(value,sent=true)
        if(start(value)) return true
        // Turned away without a request; one the link did not take has already failed.
        if(write===value) { write=null;state=state.copy(saving=null,saveFailed=before.saveFailed) }
        return false
    }
    /** Keeps [value] until the lane is free ([sendWaitingWrite]); one at a time. */
    fun holdWrite(value: V1SettingsWrite): Boolean {
        if(closed || !isCurrent() || !state.available || write!=null) return false
        val valid=when(value) {
            is V1SettingsWrite.PersonName -> V1DeviceName.create(value.name)!=null
            is V1SettingsWrite.PublicProfile -> V1PublicName.create(value.name)!=null && CompanionPublicProfileCodec.validName(value.name)
            is V1SettingsWrite.Region -> RegionSelectionCatalog.find(value.selectionId)!=null
            is V1SettingsWrite.DeviceName, V1SettingsWrite.Clock -> true
        }
        if(!valid) return false
        take(value,sent=false)
        update(state)
        return true
    }
    /** The lane is free: the save goes. What was being read meanwhile may have cleared a revision it needs; that is read first. */
    fun sendWaitingWrite(): Boolean {
        val value=write ?: return false
        if(closed || writeSent || busy) return false
        val read=missingRead(value)
        if(read!=null) {
            if(writeReads++<MAX_WRITE_READS && read()) return true
            failWaitingWrite()
            return false
        }
        writeSent=true
        if(start(value)) return true
        if(write===value) { writeSent=false;failWaitingWrite() }
        return false
    }
    fun failWaitingWrite() {
        val value=write ?: return
        if(writeSent) return
        write=null;failedWrite=value
        update(state.copy(saving=null,saveFailed=value.item))
    }
    private fun start(value: V1SettingsWrite): Boolean = when(value) {
        is V1SettingsWrite.DeviceName -> writeName(value.name)
        is V1SettingsWrite.PersonName -> savePersonName(value.name,value.visible)
        is V1SettingsWrite.PublicProfile -> writePublicProfile(value.name,value.visible)
        is V1SettingsWrite.Region -> writeRegion(value.selectionId)
        V1SettingsWrite.Clock -> synchronizeTime()
    }
    private fun missingRead(value: V1SettingsWrite): (() -> Boolean)? {
        val public=value is V1SettingsWrite.PublicProfile || value is V1SettingsWrite.PersonName && state.publicProfileAvailable
        return when {
            value==V1SettingsWrite.Clock -> null
            value !is V1SettingsWrite.Region && state.nameRevision==null -> ::readName
            (public || value is V1SettingsWrite.Region) && state.regionRevision==null -> ::readRegion
            public && state.publicRevision==null -> ::readPublicProfile
            else -> null
        }
    }
    /** The save's own answer decides how it ended, once none of its requests is out. */
    private fun settledWrite(next: BleConfigurationState): BleConfigurationState {
        val value=write
        if(value==null) {
            val failed=failedWrite ?: return next
            // The answer was lost, but the device has it: a later read shows so.
            val kept=when(failed) {
                is V1SettingsWrite.DeviceName -> next.nameRevision!=null && next.deviceName==failed.name.value
                is V1SettingsWrite.PersonName -> next.nameSave==V1NameSave.SAVED || next.nameRevision!=null &&
                    next.deviceName==failed.name && (!next.publicProfileAvailable || next.publicName==failed.name)
                is V1SettingsWrite.PublicProfile -> next.publicRevision!=null && next.publiclyDiscoverable==failed.visible
                is V1SettingsWrite.Region -> next.regionRevision!=null && next.regionSelectionId==failed.selectionId
                V1SettingsWrite.Clock -> false
            }
            if(!kept) return next
            failedWrite=null
            return next.copy(saveFailed=null)
        }
        if(!writeSent || namePending!=null || regionPending!=null || publicPending!=null || timeExchange!=null) return next
        write=null
        val saved=if(value is V1SettingsWrite.PersonName) next.nameSave==V1NameSave.SAVED else writeConfirmed
        if(!saved) failedWrite=value
        return next.copy(saving=null,saveFailed=if(saved) null else value.item)
    }
    /** A save this link ends without: the same device's next connection says it was not saved. */
    val unsavedWrite: V1SettingsWrite? get() = (write ?: failedWrite)?.takeIf { it!=V1SettingsWrite.Clock }
    fun recallUnsaved(value: V1SettingsWrite) { failedWrite=value;state=state.copy(saveFailed=value.item) }
    private companion object { const val MAX_WRITE_READS = 4 }

    fun readRegion(): Boolean = startRegion(CompanionRegionPayload(1))
    fun writeRegion(selectionId: Int): Boolean {
        if(RegionSelectionCatalog.find(selectionId)==null) return false
        val revision=state.regionRevision ?: return false
        if(revision==ULong.MAX_VALUE) return false
        return startRegion(CompanionRegionPayload(2,revision=revision,selectionId=selectionId))
    }
    private fun startRegion(request: CompanionRegionPayload): Boolean {
        if(closed || !isCurrent() || busy || !(minorVersion in listOf(3,CompanionPublicProfileCodec.PROFILE,CompanionConfirmationCodec.PROFILE) || allowProfile06 && minorVersion==6)) return false
        val exchange=allocate() ?: return false
        if(!isCurrent()) return false
        regionPending=RegionPending(exchange,request)
        update(clearPublic(state).copy(busy=true,regionRevision=null,notice="Waiting for your device to confirm its region."))
        return transmit(6,exchange,checkNotNull(CompanionConfigurationCodec.encodeRegion(request)))
    }
    private fun uncertainRegion() = update(state.copy(busy=false,regionRevision=null,
        notice="Couldn't confirm the radio region.\nTry again."))
    private fun clearPublic(value: BleConfigurationState) = value.copy(publicName=null, publiclyDiscoverable=null, publicRevision=null)
    private fun publicPrerequisites(): Boolean = state.available && state.nameRevision?.let { it>0uL }==true &&
        state.deviceName?.let(V1DeviceName::create)!=null && state.regionAvailable &&
        state.regionRevision?.let { it>0uL }==true && state.regionSelectionId?.let(RegionSelectionCatalog::find)!=null
    fun readPublicProfile(): Boolean = startPublic(CompanionPublicProfilePayload(1))
    fun writePublicProfile(name: String, visible: Boolean): Boolean {
        val revision=state.publicRevision ?: return false
        if(V1PublicName.create(name)==null || !CompanionPublicProfileCodec.validName(name) || revision==ULong.MAX_VALUE) return false
        return startPublic(CompanionPublicProfilePayload(2,revision=revision,name=name,visible=visible))
    }
    private fun startPublic(request: CompanionPublicProfilePayload): Boolean {
        if(closed || !isCurrent() || busy || !state.publicProfileAvailable || !publicPrerequisites()) return false
        val payload=CompanionPublicProfileCodec.encode(request) ?: return false
        val exchange=allocate() ?: return false
        if(!isCurrent()) return false
        publicPending=PublicPending(exchange,request)
        update(clearPublic(state).copy(busy=true,notice="Waiting for your device to confirm your profile."))
        return transmit(CompanionPublicProfileCodec.REQUEST,exchange,payload)
    }
    private fun uncertainPublic() = update(clearPublic(state).copy(busy=false,nameSave=nameSaveLost(),
        notice="Couldn't confirm your profile.\nTry again."))
    /** D-423: the name being saved to both places; kept after a failure, so a later read can show it was saved. */
    private var savingName: V1DeviceName? = null
    /**
     * D-423: saves the person's one name as the public name first, then as the device's own name. [visible] null keeps
     * Discoverable as the device has it. A half that already holds the name is not written again, so saving once more
     * after a failure does only what is missing.
     */
    fun savePersonName(value: String, visible: Boolean? = null): Boolean {
        val name=V1DeviceName.create(value) ?: return false
        if(state.nameRevision==null || state.nameRevision==ULong.MAX_VALUE) return false
        val keep=visible ?: state.publiclyDiscoverable ?: false
        // A device without a public profile has only its own name.
        val publicDone=!state.publicProfileAvailable ||
            state.publicRevision!=null && state.publicName==value && state.publiclyDiscoverable==keep
        val before=savingName to state.nameSave
        savingName=name
        state=state.copy(nameSave=V1NameSave.SAVING)
        val started=if(publicDone) writeName(name) else writePublicProfile(value,keep)
        if(!started) {
            // Turned away without a request, or the link did not take it (then a failure is already said).
            if(state.nameSave==V1NameSave.SAVING) { savingName=before.first;update(state.copy(nameSave=before.second)) }
            return false
        }
        return true
    }
    /** The public name is confirmed: the device's own name follows in the same step. */
    private fun continueNameSave(): Boolean {
        val name=savingName?.takeIf { state.nameSave==V1NameSave.SAVING } ?: return false
        if(state.deviceName==name.value) { savingName=null;state=state.copy(nameSave=V1NameSave.SAVED);return false }
        if(!writeName(name) && state.nameSave==V1NameSave.SAVING) state=state.copy(nameSave=V1NameSave.HALF)
        return true
    }
    private fun nameSaveLost(half: Boolean=false): V1NameSave? =
        if(state.nameSave==V1NameSave.SAVING) if(half) V1NameSave.HALF else V1NameSave.FAILED else state.nameSave
    /** A failure is over once the device itself reports the name in both places (its answer was only lost). */
    private fun settledNameSave(value: BleConfigurationState): BleConfigurationState {
        val name=savingName?.value ?: return value
        if(value.nameSave!=V1NameSave.FAILED && value.nameSave!=V1NameSave.HALF) return value
        if(value.deviceName!=name || value.nameRevision==null || value.publicName!=name) return value
        savingName=null
        return value.copy(nameSave=V1NameSave.SAVED)
    }
    fun readName(): Boolean = startName { names.beginRead() }
    fun writeName(name: V1DeviceName): Boolean {
        val revision=state.nameRevision ?: return false
        return startName { names.beginWrite(name,revision) }
    }
    private fun startName(create: () -> V1NameRequest?): Boolean {
        if(closed || !isCurrent() || minorVersion==6 && !allowProfile06 || busy) return false
        val request=create() ?: return false
        if(!isCurrent()) return false
        namePending=request
        update(clearPublic(state).copy(busy=true,nameRevision=null,notice="Waiting for your device to confirm its name."))
        return transmit(4,request.exchangeId,request.encodedPayload())
    }
    fun synchronizeTime(): Boolean {
        if(closed || !isCurrent() || minorVersion==6 && !allowProfile06 || busy) return false
        val id=allocate() ?: return false
        if(!isCurrent()) return false
        timeExchange=id;challenge=null
        update(state.copy(busy=true,notice="Setting your device clock."))
        return transmit(5,id,checkNotNull(CompanionConfigurationCodec.encodeTime(CompanionTimePayload(1))))
    }
    private fun transmit(kind: Int,id: UInt,payload: ByteArray, write: (ByteArray) -> Boolean = send): Boolean {
        if(closed || !isCurrent()) return false
        val wire=CompanionConfigurationCodec.encodeFrame(CompanionConfigurationFrame(kind,context.sessionNonce,id,payload,minorVersion),allowProfile06=allowProfile06)
            ?: return false
        if(write(wire)) return true
        if(compatibilityExchange==id) { finishCompatibility(null); return false }
        if(namePending?.exchangeId==id || timeExchange==id || regionPending?.exchange==id || publicPending?.exchange==id) lost(id)
        return false
    }
    fun receive(frame: CompanionConfigurationFrame): Boolean {
        if(closed || !isCurrent() || minorVersion==6 && !allowProfile06 || frame.sessionNonce!=context.sessionNonce || frame.minorVersion!=minorVersion) return false
        if (frame.kind == CompanionCompatibilityCodec.RESPONSE_KIND) {
            val reply = CompanionCompatibilityCodec.decodeReply(frame.payload) ?: return false
            if (compatibilityExchange == frame.exchangeId) {
                finishCompatibility(reply)
                return true
            }
            // D-352: a device that no longer serves this app answers any other command with the version check's
            // reply (app_update_needed) instead of that command's result.
            if (pendingExchange() != frame.exchangeId || reply.status != CompanionCompatibilityStatus.APP_UPDATE_NEEDED) return false
            update(state.copy(compatibility = V1DeviceCompatibility.from(reply, appSide)))
            lost(frame.exchangeId)
            dropWaitingForUpdate()
            return true
        }
        if (frame.kind == CompanionLocationCodec.RESPONSE_KIND) {
            val pending = locationPending ?: return false
            if (pending.exchange != frame.exchangeId) return false
            val reply = CompanionLocationCodec.decodeReply(frame.payload, pending.operation,
                pending.scopeId, pending.generation)
            if (reply == null) return false
            finishLocation(pending, reply)
            return true
        }
        if (frame.kind == CompanionDirectConfigurationCodec.RESPONSE_KIND) {
            if (direct?.pendingExchange != frame.exchangeId) return false
            return direct.receive(frame.exchangeId, frame.payload)
        }
        if (frame.kind == CompanionGroupConfigurationCodec.RESPONSE_KIND) {
            if (groupMessages?.pendingExchange == frame.exchangeId) {
                return groupMessages.receive(frame.exchangeId,
                    CompanionGroupConfigurationCodec.decodeResult(frame.payload)) { groupMessagesWaiting = it }
            }
            if (serverChats?.pendingExchange == frame.exchangeId) return serverChats.receive(frame.exchangeId, frame.payload)
            if (nearbyGroups?.pendingExchange == frame.exchangeId) return nearbyGroups.receive(frame.exchangeId, frame.payload)
            if (groupLocations?.pendingExchange == frame.exchangeId) {
                val taken = groupLocations.receive(frame.exchangeId,
                    CompanionGroupConfigurationCodec.decodeResult(frame.payload)) { groupLocationsWaiting = it }
                update(state.copy(busy = busy))
                return taken
            }
            return groups?.receive(frame.exchangeId, frame.payload) == true
        }
        val profile=publicPending
        if(frame.kind==CompanionPublicProfileCodec.RESPONSE && profile?.exchange==frame.exchangeId) {
            publicPending=null
            val result=CompanionPublicProfileCodec.decode(frame.payload)
            val request=profile.request
            val absent=result?.kind==0x81 && request.kind==1 && result.revision==0uL && result.name.isEmpty() && result.visible
            val named=result!=null && V1PublicName.create(result.name)!=null
            val snapshot=result?.kind==0x81 && request.kind==1 && named && result.revision>0uL
            val applied=result?.kind==0x82 && request.kind==2 && named && request.revision!=ULong.MAX_VALUE &&
                result.revision==request.revision+1u && result.name==request.name && result.visible==request.visible
            if(publicPrerequisites() && (absent || snapshot || applied)) {
                // I-407 (2026-12-16 bench): a device answers with no saved profile (after its state was erased or a
                // factory reset) as visible with no name, and is not discoverable: it needs a name too
                // (BoardDiscovery::discoverable). Discoverable says what the device does.
                val next=settledNameSave(state.copy(busy=false,publicName=result!!.name.ifEmpty { null },
                    publiclyDiscoverable=result.visible && named,publicRevision=result.revision,
                    notice=if(applied) "Your device confirmed your profile was saved.\nSaving it doesn't make you visible yet." else "Your device confirmed your saved profile."))
                if(applied) writeConfirmed=true
                if(applied && next.nameSave==V1NameSave.SAVING) {
                    // Half is saved: nothing says "saved" before the other half is confirmed too.
                    state=next.copy(notice="")
                    if(!continueNameSave() || !busy) update(state)
                } else update(next)
            } else uncertainPublic()
            return true
        }
        val region=regionPending
        if(frame.kind==0x88 && region?.exchange==frame.exchangeId) {
            regionPending=null
            val result=CompanionConfigurationCodec.decodeRegion(frame.payload)
            if(result?.kind==0x81 && region.request.kind==1 &&
                (result.selectionId==0 || RegionSelectionCatalog.find(result.selectionId)!=null)) {
                update(state.copy(busy=false,regionSelectionId=result.selectionId.takeIf { it!=0 },regionRevision=result.revision,
                    notice=if(result.selectionId==0) "No radio region is saved." else "Your device confirmed its saved region."))
            } else if(result?.kind==0x82 && region.request.kind==2 && region.request.revision!=ULong.MAX_VALUE &&
                result.revision==region.request.revision+1u && result.selectionId==region.request.selectionId) {
                writeConfirmed=true
                update(state.copy(busy=false,regionSelectionId=result.selectionId,regionRevision=null,
                    notice="Your device saved the region and will follow its radio rules."))
            } else uncertainRegion()
            return true
        }
        val request=namePending
        if(frame.kind==0x86 && request?.exchangeId==frame.exchangeId) {
            val result=names.receive(context,request.exchangeId,frame.payload)
            namePending=null
            when(result.code) {
                V1NameResultCode.SNAPSHOT -> {
                    val snapshot=checkNotNull(result.snapshot)
                    update(settledNameSave(state.copy(busy=false,deviceName=snapshot.name.ifEmpty { null },nameRevision=snapshot.revision,
                        suggestedDeviceName=if(snapshot.name.isEmpty()) context.setupLabel?.value else null,
                        notice="Your device confirmed its saved name.")))
                }
                V1NameResultCode.APPLIED -> {
                    val name=V1DeviceName.create(request.payload.name)
                    val receipt=result.receipt
                    if(name!=null && receipt!=null && names.consume(receipt,context.setupLabel,context.sessionToken,name)) {
                        val both=state.nameSave==V1NameSave.SAVING && savingName==name
                        if(both) savingName=null
                        writeConfirmed=true
                        update(state.copy(busy=false,deviceName=name.value,suggestedDeviceName=null,nameRevision=request.payload.revision+1u,
                            nameSave=if(both) V1NameSave.SAVED else state.nameSave,
                            notice="Your device confirmed the new name was saved."))
                    } else uncertain()
                }
                else -> uncertain()
            }
            return true
        }
        if(frame.kind!=0x87 || frame.exchangeId!=timeExchange) return false
        val time=CompanionConfigurationCodec.decodeTime(frame.payload) ?: return false
        if(challenge==null && time.kind==2) {
            val sample=civilSample()
            val payload=CompanionConfigurationCodec.encodeTime(CompanionTimePayload(3,format=sample.second,
                challenge=time.challenge,localSecond=sample.first)) ?: run { lost(frame.exchangeId); return true }
            if(!isCurrent()) return false
            val next=allocate() ?: run { lost(frame.exchangeId); return true }
            if(!isCurrent()) return false
            challenge=time.challenge;timeExchange=next
            transmit(5,next,payload)
            return true
        }
        if(time.kind!=4 || time.challenge!=(challenge ?: 0uL)) return false
        timeExchange=null;challenge=null
        if(time.code==0) writeConfirmed=true
        update(state.copy(busy=false,notice=if(time.code==0) "Your device clock is set." else "Your device refused the time change.\nTry again."))
        return true
    }
    fun lost(exchange: UInt) {
        if(closed || !isCurrent()) return
        if (compatibilityExchange == exchange) {
            // No answer: a device from before the version check (remove before the V1 release).
            finishCompatibility(null)
            return
        }
        locationPending?.takeIf { it.exchange == exchange }?.let {
            finishLocation(it, null)
            return
        }
        if (groups?.pendingExchange == exchange) {
            groups.lost(exchange)
            return
        }
        if (groupMessages?.pendingExchange == exchange) {
            groupMessages.lost(exchange)
            return
        }
        if (groupLocations?.pendingExchange == exchange) {
            groupLocations.lost(exchange)
            update(state.copy(busy = busy))
            return
        }
        if (direct?.pendingExchange == exchange) {
            direct.lost(exchange)
            return
        }
        if (serverChats?.pendingExchange == exchange) {
            serverChats.lost(exchange)
            return
        }
        if (nearbyGroups?.pendingExchange == exchange) {
            nearbyGroups.lost(exchange)
            return
        }
        if(publicPending?.exchange==exchange) { publicPending=null;uncertainPublic();return }
        if(regionPending?.exchange==exchange) { regionPending=null;uncertainRegion();return }
        if(namePending?.exchangeId==exchange) {
            names.lostResult(context,exchange);namePending=null;uncertain()
        } else if(timeExchange==exchange) {
            timeExchange=null;challenge=null
            update(state.copy(busy=false,notice="Couldn't confirm the time change.\nTry again."))
        }
    }
    fun pendingExchange(): UInt? = compatibilityExchange ?: namePending?.exchangeId ?: timeExchange ?: regionPending?.exchange ?:
        publicPending?.exchange ?: groups?.pendingExchange ?: locationPending?.exchange ?: groupMessages?.pendingExchange ?:
        groupLocations?.pendingExchange ?: direct?.pendingExchange ?: serverChats?.pendingExchange ?: nearbyGroups?.pendingExchange
    fun close() {
        closed = true
        groups?.close()
        groupMessages?.close()
        groupLocations?.close()
        direct?.close()
        serverChats?.close()
        nearbyGroups?.close()
        val pending = locationPending
        locationPending = null
        write=null;failedWrite=null
        state=clearPublic(state).copy(available=false,busy=false,saving=null,saveFailed=null,publicProfileAvailable=false,suggestedDeviceName=null)
        regionPending=null;publicPending=null;namePending=null;timeExchange=null;challenge=null;compatibilityExchange=null
        pending?.result?.invoke(null)
        names.lifecycle(context,V1NameLifecycle.DISCONNECTED)
    }
    private fun uncertain() = update(state.copy(busy=false,nameRevision=null,suggestedDeviceName=null,
        nameSave=nameSaveLost(half=state.publicProfileAvailable),
        notice="Couldn't confirm the new name.\nTry again."))
    private fun update(next: BleConfigurationState) { state=settledWrite(next);changed(state) }
}
