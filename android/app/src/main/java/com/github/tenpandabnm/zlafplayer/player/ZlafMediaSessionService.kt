package com.github.tenpandabnm.zlafplayer.player

import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Intent
import android.net.Uri
import android.os.Binder
import android.os.Build
import android.os.IBinder
import android.os.Looper
import android.util.Log
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.Player
import androidx.media3.common.SimpleBasePlayer
import androidx.media3.session.DefaultMediaNotificationProvider
import androidx.media3.session.MediaSession
import androidx.media3.session.MediaSessionService
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture
import com.github.tenpandabnm.zlafplayer.R
import com.github.tenpandabnm.zlafplayer.decoder.DecodedAudio
import com.github.tenpandabnm.zlafplayer.decoder.SevenZlafDecoder
import com.github.tenpandabnm.zlafplayer.decoder.StandardAudioDecoder
import com.github.tenpandabnm.zlafplayer.decoder.isSevenZlafHeader
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Deferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.cancel
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.util.concurrent.atomic.AtomicBoolean

data class PlaybackUiState(
    val title: String = "",
    val artist: String = "",
    val artwork: ByteArray? = null,
    val positionFrames: Int = 0,
    val durationFrames: Int = 0,
    val sampleRate: Int = 0,
    val bitDepth: Int = 0,
    val playing: Boolean = false,
    val loading: Boolean = false,
    val currentIndex: Int = -1,
    val error: String? = null,
)

class ZlafMediaSessionService : MediaSessionService() {
    inner class LocalBinder : Binder() {
        val service: ZlafMediaSessionService
            get() = this@ZlafMediaSessionService
    }

    private val localBinder = LocalBinder()
    private val serviceScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val audioEngine = AudioEngine()
    private val standardAudioDecoder by lazy { StandardAudioDecoder(this) }
    private val queue = mutableListOf<QueueItem>()
    private val prefetched = mutableMapOf<Int, DecodedAudio>()

    private var session: MediaSession? = null
    private lateinit var player: ZlafPlayer
    private var listener: ((PlaybackUiState) -> Unit)? = null
    private var uiState = PlaybackUiState()
    private var currentAudio: DecodedAudio? = null
    private var currentDecodeJob: kotlinx.coroutines.Job? = null
    private var currentDecodeCancellation: AtomicBoolean? = null
    private var prefetchJob: Deferred<DecodedAudio>? = null
    private var prefetchIndex = -1
    private var prefetchCancellation: AtomicBoolean? = null
    private var playWhenReady = false
    private var requestedPositionFrames = 0

    override fun onCreate() {
        super.onCreate()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            getSystemService(NotificationManager::class.java).createNotificationChannel(
                NotificationChannel(
                    NOTIFICATION_CHANNEL_ID,
                    getString(R.string.playback_notification_channel),
                    NotificationManager.IMPORTANCE_LOW,
                ),
            )
        }
        val notificationProvider = DefaultMediaNotificationProvider.Builder(this)
            .setChannelId(NOTIFICATION_CHANNEL_ID)
            .setChannelName(R.string.playback_notification_channel)
            .build()
            .apply { setSmallIcon(R.drawable.ic_notification) }
        setMediaNotificationProvider(notificationProvider)

        player = ZlafPlayer()
        session = MediaSession.Builder(this, player).build()
        addSession(requireNotNull(session))
        audioEngine.onPositionChanged = { frame, frames ->
            uiState = uiState.copy(positionFrames = frame, durationFrames = frames)
            refreshPlayer()
            publishState()
        }
        audioEngine.onCompleted = { skipNext() }
        audioEngine.onPlaybackError = { error ->
            playWhenReady = false
            uiState = uiState.copy(playing = false, loading = false, error = error.message ?: "Audio playback failed")
            refreshPlayer()
            publishState()
        }
    }

    override fun onBind(intent: Intent): IBinder? =
        if (intent.action == SERVICE_INTERFACE) super.onBind(intent) else localBinder

    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaSession? = session

    override fun onDestroy() {
        cancelCurrentDecode()
        cancelPrefetch()
        audioEngine.release()
        releaseCurrentAudio()
        serviceScope.cancel()
        session?.release()
        session = null
        super.onDestroy()
    }

    fun setStateListener(listener: ((PlaybackUiState) -> Unit)?) {
        this.listener = listener
        listener?.invoke(uiState)
    }

    fun setQueue(items: List<QueueItem>) {
        queue.clear()
        queue.addAll(items)
        if (uiState.currentIndex !in queue.indices) {
            cancelCurrentDecode()
            cancelPrefetch()
            audioEngine.stop()
            releaseCurrentAudio()
            playWhenReady = false
            uiState = PlaybackUiState(currentIndex = -1)
        }
        refreshPlayer()
        publishState()
    }

    fun playAt(index: Int) {
        if (index !in queue.indices) return
        if (index == uiState.currentIndex && currentAudio != null) {
            setPlayWhenReady(true)
            return
        }
        selectTrack(index, 0)
    }

    fun togglePlayback() {
        if (playWhenReady) {
            setPlayWhenReady(false)
        } else if (currentAudio != null) {
            setPlayWhenReady(true)
        } else if (uiState.currentIndex in queue.indices) {
            selectTrack(uiState.currentIndex, uiState.positionFrames)
        } else if (queue.isNotEmpty()) {
            selectTrack(0, 0)
        }
    }

    fun seekToFrame(frame: Int) {
        val audio = currentAudio ?: return
        val target = frame.coerceIn(0, audio.numFrames)
        requestedPositionFrames = target
        uiState = uiState.copy(positionFrames = target)
        if (playWhenReady) {
            try {
                audioEngine.play(audio, target)
            } catch (error: Exception) {
                playWhenReady = false
                uiState = uiState.copy(playing = false, error = error.message ?: "Unable to seek")
            }
        }
        refreshPlayer()
        publishState()
    }

    fun skipNext() {
        if (queue.isNotEmpty()) selectTrack((uiState.currentIndex + 1).mod(queue.size), 0)
    }

    fun skipPrevious() {
        if (queue.isNotEmpty()) selectTrack((uiState.currentIndex - 1).mod(queue.size), 0)
    }

    private fun setPlayWhenReady(ready: Boolean) {
        playWhenReady = ready
        uiState = uiState.copy(playing = ready, error = null)
        if (ready) {
            val audio = currentAudio
            if (audio == null) {
                if (uiState.currentIndex in queue.indices) selectTrack(uiState.currentIndex, uiState.positionFrames)
                else if (queue.isNotEmpty()) selectTrack(0, 0)
            } else {
                audioEngine.resume()
                startPrefetch()
            }
        } else {
            audioEngine.pause()
        }
        refreshPlayer()
        publishState()
    }

    private fun selectTrack(index: Int, startFrame: Int) {
        if (index !in queue.indices) return
        val item = queue[index]
        val pendingPrefetch = prefetchJob.takeIf { prefetchIndex == index }
        if (pendingPrefetch == null) cancelPrefetch()
        cancelCurrentDecode()
        audioEngine.stop()
        releaseCurrentAudio()
        playWhenReady = true
        requestedPositionFrames = startFrame
        uiState = PlaybackUiState(
            title = item.name,
            playing = true,
            loading = true,
            currentIndex = index,
            error = null,
        )
        refreshPlayer()
        publishState()

        val cancellation = AtomicBoolean(false)
        currentDecodeCancellation = cancellation
        currentDecodeJob = serviceScope.launch {
            try {
                val decoded = prefetched.remove(index)
                    ?: pendingPrefetch?.await()
                    ?: withContext(Dispatchers.IO) {
                        decodeAudio(item, cancellation)
                    }
                if (cancellation.get() || uiState.currentIndex != index) {
                    releaseAudioFile(decoded)
                    return@launch
                }
                currentAudio = decoded
                requestedPositionFrames = startFrame.coerceIn(0, decoded.numFrames)
                val tags = decoded.metadata["tags"] as? Map<*, *>
                val title = tags?.get("title")?.toString()?.takeIf(String::isNotBlank) ?: item.name
                val artist = tags?.get("artist")?.toString().orEmpty()
                val art = (decoded.metadata["art_bytes"] as? ByteArray)?.takeIf { it.isNotEmpty() }
                    ?: item.artworkUri?.let { uri ->
                        try {
                            readDocument(uri)
                        } catch (error: IOException) {
                            Log.w("ZlafMediaSessionService", "Unable to read folder artwork", error)
                            null
                        } catch (error: SecurityException) {
                            Log.w("ZlafMediaSessionService", "Unable to access folder artwork", error)
                            null
                        }
                    }
                uiState = PlaybackUiState(
                    title = title,
                    artist = artist,
                    artwork = art,
                    positionFrames = requestedPositionFrames,
                    durationFrames = decoded.numFrames,
                    sampleRate = decoded.sampleRate,
                    bitDepth = decoded.sampleWidth * 8,
                    playing = playWhenReady,
                    loading = false,
                    currentIndex = index,
                )
                if (playWhenReady) audioEngine.play(decoded, requestedPositionFrames)
                refreshPlayer()
                publishState()
                startPrefetch()
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                if (cancellation.get() || uiState.currentIndex != index) return@launch
                playWhenReady = false
                uiState = uiState.copy(
                    playing = false,
                    loading = false,
                    error = error.message ?: "Unable to decode ${item.name}",
                )
                refreshPlayer()
                publishState()
            } finally {
                if (currentDecodeCancellation === cancellation) {
                    currentDecodeCancellation = null
                    currentDecodeJob = null
                }
                if (prefetchIndex == index) {
                    prefetchJob = null
                    prefetchIndex = -1
                    prefetchCancellation = null
                }
            }
        }
        currentDecodeJob?.invokeOnCompletion { error ->
            if (error is CancellationException) cancellation.set(true)
        }
    }

    private fun startPrefetch() {
        if (!playWhenReady || queue.size < 2 || uiState.currentIndex !in queue.indices) return
        val nextIndex = (uiState.currentIndex + 1) % queue.size
        if (nextIndex == prefetchIndex || nextIndex in prefetched) return
        cancelPrefetch()
        val item = queue[nextIndex]
        if (!item.name.endsWith(".7zlaf", ignoreCase = true) && item.uri.scheme != "android.resource") return
        val cancellation = AtomicBoolean(false)
        prefetchIndex = nextIndex
        prefetchCancellation = cancellation
        prefetchJob = serviceScope.async(Dispatchers.IO) {
            decodeAudio(item, cancellation)
        }
    }

    private suspend fun decodeAudio(item: QueueItem, cancellation: AtomicBoolean): DecodedAudio =
        if (item.name.endsWith(".7zlaf", ignoreCase = true) ||
            item.uri.scheme == "android.resource" || hasSevenZlafHeader(item.uri)) {
            SevenZlafDecoder.decode(readDocument(item.uri), cancellation)
        } else {
            standardAudioDecoder.decode(item.uri)
        }

    private suspend fun hasSevenZlafHeader(uri: Uri): Boolean {
        val input = contentResolver.openInputStream(uri) ?: throw IOException("Cannot open selected document")
        return input.use { stream ->
            val header = ByteArray(5)
            var offset = 0
            while (offset < header.size) {
                currentCoroutineContext().ensureActive()
                val count = stream.read(header, offset, header.size - offset)
                if (count < 0) break
                offset += count
            }
            offset == header.size && isSevenZlafHeader(header)
        }
    }

    private fun cancelCurrentDecode() {
        currentDecodeCancellation?.set(true)
        currentDecodeJob?.cancel()
        currentDecodeCancellation = null
        currentDecodeJob = null
    }

    private fun releaseCurrentAudio() {
        currentAudio?.let(::releaseAudioFile)
        currentAudio = null
    }

    private fun releaseAudioFile(audio: DecodedAudio) {
        audio.pcmFile?.let { file ->
            if (!file.delete() && file.exists()) Log.w("ZlafMediaSessionService", "Unable to remove cached audio")
        }
    }

    private fun cancelPrefetch() {
        prefetchCancellation?.set(true)
        prefetchJob?.cancel()
        prefetchCancellation = null
        prefetchJob = null
        prefetchIndex = -1
        prefetched.clear()
    }

    private suspend fun readDocument(uri: Uri): ByteArray {
        val resolver = contentResolver
        return withContext(Dispatchers.IO) {
            val input = resolver.openInputStream(uri) ?: throw IOException("Cannot open selected document")
            input.use { stream ->
                val output = ByteArrayOutputStream()
                val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
                while (true) {
                    currentCoroutineContext().ensureActive()
                    val count = stream.read(buffer)
                    if (count < 0) break
                    output.write(buffer, 0, count)
                }
                output.toByteArray()
            }
        }
    }

    private fun refreshPlayer() {
        if (::player.isInitialized) player.refresh()
    }

    private fun publishState() {
        listener?.invoke(uiState)
    }

    private inner class ZlafPlayer : SimpleBasePlayer(Looper.getMainLooper()) {
        override fun getState(): State {
            val tracks = queue.mapIndexed { index, item ->
                val metadata = MediaMetadata.Builder()
                    .setTitle(if (index == uiState.currentIndex) uiState.title else item.name)
                    .setArtist(if (index == uiState.currentIndex) uiState.artist else null)
                    .apply {
                        if (index == uiState.currentIndex) {
                            uiState.artwork?.let { setArtworkData(it, MediaMetadata.PICTURE_TYPE_FRONT_COVER) }
                        }
                    }
                    .build()
                val durationUs = if (index == uiState.currentIndex && uiState.sampleRate > 0) {
                    uiState.durationFrames * 1_000_000L / uiState.sampleRate
                } else {
                    C.TIME_UNSET
                }
                val mediaItem = MediaItem.Builder()
                    .setUri(item.uri)
                    .setMediaMetadata(metadata)
                    .build()
                SimpleBasePlayer.MediaItemData.Builder("$index:${item.uri}")
                    .setMediaItem(mediaItem)
                    .setMediaMetadata(metadata)
                    .setIsSeekable(index == uiState.currentIndex && currentAudio != null)
                    .setDurationUs(durationUs)
                    .build()
            }
            val availableCommands = Player.Commands.Builder().addAllCommands().build()
            val positionMs = if (uiState.sampleRate > 0) {
                uiState.positionFrames * 1_000L / uiState.sampleRate
            } else {
                0L
            }
            return State.Builder()
                .setAvailableCommands(availableCommands)
                .setPlayWhenReady(
                    this@ZlafMediaSessionService.playWhenReady,
                    Player.PLAY_WHEN_READY_CHANGE_REASON_USER_REQUEST,
                )
                .setPlaybackState(
                    when {
                        uiState.loading -> Player.STATE_BUFFERING
                        queue.isEmpty() -> Player.STATE_IDLE
                        uiState.durationFrames > 0 &&
                            uiState.positionFrames >= uiState.durationFrames &&
                            !this@ZlafMediaSessionService.playWhenReady -> Player.STATE_ENDED
                        else -> Player.STATE_READY
                    },
                )
                .setIsLoading(uiState.loading)
                .setPlaylist(tracks)
                .setCurrentMediaItemIndex(uiState.currentIndex)
                .setContentPositionMs(positionMs)
                .build()
        }

        override fun handleSetPlayWhenReady(playWhenReady: Boolean): ListenableFuture<*> {
            this@ZlafMediaSessionService.setPlayWhenReady(playWhenReady)
            return Futures.immediateVoidFuture()
        }

        override fun handlePrepare(): ListenableFuture<*> {
            if (uiState.currentIndex in queue.indices && currentAudio == null) {
                selectTrack(uiState.currentIndex, uiState.positionFrames)
            }
            return Futures.immediateVoidFuture()
        }

        override fun handleStop(): ListenableFuture<*> {
            this@ZlafMediaSessionService.setPlayWhenReady(false)
            audioEngine.stop()
            return Futures.immediateVoidFuture()
        }

        override fun handleSeek(mediaItemIndex: Int, positionMs: Long, seekCommand: Int): ListenableFuture<*> {
            if (mediaItemIndex != uiState.currentIndex && mediaItemIndex in queue.indices) {
                selectTrack(mediaItemIndex, 0)
            } else if (uiState.sampleRate > 0) {
                seekToFrame((positionMs * uiState.sampleRate / 1_000L).toInt())
            }
            return Futures.immediateVoidFuture()
        }

        override fun handleSetMediaItems(
            mediaItems: List<MediaItem>,
            startIndex: Int,
            startPositionMs: Long,
        ): ListenableFuture<*> {
            val items = mediaItems.mapNotNull { mediaItem ->
                val uri = mediaItem.localConfiguration?.uri ?: return@mapNotNull null
                val name = mediaItem.mediaMetadata.title?.toString()
                    ?.takeIf(String::isNotBlank)
                    ?: uri.lastPathSegment?.substringAfterLast('/')?.takeIf(String::isNotBlank)
                    ?: "Track"
                QueueItem(uri, name)
            }
            setQueue(items)
            if (items.isNotEmpty()) {
                val index = startIndex.takeIf { it in items.indices } ?: 0
                val startFrame = if (startPositionMs > 0 && uiState.sampleRate > 0) {
                    (startPositionMs * uiState.sampleRate / 1_000L).toInt()
                } else {
                    0
                }
                selectTrack(index, startFrame)
            }
            return Futures.immediateVoidFuture()
        }

        fun refresh() = invalidateState()
    }

    companion object {
        private const val NOTIFICATION_CHANNEL_ID = "7zlaf_playback"
    }
}
