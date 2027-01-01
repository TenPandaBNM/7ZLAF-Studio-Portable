package com.github.tenpandabnm.zlafplayer.ui

import android.content.Context
import android.os.Build
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.unit.dp

/**
 * Dark / Light / System mode selector working across every [AndroidDesignScheme].
 *
 * @property label Human-readable mode label shown in Settings chips and previews.
 */
enum class AndroidThemeMode(val label: String) {
    /** Follow the device's system-wide night mode setting. */
    SYSTEM("System"),
    /** Force the light palette regardless of system night mode. */
    LIGHT("Light"),
    /** Force the dark palette regardless of system night mode. */
    DARK("Dark");

    /**
     * Resolves whether the UI should render in dark mode for the current system state.
     *
     * @param systemInDarkTheme `true` when the host OS is currently in dark theme.
     * @return `true` for dark appearance, `false` for light appearance.
     */
    fun resolveIsDark(systemInDarkTheme: Boolean): Boolean = when (this) {
        SYSTEM -> systemInDarkTheme
        LIGHT -> false
        DARK -> true
    }

    companion object {
        /**
         * Parses a persisted enum [name] case-insensitively, defaulting to [SYSTEM] when unrecognized.
         *
         * @param name Stored mode name, or `null`.
         * @return Matching [AndroidThemeMode], or [SYSTEM] if [name] is null or unknown.
         */
        fun fromName(name: String?): AndroidThemeMode =
            entries.firstOrNull { it.name.equals(name, ignoreCase = true) } ?: SYSTEM
    }
}

/**
 * Historical and modern Android design schemes supported across Android 8.0+ (minSdk 26 .. API 36+),
 * each providing authentic Dark and Light colour schemes and era-accurate corner geometry.
 *
 * @property title Display name shown in the Appearance selector.
 * @property eraBadge Compact OS era tag (for example `"Android 16+"`, `"Android 4.x"`).
 * @property description Short summary of the visual language and fallback behavior.
 */
enum class AndroidDesignScheme(
    val title: String,
    val eraBadge: String,
    val description: String,
) {
    AUTO(
        title = "Automatic (Match Android OS)",
        eraBadge = "Auto",
        description = "Automatically selects the native design language of your device's Android version.",
    ),
    ANDROID_16_EXPRESSIVE(
        title = "Material 3 Expressive",
        eraBadge = "Android 16+",
        description = "Expressive spring shapes, segmented card groups, pill switches, and dynamic tonal colours.",
    ),
    ANDROID_12_MATERIAL_YOU(
        title = "Material You (Dynamic Monet)",
        eraBadge = "Android 12 – 15",
        description = "Wallpaper-extracted Monet pastel surfaces (tonal Pixel fallback on Android 8 – 11).",
    ),
    ANDROID_12_MATERIAL_3_CLASSIC(
        title = "Material 3 Classic",
        eraBadge = "Android 12 – 15",
        description = "Static Material 3 tonal surfaces with 7ZLAF cyan-indigo accents independent of wallpaper.",
    ),
    ANDROID_10_MATERIAL_2(
        title = "Google Material 2",
        eraBadge = "Android 10 – 11",
        description = "Clean Google Blue & Teal surfaces introduced with Android 10 system-wide Dark/Light theme.",
    ),
    ANDROID_9_PIE(
        title = "Android 9 Pie",
        eraBadge = "Android 9.0",
        description = "Signature Pie pill buttons, vibrant Pixel Blue & Mint accents, and airy card surfaces.",
    ),
    ANDROID_8_OREO_MATERIAL_1(
        title = "Material 1 (Quantum Paper)",
        eraBadge = "Android 8.0 – 8.1",
        description = "Classic Oreo / Lollipop Quantum Paper with crisp 4 dp cards, Indigo/Teal bars, and Pink-Teal accents.",
    ),
    ANDROID_4_HOLO(
        title = "Holo Classic (Heritage)",
        eraBadge = "Android 4.x",
        description = "Iconic sharp 2 dp rectangular panels with signature #33B5E5 / #0099CC Holo Blue highlights.",
    );

    /**
     * Resolves [AUTO] to the concrete design scheme matching [sdkInt] (Android 8.0 API 26 through Android 16+ API 36+).
     *
     * @param sdkInt Android API level (typically [Build.VERSION.SDK_INT]).
     * @return Concrete non-[AUTO] [AndroidDesignScheme].
     */
    fun resolve(sdkInt: Int): AndroidDesignScheme = when (this) {
        AUTO -> defaultSchemeForSdk(sdkInt)
        else -> this
    }

    companion object {
        /**
         * Parses a persisted scheme [name] case-insensitively, defaulting to [AUTO] when unrecognized.
         *
         * @param name Stored enum name, or `null`.
         * @return Matching [AndroidDesignScheme], or [AUTO] if [name] is null or unknown.
         */
        fun fromName(name: String?): AndroidDesignScheme =
            entries.firstOrNull { it.name.equals(name, ignoreCase = true) } ?: AUTO

        /**
         * Maps an Android API level to the native design language of that OS era.
         *
         * @param sdkInt Android API level (26+).
         * @return Era-matched concrete [AndroidDesignScheme].
         */
        fun defaultSchemeForSdk(sdkInt: Int): AndroidDesignScheme = when {
            sdkInt >= Build.VERSION_CODES.BAKLAVA -> ANDROID_16_EXPRESSIVE // API 36+ (Android 16+)
            sdkInt >= Build.VERSION_CODES.S -> ANDROID_12_MATERIAL_YOU     // API 31..35 (Android 12–15)
            sdkInt >= Build.VERSION_CODES.Q -> ANDROID_10_MATERIAL_2       // API 29..30 (Android 10–11)
            sdkInt >= Build.VERSION_CODES.P -> ANDROID_9_PIE               // API 28 (Android 9.0 Pie)
            else -> ANDROID_8_OREO_MATERIAL_1                              // API 26..27 (Android 8.0–8.1 Oreo)
        }
    }
}

/**
 * Era-accurate corner and layout tokens applied consistently across Player, Queue, Settings, and previews.
 *
 * @property useExpressiveMotion Whether Material 3 Expressive spring transitions are preferred.
 * @property useSegmentedGroups Whether stacked list cards use small inner corner radii instead of flush joins.
 * @property groupOuterRadiusDp Outer corner radius in dp for grouped cards and containers.
 * @property groupInnerRadiusDp Inner corner radius in dp between adjacent rows when [useSegmentedGroups] is `true`.
 * @property pillRadiusDp Corner radius in dp for search bars, chips, and pill controls.
 * @property buttonRadiusDp Corner radius in dp for standard buttons and medium surfaces.
 * @property artworkRadiusDp Corner radius in dp for album artwork surfaces.
 * @property hasColoredTopBarPreview Whether theme preview cards render a saturated top app bar (Material 1 style).
 * @property hasSharpHoloRule Whether theme preview cards draw the classic Holo accent divider rule.
 * @property cardBorderAlphaLight Outline alpha (`0f..1f`) applied to card borders in light mode.
 * @property cardBorderAlphaDark Outline alpha (`0f..1f`) applied to card borders in dark mode.
 */
data class DesignStyleMetrics(
    val useExpressiveMotion: Boolean,
    val useSegmentedGroups: Boolean,
    val groupOuterRadiusDp: Int,
    val groupInnerRadiusDp: Int,
    val pillRadiusDp: Int,
    val buttonRadiusDp: Int,
    val artworkRadiusDp: Int,
    val hasColoredTopBarPreview: Boolean,
    val hasSharpHoloRule: Boolean,
    val cardBorderAlphaLight: Float,
    val cardBorderAlphaDark: Float,
) {
    /**
     * Computes the corner [Shape] for a row at [index] inside a vertical card group of [count] items.
     *
     * @param index Zero-based position of the item within the group.
     * @param count Total number of items in the group.
     * @return Rounded shape with outer corners on group ends and inner (or sharp `0.dp`) corners between rows.
     */
    fun groupItemShape(index: Int, count: Int): Shape {
        val outer = groupOuterRadiusDp.dp
        if (!useSegmentedGroups) {
            if (count <= 1) return RoundedCornerShape(outer)
            return when (index) {
                0 -> RoundedCornerShape(topStart = outer, topEnd = outer, bottomStart = 0.dp, bottomEnd = 0.dp)
                count - 1 -> RoundedCornerShape(topStart = 0.dp, topEnd = 0.dp, bottomStart = outer, bottomEnd = outer)
                else -> RoundedCornerShape(0.dp)
            }
        }
        val inner = groupInnerRadiusDp.dp
        if (count <= 1) return RoundedCornerShape(outer)
        return when (index) {
            0 -> RoundedCornerShape(topStart = outer, topEnd = outer, bottomStart = inner, bottomEnd = inner)
            count - 1 -> RoundedCornerShape(topStart = inner, topEnd = inner, bottomStart = outer, bottomEnd = outer)
            else -> RoundedCornerShape(inner)
        }
    }
}

/**
 * Factory for era-accurate [DesignStyleMetrics], Material 3 [Shapes], and Light/Dark/OLED [ColorScheme]
 * palettes across all supported [AndroidDesignScheme] eras.
 */
object AndroidDesignPalettes {
    /**
     * Returns whether the given [sdkInt] supports system dynamic wallpaper color extraction (Monet).
     *
     * @param sdkInt Android API level to check.
     * @return `true` on Android 12 (API 31) and higher.
     */
    fun supportsDynamicWallpaperColors(sdkInt: Int): Boolean = sdkInt >= Build.VERSION_CODES.S

    /**
     * Returns the layout and corner geometry metrics for [scheme] after resolving [AndroidDesignScheme.AUTO].
     *
     * @param scheme Selected design scheme.
     * @param sdkInt Android API level used when resolving [AndroidDesignScheme.AUTO].
     * @return Era-matched [DesignStyleMetrics].
     */
    fun metricsFor(scheme: AndroidDesignScheme, sdkInt: Int = Build.VERSION.SDK_INT): DesignStyleMetrics =
        when (scheme.resolve(sdkInt)) {
            AndroidDesignScheme.ANDROID_16_EXPRESSIVE -> DesignStyleMetrics(
                useExpressiveMotion = true,
                useSegmentedGroups = true,
                groupOuterRadiusDp = 24,
                groupInnerRadiusDp = 4,
                pillRadiusDp = 28,
                buttonRadiusDp = 24,
                artworkRadiusDp = 28,
                hasColoredTopBarPreview = false,
                hasSharpHoloRule = false,
                cardBorderAlphaLight = 0.25f,
                cardBorderAlphaDark = 0.0f,
            )
            AndroidDesignScheme.ANDROID_12_MATERIAL_YOU -> DesignStyleMetrics(
                useExpressiveMotion = false,
                useSegmentedGroups = false,
                groupOuterRadiusDp = 20,
                groupInnerRadiusDp = 0,
                pillRadiusDp = 28,
                buttonRadiusDp = 20,
                artworkRadiusDp = 24,
                hasColoredTopBarPreview = false,
                hasSharpHoloRule = false,
                cardBorderAlphaLight = 0.25f,
                cardBorderAlphaDark = 0.0f,
            )
            AndroidDesignScheme.ANDROID_12_MATERIAL_3_CLASSIC -> DesignStyleMetrics(
                useExpressiveMotion = false,
                useSegmentedGroups = false,
                groupOuterRadiusDp = 16,
                groupInnerRadiusDp = 0,
                pillRadiusDp = 24,
                buttonRadiusDp = 16,
                artworkRadiusDp = 20,
                hasColoredTopBarPreview = false,
                hasSharpHoloRule = false,
                cardBorderAlphaLight = 0.28f,
                cardBorderAlphaDark = 0.0f,
            )
            AndroidDesignScheme.ANDROID_10_MATERIAL_2 -> DesignStyleMetrics(
                useExpressiveMotion = false,
                useSegmentedGroups = false,
                groupOuterRadiusDp = 12,
                groupInnerRadiusDp = 0,
                pillRadiusDp = 8,
                buttonRadiusDp = 8,
                artworkRadiusDp = 12,
                hasColoredTopBarPreview = false,
                hasSharpHoloRule = false,
                cardBorderAlphaLight = 0.45f,
                cardBorderAlphaDark = 0.22f,
            )
            AndroidDesignScheme.ANDROID_9_PIE -> DesignStyleMetrics(
                useExpressiveMotion = false,
                useSegmentedGroups = false,
                groupOuterRadiusDp = 12,
                groupInnerRadiusDp = 0,
                pillRadiusDp = 24,
                buttonRadiusDp = 24,
                artworkRadiusDp = 16,
                hasColoredTopBarPreview = false,
                hasSharpHoloRule = false,
                cardBorderAlphaLight = 0.40f,
                cardBorderAlphaDark = 0.20f,
            )
            AndroidDesignScheme.ANDROID_8_OREO_MATERIAL_1 -> DesignStyleMetrics(
                useExpressiveMotion = false,
                useSegmentedGroups = false,
                groupOuterRadiusDp = 4,
                groupInnerRadiusDp = 0,
                pillRadiusDp = 4,
                buttonRadiusDp = 4,
                artworkRadiusDp = 4,
                hasColoredTopBarPreview = true,
                hasSharpHoloRule = false,
                cardBorderAlphaLight = 0.50f,
                cardBorderAlphaDark = 0.28f,
            )
            AndroidDesignScheme.ANDROID_4_HOLO,
            AndroidDesignScheme.AUTO -> DesignStyleMetrics(
                useExpressiveMotion = false,
                useSegmentedGroups = false,
                groupOuterRadiusDp = 2,
                groupInnerRadiusDp = 0,
                pillRadiusDp = 2,
                buttonRadiusDp = 2,
                artworkRadiusDp = 2,
                hasColoredTopBarPreview = false,
                hasSharpHoloRule = true,
                cardBorderAlphaLight = 0.65f,
                cardBorderAlphaDark = 0.55f,
            )
        }

    /**
     * Derives Material 3 [Shapes] from the era-accurate corner radii of [metricsFor].
     *
     * @param scheme Selected design scheme.
     * @param sdkInt Android API level used when resolving [AndroidDesignScheme.AUTO].
     * @return Material 3 [Shapes] scale aligned with [scheme].
     */
    fun shapesFor(scheme: AndroidDesignScheme, sdkInt: Int = Build.VERSION.SDK_INT): Shapes {
        val m = metricsFor(scheme, sdkInt)
        return Shapes(
            extraSmall = RoundedCornerShape(m.buttonRadiusDp.coerceAtMost(8).dp),
            small = RoundedCornerShape(m.buttonRadiusDp.coerceAtMost(12).dp),
            medium = RoundedCornerShape(m.buttonRadiusDp.dp),
            large = RoundedCornerShape(m.groupOuterRadiusDp.dp),
            extraLarge = RoundedCornerShape(m.artworkRadiusDp.dp),
        )
    }

    /**
     * Overrides the background, base surface, scrim, and tonal surface container slots of a dark
     * [ColorScheme] with pure `#000000` pixel-off black and subtle stepped near-black elevations
     * while preserving accent and foreground roles.
     *
     * @param base Dark [ColorScheme] to transform.
     * @return OLED-black copy of [base].
     */
    fun applyOledBlack(base: ColorScheme): ColorScheme = base.copy(
        background = Color.Black,
        surface = Color.Black,
        surfaceDim = Color.Black,
        surfaceBright = Color(0xFF1E1E24),
        surfaceContainerLowest = Color.Black,
        surfaceContainerLow = Color.Black,
        surfaceContainer = Color(0xFF0A0A0E),
        surfaceContainerHigh = Color(0xFF131318),
        surfaceContainerHighest = Color(0xFF1B1B22),
        surfaceVariant = Color(0xFF111116),
        scrim = Color.Black,
    )

    /**
     * Resolves the exact [ColorScheme] for [scheme] and [isDark].
     * Dynamic wallpaper extraction is used on Android 12+ (API 31+) for
     * [AndroidDesignScheme.ANDROID_16_EXPRESSIVE] and [AndroidDesignScheme.ANDROID_12_MATERIAL_YOU],
     * falling back cleanly to their authentic static tonal palettes on Android 8.0–11 (API 26–30)
     * or in unit tests where [context] is `null`.
     *
     * @param scheme Selected design scheme (may be [AndroidDesignScheme.AUTO]).
     * @param isDark `true` to resolve the dark palette, `false` for light.
     * @param context Android context used for dynamic Monet extraction on API 31+, or `null` to force static palettes.
     * @param sdkInt Android API level used for [AndroidDesignScheme.AUTO] and dynamic color gating.
     * @param oledBlack When `true` and [isDark] is `true`, applies [applyOledBlack] to the resolved palette.
     * @return Resolved Material 3 [ColorScheme].
     */
    fun colorSchemeFor(
        scheme: AndroidDesignScheme,
        isDark: Boolean,
        context: Context? = null,
        sdkInt: Int = Build.VERSION.SDK_INT,
        oledBlack: Boolean = false,
    ): ColorScheme {
        val resolved = scheme.resolve(sdkInt)
        val canUseWallpaper = context != null && supportsDynamicWallpaperColors(sdkInt)
        val base = when (resolved) {
            AndroidDesignScheme.ANDROID_16_EXPRESSIVE -> {
                if (canUseWallpaper) {
                    if (isDark) dynamicDarkColorScheme(context) else dynamicLightColorScheme(context)
                } else {
                    if (isDark) ExpressiveDark else ExpressiveLight
                }
            }
            AndroidDesignScheme.ANDROID_12_MATERIAL_YOU -> {
                if (canUseWallpaper) {
                    if (isDark) dynamicDarkColorScheme(context) else dynamicLightColorScheme(context)
                } else {
                    if (isDark) MaterialYouFallbackDark else MaterialYouFallbackLight
                }
            }
            AndroidDesignScheme.ANDROID_12_MATERIAL_3_CLASSIC -> {
                if (isDark) Material3ClassicDark else Material3ClassicLight
            }
            AndroidDesignScheme.ANDROID_10_MATERIAL_2 -> {
                if (isDark) Material2Dark else Material2Light
            }
            AndroidDesignScheme.ANDROID_9_PIE -> {
                if (isDark) PieDark else PieLight
            }
            AndroidDesignScheme.ANDROID_8_OREO_MATERIAL_1 -> {
                if (isDark) OreoMaterial1Dark else OreoMaterial1Light
            }
            AndroidDesignScheme.ANDROID_4_HOLO,
            AndroidDesignScheme.AUTO -> {
                if (isDark) HoloDark else HoloLight
            }
        }
        return if (isDark && oledBlack) applyOledBlack(base) else base
    }

    // --- 1. Android 16+ Material 3 Expressive (static fallback when API < 31) ---
    private val ExpressiveDark: ColorScheme = darkColorScheme(
        primary = Color(0xFFBAC3FF),
        onPrimary = Color(0xFF1B2668),
        primaryContainer = Color(0xFF333F80),
        onPrimaryContainer = Color(0xFFDEE1FF),
        secondary = Color(0xFFC3C5DD),
        onSecondary = Color(0xFF2C2F42),
        secondaryContainer = Color(0xFF434659),
        onSecondaryContainer = Color(0xFFE0E1F9),
        tertiary = Color(0xFFE6BAD7),
        onTertiary = Color(0xFF45263D),
        background = Color(0xFF121318),
        onBackground = Color(0xFFE3E1E9),
        surface = Color(0xFF121318),
        onSurface = Color(0xFFE3E1E9),
        surfaceVariant = Color(0xFF2A2B33),
        onSurfaceVariant = Color(0xFFC6C5D0),
        outline = Color(0xFF90909A),
        outlineVariant = Color(0xFF45464F),
    )

    private val ExpressiveLight: ColorScheme = lightColorScheme(
        primary = Color(0xFF4B5799),
        onPrimary = Color(0xFFFFFFFF),
        primaryContainer = Color(0xFFDEE1FF),
        onPrimaryContainer = Color(0xFF021252),
        secondary = Color(0xFF5B5D72),
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFFE0E1F9),
        onSecondaryContainer = Color(0xFF181A2C),
        tertiary = Color(0xFF77536C),
        onTertiary = Color(0xFFFFFFFF),
        background = Color(0xFFFBF8FF),
        onBackground = Color(0xFF1B1B21),
        surface = Color(0xFFFBF8FF),
        onSurface = Color(0xFF1B1B21),
        surfaceVariant = Color(0xFFE8E6F2),
        onSurfaceVariant = Color(0xFF45464F),
        outline = Color(0xFF767680),
        outlineVariant = Color(0xFFC6C5D0),
    )

    // --- 2. Android 12–15 Material You (static Pixel Monet fallback when API < 31) ---
    private val MaterialYouFallbackDark: ColorScheme = darkColorScheme(
        primary = Color(0xFFA8C7FA),
        onPrimary = Color(0xFF062E6F),
        primaryContainer = Color(0xFF0842A0),
        onPrimaryContainer = Color(0xFFD3E3FD),
        secondary = Color(0xFFC2E7FF),
        onSecondary = Color(0xFF003355),
        secondaryContainer = Color(0xFF004A77),
        onSecondaryContainer = Color(0xFFC2E7FF),
        tertiary = Color(0xFFD0BCFF),
        onTertiary = Color(0xFF381E72),
        background = Color(0xFF131316),
        onBackground = Color(0xFFE2E2E6),
        surface = Color(0xFF131316),
        onSurface = Color(0xFFE2E2E6),
        surfaceVariant = Color(0xFF282A2F),
        onSurfaceVariant = Color(0xFFC4C6D0),
        outline = Color(0xFF8E9099),
        outlineVariant = Color(0xFF44474F),
    )

    private val MaterialYouFallbackLight: ColorScheme = lightColorScheme(
        primary = Color(0xFF0B57D0),
        onPrimary = Color(0xFFFFFFFF),
        primaryContainer = Color(0xFFD3E3FD),
        onPrimaryContainer = Color(0xFF041E49),
        secondary = Color(0xFF00639B),
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFFC2E7FF),
        onSecondaryContainer = Color(0xFF001D35),
        tertiary = Color(0xFF6750A4),
        onTertiary = Color(0xFFFFFFFF),
        background = Color(0xFFF7F9FC),
        onBackground = Color(0xFF191C20),
        surface = Color(0xFFF7F9FC),
        onSurface = Color(0xFF191C20),
        surfaceVariant = Color(0xFFE7ECF4),
        onSurfaceVariant = Color(0xFF44474F),
        outline = Color(0xFF74777F),
        outlineVariant = Color(0xFFC4C6D0),
    )

    // --- 3. Android 12–15 Material 3 Classic (7ZLAF Cyan-Indigo static tonal) ---
    private val Material3ClassicDark: ColorScheme = darkColorScheme(
        primary = Color(0xFF7AD0F0),
        onPrimary = Color(0xFF003546),
        primaryContainer = Color(0xFF004D64),
        onPrimaryContainer = Color(0xFFBDE9FF),
        secondary = Color(0xFFB4CAD6),
        onSecondary = Color(0xFF1F333C),
        secondaryContainer = Color(0xFF354A54),
        onSecondaryContainer = Color(0xFFD0E6F2),
        tertiary = Color(0xFFC6C2EA),
        onTertiary = Color(0xFF2E2D4D),
        background = Color(0xFF0F1417),
        onBackground = Color(0xFFDFE3E7),
        surface = Color(0xFF0F1417),
        onSurface = Color(0xFFDFE3E7),
        surfaceVariant = Color(0xFF222A2F),
        onSurfaceVariant = Color(0xFFC0C8CD),
        outline = Color(0xFF8A9297),
        outlineVariant = Color(0xFF40484C),
    )

    private val Material3ClassicLight: ColorScheme = lightColorScheme(
        primary = Color(0xFF006783),
        onPrimary = Color(0xFFFFFFFF),
        primaryContainer = Color(0xFFBDE9FF),
        onPrimaryContainer = Color(0xFF001F2A),
        secondary = Color(0xFF4D616C),
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFFD0E6F2),
        onSecondaryContainer = Color(0xFF081E27),
        tertiary = Color(0xFF5D5B7D),
        onTertiary = Color(0xFFFFFFFF),
        background = Color(0xFFF5FAFD),
        onBackground = Color(0xFF171C1F),
        surface = Color(0xFFF5FAFD),
        onSurface = Color(0xFF171C1F),
        surfaceVariant = Color(0xFFE1EBF0),
        onSurfaceVariant = Color(0xFF40484C),
        outline = Color(0xFF70787D),
        outlineVariant = Color(0xFFC0C8CD),
    )

    // --- 4. Android 10–11 Google Material 2 (System Dark #121212 & Crisp Light #F8F9FA) ---
    private val Material2Dark: ColorScheme = darkColorScheme(
        primary = Color(0xFF8AB4F8),
        onPrimary = Color(0xFF0D234A),
        primaryContainer = Color(0xFF174EA6),
        onPrimaryContainer = Color(0xFFD2E3FC),
        secondary = Color(0xFF03DAC6),
        onSecondary = Color(0xFF003731),
        secondaryContainer = Color(0xFF1F3B4D),
        onSecondaryContainer = Color(0xFFD2E3FC),
        tertiary = Color(0xFF81C995),
        onTertiary = Color(0xFF0D3B1E),
        background = Color(0xFF121212),
        onBackground = Color(0xFFE8EAED),
        surface = Color(0xFF121212),
        onSurface = Color(0xFFE8EAED),
        surfaceVariant = Color(0xFF202124),
        onSurfaceVariant = Color(0xFF9AA0A6),
        outline = Color(0xFF5F6368),
        outlineVariant = Color(0xFF3C4043),
    )

    private val Material2Light: ColorScheme = lightColorScheme(
        primary = Color(0xFF1A73E8),
        onPrimary = Color(0xFFFFFFFF),
        primaryContainer = Color(0xFFD2E3FC),
        onPrimaryContainer = Color(0xFF174EA6),
        secondary = Color(0xFF018786),
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFFE8F0FE),
        onSecondaryContainer = Color(0xFF1967D2),
        tertiary = Color(0xFF1E8E3E),
        onTertiary = Color(0xFFFFFFFF),
        background = Color(0xFFF8F9FA),
        onBackground = Color(0xFF202124),
        surface = Color(0xFFFFFFFF),
        onSurface = Color(0xFF202124),
        surfaceVariant = Color(0xFFFFFFFF),
        onSurfaceVariant = Color(0xFF5F6368),
        outline = Color(0xFF80868B),
        outlineVariant = Color(0xFFDADCE0),
    )

    // --- 5. Android 9.0 Pie (Pixel Pill Blue & Mint) ---
    private val PieDark: ColorScheme = darkColorScheme(
        primary = Color(0xFF669DF6),
        onPrimary = Color(0xFF0A254E),
        primaryContainer = Color(0xFF1957B8),
        onPrimaryContainer = Color(0xFFE8F0FE),
        secondary = Color(0xFF5BB974),
        onSecondary = Color(0xFF063315),
        secondaryContainer = Color(0xFF283548),
        onSecondaryContainer = Color(0xFFD2E3FC),
        tertiary = Color(0xFFFCC934),
        onTertiary = Color(0xFF3F2E00),
        background = Color(0xFF202124),
        onBackground = Color(0xFFF1F3F4),
        surface = Color(0xFF202124),
        onSurface = Color(0xFFF1F3F4),
        surfaceVariant = Color(0xFF2D2E31),
        onSurfaceVariant = Color(0xFFBDC1C6),
        outline = Color(0xFF80868B),
        outlineVariant = Color(0xFF3C4043),
    )

    private val PieLight: ColorScheme = lightColorScheme(
        primary = Color(0xFF4285F4),
        onPrimary = Color(0xFFFFFFFF),
        primaryContainer = Color(0xFFE8F0FE),
        onPrimaryContainer = Color(0xFF174EA6),
        secondary = Color(0xFF34A853),
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFFE6F4EA),
        onSecondaryContainer = Color(0xFF137333),
        tertiary = Color(0xFFFBBC04),
        onTertiary = Color(0xFF202124),
        background = Color(0xFFF1F3F4),
        onBackground = Color(0xFF202124),
        surface = Color(0xFFFFFFFF),
        onSurface = Color(0xFF202124),
        surfaceVariant = Color(0xFFFFFFFF),
        onSurfaceVariant = Color(0xFF5F6368),
        outline = Color(0xFF9AA0A6),
        outlineVariant = Color(0xFFDADCE0),
    )

    // --- 6. Android 8.0–8.1 Oreo / Lollipop–Oreo Material Design 1 ("Quantum Paper") ---
    private val OreoMaterial1Dark: ColorScheme = darkColorScheme(
        primary = Color(0xFF80CBC4), // Material Teal 200
        onPrimary = Color(0xFF00332E),
        primaryContainer = Color(0xFF00695C), // Teal 800
        onPrimaryContainer = Color(0xFFE0F2F1),
        secondary = Color(0xFFFF80AB), // Pink A100 accent
        onSecondary = Color(0xFF4A001F),
        secondaryContainer = Color(0xFF37474F), // Blue Grey 800
        onSecondaryContainer = Color(0xFFECEFF1),
        tertiary = Color(0xFF9FA8DA), // Indigo 200
        onTertiary = Color(0xFF1A237E),
        background = Color(0xFF212121),
        onBackground = Color(0xFFF5F5F5),
        surface = Color(0xFF212121),
        onSurface = Color(0xFFF5F5F5),
        surfaceVariant = Color(0xFF303030),
        onSurfaceVariant = Color(0xFFBDBDBD),
        outline = Color(0xFF757575),
        outlineVariant = Color(0xFF424242),
    )

    private val OreoMaterial1Light: ColorScheme = lightColorScheme(
        primary = Color(0xFF3F51B5), // Material Indigo 500
        onPrimary = Color(0xFFFFFFFF),
        primaryContainer = Color(0xFFC5CAE9), // Indigo 100
        onPrimaryContainer = Color(0xFF1A237E),
        secondary = Color(0xFF008577), // Android Oreo/Studio Teal
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFFE0F2F1),
        onSecondaryContainer = Color(0xFF004D40),
        tertiary = Color(0xFFFF4081), // Material Pink A200 accent
        onTertiary = Color(0xFFFFFFFF),
        background = Color(0xFFFAFAFA),
        onBackground = Color(0xFF212121),
        surface = Color(0xFFFFFFFF),
        onSurface = Color(0xFF212121),
        surfaceVariant = Color(0xFFFFFFFF),
        onSurfaceVariant = Color(0xFF616161),
        outline = Color(0xFF9E9E9E),
        outlineVariant = Color(0xFFE0E0E0),
    )

    // --- 7. Android 4.x Holo Heritage (Theme.Holo #33B5E5 & Theme.Holo.Light #0099CC) ---
    private val HoloDark: ColorScheme = darkColorScheme(
        primary = Color(0xFF33B5E5), // Signature Holo Blue Bright
        onPrimary = Color(0xFF001F2B),
        primaryContainer = Color(0xFF006B8F),
        onPrimaryContainer = Color(0xFFD8F4FF),
        secondary = Color(0xFF0099CC),
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFF163847),
        onSecondaryContainer = Color(0xFFBBEBFF),
        tertiary = Color(0xFF99CC00), // Holo Green
        onTertiary = Color(0xFF1A2600),
        background = Color(0xFF0D0D0D),
        onBackground = Color(0xFFF0F0F0),
        surface = Color(0xFF141414),
        onSurface = Color(0xFFF0F0F0),
        surfaceVariant = Color(0xFF1E1E1E),
        onSurfaceVariant = Color(0xFFAAAAAA),
        outline = Color(0xFF33B5E5),
        outlineVariant = Color(0xFF333333),
    )

    private val HoloLight: ColorScheme = lightColorScheme(
        primary = Color(0xFF0099CC), // Signature Holo Blue Dark
        onPrimary = Color(0xFFFFFFFF),
        primaryContainer = Color(0xFFCCEFFF),
        onPrimaryContainer = Color(0xFF003447),
        secondary = Color(0xFF33B5E5),
        onSecondary = Color(0xFFFFFFFF),
        secondaryContainer = Color(0xFFDDF5FF),
        onSecondaryContainer = Color(0xFF003B52),
        tertiary = Color(0xFF669900), // Holo Green Dark
        onTertiary = Color(0xFFFFFFFF),
        background = Color(0xFFEEEEEE),
        onBackground = Color(0xFF1A1A1A),
        surface = Color(0xFFFFFFFF),
        onSurface = Color(0xFF1A1A1A),
        surfaceVariant = Color(0xFFFFFFFF),
        onSurfaceVariant = Color(0xFF555555),
        outline = Color(0xFF0099CC),
        outlineVariant = Color(0xFFCCCCCC),
    )
}
