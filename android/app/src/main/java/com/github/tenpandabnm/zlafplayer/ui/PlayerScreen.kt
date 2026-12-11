package com.github.tenpandabnm.zlafplayer.ui

import android.graphics.BitmapFactory
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.VolumeOff
import androidx.compose.material.icons.automirrored.outlined.VolumeUp
import androidx.compose.material.icons.outlined.Edit
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.outlined.Repeat
import androidx.compose.material.icons.outlined.RepeatOne
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.Shuffle
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.ExperimentalMaterial3ExpressiveApi
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.FilledTonalIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedIconButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.AlertDialog
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.VectorPath
import androidx.compose.ui.graphics.vector.rememberVectorPainter
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.vectorResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.github.tenpandabnm.zlafplayer.BuildConfig
import com.github.tenpandabnm.zlafplayer.R
import com.github.tenpandabnm.zlafplayer.player.SpectrumAnalyzer
import com.github.tenpandabnm.zlafplayer.player.SpectrumTap
import com.github.tenpandabnm.zlafplayer.queue.LoopMode
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import kotlinx.coroutines.delay

@Composable
fun PlayerScreen(
    queue: List<QueueItem>,
    title: String,
    artist: String,
    album: String,
    year: String,
    genre: String,
    encoderGeneration: String?,
    encoderBackend: String?,
    encoderMode: String?,
    artwork: ByteArray?,
    position: Int,
    duration: Int,
    sampleRate: Int,
    bitDepth: Int,
    playing: Boolean,
    decoding: Boolean,
    currentIndex: Int,
    loopMode: LoopMode,
    shuffle: Boolean,
    volume: Float,
    muted: Boolean,
    spectrumEnabled: Boolean,
    taggableV5: Boolean,
    spectrumTap: SpectrumTap?,
    error: String?,
    expressiveEnabled: Boolean,
    expressiveSupported: Boolean,
    showAbout: Boolean,
    onAboutChange: (Boolean) -> Unit,
    onExpressiveChange: (Boolean) -> Unit,
    onOpenSettings: () -> Unit,
    onOpenTagEditor: () -> Unit,
    onCycleLoop: () -> Unit,
    onToggleShuffle: () -> Unit,
    onVolumeChange: (Float) -> Unit,
    onToggleMute: () -> Unit,
    onOpenFiles: () -> Unit,
    onOpenFolder: () -> Unit,
    onClearQueue: () -> Unit,
    onPlayPause: () -> Unit,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    onSeek: (Int) -> Unit,
    onSelect: (Int) -> Unit,
) {
    val uriHandler = LocalUriHandler.current
    val context = LocalContext.current
    var showLicenses by remember { mutableStateOf(false) }
    if (showLicenses) {
        AlertDialog(
            onDismissRequest = { showLicenses = false },
            title = { Text("Open-source licences") },
            text = {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    Text(AboutLicenses.readFullText(context), style = MaterialTheme.typography.bodySmall)
                }
            },
            confirmButton = { TextButton(onClick = { showLicenses = false }) { Text("Close") } },
        )
    }
    if (showAbout) {
        AlertDialog(
            onDismissRequest = { onAboutChange(false) },
            title = { Text("About") },
            text = {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    Text("7ZLAF Player v${BuildConfig.VERSION_NAME}")
                    Text("A player port of 7ZLAF Studio")
                    Spacer(Modifier.height(8.dp))
                    Text(
                        "INTERNET is used only when you enable online metadata lookup and tap Lookup in the tag editor.",
                        style = MaterialTheme.typography.bodySmall,
                    )
                    Spacer(Modifier.height(8.dp))
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text("Material 3 Expressive")
                            if (!expressiveSupported) {
                                Text("Requires Android 16 or newer", style = MaterialTheme.typography.bodySmall)
                            }
                        }
                        Switch(
                            checked = expressiveEnabled,
                            onCheckedChange = onExpressiveChange,
                            enabled = expressiveSupported,
                            modifier = Modifier.semantics { contentDescription = "Material 3 Expressive" },
                        )
                    }
                    Spacer(Modifier.height(8.dp))
                    Text(AboutLicenses.SUMMARY_LINES.first(), style = MaterialTheme.typography.titleSmall)
                    AboutLicenses.SUMMARY_LINES.drop(1).forEach { line ->
                        Spacer(Modifier.height(4.dp))
                        Text(line, style = MaterialTheme.typography.bodySmall)
                    }
                }
            },
            confirmButton = {
                Row {
                    TextButton(onClick = { uriHandler.openUri("https://github.com/TenPandaBNM/7ZLAF-Studio-Portable") }) { Text("GitHub") }
                    TextButton(onClick = { showLicenses = true }) { Text("Licences") }
                    TextButton(onClick = { onAboutChange(false) }) { Text("Close") }
                }
            },
        )
    }
    BoxWithConstraints(Modifier.fillMaxSize()) {
        if (maxWidth >= 700.dp) {
            Row(Modifier.fillMaxSize()) {
                QueuePanel(queue, currentIndex, onSelect, onOpenFiles, onOpenFolder, onClearQueue, Modifier.weight(0.36f).fillMaxHeight())
                PlayerPanel(
                    title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                    artwork, position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                    loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                    expressiveEnabled, onPlayPause, onPrevious, onNext, onSeek, onCycleLoop, onToggleShuffle,
                    onVolumeChange, onToggleMute, { onAboutChange(true) }, onOpenSettings, onOpenTagEditor,
                    Modifier.weight(0.64f).fillMaxHeight(),
                )
            }
        } else {
            Column(Modifier.fillMaxSize()) {
                PlayerPanel(
                    title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                    artwork, position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                    loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                    expressiveEnabled, onPlayPause, onPrevious, onNext, onSeek, onCycleLoop, onToggleShuffle,
                    onVolumeChange, onToggleMute, { onAboutChange(true) }, onOpenSettings, onOpenTagEditor,
                    Modifier.fillMaxWidth().weight(1f),
                )
                QueuePanel(queue, currentIndex, onSelect, onOpenFiles, onOpenFolder, onClearQueue, Modifier.fillMaxWidth().height(260.dp))
            }
        }
    }
}

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun PlayerPanel(
    title: String,
    artist: String,
    album: String,
    year: String,
    genre: String,
    encoderGeneration: String?,
    encoderBackend: String?,
    encoderMode: String?,
    artwork: ByteArray?,
    position: Int,
    duration: Int,
    sampleRate: Int,
    bitDepth: Int,
    playing: Boolean,
    decoding: Boolean,
    currentIndex: Int,
    loopMode: LoopMode,
    shuffle: Boolean,
    volume: Float,
    muted: Boolean,
    spectrumEnabled: Boolean,
    taggableV5: Boolean,
    spectrumTap: SpectrumTap?,
    error: String?,
    expressiveEnabled: Boolean,
    onPlayPause: () -> Unit,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    onSeek: (Int) -> Unit,
    onCycleLoop: () -> Unit,
    onToggleShuffle: () -> Unit,
    onVolumeChange: (Float) -> Unit,
    onToggleMute: () -> Unit,
    onAbout: () -> Unit,
    onOpenSettings: () -> Unit,
    onOpenTagEditor: () -> Unit,
    modifier: Modifier,
) {
    var sliderValue by remember(currentIndex) {
        mutableFloatStateOf(if (duration > 0) position.toFloat() / duration else 0f)
    }
    var isScrubbing by remember { mutableStateOf(false) }
    var volumeSlider by remember(volume) { mutableFloatStateOf(volume) }
    val audioFormat = formatAudioInfo(sampleRate, bitDepth)
    var showAudioFormat by remember(currentIndex, audioFormat) { mutableStateOf(false) }
    val subtitle = remember(artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode, showAudioFormat, audioFormat) {
        when {
            showAudioFormat && audioFormat != null -> audioFormat
            album.isNotBlank() && year.isNotBlank() -> "$album · $year"
            album.isNotBlank() -> album
            genre.isNotBlank() -> genre
            artist.isNotBlank() -> artist
            !encoderGeneration.isNullOrBlank() -> buildString {
                append("V6 provenance: ")
                append(encoderGeneration)
                if (!encoderBackend.isNullOrBlank()) append(" · ").append(encoderBackend)
                if (!encoderMode.isNullOrBlank()) append(" · ").append(encoderMode)
            }
            else -> "7ZLAF Player"
        }
    }
    LaunchedEffect(currentIndex, audioFormat) {
        if (audioFormat != null) {
            while (true) {
                delay(4_000)
                showAudioFormat = !showAudioFormat
            }
        }
    }
    LaunchedEffect(position, duration, currentIndex) {
        if (!isScrubbing) sliderValue = if (duration > 0) position.toFloat() / duration else 0f
    }
    val bitmap = remember(artwork) {
        artwork?.let { BitmapFactory.decodeByteArray(it, 0, it.size)?.asImageBitmap() }
    }

    BoxWithConstraints(modifier.padding(20.dp)) {
        val artworkSize = minOf(200.dp, (maxHeight - 380.dp).coerceAtLeast(120.dp))
        Column(Modifier.fillMaxSize(), horizontalAlignment = Alignment.CenterHorizontally) {
            Row(Modifier.fillMaxWidth().statusBarsPadding(), horizontalArrangement = Arrangement.End) {
                if (taggableV5) {
                    OutlinedIconButton(onClick = onOpenTagEditor, modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp)) {
                        Icon(Icons.Outlined.Edit, contentDescription = "Edit tags")
                    }
                }
                OutlinedIconButton(onClick = onOpenSettings, modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp)) {
                    Icon(Icons.Outlined.Settings, contentDescription = "Settings")
                }
                OutlinedIconButton(onClick = onAbout, modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp)) {
                    Icon(Icons.Outlined.Info, contentDescription = "About")
                }
            }
            Spacer(Modifier.weight(0.5f))
            Box(Modifier.size(artworkSize), contentAlignment = Alignment.Center) {
                Surface(Modifier.fillMaxSize(), shape = MaterialTheme.shapes.extraLarge, color = MaterialTheme.colorScheme.surfaceVariant) {
                    if (bitmap == null) {
                        val logo = if (expressiveEnabled) {
                            val source = ImageVector.vectorResource(R.drawable.player_logo_vector)
                            val primary = MaterialTheme.colorScheme.primary
                            val detail = MaterialTheme.colorScheme.onSurface
                            val vector = remember(source, primary, detail) {
                                ImageVector.Builder(
                                    defaultWidth = source.defaultWidth,
                                    defaultHeight = source.defaultHeight,
                                    viewportWidth = source.viewportWidth,
                                    viewportHeight = source.viewportHeight,
                                ).apply {
                                    source.root.forEach { node ->
                                        require(node is VectorPath)
                                        val color = when (node.name) {
                                            "primary" -> primary
                                            "detail" -> detail
                                            else -> error("Unexpected logo path: ${node.name}")
                                        }
                                        addPath(
                                            pathData = node.pathData,
                                            pathFillType = node.pathFillType,
                                            fill = SolidColor(color),
                                            fillAlpha = node.fillAlpha,
                                        )
                                    }
                                }.build()
                            }
                            rememberVectorPainter(vector)
                        } else {
                            painterResource(R.drawable.player_logo)
                        }
                        Image(
                            painter = logo,
                            contentDescription = "7ZLAF logo",
                            modifier = Modifier.fillMaxSize().padding(4.dp),
                            contentScale = ContentScale.Fit,
                        )
                    } else {
                        Image(
                            bitmap = bitmap,
                            contentDescription = "Album artwork",
                            modifier = Modifier.fillMaxSize(),
                            contentScale = ContentScale.Crop,
                        )
                    }
                }
            }
            Spacer(Modifier.height(12.dp))
            Text(title.ifBlank { "No track selected" }, style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Surface(shape = MaterialTheme.shapes.small, color = MaterialTheme.colorScheme.surfaceVariant) {
                Text(
                    subtitle,
                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            if (spectrumEnabled && spectrumTap != null) {
                SpectrumBars(
                    playing = playing,
                    sampleRate = sampleRate,
                    tap = spectrumTap,
                    modifier = Modifier.fillMaxWidth().height(72.dp).padding(top = 8.dp),
                )
            }
            Spacer(Modifier.height(8.dp))
            if (decoding) LinearProgressIndicator(Modifier.fillMaxWidth())
            Slider(
                value = sliderValue.coerceIn(0f, 1f),
                onValueChange = {
                    isScrubbing = true
                    sliderValue = it
                },
                onValueChangeFinished = {
                    isScrubbing = false
                    if (duration > 0) onSeek((sliderValue * duration).toInt())
                },
                enabled = duration > 0 && !decoding,
                modifier = Modifier.fillMaxWidth(),
            )
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                Text(formatTime(position, sampleRate), style = MaterialTheme.typography.labelSmall)
                Text(formatTime(duration, sampleRate), style = MaterialTheme.typography.labelSmall)
            }
            error?.let {
                Text(it, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
            }
            Row(horizontalArrangement = Arrangement.spacedBy(4.dp), verticalAlignment = Alignment.CenterVertically) {
                FilledTonalIconButton(onClick = onCycleLoop) {
                    Icon(
                        if (loopMode == LoopMode.ONE) Icons.Outlined.RepeatOne else Icons.Outlined.Repeat,
                        contentDescription = "Loop ${loopMode.name}",
                    )
                }
                FilledTonalIconButton(onClick = onToggleShuffle) {
                    Icon(Icons.Outlined.Shuffle, contentDescription = "Shuffle", tint = if (shuffle) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface)
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
                if (expressiveEnabled) {
                    Button(onClick = onPrevious, shapes = ButtonDefaults.shapes()) { Text("Previous") }
                    FilledTonalButton(onClick = onPlayPause, shapes = ButtonDefaults.shapes()) { Text(if (playing) "Pause" else "Play") }
                    Button(onClick = onNext, shapes = ButtonDefaults.shapes()) { Text("Next") }
                } else {
                    Button(onClick = onPrevious) { Text("Previous") }
                    FilledTonalButton(onClick = onPlayPause) { Text(if (playing) "Pause" else "Play") }
                    Button(onClick = onNext) { Text("Next") }
                }
            }
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                IconButton(onClick = onToggleMute) {
                    Icon(
                        if (muted) Icons.AutoMirrored.Outlined.VolumeOff else Icons.AutoMirrored.Outlined.VolumeUp,
                        contentDescription = if (muted) "Unmute" else "Mute",
                    )
                }
                Slider(
                    value = volumeSlider,
                    onValueChange = {
                        volumeSlider = it
                        onVolumeChange(it)
                    },
                    modifier = Modifier.weight(1f),
                )
            }
            Spacer(Modifier.weight(0.5f))
        }
    }
}

@Composable
private fun SpectrumBars(
    playing: Boolean,
    sampleRate: Int,
    tap: SpectrumTap,
    modifier: Modifier,
) {
    val analyzer = remember(tap) { SpectrumAnalyzer(tap) }
    val levels = remember { FloatArray(SpectrumAnalyzer.BANDS) }
    val color = MaterialTheme.colorScheme.primary
    val track = MaterialTheme.colorScheme.surfaceVariant
    LaunchedEffect(playing, sampleRate) {
        var last = System.nanoTime()
        while (true) {
            val now = System.nanoTime()
            val dt = ((now - last) / 1_000_000_000f).coerceIn(0.001f, 0.25f)
            last = now
            analyzer.update(sampleRate, dt, playing, levels)
            delay(33)
        }
    }
    Canvas(modifier) {
        val barWidth = size.width / (SpectrumAnalyzer.BANDS * 1.6f)
        val gap = barWidth * 0.6f
        var x = 0f
        levels.forEach { level ->
            val h = size.height * level.coerceIn(0f, 1f)
            drawRoundRect(
                color = track,
                topLeft = Offset(x, 0f),
                size = Size(barWidth, size.height),
                cornerRadius = CornerRadius(4f, 4f),
            )
            drawRoundRect(
                color = color,
                topLeft = Offset(x, size.height - h),
                size = Size(barWidth, h),
                cornerRadius = CornerRadius(4f, 4f),
            )
            x += barWidth + gap
        }
    }
}

internal fun formatAudioInfo(sampleRate: Int, bitDepth: Int): String? {
    if (sampleRate <= 0 || bitDepth <= 0) return null
    val whole = sampleRate / 1000
    val remainder = sampleRate % 1000
    val rate = if (remainder == 0) "$whole" else "$whole.${remainder.toString().padStart(3, '0').trimEnd('0')}"
    return "$rate kHz • $bitDepth-bit"
}

private fun formatTime(frames: Int, sampleRate: Int): String {
    val totalSeconds = if (sampleRate > 0) frames / sampleRate else 0
    val hours = totalSeconds / 3600
    val minutes = (totalSeconds % 3600) / 60
    val seconds = totalSeconds % 60
    return if (hours > 0) "%d:%02d:%02d".format(hours, minutes, seconds)
    else "%d:%02d".format(minutes, seconds)
}

@Composable
private fun QueuePanel(
    queue: List<QueueItem>,
    currentIndex: Int,
    onSelect: (Int) -> Unit,
    onOpenFiles: () -> Unit,
    onOpenFolder: () -> Unit,
    onClearQueue: () -> Unit,
    modifier: Modifier,
) {
    Column(modifier.padding(12.dp)) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onClick = onOpenFiles) { Text("Open files") }
            OutlinedButton(onClick = onOpenFolder) { Text("Open folder") }
            Spacer(Modifier.weight(1f))
            OutlinedButton(onClick = onClearQueue, enabled = queue.isNotEmpty()) { Text("Clear queue") }
        }
        Spacer(Modifier.height(8.dp))
        Text("Queue", style = MaterialTheme.typography.titleMedium)
        LazyColumn(Modifier.weight(1f)) {
            itemsIndexed(queue) { index, item ->
                Surface(
                    onClick = { onSelect(index) },
                    color = if (index == currentIndex) MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.surface,
                    shape = MaterialTheme.shapes.medium,
                ) {
                    Text(item.name, Modifier.fillMaxWidth().padding(12.dp), maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
        }
    }
}