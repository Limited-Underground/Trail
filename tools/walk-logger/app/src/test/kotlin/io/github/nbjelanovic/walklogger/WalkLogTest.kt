package io.github.nbjelanovic.walklogger

import java.io.File
import javax.xml.parsers.DocumentBuilderFactory
import kotlin.math.abs
import kotlin.random.Random
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

class WalkLogTest {
    private val csv = File.createTempFile("walk", ".csv").apply { deleteOnExit() }
    private val columns = WalkLog.HEADER.split(",")
    private fun rows() = csv.readLines().drop(1).map { columns.zip(WalkLog.split(it)).toMap() }
    private fun fix(t: Long, alt: Double? = 200.0, hpa: Double? = null) = Fix(t, 1.5, -2.25, 4f, alt, 5f, 1.2f, hpa, null)
    private fun session(t: Long = 1000) = WalkSession(WalkLog(csv), t, barometer = false)

    @Test fun `every row is in the file before the walk ends`() {
        val s = session()
        s.fix(fix(2000))
        s.text(TextEvent("sent", "direct", 7, 2500))
        assertEquals(listOf("start", "fix", "text"), rows().map { it["kind"] })
        val text = rows().last()
        assertEquals(listOf("2500", "1.5000000", "-2.2500000", "500", "sent", "direct", "7"),
            listOf("utc_ms", "lat", "lon", "age_ms", "event", "chat", "n").map { text[it] })
        s.end(3000)
    }

    @Test fun `stops are numbered per leg and closed when the leg changes`() {
        val s = session()
        s.arrive(2000); s.arrive(2100); s.leave(3000)
        s.trees("dense"); s.leg(4000, "Back"); s.arrive(5000); s.leave(6000); s.arrive(7000)
        s.leg(8000, "Valley"); s.arrive(9000); s.end(9500)
        assertEquals(
            listOf("start Home ", "arrive Home 1", "leave Home 1", "leg Back ", "arrive Back 1", "leave Back 1", "arrive Back 2",
                "leave Back 2", "leg Valley ", "arrive Valley 1", "leave Valley 1", "end Valley "),
            rows().map { "${it["kind"]} ${it["leg"]} ${it["stop"]}" },
        )
        assertEquals("dense", rows().last()["trees"])
    }

    @Test fun `a walk cut off in the middle of a row goes on in the same file and place`() {
        session().apply { leg(1200, "Back"); arrive(1300); leave(1400); trees("some"); arrive(1500); mark(1600, ""); fix(fix(2000)); close() }
        csv.appendText("17000,fi")
        val s = WalkSession(WalkLog(csv), 9000, barometer = true, csv.useLines { WalkSession.before(it) })
        assertEquals(listOf("Back", 2, "some", 1, 1, 1000L), s.status.run { listOf(leg, stop, trees, marks, points, startedMs) })
        s.leave(9100); s.arrive(9500); s.end(9900)
        val good = rows().filter { it.size == columns.size }.drop(7)
        assertEquals(listOf("start 2", "leave 2", "arrive 3", "leave 3", "end "), good.map { "${it["kind"]} ${it["stop"]}" })
        assertTrue(good[0]["note"]!!.startsWith("resumed"))
    }

    @Test fun `notes with commas, quotes and line breaks stay in their column`() {
        val s = session()
        s.mark(2000, "\"crest\", top\nwet")
        assertEquals("M1 \"crest\", top wet", rows().last()["note"])
        listOf("\"a\"", "a\"", ",", "\"\"", "").forEach { assertEquals(listOf("x", it, "y"), WalkLog.split("x,${WalkLog.quote(it)},y")) }
    }

    @Test fun `gpx holds the track and a waypoint for marks, stops and texts`() {
        val s = session()
        s.fix(fix(2000)); s.fix(fix(4000)); s.mark(4100, "a<b & c"); s.arrive(4200); s.text(TextEvent("delivered", "group", 1, 4300)); s.end(5000)
        val gpx = File(csv.path + ".gpx").apply { deleteOnExit() }
        WalkLog.writeGpx(csv, gpx)
        val doc = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(gpx)
        assertEquals(2, doc.getElementsByTagName("trkpt").length)
        assertEquals(listOf("mark Home M1 a<b & c", "arrive Home 1", "text delivered group 1"),
            (0 until 3).map { doc.getElementsByTagName("name").item(it).textContent })
        assertEquals("1970-01-01T00:00:02Z", doc.getElementsByTagName("trkpt").item(0).lastChild.textContent)
    }

    @Test fun `numbers use a point whatever the phone's language`() {
        val before = java.util.Locale.getDefault()
        try {
            java.util.Locale.setDefault(java.util.Locale.GERMANY)
            session().fix(fix(2000))
        } finally {
            java.util.Locale.setDefault(before)
        }
        assertEquals("1.5000000", rows().last()["lat"])
    }

    @Test fun `a fix with a nonsense age counts as just now`() {
        assertEquals(9_700, fixTime(10_000, 5_000_000_000, 4_700_000_000))
        assertEquals(10_000, fixTime(10_000, 5_000_000_000, 1_798_055_000_000_000_000))
        assertEquals(10_000, fixTime(10_000, 500_000_000_000, 0))
    }

    @Test fun `only known text events are taken`() {
        fun from(v: Int = 1, e: String? = "sent", c: String? = "direct", n: Int = 1, t: Long = 1_000_000) = TextEvent.from(v, e, c, n, t, 1_000_500)
        assertEquals(TextEvent("sent", "direct", 1, 1_000_000), from())
        listOf(from(v = 2), from(e = "read"), from(e = null), from(c = "Board A"), from(c = null), from(n = 0)).forEach { assertNull(it) }
        assertEquals(1_000_500, from(t = 0)!!.utcMs)
    }

    @Test fun `barometer height follows a small hill that GPS height hides`() {
        val random = Random(1)
        fun hill(i: Int) = if (i in 300..600) 10.0 * (1 - abs(i - 450) / 150.0) else 0.0
        val filter = HeightFilter()
        val raw = mutableListOf<Double>(); val steady = mutableListOf<Double>()
        for (i in 0 until 1200) {
            val gps = 200 + hill(i) + random.nextDouble(-8.0, 8.0)
            val hpa = 1013.25 * Math.pow(1 - (150 + hill(i)) / 44330.0, 1 / 0.190295) + i * 0.0002 // slow weather change
            val h = filter.add(i * 2000L, gps, 5f, hpa)!!
            if (i > 200) { raw += abs(gps - 200 - hill(i)); steady += abs(h - 200 - hill(i)) }
        }
        assertTrue(steady.max() < 2.5, "worst ${steady.max()} m")
        assertTrue(steady.average() < raw.average() / 3)
    }

    @Test fun `without a barometer the height is still steadier than GPS`() {
        val random = Random(2)
        val filter = HeightFilter()
        val out = (0 until 300).map { filter.add(it * 2000L, 200 + random.nextDouble(-8.0, 8.0), 5f, null)!! }.drop(30)
        assertTrue(out.map { abs(it - 200) }.average() < 2.0)
        assertNull(HeightFilter().add(0, null, null, null))
    }
}
