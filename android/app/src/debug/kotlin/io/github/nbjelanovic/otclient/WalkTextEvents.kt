package io.github.nbjelanovic.otclient

import android.content.Context
import android.content.Intent

internal const val WALK_LOGGER_PACKAGE = "io.github.nbjelanovic.walklogger"
internal const val WALK_TEXT_EVENT = "$WALK_LOGGER_PACKAGE.TEXT_EVENT"
internal const val WALK_TEXT_PERMISSION = "$WALK_LOGGER_PACKAGE.permission.TEXT_EVENT"

/** The walk logger's text events (tools/walk-logger/README.md): only to that app, and only if it has our signature. */
internal fun Context.textEventListener(): ((V1TextEvent, Boolean, Int, Long) -> Unit)? = { event, group, number, at ->
    sendBroadcast(
        Intent(WALK_TEXT_EVENT).setPackage(WALK_LOGGER_PACKAGE)
            .putExtra("v", 1)
            .putExtra("event", event.name.lowercase(java.util.Locale.ROOT))
            .putExtra("chat", if (group) "group" else "direct")
            .putExtra("n", number)
            .putExtra("utc_ms", at),
        WALK_TEXT_PERMISSION,
    )
}
