package com.github.tenpandabnm.zlafplayer.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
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
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.Description
import androidx.compose.material.icons.outlined.Equalizer
import androidx.compose.material.icons.outlined.GraphicEq
import androidx.compose.material.icons.outlined.History
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.outlined.Palette
import androidx.compose.material.icons.outlined.PhoneAndroid
import androidx.compose.material.icons.outlined.Repeat
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material.icons.outlined.Security
import androidx.compose.material.icons.outlined.Shuffle
import androidx.compose.material.icons.outlined.SystemUpdate
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.github.tenpandabnm.zlafplayer.BuildConfig
import com.github.tenpandabnm.zlafplayer.R
import com.github.tenpandabnm.zlafplayer.player.EqBands
import com.github.tenpandabnm.zlafplayer.player.EqPreset
import com.github.tenpandabnm.zlafplayer.queue.LoopMode

private enum class SettingsPage {
    ROOT,
    APPEARANCE,
    PLAYBACK,
    AUDIO_DSP,
    PRIVACY,
    ABOUT,
    CHANGELOG,
    LICENSES,
}

private data class RootCategoryItem(
    val page: SettingsPage,
    val title: String,
    val subtitle: String,
    val keywords: String,
    val icon: ImageVector,
    val badgeBg: Color,
    val badgeFg: Color = Color.White,
)

private const val REPO_URL = "https://github.com/TenPandaBNM/7ZLAF-Studio-Portable"

/**
 * Android 15/16 Material 3 segmented card shape:
 * outer group edges use 24.dp rounding while adjacent inner edges use 4.dp with 2.dp spacing.
 */
private fun segmentedItemShape(index: Int, count: Int): Shape {
    if (count <= 1) return RoundedCornerShape(24.dp)
    return when (index) {
        0 -> RoundedCornerShape(topStart = 24.dp, topEnd = 24.dp, bottomStart = 4.dp, bottomEnd = 4.dp)
        count - 1 -> RoundedCornerShape(topStart = 4.dp, topEnd = 4.dp, bottomStart = 24.dp, bottomEnd = 24.dp)
        else -> RoundedCornerShape(4.dp)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SettingsScreen(
    expressiveEnabled: Boolean,
    expressiveSupported: Boolean,
    spectrumEnabled: Boolean,
    loopMode: LoopMode,
    shuffleDefault: Boolean,
    eqEnabled: Boolean,
    eqPreset: EqPreset,
    eqGains: FloatArray,
    onlineLookupEnabled: Boolean,
    onBack: () -> Unit,
    onExpressiveChange: (Boolean) -> Unit,
    onSpectrumChange: (Boolean) -> Unit,
    onLoopChange: (LoopMode) -> Unit,
    onShuffleDefaultChange: (Boolean) -> Unit,
    onEqEnabledChange: (Boolean) -> Unit,
    onEqPresetChange: (EqPreset) -> Unit,
    onEqGainsChange: (FloatArray) -> Unit,
    onOnlineLookupChange: (Boolean) -> Unit,
) {
    var page by remember { mutableStateOf(SettingsPage.ROOT) }
    var subpageParent by remember { mutableStateOf(SettingsPage.ROOT) }
    var searchQuery by remember { mutableStateOf("") }

    val handleBack = {
        when (page) {
            SettingsPage.ROOT -> onBack()
            SettingsPage.CHANGELOG,
            SettingsPage.LICENSES -> page = subpageParent
            else -> page = SettingsPage.ROOT
        }
    }
    BackHandler(onBack = handleBack)

    val uriHandler = LocalUriHandler.current
    val context = LocalContext.current
    var localGains by remember(eqPreset, eqGains) { mutableStateOf(eqGains.copyOf()) }

    val cardColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.52f)
    val pageTitle = when (page) {
        SettingsPage.ROOT -> "Settings"
        SettingsPage.APPEARANCE -> "Display & appearance"
        SettingsPage.PLAYBACK -> "Playback"
        SettingsPage.AUDIO_DSP -> "Audio & equalizer"
        SettingsPage.PRIVACY -> "Security & privacy"
        SettingsPage.ABOUT -> "About 7ZLAF Player"
        SettingsPage.CHANGELOG -> "Software changelog"
        SettingsPage.LICENSES -> "Open-source licences"
    }

    Column(
        Modifier
            .fillMaxSize()
            .statusBarsPadding()
            .navigationBarsPadding(),
    ) {
        // Android 16 style top bar with circular tonal back button
        Row(
            Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Surface(
                onClick = handleBack,
                shape = CircleShape,
                color = cardColor,
                modifier = Modifier.size(38.dp),
            ) {
                Box(contentAlignment = Alignment.Center) {
                    Icon(
                        Icons.AutoMirrored.Outlined.ArrowBack,
                        contentDescription = "Back",
                        modifier = Modifier.size(20.dp),
                    )
                }
            }
            Spacer(Modifier.width(14.dp))
            Text(
                text = pageTitle,
                style = if (page == SettingsPage.ROOT) {
                    MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold)
                } else {
                    MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.SemiBold)
                },
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }

        when (page) {
            SettingsPage.ROOT -> {
                val loopLabel = loopMode.name.lowercase().replaceFirstChar { it.uppercase() }
                val groups = listOf(
                    listOf(
                        RootCategoryItem(
                            page = SettingsPage.APPEARANCE,
                            title = "Display & appearance",
                            subtitle = "Material 3 Expressive • Spectrum ${if (spectrumEnabled) "on" else "off"}",
                            keywords = "theme dark light expressive wallpaper spectrum visualizer bars display colour color",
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
                            subtitle = "10-band EQ ${if (eqEnabled) "on" else "off"} • ${eqPreset.label}",
                            keywords = "audio dsp eq equalizer bass treble preset bands gain sound",
                            icon = Icons.Outlined.Equalizer,
                            badgeBg = Color(0xFFE0943A),
                        ),
                    ),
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
                    // Pixel-style rounded pill "Search settings" bar
                    Surface(
                        shape = CircleShape,
                        color = cardColor,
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
                            shape = RoundedCornerShape(24.dp),
                            color = cardColor,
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
                            Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                                grp.forEachIndexed { idx, item ->
                                    RootCategoryRow(
                                        item = item,
                                        shape = segmentedItemShape(idx, grp.size),
                                        containerColor = cardColor,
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
                SectionLabel("Theme & visualizer")
                Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    SegmentedSwitchTile(
                        shape = segmentedItemShape(0, 2),
                        containerColor = cardColor,
                        icon = Icons.Outlined.Palette,
                        title = "Material 3 Expressive",
                        subtitle = if (expressiveSupported) {
                            "Follow system dark/light mode and dynamic wallpaper colours"
                        } else {
                            "Requires Android 16 or newer"
                        },
                        checked = expressiveEnabled,
                        enabled = expressiveSupported,
                        onCheckedChange = onExpressiveChange,
                    )
                    SegmentedSwitchTile(
                        shape = segmentedItemShape(1, 2),
                        containerColor = cardColor,
                        icon = Icons.Outlined.GraphicEq,
                        title = "Spectrum visualizer",
                        subtitle = "Show 15-band log-frequency post-EQ bars on the player screen",
                        checked = spectrumEnabled,
                        onCheckedChange = onSpectrumChange,
                    )
                }
                Spacer(Modifier.height(20.dp))
            }

            SettingsPage.PLAYBACK -> Column(
                Modifier
                    .fillMaxSize()
                    .padding(horizontal = 16.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                SectionLabel("Queue behaviour")
                Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Surface(
                        shape = segmentedItemShape(0, 2),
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
                                    FilterChip(
                                        selected = loopMode == mode,
                                        onClick = { onLoopChange(mode) },
                                        label = { Text(mode.name, maxLines = 1) },
                                    )
                                }
                            }
                        }
                    }
                    SegmentedSwitchTile(
                        shape = segmentedItemShape(1, 2),
                        containerColor = cardColor,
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
                // Android 16 Developer-options style top master pill switch
                Surface(
                    onClick = { onEqEnabledChange(!eqEnabled) },
                    shape = RoundedCornerShape(28.dp),
                    color = if (eqEnabled) {
                        MaterialTheme.colorScheme.primaryContainer
                    } else {
                        cardColor
                    },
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

                SectionLabel("Equalizer preset")
                Surface(
                    shape = RoundedCornerShape(24.dp),
                    color = cardColor,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Column(Modifier.fillMaxWidth().padding(18.dp)) {
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            EqPreset.entries.forEach { preset ->
                                FilterChip(
                                    selected = eqPreset == preset,
                                    onClick = {
                                        preset.gains()?.let { localGains = it.copyOf() }
                                        onEqPresetChange(preset)
                                    },
                                    label = { Text(preset.label, maxLines = 1) },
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
                Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    SegmentedSwitchTile(
                        shape = segmentedItemShape(0, 2),
                        containerColor = cardColor,
                        icon = Icons.Outlined.Security,
                        title = "Allow online metadata lookup",
                        subtitle = "Query MusicBrainz, Cover Art Archive, and iTunes over HTTPS when you tap Lookup in the tag editor",
                        checked = onlineLookupEnabled,
                        onCheckedChange = onOnlineLookupChange,
                    )
                    Surface(
                        shape = segmentedItemShape(1, 2),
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
                Column(
                    Modifier
                        .fillMaxSize()
                        .padding(horizontal = 16.dp)
                        .verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    // Device/App identity card
                    Surface(
                        shape = RoundedCornerShape(24.dp),
                        color = cardColor,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Row(
                            Modifier.fillMaxWidth().padding(18.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Surface(
                                shape = RoundedCornerShape(16.dp),
                                color = MaterialTheme.colorScheme.surface,
                                modifier = Modifier.size(58.dp),
                            ) {
                                Image(
                                    painter = painterResource(R.drawable.player_logo),
                                    contentDescription = null,
                                    modifier = Modifier.fillMaxSize().padding(6.dp),
                                )
                            }
                            Spacer(Modifier.width(16.dp))
                            Column(Modifier.weight(1f)) {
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
                            }
                        }
                    }

                    SectionLabel("Software & links")
                    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        SegmentedNavTile(
                            shape = segmentedItemShape(0, 3),
                            containerColor = cardColor,
                            icon = Icons.Outlined.History,
                            title = "Software changelog",
                            subtitle = "v${latest.version} — ${latest.title}",
                            onClick = {
                                subpageParent = SettingsPage.ABOUT
                                page = SettingsPage.CHANGELOG
                            },
                        )
                        SegmentedNavTile(
                            shape = segmentedItemShape(1, 3),
                            containerColor = cardColor,
                            icon = Icons.Outlined.Description,
                            title = "Open-source licences",
                            subtitle = "View full bundled ${AboutLicenses.ASSET_NAME}",
                            onClick = {
                                subpageParent = SettingsPage.ABOUT
                                page = SettingsPage.LICENSES
                            },
                        )
                        SegmentedNavTile(
                            shape = segmentedItemShape(2, 3),
                            containerColor = cardColor,
                            icon = Icons.AutoMirrored.Outlined.OpenInNew,
                            title = "GitHub repository",
                            subtitle = "github.com/TenPandaBNM/7ZLAF-Studio-Portable",
                            trailingIcon = Icons.AutoMirrored.Outlined.OpenInNew,
                            onClick = { uriHandler.openUri(REPO_URL) },
                        )
                    }

                    // Mandatory licence disclosure summary directly on the main About page
                    SectionLabel(AboutLicenses.SUMMARY_LINES.first())
                    Surface(
                        shape = RoundedCornerShape(24.dp),
                        color = cardColor,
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
                Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    val entries = AboutChangelog.RELEASES
                    entries.forEachIndexed { idx, entry ->
                        Surface(
                            shape = segmentedItemShape(idx, entries.size),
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

            SettingsPage.LICENSES -> Column(
                Modifier
                    .fillMaxSize()
                    .padding(horizontal = 16.dp)
                    .verticalScroll(rememberScrollState()),
            ) {
                Surface(
                    shape = RoundedCornerShape(24.dp),
                    color = cardColor,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        AboutLicenses.readFullText(context),
                        style = MaterialTheme.typography.bodySmall,
                        modifier = Modifier.padding(18.dp),
                    )
                }
                Spacer(Modifier.height(20.dp))
            }
        }
    }
}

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

@Composable
private fun RootCategoryRow(
    item: RootCategoryItem,
    shape: Shape,
    containerColor: Color,
    onClick: () -> Unit,
) {
    Surface(
        onClick = onClick,
        shape = shape,
        color = containerColor,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 15.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Surface(
                shape = CircleShape,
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

@Composable
private fun SegmentedSwitchTile(
    shape: Shape,
    containerColor: Color,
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

@Composable
private fun SegmentedNavTile(
    shape: Shape,
    containerColor: Color,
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
