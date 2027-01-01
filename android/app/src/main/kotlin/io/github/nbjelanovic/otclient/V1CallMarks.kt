package io.github.nbjelanovic.otclient

import android.content.Context
import android.content.SharedPreferences
import kotlinx.coroutines.flow.MutableStateFlow

/** Kept on this phone, so a hidden or answered call stays so after an app restart: a hash and the time, no name or text received. */
internal object V1CallMarks {
    private const val HIDDEN = "h "
    private const val ANSWER = "a "
    private const val SINCE = "since"
    private const val LIMIT = 300
    const val FILE = "v1-calls"
    val state = MutableStateFlow(V1CallMarkState())
    private var file: SharedPreferences? = null

    fun open(context: Context) {
        val prefs = context.applicationContext.getSharedPreferences("v1-calls", Context.MODE_PRIVATE)
        file = prefs
        val now = System.currentTimeMillis()
        // Never ahead of the phone's clock: one that was set back must not make new calls look old.
        val since = minOf(prefs.getLong(SINCE, now), now)
        if (since != prefs.getLong(SINCE, 0L)) prefs.edit().putLong(SINCE, since).apply()
        read(prefs)
    }

    fun hide(call: V1OpenCall) = write { call.ids.forEach { putBoolean(HIDDEN + it, true) } }
    fun answer(call: V1OpenCall, text: String) = write { putString(ANSWER + call.id, text) }

    private fun write(change: SharedPreferences.Editor.() -> Unit) {
        val prefs = file ?: return
        prefs.edit().also { editor ->
            val marks = prefs.all.keys.filter { it != SINCE }
            // The oldest go; each id ends with its message's time.
            if (marks.size >= LIMIT) marks.sortedBy { it.substringAfterLast('|').toLongOrNull() ?: 0L }.take(LIMIT / 3).forEach(editor::remove)
            editor.change()
        }.apply()
        read(prefs)
    }

    private fun read(prefs: SharedPreferences) {
        val all = prefs.all
        state.value = V1CallMarkState(
            all.keys.filter { it.startsWith(HIDDEN) }.mapTo(HashSet()) { it.removePrefix(HIDDEN) },
            all.filterKeys { it.startsWith(ANSWER) }.entries.associate { it.key.removePrefix(ANSWER) to it.value.toString() },
            minOf(prefs.getLong(SINCE, 0L), System.currentTimeMillis()))
    }
}
