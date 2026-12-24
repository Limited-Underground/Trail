package io.github.nbjelanovic.walklogger

import android.content.Intent

/**
 * "A MeshTrail text was sent, accepted, delivered or received." Sent by MeshTrail's debug build only.
 * There is nothing here about what the text said or who it was for, and anything else in the message is ignored.
 */
data class TextEvent(val event: String, val chat: String, val number: Int, val utcMs: Long) {
    companion object {
        const val ACTION = "io.github.nbjelanovic.walklogger.TEXT_EVENT"
        const val PERMISSION = "io.github.nbjelanovic.walklogger.permission.TEXT_EVENT"
        private val EVENTS = setOf("sent", "accepted", "delivered", "received")
        private val CHATS = setOf("direct", "group")
        private const val MAX_CLOCK_GAP_MS = 10 * 60 * 1000L

        fun from(intent: Intent, nowMs: Long): TextEvent? {
            if (intent.action != ACTION) return null
            return from(
                intent.getIntExtra("v", 0), intent.getStringExtra("event"), intent.getStringExtra("chat"),
                intent.getIntExtra("n", 0), intent.getLongExtra("utc_ms", 0), nowMs,
            )
        }

        /** Null for anything unknown. A time far from now is replaced by now. */
        fun from(version: Int, event: String?, chat: String?, number: Int, utcMs: Long, nowMs: Long): TextEvent? {
            if (version != 1 || event !in EVENTS || chat !in CHATS || number < 1) return null
            return TextEvent(event!!, chat!!, number, if (kotlin.math.abs(utcMs - nowMs) <= MAX_CLOCK_GAP_MS) utcMs else nowMs)
        }
    }
}
