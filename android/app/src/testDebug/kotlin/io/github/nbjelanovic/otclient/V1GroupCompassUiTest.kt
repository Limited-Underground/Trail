package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Column
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.onNodeWithContentDescription
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** D-350: Where people are points toward each member it can, with one heading readout. Host Compose only. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], qualifiers = "w360dp-h800dp-port")
class V1GroupCompassUiTest {
    private val ui = createComposeRule()
    @get:Rule val host = withRobolectricComposeHost(ui)

    private fun at(latE7: Int, lonE7: Int) = checkNotNull(GroupLocationPosition.available(
        GroupPositionState.CURRENT, checkNotNull(GroupLocationCoordinate.create(latE7, lonE7)), 60, 5))

    // The phone is at 45 N 19 E. Luka about 790 m northeast, Ben a few metres away, Mia not shared.
    private val snapshot = checkNotNull(GroupLocationSnapshot.create(
        GroupLocationProvenance.DEVICE_AUTHORITATIVE_SNAPSHOT, 1, CompanionPositionSharingState.ACTIVE,
        GroupLocationPosition.unavailable(), listOf(
            checkNotNull(GroupLocationPeer.create("Luka", at(450_050_000, 190_071_000))),
            checkNotNull(GroupLocationPeer.create("Ben", at(450_000_500, 190_000_000))),
            checkNotNull(GroupLocationPeer.create("Mia", GroupLocationPosition.unavailable())),
        )))

    private fun show(heading: V1Heading?) {
        ui.setContent {
            CompositionLocalProvider(
                LocalV1PhoneGps provides { _ -> V1PhoneGpsReading(V1PhoneGpsState.READY, V1PhonePosition(45.0, 19.0)) },
                LocalV1Heading provides { _ -> heading },
            ) { MaterialTheme { Column { V1GroupWhereContent(snapshot, "Nobody yet") } } }
        }
    }

    @Test fun anArrowForEachMemberFarEnoughAwayAndOneReadout() {
        show(V1Heading(90f, needsCalibration = false))
        // Facing east, Luka to the northeast is ahead and to the left.
        ui.onNodeWithContentDescription("Luka is ahead and to the left, 790 m").assertExists()
        ui.onNodeWithContentDescription("Ben", substring = true).assertDoesNotExist()
        ui.onNodeWithContentDescription("Mia", substring = true).assertDoesNotExist()
        ui.onAllNodesWithText("Facing E 90°").assertCountEquals(1)
    }

    @Test fun noArrowsOrReadoutWithoutACompass() {
        show(null)
        ui.onNodeWithContentDescription("Luka", substring = true).assertDoesNotExist()
        ui.onAllNodesWithText("Facing", substring = true).assertCountEquals(0)
    }
}
