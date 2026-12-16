package io.github.nbjelanovic.otclient

import kotlin.test.assertEquals
import org.junit.Test

class V1TextLimitTest {
    @Test
    fun theBoxStopsAtTheDevicesLimit() {
        // I-395 (2026-12-16 bench): the box took 180 bytes of an 86-byte message.
        assertEquals(86, V1TextLimit.DIRECT)
        val long = "a".repeat(180)
        assertEquals("a".repeat(86), V1TextLimit.cap(long, V1TextLimit.DIRECT))
        assertEquals("short", V1TextLimit.cap("short", V1TextLimit.DIRECT))
        // Cut at the last whole character: "č" is 2 bytes, an emoji 4 (a surrogate pair).
        assertEquals("aaač", V1TextLimit.cap("aaačč", 5))
        assertEquals("ab", V1TextLimit.cap("ab\uD83D\uDE00", 5))
        assertEquals("ab\uD83D\uDE00", V1TextLimit.cap("ab\uD83D\uDE00c", 6))
        assertEquals(80, V1TextLimit.cap("x".repeat(200), V1TextLimit.GROUP).length)
    }
}
