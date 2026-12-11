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
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.ExperimentalMaterial3ExpressiveApi
import androidx.compose.material3.MaterialExpressiveTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import androidx.lifecycle.lifecycleScope
import com.github.tenpandabnm.zlafplayer.decoder.SevenZlafV5TagWriter
import com.github.tenpandabnm.zlafplayer.decoder.ZlafV5TagSave
import com.github.tenpandabnm.zlafplayer.decoder.isSupportedAudioFile
import com.github.tenpandabnm.zlafplayer.network.MetadataLookup
import com.github.tenpandabnm.zlafplayer.player.PlaybackUiState
import com.github.tenpandabnm.zlafplayer.player.ZlafMediaSessionService
import com.github.tenpandabnm.zlafplayer.prefs.PlayerPreferences
import com.github.tenpandabnm.zlafplayer.queue.FolderFile
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import com.github.tenpandabnm.zlafplayer.queue.QueueStore
import com.github.tenpandabnm.zlafplayer.queue.findFolderArtwork
import com.github.tenpandabnm.zlafplayer.ui.PlayerScreen
import com.github.tenpandabnm.zlafplayer.ui.SettingsScreen
import com.github.tenpandabnm.zlafplayer.ui.TagEditorDialog
import com.github.tenpandabnm.zlafplayer.ui.TagEditorFields
import java.io.IOException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class MainActivity : ComponentActivity() {
    private lateinit var queueStore: QueueStore
    private lateinit var preferences: PlayerPreferences
    private val queue = mutableStateListOf<QueueItem>()
    private var playback by mutableStateOf(PlaybackUiState())
    private var playerService: ZlafMediaSessionService? = null
    private var bound = false

    private var pendingTagFields by mutableStateOf<TagEditorFields?>(null)
    private var pendingCoverBytes by mutableStateOf<ByteArray?>(null)
    private var removeCover by mutableStateOf(false)
    private var lookupRunning by mutableStateOf(false)
    private var lookupCandidates by mutableStateOf<List<MetadataLookup.Candidate>>(emptyList())

    private val notificationPermission =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { }

    private val serviceConnection = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName, binder: IBinder) {
            val service = (binder as ZlafMediaSessionService.LocalBinder).service
            playerService = service
            service.applyPreferences()
            service.setStateListener { playback = it }
            service.setQueue(queue.toList())
        }

        override fun onServiceDisconnected(name: ComponentName) {
            playerService?.setStateListener(null)
            playerService = null
        }
    }

    private val openFiles =
        registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
            val readable = uris.filter(::retainReadPermission)
            appendToQueue(
                readable.map { uri ->
                    QueueItem(uri, getName(uri))
                },
            )
        }

    private val openTree =
        registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
            if (uri != null && retainTreePermission(uri)) {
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
            if (uri != null && retainReadPermission(uri)) {
                lifecycleScope.launch {
                    try {
                        pendingCoverBytes = playerService?.readDocument(uri)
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
            val index = playback.currentIndex
            if (uri == null || index !in queue.indices) return@registerForActivityResult
            lifecycleScope.launch {
                try {
                    val service = playerService ?: return@launch
                    val item = queue[index]
                    val source = service.readDocument(item.uri)
                    val artwork = when {
                        removeCover -> SevenZlafV5TagWriter.ArtworkChange(keepExisting = false, remove = true)
                        pendingCoverBytes != null -> SevenZlafV5TagWriter.ArtworkChange(
                            keepExisting = false,
                            newBytes = pendingCoverBytes,
                        )
                        else -> SevenZlafV5TagWriter.ArtworkChange()
                    }
                    ZlafV5TagSave.writeNewDocument(
                        this@MainActivity,
                        uri,
                        source,
                        fields.toTagMap(),
                        artwork,
                    )
                    retainReadPermission(uri)
                    val tagged = QueueItem(
                        uri,
                        getName(uri),
                        item.artworkUri,
                        item.treeUri,
                        item.parentDocumentId,
                    )
                    queue[index] = tagged
                    queueStore.save(queue.toList())
                    service.replaceQueueItem(index, tagged)
                    service.reloadCurrentTrack(playback.positionFrames)
                    pendingTagFields = null
                    pendingCoverBytes = null
                    removeCover = false
                    showError("Saved tagged copy")
                } catch (error: Exception) {
                    showError(error.message ?: "Unable to save tagged copy")
                }
            }
        }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        preferences = PlayerPreferences(this)
        queueStore = QueueStore(this)
        val demoTrack = QueueItem(
            Uri.parse("android.resource://$packageName/raw/demo_track"),
            getString(R.string.demo_track_name),
        )
        queue.addAll(queueStore.load(listOf(demoTrack)))
        bound = bindService(
            Intent(this, ZlafMediaSessionService::class.java),
            serviceConnection,
            BIND_AUTO_CREATE,
        )
        requestNotificationPermissionIfNeeded()

        setContent {
            val expressiveSupported = supportsExpressiveUi(Build.VERSION.SDK_INT)
            val expressiveEnabled = expressiveSupported && preferences.expressive
            val lightSystemBars = expressiveEnabled && !isSystemInDarkTheme()
            var showAbout by remember { mutableStateOf(false) }
            var showSettings by remember { mutableStateOf(false) }
            var showTagEditor by remember { mutableStateOf(false) }
            var eqGains by remember { mutableStateOf(preferences.effectiveEqGains()) }

            SideEffect {
                WindowCompat.getInsetsController(window, window.decorView).isAppearanceLightStatusBars = lightSystemBars
            }
            PlayerTheme(expressiveEnabled) {
                Surface(Modifier.fillMaxSize()) {
                    when {
                        showSettings -> SettingsScreen(
                            expressiveEnabled = expressiveEnabled,
                            expressiveSupported = expressiveSupported,
                            spectrumEnabled = preferences.spectrumEnabled,
                            loopMode = preferences.loopMode,
                            shuffleDefault = preferences.shuffle,
                            eqEnabled = preferences.eqEnabled,
                            eqPreset = preferences.eqPreset,
                            eqGains = eqGains,
                            onlineLookupEnabled = preferences.onlineLookupEnabled,
                            onBack = { showSettings = false },
                            onExpressiveChange = { preferences.expressive = it },
                            onSpectrumChange = {
                                preferences.spectrumEnabled = it
                                playerService?.setSpectrumEnabled(it)
                            },
                            onLoopChange = {
                                preferences.loopMode = it
                                playerService?.setLoopMode(it)
                            },
                            onShuffleDefaultChange = { preferences.shuffle = it },
                            onEqEnabledChange = {
                                preferences.eqEnabled = it
                                playerService?.setEqEnabled(it)
                            },
                            onEqPresetChange = {
                                preferences.eqPreset = it
                                eqGains = preferences.effectiveEqGains()
                                playerService?.setEqPreset(it)
                            },
                            onEqGainsChange = {
                                eqGains = it
                                playerService?.setEqGains(it)
                            },
                            onOnlineLookupChange = { preferences.onlineLookupEnabled = it },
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
                            taggableV5 = playback.taggableV5,
                            spectrumTap = playerService?.spectrumTap(),
                            error = playback.error,
                            expressiveEnabled = expressiveEnabled,
                            expressiveSupported = expressiveSupported,
                            showAbout = showAbout,
                            onAboutChange = { showAbout = it },
                            onExpressiveChange = { preferences.expressive = it },
                            onOpenSettings = { showSettings = true },
                            onOpenTagEditor = {
                                pendingCoverBytes = null
                                removeCover = false
                                showTagEditor = true
                            },
                            onCycleLoop = { playerService?.cycleLoopMode() },
                            onToggleShuffle = { playerService?.setShuffle(!playback.shuffle) },
                            onVolumeChange = { playerService?.setVolume(it) },
                            onToggleMute = { playerService?.toggleMute() },
                            onOpenFiles = { openFiles.launch(arrayOf("*/*")) },
                            onOpenFolder = { openTree.launch(null) },
                            onClearQueue = { clearQueue() },
                            onPlayPause = { playerService?.togglePlayback() },
                            onPrevious = { playerService?.skipPrevious() },
                            onNext = { playerService?.skipNext() },
                            onSeek = { playerService?.seekToFrame(it) },
                            onSelect = { playerService?.playAt(it) },
                        )
                    }
                    if (showTagEditor && playback.currentIndex in queue.indices) {
                        val item = queue[playback.currentIndex]
                        TagEditorDialog(
                            fileName = item.name,
                            initial = TagEditorFields(
                                title = playback.title,
                                artist = playback.artist,
                                album = playback.album,
                                year = playback.year,
                                genre = playback.genre,
                            ),
                            onlineLookupEnabled = preferences.onlineLookupEnabled,
                            lookupRunning = lookupRunning,
                            lookupCandidates = lookupCandidates,
                            onDismiss = { showTagEditor = false },
                            onLookup = { fields ->
                                lookupRunning = true
                                lookupCandidates = emptyList()
                                lifecycleScope.launch {
                                    try {
                                        lookupCandidates = withContext(Dispatchers.IO) {
                                            MetadataLookup.search(fields.title, fields.artist)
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
                                    pendingCoverBytes = it
                                    removeCover = false
                                }
                            },
                            onPickCover = { pickCover.launch(arrayOf("image/*")) },
                            onSaveCopy = { fields ->
                                pendingTagFields = fields
                                val suggested = item.name.substringBeforeLast('.') + "-tagged.7zlaf"
                                saveTaggedCopy.launch(suggested)
                            },
                        )
                    }
                }
            }
        }
    }

    override fun onDestroy() {
        playerService?.setStateListener(null)
        if (bound) unbindService(serviceConnection)
        super.onDestroy()
    }

    private fun requestNotificationPermissionIfNeeded() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        ) {
            notificationPermission.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
    }

    private fun appendToQueue(items: List<QueueItem>) {
        if (items.isEmpty()) return
        val firstNewIndex = queue.size
        queue.addAll(items)
        queueStore.save(queue.toList())
        playerService?.setQueue(queue.toList())
        if (preferences.shuffle) playerService?.setShuffle(true)
        if (playback.currentIndex < 0) playerService?.playAt(firstNewIndex)
    }

    private fun clearQueue() {
        queue.clear()
        queueStore.save(emptyList())
        playerService?.setQueue(emptyList())
    }

    private fun retainReadPermission(uri: Uri): Boolean =
        try {
            contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            true
        } catch (error: SecurityException) {
            showError(error.message ?: "The selected file permission could not be retained")
            false
        }

    private fun retainTreePermission(uri: Uri): Boolean =
        try {
            contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            true
        } catch (error: SecurityException) {
            showError(error.message ?: "The selected folder permission could not be retained")
            false
        }

    private fun getName(uri: Uri): String {
        val cursor = contentResolver.query(
            uri,
            arrayOf(DocumentsContract.Document.COLUMN_DISPLAY_NAME),
            null,
            null,
            null,
        )
        cursor?.use {
            if (it.moveToFirst()) {
                it.getString(0)?.takeIf(String::isNotBlank)?.let { name -> return name }
            }
        }
        return uri.lastPathSegment?.substringAfterLast('/')?.takeIf(String::isNotBlank) ?: "Track"
    }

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
                result += QueueItem(
                    DocumentsContract.buildDocumentUriUsingTree(tree, file.id),
                    file.name,
                    artwork?.let { DocumentsContract.buildDocumentUriUsingTree(tree, it.id) },
                    tree,
                    directoryId,
                )
            }
        }
        return result
    }

    private fun showError(message: String) {
        Toast.makeText(this, message, Toast.LENGTH_LONG).show()
    }

    private fun TagEditorFields.toTagMap(): Map<String, String> = buildMap {
        if (title.isNotBlank()) put("title", title)
        if (artist.isNotBlank()) put("artist", artist)
        if (album.isNotBlank()) put("album", album)
        if (year.isNotBlank()) put("year", year)
        if (genre.isNotBlank()) put("genre", genre)
        if (trackNumber.isNotBlank()) put("tracknumber", trackNumber)
        if (comment.isNotBlank()) put("comment", comment)
    }
}

internal fun supportsExpressiveUi(sdkInt: Int): Boolean = sdkInt >= Build.VERSION_CODES.BAKLAVA

@OptIn(ExperimentalMaterial3ExpressiveApi::class)
@Composable
private fun PlayerTheme(expressive: Boolean, content: @Composable () -> Unit) {
    if (expressive) {
        val context = LocalContext.current
        val colors = if (isSystemInDarkTheme()) dynamicDarkColorScheme(context) else dynamicLightColorScheme(context)
        MaterialExpressiveTheme(colorScheme = colors, content = content)
    } else {
        MaterialTheme(colorScheme = darkColorScheme(), content = content)
    }
}