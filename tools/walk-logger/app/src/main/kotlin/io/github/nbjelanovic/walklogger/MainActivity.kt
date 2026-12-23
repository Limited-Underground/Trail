package io.github.nbjelanovic.walklogger

import android.Manifest
import android.annotation.SuppressLint
import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.drawable.Icon
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.view.View
import android.view.WindowInsets
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.RadioButton
import android.widget.RadioGroup
import android.widget.ScrollView
import android.widget.TextView

/** One screen: a big Start / Stop button, what is being recorded, and what the walker can note. English only, test use. */
@SuppressLint("SetTextI18n")
class MainActivity : Activity() {
    private lateinit var main: Button
    private lateinit var info: TextView
    private lateinit var walk: LinearLayout
    private lateinit var pin: Button
    private lateinit var radio: LinearLayout
    private lateinit var stop: Button
    private lateinit var mark: Button
    private lateinit var note: EditText
    private lateinit var legs: RadioGroup
    private lateinit var trees: RadioGroup
    private val clock = Handler(Looper.getMainLooper())
    private var resumed = false
    private var canPin = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val pad = dp(16)
        main = button(24f, 96) { if (RecorderService.status == null) begin() else askToStop() }
        info = TextView(this).apply { textSize = 17f; setPadding(0, pad, 0, pad) }
        legs = choice(LEGS, RecorderService.LEG)
        trees = choice(TREES, RecorderService.TREE)
        stop = button(20f, 72) {
            RecorderService.send(this, if (RecorderService.status?.stop == null) RecorderService.ARRIVE else RecorderService.LEAVE)
            showSoon()
        }
        note = EditText(this).apply { hint = "Short note for the mark (optional)"; inputType = InputType.TYPE_CLASS_TEXT; maxLines = 1 }
        mark = button(20f, 72) { RecorderService.send(this, RecorderService.MARK, note.text.toString()); note.text.clear(); showSoon() }
        mark.text = "Mark with this note"
        radio = column(label("Trees between me and home"), trees, stop, note, mark)
        val more = button(15f, 48) { radio.visibility = if (radio.visibility == View.GONE) View.VISIBLE else View.GONE }
        more.text = "Radio test buttons"
        radio.visibility = View.GONE
        walk = column(label("Which way"), legs, label("Mark this place, then stand still"), *places(), more, radio)
        pin = button(17f, 56) { askForIcon() }
        pin.text = "Add to home screen"
        val all = column(main, info, pin, walk).apply { setPadding(pad, pad, pad, pad) }
        setContentView(ScrollView(this).apply {
            addView(all)
            setOnApplyWindowInsetsListener { v, insets ->
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    val b = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime())
                    v.setPadding(b.left, b.top, b.right, b.bottom)
                }
                insets
            }
        })
    }

    override fun onResume() {
        super.onResume()
        resumed = true
        canPin = shortcuts().let { m -> m.isRequestPinShortcutSupported && m.pinnedShortcuts.none { it.id == PIN_ID } }
        if (RecorderService.interrupted(this) && allowed()) RecorderService.send(this, RecorderService.START)
        tick()
    }

    override fun onPause() {
        resumed = false
        clock.removeCallbacksAndMessages(null)
        super.onPause()
    }

    private fun tick() {
        if (!resumed) return
        show(RecorderService.status)
        clock.postDelayed(::tick, 1000)
    }

    /** The press is recorded on another thread; show its result without waiting for the next second. */
    private fun showSoon() {
        clock.postDelayed({ show(RecorderService.status) }, 150)
    }

    private fun show(s: Status?) {
        main.say(if (s == null) "Start" else "Stop")
        walk.visibility = if (s == null) View.GONE else View.VISIBLE
        pin.visibility = if (s == null && canPin) View.VISIBLE else View.GONE
        if (s == null) {
            info.say(listOfNotNull(
                RecorderService.lastResult,
                if (!allowed()) "Needs precise location, while using the app." else "Not recording.",
                "Files stay on this phone. This app has no internet access.",
            ).joinToString("\n"))
            return
        }
        val now = System.currentTimeMillis()
        val seconds = (now - s.startedMs) / 1000
        val age = s.lastFixMs?.let { (now - it) / 1000 }
        info.say(listOfNotNull(
            s.problem?.let { "PROBLEM: $it" },
            "Time: %d:%02d:%02d".format(seconds / 3600, seconds / 60 % 60, seconds % 60),
            "Points: ${s.points}",
            when {
                age == null -> "GPS: waiting for the first position"
                age > 15 -> "PROBLEM: no GPS position for $age s"
                else -> "GPS: within ${s.accM?.let { "%.0f m".format(it) } ?: "unknown"}"
            },
            "Barometer: ${if (s.barometer) "yes" else "no, GPS height only"}",
            "MeshTrail texts sent: ${s.textsSent} (events: ${s.textEvents})".takeIf { s.textEvents > 0 },
            "Marks: ${s.marks}",
            s.lastMark?.let {
                val left = (s.lastMarkMs + STAND_MS - now + 999) / 1000
                if (left > 0) "$it: STAND STILL, $left s" else "$it: done, walk on"
            },
            s.file,
        ).joinToString("\n"))
        stop.say(if (s.stop == null) "At stop" else "Leave ${s.leg} ${s.stop}")
        legs.pick(LEGS.indexOf(s.leg))
        trees.pick(TREES.indexOf(s.trees))
    }

    /** Only when something changed, so that the screen can settle and a screen reader does not start over. */
    private fun TextView.say(value: String) {
        if (text.toString() != value) text = value
    }

    private fun RadioGroup.pick(index: Int) {
        val id = getChildAt(index)?.id ?: View.NO_ID
        if (checkedRadioButtonId != id) check(id)
    }

    private fun begin() {
        if (allowed()) {
            RecorderService.send(this, RecorderService.START)
            return
        }
        val ask = mutableListOf(Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.ACCESS_FINE_LOCATION)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) ask += Manifest.permission.POST_NOTIFICATIONS
        requestPermissions(ask.toTypedArray(), 1)
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (allowed()) RecorderService.send(this, RecorderService.START)
    }

    private fun askToStop() {
        AlertDialog.Builder(this).setMessage("Stop recording this walk?")
            .setPositiveButton("Stop") { _, _ -> RecorderService.send(this, RecorderService.STOP) }
            .setNegativeButton("Keep recording", null).show()
    }

    /** Installing over USB puts no icon on the home screen. Android asks the owner before it adds one. */
    private fun askForIcon() {
        shortcuts().requestPinShortcut(
            ShortcutInfo.Builder(this, PIN_ID).setShortLabel(getString(R.string.app_name))
                .setIcon(Icon.createWithResource(this, R.mipmap.ic_launcher))
                .setIntent(Intent(Intent.ACTION_MAIN, null, this, MainActivity::class.java).addCategory(Intent.CATEGORY_LAUNCHER))
                .build(),
            null,
        )
    }

    private fun shortcuts() = getSystemService(ShortcutManager::class.java)

    private fun allowed() = checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    private fun label(value: String) = TextView(this).apply { text = value; textSize = 15f; setPadding(0, dp(12), 0, 0) }

    private fun button(size: Float, height: Int, action: () -> Unit) = Button(this).apply {
        textSize = size
        isAllCaps = false
        minimumHeight = dp(height)
        setOnClickListener { action() }
    }

    private fun places() = PLACES.chunked(3).map { names ->
        LinearLayout(this).apply {
            names.forEach { name ->
                val b = button(15f, 64) { RecorderService.send(this@MainActivity, RecorderService.MARK, name); showSoon() }
                b.text = name
                addView(b, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))
            }
        }
    }.toTypedArray()

    private fun choice(names: List<String>, action: String) = RadioGroup(this).apply {
        orientation = LinearLayout.HORIZONTAL
        names.forEach { name ->
            addView(
                RadioButton(context).apply {
                    id = View.generateViewId()
                    text = name
                    textSize = 17f
                    minimumHeight = dp(56)
                    // Only a tap is a choice. The recording says what is selected, never a state Android restores.
                    isSaveEnabled = false
                    setOnClickListener { RecorderService.send(this@MainActivity, action, name); showSoon() }
                },
                RadioGroup.LayoutParams(0, RadioGroup.LayoutParams.WRAP_CONTENT, 1f),
            )
        }
    }

    private fun column(vararg views: View) = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        views.forEach { addView(it, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT)) }
    }

    private companion object {
        const val PIN_ID = "walk-logger"
    }
}
