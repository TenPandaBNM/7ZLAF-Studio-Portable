package com.github.tenpandabnm.zlafplayer.ui

import android.graphics.BitmapFactory
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.Image
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.res.painterResource
import com.github.tenpandabnm.zlafplayer.R
import com.github.tenpandabnm.zlafplayer.queue.QueueItem

@Composable
fun PlayerScreen(
    queue: List<QueueItem>,
    title: String,
    artist: String,
    artwork: ByteArray?,
    position: Int,
    duration: Int,
    sampleRate: Int,
    playing: Boolean,
    decoding: Boolean,
    currentIndex: Int,
    error: String?,
    onOpenFiles: () -> Unit,
    onOpenFolder: () -> Unit,
    onClearQueue: () -> Unit,
    onPlayPause: () -> Unit,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    onSeek: (Int) -> Unit,
    onSelect: (Int) -> Unit,
) {
    var showAbout by remember { mutableStateOf(false) }
    val uriHandler = LocalUriHandler.current
    if (showAbout) {
        AlertDialog(
            onDismissRequest = { showAbout = false },
            title = { Text("About") },
            text = {
                Column {
                    Text("7ZLAF Player")
                    Text("A player port of 7ZLAF Studio")
                    Spacer(Modifier.height(8.dp))
                    Text("XZ for Java 1.12 is used under the 0BSD licence.")
                }
            },
            confirmButton = {
                Row {
                    TextButton(onClick = { uriHandler.openUri("https://github.com/TenPandaBNM/7ZLAF-Studio-Portable") }) { Text("GitHub") }
                    TextButton(onClick = { showAbout = false }) { Text("Close") }
                }
            },
        )
    }
    BoxWithConstraints(Modifier.fillMaxSize()) {
        if (maxWidth >= 700.dp) {
            Row(Modifier.fillMaxSize()) {
                QueuePanel(queue, currentIndex, onSelect, onOpenFiles, onOpenFolder, onClearQueue, Modifier.weight(0.36f).fillMaxHeight())
                PlayerPanel(title, artist, artwork, position, duration, sampleRate, playing, decoding, currentIndex, error, onPlayPause, onPrevious, onNext, onSeek, { showAbout = true }, Modifier.weight(0.64f).fillMaxHeight())
            }
        } else {
            Column(Modifier.fillMaxSize()) {
                PlayerPanel(title, artist, artwork, position, duration, sampleRate, playing, decoding, currentIndex, error, onPlayPause, onPrevious, onNext, onSeek, { showAbout = true }, Modifier.fillMaxWidth().weight(1f))
                QueuePanel(queue, currentIndex, onSelect, onOpenFiles, onOpenFolder, onClearQueue, Modifier.fillMaxWidth().height(260.dp))
            }
        }
    }
}

@Composable
private fun PlayerPanel(
    title: String,
    artist: String,
    artwork: ByteArray?,
    position: Int,
    duration: Int,
    sampleRate: Int,
    playing: Boolean,
    decoding: Boolean,
    currentIndex: Int,
    error: String?,
    onPlayPause: () -> Unit,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    onSeek: (Int) -> Unit,
    onAbout: () -> Unit,
    modifier: Modifier,
) {
    var sliderValue by remember(currentIndex) {
        mutableFloatStateOf(if (duration > 0) position.toFloat() / duration else 0f)
    }
    var isScrubbing by remember { mutableStateOf(false) }
    LaunchedEffect(position, duration, currentIndex) {
        if (!isScrubbing) sliderValue = if (duration > 0) position.toFloat() / duration else 0f
    }
    val bitmap = remember(artwork) {
        artwork?.let { BitmapFactory.decodeByteArray(it, 0, it.size)?.asImageBitmap() }
    }

    BoxWithConstraints(modifier.padding(20.dp)) {
        val artworkSize = minOf(220.dp, (maxHeight - 300.dp).coerceAtLeast(140.dp))
        Column(Modifier.fillMaxSize(), horizontalAlignment = Alignment.CenterHorizontally) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                TextButton(onClick = onAbout) { Text("About") }
            }
            Spacer(Modifier.weight(1f))
            Box(Modifier.size(artworkSize), contentAlignment = Alignment.Center) {
                Surface(Modifier.fillMaxSize(), shape = MaterialTheme.shapes.extraLarge, color = MaterialTheme.colorScheme.surfaceVariant) {
                    if (bitmap == null) {
                        Image(
                            painter = painterResource(R.drawable.player_logo),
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
            Spacer(Modifier.height(20.dp))
            Text(title.ifBlank { "No track selected" }, style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(artist.ifBlank { "7ZLAF Player" }, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Spacer(Modifier.height(12.dp))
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
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
                Button(onClick = onPrevious) { Text("Previous") }
                FilledTonalButton(onClick = onPlayPause) { Text(if (playing) "Pause" else "Play") }
                Button(onClick = onNext) { Text("Next") }
            }
            Spacer(Modifier.weight(1f))
        }
    }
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
