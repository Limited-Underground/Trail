package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionLocationOperation
import io.github.nbjelanovic.otprotocol.CompanionLocationOperation.REQUEST
import io.github.nbjelanovic.otprotocol.CompanionLocationOperation.SHARE_OFF
import io.github.nbjelanovic.otprotocol.CompanionLocationOperation.SHARE_ON
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** Review of #454: off always wins over a later Request; a Share on tapped since wins over a retried off. */
class V1LocationTapsTest {
    private var now = 10_000L
    private val taps = V1LocationTaps { now }
    private val chat = V1LocationKey(LocationAudienceKind.DIRECT, 7)
    private val answers = mutableListOf<Pair<String, CompanionLocationStatus?>>()
    private fun tap(name: String): (CompanionLocationStatus?) -> Unit = { answers += name to it }

    private fun takeOperation(): CompanionLocationOperation? = taps.take()?.second?.operation

    @Test fun aRequestNeverReplacesAWaitingStop() {
        taps.queue(chat, SHARE_OFF, tap("off"))
        taps.queue(chat, REQUEST, tap("request"))
        // The Request is answered "not sent"; the Stop still goes.
        assertEquals<List<Pair<String, CompanionLocationStatus?>>>(listOf("request" to null), answers)
        assertEquals(SHARE_OFF, takeOperation())
        assertNull(takeOperation())
    }

    @Test fun aRequestNeverReplacesAWaitingShareOnButAnotherRequestDoes() {
        taps.queue(chat, SHARE_ON, tap("on"))
        taps.queue(chat, REQUEST, tap("request"))
        assertEquals(SHARE_ON, takeOperation())
        taps.queue(chat, REQUEST, tap("first"))
        taps.queue(chat, REQUEST, tap("second"))
        val (_, waiting) = checkNotNull(taps.take())
        waiting.result(CompanionLocationStatus.OK)
        assertEquals("second" to CompanionLocationStatus.OK, answers.last())
    }

    @Test fun stopAlwaysReplacesAndShareOnReplacesStop() {
        taps.queue(chat, SHARE_ON, tap("on"))
        taps.queue(chat, SHARE_OFF, tap("off"))
        assertEquals(SHARE_OFF, takeOperation())
        taps.queue(chat, SHARE_OFF, tap("off"))
        taps.queue(chat, SHARE_ON, tap("on again"))
        assertEquals(SHARE_ON, takeOperation())
    }

    @Test fun aRetriedStopWaitsItsTurnAndBeatsARequestButNotAShareOn() {
        taps.queue(chat, SHARE_OFF, tap("off"))
        val (key, off) = checkNotNull(taps.take())
        // While the off was out, a Request was tapped; the off had no answer, so it goes again and the Request gives way.
        taps.queue(chat, REQUEST, tap("request"))
        taps.again(key, off)
        assertEquals<List<Pair<String, CompanionLocationStatus?>>>(listOf("request" to null), answers)
        assertFalse(taps.ready(), "it waits 2 s, so a failing write never loops")
        now += LOCATION_OFF_RETRY_MS
        assertTrue(taps.ready())
        val (_, retried) = checkNotNull(taps.take())
        assertEquals(SHARE_OFF, retried.operation)
        // Share on tapped while the retried off was out: the off is not sent again.
        taps.queue(chat, SHARE_ON, tap("on"))
        taps.again(key, retried)
        assertEquals(SHARE_ON, takeOperation())
        assertTrue(taps.isEmpty)
    }

    @Test fun aLostLinkAnswersEveryWaitingTapNotSent() {
        taps.queue(chat, SHARE_ON, tap("on"))
        taps.queue(V1LocationKey(LocationAudienceKind.GROUP, 9), SHARE_OFF, tap("off"))
        taps.clear()
        assertEquals<List<Pair<String, CompanionLocationStatus?>>>(listOf("on" to null, "off" to null), answers)
        assertTrue(taps.isEmpty)
    }
}
