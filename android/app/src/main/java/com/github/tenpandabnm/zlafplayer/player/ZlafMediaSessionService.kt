package com.github.tenpandabnm.zlafplayer.player

import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.media.AudioManager
import android.net.Uri
import android.os.Binder
import android.os.Build
import android.os.IBinder
import android.os.Looper
import android.os.Parcel
import android.os.ParcelFileDescriptor
import android.os.Process
import android.provider.DocumentsContract
import android.util.LruCache
import android.util.Log
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.Player
import androidx.media3.common.SimpleBasePlayer
import androidx.media3.session.DefaultMediaNotificationProvider
import androidx.media3.session.LibraryResult
import androidx.media3.session.MediaLibraryService
import androidx.media3.session.MediaSession
import androidx.media3.session.SessionError
import com.google.common.collect.ImmutableList
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture
import com.github.tenpandabnm.zlafplayer.MainActivity
import com.github.tenpandabnm.zlafplayer.R
import com.github.tenpandabnm.zlafplayer.decoder.AlbumManifestParser
import com.github.tenpandabnm.zlafplayer.decoder.ArtworkDecoder
import com.github.tenpandabnm.zlafplayer.decoder.DecodeCancelled
import com.github.tenpandabnm.zlafplayer.decoder.DecodeOutOfMemory
import com.github.tenpandabnm.zlafplayer.decoder.DecodedAudio
import com.github.tenpandabnm.zlafplayer.decoder.HardwareCapabilities
import com.github.tenpandabnm.zlafplayer.decoder.SevenZlafDecoder
import com.github.tenpandabnm.zlafplayer.decoder.StandardAudioDecoder
import com.github.tenpandabnm.zlafplayer.decoder.isSevenZlafHeader
import com.github.tenpandabnm.zlafplayer.decoder.isSupportedAudioFile
import com.github.tenpandabnm.zlafplayer.prefs.PlayerPreferences
import com.github.tenpandabnm.zlafplayer.queue.LoopMode
import com.github.tenpandabnm.zlafplayer.queue.PlayOrder
import com.github.tenpandabnm.zlafplayer.queue.ArtFileValidator
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import com.github.tenpandabnm.zlafplayer.queue.QueueStore
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineExceptionHandler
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
import java.io.BufferedOutputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Immutable snapshot of playback transport state, active track metadata, DSP/ReplayGain
 * configuration, and error state emitted to bound UI observers on the main thread.
 *
 * @property title Display title for the active track (falls back to the queue item name when
 *   no embedded title tag is present).
 * @property rawTitle Raw embedded `title` tag, or empty if untagged.
 * @property artist Track artist tag, or empty if unavailable.
 * @property album Album title tag, or empty if unavailable.
 * @property year Four-digit release year derived from `year` or `date` tags.
 * @property genre Genre tag, or empty if unavailable.
 * @property trackNumber Track number tag (from `tracknumber` or `track`), or empty if unavailable.
 * @property comment Free-form comment tag.
 * @property hasEmbeddedArtwork `true` when embedded or cached display artwork is present for the track.
 * @property encoderGeneration 7ZLAF encoder generation identifier reported in container metadata, if any.
 * @property encoderBackend 7ZLAF encoder backend identifier reported in container metadata, if any.
 * @property encoderMode 7ZLAF encoder mode reported in container metadata, if any.
 * @property artwork Compacted image bytes suitable for in-app display, or `null` when unavailable.
 * @property positionFrames Current playback position in PCM frames.
 * @property durationFrames Total track duration in PCM frames.
 * @property sampleRate Active audio sample rate in Hz, or `0` when no track is loaded.
 * @property bitDepth Active PCM sample bit depth (bits per sample), or `0` when no track is loaded.
 * @property playing `true` while playback is active or loading to play.
 * @property loading `true` while the selected track is being decoded before playback starts.
 * @property currentIndex 0-based index of the active track in the playback queue, or `-1` if none.
 * @property loopMode Active repeat behavior across single tracks or the queue.
 * @property shuffle `true` when shuffled playback ordering is active.
 * @property volume Linear software volume multiplier in `[0f, 1f]`.
 * @property muted `true` when playback output is muted without altering [volume].
 * @property eqEnabled `true` when the parametric equalizer is active.
 * @property spectrumEnabled `true` when real-time spectrum analysis capture is enabled.
 * @property replayGainMode Active ReplayGain loudness normalization mode.
 * @property replayGainPreventClipping `true` to cap ReplayGain amplification using peak metadata.
 * @property activeReplayGainDb Applied ReplayGain adjustment in dB for the active track, or `null`
 *   when ReplayGain is disabled or no loudness tags are available.
 * @property dspBypass `true` when EQ and ReplayGain processing are bypassed on the shared `AudioTrack`.
 * @property taggableV5 `true` when the active track is a 7ZLAF v5 file eligible for in-place tag editing.
 * @property error User-facing error message from the last failed decode, seek, or playback operation,
 *   or `null` when no error is active.
 */
data class PlaybackUiState(
    val title: String = "",
    val rawTitle: String = "",
    val artist: String = "",
    val album: String = "",
    val year: String = "",
    val genre: String = "",
    val trackNumber: String = "",
    val comment: String = "",
    val hasEmbeddedArtwork: Boolean = false,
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
    val replayGainMode: ReplayGainMode = ReplayGainMode.OFF,
    val replayGainPreventClipping: Boolean = true,
    val activeReplayGainDb: Double? = null,
    val dspBypass: Boolean = false,
    val taggableV5: Boolean = false,
    val error: String? = null,
)

/**
 * Foreground-capable Media3 [MediaLibraryService] that coordinates audio playback, progressive
 * 7ZLAF and standard audio decoding, gapless next-track prefetching, artwork extraction/caching,
 * system media notifications, audio-focus/becoming-noisy handling, and Android Auto browse/search
 * integration.
 *
 * Service state, queue mutations, and Media3 callbacks execute on the main thread
 * (`Dispatchers.Main.immediate` / `Looper.getMainLooper()`), while audio decoding and SAF/file I/O
 * run on `Dispatchers.IO` and artwork compaction runs on `Dispatchers.Default`.
 */
class ZlafMediaSessionService : MediaLibraryService() {
    /**
     * In-process [Binder] exposing direct access to [ZlafMediaSessionService] for local UI
     * components while rejecting calls from foreign UIDs.
     */
    inner class LocalBinder : Binder() {
        /**
         * Returns the hosting [ZlafMediaSessionService] instance.
         *
         * @throws IllegalStateException if invoked by a caller whose UID does not match
         *   [Process.myUid].
         */
        val service: ZlafMediaSessionService
            get() {
                check(getCallingUid() == Process.myUid()) {
                    "LocalBinder is restricted to in-process callers"
                }
                return this@ZlafMediaSessionService
            }

        /** Rejects binder transactions from non-local UIDs before delegating to [Binder.onTransact]. */
        override fun onTransact(code: Int, data: Parcel, reply: Parcel?, flags: Int): Boolean {
            if (getCallingUid() != Process.myUid()) return false
            return super.onTransact(code, data, reply, flags)
        }
    }

    private val localBinder = LocalBinder()
    private val serviceExceptionHandler = CoroutineExceptionHandler { _, throwable ->
        Log.e(TAG, "Unhandled service coroutine error", throwable)
    }
    private val serviceScope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate + serviceExceptionHandler)
    private val audioEngine = AudioEngine()
    private val standardAudioDecoder by lazy { StandardAudioDecoder(this) }
    private val preferences by lazy { PlayerPreferences(this) }
    private val playOrder = PlayOrder()
    private val queue = mutableListOf<QueueItem>()

    private val artSiblingCache = object : LruCache<String, ByteArray>(ART_SIBLING_CACHE_MAX_BYTES) {
        override fun sizeOf(key: String, value: ByteArray): Int = value.size.coerceAtLeast(1)
    }
    private val v6ArtworkCache = object : LruCache<String, CompactedArtwork>(V6_ART_CACHE_MAX_BYTES) {
        override fun sizeOf(key: String, value: CompactedArtwork): Int {
            val total = (value.displayBytes?.size ?: 0) + (value.mediaSessionBytes?.size ?: 0)
            return total.coerceAtLeast(1)
        }
    }

    /**
     * Prefetched next track whose PCM data, metadata, and ReplayGain values are ready for
     * immediate handoff when gapless [AudioEngine] enqueueing was not possible (for example,
     * during tail-draining).
     */
    private data class PreparedTrack(
        val index: Int,
        val audio: DecodedAudio,
        val meta: TrackMeta,
        val rgDb: Double?,
        val rgLinear: Float,
    )

    private var session: MediaLibrarySession? = null
    private lateinit var player: ZlafPlayer
    private var listener: ((PlaybackUiState) -> Unit)? = null

    /**
     * Optional main-thread callback invoked when decoding a track fills in previously missing
     * metadata (sample rate, duration, title, artist, album) on a queued [QueueItem], passing
     * the 0-based queue index and updated item so callers can persist the enrichment.
     */
    var onQueueItemEnriched: ((Int, QueueItem) -> Unit)? = null
    private var uiState = PlaybackUiState()
    private var activeNotificationArtwork: ByteArray? = null
    private var loopMode: LoopMode = LoopMode.OFF
    private var shuffleEnabled = false
    private var currentAudio: DecodedAudio? = null
    private var currentDecodeJob: kotlinx.coroutines.Job? = null
    private var currentDecodeCancellation: AtomicBoolean? = null
    private var prefetchJob: Deferred<DecodedAudio>? = null
    private var prefetchIndex = -1
    private var prefetchCancellation: AtomicBoolean? = null
    private var preparedPrefetch: PreparedTrack? = null
    private var gaplessEnqueuedIndex = -1
    private var gaplessEnqueuedAudio: DecodedAudio? = null
    private var playWhenReady = false
    private var pausedSeekPending = false
    private var requestedPositionFrames = 0
    private var verifyV6ChunkCrcs: Boolean = true
    private var becomingNoisyReceiver: BroadcastReceiver? = null

    /**
     * Initializes the low-importance playback notification channel and Media3 notification
     * provider, applies persisted audio/DSP preferences, hydrates the persisted queue if empty,
     * creates the [MediaLibrarySession] backed by [ZlafPlayer], wires [AudioEngine] focus/progress/
     * completion/error callbacks, and registers the `ACTION_AUDIO_BECOMING_NOISY` receiver.
     */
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
        audioEngine.attachContext(applicationContext)
        hydrateQueueIfEmpty()
        StudioDiagnosticsLog.log(
            "Service",
            "Session started (dspBypass=${audioEngine.dspBypass}, v6Crc=$verifyV6ChunkCrcs, verbose=${StudioDiagnosticsLog.verbose})",
        )
        player = ZlafPlayer()
        val sessionActivityIntent = Intent(this, MainActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
        }
        val sessionActivity = PendingIntent.getActivity(
            this,
            0,
            sessionActivityIntent,
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        session = MediaLibrarySession.Builder(this, player, ZlafLibraryCallback())
            .setSessionActivity(sessionActivity)
            .build()
        addSession(requireNotNull(session))

        audioEngine.onFocusPauseRequested = { resumeOnGain ->
            if (!resumeOnGain) {
                playWhenReady = false
                audioEngine.pause()
                uiState = uiState.copy(playing = false)
            } else {
                val pausedFrame = audioEngine.pause()
                playWhenReady = false
                uiState = uiState.copy(
                    playing = false,
                    positionFrames = pausedFrame ?: uiState.positionFrames,
                )
            }
            refreshPlayer()
            publishState()
        }
        audioEngine.onFocusResumeRequested = {
            if (currentAudio != null || uiState.currentIndex in queue.indices) {
                setPlayWhenReady(true)
            }
        }

        audioEngine.onPositionChanged = { frame, frames ->
            // Update UI playhead without calling refreshPlayer() / SimpleBasePlayer.invalidateState()
            // on every position tick: Media3 extrapolates active playback position via PositionSupplier,
            // and calling invalidateState() repeatedly re-diffs multi-megabyte artwork ByteArrays on Main.
            if (uiState.positionFrames != frame || uiState.durationFrames != frames) {
                uiState = uiState.copy(positionFrames = frame, durationFrames = frames)
                publishState()
            }
        }
        audioEngine.onCompleted = { onTrackCompleted() }
        audioEngine.onPlaybackError = { error ->
            StudioDiagnosticsLog.log("Audio", "Playback error: ${error.message ?: error.javaClass.simpleName}")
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

    /**
     * Returns [LocalBinder] for explicit, action-less bindings from the same UID; otherwise
     * delegates to [MediaLibraryService.onBind] to serve Media3 session and browser controllers.
     */
    override fun onBind(intent: Intent?): IBinder? {
        val mediaBinder = super.onBind(intent)
        return if (intent != null && intent.action == null && Binder.getCallingUid() == Process.myUid()) {
            localBinder
        } else {
            mediaBinder
        }
    }

    /**
     * Authorizes incoming Media3 controllers via [AutomotiveCallerVerifier], returning the active
     * [MediaLibrarySession] for permitted callers or `null` to deny access.
     */
    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaLibrarySession? {
        val allowed = AutomotiveCallerVerifier.isLegacyBootstrapSentinel(controllerInfo) ||
            AutomotiveCallerVerifier.isAllowedController(this, controllerInfo)
        return if (allowed) session else null
    }

    /**
     * Populates the in-memory queue from [QueueStore] (falling back to the bundled demo track)
     * if it is currently empty. Supports cold starts initiated by Android Auto or media-button
     * resumption before the UI activity binds.
     */
    private fun hydrateQueueIfEmpty() {
        if (queue.isNotEmpty()) return
        val demoTrack = QueueItem(
            Uri.parse("android.resource://$packageName/raw/demo_track"),
            getString(R.string.demo_track_name),
        )
        val loaded = QueueStore(applicationContext).load(listOf(demoTrack))
        if (loaded.isNotEmpty()) {
            queue.addAll(loaded)
            playOrder.setShuffle(shuffleEnabled, queue.size, uiState.currentIndex)
        }
    }

    /**
     * Invalidates the Media3 [ZlafPlayer] state and republishes the current [PlaybackUiState]
     * snapshot to any attached UI listener.
     */
    fun notifySessionRefresh() {
        refreshPlayer()
        publishState()
    }

    /**
     * Unregisters system broadcast receivers, cancels in-flight decode and prefetch work,
     * releases [AudioEngine] and temporary PCM files, cancels [serviceScope], and releases the
     * [MediaLibrarySession].
     */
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

    /**
     * Registers or clears the UI state observer. When a non-null [listener] is supplied, it is
     * invoked synchronously on the calling (main) thread with the current [PlaybackUiState].
     */
    fun setStateListener(listener: ((PlaybackUiState) -> Unit)?) {
        this.listener = listener
        listener?.invoke(uiState)
    }

    /**
     * Reloads all persisted playback, DSP, equalizer, ReplayGain, v6 CRC verification, and
     * diagnostics settings from [PlayerPreferences] and applies them to [AudioEngine],
     * [PlayOrder], and [PlaybackUiState].
     */
    fun applyPreferences() {
        loopMode = preferences.loopMode
        shuffleEnabled = preferences.shuffle
        audioEngine.volume = preferences.volume
        audioEngine.muted = preferences.muted
        audioEngine.spectrumEnabled = preferences.spectrumEnabled
        audioEngine.eqSettings = EqSettings(preferences.eqEnabled, preferences.effectiveEqGains())
        audioEngine.dspBypass = preferences.dspBypassEnabled
        verifyV6ChunkCrcs = preferences.verifyV6ChunkCrcs
        StudioDiagnosticsLog.verbose = preferences.verboseDiagnostics
        uiState = uiState.copy(
            loopMode = loopMode,
            shuffle = shuffleEnabled,
            volume = preferences.volume,
            muted = preferences.muted,
            eqEnabled = preferences.eqEnabled,
            spectrumEnabled = preferences.spectrumEnabled,
            replayGainMode = preferences.replayGainMode,
            replayGainPreventClipping = preferences.replayGainPreventClipping,
            dspBypass = preferences.dspBypassEnabled,
        )
        updateActiveReplayGain()
        playOrder.setShuffle(shuffleEnabled, queue.size, uiState.currentIndex)
        refreshPlayer()
        publishState()
    }

    /**
     * Sets and persists the repeat mode. Switching to [LoopMode.ONE] clears and reclaims any
     * already-enqueued gapless-next audio so playback repeats the current track instead of
     * seamlessly advancing.
     */
    fun setLoopMode(mode: LoopMode) {
        loopMode = mode
        preferences.loopMode = mode
        uiState = uiState.copy(loopMode = mode)
        if (mode == LoopMode.ONE) {
            val cleared = audioEngine.clearGaplessNext()
            if (cleared != null && cleared !== currentAudio) {
                releaseAudioFile(cleared)
            }
            val stale = gaplessEnqueuedAudio
            if (stale != null && stale !== currentAudio && stale !== cleared && !audioEngine.hasActiveTrack()) {
                releaseAudioFile(stale)
            }
            gaplessEnqueuedAudio = null
            gaplessEnqueuedIndex = -1
        }
        refreshPlayer()
        publishState()
    }

    /** Cycles [loopMode] to the next state defined by [LoopMode.next]. */
    fun cycleLoopMode() = setLoopMode(loopMode.next())

    /** Enables or disables shuffled queue traversal, persisting the choice and resyncing [PlayOrder]. */
    fun setShuffle(enabled: Boolean) {
        shuffleEnabled = enabled
        preferences.shuffle = enabled
        playOrder.setShuffle(enabled, queue.size, uiState.currentIndex)
        uiState = uiState.copy(shuffle = enabled)
        refreshPlayer()
        publishState()
    }

    /**
     * Sets and persists the software playback volume.
     *
     * @param value Linear volume gain, clamped to `[0f, 1f]`.
     */
    fun setVolume(value: Float) {
        val v = value.coerceIn(0f, 1f)
        preferences.volume = v
        audioEngine.volume = v
        uiState = uiState.copy(volume = v)
        refreshPlayer()
        publishState()
    }

    /** Mutes or unmutes audio output without altering the persisted volume level. */
    fun setMuted(muted: Boolean) {
        preferences.muted = muted
        audioEngine.muted = muted
        uiState = uiState.copy(muted = muted)
        refreshPlayer()
        publishState()
    }

    /** Toggles the current mute state. */
    fun toggleMute() = setMuted(!preferences.muted)

    /** Enables or disables the parametric equalizer and pushes effective band gains to [AudioEngine]. */
    fun setEqEnabled(enabled: Boolean) {
        preferences.eqEnabled = enabled
        audioEngine.eqSettings = EqSettings(enabled, preferences.effectiveEqGains())
        uiState = uiState.copy(eqEnabled = enabled)
        publishState()
    }

    /**
     * Selects an equalizer [preset], writes its fixed band gains (if any) to preferences, and
     * applies the updated settings to [AudioEngine].
     */
    fun setEqPreset(preset: EqPreset) {
        preferences.eqPreset = preset
        preset.gains()?.let { preferences.writeEqGains(it) }
        audioEngine.eqSettings = EqSettings(preferences.eqEnabled, preferences.effectiveEqGains())
        publishState()
    }

    /**
     * Switches the equalizer preset to [EqPreset.CUSTOM], persists [gains] (per-band dB values),
     * and applies them to [AudioEngine].
     */
    fun setEqGains(gains: FloatArray) {
        preferences.eqPreset = EqPreset.CUSTOM
        preferences.writeEqGains(gains)
        audioEngine.eqSettings = EqSettings(preferences.eqEnabled, preferences.effectiveEqGains())
        publishState()
    }

    /** Enables or disables real-time FFT spectrum capture in [AudioEngine]. */
    fun setSpectrumEnabled(enabled: Boolean) {
        preferences.spectrumEnabled = enabled
        audioEngine.spectrumEnabled = enabled
        uiState = uiState.copy(spectrumEnabled = enabled)
        publishState()
    }

    /** Sets the ReplayGain normalization [mode] and recomputes active track gain immediately. */
    fun setReplayGainMode(mode: ReplayGainMode) {
        preferences.replayGainMode = mode
        uiState = uiState.copy(replayGainMode = mode)
        updateActiveReplayGain()
        publishState()
    }

    /** Toggles ReplayGain peak-limiting clipping prevention and recomputes active track gain. */
    fun setReplayGainPreventClipping(enabled: Boolean) {
        preferences.replayGainPreventClipping = enabled
        uiState = uiState.copy(replayGainPreventClipping = enabled)
        updateActiveReplayGain()
        publishState()
    }

    /**
     * Toggles direct DSP bypass (skipping EQ and ReplayGain processing on the shared `AudioTrack`)
     * and records the change in [StudioDiagnosticsLog].
     */
    fun setDspBypass(enabled: Boolean) {
        preferences.dspBypassEnabled = enabled
        audioEngine.dspBypass = enabled
        uiState = uiState.copy(dspBypass = enabled)
        StudioDiagnosticsLog.log("Audio", "Direct DSP bypass ${if (enabled) "enabled" else "disabled"} (shared AudioTrack)")
        publishState()
    }

    /**
     * Enables or disables per-chunk CRC-32 verification for subsequent 7ZLAF v6 decodes.
     */
    fun setVerifyV6ChunkCrcs(enabled: Boolean) {
        preferences.verifyV6ChunkCrcs = enabled
        verifyV6ChunkCrcs = enabled
        StudioDiagnosticsLog.log("V6", "Per-chunk CRC-32 verification ${if (enabled) "enabled" else "disabled"}")
    }

    /** Enables or disables verbose diagnostic entries in [StudioDiagnosticsLog]. */
    fun setVerboseDiagnostics(enabled: Boolean) {
        preferences.verboseDiagnostics = enabled
        StudioDiagnosticsLog.verbose = enabled
        StudioDiagnosticsLog.log("Diag", "Verbose diagnostics ${if (enabled) "enabled" else "disabled"}")
    }

    /**
     * Resolves the ReplayGain adjustment for [item] using queue-item tags with fallback to
     * freshly decoded container [metadata]. In auto mode, album gain is preferred for
     * non-shuffled virtual album tracks.
     *
     * @return Pair of `(selectedGainDb, linearMultiplier)`, or `(null, 1f)` when ReplayGain is
     *   disabled or no applicable tags exist.
     */
    private fun resolveReplayGain(item: QueueItem?, metadata: Map<String, Any?>? = null): Pair<Double?, Float> {
        val mode = preferences.replayGainMode
        val preventClip = preferences.replayGainPreventClipping
        if (mode == ReplayGainMode.OFF || item == null) return null to 1f
        val trackDb = item.replaygainTrackDb ?: (metadata?.get("replaygain_track_db") as? Double)
        val trackPeak = item.replaygainTrackPeak ?: (metadata?.get("replaygain_track_peak") as? Double)
        val albumDb = item.replaygainAlbumDb ?: (metadata?.get("replaygain_album_db") as? Double)
        val albumPeak = item.replaygainAlbumPeak ?: (metadata?.get("replaygain_album_peak") as? Double)
        val useAlbumWhenAuto = !shuffleEnabled && item.isVirtualAlbumTrack
        val selected = ReplayGain.selectGain(mode, useAlbumWhenAuto, trackDb, trackPeak, albumDb, albumPeak)
            ?: return null to 1f
        val linear = ReplayGain.computeLinearGain(selected.first, selected.second, preventClipping = preventClip)
        return selected.first to linear
    }

    /** Recomputes ReplayGain for the active queue item and pushes it to [AudioEngine] and [uiState]. */
    private fun updateActiveReplayGain() {
        val item = queue.getOrNull(uiState.currentIndex)
        val (db, linear) = resolveReplayGain(item)
        audioEngine.replayGainLinear = linear
        uiState = uiState.copy(activeReplayGainDb = db)
    }

    /** Returns the [SpectrumTap] fed by [AudioEngine] for real-time spectrum visualization. */
    fun spectrumTap(): SpectrumTap = audioEngine.spectrumTap

    /** Returns a defensive snapshot copy of the current playback queue. */
    fun currentQueue(): List<QueueItem> = queue.toList()

    /**
     * Returns `true` if the service holds any active queue items, decoded audio, or an in-flight
     * decode job.
     */
    fun hasActiveSessionState(): Boolean =
        queue.isNotEmpty() || currentAudio != null || currentDecodeJob != null

    /**
     * Replaces or appends to the active playback queue.
     *
     * Append-only updates preserve the current track and shuffle order via [PlayOrder.sync].
     * Full replacements rebuild [PlayOrder] and stop/clear active playback if the previous
     * `currentIndex` is no longer in range.
     */
    fun setQueue(items: List<QueueItem>) {
        if (items == queue) {
            return
        }
        val isAppendOnly = queue.isNotEmpty() &&
            items.size > queue.size &&
            items.subList(0, queue.size) == queue
        if (isAppendOnly) {
            queue.addAll(items.subList(queue.size, items.size))
            playOrder.sync(queue.size, uiState.currentIndex)
        } else {
            queue.clear()
            queue.addAll(items)
            playOrder.setShuffle(shuffleEnabled, queue.size, uiState.currentIndex)
        }
        if (uiState.currentIndex !in queue.indices) {
            cancelCurrentDecode()
            cancelPrefetch()
            audioEngine.stop()
            releaseCurrentAudio()
            playWhenReady = false
            pausedSeekPending = false
            activeNotificationArtwork = null
            uiState = uiState.copy(
                currentIndex = -1,
                title = "",
                artist = "",
                album = "",
                artwork = null,
                positionFrames = 0,
                durationFrames = 0,
                playing = false,
                loading = false,
                taggableV5 = false,
            )
        }
        refreshPlayer()
        publishState()
    }

    /**
     * Replaces the queue entry at [index] in place, evicting cached artwork for both the
     * superseded and replacement items. No-op if [index] is out of bounds.
     */
    fun replaceQueueItem(index: Int, item: QueueItem) {
        if (index !in queue.indices) return
        val oldItem = queue[index]
        v6ArtworkCache.remove(artCacheKey(oldItem))
        v6ArtworkCache.remove(artCacheKey(item))
        queue[index] = item
        refreshPlayer()
        publishState()
    }

    /**
     * Removes the item at [index] from the queue and reconciles active playback, [PlayOrder],
     * and prefetched/gapless indices:
     * - Emptying the queue halts playback and resets [PlaybackUiState].
     * - Removing before `currentIndex` shifts `currentIndex` down and refreshes prefetching.
     * - Removing after `currentIndex` re-indexes or invalidates affected prefetch/gapless state.
     * - Removing the active item selects the next available item (playing immediately if
     *   `playWhenReady`, or staging its metadata paused).
     */
    fun removeQueueItem(index: Int) {
        if (index !in queue.indices) return
        queue.removeAt(index)
        playOrder.onItemRemoved(index, queue.size)

        if (queue.isEmpty()) {
            cancelCurrentDecode()
            cancelPrefetch()
            audioEngine.stop()
            releaseCurrentAudio()
            playWhenReady = false
            pausedSeekPending = false
            activeNotificationArtwork = null
            uiState = uiState.copy(
                currentIndex = -1,
                title = "",
                rawTitle = "",
                artist = "",
                album = "",
                year = "",
                genre = "",
                trackNumber = "",
                comment = "",
                hasEmbeddedArtwork = false,
                encoderGeneration = null,
                encoderBackend = null,
                encoderMode = null,
                artwork = null,
                positionFrames = 0,
                durationFrames = 0,
                playing = false,
                loading = false,
                taggableV5 = false,
                error = null,
            )
            refreshPlayer()
            publishState()
            return
        }

        val currentIdx = uiState.currentIndex
        when {
            index < currentIdx -> {
                uiState = uiState.copy(currentIndex = currentIdx - 1)
                cancelPrefetch()
                startPrefetch()
            }
            index > currentIdx -> {
                if (index == prefetchIndex || index == gaplessEnqueuedIndex || preparedPrefetch?.index == index) {
                    cancelPrefetch()
                    startPrefetch()
                } else {
                    if (prefetchIndex > index) prefetchIndex -= 1
                    if (gaplessEnqueuedIndex > index) gaplessEnqueuedIndex -= 1
                    preparedPrefetch?.let { prep ->
                        if (prep.index > index) preparedPrefetch = prep.copy(index = prep.index - 1)
                    }
                }
            }
            else -> {
                val nextIndex = index.coerceAtMost(queue.lastIndex)
                if (playWhenReady) {
                    selectTrack(nextIndex, 0)
                    return
                } else {
                    cancelCurrentDecode()
                    cancelPrefetch()
                    audioEngine.stop()
                    releaseCurrentAudio()
                    pausedSeekPending = false
                    requestedPositionFrames = 0
                    activeNotificationArtwork = null
                    val nextItem = queue[nextIndex]
                    uiState = uiState.copy(
                        currentIndex = nextIndex,
                        title = nextItem.name,
                        rawTitle = "",
                        artist = nextItem.trackArtist.orEmpty(),
                        album = nextItem.albumTitle.orEmpty(),
                        artwork = null,
                        positionFrames = 0,
                        durationFrames = nextItem.durationFrames.coerceAtMost(Int.MAX_VALUE.toLong()).toInt(),
                        sampleRate = nextItem.sampleRate,
                        playing = false,
                        loading = false,
                        taggableV5 = false,
                        error = null,
                    )
                }
            }
        }
        refreshPlayer()
        publishState()
    }

    /**
     * Moves a queue item from [fromIndex] to [toIndex], remaps `currentIndex` and [PlayOrder]
     * accordingly, and restarts next-track prefetching. No-op for invalid or equal indices.
     */
    fun moveQueueItem(fromIndex: Int, toIndex: Int) {
        if (fromIndex !in queue.indices || toIndex !in queue.indices || fromIndex == toIndex) return
        val moved = queue.removeAt(fromIndex)
        queue.add(toIndex, moved)
        playOrder.onItemMoved(fromIndex, toIndex, queue.size)

        val currentIdx = uiState.currentIndex
        val remappedCurrent = when {
            currentIdx == fromIndex -> toIndex
            fromIndex < toIndex && currentIdx in (fromIndex + 1)..toIndex -> currentIdx - 1
            toIndex < fromIndex && currentIdx in toIndex until fromIndex -> currentIdx + 1
            else -> currentIdx
        }
        if (remappedCurrent != currentIdx) {
            uiState = uiState.copy(currentIndex = remappedCurrent)
        }
        cancelPrefetch()
        startPrefetch()
        refreshPlayer()
        publishState()
    }

    /**
     * Backfills missing sample rate, frame/millisecond duration, title, artist, and album fields
     * on the queued item at [index] using freshly decoded audio/metadata, notifying
     * [onQueueItemEnriched] only if at least one field changed.
     */
    private fun enrichQueueItem(index: Int, meta: TrackMeta, audio: DecodedAudio) {
        if (index !in queue.indices) return
        val existing = queue[index]
        val newSr = if (existing.sampleRate > 0) existing.sampleRate else audio.sampleRate
        val newDur = if (existing.durationFrames > 0L) existing.durationFrames else audio.numFrames.toLong()
        val newArtist = existing.trackArtist?.takeIf(String::isNotBlank) ?: meta.artist.takeIf(String::isNotBlank)
        val newAlbum = existing.albumTitle?.takeIf(String::isNotBlank) ?: meta.album.takeIf(String::isNotBlank)
        val newTitle = existing.trackTitle?.takeIf(String::isNotBlank) ?: meta.rawTitle.takeIf(String::isNotBlank)
        val newDurMs = if (existing.durationMs > 0L) {
            existing.durationMs
        } else if (newSr > 0 && newDur > 0L) {
            (newDur * 1_000L) / newSr.toLong()
        } else {
            0L
        }
        if (newSr == existing.sampleRate &&
            newDur == existing.durationFrames &&
            newArtist == existing.trackArtist &&
            newAlbum == existing.albumTitle &&
            newTitle == existing.trackTitle &&
            newDurMs == existing.durationMs
        ) {
            return
        }
        val updated = existing.copy(
            sampleRate = newSr,
            durationFrames = newDur,
            trackArtist = newArtist,
            albumTitle = newAlbum,
            trackTitle = newTitle,
            durationMs = newDurMs,
        )
        queue[index] = updated
        onQueueItemEnriched?.invoke(index, updated)
    }

    /**
     * Starts or resumes playback of the queue item at [index]. If [index] is already decoded as
     * the active track, resumes in place without re-decoding.
     */
    fun playAt(index: Int) {
        if (index !in queue.indices) return
        if (index == uiState.currentIndex && currentAudio != null) {
            setPlayWhenReady(true)
            return
        }
        selectTrack(index, 0)
    }

    /**
     * Toggles between playing and paused states. If no audio is currently decoded, starts
     * decoding the active queue index or the first track in [PlayOrder].
     */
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

    /**
     * Seeks to [frame] (in PCM frames) within queue item [index], decoding the track first if it
     * is not already active.
     */
    fun seekToQueueItem(index: Int, frame: Int) {
        if (index !in queue.indices) return
        if (index == uiState.currentIndex && currentAudio != null) {
            seekToFrame(frame)
        } else {
            selectTrack(index, frame)
        }
    }

    /**
     * Seeks within the currently loaded track to [frame] (in PCM frames, clamped to
     * `[0, numFrames]`). Restarts [AudioEngine] immediately when playing; when paused, stops
     * output while preserving the spectrum and defers the seek via `pausedSeekPending`.
     */
    fun seekToFrame(frame: Int) {
        val audio = currentAudio ?: return
        val target = frame.coerceIn(0, audio.numFrames)
        requestedPositionFrames = target
        uiState = uiState.copy(positionFrames = target)
        if (playWhenReady) {
            pausedSeekPending = false
            try {
                audioEngine.play(audio, target)
            } catch (error: Exception) {
                playWhenReady = false
                uiState = uiState.copy(playing = false, error = error.message ?: "Unable to seek")
            }
        } else {
            pausedSeekPending = true
            audioEngine.stop(keepSpectrum = true, clearAudio = false)
        }
        refreshPlayer()
        publishState()
    }

    /**
     * Advances to the next track in [PlayOrder] (wrapping when [loopMode] is not [LoopMode.OFF]).
     * Restarts from frame 0 if the next index equals the active track, or pauses if the end of
     * queue is reached with looping disabled.
     */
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
        if (next == uiState.currentIndex && currentAudio != null) {
            if (!playWhenReady) playWhenReady = true
            uiState = uiState.copy(playing = true, error = null)
            seekToFrame(0)
            return
        }
        selectTrack(next, 0)
    }

    /**
     * Restarts the active track from frame 0 if playback is more than 3 seconds in; otherwise
     * selects the previous track in [PlayOrder].
     */
    fun skipPrevious() {
        val positionSeconds = if (uiState.sampleRate > 0) uiState.positionFrames / uiState.sampleRate else 0
        if (positionSeconds > 3) {
            seekToFrame(0)
            return
        }
        val prev = playOrder.previous(uiState.currentIndex, loopMode != LoopMode.OFF) ?: 0
        selectTrack(prev, 0)
    }

    /**
     * Advances or terminates playback when [AudioEngine] finishes the active track, according to
     * [loopMode] (`ONE` seeks to frame 0, `ALL` wraps via [skipNext], `OFF` advances or stops at
     * end of queue).
     */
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

    /**
     * Updates the desired playback state ([playWhenReady]) and reconciles [AudioEngine]:
     * triggers track loading on cold start, restarts from frame 0 if resuming at end-of-track,
     * applies any deferred paused seek, or pauses and captures the stopped frame position.
     */
    private fun setPlayWhenReady(ready: Boolean) {
        playWhenReady = ready
        if (ready) {
            uiState = uiState.copy(playing = true, error = null)
            val audio = currentAudio
            if (audio == null) {
                if (uiState.currentIndex in queue.indices) selectTrack(uiState.currentIndex, uiState.positionFrames)
                else if (queue.isNotEmpty()) selectTrack(playOrder.indices.firstOrNull() ?: 0, 0)
            } else {
                val atEnd = audio.numFrames > 0 && uiState.positionFrames >= audio.numFrames && !pausedSeekPending
                if (pausedSeekPending || !audioEngine.hasActiveTrack() || atEnd) {
                    val resumeFrame = if (atEnd) 0 else requestedPositionFrames.coerceIn(0, audio.numFrames)
                    pausedSeekPending = false
                    requestedPositionFrames = resumeFrame
                    uiState = uiState.copy(playing = true, positionFrames = resumeFrame, error = null)
                    try {
                        audioEngine.play(audio, resumeFrame)
                    } catch (error: Exception) {
                        playWhenReady = false
                        uiState = uiState.copy(playing = false, error = error.message ?: "Unable to resume")
                    }
                } else {
                    audioEngine.resume()
                }
                startPrefetch()
            }
        } else {
            val pausedFrame = audioEngine.pause()
            if (!pausedSeekPending && pausedFrame != null) {
                requestedPositionFrames = pausedFrame
                uiState = uiState.copy(playing = false, positionFrames = pausedFrame, error = null)
            } else {
                uiState = uiState.copy(playing = false, error = null)
            }
        }
        refreshPlayer()
        publishState()
    }

    /**
     * Switches playback to queue item [index] starting at [startFrame] (in PCM frames).
     *
     * Coordination steps:
     * 1. Adopts an already-prepared [preparedPrefetch] immediately, or claims exclusive ownership
     *    of an in-flight [prefetchJob] for [index] so subsequent prefetch cancellation cannot
     *    delete its backing PCM file.
     * 2. Cancels prior decode jobs and releases previous audio buffers.
     * 3. Launches progressive decoding on `Dispatchers.IO`, starts [AudioEngine] as soon as
     *    initial frames are available, logs background progressive unpack completion, and starts
     *    next-track prefetching.
     * 4. Defers artwork extraction and [ArtworkCompactor.compact] to an asynchronous coroutine so
     *    audio playback is never blocked on image decoding.
     */
    private fun selectTrack(index: Int, startFrame: Int) {
        if (index !in queue.indices) return
        val item = queue[index]
        val readyPrepared = preparedPrefetch?.takeIf { it.index == index }
        if (readyPrepared != null) {
            preparedPrefetch = null
        }
        val pendingPrefetch = if (readyPrepared == null) prefetchJob.takeIf { prefetchIndex == index } else null
        audioEngine.stop()
        if (pendingPrefetch == null) {
            cancelPrefetch()
        } else {
            // Take exclusive ownership of pendingPrefetch so startPrefetch() -> cancelPrefetch()
            // cannot release the active track's backing PCM file once playback starts.
            prefetchJob = null
            prefetchIndex = -1
            prefetchCancellation = null
            // Reclaim any unrelated gapless/prepared entries while preserving pendingPrefetch for index.
            val reclaimedGapless = audioEngine.clearGaplessNext()
            if (reclaimedGapless != null && reclaimedGapless !== currentAudio) {
                releaseAudioFile(reclaimedGapless)
            }
            val staleEnqueued = gaplessEnqueuedAudio
            if (staleEnqueued != null && staleEnqueued !== currentAudio && staleEnqueued !== reclaimedGapless) {
                releaseAudioFile(staleEnqueued)
            }
            gaplessEnqueuedAudio = null
            gaplessEnqueuedIndex = -1
            preparedPrefetch?.let { stale ->
                releaseAudioFile(stale.audio)
                preparedPrefetch = null
            }
        }
        cancelCurrentDecode()
        releaseCurrentAudio()
        playWhenReady = true
        pausedSeekPending = false
        requestedPositionFrames = startFrame
        playOrder.sync(queue.size, index)

        if (readyPrepared != null) {
            val slimDecoded = readyPrepared.audio
            val meta = readyPrepared.meta
            audioEngine.replayGainLinear = readyPrepared.rgLinear
            currentAudio = slimDecoded
            requestedPositionFrames = startFrame.coerceIn(0, slimDecoded.numFrames)
            activeNotificationArtwork = meta.notificationArtwork
            uiState = uiState.copy(
                title = meta.title,
                rawTitle = meta.rawTitle,
                artist = meta.artist,
                album = meta.album,
                year = meta.year,
                genre = meta.genre,
                trackNumber = meta.trackNumber,
                comment = meta.comment,
                hasEmbeddedArtwork = meta.hasEmbeddedArtwork,
                encoderGeneration = meta.encoderGeneration,
                encoderBackend = meta.encoderBackend,
                encoderMode = meta.encoderMode,
                artwork = meta.artwork,
                positionFrames = requestedPositionFrames,
                durationFrames = slimDecoded.numFrames,
                sampleRate = slimDecoded.sampleRate,
                bitDepth = slimDecoded.sampleWidth * 8,
                playing = playWhenReady,
                loading = false,
                currentIndex = index,
                activeReplayGainDb = readyPrepared.rgDb,
                taggableV5 = meta.taggableV5,
                error = null,
            )
            enrichQueueItem(index, meta, slimDecoded)
            if (playWhenReady) {
                runCatching { audioEngine.play(slimDecoded, requestedPositionFrames) }
                    .onFailure { error ->
                        playWhenReady = false
                        uiState = uiState.copy(playing = false, error = error.message ?: "Unable to play ${item.name}")
                    }
            }
            refreshPlayer()
            publishState()
            startPrefetch()
            return
        }

        uiState = uiState.copy(
            title = item.name,
            rawTitle = "",
            trackNumber = "",
            comment = "",
            hasEmbeddedArtwork = false,
            playing = true,
            loading = true,
            currentIndex = index,
            error = null,
            taggableV5 = false,
        )
        refreshPlayer()
        publishState()

        val cancellation = AtomicBoolean(false)
        currentDecodeCancellation = cancellation
        currentDecodeJob = serviceScope.launch {
            try {
                val decodeStartedMs = android.os.SystemClock.elapsedRealtime()
                val decoded = pendingPrefetch?.await()
                    ?: withContext(Dispatchers.IO) {
                        decodeAudio(item, cancellation, progressive = true, includeArtwork = false)
                    }
                if (cancellation.get() || uiState.currentIndex != index) {
                    releaseAudioFile(decoded)
                    return@launch
                }
                val tags = decoded.metadata["tags"] as? Map<*, *>
                fun tag(key: String) = tags?.get(key)?.toString().orEmpty()
                val rawTitle = tag("title")
                val title = rawTitle.ifBlank { item.name }
                val inlineEmbedded = (decoded.metadata["art_bytes"] as? ByteArray)?.takeIf { it.isNotEmpty() }
                val hasEmbeddedFlag = (decoded.metadata["has_embedded_artwork"] as? Boolean) == true || inlineEmbedded != null
                val artFileTag = tag("art_file")
                val cacheKey = artCacheKey(item)
                val cachedArt = v6ArtworkCache.get(cacheKey)
                val version = (decoded.metadata["version"] as? Int) ?: 0
                val willLoadArtAsync = cachedArt == null && (
                    inlineEmbedded != null || hasEmbeddedFlag || artFileTag.isNotBlank() || item.artworkUri != null
                )
                val meta = TrackMeta(
                    title = title,
                    rawTitle = rawTitle,
                    artist = tag("artist"),
                    album = tag("album"),
                    year = tag("year").ifBlank { tag("date").take(4) },
                    genre = tag("genre"),
                    trackNumber = tag("tracknumber").ifBlank { tag("track") },
                    comment = tag("comment"),
                    hasEmbeddedArtwork = hasEmbeddedFlag || cachedArt?.displayBytes != null,
                    encoderGeneration = decoded.metadata["encoder_generation"]?.toString(),
                    encoderBackend = decoded.metadata["encoder_backend"]?.toString(),
                    encoderMode = decoded.metadata["encoder_mode"]?.toString(),
                    artwork = cachedArt?.displayBytes,
                    notificationArtwork = cachedArt?.mediaSessionBytes,
                    taggableV5 = version == 5,
                )
                val (rgDb, rgLinear) = resolveReplayGain(item, decoded.metadata)
                audioEngine.replayGainLinear = rgLinear
                val slimDecoded = decoded.copy(metadata = emptyMap())
                currentAudio = slimDecoded
                requestedPositionFrames = startFrame.coerceIn(0, slimDecoded.numFrames)
                activeNotificationArtwork = meta.notificationArtwork
                uiState = uiState.copy(
                    title = meta.title,
                    rawTitle = meta.rawTitle,
                    artist = meta.artist,
                    album = meta.album,
                    year = meta.year,
                    genre = meta.genre,
                    trackNumber = meta.trackNumber,
                    comment = meta.comment,
                    hasEmbeddedArtwork = meta.hasEmbeddedArtwork,
                    encoderGeneration = meta.encoderGeneration,
                    encoderBackend = meta.encoderBackend,
                    encoderMode = meta.encoderMode,
                    artwork = meta.artwork ?: if (willLoadArtAsync) uiState.artwork else null,
                    positionFrames = requestedPositionFrames,
                    durationFrames = slimDecoded.numFrames,
                    sampleRate = slimDecoded.sampleRate,
                    bitDepth = slimDecoded.sampleWidth * 8,
                    playing = playWhenReady,
                    loading = false,
                    currentIndex = index,
                    activeReplayGainDb = rgDb,
                    taggableV5 = meta.taggableV5,
                )
                enrichQueueItem(index, meta, slimDecoded)
                val playbackReadyMs = android.os.SystemClock.elapsedRealtime() - decodeStartedMs
                val hwSnap = HardwareCapabilities.snapshot()
                Log.i(
                    TAG,
                    "Track ${item.name} playback-ready in ${playbackReadyMs} ms " +
                        "(progressive=${slimDecoded.progressive != null}, frames=${slimDecoded.numFrames}, " +
                        "cores=${hwSnap.usableLogicalCores} [${hwSnap.performanceCores}P+${hwSnap.efficiencyCores}E, " +
                        "hetero=${hwSnap.isHeterogeneous}, units=${"%.2f".format(hwSnap.normalizedComputeUnits)}])",
                )
                StudioDiagnosticsLog.log(
                    "Decode",
                    "${item.name} ready in ${playbackReadyMs}ms (${slimDecoded.numFrames}f, " +
                        "${slimDecoded.sampleRate}Hz/${slimDecoded.sampleWidth * 8}bit, " +
                        "prog=${slimDecoded.progressive != null}, dspBypass=${audioEngine.dspBypass}, " +
                        "v6Crc=$verifyV6ChunkCrcs${rgDb?.let { ", rg=${"%.2f".format(it)}dB" }.orEmpty()})",
                )
                if (playWhenReady) audioEngine.play(slimDecoded, requestedPositionFrames)
                slimDecoded.progressive?.let { progHandle ->
                    serviceScope.launch(Dispatchers.IO) {
                        runCatching {
                            if (progHandle.awaitFrames(slimDecoded.numFrames, cancellation)) {
                                val totalDecodeMs = android.os.SystemClock.elapsedRealtime() - decodeStartedMs
                                Log.i(TAG, "Track ${item.name} full decode finished in ${totalDecodeMs} ms")
                                StudioDiagnosticsLog.log(
                                    "Decode",
                                    "${item.name} full progressive unpack done in ${totalDecodeMs}ms",
                                    verboseOnly = true,
                                )
                            }
                        }
                    }
                }
                refreshPlayer()
                publishState()
                startPrefetch()
                if (willLoadArtAsync) {
                    serviceScope.launch {
                        try {
                            val existing = v6ArtworkCache.get(cacheKey)
                            val compacted = if (existing != null) {
                                existing
                            } else {
                                val rawArt = withContext(Dispatchers.IO) {
                                    if (cancellation.get()) return@withContext null
                                    val isZlafSource = item.isVirtualAlbumTrack ||
                                        item.name.endsWith(".7zlaf", ignoreCase = true) ||
                                        item.uri.scheme == "android.resource"
                                    inlineEmbedded
                                        ?: (if (hasEmbeddedFlag) {
                                            if (isZlafSource) {
                                                val targetUri = if (item.isVirtualAlbumTrack) {
                                                    Uri.parse(item.effectiveContainerUriString())
                                                } else {
                                                    item.uri
                                                }
                                                extractSevenZlafArtworkUri(targetUri, item.trackIndex ?: -1, cancellation)
                                            } else {
                                                standardAudioDecoder.extractArtwork(item.uri, cancellation)
                                            }
                                        } else {
                                            null
                                        })
                                        ?: resolveArtFileFromTags(artFileTag, item, cancellation)
                                        ?: item.artworkUri?.let { artUri ->
                                            try {
                                                if (cancellation.get()) return@let null
                                                readArtworkPayload(artUri, cancellation, item.name)
                                            } catch (error: IOException) {
                                                Log.w(TAG, "Unable to read folder artwork", error)
                                                null
                                            } catch (error: SecurityException) {
                                                Log.w(TAG, "Unable to access folder artwork", error)
                                                null
                                            }
                                        }
                                }
                                if (rawArt == null || cancellation.get()) {
                                    if (!cancellation.get() && uiState.currentIndex == index && uiState.artwork != null) {
                                        uiState = uiState.copy(artwork = null, hasEmbeddedArtwork = false)
                                        refreshPlayer()
                                        publishState()
                                    }
                                    return@launch
                                }
                                withContext(Dispatchers.Default) {
                                    ArtworkCompactor.compact(rawArt)
                                }.also { result ->
                                    if (result.displayBytes != null) {
                                        v6ArtworkCache.put(cacheKey, result)
                                    }
                                }
                            }
                            if (cancellation.get() || uiState.currentIndex != index) return@launch
                            activeNotificationArtwork = compacted.mediaSessionBytes
                            uiState = uiState.copy(
                                artwork = compacted.displayBytes,
                                hasEmbeddedArtwork = hasEmbeddedFlag || compacted.displayBytes != null,
                            )
                            refreshPlayer()
                            publishState()
                        } catch (cancelled: CancellationException) {
                            throw cancelled
                        } catch (t: Throwable) {
                            Log.w(TAG, "Async artwork extraction failed for ${item.name}", t)
                            if (!cancellation.get() && uiState.currentIndex == index && uiState.artwork != null) {
                                uiState = uiState.copy(artwork = null, hasEmbeddedArtwork = false)
                                refreshPlayer()
                                publishState()
                            }
                        }
                    }
                }
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (oom: OutOfMemoryError) {
                Log.e(TAG, "Out of memory decoding ${item.name}", oom)
                if (cancellation.get() || uiState.currentIndex != index) return@launch
                playWhenReady = false
                uiState = uiState.copy(
                    playing = false,
                    loading = false,
                    error = "Not enough memory to decode ${item.name} on this device.",
                )
                refreshPlayer()
                publishState()
            } catch (error: Exception) {
                Log.e(TAG, "Failed to decode ${item.name}", error)
                StudioDiagnosticsLog.log("Decode", "Failed ${item.name}: ${error.message ?: error.javaClass.simpleName}")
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

    /**
     * Normalized track metadata, encoder provenance, and compacted artwork variants derived from
     * container tags and sidecar/folder artwork.
     */
    private data class TrackMeta(
        val title: String,
        val rawTitle: String,
        val artist: String,
        val album: String,
        val year: String,
        val genre: String,
        val trackNumber: String,
        val comment: String,
        val hasEmbeddedArtwork: Boolean,
        val encoderGeneration: String?,
        val encoderBackend: String?,
        val encoderMode: String?,
        val artwork: ByteArray?,
        val notificationArtwork: ByteArray?,
        val taggableV5: Boolean,
    )

    /**
     * Builds the [v6ArtworkCache] key for [item], deduplicating shared artwork across virtual
     * 7ZLAF v6 album tracks by container URI and `artId`.
     */
    private fun artCacheKey(item: QueueItem): String =
        if (item.isVirtualAlbumTrack) {
            val artPart = item.artId?.takeIf(String::isNotBlank) ?: "track:${item.trackIndex ?: -1}"
            "v6\u0000${item.effectiveContainerUriString()}\u0000$artPart"
        } else {
            "track\u0000${item.uri}"
        }

    /**
     * Extracts normalized [TrackMeta] from [decoded] metadata and sidecar/folder artwork for
     * [item], compacting new artwork on `Dispatchers.Default` and caching it in [v6ArtworkCache].
     */
    private suspend fun metadataFrom(
        decoded: DecodedAudio,
        item: QueueItem,
        cancellation: AtomicBoolean,
    ): TrackMeta {
        val tags = decoded.metadata["tags"] as? Map<*, *>
        fun tag(key: String) = tags?.get(key)?.toString().orEmpty()
        val rawTitle = tag("title")
        val title = rawTitle.ifBlank { item.name }
        val embeddedArt = (decoded.metadata["art_bytes"] as? ByteArray)?.takeIf { it.isNotEmpty() }
        val hasEmbeddedFlag = (decoded.metadata["has_embedded_artwork"] as? Boolean) == true || embeddedArt != null
        val cacheKey = artCacheKey(item)
        val cachedCompacted = v6ArtworkCache.get(cacheKey)
        val compacted = if (cachedCompacted != null && embeddedArt == null) {
            cachedCompacted
        } else {
            val rawArt = embeddedArt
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
            val result = withContext(Dispatchers.Default) {
                ArtworkCompactor.compact(rawArt)
            }
            if (result.displayBytes != null) {
                v6ArtworkCache.put(cacheKey, result)
            }
            result
        }
        val version = (decoded.metadata["version"] as? Int) ?: 0
        return TrackMeta(
            title = title,
            rawTitle = rawTitle,
            artist = tag("artist"),
            album = tag("album"),
            year = tag("year").ifBlank { tag("date").take(4) },
            genre = tag("genre"),
            trackNumber = tag("tracknumber").ifBlank { tag("track") },
            comment = tag("comment"),
            hasEmbeddedArtwork = hasEmbeddedFlag || cachedCompacted?.displayBytes != null,
            encoderGeneration = decoded.metadata["encoder_generation"]?.toString(),
            encoderBackend = decoded.metadata["encoder_backend"]?.toString(),
            encoderMode = decoded.metadata["encoder_mode"]?.toString(),
            artwork = compacted.displayBytes,
            notificationArtwork = compacted.mediaSessionBytes,
            taggableV5 = version == 5,
        )
    }

    /**
     * Evicts cached artwork for the active track and re-decodes it starting at [positionFrames]
     * (in PCM frames), e.g., after in-place v5 tag or artwork edits.
     */
    fun reloadCurrentTrack(positionFrames: Int = uiState.positionFrames) {
        if (uiState.currentIndex in queue.indices) {
            v6ArtworkCache.remove(artCacheKey(queue[uiState.currentIndex]))
            selectTrack(uiState.currentIndex, positionFrames)
        }
    }

    /**
     * Starts background prefetching of the next track in [PlayOrder] on `Dispatchers.IO` when
     * actively playing and allowed by [HardwareCapabilities].
     *
     * For same-container 7ZLAF tracks with matching PCM format (when not in [LoopMode.ONE]),
     * prepares metadata and ReplayGain upon decode completion and enqueues directly into
     * [AudioEngine.enqueueGaplessNext], falling back to [preparedPrefetch] if gapless handoff is
     * unavailable.
     */
    private fun startPrefetch() {
        if (!playWhenReady || queue.size < 2 || uiState.currentIndex !in queue.indices) return
        if (!HardwareCapabilities.snapshot().canBackgroundPrefetch()) return
        val nextIndex = playOrder.peekNext(uiState.currentIndex, wrap = loopMode != LoopMode.OFF)
            ?: return
        if (nextIndex == uiState.currentIndex ||
            nextIndex == prefetchIndex ||
            nextIndex == gaplessEnqueuedIndex ||
            preparedPrefetch?.index == nextIndex
        ) return
        cancelPrefetch()
        val currentItem = queue[uiState.currentIndex]
        val item = queue[nextIndex]
        val isSupported = item.isVirtualAlbumTrack ||
            isSupportedAudioFile(item.name) ||
            item.uri.scheme == "android.resource"
        if (!isSupported) return
        val cancellation = AtomicBoolean(false)
        prefetchIndex = nextIndex
        prefetchCancellation = cancellation
        val activeSnap = currentAudio
        val isZlafItem = item.isVirtualAlbumTrack ||
            item.name.endsWith(".7zlaf", ignoreCase = true) ||
            item.uri.scheme == "android.resource"
        val shouldChainGapless = isZlafItem &&
            activeSnap != null &&
            item.sameContainerAs(currentItem) &&
            loopMode != LoopMode.ONE
        val needsArt = v6ArtworkCache.get(artCacheKey(item)) == null
        val job = serviceScope.async(Dispatchers.IO) {
            decodeAudio(item, cancellation, progressive = false, includeArtwork = needsArt)
        }
        job.invokeOnCompletion { error ->
            if (error != null) return@invokeOnCompletion
            if (cancellation.get() || job.isCancelled) {
                @OptIn(kotlinx.coroutines.ExperimentalCoroutinesApi::class)
                runCatching { releaseAudioFile(job.getCompleted()) }
                return@invokeOnCompletion
            }
            if (!shouldChainGapless) return@invokeOnCompletion
            serviceScope.launch {
                @OptIn(kotlinx.coroutines.ExperimentalCoroutinesApi::class)
                val nextDecoded = runCatching { job.getCompleted() }.getOrNull() ?: return@launch
                var handedOff = false
                try {
                    if (cancellation.get() || prefetchIndex != nextIndex || !playWhenReady) {
                        return@launch
                    }
                    val nowAudio = currentAudio ?: return@launch
                    if (nextDecoded.sampleRate != nowAudio.sampleRate ||
                        nextDecoded.channels != nowAudio.channels ||
                        nextDecoded.sampleWidth != nowAudio.sampleWidth
                    ) {
                        return@launch
                    }
                    val nextMeta = metadataFrom(nextDecoded, item, cancellation)
                    val (nextRgDb, nextRgLinear) = resolveReplayGain(item, nextDecoded.metadata)
                    val slimNext = nextDecoded.copy(metadata = emptyMap())
                    if (cancellation.get() || prefetchIndex != nextIndex || !playWhenReady) {
                        return@launch
                    }
                    // Hand ownership from prefetchJob to AudioEngine gapless queue (or preparedPrefetch if tail-draining).
                    prefetchJob = null
                    prefetchIndex = -1
                    prefetchCancellation = null
                    val enqueued = audioEngine.enqueueGaplessNext(slimNext, nextRgLinear) {
                        handleGaplessTransition(nextIndex, nextMeta, slimNext, nextRgDb)
                    }
                    if (enqueued) {
                        gaplessEnqueuedIndex = nextIndex
                        gaplessEnqueuedAudio = slimNext
                    } else {
                        preparedPrefetch?.let { releaseAudioFile(it.audio) }
                        preparedPrefetch = PreparedTrack(nextIndex, slimNext, nextMeta, nextRgDb, nextRgLinear)
                    }
                    handedOff = true
                } catch (cancelled: CancellationException) {
                    throw cancelled
                } catch (t: Throwable) {
                    Log.w(TAG, "Gapless prefetch preparation failed for ${item.name}", t)
                } finally {
                    if (!handedOff) {
                        releaseAudioFile(nextDecoded)
                        if (prefetchIndex == nextIndex) {
                            prefetchJob = null
                            prefetchIndex = -1
                            prefetchCancellation = null
                        }
                    }
                }
            }
        }
        prefetchJob = job
    }

    /**
     * Invoked when [AudioEngine] seamlessly transitions into a gaplessly enqueued track. Releases
     * the previous track's backing PCM file, promotes [slimNext] to [currentAudio], updates
     * [uiState] and queue enrichment, refreshes Media3, and initiates prefetching for the track
     * after [nextIndex].
     */
    private fun handleGaplessTransition(
        nextIndex: Int,
        meta: TrackMeta,
        slimNext: DecodedAudio,
        rgDb: Double?,
    ) {
        if (gaplessEnqueuedIndex == nextIndex) {
            gaplessEnqueuedIndex = -1
            gaplessEnqueuedAudio = null
        }
        if (nextIndex !in queue.indices) {
            releaseAudioFile(slimNext)
            return
        }
        val prevAudio = currentAudio
        if (prevAudio != null && prevAudio !== slimNext) {
            releaseAudioFile(prevAudio)
        }
        currentAudio = slimNext
        requestedPositionFrames = 0
        playOrder.sync(queue.size, nextIndex)
        activeNotificationArtwork = meta.notificationArtwork
        uiState = uiState.copy(
            title = meta.title,
            rawTitle = meta.rawTitle,
            artist = meta.artist,
            album = meta.album,
            year = meta.year,
            genre = meta.genre,
            trackNumber = meta.trackNumber,
            comment = meta.comment,
            hasEmbeddedArtwork = meta.hasEmbeddedArtwork,
            encoderGeneration = meta.encoderGeneration,
            encoderBackend = meta.encoderBackend,
            encoderMode = meta.encoderMode,
            artwork = meta.artwork,
            positionFrames = 0,
            durationFrames = slimNext.numFrames,
            sampleRate = slimNext.sampleRate,
            bitDepth = slimNext.sampleWidth * 8,
            playing = playWhenReady,
            loading = false,
            currentIndex = nextIndex,
            activeReplayGainDb = rgDb,
            taggableV5 = meta.taggableV5,
        )
        enrichQueueItem(nextIndex, meta, slimNext)
        StudioDiagnosticsLog.log(
            "Gapless",
            "Transitioned to ${meta.title} (${slimNext.numFrames}f, dspBypass=${audioEngine.dspBypass})",
            verboseOnly = true,
        )
        refreshPlayer()
        publishState()
        startPrefetch()
    }

    /**
     * Decodes [item] using [decodeSevenZlafUri] (for virtual v6 album tracks, `.7zlaf` files,
     * raw demo resources, or header-sniffed 7ZLAF streams) or [StandardAudioDecoder.decodeProgressive].
     *
     * @param cancellation Cooperative cancellation flag checked during I/O and decode loops.
     * @param progressive When `true`, allows returning as soon as initial frames are ready while
     *   unpacking continues in the background.
     * @param includeArtwork When `true`, extracts embedded artwork unless already cached in
     *   [v6ArtworkCache].
     */
    private suspend fun decodeAudio(
        item: QueueItem,
        cancellation: AtomicBoolean,
        progressive: Boolean = false,
        includeArtwork: Boolean = true,
    ): DecodedAudio =
        if (item.isVirtualAlbumTrack) {
            val containerUri = Uri.parse(item.effectiveContainerUriString())
            val needsArt = includeArtwork && v6ArtworkCache.get(artCacheKey(item)) == null
            decodeSevenZlafUri(
                uri = containerUri,
                cancellation = cancellation,
                progressive = progressive,
                trackIndex = item.trackIndex ?: -1,
                includeArtwork = needsArt,
            )
        } else if (item.name.endsWith(".7zlaf", ignoreCase = true) ||
            item.uri.scheme == "android.resource" || hasSevenZlafHeader(item.uri)
        ) {
            val needsArt = includeArtwork && v6ArtworkCache.get(artCacheKey(item)) == null
            decodeSevenZlafUri(item.uri, cancellation, progressive = progressive, trackIndex = -1, includeArtwork = needsArt)
        } else {
            val needsArt = includeArtwork && v6ArtworkCache.get(artCacheKey(item)) == null
            standardAudioDecoder.decodeProgressive(
                uri = item.uri,
                cancelled = cancellation,
                progressive = progressive,
                includeArtwork = needsArt,
            )
        }

    /**
     * Extracts raw embedded artwork bytes for a 7ZLAF container [uri] (and optional v6
     * [trackIndex], or `-1` for single-track files). Attempts direct `file://` access, then a
     * positional SAF `FileChannel`, and finally falls back to staging a temporary copy in
     * [cacheDir].
     *
     * @return Raw embedded artwork bytes, or `null` if cancelled, unavailable, or unreadable.
     */
    private suspend fun extractSevenZlafArtworkUri(
        uri: Uri,
        trackIndex: Int,
        cancellation: AtomicBoolean,
    ): ByteArray? {
        if (cancellation.get()) return null
        if (uri.scheme == "file") {
            val directFile = uri.path?.let(::File)?.takeIf { it.isFile && it.canRead() }
            if (directFile != null) {
                return SevenZlafDecoder.extractEmbeddedArtworkFile(directFile, trackIndex, uri.toString())
            }
        }
        if (uri.scheme == "content") {
            val extracted = runCatching {
                contentResolver.openFileDescriptor(uri, "r")?.let { pfd ->
                    val len = pfd.statSize
                    if (len >= 40L) {
                        ParcelFileDescriptor.AutoCloseInputStream(pfd).use { s ->
                            SevenZlafDecoder.extractEmbeddedArtworkChannel(s.channel, len, trackIndex, uri.toString())
                        }
                    } else {
                        runCatching { pfd.close() }
                        null
                    }
                }
            }.getOrNull()
            if (extracted != null) return extracted
        }
        if (cancellation.get()) return null
        val staged = File.createTempFile("zlaf-artsrc-", ".7zlaf", cacheDir)
        return try {
            val source = contentResolver.openInputStream(uri) ?: return null
            source.use { stream ->
                BufferedOutputStream(staged.outputStream(), 65536).use { output ->
                    val buffer = ByteArray(65536)
                    while (true) {
                        currentCoroutineContext().ensureActive()
                        if (cancellation.get()) return null
                        val count = stream.read(buffer)
                        if (count < 0) break
                        output.write(buffer, 0, count)
                    }
                    output.flush()
                }
            }
            SevenZlafDecoder.extractEmbeddedArtworkFile(staged, trackIndex, uri.toString())
        } catch (_: IOException) {
            null
        } catch (_: SecurityException) {
            null
        } finally {
            staged.delete()
        }
    }

    /**
     * Decodes a 7ZLAF track (or v6 virtual album track when [trackIndex] >= 0) from [uri].
     *
     * Uses direct file I/O for readable `file://` URIs, a zero-copy positional SAF
     * `ParcelFileDescriptor` `FileChannel` for `content://` URIs (transferring stream ownership
     * so background progressive decoding never hits premature FD closure), and falls back to
     * staging a temporary file in [cacheDir].
     *
     * @throws IOException if the document stream cannot be opened or read.
     * @throws DecodeCancelled if [cancellation] is triggered while staging or decoding.
     * @throws DecodeOutOfMemory if the decoder exceeds its memory budget.
     */
    private suspend fun decodeSevenZlafUri(
        uri: Uri,
        cancellation: AtomicBoolean,
        progressive: Boolean,
        trackIndex: Int = -1,
        includeArtwork: Boolean = true,
    ): DecodedAudio {
        if (uri.scheme == "file") {
            val directFile = uri.path?.let(::File)?.takeIf { it.isFile && it.canRead() }
            if (directFile != null) {
                if (trackIndex >= 0 && AlbumManifestParser.isV6File(directFile)) {
                    return SevenZlafDecoder.decodeV6TrackFile(
                        inputFile = directFile,
                        trackIndex = trackIndex,
                        cancelled = cancellation,
                        cacheDir = cacheDir,
                        verifyChunkCrcs = verifyV6ChunkCrcs,
                        containerUriKey = uri.toString(),
                        includeArtwork = includeArtwork,
                        progressive = progressive,
                    )
                }
                return SevenZlafDecoder.decodeFile(
                    inputFile = directFile,
                    cancelled = cancellation,
                    cacheDir = cacheDir,
                    progressive = progressive,
                    trackIndex = trackIndex,
                    includeArtwork = includeArtwork,
                    verifyChunkCrcs = verifyV6ChunkCrcs,
                )
            }
        }
        // Fast path: positional FileChannel reads directly on SAF ParcelFileDescriptor (zero mmap leaks).
        // AutoCloseInputStream owns the ParcelFileDescriptor and stays open until background progressive
        // unpacking finishes, preventing premature FD closure and fdsan violations.
        if (uri.scheme == "content") {
            val directChannel = try {
                val pfd = contentResolver.openFileDescriptor(uri, "r")
                if (pfd != null) {
                    val len = pfd.statSize
                    if (len in 22L..Long.MAX_VALUE) {
                        val autoStream = ParcelFileDescriptor.AutoCloseInputStream(pfd)
                        try {
                            SevenZlafDecoder.decodeChannel(
                                channel = autoStream.channel,
                                length = len,
                                cancelled = cancellation,
                                cacheDir = cacheDir,
                                progressive = progressive,
                                trackIndex = trackIndex,
                                closeOnExit = autoStream,
                                containerUriKey = uri.toString(),
                                includeArtwork = includeArtwork,
                                verifyChunkCrcs = verifyV6ChunkCrcs,
                            )
                        } catch (t: Throwable) {
                            runCatching { autoStream.close() }
                            throw t
                        }
                    } else {
                        runCatching { pfd.close() }
                        null
                    }
                } else {
                    null
                }
            } catch (cancelled: DecodeCancelled) {
                throw cancelled
            } catch (badInput: IllegalArgumentException) {
                throw badInput
            } catch (budget: DecodeOutOfMemory) {
                throw budget
            } catch (oom: OutOfMemoryError) {
                throw oom
            } catch (_: Exception) {
                null
            }
            if (directChannel != null) return directChannel
        }
        val staged = File.createTempFile("zlaf-src-", ".7zlaf", cacheDir)
        try {
            val source = contentResolver.openInputStream(uri) ?: throw IOException("Cannot open selected document")
            source.use { stream ->
                BufferedOutputStream(staged.outputStream(), 65536).use { output ->
                    val buffer = ByteArray(65536)
                    while (true) {
                        currentCoroutineContext().ensureActive()
                        if (cancellation.get()) throw DecodeCancelled()
                        val count = stream.read(buffer)
                        if (count < 0) break
                        output.write(buffer, 0, count)
                    }
                    output.flush()
                }
            }
            if (trackIndex >= 0 && AlbumManifestParser.isV6File(staged)) {
                return SevenZlafDecoder.decodeV6TrackFile(
                    inputFile = staged,
                    trackIndex = trackIndex,
                    cancelled = cancellation,
                    cacheDir = cacheDir,
                    verifyChunkCrcs = verifyV6ChunkCrcs,
                    containerUriKey = uri.toString(),
                    includeArtwork = includeArtwork,
                )
            }
            return SevenZlafDecoder.decodeFile(
                inputFile = staged,
                cancelled = cancellation,
                cacheDir = cacheDir,
                progressive = progressive,
                trackIndex = trackIndex,
                includeArtwork = includeArtwork,
                verifyChunkCrcs = verifyV6ChunkCrcs,
            )
        } finally {
            staged.delete()
        }
    }

    /**
     * Peeks the first 5 bytes of [uri] to determine whether it begins with the 7ZLAF magic
     * header when the filename lacks a `.7zlaf` extension.
     *
     * @throws IOException if the content URI cannot be opened or read.
     */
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

    /** Signals cooperative cancellation and cancels the active track decode coroutine. */
    private fun cancelCurrentDecode() {
        currentDecodeCancellation?.set(true)
        currentDecodeJob?.cancel()
        currentDecodeCancellation = null
        currentDecodeJob = null
    }

    /** Releases the temporary PCM backing file of [currentAudio] and clears the reference. */
    private fun releaseCurrentAudio() {
        currentAudio?.let(::releaseAudioFile)
        currentAudio = null
    }

    /**
     * Stops any background progressive unpack associated with [audio] and deletes its temporary
     * PCM backing file on disk.
     */
    private fun releaseAudioFile(audio: DecodedAudio) {
        val prog = audio.progressive
        if (prog != null) {
            prog.cancelAndDeleteFile(audio.pcmFile)
        } else {
            audio.pcmFile?.let { file ->
                if (!file.delete() && file.exists()) Log.w(TAG, "Unable to remove cached audio")
            }
        }
    }

    /**
     * Cancels any in-flight prefetch coroutine, discards [preparedPrefetch] and any gapless-next
     * audio queued in [AudioEngine], and deletes all non-active temporary PCM files.
     */
    private fun cancelPrefetch() {
        val oldJob = prefetchJob
        prefetchCancellation?.set(true)
        if (oldJob != null && oldJob.isCompleted && !oldJob.isCancelled) {
            @OptIn(kotlinx.coroutines.ExperimentalCoroutinesApi::class)
            runCatching {
                val completed = oldJob.getCompleted()
                if (completed.pcmFile == null || completed.pcmFile != currentAudio?.pcmFile) {
                    releaseAudioFile(completed)
                }
            }
        }
        oldJob?.cancel()
        prefetchCancellation = null
        prefetchJob = null
        prefetchIndex = -1
        preparedPrefetch?.let { prep ->
            if (prep.audio !== currentAudio) releaseAudioFile(prep.audio)
            preparedPrefetch = null
        }
        val clearedAudio = audioEngine.clearGaplessNext()
        if (clearedAudio != null && clearedAudio !== currentAudio) {
            releaseAudioFile(clearedAudio)
        }
        val enqueued = gaplessEnqueuedAudio
        if (enqueued != null && enqueued !== currentAudio && enqueued !== clearedAudio && !audioEngine.hasActiveTrack()) {
            releaseAudioFile(enqueued)
        }
        gaplessEnqueuedAudio = null
        gaplessEnqueuedIndex = -1
    }

    /**
     * Resolves a validated `art_file` sibling document within [item]'s SAF tree, decompressing
     * `.7zart` payloads if necessary and caching results up to [ART_SIBLING_CACHE_MAX_BYTES] in
     * [artSiblingCache].
     *
     * @return Decoded artwork bytes, or `null` if invalid, missing, cancelled, or inaccessible.
     */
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
        artSiblingCache.get(cacheKey)?.let { return it }
        try {
            if (cancellation.get()) return null
            val childId = findChildDocumentId(treeUri, parentDocumentId, basename) ?: return null
            val childUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId)
            val raw = readDocumentBounded(childUri, MAX_SIDECAR_ART_BYTES, cancellation)
            val displayBytes = decodeArtFilePayload(basename, raw)
            if (displayBytes.size <= ART_SIBLING_CACHE_MAX_BYTES) {
                artSiblingCache.put(cacheKey, displayBytes)
            }
            return displayBytes
        } catch (error: SecurityException) {
            Log.w(TAG, "Unable to access art_file sibling (missing folder tree permission?)", error)
            return null
        } catch (error: IOException) {
            Log.w(TAG, "Unable to read art_file sibling", error)
            return null
        }
    }

    /**
     * Queries SAF child documents under [parentDocumentId] within [treeUri] for a case-insensitive
     * display-name match against [basename], returning its document ID or `null`.
     */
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

    /**
     * Reads a sidecar artwork document at [uri] within [MAX_SIDECAR_ART_BYTES] and decodes
     * `.7zart` payloads via [decodeArtFilePayload].
     */
    private suspend fun readArtworkPayload(uri: Uri, cancellation: AtomicBoolean, hintName: String): ByteArray {
        val raw = readDocumentBounded(uri, MAX_SIDECAR_ART_BYTES, cancellation)
        return decodeArtFilePayload(hintName, raw)
    }

    /** Decompresses [raw] via [ArtworkDecoder.decompressArtwork] if it is a `.7zart` payload; otherwise returns [raw]. */
    private fun decodeArtFilePayload(hintName: String, raw: ByteArray): ByteArray =
        if (is7zartPayload(raw) || hintName.endsWith(".7zart", ignoreCase = true)) {
            ArtworkDecoder.decompressArtwork(raw)
        } else {
            raw
        }

    /** Returns `true` if [data] starts with the 5-byte ASCII `"7ZART"` magic header. */
    private fun is7zartPayload(data: ByteArray): Boolean =
        data.size >= 5 &&
            data[0] == 0x37.toByte() &&
            data[1] == 0x5A.toByte() &&
            data[2] == 0x41.toByte() &&
            data[3] == 0x52.toByte() &&
            data[4] == 0x54.toByte()

    /**
     * Reads [uri] on `Dispatchers.IO` into memory while enforcing a hard [maxBytes] cap and
     * cooperative [cancellation].
     *
     * @throws IOException if the URI cannot be opened, [cancellation] is set, or the payload
     *   exceeds [maxBytes].
     */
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

    /**
     * Reads the full contents of a content or file [uri] via `contentResolver` on `Dispatchers.IO`.
     *
     * @throws IOException if [uri] cannot be opened or read.
     */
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

    /** Invalidates Media3 [player] state if initialized so notifications and controllers stay in sync. */
    private fun refreshPlayer() {
        if (::player.isInitialized) player.refresh()
    }

    /** Pushes the current [uiState] snapshot to the registered UI [listener]. */
    private fun publishState() {
        listener?.invoke(uiState)
    }

    /**
     * Builds a Media3 [MediaItem] for queue entry [item] at [index] using an opaque Android Auto
     * track ID and cached notification-sized artwork when available.
     */
    private fun buildOpaqueQueueMediaItem(index: Int, item: QueueItem): MediaItem {
        val art = if (index == uiState.currentIndex) {
            activeNotificationArtwork
        } else {
            v6ArtworkCache.get(artCacheKey(item))?.mediaSessionBytes
        }
        return AndroidAutoBrowseTree.buildTrackMediaItem(index, item, art)
    }

    /**
     * Returns a 0-indexed page slice of [items] for Media3 library callbacks, or an empty
     * [ImmutableList] when [page] is negative, [pageSize] is non-positive, or the slice starts
     * past the end of [items].
     */
    private fun paginate(items: List<MediaItem>, page: Int, pageSize: Int): ImmutableList<MediaItem> {
        if (items.isEmpty() || page < 0 || pageSize <= 0) return ImmutableList.of()
        val start = page.toLong() * pageSize.toLong()
        if (start >= items.size.toLong()) return ImmutableList.of()
        val end = minOf(items.size.toLong(), start + pageSize.toLong()).toInt()
        return ImmutableList.copyOf(items.subList(start.toInt(), end))
    }

    /**
     * [MediaLibrarySession.Callback] exposing the playback queue and album hierarchy to Android
     * Auto and verified external Media3 controllers via [AndroidAutoBrowseTree].
     *
     * Verifies caller authorization on connect, lazily hydrates the persisted queue before
     * serving browse/search/resumption queries, resolves opaque `zlaf:track:...` IDs against the
     * live queue without dropping virtual-track metadata, and attaches cached notification artwork.
     */
    private inner class ZlafLibraryCallback : MediaLibrarySession.Callback {
        /**
         * Validates [controller] against [AutomotiveCallerVerifier] and grants the default
         * Media3 session, library, and player command sets when allowed.
         */
        override fun onConnect(
            session: MediaSession,
            controller: MediaSession.ControllerInfo,
        ): MediaSession.ConnectionResult {
            if (!AutomotiveCallerVerifier.isAllowedController(this@ZlafMediaSessionService, controller)) {
                return MediaSession.ConnectionResult.reject()
            }
            return MediaSession.ConnectionResult.AcceptedResultBuilder(session)
                .setAvailableSessionCommands(MediaSession.ConnectionResult.DEFAULT_SESSION_AND_LIBRARY_COMMANDS)
                .setAvailablePlayerCommands(MediaSession.ConnectionResult.DEFAULT_PLAYER_COMMANDS)
                .build()
        }

        /** Returns the root browsable [MediaItem] and Android Auto root parameters. */
        override fun onGetLibraryRoot(
            session: MediaLibrarySession,
            browser: MediaSession.ControllerInfo,
            params: LibraryParams?,
        ): ListenableFuture<LibraryResult<MediaItem>> {
            val rootParams = AndroidAutoBrowseTree.buildRootParams(params)
            val rootItem = AndroidAutoBrowseTree.buildRootMediaItem()
            return Futures.immediateFuture(LibraryResult.ofItem(rootItem, rootParams))
        }

        /**
         * Returns a paginated slice of child browse nodes under [parentId], attaching cached
         * notification artwork to playable tracks and album containers (from their first track
         * with cached art). Returns [SessionError.ERROR_BAD_VALUE] for unknown parent IDs.
         */
        override fun onGetChildren(
            session: MediaLibrarySession,
            browser: MediaSession.ControllerInfo,
            parentId: String,
            page: Int,
            pageSize: Int,
            params: LibraryParams?,
        ): ListenableFuture<LibraryResult<ImmutableList<MediaItem>>> {
            hydrateQueueIfEmpty()
            val descriptors = AndroidAutoBrowseTree.toDescriptors(queue)
            val nodes = AndroidAutoBrowseTree.childrenNodes(
                parentId = parentId,
                tracks = descriptors,
                queueTitle = getString(R.string.auto_tab_queue),
                albumsTitle = getString(R.string.auto_tab_albums),
                unknownAlbumTitle = getString(R.string.auto_unknown_album),
            ) ?: return Futures.immediateFuture(LibraryResult.ofError(SessionError.ERROR_BAD_VALUE))

            val items = nodes.map { node ->
                val art = when {
                    !node.isBrowsable -> {
                        val idx = AndroidAutoBrowseTree.resolveTrackIndex(node.mediaId, descriptors)
                        queue.getOrNull(idx)?.let { qItem ->
                            if (idx == uiState.currentIndex) activeNotificationArtwork
                            else v6ArtworkCache.get(artCacheKey(qItem))?.mediaSessionBytes
                        }
                    }
                    node.mediaId.startsWith(AndroidAutoBrowseTree.ALBUM_PREFIX) -> {
                        val albumGroup = AndroidAutoBrowseTree.groupAlbums(
                            descriptors,
                            getString(R.string.auto_unknown_album),
                        ).firstOrNull { it.mediaId == node.mediaId }
                        albumGroup?.tracks?.firstNotNullOfOrNull { tr ->
                            queue.getOrNull(tr.index)?.let { qItem ->
                                if (tr.index == uiState.currentIndex) activeNotificationArtwork
                                else v6ArtworkCache.get(artCacheKey(qItem))?.mediaSessionBytes
                            }
                        }
                    }
                    else -> null
                }
                AndroidAutoBrowseTree.buildMediaItem(node, art)
            }
            return Futures.immediateFuture(LibraryResult.ofItemList(paginate(items, page, pageSize), params))
        }

        /**
         * Resolves a single browsable or playable item by [mediaId], attaching cached artwork for
         * playable tracks, or returns [SessionError.ERROR_BAD_VALUE] if unknown.
         */
        override fun onGetItem(
            session: MediaLibrarySession,
            browser: MediaSession.ControllerInfo,
            mediaId: String,
        ): ListenableFuture<LibraryResult<MediaItem>> {
            hydrateQueueIfEmpty()
            val descriptors = AndroidAutoBrowseTree.toDescriptors(queue)
            val node = AndroidAutoBrowseTree.resolveItemNode(
                mediaId = mediaId,
                tracks = descriptors,
                queueTitle = getString(R.string.auto_tab_queue),
                albumsTitle = getString(R.string.auto_tab_albums),
                unknownAlbumTitle = getString(R.string.auto_unknown_album),
            ) ?: return Futures.immediateFuture(LibraryResult.ofError(SessionError.ERROR_BAD_VALUE))
            val art = if (!node.isBrowsable) {
                val idx = AndroidAutoBrowseTree.resolveTrackIndex(node.mediaId, descriptors)
                queue.getOrNull(idx)?.let { qItem ->
                    if (idx == uiState.currentIndex) activeNotificationArtwork
                    else v6ArtworkCache.get(artCacheKey(qItem))?.mediaSessionBytes
                }
            } else {
                null
            }
            return Futures.immediateFuture(LibraryResult.ofItem(AndroidAutoBrowseTree.buildMediaItem(node, art), null))
        }

        /**
         * Searches the active queue via [AndroidAutoBrowseTree.searchTracks] and notifies
         * [browser] of the match count via [MediaLibrarySession.notifySearchResultChanged].
         */
        override fun onSearch(
            session: MediaLibrarySession,
            browser: MediaSession.ControllerInfo,
            query: String,
            params: LibraryParams?,
        ): ListenableFuture<LibraryResult<Void>> {
            hydrateQueueIfEmpty()
            val matches = AndroidAutoBrowseTree.searchTracks(query, AndroidAutoBrowseTree.toDescriptors(queue))
            session.notifySearchResultChanged(browser, query, matches.size, params)
            return Futures.immediateFuture(LibraryResult.ofVoid())
        }

        /** Returns a paginated list of opaque queue [MediaItem]s matching [query]. */
        override fun onGetSearchResult(
            session: MediaLibrarySession,
            browser: MediaSession.ControllerInfo,
            query: String,
            page: Int,
            pageSize: Int,
            params: LibraryParams?,
        ): ListenableFuture<LibraryResult<ImmutableList<MediaItem>>> {
            hydrateQueueIfEmpty()
            val matches = AndroidAutoBrowseTree.searchTracks(query, AndroidAutoBrowseTree.toDescriptors(queue))
            val items = matches.mapNotNull { tr ->
                queue.getOrNull(tr.index)?.let { qItem -> buildOpaqueQueueMediaItem(tr.index, qItem) }
            }
            return Futures.immediateFuture(LibraryResult.ofItemList(paginate(items, page, pageSize), params))
        }

        /**
         * Resolves incoming opaque track IDs in [mediaItems] against the active queue so Media3
         * receives fully populated queue items.
         */
        override fun onAddMediaItems(
            mediaSession: MediaSession,
            controller: MediaSession.ControllerInfo,
            mediaItems: MutableList<MediaItem>,
        ): ListenableFuture<MutableList<MediaItem>> {
            hydrateQueueIfEmpty()
            val descriptors = AndroidAutoBrowseTree.toDescriptors(queue)
            val resolved = mediaItems.map { incoming ->
                val idx = AndroidAutoBrowseTree.resolveTrackIndex(incoming.mediaId, descriptors)
                if (idx in queue.indices) {
                    buildOpaqueQueueMediaItem(idx, queue[idx])
                } else {
                    incoming
                }
            }.toMutableList()
            return Futures.immediateFuture(resolved)
        }

        /**
         * Maps an external selection (opaque Android Auto track ID or voice `searchQuery`) onto
         * the full live queue with the resolved start index so playback preserves queue context
         * and 7ZLAF v6 virtual-track metadata.
         */
        override fun onSetMediaItems(
            mediaSession: MediaSession,
            controller: MediaSession.ControllerInfo,
            mediaItems: MutableList<MediaItem>,
            startIndex: Int,
            startPositionMs: Long,
        ): ListenableFuture<MediaSession.MediaItemsWithStartPosition> {
            hydrateQueueIfEmpty()
            val descriptors = AndroidAutoBrowseTree.toDescriptors(queue)
            val candidate = mediaItems.getOrNull(startIndex) ?: mediaItems.firstOrNull()
            if (candidate != null && AndroidAutoBrowseTree.isOpaqueTrackId(candidate.mediaId)) {
                val resolvedIdx = AndroidAutoBrowseTree.resolveTrackIndex(candidate.mediaId, descriptors)
                if (resolvedIdx in queue.indices) {
                    val fullQueueItems = queue.mapIndexed(::buildOpaqueQueueMediaItem)
                    return Futures.immediateFuture(
                        MediaSession.MediaItemsWithStartPosition(
                            fullQueueItems,
                            resolvedIdx,
                            startPositionMs.coerceAtLeast(0L),
                        ),
                    )
                }
            }
            val searchQuery = candidate?.requestMetadata?.searchQuery
            if (!searchQuery.isNullOrBlank()) {
                val hit = AndroidAutoBrowseTree.searchTracks(searchQuery, descriptors).firstOrNull()
                if (hit != null && hit.index in queue.indices) {
                    val fullQueueItems = queue.mapIndexed(::buildOpaqueQueueMediaItem)
                    return Futures.immediateFuture(
                        MediaSession.MediaItemsWithStartPosition(fullQueueItems, hit.index, 0L),
                    )
                }
            }
            return Futures.immediateFuture(
                MediaSession.MediaItemsWithStartPosition(mediaItems, startIndex, startPositionMs),
            )
        }

        /**
         * Supplies the persisted queue and last known track/position (in ms) for system media
         * resumption (e.g., Bluetooth reconnect or Android Auto). Fails the future with
         * [UnsupportedOperationException] if the queue is empty.
         */
        override fun onPlaybackResumption(
            mediaSession: MediaSession,
            controller: MediaSession.ControllerInfo,
            isForPlayback: Boolean,
        ): ListenableFuture<MediaSession.MediaItemsWithStartPosition> {
            hydrateQueueIfEmpty()
            if (queue.isEmpty()) {
                return Futures.immediateFailedFuture(UnsupportedOperationException("Queue is empty"))
            }
            val fullQueueItems = queue.mapIndexed(::buildOpaqueQueueMediaItem)
            val resumeIdx = uiState.currentIndex.takeIf { it in queue.indices } ?: 0
            val resumePosMs = if (resumeIdx == uiState.currentIndex && uiState.sampleRate > 0) {
                (uiState.positionFrames.toLong() * 1_000L) / uiState.sampleRate.toLong()
            } else {
                0L
            }
            return Futures.immediateFuture(
                MediaSession.MediaItemsWithStartPosition(fullQueueItems, resumeIdx, resumePosMs),
            )
        }
    }

    /**
     * Media3 [SimpleBasePlayer] adapter running on the main looper that projects
     * [ZlafMediaSessionService] and [AudioEngine] state to system notifications, lock-screen
     * controls, and Android Auto.
     *
     * Caches active-track [MediaMetadata] by reference to avoid re-diffing artwork byte arrays,
     * extrapolates playhead position via [SimpleBasePlayer.PositionSupplier.getExtrapolating]
     * during active playback, and forwards transport commands back to the service.
     */
    private inner class ZlafPlayer : SimpleBasePlayer(Looper.getMainLooper()) {
        private var cachedActiveIndex = -1
        private var cachedActiveTitle = ""
        private var cachedActiveArtist = ""
        private var cachedActiveAlbum = ""
        private var cachedActiveArtworkRef: ByteArray? = null
        private var cachedActiveMetadata: MediaMetadata? = null

        /**
         * Returns memoized [MediaMetadata] for the active track, rebuilding only when track
         * index, text fields, or the notification artwork reference actually change.
         */
        private fun activeTrackMetadata(): MediaMetadata {
            val sessionArt = activeNotificationArtwork
            val existing = cachedActiveMetadata
            if (existing != null &&
                cachedActiveIndex == uiState.currentIndex &&
                cachedActiveTitle == uiState.title &&
                cachedActiveArtist == uiState.artist &&
                cachedActiveAlbum == uiState.album &&
                cachedActiveArtworkRef === sessionArt
            ) {
                return existing
            }
            val built = MediaMetadata.Builder()
                .setTitle(uiState.title)
                .setArtist(uiState.artist.ifBlank { null })
                .setAlbumTitle(uiState.album.ifBlank { null })
                .apply {
                    sessionArt?.let { setArtworkData(it, MediaMetadata.PICTURE_TYPE_FRONT_COVER) }
                }
                .build()
            cachedActiveIndex = uiState.currentIndex
            cachedActiveTitle = uiState.title
            cachedActiveArtist = uiState.artist
            cachedActiveAlbum = uiState.album
            cachedActiveArtworkRef = sessionArt
            cachedActiveMetadata = built
            return built
        }

        /**
         * Builds the immutable [SimpleBasePlayer.State] snapshot representing the full queue
         * timeline, available commands, playback state, extrapolated content position, repeat/
         * shuffle modes, and effective volume.
         */
        override fun getState(): State {
            val activeMeta = if (uiState.currentIndex in queue.indices) activeTrackMetadata() else null
            val tracks = queue.mapIndexed { index, item ->
                val metadata = if (index == uiState.currentIndex && activeMeta != null) {
                    activeMeta
                } else {
                    MediaMetadata.Builder()
                        .setTitle(item.displayTitle)
                        .setArtist(item.trackArtist?.takeIf(String::isNotBlank))
                        .setAlbumTitle(item.albumTitle?.takeIf(String::isNotBlank))
                        .setIsBrowsable(false)
                        .setIsPlayable(true)
                        .build()
                }
                val durationUs = when {
                    index == uiState.currentIndex && uiState.sampleRate > 0 && uiState.durationFrames > 0 ->
                        uiState.durationFrames * 1_000_000L / uiState.sampleRate
                    item.effectiveDurationMs > 0L ->
                        item.effectiveDurationMs * 1_000L
                    else -> C.TIME_UNSET
                }
                val opaqueId = AndroidAutoBrowseTree.trackId(index, item.uri.toString())
                val mediaItem = MediaItem.Builder()
                    .setMediaId(opaqueId)
                    .setMediaMetadata(metadata)
                    .build()
                SimpleBasePlayer.MediaItemData.Builder(opaqueId)
                    .setMediaItem(mediaItem)
                    .setMediaMetadata(metadata)
                    .setIsSeekable(index == uiState.currentIndex && currentAudio != null)
                    .setDurationUs(durationUs)
                    .build()
            }
            val commands = Player.Commands.Builder()
                .add(Player.COMMAND_PLAY_PAUSE)
                .add(Player.COMMAND_PREPARE)
                .add(Player.COMMAND_STOP)
                .add(Player.COMMAND_SEEK_TO_DEFAULT_POSITION)
                .add(Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM)
                .add(Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM)
                .add(Player.COMMAND_SEEK_TO_PREVIOUS)
                .add(Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM)
                .add(Player.COMMAND_SEEK_TO_NEXT)
                .add(Player.COMMAND_SEEK_TO_MEDIA_ITEM)
                .add(Player.COMMAND_SET_REPEAT_MODE)
                .add(Player.COMMAND_SET_SHUFFLE_MODE)
                .add(Player.COMMAND_GET_CURRENT_MEDIA_ITEM)
                .add(Player.COMMAND_GET_TIMELINE)
                .add(Player.COMMAND_GET_METADATA)
                .add(Player.COMMAND_GET_AUDIO_ATTRIBUTES)
                .add(Player.COMMAND_GET_VOLUME)
                .add(Player.COMMAND_SET_VOLUME)
                .build()
            val positionMs = if (uiState.sampleRate > 0) {
                uiState.positionFrames * 1_000L / uiState.sampleRate
            } else {
                0L
            }
            val playbackState = when {
                uiState.loading -> Player.STATE_BUFFERING
                uiState.currentIndex !in queue.indices || queue.isEmpty() -> Player.STATE_IDLE
                uiState.durationFrames > 0 &&
                    uiState.positionFrames >= uiState.durationFrames &&
                    !this@ZlafMediaSessionService.playWhenReady -> Player.STATE_ENDED
                else -> Player.STATE_READY
            }
            val positionSupplier = if (
                this@ZlafMediaSessionService.playWhenReady &&
                playbackState == Player.STATE_READY &&
                currentAudio != null
            ) {
                SimpleBasePlayer.PositionSupplier.getExtrapolating(positionMs, 1f)
            } else {
                SimpleBasePlayer.PositionSupplier.getConstant(positionMs)
            }
            return State.Builder()
                .setAvailableCommands(commands)
                .setAudioAttributes(AudioAttributes.DEFAULT)
                .setPlayWhenReady(
                    this@ZlafMediaSessionService.playWhenReady,
                    Player.PLAY_WHEN_READY_CHANGE_REASON_USER_REQUEST,
                )
                .setPlaybackState(playbackState)
                .setIsLoading(uiState.loading)
                .setPlaylist(tracks)
                .setCurrentMediaItemIndex(uiState.currentIndex)
                .setContentPositionMs(positionSupplier)
                .setRepeatMode(loopMode.repeatMode)
                .setShuffleModeEnabled(shuffleEnabled)
                .setVolume(if (preferences.muted) 0f else preferences.volume)
                .build()
        }

        /** Forwards play/pause state changes to [ZlafMediaSessionService.setPlayWhenReady]. */
        override fun handleSetPlayWhenReady(playWhenReady: Boolean): ListenableFuture<*> {
            this@ZlafMediaSessionService.setPlayWhenReady(playWhenReady)
            return Futures.immediateVoidFuture()
        }

        /** Prepares the active queue item if no decoded audio is currently loaded. */
        override fun handlePrepare(): ListenableFuture<*> {
            if (uiState.currentIndex in queue.indices && currentAudio == null) {
                selectTrack(uiState.currentIndex, uiState.positionFrames)
            }
            return Futures.immediateVoidFuture()
        }

        /** Pauses playback intent and stops [AudioEngine] output. */
        override fun handleStop(): ListenableFuture<*> {
            this@ZlafMediaSessionService.setPlayWhenReady(false)
            audioEngine.stop()
            return Futures.immediateVoidFuture()
        }

        /**
         * Switches to [mediaItemIndex] when seeking to another track, or converts [positionMs]
         * to PCM frames using the active sample rate and seeks within the current track.
         */
        override fun handleSeek(mediaItemIndex: Int, positionMs: Long, seekCommand: Int): ListenableFuture<*> {
            val safePosMs = if (positionMs == C.TIME_UNSET || positionMs < 0L) 0L else positionMs
            if (mediaItemIndex != uiState.currentIndex && mediaItemIndex in queue.indices) {
                selectTrack(mediaItemIndex, 0)
            } else if (uiState.sampleRate > 0) {
                val targetFrame = ((safePosMs * uiState.sampleRate.toLong()) / 1_000L)
                    .coerceIn(0L, uiState.durationFrames.toLong())
                    .toInt()
                seekToFrame(targetFrame)
            }
            return Futures.immediateVoidFuture()
        }

        /** Maps Media3 repeat modes to [LoopMode] and applies them via [setLoopMode]. */
        override fun handleSetRepeatMode(repeatMode: Int): ListenableFuture<*> {
            setLoopMode(LoopMode.fromRepeatMode(repeatMode))
            return Futures.immediateVoidFuture()
        }

        /** Forwards shuffle toggles to [setShuffle]. */
        override fun handleSetShuffleModeEnabled(shuffleModeEnabled: Boolean): ListenableFuture<*> {
            setShuffle(shuffleModeEnabled)
            return Futures.immediateVoidFuture()
        }

        /** Forwards linear volume changes to [setVolume]. */
        override fun handleSetVolume(volume: Float): ListenableFuture<*> {
            setVolume(volume)
            return Futures.immediateVoidFuture()
        }

        /**
         * Handles external playlist/item selection: when an opaque Android Auto track ID is
         * targeted, resolves and starts it directly within the existing persisted queue; otherwise
         * replaces the queue from the supplied [MediaItem] URIs and starts at [startIndex] /
         * [startPositionMs].
         */
        override fun handleSetMediaItems(
            mediaItems: List<MediaItem>,
            startIndex: Int,
            startPositionMs: Long,
        ): ListenableFuture<*> {
            // Preserve the full persisted queue and 7ZLAF v6 virtual-track metadata when an external
            // controller (e.g. Android Auto) selects an opaque `zlaf:track:<index>:<sha256_16>` ID.
            val targetMediaItem = mediaItems.getOrNull(startIndex) ?: mediaItems.firstOrNull()
            if (targetMediaItem != null && AndroidAutoBrowseTree.isOpaqueTrackId(targetMediaItem.mediaId)) {
                hydrateQueueIfEmpty()
                val descriptors = AndroidAutoBrowseTree.toDescriptors(queue)
                val resolvedIdx = AndroidAutoBrowseTree.resolveTrackIndex(targetMediaItem.mediaId, descriptors)
                if (resolvedIdx in queue.indices) {
                    val targetItem = queue[resolvedIdx]
                    val startFrame = if (startPositionMs != C.TIME_UNSET && startPositionMs > 0L) {
                        val sr = targetItem.sampleRate.takeIf { it > 0 } ?: uiState.sampleRate
                        if (sr > 0) {
                            ((startPositionMs * sr.toLong()) / 1_000L)
                                .coerceIn(0L, Int.MAX_VALUE.toLong())
                                .toInt()
                        } else {
                            0
                        }
                    } else {
                        0
                    }
                    if (startFrame == 0) playAt(resolvedIdx) else selectTrack(resolvedIdx, startFrame)
                    return Futures.immediateVoidFuture()
                }
            }
            val items = mediaItems.mapNotNull { mediaItem ->
                val uri = mediaItem.localConfiguration?.uri ?: return@mapNotNull null
                val name = mediaItem.mediaMetadata.title?.toString()
                    ?.takeIf(String::isNotBlank)
                    ?: uri.lastPathSegment?.substringAfterLast('/')?.takeIf(String::isNotBlank)
                    ?: "Track"
                QueueItem(uri, name)
            }
            if (items.isNotEmpty()) {
                setQueue(items)
                val index = startIndex.takeIf { it in items.indices } ?: 0
                val startFrame = if (startPositionMs != C.TIME_UNSET && startPositionMs > 0L && uiState.sampleRate > 0) {
                    ((startPositionMs * uiState.sampleRate.toLong()) / 1_000L)
                        .coerceIn(0L, Int.MAX_VALUE.toLong())
                        .toInt()
                } else {
                    0
                }
                selectTrack(index, startFrame)
            }
            return Futures.immediateVoidFuture()
        }

        /** Exposes [SimpleBasePlayer.invalidateState] to trigger a fresh [getState] publish. */
        fun refresh() = invalidateState()
    }

    companion object {
        private const val TAG = "ZlafMediaSessionService"
        private const val NOTIFICATION_CHANNEL_ID = "7zlaf_playback"
        private const val ART_SIBLING_CACHE_MAX_BYTES = 4 * 1024 * 1024
        private const val V6_ART_CACHE_MAX_BYTES = 4 * 1024 * 1024
        private const val MAX_SIDECAR_ART_BYTES = 32 * 1024 * 1024
    }
}