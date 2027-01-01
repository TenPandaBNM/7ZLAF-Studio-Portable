package com.github.tenpandabnm.zlafplayer.ui

import android.graphics.BitmapFactory
import android.media.MediaMetadataRetriever
import android.os.Build
import android.os.ParcelFileDescriptor
import android.util.LruCache
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.Crossfade
import androidx.compose.animation.SizeTransform
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.slideOutVertically
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectVerticalDragGestures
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
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.NoteAdd
import androidx.compose.material.icons.automirrored.outlined.PlaylistAdd
import androidx.compose.material.icons.automirrored.outlined.QueueMusic
import androidx.compose.material.icons.automirrored.outlined.VolumeOff
import androidx.compose.material.icons.automirrored.outlined.VolumeUp
import androidx.compose.material.icons.outlined.ChevronLeft
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.CreateNewFolder
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.DragHandle
import androidx.compose.material.icons.outlined.Edit
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.outlined.KeyboardArrowUp
import androidx.compose.material.icons.outlined.MusicNote
import androidx.compose.material.icons.outlined.Pause
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.Repeat
import androidx.compose.material.icons.outlined.RepeatOne
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.Shuffle
import androidx.compose.material.icons.outlined.SkipNext
import androidx.compose.material.icons.outlined.SkipPrevious
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3ExpressiveApi
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.FilledTonalIconButton
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.IconButtonDefaults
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
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.ImageShader
import androidx.compose.ui.graphics.ShaderBrush
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.TileMode
import androidx.compose.ui.graphics.asComposeRenderEffect
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.VectorPath
import androidx.compose.ui.graphics.vector.rememberVectorPainter
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.vectorResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import com.github.tenpandabnm.zlafplayer.R
import com.github.tenpandabnm.zlafplayer.decoder.ArtworkDecoder
import com.github.tenpandabnm.zlafplayer.decoder.SevenZlafDecoder
import com.github.tenpandabnm.zlafplayer.player.SpectrumAnalyzer
import com.github.tenpandabnm.zlafplayer.player.SpectrumTap
import com.github.tenpandabnm.zlafplayer.queue.LoopMode
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import java.io.ByteArrayOutputStream
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext

/**
 * Visibility and layout mode of the queue panel relative to [PlayerPanel].
 *
 * - [COLLAPSED]: Queue is hidden and the player occupies the full viewport.
 * - [SPLIT]: Queue and player are shown simultaneously (side-by-side in two-pane or stacked vertically).
 * - [EXPANDED]: Queue occupies the full viewport on single-pane layouts.
 */
private enum class QueueSheetState { COLLAPSED, SPLIT, EXPANDED }

/**
 * Returns an ordinal rank (`0`..`2`) used to determine forward versus reverse slide directions
 * during layout transitions between [QueueSheetState] values.
 */
private fun QueueSheetState.rank(): Int = when (this) {
    QueueSheetState.COLLAPSED -> 0
    QueueSheetState.SPLIT -> 1
    QueueSheetState.EXPANDED -> 2
}

/**
 * Holds a decoded [ImageBitmap] alongside a stable content/configuration [key] so crossfades
 * trigger only when the underlying artwork or backdrop parameters actually change.
 *
 * @property key Non-zero hash identifying the decoded image and render configuration, or `0` when absent.
 * @property bitmap Decoded artwork bitmap, or `null` when unavailable or disabled.
 */
private data class DecodedArtworkState(
    val key: Int,
    val bitmap: ImageBitmap?,
)

/**
 * Compact header pill showing the current queue item count and toggling queue panel visibility.
 *
 * @param queueCount Total number of tracks currently in the queue.
 * @param queueCollapsed Whether the queue panel is currently hidden; drives tint, border, and content description.
 * @param expressiveEnabled When `true`, uses a full pill ([CircleShape]) instead of medium rounded corners.
 * @param onToggleQueue Invoked when the user taps the pill to show or hide the queue.
 */
@Composable
private fun QueueTogglePill(
    queueCount: Int,
    queueCollapsed: Boolean,
    expressiveEnabled: Boolean,
    onToggleQueue: () -> Unit,
) {
    val label = "Queue · $queueCount"
    val desc = if (queueCollapsed) "Show queue" else "Hide queue"
    val shape = if (expressiveEnabled) CircleShape else MaterialTheme.shapes.medium
    val contentTint = if (queueCollapsed) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.primary
    val borderColor = if (queueCollapsed) MaterialTheme.colorScheme.outline else MaterialTheme.colorScheme.primary.copy(alpha = 0.7f)
    Surface(
        onClick = onToggleQueue,
        shape = shape,
        color = MaterialTheme.colorScheme.surfaceContainerHigh.copy(alpha = 0.72f),
        contentColor = contentTint,
        border = BorderStroke(1.dp, borderColor),
        modifier = Modifier
            .height(44.dp)
            .semantics { contentDescription = desc },
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 14.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            Icon(Icons.AutoMirrored.Outlined.QueueMusic, contentDescription = null, modifier = Modifier.size(18.dp))
            Text(label, style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.Medium, maxLines = 1)
        }
    }
}

/**
 * Top-level playback screen hosting the adaptive [PlayerPanel] and interactive [QueuePanel].
 *
 * Automatically switches between a two-pane layout (tablets / wide landscape screens where
 * `maxWidth >= 840.dp` or `maxWidth >= 700.dp && maxWidth > maxHeight`) and a single-pane
 * layout supporting [QueueSheetState.COLLAPSED], [QueueSheetState.SPLIT], and
 * [QueueSheetState.EXPANDED] states. Decoded foreground artwork, blurred backdrop, and
 * visualizer dual-hue states are hoisted above the layout transition so sheet state changes
 * neither re-decode images nor interrupt active crossfades.
 *
 * @param queue Current playback queue; snapshotted internally so `SnapshotStateList` mutations invalidate `remember` keys.
 * @param title Active track display title.
 * @param artist Active track artist metadata.
 * @param album Active track album metadata.
 * @param year Active track release year metadata.
 * @param genre Active track genre metadata.
 * @param encoderGeneration Optional 7ZLAF encoder generation label shown in the format badge.
 * @param encoderBackend Optional 7ZLAF encoder backend label shown in the format badge.
 * @param encoderMode Optional explicit encoder mode label taking precedence over generation/backend provenance.
 * @param artwork Raw encoded cover artwork bytes for the active track, or `null` if none.
 * @param position Current playback position in PCM frames within the active track.
 * @param duration Total length of the active track in PCM frames.
 * @param sampleRate Active audio stream sample rate in Hz.
 * @param bitDepth Active audio stream bit depth (bits per sample).
 * @param playing Whether audio playback is currently running.
 * @param decoding Whether the player is currently decoding/loading a track.
 * @param currentIndex Zero-based index of the active track in [queue], or out of bounds when idle.
 * @param loopMode Current queue/track repeat mode.
 * @param shuffle Whether shuffle order is active.
 * @param volume Normalized playback volume in `0f..1f`.
 * @param muted Whether audio output is currently muted.
 * @param spectrumEnabled Whether the live spectrum bar visualizer is enabled.
 * @param taggableV5 Whether the active track supports in-app v5 tag editing (controls tag-editor button visibility).
 * @param spectrumTap Optional audio tap feeding real-time samples to [SpectrumBars].
 * @param error Optional playback or decoding error message displayed above transport controls.
 * @param expressiveEnabled Whether Material 3 Expressive styling accents are enabled.
 * @param isDarkTheme Whether the dark color scheme is active; tunes scrim alphas, borders, and accent surfaces.
 * @param dspBypass When `true`, locks the volume slider at unity gain and displays a `DSP bypass` indicator.
 * @param blurredArtBackground Whether to render a blurred, dithered backdrop derived from [artwork].
 * @param artBlurRadiusPx Blur radius in pixels applied when generating the blurred backdrop.
 * @param visualizerArtColors Whether to tint [SpectrumBars] using dual hues extracted from [artwork].
 * @param onOpenSettings Invoked when the settings button is tapped.
 * @param onOpenTagEditor Invoked when the v5 tag editor button is tapped.
 * @param onCycleLoop Invoked to cycle [loopMode].
 * @param onToggleShuffle Invoked to toggle [shuffle].
 * @param onVolumeChange Invoked with the new normalized volume (`0f..1f`) as the user drags the volume slider.
 * @param onToggleMute Invoked when the mute/unmute icon button is tapped.
 * @param onOpenFiles Invoked to pick individual audio files to add to the queue.
 * @param onOpenFolder Invoked to pick a folder of audio files to add to the queue.
 * @param onClearQueue Invoked to remove all items from the queue.
 * @param onRemoveQueueItem Invoked with the zero-based queue index of an item to remove.
 * @param onMoveQueueItem Invoked with `(fromIndex, toIndex)` when a queue row is reordered.
 * @param onPlayPause Invoked to toggle playback state.
 * @param onPrevious Invoked to skip to the previous track.
 * @param onNext Invoked to skip to the next track.
 * @param onSeek Invoked with a target frame offset within the current track when scrubbing finishes.
 * @param onAlbumSeek Invoked with `(targetQueueIndex, localFrame)` when album-mode scrubbing lands on another track.
 * @param onSelect Invoked with the zero-based queue index when the user taps a queue row.
 */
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
    dspBypass: Boolean = false,
    blurredArtBackground: Boolean = false,
    artBlurRadiusPx: Int = 16,
    visualizerArtColors: Boolean = false,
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
    val bgArgb = MaterialTheme.colorScheme.background.toArgb()

    // Hoist decoded cover, blurred backdrop, and dual-hue states above AnimatedContent so
    // QueueSheetState layout changes never re-decode or interrupt active dissolve animations.
    val foregroundArtState by produceState(
        initialValue = DecodedArtworkState(key = 0, bitmap = null),
        key1 = artwork,
    ) {
        if (artwork == null || artwork.isEmpty()) {
            value = DecodedArtworkState(key = 0, bitmap = null)
        } else {
            val contentKey = artwork.contentHashCode().let { if (it == 0) 1 else it }
            if (value.key != contentKey) {
                val decoded = withContext(Dispatchers.Default) {
                    decodeDownsampledArtwork(artwork, maxDimPx = 640)
                }
                value = DecodedArtworkState(key = if (decoded != null) contentKey else 0, bitmap = decoded)
            }
        }
    }
    val blurredBackdropState by produceState(
        initialValue = DecodedArtworkState(key = 0, bitmap = null),
        key1 = artwork,
        key2 = blurredArtBackground,
        key3 = Triple(artBlurRadiusPx, bgArgb, isDarkTheme),
    ) {
        if (!blurredArtBackground || artwork == null || artwork.isEmpty()) {
            value = DecodedArtworkState(key = 0, bitmap = null)
        } else {
            val compositeKey = java.util.Objects.hash(
                artwork.contentHashCode(),
                artBlurRadiusPx,
                bgArgb,
                isDarkTheme,
            ).let { if (it == 0) 1 else it }
            if (value.key != compositeKey) {
                val blurred = withContext(Dispatchers.Default) {
                    ExperimentalVisuals.blurArtworkBytes(
                        bytes = artwork,
                        radiusPx = artBlurRadiusPx,
                        scrimArgb = bgArgb,
                        scrimTopAlpha = if (isDarkTheme) 0.70f else 0.74f,
                        scrimBottomAlpha = if (isDarkTheme) 0.84f else 0.83f,
                        targetWidth = ExperimentalVisuals.DEFAULT_BACKDROP_WIDTH,
                        targetHeight = ExperimentalVisuals.DEFAULT_BACKDROP_HEIGHT,
                    )
                }
                value = DecodedArtworkState(key = if (blurred != null) compositeKey else 0, bitmap = blurred)
            }
        }
    }
    val artDualHues by produceState<DualHuePair?>(
        initialValue = null,
        key1 = artwork,
        key2 = visualizerArtColors,
        key3 = isDarkTheme,
    ) {
        if (!visualizerArtColors || artwork == null || artwork.isEmpty()) {
            value = null
        } else {
            value = withContext(Dispatchers.Default) {
                ExperimentalVisuals.extractDualHuesFromBytes(artwork, isDarkTheme)
            }
        }
    }

    BoxWithConstraints(Modifier.fillMaxSize()) {
        val useTwoPane = maxWidth >= 840.dp || (maxWidth >= 700.dp && maxWidth > maxHeight)
        AnimatedContent(
            targetState = useTwoPane to queueState,
            transitionSpec = {
                val (initTwoPane, initSheet) = initialState
                val (targetTwoPane, targetSheet) = targetState
                if (targetTwoPane != initTwoPane) {
                    fadeIn(tween(240)) togetherWith fadeOut(tween(180))
                } else if (targetTwoPane) {
                    if (targetSheet.rank() > initSheet.rank()) {
                        (slideInHorizontally(tween(280, easing = FastOutSlowInEasing)) { -it / 8 } + fadeIn(tween(220))) togetherWith
                            fadeOut(tween(180))
                    } else {
                        fadeIn(tween(220)) togetherWith
                            (slideOutHorizontally(tween(260, easing = FastOutSlowInEasing)) { -it / 8 } + fadeOut(tween(180)))
                    }
                } else {
                    if (targetSheet.rank() > initSheet.rank()) {
                        (slideInVertically(tween(300, easing = FastOutSlowInEasing)) { it / 8 } + fadeIn(tween(240))) togetherWith
                            (slideOutVertically(tween(260, easing = FastOutSlowInEasing)) { -it / 14 } + fadeOut(tween(180)))
                    } else {
                        (slideInVertically(tween(280, easing = FastOutSlowInEasing)) { -it / 14 } + fadeIn(tween(220))) togetherWith
                            (slideOutVertically(tween(260, easing = FastOutSlowInEasing)) { it / 8 } + fadeOut(tween(180)))
                    }
                }.using(SizeTransform(clip = false))
            },
            modifier = Modifier.fillMaxSize(),
            label = "PlayerQueueLayoutTransition",
        ) { (twoPaneLayout, activeQueueState) ->
        if (twoPaneLayout) {
            if (activeQueueState == QueueSheetState.COLLAPSED) {
                PlayerPanel(
                    title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                    position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                    loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                    expressiveEnabled, isDarkTheme, activeAlbumSpan, currentTrackStartSample,
                    foregroundArtState, blurredBackdropState, artDualHues,
                    onPlayPause, onPrevious, onNext, onSeek, onAlbumSeek, onCycleLoop, onToggleShuffle,
                    onVolumeChange, onToggleMute, onOpenSettings, onOpenTagEditor,
                    Modifier.fillMaxSize(),
                    fullScreen = true,
                    queueCollapsed = true,
                    queueCount = queueItems.size,
                    showTopQueueToggle = true,
                    onToggleQueue = { queueState = QueueSheetState.SPLIT },
                    dspBypass = dspBypass,
                    visualizerArtColors = visualizerArtColors,
                )
            } else {
                Row(Modifier.fillMaxSize()) {
                    QueuePanel(
                        queue = queueItems,
                        currentIndex = currentIndex,
                        activeTitle = title,
                        activeArtist = artist,
                        activeAlbum = album,
                        activeArtwork = artwork,
                        activePlaying = playing,
                        activeDecoding = decoding,
                        activeDurationFrames = duration,
                        activeSampleRate = sampleRate,
                        isDarkTheme = isDarkTheme,
                        twoPane = true,
                        expanded = true,
                        onPlayPause = onPlayPause,
                        onToggleExpand = null,
                        onCollapseQueue = { queueState = QueueSheetState.COLLAPSED },
                        onSelect = onSelect,
                        onOpenFiles = onOpenFiles,
                        onOpenFolder = onOpenFolder,
                        onClearQueue = onClearQueue,
                        onRemoveItem = onRemoveQueueItem,
                        onMoveItem = onMoveQueueItem,
                        modifier = Modifier.weight(0.42f).fillMaxHeight(),
                    )
                    PlayerPanel(
                        title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                        position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                        loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                        expressiveEnabled, isDarkTheme, activeAlbumSpan, currentTrackStartSample,
                        foregroundArtState, blurredBackdropState, artDualHues,
                        onPlayPause, onPrevious, onNext, onSeek, onAlbumSeek, onCycleLoop, onToggleShuffle,
                        onVolumeChange, onToggleMute, onOpenSettings, onOpenTagEditor,
                        Modifier.weight(0.58f).fillMaxHeight(),
                        fullScreen = false,
                        queueCollapsed = false,
                        queueCount = queueItems.size,
                        showTopQueueToggle = false,
                        onToggleQueue = { queueState = QueueSheetState.COLLAPSED },
                        dspBypass = dspBypass,
                        visualizerArtColors = visualizerArtColors,
                    )
                }
            }
        } else {
            when (activeQueueState) {
                QueueSheetState.COLLAPSED -> {
                    PlayerPanel(
                        title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                        position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                        loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                        expressiveEnabled, isDarkTheme, activeAlbumSpan, currentTrackStartSample,
                        foregroundArtState, blurredBackdropState, artDualHues,
                        onPlayPause, onPrevious, onNext, onSeek, onAlbumSeek, onCycleLoop, onToggleShuffle,
                        onVolumeChange, onToggleMute, onOpenSettings, onOpenTagEditor,
                        Modifier.fillMaxSize(),
                        fullScreen = true,
                        queueCollapsed = true,
                        queueCount = queueItems.size,
                        showTopQueueToggle = true,
                        onToggleQueue = { queueState = QueueSheetState.SPLIT },
                        dspBypass = dspBypass,
                        visualizerArtColors = visualizerArtColors,
                    )
                }
                QueueSheetState.EXPANDED -> {
                    QueuePanel(
                        queue = queueItems,
                        currentIndex = currentIndex,
                        activeTitle = title,
                        activeArtist = artist,
                        activeAlbum = album,
                        activeArtwork = artwork,
                        activePlaying = playing,
                        activeDecoding = decoding,
                        activeDurationFrames = duration,
                        activeSampleRate = sampleRate,
                        isDarkTheme = isDarkTheme,
                        twoPane = false,
                        expanded = true,
                        onPlayPause = onPlayPause,
                        onToggleExpand = { queueState = QueueSheetState.SPLIT },
                        onCollapseQueue = { queueState = QueueSheetState.COLLAPSED },
                        onSelect = onSelect,
                        onOpenFiles = onOpenFiles,
                        onOpenFolder = onOpenFolder,
                        onClearQueue = onClearQueue,
                        onRemoveItem = onRemoveQueueItem,
                        onMoveItem = onMoveQueueItem,
                        modifier = Modifier.fillMaxSize(),
                    )
                }
                QueueSheetState.SPLIT -> {
                    Column(Modifier.fillMaxSize()) {
                        PlayerPanel(
                            title, artist, album, year, genre, encoderGeneration, encoderBackend, encoderMode,
                            position, duration, sampleRate, bitDepth, playing, decoding, currentIndex,
                            loopMode, shuffle, volume, muted, spectrumEnabled, taggableV5, spectrumTap, error,
                            expressiveEnabled, isDarkTheme, activeAlbumSpan, currentTrackStartSample,
                            foregroundArtState, blurredBackdropState, artDualHues,
                            onPlayPause, onPrevious, onNext, onSeek, onAlbumSeek, onCycleLoop, onToggleShuffle,
                            onVolumeChange, onToggleMute, onOpenSettings, onOpenTagEditor,
                            Modifier.fillMaxWidth().weight(0.58f),
                            fullScreen = false,
                            queueCollapsed = false,
                            queueCount = queueItems.size,
                            showTopQueueToggle = true,
                            onToggleQueue = { queueState = QueueSheetState.COLLAPSED },
                            dspBypass = dspBypass,
                            visualizerArtColors = visualizerArtColors,
                        )
                        QueuePanel(
                            queue = queueItems,
                            currentIndex = currentIndex,
                            activeTitle = title,
                            activeArtist = artist,
                            activeAlbum = album,
                            activeArtwork = artwork,
                            activePlaying = playing,
                            activeDecoding = decoding,
                            activeDurationFrames = duration,
                            activeSampleRate = sampleRate,
                            isDarkTheme = isDarkTheme,
                            twoPane = false,
                            expanded = false,
                            onPlayPause = onPlayPause,
                            onToggleExpand = { queueState = QueueSheetState.EXPANDED },
                            onCollapseQueue = { queueState = QueueSheetState.COLLAPSED },
                            onSelect = onSelect,
                            onOpenFiles = onOpenFiles,
                            onOpenFolder = onOpenFolder,
                            onClearQueue = onClearQueue,
                            onRemoveItem = onRemoveQueueItem,
                            onMoveItem = onMoveQueueItem,
                            modifier = Modifier.fillMaxWidth().weight(0.42f).heightIn(min = 190.dp),
                        )
                    }
                }
            }
        }
        }
    }
}

/**
 * Main playback panel displaying the blurred artwork backdrop, header actions, scrollable hero
 * section (artwork card, metadata, format provenance badge, optional [SpectrumBars]), and a
 * pinned bottom transport and volume dock.
 *
 * When `maxHeight < 500.dp`, switches to compact metrics and overlays the top action bar above
 * the scrollable hero area so transport controls never shrink below minimum touch targets. On
 * API 33+, applies an AGSL triangular-PDF dither `RenderEffect` over the blurred backdrop,
 * falling back to a tiled screen-space IGN dither brush on API 26–32.
 *
 * @param position Current playback position in PCM frames within the active track.
 * @param duration Total length of the active track in PCM frames.
 * @param sampleRate Active stream sample rate in Hz.
 * @param bitDepth Active stream bit depth (bits per sample).
 * @param albumSpan Non-null span metadata when the active track belongs to a multi-track virtual album, enabling Track/Album scrubber switching and boundary ticks.
 * @param currentTrackStartSample Starting sample offset of the active track within [albumSpan], or `0L` for standalone tracks.
 * @param foregroundArtState Pre-decoded foreground cover art state hoisted from [PlayerScreen].
 * @param blurredBackdropState Pre-rendered blurred backdrop state hoisted from [PlayerScreen].
 * @param artDualHues Optional artwork-extracted low/high frequency band colors for [SpectrumBars].
 * @param onSeek Invoked with the resolved local PCM frame offset when seeking within the active track.
 * @param onAlbumSeek Invoked with `(targetQueueIndex, localFrame)` when album-mode seeking jumps across tracks.
 * @param fullScreen Whether the panel occupies the full screen height (enables bottom navigation-bar padding and larger max artwork size).
 * @param queueCollapsed Whether the queue is currently hidden; forwarded to [QueueTogglePill].
 * @param queueCount Current number of items in the queue for the top toggle badge.
 * @param showTopQueueToggle Whether to display [QueueTogglePill] in the top-left corner.
 * @param onToggleQueue Invoked when [QueueTogglePill] is tapped.
 * @param dspBypass When `true`, disables the volume slider at `1f` and renders a `DSP bypass` badge.
 * @param visualizerArtColors When `true`, passes [artDualHues] to [SpectrumBars].
 */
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
    foregroundArtState: DecodedArtworkState,
    blurredBackdropState: DecodedArtworkState,
    artDualHues: DualHuePair?,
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
    dspBypass: Boolean = false,
    visualizerArtColors: Boolean = false,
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
    val metaSubtitle = remember(artist, album, year, genre) {
        val artistAlbum = listOf(artist.trim(), album.trim()).filter { it.isNotEmpty() }
        when {
            artistAlbum.isNotEmpty() -> artistAlbum.joinToString(" • ")
            year.isNotBlank() -> year.trim()
            genre.isNotBlank() -> genre.trim()
            else -> "7ZLAF Player"
        }
    }
    val formatBadgeText = remember(audioFormat, encoderGeneration, encoderBackend, encoderMode) {
        val mode = encoderMode?.trim()?.takeIf { it.isNotEmpty() }
        val provenance = mode ?: if (!encoderGeneration.isNullOrBlank()) {
            listOfNotNull(
                encoderGeneration.trim().takeIf { it.isNotEmpty() },
                encoderBackend?.trim()?.takeIf { it.isNotEmpty() },
            ).joinToString(" · ")
        } else {
            null
        }
        listOfNotNull(audioFormat, provenance).joinToString(" · ").ifBlank { null }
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
    val agslDitherEffect = remember {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            ExperimentalVisuals.createAgslDitherRenderEffect()?.asComposeRenderEffect()
        } else {
            null
        }
    }
    val ditherBrush = remember(agslDitherEffect) {
        if (agslDitherEffect == null) {
            ShaderBrush(
                ImageShader(
                    ExperimentalVisuals.createScreenSpaceDitherTile(128),
                    TileMode.Repeated,
                    TileMode.Repeated,
                ),
            )
        } else {
            null
        }
    }

    BoxWithConstraints(modifier) {
        val compact = maxHeight < 500.dp
        val padH = if (compact) 14.dp else 20.dp
        val padV = if (compact) 4.dp else 10.dp
        val hasSpectrum = spectrumEnabled && spectrumTap != null
        val spectrumHeight = if (compact) 26.dp else 44.dp
        val albumToggleBudget = if (albumSpan != null) 50.dp else 0.dp
        val formatPillBudget = if (formatBadgeText != null) 28.dp else 0.dp
        val spectrumBudget = if (hasSpectrum) (spectrumHeight + if (compact) 4.dp else 8.dp) else 0.dp
        val maxArt = if (fullScreen) 264.dp else 200.dp
        val artworkSize = if (compact) {
            (maxHeight - 256.dp - albumToggleBudget - formatPillBudget - spectrumBudget).coerceIn(64.dp, 128.dp)
        } else {
            (maxHeight - 348.dp - albumToggleBudget - formatPillBudget - spectrumBudget).coerceIn(96.dp, maxArt)
        }

        Box(Modifier.fillMaxSize()) {
            Crossfade(
                targetState = blurredBackdropState,
                animationSpec = tween(durationMillis = 520, easing = FastOutSlowInEasing),
                modifier = Modifier.fillMaxSize(),
                label = "BlurredBackdropDissolve",
            ) { state ->
                val backdropBmp = state.bitmap
                if (backdropBmp != null) {
                    if (agslDitherEffect != null) {
                        // API 33+: screen-pixel AGSL TPDF (±0.75 / 255.0) dither over RGBA_F16 linear backdrop.
                        Image(
                            bitmap = backdropBmp,
                            contentDescription = null,
                            modifier = Modifier
                                .fillMaxSize()
                                .graphicsLayer { renderEffect = agslDitherEffect },
                            contentScale = ContentScale.Crop,
                            filterQuality = FilterQuality.High,
                        )
                    } else {
                        Box(Modifier.fillMaxSize()) {
                            Image(
                                bitmap = backdropBmp,
                                contentDescription = null,
                                modifier = Modifier.fillMaxSize(),
                                contentScale = ContentScale.Crop,
                                filterQuality = FilterQuality.High,
                            )
                            // API 26-32 fallback: 1:1 physical-pixel monochromatic IGN dither overlay.
                            if (ditherBrush != null) {
                                Box(Modifier.fillMaxSize().background(ditherBrush))
                            }
                        }
                    }
                }
            }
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
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                            if (taggableV5) {
                                OutlinedIconButton(
                                    onClick = onOpenTagEditor,
                                    modifier = Modifier.size(44.dp),
                                    colors = IconButtonDefaults.outlinedIconButtonColors(
                                        containerColor = MaterialTheme.colorScheme.surfaceContainerHigh.copy(alpha = 0.72f),
                                        contentColor = MaterialTheme.colorScheme.onSurface,
                                    ),
                                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline),
                                ) {
                                    Icon(Icons.Outlined.Edit, contentDescription = "Edit tags")
                                }
                            }
                            OutlinedIconButton(
                                onClick = onOpenSettings,
                                modifier = Modifier.size(44.dp),
                                colors = IconButtonDefaults.outlinedIconButtonColors(
                                    containerColor = MaterialTheme.colorScheme.surfaceContainerHigh.copy(alpha = 0.72f),
                                    contentColor = MaterialTheme.colorScheme.onSurface,
                                ),
                                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline),
                            ) {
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
                        Crossfade(
                            targetState = foregroundArtState,
                            animationSpec = tween(durationMillis = 420, easing = FastOutSlowInEasing),
                            modifier = Modifier.fillMaxSize(),
                            label = "ForegroundArtworkDissolve",
                        ) { artState ->
                            val artBmp = artState.bitmap
                            if (artBmp == null) {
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
                                    bitmap = artBmp,
                                    contentDescription = "Album artwork",
                                    modifier = Modifier.fillMaxSize(),
                                    contentScale = ContentScale.Crop,
                                    filterQuality = FilterQuality.Medium,
                                )
                            }
                        }
                    }
                }
                Spacer(Modifier.height(if (compact) 6.dp else 12.dp))
                Text(
                    title.ifBlank { "No track selected" },
                    style = if (compact) MaterialTheme.typography.titleMedium else MaterialTheme.typography.titleLarge,
                    fontWeight = FontWeight.SemiBold,
                    textAlign = TextAlign.Center,
                    maxLines = if (fullScreen) 2 else if (compact) 1 else 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.fillMaxWidth(),
                )
                Spacer(Modifier.height(if (compact) 2.dp else 4.dp))
                Text(
                    metaSubtitle,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    textAlign = TextAlign.Center,
                    maxLines = if (compact) 1 else 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.fillMaxWidth(),
                )
                if (formatBadgeText != null) {
                    Spacer(Modifier.height(if (compact) 4.dp else 6.dp))
                    Surface(
                        shape = CircleShape,
                        color = MaterialTheme.colorScheme.surfaceContainerHigh.copy(alpha = 0.62f),
                        border = BorderStroke(
                            1.dp,
                            MaterialTheme.colorScheme.outlineVariant.copy(alpha = if (isDarkTheme) 0.45f else 0.72f),
                        ),
                    ) {
                        Text(
                            formatBadgeText,
                            modifier = Modifier.padding(horizontal = 10.dp, vertical = if (compact) 2.dp else 3.dp),
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
                if (spectrumEnabled && spectrumTap != null) {
                    SpectrumBars(
                        playing = playing,
                        sampleRate = sampleRate,
                        tap = spectrumTap,
                        dualHues = if (visualizerArtColors) artDualHues else null,
                        modifier = Modifier
                            .width(artworkSize)
                            .height(spectrumHeight)
                            .padding(top = if (compact) 6.dp else 10.dp),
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
                Spacer(Modifier.height(6.dp))
                Row(
                    Modifier.fillMaxWidth().padding(horizontal = 4.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                ) {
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
                Spacer(Modifier.height(if (compact) 4.dp else 8.dp))
                val loopActive = loopMode != LoopMode.OFF
                val loopBadge = when (loopMode) {
                    LoopMode.OFF -> null
                    LoopMode.ALL -> "ALL"
                    LoopMode.ONE -> "1"
                }
                val loopDesc = when (loopMode) {
                    LoopMode.OFF -> "Loop off"
                    LoopMode.ALL -> "Loop all"
                    LoopMode.ONE -> "Loop one"
                }
                val inactiveToggleBg = MaterialTheme.colorScheme.surfaceContainerHigh.copy(alpha = 0.72f)
                val inactiveToggleFg = MaterialTheme.colorScheme.onSurfaceVariant
                val inactiveToggleBorder = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.45f))
                val activeToggleBorder = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.65f))
                Row(
                    modifier = Modifier.fillMaxWidth().requiredHeightIn(min = 64.dp),
                    horizontalArrangement = Arrangement.spacedBy(if (compact) 8.dp else 12.dp, Alignment.CenterHorizontally),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Box(modifier = Modifier.requiredSize(44.dp), contentAlignment = Alignment.Center) {
                        Surface(
                            onClick = onCycleLoop,
                            shape = CircleShape,
                            color = if (loopActive) MaterialTheme.colorScheme.primaryContainer else inactiveToggleBg,
                            contentColor = if (loopActive) MaterialTheme.colorScheme.primary else inactiveToggleFg,
                            border = if (loopActive) activeToggleBorder else inactiveToggleBorder,
                            modifier = Modifier
                                .requiredSize(44.dp)
                                .semantics { contentDescription = loopDesc },
                        ) {
                            Box(contentAlignment = Alignment.Center) {
                                Icon(
                                    if (loopMode == LoopMode.ONE) Icons.Outlined.RepeatOne else Icons.Outlined.Repeat,
                                    contentDescription = null,
                                    modifier = Modifier.size(20.dp),
                                )
                            }
                        }
                        if (loopBadge != null) {
                            Surface(
                                shape = CircleShape,
                                color = MaterialTheme.colorScheme.primary,
                                contentColor = MaterialTheme.colorScheme.onPrimary,
                                modifier = Modifier.align(Alignment.BottomEnd),
                            ) {
                                Text(
                                    loopBadge,
                                    modifier = Modifier.padding(horizontal = 4.dp, vertical = 1.dp),
                                    fontSize = 7.sp,
                                    lineHeight = 8.sp,
                                    fontWeight = FontWeight.Bold,
                                    maxLines = 1,
                                )
                            }
                        }
                    }
                    FilledTonalIconButton(
                        onClick = onPrevious,
                        shape = CircleShape,
                        modifier = Modifier.requiredSize(52.dp),
                    ) {
                        Icon(
                            Icons.Outlined.SkipPrevious,
                            contentDescription = "Previous track",
                            modifier = Modifier.size(26.dp),
                        )
                    }
                    FilledIconButton(
                        onClick = onPlayPause,
                        shape = CircleShape,
                        colors = IconButtonDefaults.filledIconButtonColors(
                            containerColor = MaterialTheme.colorScheme.primary,
                            contentColor = MaterialTheme.colorScheme.onPrimary,
                        ),
                        modifier = Modifier.requiredSize(64.dp),
                    ) {
                        Icon(
                            if (playing) Icons.Outlined.Pause else Icons.Outlined.PlayArrow,
                            contentDescription = if (playing) "Pause" else "Play",
                            modifier = Modifier.size(32.dp),
                        )
                    }
                    FilledTonalIconButton(
                        onClick = onNext,
                        shape = CircleShape,
                        modifier = Modifier.requiredSize(52.dp),
                    ) {
                        Icon(
                            Icons.Outlined.SkipNext,
                            contentDescription = "Next track",
                            modifier = Modifier.size(26.dp),
                        )
                    }
                    Surface(
                        onClick = onToggleShuffle,
                        shape = CircleShape,
                        color = if (shuffle) MaterialTheme.colorScheme.primaryContainer else inactiveToggleBg,
                        contentColor = if (shuffle) MaterialTheme.colorScheme.primary else inactiveToggleFg,
                        border = if (shuffle) activeToggleBorder else inactiveToggleBorder,
                        modifier = Modifier
                            .requiredSize(44.dp)
                            .semantics { contentDescription = if (shuffle) "Shuffle on" else "Shuffle off" },
                    ) {
                        Box(contentAlignment = Alignment.Center) {
                            Icon(
                                Icons.Outlined.Shuffle,
                                contentDescription = null,
                                modifier = Modifier.size(20.dp),
                            )
                        }
                    }
                }
                Spacer(Modifier.height(if (compact) 2.dp else 4.dp))
                Row(
                    Modifier
                        .fillMaxWidth()
                        .requiredHeightIn(min = 44.dp)
                        .padding(horizontal = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    IconButton(onClick = onToggleMute, modifier = Modifier.requiredSize(40.dp)) {
                        Icon(
                            if (muted) Icons.AutoMirrored.Outlined.VolumeOff else Icons.AutoMirrored.Outlined.VolumeUp,
                            contentDescription = if (muted) "Unmute" else "Mute",
                        )
                    }
                    Spacer(Modifier.width(4.dp))
                    Slider(
                        value = if (dspBypass) 1f else volumeSlider,
                        enabled = !dspBypass,
                        onValueChange = {
                            volumeSlider = it
                            onVolumeChange(it)
                        },
                        modifier = Modifier.weight(1f),
                    )
                    if (dspBypass) {
                        Spacer(Modifier.width(8.dp))
                        Surface(
                            shape = CircleShape,
                            color = MaterialTheme.colorScheme.secondaryContainer,
                        ) {
                            Text(
                                "DSP bypass",
                                modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.onSecondaryContainer,
                                maxLines = 1,
                            )
                        }
                    } else {
                        Spacer(Modifier.width(4.dp))
                    }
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
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                if (taggableV5) {
                    OutlinedIconButton(
                        onClick = onOpenTagEditor,
                        modifier = Modifier.size(44.dp),
                        colors = IconButtonDefaults.outlinedIconButtonColors(
                            containerColor = MaterialTheme.colorScheme.surfaceContainerHigh.copy(alpha = 0.72f),
                            contentColor = MaterialTheme.colorScheme.onSurface,
                        ),
                        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline),
                    ) {
                        Icon(Icons.Outlined.Edit, contentDescription = "Edit tags")
                    }
                }
                OutlinedIconButton(
                    onClick = onOpenSettings,
                    modifier = Modifier.size(44.dp),
                    colors = IconButtonDefaults.outlinedIconButtonColors(
                        containerColor = MaterialTheme.colorScheme.surfaceContainerHigh.copy(alpha = 0.72f),
                        contentColor = MaterialTheme.colorScheme.onSurface,
                    ),
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline),
                ) {
                    Icon(Icons.Outlined.Settings, contentDescription = "Settings")
                }
            }
        }
    }
    }
}

/**
 * Decodes encoded image [bytes] into an [ImageBitmap], subsampling by powers of two so neither
 * decoded dimension exceeds roughly `2 * maxDimPx`.
 *
 * @param bytes Encoded image bytes (such as JPEG, PNG, or WebP).
 * @param maxDimPx Target maximum edge length in pixels used to compute `BitmapFactory.Options.inSampleSize`.
 * @return The decoded [ImageBitmap], or `null` if dimensions are invalid or decoding fails.
 */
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

/**
 * Frame-synchronized multi-band audio spectrum visualizer rendered on a Compose [Canvas].
 *
 * Polls [SpectrumAnalyzer] on every display frame while [playing] is `true`, and continues
 * decaying bars smoothly after pause until all bands settle to `<= 0.002f`, at which point the
 * frame loop terminates and only subtle baseline ticks remain.
 *
 * @param playing Whether playback is active; controls analyzer attack versus release decay.
 * @param sampleRate Active audio stream sample rate in Hz.
 * @param tap Shared PCM tap providing audio frames to [SpectrumAnalyzer].
 * @param dualHues Optional low-to-high frequency band gradient colors extracted from album artwork; falls back to theme `primary` when `null`.
 * @param modifier Layout modifier defining the visualizer canvas dimensions.
 */
@Composable
private fun SpectrumBars(
    playing: Boolean,
    sampleRate: Int,
    tap: SpectrumTap,
    dualHues: DualHuePair? = null,
    modifier: Modifier,
) {
    val analyzer = remember(tap) { SpectrumAnalyzer(tap) }
    val levels = remember { FloatArray(SpectrumAnalyzer.BANDS) }
    val frameTick = remember { mutableIntStateOf(0) }
    val color = MaterialTheme.colorScheme.primary
    val idleTickColor = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.16f)
    val targetLowColor = dualHues?.let { Color(it.lowArgb) } ?: color
    val targetHighColor = dualHues?.let { Color(it.highArgb) } ?: color
    val animLowColor by animateColorAsState(
        targetValue = targetLowColor,
        animationSpec = tween(durationMillis = 450, easing = FastOutSlowInEasing),
        label = "SpectrumLowHue",
    )
    val animHighColor by animateColorAsState(
        targetValue = targetHighColor,
        animationSpec = tween(durationMillis = 450, easing = FastOutSlowInEasing),
        label = "SpectrumHighHue",
    )
    LaunchedEffect(playing, sampleRate, analyzer) {
        var lastFrameNs = 0L
        while (true) {
            val frameNs = withFrameNanos { it }
            val dt = if (lastFrameNs == 0L) {
                1f / 60f
            } else {
                ((frameNs - lastFrameNs) / 1_000_000_000f).coerceIn(0.001f, 0.25f)
            }
            lastFrameNs = frameNs
            analyzer.update(sampleRate, dt, playing, levels)
            if (!playing && levels.all { it <= 0.002f }) {
                levels.fill(0f)
                frameTick.intValue++
                break
            }
            frameTick.intValue++
        }
    }
    Canvas(modifier) {
        @Suppress("UNUSED_EXPRESSION")
        frameTick.intValue
        val bands = SpectrumAnalyzer.BANDS
        val pitchDivisor = bands + (bands - 1) * 0.6f
        val barWidth = size.width / pitchDivisor
        val gap = barWidth * 0.6f
        val barCorner = CornerRadius(4f, 4f)
        val tickHeight = 2.dp.toPx().coerceAtMost(size.height)
        val tickCorner = CornerRadius(tickHeight * 0.5f, tickHeight * 0.5f)
        val denom = (bands - 1).coerceAtLeast(1).toFloat()
        var x = 0f
        for (i in levels.indices) {
            val h = size.height * levels[i].coerceIn(0f, 1f)
            if (h <= tickHeight) {
                // Subtle translucent baseline tick when idle/paused instead of opaque full-height slots.
                drawRoundRect(
                    color = idleTickColor,
                    topLeft = Offset(x, size.height - tickHeight),
                    size = Size(barWidth, tickHeight),
                    cornerRadius = tickCorner,
                )
            } else {
                val t = (i.toFloat() / denom).coerceIn(0f, 1f)
                val barColor = Color(
                    red = animLowColor.red + (animHighColor.red - animLowColor.red) * t,
                    green = animLowColor.green + (animHighColor.green - animLowColor.green) * t,
                    blue = animLowColor.blue + (animHighColor.blue - animLowColor.blue) * t,
                    alpha = 1f,
                )
                drawRoundRect(
                    color = barColor,
                    topLeft = Offset(x, size.height - h),
                    size = Size(barWidth, h),
                    cornerRadius = barCorner,
                )
            }
            x += barWidth + gap
        }
    }
}

/**
 * Formats PCM stream parameters into a concise badge string (e.g., `"44.1 kHz • 16-bit"` or
 * `"96 kHz • 24-bit"`).
 *
 * @param sampleRate Sample rate in Hz; must be positive.
 * @param bitDepth Bits per sample; must be positive.
 * @return Formatted audio info label, or `null` when [sampleRate] or [bitDepth] is non-positive.
 */
internal fun formatAudioInfo(sampleRate: Int, bitDepth: Int): String? {
    if (sampleRate <= 0 || bitDepth <= 0) return null
    val whole = sampleRate / 1000
    val remainder = sampleRate % 1000
    val rate = if (remainder == 0) "$whole" else "$whole.${remainder.toString().padStart(3, '0').trimEnd('0')}"
    return "$rate kHz • $bitDepth-bit"
}

/**
 * Formats a PCM frame offset or length at [sampleRate] Hz as `M:SS` or `H:MM:SS`.
 *
 * @param frames Non-negative frame count (negative values are clamped to `0`).
 * @param sampleRate Stream sample rate in Hz; non-positive values format as `"0:00"`.
 * @return Formatted timestamp string.
 */
private fun formatTimeLong(frames: Long, sampleRate: Int): String {
    val totalSeconds = if (sampleRate > 0) frames.coerceAtLeast(0L) / sampleRate.toLong() else 0L
    val hours = totalSeconds / 3600L
    val minutes = (totalSeconds % 3600L) / 60L
    val seconds = totalSeconds % 60L
    return if (hours > 0L) "%d:%02d:%02d".format(hours, minutes, seconds)
    else "%d:%02d".format(minutes, seconds)
}

/** Lowercase audio file extensions stripped from display titles and recognized as fallback format labels. */
private val KNOWN_AUDIO_EXTENSIONS = setOf(
    "7zlaf", "flac", "wav", "mp3", "ogg", "opus", "m4a", "aac",
)

/** Matches leading track-number prefixes (e.g., `"01 - "`, `"2. "`, `"03_"`) in album track names. */
private val ALBUM_TRACK_PREFIX_REGEX = Regex("^0*(\\d+)(?:\\s*[-–—.]\\s*|_+)([^\\s].*)$")

/**
 * Sanitizes a raw track or file name for queue display by stripping known audio extensions and,
 * when [albumTrackNumber] matches a leading numeric prefix, removing the redundant number.
 *
 * @param rawName Raw track title or filename.
 * @param albumTrackNumber Optional 1-based album track number; if positive and matched at the start of [rawName], the prefix is removed.
 * @return Cleaned display title, or `"Untitled track"` if the result is blank.
 */
internal fun cleanQueueTrackTitle(rawName: String, albumTrackNumber: Int? = null): String {
    var s = rawName.trim()
    if (s.isEmpty()) return "Untitled track"
    val lastDot = s.lastIndexOf('.')
    if (lastDot > 0) {
        val ext = s.substring(lastDot + 1).lowercase()
        if (ext in KNOWN_AUDIO_EXTENSIONS) {
            s = s.substring(0, lastDot).trim()
        }
    }
    if (albumTrackNumber != null && albumTrackNumber > 0) {
        val m = ALBUM_TRACK_PREFIX_REGEX.matchEntire(s)
        if (m != null && m.groupValues[1].toIntOrNull() == albumTrackNumber) {
            val rest = m.groupValues[2].trim()
            if (rest.isNotEmpty()) s = rest
        }
    }
    return s.ifBlank { "Untitled track" }
}

/**
 * Formats a concise secondary subtitle for a queue row.
 *
 * Resolution order: non-blank [artist], non-blank [album], `"Gapless album track"` when
 * [isVirtualAlbumTrack] is `true`, uppercase known audio extension parsed from [rawName],
 * or `"Audio"`.
 *
 * @param isVirtualAlbumTrack Whether the item represents a track inside a multi-track `.7zlaf` album container.
 * @param rawName Raw filename used for extension fallback.
 * @param artist Track artist metadata.
 * @param album Track album metadata.
 * @return Non-blank subtitle string for display.
 */
internal fun formatQueueTrackSubtitle(
    isVirtualAlbumTrack: Boolean,
    rawName: String,
    artist: String,
    album: String,
): String = when {
    artist.isNotBlank() -> artist
    album.isNotBlank() -> album
    isVirtualAlbumTrack -> "Gapless album track"
    else -> {
        val ext = rawName.trim().substringAfterLast('.', "").uppercase()
        if (ext.isNotBlank() && ext.length <= 6 && ext.lowercase() in KNOWN_AUDIO_EXTENSIONS) ext else "Audio"
    }
}

/**
 * Sectioned partition of queue indices produced by [partitionQueueSections] for rendering in [QueuePanel].
 *
 * @property showNowPlayingCard Whether to render [NowPlayingQueueCard] above the list for the active track.
 * @property primaryHeader Heading label for [primaryIndices] (`"UP NEXT"`, `"EARLIER"`, or `"IN QUEUE"`).
 * @property primaryIndices Zero-based queue indices shown in the primary section.
 * @property secondaryHeader Optional heading label for [secondaryIndices] (typically `"EARLIER"`), or `null` when omitted.
 * @property secondaryIndices Zero-based queue indices shown in the secondary section.
 */
internal data class QueueSectionPartition(
    val showNowPlayingCard: Boolean,
    val primaryHeader: String,
    val primaryIndices: List<Int>,
    val secondaryHeader: String?,
    val secondaryIndices: List<Int>,
)

/**
 * Partitions queue indices `0 until queueSize` into `"UP NEXT"`, `"EARLIER"`, or `"IN QUEUE"`
 * sections relative to [currentIndex].
 *
 * When [showHeroNowPlaying] is `true` (expanded sheet or two-pane mode), the active track is
 * displayed in [NowPlayingQueueCard] and omitted from the section lists. In split mode without
 * upcoming tracks, all indices are shown together under `"IN QUEUE"`.
 *
 * @param queueSize Total number of tracks in the queue.
 * @param currentIndex Zero-based index of the active track, or out of range when nothing is active.
 * @param showHeroNowPlaying Whether the active layout displays a dedicated hero now-playing card.
 * @return A [QueueSectionPartition] describing section visibility, headers, and index lists.
 */
internal fun partitionQueueSections(
    queueSize: Int,
    currentIndex: Int,
    showHeroNowPlaying: Boolean,
): QueueSectionPartition {
    if (queueSize <= 0) {
        return QueueSectionPartition(false, "UP NEXT", emptyList(), null, emptyList())
    }
    if (currentIndex !in 0 until queueSize) {
        return QueueSectionPartition(false, "IN QUEUE", (0 until queueSize).toList(), null, emptyList())
    }
    val upNext = (currentIndex + 1 until queueSize).toList()
    val earlier = (0 until currentIndex).toList()
    return if (showHeroNowPlaying) {
        when {
            upNext.isNotEmpty() -> QueueSectionPartition(
                showNowPlayingCard = true,
                primaryHeader = "UP NEXT",
                primaryIndices = upNext,
                secondaryHeader = if (earlier.isNotEmpty()) "EARLIER" else null,
                secondaryIndices = earlier,
            )
            earlier.isNotEmpty() -> QueueSectionPartition(
                showNowPlayingCard = true,
                primaryHeader = "EARLIER",
                primaryIndices = earlier,
                secondaryHeader = null,
                secondaryIndices = emptyList(),
            )
            else -> QueueSectionPartition(
                showNowPlayingCard = true,
                primaryHeader = "UP NEXT",
                primaryIndices = emptyList(),
                secondaryHeader = null,
                secondaryIndices = emptyList(),
            )
        }
    } else {
        when {
            upNext.isNotEmpty() -> QueueSectionPartition(
                showNowPlayingCard = false,
                primaryHeader = "UP NEXT",
                primaryIndices = upNext,
                secondaryHeader = if (earlier.isNotEmpty()) "EARLIER" else null,
                secondaryIndices = earlier,
            )
            queueSize == 1 -> QueueSectionPartition(
                showNowPlayingCard = false,
                primaryHeader = "IN QUEUE",
                primaryIndices = listOf(0),
                secondaryHeader = null,
                secondaryIndices = emptyList(),
            )
            else -> QueueSectionPartition(
                showNowPlayingCard = false,
                primaryHeader = "IN QUEUE",
                primaryIndices = (0 until queueSize).toList(),
                secondaryHeader = null,
                secondaryIndices = emptyList(),
            )
        }
    }
}

/** In-memory LRU cache holding up to 48 decoded queue row thumbnail bitmaps keyed by [queueThumbKey]. */
private val queueThumbCache = LruCache<String, ImageBitmap>(48)

/** Caps concurrent background queue thumbnail extraction and decoding jobs at 2 to avoid I/O spikes while scrolling. */
private val queueThumbSemaphore = Semaphore(2)

/**
 * Builds a unique cache key for [item]'s thumbnail, distinguishing v6 virtual album tracks
 * (container URI + art ID), explicit external artwork URIs, and standalone track URIs.
 */
private fun queueThumbKey(item: QueueItem): String = when {
    item.isVirtualAlbumTrack -> "v6\u0000${item.effectiveContainerUriString()}\u0000${item.artId.orEmpty()}"
    item.artworkUri != null -> "art\u0000${item.artworkUri}"
    else -> "trk\u0000${item.uri}"
}

/**
 * Returns `true` when [data] starts with the 5-byte ASCII `"7ZART"` magic header
 * (`0x37 0x5A 0x41 0x52 0x54`) indicating compressed 7ZLAF artwork.
 */
private fun is7zartBytes(data: ByteArray): Boolean =
    data.size >= 5 &&
        data[0] == 0x37.toByte() &&
        data[1] == 0x5A.toByte() &&
        data[2] == 0x41.toByte() &&
        data[3] == 0x52.toByte() &&
        data[4] == 0x54.toByte()

/**
 * Resolves raw encoded image bytes for a queue row thumbnail.
 *
 * Attempts three sources in order:
 * 1. Explicit [QueueItem.artworkUri] (bounded to 16 MiB and decompressed via [ArtworkDecoder] if `7ZART`-wrapped).
 * 2. Embedded `.7zlaf` container artwork via [SevenZlafDecoder] (supporting `file://` and `content://` URIs).
 * 3. `MediaMetadataRetriever.embeddedPicture` for non-`.7zlaf` audio files.
 *
 * @param context Android context used to open `content://` streams and configure [MediaMetadataRetriever].
 * @param item Queue entry whose artwork should be fetched.
 * @return Encoded image bytes suitable for [decodeDownsampledArtwork], or `null` if unavailable.
 */
private fun loadQueueThumbBytes(context: android.content.Context, item: QueueItem): ByteArray? {
    val artUri = item.artworkUri
    if (artUri != null) {
        val raw = runCatching {
            context.contentResolver.openInputStream(artUri)?.use { stream ->
                val out = ByteArrayOutputStream()
                val buf = ByteArray(16384)
                var total = 0
                val maxBytes = 16 * 1024 * 1024
                while (true) {
                    val n = stream.read(buf)
                    if (n < 0) break
                    total += n
                    if (total > maxBytes) return@use null
                    out.write(buf, 0, n)
                }
                out.toByteArray()
            }
        }.getOrNull()
        if (raw != null && raw.isNotEmpty()) {
            return if (is7zartBytes(raw)) {
                runCatching { ArtworkDecoder.decompressArtwork(raw) }.getOrNull()
            } else {
                raw
            }
        }
    }

    val targetUri = if (item.isVirtualAlbumTrack) {
        android.net.Uri.parse(item.effectiveContainerUriString())
    } else {
        item.uri
    }
    val trackIdx = item.trackIndex ?: -1
    val looksZlaf = item.isVirtualAlbumTrack ||
        item.name.endsWith(".7zlaf", ignoreCase = true) ||
        targetUri.scheme == "android.resource"

    if (looksZlaf || targetUri.scheme == "content" || targetUri.scheme == "file") {
        val extracted = when (targetUri.scheme) {
            "file" -> runCatching {
                targetUri.path?.let(::File)?.takeIf { it.isFile && it.canRead() }?.let { f ->
                    SevenZlafDecoder.extractEmbeddedArtworkFile(f, trackIdx, targetUri.toString())
                }
            }.getOrNull()
            "content" -> runCatching {
                context.contentResolver.openFileDescriptor(targetUri, "r")?.let { pfd ->
                    val len = pfd.statSize
                    if (len >= 40L) {
                        ParcelFileDescriptor.AutoCloseInputStream(pfd).use { s ->
                            SevenZlafDecoder.extractEmbeddedArtworkChannel(s.channel, len, trackIdx, targetUri.toString())
                        }
                    } else {
                        runCatching { pfd.close() }
                        null
                    }
                }
            }.getOrNull()
            else -> null
        }
        if (extracted != null && extracted.isNotEmpty()) return extracted
    }

    if (!looksZlaf) {
        val mmr = MediaMetadataRetriever()
        return try {
            mmr.setDataSource(context, targetUri)
            mmr.embeddedPicture?.takeIf { it.isNotEmpty() }
        } catch (_: Throwable) {
            null
        } finally {
            runCatching { mmr.release() }
        }
    }
    return null
}

/**
 * Asynchronously loads, downsamples (max 96 px), caches in [queueThumbCache], and renders a
 * clipped artwork thumbnail for [item], falling back to the 7ZLAF logo when no artwork exists.
 *
 * @param item Queue entry whose cover art should be displayed.
 * @param fallbackLogoTint Reserved tint color parameter for fallback branding.
 * @param modifier Layout modifier specifying thumbnail bounds.
 * @param shape Clip shape applied to the thumbnail box.
 */
@Composable
private fun QueueArtworkThumb(
    item: QueueItem,
    fallbackLogoTint: Color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier: Modifier,
    shape: RoundedCornerShape = RoundedCornerShape(10.dp),
) {
    val context = LocalContext.current
    val key = queueThumbKey(item)
    val thumb by produceState<ImageBitmap?>(initialValue = queueThumbCache.get(key), key1 = key) {
        val cached = queueThumbCache.get(key)
        if (cached != null) {
            value = cached
            return@produceState
        }
        val decoded = withContext(Dispatchers.IO) {
            queueThumbSemaphore.withPermit {
                queueThumbCache.get(key)?.let { return@withPermit it }
                val bytes = loadQueueThumbBytes(context, item) ?: return@withPermit null
                decodeDownsampledArtwork(bytes, maxDimPx = 96)?.also { bmp ->
                    queueThumbCache.put(key, bmp)
                }
            }
        }
        value = decoded
    }
    Box(
        modifier = modifier
            .clip(shape)
            .background(MaterialTheme.colorScheme.surfaceVariant),
        contentAlignment = Alignment.Center,
    ) {
        if (thumb != null) {
            Image(
                bitmap = thumb!!,
                contentDescription = null,
                modifier = Modifier.fillMaxSize(),
                contentScale = ContentScale.Crop,
            )
        } else {
            Image(
                painter = painterResource(R.drawable.player_logo),
                contentDescription = null,
                modifier = Modifier.fillMaxSize().padding(4.dp),
                contentScale = ContentScale.Fit,
            )
        }
    }
}

/**
 * Binds a [QueueItem] to its current [queueIndex] and occurrence-disambiguated [stableKey] so
 * duplicate URIs in the queue maintain distinct `LazyColumn` item identities.
 *
 * @property stableKey Unique key formatted as `"occ:<count>:<uri>"`.
 * @property queueIndex Current zero-based position of [item] in the queue.
 * @property item Underlying queue item metadata.
 */
private data class QueueCardEntry(
    val stableKey: String,
    val queueIndex: Int,
    val item: QueueItem,
)

/**
 * Section divider row displaying an uppercase section [label], a horizontal rule, and a count pill.
 *
 * @param label Section heading text (e.g., `"UP NEXT"` or `"EARLIER"`).
 * @param count Number of tracks in the section.
 * @param modifier Optional modifier applied to the divider row.
 */
@Composable
private fun QueueSectionDivider(
    label: String,
    count: Int,
    modifier: Modifier = Modifier,
) {
    Row(
        modifier = modifier.fillMaxWidth().padding(horizontal = 2.dp, vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            label,
            style = MaterialTheme.typography.labelSmall,
            fontWeight = FontWeight.Bold,
            letterSpacing = 1.sp,
            color = MaterialTheme.colorScheme.primary,
            maxLines = 1,
        )
        HorizontalDivider(
            modifier = Modifier.weight(1f).padding(horizontal = 12.dp),
            thickness = 1.dp,
            color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f),
        )
        Surface(
            shape = CircleShape,
            color = MaterialTheme.colorScheme.surfaceContainerHigh,
        ) {
            Text(
                count.toString(),
                modifier = Modifier.padding(horizontal = 9.dp, vertical = 2.dp),
                style = MaterialTheme.typography.labelSmall,
                fontWeight = FontWeight.Medium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
            )
        }
    }
}

/**
 * Accent-colored hero card pinned above the queue list in expanded and two-pane layouts to
 * highlight the currently active track.
 *
 * Displays a 52 dp artwork thumbnail (or logo fallback), `NOW PLAYING`/`PAUSED` eyebrow label,
 * track title and artist/album subtitle, a quick play/pause button, and an indeterminate progress
 * bar while [decoding] is `true`.
 *
 * @param title Cleaned display title of the active track.
 * @param artist Active track artist metadata.
 * @param album Active track album metadata.
 * @param artwork Raw cover artwork bytes for the active track, or `null` if none.
 * @param playing Whether playback is currently active.
 * @param decoding Whether the active track is currently decoding.
 * @param isDarkTheme Whether the dark theme is active; adjusts container/content color contrast.
 * @param onCardClick Invoked when the card surface is tapped.
 * @param onPlayPause Invoked when the trailing play/pause icon button is tapped.
 * @param modifier Optional modifier applied to the card surface.
 */
@Composable
private fun NowPlayingQueueCard(
    title: String,
    artist: String,
    album: String,
    artwork: ByteArray?,
    playing: Boolean,
    decoding: Boolean,
    isDarkTheme: Boolean,
    onCardClick: () -> Unit,
    onPlayPause: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val cardBg = if (isDarkTheme) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.primary
    val cardFg = if (isDarkTheme) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onPrimary
    val thumb by produceState<ImageBitmap?>(initialValue = null, key1 = artwork) {
        value = if (artwork == null || artwork.isEmpty()) {
            null
        } else {
            withContext(Dispatchers.Default) {
                decodeDownsampledArtwork(artwork, maxDimPx = 128)
            }
        }
    }
    val subLine = listOf(artist, album).filter(String::isNotBlank).joinToString(" • ")
        .ifBlank { "7ZLAF Player" }

    Surface(
        onClick = onCardClick,
        modifier = modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = cardBg,
    ) {
        Column(Modifier.fillMaxWidth()) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 14.dp, vertical = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Box(
                    modifier = Modifier
                        .size(52.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(cardFg.copy(alpha = 0.14f)),
                    contentAlignment = Alignment.Center,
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
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(1.dp)) {
                    Text(
                        if (playing) "NOW PLAYING" else "PAUSED",
                        style = MaterialTheme.typography.labelSmall,
                        fontWeight = FontWeight.Bold,
                        letterSpacing = 0.8.sp,
                        color = cardFg.copy(alpha = 0.82f),
                        maxLines = 1,
                    )
                    Text(
                        title.ifBlank { "No track selected" },
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        color = cardFg,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        subLine,
                        style = MaterialTheme.typography.bodySmall,
                        color = cardFg.copy(alpha = 0.82f),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                IconButton(
                    onClick = onPlayPause,
                    modifier = Modifier.size(38.dp),
                ) {
                    Icon(
                        if (playing) Icons.Outlined.MusicNote else Icons.Outlined.PlayArrow,
                        contentDescription = if (playing) "Pause" else "Play",
                        tint = cardFg,
                        modifier = Modifier.size(22.dp),
                    )
                }
            }
            if (decoding) LinearProgressIndicator(Modifier.fillMaxWidth())
        }
    }
}

/**
 * Interactive queue sheet and tablet side-pane displaying queue controls, track summary,
 * optional [NowPlayingQueueCard], empty state, and sectioned reorderable [QueueTrackRow] items.
 *
 * Seeds [queueThumbCache] with the active track's decoded artwork so the currently playing row
 * never flickers, computes aggregate known duration across all items, and disambiguates duplicate
 * URIs with per-occurrence keys.
 *
 * @param queue Snapshot list of items currently in the playback queue.
 * @param currentIndex Zero-based index of the active track, or out of bounds when idle.
 * @param activeTitle Active track display title (overrides [QueueItem.name] when non-blank).
 * @param activeArtist Active track artist metadata.
 * @param activeAlbum Active track album metadata.
 * @param activeArtwork Active track raw artwork bytes used for the hero card and thumbnail cache seeding.
 * @param activePlaying Whether the active track is currently playing.
 * @param activeDecoding Whether the active track is currently decoding.
 * @param activeDurationFrames Active track duration in PCM frames; supplements item metadata in total queue duration.
 * @param activeSampleRate Active track sample rate in Hz; paired with [activeDurationFrames].
 * @param isDarkTheme Whether the dark color scheme is active.
 * @param twoPane When `true`, renders as a left side-pane with a trailing divider instead of a bottom sheet.
 * @param expanded When `true`, fills the viewport with full header styling and the hero now-playing card.
 * @param onPlayPause Invoked to toggle playback from [NowPlayingQueueCard].
 * @param onToggleExpand Optional callback toggling between split and expanded sheet states (`null` in two-pane mode).
 * @param onCollapseQueue Optional callback collapsing the queue panel completely.
 * @param onSelect Invoked with the zero-based queue index when a track row is tapped.
 * @param onOpenFiles Invoked when the user chooses "Add files".
 * @param onOpenFolder Invoked when the user chooses "Add folder".
 * @param onClearQueue Invoked when the clear-queue action is tapped.
 * @param onRemoveItem Invoked with the zero-based queue index when a row's remove button is tapped.
 * @param onMoveItem Invoked with `(fromIndex, toIndex)` when a row is reordered via drag or accessibility actions.
 * @param modifier Layout modifier applied to the outer container.
 */
@Composable
private fun QueuePanel(
    queue: List<QueueItem>,
    currentIndex: Int,
    activeTitle: String,
    activeArtist: String,
    activeAlbum: String,
    activeArtwork: ByteArray?,
    activePlaying: Boolean,
    activeDecoding: Boolean,
    activeDurationFrames: Int,
    activeSampleRate: Int,
    isDarkTheme: Boolean,
    twoPane: Boolean,
    expanded: Boolean,
    onPlayPause: () -> Unit,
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
    var addMenuExpanded by remember { mutableStateOf(false) }

    // Seed the thumbnail cache with the already-decoded active artwork so its row never flashes.
    LaunchedEffect(activeArtwork, currentIndex, queue.getOrNull(currentIndex)) {
        val currentItem = queue.getOrNull(currentIndex)
        if (currentItem != null && activeArtwork != null && activeArtwork.isNotEmpty()) {
            val key = queueThumbKey(currentItem)
            if (queueThumbCache.get(key) == null) {
                withContext(Dispatchers.Default) {
                    decodeDownsampledArtwork(activeArtwork, maxDimPx = 96)?.let { bmp ->
                        queueThumbCache.put(key, bmp)
                    }
                }
            }
        }
    }

    val stableKeys = remember(queue) {
        val seen = HashMap<String, Int>()
        queue.map { item ->
            val raw = item.uri.toString()
            val occ = seen.getOrDefault(raw, 0)
            seen[raw] = occ + 1
            "occ:$occ:$raw"
        }
    }

    val partition = remember(queue.size, currentIndex, expanded, twoPane) {
        partitionQueueSections(
            queueSize = queue.size,
            currentIndex = currentIndex,
            showHeroNowPlaying = expanded || twoPane,
        )
    }

    val totalSummary = remember(queue, currentIndex, activeDurationFrames, activeSampleRate) {
        val countLabel = if (queue.size == 1) "1 song" else "${queue.size} songs"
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
        if (anyKnownDuration && totalMs >= 1_000L) {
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
        RoundedCornerShape(topStart = 28.dp, topEnd = 28.dp)
    } else {
        RoundedCornerShape(0.dp)
    }
    val panelColor = if (expanded && !twoPane) {
        MaterialTheme.colorScheme.background
    } else {
        MaterialTheme.colorScheme.surfaceContainerLow
    }
    val addBtnBg = if (isDarkTheme) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.primary
    val addBtnFg = if (isDarkTheme) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onPrimary
    val clearBtnBg = if (isDarkTheme) Color(0xFF7F1D1D) else Color(0xFFFEE2E2)
    val clearBtnFg = if (isDarkTheme) Color(0xFFFECACA) else Color(0xFFB91C1C)
    val actionSize = if (expanded || twoPane) 42.dp else 36.dp
    val actionIconSize = if (expanded || twoPane) 20.dp else 18.dp
    val currentItem = queue.getOrNull(currentIndex)
    val density = LocalDensity.current
    val rowStepPx = with(density) { 74.dp.toPx() }

    val panelContent: @Composable () -> Unit = {
        Surface(
            modifier = Modifier.fillMaxSize(),
            shape = panelShape,
            color = panelColor,
            border = if (!twoPane && !expanded) {
                BorderStroke(
                    if (isDarkTheme) 1.dp else 0.5.dp,
                    MaterialTheme.colorScheme.outlineVariant.copy(alpha = if (isDarkTheme) 0.36f else 0.45f),
                )
            } else {
                null
            },
        ) {
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .then(if (expanded || twoPane) Modifier.statusBarsPadding() else Modifier)
                    .navigationBarsPadding()
                    .padding(horizontal = 16.dp),
            ) {
                // Top centered grab handle (accent-tinted pill, toggles SPLIT <-> EXPANDED).
                if (!twoPane) {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clickable(enabled = onToggleExpand != null) { onToggleExpand?.invoke() }
                            .padding(top = 10.dp, bottom = if (expanded) 8.dp else 6.dp),
                        contentAlignment = Alignment.Center,
                    ) {
                        Box(
                            modifier = Modifier
                                .width(36.dp)
                                .height(4.dp)
                                .clip(RoundedCornerShape(2.dp))
                                .background(MaterialTheme.colorScheme.primary.copy(alpha = 0.72f)),
                        )
                    }
                } else {
                    Spacer(Modifier.height(10.dp))
                }

                // Hero Queue Header Row
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    if (expanded || twoPane) {
                        Column(
                            modifier = Modifier.weight(1f),
                            verticalArrangement = Arrangement.spacedBy(4.dp),
                        ) {
                            Text(
                                "Queue",
                                style = MaterialTheme.typography.headlineMedium,
                                fontWeight = FontWeight.SemiBold,
                                color = MaterialTheme.colorScheme.onSurface,
                                maxLines = 1,
                            )
                            Surface(
                                shape = CircleShape,
                                color = MaterialTheme.colorScheme.surfaceContainerHigh,
                                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.35f)),
                            ) {
                                Text(
                                    totalSummary,
                                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 3.dp),
                                    style = MaterialTheme.typography.labelSmall,
                                    fontWeight = FontWeight.Medium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 1,
                                )
                            }
                        }
                    } else {
                        Row(
                            modifier = Modifier.weight(1f),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            Text(
                                "Queue",
                                style = MaterialTheme.typography.titleLarge,
                                fontWeight = FontWeight.SemiBold,
                                color = MaterialTheme.colorScheme.onSurface,
                                maxLines = 1,
                            )
                            Surface(
                                shape = CircleShape,
                                color = MaterialTheme.colorScheme.surfaceContainerHigh,
                            ) {
                                Text(
                                    totalSummary,
                                    modifier = Modifier.padding(horizontal = 9.dp, vertical = 2.dp),
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 1,
                                )
                            }
                        }
                    }

                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        // Circular Accent Add button + dropdown (Add files / Add folder)
                        Box {
                            Surface(
                                onClick = { addMenuExpanded = true },
                                modifier = Modifier
                                    .size(actionSize)
                                    .semantics { contentDescription = "Add to queue" },
                                shape = CircleShape,
                                color = addBtnBg,
                            ) {
                                Box(contentAlignment = Alignment.Center) {
                                    Icon(
                                        Icons.AutoMirrored.Outlined.PlaylistAdd,
                                        contentDescription = "Add to queue",
                                        tint = addBtnFg,
                                        modifier = Modifier.size(actionIconSize),
                                    )
                                }
                            }
                            DropdownMenu(
                                expanded = addMenuExpanded,
                                onDismissRequest = { addMenuExpanded = false },
                            ) {
                                DropdownMenuItem(
                                    text = { Text("Add files") },
                                    leadingIcon = {
                                        Icon(Icons.AutoMirrored.Outlined.NoteAdd, contentDescription = null)
                                    },
                                    onClick = {
                                        addMenuExpanded = false
                                        onOpenFiles()
                                    },
                                )
                                DropdownMenuItem(
                                    text = { Text("Add folder") },
                                    leadingIcon = {
                                        Icon(Icons.Outlined.CreateNewFolder, contentDescription = null)
                                    },
                                    onClick = {
                                        addMenuExpanded = false
                                        onOpenFolder()
                                    },
                                )
                            }
                        }

                        // Circular Crimson Clear button
                        Surface(
                            onClick = onClearQueue,
                            enabled = queue.isNotEmpty(),
                            modifier = Modifier
                                .size(actionSize)
                                .graphicsLayer { alpha = if (queue.isNotEmpty()) 1f else 0.38f }
                                .semantics { contentDescription = "Clear queue" },
                            shape = CircleShape,
                            color = clearBtnBg,
                        ) {
                            Box(contentAlignment = Alignment.Center) {
                                Icon(
                                    Icons.Outlined.DeleteOutline,
                                    contentDescription = "Clear queue",
                                    tint = clearBtnFg,
                                    modifier = Modifier.size(actionIconSize),
                                )
                            }
                        }

                        // View-state circle(s) preserving 1-tap full collapse / expand.
                        if (twoPane) {
                            if (onCollapseQueue != null) {
                                Surface(
                                    onClick = onCollapseQueue,
                                    modifier = Modifier.size(actionSize),
                                    shape = CircleShape,
                                    color = MaterialTheme.colorScheme.surfaceContainerHigh,
                                ) {
                                    Box(contentAlignment = Alignment.Center) {
                                        Icon(
                                            Icons.Outlined.ChevronLeft,
                                            contentDescription = "Hide queue",
                                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                            modifier = Modifier.size(actionIconSize),
                                        )
                                    }
                                }
                            }
                        } else if (!expanded) {
                            if (onToggleExpand != null) {
                                Surface(
                                    onClick = onToggleExpand,
                                    modifier = Modifier.size(actionSize),
                                    shape = CircleShape,
                                    color = MaterialTheme.colorScheme.surfaceContainerHigh,
                                ) {
                                    Box(contentAlignment = Alignment.Center) {
                                        Icon(
                                            Icons.Outlined.KeyboardArrowUp,
                                            contentDescription = "Expand queue",
                                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                            modifier = Modifier.size(actionIconSize),
                                        )
                                    }
                                }
                            }
                            if (onCollapseQueue != null) {
                                Surface(
                                    onClick = onCollapseQueue,
                                    modifier = Modifier.size(actionSize),
                                    shape = CircleShape,
                                    color = MaterialTheme.colorScheme.surfaceContainerHigh,
                                ) {
                                    Box(contentAlignment = Alignment.Center) {
                                        Icon(
                                            Icons.Outlined.KeyboardArrowDown,
                                            contentDescription = "Hide queue",
                                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                            modifier = Modifier.size(actionIconSize),
                                        )
                                    }
                                }
                            }
                        } else if (onToggleExpand != null) {
                            Surface(
                                onClick = onToggleExpand,
                                modifier = Modifier.size(actionSize),
                                shape = CircleShape,
                                color = MaterialTheme.colorScheme.surfaceContainerHigh,
                            ) {
                                Box(contentAlignment = Alignment.Center) {
                                    Icon(
                                        Icons.Outlined.KeyboardArrowDown,
                                        contentDescription = "Return to player",
                                        tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                        modifier = Modifier.size(actionIconSize),
                                    )
                                }
                            }
                        }
                    }
                }

                Spacer(Modifier.height(if (expanded || twoPane) 14.dp else 8.dp))

                // Prominent NOW PLAYING Hero Card (EXPANDED & twoPane)
                if (partition.showNowPlayingCard && currentItem != null) {
                    val heroTitle = cleanQueueTrackTitle(
                        activeTitle.ifBlank { currentItem.name },
                        if (currentItem.isVirtualAlbumTrack) currentItem.trackIndex else null,
                    )
                    val heroArtist = activeArtist.ifBlank { currentItem.trackArtist.orEmpty() }
                    val heroAlbum = activeAlbum.ifBlank { currentItem.albumTitle.orEmpty() }
                    NowPlayingQueueCard(
                        title = heroTitle,
                        artist = heroArtist,
                        album = heroAlbum,
                        artwork = activeArtwork,
                        playing = activePlaying,
                        decoding = activeDecoding,
                        isDarkTheme = isDarkTheme,
                        onCardClick = {
                            if (twoPane) onPlayPause() else onToggleExpand?.invoke()
                        },
                        onPlayPause = onPlayPause,
                    )
                    Spacer(Modifier.height(14.dp))
                }

                if (queue.isEmpty()) {
                    Column(
                        modifier = Modifier.fillMaxWidth().weight(1f).padding(horizontal = 24.dp),
                        verticalArrangement = Arrangement.Center,
                        horizontalAlignment = Alignment.CenterHorizontally,
                    ) {
                        Icon(
                            Icons.AutoMirrored.Outlined.QueueMusic,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.6f),
                            modifier = Modifier.size(36.dp),
                        )
                        Spacer(Modifier.height(10.dp))
                        Text(
                            "Your queue is empty",
                            style = MaterialTheme.typography.titleMedium,
                            fontWeight = FontWeight.SemiBold,
                        )
                        Spacer(Modifier.height(4.dp))
                        Text(
                            "Add .7ZLAF albums, tracks, FLAC, or WAV files to start listening.",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            textAlign = TextAlign.Center,
                        )
                        Spacer(Modifier.height(14.dp))
                        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                            FilledTonalButton(onClick = onOpenFiles) {
                                Icon(Icons.AutoMirrored.Outlined.NoteAdd, contentDescription = null, modifier = Modifier.size(18.dp))
                                Spacer(Modifier.width(6.dp))
                                Text("Add files", maxLines = 1)
                            }
                            OutlinedButton(onClick = onOpenFolder) {
                                Icon(Icons.Outlined.CreateNewFolder, contentDescription = null, modifier = Modifier.size(18.dp))
                                Spacer(Modifier.width(6.dp))
                                Text("Add folder", maxLines = 1)
                            }
                        }
                    }
                } else {
                    val primaryEntries = partition.primaryIndices.map { idx ->
                        QueueCardEntry(stableKeys[idx], idx, queue[idx])
                    }
                    val secondaryEntries = partition.secondaryIndices.map { idx ->
                        QueueCardEntry(stableKeys[idx], idx, queue[idx])
                    }

                    LazyColumn(
                        state = listState,
                        modifier = Modifier.weight(1f).fillMaxWidth(),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                        contentPadding = PaddingValues(bottom = 16.dp),
                    ) {
                        if (primaryEntries.isNotEmpty() || partition.secondaryHeader == null) {
                            item(key = "hdr:primary") {
                                QueueSectionDivider(partition.primaryHeader, primaryEntries.size)
                            }
                        }
                        if (primaryEntries.isEmpty() && partition.showNowPlayingCard) {
                            item(key = "empty:upnext") {
                                Text(
                                    "End of queue. Tap + above to add more songs.",
                                    modifier = Modifier.fillMaxWidth().padding(vertical = 12.dp, horizontal = 4.dp),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    textAlign = TextAlign.Center,
                                )
                            }
                        } else {
                            items(primaryEntries, key = { it.stableKey }) { entry ->
                                val idx = entry.queueIndex
                                val item = entry.item
                                val isCurrent = idx == currentIndex
                                val effArtist = if (isCurrent && activeArtist.isNotBlank()) activeArtist else item.trackArtist.orEmpty()
                                val effAlbum = if (isCurrent && activeAlbum.isNotBlank()) activeAlbum else item.albumTitle.orEmpty()
                                QueueTrackRow(
                                    stableKey = entry.stableKey,
                                    index = idx,
                                    queueSize = queue.size,
                                    item = item,
                                    displayTitle = cleanQueueTrackTitle(
                                        item.name,
                                        if (item.isVirtualAlbumTrack) item.trackIndex else null,
                                    ),
                                    subtitle = formatQueueTrackSubtitle(item.isVirtualAlbumTrack, item.name, effArtist, effAlbum),
                                    isCurrent = isCurrent,
                                    isDarkTheme = isDarkTheme,
                                    rowStepPx = rowStepPx,
                                    onSelect = { onSelect(idx) },
                                    onMoveItem = onMoveItem,
                                    onRemove = { onRemoveItem(idx) },
                                )
                            }
                        }

                        if (partition.secondaryHeader != null && secondaryEntries.isNotEmpty()) {
                            item(key = "hdr:secondary") {
                                QueueSectionDivider(
                                    label = partition.secondaryHeader,
                                    count = secondaryEntries.size,
                                    modifier = Modifier.padding(top = 8.dp),
                                )
                            }
                            items(secondaryEntries, key = { it.stableKey }) { entry ->
                                val idx = entry.queueIndex
                                val item = entry.item
                                val isCurrent = idx == currentIndex
                                val effArtist = if (isCurrent && activeArtist.isNotBlank()) activeArtist else item.trackArtist.orEmpty()
                                val effAlbum = if (isCurrent && activeAlbum.isNotBlank()) activeAlbum else item.albumTitle.orEmpty()
                                QueueTrackRow(
                                    stableKey = entry.stableKey,
                                    index = idx,
                                    queueSize = queue.size,
                                    item = item,
                                    displayTitle = cleanQueueTrackTitle(
                                        item.name,
                                        if (item.isVirtualAlbumTrack) item.trackIndex else null,
                                    ),
                                    subtitle = formatQueueTrackSubtitle(item.isVirtualAlbumTrack, item.name, effArtist, effAlbum),
                                    isCurrent = isCurrent,
                                    isDarkTheme = isDarkTheme,
                                    rowStepPx = rowStepPx,
                                    onSelect = { onSelect(idx) },
                                    onMoveItem = onMoveItem,
                                    onRemove = { onRemoveItem(idx) },
                                )
                            }
                        }
                    }
                }
            }
        }
    }

    if (twoPane) {
        Row(modifier = modifier) {
            Box(Modifier.weight(1f).fillMaxHeight()) { panelContent() }
            Box(
                Modifier
                    .fillMaxHeight()
                    .width(1.dp)
                    .background(MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.35f)),
            )
        }
    } else {
        Box(modifier = modifier) { panelContent() }
    }
}

/**
 * Individual queue item card featuring a 1-based track number badge, [QueueArtworkThumb], cleaned
 * title and subtitle, a vertical drag-to-reorder handle, and a remove button.
 *
 * Dragging the handle vertically swaps the row with its neighbor every [rowStepPx] pixels while
 * elevating the dragged card; equivalent `"Move up"` and `"Move down"` custom accessibility
 * actions are exposed on the row semantics for screen-reader users.
 *
 * @param stableKey Occurrence-unique key preserving drag state across reorders and duplicate URIs.
 * @param index Current zero-based index of this item in the queue.
 * @param queueSize Total number of items in the queue, used to bound drag and accessibility moves.
 * @param item Underlying [QueueItem] represented by this row.
 * @param displayTitle Sanitized track title from [cleanQueueTrackTitle].
 * @param subtitle Secondary line from [formatQueueTrackSubtitle].
 * @param isCurrent Whether this row is the currently active track (highlights card border).
 * @param isDarkTheme Whether the dark color scheme is active.
 * @param rowStepPx Vertical drag threshold in pixels per single-position swap.
 * @param onSelect Invoked when the row surface is tapped to play this track.
 * @param onMoveItem Invoked with `(fromIndex, toIndex)` to move the item up or down by one slot.
 * @param onRemove Invoked when the circular remove button is tapped.
 */
@Composable
private fun QueueTrackRow(
    stableKey: String,
    index: Int,
    queueSize: Int,
    item: QueueItem,
    displayTitle: String,
    subtitle: String,
    isCurrent: Boolean,
    isDarkTheme: Boolean,
    rowStepPx: Float,
    onSelect: () -> Unit,
    onMoveItem: (Int, Int) -> Unit,
    onRemove: () -> Unit,
) {
    val latestIndex by rememberUpdatedState(index)
    val latestQueueSize by rememberUpdatedState(queueSize)
    val latestOnMoveItem by rememberUpdatedState(onMoveItem)
    var dragOffsetY by remember(stableKey) { mutableFloatStateOf(0f) }
    var isDragging by remember(stableKey) { mutableStateOf(false) }

    val cardBg = if (isDarkTheme) MaterialTheme.colorScheme.surfaceContainer else MaterialTheme.colorScheme.surface
    val border = if (isCurrent) {
        BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.7f))
    } else {
        BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = if (isDarkTheme) 0.38f else 0.55f))
    }
    val badgeBg = if (isDarkTheme) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.primary
    val badgeFg = if (isDarkTheme) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onPrimary
    val removeBg = if (isDarkTheme) Color(0xFF7F1D1D) else Color(0xFFFEE2E2)
    val removeFg = if (isDarkTheme) Color(0xFFFECACA) else Color(0xFFB91C1C)

    val a11yActions = buildList {
        if (index > 0) add(CustomAccessibilityAction("Move up") { onMoveItem(index, index - 1); true })
        if (index < queueSize - 1) add(CustomAccessibilityAction("Move down") { onMoveItem(index, index + 1); true })
    }

    Surface(
        onClick = onSelect,
        modifier = Modifier
            .fillMaxWidth()
            .zIndex(if (isDragging) 4f else 0f)
            .graphicsLayer {
                translationY = if (isDragging) dragOffsetY else 0f
                shadowElevation = if (isDragging) 14f else 0f
            }
            .semantics {
                if (a11yActions.isNotEmpty()) customActions = a11yActions
            },
        shape = RoundedCornerShape(16.dp),
        color = cardBg,
        border = border,
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 12.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            // Circular accent track-number badge (1, 2, 3...)
            Box(
                modifier = Modifier
                    .size(28.dp)
                    .clip(CircleShape)
                    .background(badgeBg),
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    (index + 1).toString(),
                    style = MaterialTheme.typography.labelSmall,
                    fontWeight = FontWeight.Bold,
                    color = badgeFg,
                    maxLines = 1,
                )
            }

            // Rounded-square album cover thumbnail
            QueueArtworkThumb(
                item = item,
                modifier = Modifier.size(44.dp),
                shape = RoundedCornerShape(10.dp),
            )

            // Clean Title + Artist column
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(1.dp)) {
                Text(
                    displayTitle,
                    style = MaterialTheme.typography.titleSmall,
                    fontWeight = FontWeight.SemiBold,
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(
                    subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }

            // Touch drag-to-reorder handle (=)
            Box(
                modifier = Modifier
                    .size(width = 32.dp, height = 40.dp)
                    .pointerInput(stableKey) {
                        detectVerticalDragGestures(
                            onDragStart = {
                                isDragging = true
                                dragOffsetY = 0f
                            },
                            onDragEnd = {
                                isDragging = false
                                dragOffsetY = 0f
                            },
                            onDragCancel = {
                                isDragging = false
                                dragOffsetY = 0f
                            },
                            onVerticalDrag = { change, dragAmount ->
                                change.consume()
                                dragOffsetY += dragAmount
                                val currentIdx = latestIndex
                                val size = latestQueueSize
                                if (dragOffsetY >= rowStepPx && currentIdx < size - 1) {
                                    latestOnMoveItem(currentIdx, currentIdx + 1)
                                    dragOffsetY -= rowStepPx
                                } else if (dragOffsetY <= -rowStepPx && currentIdx > 0) {
                                    latestOnMoveItem(currentIdx, currentIdx - 1)
                                    dragOffsetY += rowStepPx
                                }
                            },
                        )
                    }
                    .semantics { contentDescription = "Reorder ${item.name}" },
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    Icons.Outlined.DragHandle,
                    contentDescription = null,
                    tint = if (isDragging) {
                        MaterialTheme.colorScheme.primary
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.78f)
                    },
                    modifier = Modifier.size(20.dp),
                )
            }

            // Circular crimson remove button (×)
            Surface(
                onClick = onRemove,
                modifier = Modifier
                    .size(28.dp)
                    .semantics { contentDescription = "Remove ${item.name}" },
                shape = CircleShape,
                color = removeBg,
            ) {
                Box(contentAlignment = Alignment.Center) {
                    Icon(
                        Icons.Outlined.Close,
                        contentDescription = null,
                        tint = removeFg,
                        modifier = Modifier.size(15.dp),
                    )
                }
            }
        }
    }
}