package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull

/** I-343: the words and the one next step on the location controls. */
class V1LocationShareRulesTest {
    private val all = V1PhoneLocationAccess(precise = true, allTheTime = true, gpsOn = true, backgroundConnection = true)
    private fun status(sharing: V1MySharing, phoneNeeded: Boolean = false, peer: Boolean = false, out: Boolean = false) =
        V1LocationScopeStatus(sharing, phoneNeeded, peer, peer && !out, out)

    @Test fun theLineSaysWhereThePositionComesFrom() {
        assertEquals(R.string.location_mine_unknown, V1LocationShareRules.mine(status(V1MySharing.UNKNOWN)))
        assertEquals(R.string.location_mine_off, V1LocationShareRules.mine(status(V1MySharing.OFF)))
        assertEquals(R.string.location_mine_device_gps, V1LocationShareRules.mine(status(V1MySharing.DEVICE_GPS)))
        assertEquals(R.string.location_mine_phone_gps, V1LocationShareRules.mine(status(V1MySharing.PHONE_GPS)))
        assertEquals(R.string.location_mine_no_fix, V1LocationShareRules.mine(status(V1MySharing.NO_FIX)))
    }

    @Test fun thePhoneIsAskedForOneThingAtATimeAndOnlyWhenTheDeviceNeedsIt() {
        val needed = status(V1MySharing.NO_FIX, phoneNeeded = true)
        val none = V1PhoneLocationAccess(precise = false, allTheTime = false, gpsOn = false, backgroundConnection = false)
        // The device has its own fix, or sharing is off: nothing is asked.
        assertEquals(V1PhoneLocationStep.NONE, V1LocationShareRules.step(status(V1MySharing.DEVICE_GPS), none))
        assertEquals(V1PhoneLocationStep.NONE, V1LocationShareRules.step(status(V1MySharing.OFF, phoneNeeded = true), none))
        assertEquals(V1PhoneLocationStep.ALLOW_PRECISE, V1LocationShareRules.step(needed, none))
        assertEquals(V1PhoneLocationStep.TURN_ON_GPS, V1LocationShareRules.step(needed, none.copy(precise = true)))
        assertEquals(V1PhoneLocationStep.ALLOW_ALL_THE_TIME,
            V1LocationShareRules.step(needed, none.copy(precise = true, gpsOn = true)))
        assertEquals(V1PhoneLocationStep.BACKGROUND_CONNECTION,
            V1LocationShareRules.step(needed, all.copy(backgroundConnection = false)))
        assertEquals(V1PhoneLocationStep.NONE, V1LocationShareRules.step(needed, all))
    }

    @Test fun aRefusalSaysWhy() {
        assertNull(V1LocationShareRules.shareResult(CompanionLocationStatus.OK))
        assertEquals(R.string.location_share_refused, V1LocationShareRules.shareResult(CompanionLocationStatus.DENIED))
        assertEquals(R.string.location_share_failed, V1LocationShareRules.shareResult(CompanionLocationStatus.UNAVAILABLE))
        assertEquals(R.string.location_share_failed, V1LocationShareRules.shareResult(null))
        val peer = status(V1MySharing.OFF, peer = true, out = true)
        assertEquals(R.string.location_request_sent, V1LocationShareRules.requestResult(CompanionLocationStatus.OK, peer))
        assertEquals(R.string.location_request_too_soon,
            V1LocationShareRules.requestResult(CompanionLocationStatus.DENIED, peer))
        assertEquals(R.string.location_request_not_sharing,
            V1LocationShareRules.requestResult(CompanionLocationStatus.DENIED, status(V1MySharing.OFF)))
        assertEquals(R.string.location_request_failed, V1LocationShareRules.requestResult(null, peer))
    }

    @Test
    fun aRequiredGroupsMemberIsToldToLeaveInsteadOfStopping() {
        // D-393 (I-500): Required is rule 2; Off (0) and Preferred (1) keep Stop sharing. D-395: the administrator is
        // told to end the group.
        assertEquals(R.string.location_group_requires_sharing, V1LocationShareRules.groupStopNote(2, false))
        assertEquals(R.string.location_group_requires_sharing, V1LocationShareRules.groupStopNote(2, null))
        assertEquals(R.string.location_group_requires_sharing_admin, V1LocationShareRules.groupStopNote(2, true))
        assertNull(V1LocationShareRules.groupStopNote(1, true))
        assertNull(V1LocationShareRules.groupStopNote(1, false))
        assertNull(V1LocationShareRules.groupStopNote(0, false))
    }
}
