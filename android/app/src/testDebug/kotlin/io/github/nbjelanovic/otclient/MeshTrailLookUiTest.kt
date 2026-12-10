package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.compose.foundation.layout.Column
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
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextInput
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-274: "Choose how MeshTrail looks" on first open, Settings › This app › Look, applied at once. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class MeshTrailLookUiTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()

    private val preferences get() = AppDisplayPreferences(ApplicationProvider.getApplicationContext())

    @Before fun freshPhone() {
        ApplicationProvider.getApplicationContext<android.content.Context>()
            .getSharedPreferences("v1-app-settings", android.content.Context.MODE_PRIVATE).edit().clear().commit()
        setTestPhoneBluetoothOn()
    }

    private fun app(choice: MeshTrailLookChoice) {
        ui.setContent {
            CompositionLocalProvider(LocalLookChoice provides choice) {
                TrailTheme(choice.look) { TrailApp(P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())))) }
            }
        }
        ui.mainClock.advanceTimeBy(2_000)
    }

    @Test fun firstOpenAsksOnceWithDarkSelected() {
        assertEquals(MeshTrailLook.DARK, preferences.look())
        assertFalse(preferences.lookChosen())
        val choice = MeshTrailLookChoice(preferences)
        app(choice)
        ui.onNodeWithText("Choose how MeshTrail looks").assertExists()
        ui.onNodeWithText("Easy on the eyes, good at night.").assertExists()
        ui.onNodeWithText("You can change this later in Settings.").assertExists()
        ui.onNodeWithText("Dark", useUnmergedTree = true).assertExists()
        // Nothing else of the app yet.
        ui.onNodeWithText("Messages").assertDoesNotExist()
        ui.onNodeWithText("Light").performClick()
        ui.onNodeWithText("Continue").performScrollTo().performClick()
        ui.waitForIdle()
        assertEquals(MeshTrailLook.LIGHT, choice.look)
        assertTrue(choice.chosen)
        assertEquals(MeshTrailLook.LIGHT, preferences.look())
        assertTrue(preferences.lookChosen())
        ui.onNodeWithText("Choose how MeshTrail looks").assertDoesNotExist()
    }

    @Test fun continueWithoutChangingKeepsDark() {
        val choice = MeshTrailLookChoice(preferences)
        app(choice)
        ui.onNodeWithText("Continue").performScrollTo().performClick()
        ui.waitForIdle()
        assertEquals(MeshTrailLook.DARK, preferences.look())
        assertTrue(preferences.lookChosen())
    }

    @Test fun aChosenLookIsNotAskedAgain() {
        assertTrue(preferences.setLook(MeshTrailLook.LIGHT))
        app(MeshTrailLookChoice(preferences))
        ui.onNodeWithText("Choose how MeshTrail looks").assertDoesNotExist()
    }

    @Test fun switchingTheLookKeepsTypedTextAndAppliesAtOnce() {
        assertTrue(preferences.setLook(MeshTrailLook.DARK))
        val choice = MeshTrailLookChoice(preferences)
        var shownPrimary by mutableStateOf<androidx.compose.ui.graphics.Color?>(null)
        ui.setContent {
            CompositionLocalProvider(LocalLookChoice provides choice) {
                TrailTheme(choice.look) {
                    shownPrimary = MaterialTheme.colorScheme.primary
                    Column {
                        var text by rememberSaveable { mutableStateOf("") }
                        OutlinedTextField(text, { text = it }, Modifier.testTag("box"))
                        LookSetting(choice)
                        Text(choice.look.storedValue)
                    }
                }
            }
        }
        ui.onNodeWithTag("box").performTextInput("On my way")
        ui.onNodeWithText("Light").performClick()
        ui.waitForIdle()
        assertEquals(MeshTrailLook.LIGHT, choice.look)
        assertEquals(MeshTrailPalette.light.primary, shownPrimary)
        ui.onNodeWithTag("box").assertTextContains("On my way")
        assertEquals(MeshTrailLook.LIGHT, preferences.look())
        ui.onNodeWithText("Dark").performClick()
        ui.waitForIdle()
        assertEquals(MeshTrailPalette.dark.primary, shownPrimary)
        ui.onNodeWithTag("box").assertTextContains("On my way")
    }
}
