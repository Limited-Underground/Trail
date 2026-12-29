@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package io.github.nbjelanovic.otclient

import android.app.Activity
import android.app.KeyguardManager
import android.content.Context
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.StringRes
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.selection.toggleable
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.Checkbox
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyShown
import kotlinx.coroutines.delay

/** How often what is awaited on screen is asked of the device. */
internal const val GROUP_NEARBY_POLL_MS = 2_000L
/** After the phone's lock, the connection to the app's service may take a moment to come back. */
private const val APPROVE_TRIES = 20
private const val APPROVE_RETRY_MS = 500L

/** The words of the notification about a request to join; the names stay off the lock screen. */
internal fun groupRequestNotification(context: Context, person: String, group: String) = V1MessageNotificationContent(
    title = context.getString(R.string.group_nearby_wants, person, group),
    text = context.getString(R.string.group_nearby_notice_text),
    lockScreenText = context.getString(R.string.group_nearby_notice_locked_text),
    urgent = false,
    lockScreenTitle = context.getString(R.string.group_nearby_notice_locked),
)

/** "4:38" */
internal fun groupNearbyClock(leftMs: Long): String {
    val seconds = ((leftMs + 999) / 1_000).coerceAtLeast(0)
    return "%d:%02d".format(java.util.Locale.ROOT, seconds / 60, seconds % 60)
}

@StringRes
internal fun groupNearbyNotice(notice: V1GroupNearbyNotice): Int = when (notice) {
    V1GroupNearbyNotice.TRY_AGAIN -> R.string.group_nearby_try_again
    V1GroupNearbyNotice.SEARCH_LATER -> R.string.group_nearby_search_later
    V1GroupNearbyNotice.GROUP_GONE -> R.string.group_nearby_group_gone
    V1GroupNearbyNotice.JOIN_RUNNING -> R.string.group_nearby_join_running
    V1GroupNearbyNotice.NO_PLACE -> R.string.group_nearby_no_place
    V1GroupNearbyNotice.OWN_NAME -> R.string.group_nearby_name_missing
    V1GroupNearbyNotice.GROUP_FULL -> R.string.group_nearby_group_full
    V1GroupNearbyNotice.MEMBER_NAME -> R.string.group_nearby_member_name
    V1GroupNearbyNotice.REQUEST_GONE -> R.string.group_nearby_request_gone
    V1GroupNearbyNotice.GROUP_NAME -> R.string.group_nearby_name_hidden
    V1GroupNearbyNotice.NOT_SAVED -> R.string.group_nearby_not_saved
}

@StringRes
private fun ruleLine(rule: Int): Int = when (rule) {
    0 -> R.string.group_nearby_rule_off
    1 -> R.string.group_nearby_rule_preferred
    2 -> R.string.group_nearby_rule_required
    else -> R.string.group_join_rule_unknown
}

/** The time until [endsAtMs], each second. */
@Composable
private fun rememberTimeLeft(endsAtMs: Long): Long {
    var now by remember(endsAtMs) { mutableLongStateOf(System.currentTimeMillis()) }
    LaunchedEffect(endsAtMs) {
        while (now < endsAtMs) {
            delay(1_000)
            now = System.currentTimeMillis()
        }
    }
    return endsAtMs - now
}

/** A row that opens something: what it is, a line under it and the chevron. */
@Composable
private fun NearbyRow(title: String, detail: String, extra: String? = null, enabled: Boolean = true, onOpen: () -> Unit) {
    Row(Modifier.fillMaxWidth().heightIn(min = 56.dp).clickable(enabled, role = Role.Button, onClick = onOpen)
        .padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.Medium)
            Text(detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            extra?.let { Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error) }
        }
        V1GroupChevron()
    }
}

/** D-488: the groups nearby come first; an invitation is the other way. */
@Composable
internal fun V1GroupsNearbyList(
    state: V1GroupNearbyState,
    canAsk: Boolean,
    onSearch: () -> Unit,
    onChoose: (V1GroupNearby) -> Unit,
    onInvitation: () -> Unit,
) {
    Text(stringResource(R.string.group_nearby_tap), style = MaterialTheme.typography.bodyLarge)
    if (state.searching) Text(stringResource(R.string.group_nearby_searching), color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite })
    if (state.groups.isNotEmpty()) Column {
        state.groups.forEachIndexed { index, group ->
            if (index > 0) HorizontalDivider()
            NearbyRow(group.name, stringResource(ruleLine(group.locationRule)),
                extra = if (group.sharesName) stringResource(R.string.group_nearby_same_name) else null,
                enabled = canAsk) { onChoose(group) }
        }
    } else if (!state.searching && state.searched) Text(stringResource(R.string.group_nearby_none))
    state.searchNotice?.let { Text(stringResource(groupNearbyNotice(it)), color = MaterialTheme.colorScheme.error) }
    if (!state.searching) OutlinedButton(enabled = canAsk && !state.busy, onClick = onSearch) {
        Text(stringResource(R.string.group_nearby_search))
    }
    Column {
        Text(stringResource(R.string.group_nearby_other), style = MaterialTheme.typography.titleSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.semantics { heading() })
        NearbyRow(stringResource(R.string.group_nearby_invitation), stringResource(R.string.group_nearby_invitation_text),
            onOpen = onInvitation)
    }
    Text(stringResource(R.string.group_nearby_footer), style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
private fun NearbyCard(title: String, content: @Composable () -> Unit) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text(title, style = MaterialTheme.typography.titleMedium, modifier = Modifier.semantics { heading() })
            content()
        }
    }
}

/** The four characters both phones show, read out one by one. */
@Composable
private fun NearbyCode(code: String) {
    Text(groupCodeText(code), style = MaterialTheme.typography.displayMedium, fontWeight = FontWeight.Bold,
        color = MaterialTheme.colorScheme.primary, textAlign = TextAlign.Center,
        modifier = Modifier.fillMaxWidth().semantics { contentDescription = code.toList().joinToString(" ") })
}

/** Asking to join [group]: its location rule first, on the same terms as with an invitation (requirement 6). */
@Composable
internal fun V1GroupAskForm(
    group: V1GroupNearby,
    ownName: String?,
    canAsk: Boolean,
    onCancel: () -> Unit,
    onAsk: (share: Boolean) -> Unit,
) {
    var share by rememberSaveable(group.name, group.locationRule) { mutableStateOf(false) }
    val required = group.locationRule == 2
    val gps = rememberV1PhoneGps(active = required && share)
    NearbyCard(stringResource(R.string.group_nearby_ask_title, group.name)) {
        Text(stringResource(joinRuleText(group.locationRule)))
        if (group.sharesName) Text(stringResource(R.string.group_nearby_same_name), color = MaterialTheme.colorScheme.error)
        if (group.locationRule in 1..2) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp)
            .toggleable(share, role = Role.Checkbox) { share = it },
            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Checkbox(checked = share, onCheckedChange = null)
            Text(stringResource(R.string.group_nearby_share), Modifier.weight(1f))
        }
        if (required && share) V1RequiredShareGps(gps)
        ownName?.takeIf { it.isNotBlank() }?.let {
            Text(stringResource(R.string.group_nearby_own_name, it), style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(enabled = canAsk && group.locationRule in 0..2 &&
                (!required || share && gps.state == V1PhoneGpsState.READY), onClick = { onAsk(share) }) {
                Text(stringResource(R.string.group_nearby_request))
            }
            OutlinedButton(onClick = onCancel) { Text(stringResource(R.string.action_cancel)) }
        }
    }
}

/** This device's own request, from the tap to its end. */
@Composable
internal fun V1GroupAskCard(ask: V1GroupAsk, onClose: () -> Unit) {
    val sent = ask.name?.let { stringResource(R.string.group_nearby_sent, it) } ?: stringResource(R.string.group_nearby_sent_unknown)
    when (ask.step) {
        V1GroupAskStep.SENDING, V1GroupAskStep.ASKING, V1GroupAskStep.CODE -> NearbyCard(
            if (ask.step == V1GroupAskStep.SENDING && ask.name != null) stringResource(R.string.group_nearby_sending, ask.name)
            else sent) {
            if (ask.step == V1GroupAskStep.CODE) {
                Text(stringResource(R.string.group_nearby_tell))
                NearbyCode(ask.code)
            } else if (ask.step == V1GroupAskStep.ASKING) Text(stringResource(R.string.group_nearby_reaching))
            if (ask.step != V1GroupAskStep.SENDING) Text(
                stringResource(R.string.group_nearby_left, groupNearbyClock(rememberTimeLeft(ask.endsAtMs))),
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            OutlinedButton(onClick = onClose) { Text(stringResource(R.string.group_nearby_cancel)) }
        }
        V1GroupAskStep.JOINING -> V1GroupApprovedCard(ask.name)
        V1GroupAskStep.NOT_APPROVED, V1GroupAskStep.NO_ANSWER, V1GroupAskStep.FAILED, V1GroupAskStep.ALREADY_MEMBER,
        V1GroupAskStep.NO_PLACE -> NearbyCard(stringResource(when (ask.step) {
            V1GroupAskStep.ALREADY_MEMBER -> R.string.group_nearby_already_in
            V1GroupAskStep.NO_PLACE -> R.string.group_nearby_no_place
            else -> R.string.group_nearby_ended
        })) { Button(onClick = onClose) { Text(stringResource(R.string.group_nearby_ok)) } }
    }
}

/** Approved: nothing more to tap (D-416). */
@Composable
internal fun V1GroupApprovedCard(name: String?) = NearbyCard(stringResource(R.string.group_nearby_approved)) {
    Text(stringResource(R.string.group_nearby_approved_text, name ?: V1GroupNameRules.FALLBACK))
}

/** The join after an approval did not finish; the phone never had an invitation to use again. */
@Composable
internal fun V1GroupNearbyFailedCard(onClose: () -> Unit) = NearbyCard(stringResource(R.string.group_join_title)) {
    Text(stringResource(R.string.group_nearby_join_failed))
    Button(onClick = onClose) { Text(stringResource(R.string.group_nearby_ok)) }
}

@Composable
private fun FindableSwitch(on: Boolean, enabled: Boolean, onSet: (Boolean) -> Unit) = Row(
    Modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(on, enabled = enabled, role = Role.Switch, onValueChange = onSet),
    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
    Text(stringResource(R.string.group_nearby_switch), style = MaterialTheme.typography.titleMedium,
        modifier = Modifier.weight(1f))
    Switch(checked = on, onCheckedChange = null, enabled = enabled)
}

@Composable
private fun FindableText() = Text(stringResource(R.string.group_nearby_switch_text),
    style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)

/** D-489: the same switch on Create group, on unless the person turns it off. */
@Composable
internal fun V1GroupFindableChoice(on: Boolean, enabled: Boolean, onChange: (Boolean) -> Unit) = Card(Modifier.fillMaxWidth()) {
    Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        FindableSwitch(on, enabled, onChange)
        FindableText()
    }
}

/** The administrator's switch: people nearby can find the group and ask to join it. */
@Composable
internal fun V1GroupDiscoverableCard(group: V1BoardGroupSummary, state: V1GroupNearbyState, onSet: (Boolean) -> Unit) {
    val known = state.discoverable[group.groupId]
    val saving = state.saving?.takeIf { it.first == group.groupId }?.second
    val on = saving ?: (known?.on == true)
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            FindableSwitch(on, enabled = known != null && state.saving == null, onSet = onSet)
            if (known?.on == true && saving == null) when (known.shown) {
                CompanionGroupNearbyShown.GROUP_FULL -> Text(stringResource(R.string.group_nearby_full_hidden))
                CompanionGroupNearbyShown.NAME_NOT_USABLE -> Text(stringResource(R.string.group_nearby_name_hidden))
                CompanionGroupNearbyShown.YES, CompanionGroupNearbyShown.NO -> Unit
            }
            state.settingNotice?.takeIf { it.first == group.groupId }?.let {
                Text(stringResource(groupNearbyNotice(it.second)), color = MaterialTheme.colorScheme.error)
            }
            FindableText()
        }
    }
}

/** The people asking to join, on the administrator's phone: the oldest first. */
@Composable
internal fun V1GroupRequestCards(
    state: V1GroupNearbyState,
    groupName: (ULong) -> String,
    canAnswer: Boolean,
    phoneHasLock: Boolean,
    onApprove: (V1GroupJoinCard, String?) -> Unit,
    onDeny: (V1GroupJoinCard) -> Unit,
) {
    state.requestNotice?.takeIf { it.first == 0uL }?.let { Text(stringResource(groupNearbyNotice(it.second))) }
    state.requests.forEach { card ->
        androidx.compose.runtime.key(card.request.toLong()) {
            var name by rememberSaveable(card.request.toLong()) { mutableStateOf(card.name) }
            val left = rememberTimeLeft(card.endsAtMs)
            NearbyCard(stringResource(R.string.group_nearby_wants, card.name, groupName(card.groupId))) {
                val warn = MaterialTheme.colorScheme.error
                if (card.removedBefore) Text(stringResource(R.string.group_nearby_removed), color = warn)
                if (card.alreadyMember) Text(stringResource(R.string.group_nearby_already))
                if (card.sharesName) Text(stringResource(R.string.group_nearby_same_asking), color = warn)
                Text(stringResource(R.string.group_nearby_compare, card.name))
                NearbyCode(card.code)
                val typed = name.trim()
                val usable = typed == card.name || CompanionGroupNearbyCodec.nameValid(typed)
                if (!card.alreadyMember) OutlinedTextField(value = name, onValueChange = { name = it }, singleLine = true,
                    label = { Text(stringResource(R.string.group_nearby_name_label)) }, isError = !usable,
                    modifier = Modifier.fillMaxWidth())
                val notice = state.requestNotice?.takeIf { it.first == card.request }?.second
                    ?: V1GroupNearbyNotice.MEMBER_NAME.takeIf { !usable && !card.alreadyMember }
                notice?.let { Text(stringResource(groupNearbyNotice(it)), color = warn) }
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    val enabled = canAnswer && !state.busy && left > 0
                    Button(enabled = enabled && (usable || card.alreadyMember), onClick = {
                        onApprove(card, typed.takeIf { !card.alreadyMember && it != card.name })
                    }) { Text(stringResource(R.string.group_nearby_approve)) }
                    OutlinedButton(enabled = enabled, onClick = { onDeny(card) }) {
                        Text(stringResource(R.string.group_nearby_deny))
                    }
                }
                Text(stringResource(R.string.group_nearby_answer_left, groupNearbyClock(left)) +
                    if (phoneHasLock) " " + stringResource(R.string.group_nearby_asks_lock) else "",
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                if (state.manyRequests) Text(stringResource(R.string.group_nearby_many), style = MaterialTheme.typography.bodySmall)
            }
        }
    }
}

/** Approve asks for the phone's own lock (D-272): someone else holding the unlocked phone must not add people. */
internal class V1GroupApproval(val phoneHasLock: Boolean, val approve: (V1GroupJoinCard, String?) -> Unit)

@Composable
internal fun rememberV1GroupApproval(onNearby: (V1GroupNearbyAction) -> Boolean, onApproved: () -> Unit): V1GroupApproval {
    val context = LocalContext.current
    val keyguard = remember(context) { context.getSystemService(Context.KEYGUARD_SERVICE) as? KeyguardManager }
    // What waits for the lock, across a rotation: the request and the name, empty for the one it shows.
    var waiting by rememberSaveable { mutableStateOf<String?>(null) }
    var unlocked by rememberSaveable { mutableStateOf<String?>(null) }
    val latestNearby by rememberUpdatedState(onNearby)
    val latestApproved by rememberUpdatedState(onApproved)
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        if (result.resultCode == Activity.RESULT_OK) unlocked = waiting
        waiting = null
    }
    LaunchedEffect(unlocked) {
        val (request, name) = unlocked?.split('\n', limit = 2) ?: return@LaunchedEffect
        val action = V1GroupNearbyAction.Approve(request.toULong(16), name.ifEmpty { null })
        for (attempt in 1..APPROVE_TRIES) {
            if (latestNearby(action)) {
                latestApproved()
                break
            }
            delay(APPROVE_RETRY_MS)
        }
        unlocked = null
    }
    val title: @Composable (String) -> String = { stringResource(R.string.group_nearby_unlock_title, it) }
    val lockTitle = title("%1\$s")
    return V1GroupApproval(keyguard?.isDeviceSecure == true) { card, name ->
        val chosen = card.request.toString(16) + "\n" + name.orEmpty()
        @Suppress("DEPRECATION") // The one prompt for a PIN, pattern, password or fingerprint from Android 8 on.
        val prompt = keyguard?.takeIf { it.isDeviceSecure }
            ?.createConfirmDeviceCredentialIntent(lockTitle.replace("%1\$s", card.name), null)
        if (prompt == null) unlocked = chosen else {
            waiting = chosen
            try {
                launcher.launch(prompt)
            } catch (_: android.content.ActivityNotFoundException) {
                waiting = null
            }
        }
    }
}
