package io.github.nbjelanovic.otclient

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** D-350: the compass's arithmetic, on the host. */
class V1CompassRulesTest {
    private val here = V1PhonePosition(45.0, 19.0)
    private fun at(lat: Double, lon: Double) = checkNotNull(GroupLocationCoordinate.create((lat * 1e7).toInt(), (lon * 1e7).toInt()))

    @Test fun theArrowIsTheBearingSeenFromTheWayYouFace() {
        assertEquals(45f, V1CompassRules.relative(45.0, 0f), 0.01f)
        assertEquals(0f, V1CompassRules.relative(45.0, 45f), 0.01f)
        // Facing northeast, something due north is ahead and to the left.
        assertEquals(315f, V1CompassRules.relative(0.0, 45f), 0.01f)
        assertEquals(20f, V1CompassRules.relative(10.0, 350f), 0.01f)
    }

    @Test fun eightWaysClockwiseFromAhead() {
        assertEquals(0, V1CompassRules.eighth(0.0))
        assertEquals(0, V1CompassRules.eighth(22.4))
        assertEquals(1, V1CompassRules.eighth(22.5))
        assertEquals(2, V1CompassRules.eighth(90.0))
        assertEquals(4, V1CompassRules.eighth(180.0))
        assertEquals(7, V1CompassRules.eighth(337.4))
        assertEquals(0, V1CompassRules.eighth(359.9))
        assertEquals(7, V1CompassRules.eighth(-30.0))
    }

    @Test fun smoothingAndTheArrowGoTheShortWayThroughNorth() {
        assertEquals(10f, V1CompassRules.smooth(null, 370f, 0.3f), 0.01f)
        // From 350 toward 10 is 20 degrees clockwise, not 340 back.
        assertEquals(356f, V1CompassRules.smooth(350f, 10f, 0.3f), 0.01f)
        assertEquals(4f, V1CompassRules.smooth(10f, 350f, 0.3f), 0.01f)
        assertEquals(10f, V1CompassRules.smooth(350f, 10f, 1f), 0.01f)
        // The drawn angle keeps counting past 360 instead of jumping back.
        assertEquals(370f, V1CompassRules.unwrap(350f, 10f), 0.01f)
        assertEquals(-10f, V1CompassRules.unwrap(10f, 350f), 0.01f)
        assertEquals(725f, V1CompassRules.unwrap(720f, 5f), 0.01f)
    }

    @Test fun towardGivesBearingAndDistanceButNothingWithin20m() {
        val (bearing, meters) = checkNotNull(V1CompassRules.toward(here, at(45.01, 19.0)))
        assertEquals(0.0, bearing, 0.5)
        assertTrue(meters in 1_100.0..1_120.0)
        val east = checkNotNull(V1CompassRules.toward(here, at(45.0, 19.01)))
        assertEquals(90.0, east.first, 0.5)
        assertNull(V1CompassRules.toward(here, at(45.0001, 19.0)))
    }
}
