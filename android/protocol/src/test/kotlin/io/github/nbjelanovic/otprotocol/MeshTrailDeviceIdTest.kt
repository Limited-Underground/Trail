package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** D-271: the 80-bit Device ID against the independently generated vectors. */
class MeshTrailDeviceIdTest {
    @Test
    fun matchesTheSharedVectors() {
        val stream = assertNotNull(javaClass.getResourceAsStream("/meshtrail_device_id_v1.tsv"))
        val rows = stream.bufferedReader().readLines().filter { it.isNotBlank() && !it.startsWith("#") }
        assertTrue(rows.size >= 5)
        for (line in rows) {
            val (hex, id) = line.split('\t')
            val key = hex.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
            assertEquals(id, MeshTrailDeviceId.of(key), hex)
            assertTrue(Regex("[0-9A-HJKMNP-TV-Z]{4}( [0-9A-HJKMNP-TV-Z]{4}){3}").matches(id))
        }
    }

    @Test
    fun refusesWrongKeys() {
        assertNull(MeshTrailDeviceId.of(ByteArray(32)))
        assertNull(MeshTrailDeviceId.of(ByteArray(31) { 1 }))
        assertNull(MeshTrailDeviceId.of(ByteArray(33) { 1 }))
    }
}
