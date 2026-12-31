package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.MutableState
import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupJoinStep
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.ui.test.assertHasNoClickAction
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.getUnclippedBoundsInRoot
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextClearance
import androidx.compose.ui.test.performTextInput
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import androidx.lifecycle.compose.LocalLifecycleOwner
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

private const val UNREADABLE = "Your device couldn't read this group. Try refreshing your groups."

/** I-144 task 4 (D-221 Q-4, Q-5, Q-6b, Q-7; D-229): the Group tab. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1BoardGroupPanelUiTest {
    @get:Rule val ui = createComposeRule()

    private class Names : V1GroupNameStore {
        val saved = mutableMapOf<ULong, Pair<String, Boolean>>()
        override fun name(groupId: ULong) = saved[groupId]?.first
        override fun administrator(groupId: ULong) = saved[groupId]?.second
        override fun save(groupId: ULong, name: String, administrator: Boolean): Boolean {
            saved[groupId] = (V1GroupNameRules.clean(name) ?: return false) to administrator
            return true
        }
    }

    private val names = Names()
    private val gps = mutableStateOf(V1PhoneGpsReading(V1PhoneGpsState.WAITING))

    private fun show(
        state: MutableState<V1BoardGroupState>,
        actions: MutableList<V1BoardGroupAction>,
        connected: Boolean = true,
        locations: GroupLocationSnapshot? = null,
        authority: ((V1BoardGroupSummary) -> V1GroupLocationAuthority?)? = null,
        endProgressSupported: Boolean = false,
        hasChat: Boolean = false,
    ) {
        ui.setContent {
            val tabs = rememberSaveableStateHolder()
            if (tabShown.value) tabs.SaveableStateProvider("group") { CompositionLocalProvider(
                LocalLifecycleOwner provides lifecycleOwner,
                LocalV1GroupNames provides names,
                LocalV1PhoneGps provides { active -> if (active) gps.value else V1PhoneGpsReading(V1PhoneGpsState.OFF) },
            ) {
                MaterialTheme {
                    V1BoardGroupPanel(state.value, connected, actions::add, authority, locations,
                        onOpenChat = if (chatReady.value) { group -> openedChats += group.groupId } else null,
                        endProgressSupported = endProgressSupported, hasChat = { hasChat })
                }
            } }
        }
    }

    /** As the app's tabs: a tab that is left keeps its saved state and is not on screen. */
    private val tabShown = mutableStateOf(true)
    private val chatReady = mutableStateOf(true)
    private val openedChats = mutableListOf<ULong>()
    private val lifecycleOwner = object : LifecycleOwner {
        override val lifecycle = LifecycleRegistry.createUnsafe(this).apply { currentState = Lifecycle.State.RESUMED }
    }

    /** I-619 (2026-12-30 bench): one group the device could not read hid them all. */
    @Test fun aGroupTheDeviceCannotReadIsMarkedAndTheOthersOpen() {
        names.save(5uL, "Ridge walk", false)
        val live = V1BoardGroupSummary(0, 5uL, 1u, 0, listOf(V1BoardGroupMember("Ana", true)), distrusted = false)
        val state = mutableStateOf(V1BoardGroupState(true, true, canCreate = true, groups = listOf(live), unreadable = setOf(1)))
        show(state, mutableListOf())
        ui.onNodeWithText(UNREADABLE).assertExists().assertHasNoClickAction()
        ui.onNodeWithText("Ridge walk").performClick()
        ui.onNodeWithText(UNREADABLE).assertDoesNotExist()
        ui.runOnIdle { state.value = state.value.copy(groups = emptyList()) }
        ui.onNodeWithText("You're not in a group yet", substring = true).assertDoesNotExist()
    }

    @Test fun tabReadsGroupsByItselfAndCreatesANamedGroup() {
        val state = mutableStateOf(V1BoardGroupState())
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        ui.runOnIdle { assertEquals(listOf(V1BoardGroupAction.Reread), actions) }
        ui.onNodeWithText("Create group").assertDoesNotExist()
        ui.runOnIdle { state.value = V1BoardGroupState(supported = true, available = true, canCreate = true) }
        ui.onNodeWithText("You're not in a group yet. Join one or create one.").assertExists()
        // Visual Batch 2 item 2.6: Create group opens its own page.
        ui.onNodeWithText("Create group").performClick()
        ui.onNodeWithContentDescription("Back to groups").assertExists()
        ui.onNodeWithText("Create a group").assertExists()
        ui.onNodeWithText("Create group").performScrollTo().assertIsNotEnabled()
        ui.onNodeWithText("Group name").performScrollTo().performTextInput("Ridge crew")
        ui.onNodeWithText("10/40").assertExists()
        ui.onNodeWithText("Everyone shares their location to join.").assertExists()
        // A Required group asks for agreement first (D-360): see creatingARequiredGroupAgreesAndSharesFromTheStart.
        ui.onNodeWithText("Preferred").performScrollTo().performClick()
        ui.onNodeWithText("Create group").performScrollTo().performClick()
        ui.runOnIdle {
            // I-158: the name goes to the device with Create.
            assertEquals(V1BoardGroupAction.Create(1, "Ridge crew"), actions.last())
            state.value = readState(sampleRoster()).copy(canCreate = true, createdGroup = GROUP)
        }
        ui.runOnIdle { assertEquals("Ridge crew" to true, names.saved[GROUP]) }
        // The device's answer returns to the list, where the new group is one row; it opens its own page.
        ui.onNodeWithText("Create a group").assertDoesNotExist()
        ui.onNodeWithText("You · Administrator").assertDoesNotExist()
        ui.onNodeWithText("Ridge crew").performClick()
        ui.onNodeWithText("You · Administrator").assertExists()
        ui.onNodeWithText("Member 2").assertExists()
        ui.onNodeWithText("Members (2 of 6)").assertExists()
        ui.onNodeWithText(GROUP_END).performScrollTo()
        ui.onNodeWithText("Group 0000000000000107", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Signed roster", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Stop trusting", substring = true).assertDoesNotExist()
    }

    /** D-360: whoever creates a Required group agrees like every member, and shares from the start. */
    @Test fun creatingARequiredGroupAgreesAndSharesFromTheStart() {
        val state = mutableStateOf(V1BoardGroupState(supported = true, available = true, canCreate = true))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions, authority = { linkAuthority })
        ui.onNodeWithText("Create group").performClick()
        ui.onNodeWithText("Group name").performScrollTo().performTextInput("Ridge crew")
        ui.onNodeWithText("Required").performScrollTo().performClick()
        ui.onNodeWithText("Create group").performScrollTo().performClick()
        // The same agreement members see; nothing goes to the device until it is given and the phone has a fix.
        ui.onNodeWithText("Create Ridge crew?").assertExists()
        ui.onNodeWithText("This group requires location sharing.", substring = true).assertExists()
        ui.onNodeWithText("also while MeshTrail is closed, until you turn it off or leave the group", substring = true)
            .assertExists()
        ui.onNodeWithText("To create the group, agree and let your phone find its GPS position.", substring = true).assertExists()
        ui.onNodeWithText("To join", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Cancel").performClick()
        ui.onNodeWithText("Create Ridge crew?").assertDoesNotExist()
        ui.runOnIdle { assertTrue(actions.none { it is V1BoardGroupAction.Create }) }
        ui.onNodeWithText("Create group").performScrollTo().performClick()
        ui.onNode(hasText("Create group") and hasAnyAncestor(isDialog())).assertDoesNotExist()
        ui.onNodeWithText("Agree to share").performClick()
        ui.onNodeWithText("Waiting for phone GPS.").assertExists()
        ui.onNode(hasText("Create group") and hasAnyAncestor(isDialog())).assertIsNotEnabled()
        ui.runOnIdle { gps.value = V1PhoneGpsReading(V1PhoneGpsState.READY, V1PhonePosition(45.0, 19.0)) }
        ui.onNodeWithText("Your phone found its position.").assertExists()
        ui.onNode(hasText("Create group") and hasAnyAncestor(isDialog())).performClick()
        ui.runOnIdle {
            assertEquals(V1BoardGroupAction.Create(2, "Ridge crew"), actions.last())
            assertEquals(1, actions.count { it is V1BoardGroupAction.Create })
            linkAuthority = V1GroupLocationAuthority(LocationBinding(LocationAudience(LocationAudienceKind.GROUP, 9, 4), 1),
                board) { true }
            state.value = readState(sampleRoster().copy(locationRule = 2)).copy(canCreate = true, createdGroup = GROUP)
        }
        // Once the device lists the new group, sharing is turned on in the device by itself, once (as after a join).
        ui.mainClock.advanceTimeBy(2_100)
        ui.runOnIdle { assertEquals(1, board.ons) }
        ui.runOnIdle { assertEquals("Ridge crew" to true, names.saved[GROUP]) }
    }

    @Test fun groupNameMustFitTheInvitation() {
        val state = mutableStateOf(V1BoardGroupState(supported = true, available = true, canCreate = true))
        show(state, mutableListOf())
        ui.onNodeWithText("Create group").performClick()
        ui.onNodeWithText("Group name").performScrollTo().performTextInput("x".repeat(45))
        ui.onNodeWithText("40/40").assertExists()
        ui.onNodeWithText("Group name").performTextClearance()
        // Twenty emoji are 20 characters but 80 bytes, more than an invitation carries.
        ui.onNodeWithText("Group name").performTextInput("🏔".repeat(20))
        ui.onNodeWithText("Use a shorter name.").assertExists()
        ui.onNodeWithText("Create group").performScrollTo().assertIsNotEnabled()
    }

    @Test fun memberLeavesAndCannotInvite() {
        names.save(GROUP, "Crew", administrator = false)
        val group = sampleRoster()
        val state = mutableStateOf(readState(group))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        // I-158: the administrator by the public name the device keeps in the roster.
        ui.onNodeWithText("Admin · Administrator").assertExists()
        ui.onNodeWithText("Group rule: location sharing preferred").assertExists()
        ui.onNodeWithText("Invite someone").assertDoesNotExist()
        ui.onNodeWithText("Leave group").performScrollTo().performClick()
        ui.onNodeWithText("Leave Crew?").assertExists()
        ui.onNodeWithText("Your device tells the administrator's device that you left", substring = true).assertExists()
        // D-488: joining from nearby is the first way back.
        ui.onNodeWithText("ask to join again under Groups nearby", substring = true).assertExists()
        ui.onNodeWithText("Cancel").performClick()
        ui.onNodeWithText("Leave Crew?").assertDoesNotExist()
        ui.onNodeWithText("Leave group").performScrollTo().performClick()
        ui.runOnIdle { actions.clear() }
        ui.onNodeWithText("Your device tells the administrator's device that you left", substring = true).assertExists()
        ui.onNode(hasText("Leave group") and hasAnyAncestor(isDialog())).performClick()
        // I-425 / D-337: Leave goes to the administrator's device; Stop Trust would only mark it here.
        ui.runOnIdle { assertEquals(listOf<V1BoardGroupAction>(V1BoardGroupAction.Leave(group)), actions) }
        // Until the administrator's device takes this one off, the card says so and offers no second Leave.
        state.value = readState(group).copy(leaving = setOf(group.groupId))
        ui.waitForIdle()
        ui.onNodeWithText("Leaving. The group shows as removed once the administrator's device takes you off it.")
            .performScrollTo().assertExists()
        ui.onNodeWithText("Leave group").assertDoesNotExist()
        // D-340: stop here at once with Stop Trust, while the device keeps sending the leave.
        ui.runOnIdle { actions.clear() }
        ui.onNodeWithText("Stop using this group on this phone now").performScrollTo().performClick()
        ui.runOnIdle { assertEquals(listOf<V1BoardGroupAction>(V1BoardGroupAction.StopTrust(group)), actions) }
    }

    /** I-501: with this phone's record lost, the device's own answer decides between Group settings and Leave. */
    @Test fun withoutThisPhonesRecordTheDeviceSaysWhoAdministersTheGroup() {
        val group = sampleRoster().copy(name = "Crew")
        val state = mutableStateOf(readState(group).copy(administers = mapOf(GROUP to true)))
        show(state, mutableListOf())
        openGroup("Crew")
        ui.onNodeWithText("Leave group").assertDoesNotExist()
        ui.onNodeWithText("Group settings").performClick()
        ui.onNodeWithText(GROUP_END).performScrollTo().assertExists()
        // The settings page stays open through a read; a device that says no closes it and offers Leave.
        ui.runOnIdle { state.value = state.value.copy(administers = mapOf(GROUP to false)) }
        ui.onNodeWithText("Leave group").performScrollTo().assertExists()
        ui.onNodeWithText("Group settings").assertDoesNotExist()
        // This phone's own record goes first.
        assertEquals(true, V1GroupNameRules.administrator(GROUP, Names().also { it.save(GROUP, "Crew", true) }, state.value))
    }

    /** I-501: opening one's own invitation must not record this phone as a member of the group it administers. */
    @Test fun ownInvitationNeverRecordsTheAdministratorAsAMember() {
        val group = assertNotNullGroup(sampleInvite(0))
        reviewState.value = reviewState.value.copy(administers = mapOf(group to true))
        val (_, actions) = review(0)
        ui.onNodeWithText("Join group").performClick()
        ui.runOnIdle {
            assertTrue(actions.any { it is V1BoardGroupAction.Join })
            assertEquals(null, names.administrator(group))
        }
    }

    @Test fun administratorEndsTheGroupForEveryone() {
        // I-158 / D-231: the administrator's device ends the group for every member, after a confirmation.
        names.save(GROUP, "Crew", administrator = true)
        val group = sampleRoster()
        val state = mutableStateOf(readState(group))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        ui.onNodeWithText(GROUP_END).performScrollTo().performClick()
        ui.onNodeWithText("End Crew for everyone?").assertExists()
        ui.onNodeWithText(GROUP_END_TEXT).assertExists()
        ui.onNodeWithText("Cancel").performClick()
        ui.runOnIdle { assertTrue(actions.none { it is V1BoardGroupAction.EndGroup }) }
        ui.onNodeWithText(GROUP_END).performScrollTo().performClick()
        ui.onNode(hasText(GROUP_END) and hasAnyAncestor(isDialog())).performClick()
        ui.runOnIdle {
            assertEquals(listOf<V1BoardGroupAction>(V1BoardGroupAction.EndGroup(group)),
                actions.filterIsInstance<V1BoardGroupAction.EndGroup>())
        }
    }

    @Test fun anEndedGroupShowsWhoEndedItAndOnlyClear() {
        // I-158 / D-231 (I-381): an ended group reads as ended on every phone, and Clear frees its place.
        names.save(GROUP, "Crew", administrator = false)
        val group = sampleRoster().copy(ended = true)
        val state = mutableStateOf(readState(group))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        ui.onNodeWithText(GROUP_ENDED_BY_ADMIN).assertExists()
        listOf("Leave group", GROUP_END, "Invite someone", "Share my location", "Open group chat").forEach {
            ui.onNodeWithText(it).assertDoesNotExist()
        }
        ui.onNodeWithText("Clear").performScrollTo().performClick()
        ui.onNodeWithText(GROUP_CLEAR_TEXT).assertExists()
        ui.onNodeWithText(CLEAR_CHAT).assertDoesNotExist()
        ui.onNode(hasText("Clear") and hasAnyAncestor(isDialog())).performClick()
        ui.runOnIdle {
            assertEquals(listOf<V1BoardGroupAction>(V1BoardGroupAction.Forget(group)),
                actions.filterIsInstance<V1BoardGroupAction.Forget>())
        }
    }

    @Test fun clearOffersToDeleteTheGroupsChatToo() {
        // I-583: off at first, and off again after Cancel.
        names.save(GROUP, "Crew", administrator = false)
        val group = sampleRoster().copy(distrusted = true)
        val actions = mutableListOf<V1BoardGroupAction>()
        show(mutableStateOf(readState(group)), actions, hasChat = true)
        openGroup("Crew")
        ui.onNodeWithText("Clear").performScrollTo().performClick()
        ui.onNodeWithText(CLEAR_CHAT).performClick()
        ui.onNodeWithText("Cancel").performClick()
        repeat(2) { chosen ->
            ui.onNodeWithText("Clear").performScrollTo().performClick()
            if (chosen == 1) ui.onNodeWithText(CLEAR_CHAT).performClick()
            ui.onNode(hasText("Clear") and hasAnyAncestor(isDialog())).performClick()
        }
        ui.runOnIdle {
            assertEquals(listOf(V1BoardGroupAction.Forget(group), V1BoardGroupAction.Forget(group, deleteChat = true)),
                actions.filterIsInstance<V1BoardGroupAction.Forget>())
        }
    }

    @Test fun theClearAndLeaveDialogsStayThroughReadsThatChangeNoGroup() {
        // I-426, I-425 (2026-12-18 bench): Clear on an ended group did nothing. The dialog was tied to the whole group
        // state, so the reads every few seconds (join progress, pair states) closed it before it could be confirmed.
        names.save(GROUP, "Crew", administrator = false)
        val ended = sampleRoster().copy(ended = true)
        val state = mutableStateOf(readState(ended))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        ui.onNodeWithText("Clear").performScrollTo().performClick()
        ui.onNodeWithText(GROUP_CLEAR_TEXT).assertExists()
        // A pair-state read: the same group as a new copy, and a join progress answer.
        state.value = readState(ended.copy()).copy(joinProgress = V1BoardGroupJoinProgress(CompanionGroupJoinStep.NONE, false, 0uL))
        ui.waitForIdle()
        ui.onNodeWithText(GROUP_CLEAR_TEXT).assertExists()
        ui.onNode(hasText("Clear") and hasAnyAncestor(isDialog())).performClick()
        ui.runOnIdle { assertEquals(1, actions.filterIsInstance<V1BoardGroupAction.Forget>().size) }

        // Leave on a live group, the same way.
        val live = sampleRoster()
        state.value = readState(live)
        ui.waitForIdle()
        ui.onNodeWithText("Leave group").performScrollTo().performClick()
        state.value = readState(live.copy())
        ui.waitForIdle()
        ui.onNode(hasText("Leave group") and hasAnyAncestor(isDialog())).performClick()
        ui.runOnIdle { assertEquals(1, actions.filterIsInstance<V1BoardGroupAction.Leave>().size) }
        // A different roster (a new version) still closes the dialog.
        ui.onNodeWithText("Leave group").performScrollTo().performClick()
        state.value = readState(live.copy(version = live.version + 1u))
        ui.waitForIdle()
        ui.onNode(hasText("Leave group") and hasAnyAncestor(isDialog())).assertDoesNotExist()
    }

    @Test fun clearingAGroupYouEndedWarnsAboutMembersNotReached() {
        // #485 review: the administrator's Clear stops telling members who have not been reached yet.
        names.save(GROUP, "Crew", administrator = true)
        val group = sampleRoster().copy(ended = true)
        val state = mutableStateOf(readState(group))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        ui.onNodeWithText(GROUP_ENDED_BY_YOU).assertExists()
        ui.onNodeWithText("Clear").performScrollTo().performClick()
        ui.onNodeWithText(GROUP_CLEAR_ENDED_TEXT).assertExists()
        ui.onNodeWithText("Cancel").performClick()
        ui.runOnIdle { assertTrue(actions.none { it is V1BoardGroupAction.Forget }) }
    }

    /** I-158: an ended group asks how far its end went only from a device that has feature bit 15. */
    @Test fun anEndedGroupAsksForItsEndProgressOnlyWhenTheDeviceCanAnswer() {
        names.save(GROUP, "Crew", administrator = true)
        val state = mutableStateOf(readState(sampleRoster().copy(ended = true)))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        ui.onNodeWithText(GROUP_ENDED_BY_YOU).assertExists()
        ui.mainClock.advanceTimeBy(12_000)
        ui.runOnIdle { assertTrue(actions.none { it is V1BoardGroupAction.EndProgress }) }
    }

    @Test fun anEndedGroupAsksADeviceWithTheFeature() {
        names.save(GROUP, "Crew", administrator = true)
        val state = mutableStateOf(readState(sampleRoster().copy(ended = true)))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions, endProgressSupported = true)
        openGroup("Crew")
        ui.runOnIdle { assertTrue(actions.any { it == V1BoardGroupAction.EndProgress(GROUP) }) }
    }

    @Test fun groupWithoutAKnownNameInvitesUnderTheDefaultName() {
        val group = sampleRoster()
        val state = mutableStateOf(readState(group))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup(V1GroupNameRules.FALLBACK)
        ui.onNodeWithText("Leave group").performScrollTo()
        ui.onNodeWithText("Invite someone").performScrollTo().performClick()
        ui.runOnIdle {
            assertEquals(V1BoardGroupAction.Invite(group, V1GroupNameRules.FALLBACK), actions.last())
        }
    }

    /** I-446: the list says which groups are no longer live here, and a Leave is followed by reads until it lands. */
    @Test fun theListMarksLeftRemovedAndEndedGroupsAndReadsAgainWhileALeaveWaits() {
        names.save(GROUP, "Crew", administrator = false)
        val group = sampleRoster()
        val state = mutableStateOf(readState(group).copy(leaving = setOf(GROUP)))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        ui.onNodeWithText("Leaving").assertExists()
        ui.runOnIdle { actions.clear() }
        ui.mainClock.advanceTimeBy(LEAVE_POLL_MS + 500)
        ui.runOnIdle { assertTrue(V1BoardGroupAction.Reread in actions) }
        // The administrator's device took this one off: the read shows the group as removed, and the reads stop.
        ui.runOnIdle { state.value = readState(sampleRoster(distrusted = true)); actions.clear() }
        ui.onNodeWithText("Removed from this device").assertExists()
        ui.onNodeWithText("Leaving").assertDoesNotExist()
        ui.mainClock.advanceTimeBy(3 * LEAVE_POLL_MS)
        ui.runOnIdle { assertTrue(V1BoardGroupAction.Reread !in actions) }
        openGroup("Crew")
        ui.onNodeWithText("Clear").performScrollTo().assertExists()
        ui.onNodeWithContentDescription("Back to groups").performClick()
        ui.runOnIdle { state.value = readState(group.copy(ended = true)) }
        ui.onNodeWithText("Ended").assertExists()
        ui.runOnIdle { state.value = readState(group) }
        ui.onNodeWithText("Ended").assertDoesNotExist()
        ui.onNodeWithText("Removed from this device").assertDoesNotExist()
    }

    @Test fun removedGroupShowsOnlyClearWhichAsksFirst() {
        names.save(GROUP, "Crew", administrator = false)
        val group = sampleRoster(distrusted = true)
        val state = mutableStateOf(readState(group))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        ui.onNodeWithText("Removed from this device.").assertExists()
        listOf("Leave group", GROUP_END, "Invite someone", "Share my location").forEach {
            ui.onNodeWithText(it).assertDoesNotExist()
        }
        // I-199 (D-307): Clear frees the removed group's place, after a confirmation; Cancel sends nothing.
        ui.onNodeWithText("Clear").performScrollTo().performClick()
        ui.onNodeWithText("Clear Crew?").assertExists()
        ui.onNodeWithText(GROUP_CLEAR_TEXT).assertExists()
        ui.onNodeWithText("Cancel").performClick()
        ui.runOnIdle { assertTrue(actions.none { it is V1BoardGroupAction.Forget }) }
        ui.onNodeWithText("Clear").performScrollTo().performClick()
        ui.onNode(hasText("Clear") and hasAnyAncestor(isDialog())).performClick()
        ui.runOnIdle {
            assertEquals(listOf<V1BoardGroupAction>(V1BoardGroupAction.Forget(group)),
                actions.filterIsInstance<V1BoardGroupAction.Forget>())
        }
    }

    @Test fun aNoticeStaysOnItsPageAndGoesWhenThePersonLeaves() {
        // I-543 (2026-12-26 bench): "Cleared..." still showed 15 minutes later on another group's page, on Join a group
        // and on Create a group.
        names.save(GROUP, "Crew", administrator = false)
        names.save(GROUP + 1uL, "Home", administrator = false)
        val crew = sampleRoster(distrusted = true)
        val home = sampleRoster().copy(slot = 1, groupId = GROUP + 1uL)
        val both = readState(crew).copy(groups = listOf(crew, home), canCreate = true)
        val state = mutableStateOf(both)
        val cleared = "Cleared. Its place on this device is free for another group."
        show(state, mutableListOf())
        fun clear() {
            openGroup("Crew")
            ui.onNodeWithText("Clear").performScrollTo().performClick()
            ui.onNode(hasText("Clear") and hasAnyAncestor(isDialog())).performClick()
            ui.runOnIdle { state.value = both.copy(busy = true, groups = emptyList()) }
            ui.waitForIdle()
        }
        val after = both.copy(groups = listOf(home), notice = cleared)
        clear()
        ui.runOnIdle { state.value = after }
        // The app went back to the list by itself, and says it there.
        ui.onNodeWithText(cleared).assertExists()
        openGroup("Home")
        ui.onNodeWithText(cleared).assertDoesNotExist()
        ui.onNodeWithContentDescription("Back to groups").performClick()
        ui.onNodeWithText(cleared).assertDoesNotExist()
        ui.onNodeWithText("Join group").performClick()
        ui.onNodeWithText(cleared).assertDoesNotExist()
        ui.onNodeWithContentDescription("Back to groups").performClick()
        // The next one shows again; one that comes after the person went elsewhere does not follow them.
        ui.runOnIdle { state.value = both }
        clear()
        ui.onNodeWithContentDescription("Back to groups").performClick()
        ui.runOnIdle { state.value = after }
        ui.onNodeWithText(cleared).assertDoesNotExist()
        // Why the groups cannot be read shows everywhere.
        ui.runOnIdle { state.value = after.copy(available = false, groups = emptyList(), notice = "Couldn't read") }
        ui.onNodeWithText("Couldn't read").assertExists()
    }

    @Test fun busyRosterBlocksChanges() {
        names.save(GROUP, "Crew", administrator = true)
        val state = mutableStateOf(readState(sampleRoster(), busy = true))
        show(state, mutableListOf())
        ui.onNodeWithText("Refresh").assertIsNotEnabled()
        openGroup("Crew")
        ui.onNodeWithText(GROUP_END).performScrollTo().assertIsNotEnabled()
        ui.onNodeWithText("Invite someone").performScrollTo().assertIsNotEnabled()
    }

    @Test fun invitationCountsDownAndExpires() {
        names.save(GROUP, "Crew", administrator = true)
        val state = mutableStateOf(readState(sampleRoster()).copy(
            invite = V1BoardGroupInvite(GROUP, "Crew", "MESHTRAIL-INVITE-1:AAAA", System.currentTimeMillis()),
        ))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        ui.onNodeWithText("Invitation to Crew").assertExists()
        // Coming back to the tab doesn't read the groups again: that would drop the live invitation.
        ui.runOnIdle { assertTrue(actions.none { it == V1BoardGroupAction.Reread }) }
        ui.onNodeWithText("Works once, while your device stays on.", substring = true).assertExists()
        ui.onNodeWithText("left", substring = true).assertExists()
        ui.onNodeWithText("MESHTRAIL-INVITE-1:AAAA").assertExists()
        ui.runOnIdle {
            state.value = state.value.copy(
                invite = V1BoardGroupInvite(GROUP, "Crew", "MESHTRAIL-INVITE-1:BBBB", System.currentTimeMillis() - 200_000),
            )
        }
        ui.onNodeWithText("This invitation has expired. Tap Invite someone to make a new one.").assertExists()
        ui.onNodeWithText("MESHTRAIL-INVITE-1:BBBB").assertDoesNotExist()
        // Not connected: no invitation card.
        ui.runOnIdle { state.value = state.value.copy(available = false) }
        ui.onNodeWithText("Invitation to Crew").assertDoesNotExist()
    }

    @Test fun joiningAGroupWithLocationOff() {
        val (bytes, actions) = review(rule = 0)
        ui.onNodeWithText("Location sharing is off in this group.").assertExists()
        ui.onNodeWithText("Share and join").assertDoesNotExist()
        ui.onNodeWithText("Join group").performClick()
        ui.runOnIdle {
            assertEquals(V1BoardGroupAction.Join(bytes), actions.first { it is V1BoardGroupAction.Join })
            assertEquals("Crew" to false, names.saved.values.single())
        }
    }

    @Test fun preferredRuleOffersBothChoicesAndSharingStartsAfterTheJoin() {
        val (bytes, actions) = review(rule = 1)
        ui.onNodeWithText("You can join either way", substring = true).assertExists()
        ui.onNodeWithText("Join without sharing").assertExists()
        ui.onNodeWithText("Share and join").performClick()
        ui.runOnIdle {
            assertTrue(actions.none { it is V1BoardGroupAction.Create })
            assertEquals(1, actions.count { it is V1BoardGroupAction.Join })
            assertEquals(V1BoardGroupAction.Join(bytes), actions.first { it is V1BoardGroupAction.Join })
            // After the Join, only read-only Join Progress questions follow (F8 step 2e).
            assertTrue(actions.dropWhile { it !is V1BoardGroupAction.Join }.drop(1)
                .all { it == V1BoardGroupAction.JoinProgress || it == V1BoardGroupAction.Reread })
            // The joined group shows. With no device link yet the share choice waits (D-286: the device keeps it).
            val id = assertNotNullGroup(bytes)
            reviewState.value = readState(sampleRoster().copy(groupId = id)).copy(canCreate = true)
        }
        // The join returns to the list; the group's sharing is on its Location tab.
        openGroup("Crew")
        ui.onNodeWithText("Location").performClick()
        ui.onNodeWithText("Your location: checking with your device…").performScrollTo()
        ui.onNodeWithText("Share my location").assertIsNotEnabled()
        // The device's link is there: sharing is turned on in the device by itself, once.
        ui.runOnIdle {
            linkAuthority = V1GroupLocationAuthority(LocationBinding(LocationAudience(LocationAudienceKind.GROUP, 9, 4), 1),
                board) { true }
            reviewState.value = reviewState.value.copy()
        }
        ui.mainClock.advanceTimeBy(2_100)
        ui.runOnIdle { assertEquals(1, board.ons) }
        ui.onNodeWithText("Stop sharing").performScrollTo()
    }

    /** The device finished this join: it says Joined, and then lists the group. */
    private fun joinFinishes(bytes: ByteArray, rule: Int = 0): ULong {
        val id = assertNotNullGroup(bytes)
        val joined = V1BoardGroupJoinProgress(CompanionGroupJoinStep.JOINED, admin = false, groupId = id)
        ui.runOnIdle { reviewState.value = reviewState.value.copy(joinProgress = joined) }
        ui.runOnIdle { assertTrue(openedChats.isEmpty()) }
        ui.runOnIdle {
            reviewState.value = readState(sampleRoster().copy(groupId = id, locationRule = rule))
                .copy(canCreate = true, joinProgress = joined)
        }
        return id
    }

    /** D-418 (I-541): the bench phone stayed on the Groups list with "Joined." after a join. */
    @Test fun aFinishedJoinOpensTheGroupsChatOnce() {
        val (bytes, _) = review(rule = 0)
        ui.onNodeWithText("Join group").performClick()
        val id = joinFinishes(bytes)
        ui.runOnIdle { assertEquals(listOf(id), openedChats) }
        // Back on the tab, or the groups read again: the chat does not open a second time.
        ui.runOnIdle { tabShown.value = false }
        ui.runOnIdle { tabShown.value = true }
        ui.runOnIdle { reviewState.value = reviewState.value.copy(groups = emptyList()) }
        ui.runOnIdle { reviewState.value = readState(sampleRoster().copy(groupId = id)).copy(joinProgress = reviewState.value.joinProgress) }
        ui.runOnIdle { assertEquals(listOf(id), openedChats) }
    }

    @Test fun aJoinWaitsForTheChatAndForSharingToStart() {
        chatReady.value = false
        val (bytes, _) = review(rule = 1)
        ui.onNodeWithText("Share and join").performClick()
        val id = joinFinishes(bytes, rule = 1)
        ui.runOnIdle { chatReady.value = true }
        ui.runOnIdle { assertTrue("sharing starts first", openedChats.isEmpty()) }
        ui.runOnIdle {
            linkAuthority = V1GroupLocationAuthority(LocationBinding(LocationAudience(LocationAudienceKind.GROUP, 9, 4), 1),
                board) { true }
            reviewState.value = reviewState.value.copy()
        }
        ui.mainClock.advanceTimeBy(2_100)
        ui.runOnIdle {
            assertEquals(1, board.ons)
            assertEquals(listOf(id), openedChats)
        }
    }

    @Test fun someoneWhoWentToAnotherPageIsNotPulledIntoTheChat() {
        val (bytes, _) = review(rule = 0)
        ui.onNodeWithText("Join group").performClick()
        ui.onNodeWithText("Create group").performClick()
        ui.onNodeWithContentDescription("Back to groups").performClick()
        joinFinishes(bytes)
        ui.runOnIdle { assertTrue(openedChats.isEmpty()) }
        ui.onNodeWithText("Crew").assertExists()
    }

    @Test fun someoneWhoWentToAnotherTabIsNotPulledIntoTheChat() {
        val (bytes, _) = review(rule = 0)
        ui.onNodeWithText("Join group").performClick()
        ui.runOnIdle { tabShown.value = false }
        joinFinishes(bytes)
        ui.runOnIdle { tabShown.value = true }
        ui.onNodeWithText("Crew").assertExists()
        ui.runOnIdle { assertTrue(openedChats.isEmpty()) }
    }

    @Test fun someoneWhoLeftTheAppIsNotPulledIntoTheChat() {
        val (bytes, _) = review(rule = 0)
        ui.onNodeWithText("Join group").performClick()
        ui.runOnIdle { lifecycleOwner.lifecycle.currentState = Lifecycle.State.CREATED }
        ui.runOnIdle { lifecycleOwner.lifecycle.currentState = Lifecycle.State.RESUMED }
        joinFinishes(bytes)
        ui.onNodeWithText("Crew").assertExists()
        ui.runOnIdle { assertTrue(openedChats.isEmpty()) }
    }

    private var linkAuthority: V1GroupLocationAuthority? = null
    private val board = object : LocationScopeBoard {
        var status = V1LocationScopeStatus.UNKNOWN.copy(sharing = V1MySharing.OFF)
        var ons = 0
        override fun status() = status
        override fun shareOn(result: (CompanionLocationStatus?) -> Unit) {
            ons++
            status = status.copy(sharing = V1MySharing.DEVICE_GPS)
            result(CompanionLocationStatus.OK)
        }
        override fun shareOff(): Boolean { status = status.copy(sharing = V1MySharing.OFF); return true }
        override fun request(result: (CompanionLocationStatus?) -> Unit) = result(null)
        override fun refresh() = Unit
    }

    @Test fun requiredRuleNeedsAgreementAndAPhoneFixAndCancelNeverJoins() {
        val (bytes, actions) = review(rule = 2)
        ui.onNodeWithText("This group requires location sharing.", substring = true).assertExists()
        // I-428: the device keeps sharing while the app is closed (D-286); never "while MeshTrail is open".
        ui.onNodeWithText("also while MeshTrail is closed, until you turn it off or leave the group", substring = true).assertExists()
        ui.onNodeWithText("while MeshTrail is open", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Join group").assertDoesNotExist()
        ui.onNodeWithText("Agree to share").performClick()
        ui.onNodeWithText("Waiting for phone GPS.").assertExists()
        ui.onNodeWithText("Join group").assertIsNotEnabled()
        ui.runOnIdle { gps.value = V1PhoneGpsReading(V1PhoneGpsState.ALLOW) }
        ui.onNodeWithText("Allow phone location to continue.").assertExists()
        ui.runOnIdle { gps.value = V1PhoneGpsReading(V1PhoneGpsState.READY, V1PhonePosition(45.0, 19.0)) }
        ui.onNodeWithText("Your phone found its position.").assertExists()
        ui.onNodeWithText("Join group").assertIsEnabled()
        ui.onNodeWithText("Cancel").performClick()
        ui.runOnIdle { assertTrue(actions.none { it is V1BoardGroupAction.Join }) }
        ui.onNodeWithText("Review invitation").performScrollTo().performClick()
        ui.onNodeWithText("Join group").assertDoesNotExist()
        ui.onNodeWithText("Agree to share").performClick()
        ui.onNodeWithText("Join group").performClick()
        ui.runOnIdle { assertEquals(V1BoardGroupAction.Join(bytes), actions.first { it is V1BoardGroupAction.Join }) }
    }

    @Test fun pastedTextThatIsNotAnInvitationIsRefused() {
        val state = mutableStateOf(V1BoardGroupState(supported = true, available = true, canCreate = true))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        ui.onNodeWithText("Join group").performClick()
        ui.onNodeWithText("Invite code").performScrollTo().performTextInput("not a code")
        ui.onNodeWithText("Review invitation").performScrollTo().performClick()
        ui.onNodeWithText("That isn't a MeshTrail invite code.").assertExists()
        ui.runOnIdle { assertTrue(actions.none { it is V1BoardGroupAction.Join }) }
    }

    @Test fun wherePeopleAreShowsDistanceAndDirectionWithoutCoordinates() {
        names.save(GROUP, "Crew", administrator = true)
        // Member 2 is about 1.1 km north of the phone, two minutes old; Member 3 has shared nothing.
        val roster = sampleRoster().copy(members = listOf(V1BoardGroupMember("Admin", true, "a1"),
            V1BoardGroupMember("Member 2", false, "b2"), V1BoardGroupMember("Member 3", false, "c3")))
        val state = mutableStateOf(readState(roster).copy(locations = listOf(
            V1GroupMemberLocation(GROUP, "b2", stale = false, latitudeE4 = 451_100, longitudeE4 = 190_000, ageSeconds = 120),
            V1GroupMemberLocation(GROUP, "a1", stale = false, latitudeE4 = 450_000, longitudeE4 = 190_000, ageSeconds = 600))))
        // The device's own location state; the people come from the group's members' positions (I-212).
        val snapshot = GroupLocationSnapshot.create(
            GroupLocationProvenance.DEVICE_AUTHORITATIVE_SNAPSHOT, 1, CompanionPositionSharingState.ACTIVE,
            GroupLocationPosition.unavailable(), emptyList(),
        )!!
        gps.value = V1PhoneGpsReading(V1PhoneGpsState.ALLOW)
        show(state, mutableListOf(), locations = snapshot)
        // Visual Batch 2 item 2.7: where people are is on the group's Location tab.
        ui.onNodeWithText("Where people are").assertDoesNotExist()
        openGroup("Crew")
        ui.onNodeWithText("Location").performClick()
        ui.onNodeWithText("Where people are").performScrollTo()
        ui.onNodeWithText("Location received 2 min ago").assertExists()
        // 2026-12-21 bench: the administrator by name, with "Administrator" under it.
        ui.onNodeWithText("Admin").assertExists()
        ui.onNodeWithText("Administrator").assertExists()
        ui.onNodeWithText("Member 3").assertDoesNotExist()
        ui.onNodeWithText("Allow phone location").performScrollTo()
        ui.runOnIdle { gps.value = V1PhoneGpsReading(V1PhoneGpsState.READY, V1PhonePosition(45.1, 19.0)) }
        ui.onNodeWithText("1.1 km north · 2 min ago").assertExists()
        ui.onNodeWithText("Allow phone location").assertDoesNotExist()
        ui.onNodeWithText("latitude", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Maps", substring = true).assertDoesNotExist()
    }

    @Test fun joinProgressShowsPlainInstructionsAndRefreshesWhenJoined() {
        val state = mutableStateOf(V1BoardGroupState(supported = true, available = true, canCreate = true))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        ui.onNodeWithText("Joining a group").assertDoesNotExist()
        ui.runOnIdle {
            assertTrue(actions.none { it == V1BoardGroupAction.JoinProgress })
            state.value = state.value.copy(
                joinProgress = V1BoardGroupJoinProgress(CompanionGroupJoinStep.REVIEW_CODE, admin = false, groupId = 7uL),
            )
        }
        ui.onNodeWithText("Joining a group").assertExists()
        ui.onNodeWithText(joinProgressText(V1BoardGroupJoinProgress(CompanionGroupJoinStep.REVIEW_CODE, false, 7uL)))
            .assertExists()
        ui.runOnIdle {
            assertTrue(actions.contains(V1BoardGroupAction.JoinProgress))
            actions.clear()
            state.value = state.value.copy(
                joinProgress = V1BoardGroupJoinProgress(CompanionGroupJoinStep.JOINED, admin = true, groupId = 7uL),
            )
        }
        ui.onNodeWithText("Adding a member").assertExists()
        ui.onNodeWithText("The new member was added to the group. Check who joined in the member list.").assertExists()
        ui.runOnIdle { assertTrue(actions.contains(V1BoardGroupAction.Reread)) }
    }
    /**
     * 2026-12-21 bench: Invite emptied the groups while the device answered, which closed the group's page; the person
     * was left on the list with no QR. The page now stays, and the invitation shows first, in view, with its countdown.
     */
    @Test fun inviteStaysOnTheGroupPageWithTheQrFirst() {
        names.save(GROUP, "Crew", administrator = true)
        val group = sampleRoster()
        val state = mutableStateOf(readState(group))
        val actions = mutableListOf<V1BoardGroupAction>()
        show(state, actions)
        openGroup("Crew")
        ui.onNodeWithText("Invite someone").performScrollTo().performClick()
        ui.runOnIdle { assertTrue(actions.any { it is V1BoardGroupAction.Invite }) }
        // While the device answers, the groups are empty: the page keeps its group, with every action off.
        ui.runOnIdle { state.value = V1BoardGroupState(supported = true, available = true, busy = true) }
        ui.onNodeWithContentDescription("Back to groups").assertExists()
        ui.onNodeWithText("Crew").assertExists()
        ui.onNodeWithText("Waiting for your device.").assertExists()
        ui.onNodeWithText("Invite someone").performScrollTo().assertIsNotEnabled()
        ui.runOnIdle {
            state.value = readState(group).copy(
                notice = "Invitation ready. It works once, for 3 minutes.",
                invite = V1BoardGroupInvite(GROUP, "Crew", "MESHTRAIL-INVITE-1:AAAA", System.currentTimeMillis()),
            )
        }
        ui.onNodeWithContentDescription("Back to groups").assertExists()
        // The invitation is at the top, on screen without scrolling, above the group's rule and members.
        ui.onNodeWithText("Invitation to Crew").assertIsDisplayed()
        ui.onNodeWithText("left", substring = true).assertIsDisplayed()
        val card = ui.onNodeWithText("Invitation to Crew").getUnclippedBoundsInRoot().top
        val rule = ui.onNodeWithText("Group rule: location sharing preferred").getUnclippedBoundsInRoot().top
        assertTrue(card < rule)
        // Back on the list, the same invitation shows there too.
        ui.onNodeWithContentDescription("Back to groups").performClick()
        ui.onNodeWithText("Invitation to Crew").assertIsDisplayed()
    }

    @Test fun inviteFromGroupSettingsStaysThereWithTheQrFirst() {
        names.save(GROUP, "Crew", administrator = true)
        val group = sampleRoster()
        val state = mutableStateOf(readState(group))
        show(state, mutableListOf())
        openGroup("Crew")
        ui.onNodeWithText("Group settings").performClick()
        ui.onNodeWithText("Invite someone").performScrollTo().performClick()
        ui.runOnIdle { state.value = V1BoardGroupState(supported = true, available = true, busy = true) }
        ui.onNodeWithContentDescription("Back to Crew").assertExists()
        ui.runOnIdle {
            state.value = readState(group).copy(
                invite = V1BoardGroupInvite(GROUP, "Crew", "MESHTRAIL-INVITE-1:AAAA", System.currentTimeMillis()),
            )
        }
        ui.onNodeWithContentDescription("Back to Crew").assertExists()
        ui.onNodeWithText("Invitation to Crew").assertIsDisplayed()
        val card = ui.onNodeWithText("Invitation to Crew").getUnclippedBoundsInRoot().top
        val members = ui.onNodeWithText("Invite someone").getUnclippedBoundsInRoot().top
        assertTrue(card < members)
    }

    /** Visual Batch 2 item 2.6: a group's row on the list opens the group's own page. */
    private fun openGroup(name: String) {
        ui.onNodeWithText(name).performClick()
        ui.onNodeWithContentDescription("Back to groups").assertExists()
    }

    private val reviewState = mutableStateOf(V1BoardGroupState(supported = true, available = true, canCreate = true))

    /** Opens the join review for an invitation to "Crew" under [rule]. */
    private fun review(rule: Int): Pair<ByteArray, MutableList<V1BoardGroupAction>> {
        val invite = sampleInvite(rule)
        val actions = mutableListOf<V1BoardGroupAction>()
        show(reviewState, actions, authority = { linkAuthority })
        // Visual Batch 2 item 2.6: Join group opens its own page.
        ui.onNodeWithText("Join group").performClick()
        ui.onNodeWithText("Join a group").assertExists()
        ui.onNodeWithText("Invite code").performScrollTo().performTextInput(V1InviteCodeText.encode(invite))
        ui.onNodeWithText("Review invitation").performScrollTo().performClick()
        ui.onNodeWithText("Join Crew?").assertExists()
        ui.runOnIdle { assertTrue(actions.none { it is V1BoardGroupAction.Join }) }
        return invite to actions
    }

    private fun assertNotNullGroup(bytes: ByteArray): ULong = CompanionGroupConfigurationCodec.decodeInvite(bytes)!!.groupId

    private fun assertNotNullPosition(latE7: Int, lonE7: Int, age: Long) = GroupLocationPosition.available(
        GroupPositionState.CURRENT, GroupLocationCoordinate.create(latE7, lonE7)!!, age, null,
    )!!

    private fun sampleInvite(rule: Int): ByteArray = (
        "4f54475101010200" + "23".repeat(32) + "f102030405060708" + "00000001" + "86".repeat(32) +
            "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf" + "%02x01".format(rule) + "04" + "43726577" + "5c".repeat(64)
        ).chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    private fun sampleRoster(distrusted: Boolean = false) =
        V1BoardGroupSummary(
            slot = 0,
            groupId = GROUP,
            version = 4u,
            locationRule = 1,
            members = listOf(
                V1BoardGroupMember("Admin", administrator = true),
                V1BoardGroupMember("Member 2", administrator = false),
            ),
            distrusted = distrusted,
        )

    private fun readState(roster: V1BoardGroupSummary, busy: Boolean = false) =
        V1BoardGroupState(supported = true, available = true, busy = busy, groups = listOf(roster))

    private companion object {
        const val CLEAR_CHAT = "Also delete this group's chat from this phone"
        const val GROUP = 0x107uL
    }
}
