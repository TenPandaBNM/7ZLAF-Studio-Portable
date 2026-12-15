package com.github.tenpandabnm.zlafplayer.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.github.tenpandabnm.zlafplayer.player.EqBands
import com.github.tenpandabnm.zlafplayer.player.EqPreset
import com.github.tenpandabnm.zlafplayer.queue.LoopMode

@OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)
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
    BackHandler(onBack = onBack)
    var localGains by remember(eqPreset, eqGains) { mutableStateOf(eqGains.copyOf()) }
    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text("Settings") },
                navigationIcon = {
                    IconButton(onClick = onBack) {
                        Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back")
                    }
                },
            )
        },
    ) { padding ->
        Column(
            Modifier
                .fillMaxSize()
                .padding(padding)
                .padding(horizontal = 16.dp)
                .verticalScroll(rememberScrollState()),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            SectionTitle("Appearance")
            SettingSwitch(
                title = "Material 3 Expressive",
                subtitle = if (expressiveSupported) null else "Requires Android 16 or newer",
                checked = expressiveEnabled,
                enabled = expressiveSupported,
                onCheckedChange = onExpressiveChange,
            )
            SettingSwitch(
                title = "Spectrum visualizer",
                checked = spectrumEnabled,
                onCheckedChange = onSpectrumChange,
            )

            SectionTitle("Playback defaults")
            Text("Default loop", style = MaterialTheme.typography.labelLarge)
            FlowRow(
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
            SettingSwitch(
                title = "Shuffle new queues",
                checked = shuffleDefault,
                onCheckedChange = onShuffleDefaultChange,
            )

            SectionTitle("Audio / DSP")
            SettingSwitch(
                title = "10-band EQ",
                checked = eqEnabled,
                onCheckedChange = onEqEnabledChange,
            )
            Text("EQ preset", style = MaterialTheme.typography.labelLarge)
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(4.dp),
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

            SectionTitle("Privacy / network")
            SettingSwitch(
                title = "Allow online metadata lookup",
                subtitle = "HTTPS to MusicBrainz, Cover Art Archive, and iTunes when you tap Lookup in the tag editor",
                checked = onlineLookupEnabled,
                onCheckedChange = onOnlineLookupChange,
            )
            Spacer(Modifier.height(24.dp))
        }
    }
}

@Composable
private fun SectionTitle(text: String) {
    Spacer(Modifier.height(4.dp))
    Text(text, style = MaterialTheme.typography.titleMedium)
}

@Composable
private fun SettingSwitch(
    title: String,
    subtitle: String? = null,
    checked: Boolean,
    enabled: Boolean = true,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(title)
            subtitle?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
        }
        Switch(
            checked = checked,
            onCheckedChange = onCheckedChange,
            enabled = enabled,
            modifier = Modifier.semantics { contentDescription = title },
        )
    }
}
