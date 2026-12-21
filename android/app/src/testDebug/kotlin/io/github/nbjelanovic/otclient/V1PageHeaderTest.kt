package io.github.nbjelanovic.otclient

import androidx.activity.ComponentActivity
import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.assertIsNotSelected
import androidx.compose.ui.test.isHeading
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.hasText
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** Visual Batch 2 (D-349): the shared page header with its back arrow, and the underlined page tabs. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w390dp-h844dp")
class V1PageHeaderTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()

    @Test fun theArrowSaysWhereItGoesAndGoesBack() {
        var backs = 0
        ui.setContent { TrailTheme { V1PageHeader("Settings", "Back to device", onBack = { backs++ }) } }
        ui.onNode(hasText("Settings") and isHeading()).assertExists()
        ui.onNodeWithContentDescription("Back to device").performClick()
        ui.runOnIdle { assertEquals(1, backs) }
    }

    @Test fun theTabsSelectOneAtATime() {
        var selected by mutableIntStateOf(0)
        ui.setContent {
            TrailTheme { Column { V1PageTabs(selected, listOf("This device", "This phone"), { selected = it }) } }
        }
        ui.onNodeWithText("This device").assertIsSelected()
        ui.onNodeWithText("This phone").assertIsNotSelected().performClick()
        ui.runOnIdle { assertEquals(1, selected) }
        ui.onNodeWithText("This phone").assertIsSelected()
    }
}
