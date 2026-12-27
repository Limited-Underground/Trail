package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performImeAction
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionRadioState
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactSource
import io.github.nbjelanovic.otprotocol.MeshTrailNameChange
import java.lang.reflect.Proxy
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/** D-423 (I-555): one name in Settings, and a changed name wherever a contact is shown. Host Compose only. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1OneNameUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)
    private fun text(id: Int, vararg args: Any) = RuntimeEnvironment.getApplication().getString(id, *args)

    private val names = V1OneNameFixture()

    @Test fun theFieldShowsThePublicNameAndOneSaveSendsBoth() {
        ui.setContent { MaterialTheme { names.Card(V1SettingsChip.NAME) } }
        ui.waitForIdle()
        // The two stored names differ: the public one is shown, the other is mentioned, nothing is sent.
        ui.onNode(hasSetTextAction()).assertExists()
        assertEquals(2, ui.onAllNodesWithText("Board A", substring = true).fetchSemanticsNodes().size)
        ui.onNodeWithText(text(R.string.ds_name_differs, "Camp")).assertExists()
        ui.onNodeWithText(text(R.string.ds_name_groups)).assertExists()
        assertTrue(names.calls.isEmpty())
        // A name only one of the two places would take cannot be saved.
        ui.onNode(hasSetTextAction()).performTextReplacement("Megan!")
        ui.onNodeWithText(text(R.string.ds_save_name)).performScrollTo().assertIsNotEnabled()
        ui.onNode(hasSetTextAction()).performTextReplacement("Megan")
        ui.onNodeWithText(text(R.string.ds_save_name)).performScrollTo().assertIsEnabled().performClick()
        ui.runOnIdle { assertEquals(listOf("save Megan null"), names.calls) }  // null: Discoverable stays as it is
    }

    @Test fun savingIsShownAndTheKeyboardsDoneSaves() {
        // I-558: a read in the background does not block the button; the open keyboard covers it, so Done saves too.
        names.state = names.state.copy(busy = true)
        ui.setContent { MaterialTheme { names.Card(V1SettingsChip.NAME) } }
        ui.onNodeWithText(text(R.string.ds_save_name)).performScrollTo().assertIsEnabled()
        ui.onNode(hasSetTextAction()).performTextReplacement("Megan!")
        ui.onNode(hasSetTextAction()).performImeAction()
        ui.runOnIdle { assertTrue(names.calls.isEmpty()) }  // Not a name the device takes.
        ui.onNode(hasSetTextAction()).performTextReplacement("Megan")
        ui.onNode(hasSetTextAction()).performImeAction()
        ui.runOnIdle {
            assertEquals(listOf("save Megan null"), names.calls)
            names.state = names.state.copy(busy = false, saving = V1SettingsItem.NAME)
        }
        ui.onNodeWithText(text(R.string.ds_saving)).performScrollTo().assertIsNotEnabled()
        ui.runOnIdle { names.state = names.state.copy(saving = null, saveFailed = V1SettingsItem.NAME) }
        ui.onNodeWithText(text(R.string.ds_name_not_saved)).performScrollTo().assertExists()
        ui.onNodeWithText(text(R.string.ds_save_name)).performScrollTo().assertIsEnabled()
    }

    @Test fun aSaveTheAppCannotTakeIsSaid() {
        names.accepts = false
        var card by mutableStateOf(V1SettingsChip.NAME)
        ui.setContent { MaterialTheme { names.Card(card) } }
        ui.onNodeWithText(text(R.string.ds_save_name)).performScrollTo().performClick()
        ui.onNodeWithText(text(R.string.ds_name_not_saved)).performScrollTo().assertExists()
        ui.runOnIdle { card = V1SettingsChip.NEARBY }
        ui.onNodeWithText(text(R.string.ds_save)).performScrollTo().performClick()
        ui.onNodeWithText(text(R.string.ds_not_saved)).performScrollTo().assertExists()
    }

    @Test fun halfASaveIsSaidAndCanBeTriedAgain() {
        names.state = names.state.copy(publicName = "Megan", nameSave = V1NameSave.HALF,
            notice = "Your device confirmed its saved name.")
        ui.setContent { MaterialTheme { names.Card(V1SettingsChip.NAME) } }
        ui.onNodeWithText(text(R.string.ds_name_half_saved)).performScrollTo().assertExists()
        ui.onNodeWithText("confirmed", substring = true).assertDoesNotExist()
        ui.onNodeWithText(text(R.string.ds_save_name)).performScrollTo().assertIsEnabled()
        ui.runOnIdle { names.state = names.state.copy(nameSave = V1NameSave.FAILED) }
        ui.onNodeWithText(text(R.string.ds_name_not_saved)).performScrollTo().assertExists()
    }

    @Test fun peopleNearbyHasNoSecondNameField() {
        ui.setContent { MaterialTheme { names.Card(V1SettingsChip.NEARBY) } }
        ui.onNode(hasSetTextAction()).assertDoesNotExist()
        ui.onNodeWithText("Discoverable").assertExists()
    }

    @Test fun theChatSaysTheNewNameAndWarnsWhenItLooksLikeAnotherContact() {
        ui.setContent { MaterialTheme { names.Messages(names.megan.key.key) } }
        ui.onNodeWithText("Board A is now Megan").performScrollTo().assertExists()
        ui.onAllNodesWithText("Not the device you know as", substring = true).fetchSemanticsNodes().let { assertEquals(0, it.size) }
    }

    @Test fun aLookalikeIsShownWithItsOldNameAndTheWarning() {
        ui.setContent { MaterialTheme { names.Messages(names.mallory.key.key) } }
        ui.onNodeWithText("Mallory (now Ana)").assertExists()
        ui.onNodeWithText("Mallory is now Ana").performScrollTo().assertExists()
        // In the title and under the line.
        assertEquals(2, ui.onAllNodesWithText(V1PeopleNearbyText.lookalike("Ana")).fetchSemanticsNodes().size)
    }

    @Test fun theChatListWarns() {
        ui.setContent { MaterialTheme { names.Messages(null) } }
        ui.onNodeWithText("Mallory (now Ana)").performScrollTo().assertExists()
        ui.onNodeWithText("Megan").performScrollTo().assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.lookalike("Ana")).performScrollTo().assertExists()
    }

    @Test fun contactsWarnToo() {
        val rows = V1ContactsRules.rows(names.contacts, names.chat.chats, emptyList(), names.prefs).first
        assertEquals(listOf("Ana"), rows.mapNotNull { it.lookalike })
        ui.setContent { MaterialTheme { V1ContactsScreen(rows, emptyList(), {}, {}) } }
        ui.onNodeWithText("Mallory (now Ana)").assertExists()
        ui.onNodeWithText(V1PeopleNearbyText.lookalike("Ana")).assertExists()
        names.prefs.setNickname(names.key(40), "Neighbour")
        assertTrue(V1ContactsRules.rows(names.contacts, names.chat.chats, emptyList(), names.prefs).first.all { it.lookalike == null })
    }
}

/** Three contacts (one renamed, one renamed to look like the third) and a device with two different stored names. */
internal class V1OneNameFixture {
    val calls = mutableListOf<String>()
    var accepts = true
    var state by mutableStateOf(BleConfigurationState(
        available = true, editorSessionId = 1, deviceName = "Camp", nameRevision = 1u,
        regionAvailable = true, regionSelectionId = 1, regionRevision = 1u,
        publicProfileAvailable = true, publicName = "Board A", publiclyDiscoverable = true, publicRevision = 3u))

    fun key(seed: Int) = ByteArray(32) { (seed + it).toByte() }
    private fun entry(seed: Int, text: String, vararg names: V1DirectNameLine) = V1DirectChatEntry(
        V1DirectConversation(seed % 8, CompanionDirectState.READY, 3uL, CompanionDirectBinding(key(seed), key(0x41))),
        listOf(V1DirectMessage(1u, false, text, null, 1_000L), V1DirectMessage(2u, false, "See you there.", null, 5_000L)),
        names = names.toList())

    val megan = entry(9, "At the trailhead now.", V1DirectNameLine("Board A", "Megan", 2_000L))
    val mallory = entry(40, "Which way did you go?", V1DirectNameLine("Mallory", "Ana", 2_000L, "Ana"))
    val ana = entry(80, "Camp is set up.")
    val chat = V1DirectChatState(available = true, chats = listOf(megan, mallory, ana))
    val contacts = listOf(
        MeshTrailContact(key(9), "Megan", 1_000L, MeshTrailContactSource.CODE, MeshTrailNameChange(listOf("Board A"), listOf(2_000L))),
        MeshTrailContact(key(40), "Ana", 1_000L, MeshTrailContactSource.CODE, MeshTrailNameChange(listOf("Mallory"), listOf(2_000L))),
        MeshTrailContact(key(80), "Ana", 1_000L, MeshTrailContactSource.CODE))
    val prefs = MemoryV1ContactPrefs()

    private fun session() = BleActiveSession(BleDiscoveredCompanion("opaque-a", "Trail-23ABCD"), 7L,
        CompanionStatusSnapshot(1, CompanionRadioState.UNKNOWN, CompanionGnssState.UNKNOWN,
            CompanionPowerState.UNKNOWN, CompanionPositionSharingState.STOPPED, 0),
        CompanionProtocolInfo(capabilities = 0),
        checkNotNull(GroupLocationSnapshot.authoritativeUnavailable(1, CompanionPositionSharingState.STOPPED)),
        configuration = state)

    private val controller = Proxy.newProxyInstance(TrailUiController::class.java.classLoader,
        arrayOf(TrailUiController::class.java)) { proxy, method, args ->
        when (method.name) {
            "getState" -> TrailAppUiState.BluetoothDevice(
                runtimeState = BleRuntimeState.Ready(session()),
                permissionState = NearbyDevicesPermissionState.GRANTED,
                permissionRequestInFlight = false,
                permissionWasDenied = false,
                authorizationState = DeviceAuthorizationUiState.None,
            )
            "savePersonName" -> { calls += "save ${args!![0]} ${args[1]}"; accepts }
            "writeDeviceName", "writePublicProfile" -> { calls += method.name; accepts }
            "equals" -> proxy === args?.get(0)
            "hashCode" -> System.identityHashCode(proxy)
            "toString" -> "TestController"
            else -> if (method.returnType == java.lang.Boolean.TYPE) false else null
        }
    } as TrailUiController

    @Composable
    fun Card(card: V1SettingsChip) = Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp)) {
        BleConfigurationPanel(session(), controller, settingsCard = card)
    }

    @Composable
    fun Messages(open: String?) = CompositionLocalProvider(
        LocalV1ContactBook provides MemoryV1ContactBook(contacts),
        LocalV1ContactPrefs provides prefs,
        LocalV1PhoneGps provides { _ -> V1PhoneGpsReading(V1PhoneGpsState.OFF) },
    ) {
        V1MessagesScreen("Device connected", {}, nowMillis = { 6_000L }, openRequest = if (open == null) 0 else 1,
            openTarget = open.orEmpty(), directChat = chat, onDirectAction = { true }, connected = true)
    }
}
