package io.github.nbjelanovic.otclient

import androidx.compose.ui.test.SemanticsNodeInteraction
import androidx.compose.ui.test.performTouchInput

/** D-560: Need assistance goes out when its button is held until it is red. */
internal fun SemanticsNodeInteraction.hold(ms: Long = V1UrgentPress.HOLD_MS + 100) = performTouchInput {
    down(center)
    advanceEventTime(ms)
    up()
}
