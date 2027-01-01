package io.github.nbjelanovic.otclient

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** I-635, D-557: which calls are open on this phone, one test per rule. */
class V1CallsTest {
    private val lines = mutableListOf<V1CallLine>()
    private var marks = V1CallMarkState()
    private fun says(who: String?, text: String, seen: Boolean = true, goes: Boolean = true) {
        val n = lines.size + 1
        lines += V1CallLine("$n", who, who.orEmpty(), text, n * 1_000L, seen, goes)
    }
    private fun open() = V1Calls.of(lines, marks)
    private fun answer(text: String) {
        marks = marks.copy(answers = marks.answers + (open().last { !it.own }.id to text))
        says(null, text)
    }

    @Test fun wordsNeverCloseOrCalmACall() {
        says("Megan", V1Calls.CALL)
        says("Luke", V1Calls.ON_MY_WAY)
        var call = open().single()
        assertEquals("Luke" to V1Calls.ON_MY_WAY, call.words)
        assertFalse(call.calm)
        assertFalse(call.saysOk)
        // Also her own: it may have been written before the call.
        for (text in listOf(V1Calls.OK, V1Calls.MISTAKE)) {
            says("Megan", text)
            says("Luke", "Where are you?")
            call = open().single()
            assertEquals("Megan" to text, call.words)
            assertTrue(call.saysOk)
            assertFalse(call.calm)
        }
    }

    @Test fun anOrdinaryTextIsNotShownAsAnAnswer() {
        says("Luke", V1Calls.ON_MY_WAY)
        says("Megan", V1Calls.CALL)
        says("Luke", "I'm okay")
        assertNull(open().single().words)
    }

    @Test fun thisPhonesOwnAnswerCalmsItHereOnlyWhenItWasGivenToTheCallAndGoes() {
        says("Megan", V1Calls.CALL)
        says(null, V1Calls.ON_MY_WAY)
        assertFalse(open().single().calm, "typed, not given as the answer")
        lines.removeAt(1)
        answer("Where are you?")
        assertFalse(open().single().calm)
        assertEquals(null to "Where are you?", open().single().words)
        answer(V1Calls.HELP_COMES)
        assertTrue(open().single().calm)
        // Deleted before it left, or given up: nobody is on the way.
        val sent = lines.removeAt(2)
        assertFalse(open().single().calm)
        lines += V1CallLine(sent.id, null, "", sent.text, sent.atMillis, goes = false)
        assertFalse(open().single().calm)
    }

    @Test fun aSecondCallOfTheSamePersonIsRedAgain() {
        says("Megan", V1Calls.CALL)
        answer(V1Calls.ON_MY_WAY)
        assertTrue(open().single().calm)
        says("Megan", V1Calls.CALL)
        val again = open().single()
        assertFalse(again.calm)
        assertEquals(listOf("1", "3"), again.ids)
        marks = marks.copy(hidden = again.ids.toSet())
        assertTrue(open().isEmpty())
        says("Megan", V1Calls.CALL)
        assertEquals("4", open().single().id)
    }

    @Test fun withTwoCallsOpenSomebodyElsesWordsBelongToNeither() {
        says("Megan", V1Calls.CALL)
        says("Owen", V1Calls.CALL)
        says("Luke", V1Calls.ON_MY_WAY)
        says("Owen", V1Calls.OK)
        assertEquals(listOf(null, "Owen" to V1Calls.OK), open().map { it.words })
        // This phone's own call counts too.
        lines.clear()
        says(null, V1Calls.CALL)
        says("Megan", V1Calls.CALL)
        says("Luke", V1Calls.ON_MY_WAY)
        assertEquals(listOf(null, null), open().map { it.words })
        assertEquals(listOf(true, false), open().map { it.own })
    }

    @Test fun theOwnCallIsOpenUntilThisPhoneSaysImOk() {
        says(null, V1Calls.CALL)
        assertTrue(open().single().own)
        says("Luke", V1Calls.ON_MY_WAY)
        assertEquals("Luke" to V1Calls.ON_MY_WAY, open().single().words)
        says(null, V1Calls.OK, goes = false)
        assertEquals(1, open().size, "it never left")
        says(null, V1Calls.MISTAKE)
        assertTrue(open().isEmpty())
        says(null, V1Calls.CALL)
        assertEquals(1, open().size)
    }

    @Test fun callsFromBeforeThisVersionAreOpenOnlyWhileUnread() {
        says("Megan", V1Calls.CALL)
        says("Owen", V1Calls.CALL, seen = false)
        says(null, V1Calls.CALL)
        marks = marks.copy(since = 10_000L)
        assertEquals(listOf("Owen"), open().map { it.name })
    }

    @Test fun redOnesComeFirstAndTheOldestOfThem() {
        says("Megan", V1Calls.CALL)
        answer(V1Calls.ON_MY_WAY)
        says("Owen", V1Calls.CALL)
        says("Hannah", V1Calls.CALL)
        assertEquals(listOf("Owen", "Hannah", "Megan"), open().map { it.name })
    }
}
