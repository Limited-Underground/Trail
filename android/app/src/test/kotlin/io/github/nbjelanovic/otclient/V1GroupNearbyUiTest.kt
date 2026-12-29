package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.Activity
import android.app.Application
import android.app.KeyguardManager
import android.app.NotificationManager
import androidx.activity.compose.LocalActivityResultRegistryOwner
import androidx.activity.result.ActivityResultRegistry
import androidx.activity.result.ActivityResultRegistryOwner
import androidx.activity.result.contract.ActivityResultContract
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshots.Snapshot
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.core.app.ActivityOptionsCompat
import androidx.test.core.app.ApplicationProvider
import io.github.nbjelanovic.otprotocol.CompanionGroupJoinStep
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyShown
import io.github.nbjelanovic.otprotocol.CompanionGroupNearbyToken
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

private const val CREW = 0x1122334455667788uL
private const val CABIN = 0x2122334455667788uL

/** D-398, D-400, D-488: groups nearby and requests to join on the Group tab. Host Compose only. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w390dp-h2400dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1GroupNearbyUiTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    private val names = object : V1GroupNameStore {
        val saved = mutableMapOf<ULong, String>()
        override fun name(groupId: ULong) = saved[groupId] ?: if (groupId == CREW) "Trail crew" else null
        override fun administrator(groupId: ULong) = if (groupId == CREW) true else null
        override fun save(groupId: ULong, name: String, administrator: Boolean): Boolean { saved[groupId] = name; return true }
    }
    private fun group(id: ULong, slot: Int, rule: Int = 1, count: Int = 2) = V1BoardGroupSummary(slot, id, 1u, rule,
        List(count) { V1BoardGroupMember("Person $it", administrator = it == 0) }, distrusted = false)
    private fun found(seed: Int, name: String, rule: Int = 1) =
        V1GroupNearby(CompanionGroupNearbyToken(ByteArray(10) { (seed + it).toByte() }), name, rule)

    private val none = V1BoardGroupState(supported = true, available = true, canCreate = true)
    private val crew = none.copy(groups = listOf(group(CREW, 0)))
    private var state by mutableStateOf(none)
    private var nearby by mutableStateOf(V1GroupNearbyState(available = true))
    private val sent = mutableListOf<V1GroupNearbyAction>()
    private val opened = mutableListOf<ULong>()
    private var accepts = true
    private var gps = V1PhoneGpsReading(V1PhoneGpsState.READY)
    private var prompts = 0

    private fun show() {
        compose.mainClock.autoAdvance = false
        val registry = object : ActivityResultRegistry() {
            override fun <I, O> onLaunch(requestCode: Int, contract: ActivityResultContract<I, O>, input: I, options: ActivityOptionsCompat?) {
                prompts++
                dispatchResult(requestCode, Activity.RESULT_OK, null)
            }
        }
        val owner = object : ActivityResultRegistryOwner { override val activityResultRegistry = registry }
        compose.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names, LocalActivityResultRegistryOwner provides owner,
                LocalV1PhoneGps provides { gps }) {
                MaterialTheme {
                    V1BoardGroupPanel(state, connected = true, onAction = { true }, onOpenChat = { opened += it.groupId },
                        nearby = nearby, onNearby = { action -> if (accepts) sent += action; accepts }, ownName = "Megan")
                }
            }
        }
        settle()
    }
    private fun settle(ms: Long = 200) { Snapshot.sendApplyNotifications(); compose.mainClock.advanceTimeBy(ms) }
    private fun tap(text: String) { compose.onNodeWithText(text).performClick(); settle() }
    private fun shows(text: String) = compose.onNodeWithText(text).assertExists()
    private fun hides(text: String) = compose.onNodeWithText(text).assertDoesNotExist()
    private fun taps() = sent.filter { it != V1GroupNearbyAction.Look && it != V1GroupNearbyAction.Poll }

    @Test fun withoutTheFeatureTheTabIsAsBefore() {
        nearby = V1GroupNearbyState()
        state = crew
        show()
        hides("Groups nearby")
        tap("Join group")
        shows("Review invitation")
        hides("Use an invitation")
        compose.onNodeWithContentDescription("Back to groups").performClick(); settle()
        tap("Trail crew")
        tap("Group settings")
        hides("Let people nearby find this group")
        hides("Show QR invitation")
        shows("Invite someone")
        assertTrue(sent.isEmpty())
    }

    @Test fun inNoGroupTheGroupsNearbyComeFirstAndTheInvitationIsTheOtherWay() {
        nearby = nearby.copy(searching = true)
        show()
        shows("Groups nearby"); shows("Looking for groups nearby"); hides("Join group"); shows("Create group")
        assertEquals(V1GroupNearbyAction.Look, sent.first())
        nearby = nearby.copy(searching = false, searched = true)
        settle()
        compose.onNodeWithText("No groups found nearby.", substring = true).assertExists()
        nearby = nearby.copy(groups = listOf(found(1, "Cedar Ridge cabin"), found(40, "Sunday trail crew", 2)))
        settle()
        shows("Location sharing preferred"); shows("Location sharing required")
        tap("Search again")
        assertEquals(listOf(V1GroupNearbyAction.Search), taps())
        tap("Use an invitation")
        shows("Review invitation")
        compose.onNodeWithContentDescription("Back to groups").performClick(); settle()
        shows("Cedar Ridge cabin")
    }

    @Test fun askingShowsTheCodeAndAfterTheApprovalTheChatOpensByItself() {
        nearby = nearby.copy(searched = true, groups = listOf(found(1, "Cedar Ridge cabin")))
        show()
        tap("Cedar Ridge cabin")
        shows("Ask to join Cedar Ridge cabin?"); shows("The administrator sees your name: Megan.")
        // Sharing is the person's own choice: never ticked for them.
        compose.onNodeWithText("Share my location when I join").assertIsOff()
        tap("Request to join")
        assertEquals(V1GroupNearbyAction.Ask(nearby.groups[0], share = false), taps().single())
        nearby = nearby.copy(ask = V1GroupAsk(V1GroupAskStep.CODE, "Cedar Ridge cabin", 1, code = "K742",
            endsAtMs = System.currentTimeMillis() + 278_000))
        settle()
        shows("K7-42")
        compose.onNodeWithContentDescription("K 7 4 2").assertExists()
        shows("Request sent to Cedar Ridge cabin"); shows("If the administrator asks, this is your code.")
        nearby = nearby.copy(ask = nearby.ask!!.copy(step = V1GroupAskStep.JOINING, groupId = CABIN))
        settle()
        assertEquals(V1GroupNearbyAction.Close, taps().last())
        assertEquals("Cedar Ridge cabin", names.saved[CABIN])
        shows("You're approved")
        nearby = nearby.copy(ask = null)
        state = state.copy(joinProgress = V1BoardGroupJoinProgress(CompanionGroupJoinStep.SAVING, false, CABIN))
        settle()
        shows("You're approved"); hides("Groups nearby")
        state = state.copy(groups = listOf(group(CABIN, 0)),
            joinProgress = V1BoardGroupJoinProgress(CompanionGroupJoinStep.JOINED, false, CABIN))
        settle(3_000)
        assertEquals(listOf(CABIN), opened)
    }

    @Test fun aRequiredGroupNeedsTheAgreementAndAPosition() {
        gps = V1PhoneGpsReading(V1PhoneGpsState.WAITING)
        nearby = nearby.copy(searched = true, groups = listOf(found(1, "Sunday trail crew", 2)))
        show()
        tap("Sunday trail crew")
        compose.onNodeWithText("Request to join").assertIsNotEnabled()
        tap("Share my location when I join")
        compose.onNodeWithText("Request to join").assertIsNotEnabled()
        gps = V1PhoneGpsReading(V1PhoneGpsState.READY)
        nearby = nearby.copy(searched = false); settle()
        tap("Share my location when I join"); tap("Share my location when I join")
        compose.onNodeWithText("Request to join").assertIsEnabled()
        tap("Request to join")
        assertEquals(V1GroupNearbyAction.Ask(nearby.groups[0], share = true), taps().single())
    }

    @Test fun anEndedRequestSaysWhomToAskAndGoesAway() {
        nearby = nearby.copy(ask = V1GroupAsk(V1GroupAskStep.NO_ANSWER, "Cedar Ridge cabin", 1))
        show()
        shows("Request ended. Ask the group's administrator.")
        tap("OK")
        assertEquals(listOf(V1GroupNearbyAction.Close), taps())
    }

    @Test fun theSwitchComesBeforeTheQrInvitation() {
        state = crew
        nearby = nearby.copy(discoverable = mapOf(CREW to V1GroupDiscoverable(false, CompanionGroupNearbyShown.NO)))
        show()
        tap("Trail crew")
        tap("Invite someone")
        val switch = compose.onNodeWithText("Let people nearby find this group").assertIsOff()
        val qr = compose.onNodeWithText("Show QR invitation")
        assertTrue(switch.getUnclippedBoundsInRoot().top < qr.getUnclippedBoundsInRoot().top)
        tap("Let people nearby find this group")
        assertEquals(listOf(V1GroupNearbyAction.Discoverable(CREW, true)), taps())
        nearby = nearby.copy(discoverable = mapOf(CREW to V1GroupDiscoverable(true, CompanionGroupNearbyShown.GROUP_FULL)))
        settle()
        switch.assertIsOn()
        shows("This group is full, so people nearby can't see it now.")
    }

    /** Create group with the name typed, the switch as [findable] and the device's confirmation. */
    private fun create(findable: Boolean) {
        show()
        tap("Create group")
        compose.onNode(hasSetTextAction()).performTextReplacement("Hill crew"); settle()
        compose.onNodeWithText("Let people nearby find this group").assertIsOn()
        if (!findable) tap("Let people nearby find this group")
        compose.onNodeWithText("Create group").performClick(); settle()
        assertTrue("nothing before the device has the group", taps().isEmpty())
        state = none.copy(groups = listOf(group(CABIN, 0, count = 1)), createdGroup = CABIN)
        settle()
    }

    @Test fun aNewGroupCanBeFoundFromTheStart() {
        accepts = false
        create(findable = true)
        // Not taken at first: asked again, and no more once the device has it on.
        accepts = true
        settle(5_000)
        val on = V1GroupNearbyAction.Discoverable(CABIN, true)
        assertEquals(listOf<V1GroupNearbyAction>(on), taps())
        nearby = nearby.copy(discoverable = mapOf(CABIN to V1GroupDiscoverable(true, CompanionGroupNearbyShown.YES)))
        settle(30_000)
        assertEquals(listOf<V1GroupNearbyAction>(on), taps())
    }

    @Test fun aNewGroupStaysHiddenWhenItsCreatorTurnsTheSwitchOff() {
        create(findable = false)
        settle(30_000)
        assertTrue(taps().isEmpty())
    }

    @Test fun aGroupThatAlreadyExistsIsNeverTurnedOnByItself() {
        state = crew
        nearby = nearby.copy(discoverable = mapOf(CREW to V1GroupDiscoverable(false, CompanionGroupNearbyShown.NO)))
        show()
        settle(30_000)
        assertTrue(taps().isEmpty())
    }

    @Test fun createGroupHasNoSwitchWithoutTheFeature() {
        nearby = V1GroupNearbyState()
        show()
        tap("Create group")
        hides("Let people nearby find this group")
    }

    private val card = V1GroupJoinCard(7uL, CREW, "Megan", "K742", System.currentTimeMillis() + 252_000)

    @Test fun approveGoesAtTheTapAlsoWithAPhoneLock() {
        shadowOf(ApplicationProvider.getApplicationContext<Application>().getSystemService(KeyguardManager::class.java))
            .setIsDeviceSecure(true)
        state = crew
        nearby = nearby.copy(requests = listOf(card))
        show()
        shows("Megan wants to join Trail crew"); shows("K7-42")
        // D-489: checking the code is the administrator's choice.
        shows("Not sure it's Megan? Ask for the code on their phone. It should match this one.")
        compose.onNodeWithText("lock", substring = true, ignoreCase = true).assertDoesNotExist()
        compose.onNodeWithText("Approve").assertIsEnabled()
        tap("Approve")
        assertEquals(listOf(V1GroupNearbyAction.Approve(7uL, null)), taps())
        assertEquals("nothing else opens", 0, prompts)
    }

    @Test fun aDoubleTapSendsOneApproval() {
        state = crew
        nearby = nearby.copy(requests = listOf(card))
        show()
        val button = compose.onNodeWithText("Approve")
        button.performClick(); button.performClick()
        settle(100)
        button.assertIsNotEnabled()
        button.performClick()
        settle(5_000)
        assertEquals(listOf(V1GroupNearbyAction.Approve(7uL, null)), taps())
    }

    @Test fun approveWaitsForTheDeviceAndThenGoesOnce() {
        state = crew
        nearby = nearby.copy(requests = listOf(card))
        accepts = false
        show()
        tap("Approve")
        settle(1_200)
        assertTrue(taps().isEmpty())
        compose.onNodeWithText("Approve").assertIsNotEnabled()
        compose.onNodeWithText("Deny").assertIsNotEnabled()
        accepts = true
        settle(5_000)
        assertEquals(listOf(V1GroupNearbyAction.Approve(7uL, null)), taps())
        // Still there, for example because another join runs: it can be answered again.
        compose.onNodeWithText("Approve").assertIsEnabled()
    }

    @Test fun approveCarriesTheChosenName() {
        state = crew
        nearby = nearby.copy(requests = listOf(card.copy(removedBefore = true)))
        show()
        shows("You removed this device before.")
        compose.onNode(hasSetTextAction()).performTextReplacement("Megan K"); settle()
        tap("Approve")
        assertEquals(listOf(V1GroupNearbyAction.Approve(7uL, "Megan K")), taps())
        settle(1_000)
        tap("Deny")
        assertEquals(V1GroupNearbyAction.Deny(7uL), taps().last())
    }

    @Test fun aKnownMemberKeepsTheirNameAndAnUnusableOneCantBeApproved() {
        state = crew
        nearby = nearby.copy(requests = listOf(card.copy(alreadyMember = true)),
            requestNotice = 7uL to V1GroupNearbyNotice.JOIN_RUNNING)
        show()
        shows("Already in this group. Approving lets their device join again.")
        shows("Another join is still finishing. Try again in up to 3 minutes.")
        compose.onNode(hasSetTextAction()).assertDoesNotExist()
        nearby = nearby.copy(requests = listOf(card), requestNotice = null); settle()
        compose.onNode(hasSetTextAction()).performTextReplacement("x".repeat(33)); settle()
        compose.onNodeWithText("Approve").assertIsNotEnabled()
    }

    @Test fun theNotificationNamesNobodyOnTheLockScreen() {
        val app = ApplicationProvider.getApplicationContext<Application>()
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS)
        val manager = app.getSystemService(NotificationManager::class.java)
        fun text(key: String) = manager.activeNotifications.single {
            it.tag == AndroidV1MessageNotifications.GROUP_REQUEST_NOTIFICATION_TAG }.notification.extras.getString(key)
        val notifications = AndroidV1MessageNotifications(app, phoneLocked = { true })
        notifications.showGroupRequest(card, crew, names)
        assertEquals("Someone wants to join a group", text("android.title"))
        assertEquals("Unlock to answer.", text("android.text"))
        notifications.refresh(locked = false)
        assertEquals("Megan wants to join Trail crew", text("android.title"))
        assertEquals("Tap to answer. You have 5 minutes.", text("android.text"))
        notifications.clearGroupRequest(card.request)
        assertTrue(manager.activeNotifications.none { it.tag == AndroidV1MessageNotifications.GROUP_REQUEST_NOTIFICATION_TAG })
        assertEquals(V1ConversationKey.GroupRequests, V1ConversationKey.parse(V1ConversationKey.GroupRequests.key))
    }
}
