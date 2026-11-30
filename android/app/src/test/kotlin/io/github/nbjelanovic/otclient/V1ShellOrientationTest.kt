package io.github.nbjelanovic.otclient

import kotlin.test.Test
import kotlin.test.assertEquals

/** D-219 G6: bar or rail follows the window width, never the orientation or the keyboard. */
class V1ShellOrientationTest {
    @Test fun phonesHeldUprightUseTheBottomBar() {
        listOf(320, 360, 411, 599).forEach {
            assertEquals(V1AppNavigationLayout.BOTTOM_BAR, v1NavigationForWidth(it), "width $it")
        }
    }

    @Test fun windowsFromSixHundredDpUseTheRail() {
        // A phone on its side (about 640-915 dp), a foldable, a tablet.
        listOf(600, 640, 891, 1280).forEach {
            assertEquals(V1AppNavigationLayout.NAVIGATION_RAIL, v1NavigationForWidth(it), "width $it")
        }
    }

    @Test fun keyboardReducedHeightDoesNotMatter() {
        // Only the width is an input: an upright 411 dp phone with the keyboard open keeps the bar.
        assertEquals(V1AppNavigationLayout.BOTTOM_BAR, v1NavigationForWidth(411))
    }
}
