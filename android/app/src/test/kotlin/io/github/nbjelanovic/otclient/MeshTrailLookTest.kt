package io.github.nbjelanovic.otclient

import androidx.compose.material3.ColorScheme
import androidx.compose.ui.graphics.Color
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** D-274, CHOSEN.md section 8: every text colour pair of both looks reads at 4.5:1 or better. */
class MeshTrailLookTest {
    private fun pairs(s: ColorScheme, extras: MeshTrailLookExtras): List<Triple<String, Color, Color>> = listOf(
        Triple("onBackground/background", s.onBackground, s.background),
        Triple("onSurface/surface", s.onSurface, s.surface),
        Triple("onSurface/surfaceContainerLow", s.onSurface, s.surfaceContainerLow),
        Triple("onSurface/surfaceContainer", s.onSurface, s.surfaceContainer),
        Triple("onSurface/surfaceContainerHigh", s.onSurface, s.surfaceContainerHigh),
        Triple("onSurface/surfaceContainerHighest", s.onSurface, s.surfaceContainerHighest),
        Triple("onSurfaceVariant/surface", s.onSurfaceVariant, s.surface),
        Triple("onSurfaceVariant/surfaceVariant", s.onSurfaceVariant, s.surfaceVariant),
        Triple("onSurfaceVariant/surfaceContainer", s.onSurfaceVariant, s.surfaceContainer),
        Triple("primary/background", s.primary, s.background),
        Triple("primary/surface", s.primary, s.surface),
        Triple("onPrimary/primary", s.onPrimary, s.primary),
        Triple("onPrimaryContainer/primaryContainer", s.onPrimaryContainer, s.primaryContainer),
        Triple("onSecondary/secondary", s.onSecondary, s.secondary),
        Triple("onSecondaryContainer/secondaryContainer", s.onSecondaryContainer, s.secondaryContainer),
        Triple("error/background", s.error, s.background),
        Triple("onError/error", s.onError, s.error),
        Triple("onErrorContainer/errorContainer", s.onErrorContainer, s.errorContainer),
        Triple("onSurfaceVariant/surfaceContainerLow", s.onSurfaceVariant, s.surfaceContainerLow),
        Triple("onSurfaceVariant/surfaceContainerHigh", s.onSurfaceVariant, s.surfaceContainerHigh),
        Triple("onSurfaceVariant/surfaceContainerHighest", s.onSurfaceVariant, s.surfaceContainerHighest),
        Triple("onSurfaceVariant/background", s.onSurfaceVariant, s.background),
        Triple("primary/surfaceContainer", s.primary, s.surfaceContainer),
        Triple("primary/surfaceContainerHigh", s.primary, s.surfaceContainerHigh),
        Triple("error/surface", s.error, s.surface),
        Triple("error/surfaceContainer", s.error, s.surfaceContainer),
        Triple("onSurface/primaryContainer (selected rows)", s.onSurface, s.primaryContainer),
        Triple("strip text/strip", extras.stripText, extras.stripBackground),
        Triple("strip active/strip", extras.stripActiveIcon, extras.stripBackground),
    )

    @Test fun everyTextPairReadsInBothLooks() {
        for (look in MeshTrailLook.entries) {
            for ((name, text, background) in pairs(MeshTrailPalette.scheme(look), meshTrailExtras(look))) {
                val ratio = contrastRatio(text, background)
                assertTrue("$look $name is ${"%.2f".format(ratio)}:1", ratio >= 4.5)
            }
        }
    }

    @Test fun lightBodyTextIsAboutSixteenToOne() {
        val light = MeshTrailPalette.light
        assertTrue(contrastRatio(light.onBackground, light.background) > 15.5)
    }

    @Test fun darkIsTheDefaultAndUnknownValuesFallBackToIt() {
        assertEquals(MeshTrailLook.DARK, MeshTrailLook.fromStored(null))
        assertEquals(MeshTrailLook.DARK, MeshTrailLook.fromStored("sepia"))
        assertEquals(MeshTrailLook.LIGHT, MeshTrailLook.fromStored("light"))
        assertEquals(MeshTrailLook.DARK, MeshTrailLook.fromStored("dark"))
    }

    @Test fun darkKeepsTheColoursFromBeforeD274() {
        val dark = MeshTrailPalette.dark
        assertEquals(Color(0xFF65E3BC), dark.primary)
        assertEquals(Color(0xFF05110D), dark.background)
        assertEquals(Color(0xFFFFB4AB), dark.error)
        assertEquals(0f, meshTrailExtras(MeshTrailLook.DARK).outlineWidth.value)
        assertEquals(2f, meshTrailExtras(MeshTrailLook.LIGHT).outlineWidth.value)
    }
}
