package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.test.assertHasClickAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** I-538: the way from Messages to the list of whom I share with, Stop for one person, and an ended chat's contact page. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1SharingScreenUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)

    private fun key(seed: Int) = ByteArray(32) { (seed + it).toByte() }
    private fun binding(seed: Int) = CompanionDirectBinding(key(seed), ByteArray(32) { (0x41 + it).toByte() })
    private fun entry(seed: Int, state: CompanionDirectState, location: V1DirectPeerLocation? = null) =
        V1DirectChatEntry(V1DirectConversation(seed % 8, state, 3uL, binding(seed)), emptyList(), peerLocation = location)
    private fun contact(seed: Int, name: String) = MeshTrailContact(key(seed), name, 1_000L, MeshTrailContactSource.CODE)

    private class Board : LocationScopeBoard {
        var offs = 0
        private var now = V1LocationScopeStatus.UNKNOWN.copy(sharing = V1MySharing.DEVICE_GPS)
        override fun status() = now
        override fun shareOn(result: (CompanionLocationStatus?) -> Unit) = Unit
        override fun shareOff(): Boolean { offs++; now = now.copy(sharing = V1MySharing.OFF); return true }
        override fun request(result: (CompanionLocationStatus?) -> Unit) = Unit
        override fun refresh() = Unit
    }
    private val boards = mapOf(10 to Board(), 60 to Board())
    private val actions = mutableListOf<V1DirectAction>()

    @Before @After fun clean() { V1PendingStops.reset(); V1RememberedSharing.reset() }

    private fun show() {
        val authorities = boards.entries.associate { (seed, board) -> binding(seed) to V1GroupLocationAuthority(
            LocationBinding(LocationAudience(LocationAudienceKind.DIRECT, seed.toLong(), 1), 9), board) { true } }
        ui.setContent {
            CompositionLocalProvider(
                LocalV1ContactBook provides MemoryV1ContactBook(listOf(contact(10, "Ana"), contact(60, "Marko"))),
                LocalV1ContactPrefs provides MemoryV1ContactPrefs(),
                LocalV1PhoneGps provides { _ -> V1PhoneGpsReading(V1PhoneGpsState.OFF) },
            ) {
                MaterialTheme {
                    V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, directChat = V1DirectChatState(
                        available = true, chats = listOf(entry(60, CompanionDirectState.READY)),
                        endedSharing = listOf(entry(10, CompanionDirectState.ENDED, V1DirectPeerLocation(451_000, 190_000, 30, 1_000L, 3uL)))),
                        onDirectAction = { actions += it; true }, connected = true, directLocationAuthority = { authorities[it] })
                }
            }
        }
    }

    @Test fun messagesSaysWhomIShareWithAndEachCanBeStopped() {
        show()
        ui.onNodeWithText("You share your location with Ana and Marko").assertHasClickAction().performClick()
        ui.onNodeWithText(V1SharingText.TITLE).assertExists()
        ui.onNodeWithText(V1SharingText.CHAT_ENDED).assertExists()
        ui.onNodeWithText(V1SharingText.IN_CHAT).assertExists()
        ui.onNodeWithContentDescription(V1SharingText.stopFor("Ana")).performClick()
        ui.runOnIdle { assertEquals(listOf(1, 0), listOf(boards[10]!!.offs, boards[60]!!.offs)) }
        // Said until the device took it, then she is off the list.
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText(V1SharingText.STOPPING).assertExists()
        V1PendingStops.reset()
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText("Ana").assertDoesNotExist()
        ui.onNodeWithText("Marko").assertExists()
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.onNodeWithText("You share your location with Marko").assertExists()
    }

    @Test fun anEndedChatsContactPageShowsTheSharingAndRemoveSaysItStops() {
        show()
        ui.onNodeWithContentDescription(V1ContactsText.TITLE).performClick()
        ui.onNodeWithText(V1ContactsText.STILL_SHARING).assertExists()
        ui.onNodeWithText("Ana").performClick()
        ui.onNodeWithText(V1SharingText.AFTER_END).performScrollTo()
        ui.onNode(hasText("Their location:", substring = true)).assertExists()
        ui.onNodeWithText("Stop sharing").performScrollTo().performClick()
        ui.runOnIdle { assertEquals(1, boards[10]!!.offs) }
        ui.onNodeWithText(V1ChatOptionsText.REMOVE).performScrollTo().performClick()
        ui.onNodeWithText(V1ChatOptionsText.removeText(true)).assertExists()
    }
}
