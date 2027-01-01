package io.github.nbjelanovic.otclient

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Card
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.path
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionFeature

/**
 * Visual Batch 2 items 2.6 and 2.7 (D-349): the Group tab is a list of groups; Join, Create and each group open their
 * own page. The page is kept as a short key so it survives rotation ([rememberSaveable][androidx.compose.runtime.saveable.rememberSaveable]).
 */
internal sealed interface V1GroupPage {
    val key: String
    /** Where Back goes. */
    val parent: V1GroupPage

    data object List : V1GroupPage {
        override val key = "list"
        override val parent get() = this
    }

    data object Join : V1GroupPage {
        override val key = "join"
        override val parent get() = List
    }

    /** D-488: scan or paste an invitation, when the groups nearby come first. */
    data object Invitation : V1GroupPage {
        override val key = "invitation"
        override val parent get() = Join
    }

    data object Create : V1GroupPage {
        override val key = "create"
        override val parent get() = List
    }

    /** One group, by its place on the device and its ID (an old copy of a group can sit in another place). */
    data class Group(val slot: Int, val groupId: ULong) : V1GroupPage {
        constructor(group: V1BoardGroupSummary) : this(group.slot, group.groupId)
        override val key get() = "group:$slot:${groupId.toString(16)}"
        override val parent get() = List
        fun matches(group: V1BoardGroupSummary) = group.slot == slot && group.groupId == groupId
    }

    /** 2.8: the administrator's Group settings for [group]. */
    data class Settings(val group: Group) : V1GroupPage {
        override val key get() = "settings:${group.slot}:${group.groupId.toString(16)}"
        override val parent get() = group
    }

    /** I-640: the administrator's Ready check of [group]. */
    data class Ready(val group: Group) : V1GroupPage {
        override val key get() = "ready:${group.slot}:${group.groupId.toString(16)}"
        override val parent get() = Settings(group)
    }

    /** 2.9: one member of [group], by their place in its roster. */
    data class Member(val group: Group, val index: Int) : V1GroupPage {
        override val key get() = "member:${group.slot}:${group.groupId.toString(16)}:$index"
        override val parent get() = group
    }

    /** The group a page belongs to, if any. */
    val owner: Group? get() = when (this) {
        is Group -> this
        is Settings -> group
        is Ready -> group
        is Member -> group
        else -> null
    }

    companion object {
        fun parse(key: String): V1GroupPage {
            val parts = key.split(':')
            val group = if (parts.size >= 3) {
                val slot = parts[1].toIntOrNull()
                val id = parts[2].toULongOrNull(16)
                if (slot != null && id != null) Group(slot, id) else null
            } else null
            return when {
                key == Join.key -> Join
                key == Create.key -> Create
                key == Invitation.key -> Invitation
                group == null -> List
                parts.size == 3 && parts[0] == "group" -> group
                parts.size == 3 && parts[0] == "settings" -> Settings(group)
                parts.size == 3 && parts[0] == "ready" -> Ready(group)
                parts.size == 4 && parts[0] == "member" -> parts[3].toIntOrNull()?.let { Member(group, it) } ?: group
                else -> List
            }
        }
    }
}

/** A 24 dp right chevron, drawn for MeshTrail (no icon library), mirrored for right-to-left. */
private val chevron: ImageVector = ImageVector.Builder("Open", 24.dp, 24.dp, 24f, 24f, autoMirror = true).path(
    stroke = SolidColor(Color.Black), strokeLineWidth = 2f,
    strokeLineCap = StrokeCap.Round, strokeLineJoin = StrokeJoin.Round,
) {
    moveTo(9f, 6f); lineTo(15f, 12f); lineTo(9f, 18f)
}.build()

/** The right chevron at the end of a row that opens a page. Decorative: the row says what it opens. */
@Composable
internal fun V1GroupChevron() {
    Icon(chevron, contentDescription = null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
}

/** 2.6: Refresh, Join group and Create group in one row of equal buttons, 8 dp apart. */
@Composable
internal fun V1GroupListButtons(
    canRefresh: Boolean,
    showJoinCreate: Boolean,
    canJoinCreate: Boolean,
    onRefresh: () -> Unit,
    onJoin: () -> Unit,
    onCreate: () -> Unit,
    /** D-488: joining starts with the groups nearby, which need no invitation. */
    nearby: Boolean = false,
    /** Off where the page itself already is the way to join. */
    showJoin: Boolean = true,
) {
    val lacksJoin = !nearby && LocalV1DeviceCompatibility.current.lacks(CompanionFeature.QR_INVITE_JOIN)
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        @Composable
        fun button(label: String, enabled: Boolean, onClick: () -> Unit) {
            OutlinedButton(onClick = onClick, enabled = enabled, contentPadding = PaddingValues(horizontal = 8.dp),
                modifier = Modifier.weight(1f).heightIn(min = 40.dp)) {
                Text(label, textAlign = TextAlign.Center)
            }
        }
        button(stringResource(R.string.group_list_refresh), canRefresh, onRefresh)
        if (showJoinCreate) {
            // I-440: a device without invite joins shows Join as unavailable; the line is under the buttons.
            if (showJoin) button(stringResource(R.string.group_list_join), canJoinCreate && !lacksJoin, onJoin)
            button(stringResource(R.string.group_list_create), canJoinCreate, onCreate)
        }
    }
    if (showJoinCreate && lacksJoin) {
        Text(stringResource(R.string.version_update_device_to_use), style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/**
 * 2.6: one group on the list: its name and a chevron; tapping it opens the group's page. I-446: a group that is no
 * longer live here ([status]: ended, removed, leaving) says so under its name.
 */
@Composable
internal fun V1GroupListRow(name: String, status: String? = null, onOpen: (() -> Unit)?) {
    val shape = RoundedCornerShape(12.dp)
    val size = Modifier.fillMaxWidth().heightIn(min = 56.dp)
    val row: @Composable () -> Unit = {
        Row(Modifier.fillMaxWidth().heightIn(min = 56.dp).padding(horizontal = 16.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(name, style = MaterialTheme.typography.bodyLarge)
                status?.let {
                    Text(it, style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
            if (onOpen != null) V1GroupChevron()
        }
    }
    // I-619: a group the device could not read has no page to open.
    if (onOpen != null) Card(onClick = onOpen, shape = shape, modifier = size) { row() }
    else Card(shape = shape, modifier = size) { row() }
}

/**
 * 2.7: pill tabs in equal columns, 8 dp apart, 40 dp tall. Selected: filled secondaryContainer. Not selected: outlined.
 * A tab in [disabled] is greyed out, does nothing and is read as its [spoken] label.
 */
@Composable
internal fun V1PillTabs(
    selected: Int,
    labels: kotlin.collections.List<String>,
    onSelect: (Int) -> Unit,
    disabled: Set<Int> = emptySet(),
    spoken: Map<Int, String> = emptyMap(),
) {
    val colors = MaterialTheme.colorScheme
    Row(Modifier.fillMaxWidth().selectableGroup(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        labels.forEachIndexed { index, label ->
            val enabled = index !in disabled
            val on = enabled && index == selected
            Surface(
                selected = on,
                onClick = { onSelect(index) },
                enabled = enabled,
                shape = RoundedCornerShape(50),
                color = when {
                    on -> colors.secondaryContainer
                    !enabled -> colors.onSurface.copy(alpha = 0.12f)
                    else -> Color.Transparent
                },
                contentColor = when {
                    on -> colors.onSecondaryContainer
                    !enabled -> colors.onSurface.copy(alpha = 0.38f)
                    else -> colors.onSurfaceVariant
                },
                border = if (enabled && !on) BorderStroke(1.dp, colors.outline) else null,
                modifier = Modifier.weight(1f).heightIn(min = 40.dp).semantics {
                    role = Role.Tab
                    spoken[index]?.let { contentDescription = it }
                },
            ) {
                Box(Modifier.heightIn(min = 40.dp).padding(horizontal = 8.dp), contentAlignment = Alignment.Center) {
                    Text(label, style = MaterialTheme.typography.labelLarge, textAlign = TextAlign.Center)
                }
            }
        }
    }
}

/** 2.8, 2.9: a label and its value in a details card: label titleSmall onSurfaceVariant, value bodyLarge. */
@Composable
internal fun V1GroupDetail(label: String, value: String) {
    Column(Modifier.fillMaxWidth().semantics(mergeDescendants = true) {}) {
        Text(label, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(value, style = MaterialTheme.typography.bodyLarge)
    }
}

/** 2.7: one member on the Members tab: the member line and a chevron; tapping it opens the member's page. */
@Composable
internal fun V1GroupMemberRow(line: String, onOpen: () -> Unit) {
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp)
        .clickable(role = Role.Button, onClick = onOpen), verticalAlignment = Alignment.CenterVertically) {
        Text(line, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        V1GroupChevron()
    }
}
