package io.github.nbjelanovic.otclient

import android.app.Application
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.test.core.app.ApplicationProvider
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-640: the practice, its offer, the hints and the Ready check. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w411dp-h891dp-port-xhdpi")
class V1PracticeTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val preferences = AppDisplayPreferences(app)
    private val sent = mutableListOf<String>()
    private val at = 1_790_000_000_000L
    private val binding = CompanionDirectBinding(ByteArray(32) { 7 }, ByteArray(32) { 9 })

    @Before fun fresh() {
        app.getSharedPreferences("v1-app-settings", 0).edit().clear().commit()
        app.getSharedPreferences(V1CallMarks.FILE, 0).edit().clear().putLong("since", 1L).commit()
        V1Tips.open(app)
        V1CallMarks.open(app)
        V1GroupChatReadMarks.seen.value = emptyMap()
        V1DirectChatReadMarks.seen.value = emptyMap()
        V1ConversationOnScreen.openKey = null
    }

    private fun home(calls: List<V1DirectMessage> = emptyList(), kind: V1LaunchKind = V1LaunchKind.Again) {
        val chat = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding), calls, peerName = "Megan")
        val state = p1BluetoothState(BleRuntimeState.Ready(p1Session())).copy(
            directChat = V1DirectChatState(available = true, chats = listOf(chat)))
        ui.setContent {
            MaterialTheme {
                CompositionLocalProvider(LocalV1Launch provides V1Launch(kind, { true }, alreadyShown = true)) {
                    V1HomeScreen(state, liveRuntime = { null }, onDirectAction = { sent += it.toString(); true },
                        onSubmitText = { _, text -> sent += text; true }, onSubmitGroupText = { _, text -> sent += text; true }) { _, _ -> }
                }
            }
        }
        ui.mainClock.advanceTimeBy(2_000)
        ui.waitForIdle()
    }

    @Test fun thePracticeRunsToItsEndAndNothingLeavesThePhone() {
        preferences.setPracticeOffer("open")
        home()
        val before = sent.toList()
        val marks = app.getSharedPreferences(V1CallMarks.FILE, 0).all.toMap()
        ui.onNodeWithText("Start practice").performClick()
        ui.onNodeWithText("PRACTICE · 1 of 3").assertIsDisplayed()
        ui.onNodeWithText("Need assistance").assertIsNotEnabled()
        ui.onNodeWithText("Send").performClick()
        ui.onNodeWithText("PRACTICE · 2 of 3").assertIsDisplayed()
        ui.onNodeWithText("Hi! I read you.").assertExists()
        ui.onNodeWithText("I'm OK now").performClick()
        ui.onNodeWithText("PRACTICE · 3 of 3").assertIsDisplayed()
        ui.onNodeWithText("Robin needs assistance").performClick()
        ui.onNodeWithText("Help is on the way").performClick()
        ui.onNodeWithText("PRACTICE · Done").assertIsDisplayed()
        assertEquals(before, sent)
        assertEquals(marks, app.getSharedPreferences(V1CallMarks.FILE, 0).all.toMap())
        assertTrue(V1DirectChatReadMarks.seen.value.isEmpty())
        assertNull(V1ConversationOnScreen.openKey)
        ui.onNodeWithText("Close").performClick()
        ui.onNodeWithText("PRACTICE", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Robin").assertDoesNotExist()
        // Offered once.
        ui.onNodeWithText("New: urgent messages and answers").assertDoesNotExist()
        assertEquals("closed", preferences.practiceOffer())
        // What was practiced needs no hint.
        assertEquals(setOf("answer", "ok"), V1Tips.seen.value)
    }

    @Test fun aRealCallShowsAboveThePracticeAndOpeningItEndsIt() {
        preferences.setPracticeOffer("open")
        home(listOf(V1DirectMessage(1u, false, "Need assistance", null, at)))
        ui.onNodeWithText("Start practice").performClick()
        ui.onNodeWithText("This is real. Opening it ends the practice.").assertIsDisplayed()
        ui.onNodeWithText("PRACTICE · 1 of 3").assertIsDisplayed()
        ui.onNodeWithText("Open").performClick()
        ui.waitForIdle()
        ui.onNodeWithText("PRACTICE", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Answer").assertIsDisplayed()
    }

    @Test fun theOfferComesOnceAfterAnUpdateAndNeverOnANewPhone() {
        assertFalse(v1PracticeOffered(preferences, V1LaunchKind.First))
        assertFalse(v1PracticeOffered(preferences, V1LaunchKind.Updated("2")))
        preferences.setPracticeOffer("open")
        assertTrue(v1PracticeOffered(preferences, V1LaunchKind.Again))
        app.getSharedPreferences("v1-app-settings", 0).edit().clear().commit()
        home(kind = V1LaunchKind.Updated("2"))
        ui.onNodeWithText("No thanks").performClick()
        ui.onNodeWithText("No thanks").assertDoesNotExist()
        assertFalse(v1PracticeOffered(preferences, V1LaunchKind.Updated("3")))
    }

    @Test fun theEndOfTheSetupAndHelpStartIt() {
        var started = 0
        var finished = 0
        var page by mutableStateOf(0)
        ui.setContent { MaterialTheme {
            if (page == 0) CompositionLocalProvider(LocalV1StartPractice provides { started++ }) {
                V1OnboardingScreen(V1OnboardingScreenState(stage = V1SetupStage.COMPLETE, canSubmit = true),
                    onAction = { if (it == V1OnboardingUiAction.Finish) finished++ })
            } else V1SupportScreen(v1SupportSnapshot(TrailAppUiState.ChooseMode), onPractice = { started++ })
        } }
        ui.onNodeWithText("Practice first (1 minute)").performScrollTo().performClick()
        assertEquals(1 to 1, started to finished)
        page = 1
        ui.onNodeWithText("Start practice").performScrollTo().performClick()
        assertEquals(2, started)
    }

    @Test fun oneHintAtATimeAndOnlyTheOneAboutAnOpenCall() {
        fun call(own: Boolean, answer: String? = null) = V1OpenCall("a", listOf("a"), "Megan", at, own, answer)
        assertEquals(V1Tip.EDIT, V1Tips.next(emptyList(), emptySet()))
        assertEquals(V1Tip.ANSWER, V1Tips.next(listOf(call(false)), emptySet()))
        assertEquals(V1Tip.OK, V1Tips.next(listOf(call(true)), emptySet()))
        // An open call leaves no room for the one about the buttons.
        assertNull(V1Tips.next(listOf(call(false)), setOf("answer")))
        assertNull(V1Tips.next(listOf(call(false, V1Calls.ON_MY_WAY)), emptySet()))
        assertNull(V1Tips.next(emptyList(), setOf("edit")))
    }

    @Test fun aHintGoesForGoodWithGotItOrWithTheThingItself() {
        var texts by mutableStateOf(listOf(V1DirectMessage(1u, false, "Hi", null, at)))
        ui.setContent { MaterialTheme {
            val chat = V1DirectChatEntry(V1DirectConversation(0, CompanionDirectState.READY, 3uL, binding), texts)
            V1DirectConversationScreen(chat, V1DirectChatState(available = true, chats = listOf(chat)), onAction = {
                (it as? V1DirectAction.Send)?.let { send -> texts = texts + V1DirectMessage(9u, true, send.text, null, at + 9) }; true
            }, onBack = {}, nowMillis = { at }, choices = emptyList(), draft = "", onDraftChange = {}, personName = "Megan")
        } }
        ui.onNodeWithText("Tap Edit to make your own buttons.").assertIsDisplayed()
        ui.onNodeWithText("Got it").performClick()
        ui.onNodeWithText("Got it").assertDoesNotExist()
        texts = texts + V1DirectMessage(2u, false, "Need assistance", null, at + 1)
        ui.onNodeWithText("Tap the red bar to answer.").assertIsDisplayed()
        ui.onNodeWithText("Answer").performClick()
        ui.onNodeWithText("On my way").performClick()
        ui.onAllNodesWithText("Got it").assertCountEquals(0)
        assertEquals(setOf("edit", "answer"), AppDisplayPreferences(app).tipsDone())
    }

    private val people = listOf(V1BoardGroupMember("Luke", true, "aa"), V1BoardGroupMember("Megan", false, "bb"), V1BoardGroupMember("Owen", false, "cc"))
    private fun m(id: Long, from: String?, text: String, minute: Long, hold: V1GroupHold? = null) =
        V1GroupChatMessage(id, 5uL, from != null, from ?: "", text, at + minute * 60_000, id.toUInt(), hold = hold)

    @Test fun aCheckCountsOnlyAnswersToItAndEndsWhenItIsFinished() {
        val old = listOf(m(1, null, "Ready to go?", 0), m(2, "bb", "I'm ready", 1), m(3, null, "Ready check finished: 1 of 2 ready", 2))
        assertNull(V1ReadyCheck.own(old, at + 180_000))
        val open = V1ReadyCheck.own(old + m(4, null, "Ready to go?", 5) + m(5, "cc", "I'm ready", 6) + m(6, null, "Ready to go?", 9), at + 600_000)!!
        assertEquals(at + 300_000, open.askedAtMillis)
        assertEquals(mapOf("cc" to at + 360_000), open.answers)
        // Somebody else's question isn't this phone's check, and an old one is over.
        assertNull(V1ReadyCheck.own(listOf(m(1, "bb", "Ready to go?", 0)), at))
        assertNull(V1ReadyCheck.own(listOf(m(1, null, "Ready to go?", 0)), at + V1ReadyCheck.OPEN_MS))
        assertNull(V1ReadyCheck.own(listOf(m(1, null, "Ready to go?", 0, V1GroupHold.STOPPED)), at))
    }

    @Test fun aMemberIsAskedByTheAdministratorUntilTheyAnswer() {
        fun asked(vararg all: V1GroupChatMessage, minute: Long = 20) =
            V1ReadyCheck.asked(all.toList(), { it == "aa" }, at + minute * 60_000)?.id
        val ask = m(1, "aa", "Ready to go?", 0)
        assertEquals(1L, asked(ask))
        assertNull(asked(m(1, "bb", "Ready to go?", 0)))
        assertNull(asked(ask, m(2, null, "I'm ready", 1)))
        // A later check asks everybody.
        assertEquals(4L, asked(ask, m(2, null, "I'm ready", 1), m(3, "aa", "Ready check finished: 1 of 2 ready", 5), m(4, "aa", "Ready to go?", 10)))
        assertEquals(3L, asked(ask, answer(2, 2), m(3, "aa", "Ready to go?", 90), minute = 91))
        assertNull(asked(ask, m(2, "aa", "Ready check finished: 0 of 2 ready", 5)))
        assertNull(asked(ask, minute = 12 * 60))
        // It may never have left the phone; a second try takes the question away again.
        listOf(V1GroupHold.STOPPED, V1GroupHold.UNCONFIRMED).forEach { assertEquals(1L, asked(ask, m(2, null, "I'm ready", 1, it))) }
        assertNull(asked(ask, m(2, null, "I'm ready", 1, V1GroupHold.UNCONFIRMED), m(3, null, "I'm ready", 2, V1GroupHold.QUEUED)))
    }

    private fun answer(delivered: Int, total: Int, failed: Int = 0, noPair: Int = 0, final: Boolean = false, waiting: Boolean = false, hold: V1GroupHold? = null) =
        V1GroupChatMessage(2, 5uL, false, "", "I'm ready", at + 60_000, 2u, CompanionGroupDelivery(5uL, 2u, total, noPair, delivered, failed),
            deliveryFinal = final, waiting = waiting, hold = hold)

    @Test fun askedAgainOnlyAnAnswerThatSurelyArrivedKeepsTheQuestionAway() {
        fun again(answer: V1GroupChatMessage, vararg more: V1GroupChatMessage) = V1ReadyCheck.asked(
            listOf(m(1, "aa", "Ready to go?", 0), answer, *more, m(9, "aa", "Ready to go?", 10)), { it == "aa" }, at + 11 * 60_000)?.id
        assertNull("delivered", again(answer(2, 2)))
        assertEquals("failed", 9L, again(answer(0, 2, failed = 2, final = true)))
        assertEquals("partly", 9L, again(answer(1, 2)))
        assertEquals("partly, final", 9L, again(answer(1, 2, failed = 1, final = true)))
        assertEquals("waiting", 9L, again(answer(0, 2, waiting = true)))
        assertEquals("nobody", 9L, again(answer(0, 0)))
        assertEquals("one not connected", 9L, again(answer(1, 1, noPair = 1)))
        assertEquals("no counts yet", 9L, again(m(2, null, "I'm ready", 1)))
        V1GroupHold.entries.forEach { assertEquals(it.name, 9L, again(answer(2, 2, hold = it))) }
        // A later try that is still on its way doesn't undo one that arrived.
        assertNull(again(answer(2, 2), m(3, null, "I'm ready", 2)))
    }

    @Test fun theMemberAnswersWithOneTap() {
        var all by mutableStateOf(listOf(m(1, "aa", "Ready to go?", 0)))
        val group = V1BoardGroupSummary(0, 5uL, 1u, 0, people, distrusted = false)
        ui.setContent { MaterialTheme {
            V1GroupConversationScreen(V1GroupConversationEntry(5uL, "Crew", group, false), V1GroupChatState(true, all), onBack = {}, nowMillis = { at },
                choices = emptyList(), templatesReadable = true, onCustomize = {}, draft = "", onDraftChange = {},
                onSend = { sent += it; all = all + m(2, null, it, 1); true })
        } }
        ui.onNodeWithText("Luke asks everyone", substring = true).assertIsDisplayed()
        ui.onNodeWithText("I'm ready").performClick()
        assertEquals(listOf("I'm ready"), sent)
        ui.onNodeWithText("Luke asks everyone", substring = true).assertDoesNotExist()
    }

    @Test fun theAdministratorSeesOnlyWhoAnsweredAndFinishes() {
        var all by mutableStateOf(emptyList<V1GroupChatMessage>())
        var now = at
        val group = V1BoardGroupSummary(0, 5uL, 1u, 0, people, distrusted = false)
        val state = V1BoardGroupState(supported = true, available = true, groups = listOf(group), administers = mapOf(5uL to true))
        ui.setContent { MaterialTheme {
            V1BoardGroupPanel(state, true, { true }, ready = V1ReadyMessages({ V1GroupChatState(true, all) }, { now }) { _, text ->
                sent += text; all = all + m(all.size + 1L, null, text, (now - at) / 60_000); true
            })
        } }
        ui.onNodeWithText(V1GroupNameRules.FALLBACK).performClick()
        ui.onNodeWithText("Group settings").performScrollTo().performClick()
        ui.onNodeWithText("Start a ready check").performScrollTo().performClick()
        assertEquals(listOf("Ready to go?"), sent)
        ui.onNodeWithText("0 of 2 ready", substring = true).assertIsDisplayed()
        ui.onAllNodesWithText("No answer yet").assertCountEquals(2)
        now = at + 15 * 60_000
        all = all + m(2, "bb", "I'm ready", 1)
        ui.onNodeWithText("1 of 2 ready", substring = true).assertIsDisplayed()
        ui.onNodeWithText("15 minutes ago", substring = true).assertIsDisplayed()
        ui.onAllNodesWithText("No answer yet").assertCountEquals(1)
        listOf("reached", "Got it").forEach { ui.onNodeWithText(it, substring = true, ignoreCase = true).assertDoesNotExist() }
        ui.onNodeWithText("Ask the others again").performScrollTo().performClick()
        ui.onNodeWithText("Finish").performScrollTo().performClick()
        assertEquals(listOf("Ready to go?", "Ready to go?", "Ready check finished: 1 of 2 ready"), sent)
        ui.onNodeWithText("Start a ready check").assertExists()
    }
}
