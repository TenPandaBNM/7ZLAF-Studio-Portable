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
import com.github.tenpandabnm.zlafplayer.player.PlaybackUiState
import com.github.tenpandabnm.zlafplayer.decoder.isSupportedAudioFile
import com.github.tenpandabnm.zlafplayer.player.ZlafMediaSessionService
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import com.github.tenpandabnm.zlafplayer.queue.QueueStore
import com.github.tenpandabnm.zlafplayer.queue.FolderFile
import com.github.tenpandabnm.zlafplayer.queue.findFolderArtwork
import com.github.tenpandabnm.zlafplayer.ui.PlayerScreen
import java.io.IOException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class MainActivity : ComponentActivity() {
    private lateinit var queueStore: QueueStore
    private val queue = mutableStateListOf<QueueItem>()
    private var playback by mutableStateOf(PlaybackUiState())
    private var expressivePreference by mutableStateOf(true)
    private var playerService: ZlafMediaSessionService? = null
    private var bound = false

    private val notificationPermission =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { }

    private val serviceConnection = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName, binder: IBinder) {
            val service = (binder as ZlafMediaSessionService.LocalBinder).service
            playerService = service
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
            appendToQueue(readable.map { QueueItem(it, getName(it)) })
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

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val appearancePreferences = getSharedPreferences("appearance", MODE_PRIVATE)
        expressivePreference = appearancePreferences.getBoolean("expressive", true)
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
            val expressiveEnabled = expressiveSupported && expressivePreference
            val lightSystemBars = expressiveEnabled && !isSystemInDarkTheme()
            var showAbout by remember { mutableStateOf(false) }
            SideEffect {
                WindowCompat.getInsetsController(window, window.decorView).isAppearanceLightStatusBars = lightSystemBars
            }
            PlayerTheme(expressiveEnabled) {
                Surface(Modifier.fillMaxSize()) {
                    PlayerScreen(
                        queue = queue,
                        title = playback.title,
                        artist = playback.artist,
                        artwork = playback.artwork,
                        position = playback.positionFrames,
                        duration = playback.durationFrames,
                        sampleRate = playback.sampleRate,
                        bitDepth = playback.bitDepth,
                        playing = playback.playing,
                        decoding = playback.loading,
                        currentIndex = playback.currentIndex,
                        error = playback.error,
                        expressiveEnabled = expressiveEnabled,
                        expressiveSupported = expressiveSupported,
                        showAbout = showAbout,
                        onAboutChange = { showAbout = it },
                        onExpressiveChange = {
                            expressivePreference = it
                            appearancePreferences.edit().putBoolean("expressive", it).apply()
                        },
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
                )
            }
        }
        return result
    }

    private fun showError(message: String) {
        Toast.makeText(this, message, Toast.LENGTH_LONG).show()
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
