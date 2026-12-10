package io.github.nbjelanovic.otclient

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.LooperMode

/** D-276: the chat's pause line. Host Compose only, not a phone check. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
class V1SendPauseNoticeTest {
    private val compose = createComposeRule()
    @get:Rule val composeHost = withRobolectricComposeHost(compose)

    @Test fun pausedChatSaysWhyAndTryAgainSendsTheNewestUnansweredText() {
        var pause by mutableStateOf(V1SendPauseState())
        val tried = mutableListOf<String>()
        compose.setContent { MaterialTheme { V1SendPauseNotice(pause, enabled = true) { tried += it } } }
        compose.onNodeWithTag(V1_SEND_PAUSE_TAG).assertDoesNotExist()

        pause = V1SendPauseState(paused = true, retryText = "At the trailhead")
        compose.onNodeWithText("Messages aren't getting through. Sending is paused.").assertIsDisplayed()
        compose.onNodeWithText("Need assistance and the other quick statuses still send.").assertIsDisplayed()
        compose.onNodeWithText("Try again").performClick()
        assertEquals(listOf("At the trailhead"), tried)

        pause = pause.copy(trying = true)
        compose.onNodeWithText("Trying again…").assertIsDisplayed()
        compose.onNodeWithText("Try again").assertDoesNotExist()
    }
}
