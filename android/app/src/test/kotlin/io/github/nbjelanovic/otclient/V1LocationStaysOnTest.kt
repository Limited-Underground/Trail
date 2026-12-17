package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionLocationFlags
import io.github.nbjelanovic.otprotocol.CompanionLocationOperation
import io.github.nbjelanovic.otprotocol.CompanionLocationReply
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** I-343: the phone's side of location that stays on (D-286 to D-291). */
class V1LocationStaysOnTest {
    private var now = 1_000_000L
    private val model = V1LocationStaysOn { now }.apply { rounds = true }
    private val chat = V1LocationKey(LocationAudienceKind.DIRECT, 7)
    private val group = V1LocationKey(LocationAudienceKind.GROUP, 9)
    private val scopes = listOf(chat, group)

    private fun reply(operation: CompanionLocationOperation, flags: Int,
        status: CompanionLocationStatus = CompanionLocationStatus.OK) =
        CompanionLocationReply(operation, status, 7uL, 1uL, 0uL, flags)

    @Test fun sharingStateComesFromTheDevicesAnswerNotFromTheApp() {
        assertEquals(V1MySharing.UNKNOWN, model.status(chat).sharing)
        model.answered(chat, reply(CompanionLocationOperation.STATE, 0))
        assertEquals(V1MySharing.OFF, model.status(chat).sharing)
        assertFalse(model.status(chat).on)
        model.answered(chat, reply(CompanionLocationOperation.STATE,
            CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX))
        assertEquals(V1MySharing.DEVICE_GPS, model.status(chat).sharing)
        assertFalse(model.status(chat).phoneNeeded)
        model.answered(chat, reply(CompanionLocationOperation.STATE,
            CompanionLocationFlags.SHARING or CompanionLocationFlags.PHONE_FIX))
        assertEquals(V1MySharing.PHONE_GPS, model.status(chat).sharing)
        assertTrue(model.status(chat).phoneNeeded)
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        assertEquals(V1MySharing.NO_FIX, model.status(chat).sharing)
        // A missing answer changes nothing; Stop acts at once on this side.
        model.answered(chat, null)
        assertEquals(V1MySharing.NO_FIX, model.status(chat).sharing)
        model.turnedOff(chat)
        assertEquals(V1MySharing.OFF, model.status(chat).sharing)
        assertFalse(model.phoneWanted)
    }

    @Test fun thePhoneGpsIsWantedOnlyWhileTheDeviceSharesAndHasNoFixOfItsOwn() {
        assertFalse(model.phoneWanted)
        model.answered(group, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        assertTrue(model.phoneWanted)
        // Any answer carries the device's own GPS; a Phone position answer names no scope.
        model.answered(null, reply(CompanionLocationOperation.PHONE_POSITION, CompanionLocationFlags.BOARD_FIX))
        assertFalse(model.phoneWanted)
        model.answered(null, reply(CompanionLocationOperation.PHONE_POSITION, CompanionLocationFlags.PHONE_FIX))
        assertTrue(model.phoneWanted)
        // A Phone position answer says where every shared chat's and group's position now comes from.
        assertEquals(V1MySharing.PHONE_GPS, model.status(group).sharing)
        model.answered(group, reply(CompanionLocationOperation.SHARE_OFF, 0))
        assertFalse(model.phoneWanted)
    }

    @Test fun aFreshPhoneFixGoesAtMostEveryFiveSecondsAndNeverStale() {
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        model.next(scopes); model.next(scopes)  // the first round of state reads
        assertNull(model.next(scopes))
        // Not wanted, out of range, stale: ignored.
        model.phoneFix(91.0, 0.0, now - 10)
        model.phoneFix(1.0, 1.0, now - PHONE_FIX_FRESH_MS)
        assertNull(model.next(scopes))
        model.phoneFix(33.45126, -112.07414, now - 100)
        val sent = assertIs<V1LocationStaysOn.Work.Phone>(model.next(scopes)).fix
        assertEquals(334513, sent.latitudeE4)
        assertEquals(-1120741, sent.longitudeE4)
        assertEquals(100L, sent.ageMs)
        // The same fix never goes twice; a newer one waits out the 5 s.
        assertNull(model.next(scopes))
        now += 1_000
        model.phoneFix(33.0, -112.0, now - 10)
        assertNull(model.next(scopes))
        now += PHONE_POSITION_EVERY_MS
        model.phoneFix(33.0, -112.0, now - 5)
        assertIs<V1LocationStaysOn.Work.Phone>(model.next(scopes))
        // The device got a fix of its own: the phone's fix is dropped.
        model.answered(chat, reply(CompanionLocationOperation.STATE,
            CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX))
        now += PHONE_POSITION_EVERY_MS
        model.phoneFix(32.0, -112.0, now - 5)
        assertNull(model.next(scopes))
    }

    @Test fun everyChatAndGroupIsReadEveryHalfMinuteAndAScreenAsksSooner() {
        assertTrue(model.due(scopes))
        assertEquals(V1LocationStaysOn.Work.State(chat), model.next(scopes))
        assertEquals(V1LocationStaysOn.Work.State(group), model.next(scopes))
        assertFalse(model.due(scopes))
        model.refresh(group)
        assertTrue(model.due(scopes))
        assertEquals(V1LocationStaysOn.Work.State(group), model.next(scopes))
        now += LOCATION_STATE_EVERY_MS - 1
        assertNull(model.next(scopes))
        now += 1
        assertEquals(V1LocationStaysOn.Work.State(chat), model.next(scopes))
        // A chat or group that is gone is forgotten.
        model.answered(group, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        assertEquals(V1LocationStaysOn.Work.State(group), model.next(scopes))
        model.next(listOf(chat))
        assertEquals(V1MySharing.UNKNOWN, model.status(group).sharing)
        // Without the phone's GPS feed (no service), only a screen asks.
        val quiet = V1LocationStaysOn { now }
        assertFalse(quiet.due(scopes))
        quiet.refresh(chat)
        assertEquals(V1LocationStaysOn.Work.State(chat), quiet.next(scopes))
        assertNull(quiet.next(scopes))
    }

    @Test fun requestLocationShowsOnlyWhileTheyShareAndOnceAMinute() {
        model.answered(chat, reply(CompanionLocationOperation.STATE, 0))
        assertFalse(model.status(chat).peerShares)
        assertFalse(model.status(chat).canRequest)
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.PEER_SHARES))
        assertTrue(model.status(chat).canRequest)
        model.answered(chat, reply(CompanionLocationOperation.REQUEST, CompanionLocationFlags.PEER_SHARES))
        assertFalse(model.status(chat).canRequest)
        assertTrue(model.status(chat).requestOut)
        now += LOCATION_REQUEST_AGAIN_MS - 1
        assertFalse(model.status(chat).canRequest)
        now += 1
        assertTrue(model.status(chat).canRequest)
        // The device's own 60 s flag counts too.
        model.answered(chat, reply(CompanionLocationOperation.STATE,
            CompanionLocationFlags.PEER_SHARES or CompanionLocationFlags.REQUEST_OUT))
        assertFalse(model.status(chat).canRequest)
        // Groups never offer it (D-291).
        model.answered(group, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.PEER_SHARES))
        assertFalse(model.status(group).peerShares)
        assertFalse(model.status(group).canRequest)
    }

    @Test fun aRequestTheOtherDeviceCouldNotAnswerSaysSo() {
        // I-412 (2026-12-17 bench): Request location got no answer and no word: the other device had no fresh fix.
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.PEER_SHARES))
        assertFalse(model.status(chat).peerNoFix)
        model.answered(chat, reply(CompanionLocationOperation.STATE,
            CompanionLocationFlags.PEER_SHARES or CompanionLocationFlags.PEER_NO_FIX))
        assertTrue(model.status(chat).peerNoFix)
        // The device clears it (a position came, or 60 s went by).
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.PEER_SHARES))
        assertFalse(model.status(chat).peerNoFix)
        // Groups never have it.
        model.answered(group, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.PEER_NO_FIX))
        assertFalse(model.status(group).peerNoFix)
    }

    @Test fun aChatOrGroupThatWentAwayNeverKeepsThePhoneGpsOn() {
        model.answered(group, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        assertTrue(model.phoneWanted)
        model.retain(listOf(chat))
        assertFalse(model.phoneWanted)
        assertEquals(V1MySharing.UNKNOWN, model.status(group).sharing)
    }

    @Test fun aLateAnswerNeverShowsSharingOnAfterStop() {
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        model.turnedOff(chat)
        // A Share on or State answered before the off went still says "sharing": shown off, no GPS.
        model.answered(chat, reply(CompanionLocationOperation.SHARE_ON, CompanionLocationFlags.SHARING))
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        assertEquals(V1MySharing.OFF, model.status(chat).sharing)
        assertFalse(model.phoneWanted)
        // The device could not store the off yet: still off here.
        model.answered(chat, reply(CompanionLocationOperation.SHARE_OFF, CompanionLocationFlags.SHARING,
            CompanionLocationStatus.UNAVAILABLE))
        assertEquals(V1MySharing.OFF, model.status(chat).sharing)
        model.answered(chat, reply(CompanionLocationOperation.SHARE_OFF, 0))
        // Taken; a new Share on counts as the device says.
        model.turnedOn(chat)
        model.answered(chat, reply(CompanionLocationOperation.SHARE_ON, CompanionLocationFlags.SHARING))
        assertEquals(V1MySharing.NO_FIX, model.status(chat).sharing)
    }

    @Test fun aRefusedStopShowsWhatTheDeviceSaysAndReadsItAgain() {
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        model.next(scopes); model.next(scopes)
        model.turnedOff(chat)
        model.answered(chat, reply(CompanionLocationOperation.SHARE_OFF, CompanionLocationFlags.SHARING,
            CompanionLocationStatus.DENIED))
        // The device's word, not a masked "off", and its state is asked again at once.
        assertEquals(V1MySharing.NO_FIX, model.status(chat).sharing)
        assertEquals(V1LocationStaysOn.Work.State(chat), model.next(scopes))
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        assertEquals(V1MySharing.NO_FIX, model.status(chat).sharing)
    }

    @Test fun aLostLinkForgetsEverythingTheDeviceSaid() {
        model.answered(chat, reply(CompanionLocationOperation.STATE, CompanionLocationFlags.SHARING))
        model.phoneFix(1.0, 1.0, now - 1)
        model.reset()
        assertEquals(V1MySharing.UNKNOWN, model.status(chat).sharing)
        assertFalse(model.phoneWanted)
        assertEquals(V1LocationStaysOn.Work.State(chat), model.next(scopes))
    }

    @Test fun pinsAgeByTheDevicesWordAndItsTimes() {
        val stale = CompanionDirectConfigurationCodec.PIN_STALE_SECONDS.toLong()
        val gone = CompanionDirectConfigurationCodec.PIN_REMOVE_SECONDS.toLong()
        assertEquals(750L, stale)
        assertEquals(1200L, gone)
        val pin = V1DirectPeerLocation(1, 1, 600, 0L, 1uL, currentAtRead = true)
        assertFalse(pin.stale(0L))
        // The old app limits (150 s old, gone at 240 s) no longer apply.
        assertFalse(pin.gone(0L))
        assertTrue(pin.stale((stale - 600) * 1_000))
        assertFalse(pin.gone((gone - 600 - 1) * 1_000))
        assertTrue(pin.gone((gone - 600) * 1_000))
        // The device said it is old: old at once.
        assertTrue(V1DirectPeerLocation(1, 1, 30, 0L, 1uL, currentAtRead = false).stale(0L))
    }
}
