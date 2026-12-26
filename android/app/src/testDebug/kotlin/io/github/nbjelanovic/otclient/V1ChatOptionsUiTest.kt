package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.Notification
import android.app.NotificationManager
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextReplacement
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailDeviceId
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** I-337, I-336 (D-285 to D-290): the chat's title bar, Chat options, Contacts and the contact page. Host Compose only. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1ChatOptionsUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)
    private val app get() = RuntimeEnvironment.getApplication()

    private fun key(seed: Int) = ByteArray(32) { (seed + it).toByte() }
    private fun binding(seed: Int) = CompanionDirectBinding(key(seed), ByteArray(32) { (0x41 + it).toByte() })
    private fun chat(seed: Int, location: V1DirectPeerLocation? = null) = V1DirectChatEntry(
        V1DirectConversation(seed % 8, CompanionDirectState.READY, 3uL, binding(seed)),
        listOf(V1DirectMessage(1u, false, "At the trailhead now.", null, 1_000L)), peerLocation = location)
    private fun contact(seed: Int, name: String) =
        MeshTrailContact(key(seed), name, 1_000L, MeshTrailContactSource.CODE)

    private val prefs = MemoryV1ContactPrefs()
    private val actions = mutableListOf<V1DirectAction>()

    @Before fun fresh() {
        V1ConversationOnScreen.openKey = null
    }

    @Composable
    private fun Shown(book: V1ContactBook, content: @Composable () -> Unit) {
        CompositionLocalProvider(
            LocalV1ContactBook provides book,
            LocalV1ContactPrefs provides prefs,
            LocalV1PhoneGps provides { _ -> V1PhoneGpsReading(V1PhoneGpsState.OFF) },
        ) { MaterialTheme { content() } }
    }

    private fun dialogButton(text: String) = ui.onNode(hasText(text) and hasAnyAncestor(isDialog()))

    /** Visual Batch 2 item 2.5 (D-349): Chat options shows one tab at a time; Details first. */
    private fun tab(label: Int) {
        ui.onNodeWithText(app.getString(label)).performClick()
        ui.waitForIdle()
    }
    private val location = R.string.chat_options_tab_location
    private val contactTab = R.string.chat_options_tab_contact

    @Test fun theChatKeepsTheConversationAndOpensChatOptions() {
        val ana = chat(10, V1DirectPeerLocation(451_000, 190_000, 30, 1_000L, 3uL))
        val book = MemoryV1ContactBook(listOf(contact(10, "Ana")))
        ui.setContent {
            Shown(book) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = ana.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(ana)),
                    onDirectAction = { actions += it; true }, connected = true)
            }
        }
        // Title bar: the name from the contact memory, who shares, and the options button (D-285 item 1).
        ui.onNodeWithText("Ana").assertExists()
        ui.onNodeWithText("Ana shares location").assertExists()
        ui.onNodeWithText("At the trailhead now.").assertExists()
        // Location, End chat and Block left the chat screen; "Connected" is said on Chat options.
        listOf("End chat", "Block", "Share my location", "Their location", "Connected").forEach {
            ui.onNodeWithText(it, substring = true).assertDoesNotExist()
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()

        ui.onNodeWithText(V1ChatOptionsText.TITLE).assertExists()
        ui.onNodeWithText(checkNotNull(MeshTrailDeviceId.of(key(10)))).assertExists()
        ui.onNodeWithText("Known · Added by code").assertExists()
        ui.onNodeWithText("Connected").assertExists()
        // Only the selected tab shows (2.5): the location is under Location, not Details.
        ui.onNodeWithText("Their location:", substring = true).assertDoesNotExist()
        tab(location)
        ui.onNodeWithText(checkNotNull(MeshTrailDeviceId.of(key(10)))).assertDoesNotExist()
        ui.onNodeWithText("Their location:", substring = true).assertExists()
        ui.onNodeWithText("Share my location").performScrollTo()
        tab(contactTab)
        ui.onNodeWithText(V1ChatOptionsText.MUTE).performScrollTo()
        ui.onNodeWithText(V1ChatOptionsText.MUTE_HELP).assertExists()
        tab(R.string.chat_options_tab_chat)
        ui.onNodeWithText(V1ChatOptionsText.EXPORT).performScrollTo()
        ui.onNodeWithText(V1ChatOptionsText.LATER).assertExists()
        // D-285 item 6 and D-289: no Verify; D-287: no Rename.
        listOf("Verify", "Verified", "Rename").forEach { ui.onNodeWithText(it, substring = true).assertDoesNotExist() }

        ui.onNodeWithText(V1ChatOptionsText.END).performScrollTo().performClick()
        // No answer from the device about sharing here: the text claims neither (I-538).
        ui.onNodeWithText(V1ChatOptionsText.endText("Ana", mine = null)).assertExists()
        dialogButton(V1ChatOptionsText.KEEP).performClick()
        assertTrue(actions.none { it is V1DirectAction.End })
        ui.onNodeWithText(V1ChatOptionsText.END).performScrollTo().performClick()
        dialogButton(V1ChatOptionsText.END).performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.End(ana.binding), actions.last()) }

        ui.onNodeWithText(V1ChatOptionsText.BLOCK).performScrollTo().performClick()
        ui.onNodeWithText("Block Ana's device?").assertExists()
        ui.onNodeWithText(V1ChatOptionsText.blockText(ana.binding.peerCheckCode())).assertExists()
        dialogButton(V1ChatOptionsText.BLOCK_CONFIRM).performClick()
        ui.runOnIdle { assertEquals(V1DirectAction.Block(ana.binding), actions.last()) }

        // Mute is per chat on this phone. End chat and Block show under every tab (2.5).
        tab(contactTab)
        ui.onNodeWithText(V1ChatOptionsText.BLOCK).performScrollTo()
        ui.onNodeWithText(V1ChatOptionsText.MUTE).performScrollTo().performClick()
        ui.runOnIdle { assertTrue(prefs.muted(ana.binding)) }
        ui.onNodeWithContentDescription("Back").performClick()
        ui.onNodeWithText("At the trailhead now.").assertExists()
    }

    @Test fun endWithBluetoothOffSaysTheDeviceIsNotConnectedUntilItIsBack() {
        // I-406 (2026-12-17 bench): with the phone's Bluetooth off, End chat kept the chat but only the general
        // "Bluetooth is off" banner showed: the action never reached the device's link, so no note was set.
        val ana = chat(10)
        var connected by mutableStateOf(false)
        ui.setContent {
            Shown(MemoryV1ContactBook(listOf(contact(10, "Ana")))) {
                V1MessagesScreen("Bluetooth is off", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = ana.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(ana)),
                    onDirectAction = { actions += it; false }, connected = connected)
            }
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        ui.onNodeWithText(V1ChatOptionsText.END).performScrollTo().performClick()
        dialogButton(V1ChatOptionsText.END).performClick()
        ui.onNodeWithText(V1DirectChatRules.ACTION_NOT_CONNECTED).performScrollTo().assertExists()
        // The device is back: the note goes.
        connected = true
        ui.waitForIdle()
        ui.onNodeWithText(V1DirectChatRules.ACTION_NOT_CONNECTED).assertDoesNotExist()
    }

    @Test fun sharingStaysOnAfterTheChatAndItsOptionsClose() {
        // D-286: the device keeps sharing until the person turns it off; leaving the chat changes nothing.
        val board = FakeBoard()
        val authority = V1GroupLocationAuthority(LocationBinding(LocationAudience(LocationAudienceKind.DIRECT, 7, 1), 9),
            board) { true }
        val ana = chat(10)
        ui.setContent {
            Shown(MemoryV1ContactBook(listOf(contact(10, "Ana")))) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = ana.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(ana)),
                    onDirectAction = { actions += it; true }, connected = true, directLocationAuthority = { authority })
            }
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        tab(location)
        ui.onNodeWithText("Your location: not shared").performScrollTo()
        ui.onNodeWithText("Share my location").performScrollTo().performClick()
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText("Your location: shared every 5 minutes from your device's GPS").assertExists()
        ui.onNodeWithText("Stop sharing").assertExists()
        ui.runOnIdle { assertEquals(1, board.ons) }

        ui.onNodeWithContentDescription("Back").performClick()
        ui.onNodeWithText("You share your location").assertExists()
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.onNodeWithText("Messages").assertExists()
        ui.runOnIdle { assertEquals(0, board.offs) }
    }

    @Test fun endingTheChatLeavesSharingOn() {
        // D-335 (I-431): End only ends the chat; if this phone shares its location, it stays on.
        val board = FakeBoard()
        val authority = V1GroupLocationAuthority(LocationBinding(LocationAudience(LocationAudienceKind.DIRECT, 7, 1), 9),
            board) { true }
        val ana = chat(10)
        ui.setContent {
            Shown(MemoryV1ContactBook(listOf(contact(10, "Ana")))) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = ana.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(ana)),
                    onDirectAction = { actions += it; true }, connected = true, directLocationAuthority = { authority })
            }
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        tab(location)
        ui.onNodeWithText("Share my location").performScrollTo().performClick()
        ui.mainClock.advanceTimeBy(1_100)
        ui.runOnIdle { assertEquals(1, board.ons) }
        ui.onNodeWithText(V1ChatOptionsText.END).performScrollTo().performClick()
        // I-538: and says so.
        ui.onNodeWithText(V1ChatOptionsText.endText("Ana", mine = true)).assertExists()
        dialogButton(V1ChatOptionsText.END).performClick()
        ui.runOnIdle {
            assertTrue(actions.any { it is V1DirectAction.End })
            assertEquals(0, board.offs)
        }
        // Neither the row nor the dialog says sharing stops.
        listOf(V1ChatOptionsText.endHelp("Ana"), V1ChatOptionsText.endText("Ana")).forEach {
            assertFalse(it.contains("shar", ignoreCase = true) || it.contains("location", ignoreCase = true))
        }
    }

    @Test fun aStopTheChatCannotTakeNowSaysSoAndGoesOnceItCan() {
        // I-380 (2026-12-17 pm bench): Stop sharing tapped 7 s after board B's reset was dropped with no word and
        // sharing stayed on. It now says it has not stopped yet, and goes by itself once the chat can take it.
        V1PendingStops.reset()
        val board = FakeBoard().apply {
            status = V1LocationScopeStatus(V1MySharing.DEVICE_GPS, phoneNeeded = false, peerShares = false,
                canRequest = false, requestOut = false)
            takesOff = false
        }
        val authority = V1GroupLocationAuthority(null, board) { true }
        val ana = V1DirectChatEntry(V1DirectConversation(2, CompanionDirectState.ACCEPTED, 0uL, binding(11)),
            listOf(V1DirectMessage(1u, false, "At the trailhead now.", null, 1_000L)))
        ui.setContent {
            Shown(MemoryV1ContactBook(listOf(contact(11, "Ana")))) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = ana.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(ana)),
                    onDirectAction = { true }, connected = true, directLocationAuthority = { authority })
            }
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        tab(location)
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText("Stop sharing").performScrollTo().performClick()
        val notYet = "Not stopped yet: the chat isn't connected. It stops as soon as it is."
        ui.onNodeWithText(notYet).performScrollTo().assertExists()
        ui.runOnIdle { assertEquals(0, board.offs) }
        // Still not connected a few seconds later: still said, nothing sent.
        ui.mainClock.advanceTimeBy(3_100)
        ui.onNodeWithText(notYet).assertExists()
        // The device lists the chat again: the service sends the Stop (V1PendingStops.due) and the device takes it.
        val chat = binding(11)
        val key = checkNotNull(V1PendingStops.directKey(chat))
        val due = V1PendingStops.due(listOf(chat), listOf(key))
        assertEquals(listOf(key), due.map { it.second })
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText(notYet).assertExists()  // sent, not answered yet
        V1PendingStops.answered(due.single().first, key, CompanionLocationStatus.OK)
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText(notYet).assertDoesNotExist()
        ui.runOnIdle { assertEquals(0, board.offs) }  // the page never sent it itself
    }

    @Test fun aWaitingStopIsKeptForTheServiceWhenThePageIsLeft() {
        // I-380 review: a Stop that waits must not depend on the page staying open. It is kept by the chat's
        // location key, so the connected-device service sends it once the device lists the chat again.
        V1PendingStops.reset()
        val board = FakeBoard().apply {
            status = V1LocationScopeStatus(V1MySharing.DEVICE_GPS, phoneNeeded = false, peerShares = false,
                canRequest = false, requestOut = false)
            takesOff = false
        }
        val authority = V1GroupLocationAuthority(null, board) { true }
        val chatBinding = binding(12)
        val ana = V1DirectChatEntry(V1DirectConversation(2, CompanionDirectState.ACCEPTED, 0uL, chatBinding),
            listOf(V1DirectMessage(1u, false, "At the trailhead now.", null, 1_000L)))
        var open by mutableStateOf(true)
        ui.setContent {
            if (open) Shown(MemoryV1ContactBook(listOf(contact(12, "Ana")))) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = ana.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(ana)),
                    onDirectAction = { true }, connected = true, directLocationAuthority = { authority })
            }
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        tab(location)
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText("Stop sharing").performScrollTo().performClick()
        val key = checkNotNull(V1PendingStops.directKey(chatBinding))
        ui.runOnIdle { assertTrue(V1PendingStops.waitingFor(chatBinding)) }
        // The person leaves the page; the device lists the chat again later: the Stop is still there and goes once.
        open = false
        ui.waitForIdle()
        assertTrue(V1PendingStops.waitingFor(chatBinding))
        assertEquals(listOf(key), V1PendingStops.due(listOf(chatBinding), listOf(key)).map { it.second })
        assertTrue(V1PendingStops.due(listOf(chatBinding), listOf(key)).isEmpty())
        assertEquals(0, board.offs)
    }

    @Test fun sharingInAChatThatIsNotReadyIsSaidAndCanBeStopped() {
        // I-380: while a chat reconnected, its Location section could not turn off sharing the device still kept.
        val board = FakeBoard().apply {
            status = V1LocationScopeStatus(V1MySharing.DEVICE_GPS, phoneNeeded = false, peerShares = false,
                canRequest = false, requestOut = false)
        }
        // No exact scope: the chat is named by its ID alone.
        val authority = V1GroupLocationAuthority(null, board) { true }
        val ana = V1DirectChatEntry(V1DirectConversation(2, CompanionDirectState.ACCEPTED, 0uL, binding(10)),
            listOf(V1DirectMessage(1u, false, "At the trailhead now.", null, 1_000L)))
        ui.setContent {
            Shown(MemoryV1ContactBook(listOf(contact(10, "Ana")))) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = ana.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(ana)),
                    onDirectAction = { actions += it; true }, connected = true, directLocationAuthority = { authority })
            }
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        tab(location)
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText(V1ChatOptionsText.LOCATION_NOT_READY).performScrollTo().assertExists()
        ui.onNodeWithText("Your location: shared every 5 minutes from your device's GPS").assertExists()
        ui.onNodeWithText("Share my location").assertDoesNotExist()
        ui.onNodeWithText("Stop sharing").performScrollTo().performClick()
        ui.runOnIdle { assertEquals(1, board.offs) }
        // The device shares nothing now: only the note about the chat is left.
        board.status = board.status.copy(sharing = V1MySharing.OFF)
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText("Stop sharing").assertDoesNotExist()
        ui.onNodeWithText(V1ChatOptionsText.LOCATION_NOT_READY).assertExists()
    }

    @Test fun requestLocationShowsOnlyWhileTheyShareAndOncePerMinute() {
        val board = FakeBoard().apply {
            status = V1LocationScopeStatus(V1MySharing.OFF, phoneNeeded = false, peerShares = false, canRequest = false,
                requestOut = false)
        }
        val authority = V1GroupLocationAuthority(LocationBinding(LocationAudience(LocationAudienceKind.DIRECT, 7, 1), 9),
            board) { true }
        val ana = chat(10)
        ui.setContent {
            Shown(MemoryV1ContactBook(listOf(contact(10, "Ana")))) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = ana.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(ana)),
                    onDirectAction = { actions += it; true }, connected = true, directLocationAuthority = { authority })
            }
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        tab(location)
        ui.onNodeWithText("Your location: not shared").performScrollTo()
        ui.onNodeWithText("Request location").assertDoesNotExist()

        board.status = board.status.copy(peerShares = true, canRequest = true)
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText("Request location").performScrollTo().assertIsEnabled().performClick()
        ui.mainClock.advanceTimeBy(1_100)
        ui.onNodeWithText("Asked for their location. You can ask again in a minute.").assertExists()
        ui.onNodeWithText("Request location").assertIsNotEnabled()
        ui.runOnIdle { assertEquals(1, board.requests) }
    }

    @Test fun aMutedChatStillPostsNeedAssistance() {
        // D-285 item 7: Mute notifications for this chat; Need assistance always comes through.
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS)
        val manager = app.getSystemService(NotificationManager::class.java)
        val notifications = AndroidV1MessageNotifications(app)
        val ana = chat(10)
        val contacts = listOf(contact(10, "Ana"))
        prefs.setMuted(ana.binding, true)
        notifications.showDirect(ana, V1DirectMessage(2u, false, "Camp at 6", null, 1_000L), prefs, contacts)
        assertEquals(0, shadowOf(manager).allNotifications.size)
        notifications.showDirect(ana, V1DirectMessage(3u, false, V1DirectChatRules.assistanceLabel, null, 1_000L), prefs, contacts)
        val urgent = shadowOf(manager).allNotifications.single()
        assertEquals(AndroidV1MessageNotifications.ASSISTANCE_CHANNEL_ID, urgent.channelId)
        // Named by the device's own name from the contact memory (D-287).
        assertEquals("Ana", urgent.extras.getString(Notification.EXTRA_TITLE))
        prefs.setMuted(ana.binding, false)
        notifications.showDirect(ana, V1DirectMessage(4u, false, "Camp at 7", null, 1_000L), prefs, contacts)
        assertEquals(2, shadowOf(manager).allNotifications.size)
    }

    @Test fun contactsListPeopleThenBlockedAndOpenTheirPages() {
        val ana = chat(10)
        val book = MemoryV1ContactBook(listOf(contact(10, "Ana"), contact(20, "Jovana"), contact(30, "Luka")))
        val stranger = V1DirectBlockedPeer(1, key(90))
        val luka = V1DirectBlockedPeer(0, key(30))
        var state by mutableStateOf(V1DirectChatState(available = true, chats = listOf(ana), blocked = listOf(luka, stranger)))
        ui.setContent {
            Shown(book) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, directChat = state,
                    onDirectAction = { actions += it; true }, connected = true)
            }
        }
        // D-285 item 3: Contacts in the Messages title bar, beside Add a person.
        ui.onNodeWithContentDescription(V1PeopleNearbyText.TITLE).assertExists()
        ui.onNodeWithContentDescription(V1ContactsText.TITLE).performClick()
        ui.onNodeWithText(V1ContactsText.INTRO).assertExists()
        ui.onNodeWithText(V1ContactsText.CHAT_OPEN).assertExists()
        ui.onNodeWithText(V1ContactsText.NO_CHAT).assertExists()
        // D-285 item 4: the blocked devices at the bottom, with a clear mark.
        ui.onNodeWithText(V1ContactsText.BLOCKED_BEFORE_CHAT).performScrollTo()
        // The heading, and Luka's row.
        ui.onAllNodesWithText(V1ContactsText.BLOCKED, useUnmergedTree = true).assertCountEquals(2)

        // A contact with an open chat opens that chat's Chat options; Remove is not offered there.
        ui.onNodeWithText("Ana").performClick()
        ui.onNodeWithText(V1ChatOptionsText.TITLE).assertExists()
        ui.onNodeWithText(V1ChatOptionsText.REMOVE).assertDoesNotExist()
        ui.onNodeWithContentDescription("Back").performClick()
        ui.onNodeWithText(V1ContactsText.INTRO).assertExists()

        // A contact with no chat: Start a chat and Remove from contacts (D-285 item 8).
        ui.onNodeWithText("Jovana").performClick()
        ui.onNodeWithText(V1ChatOptionsText.CONTACT_TITLE).assertExists()
        ui.onNodeWithText(V1ChatOptionsText.START_CHAT).assertExists()
        // D-309 (I-340): Block is offered without an open chat, with a confirmation.
        ui.onNodeWithText(V1ChatOptionsText.BLOCK).performScrollTo().performClick()
        ui.onNodeWithText("Block Jovana's device?").assertExists()
        dialogButton(V1ChatOptionsText.BLOCK_CONFIRM).performClick()
        ui.runOnIdle { assertTrue((actions.last() as V1DirectAction.BlockContact).contact.sameKey(key(20))) }
        ui.onNodeWithText(V1ChatOptionsText.REMOVE).performScrollTo().performClick()
        ui.onNodeWithText("Remove Jovana from contacts?").assertExists()
        dialogButton(V1ChatOptionsText.REMOVE_CONFIRM).performClick()
        // D-295: the device forgets it first; the phone follows on the device's ok (the session does that).
        ui.runOnIdle {
            assertTrue((actions.last() as V1DirectAction.RemoveContact).peer.contentEquals(key(20)))
            book.remove(key(20))
        }
        ui.onNodeWithText(V1ContactsText.INTRO).assertExists()
        ui.onNodeWithText("Jovana").assertDoesNotExist()
        assertEquals(listOf("Ana", "Luka"), book.contacts().map { it.name })

        // A blocked contact: the band, Unblock, and Remove that keeps the block.
        ui.onNodeWithText("Luka").performScrollTo().performClick()
        ui.onNodeWithText(V1ChatOptionsText.BLOCKED_BAND).assertExists()
        ui.onNodeWithText(V1ChatOptionsText.REMOVE_HELP_BLOCKED).performScrollTo()
        ui.onNodeWithText(V1ChatOptionsText.UNBLOCK).performScrollTo().performClick()
        ui.runOnIdle { assertTrue((actions.last() as V1DirectAction.Unblock).peer.peer.contentEquals(key(30))) }
        // Once the device has unblocked it, Luka is an ordinary contact again.
        state = state.copy(blocked = listOf(stranger))
        ui.onNodeWithText(V1ChatOptionsText.START_CHAT).assertExists()
        ui.onNodeWithContentDescription("Back").performClick()

        // A device blocked before any chat: its device ID, Unblock, nothing to remove.
        ui.onNodeWithText(checkNotNull(MeshTrailDeviceId.of(key(90)))).performScrollTo().performClick()
        ui.onNodeWithText(V1ChatOptionsText.UNBLOCK).assertExists()
        ui.onNodeWithText(V1ChatOptionsText.REMOVE).assertDoesNotExist()
        ui.onNodeWithContentDescription("Back").performClick()

        // D-295: a contact's Start a chat starts the chat again (no code, no Add a person, no Accept).
        ui.onNodeWithText("Luka").performScrollTo().performClick()
        ui.onNodeWithText(V1ChatOptionsText.START_CHAT).performClick()
        ui.runOnIdle {
            val again = actions.last() as V1DirectAction.StartAgain
            assertTrue(again.contact.sameKey(key(30)))
        }
        // Not reached: Add a person is offered instead.
        state = state.copy(people = V1PeopleNearbyState(again = V1StartAgain.NotReached("Luka")))
        ui.onNodeWithText(V1ChatOptionsText.againText(V1StartAgain.NotReached("Luka"))).assertExists()
        ui.onNodeWithText(V1ChatOptionsText.ADD_PERSON_INSTEAD).performClick()
        ui.onNodeWithText(V1PeopleNearbyText.INTRO).assertExists()
    }

    @Test fun aContactPageShowsOnlyItsOwnBlockNotice() {
        // #462 review: an earlier, unrelated notice (another chat, the start screen) stays off this page.
        val book = MemoryV1ContactBook(listOf(contact(20, "Jovana")))
        val earlier = "Your device is still sending. MeshTrail will send it in a moment."
        val refused = "Your device doesn't know this device. Start a chat with it first."
        var state by mutableStateOf(V1DirectChatState(available = true, notice = earlier))
        ui.setContent {
            Shown(book) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, directChat = state,
                    onDirectAction = { actions += it; true }, connected = true)
            }
        }
        ui.onNodeWithContentDescription(V1ContactsText.TITLE).performClick()
        ui.onNodeWithText("Jovana").performClick()
        ui.onNodeWithText(V1ChatOptionsText.CONTACT_TITLE).assertExists()
        ui.onNodeWithText(earlier).assertDoesNotExist()
        // Another device's Block answer is not this page's either.
        state = state.copy(notice = refused, noticePeer = peerHex(key(30)))
        ui.onNodeWithText(refused).assertDoesNotExist()
        // This device's own Block answer is.
        state = state.copy(notice = refused, noticePeer = peerHex(key(20)))
        ui.onNodeWithText(refused).performScrollTo().assertExists()
    }

    @Test fun aNicknameShowsInsteadOfTheDeviceName() {
        // D-290: two contacts can both be called David; a nickname on this phone tells them apart.
        val david = chat(10)
        val book = MemoryV1ContactBook(listOf(contact(10, "David"), contact(20, "David")))
        ui.setContent {
            Shown(book) {
                V1MessagesScreen("Device connected", {}, nowMillis = { 2_000L }, openRequest = 1, openTarget = david.key.key,
                    directChat = V1DirectChatState(available = true, chats = listOf(david)),
                    onDirectAction = { actions += it; true }, connected = true)
            }
        }
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        tab(contactTab)
        ui.onNodeWithText(V1ChatOptionsText.SET_NICKNAME).performScrollTo().performClick()
        ui.onNode(hasSetTextAction()).performScrollTo().performTextReplacement("David (bike)")
        ui.onNodeWithText(V1ChatOptionsText.SAVE).performScrollTo().performClick()
        ui.runOnIdle { assertEquals("David (bike)", prefs.nickname(key(10))) }
        ui.onNodeWithText(V1ChatOptionsText.theirName("David")).performScrollTo()
        ui.onNodeWithText(V1ChatOptionsText.CHANGE_NICKNAME).assertExists()
        ui.onNodeWithContentDescription("Back").performClick()
        ui.onNodeWithText("David (bike)").assertExists()
        // Contacts: the nickname, and the other David by the device's own name.
        ui.onNodeWithContentDescription("Back to Messages").performClick()
        ui.onNodeWithText("David (bike)").assertExists()
        ui.onNodeWithContentDescription(V1ContactsText.TITLE).performClick()
        ui.onNodeWithText("David").assertExists()
        ui.onNodeWithText("David (bike)").assertExists()
    }

    @Test fun aGroupChatsOptionsButtonOpensTheGroupTab() {
        // D-285 item 10: no group page of its own; the options button opens the Group tab.
        val names = object : V1GroupNameStore {
            override fun name(groupId: ULong) = "Ridge crew"
            override fun administrator(groupId: ULong) = false
            override fun save(groupId: ULong, name: String, administrator: Boolean) = false
        }
        val group = V1BoardGroupSummary(0, 5uL, 2u, 1, listOf(V1BoardGroupMember("Admin", true, "aa00000000000000")),
            distrusted = false)
        var groupTab = 0
        ui.setContent {
            CompositionLocalProvider(LocalV1GroupNames provides names) {
                Shown(MemoryV1ContactBook()) {
                    V1MessagesScreen("Device connected", {}, groupChat = V1GroupChatState(available = true),
                        groups = V1BoardGroupState(supported = true, available = true, groups = listOf(group)),
                        onOpenGroupTab = { groupTab++ })
                }
            }
        }
        ui.onNodeWithText("Ridge crew").performClick()
        ui.onNodeWithContentDescription(V1ChatOptionsText.OPTIONS).performClick()
        ui.runOnIdle { assertEquals(1, groupTab) }
    }

    private class FakeBoard : LocationScopeBoard {
        var status = V1LocationScopeStatus.UNKNOWN.copy(sharing = V1MySharing.OFF)
        var ons = 0
        var offs = 0
        var requests = 0
        override fun status() = status
        override fun shareOn(result: (CompanionLocationStatus?) -> Unit) {
            ons++
            status = status.copy(sharing = V1MySharing.DEVICE_GPS)
            result(CompanionLocationStatus.OK)
        }
        /** I-380: false while the chat cannot take a Stop (not connected). */
        var takesOff = true
        override fun shareOff(): Boolean {
            if (!takesOff) return false
            offs++
            status = status.copy(sharing = V1MySharing.OFF)
            return true
        }
        override fun request(result: (CompanionLocationStatus?) -> Unit) {
            requests++
            status = status.copy(canRequest = false, requestOut = true)
            result(CompanionLocationStatus.OK)
        }
        override fun refresh() = Unit
    }
}
