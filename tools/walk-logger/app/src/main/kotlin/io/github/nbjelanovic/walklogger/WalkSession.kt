package io.github.nbjelanovic.walklogger

import java.io.Closeable

val LEGS = listOf("House", "Back", "Valley", "Front")
val TREES = listOf("open", "some", "dense")

/** What the screen shows. */
data class Status(
    val startedMs: Long,
    val points: Int = 0,
    val accM: Float? = null,
    val lastFixMs: Long? = null,
    val textsSent: Int = 0,
    val textEvents: Int = 0,
    val marks: Int = 0,
    val leg: String = LEGS.first(),
    val stop: Int? = null,
    val trees: String = "",
    val barometer: Boolean = false,
    val file: String = "",
    val problem: String? = null,
)

/** One walk, without anything of Android in it. Used from one thread only. */
class WalkSession(private val log: WalkLog, startedMs: Long, barometer: Boolean, before: Before? = null) : Closeable {
    /** Where an interrupted walk was, read from its own file. */
    class Before(val place: Place, val stopsDone: Map<String, Int>, val marks: Int)

    private val stopsDone = before?.stopsDone.orEmpty().toMutableMap()
    var status = Status(startedMs, barometer = barometer, file = log.file.name).let {
        if (before == null) it else it.copy(leg = before.place.leg, stop = before.place.stop, trees = before.place.trees, marks = before.marks)
    }
        private set
    private val heights = HeightFilter()
    private var lastSyncMs = startedMs
    private val place get() = Place(status.leg, status.stop, status.trees)

    init {
        log.event(
            "start", startedMs, place,
            (if (before != null) "resumed after an interruption; " else "") +
                "heights: metres above the WGS84 ellipsoid; barometer: ${if (barometer) "yes" else "no"}",
        )
    }

    fun fix(raw: Fix) {
        log.fix(raw.copy(elevM = heights.add(raw.utcMs, raw.altM, raw.altAccM, raw.pressureHpa)), place)
        status = status.copy(points = status.points + 1, accM = raw.accM, lastFixMs = raw.utcMs)
        if (raw.utcMs - lastSyncMs !in 0 until SYNC_MS) {
            lastSyncMs = raw.utcMs
            log.sync()
        }
    }

    fun text(event: TextEvent) {
        log.text(event, place)
        status = status.copy(textEvents = status.textEvents + 1, textsSent = status.textsSent + if (event.event == "sent") 1 else 0)
    }

    fun mark(nowMs: Long, note: String) {
        status = status.copy(marks = status.marks + 1)
        log.event("mark", nowMs, place, "M${status.marks} ${note.trim()}".trim())
    }

    fun leg(nowMs: Long, leg: String) {
        if (leg !in LEGS || leg == status.leg) return
        leave(nowMs)
        status = status.copy(leg = leg)
        log.event("leg", nowMs, place)
    }

    fun trees(trees: String) {
        if (trees in TREES) status = status.copy(trees = trees)
    }

    fun arrive(nowMs: Long) {
        if (status.stop != null) return
        val number = (stopsDone[status.leg] ?: 0) + 1
        stopsDone[status.leg] = number
        status = status.copy(stop = number)
        log.event("arrive", nowMs, place)
    }

    fun leave(nowMs: Long) {
        if (status.stop == null) return
        log.event("leave", nowMs, place)
        status = status.copy(stop = null)
    }

    fun problem(text: String?) {
        status = status.copy(problem = text)
    }

    fun end(nowMs: Long) {
        leave(nowMs)
        log.event("end", nowMs, place)
        close()
    }

    override fun close() = log.close()

    companion object {
        private const val SYNC_MS = 10_000L

        fun before(lines: Sequence<String>): Before {
            val stops = mutableMapOf<String, Int>()
            var place = Place(LEGS.first(), null, "")
            var marks = 0
            for (r in lines.map(WalkLog::split)) {
                if (r.size != WalkLog.COLUMNS || r[11] !in LEGS) continue // the header, or a row cut off by the crash
                val stop = r[12].toIntOrNull()
                if (r[1] == "arrive" && stop != null) stops[r[11]] = stop
                if (r[1] == "mark") marks++
                place = Place(r[11], if (r[1] == "leave") null else stop, r[13])
            }
            return Before(place, stops, marks)
        }
    }
}
