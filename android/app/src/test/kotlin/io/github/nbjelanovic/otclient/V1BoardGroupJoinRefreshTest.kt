package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshots.Snapshot
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createComposeRule
import io.github.nbjelanovic.otprotocol.CompanionGroupJoinStep
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** I-264: the Group tab reads the groups again after a join until the new group shows. Host Compose only. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1BoardGroupJoinRefreshTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val groupId = 0x1122334455667788uL
    private val group = V1BoardGroupSummary(0, groupId, 1u, 0,
        listOf(V1BoardGroupMember("Admin", administrator = true), V1BoardGroupMember("Me", administrator = false)),
        distrusted = false)
    private var state by mutableStateOf(V1BoardGroupState(supported = true, available = true, canCreate = true,
        joinProgress = V1BoardGroupJoinProgress(CompanionGroupJoinStep.SAVING, admin = false, groupId = groupId)))
    private var joined = false
    private var refreshesAfterJoin = 0
    /** How the device answers each Refresh after the join: false = lane busy, true = read, true + group listed. */
    private val script = ArrayDeque<Pair<Boolean, Boolean>>()

    private fun onAction(action: V1BoardGroupAction): Boolean {
        if (action != V1BoardGroupAction.Refresh) return true
        if (!joined) return true
        refreshesAfterJoin++
        val (accepted, listed) = script.removeFirstOrNull() ?: (true to true)
        if (accepted) state = state.copy(groups = if (listed) listOf(group) else emptyList())
        return accepted
    }

    private fun render() {
        compose.mainClock.autoAdvance = false
        compose.setContent {
            MaterialTheme { V1BoardGroupPanel(state, connected = true, onAction = ::onAction) }
        }
        compose.mainClock.advanceTimeBy(100)
    }

    private fun joinFinishes() {
        joined = true
        state = state.copy(joinProgress = V1BoardGroupJoinProgress(CompanionGroupJoinStep.JOINED, admin = false, groupId = groupId))
        Snapshot.sendApplyNotifications()
        compose.mainClock.advanceTimeBy(100)
    }

    @Test fun joinedReadsTheGroupsAgainThroughABusyLaneAndAnEarlyRead() {
        render()
        // The bench case: the device's lane is busy for a while, then the first read doesn't list the group yet.
        repeat(6) { script.addLast(false to false) }
        script.addLast(true to false)
        script.addLast(true to true)
        joinFinishes()
        compose.onNodeWithText("Joined. Your device is now in the group.").assertIsDisplayed()
        compose.onNodeWithText("You're not in a group yet. Create one or join one below.").assertDoesNotExist()
        compose.onNodeWithText("Reading the new group from your device.").assertIsDisplayed()

        compose.mainClock.advanceTimeBy(7_000)
        compose.onNodeWithText("You're not in a group yet. Create one or join one below.").assertDoesNotExist()
        assertEquals(7, refreshesAfterJoin)

        compose.mainClock.advanceTimeBy(5_000)
        assertEquals(8, refreshesAfterJoin)
        assertTrue(joinedGroupMissing(state).not())
        compose.onNodeWithText("Reading the new group from your device.").assertDoesNotExist()
        compose.onNodeWithText("You're not in a group yet. Create one or join one below.").assertDoesNotExist()

        // Once the group shows, the tab stops asking.
        compose.mainClock.advanceTimeBy(60_000)
        assertEquals(8, refreshesAfterJoin)
    }

    @Test fun readingStopsAfterItsLimitWhenTheGroupNeverShows() {
        render()
        repeat(100) { script.addLast(true to false) }
        joinFinishes()
        compose.mainClock.advanceTimeBy(200_000)
        val asked = refreshesAfterJoin
        assertTrue("asked $asked times", asked in 2..30)
        // After the limit the tab says what the device reports; Refresh groups still works.
        compose.onNodeWithText("Reading the new group from your device.").assertDoesNotExist()
        compose.mainClock.advanceTimeBy(60_000)
        assertEquals(asked, refreshesAfterJoin)
    }

    @Test fun joinedGroupMissingIsOnlyForTheJoiningDevice() {
        val joinedProgress = V1BoardGroupJoinProgress(CompanionGroupJoinStep.JOINED, admin = false, groupId = groupId)
        assertTrue(joinedGroupMissing(V1BoardGroupState(joinProgress = joinedProgress)))
        assertFalse(joinedGroupMissing(V1BoardGroupState(joinProgress = joinedProgress, groups = listOf(group))))
        assertTrue(joinedGroupMissing(V1BoardGroupState(joinProgress = joinedProgress,
            groups = listOf(group.copy(distrusted = true)))))
        assertFalse(joinedGroupMissing(V1BoardGroupState(joinProgress = joinedProgress.copy(admin = true))))
        assertFalse(joinedGroupMissing(V1BoardGroupState(
            joinProgress = joinedProgress.copy(step = CompanionGroupJoinStep.SAVING))))
        assertFalse(joinedGroupMissing(V1BoardGroupState()))
    }

    @Test fun aJoinedNoteGoesWithItsGroup() {
        // I-395 (2026-12-16 bench): after Leave group and Clear, the device still reports its last join as Joined.
        val joined = V1BoardGroupJoinProgress(CompanionGroupJoinStep.JOINED, admin = false, groupId = groupId)
        assertTrue(joinNoteShown(V1BoardGroupState(joinProgress = joined, groups = listOf(group)), readingJoined = false))
        assertTrue("while it is read", joinNoteShown(V1BoardGroupState(joinProgress = joined), readingJoined = true))
        assertFalse("left", joinNoteShown(V1BoardGroupState(joinProgress = joined,
            groups = listOf(group.copy(distrusted = true))), readingJoined = false))
        assertFalse("cleared", joinNoteShown(V1BoardGroupState(joinProgress = joined), readingJoined = false))
        assertTrue("under way", joinNoteShown(V1BoardGroupState(
            joinProgress = joined.copy(step = CompanionGroupJoinStep.SAVING)), readingJoined = false))
        assertFalse(joinNoteShown(V1BoardGroupState(), readingJoined = false))
    }
}
