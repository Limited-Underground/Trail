package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.isImeVisible
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationRail
import androidx.compose.material3.NavigationRailItem
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.movableContentOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics

/** Windows this wide or wider get the side rail (D-219 rule 2, Material's medium width class). */
internal const val V1_NAVIGATION_RAIL_MIN_WIDTH_DP = 600

/**
 * Bar or rail by window width, not orientation (D-219 G6). The width comes from the window, so an
 * open keyboard, which only shortens the usable height, never switches the layout.
 */
internal fun v1NavigationForWidth(windowWidthDp: Int): V1AppNavigationLayout =
    if (windowWidthDp >= V1_NAVIGATION_RAIL_MIN_WIDTH_DP) V1AppNavigationLayout.NAVIGATION_RAIL
    else V1AppNavigationLayout.BOTTOM_BAR

/** Words for the unread dot on the Messages tab, read by screen readers. */
internal const val V1_UNREAD_MESSAGES_DESCRIPTION = "Unread messages"

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun V1AppShell(
    state: V1AppNavigationState,
    onDestinationSelected: (V1AppDestination) -> Unit,
    messages: @Composable () -> Unit,
    group: @Composable () -> Unit,
    device: @Composable () -> Unit,
    /** Task 3 (D-221 Q-8): a dot on the Messages tab while a received message is unseen. */
    unreadMessages: Boolean = false,
    /** D-219 rule 8 (G7): the tab bar steps aside while the keyboard is open. */
    imeVisible: Boolean = WindowInsets.isImeVisible,
) {
    // I-147: the window width itself; Configuration.screenWidthDp changes meaning with the target SDK.
    val windowWidthDp = with(LocalDensity.current) { LocalWindowInfo.current.containerSize.width.toDp().value.toInt() }
    val layout = v1NavigationForWidth(windowWidthDp)
    Box(modifier = Modifier.fillMaxSize()) {
        val content: @Composable () -> Unit = when (state.selectedDestination) {
            V1AppDestination.MESSAGES -> messages
            V1AppDestination.GROUP -> group
            V1AppDestination.DEVICE -> device
        }
        val currentContent by rememberUpdatedState(content)
        // Move the same content instance between rail/bar layouts; do not destroy drafts on rotation.
        val retainedContent = remember { movableContentOf { V1CenteredContent { currentContent() } } }
        if (layout == V1AppNavigationLayout.NAVIGATION_RAIL) {
            Row(modifier = Modifier.fillMaxSize()) {
                V1NavigationRail(state.selectedDestination, onDestinationSelected, unreadMessages)
                Box(modifier = Modifier.weight(1f).fillMaxSize()) { retainedContent() }
            }
        } else {
            Column(modifier = Modifier.fillMaxSize()) {
                Box(modifier = Modifier.weight(1f).fillMaxSize()) { retainedContent() }
                if (!imeVisible) V1NavigationBar(state.selectedDestination, onDestinationSelected, unreadMessages)
            }
        }
    }
}

@Composable
private fun V1NavigationBar(
    selected: V1AppDestination,
    onDestinationSelected: (V1AppDestination) -> Unit,
    unreadMessages: Boolean,
) {
    NavigationBar {
        V1AppDestination.entries.forEach { destination ->
            NavigationBarItem(
                selected = destination == selected,
                onClick = { onDestinationSelected(destination) },
                // The label names the tab for screen readers; the icon is decoration (D-219 G10).
                icon = { V1DestinationIcon(destination, unreadMessages) },
                label = { Text(stringResource(destination.publicLabel)) },
            )
        }
    }
}

@Composable
private fun V1NavigationRail(
    selected: V1AppDestination,
    onDestinationSelected: (V1AppDestination) -> Unit,
    unreadMessages: Boolean,
) {
    NavigationRail {
        V1AppDestination.entries.forEach { destination ->
            NavigationRailItem(
                selected = destination == selected,
                onClick = { onDestinationSelected(destination) },
                icon = { V1DestinationIcon(destination, unreadMessages) },
                label = { Text(stringResource(destination.publicLabel)) },
            )
        }
    }
}

@Composable
private fun V1DestinationIcon(destination: V1AppDestination, unreadMessages: Boolean) {
    if (destination == V1AppDestination.MESSAGES && unreadMessages) {
        BadgedBox(badge = {
            Badge(Modifier.semantics { contentDescription = V1_UNREAD_MESSAGES_DESCRIPTION })
        }) { Icon(destination.icon, contentDescription = null) }
    } else {
        Icon(destination.icon, contentDescription = null)
    }
}

private val V1AppDestination.publicLabel: Int
    get() = when (this) {
        V1AppDestination.MESSAGES -> R.string.nav_messages
        V1AppDestination.GROUP -> R.string.nav_group
        V1AppDestination.DEVICE -> R.string.nav_device
    }

private val V1AppDestination.icon: ImageVector
    get() = when (this) {
        V1AppDestination.MESSAGES -> V1AppIcons.Messages
        V1AppDestination.GROUP -> V1AppIcons.Group
        V1AppDestination.DEVICE -> V1AppIcons.Device
    }
