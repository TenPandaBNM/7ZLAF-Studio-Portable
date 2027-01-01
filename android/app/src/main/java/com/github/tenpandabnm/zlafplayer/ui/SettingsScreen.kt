package com.github.tenpandabnm.zlafplayer.ui

import android.os.Build
import android.os.SystemClock
import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.Crossfade
import androidx.compose.animation.SizeTransform
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowRight
import androidx.compose.material.icons.automirrored.outlined.OpenInNew
import androidx.compose.material.icons.outlined.BrightnessAuto
import androidx.compose.material.icons.outlined.Build
import androidx.compose.material.icons.outlined.Check
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.ContentCopy
import androidx.compose.material.icons.outlined.DarkMode
import androidx.compose.material.icons.outlined.Description
import androidx.compose.material.icons.outlined.Equalizer
import androidx.compose.material.icons.outlined.GraphicEq
import androidx.compose.material.icons.outlined.History
import androidx.compose.material.icons.outlined.LightMode
import androidx.compose.material.icons.outlined.Palette
import androidx.compose.material.icons.outlined.PhoneAndroid
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.Refresh
import androidx.compose.material.icons.outlined.Repeat
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material.icons.outlined.Security
import androidx.compose.material.icons.outlined.Shuffle
import androidx.compose.material.icons.outlined.SystemUpdate
import androidx.compose.material.icons.outlined.VerifiedUser
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.github.tenpandabnm.zlafplayer.BuildConfig
import com.github.tenpandabnm.zlafplayer.R
import com.github.tenpandabnm.zlafplayer.decoder.InprocMediaCodecProber
import com.github.tenpandabnm.zlafplayer.decoder.SymphoniaJniBridge
import com.github.tenpandabnm.zlafplayer.player.EqBands
import com.github.tenpandabnm.zlafplayer.player.EqPreset
import com.github.tenpandabnm.zlafplayer.player.ReplayGainMode
import com.github.tenpandabnm.zlafplayer.player.StudioDiagnosticsLog
import com.github.tenpandabnm.zlafplayer.prefs.PlayerPreferences
import com.github.tenpandabnm.zlafplayer.prefs.StandardDecoderPreference
import com.github.tenpandabnm.zlafplayer.queue.LoopMode

/**
 * Navigation destinations within [SettingsScreen].
 */
internal enum class SettingsPage {
    /** Searchable top-level category list. */
    ROOT,
    /** Theme mode, spectrum visualizer, and Android era design scheme picker. */
    APPEARANCE,
    /** Default loop mode and queue shuffle behavior. */
    PLAYBACK,
    /** 10-band equalizer, presets, and ReplayGain 2.0 normalization controls. */
    AUDIO_DSP,
    /** Online metadata lookup opt-in and network privacy disclosure. */
    PRIVACY,
    /** App version header (with Developer options tap unlocker) and software links. */
    ABOUT,
    /** Bundled Android release notes from [AboutChangelog]. */
    CHANGELOG,
    /** Full open-source licence text viewer. */
    LICENSES,
    /** Unlocked experimental visual, DSP, decoder, and diagnostics controls. */
    DEVELOPER,
}

/**
 * Returns the navigation hierarchy depth (`0`, `1`, or `2`) for [page] relative to [subpageParent].
 *
 * Used by [SettingsScreen]'s animated page transition to choose forward (slide-in from right)
 * versus backward (slide-in from left) horizontal motion.
 *
 * @param page Destination or source settings page being evaluated.
 * @param subpageParent Parent page that opened a nested subpage (for example [SettingsPage.ABOUT]
 *   vs. [SettingsPage.ROOT] for [SettingsPage.DEVELOPER]).
 * @return Depth `0` for [SettingsPage.ROOT], `2` for subpages opened from [SettingsPage.ABOUT],
 *   and `1` for direct category pages.
 */
internal fun settingsPageDepth(page: SettingsPage, subpageParent: SettingsPage): Int = when (page) {
    SettingsPage.ROOT -> 0
    SettingsPage.CHANGELOG,
    SettingsPage.LICENSES,
    SettingsPage.DEVELOPER -> if (subpageParent == SettingsPage.ABOUT) 2 else 1
    else -> 1
}

/**
 * Tracks consecutive taps on the About version card to unlock Developer options.
 *
 * A tap streak resets whenever more than [tapWindowMs] milliseconds elapse between taps or once
 * [requiredTaps] is reached.
 *
 * @param requiredTaps Number of consecutive taps needed to unlock (or trigger the already-unlocked notice).
 * @param tapWindowMs Maximum interval in milliseconds between consecutive taps to continue the streak.
 */
internal class VersionTapUnlocker(
    private val requiredTaps: Int = 4,
    private val tapWindowMs: Long = 2_500L,
) {
    /**
     * Outcome returned by [onTap] describing user-facing unlock feedback.
     */
    sealed interface TapResult {
        /** Initial tap of a streak (no countdown toast or hint shown yet). */
        data object FirstTap : TapResult

        /**
         * Intermediate tap in an active streak while Developer options are still locked.
         *
         * @property remaining Number of additional taps required to unlock.
         */
        data class Countdown(val remaining: Int) : TapResult

        /** Final tap that transitioned Developer options from locked to unlocked. */
        data object UnlockedNow : TapResult

        /** Streak completed while Developer options were already unlocked. */
        data object AlreadyUnlocked : TapResult
    }

    private var streak = 0
    private var lastTapElapsedMs = 0L

    /**
     * Records a version-card tap at monotonic timestamp [nowElapsedMs] and advances the unlock state.
     *
     * @param nowElapsedMs Monotonic clock reading in milliseconds (e.g. [SystemClock.elapsedRealtime]).
     * @param alreadyUnlocked Whether Developer options are already unlocked.
     * @return The [TapResult] indicating whether to show a countdown, unlock, or notify already unlocked.
     */
    fun onTap(nowElapsedMs: Long, alreadyUnlocked: Boolean): TapResult {
        if (streak == 0 || nowElapsedMs - lastTapElapsedMs > tapWindowMs) {
            streak = 1
        } else {
            streak++
        }
        lastTapElapsedMs = nowElapsedMs
        if (alreadyUnlocked) {
            return if (streak >= requiredTaps) {
                streak = 0
                TapResult.AlreadyUnlocked
            } else {
                TapResult.FirstTap
            }
        }
        return when {
            streak >= requiredTaps -> {
                streak = 0
                TapResult.UnlockedNow
            }
            streak == 1 -> TapResult.FirstTap
            else -> TapResult.Countdown(requiredTaps - streak)
        }
    }
}

/**
 * Descriptor for a searchable category entry shown on [SettingsPage.ROOT].
 *
 * @property page Target [SettingsPage] opened when the row is clicked.
 * @property title Primary category heading.
 * @property subtitle Live summary of current preference values under this category.
 * @property keywords Space-separated lowercase terms matched by the root settings search bar.
 * @property icon Vector icon drawn inside the leading badge.
 * @property badgeBg Background fill color for the leading icon badge.
 * @property badgeFg Foreground tint for [icon]; defaults to [Color.White].
 */
private data class RootCategoryItem(
    val page: SettingsPage,
    val title: String,
    val subtitle: String,
    val keywords: String,
    val icon: ImageVector,
    val badgeBg: Color,
    val badgeFg: Color = Color.White,
)

/** Upstream GitHub repository URL opened from the About screen. */
private const val REPO_URL = "https://github.com/TenPandaBNM/7ZLAF-Studio-Portable"

/**
 * Full-screen, multi-page Settings experience for 7ZLAF Player.
 *
 * Adapts its top bar, card grouping, corner radii, and borders to the active [AndroidDesignScheme]
 * metrics. Intercepts system back presses to step up the internal subpage stack before invoking
 * [onBack]. Includes searchable root categories, theme/design-era selection with live miniature
 * previews, playback queue defaults, 10-band RBJ equalizer and ReplayGain 2.0 controls, online
 * metadata privacy settings, About/changelog/licences pages, and a tap-unlocked Developer options
 * page (OLED Black mode, blurred album art background, visualiser art colours, UI scale, DSP
 * bypass, V6 chunk CRC-32 verification, standard-format decoder backend preference, session
 * diagnostics log viewer, and hardware/decoder inventory report).
 *
 * @param designScheme Active Android era visual design scheme.
 * @param themeMode User-selected light/dark/system theme preference.
 * @param resolvedIsDark Effective dark-mode flag after resolving [themeMode] against system state.
 * @param spectrumEnabled Whether the 15-band post-EQ spectrum visualizer is enabled on the player screen.
 * @param loopMode Default queue [LoopMode] applied on startup.
 * @param shuffleDefault Whether newly created queues start shuffled.
 * @param eqEnabled Whether the 10-band peaking equalizer is active.
 * @param eqPreset Currently selected [EqPreset] (custom sliders appear when [EqPreset.CUSTOM]).
 * @param eqGains 10-element per-band gain array in dB within [EqBands.MIN_DB]..[EqBands.MAX_DB].
 * @param replayGainMode Active [ReplayGainMode] normalization strategy.
 * @param replayGainPreventClipping Whether ReplayGain boost is clamped using peak metadata to prevent clipping.
 * @param onlineLookupEnabled Whether manual HTTPS metadata lookup (MusicBrainz, Cover Art Archive, iTunes) is allowed.
 * @param developerOptionsUnlocked Whether the hidden Developer options page is unlocked and visible.
 * @param oledBlackEnabled Whether pure `#000000` OLED dark surfaces are enabled when [resolvedIsDark] is true.
 * @param blurredArtBackground Whether a soft-focus blurred album art wash is rendered behind the player.
 * @param artBlurRadiusPx Blur radius in pixels (`4..24`) used when [blurredArtBackground] is enabled.
 * @param visualizerArtColors Whether the spectrum visualizer derives its dual-hue gradient from cover art.
 * @param uiScalePercent Proportional UI density override percentage (`90`, `100`, `110`, or `125`).
 * @param dspBypassEnabled Whether software volume, 10-band EQ, and ReplayGain are bypassed for untouched PCM output.
 * @param verifyV6ChunkCrcs Whether per-chunk CRC-32 checksums are verified when decoding `.7ZLAF` v6 albums.
 * @param verboseDiagnostics Whether progressive unpack timings and gapless transition events are logged.
 * @param onBack Invoked when navigating back from [SettingsPage.ROOT].
 * @param onDesignSchemeChange Invoked when the user selects a new [AndroidDesignScheme].
 * @param onThemeModeChange Invoked when the user switches [AndroidThemeMode].
 * @param onSpectrumChange Invoked when the spectrum visualizer toggle changes.
 * @param onLoopChange Invoked when the default [LoopMode] chip selection changes.
 * @param onShuffleDefaultChange Invoked when the shuffle-new-queues toggle changes.
 * @param onEqEnabledChange Invoked when the 10-band EQ master switch changes.
 * @param onEqPresetChange Invoked when an [EqPreset] chip is selected.
 * @param onEqGainsChange Invoked with a defensive copy of the 10-band dB gains as custom EQ sliders move or settle.
 * @param onReplayGainModeChange Invoked when a [ReplayGainMode] chip is selected.
 * @param onReplayGainPreventClippingChange Invoked when the ReplayGain clipping-prevention switch changes.
 * @param onOnlineLookupChange Invoked when the online metadata lookup opt-in switch changes.
 * @param onDeveloperOptionsUnlockedChange Invoked when Developer options are unlocked via version taps or hidden/relocked.
 * @param onOledBlackChange Invoked when OLED Black mode is toggled or turned off when hiding Developer options.
 * @param onBlurredArtBackgroundChange Invoked when the blurred album art background toggle changes.
 * @param onArtBlurRadiusChange Invoked with the clamped blur radius (`4..24` px) when the slider moves.
 * @param onVisualizerArtColorsChange Invoked when the album-art visualiser colours toggle changes.
 * @param onUiScalePercentChange Invoked when a UI scale percentage chip is selected.
 * @param onDspBypassChange Invoked when Direct DSP bypass is toggled.
 * @param onVerifyV6ChunkCrcsChange Invoked when V6 chunk CRC-32 verification is toggled.
 * @param onVerboseDiagnosticsChange Invoked when verbose diagnostics logging is toggled.
 * @param onResetExperimentalControls Invoked to restore default Developer options values (blur, visualiser colours, scale, DSP bypass, CRC, logging).
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SettingsScreen(
    designScheme: AndroidDesignScheme,
    themeMode: AndroidThemeMode,
    resolvedIsDark: Boolean,
    spectrumEnabled: Boolean,
    loopMode: LoopMode,
    shuffleDefault: Boolean,
    eqEnabled: Boolean,
    eqPreset: EqPreset,
    eqGains: FloatArray,
    replayGainMode: ReplayGainMode,
    replayGainPreventClipping: Boolean,
    onlineLookupEnabled: Boolean,
    developerOptionsUnlocked: Boolean = false,
    oledBlackEnabled: Boolean = false,
    blurredArtBackground: Boolean = false,
    artBlurRadiusPx: Int = 16,
    visualizerArtColors: Boolean = false,
    uiScalePercent: Int = 100,
    dspBypassEnabled: Boolean = false,
    verifyV6ChunkCrcs: Boolean = true,
    verboseDiagnostics: Boolean = false,
    onBack: () -> Unit,
    onDesignSchemeChange: (AndroidDesignScheme) -> Unit,
    onThemeModeChange: (AndroidThemeMode) -> Unit,
    onSpectrumChange: (Boolean) -> Unit,
    onLoopChange: (LoopMode) -> Unit,
    onShuffleDefaultChange: (Boolean) -> Unit,
    onEqEnabledChange: (Boolean) -> Unit,
    onEqPresetChange: (EqPreset) -> Unit,
    onEqGainsChange: (FloatArray) -> Unit,
    onReplayGainModeChange: (ReplayGainMode) -> Unit,
    onReplayGainPreventClippingChange: (Boolean) -> Unit,
    onOnlineLookupChange: (Boolean) -> Unit,
    onDeveloperOptionsUnlockedChange: (Boolean) -> Unit = {},
    onOledBlackChange: (Boolean) -> Unit = {},
    onBlurredArtBackgroundChange: (Boolean) -> Unit = {},
    onArtBlurRadiusChange: (Int) -> Unit = {},
    onVisualizerArtColorsChange: (Boolean) -> Unit = {},
    onUiScalePercentChange: (Int) -> Unit = {},
    onDspBypassChange: (Boolean) -> Unit = {},
    onVerifyV6ChunkCrcsChange: (Boolean) -> Unit = {},
    onVerboseDiagnosticsChange: (Boolean) -> Unit = {},
    onResetExperimentalControls: () -> Unit = {},
) {
    var page by remember { mutableStateOf(SettingsPage.ROOT) }
    var subpageParent by remember { mutableStateOf(SettingsPage.ROOT) }
    var searchQuery by remember { mutableStateOf("") }

    val handleBack = {
        when (page) {
            SettingsPage.ROOT -> onBack()
            SettingsPage.CHANGELOG,
            SettingsPage.LICENSES,
            SettingsPage.DEVELOPER -> page = subpageParent
            else -> page = SettingsPage.ROOT
        }
    }
    BackHandler(onBack = handleBack)

    val uriHandler = LocalUriHandler.current
    val context = LocalContext.current
    val sdkInt = Build.VERSION.SDK_INT
    var localGains by remember(eqPreset, eqGains) { mutableStateOf(eqGains.copyOf()) }

    val metrics = AndroidDesignPalettes.metricsFor(designScheme, sdkInt)
    val resolvedScheme = designScheme.resolve(sdkInt)
    val isOledDark = resolvedIsDark && oledBlackEnabled
    val cardColor = when {
        isOledDark -> MaterialTheme.colorScheme.surfaceVariant
        resolvedIsDark -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = if (metrics.useSegmentedGroups) 0.55f else 0.85f)
        else -> MaterialTheme.colorScheme.surfaceVariant
    }
    val borderAlpha = if (resolvedIsDark) metrics.cardBorderAlphaDark else metrics.cardBorderAlphaLight
    val cardBorder = when {
        isOledDark -> BorderStroke(0.75.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.35f))
        borderAlpha > 0.01f -> BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = borderAlpha))
        else -> null
    }
    val segmentedRowBorder = if (isOledDark && metrics.useSegmentedGroups) cardBorder else null
    val groupSpacing = if (metrics.useSegmentedGroups) 2.dp else 0.dp
    val singleCardShape = RoundedCornerShape(metrics.groupOuterRadiusDp.dp)
    val pillShape = RoundedCornerShape(metrics.pillRadiusDp.dp)

    val pageTitle = when (page) {
        SettingsPage.ROOT -> "Settings"
        SettingsPage.APPEARANCE -> "Display & appearance"
        SettingsPage.PLAYBACK -> "Playback"
        SettingsPage.AUDIO_DSP -> "Audio & equalizer"
        SettingsPage.PRIVACY -> "Security & privacy"
        SettingsPage.ABOUT -> "About 7ZLAF Player"
        SettingsPage.CHANGELOG -> "Software changelog"
        SettingsPage.LICENSES -> "Open-source licences"
        SettingsPage.DEVELOPER -> "Developer options"
    }

    Column(
        Modifier
            .fillMaxSize()
            .statusBarsPadding()
            .navigationBarsPadding(),
    ) {
        // Era-aware top bar (colored Material 1 toolbar on Oreo, Holo Blue rule on Holo, circular pill on M3/16)
        val coloredBar = metrics.hasColoredTopBarPreview && page != SettingsPage.ROOT
        Surface(
            color = if (coloredBar) MaterialTheme.colorScheme.primary else Color.Transparent,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Column(Modifier.fillMaxWidth()) {
                Row(
                    Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    val backShape = if (metrics.pillRadiusDp >= 20) CircleShape else RoundedCornerShape(metrics.buttonRadiusDp.dp)
                    Surface(
                        onClick = handleBack,
                        shape = backShape,
                        color = if (coloredBar) {
                            MaterialTheme.colorScheme.onPrimary.copy(alpha = 0.16f)
                        } else {
                            cardColor
                        },
                        border = if (coloredBar) null else cardBorder,
                        modifier = Modifier.size(38.dp),
                    ) {
                        Box(contentAlignment = Alignment.Center) {
                            Icon(
                                Icons.AutoMirrored.Outlined.ArrowBack,
                                contentDescription = "Back",
                                tint = if (coloredBar) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface,
                                modifier = Modifier.size(20.dp),
                            )
                        }
                    }
                    Spacer(Modifier.width(14.dp))
                    Crossfade(
                        targetState = pageTitle,
                        animationSpec = tween(durationMillis = 200, easing = FastOutSlowInEasing),
                        modifier = Modifier.weight(1f),
                        label = "SettingsTitleCrossfade",
                    ) { animatedTitle ->
                        Text(
                            text = animatedTitle,
                            color = if (coloredBar) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onBackground,
                            style = if (animatedTitle == "Settings") {
                                MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold)
                            } else {
                                MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.SemiBold)
                            },
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
                if (metrics.hasSharpHoloRule) {
                    Box(
                        Modifier
                            .fillMaxWidth()
                            .height(2.dp)
                            .background(MaterialTheme.colorScheme.primary),
                    )
                }
            }
        }

        AnimatedContent(
            targetState = page,
            transitionSpec = {
                val targetDepth = settingsPageDepth(targetState, subpageParent)
                val initialDepth = settingsPageDepth(initialState, subpageParent)
                if (targetDepth >= initialDepth) {
                    (slideInHorizontally(tween(280, easing = FastOutSlowInEasing)) { it / 5 } + fadeIn(tween(220))) togetherWith
                        (slideOutHorizontally(tween(240, easing = FastOutSlowInEasing)) { -it / 9 } + fadeOut(tween(180)))
                } else {
                    (slideInHorizontally(tween(260, easing = FastOutSlowInEasing)) { -it / 9 } + fadeIn(tween(200))) togetherWith
                        (slideOutHorizontally(tween(240, easing = FastOutSlowInEasing)) { it / 5 } + fadeOut(tween(180)))
                }.using(SizeTransform(clip = false))
            },
            modifier = Modifier.weight(1f).fillMaxWidth(),
            label = "SettingsSubpageTransition",
        ) { activePage ->
        when (activePage) {
            SettingsPage.ROOT -> {
                val loopLabel = loopMode.name.lowercase().replaceFirstChar { it.uppercase() }
                val activeToneLabel = when {
                    isOledDark -> "OLED Black"
                    resolvedIsDark -> "Dark"
                    else -> "Light"
                }
                val modeLabel = "${themeMode.label} ($activeToneLabel)"
                val groups = buildList {
                    add(
                        listOf(
                            RootCategoryItem(
                                page = SettingsPage.APPEARANCE,
                                title = "Display & appearance",
                                subtitle = "${resolvedScheme.title} • $modeLabel",
                                keywords = "theme dark light system expressive material you holo oreo pie lollipop design scheme preview spectrum visualizer colour color",
                                icon = Icons.Outlined.Palette,
                                badgeBg = Color(0xFF4A73E8),
                            ),
                            RootCategoryItem(
                                page = SettingsPage.PLAYBACK,
                                title = "Playback",
                                subtitle = "Loop: $loopLabel • Shuffle ${if (shuffleDefault) "on" else "off"}",
                                keywords = "loop repeat all one off shuffle queue order playback",
                                icon = Icons.Outlined.Repeat,
                                badgeBg = Color(0xFF2E9E6B),
                            ),
                            RootCategoryItem(
                                page = SettingsPage.AUDIO_DSP,
                                title = "Audio & equalizer",
                                subtitle = "10-band EQ ${if (eqEnabled) "on" else "off"} • ReplayGain: ${replayGainMode.label}",
                                keywords = "audio dsp eq equalizer bass treble preset bands gain sound replaygain loudness normalize peak limiter",
                                icon = Icons.Outlined.Equalizer,
                                badgeBg = Color(0xFFE0943A),
                            ),
                        ),
                    )
                    add(
                        listOf(
                            RootCategoryItem(
                                page = SettingsPage.PRIVACY,
                                title = "Security & privacy",
                                subtitle = "Online metadata lookup (${if (onlineLookupEnabled) "enabled" else "off"}) • Permissions",
                                keywords = "privacy network internet https lookup musicbrainz itunes cover art metadata",
                                icon = Icons.Outlined.Security,
                                badgeBg = Color(0xFF3CA39C),
                            ),
                        ),
                    )
                    add(
                        listOf(
                            RootCategoryItem(
                                page = SettingsPage.CHANGELOG,
                                title = "Software changelog",
                                subtitle = "What's new in v${AboutChangelog.latest().version} • Release history",
                                keywords = "changelog what's new updates version release history notes",
                                icon = Icons.Outlined.SystemUpdate,
                                badgeBg = Color(0xFF7B61FF),
                            ),
                            RootCategoryItem(
                                page = SettingsPage.ABOUT,
                                title = "About 7ZLAF Player",
                                subtitle = "v${BuildConfig.VERSION_NAME} • Open-source licences • GitHub",
                                keywords = "about version licences licenses mit 0bsd apache github copyright contributors",
                                icon = Icons.Outlined.PhoneAndroid,
                                badgeBg = Color(0xFF5F7D95),
                            ),
                        ),
                    )
                    if (developerOptionsUnlocked) {
                        add(
                            listOf(
                                RootCategoryItem(
                                    page = SettingsPage.DEVELOPER,
                                    title = "Developer options",
                                    subtitle = "OLED Black mode ${if (oledBlackEnabled) "on" else "off"} • Experimental controls",
                                    keywords = "developer options oled amoled pure black pitch dark experimental debug",
                                    icon = Icons.Outlined.Build,
                                    badgeBg = Color(0xFF26A69A),
                                ),
                            ),
                        )
                    }
                }

                val needle = searchQuery.trim().lowercase()
                val filteredGroups = if (needle.isEmpty()) {
                    groups
                } else {
                    groups.mapNotNull { grp ->
                        grp.filter { item ->
                            item.title.lowercase().contains(needle) ||
                                item.subtitle.lowercase().contains(needle) ||
                                item.keywords.contains(needle)
                        }.takeIf { it.isNotEmpty() }
                    }
                }

                Column(
                    Modifier
                        .fillMaxSize()
                        .padding(horizontal = 16.dp)
                        .verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    Spacer(Modifier.height(2.dp))
                    Surface(
                        shape = pillShape,
                        color = cardColor,
                        border = cardBorder,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Row(
                            Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 16.dp, vertical = 12.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Icon(
                                Icons.Outlined.Search,
                                contentDescription = "Search settings",
                                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.size(20.dp),
                            )
                            Spacer(Modifier.width(12.dp))
                            Box(Modifier.weight(1f)) {
                                if (searchQuery.isEmpty()) {
                                    Text(
                                        "Search settings",
                                        style = MaterialTheme.typography.bodyLarge,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    )
                                }
                                BasicTextField(
                                    value = searchQuery,
                                    onValueChange = { searchQuery = it },
                                    singleLine = true,
                                    textStyle = MaterialTheme.typography.bodyLarge.copy(
                                        color = MaterialTheme.colorScheme.onSurface,
                                    ),
                                    cursorBrush = SolidColor(MaterialTheme.colorScheme.primary),
                                    modifier = Modifier.fillMaxWidth(),
                                )
                            }
                            if (searchQuery.isNotEmpty()) {
                                IconButton(
                                    onClick = { searchQuery = "" },
                                    modifier = Modifier.size(24.dp),
                                ) {
                                    Icon(
                                        Icons.Outlined.Close,
                                        contentDescription = "Clear search",
                                        modifier = Modifier.size(18.dp),
                                    )
                                }
                            }
                        }
                    }

                    if (filteredGroups.isEmpty()) {
                        Surface(
                            shape = singleCardShape,
                            color = cardColor,
                            border = cardBorder,
                            modifier = Modifier.fillMaxWidth(),
                        ) {
                            Text(
                                "No matching settings found for \"$searchQuery\".",
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.padding(20.dp),
                            )
                        }
                    } else {
                        filteredGroups.forEach { grp ->
                            GroupContainer(metrics = metrics, border = cardBorder) {
                                grp.forEachIndexed { idx, item ->
                                    if (idx > 0 && !metrics.useSegmentedGroups) {
                                        GroupDivider()
                                    }
                                    RootCategoryRow(
                                        item = item,
                                        shape = metrics.groupItemShape(idx, grp.size),
                                        containerColor = cardColor,
                                        border = segmentedRowBorder,
                                        badgeShape = if (metrics.groupOuterRadiusDp <= 4) {
                                            RoundedCornerShape(metrics.groupOuterRadiusDp.dp)
                                        } else {
                                            CircleShape
                                        },
                                        onClick = {
                                            subpageParent = SettingsPage.ROOT
                                            page = item.page
                                        },
                                    )
                                }
                            }
                        }
                    }
                    Spacer(Modifier.height(20.dp))
                }
            }

            SettingsPage.APPEARANCE -> Column(
                Modifier
                    .fillMaxSize()
                    .padding(horizontal = 16.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                SectionLabel("Dark & light theme")
                Surface(
                    shape = singleCardShape,
                    color = cardColor,
                    border = cardBorder,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Column(Modifier.fillMaxWidth().padding(14.dp)) {
                        Row(
                            Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            AndroidThemeMode.entries.forEach { mode ->
                                val selected = themeMode == mode
                                val modeIcon = when (mode) {
                                    AndroidThemeMode.SYSTEM -> Icons.Outlined.BrightnessAuto
                                    AndroidThemeMode.LIGHT -> Icons.Outlined.LightMode
                                    AndroidThemeMode.DARK -> Icons.Outlined.DarkMode
                                }
                                val chipShape = RoundedCornerShape(metrics.buttonRadiusDp.coerceAtLeast(4).dp)
                                Surface(
                                    onClick = { onThemeModeChange(mode) },
                                    shape = chipShape,
                                    color = if (selected) {
                                        MaterialTheme.colorScheme.primaryContainer
                                    } else {
                                        MaterialTheme.colorScheme.surface.copy(alpha = if (resolvedIsDark) 0.45f else 0.9f)
                                    },
                                    border = BorderStroke(
                                        width = if (selected) 1.5.dp else 1.dp,
                                        color = if (selected) {
                                            MaterialTheme.colorScheme.primary
                                        } else {
                                            MaterialTheme.colorScheme.outlineVariant
                                        },
                                    ),
                                    modifier = Modifier.weight(1f),
                                ) {
                                    Column(
                                        Modifier.padding(vertical = 10.dp, horizontal = 6.dp),
                                        horizontalAlignment = Alignment.CenterHorizontally,
                                    ) {
                                        Icon(
                                            modeIcon,
                                            contentDescription = null,
                                            tint = if (selected) {
                                                MaterialTheme.colorScheme.onPrimaryContainer
                                            } else {
                                                MaterialTheme.colorScheme.onSurfaceVariant
                                            },
                                            modifier = Modifier.size(20.dp),
                                        )
                                        Spacer(Modifier.height(4.dp))
                                        Text(
                                            mode.label,
                                            style = MaterialTheme.typography.labelLarge,
                                            fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
                                            color = if (selected) {
                                                MaterialTheme.colorScheme.onPrimaryContainer
                                            } else {
                                                MaterialTheme.colorScheme.onSurface
                                            },
                                            maxLines = 1,
                                        )
                                    }
                                }
                            }
                        }
                        Spacer(Modifier.height(8.dp))
                        Text(
                            "Active mode: ${when {
                                isOledDark -> "OLED Black"
                                resolvedIsDark -> "Dark"
                                else -> "Light"
                            }} • Tap any Android version preview card below to apply its design scheme.",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }

                SectionLabel("Visualizer")
                SegmentedSwitchTile(
                    shape = singleCardShape,
                    containerColor = cardColor,
                    border = cardBorder,
                    icon = Icons.Outlined.GraphicEq,
                    title = "Spectrum visualizer",
                    subtitle = "Show 15-band log-frequency post-EQ bars on the player screen",
                    checked = spectrumEnabled,
                    onCheckedChange = onSpectrumChange,
                )

                SectionLabel("Android design scheme (tap preview to select)")
                Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    AndroidDesignScheme.entries.forEach { candidate ->
                        DesignSchemePreviewCard(
                            scheme = candidate,
                            selected = designScheme == candidate,
                            resolvedIsDark = resolvedIsDark,
                            oledBlackEnabled = oledBlackEnabled,
                            sdkInt = sdkInt,
                            onClick = { onDesignSchemeChange(candidate) },
                        )
                    }
                }
                Spacer(Modifier.height(24.dp))
            }

            SettingsPage.PLAYBACK -> Column(
                Modifier
                    .fillMaxSize()
                    .padding(horizontal = 16.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                SectionLabel("Queue behaviour")
                GroupContainer(metrics = metrics, border = cardBorder) {
                    Surface(
                        shape = metrics.groupItemShape(0, 2),
                        color = cardColor,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Column(Modifier.fillMaxWidth().padding(horizontal = 18.dp, vertical = 14.dp)) {
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Icon(
                                    Icons.Outlined.Repeat,
                                    contentDescription = null,
                                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                    modifier = Modifier.size(22.dp),
                                )
                                Spacer(Modifier.width(14.dp))
                                Column {
                                    Text("Default loop mode", style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.Medium)
                                    Text(
                                        "Active loop mode applied on startup",
                                        style = MaterialTheme.typography.bodySmall,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    )
                                }
                            }
                            Spacer(Modifier.height(10.dp))
                            FlowRow(
                                modifier = Modifier.padding(start = 36.dp),
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                verticalArrangement = Arrangement.spacedBy(4.dp),
                            ) {
                                LoopMode.entries.forEach { mode ->
                                    SettingsFilterChip(
                                        selected = loopMode == mode,
                                        resolvedIsDark = resolvedIsDark,
                                        onClick = { onLoopChange(mode) },
                                        label = mode.name,
                                    )
                                }
                            }
                        }
                    }
                    if (!metrics.useSegmentedGroups) GroupDivider()
                    SegmentedSwitchTile(
                        shape = metrics.groupItemShape(1, 2),
                        containerColor = cardColor,
                        border = null,
                        icon = Icons.Outlined.Shuffle,
                        title = "Shuffle new queues",
                        subtitle = "Fisher-Yates play order permutation while keeping queue list canonical",
                        checked = shuffleDefault,
                        onCheckedChange = onShuffleDefaultChange,
                    )
                }
                Spacer(Modifier.height(20.dp))
            }

            SettingsPage.AUDIO_DSP -> Column(
                Modifier
                    .fillMaxSize()
                    .padding(horizontal = 16.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(14.dp),
            ) {
                Spacer(Modifier.height(2.dp))
                Surface(
                    onClick = { onEqEnabledChange(!eqEnabled) },
                    shape = pillShape,
                    color = if (eqEnabled) {
                        MaterialTheme.colorScheme.primaryContainer
                    } else {
                        cardColor
                    },
                    border = if (eqEnabled) null else cardBorder,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 20.dp, vertical = 14.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Column(Modifier.weight(1f)) {
                            Text(
                                "Use 10-band equalizer",
                                style = MaterialTheme.typography.titleMedium,
                                color = if (eqEnabled) {
                                    MaterialTheme.colorScheme.onPrimaryContainer
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                            Text(
                                if (eqEnabled) "RBJ peaking EQ active" else "Zero-cost DSP bypass active",
                                style = MaterialTheme.typography.bodySmall,
                                color = if (eqEnabled) {
                                    MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = 0.8f)
                                } else {
                                    MaterialTheme.colorScheme.onSurfaceVariant
                                },
                            )
                        }
                        Switch(
                            checked = eqEnabled,
                            onCheckedChange = onEqEnabledChange,
                            modifier = Modifier.semantics { contentDescription = "10-band EQ" },
                        )
                    }
                }

                SectionLabel("ReplayGain 2.0")
                GroupContainer(metrics = metrics, border = cardBorder) {
                    Surface(
                        shape = metrics.groupItemShape(0, 2),
                        color = cardColor,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Column(Modifier.fillMaxWidth().padding(horizontal = 18.dp, vertical = 14.dp)) {
                            Text("Normalization mode", style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.Medium)
                            Text(
                                "Auto uses album gain inside multi-track 7ZLAF v6 albums (sequential) and track gain otherwise",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                            Spacer(Modifier.height(10.dp))
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                verticalArrangement = Arrangement.spacedBy(4.dp),
                            ) {
                                ReplayGainMode.entries.forEach { mode ->
                                    SettingsFilterChip(
                                        selected = replayGainMode == mode,
                                        resolvedIsDark = resolvedIsDark,
                                        onClick = { onReplayGainModeChange(mode) },
                                        label = mode.label,
                                    )
                                }
                            }
                        }
                    }
                    if (!metrics.useSegmentedGroups) GroupDivider()
                    SegmentedSwitchTile(
                        shape = metrics.groupItemShape(1, 2),
                        containerColor = cardColor,
                        border = null,
                        icon = Icons.Outlined.GraphicEq,
                        title = "Prevent clipping",
                        subtitle = "Clamp ReplayGain boost using stored track/album peak value",
                        checked = replayGainPreventClipping,
                        onCheckedChange = onReplayGainPreventClippingChange,
                    )
                }

                if (dspBypassEnabled) {
                    Surface(
                        shape = singleCardShape,
                        color = MaterialTheme.colorScheme.secondaryContainer,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Text(
                            "Direct DSP bypass is active in Developer options — software volume, 10-band EQ, and ReplayGain 2.0 are currently bypassed.",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSecondaryContainer,
                            modifier = Modifier.padding(14.dp),
                        )
                    }
                }
                SectionLabel("Equalizer preset")
                Surface(
                    shape = singleCardShape,
                    color = cardColor,
                    border = cardBorder,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Column(Modifier.fillMaxWidth().padding(18.dp)) {
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            EqPreset.entries.forEach { preset ->
                                SettingsFilterChip(
                                    selected = eqPreset == preset,
                                    resolvedIsDark = resolvedIsDark,
                                    onClick = {
                                        preset.gains()?.let { localGains = it.copyOf() }
                                        onEqPresetChange(preset)
                                    },
                                    label = preset.label,
                                )
                            }
                        }
                        if (eqPreset == EqPreset.CUSTOM) {
                            Spacer(Modifier.height(12.dp))
                            EqBands.LABELS.forEachIndexed { index, label ->
                                var band by remember(localGains) { mutableFloatStateOf(localGains.getOrElse(index) { 0f }) }
                                Text("$label Hz — ${"%.1f".format(band)} dB", style = MaterialTheme.typography.bodySmall)
                                Slider(
                                    value = band,
                                    onValueChange = {
                                        band = it
                                        localGains[index] = it
                                        onEqGainsChange(localGains.copyOf())
                                    },
                                    onValueChangeFinished = {
                                        localGains[index] = band
                                        onEqGainsChange(localGains.copyOf())
                                    },
                                    valueRange = EqBands.MIN_DB..EqBands.MAX_DB,
                                )
                            }
                        }
                    }
                }
                Spacer(Modifier.height(20.dp))
            }

            SettingsPage.PRIVACY -> Column(
                Modifier
                    .fillMaxSize()
                    .padding(horizontal = 16.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                SectionLabel("Network access")
                GroupContainer(metrics = metrics, border = cardBorder) {
                    SegmentedSwitchTile(
                        shape = metrics.groupItemShape(0, 2),
                        containerColor = cardColor,
                        border = null,
                        icon = Icons.Outlined.Security,
                        title = "Allow online metadata lookup",
                        subtitle = "Query MusicBrainz, Cover Art Archive, and iTunes over HTTPS when you tap Lookup in the tag editor",
                        checked = onlineLookupEnabled,
                        onCheckedChange = onOnlineLookupChange,
                    )
                    if (!metrics.useSegmentedGroups) GroupDivider()
                    Surface(
                        shape = metrics.groupItemShape(1, 2),
                        color = cardColor,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Text(
                            "Zero background telemetry: INTERNET permission is never used during playback or browsing, and is only invoked on explicit manual tag lookup when enabled above.",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(18.dp),
                        )
                    }
                }
                Spacer(Modifier.height(20.dp))
            }

            SettingsPage.ABOUT -> {
                val latest = AboutChangelog.latest()
                val unlocker = remember { VersionTapUnlocker() }
                var tapHint by remember { mutableStateOf<String?>(null) }
                var activeToast by remember { mutableStateOf<Toast?>(null) }
                val handleVersionTap = {
                    when (val result = unlocker.onTap(SystemClock.elapsedRealtime(), developerOptionsUnlocked)) {
                        VersionTapUnlocker.TapResult.FirstTap -> Unit
                        is VersionTapUnlocker.TapResult.Countdown -> {
                            val msg = if (result.remaining == 1) {
                                "1 more tap to unlock Developer options"
                            } else {
                                "${result.remaining} more taps to unlock Developer options"
                            }
                            tapHint = msg
                            activeToast?.cancel()
                            activeToast = Toast.makeText(context, msg, Toast.LENGTH_SHORT).also { it.show() }
                        }
                        VersionTapUnlocker.TapResult.UnlockedNow -> {
                            onDeveloperOptionsUnlockedChange(true)
                            tapHint = "Developer options unlocked"
                            activeToast?.cancel()
                            activeToast = Toast.makeText(context, "Developer options unlocked!", Toast.LENGTH_SHORT).also { it.show() }
                        }
                        VersionTapUnlocker.TapResult.AlreadyUnlocked -> {
                            val msg = "Developer options are already enabled"
                            tapHint = msg
                            activeToast?.cancel()
                            activeToast = Toast.makeText(context, msg, Toast.LENGTH_SHORT).also { it.show() }
                        }
                    }
                }
                Column(
                    Modifier
                        .fillMaxSize()
                        .padding(horizontal = 16.dp)
                        .verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    Spacer(Modifier.height(2.dp))
                    Surface(
                        onClick = handleVersionTap,
                        shape = singleCardShape,
                        color = cardColor,
                        border = cardBorder,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Row(
                            Modifier.fillMaxWidth().padding(18.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Surface(
                                shape = RoundedCornerShape(metrics.artworkRadiusDp.coerceAtMost(16).dp),
                                color = Color(0xFF0F1722),
                                modifier = Modifier.size(58.dp),
                            ) {
                                Image(
                                    painter = painterResource(R.drawable.player_logo),
                                    contentDescription = null,
                                    modifier = Modifier.fillMaxSize().padding(6.dp),
                                )
                            }
                            Spacer(Modifier.width(16.dp))
                            Column(
                                Modifier
                                    .weight(1f)
                                    .semantics { contentDescription = "App version ${BuildConfig.VERSION_NAME}" },
                            ) {
                                Text("7ZLAF Player", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
                                Text(
                                    "Version ${BuildConfig.VERSION_NAME}",
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = MaterialTheme.colorScheme.primary,
                                )
                                Text(
                                    "A player port of 7ZLAF Studio",
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                                tapHint?.let { hint ->
                                    Spacer(Modifier.height(4.dp))
                                    Text(
                                        hint,
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.primary,
                                        fontWeight = FontWeight.Medium,
                                    )
                                }
                            }
                        }
                    }

                    if (developerOptionsUnlocked) {
                        GroupContainer(metrics = metrics, border = cardBorder) {
                            SegmentedNavTile(
                                shape = singleCardShape,
                                containerColor = cardColor,
                                border = segmentedRowBorder,
                                icon = Icons.Outlined.Build,
                                title = "Developer options",
                                subtitle = "OLED Black mode (${if (oledBlackEnabled) "on" else "off"})",
                                onClick = {
                                    subpageParent = SettingsPage.ABOUT
                                    page = SettingsPage.DEVELOPER
                                },
                            )
                        }
                    }

                    SectionLabel("Software & links")
                    GroupContainer(metrics = metrics, border = cardBorder) {
                        SegmentedNavTile(
                            shape = metrics.groupItemShape(0, 3),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.History,
                            title = "Software changelog",
                            subtitle = "v${latest.version} — ${latest.title}",
                            onClick = {
                                subpageParent = SettingsPage.ABOUT
                                page = SettingsPage.CHANGELOG
                            },
                        )
                        if (!metrics.useSegmentedGroups) GroupDivider()
                        SegmentedNavTile(
                            shape = metrics.groupItemShape(1, 3),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.Description,
                            title = "Open-source licences",
                            subtitle = "View full bundled ${AboutLicenses.ASSET_NAME}",
                            onClick = {
                                subpageParent = SettingsPage.ABOUT
                                page = SettingsPage.LICENSES
                            },
                        )
                        if (!metrics.useSegmentedGroups) GroupDivider()
                        SegmentedNavTile(
                            shape = metrics.groupItemShape(2, 3),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.AutoMirrored.Outlined.OpenInNew,
                            title = "GitHub repository",
                            subtitle = "github.com/TenPandaBNM/7ZLAF-Studio-Portable",
                            trailingIcon = Icons.AutoMirrored.Outlined.OpenInNew,
                            onClick = { uriHandler.openUri(REPO_URL) },
                        )
                    }

                    SectionLabel(AboutLicenses.SUMMARY_LINES.first())
                    Surface(
                        shape = singleCardShape,
                        color = cardColor,
                        border = cardBorder,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Column(Modifier.fillMaxWidth().padding(18.dp)) {
                            AboutLicenses.SUMMARY_LINES.drop(1).forEachIndexed { idx, line ->
                                if (idx > 0) Spacer(Modifier.height(8.dp))
                                Text(line, style = MaterialTheme.typography.bodySmall)
                            }
                        }
                    }
                    Spacer(Modifier.height(20.dp))
                }
            }

            SettingsPage.CHANGELOG -> Column(
                Modifier
                    .fillMaxSize()
                    .padding(horizontal = 16.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Text(
                    "Release notes for 7ZLAF Player on Android.",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(horizontal = 4.dp),
                )
                val entries = AboutChangelog.RELEASES
                GroupContainer(metrics = metrics, border = cardBorder) {
                    entries.forEachIndexed { idx, entry ->
                        if (idx > 0 && !metrics.useSegmentedGroups) GroupDivider()
                        Surface(
                            shape = metrics.groupItemShape(idx, entries.size),
                            color = cardColor,
                            modifier = Modifier.fillMaxWidth(),
                        ) {
                            Column(Modifier.fillMaxWidth().padding(18.dp)) {
                                Text(
                                    "v${entry.version}",
                                    style = MaterialTheme.typography.labelLarge,
                                    color = MaterialTheme.colorScheme.primary,
                                    fontWeight = FontWeight.Bold,
                                )
                                Spacer(Modifier.height(2.dp))
                                Text(entry.title, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
                                entry.highlights.forEach { bullet ->
                                    Spacer(Modifier.height(6.dp))
                                    Text("• $bullet", style = MaterialTheme.typography.bodySmall)
                                }
                            }
                        }
                    }
                }
                Spacer(Modifier.height(20.dp))
            }

            SettingsPage.LICENSES -> OpenSourceLicencesContent(
                cardColor = cardColor,
                cardBorder = cardBorder,
                singleCardShape = singleCardShape,
                pillShape = pillShape,
            )

            SettingsPage.DEVELOPER -> {
                val playerPrefs = remember(context) { PlayerPreferences(context) }
                var selectedDecoderPref by remember(playerPrefs) {
                    mutableStateOf(playerPrefs.standardDecoderPreference)
                }
                var diagTick by remember { mutableIntStateOf(StudioDiagnosticsLog.revision()) }
                val activeDecoderBackend = remember(diagTick, playerPrefs) {
                    playerPrefs.lastActiveDecoderBackend
                }
                val inprocAvailable = remember(diagTick) {
                    InprocMediaCodecProber.availableInprocDecoders()
                }
                val logText = remember(diagTick, verboseDiagnostics) {
                    StudioDiagnosticsLog.snapshotText().ifBlank { "No diagnostics recorded yet." }
                }
                val hwReport = remember(diagTick, dspBypassEnabled, verifyV6ChunkCrcs, uiScalePercent, oledBlackEnabled, selectedDecoderPref, activeDecoderBackend) {
                    buildString {
                        append(
                            StudioDiagnosticsLog.buildHardwareInventoryReport(
                                dspBypass = dspBypassEnabled,
                                verifyV6Crc = verifyV6ChunkCrcs,
                                uiScalePercent = uiScalePercent,
                                oledBlack = oledBlackEnabled,
                            ),
                        )
                        appendLine()
                        append(
                            "Standard decoder: pref=${selectedDecoderPref.label} | " +
                                "active=${activeDecoderBackend ?: "none yet"} | " +
                                "inproc=${inprocAvailable.size} | " +
                                "symphoniaLoaded=${SymphoniaJniBridge.isLoaded()}",
                        )
                    }
                }
                fun copyToClipboard(label: String, text: String) {
                    val cb = context.getSystemService(android.content.Context.CLIPBOARD_SERVICE) as? android.content.ClipboardManager
                    cb?.setPrimaryClip(android.content.ClipData.newPlainText(label, text))
                    Toast.makeText(context, "$label copied", Toast.LENGTH_SHORT).show()
                }
                val scaleOptions = listOf(90 to "90%", 100 to "Auto (100%)", 110 to "110%", 125 to "125%")

                Column(
                    Modifier
                        .fillMaxSize()
                        .padding(horizontal = 16.dp)
                        .verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    SectionLabel("Display & visuals")
                    GroupContainer(metrics = metrics, border = cardBorder) {
                        SegmentedSwitchTile(
                            shape = metrics.groupItemShape(0, 3),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.DarkMode,
                            title = "OLED Black mode",
                            subtitle = "Use pure #000000 pixel-off black surfaces across the player, queue, and settings in dark mode",
                            checked = oledBlackEnabled,
                            onCheckedChange = onOledBlackChange,
                        )
                        if (!metrics.useSegmentedGroups) GroupDivider()
                        SegmentedSwitchTile(
                            shape = metrics.groupItemShape(1, 3),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.Palette,
                            title = "Blurred album art background",
                            subtitle = "Soft-focus cover art wash behind the player screen",
                            checked = blurredArtBackground,
                            onCheckedChange = onBlurredArtBackgroundChange,
                        )
                        if (!metrics.useSegmentedGroups) GroupDivider()
                        SegmentedSwitchTile(
                            shape = metrics.groupItemShape(2, 3),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.GraphicEq,
                            title = "Album art colours for visualiser",
                            subtitle = "24-bin dual-hue spectrum gradient extracted from active cover art",
                            checked = visualizerArtColors,
                            onCheckedChange = onVisualizerArtColorsChange,
                        )
                    }

                    if (blurredArtBackground) {
                        Surface(
                            shape = singleCardShape,
                            color = cardColor,
                            border = cardBorder,
                            modifier = Modifier.fillMaxWidth(),
                        ) {
                            Column(Modifier.fillMaxWidth().padding(18.dp)) {
                                Text(
                                    "Background blur radius: ${artBlurRadiusPx} px",
                                    style = MaterialTheme.typography.bodyMedium,
                                    fontWeight = FontWeight.Medium,
                                )
                                Slider(
                                    value = artBlurRadiusPx.toFloat(),
                                    onValueChange = { onArtBlurRadiusChange(it.toInt().coerceIn(4, 24)) },
                                    valueRange = 4f..24f,
                                )
                            }
                        }
                    }

                    Surface(
                        shape = singleCardShape,
                        color = cardColor,
                        border = cardBorder,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Column(Modifier.fillMaxWidth().padding(18.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            Text("UI scale", style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.Medium)
                            Text(
                                "Proportional interface density override (desktop Theme.ui-scale parity).",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                verticalArrangement = Arrangement.spacedBy(6.dp),
                            ) {
                                scaleOptions.forEach { (pct, label) ->
                                    SettingsFilterChip(
                                        selected = uiScalePercent == pct,
                                        resolvedIsDark = resolvedIsDark,
                                        onClick = { onUiScalePercentChange(pct) },
                                        label = label,
                                    )
                                }
                            }
                        }
                    }

                    SectionLabel("Audio & container pipeline")
                    GroupContainer(metrics = metrics, border = cardBorder) {
                        SegmentedSwitchTile(
                            shape = metrics.groupItemShape(0, 3),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.Equalizer,
                            title = "Direct DSP bypass",
                            subtitle = "Bypass software volume, 10-band EQ, and ReplayGain to write untouched PCM frames to AudioTrack (Android AudioFlinger mixer may still resample)",
                            checked = dspBypassEnabled,
                            onCheckedChange = onDspBypassChange,
                        )
                        if (!metrics.useSegmentedGroups) GroupDivider()
                        SegmentedSwitchTile(
                            shape = metrics.groupItemShape(1, 3),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.VerifiedUser,
                            title = "Verify V6 chunk CRC-32",
                            subtitle = "Validate per-chunk CRC-32 integrity on .7ZLAF v6 album decode",
                            checked = verifyV6ChunkCrcs,
                            onCheckedChange = onVerifyV6ChunkCrcsChange,
                        )
                        if (!metrics.useSegmentedGroups) GroupDivider()
                        Surface(
                            shape = metrics.groupItemShape(2, 3),
                            color = cardColor,
                            border = segmentedRowBorder,
                            modifier = Modifier.fillMaxWidth(),
                        ) {
                            Column(
                                Modifier.fillMaxWidth().padding(horizontal = 18.dp, vertical = 14.dp),
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                Text(
                                    "Standard-format decoder backend",
                                    style = MaterialTheme.typography.bodyLarge,
                                    fontWeight = FontWeight.Medium,
                                )
                                Text(
                                    "Choose how non-.7ZLAF audio (FLAC, MP3, AAC, M4A, Ogg, WAV, AIFF) is decoded. Takes effect on the next track load.",
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                                FlowRow(
                                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                                    verticalArrangement = Arrangement.spacedBy(6.dp),
                                ) {
                                    StandardDecoderPreference.entries.forEach { option ->
                                        SettingsFilterChip(
                                            selected = selectedDecoderPref == option,
                                            resolvedIsDark = resolvedIsDark,
                                            onClick = {
                                                selectedDecoderPref = option
                                                playerPrefs.standardDecoderPreference = option
                                                diagTick++
                                            },
                                            label = option.label,
                                        )
                                    }
                                }
                                HorizontalDivider(
                                    color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f),
                                    modifier = Modifier.padding(vertical = 4.dp),
                                )
                                Row(
                                    Modifier.fillMaxWidth(),
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.SpaceBetween,
                                ) {
                                    Column(Modifier.weight(1f)) {
                                        Text(
                                            "Active decoder telemetry",
                                            style = MaterialTheme.typography.labelLarge,
                                            fontWeight = FontWeight.SemiBold,
                                        )
                                        Text(
                                            "Backend: ${activeDecoderBackend ?: "No standard-format track decoded yet."}",
                                            style = MaterialTheme.typography.bodySmall.copy(
                                                fontFamily = FontFamily.Monospace,
                                            ),
                                            color = MaterialTheme.colorScheme.primary,
                                        )
                                        Text(
                                            "OS in-proc codecs: ${if (inprocAvailable.isEmpty()) "none" else inprocAvailable.values.joinToString(", ")} • Symphonia loaded: ${if (SymphoniaJniBridge.isLoaded()) "yes" else "no"}",
                                            style = MaterialTheme.typography.labelSmall,
                                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                                        )
                                    }
                                    IconButton(onClick = { diagTick++ }) {
                                        Icon(
                                            Icons.Outlined.Refresh,
                                            contentDescription = "Refresh decoder telemetry",
                                        )
                                    }
                                }
                            }
                        }
                    }

                    SectionLabel("Diagnostics & hardware inventory")
                    SegmentedSwitchTile(
                        shape = singleCardShape,
                        containerColor = cardColor,
                        border = cardBorder,
                        icon = Icons.Outlined.Build,
                        title = "Verbose diagnostics logging",
                        subtitle = "Include progressive unpack timings and gapless transition events",
                        checked = verboseDiagnostics,
                        onCheckedChange = {
                            onVerboseDiagnosticsChange(it)
                            diagTick++
                        },
                    )

                    Surface(
                        shape = singleCardShape,
                        color = cardColor,
                        border = cardBorder,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Column(Modifier.fillMaxWidth().padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            Text("Session diagnostics log", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
                            Surface(
                                shape = RoundedCornerShape(10.dp),
                                color = MaterialTheme.colorScheme.background,
                                border = cardBorder,
                                modifier = Modifier.fillMaxWidth(),
                            ) {
                                Text(
                                    logText,
                                    modifier = Modifier.padding(10.dp),
                                    style = MaterialTheme.typography.labelSmall.copy(fontFamily = FontFamily.Monospace),
                                    color = MaterialTheme.colorScheme.onBackground,
                                )
                            }
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                OutlinedButton(onClick = { diagTick++ }) {
                                    Icon(Icons.Outlined.Refresh, contentDescription = null, modifier = Modifier.size(16.dp))
                                    Spacer(Modifier.width(4.dp))
                                    Text("Refresh", maxLines = 1)
                                }
                                OutlinedButton(onClick = { copyToClipboard("Diagnostics log", logText) }) {
                                    Icon(Icons.Outlined.ContentCopy, contentDescription = null, modifier = Modifier.size(16.dp))
                                    Spacer(Modifier.width(4.dp))
                                    Text("Copy", maxLines = 1)
                                }
                                TextButton(onClick = { StudioDiagnosticsLog.clear(); diagTick++ }) {
                                    Text("Clear", maxLines = 1)
                                }
                            }
                        }
                    }

                    Surface(
                        shape = singleCardShape,
                        color = cardColor,
                        border = cardBorder,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Column(Modifier.fillMaxWidth().padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            Text("Hardware & decoder inventory", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
                            Surface(
                                shape = RoundedCornerShape(10.dp),
                                color = MaterialTheme.colorScheme.background,
                                border = cardBorder,
                                modifier = Modifier.fillMaxWidth(),
                            ) {
                                Text(
                                    hwReport,
                                    modifier = Modifier.padding(10.dp),
                                    style = MaterialTheme.typography.labelSmall.copy(fontFamily = FontFamily.Monospace),
                                    color = MaterialTheme.colorScheme.onBackground,
                                )
                            }
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                OutlinedButton(onClick = { diagTick++ }) {
                                    Icon(Icons.Outlined.Refresh, contentDescription = null, modifier = Modifier.size(16.dp))
                                    Spacer(Modifier.width(4.dp))
                                    Text("Refresh", maxLines = 1)
                                }
                                OutlinedButton(onClick = { copyToClipboard("Hardware report", hwReport) }) {
                                    Icon(Icons.Outlined.ContentCopy, contentDescription = null, modifier = Modifier.size(16.dp))
                                    Spacer(Modifier.width(4.dp))
                                    Text("Copy report", maxLines = 1)
                                }
                            }
                        }
                    }

                    SectionLabel("Developer menu")
                    GroupContainer(metrics = metrics, border = cardBorder) {
                        SegmentedNavTile(
                            shape = metrics.groupItemShape(0, 2),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.Refresh,
                            title = "Reset experimental controls",
                            subtitle = "Restore default blur, visualiser colours, UI scale, DSP bypass, CRC, and logging",
                            onClick = {
                                onResetExperimentalControls()
                                selectedDecoderPref = StandardDecoderPreference.AUTO
                                playerPrefs.standardDecoderPreference = StandardDecoderPreference.AUTO
                                diagTick++
                            },
                        )
                        if (!metrics.useSegmentedGroups) GroupDivider()
                        SegmentedNavTile(
                            shape = metrics.groupItemShape(1, 2),
                            containerColor = cardColor,
                            border = segmentedRowBorder,
                            icon = Icons.Outlined.Close,
                            title = "Hide Developer options",
                            subtitle = "Reset experimental controls, turn off OLED Black mode, and lock this menu",
                            onClick = {
                                onResetExperimentalControls()
                                selectedDecoderPref = StandardDecoderPreference.AUTO
                                playerPrefs.standardDecoderPreference = StandardDecoderPreference.AUTO
                                onOledBlackChange(false)
                                onDeveloperOptionsUnlockedChange(false)
                                page = SettingsPage.ROOT
                            },
                        )
                    }
                    Spacer(Modifier.height(20.dp))
                }
            }
        }
        }
    }
}

/**
 * Interactive Android design-scheme selection card displaying a live miniature UI preview of
 * [scheme] in the active tone (`Dark` or `Light`) alongside a compact opposite-tone swatch.
 *
 * @param scheme Candidate [AndroidDesignScheme] represented by this card.
 * @param selected Whether [scheme] is currently active; renders an accented border and `Active` badge.
 * @param resolvedIsDark Effective dark-mode flag used to select the primary preview palette.
 * @param oledBlackEnabled Whether pure `#000000` OLED surfaces are applied in dark-mode previews.
 * @param sdkInt Device API level used to resolve [AndroidDesignScheme.AUTO] and dynamic color schemes.
 * @param onClick Invoked when the user taps the card to apply [scheme].
 */
@Composable
private fun DesignSchemePreviewCard(
    scheme: AndroidDesignScheme,
    selected: Boolean,
    resolvedIsDark: Boolean,
    oledBlackEnabled: Boolean = false,
    sdkInt: Int,
    onClick: () -> Unit,
) {
    val context = LocalContext.current
    val resolvedTarget = scheme.resolve(sdkInt)
    val itemMetrics = AndroidDesignPalettes.metricsFor(resolvedTarget, sdkInt)
    val activeColors = AndroidDesignPalettes.colorSchemeFor(
        resolvedTarget,
        resolvedIsDark,
        context,
        sdkInt,
        oledBlack = oledBlackEnabled,
    )
    val pairedColors = AndroidDesignPalettes.colorSchemeFor(
        resolvedTarget,
        !resolvedIsDark,
        context,
        sdkInt,
        oledBlack = oledBlackEnabled,
    )

    val outerRadius = itemMetrics.groupOuterRadiusDp.coerceAtLeast(2).dp
    val cardShape = RoundedCornerShape(outerRadius)
    val badgeText = if (scheme == AndroidDesignScheme.AUTO) {
        "Auto • ${resolvedTarget.eraBadge}"
    } else {
        scheme.eraBadge
    }
    val subtitleText = if (scheme == AndroidDesignScheme.AUTO) {
        "Matches this device (${resolvedTarget.title}). ${scheme.description}"
    } else {
        scheme.description
    }

    Surface(
        onClick = onClick,
        shape = cardShape,
        color = if (selected) {
            MaterialTheme.colorScheme.secondaryContainer.copy(alpha = if (resolvedIsDark) 0.55f else 0.72f)
        } else {
            MaterialTheme.colorScheme.surfaceVariant.copy(alpha = if (resolvedIsDark) 0.52f else 0.92f)
        },
        border = BorderStroke(
            width = if (selected) 2.5.dp else 1.dp,
            color = if (selected) {
                MaterialTheme.colorScheme.primary
            } else {
                MaterialTheme.colorScheme.outlineVariant
            },
        ),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Column(Modifier.fillMaxWidth().padding(14.dp)) {
            Row(
                Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Surface(
                    shape = RoundedCornerShape(itemMetrics.buttonRadiusDp.coerceIn(2, 16).dp),
                    color = activeColors.primaryContainer,
                ) {
                    Text(
                        badgeText,
                        style = MaterialTheme.typography.labelSmall,
                        fontWeight = FontWeight.Bold,
                        color = activeColors.onPrimaryContainer,
                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                    )
                }
                Spacer(Modifier.width(8.dp))
                Text(
                    scheme.title,
                    style = MaterialTheme.typography.titleSmall.copy(fontWeight = FontWeight.Bold),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                if (selected) {
                    Spacer(Modifier.width(6.dp))
                    Surface(
                        shape = CircleShape,
                        color = MaterialTheme.colorScheme.primary,
                    ) {
                        Row(
                            Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Icon(
                                Icons.Outlined.Check,
                                contentDescription = "Selected",
                                tint = MaterialTheme.colorScheme.onPrimary,
                                modifier = Modifier.size(14.dp),
                            )
                            Spacer(Modifier.width(3.dp))
                            Text(
                                "Active",
                                style = MaterialTheme.typography.labelSmall,
                                fontWeight = FontWeight.Bold,
                                color = MaterialTheme.colorScheme.onPrimary,
                            )
                        }
                    }
                }
            }

            Spacer(Modifier.height(4.dp))
            Text(
                subtitleText,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
            )

            Spacer(Modifier.height(10.dp))

            // Dual-mode live visual miniature preview window
            Row(
                Modifier
                    .fillMaxWidth()
                    .height(98.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                MiniAndroidEraWindow(
                    colors = activeColors,
                    metrics = itemMetrics,
                    modeTag = if (resolvedIsDark) "Dark preview" else "Light preview",
                    isPrimaryPane = true,
                    modifier = Modifier.weight(0.68f).fillMaxHeight(),
                )
                MiniAndroidEraWindow(
                    colors = pairedColors,
                    metrics = itemMetrics,
                    modeTag = if (resolvedIsDark) "Light" else "Dark",
                    isPrimaryPane = false,
                    modifier = Modifier.weight(0.32f).fillMaxHeight(),
                )
            }
        }
    }
}

/**
 * Scaled miniature mock player window rendered inside [DesignSchemePreviewCard] to illustrate an
 * Android era's chrome, corner geometry, and color palette.
 *
 * @param colors Resolved [ColorScheme] for this preview pane.
 * @param metrics Era-specific [DesignStyleMetrics] controlling radii, top-bar fill, and Holo rule accents.
 * @param modeTag Short header label (for example `"Dark preview"`, `"Light preview"`, `"Dark"`, or `"Light"`).
 * @param isPrimaryPane When `true`, renders a miniature album art, progress bar, and play button layout;
 *   when `false`, renders a compact palette-and-button counterpart swatch.
 * @param modifier Layout modifier applied to the miniature window frame.
 */
@Composable
private fun MiniAndroidEraWindow(
    colors: ColorScheme,
    metrics: DesignStyleMetrics,
    modeTag: String,
    isPrimaryPane: Boolean,
    modifier: Modifier,
) {
    val frameShape = RoundedCornerShape(metrics.groupOuterRadiusDp.coerceIn(2, 18).dp)
    val innerCardShape = RoundedCornerShape(metrics.groupOuterRadiusDp.coerceIn(2, 14).dp)
    val btnShape = RoundedCornerShape(metrics.buttonRadiusDp.coerceIn(2, 20).dp)
    val artShape = RoundedCornerShape(metrics.artworkRadiusDp.coerceIn(2, 12).dp)

    Surface(
        shape = frameShape,
        color = colors.background,
        border = BorderStroke(1.dp, colors.outlineVariant),
        modifier = modifier,
    ) {
        Column(Modifier.fillMaxSize()) {
            // Era-specific miniature top bar
            val headerBg = if (metrics.hasColoredTopBarPreview) colors.primary else colors.surface
            val headerFg = if (metrics.hasColoredTopBarPreview) colors.onPrimary else colors.onSurface
            Row(
                Modifier
                    .fillMaxWidth()
                    .background(headerBg)
                    .padding(horizontal = 8.dp, vertical = 5.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Box(
                        Modifier
                            .size(if (metrics.pillRadiusDp >= 20) 10.dp else 8.dp)
                            .clip(if (metrics.pillRadiusDp >= 20) CircleShape else RoundedCornerShape(2.dp))
                            .background(if (metrics.hasColoredTopBarPreview) headerFg.copy(alpha = 0.28f) else colors.primary),
                    )
                    Spacer(Modifier.width(5.dp))
                    Text(
                        modeTag,
                        style = MaterialTheme.typography.labelSmall,
                        color = headerFg,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                // Mini toggle pill indicator
                Box(
                    Modifier
                        .width(20.dp)
                        .height(10.dp)
                        .clip(RoundedCornerShape(metrics.pillRadiusDp.coerceIn(2, 12).dp))
                        .background(if (metrics.hasColoredTopBarPreview) colors.secondary else colors.primaryContainer),
                    contentAlignment = Alignment.CenterEnd,
                ) {
                    Box(
                        Modifier
                            .padding(end = 2.dp)
                            .size(6.dp)
                            .clip(if (metrics.pillRadiusDp >= 12) CircleShape else RoundedCornerShape(1.dp))
                            .background(if (metrics.hasColoredTopBarPreview) colors.onSecondary else colors.primary),
                    )
                }
            }
            if (metrics.hasSharpHoloRule) {
                Box(
                    Modifier
                        .fillMaxWidth()
                        .height(1.5.dp)
                        .background(colors.primary),
                )
            }

            // Miniature body content
            Box(
                Modifier
                    .fillMaxSize()
                    .padding(6.dp),
            ) {
                Surface(
                    shape = innerCardShape,
                    color = colors.surfaceVariant,
                    border = BorderStroke(0.5.dp, colors.outlineVariant.copy(alpha = 0.65f)),
                    modifier = Modifier.fillMaxSize(),
                ) {
                    if (isPrimaryPane) {
                        Row(
                            Modifier
                                .fillMaxSize()
                                .padding(horizontal = 8.dp, vertical = 6.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            // Mini album art tile
                            Box(
                                Modifier
                                    .size(36.dp)
                                    .clip(artShape)
                                    .background(colors.primaryContainer),
                                contentAlignment = Alignment.Center,
                            ) {
                                Icon(
                                    Icons.Outlined.GraphicEq,
                                    contentDescription = null,
                                    tint = colors.primary,
                                    modifier = Modifier.size(18.dp),
                                )
                            }
                            Spacer(Modifier.width(8.dp))
                            Column(
                                Modifier.weight(1f),
                                verticalArrangement = Arrangement.Center,
                            ) {
                                Box(
                                    Modifier
                                        .fillMaxWidth(0.78f)
                                        .height(6.dp)
                                        .clip(RoundedCornerShape(2.dp))
                                        .background(colors.onSurface.copy(alpha = 0.85f)),
                                )
                                Spacer(Modifier.height(4.dp))
                                Box(
                                    Modifier
                                        .fillMaxWidth(0.52f)
                                        .height(4.dp)
                                        .clip(RoundedCornerShape(2.dp))
                                        .background(colors.onSurfaceVariant.copy(alpha = 0.7f)),
                                )
                                Spacer(Modifier.height(7.dp))
                                // Mini progress bar
                                Box(
                                    Modifier
                                        .fillMaxWidth()
                                        .height(4.dp)
                                        .clip(RoundedCornerShape(2.dp))
                                        .background(colors.outlineVariant),
                                ) {
                                    Box(
                                        Modifier
                                            .fillMaxWidth(0.58f)
                                            .fillMaxHeight()
                                            .background(colors.primary),
                                    )
                                }
                            }
                            Spacer(Modifier.width(8.dp))
                            // Era-shaped mini Play button
                            Box(
                                Modifier
                                    .size(width = 30.dp, height = 26.dp)
                                    .clip(btnShape)
                                    .background(colors.primary),
                                contentAlignment = Alignment.Center,
                            ) {
                                Icon(
                                    Icons.Outlined.PlayArrow,
                                    contentDescription = null,
                                    tint = colors.onPrimary,
                                    modifier = Modifier.size(16.dp),
                                )
                            }
                        }
                    } else {
                        // Compact paired Dark/Light counterpart preview
                        Column(
                            Modifier
                                .fillMaxSize()
                                .padding(6.dp),
                            verticalArrangement = Arrangement.SpaceBetween,
                        ) {
                            Row(
                                horizontalArrangement = Arrangement.spacedBy(4.dp),
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Box(
                                    Modifier
                                        .size(12.dp)
                                        .clip(artShape)
                                        .background(colors.primary),
                                )
                                Box(
                                    Modifier
                                        .size(12.dp)
                                        .clip(artShape)
                                        .background(colors.secondary),
                                )
                                Box(
                                    Modifier
                                        .weight(1f)
                                        .height(5.dp)
                                        .clip(RoundedCornerShape(2.dp))
                                        .background(colors.onSurface.copy(alpha = 0.8f)),
                                )
                            }
                            Box(
                                Modifier
                                    .fillMaxWidth()
                                    .height(16.dp)
                                    .clip(btnShape)
                                    .background(colors.primary),
                                contentAlignment = Alignment.Center,
                            ) {
                                Box(
                                    Modifier
                                        .fillMaxWidth(0.45f)
                                        .height(4.dp)
                                        .clip(RoundedCornerShape(2.dp))
                                        .background(colors.onPrimary),
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

/**
 * Container for grouped settings rows that adapts to the active Android design era.
 *
 * Renders rows as spaced individual cards (`2.dp` gap) when [DesignStyleMetrics.useSegmentedGroups]
 * is `true`, or wraps them inside a single bordered [Surface] card otherwise.
 *
 * @param metrics Era-specific [DesignStyleMetrics] determining segmented vs. unified card layout and radius.
 * @param border Optional outer border applied in unified-card mode.
 * @param content Composable rows placed vertically inside the group.
 */
@Composable
private fun GroupContainer(
    metrics: DesignStyleMetrics,
    border: BorderStroke?,
    content: @Composable () -> Unit,
) {
    if (metrics.useSegmentedGroups) {
        Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
            content()
        }
    } else {
        Surface(
            shape = RoundedCornerShape(metrics.groupOuterRadiusDp.dp),
            color = Color.Transparent,
            border = border,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Column(Modifier.fillMaxWidth()) {
                content()
            }
        }
    }
}

/**
 * Inset horizontal divider rendered between rows inside a non-segmented [GroupContainer].
 */
@Composable
private fun GroupDivider() {
    HorizontalDivider(
        color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f),
        modifier = Modifier.padding(horizontal = 16.dp),
    )
}

/**
 * Primary-tinted section heading placed above a settings group or standalone card.
 *
 * @param text Section header label.
 */
@Composable
private fun SectionLabel(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        color = MaterialTheme.colorScheme.primary,
        fontWeight = FontWeight.SemiBold,
        modifier = Modifier.padding(start = 6.dp, top = 4.dp),
    )
}

/**
 * Clickable top-level category row on [SettingsPage.ROOT] displaying a tinted icon badge,
 * category title, and live summary subtitle.
 *
 * @param item Category metadata and badge styling to display.
 * @param shape Row surface shape (typically computed via [DesignStyleMetrics.groupItemShape]).
 * @param containerColor Row background fill color.
 * @param border Optional row outline stroke (used for segmented rows in OLED Black mode).
 * @param badgeShape Shape clipped around the leading colored icon badge.
 * @param onClick Invoked when the row is tapped to open [RootCategoryItem.page].
 */
@Composable
private fun RootCategoryRow(
    item: RootCategoryItem,
    shape: Shape,
    containerColor: Color,
    border: BorderStroke? = null,
    badgeShape: Shape,
    onClick: () -> Unit,
) {
    Surface(
        onClick = onClick,
        shape = shape,
        color = containerColor,
        border = border,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 15.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Surface(
                shape = badgeShape,
                color = item.badgeBg,
                modifier = Modifier.size(38.dp),
            ) {
                Box(contentAlignment = Alignment.Center) {
                    Icon(
                        imageVector = item.icon,
                        contentDescription = null,
                        tint = item.badgeFg,
                        modifier = Modifier.size(20.dp),
                    )
                }
            }
            Spacer(Modifier.width(16.dp))
            Column(Modifier.weight(1f)) {
                Text(
                    item.title,
                    style = MaterialTheme.typography.bodyLarge.copy(fontWeight = FontWeight.SemiBold),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Spacer(Modifier.height(2.dp))
                Text(
                    item.subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
    }
}

/**
 * Clickable settings toggle row containing a leading icon, title, optional subtitle, and trailing
 * [Switch]. Tapping anywhere on the row toggles [checked] when [enabled] is `true`.
 *
 * @param shape Row surface shape (single-card or segmented group position).
 * @param containerColor Row background fill color.
 * @param border Optional row outline stroke.
 * @param icon Leading decorative vector icon.
 * @param title Primary setting label (also used as the [Switch] accessibility content description).
 * @param subtitle Optional explanatory text rendered beneath [title].
 * @param checked Current toggle state.
 * @param enabled Whether user interaction is enabled.
 * @param onCheckedChange Invoked with the new toggle state when the row or switch is activated.
 */
@Composable
private fun SegmentedSwitchTile(
    shape: Shape,
    containerColor: Color,
    border: BorderStroke?,
    icon: ImageVector,
    title: String,
    subtitle: String? = null,
    checked: Boolean,
    enabled: Boolean = true,
    onCheckedChange: (Boolean) -> Unit,
) {
    Surface(
        onClick = { if (enabled) onCheckedChange(!checked) },
        enabled = enabled,
        shape = shape,
        color = containerColor,
        border = border,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            Modifier
                .fillMaxWidth()
                .padding(horizontal = 18.dp, vertical = 14.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.size(22.dp),
            )
            Spacer(Modifier.width(14.dp))
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.bodyLarge.copy(fontWeight = FontWeight.Medium))
                subtitle?.let {
                    Spacer(Modifier.height(2.dp))
                    Text(
                        it,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
            Spacer(Modifier.width(12.dp))
            Switch(
                checked = checked,
                onCheckedChange = onCheckedChange,
                enabled = enabled,
                modifier = Modifier.semantics { contentDescription = title },
            )
        }
    }
}

/**
 * Clickable settings navigation or action row with a leading icon, title, optional subtitle, and
 * trailing directional or external-link icon.
 *
 * @param shape Row surface shape (single-card or segmented group position).
 * @param containerColor Row background fill color.
 * @param border Optional row outline stroke.
 * @param icon Leading decorative vector icon.
 * @param title Primary row label.
 * @param subtitle Optional secondary description displayed below [title].
 * @param trailingIcon Trailing affordance icon; defaults to a forward chevron.
 * @param onClick Invoked when the row is tapped.
 */
@Composable
private fun SegmentedNavTile(
    shape: Shape,
    containerColor: Color,
    border: BorderStroke? = null,
    icon: ImageVector,
    title: String,
    subtitle: String? = null,
    trailingIcon: ImageVector = Icons.AutoMirrored.Outlined.KeyboardArrowRight,
    onClick: () -> Unit,
) {
    Surface(
        onClick = onClick,
        shape = shape,
        color = containerColor,
        border = border,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            Modifier
                .fillMaxWidth()
                .padding(horizontal = 18.dp, vertical = 15.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.size(22.dp),
            )
            Spacer(Modifier.width(14.dp))
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.bodyLarge.copy(fontWeight = FontWeight.Medium))
                subtitle?.let {
                    Spacer(Modifier.height(2.dp))
                    Text(
                        it,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
            Spacer(Modifier.width(12.dp))
            Icon(
                imageVector = trailingIcon,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.size(20.dp),
            )
        }
    }
}

/**
 * Theme-adaptive Material 3 [FilterChip] used for discrete option selectors across settings pages
 * (loop mode, ReplayGain mode, EQ presets, UI scale, and standard-format decoder backend).
 *
 * Displays a leading checkmark icon and primary-filled container when [selected] is `true`.
 *
 * @param selected Whether this chip represents the active choice.
 * @param resolvedIsDark Effective dark-mode flag used to tune unselected container opacity.
 * @param onClick Invoked when the chip is tapped.
 * @param label Single-line chip text.
 */
@Composable
private fun SettingsFilterChip(
    selected: Boolean,
    resolvedIsDark: Boolean,
    onClick: () -> Unit,
    label: String,
) {
    FilterChip(
        selected = selected,
        onClick = onClick,
        label = {
            Text(
                label,
                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                maxLines = 1,
            )
        },
        leadingIcon = if (selected) {
            {
                Icon(
                    Icons.Outlined.Check,
                    contentDescription = null,
                    modifier = Modifier.size(FilterChipDefaults.IconSize),
                )
            }
        } else {
            null
        },
        colors = FilterChipDefaults.filterChipColors(
            containerColor = MaterialTheme.colorScheme.surface.copy(alpha = if (resolvedIsDark) 0.35f else 0.72f),
            labelColor = MaterialTheme.colorScheme.onSurface,
            selectedContainerColor = MaterialTheme.colorScheme.primary,
            selectedLabelColor = MaterialTheme.colorScheme.onPrimary,
            selectedLeadingIconColor = MaterialTheme.colorScheme.onPrimary,
        ),
        border = FilterChipDefaults.filterChipBorder(
            enabled = true,
            selected = selected,
            borderColor = MaterialTheme.colorScheme.outline,
            selectedBorderColor = MaterialTheme.colorScheme.primary,
        ),
    )
}
