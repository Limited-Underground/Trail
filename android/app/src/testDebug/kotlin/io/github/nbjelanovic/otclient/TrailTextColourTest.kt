package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.activity.ComponentActivity
import androidx.compose.material3.LocalContentColor
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.text.TextLayoutResult
import androidx.test.core.app.ApplicationProvider
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/**
 * I-429: every text the app draws takes its colour from the theme, a surface or the screen itself,
 * never from Compose's default (black, unreadable on Dark). Outside the theme this test sets a
 * colour no screen uses; a Text that falls through to it has no colour of its own.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp")
class TrailTextColourTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()

    private val context get() = ApplicationProvider.getApplicationContext<Context>()
    private val noColour = Color(0xFFFF00FF)

    @Before fun freshPhone() {
        context.getSharedPreferences("v1-app-settings", Context.MODE_PRIVATE).edit().clear().commit()
        setTestPhoneBluetoothOn()
    }

    @After fun noOpenRequest() { V1ConversationOpenRequests.consume() }

    private fun app(choice: MeshTrailLookChoice) {
        ui.setContent {
            CompositionLocalProvider(LocalContentColor provides noColour, LocalLookChoice provides choice) {
                TrailTheme(choice.look) { TrailApp(P1UiController(p1BluetoothState(BleRuntimeState.Ready(p1Session())))) }
            }
        }
        ui.mainClock.advanceTimeBy(2_000)
    }

    /** Every text on screen with the colour it is drawn in. */
    private fun drawnTexts(): List<Pair<String, Color>> =
        ui.onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult), useUnmergedTree = true)
            .fetchSemanticsNodes().flatMap { node ->
                val layouts = mutableListOf<TextLayoutResult>()
                node.config[SemanticsActions.GetTextLayoutResult].action?.invoke(layouts)
                layouts.map { it.layoutInput.text.text to it.layoutInput.style.color }
            }

    private fun assertEveryTextHasAColour(screen: String) {
        val texts = drawnTexts()
        assertTrue("$screen: no text found", texts.isNotEmpty())
        val uncoloured = texts.filter { it.second == noColour }.map { it.first }
        assertEquals("$screen: text with no colour of its own", emptyList<String>(), uncoloured)
    }

    private fun checkTheTabs(look: String) {
        assertEveryTextHasAColour("$look strip and Messages")
        for (tab in listOf("Group", "Device")) {
            if (ui.onAllNodesWithText(tab).fetchSemanticsNodes().isEmpty()) continue
            ui.onAllNodesWithText(tab)[0].performClick()
            ui.mainClock.advanceTimeBy(1_000)
            assertEveryTextHasAColour("$look $tab")
        }
    }

    @Test fun theFirstLaunchLookChooserDrawsEveryTextInAThemeColour() {
        app(MeshTrailLookChoice(AppDisplayPreferences(context), freshInstall = true))
        ui.onNodeWithText("Choose how MeshTrail looks").assertExists()
        val texts = drawnTexts().toMap()
        // The two named in I-429 draw in the Dark background's text colour.
        val onBackground = MeshTrailPalette.scheme(MeshTrailLook.DARK).onBackground
        assertEquals(onBackground, texts.getValue("Choose how MeshTrail looks"))
        assertEquals(onBackground, texts.getValue("Easy on the eyes, good at night."))
        assertEveryTextHasAColour("Look chooser")
    }

    @Test fun theStripAndTabsDrawEveryTextInAThemeColourOnDark() {
        app(MeshTrailLookChoice(AppDisplayPreferences(context), freshInstall = true))
        ui.onNodeWithText("Continue").performScrollTo().performClick()
        ui.mainClock.advanceTimeBy(1_000)
        checkTheTabs("Dark")
    }

    @Test fun theStripAndTabsDrawEveryTextInAThemeColourOnLight() {
        val choice = MeshTrailLookChoice(AppDisplayPreferences(context), freshInstall = true)
        choice.select(MeshTrailLook.LIGHT)
        app(choice)
        checkTheTabs("Light")
    }
}
