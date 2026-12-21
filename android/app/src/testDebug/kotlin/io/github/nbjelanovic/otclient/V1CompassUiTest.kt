package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Column
import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-350: the arrow's spoken label, the heading readout and the calibration hint. Host Compose only. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1CompassUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)

    private val phone = V1PhonePosition(45.0, 19.0)
    // About 790 m northeast.
    private val ana = checkNotNull(GroupLocationCoordinate.create(450_050_000, 190_071_000))
    private val nearby = checkNotNull(GroupLocationCoordinate.create(450_000_500, 190_000_000))

    private fun show(heading: V1Heading?, coordinate: GroupLocationCoordinate?, name: String?, position: V1PhonePosition? = phone) {
        ui.setContent {
            MaterialTheme {
                Column {
                    V1PersonCompass(heading, position, coordinate, name)
                    V1HeadingReadout(heading)
                }
            }
        }
    }

    @Test fun facingNorthAnaIsAheadAndToTheRight() {
        show(V1Heading(0f, needsCalibration = false), ana, "Ana")
        ui.onNodeWithContentDescription("Ana is ahead and to the right, 790 m").assertExists()
        ui.onNodeWithText("Facing N 0°").assertExists()
        ui.onNodeWithText("Compass may be off. Move your phone in a figure-eight.").assertDoesNotExist()
    }

    @Test fun facingEastSheIsToTheLeftAndTheHintShowsWhenUncalibrated() {
        show(V1Heading(135f, needsCalibration = true), ana, null)
        ui.onNodeWithContentDescription("They are to the left, 790 m").assertExists()
        ui.onNodeWithText("Facing SE 135°").assertExists()
        ui.onNodeWithText("Compass may be off. Move your phone in a figure-eight.").assertExists()
    }

    @Test fun noArrowWithoutAHeadingAPhonePositionOrWithin20m() {
        show(null, ana, "Ana")
        ui.onNodeWithContentDescription("Ana", substring = true).assertDoesNotExist()
        ui.onNodeWithText("Facing", substring = true).assertDoesNotExist()
    }

    @Test fun noArrowWithoutThePhonesPosition() {
        show(V1Heading(0f, false), ana, "Ana", position = null)
        ui.onNodeWithContentDescription("Ana", substring = true).assertDoesNotExist()
    }

    @Test fun noArrowWithin20m() {
        show(V1Heading(0f, false), nearby, "Ana")
        ui.onNodeWithContentDescription("Ana", substring = true).assertDoesNotExist()
    }
}
