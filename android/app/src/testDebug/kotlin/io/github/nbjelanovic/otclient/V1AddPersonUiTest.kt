package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionRequestAnswer
import io.github.nbjelanovic.otprotocol.MeshTrailNearbyPerson
import io.github.nbjelanovic.otprotocol.MeshTrailPersonMark
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-271 checkpoint 2, slice 4: Add a person (DESIGN.md 4.1; D-274 wording). */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h640dp-port")
class V1AddPersonUiTest {
    @get:Rule val ui = createComposeRule()

    private fun heard(index: Int, name: String) = CompanionDirectResult.Heard(index, 0, byteArrayOf(1, 2, 3, 4),
        ByteArray(8) { (index + it).toByte() }, ByteArray(10) { (index * 3 + it + 1).toByte() }, name)

    private val ana = MeshTrailNearbyPerson(heard(0, "Ana"), MeshTrailPersonMark.Known("Ana"), false)
    private val marko = MeshTrailNearbyPerson(heard(1, "Marko"), MeshTrailPersonMark.Known("Marko"), false)
    private val fake = MeshTrailNearbyPerson(heard(2, "Ana."), MeshTrailPersonMark.Lookalike("Ana"), false)
    private val jo1 = MeshTrailNearbyPerson(heard(3, "Jo"), MeshTrailPersonMark.Unknown, true)

    @Test fun theListShowsMarksAndAsksExactlyThePersonTapped() {
        val actions = mutableListOf<V1DirectAction>()
        var state by mutableStateOf(V1DirectChatState(available = true,
            people = V1PeopleNearbyState(open = true, searching = true, people = listOf(ana, marko, fake, jo1))))
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, directChat = state,
            onDirectAction = { actions += it; true }, connected = true, publicName = "Alex", discoverable = true) } }
        ui.onNodeWithText(V1PeopleNearbyText.TITLE).performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.WatchPeople(true), actions.single()) }
        ui.onNodeWithText(V1PeopleNearbyText.INTRO).assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.LOOKING).assertExists()
        // D-289: Known only, never Verified.
        ui.onAllNodesWithText(V1PeopleNearbyText.KNOWN).assertCountEquals(2)
        ui.onNodeWithText("Verified", substring = true).assertDoesNotExist()
        ui.onNodeWithText(V1PeopleNearbyText.lookalike("Ana")).assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.TWO_DEVICES).performScrollTo().assertExists()
        ui.onNodeWithText(checkNotNull(V1PeopleNearbyText.footer("Alex", true))).performScrollTo().assertExists()
        // Tap Marko: the sheet asks exactly the tapped entry.
        ui.onNodeWithText("Marko").performScrollTo().performClick()
        ui.onNodeWithText(V1PeopleNearbyText.askTitle("Marko")).assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.SHARE).assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.ASK).performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.AskPerson(marko.heard), actions.last()) }
        state = state.copy(people = state.people.copy(ask = V1PersonAsk.Waiting("Marko")))
        ui.onNodeWithText(V1PeopleNearbyText.waiting("Marko")).assertExists()
        state = state.copy(people = state.people.copy(ask = V1PersonAsk.NoAnswer("Marko")))
        ui.onNodeWithText(V1PeopleNearbyText.noAnswer("Marko")).assertExists()
        ui.onNodeWithText("OK").performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.DismissAsk, actions.last()) }
        state = state.copy(people = state.people.copy(ask = null))
        // A lookalike shows the warning and asks only with "Ask anyway".
        ui.onNodeWithText("Ana.").performScrollTo().performClick()
        ui.onNodeWithText(V1PeopleNearbyText.lookalikeDetail("Ana")).assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.ASK_ANYWAY).performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.AskPerson(fake.heard), actions.last()) }
        // Leaving the screen stops the search.
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.WatchPeople(false), actions.last()) }
    }

    @Test fun anEmptyListOffersSearchAgainAndTheCodeRoute() {
        val actions = mutableListOf<V1DirectAction>()
        ui.setContent { MaterialTheme { V1MessagesScreen("Device connected", {}, directChat = V1DirectChatState(available = true,
            people = V1PeopleNearbyState(open = true, searching = false)),
            onDirectAction = { actions += it; true }, connected = true, publicName = "Alex", discoverable = false) } }
        ui.onNodeWithText(V1PeopleNearbyText.TITLE).performClick()
        ui.onNodeWithText(V1PeopleNearbyText.NOBODY).assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.LOOKING).assertDoesNotExist()
        ui.onNodeWithText(checkNotNull(V1PeopleNearbyText.footer("Alex", false))).performScrollTo().assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.SEARCH_AGAIN).performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.SearchPeople, actions.last()) }
        ui.onNodeWithText(V1PeopleNearbyText.BY_CODE).performScrollTo().performClick()
        ui.onNodeWithText("Show my code").assertExists()
        ui.runOnIdle { assertTrue(actions.contains(V1DirectAction.WatchPeople(false))) }
    }

    @Test fun anAcceptedChatOpensAndAPersonWithAChatIsNotAskedAgain() {
        // I-605 (2026-12-29 clean start).
        val chat = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 1uL,
            CompanionDirectBinding(ByteArray(32) { 1 }, ByteArray(32) { 2 }), "Ana"), emptyList())
        val opened = mutableListOf<V1DirectChatEntry>()
        var state by mutableStateOf(V1DirectChatState(available = true,
            people = V1PeopleNearbyState(open = true, people = listOf(ana, marko), startedChat = chat.binding)))
        ui.setContent { MaterialTheme { V1AddPersonScreen(state, connected = true, publicName = "Alex", discoverable = true,
            onAction = { true }, onBack = {}, onStartByCode = {}, openChatWith = { if (it == ana) chat else null },
            onOpenChat = { opened += it }) } }
        ui.runOnIdle { assertTrue("not before the device lists it", opened.isEmpty()) }
        ui.runOnIdle { state = state.copy(chats = listOf(chat)) }
        ui.runOnIdle { assertEquals(listOf(chat), opened) }
        ui.onNodeWithText("Ana").performClick()
        ui.runOnIdle { assertEquals(listOf(chat, chat), opened) }
        ui.onNodeWithText(V1PeopleNearbyText.askTitle("Ana")).assertDoesNotExist()
        ui.onNodeWithText("Marko").performClick()
        ui.onNodeWithText(V1PeopleNearbyText.askTitle("Marko")).assertExists()
    }

    @Test fun aRequestShowsHereTooAndCanBeAccepted() {
        // I-549: both people had this page open; the request showed on Messages only.
        val actions = mutableListOf<V1DirectAction>()
        val card = V1ChatRequestCard(7u, "camp a")
        ui.setContent { MaterialTheme { V1AddPersonScreen(V1DirectChatState(available = true, requests = listOf(card),
            people = V1PeopleNearbyState(open = true)), connected = true, publicName = "camp b", discoverable = true,
            onAction = { actions += it; true }, onBack = {}, onStartByCode = {}) } }
        ui.onNodeWithText(card.title).assertExists()
        ui.onNodeWithText(V1ChatRequestText.ACCEPT).performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.AnswerRequest(card, CompanionRequestAnswer.ACCEPT), actions.last()) }
    }

    @Test fun withoutADeviceNothingIsSearched() {
        val actions = mutableListOf<V1DirectAction>()
        ui.setContent { MaterialTheme { V1AddPersonScreen(V1DirectChatState(available = true), connected = false,
            publicName = null, discoverable = null, onAction = { actions += it; true }, onBack = {}, onStartByCode = {}) } }
        ui.onNodeWithText("Connect your device first. Chats go through your device.").assertExists()
        // I-349: nothing is said about being found while the device's profile is not known.
        ui.onNodeWithText("People nearby can", substring = true).assertDoesNotExist()
        ui.runOnIdle { assertTrue(actions.isEmpty()) }
    }

    @Test fun theFooterSaysNoNameOnlyOnceTheDeviceSaidSo() {
        // I-349 (2026-12-13 bench): after a reconnect the profile had not been read yet, and the footer said
        // "can't find you until you set the name" although the device had a name and Discoverable on.
        assertEquals(null, V1PeopleNearbyText.footer(null, null))
        assertEquals(null, V1PeopleNearbyText.footer("camp a", null))
        assertEquals("People nearby can't find you until you save your name in Settings.",
            V1PeopleNearbyText.footer(null, true))
        assertEquals("People nearby can find you as camp a. You can turn this off in Settings.",
            V1PeopleNearbyText.footer("camp a", true))

        var reads = 0
        var discoverable by mutableStateOf<Boolean?>(null)
        var name by mutableStateOf<String?>(null)
        ui.setContent { MaterialTheme { V1AddPersonScreen(V1DirectChatState(available = true), connected = true,
            publicName = name, discoverable = discoverable, onAction = { true }, onBack = {}, onStartByCode = {},
            onReadProfile = { reads++; true }) } }
        ui.runOnIdle { assertEquals(1, reads) }
        ui.onNodeWithText("People nearby can", substring = true).assertDoesNotExist()
        // The device is busy: asked again a little later.
        ui.mainClock.advanceTimeBy(V1_PROFILE_READ_WAIT_MILLIS + 100)
        ui.runOnIdle { assertEquals(2, reads) }
        // The device answers: the footer says what it said, and it is not asked again.
        ui.runOnIdle { name = "camp a"; discoverable = true }
        ui.onNodeWithText(checkNotNull(V1PeopleNearbyText.footer("camp a", true))).performScrollTo().assertExists()
        ui.mainClock.advanceTimeBy(5 * V1_PROFILE_READ_WAIT_MILLIS)
        ui.runOnIdle { assertEquals(2, reads) }
    }
}
