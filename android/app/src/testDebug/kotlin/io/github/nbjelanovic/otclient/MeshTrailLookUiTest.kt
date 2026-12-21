package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.activity.ComponentActivity
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.assertTextContains
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import androidx.test.core.app.ApplicationProvider
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-274 / D-339: Dark by default, Settings › This app › Look, applied at once. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class MeshTrailLookUiTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()

    private val context get() = ApplicationProvider.getApplicationContext<Context>()
    private val preferences get() = AppDisplayPreferences(context)

    @Before fun freshPhone() {
        context.getSharedPreferences("v1-app-settings", Context.MODE_PRIVATE).edit().clear().commit()
        setTestPhoneBluetoothOn()
    }

    @After fun noOpenRequest() { V1ConversationOpenRequests.consume() }

    private fun app(choice: MeshTrailLookChoice) {
        ui.setContent {
            CompositionLocalProvider(LocalLookChoice provides choice) {
                TrailTheme(choice.look) { TrailApp(P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())))) }
            }
        }
        ui.mainClock.advanceTimeBy(2_000)
    }

    // D-339 item 1.1: no "Choose how MeshTrail looks"; a new install opens on the logo in Dark.
    @Test fun aNewInstallOpensInDarkWithNoChooser() {
        assertEquals(MeshTrailLook.DARK, preferences.look())
        val choice = MeshTrailLookChoice(preferences)
        app(choice)
        assertEquals(MeshTrailLook.DARK, choice.look)
        ui.onNodeWithText("Choose how MeshTrail looks").assertDoesNotExist()
        assertTrue(ui.onAllNodesWithText("Messages").fetchSemanticsNodes().isNotEmpty())
    }

    @Test fun lightChosenInSettingsSurvivesARestart() {
        MeshTrailLookChoice(preferences).select(MeshTrailLook.LIGHT)
        assertEquals(MeshTrailLook.LIGHT, MeshTrailLookChoice(AppDisplayPreferences(context)).look)
    }

    @Test fun aFailedSaveAppliesForTheSessionAndSaysSo() {
        val store = object : LookStore {
            override fun look() = MeshTrailLook.DARK
            override fun setLook(look: MeshTrailLook) = false
        }
        val choice = MeshTrailLookChoice(store)
        choice.select(MeshTrailLook.LIGHT)
        assertTrue(choice.saveFailed)
        assertEquals("the look still applies for this session", MeshTrailLook.LIGHT, choice.look)
        assertEquals(MeshTrailLook.DARK, MeshTrailLookChoice(store).look)  // next launch
    }

    @Test fun switchingTheLookKeepsTypedTextAndScrollPlaceAndAppliesAtOnce() {
        assertTrue(preferences.setLook(MeshTrailLook.DARK))
        val choice = MeshTrailLookChoice(preferences)
        var shownPrimary by mutableStateOf<androidx.compose.ui.graphics.Color?>(null)
        // The scroll state is remembered inside the composition, as in a screen, so a remount
        // on switching the look would lose it (and fail this test).
        var scroll: androidx.compose.foundation.ScrollState? = null
        ui.setContent {
            CompositionLocalProvider(LocalLookChoice provides choice) {
                TrailTheme(choice.look) {
                    shownPrimary = MaterialTheme.colorScheme.primary
                    Column {
                        var text by rememberSaveable { mutableStateOf("") }
                        OutlinedTextField(text, { text = it }, Modifier.testTag("box"))
                        LookSetting(choice)
                        val state = rememberScrollState()
                        scroll = state
                        Column(Modifier.height(200.dp).verticalScroll(state)) {
                            repeat(60) { Text("Row $it") }
                        }
                    }
                }
            }
        }
        ui.onNodeWithTag("box").performTextInput("On my way")
        val before = scroll!!
        runBlocking { before.scrollTo(600) }
        ui.waitForIdle()
        val place = before.value
        assertTrue(place > 0)
        ui.onNodeWithText("Light").performClick()
        ui.waitForIdle()
        assertEquals(MeshTrailLook.LIGHT, choice.look)
        assertEquals(MeshTrailPalette.light.primary, shownPrimary)
        ui.onNodeWithTag("box").assertTextContains("On my way")
        assertTrue(scroll === before)  // the same remembered state: no remount
        assertEquals(place, scroll!!.value)
        assertEquals(MeshTrailLook.LIGHT, preferences.look())
        ui.onNodeWithText("Dark").performClick()
        ui.waitForIdle()
        assertEquals(MeshTrailPalette.dark.primary, shownPrimary)
        ui.onNodeWithTag("box").assertTextContains("On my way")
        assertTrue(scroll === before)
        assertEquals(place, scroll!!.value)
    }

    @Test fun theNeedAssistanceAlertFollowsTheLook() {
        assertTrue(preferences.setLook(MeshTrailLook.LIGHT))
        val content = V1NeedAssistanceAlert.Content("Bench Required", "Member 2", "group:2a",
            System.currentTimeMillis() - 60_000L, "t", 7)
        val light = Robolectric.buildActivity(V1NeedAssistanceAlertActivity::class.java,
            V1NeedAssistanceAlert.intent(context, content)).setup().get()
        assertTrue(WindowCompat.getInsetsController(light.window, light.window.decorView).isAppearanceLightStatusBars)
        assertTrue(preferences.setLook(MeshTrailLook.DARK))
        val dark = Robolectric.buildActivity(V1NeedAssistanceAlertActivity::class.java,
            V1NeedAssistanceAlert.intent(context, content)).setup().get()
        assertFalse(WindowCompat.getInsetsController(dark.window, dark.window.decorView).isAppearanceLightStatusBars)
    }
}
