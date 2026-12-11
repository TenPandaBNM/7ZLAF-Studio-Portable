package com.github.tenpandabnm.zlafplayer.player

import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.media.AudioManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.os.Binder
import android.os.Build
import android.os.IBinder
import android.os.Looper
import android.provider.DocumentsContract
import android.util.LruCache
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
import com.github.tenpandabnm.zlafplayer.decoder.ArtworkDecoder
import com.github.tenpandabnm.zlafplayer.decoder.DecodedAudio
import com.github.tenpandabnm.zlafplayer.decoder.SevenZlafDecoder
import com.github.tenpandabnm.zlafplayer.decoder.StandardAudioDecoder
import com.github.tenpandabnm.zlafplayer.decoder.isSevenZlafHeader
import com.github.tenpandabnm.zlafplayer.prefs.PlayerPreferences
import com.github.tenpandabnm.zlafplayer.queue.LoopMode
import com.github.tenpandabnm.zlafplayer.queue.PlayOrder
import com.github.tenpandabnm.zlafplayer.queue.ArtFileValidator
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
    val album: String = "",
    val year: String = "",
    val genre: String = "",
    val encoderGeneration: String? = null,
    val encoderBackend: String? = null,
    val encoderMode: String? = null,
    val artwork: ByteArray? = null,
    val positionFrames: Int = 0,
    val durationFrames: Int = 0,
    val sampleRate: Int = 0,
    val bitDepth: Int = 0,
    val playing: Boolean = false,
    val loading: Boolean = false,
    val currentIndex: Int = -1,
    val loopMode: LoopMode = LoopMode.OFF,
    val shuffle: Boolean = false,
    val volume: Float = 1f,
    val muted: Boolean = false,
    val eqEnabled: Boolean = false,
    val spectrumEnabled: Boolean = true,
    val taggableV5: Boolean = false,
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
    private val preferences by lazy { PlayerPreferences(this) }
    private val playOrder = PlayOrder()
    private val queue = mutableListOf<QueueItem>()
    private val prefetched = mutableMapOf<Int, DecodedAudio>()
    private data class CachedSiblingArt(val bitmap: Bitmap, val displayBytes: ByteArray)

    private val artSiblingCache = object : LruCache<String, CachedSiblingArt>(ART_SIBLING_CACHE_ENTRIES) {
        override fun sizeOf(key: String, value: CachedSiblingArt): Int = 1

        override fun entryRemoved(
            evicted: Boolean,
            key: String,
            oldValue: CachedSiblingArt,
            newValue: CachedSiblingArt?,
        ) {
            if (evicted && !oldValue.bitmap.isRecycled) oldValue.bitmap.recycle()
        }
    }

    private var session: MediaSession? = null
    private lateinit var player: ZlafPlayer
    private var listener: ((PlaybackUiState) -> Unit)? = null
    private var uiState = PlaybackUiState()
    private var loopMode: LoopMode = LoopMode.OFF
    private var shuffleEnabled = false
    private var currentAudio: DecodedAudio? = null
    private var currentDecodeJob: kotlinx.coroutines.Job? = null
    private var currentDecodeCancellation: AtomicBoolean? = null
    private var prefetchJob: Deferred<DecodedAudio>? = null
    private var prefetchIndex = -1
    private var prefetchCancellation: AtomicBoolean? = null
    private var playWhenReady = false
    private var requestedPositionFrames = 0
    private var becomingNoisyReceiver: BroadcastReceiver? = null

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

        applyPreferences()
        player = ZlafPlayer()
        session = MediaSession.Builder(this, player).build()
        addSession(requireNotNull(session))

        audioEngine.onPositionChanged = { frame, frames ->
            uiState = uiState.copy(positionFrames = frame, durationFrames = frames)
            refreshPlayer()
            publishState()
        }
        audioEngine.onCompleted = { onTrackCompleted() }
        audioEngine.onPlaybackError = { error ->
            playWhenReady = false
            uiState = uiState.copy(playing = false, loading = false, error = error.message ?: "Audio playback failed")
            refreshPlayer()
            publishState()
        }

        val receiver = object : BroadcastReceiver() {
            override fun onReceive(context: Context?, intent: Intent?) {
                if (intent?.action == AudioManager.ACTION_AUDIO_BECOMING_NOISY) setPlayWhenReady(false)
            }
        }
        registerReceiver(receiver, IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY))
        becomingNoisyReceiver = receiver
    }

    override fun onBind(intent: Intent): IBinder? =
        if (intent.action == SERVICE_INTERFACE) super.onBind(intent) else localBinder

    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaSession? = session

    override fun onDestroy() {
        becomingNoisyReceiver?.let { unregisterReceiver(it) }
        becomingNoisyReceiver = null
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

    fun applyPreferences() {
        loopMode = preferences.loopMode
        shuffleEnabled = preferences.shuffle
        audioEngine.volume = preferences.volume
        audioEngine.muted = preferences.muted
        audioEngine.eqSettings = EqSettings(preferences.eqEnabled, preferences.effectiveEqGains())
        uiState = uiState.copy(
            loopMode = loopMode,
            shuffle = shuffleEnabled,
            volume = preferences.volume,
            muted = preferences.muted,
            eqEnabled = preferences.eqEnabled,
            spectrumEnabled = preferences.spectrumEnabled,
        )
        playOrder.setShuffle(shuffleEnabled, queue.size, uiState.currentIndex)
        refreshPlayer()
        publishState()
    }

    fun setLoopMode(mode: LoopMode) {
        loopMode = mode
        preferences.loopMode = mode
        uiState = uiState.copy(loopMode = mode)
        refreshPlayer()
        publishState()
    }

    fun cycleLoopMode() = setLoopMode(loopMode.next())

    fun setShuffle(enabled: Boolean) {
        shuffleEnabled = enabled
        preferences.shuffle = enabled
        playOrder.setShuffle(enabled, queue.size, uiState.currentIndex)
        uiState = uiState.copy(shuffle = enabled)
        refreshPlayer()
        publishState()
    }

    fun setVolume(value: Float) {
        val v = value.coerceIn(0f, 1f)
        preferences.volume = v
        if (!preferences.muted) audioEngine.volume = v
        uiState = uiState.copy(volume = v)
        refreshPlayer()
        publishState()
    }

    fun setMuted(muted: Boolean) {
        preferences.muted = muted
        audioEngine.muted = muted
        uiState = uiState.copy(muted = muted)
        refreshPlayer()
        publishState()
    }

    fun toggleMute() = setMuted(!preferences.muted)

    fun setEqEnabled(enabled: Boolean) {
        preferences.eqEnabled = enabled
        audioEngine.eqSettings = EqSettings(enabled, preferences.effectiveEqGains())
        uiState = uiState.copy(eqEnabled = enabled)
        publishState()
    }

    fun setEqPreset(preset: EqPreset) {
        preferences.eqPreset = preset
        preset.gains()?.let { preferences.writeEqGains(it) }
        audioEngine.eqSettings = EqSettings(preferences.eqEnabled, preferences.effectiveEqGains())
        publishState()
    }

    fun setEqGains(gains: FloatArray) {
        preferences.eqPreset = EqPreset.CUSTOM
        preferences.writeEqGains(gains)
        audioEngine.eqSettings = EqSettings(preferences.eqEnabled, preferences.effectiveEqGains())
        publishState()
    }

    fun setSpectrumEnabled(enabled: Boolean) {
        preferences.spectrumEnabled = enabled
        uiState = uiState.copy(spectrumEnabled = enabled)
        publishState()
    }

    fun spectrumTap(): SpectrumTap = audioEngine.spectrumTap

    fun setQueue(items: List<QueueItem>) {
        queue.clear()
        queue.addAll(items)
        playOrder.setShuffle(shuffleEnabled, queue.size, uiState.currentIndex)
        if (uiState.currentIndex !in queue.indices) {
            cancelCurrentDecode()
            cancelPrefetch()
            audioEngine.stop()
            releaseCurrentAudio()
            playWhenReady = false
            uiState = uiState.copy(currentIndex = -1, taggableV5 = false)
        }
        refreshPlayer()
        publishState()
    }

    fun replaceQueueItem(index: Int, item: QueueItem) {
        if (index !in queue.indices) return
        queue[index] = item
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
            val start = playOrder.indices.firstOrNull() ?: 0
            selectTrack(start, 0)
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
        val next = playOrder.next(uiState.currentIndex, loopMode != LoopMode.OFF) ?: run {
            if (loopMode == LoopMode.OFF) {
                playWhenReady = false
                uiState = uiState.copy(playing = false)
                refreshPlayer()
                publishState()
            }
            return
        }
        selectTrack(next, 0)
    }

    fun skipPrevious() {
        val positionSeconds = if (uiState.sampleRate > 0) uiState.positionFrames / uiState.sampleRate else 0
        if (positionSeconds > 3) {
            seekToFrame(0)
            return
        }
        val prev = playOrder.previous(uiState.currentIndex, loopMode != LoopMode.OFF) ?: 0
        selectTrack(prev, 0)
    }

    private fun onTrackCompleted() {
        when (loopMode) {
            LoopMode.ONE -> seekToFrame(0)
            LoopMode.ALL -> skipNext()
            LoopMode.OFF -> {
                val next = playOrder.next(uiState.currentIndex, wrap = false)
                if (next != null) selectTrack(next, 0)
                else {
                    playWhenReady = false
                    uiState = uiState.copy(playing = false, positionFrames = uiState.durationFrames)
                    refreshPlayer()
                    publishState()
                }
            }
        }
    }

    private fun setPlayWhenReady(ready: Boolean) {
        playWhenReady = ready
        uiState = uiState.copy(playing = ready, error = null)
        if (ready) {
            val audio = currentAudio
            if (audio == null) {
                if (uiState.currentIndex in queue.indices) selectTrack(uiState.currentIndex, uiState.positionFrames)
                else if (queue.isNotEmpty()) selectTrack(playOrder.indices.firstOrNull() ?: 0, 0)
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
        playOrder.sync(queue.size, index)
        uiState = uiState.copy(
            title = item.name,
            playing = true,
            loading = true,
            currentIndex = index,
            error = null,
            taggableV5 = item.name.endsWith(".7zlaf", ignoreCase = true),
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
                val meta = metadataFrom(decoded, item, cancellation)
                uiState = uiState.copy(
                    title = meta.title,
                    artist = meta.artist,
                    album = meta.album,
                    year = meta.year,
                    genre = meta.genre,
                    encoderGeneration = meta.encoderGeneration,
                    encoderBackend = meta.encoderBackend,
                    encoderMode = meta.encoderMode,
                    artwork = meta.artwork,
                    positionFrames = requestedPositionFrames,
                    durationFrames = decoded.numFrames,
                    sampleRate = decoded.sampleRate,
                    bitDepth = decoded.sampleWidth * 8,
                    playing = playWhenReady,
                    loading = false,
                    currentIndex = index,
                    taggableV5 = meta.taggableV5,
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

    private data class TrackMeta(
        val title: String,
        val artist: String,
        val album: String,
        val year: String,
        val genre: String,
        val encoderGeneration: String?,
        val encoderBackend: String?,
        val encoderMode: String?,
        val artwork: ByteArray?,
        val taggableV5: Boolean,
    )

    private suspend fun metadataFrom(
        decoded: DecodedAudio,
        item: QueueItem,
        cancellation: AtomicBoolean,
    ): TrackMeta {
        val tags = decoded.metadata["tags"] as? Map<*, *>
        fun tag(key: String) = tags?.get(key)?.toString().orEmpty()
        val title = tag("title").ifBlank { item.name }
        val art = (decoded.metadata["art_bytes"] as? ByteArray)?.takeIf { it.isNotEmpty() }
            ?: resolveArtFileFromTags(tag("art_file"), item, cancellation)
            ?: item.artworkUri?.let { uri ->
                try {
                    if (cancellation.get()) return@let null
                    readArtworkPayload(uri, cancellation, item.name)
                } catch (error: IOException) {
                    Log.w(TAG, "Unable to read folder artwork", error)
                    null
                } catch (error: SecurityException) {
                    Log.w(TAG, "Unable to access folder artwork", error)
                    null
                }
            }
        val version = (decoded.metadata["version"] as? Int) ?: 0
        return TrackMeta(
            title = title,
            artist = tag("artist"),
            album = tag("album"),
            year = tag("year").ifBlank { tag("date").take(4) },
            genre = tag("genre"),
            encoderGeneration = decoded.metadata["encoder_generation"]?.toString(),
            encoderBackend = decoded.metadata["encoder_backend"]?.toString(),
            encoderMode = decoded.metadata["encoder_mode"]?.toString(),
            artwork = art,
            taggableV5 = version == 5 || item.name.endsWith(".7zlaf", ignoreCase = true),
        )
    }

    fun reloadCurrentTrack(positionFrames: Int = uiState.positionFrames) {
        if (uiState.currentIndex in queue.indices) selectTrack(uiState.currentIndex, positionFrames)
    }

    private fun startPrefetch() {
        if (!playWhenReady || queue.size < 2 || uiState.currentIndex !in queue.indices) return
        val nextIndex = playOrder.peekNext(uiState.currentIndex, wrap = loopMode != LoopMode.OFF)
            ?: return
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
            item.uri.scheme == "android.resource" || hasSevenZlafHeader(item.uri)
        ) {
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
            if (!file.delete() && file.exists()) Log.w(TAG, "Unable to remove cached audio")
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

    private suspend fun resolveArtFileFromTags(
        artFile: String,
        item: QueueItem,
        cancellation: AtomicBoolean,
    ): ByteArray? {
        val basename = artFile.trim()
        if (basename.isEmpty() || !ArtFileValidator.isValidBasename(basename)) return null
        val treeUri = item.treeUri ?: return null
        val parentDocumentId = item.parentDocumentId ?: return null
        val cacheKey = "$parentDocumentId\u0000$basename"
        artSiblingCache.get(cacheKey)?.let { return it.displayBytes }
        try {
            if (cancellation.get()) return null
            val childId = findChildDocumentId(treeUri, parentDocumentId, basename) ?: return null
            val childUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId)
            val raw = readDocumentBounded(childUri, MAX_SIDECAR_ART_BYTES, cancellation)
            val displayBytes = decodeArtFilePayload(basename, raw)
            val bitmap = BitmapFactory.decodeByteArray(displayBytes, 0, displayBytes.size) ?: return displayBytes
            artSiblingCache.put(cacheKey, CachedSiblingArt(bitmap, displayBytes))
            return displayBytes
        } catch (error: SecurityException) {
            Log.w(TAG, "Unable to access art_file sibling (missing folder tree permission?)", error)
            return null
        } catch (error: IOException) {
            Log.w(TAG, "Unable to read art_file sibling", error)
            return null
        }
    }

    private fun findChildDocumentId(treeUri: Uri, parentDocumentId: String, basename: String): String? {
        val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocumentId)
        val cursor = contentResolver.query(
            childrenUri,
            arrayOf(
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            ),
            null,
            null,
            null,
        ) ?: return null
        cursor.use {
            while (it.moveToNext()) {
                val name = it.getString(1) ?: continue
                if (name.equals(basename, ignoreCase = true)) return it.getString(0)
            }
        }
        return null
    }

    private suspend fun readArtworkPayload(uri: Uri, cancellation: AtomicBoolean, hintName: String): ByteArray {
        val raw = readDocumentBounded(uri, MAX_SIDECAR_ART_BYTES, cancellation)
        return decodeArtFilePayload(hintName, raw)
    }

    private fun decodeArtFilePayload(hintName: String, raw: ByteArray): ByteArray =
        if (is7zartPayload(raw) || hintName.endsWith(".7zart", ignoreCase = true)) {
            ArtworkDecoder.decompressArtwork(raw)
        } else {
            raw
        }

    private fun is7zartPayload(data: ByteArray): Boolean =
        data.size >= 5 &&
            data[0] == 0x37.toByte() &&
            data[1] == 0x5A.toByte() &&
            data[2] == 0x41.toByte() &&
            data[3] == 0x52.toByte() &&
            data[4] == 0x54.toByte()

    private suspend fun readDocumentBounded(uri: Uri, maxBytes: Int, cancellation: AtomicBoolean): ByteArray {
        val resolver = contentResolver
        return withContext(Dispatchers.IO) {
            val input = resolver.openInputStream(uri) ?: throw IOException("Cannot open selected document")
            input.use { stream ->
                val output = ByteArrayOutputStream()
                val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
                var total = 0
                while (true) {
                    currentCoroutineContext().ensureActive()
                    if (cancellation.get()) throw IOException("Cancelled")
                    val count = stream.read(buffer)
                    if (count < 0) break
                    total += count
                    if (total > maxBytes) throw IOException("Artwork file exceeds size limit")
                    output.write(buffer, 0, count)
                }
                output.toByteArray()
            }
        }
    }

    suspend fun readDocument(uri: Uri): ByteArray {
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
                    .setAlbumTitle(if (index == uiState.currentIndex) uiState.album else null)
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
            val commands = Player.Commands.Builder()
                .add(Player.COMMAND_PLAY_PAUSE)
                .add(Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM)
                .add(Player.COMMAND_SEEK_TO_NEXT)
                .add(Player.COMMAND_SEEK_TO_PREVIOUS)
                .add(Player.COMMAND_SET_REPEAT_MODE)
                .add(Player.COMMAND_SET_SHUFFLE_MODE)
                .add(Player.COMMAND_SET_VOLUME)
                .build()
            val positionMs = if (uiState.sampleRate > 0) {
                uiState.positionFrames * 1_000L / uiState.sampleRate
            } else {
                0L
            }
            return State.Builder()
                .setAvailableCommands(commands)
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
                .setRepeatMode(loopMode.repeatMode)
                .setShuffleModeEnabled(shuffleEnabled)
                .setVolume(if (preferences.muted) 0f else preferences.volume)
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

        override fun handleSetRepeatMode(repeatMode: Int): ListenableFuture<*> {
            setLoopMode(LoopMode.fromRepeatMode(repeatMode))
            return Futures.immediateVoidFuture()
        }

        override fun handleSetShuffleModeEnabled(shuffleModeEnabled: Boolean): ListenableFuture<*> {
            setShuffle(shuffleModeEnabled)
            return Futures.immediateVoidFuture()
        }

        override fun handleSetVolume(volume: Float): ListenableFuture<*> {
            setVolume(volume)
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
        private const val TAG = "ZlafMediaSessionService"
        private const val NOTIFICATION_CHANNEL_ID = "7zlaf_playback"
        private const val ART_SIBLING_CACHE_ENTRIES = 8
        private const val MAX_SIDECAR_ART_BYTES = 32 * 1024 * 1024
    }
}