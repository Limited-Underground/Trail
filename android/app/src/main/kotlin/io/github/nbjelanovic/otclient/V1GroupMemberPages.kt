package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.MeshTrailContact

/**
 * Visual Batch 2 item 2.8 (D-349): the administrator's Group settings. The name and the location rule are shown as
 * text only: renaming and changing the rule are after V1 (D-349 Q1), as are making someone administrator and removing
 * a member. Invite someone and End group are the same actions as on the group's page.
 */
@Composable
internal fun V1GroupSettingsScreen(
    group: V1BoardGroupSummary,
    name: String,
    canChange: Boolean,
    invite: V1BoardGroupInvite?,
    onInvite: () -> Unit,
    onEnd: () -> Unit,
    /** D-488: the switch that lets people nearby find the group; null when the device has no such thing. */
    discoverable: (@Composable () -> Unit)? = null,
    /** I-640: the Ready check; null while the device can't send group messages. */
    ready: (@Composable () -> Unit)? = null,
) {
    val secondary = MaterialTheme.colorScheme.onSurfaceVariant
    // 2026-12-21 bench: a live invitation's QR and countdown come first, so the person showing it finds it at once.
    invite?.let { V1BoardGroupInviteCard(it) }
    Text(stringResource(R.string.group_settings_only_you, name), style = MaterialTheme.typography.bodyMedium,
        color = secondary)
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            V1GroupDetail(stringResource(R.string.group_settings_name), name)
            HorizontalDivider()
            V1GroupDetail(stringResource(R.string.group_settings_rule), stringResource(groupRuleText(group.locationRule)))
        }
    }
    ready?.invoke()
    discoverable?.invoke()
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(stringResource(R.string.group_members_count, group.members.size, MAX_GROUP_MEMBERS),
                style = MaterialTheme.typography.titleSmall, color = secondary)
            if (group.members.size < MAX_GROUP_MEMBERS && discoverable != null) {
                Text(stringResource(R.string.group_nearby_invite_hint), color = secondary)
                OutlinedButton(enabled = canChange, onClick = onInvite) { Text(stringResource(R.string.group_nearby_show_qr)) }
            } else if (group.members.size < MAX_GROUP_MEMBERS) {
                Button(enabled = canChange, onClick = onInvite) { Text("Invite someone") }
            } else Text("This group is full.")
        }
    }
    OutlinedButton(enabled = canChange, onClick = onEnd) { Text(GROUP_END) }
}

/** The group's location rule with what it means, for Group settings. */
@androidx.annotation.StringRes
internal fun groupRuleText(rule: Int): Int = when (rule) {
    0 -> R.string.group_rule_off_text
    1 -> R.string.group_rule_preferred_text
    2 -> R.string.group_rule_required_text
    else -> R.string.group_join_rule_unknown
}

/** 2.9 (D-349 Q4): what a member's page offers: their chat, else their contact page, else nothing. */
internal sealed interface V1GroupMemberLink {
    data class Message(val chat: V1ConversationKey.Direct) : V1GroupMemberLink
    data class Contact(val tag: String) : V1GroupMemberLink
    data object None : V1GroupMemberLink
}

/** Whether [key] is the member's: a roster names each member by the first 8 bytes of their key, in hex. */
internal fun groupMemberHasKey(member: V1BoardGroupMember, key: ByteArray): Boolean =
    member.senderTag.length == 16 && key.size >= 8 &&
        key.copyOfRange(0, 8).joinToString("") { "%02x".format(it) }.equals(member.senderTag, ignoreCase = true)

internal fun groupMemberLink(
    member: V1BoardGroupMember,
    chats: List<V1DirectChatEntry>,
    contacts: List<MeshTrailContact>,
    canMessage: Boolean = true,
    canViewContact: Boolean = true,
): V1GroupMemberLink {
    val chat = chats.firstOrNull { groupMemberHasKey(member, it.conversation.binding.peer) }
    if (chat != null && canMessage) return V1GroupMemberLink.Message(chat.key)
    val contact = contacts.firstOrNull { groupMemberHasKey(member, it.key) }
    if (contact != null && canViewContact) return V1GroupMemberLink.Contact(V1DirectChatRules.tag(contact.key))
    return V1GroupMemberLink.None
}

/** A member's name on their page: the public name the device keeps in the roster (I-158). */
internal fun groupMemberName(member: V1BoardGroupMember): String = member.alias.ifBlank {
    if (member.administrator) "Administrator" else "Group member"
}

/**
 * Where a member is, from the positions the device received (I-212), the same way as the Location tab's list; not
 * shared under the Off rule.
 */
internal fun groupMemberPosition(
    state: V1BoardGroupState,
    group: V1BoardGroupSummary,
    member: V1BoardGroupMember,
): GroupLocationPosition {
    if (group.locationRule !in 1..2 || member.senderTag.isEmpty()) return GroupLocationPosition.unavailable()
    val location = state.locations.firstOrNull { it.groupId == group.groupId && it.memberTag == member.senderTag }
        ?: return GroupLocationPosition.unavailable()
    val coordinate = GroupLocationCoordinate.create(location.latitudeE4 * 1000, location.longitudeE4 * 1000)
        ?: return GroupLocationPosition.unavailable()
    val current = !location.stale && location.ageSeconds <= CURRENT_POSITION_MAX_AGE_SECONDS
    return GroupLocationPosition.available(if (current) GroupPositionState.CURRENT else GroupPositionState.STALE,
        coordinate, location.ageSeconds, null) ?: GroupLocationPosition.unavailable()
}

/** 2.9: this phone's own sharing, as a value under "Your location". */
@androidx.annotation.StringRes
internal fun groupYourLocationText(sharing: V1MySharing?): Int = when (sharing) {
    V1MySharing.DEVICE_GPS -> R.string.group_member_location_device
    V1MySharing.PHONE_GPS -> R.string.group_member_location_phone
    V1MySharing.NO_FIX -> R.string.group_member_location_no_fix
    V1MySharing.UNKNOWN -> R.string.group_member_location_checking
    V1MySharing.OFF, null -> R.string.group_member_location_off
}

/**
 * Visual Batch 2 item 2.9 (D-349): one member's page. For this phone's own entry: role and this phone's sharing, and
 * Group settings for the administrator. For another member: status, role and where they are, then "Message <name>"
 * when this phone has a chat with them, "View contact" when they are a contact, otherwise no button (D-349 Q4).
 * Making administrator and removing a member are after V1 (D-349 Q1).
 */
@Composable
internal fun V1GroupMemberScreen(
    group: V1BoardGroupSummary,
    member: V1BoardGroupMember,
    you: Boolean,
    groupName: String,
    position: GroupLocationPosition,
    share: V1LocationShare?,
    link: V1GroupMemberLink,
    onSettings: (() -> Unit)?,
    onMessage: (V1ConversationKey.Direct) -> Unit,
    onViewContact: (String) -> Unit,
) {
    val role = stringResource(if (member.administrator) R.string.group_member_administrator else R.string.group_member_member)
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            if (you) {
                V1GroupDetail(stringResource(R.string.group_member_role), role)
                V1GroupDetail(stringResource(R.string.group_member_your_location),
                    stringResource(groupYourLocationText(share?.status?.sharing)))
                Text(stringResource(R.string.group_member_change_sharing, groupName),
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            } else {
                groupPairText(member.pairState).takeIf { it.isNotEmpty() }?.let {
                    V1GroupDetail(stringResource(R.string.group_member_status), it)
                }
                V1GroupDetail(stringResource(R.string.group_member_role), role)
                val gps = rememberV1PhoneGps(active = position.coordinate != null)
                // D-350: an arrow toward the member, and the way this phone faces.
                val heading = rememberV1Heading(active = position.coordinate != null && gps.position != null,
                    where = gps.position)
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Box(Modifier.weight(1f)) {
                        V1GroupDetail(stringResource(R.string.group_member_location), V1GroupLocationRules.line(position, gps.position))
                    }
                    V1PersonCompass(heading, gps.position, position.coordinate, groupMemberName(member))
                }
                if (position.coordinate != null && gps.position != null) V1HeadingReadout(heading)
            }
        }
    }
    if (you) {
        if (onSettings != null) OutlinedButton(onClick = onSettings) { Text(stringResource(R.string.group_settings)) }
        return
    }
    when (link) {
        is V1GroupMemberLink.Message -> Button(onClick = { onMessage(link.chat) }) {
            Text(stringResource(R.string.group_member_message, groupMemberName(member)))
        }
        is V1GroupMemberLink.Contact -> Button(onClick = { onViewContact(link.tag) }) {
            Text(stringResource(R.string.group_member_view_contact))
        }
        V1GroupMemberLink.None -> Unit
    }
}
