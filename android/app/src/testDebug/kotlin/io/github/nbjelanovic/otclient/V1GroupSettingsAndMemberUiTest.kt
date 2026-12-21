package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionGroupPairState
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** Visual Batch 2 items 2.8 and 2.9 (D-349): the administrator's Group settings and each member's page. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class V1GroupSettingsAndMemberUiTest {
    @get:Rule val ui = createComposeRule()

    private val names = object : V1GroupNameStore {
        var administrator = true
        override fun name(groupId: ULong) = if (groupId == GROUP) "Camp" else null
        override fun administrator(groupId: ULong) = if (groupId == GROUP) administrator else null
        override fun save(groupId: ULong, name: String, administrator: Boolean) = true
    }

    private fun key(seed: Int) = ByteArray(32) { (seed + it).toByte() }
    private fun tag(key: ByteArray) = key.copyOfRange(0, 8).joinToString("") { "%02x".format(it) }
    private val anaKey = key(0x21)
    private val benKey = key(0x45)
    private val markoKey = key(0x63)

    private val camp = V1BoardGroupSummary(slot = 0, groupId = GROUP, version = 4u, locationRule = 1, members = listOf(
        V1BoardGroupMember("Nikola", administrator = true, senderTag = "a1b2c3d4e5f60718"),
        V1BoardGroupMember("Ana", administrator = false, senderTag = tag(anaKey), pairState = CompanionGroupPairState.CONNECTED),
        V1BoardGroupMember("Ben", administrator = false, senderTag = tag(benKey), pairState = CompanionGroupPairState.CONNECTED),
        V1BoardGroupMember("Marko", administrator = false, senderTag = tag(markoKey)),
    ), distrusted = false)

    private val anaChat = V1DirectChatEntry(
        V1DirectConversation(0, CompanionDirectState.READY, 3uL, CompanionDirectBinding(anaKey, ByteArray(32) { 7 }),
            deviceName = "Ana"),
        emptyList(),
    )
    private val contacts = MemoryV1ContactBook(listOf(
        MeshTrailContact(benKey, "Ben", 1L, MeshTrailContactSource.CODE),
    ))

    private val actions = mutableListOf<V1BoardGroupAction>()
    private val opened = mutableListOf<String>()
    private val state = mutableStateOf(V1BoardGroupState(supported = true, available = true, groups = listOf(camp),
        locations = listOf(V1GroupMemberLocation(GROUP, tag(anaKey), stale = false, latitudeE4 = 431_600,
            longitudeE4 = 190_800, ageSeconds = 120))))

    private fun show() {
        ui.setContent {
            CompositionLocalProvider(
                LocalV1GroupNames provides names,
                LocalV1ContactBook provides contacts,
                LocalV1PhoneGps provides { V1PhoneGpsReading(V1PhoneGpsState.OFF) },
            ) {
                MaterialTheme {
                    V1BoardGroupPanel(state.value, connected = true, onAction = { actions += it; true },
                        directChats = listOf(anaChat),
                        onOpenDirectChat = { opened += it.key },
                        onOpenContact = { opened += "contact:$it" })
                }
            }
        }
        ui.onNodeWithText("Camp").performClick()
    }

    @Test fun administratorsGroupSettingsShowNameAndRuleAsTextWithInviteAndEnd() {
        show()
        ui.onNodeWithText("Group settings").performClick()
        ui.onNodeWithContentDescription("Back to Camp").assertExists()
        ui.onNodeWithText("Only you see this, as Camp's administrator.").assertExists()
        ui.onNodeWithText("Group name").assertExists()
        ui.onNodeWithText("Location rule").assertExists()
        ui.onNodeWithText("Preferred: people choose when they join, and can change it later.").assertExists()
        ui.onNodeWithText("Members (4 of 6)").assertExists()
        // D-349 Q1: renaming, changing the rule, making administrator and removing members are after V1.
        listOf("Rename", "Change", "Make administrator", "Remove from Camp").forEach {
            ui.onNodeWithText(it, substring = true).assertDoesNotExist()
        }
        ui.onNodeWithText("Invite someone").performClick()
        ui.runOnIdle { assertEquals(V1BoardGroupAction.Invite(camp, "Camp"), actions.last()) }
        ui.onNodeWithText(GROUP_END).performScrollTo().performClick()
        ui.onNode(hasText(GROUP_END) and hasAnyAncestor(isDialog())).performClick()
        ui.runOnIdle { assertEquals(V1BoardGroupAction.EndGroup(camp), actions.last()) }
        // Back returns to the group's page.
        ui.onNodeWithContentDescription("Back to Camp").performClick()
        ui.onNodeWithText("Open group chat", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Members").assertExists()
    }

    @Test fun aMembersPhoneHasNoGroupSettings() {
        names.administrator = false
        show()
        ui.onNodeWithText("Group settings").assertDoesNotExist()
        ui.onNodeWithText("Leave group").assertExists()
    }

    @Test fun memberPagesOfferTheirChatOrTheirContactOrNothing() {
        show()
        // Ana has a chat with this phone: Message Ana opens it.
        ui.onNodeWithText("Ana · Connected").performClick()
        ui.onNodeWithContentDescription("Back to Camp").assertExists()
        ui.onNodeWithText("Status").assertExists()
        ui.onNodeWithText("Connected").assertExists()
        ui.onNodeWithText("Member").assertExists()
        ui.onNodeWithText("Location received 2 min ago").assertExists()
        ui.onNodeWithText("Make administrator").assertDoesNotExist()
        ui.onNodeWithText("Message Ana").performClick()
        ui.runOnIdle { assertEquals(listOf(V1ConversationKey.Direct(V1DirectChatRules.tag(anaKey)).key), opened) }
        // Ben is a contact without a chat: View contact.
        ui.onNodeWithContentDescription("Back to Camp").performClick()
        ui.onNodeWithText("Ben · Connected").performClick()
        ui.onNodeWithText("Location not shared").assertExists()
        ui.onNodeWithText("Message Ben").assertDoesNotExist()
        ui.onNodeWithText("View contact").performClick()
        ui.runOnIdle { assertEquals("contact:" + V1DirectChatRules.tag(benKey), opened.last()) }
        // Marko is neither: no button (D-349 Q4).
        ui.onNodeWithContentDescription("Back to Camp").performClick()
        ui.onNodeWithText("Marko").performClick()
        ui.onNodeWithText("Status").assertDoesNotExist()
        ui.onNodeWithText("Message Marko").assertDoesNotExist()
        ui.onNodeWithText("View contact").assertDoesNotExist()
        ui.runOnIdle { assertEquals(2, opened.size) }
    }

    @Test fun yourOwnPageShowsYourRoleAndSharingAndGroupSettings() {
        show()
        ui.onNodeWithText("You · Administrator").performClick()
        ui.onNodeWithText("You").assertExists()
        ui.onNodeWithText("Role").assertExists()
        ui.onNodeWithText("Administrator").assertExists()
        ui.onNodeWithText("Your location").assertExists()
        ui.onNodeWithText("Not shared").assertExists()
        ui.onNodeWithText("Change sharing on Camp's Location tab.").assertExists()
        ui.onNodeWithText("Group settings").performClick()
        ui.onNodeWithText("Only you see this, as Camp's administrator.").assertExists()
    }

    @Test fun androidBackStepsUpThroughThePages() {
        show()
        ui.onNodeWithText("Ana · Connected").performClick()
        ui.onNodeWithText("Message Ana").assertExists()
        ui.onNodeWithContentDescription("Back to Camp").performClick()
        ui.onNodeWithContentDescription("Back to groups").performClick()
        ui.onNodeWithText("Camp").assertExists()
        ui.onNodeWithText("Members").assertDoesNotExist()
    }

    @Test fun pageKeysSurviveTheirRoundTrip() {
        val group = V1GroupPage.Group(camp)
        listOf(V1GroupPage.List, V1GroupPage.Join, V1GroupPage.Create, group, V1GroupPage.Settings(group),
            V1GroupPage.Member(group, 3)).forEach { page -> assertEquals(page, V1GroupPage.parse(page.key)) }
        assertEquals(group, V1GroupPage.Member(group, 3).parent)
        assertEquals(V1GroupPage.List, V1GroupPage.parse("member:x:y:z"))
    }

    private companion object {
        const val GROUP = 0x5A17uL
    }
}
