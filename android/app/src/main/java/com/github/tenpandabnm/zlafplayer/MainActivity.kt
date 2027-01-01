package com.github.tenpandabnm.zlafplayer

import android.Manifest
import android.content.ComponentName
import android.content.Intent
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.IBinder
import android.provider.DocumentsContract
import android.util.Log
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.SizeTransform
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.ExperimentalMaterial3ExpressiveApi
import androidx.compose.material3.MaterialExpressiveTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import androidx.lifecycle.lifecycleScope
import androidx.media3.session.MediaController
import androidx.media3.session.SessionToken
import com.google.common.util.concurrent.ListenableFuture
import com.github.tenpandabnm.zlafplayer.decoder.AlbumManifestParser
import com.github.tenpandabnm.zlafplayer.decoder.SevenZlafV5TagWriter
import com.github.tenpandabnm.zlafplayer.decoder.ZlafV5TagSave
import com.github.tenpandabnm.zlafplayer.decoder.isSupportedAudioFile
import com.github.tenpandabnm.zlafplayer.network.MetadataLookup
import com.github.tenpandabnm.zlafplayer.player.PlaybackUiState
import com.github.tenpandabnm.zlafplayer.player.ReplayGainMode
import com.github.tenpandabnm.zlafplayer.player.ZlafMediaSessionService
import com.github.tenpandabnm.zlafplayer.prefs.PlayerPreferences
import com.github.tenpandabnm.zlafplayer.queue.AlbumQueueExpander
import com.github.tenpandabnm.zlafplayer.queue.FolderFile
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import com.github.tenpandabnm.zlafplayer.queue.QueueStore
import com.github.tenpandabnm.zlafplayer.queue.findFolderArtwork
import com.github.tenpandabnm.zlafplayer.ui.AndroidDesignPalettes
import com.github.tenpandabnm.zlafplayer.ui.AndroidDesignScheme
import com.github.tenpandabnm.zlafplayer.ui.AndroidThemeMode
import com.github.tenpandabnm.zlafplayer.ui.PlayerScreen
import com.github.tenpandabnm.zlafplayer.ui.SettingsScreen
import com.github.tenpandabnm.zlafplayer.ui.TagEditorDialog
import com.github.tenpandabnm.zlafplayer.ui.TagEditorFields
import java.io.ByteArrayOutputStream
import java.io.IOException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Primary Jetpack Compose host activity for 7ZLAF Player.
 *
 * Binds to [ZlafMediaSessionService] and connects a Media3 [MediaController] so playback survives
 * configuration changes, coordinates SAF file/folder selection and `7ZLAF\x06` album expansion,
 * hosts the player, settings, and `7ZLAF\x05` tag-editor UIs, and persists queue/preference state.
 */
class MainActivity : ComponentActivity() {
    private lateinit var queueStore: QueueStore
    private lateinit var preferences: PlayerPreferences
    private val queue = mutableStateListOf<QueueItem>()
    private var playback by mutableStateOf(PlaybackUiState())
    private var playerService: ZlafMediaSessionService? = null
    private var mediaControllerFuture: ListenableFuture<MediaController>? = null
    private var bound = false
    private val pendingViewItems = mutableListOf<QueueItem>()

    private var showTagEditorState by mutableStateOf(false)
    private var pendingTagFields by mutableStateOf<TagEditorFields?>(null)
    private var pendingSaveTargetIndex by mutableStateOf(-1)
    private var pendingSaveItemSnapshot by mutableStateOf<QueueItem?>(null)
    private var pendingCoverBytes by mutableStateOf<ByteArray?>(null)
    private var removeCover by mutableStateOf(false)
    private var lookupRunning by mutableStateOf(false)
    private var lookupAttempted by mutableStateOf(false)
    private var lookupCandidates by mutableStateOf<List<MetadataLookup.Candidate>>(emptyList())

    private val notificationPermission =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
            if (granted) {
                playerService?.notifySessionRefresh()
            }
        }

    private val serviceConnection = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName, binder: IBinder) {
            val service = (binder as ZlafMediaSessionService.LocalBinder).service
            playerService = service
            if (service.hasActiveSessionState()) {
                // Re-attaching across screen rotation or opening phone UI during an active Auto
                // session: adopt live service queue without clobbering playback.
                val liveQueue = service.currentQueue()
                if (liveQueue.isNotEmpty() && liveQueue != queue.toList()) {
                    queue.clear()
                    queue.addAll(liveQueue)
                }
                service.setStateListener { playback = it }
                service.notifySessionRefresh()
            } else {
                service.applyPreferences()
                service.setStateListener { playback = it }
                service.setQueue(queue.toList())
            }
            service.onQueueItemEnriched = { idx, updated ->
                if (idx in queue.indices && queue[idx].uri == updated.uri) {
                    queue[idx] = updated
                    queueStore.save(queue.toList())
                }
            }
            if (pendingViewItems.isNotEmpty()) {
                var firstAddedIndex = -1
                for (item in pendingViewItems) {
                    val idx = queue.size
                    queue.add(item)
                    if (firstAddedIndex < 0) firstAddedIndex = idx
                }
                pendingViewItems.clear()
                service.setQueue(queue.toList())
                if (firstAddedIndex >= 0) {
                    service.playAt(firstAddedIndex)
                }
            }
        }

        override fun onServiceDisconnected(name: ComponentName) {
            playerService?.onQueueItemEnriched = null
            playerService?.setStateListener(null)
            playerService = null
        }
    }

    private val openFiles =
        registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
            if (uris.isNotEmpty()) {
                uris.forEach(::tryPersistReadPermission)
                lifecycleScope.launch {
                    try {
                        val expanded = withContext(Dispatchers.IO) {
                            uris.flatMap { uri -> expandIfV6Album(uri, getName(uri)) }
                        }
                        appendToQueue(expanded)
                    } catch (error: Exception) {
                        showError(error.message ?: "Unable to open selected file")
                    }
                }
            }
        }

    private val openTree =
        registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
            if (uri != null) {
                tryPersistReadPermission(uri)
                lifecycleScope.launch {
                    try {
                        val items = withContext(Dispatchers.IO) { scanTree(uri) }
                        appendToQueue(items)
                    } catch (error: Exception) {
                        showError(error.message ?: "Unable to read the selected folder")
                    }
                }
            }
        }

    private val pickCover =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
            if (uri != null) {
                tryPersistReadPermission(uri)
                lifecycleScope.launch {
                    try {
                        val bytes = withContext(Dispatchers.IO) {
                            readBoundedUri(uri, SevenZlafV5TagWriter.MAX_COVER_BYTES)
                        }
                        pendingCoverBytes = bytes
                        removeCover = false
                    } catch (error: Exception) {
                        showError(error.message ?: "Unable to read cover art")
                    }
                }
            }
        }

    private val saveTaggedCopy =
        registerForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
            val fields = pendingTagFields ?: return@registerForActivityResult
            val index = pendingSaveTargetIndex
            val itemSnapshot = pendingSaveItemSnapshot
            if (uri == null || itemSnapshot == null) {
                pendingTagFields = null
                pendingSaveTargetIndex = -1
                pendingSaveItemSnapshot = null
                return@registerForActivityResult
            }
            val capturedCover = pendingCoverBytes
            val capturedRemoveCover = removeCover
            lifecycleScope.launch {
                try {
                    val service = playerService ?: return@launch
                    val artwork = when {
                        capturedRemoveCover -> SevenZlafV5TagWriter.ArtworkChange(keepExisting = false, remove = true)
                        capturedCover != null -> SevenZlafV5TagWriter.ArtworkChange(
                            keepExisting = false,
                            newBytes = capturedCover,
                        )
                        else -> SevenZlafV5TagWriter.ArtworkChange()
                    }
                    ZlafV5TagSave.writeNewDocument(
                        this@MainActivity,
                        uri,
                        itemSnapshot.uri,
                        fields.toTagMap(),
                        artwork,
                    )
                    tryPersistReadPermission(uri)
                    val tagged = QueueItem(
                        uri,
                        getName(uri),
                        itemSnapshot.artworkUri,
                        itemSnapshot.treeUri,
                        itemSnapshot.parentDocumentId,
                    )
                    val resolvedIdx = if (index in queue.indices && queue[index].uri == itemSnapshot.uri) {
                        index
                    } else {
                        queue.indexOfFirst { it.uri == itemSnapshot.uri }
                    }
                    if (resolvedIdx in queue.indices) {
                        queue[resolvedIdx] = tagged
                        queueStore.save(queue.toList())
                        service.replaceQueueItem(resolvedIdx, tagged)
                        if (playback.currentIndex == resolvedIdx) {
                            service.reloadCurrentTrack(playback.positionFrames)
                        }
                    }
                    pendingTagFields = null
                    pendingSaveTargetIndex = -1
                    pendingSaveItemSnapshot = null
                    pendingCoverBytes = null
                    removeCover = false
                    showTagEditorState = false
                    showError("Saved tagged copy")
                } catch (oom: OutOfMemoryError) {
                    showError("Not enough memory to save tagged copy on this device")
                } catch (error: Exception) {
                    showError(error.message ?: "Unable to save tagged copy")
                }
            }
        }

    /**
     * Initializes preferences and persisted queue, starts and binds [ZlafMediaSessionService],
     * handles any initial `ACTION_VIEW` intent, requests notification permission on Android 13+,
     * and composes the themed player/settings/tag-editor UI.
     */
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        preferences = PlayerPreferences(this)
        queueStore = QueueStore(this)
        val demoTrack = QueueItem(
            Uri.parse("android.resource://$packageName/raw/demo_track"),
            getString(R.string.demo_track_name),
        )
        queue.addAll(queueStore.load(listOf(demoTrack)))

        // Start ZlafMediaSessionService explicitly and connect Media3 MediaController so screen rotations
        // never destroy active playback and Media3 promotes the service to a foreground notification.
        val serviceIntent = Intent(this, ZlafMediaSessionService::class.java)
        runCatching { startService(serviceIntent) }
        bound = bindService(serviceIntent, serviceConnection, BIND_AUTO_CREATE)
        val sessionToken = SessionToken(this, ComponentName(this, ZlafMediaSessionService::class.java))
        mediaControllerFuture = MediaController.Builder(this, sessionToken).buildAsync()

        if (savedInstanceState == null) {
            handleViewIntent(intent)
        }
        requestNotificationPermissionIfNeeded()

        setContent {
            var designSchemePref by remember { mutableStateOf(preferences.designScheme) }
            var themeModePref by remember { mutableStateOf(preferences.themeMode) }
            var spectrumPref by remember { mutableStateOf(preferences.spectrumEnabled) }
            var loopPref by remember { mutableStateOf(preferences.loopMode) }
            var shuffleDefaultPref by remember { mutableStateOf(preferences.shuffle) }
            var eqEnabledPref by remember { mutableStateOf(preferences.eqEnabled) }
            var eqPresetPref by remember { mutableStateOf(preferences.eqPreset) }
            var eqGains by remember { mutableStateOf(preferences.effectiveEqGains()) }
            var replayGainModePref by remember { mutableStateOf(preferences.replayGainMode) }
            var replayGainPreventClipPref by remember { mutableStateOf(preferences.replayGainPreventClipping) }
            var onlineLookupPref by remember { mutableStateOf(preferences.onlineLookupEnabled) }
            var devUnlockedPref by remember { mutableStateOf(preferences.developerOptionsUnlocked) }
            var oledBlackPref by remember { mutableStateOf(preferences.oledBlackEnabled) }
            var blurredArtBgPref by remember { mutableStateOf(preferences.blurredArtBackground) }
            var artBlurRadiusPref by remember { mutableIntStateOf(preferences.artBlurRadiusPx) }
            var visualizerArtColorsPref by remember { mutableStateOf(preferences.visualizerArtColors) }
            var uiScalePref by remember { mutableIntStateOf(preferences.uiScalePercent) }
            var dspBypassPref by remember { mutableStateOf(preferences.dspBypassEnabled) }
            var verifyV6CrcsPref by remember { mutableStateOf(preferences.verifyV6ChunkCrcs) }
            var verboseDiagPref by remember { mutableStateOf(preferences.verboseDiagnostics) }

            val systemDark = isSystemInDarkTheme()
            val resolvedDark = themeModePref.resolveIsDark(systemDark)
            val styleMetrics = AndroidDesignPalettes.metricsFor(designSchemePref, Build.VERSION.SDK_INT)
            val expressiveMotion = styleMetrics.useExpressiveMotion
            var showSettings by remember { mutableStateOf(false) }

            PlayerTheme(designScheme = designSchemePref, isDark = resolvedDark, oledBlack = oledBlackPref) {
                val baseDensity = LocalDensity.current
                val scaleFactor = (uiScalePref / 100f).coerceIn(0.85f, 1.30f)
                val scaledDensity = remember(baseDensity, scaleFactor) {
                    Density(density = baseDensity.density * scaleFactor, fontScale = baseDensity.fontScale)
                }
                val barBgArgb = MaterialTheme.colorScheme.background.toArgb()
                val lightSystemBars = !resolvedDark
                SideEffect {
                    @Suppress("DEPRECATION")
                    window.statusBarColor = barBgArgb
                    @Suppress("DEPRECATION")
                    window.navigationBarColor = barBgArgb
                    val insetsController = WindowCompat.getInsetsController(window, window.decorView)
                    insetsController.isAppearanceLightStatusBars = lightSystemBars
                    insetsController.isAppearanceLightNavigationBars = lightSystemBars
                }
                CompositionLocalProvider(LocalDensity provides scaledDensity) {
                Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
                    AnimatedContent(
                        targetState = showSettings,
                        transitionSpec = {
                            val enterMs = if (expressiveMotion) 320 else 240
                            val exitMs = if (expressiveMotion) 260 else 200
                            if (targetState) {
                                (slideInHorizontally(tween(enterMs, easing = FastOutSlowInEasing)) { it / 5 } +
                                    fadeIn(tween(enterMs))) togetherWith
                                    (slideOutHorizontally(tween(exitMs, easing = FastOutSlowInEasing)) { -it / 10 } +
                                        scaleOut(targetScale = 0.96f, animationSpec = tween(exitMs)) +
                                        fadeOut(tween(exitMs)))
                            } else {
                                (slideInHorizontally(tween(enterMs, easing = FastOutSlowInEasing)) { -it / 10 } +
                                    scaleIn(initialScale = 0.96f, animationSpec = tween(enterMs)) +
                                    fadeIn(tween(enterMs))) togetherWith
                                    (slideOutHorizontally(tween(exitMs, easing = FastOutSlowInEasing)) { it / 5 } +
                                        fadeOut(tween(exitMs)))
                            }.using(SizeTransform(clip = false))
                        },
                        modifier = Modifier.fillMaxSize(),
                        label = "PlayerSettingsTransition",
                    ) { isSettings ->
                        when {
                            isSettings -> SettingsScreen(
                            designScheme = designSchemePref,
                            themeMode = themeModePref,
                            resolvedIsDark = resolvedDark,
                            spectrumEnabled = spectrumPref,
                            loopMode = loopPref,
                            shuffleDefault = shuffleDefaultPref,
                            eqEnabled = eqEnabledPref,
                            eqPreset = eqPresetPref,
                            eqGains = eqGains,
                            replayGainMode = replayGainModePref,
                            replayGainPreventClipping = replayGainPreventClipPref,
                            onlineLookupEnabled = onlineLookupPref,
                            developerOptionsUnlocked = devUnlockedPref,
                            oledBlackEnabled = oledBlackPref,
                            blurredArtBackground = blurredArtBgPref,
                            artBlurRadiusPx = artBlurRadiusPref,
                            visualizerArtColors = visualizerArtColorsPref,
                            uiScalePercent = uiScalePref,
                            dspBypassEnabled = dspBypassPref,
                            verifyV6ChunkCrcs = verifyV6CrcsPref,
                            verboseDiagnostics = verboseDiagPref,
                            onBack = { showSettings = false },
                            onDesignSchemeChange = {
                                designSchemePref = it
                                preferences.designScheme = it
                            },
                            onThemeModeChange = {
                                themeModePref = it
                                preferences.themeMode = it
                            },
                            onSpectrumChange = {
                                spectrumPref = it
                                preferences.spectrumEnabled = it
                                playerService?.setSpectrumEnabled(it)
                            },
                            onLoopChange = {
                                loopPref = it
                                preferences.loopMode = it
                                playerService?.setLoopMode(it)
                            },
                            onShuffleDefaultChange = {
                                shuffleDefaultPref = it
                                preferences.shuffle = it
                            },
                            onEqEnabledChange = {
                                eqEnabledPref = it
                                preferences.eqEnabled = it
                                playerService?.setEqEnabled(it)
                            },
                            onEqPresetChange = {
                                eqPresetPref = it
                                preferences.eqPreset = it
                                playerService?.setEqPreset(it)
                                eqGains = preferences.effectiveEqGains()
                            },
                            onEqGainsChange = {
                                eqPresetPref = com.github.tenpandabnm.zlafplayer.player.EqPreset.CUSTOM
                                eqGains = it
                                playerService?.setEqGains(it)
                            },
                            onReplayGainModeChange = {
                                replayGainModePref = it
                                preferences.replayGainMode = it
                                playerService?.setReplayGainMode(it)
                            },
                            onReplayGainPreventClippingChange = {
                                replayGainPreventClipPref = it
                                preferences.replayGainPreventClipping = it
                                playerService?.setReplayGainPreventClipping(it)
                            },
                            onOnlineLookupChange = {
                                onlineLookupPref = it
                                preferences.onlineLookupEnabled = it
                            },
                            onDeveloperOptionsUnlockedChange = {
                                devUnlockedPref = it
                                preferences.developerOptionsUnlocked = it
                            },
                            onOledBlackChange = { enabled ->
                                oledBlackPref = enabled
                                preferences.oledBlackEnabled = enabled
                                if (enabled && !resolvedDark) {
                                    themeModePref = AndroidThemeMode.DARK
                                    preferences.themeMode = AndroidThemeMode.DARK
                                }
                            },
                            onBlurredArtBackgroundChange = {
                                blurredArtBgPref = it
                                preferences.blurredArtBackground = it
                            },
                            onArtBlurRadiusChange = {
                                artBlurRadiusPref = it
                                preferences.artBlurRadiusPx = it
                            },
                            onVisualizerArtColorsChange = {
                                visualizerArtColorsPref = it
                                preferences.visualizerArtColors = it
                            },
                            onUiScalePercentChange = {
                                uiScalePref = it
                                preferences.uiScalePercent = it
                            },
                            onDspBypassChange = {
                                dspBypassPref = it
                                preferences.dspBypassEnabled = it
                                playerService?.setDspBypass(it)
                            },
                            onVerifyV6ChunkCrcsChange = {
                                verifyV6CrcsPref = it
                                preferences.verifyV6ChunkCrcs = it
                                playerService?.setVerifyV6ChunkCrcs(it)
                            },
                            onVerboseDiagnosticsChange = {
                                verboseDiagPref = it
                                preferences.verboseDiagnostics = it
                                playerService?.setVerboseDiagnostics(it)
                            },
                            onResetExperimentalControls = {
                                preferences.resetExperimentalControls(resetOled = false)
                                blurredArtBgPref = false
                                artBlurRadiusPref = 16
                                visualizerArtColorsPref = false
                                uiScalePref = 100
                                dspBypassPref = false
                                verifyV6CrcsPref = true
                                verboseDiagPref = false
                                playerService?.setDspBypass(false)
                                playerService?.setVerifyV6ChunkCrcs(true)
                                playerService?.setVerboseDiagnostics(false)
                            },
                        )
                        else -> PlayerScreen(
                            queue = queue,
                            title = playback.title,
                            artist = playback.artist,
                            album = playback.album,
                            year = playback.year,
                            genre = playback.genre,
                            encoderGeneration = playback.encoderGeneration,
                            encoderBackend = playback.encoderBackend,
                            encoderMode = playback.encoderMode,
                            artwork = playback.artwork,
                            position = playback.positionFrames,
                            duration = playback.durationFrames,
                            sampleRate = playback.sampleRate,
                            bitDepth = playback.bitDepth,
                            playing = playback.playing,
                            decoding = playback.loading,
                            currentIndex = playback.currentIndex,
                            loopMode = playback.loopMode,
                            shuffle = playback.shuffle,
                            volume = playback.volume,
                            muted = playback.muted,
                            spectrumEnabled = playback.spectrumEnabled,
                            taggableV5 = playback.taggableV5 && !playback.loading,
                            spectrumTap = playerService?.spectrumTap(),
                            error = playback.error,
                            expressiveEnabled = expressiveMotion,
                            isDarkTheme = resolvedDark,
                            dspBypass = playback.dspBypass || dspBypassPref,
                            blurredArtBackground = blurredArtBgPref,
                            artBlurRadiusPx = artBlurRadiusPref,
                            visualizerArtColors = visualizerArtColorsPref,
                            onOpenSettings = { showSettings = true },
                            onOpenTagEditor = {
                                if (playback.taggableV5 && !playback.loading) {
                                    pendingCoverBytes = null
                                    removeCover = false
                                    lookupAttempted = false
                                    lookupCandidates = emptyList()
                                    showTagEditorState = true
                                }
                            },
                            onCycleLoop = {
                                playerService?.cycleLoopMode()
                                loopPref = preferences.loopMode
                            },
                            onToggleShuffle = {
                                playerService?.setShuffle(!playback.shuffle)
                                shuffleDefaultPref = preferences.shuffle
                            },
                            onVolumeChange = { playerService?.setVolume(it) },
                            onToggleMute = { playerService?.toggleMute() },
                            onOpenFiles = { openFiles.launch(arrayOf("*/*")) },
                            onOpenFolder = { openTree.launch(null) },
                            onClearQueue = { clearQueue() },
                            onRemoveQueueItem = { removeQueueItem(it) },
                            onMoveQueueItem = { from, to -> moveQueueItem(from, to) },
                            onPlayPause = { playerService?.togglePlayback() },
                            onPrevious = { playerService?.skipPrevious() },
                            onNext = { playerService?.skipNext() },
                            onSeek = { playerService?.seekToFrame(it) },
                            onAlbumSeek = { qIdx, frame -> playerService?.seekToQueueItem(qIdx, frame) },
                            onSelect = { playerService?.playAt(it) },
                        )
                        }
                    }
                    if (showTagEditorState && playback.currentIndex in queue.indices && playback.taggableV5 && !playback.loading) {
                        val targetIndex = playback.currentIndex
                        val item = queue[targetIndex]
                        TagEditorDialog(
                            fileName = item.name,
                            initial = TagEditorFields(
                                title = playback.rawTitle,
                                artist = playback.artist,
                                album = playback.album,
                                year = playback.year,
                                genre = playback.genre,
                                trackNumber = playback.trackNumber,
                                comment = playback.comment,
                            ),
                            hasExistingCover = playback.artwork != null || playback.hasEmbeddedArtwork,
                            hasPendingNewCover = pendingCoverBytes != null,
                            removeCoverSelected = removeCover,
                            onlineLookupEnabled = onlineLookupPref,
                            lookupRunning = lookupRunning,
                            lookupAttempted = lookupAttempted,
                            lookupCandidates = lookupCandidates,
                            onDismiss = { showTagEditorState = false },
                            onLookup = { fields ->
                                lookupRunning = true
                                lookupAttempted = true
                                lookupCandidates = emptyList()
                                val searchTitle = fields.title.ifBlank { item.name.substringBeforeLast('.') }
                                lifecycleScope.launch {
                                    try {
                                        lookupCandidates = withContext(Dispatchers.IO) {
                                            MetadataLookup.search(searchTitle, fields.artist)
                                        }
                                    } catch (error: Exception) {
                                        showError(error.message ?: "Lookup failed")
                                    } finally {
                                        lookupRunning = false
                                    }
                                }
                            },
                            onApplyCandidate = { candidate ->
                                candidate.coverJpegOrPng?.let {
                                    if (it.size <= SevenZlafV5TagWriter.MAX_COVER_BYTES) {
                                        pendingCoverBytes = it
                                        removeCover = false
                                    }
                                }
                            },
                            onPickCover = { pickCover.launch(arrayOf("image/*")) },
                            onToggleRemoveCover = {
                                removeCover = !removeCover
                                if (removeCover) pendingCoverBytes = null
                            },
                            onSaveCopy = { fields ->
                                pendingTagFields = fields
                                pendingSaveTargetIndex = targetIndex
                                pendingSaveItemSnapshot = item
                                val suggested = item.name.substringBeforeLast('.') + "-tagged.7zlaf"
                                saveTaggedCopy.launch(suggested)
                            },
                        )
                    }
                }
                }
            }
        }
    }

    /** Updates the activity's intent and enqueues any incoming `ACTION_VIEW` audio URI. */
    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleViewIntent(intent)
    }

    /** Detaches service callbacks, unbinds [ZlafMediaSessionService], and releases the Media3 controller future. */
    override fun onDestroy() {
        playerService?.onQueueItemEnriched = null
        playerService?.setStateListener(null)
        if (bound) {
            runCatching { unbindService(serviceConnection) }
            bound = false
        }
        mediaControllerFuture?.let { MediaController.releaseFuture(it) }
        mediaControllerFuture = null
        super.onDestroy()
    }

    /**
     * Handles an incoming [Intent.ACTION_VIEW] audio URI by expanding v6 albums on [Dispatchers.IO]
     * and immediately playing the first added track (or queueing it in [pendingViewItems] until
     * [serviceConnection] binds).
     */
    private fun handleViewIntent(intent: Intent?) {
        if (intent?.action != Intent.ACTION_VIEW) return
        val uri = intent.data ?: return
        tryPersistReadPermission(uri)
        val fallbackName = getName(uri)
        lifecycleScope.launch {
            val items = try {
                withContext(Dispatchers.IO) { expandIfV6Album(uri, fallbackName) }
            } catch (error: Exception) {
                showError(error.message ?: "Unable to open selected file")
                return@launch
            }
            val service = playerService
            if (service != null) {
                val firstNewIndex = queue.size
                queue.addAll(items)
                queueStore.save(queue.toList())
                service.setQueue(queue.toList())
                service.playAt(firstNewIndex)
            } else {
                pendingViewItems.addAll(items)
            }
        }
    }

    /**
     * Expands [uri] into virtual album [QueueItem]s when it is a `7ZLAF\x06` container with a
     * non-empty track table; otherwise wraps it as a single standalone [QueueItem].
     *
     * Must be called off the main thread when [uri] requires disk or SAF I/O.
     */
    private fun expandIfV6Album(
        uri: Uri,
        fallbackName: String,
        artworkUri: Uri? = null,
        treeUri: Uri? = null,
        parentDocumentId: String? = null,
    ): List<QueueItem> {
        val manifest = tryReadV6Manifest(uri)
        if (manifest != null && manifest.tracks.isNotEmpty()) {
            return AlbumQueueExpander.toQueueItems(
                containerUri = uri,
                fallbackName = fallbackName,
                manifest = manifest,
                artworkUri = artworkUri,
                treeUri = treeUri,
                parentDocumentId = parentDocumentId,
            )
        }
        return listOf(QueueItem(uri, fallbackName, artworkUri, treeUri, parentDocumentId))
    }

    /**
     * Probes [uri] (`file://` or `content://`) for a `7ZLAF\x06` header and parses its
     * [AlbumManifestParser.AlbumManifest] if present.
     *
     * @return Parsed manifest, or `null` if [uri] is not a readable v6 container.
     */
    private fun tryReadV6Manifest(uri: Uri): AlbumManifestParser.AlbumManifest? {
        if (uri.scheme == "file") {
            val direct = uri.path?.let { java.io.File(it) }?.takeIf { it.isFile && it.canRead() }
            if (direct != null && AlbumManifestParser.isV6File(direct)) {
                return AlbumManifestParser.parseFile(direct).manifest
            }
            return null
        }
        if (uri.scheme == "content") {
            return contentResolver.openFileDescriptor(uri, "r")?.let { pfd ->
                val len = pfd.statSize
                android.os.ParcelFileDescriptor.AutoCloseInputStream(pfd).use { fis ->
                    if (!AlbumManifestParser.isV6Channel(fis.channel)) {
                        null
                    } else {
                        AlbumManifestParser.parseChannel(fis.channel, if (len > 0L) len else fis.channel.size()).manifest
                    }
                }
            }
        }
        return null
    }

    /** Prompts for `POST_NOTIFICATIONS` on Android 13+ (API 33+) when not yet granted. */
    private fun requestNotificationPermissionIfNeeded() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        ) {
            notificationPermission.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
    }

    /**
     * Appends [items] to the queue, persists via [queueStore], synchronizes [playerService], and
     * begins playback at the first appended track if nothing is currently selected.
     */
    private fun appendToQueue(items: List<QueueItem>) {
        if (items.isEmpty()) return
        val wasEmpty = queue.isEmpty()
        val firstNewIndex = queue.size
        queue.addAll(items)
        queueStore.save(queue.toList())
        playerService?.setQueue(queue.toList())
        if (wasEmpty && preferences.shuffle) playerService?.setShuffle(true)
        if (playback.currentIndex < 0) playerService?.playAt(firstNewIndex)
    }

    /** Clears the in-memory queue, persisted [queueStore], and bound [playerService] queue. */
    private fun clearQueue() {
        queue.clear()
        queueStore.save(emptyList())
        playerService?.setQueue(emptyList())
    }

    /** Removes the item at [index] from the queue, persists the update, and notifies [playerService]. */
    private fun removeQueueItem(index: Int) {
        if (index !in queue.indices) return
        queue.removeAt(index)
        queueStore.save(queue.toList())
        playerService?.removeQueueItem(index)
    }

    /** Reorders a queue item from [fromIndex] to [toIndex], persists the update, and notifies [playerService]. */
    private fun moveQueueItem(fromIndex: Int, toIndex: Int) {
        if (fromIndex !in queue.indices || toIndex !in queue.indices || fromIndex == toIndex) return
        val moved = queue.removeAt(fromIndex)
        queue.add(toIndex, moved)
        queueStore.save(queue.toList())
        playerService?.moveQueueItem(fromIndex, toIndex)
    }

    /**
     * Attempts to take a persistable read URI permission for [uri] via [contentResolver].
     *
     * @return `true` if persisted; `false` if the provider only granted a transient session permission.
     */
    private fun tryPersistReadPermission(uri: Uri): Boolean =
        try {
            contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            true
        } catch (error: SecurityException) {
            // One-shot ACTION_VIEW / DownloadProvider URIs may not grant persistable flags; keep readable for session.
            Log.d("MainActivity", "Non-persistable URI permission for $uri: ${error.message}")
            false
        }

    /**
     * Reads all bytes from [uri] up to [maxBytes], failing fast if the stream exceeds the cap.
     *
     * @param uri Readable content URI for selected cover artwork.
     * @param maxBytes Maximum permitted byte count.
     * @return Complete file contents as a [ByteArray].
     * @throws IOException if the URI cannot be opened or its payload exceeds [maxBytes].
     */
    private fun readBoundedUri(uri: Uri, maxBytes: Int): ByteArray {
        val input = contentResolver.openInputStream(uri)
            ?: throw IOException("Cannot open selected cover art")
        input.use { stream ->
            val out = ByteArrayOutputStream()
            val buf = ByteArray(16 * 1024)
            var total = 0
            while (true) {
                val n = stream.read(buf)
                if (n < 0) break
                total += n
                if (total > maxBytes) {
                    throw IOException("Cover art exceeds ${maxBytes / (1024 * 1024)} MiB limit")
                }
                out.write(buf, 0, n)
            }
            return out.toByteArray()
        }
    }

    /**
     * Queries SAF for the display name of [uri], falling back to the last path segment or `"Track"`.
     */
    private fun getName(uri: Uri): String {
        val cursor = try {
            contentResolver.query(
                uri,
                arrayOf(DocumentsContract.Document.COLUMN_DISPLAY_NAME),
                null,
                null,
                null,
            )
        } catch (_: Exception) {
            null
        }
        cursor?.use {
            if (it.moveToFirst()) {
                it.getString(0)?.takeIf(String::isNotBlank)?.let { name -> return name }
            }
        }
        return uri.lastPathSegment?.substringAfterLast('/')?.takeIf(String::isNotBlank) ?: "Track"
    }

    /**
     * Breadth-first traverses a SAF document [tree], matching companion folder artwork and expanding
     * any `7ZLAF\x06` album containers into virtual tracks.
     *
     * Tracks visited directory IDs to prevent cycles. Must be invoked on a background I/O thread.
     *
     * @param tree Root SAF tree [Uri] returned by `OpenDocumentTree`.
     * @return Discovered audio [QueueItem]s in traversal order.
     * @throws IOException if the document provider fails to list a directory.
     */
    private fun scanTree(tree: Uri): List<QueueItem> {
        val pendingDirectories = ArrayDeque<String>()
        val visitedDirectories = mutableSetOf<String>()
        val rootId = DocumentsContract.getTreeDocumentId(tree)
        pendingDirectories.add(rootId)
        val result = mutableListOf<QueueItem>()

        while (pendingDirectories.isNotEmpty()) {
            val directoryId = pendingDirectories.removeFirst()
            if (!visitedDirectories.add(directoryId)) continue
            val children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, directoryId)
            val cursor = contentResolver.query(
                children,
                arrayOf(
                    DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                    DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                    DocumentsContract.Document.COLUMN_MIME_TYPE,
                    DocumentsContract.Document.COLUMN_SIZE,
                ),
                null,
                null,
                null,
            ) ?: throw IOException("The selected document provider could not list this folder")
            val files = mutableListOf<FolderFile>()
            cursor.use {
                while (it.moveToNext()) {
                    val id = it.getString(0) ?: continue
                    val name = it.getString(1).orEmpty()
                    val mimeType = it.getString(2)
                    if (mimeType == DocumentsContract.Document.MIME_TYPE_DIR) {
                        pendingDirectories.addLast(id)
                    } else {
                        files += FolderFile(id, name, if (it.isNull(3)) 0 else it.getLong(3))
                    }
                }
            }
            for (file in files.filter { isSupportedAudioFile(it.name) }) {
                val artwork = findFolderArtwork(file.name, files)
                val docUri = DocumentsContract.buildDocumentUriUsingTree(tree, file.id)
                val artUri = artwork?.let { DocumentsContract.buildDocumentUriUsingTree(tree, it.id) }
                result += expandIfV6Album(
                    uri = docUri,
                    fallbackName = file.name,
                    artworkUri = artUri,
                    treeUri = tree,
                    parentDocumentId = directoryId,
                )
            }
        }
        return result
    }

    private fun showError(message: String) {
        Toast.makeText(this, message, Toast.LENGTH_LONG).show()
    }

    /** Converts trimmed [TagEditorFields] values into the canonical tag key map expected by [ZlafV5TagSave]. */
    private fun TagEditorFields.toTagMap(): Map<String, String> = mapOf(
        "title" to title.trim(),
        "artist" to artist.trim(),
        "album" to album.trim(),
        "year" to year.trim(),
        "genre" to genre.trim(),
        "tracknumber" to trackNumber.trim(),
        "comment" to comment.trim(),
    )
}

/**
 * Returns `true` if [sdkInt] supports Android 16 (Baklava) Material 3 Expressive styling by default.
 *
 * @param sdkInt Android API level (e.g. [Build.VERSION.SDK_INT]).
 */
internal fun supportsExpressiveUi(sdkInt: Int): Boolean = sdkInt >= Build.VERSION_CODES.BAKLAVA

/**
 * Wraps [content] in either [MaterialExpressiveTheme] or standard [MaterialTheme] using palettes,
 * shapes, and motion metrics resolved from [designScheme], [isDark], and [oledBlack].
 */
@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun PlayerTheme(
    designScheme: AndroidDesignScheme,
    isDark: Boolean,
    oledBlack: Boolean = false,
    content: @Composable () -> Unit,
) {
    val context = LocalContext.current
    val sdkInt = Build.VERSION.SDK_INT
    val colors = AndroidDesignPalettes.colorSchemeFor(designScheme, isDark, context, sdkInt, oledBlack = oledBlack)
    val shapes = AndroidDesignPalettes.shapesFor(designScheme, sdkInt)
    val metrics = AndroidDesignPalettes.metricsFor(designScheme, sdkInt)
    if (metrics.useExpressiveMotion) {
        MaterialExpressiveTheme(colorScheme = colors, shapes = shapes, content = content)
    } else {
        MaterialTheme(colorScheme = colors, shapes = shapes, content = content)
    }
}
