package com.github.tenpandabnm.zlafplayer.ui

import android.graphics.BitmapFactory
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.requiredHeightIn
import androidx.compose.foundation.layout.requiredSize
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.NoteAdd
import androidx.compose.material.icons.automirrored.outlined.QueueMusic
import androidx.compose.material.icons.automirrored.outlined.VolumeOff
import androidx.compose.material.icons.automirrored.outlined.VolumeUp
import androidx.compose.material.icons.outlined.Album
import androidx.compose.material.icons.outlined.ChevronLeft
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.CreateNewFolder
import androidx.compose.material.icons.outlined.DeleteSweep
import androidx.compose.material.icons.outlined.Edit
import androidx.compose.material.icons.outlined.GraphicEq
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.outlined.KeyboardArrowUp
import androidx.compose.material.icons.outlined.MyLocation
import androidx.compose.material.icons.outlined.Pause
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.Repeat
import androidx.compose.material.icons.outlined.RepeatOne
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.Shuffle
import androidx.compose.material.icons.outlined.SkipNext
import androidx.compose.material.icons.outlined.SwapVert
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
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.VectorPath
import androidx.compose.ui.graphics.vector.rememberVectorPainter
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.vectorResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.github.tenpandabnm.zlafplayer.R
import com.github.tenpandabnm.zlafplayer.player.SpectrumAnalyzer
import com.github.tenpandabnm.zlafplayer.player.SpectrumTap
import com.github.tenpandabnm.zlafplayer.queue.LoopMode
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

private enum class QueueSheetState { COLLAPSED, SPLIT, EXPANDED }

@Composable
private fun QueueTogglePill(
    queueCount: Int,
    queueCollapsed: Boolean,
    expressiveEnabled: Boolean,
    onToggleQueue: () -> Unit,
) {
    val label = "Queue · $queueCount"
    val desc = if (queueCollapsed) "Show queue" else "Hide queue"
    val shape = if (expressiveEnabled) ButtonDefaults.shape else MaterialTheme.shapes.medium
    if (queueCollapsed) {
        OutlinedButton(
            onClick = onToggleQueue,
            shape = shape,
            contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp),
            modifier = Modifier
                .height(38.dp)
                .semantics { contentDescription = desc },
        ) {
            Icon(Icons.AutoMirrored.Outlined.QueueMusic, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(6.dp))
            Text(label, style = MaterialTheme.typography.labelMedium, maxLines = 1)
        }
    } else {
        FilledTonalButton(
            onClick = onToggleQueue,
            shape = shape,
            contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp),
            modifier = Modifier
                .height(38.dp)
                .semantics { contentDescription = desc },
        ) {
            Icon(Icons.AutoMirrored.Outlined.QueueMusic, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(6.dp))
            Text(label, style = MaterialTheme.typography.labelMedium, maxLines = 1)
        }
    }
}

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
    isDarkTheme: Boolean = true,
    onOpenSettings: () -> Unit,
    onOpenTagEditor: () -> Unit,
    onCycleLoop: () -> Unit,
    onToggleShuffle: () -> Unit,
    onVolumeChange: (Float) -> Unit,
    onToggleMute: () -> Unit,
    onOpenFiles: () -> Unit,
    onOpenFolder: () -> Unit,
    onClearQueue: () -> Unit,
    onRemoveQueueItem: (Int) -> Unit = {},
    onMoveQueueItem: (Int, Int) -> Unit = { _, _ -> },
    onPlayPause: () -> Unit,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    onSeek: (Int) -> Unit,
    onAlbumSeek: (Int, Int) -> Unit = { _, frame -> onSeek(frame) },
    onSelect: (Int) -> Unit,
) {
    // Snapshot any SnapshotStateList passed from Activity so remember(...) keys invalidate on mutations.
    val queueItems = queue.toList()
    val activeAlbumSpan = remember(queueItems, currentIndex) {
        val current = queueItems.getOrNull(currentIndex)
        if (current == null || !current.isVirtualAlbumTrack) {
            null
        } else {
            val entries = queueItems.mapIndexedNotNull { idx, item ->
                if (!item.sameContainerAs(current)) null
                else AlbumTrackBoundary(
                    queueIndex = idx,
                    title = item.name,
                    startSample = item.startSample,
                    endSample = item.endSample,
                )
            }
            if (entries.size < 2) {
                null
            } else {
                val maxEnd = entries.maxOfOrNull { it.endSample } ?: 0L
                val total = maxOf(current.albumTotalSamples, maxEnd)
                if (total <= 0L) null else AlbumScrubberSpan(current.effectiveContainerUriString(), total, entries)
            }
        }
    }
    val currentTrackStartSample = queueItems.getOrNull(currentIndex)?.startSample ?: 0L
    var queueState by rememberSaveable { mutableStateOf(QueueSheetState.SPLIT) }

    BoxWithConstraints(Modifier.fillMaxSize()) {
        val useTwoPane = maxWidth >= 840.dp || (maxWidth >= 700.dp && maxWidth > maxHeight)
        if (useTwoPane) {
            if (queueState == QueueSheetState.COLLAPSED) {
                PlayerPanel(
                    title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                    artwork, position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                    loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                    expressiveEnabled, isDarkTheme, activeAlbumSpan, currentTrackStartSample,
                    onPlayPause, onPrevious, onNext, onSeek, onAlbumSeek, onCycleLoop, onToggleShuffle,
                    onVolumeChange, onToggleMute, onOpenSettings, onOpenTagEditor,
                    Modifier.fillMaxSize(),
                    fullScreen = true,
                    queueCollapsed = true,
                    queueCount = queueItems.size,
                    showTopQueueToggle = true,
                    onToggleQueue = { queueState = QueueSheetState.SPLIT },
                )
            } else {
                Row(Modifier.fillMaxSize()) {
                    QueuePanel(
                        queue = queueItems,
                        currentIndex = currentIndex,
                        activeArtist = artist,
                        activeAlbum = album,
                        activePlaying = playing,
                        activeDurationFrames = duration,
                        activeSampleRate = sampleRate,
                        expressiveEnabled = expressiveEnabled,
                        isDarkTheme = isDarkTheme,
                        twoPane = true,
                        expanded = true,
                        onToggleExpand = null,
                        onCollapseQueue = { queueState = QueueSheetState.COLLAPSED },
                        onSelect = onSelect,
                        onOpenFiles = onOpenFiles,
                        onOpenFolder = onOpenFolder,
                        onClearQueue = onClearQueue,
                        onRemoveItem = onRemoveQueueItem,
                        onMoveItem = onMoveQueueItem,
                        modifier = Modifier.weight(0.40f).fillMaxHeight(),
                    )
                    PlayerPanel(
                        title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                        artwork, position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                        loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                        expressiveEnabled, isDarkTheme, activeAlbumSpan, currentTrackStartSample,
                        onPlayPause, onPrevious, onNext, onSeek, onAlbumSeek, onCycleLoop, onToggleShuffle,
                        onVolumeChange, onToggleMute, onOpenSettings, onOpenTagEditor,
                        Modifier.weight(0.60f).fillMaxHeight(),
                        fullScreen = false,
                        queueCollapsed = false,
                        queueCount = queueItems.size,
                        showTopQueueToggle = false,
                        onToggleQueue = { queueState = QueueSheetState.COLLAPSED },
                    )
                }
            }
        } else {
            when (queueState) {
                QueueSheetState.COLLAPSED -> {
                    PlayerPanel(
                        title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                        artwork, position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                        loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                        expressiveEnabled, isDarkTheme, activeAlbumSpan, currentTrackStartSample,
                        onPlayPause, onPrevious, onNext, onSeek, onAlbumSeek, onCycleLoop, onToggleShuffle,
                        onVolumeChange, onToggleMute, onOpenSettings, onOpenTagEditor,
                        Modifier.fillMaxSize(),
                        fullScreen = true,
                        queueCollapsed = true,
                        queueCount = queueItems.size,
                        showTopQueueToggle = true,
                        onToggleQueue = { queueState = QueueSheetState.SPLIT },
                    )
                }
                QueueSheetState.EXPANDED -> {
                    Column(Modifier.fillMaxSize()) {
                        DockedMiniPlayerBar(
                            title = title,
                            artist = artist,
                            album = album,
                            artwork = artwork,
                            playing = playing,
                            decoding = decoding,
                            expressiveEnabled = expressiveEnabled,
                            isDarkTheme = isDarkTheme,
                            onPlayPause = onPlayPause,
                            onNext = onNext,
                            onCollapseQueue = { queueState = QueueSheetState.SPLIT },
                        )
                        QueuePanel(
                            queue = queueItems,
                            currentIndex = currentIndex,
                            activeArtist = artist,
                            activeAlbum = album,
                            activePlaying = playing,
                            activeDurationFrames = duration,
                            activeSampleRate = sampleRate,
                            expressiveEnabled = expressiveEnabled,
                            isDarkTheme = isDarkTheme,
                            twoPane = false,
                            expanded = true,
                            onToggleExpand = { queueState = QueueSheetState.SPLIT },
                            onCollapseQueue = { queueState = QueueSheetState.COLLAPSED },
                            onSelect = onSelect,
                            onOpenFiles = onOpenFiles,
                            onOpenFolder = onOpenFolder,
                            onClearQueue = onClearQueue,
                            onRemoveItem = onRemoveQueueItem,
                            onMoveItem = onMoveQueueItem,
                            modifier = Modifier.fillMaxWidth().weight(1f),
                        )
                    }
                }
                QueueSheetState.SPLIT -> {
                    Column(Modifier.fillMaxSize()) {
                        PlayerPanel(
                            title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                            artwork, position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                            loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                            expressiveEnabled, isDarkTheme, activeAlbumSpan, currentTrackStartSample,
                            onPlayPause, onPrevious, onNext, onSeek, onAlbumSeek, onCycleLoop, onToggleShuffle,
                            onVolumeChange, onToggleMute, onOpenSettings, onOpenTagEditor,
                            Modifier.fillMaxWidth().weight(0.60f),
                            fullScreen = false,
                            queueCollapsed = false,
                            queueCount = queueItems.size,
                            showTopQueueToggle = true,
                            onToggleQueue = { queueState = QueueSheetState.COLLAPSED },
                        )
                        QueuePanel(
                            queue = queueItems,
                            currentIndex = currentIndex,
                            activeArtist = artist,
                            activeAlbum = album,
                            activePlaying = playing,
                            activeDurationFrames = duration,
                            activeSampleRate = sampleRate,
                            expressiveEnabled = expressiveEnabled,
                            isDarkTheme = isDarkTheme,
                            twoPane = false,
                            expanded = false,
                            onToggleExpand = { queueState = QueueSheetState.EXPANDED },
                            onCollapseQueue = { queueState = QueueSheetState.COLLAPSED },
                            onSelect = onSelect,
                            onOpenFiles = onOpenFiles,
                            onOpenFolder = onOpenFolder,
                            onClearQueue = onClearQueue,
                            onRemoveItem = onRemoveQueueItem,
                            onMoveItem = onMoveQueueItem,
                            modifier = Modifier.fillMaxWidth().weight(0.40f).heightIn(min = 180.dp),
                        )
                    }
                }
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
    isDarkTheme: Boolean,
    albumSpan: AlbumScrubberSpan?,
    currentTrackStartSample: Long,
    onPlayPause: () -> Unit,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
    onSeek: (Int) -> Unit,
    onAlbumSeek: (Int, Int) -> Unit,
    onCycleLoop: () -> Unit,
    onToggleShuffle: () -> Unit,
    onVolumeChange: (Float) -> Unit,
    onToggleMute: () -> Unit,
    onOpenSettings: () -> Unit,
    onOpenTagEditor: () -> Unit,
    modifier: Modifier,
    fullScreen: Boolean = false,
    queueCollapsed: Boolean = false,
    queueCount: Int = 0,
    showTopQueueToggle: Boolean = true,
    onToggleQueue: () -> Unit = {},
) {
    var scrubberMode by remember(albumSpan?.containerKey) { mutableStateOf(ScrubberMode.TRACK) }
    val effectiveScrubberMode = if (albumSpan != null) scrubberMode else ScrubberMode.TRACK
    var sliderValue by remember(currentIndex, effectiveScrubberMode) {
        mutableFloatStateOf(
            ScrubberMath.progressFraction(
                mode = effectiveScrubberMode,
                trackPositionFrames = position,
                trackDurationFrames = duration,
                currentTrackStartSample = currentTrackStartSample,
                albumTotalSamples = albumSpan?.totalSamples ?: 0L,
            ),
        )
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
    LaunchedEffect(position, duration, currentIndex, effectiveScrubberMode, currentTrackStartSample, albumSpan) {
        if (!isScrubbing) {
            sliderValue = ScrubberMath.progressFraction(
                mode = effectiveScrubberMode,
                trackPositionFrames = position,
                trackDurationFrames = duration,
                currentTrackStartSample = currentTrackStartSample,
                albumTotalSamples = albumSpan?.totalSamples ?: 0L,
            )
        }
    }
    val bitmap by produceState<androidx.compose.ui.graphics.ImageBitmap?>(initialValue = null, key1 = artwork) {
        value = if (artwork == null || artwork.isEmpty()) {
            null
        } else {
            kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Default) {
                decodeDownsampledArtwork(artwork, maxDimPx = 640)
            }
        }
    }

    BoxWithConstraints(modifier) {
        val compact = maxHeight < 500.dp
        val padH = if (compact) 14.dp else 20.dp
        val padV = if (compact) 4.dp else 10.dp
        val hasSpectrum = spectrumEnabled && spectrumTap != null
        val spectrumHeight = if (compact) 26.dp else 44.dp
        val albumToggleBudget = if (albumSpan != null) 50.dp else 0.dp
        val spectrumBudget = if (hasSpectrum) (spectrumHeight + if (compact) 4.dp else 8.dp) else 0.dp
        val maxArt = if (fullScreen) 264.dp else 200.dp
        val artworkSize = if (compact) {
            (maxHeight - 232.dp - albumToggleBudget - spectrumBudget).coerceIn(64.dp, 128.dp)
        } else {
            (maxHeight - 308.dp - albumToggleBudget - spectrumBudget).coerceIn(96.dp, maxArt)
        }

        Box(Modifier.fillMaxSize()) {
            Column(
                Modifier
                    .fillMaxSize()
                    .then(if (fullScreen) Modifier.navigationBarsPadding() else Modifier)
                    .padding(horizontal = padH, vertical = padV),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                if (!compact) {
                    Row(
                        Modifier.fillMaxWidth().statusBarsPadding(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        if (showTopQueueToggle) {
                            QueueTogglePill(
                                queueCount = queueCount,
                                queueCollapsed = queueCollapsed,
                                expressiveEnabled = expressiveEnabled,
                                onToggleQueue = onToggleQueue,
                            )
                        } else {
                            Spacer(Modifier.width(1.dp))
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(4.dp), verticalAlignment = Alignment.CenterVertically) {
                            if (taggableV5) {
                                OutlinedIconButton(onClick = onOpenTagEditor, modifier = Modifier.sizeIn(minWidth = 44.dp, minHeight = 44.dp)) {
                                    Icon(Icons.Outlined.Edit, contentDescription = "Edit tags")
                                }
                            }
                            OutlinedIconButton(onClick = onOpenSettings, modifier = Modifier.sizeIn(minWidth = 44.dp, minHeight = 44.dp)) {
                                Icon(Icons.Outlined.Settings, contentDescription = "Settings")
                            }
                        }
                    }
                }

            // Flexible upper hero section scrolls cleanly on ultra-compact screens without ever crushing transport controls.
            Column(
                Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.Center,
            ) {
                Box(Modifier.size(artworkSize), contentAlignment = Alignment.Center) {
                    val artBorder = if (!isDarkTheme) {
                        BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
                    } else {
                        null
                    }
                    Surface(
                        Modifier.fillMaxSize(),
                        shape = MaterialTheme.shapes.extraLarge,
                        color = MaterialTheme.colorScheme.surfaceVariant,
                        border = artBorder,
                    ) {
                        if (bitmap == null) {
                            val logo = if (expressiveEnabled || !isDarkTheme) {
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
                                bitmap = bitmap!!,
                                contentDescription = "Album artwork",
                                modifier = Modifier.fillMaxSize(),
                                contentScale = ContentScale.Crop,
                            )
                        }
                    }
                }
                Spacer(Modifier.height(if (compact) 6.dp else 10.dp))
                Text(
                    title.ifBlank { "No track selected" },
                    style = if (compact) MaterialTheme.typography.titleMedium else MaterialTheme.typography.titleLarge,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Surface(
                    shape = MaterialTheme.shapes.small,
                    color = MaterialTheme.colorScheme.surfaceVariant,
                    border = if (!isDarkTheme) BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant) else null,
                ) {
                    Text(
                        subtitle,
                        modifier = Modifier.padding(horizontal = 10.dp, vertical = if (compact) 2.dp else 4.dp),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = if (compact) 1 else 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                if (spectrumEnabled && spectrumTap != null) {
                    SpectrumBars(
                        playing = playing,
                        sampleRate = sampleRate,
                        tap = spectrumTap,
                        modifier = Modifier.fillMaxWidth().height(spectrumHeight).padding(top = if (compact) 4.dp else 8.dp),
                    )
                }
            }

            // Pinned bottom transport & volume dock — never allowed to shrink below touch-target height!
            Column(
                Modifier.fillMaxWidth(),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                if (decoding) LinearProgressIndicator(Modifier.fillMaxWidth())
                if (albumSpan != null) {
                    SingleChoiceSegmentedButtonRow(
                        modifier = Modifier.heightIn(min = 32.dp).padding(bottom = 2.dp),
                    ) {
                        ScrubberMode.entries.forEachIndexed { idx, mode ->
                            SegmentedButton(
                                selected = scrubberMode == mode,
                                onClick = { scrubberMode = mode },
                                shape = SegmentedButtonDefaults.itemShape(index = idx, count = ScrubberMode.entries.size),
                                label = { Text(mode.label, style = MaterialTheme.typography.labelSmall, maxLines = 1) },
                            )
                        }
                    }
                }
                val tickFractions = remember(albumSpan, effectiveScrubberMode) {
                    if (effectiveScrubberMode == ScrubberMode.ALBUM && albumSpan != null) {
                        ScrubberMath.interiorTickFractions(albumSpan)
                    } else {
                        emptyList()
                    }
                }
                val tickColor = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.5f)
                Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
                    if (tickFractions.isNotEmpty()) {
                        // Visual-only track boundary ticks along the rail (no individual marker hitboxes on compact touch).
                        Canvas(
                            Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 10.dp)
                                .height(16.dp),
                        ) {
                            tickFractions.forEach { frac ->
                                val x = size.width * frac.coerceIn(0f, 1f)
                                drawLine(
                                    color = tickColor,
                                    start = Offset(x, size.height * 0.2f),
                                    end = Offset(x, size.height * 0.8f),
                                    strokeWidth = 2f,
                                )
                            }
                        }
                    }
                    Slider(
                        value = sliderValue.coerceIn(0f, 1f),
                        onValueChange = {
                            isScrubbing = true
                            sliderValue = it
                        },
                        onValueChangeFinished = {
                            isScrubbing = false
                            val target = ScrubberMath.resolveSeek(
                                mode = effectiveScrubberMode,
                                fraction = sliderValue,
                                currentQueueIndex = currentIndex,
                                trackDurationFrames = duration,
                                albumSpan = albumSpan,
                            )
                            if (effectiveScrubberMode == ScrubberMode.ALBUM && target.queueIndex != currentIndex) {
                                onAlbumSeek(target.queueIndex, target.localFrame)
                            } else if (duration > 0) {
                                onSeek(target.localFrame)
                            }
                        },
                        enabled = (duration > 0 || (effectiveScrubberMode == ScrubberMode.ALBUM && (albumSpan?.totalSamples ?: 0L) > 0L)) && !decoding,
                        modifier = Modifier.fillMaxWidth().heightIn(min = 36.dp),
                    )
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                    Text(
                        formatTimeLong(
                            ScrubberMath.displayedPositionFrames(effectiveScrubberMode, position, currentTrackStartSample),
                            sampleRate,
                        ),
                        style = MaterialTheme.typography.labelSmall,
                    )
                    Text(
                        formatTimeLong(
                            ScrubberMath.displayedDurationFrames(effectiveScrubberMode, duration, albumSpan),
                            sampleRate,
                        ),
                        style = MaterialTheme.typography.labelSmall,
                    )
                }
                error?.let {
                    Text(it, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                }
                Row(
                    modifier = Modifier.requiredHeightIn(min = 48.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    FilledTonalIconButton(onClick = onCycleLoop, modifier = Modifier.sizeIn(minWidth = 40.dp, minHeight = 40.dp)) {
                        Icon(
                            if (loopMode == LoopMode.ONE) Icons.Outlined.RepeatOne else Icons.Outlined.Repeat,
                            contentDescription = "Loop ${loopMode.name}",
                        )
                    }
                    if (expressiveEnabled) {
                        Button(onClick = onPrevious, shapes = ButtonDefaults.shapes()) { Text("Prev", maxLines = 1) }
                        FilledTonalButton(onClick = onPlayPause, shapes = ButtonDefaults.shapes()) { Text(if (playing) "Pause" else "Play", maxLines = 1) }
                        Button(onClick = onNext, shapes = ButtonDefaults.shapes()) { Text("Next", maxLines = 1) }
                    } else {
                        val btnShape = MaterialTheme.shapes.medium
                        Button(onClick = onPrevious, shape = btnShape) { Text("Prev", maxLines = 1) }
                        FilledTonalButton(onClick = onPlayPause, shape = btnShape) { Text(if (playing) "Pause" else "Play", maxLines = 1) }
                        Button(onClick = onNext, shape = btnShape) { Text("Next", maxLines = 1) }
                    }
                    FilledTonalIconButton(onClick = onToggleShuffle, modifier = Modifier.sizeIn(minWidth = 40.dp, minHeight = 40.dp)) {
                        Icon(Icons.Outlined.Shuffle, contentDescription = "Shuffle", tint = if (shuffle) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface)
                    }
                }
                Row(
                    Modifier.fillMaxWidth().requiredHeightIn(min = 44.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    IconButton(onClick = onToggleMute, modifier = Modifier.requiredSize(44.dp)) {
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
            }
        }
        if (compact) {
            if (showTopQueueToggle) {
                Box(
                    Modifier
                        .align(Alignment.TopStart)
                        .statusBarsPadding()
                        .padding(horizontal = padH, vertical = 4.dp),
                ) {
                    QueueTogglePill(
                        queueCount = queueCount,
                        queueCollapsed = queueCollapsed,
                        expressiveEnabled = expressiveEnabled,
                        onToggleQueue = onToggleQueue,
                    )
                }
            }
            Row(
                Modifier
                    .align(Alignment.TopEnd)
                    .statusBarsPadding()
                    .padding(horizontal = padH, vertical = 4.dp),
                horizontalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                if (taggableV5) {
                    OutlinedIconButton(onClick = onOpenTagEditor, modifier = Modifier.sizeIn(minWidth = 44.dp, minHeight = 44.dp)) {
                        Icon(Icons.Outlined.Edit, contentDescription = "Edit tags")
                    }
                }
                OutlinedIconButton(onClick = onOpenSettings, modifier = Modifier.sizeIn(minWidth = 44.dp, minHeight = 44.dp)) {
                    Icon(Icons.Outlined.Settings, contentDescription = "Settings")
                }
            }
        }
    }
    }
}

private fun decodeDownsampledArtwork(bytes: ByteArray, maxDimPx: Int): androidx.compose.ui.graphics.ImageBitmap? {
    return try {
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
        var sample = 1
        while (bounds.outWidth / sample > maxDimPx * 2 || bounds.outHeight / sample > maxDimPx * 2) {
            sample *= 2
        }
        val opts = BitmapFactory.Options().apply { inSampleSize = sample }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts)?.asImageBitmap()
    } catch (_: Throwable) {
        null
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
    val scratch = remember { FloatArray(SpectrumAnalyzer.BANDS) }
    val frameTick = remember { mutableIntStateOf(0) }
    val color = MaterialTheme.colorScheme.primary
    val track = MaterialTheme.colorScheme.surfaceVariant
    LaunchedEffect(playing, sampleRate, analyzer) {
        var last = System.nanoTime()
        while (true) {
            val now = System.nanoTime()
            val dt = ((now - last) / 1_000_000_000f).coerceIn(0.001f, 0.25f)
            last = now
            val allIdle = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Default) {
                analyzer.update(sampleRate, dt, playing, scratch)
                !playing && scratch.all { it <= 0.002f }
            }
            if (allIdle) {
                levels.fill(0f)
                frameTick.intValue++
                break
            } else {
                scratch.copyInto(levels)
                frameTick.intValue++
            }
            delay(40)
        }
    }
    Canvas(modifier) {
        @Suppress("UNUSED_EXPRESSION")
        frameTick.intValue
        val barWidth = size.width / (SpectrumAnalyzer.BANDS * 1.6f)
        val gap = barWidth * 0.6f
        var x = 0f
        for (i in levels.indices) {
            val h = size.height * levels[i].coerceIn(0f, 1f)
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

private fun formatTimeLong(frames: Long, sampleRate: Int): String {
    val totalSeconds = if (sampleRate > 0) frames.coerceAtLeast(0L) / sampleRate.toLong() else 0L
    val hours = totalSeconds / 3600L
    val minutes = (totalSeconds % 3600L) / 60L
    val seconds = totalSeconds % 60L
    return if (hours > 0L) "%d:%02d:%02d".format(hours, minutes, seconds)
    else "%d:%02d".format(minutes, seconds)
}

private sealed class QueueDisplayEntry(val key: String) {
    data class AlbumHeader(
        val runKey: String,
        val albumTitle: String,
        val trackCount: Int,
    ) : QueueDisplayEntry("hdr:$runKey")

    data class TrackRow(
        val queueIndex: Int,
        val item: QueueItem,
        val inAlbumGroup: Boolean,
        val isFirstInGroup: Boolean,
        val isLastInGroup: Boolean,
    ) : QueueDisplayEntry("trk:$queueIndex:${item.uri}")
}

private fun buildQueueDisplayEntries(queue: List<QueueItem>): List<QueueDisplayEntry> {
    if (queue.isEmpty()) return emptyList()
    val out = ArrayList<QueueDisplayEntry>(queue.size + 4)
    var i = 0
    while (i < queue.size) {
        val item = queue[i]
        if (item.isVirtualAlbumTrack) {
            var end = i + 1
            while (end < queue.size && queue[end].sameContainerAs(item)) {
                end++
            }
            val runLen = end - i
            val stem = item.effectiveContainerUriString()
                .substringAfterLast('/')
                .substringAfterLast("%2F")
                .substringAfterLast("%2f")
                .substringBeforeLast('.')
                .ifBlank { "V6 Album" }
            val label = item.albumTitle?.takeIf(String::isNotBlank) ?: stem
            out += QueueDisplayEntry.AlbumHeader(
                runKey = "$i:${item.effectiveContainerUriString()}",
                albumTitle = label,
                trackCount = runLen,
            )
            for (idx in i until end) {
                out += QueueDisplayEntry.TrackRow(
                    queueIndex = idx,
                    item = queue[idx],
                    inAlbumGroup = true,
                    isFirstInGroup = idx == i,
                    isLastInGroup = idx == end - 1,
                )
            }
            i = end
        } else {
            out += QueueDisplayEntry.TrackRow(
                queueIndex = i,
                item = item,
                inAlbumGroup = false,
                isFirstInGroup = false,
                isLastInGroup = false,
            )
            i++
        }
    }
    return out
}

@Composable
private fun DockedMiniPlayerBar(
    title: String,
    artist: String,
    album: String,
    artwork: ByteArray?,
    playing: Boolean,
    decoding: Boolean,
    expressiveEnabled: Boolean,
    isDarkTheme: Boolean,
    onPlayPause: () -> Unit,
    onNext: () -> Unit,
    onCollapseQueue: () -> Unit,
) {
    val thumb by produceState<androidx.compose.ui.graphics.ImageBitmap?>(initialValue = null, key1 = artwork) {
        value = if (artwork == null || artwork.isEmpty()) {
            null
        } else {
            kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Default) {
                decodeDownsampledArtwork(artwork, maxDimPx = 128)
            }
        }
    }
    Surface(
        modifier = Modifier.fillMaxWidth().statusBarsPadding(),
        color = MaterialTheme.colorScheme.surfaceContainer,
        border = if (!isDarkTheme) BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant) else null,
    ) {
        Column(Modifier.fillMaxWidth()) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 12.dp, vertical = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Surface(
                    modifier = Modifier.size(44.dp),
                    shape = MaterialTheme.shapes.medium,
                    color = MaterialTheme.colorScheme.surfaceVariant,
                    border = if (!isDarkTheme) BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant) else null,
                ) {
                    if (thumb != null) {
                        Image(
                            bitmap = thumb!!,
                            contentDescription = "Now playing artwork",
                            modifier = Modifier.fillMaxSize(),
                            contentScale = ContentScale.Crop,
                        )
                    } else {
                        Image(
                            painter = painterResource(R.drawable.player_logo),
                            contentDescription = "7ZLAF logo",
                            modifier = Modifier.fillMaxSize().padding(4.dp),
                            contentScale = ContentScale.Fit,
                        )
                    }
                }
                Column(Modifier.weight(1f)) {
                    Text(
                        title.ifBlank { "No track selected" },
                        style = MaterialTheme.typography.titleSmall,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    val miniSub = listOf(artist, album).filter(String::isNotBlank).joinToString(" · ")
                        .ifBlank { "7ZLAF Player" }
                    Text(
                        miniSub,
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                FilledTonalIconButton(
                    onClick = onPlayPause,
                    modifier = Modifier.size(38.dp),
                ) {
                    Icon(
                        if (playing) Icons.Outlined.Pause else Icons.Outlined.PlayArrow,
                        contentDescription = if (playing) "Pause" else "Play",
                    )
                }
                IconButton(
                    onClick = onNext,
                    modifier = Modifier.size(36.dp),
                ) {
                    Icon(Icons.Outlined.SkipNext, contentDescription = "Next")
                }
                FilledTonalButton(
                    onClick = onCollapseQueue,
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 0.dp),
                    modifier = Modifier.height(34.dp),
                ) {
                    Icon(Icons.Outlined.KeyboardArrowDown, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(2.dp))
                    Text("Player", style = MaterialTheme.typography.labelMedium, maxLines = 1)
                }
            }
            if (decoding) LinearProgressIndicator(Modifier.fillMaxWidth())
        }
    }
}

@Composable
private fun QueuePanel(
    queue: List<QueueItem>,
    currentIndex: Int,
    activeArtist: String,
    activeAlbum: String,
    activePlaying: Boolean,
    activeDurationFrames: Int,
    activeSampleRate: Int,
    expressiveEnabled: Boolean,
    isDarkTheme: Boolean,
    twoPane: Boolean,
    expanded: Boolean,
    onToggleExpand: (() -> Unit)?,
    onCollapseQueue: (() -> Unit)? = null,
    onSelect: (Int) -> Unit,
    onOpenFiles: () -> Unit,
    onOpenFolder: () -> Unit,
    onClearQueue: () -> Unit,
    onRemoveItem: (Int) -> Unit,
    onMoveItem: (Int, Int) -> Unit,
    modifier: Modifier,
) {
    val listState = rememberLazyListState()
    val coroutineScope = rememberCoroutineScope()
    var reorderMode by remember { mutableStateOf(false) }
    val showReorderControls = (reorderMode || (expanded && !twoPane)) && queue.size > 1

    val displayEntries = remember(queue) { buildQueueDisplayEntries(queue) }
    val totalSummary = remember(queue, currentIndex, activeDurationFrames, activeSampleRate) {
        val countLabel = if (queue.size == 1) "1 track" else "${queue.size} tracks"
        var totalMs = 0L
        var anyKnownDuration = false
        queue.forEachIndexed { idx, item ->
            val sr = if (idx == currentIndex && activeSampleRate > 0) activeSampleRate else item.sampleRate
            val frames = if (idx == currentIndex && activeDurationFrames > 0) activeDurationFrames.toLong() else item.durationFrames
            if (sr > 0 && frames > 0L) {
                totalMs += (frames * 1_000L) / sr.toLong()
                anyKnownDuration = true
            }
        }
        if (anyKnownDuration) {
            val totalSeconds = totalMs / 1_000L
            val h = totalSeconds / 3600L
            val m = (totalSeconds % 3600L) / 60L
            val s = totalSeconds % 60L
            val durStr = if (h > 0L) "%d:%02d:%02d".format(h, m, s) else "%d:%02d".format(m, s)
            "$countLabel · $durStr"
        } else {
            countLabel
        }
    }

    val panelShape = if (!twoPane && !expanded) {
        RoundedCornerShape(topStart = 24.dp, topEnd = 24.dp)
    } else {
        RoundedCornerShape(0.dp)
    }
    val panelColor = if (twoPane) {
        MaterialTheme.colorScheme.surfaceContainerLow
    } else {
        MaterialTheme.colorScheme.surfaceContainerLow
    }
    val panelBorder = if (!isDarkTheme) {
        BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    } else {
        BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.25f))
    }

    Surface(
        modifier = modifier,
        shape = panelShape,
        color = panelColor,
        border = panelBorder,
    ) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .then(if (twoPane) Modifier.statusBarsPadding() else Modifier)
                .navigationBarsPadding()
                .padding(horizontal = 12.dp, vertical = 10.dp),
        ) {
            // Queue header bar
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                Text(
                    "Queue",
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                )
                Surface(
                    shape = MaterialTheme.shapes.small,
                    color = MaterialTheme.colorScheme.secondaryContainer,
                ) {
                    Text(
                        totalSummary,
                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 2.dp),
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSecondaryContainer,
                        maxLines = 1,
                    )
                }
                Spacer(Modifier.weight(1f))
                if (currentIndex in queue.indices) {
                    TextButton(
                        onClick = {
                            val targetEntryIdx = displayEntries.indexOfFirst {
                                it is QueueDisplayEntry.TrackRow && it.queueIndex == currentIndex
                            }
                            if (targetEntryIdx >= 0) {
                                coroutineScope.launch { listState.animateScrollToItem(targetEntryIdx) }
                            }
                        },
                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 0.dp),
                        modifier = Modifier.height(32.dp),
                    ) {
                        Icon(Icons.Outlined.MyLocation, contentDescription = null, modifier = Modifier.size(15.dp))
                        Spacer(Modifier.width(3.dp))
                        Text("Now", style = MaterialTheme.typography.labelMedium, maxLines = 1)
                    }
                }
                if ((!expanded || twoPane) && queue.size > 1) {
                    IconButton(
                        onClick = { reorderMode = !reorderMode },
                        modifier = Modifier
                            .size(34.dp)
                            .semantics { contentDescription = if (reorderMode) "Done reordering" else "Reorder queue" },
                    ) {
                        Icon(
                            Icons.Outlined.SwapVert,
                            contentDescription = if (reorderMode) "Done reordering" else "Reorder queue",
                            tint = if (reorderMode) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.size(20.dp),
                        )
                    }
                }
                if (twoPane) {
                    if (onCollapseQueue != null) {
                        IconButton(
                            onClick = onCollapseQueue,
                            modifier = Modifier.size(34.dp),
                        ) {
                            Icon(
                                Icons.Outlined.ChevronLeft,
                                contentDescription = "Hide queue",
                                modifier = Modifier.size(22.dp),
                            )
                        }
                    }
                } else if (!expanded) {
                    if (onToggleExpand != null) {
                        IconButton(
                            onClick = onToggleExpand,
                            modifier = Modifier.size(34.dp),
                        ) {
                            Icon(
                                Icons.Outlined.KeyboardArrowUp,
                                contentDescription = "Expand queue",
                                modifier = Modifier.size(22.dp),
                            )
                        }
                    }
                    if (onCollapseQueue != null) {
                        IconButton(
                            onClick = onCollapseQueue,
                            modifier = Modifier.size(34.dp),
                        ) {
                            Icon(
                                Icons.Outlined.KeyboardArrowDown,
                                contentDescription = "Hide queue",
                                modifier = Modifier.size(22.dp),
                            )
                        }
                    }
                } else {
                    if (onToggleExpand != null) {
                        IconButton(
                            onClick = onToggleExpand,
                            modifier = Modifier.size(34.dp),
                        ) {
                            Icon(
                                Icons.Outlined.KeyboardArrowDown,
                                contentDescription = "Split queue",
                                modifier = Modifier.size(22.dp),
                            )
                        }
                    }
                    if (onCollapseQueue != null) {
                        IconButton(
                            onClick = onCollapseQueue,
                            modifier = Modifier.size(34.dp),
                        ) {
                            Icon(
                                Icons.Outlined.Close,
                                contentDescription = "Hide queue",
                                modifier = Modifier.size(20.dp),
                            )
                        }
                    }
                }
            }

            Spacer(Modifier.height(6.dp))

            // Compact 1-row action toolbar
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                val btnShape = if (expressiveEnabled) ButtonDefaults.shape else MaterialTheme.shapes.medium
                Button(
                    onClick = onOpenFiles,
                    shape = btnShape,
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp),
                    modifier = Modifier.height(36.dp),
                ) {
                    Icon(Icons.AutoMirrored.Outlined.NoteAdd, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(4.dp))
                    Text("Files", style = MaterialTheme.typography.labelMedium, maxLines = 1)
                }
                OutlinedButton(
                    onClick = onOpenFolder,
                    shape = btnShape,
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp),
                    modifier = Modifier.height(36.dp),
                ) {
                    Icon(Icons.Outlined.CreateNewFolder, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(4.dp))
                    Text("Folder", style = MaterialTheme.typography.labelMedium, maxLines = 1)
                }
                Spacer(Modifier.weight(1f))
                OutlinedButton(
                    onClick = onClearQueue,
                    enabled = queue.isNotEmpty(),
                    shape = btnShape,
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 0.dp),
                    modifier = Modifier.height(36.dp),
                ) {
                    Icon(Icons.Outlined.DeleteSweep, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(4.dp))
                    Text("Clear", style = MaterialTheme.typography.labelMedium, maxLines = 1)
                }
            }

            Spacer(Modifier.height(8.dp))

            if (queue.isEmpty()) {
                Surface(
                    modifier = Modifier.fillMaxWidth().weight(1f),
                    shape = MaterialTheme.shapes.large,
                    color = MaterialTheme.colorScheme.surface,
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f)),
                ) {
                    Column(
                        modifier = Modifier.fillMaxSize().padding(20.dp),
                        verticalArrangement = Arrangement.Center,
                        horizontalAlignment = Alignment.CenterHorizontally,
                    ) {
                        Icon(
                            Icons.AutoMirrored.Outlined.QueueMusic,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.size(32.dp),
                        )
                        Spacer(Modifier.height(8.dp))
                        Text(
                            "Queue is empty",
                            style = MaterialTheme.typography.titleSmall,
                            fontWeight = FontWeight.Medium,
                        )
                        Spacer(Modifier.height(4.dp))
                        Text(
                            "Tap Files or Folder to add .7ZLAF tracks, v6 albums, FLAC, or WAV files.",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            textAlign = TextAlign.Center,
                        )
                    }
                }
            } else {
                LazyColumn(
                    state = listState,
                    modifier = Modifier.weight(1f).fillMaxWidth(),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                    contentPadding = PaddingValues(bottom = 8.dp),
                ) {
                    items(displayEntries, key = { it.key }) { entry ->
                        when (entry) {
                            is QueueDisplayEntry.AlbumHeader -> {
                                Row(
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .padding(top = 4.dp, bottom = 2.dp, start = 2.dp, end = 2.dp),
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                                ) {
                                    Surface(
                                        shape = RoundedCornerShape(6.dp),
                                        color = MaterialTheme.colorScheme.primaryContainer,
                                    ) {
                                        Row(
                                            modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp),
                                            verticalAlignment = Alignment.CenterVertically,
                                            horizontalArrangement = Arrangement.spacedBy(3.dp),
                                        ) {
                                            Icon(
                                                Icons.Outlined.Album,
                                                contentDescription = null,
                                                tint = MaterialTheme.colorScheme.onPrimaryContainer,
                                                modifier = Modifier.size(12.dp),
                                            )
                                            Text(
                                                "V6 ALBUM",
                                                style = MaterialTheme.typography.labelSmall,
                                                fontWeight = FontWeight.SemiBold,
                                                color = MaterialTheme.colorScheme.onPrimaryContainer,
                                                maxLines = 1,
                                            )
                                        }
                                    }
                                    Text(
                                        entry.albumTitle,
                                        style = MaterialTheme.typography.labelMedium,
                                        fontWeight = FontWeight.SemiBold,
                                        color = MaterialTheme.colorScheme.onSurface,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis,
                                        modifier = Modifier.weight(1f),
                                    )
                                    val runBadge = if (entry.trackCount > 1) {
                                        "${entry.trackCount} tracks · Gapless"
                                    } else {
                                        "1 track"
                                    }
                                    Text(
                                        runBadge,
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                                        maxLines = 1,
                                    )
                                }
                            }
                            is QueueDisplayEntry.TrackRow -> {
                                val index = entry.queueIndex
                                val item = entry.item
                                val isCurrent = index == currentIndex
                                val effArtist = if (isCurrent && activeArtist.isNotBlank()) activeArtist else item.trackArtist.orEmpty()
                                val effAlbum = if (isCurrent && activeAlbum.isNotBlank()) activeAlbum else item.albumTitle.orEmpty()
                                val effFrames = if (isCurrent && activeDurationFrames > 0) activeDurationFrames.toLong() else item.durationFrames
                                val effSr = if (isCurrent && activeSampleRate > 0) activeSampleRate else item.sampleRate
                                QueueTrackRow(
                                    index = index,
                                    item = item,
                                    subtitle = buildQueueRowSubtitle(item, effArtist, effAlbum),
                                    durationText = if (effSr > 0 && effFrames > 0L) formatTimeLong(effFrames, effSr) else null,
                                    isCurrent = isCurrent,
                                    isPlaying = isCurrent && activePlaying,
                                    isDarkTheme = isDarkTheme,
                                    inAlbumGroup = entry.inAlbumGroup,
                                    showReorderControls = showReorderControls,
                                    canMoveUp = index > 0,
                                    canMoveDown = index < queue.lastIndex,
                                    onSelect = { onSelect(index) },
                                    onMoveUp = { onMoveItem(index, index - 1) },
                                    onMoveDown = { onMoveItem(index, index + 1) },
                                    onRemove = { onRemoveItem(index) },
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

private fun buildQueueRowSubtitle(item: QueueItem, artist: String, album: String): String {
    val parts = buildList {
        if (artist.isNotBlank()) add(artist)
        if (album.isNotBlank() && !item.isVirtualAlbumTrack) add(album)
        if (item.isVirtualAlbumTrack && item.trackIndex != null) {
            add("Track ${item.trackIndex}")
        } else if (isEmpty()) {
            val ext = item.name.substringAfterLast('.', "").uppercase()
            if (ext.isNotBlank() && ext.length <= 6) add(ext) else add("Audio track")
        }
    }
    return parts.joinToString(" · ")
}

@Composable
private fun QueueTrackRow(
    index: Int,
    item: QueueItem,
    subtitle: String,
    durationText: String?,
    isCurrent: Boolean,
    isPlaying: Boolean,
    isDarkTheme: Boolean,
    inAlbumGroup: Boolean,
    showReorderControls: Boolean,
    canMoveUp: Boolean,
    canMoveDown: Boolean,
    onSelect: () -> Unit,
    onMoveUp: () -> Unit,
    onMoveDown: () -> Unit,
    onRemove: () -> Unit,
) {
    val cardColor = when {
        isCurrent -> MaterialTheme.colorScheme.secondaryContainer
        else -> MaterialTheme.colorScheme.surface
    }
    val border = when {
        isCurrent -> BorderStroke(1.dp, MaterialTheme.colorScheme.primary)
        !isDarkTheme -> BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
        else -> BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.25f))
    }

    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (inAlbumGroup) {
            Box(
                modifier = Modifier
                    .width(3.dp)
                    .height(44.dp)
                    .clip(RoundedCornerShape(2.dp))
                    .background(
                        if (isCurrent) MaterialTheme.colorScheme.primary
                        else MaterialTheme.colorScheme.primary.copy(alpha = 0.35f),
                    ),
            )
            Spacer(Modifier.width(6.dp))
        }
        Surface(
            onClick = onSelect,
            modifier = Modifier.weight(1f),
            shape = MaterialTheme.shapes.medium,
            color = cardColor,
            border = border,
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(start = 10.dp, end = 4.dp, top = 8.dp, bottom = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Box(
                    modifier = Modifier
                        .size(30.dp)
                        .clip(RoundedCornerShape(8.dp))
                        .background(
                            if (isCurrent) MaterialTheme.colorScheme.primary
                            else MaterialTheme.colorScheme.surfaceVariant,
                        ),
                    contentAlignment = Alignment.Center,
                ) {
                    if (isCurrent) {
                        Icon(
                            if (isPlaying) Icons.Outlined.GraphicEq else Icons.Outlined.Pause,
                            contentDescription = if (isPlaying) "Playing" else "Paused",
                            tint = MaterialTheme.colorScheme.onPrimary,
                            modifier = Modifier.size(16.dp),
                        )
                    } else {
                        Text(
                            "%02d".format(index + 1),
                            style = MaterialTheme.typography.labelSmall,
                            fontWeight = FontWeight.SemiBold,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                        )
                    }
                }
                Column(Modifier.weight(1f)) {
                    Text(
                        item.name,
                        style = MaterialTheme.typography.bodyMedium,
                        fontWeight = if (isCurrent) FontWeight.SemiBold else FontWeight.Normal,
                        color = if (isCurrent) MaterialTheme.colorScheme.onSecondaryContainer else MaterialTheme.colorScheme.onSurface,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        subtitle,
                        style = MaterialTheme.typography.labelSmall,
                        color = if (isCurrent) {
                            MaterialTheme.colorScheme.onSecondaryContainer.copy(alpha = 0.8f)
                        } else {
                            MaterialTheme.colorScheme.onSurfaceVariant
                        },
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                if (durationText != null) {
                    Text(
                        durationText,
                        style = MaterialTheme.typography.labelSmall,
                        color = if (isCurrent) {
                            MaterialTheme.colorScheme.onSecondaryContainer
                        } else {
                            MaterialTheme.colorScheme.onSurfaceVariant
                        },
                        maxLines = 1,
                    )
                }
                if (showReorderControls) {
                    IconButton(
                        onClick = onMoveUp,
                        enabled = canMoveUp,
                        modifier = Modifier.size(30.dp),
                    ) {
                        Icon(
                            Icons.Outlined.KeyboardArrowUp,
                            contentDescription = "Move ${item.name} up",
                            modifier = Modifier.size(18.dp),
                        )
                    }
                    IconButton(
                        onClick = onMoveDown,
                        enabled = canMoveDown,
                        modifier = Modifier.size(30.dp),
                    ) {
                        Icon(
                            Icons.Outlined.KeyboardArrowDown,
                            contentDescription = "Move ${item.name} down",
                            modifier = Modifier.size(18.dp),
                        )
                    }
                }
                IconButton(
                    onClick = onRemove,
                    modifier = Modifier.size(32.dp),
                ) {
                    Icon(
                        Icons.Outlined.Close,
                        contentDescription = "Remove ${item.name}",
                        tint = if (isCurrent) {
                            MaterialTheme.colorScheme.onSecondaryContainer.copy(alpha = 0.85f)
                        } else {
                            MaterialTheme.colorScheme.onSurfaceVariant
                        },
                        modifier = Modifier.size(16.dp),
                    )
                }
            }
        }
    }
}