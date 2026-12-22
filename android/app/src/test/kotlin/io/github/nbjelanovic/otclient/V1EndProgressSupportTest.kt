package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply
import io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus
import io.github.nbjelanovic.otprotocol.CompanionFeature
import kotlin.test.Test
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/**
 * I-158: firmware without OT-0584 refuses Group Delivery number 0 at the write, which drops the link. Only a device
 * that names feature bit 15 in its version-check answer is asked how far an end went.
 */
class V1EndProgressSupportTest {
    private fun answer(features: ULong) =
        V1DeviceCompatibility.from(CompanionCompatibilityReply(CompanionCompatibilityStatus.OK, 1, 1, features))

    @Test fun aDeviceThatNamesBit15IsAsked() {
        assertTrue(answer(CompanionFeature.ALL).readsEndProgress)
    }

    @Test fun aDeviceThatAnswersWithoutBit15IsNotAsked() {
        assertFalse(answer(CompanionFeature.BEFORE_VERSION_CHECK).readsEndProgress)
        // Everything it did name still works.
        assertTrue(answer(CompanionFeature.BEFORE_VERSION_CHECK).has(CompanionFeature.REQUEST_LOCATION))
    }

    @Test fun aDeviceFromBeforeTheVersionCheckIsNotAsked() {
        assertFalse(V1DeviceCompatibility.OLDER_DEVICE.readsEndProgress)
        assertTrue(V1DeviceCompatibility.OLDER_DEVICE.has(CompanionFeature.GROUP_MESSAGES))
    }

    @Test fun nothingIsAskedWhileTheCheckIsRunningOrAnUpdateIsNeeded() {
        assertFalse(V1DeviceCompatibility.CHECKING.readsEndProgress)
        assertFalse(V1DeviceCompatibility(V1CompatibilityVerdict.DEVICE_UPDATE_NEEDED).readsEndProgress)
    }
}
