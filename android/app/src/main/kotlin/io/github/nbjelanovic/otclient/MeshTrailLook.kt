package io.github.nbjelanovic.otclient

import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.ExperimentalTextApi
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontVariation
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/**
 * D-274: the two looks of the app. Dark (design direction A) is the default; Light (direction B)
 * is easier to read in bright sun. The person picks one on first open and can change it in
 * Settings › This app › Look. Phone-local only; never sent to the device.
 * Spec: `D:\LimitedUnderground\Build\trail-app-design\CHOSEN.md`.
 */
enum class MeshTrailLook(val storedValue: String) {
    DARK("dark"),
    LIGHT("light"),
    ;

    companion object {
        fun fromStored(value: String?): MeshTrailLook = entries.firstOrNull { it.storedValue == value } ?: DARK
    }
}

/** What the look changes beyond Material's colours, type and shapes. */
@Immutable
data class MeshTrailLookExtras(
    val look: MeshTrailLook,
    /** 0 dp on Dark; 2 dp edges on Light cards, chips and the message box. */
    val outlineWidth: Dp,
    val stripBackground: Color,
    val stripText: Color,
    val stripActiveIcon: Color,
    val stripDimIcon: Color,
    val logoLine: Color,
    val logoNode: Color,
    /** Codes and device IDs. */
    val monoFamily: FontFamily,
    val monoWeight: FontWeight,
)

internal val LocalMeshTrailLook = staticCompositionLocalOf { meshTrailExtras(MeshTrailLook.DARK) }

internal object MeshTrailPalette {
    // CHOSEN.md section 3. The Dark values are the app's colours before D-274.
    val dark: ColorScheme = darkColorScheme(
        primary = Color(0xFF65E3BC),
        onPrimary = Color(0xFF00261D),
        primaryContainer = Color(0xFF164A3B),
        onPrimaryContainer = Color(0xFFC7F9E7),
        secondary = Color(0xFFA5CEC0),
        onSecondary = Color(0xFF0A3025),
        secondaryContainer = Color(0xFF214C3F),
        onSecondaryContainer = Color(0xFFD2F9E9),
        background = Color(0xFF05110D),
        onBackground = Color(0xFFE6F5EE),
        surface = Color(0xFF071711),
        onSurface = Color(0xFFE6F5EE),
        surfaceVariant = Color(0xFF18362B),
        onSurfaceVariant = Color(0xFFB2CABF),
        surfaceContainer = Color(0xFF0D251B),
        surfaceContainerHighest = Color(0xFF143125),
        surfaceContainerHigh = Color(0xFF112B20),
        surfaceContainerLow = Color(0xFF0A2017),
        outline = Color(0xFF587E6B),
        outlineVariant = Color(0xFF294C3D),
        // D-221 Q-3: the one warning colour, for "Need assistance" and failed messages.
        error = Color(0xFFFFB4AB),
        onError = Color(0xFF690005),
        errorContainer = Color(0xFF93000A),
        onErrorContainer = Color(0xFFFFDAD6),
    )

    val light: ColorScheme = lightColorScheme(
        primary = Color(0xFF00684C),
        onPrimary = Color(0xFFFFFFFF),
        primaryContainer = Color(0xFFD3F0E3),
        onPrimaryContainer = Color(0xFF00291D),
        secondary = Color(0xFF00684C),
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFFD3F0E3),
        onSecondaryContainer = Color(0xFF00291D),
        background = Color(0xFFFFFFFF),
        onBackground = Color(0xFF0B1F17),
        surface = Color(0xFFFFFFFF),
        onSurface = Color(0xFF0B1F17),
        surfaceVariant = Color(0xFFE3EAE6),
        onSurfaceVariant = Color(0xFF3B4F46),
        surfaceContainer = Color(0xFFEEF2F0),
        surfaceContainerHighest = Color(0xFFD9E2DD),
        surfaceContainerHigh = Color(0xFFE3EAE6),
        surfaceContainerLow = Color(0xFFF4F7F5),
        outline = Color(0xFF0B1F17),
        outlineVariant = Color(0xFFC5D1CB),
        error = Color(0xFFB3261E),
        onError = Color(0xFFFFFFFF),
        errorContainer = Color(0xFFB3261E),
        onErrorContainer = Color(0xFFFFFFFF),
    )

    fun scheme(look: MeshTrailLook): ColorScheme = if (look == MeshTrailLook.LIGHT) light else dark
}

private val atkinson = FontFamily(
    Font(R.font.atkinson_hyperlegible_regular, FontWeight.Normal),
    Font(R.font.atkinson_hyperlegible_bold, FontWeight.Bold),
)

// Variable weight font: the weight is set per face (ExperimentalTextApi in this Compose version).
@OptIn(ExperimentalTextApi::class)
private val atkinsonMono = FontFamily(
    Font(R.font.atkinson_hyperlegible_mono, FontWeight.Bold,
        variationSettings = FontVariation.Settings(FontVariation.weight(700))),
    Font(R.font.atkinson_hyperlegible_mono, FontWeight.Normal,
        variationSettings = FontVariation.Settings(FontVariation.weight(400))),
)

internal fun meshTrailExtras(look: MeshTrailLook): MeshTrailLookExtras = when (look) {
    MeshTrailLook.DARK -> MeshTrailLookExtras(
        look = look, outlineWidth = 0.dp,
        stripBackground = Color(0xFF0A2017), stripText = Color(0xFFE6F5EE),
        stripActiveIcon = Color(0xFF65E3BC), stripDimIcon = Color(0xFF8FA99C),
        logoLine = Color(0xFFF2F2EE), logoNode = Color(0xFF46EDAE),
        monoFamily = FontFamily.Monospace, monoWeight = FontWeight.Medium,
    )
    MeshTrailLook.LIGHT -> MeshTrailLookExtras(
        look = look, outlineWidth = 2.dp,
        stripBackground = Color(0xFF0B1F17), stripText = Color(0xFFFFFFFF),
        stripActiveIcon = Color(0xFF6FE8BF), stripDimIcon = Color(0xFF9DB3A9),
        logoLine = Color(0xFF0B1F17), logoNode = Color(0xFF00A06F),
        monoFamily = atkinsonMono, monoWeight = FontWeight.Bold,
    )
}

/**
 * CHOSEN.md section 4. Dark keeps the app's type exactly as before D-274 (Material's Roboto
 * defaults); Light uses Atkinson Hyperlegible, a little larger and bold for titles and buttons.
 */
internal fun meshTrailTypography(look: MeshTrailLook): Typography {
    val base = Typography()
    if (look == MeshTrailLook.DARK) return base
    fun TextStyle.atkinson(size: Int, weight: FontWeight = FontWeight.Normal) =
        copy(fontFamily = atkinson, fontSize = size.sp, fontWeight = weight)
    return Typography(
        displayLarge = base.displayLarge.atkinson(57, FontWeight.Bold),
        displayMedium = base.displayMedium.atkinson(45, FontWeight.Bold),
        displaySmall = base.displaySmall.atkinson(36, FontWeight.Bold),
        headlineLarge = base.headlineLarge.atkinson(32, FontWeight.Bold),
        headlineMedium = base.headlineMedium.atkinson(28, FontWeight.Bold),
        headlineSmall = base.headlineSmall.atkinson(26, FontWeight.Bold),
        titleLarge = base.titleLarge.atkinson(21, FontWeight.Bold),
        titleMedium = base.titleMedium.atkinson(17, FontWeight.Bold),
        titleSmall = base.titleSmall.atkinson(15, FontWeight.Bold),
        bodyLarge = base.bodyLarge.atkinson(17),
        bodyMedium = base.bodyMedium.atkinson(15),
        bodySmall = base.bodySmall.atkinson(14),
        labelLarge = base.labelLarge.atkinson(17, FontWeight.Bold),
        labelMedium = base.labelMedium.atkinson(15, FontWeight.Bold),
        labelSmall = base.labelSmall.atkinson(14, FontWeight.Bold),
    )
}

/** CHOSEN.md section 5. Dark keeps today's shapes; Light is squarer, with edges (outlineWidth). */
internal fun meshTrailShapes(look: MeshTrailLook): Shapes = when (look) {
    MeshTrailLook.DARK -> Shapes()
    MeshTrailLook.LIGHT -> Shapes(
        extraSmall = RoundedCornerShape(10.dp), small = RoundedCornerShape(10.dp),
        medium = RoundedCornerShape(12.dp), large = RoundedCornerShape(12.dp),
        extraLarge = RoundedCornerShape(16.dp),
    )
}

/**
 * The app theme. Screens use theme values only; no colour literals in screen code.
 *
 * I-429: MaterialTheme sets no content colour, so a Text outside a Surface (the look chooser,
 * the status strip's satellite count and battery) drew in Compose's default black, unreadable on
 * Dark. Everything under the theme starts on the background, so its text uses onBackground.
 */
@Composable
internal fun TrailTheme(look: MeshTrailLook = MeshTrailLook.DARK, content: @Composable () -> Unit) {
    val scheme = MeshTrailPalette.scheme(look)
    CompositionLocalProvider(LocalMeshTrailLook provides meshTrailExtras(look)) {
        MaterialTheme(
            colorScheme = scheme,
            typography = meshTrailTypography(look),
            shapes = meshTrailShapes(look),
        ) {
            CompositionLocalProvider(LocalContentColor provides scheme.onBackground, content = content)
        }
    }
}

/** WCAG contrast ratio of two opaque colours (CHOSEN.md section 8: text pairs at least 4.5:1). */
internal fun contrastRatio(a: Color, b: Color): Double {
    fun channel(c: Float): Double = if (c <= 0.03928f) c / 12.92 else Math.pow((c + 0.055) / 1.055, 2.4)
    fun luminance(c: Color): Double = 0.2126 * channel(c.red) + 0.7152 * channel(c.green) + 0.0722 * channel(c.blue)
    val l1 = luminance(a)
    val l2 = luminance(b)
    return (maxOf(l1, l2) + 0.05) / (minOf(l1, l2) + 0.05)
}
