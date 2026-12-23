package io.github.nbjelanovic.walklogger

import java.io.BufferedReader
import java.io.Closeable
import java.io.File
import java.io.FileOutputStream
import java.io.RandomAccessFile
import java.io.Writer
import java.time.Instant
import java.util.Locale

/** One GPS point. [utcMs] is the phone's own clock, the one MeshTrail and the PC comparison use. */
data class Fix(
    val utcMs: Long,
    val lat: Double,
    val lon: Double,
    val accM: Float?,
    val altM: Double?,
    val altAccM: Float?,
    val speedMps: Float?,
    val pressureHpa: Double?,
    val elevM: Double?,
    val mslM: Double? = null,
)

/**
 * The phone's clock at the moment of a fix that has just come in. Some GPS drivers give no usable time since start
 * (seen on the Android 11 emulator); then the moment it came in is the best there is.
 */
fun fixTime(nowMs: Long, nowNanos: Long, fixNanos: Long): Long {
    val age = (nowNanos - fixNanos) / 1_000_000
    return if (age in 0..60_000) nowMs - age else nowMs
}

/** What a row says about where in the walk it belongs. */
data class Place(val leg: String, val stop: Int?, val trees: String)

/**
 * The walk's CSV file. Every row goes to the system at once, so a crash of this app loses nothing that was logged;
 * [sync] every few seconds covers a crash of the phone.
 */
class WalkLog(val file: File) : Closeable {
    private val out: FileOutputStream
    private var last: Fix? = null

    init {
        val old = file.length()
        // After a crash the last row can be cut off. End it, so the next row starts on a line of its own.
        val cut = old > 0 && RandomAccessFile(file, "r").use { it.seek(old - 1); it.read() } != '\n'.code
        out = FileOutputStream(file, true)
        if (old == 0L) write(HEADER) else if (cut) write("")
    }

    fun fix(f: Fix, place: Place) {
        last = f
        row(f.utcMs, "fix", place, f, extras = arrayOf("", "", "", "", ""))
    }

    /** start, end, mark, leg, arrive, leave: with the last known point and its age. */
    fun event(kind: String, utcMs: Long, place: Place, note: String = "") =
        row(utcMs, kind, place, last, extras = arrayOf(age(utcMs), "", "", "", note), pointOnly = true)

    fun text(event: TextEvent, place: Place) = row(
        event.utcMs, "text", place, last, pointOnly = true,
        extras = arrayOf(age(event.utcMs), event.event, event.chat, event.number.toString(), ""),
    )

    fun sync() = out.fd.sync()

    override fun close() {
        out.fd.sync()
        out.close()
    }

    private fun age(utcMs: Long) = last?.let { (utcMs - it.utcMs).toString() }.orEmpty()

    private fun row(utcMs: Long, kind: String, place: Place, f: Fix?, extras: Array<String>, pointOnly: Boolean = false) {
        fun n(value: Number?, digits: Int) = if (value == null) "" else String.format(Locale.ROOT, "%.${digits}f", value.toDouble())
        val (age, event, chat, number, note) = extras
        val more = if (pointOnly) null else f
        write(
            listOf(
                utcMs.toString(), kind, n(f?.lat, 7), n(f?.lon, 7), n(f?.accM, 1), n(more?.altM, 1), n(more?.altAccM, 1),
                n(more?.speedMps, 2), n(more?.pressureHpa, 3), n(more?.elevM, 1), n(more?.mslM, 1), age, place.leg, place.stop?.toString().orEmpty(),
                place.trees, event, chat, number, note,
            ).joinToString(",") { quote(it) },
        )
    }

    private fun write(line: String) = out.write((line + "\n").toByteArray())

    companion object {
        const val HEADER = "utc_ms,kind,lat,lon,acc_m,alt_m,alt_acc_m,speed_mps,pressure_hpa,elev_m,msl_m,age_ms,leg,stop,trees,event,chat,n,note"

        fun quote(value: String): String {
            val line = value.replace(Regex("[\\r\\n]+"), " ")
            return if (line.any { it == ',' || it == '"' }) "\"" + line.replace("\"", "\"\"") + "\"" else line
        }

        fun split(line: String): List<String> {
            val out = mutableListOf(StringBuilder())
            var quoted = false
            var before = ' '
            for (c in line) {
                when {
                    c == '"' -> {
                        if (!quoted && before == '"') out.last().append('"') // "" inside quotes is one quote
                        quoted = !quoted
                    }
                    c == ',' && !quoted -> out += StringBuilder()
                    else -> out.last().append(c)
                }
                before = c
            }
            return out.map { it.toString() }
        }

        /** GPX of a finished walk: the track, and a waypoint for every mark, stop and text. */
        fun writeGpx(csv: File, gpx: File) {
            fun xml(s: String) = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("\"", "&quot;")
            fun rows(use: (List<String>) -> Unit) = csv.bufferedReader().use { r: BufferedReader ->
                r.lineSequence().drop(1).map(::split).filter { it.size == COLUMNS && it[0].toLongOrNull() != null && it[2].isNotEmpty() }.forEach(use)
            }
            fun Writer.point(tag: String, r: List<String>, name: String?) {
                write("<$tag lat=\"${r[2]}\" lon=\"${r[3]}\">")
                r[9].ifEmpty { r[5] }.let { if (it.isNotEmpty()) write("<ele>$it</ele>") }
                write("<time>${Instant.ofEpochMilli(r[0].toLong())}</time>")
                if (name != null) write("<name>${xml(name)}</name>")
                write("</$tag>\n")
            }
            gpx.bufferedWriter().use { w ->
                w.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"walk-logger\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n" +
                    "<metadata><desc>Heights are metres above the WGS84 ellipsoid, not above sea level.</desc></metadata>\n")
                rows { r ->
                    when (r[1]) {
                        "mark", "arrive" -> w.point("wpt", r, listOf(r[1], r[LEG], r[STOP], r[NOTE]).filter { it.isNotEmpty() }.joinToString(" "))
                        "text" -> w.point("wpt", r, "text ${r[EVENT]} ${r[CHAT]} ${r[NUMBER]}")
                    }
                }
                w.write("<trk><trkseg>\n")
                rows { r -> if (r[1] == "fix") w.point("trkpt", r, null) }
                w.write("</trkseg></trk>\n</gpx>\n")
            }
        }

        private val NAMES = HEADER.split(",")
        val COLUMNS = NAMES.size
        val LEG = NAMES.indexOf("leg")
        val STOP = NAMES.indexOf("stop")
        val TREES_BETWEEN = NAMES.indexOf("trees")
        private val EVENT = NAMES.indexOf("event")
        private val CHAT = NAMES.indexOf("chat")
        private val NUMBER = NAMES.indexOf("n")
        private val NOTE = NAMES.indexOf("note")
    }
}
