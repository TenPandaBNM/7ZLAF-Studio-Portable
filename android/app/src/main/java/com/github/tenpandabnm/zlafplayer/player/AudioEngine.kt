package com.github.tenpandabnm.zlafplayer.player

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioTrack
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import com.github.tenpandabnm.zlafplayer.decoder.DecodedAudio
import java.io.IOException
import java.io.RandomAccessFile
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock
import kotlin.math.abs

class AudioEngine {
    private val mainHandler = Handler(Looper.getMainLooper())
    private val stateLock = ReentrantLock()
    private val stateCondition = stateLock.newCondition()

    private var audioManager: AudioManager? = null
    private var focusRequest: AudioFocusRequest? = null
    @Volatile
    private var hasAudioFocus: Boolean = false
    @Volatile
    private var focusDelayed: Boolean = false
    @Volatile
    private var resumeOnFocusGain: Boolean = false
    @Volatile
    private var duckMultiplier: Float = 1f

    @Volatile
    private var track: AudioTrack? = null
    @Volatile
    private var playbackThread: Thread? = null
    @Volatile
    private var stopToken: AtomicBoolean? = null
    @Volatile
    private var shouldPlay: Boolean = true
    @Volatile
    private var activeBaseStartFrame: Int = 0
    @Volatile
    private var activeNumFrames: Int = 0
    @Volatile
    private var activeWrittenFrames: Long = 0L
    @Volatile
    private var activeSampleRate: Int = 0

    private var currentAudio: DecodedAudio? = null
    private var startFrame = 0
    private val equalizer = RbjPeakingEqualizer()
    val spectrumTap = SpectrumTap(1 shl 18).apply {
        realtimeNanosProvider = SystemClock::elapsedRealtimeNanos
    }

    private val focusChangeListener = AudioManager.OnAudioFocusChangeListener { change ->
        when (change) {
            AudioManager.AUDIOFOCUS_GAIN -> {
                hasAudioFocus = true
                focusDelayed = false
                duckMultiplier = 1f
                track?.setVolume(effectiveVolume())
                if (resumeOnFocusGain) {
                    resumeOnFocusGain = false
                    val cb = onFocusResumeRequested
                    if (cb != null) cb() else resume()
                }
            }
            AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK -> {
                duckMultiplier = DUCK_GAIN
                track?.setVolume(effectiveVolume())
            }
            AudioManager.AUDIOFOCUS_LOSS_TRANSIENT -> {
                if (shouldPlay) resumeOnFocusGain = true
                hasAudioFocus = false
                val cb = onFocusPauseRequested
                if (cb != null) cb(true) else pause()
            }
            AudioManager.AUDIOFOCUS_LOSS -> {
                resumeOnFocusGain = false
                hasAudioFocus = false
                focusDelayed = false
                duckMultiplier = 1f
                track?.setVolume(effectiveVolume())
                abandonAudioFocus()
                val cb = onFocusPauseRequested
                if (cb != null) cb(false) else pause()
            }
        }
    }

    fun attachContext(context: Context) {
        val manager = context.applicationContext.getSystemService(AudioManager::class.java)
        audioManager = manager
        if (focusRequest == null) {
            focusRequest = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(
                    AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                        .build(),
                )
                .setWillPauseWhenDucked(false)
                .setAcceptsDelayedFocusGain(true)
                .setOnAudioFocusChangeListener(focusChangeListener, mainHandler)
                .build()
        }
    }

    private fun requestAudioFocus(): Boolean {
        val manager = audioManager ?: return true
        val req = focusRequest ?: return true
        if (hasAudioFocus) return true
        return when (manager.requestAudioFocus(req)) {
            AudioManager.AUDIOFOCUS_REQUEST_GRANTED -> {
                hasAudioFocus = true
                focusDelayed = false
                duckMultiplier = 1f
                true
            }
            AudioManager.AUDIOFOCUS_REQUEST_DELAYED -> {
                hasAudioFocus = false
                focusDelayed = true
                resumeOnFocusGain = true
                false
            }
            else -> {
                hasAudioFocus = false
                focusDelayed = false
                false
            }
        }
    }

    private fun abandonAudioFocus() {
        val manager = audioManager ?: return
        val req = focusRequest ?: return
        hasAudioFocus = false
        focusDelayed = false
        runCatching { manager.abandonAudioFocusRequest(req) }
    }

    private class GaplessEntry(
        val audio: DecodedAudio,
        val replayGainLinear: Float,
        val onTransition: () -> Unit,
    )

    private class TrackBoundary(
        val headFrame: Long,
        val numFrames: Int,
        val onTransition: () -> Unit,
    )

    @Volatile
    private var gaplessNext: GaplessEntry? = null

    private var acceptingGapless: Boolean = false

    @Volatile
    private var activeReplayGainLinear: Float = 1f

    @Volatile
    private var activeHeadOrigin: Long = 0L

    @Volatile
    var spectrumEnabled: Boolean = true

    @Volatile
    var replayGainLinear: Float = 1f
        set(value) {
            field = if (value.isFinite() && value > 0f) value else 1f
            activeReplayGainLinear = field
        }

    @Volatile
    var volume: Float = 1f
        set(value) {
            field = value.coerceIn(0f, 1f)
            track?.setVolume(effectiveVolume())
        }

    @Volatile
    var muted: Boolean = false
        set(value) {
            field = value
            track?.setVolume(effectiveVolume())
        }

    @Volatile
    var eqSettings: EqSettings = EqSettings.OFF
        set(value) {
            field = value
            currentAudio?.let { equalizer.configure(it.sampleRate, it.channels, value) }
        }

    @Volatile
    var dspBypass: Boolean = false
        set(value) {
            field = value
            track?.setVolume(effectiveVolume())
        }

    var onPositionChanged: ((Int, Int) -> Unit)? = null
    var onCompleted: (() -> Unit)? = null
    var onPlaybackError: ((Exception) -> Unit)? = null
    var onFocusPauseRequested: ((resumeOnGain: Boolean) -> Unit)? = null
    var onFocusResumeRequested: (() -> Unit)? = null

    private fun effectiveVolume(): Float =
        if (muted) 0f else (if (dspBypass) 1f else volume) * duckMultiplier

    fun hasActiveTrack(): Boolean =
        track != null && playbackThread?.isAlive == true && stopToken?.get() == false

    fun enqueueGaplessNext(audio: DecodedAudio, replayGainLinear: Float = 1f, onTransition: () -> Unit): Boolean {
        val cleanGain = if (replayGainLinear.isFinite() && replayGainLinear > 0f) replayGainLinear else 1f
        return stateLock.withLock {
            if (!acceptingGapless || track == null || stopToken?.get() != false) {
                false
            } else {
                gaplessNext = GaplessEntry(audio, cleanGain, onTransition)
                true
            }
        }
    }

    fun clearGaplessNext(): DecodedAudio? =
        stateLock.withLock {
            val removed = gaplessNext?.audio
            gaplessNext = null
            removed
        }

    fun currentPlayedFrame(): Int? {
        val activeTrack = track ?: return null
        val total = activeNumFrames
        if (total <= 0 || activeTrack.state != AudioTrack.STATE_INITIALIZED) return null
        val base = activeBaseStartFrame
        val headOrigin = activeHeadOrigin
        val head = runCatching { activeTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL }
            .getOrDefault(0L)
        return (base.toLong() + (head - headOrigin).coerceAtLeast(0L))
            .coerceIn(base.toLong(), total.toLong())
            .toInt()
    }

    private fun awaitShouldPlay(cancelled: AtomicBoolean): Boolean {
        if (cancelled.get()) return false
        if (shouldPlay) return true
        stateLock.withLock {
            while (!shouldPlay && !cancelled.get()) {
                try {
                    stateCondition.await(50L, TimeUnit.MILLISECONDS)
                } catch (_: InterruptedException) {
                    if (cancelled.get()) return false
                }
            }
            return !cancelled.get()
        }
    }

    fun play(audio: DecodedAudio, fromFrame: Int = 0) {
        stop(keepSpectrum = false, clearAudio = true)
        val focusGranted = requestAudioFocus()
        currentAudio = audio
        startFrame = fromFrame.coerceIn(0, audio.numFrames)
        equalizer.configure(audio.sampleRate, audio.channels, eqSettings)
        equalizer.reset()
        spectrumTap.clear()
        activeSampleRate = audio.sampleRate
        activeWrittenFrames = 0L

        val encoding = when (audio.sampleWidth) {
            1 -> AudioFormat.ENCODING_PCM_8BIT
            2 -> AudioFormat.ENCODING_PCM_16BIT
            3, 4 -> AudioFormat.ENCODING_PCM_FLOAT
            else -> throw IOException("Unsupported ${audio.sampleWidth * 8}-bit PCM")
        }
        val channelMask = when (audio.channels) {
            1 -> AudioFormat.CHANNEL_OUT_MONO
            2 -> AudioFormat.CHANNEL_OUT_STEREO
            else -> throw IOException("Unsupported channel count: ${audio.channels}")
        }
        val format = AudioFormat.Builder()
            .setEncoding(encoding)
            .setSampleRate(audio.sampleRate)
            .setChannelMask(channelMask)
            .build()
        val minBytes = AudioTrack.getMinBufferSize(audio.sampleRate, channelMask, encoding)
        if (minBytes <= 0) throw IOException("AudioTrack cannot play this sample rate and PCM format")
        val outputBytesPerSample = if (encoding == AudioFormat.ENCODING_PCM_FLOAT) 4 else audio.sampleWidth
        // Allocate a ~1.0 s AudioFlinger shared-memory buffer (>= 4x minBytes) so high-rate DAP mixers
        // (e.g. HiBy 192 kHz / 1 ms FastMixer) have ample headroom against scheduling jitter.
        val bufferBytes = maxOf(
            minBytes * 4,
            audio.sampleRate * audio.channels * outputBytesPerSample,
        )
        val newTrack = AudioTrack.Builder()
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build(),
            )
            .setAudioFormat(format)
            .setBufferSizeInBytes(bufferBytes)
            .setTransferMode(AudioTrack.MODE_STREAM)
            .build()
        if (newTrack.state != AudioTrack.STATE_INITIALIZED) {
            newTrack.release()
            throw IOException("AudioTrack initialization failed")
        }
        newTrack.setVolume(effectiveVolume())
        val baseStartFrame = startFrame
        activeBaseStartFrame = baseStartFrame
        activeNumFrames = audio.numFrames
        activeHeadOrigin = 0L
        activeReplayGainLinear = replayGainLinear
        track = newTrack
        onPositionChanged?.invoke(baseStartFrame, audio.numFrames)

        val frameSize = audio.channels * audio.sampleWidth
        val chunkFrames = PLAYBACK_CHUNK_FRAMES
        val floatScratch = FloatArray(audio.channels * chunkFrames)
        val writeByteScratch = if (encoding == AudioFormat.ENCODING_PCM_FLOAT) {
            ByteArray(0)
        } else {
            ByteArray(audio.channels * chunkFrames * audio.sampleWidth)
        }
        val cancelled = AtomicBoolean(false)
        val trackReleased = AtomicBoolean(false)
        fun releaseTrackOnce() {
            if (trackReleased.compareAndSet(false, true)) {
                runCatching { newTrack.release() }
            }
        }
        stateLock.withLock {
            stopToken = cancelled
            shouldPlay = focusGranted
            gaplessNext = null
            acceptingGapless = true
        }
        if (spectrumEnabled) {
            spectrumTap.publishAnchor(
                writtenFrames = 0L,
                playbackHeadFrames = 0L,
                anchorRealtimeNs = SystemClock.elapsedRealtimeNanos(),
                sampleRate = audio.sampleRate,
                playing = false,
            )
        }

        val worker = Thread(
            {
                Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO)
                var startedPlayback = false
                val prefillTargetFrames = minOf(
                    audio.numFrames - baseStartFrame,
                    maxOf(chunkFrames * 2, audio.sampleRate / 4),
                )
                val uiPostPending = AtomicBoolean(false)
                val latestPlayedForUi = AtomicInteger(baseStartFrame)
                val latestDurationForUi = AtomicInteger(audio.numFrames)
                var lastUiPostElapsedMs = 0L
                var currentSegAudio = audio
                var currentSegBaseFrame = baseStartFrame
                var currentSegHeadOrigin = 0L
                var totalFramesWrittenOnTrack = 0L
                val pendingBoundaries = ArrayDeque<TrackBoundary>()

                fun drainCrossedBoundaries(head: Long) {
                    while (pendingBoundaries.isNotEmpty() && head >= pendingBoundaries.first().headFrame) {
                        val crossed = pendingBoundaries.removeFirst()
                        currentSegHeadOrigin = crossed.headFrame
                        currentSegBaseFrame = 0
                        activeHeadOrigin = crossed.headFrame
                        activeBaseStartFrame = 0
                        activeNumFrames = crossed.numFrames
                        latestDurationForUi.set(crossed.numFrames)
                        mainHandler.post {
                            if (!cancelled.get() && track === newTrack) {
                                crossed.onTransition()
                            }
                        }
                    }
                }

                fun schedulePositionPublish(played: Int, duration: Int, force: Boolean = false) {
                    if (cancelled.get() || !shouldPlay) return
                    val now = SystemClock.elapsedRealtime()
                    if (!force && now - lastUiPostElapsedMs < POSITION_PUBLISH_INTERVAL_MS) return
                    lastUiPostElapsedMs = now
                    latestPlayedForUi.set(played)
                    latestDurationForUi.set(duration)
                    if (uiPostPending.compareAndSet(false, true)) {
                        mainHandler.post {
                            uiPostPending.set(false)
                            if (!cancelled.get() && shouldPlay && track === newTrack) {
                                onPositionChanged?.invoke(latestPlayedForUi.get(), latestDurationForUi.get())
                            }
                        }
                    }
                }

                fun trackPlayedFrame(): Int {
                    val head = newTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL
                    drainCrossedBoundaries(head)
                    val segDur = activeNumFrames.toLong()
                    return (currentSegBaseFrame.toLong() + (head - currentSegHeadOrigin).coerceAtLeast(0L))
                        .coerceIn(currentSegBaseFrame.toLong(), segDur.coerceAtLeast(currentSegBaseFrame.toLong()))
                        .toInt()
                }

                fun ensurePlayingWhenReady() {
                    if (startedPlayback && shouldPlay && !cancelled.get() &&
                        newTrack.playState != AudioTrack.PLAYSTATE_PLAYING
                    ) {
                        newTrack.play()
                    }
                }

                fun publishSpectrumAnchor(writtenOnTrack: Long, headNow: Long, isPlaying: Boolean) {
                    if (!spectrumEnabled) return
                    activeWrittenFrames = writtenOnTrack
                    spectrumTap.publishAnchor(
                        writtenFrames = writtenOnTrack,
                        playbackHeadFrames = headNow,
                        anchorRealtimeNs = SystemClock.elapsedRealtimeNanos(),
                        sampleRate = audio.sampleRate,
                        playing = isPlaying,
                    )
                }

                fun startTrackIfReady(writtenOnTrack: Long, finishedWriting: Boolean, forceStart: Boolean = false) {
                    if (!startedPlayback && !cancelled.get()) {
                        if (forceStart || writtenOnTrack >= prefillTargetFrames.toLong() || finishedWriting) {
                            startedPlayback = true
                            if (shouldPlay) {
                                newTrack.play()
                                publishSpectrumAnchor(writtenOnTrack, newTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL, true)
                            }
                        }
                    } else {
                        ensurePlayingWhenReady()
                    }
                }

                val onZeroWrite: () -> Unit = {
                    if (!cancelled.get() && shouldPlay) {
                        if (!startedPlayback) {
                            startedPlayback = true
                            newTrack.play()
                        } else if (newTrack.playState != AudioTrack.PLAYSTATE_PLAYING) {
                            newTrack.play()
                        } else {
                            try {
                                Thread.sleep(5L)
                            } catch (_: InterruptedException) {
                            }
                        }
                    }
                }

                try {
                    var segStartFrame = baseStartFrame
                    while (!cancelled.get()) {
                        val segAudio = currentSegAudio
                        var writtenFrames = segStartFrame
                        if (segAudio.pcmFile != null) {
                            val prog = segAudio.progressive
                            if (prog != null && segStartFrame > 0) {
                                val seekTarget = minOf(segAudio.numFrames, segStartFrame + chunkFrames)
                                if (!prog.awaitFrames(seekTarget, cancelled)) return@Thread
                            }
                            RandomAccessFile(segAudio.pcmFile, "r").use { input ->
                                input.seek(segStartFrame.toLong() * frameSize.toLong())
                                val buffer = ByteArray(frameSize * chunkFrames)
                                while (writtenFrames < segAudio.numFrames && !cancelled.get()) {
                                    if (!awaitShouldPlay(cancelled)) break
                                    ensurePlayingWhenReady()
                                    val frames = minOf(chunkFrames, segAudio.numFrames - writtenFrames)
                                    if (prog != null && !prog.awaitFrames(writtenFrames + frames, cancelled)) {
                                        if (!cancelled.get() && prog.isCompleted) {
                                            val availBytes = (input.length() - input.filePointer).coerceAtLeast(0L)
                                            val availFrames = (availBytes / frameSize.toLong()).toInt()
                                            if (availFrames > 0) {
                                                val tailBytes = availFrames * frameSize
                                                input.readFully(buffer, 0, tailBytes)
                                                val tailOk = processAndWriteChunk(
                                                    audioTrack = newTrack,
                                                    pcm = buffer,
                                                    offset = 0,
                                                    byteCount = tailBytes,
                                                    sampleWidth = segAudio.sampleWidth,
                                                    channels = segAudio.channels,
                                                    encoding = encoding,
                                                    floatScratch = floatScratch,
                                                    writeByteScratch = writeByteScratch,
                                                    cancelled = cancelled,
                                                    onBeforeWrite = ::ensurePlayingWhenReady,
                                                    onZeroWrite = onZeroWrite,
                                                )
                                                if (tailOk && !cancelled.get()) {
                                                    writtenFrames += availFrames
                                                    totalFramesWrittenOnTrack += availFrames.toLong()
                                                    activeNumFrames = writtenFrames
                                                    startTrackIfReady(totalFramesWrittenOnTrack, true)
                                                    val headNow = if (startedPlayback) (newTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL) else 0L
                                                    publishSpectrumAnchor(totalFramesWrittenOnTrack, headNow, startedPlayback && shouldPlay)
                                                }
                                            }
                                            activeNumFrames = writtenFrames
                                        }
                                        break
                                    }
                                    val availableBytes = if (prog != null) (input.length() - input.filePointer).coerceAtLeast(0L) else (frames * frameSize).toLong()
                                    val safeFrames = if (prog != null && prog.isCompleted) {
                                        minOf(frames, (availableBytes / frameSize.toLong()).toInt())
                                    } else {
                                        frames
                                    }
                                    if (safeFrames <= 0) {
                                        activeNumFrames = writtenFrames
                                        break
                                    }
                                    val byteCount = safeFrames * frameSize
                                    input.readFully(buffer, 0, byteCount)
                                    val completedChunk = processAndWriteChunk(
                                        audioTrack = newTrack,
                                        pcm = buffer,
                                        offset = 0,
                                        byteCount = byteCount,
                                        sampleWidth = segAudio.sampleWidth,
                                        channels = segAudio.channels,
                                        encoding = encoding,
                                        floatScratch = floatScratch,
                                        writeByteScratch = writeByteScratch,
                                        cancelled = cancelled,
                                        onBeforeWrite = ::ensurePlayingWhenReady,
                                        onZeroWrite = onZeroWrite,
                                    )
                                    if (!completedChunk || cancelled.get()) break
                                    writtenFrames += safeFrames
                                    totalFramesWrittenOnTrack += safeFrames.toLong()
                                    startTrackIfReady(totalFramesWrittenOnTrack, false)
                                    val headNow = if (startedPlayback) (newTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL) else 0L
                                    publishSpectrumAnchor(totalFramesWrittenOnTrack, headNow, startedPlayback && shouldPlay)
                                    if (startedPlayback && shouldPlay) {
                                        schedulePositionPublish(trackPlayedFrame(), activeNumFrames)
                                    }
                                }
                            }
                        } else {
                            var offset = segStartFrame * frameSize
                            val maxBytes = frameSize * chunkFrames
                            while (offset < segAudio.pcm.size && !cancelled.get()) {
                                if (!awaitShouldPlay(cancelled)) break
                                ensurePlayingWhenReady()
                                val count = minOf(maxBytes, segAudio.pcm.size - offset)
                                val completedChunk = processAndWriteChunk(
                                    audioTrack = newTrack,
                                    pcm = segAudio.pcm,
                                    offset = offset,
                                    byteCount = count,
                                    sampleWidth = segAudio.sampleWidth,
                                    channels = segAudio.channels,
                                    encoding = encoding,
                                    floatScratch = floatScratch,
                                    writeByteScratch = writeByteScratch,
                                    cancelled = cancelled,
                                    onBeforeWrite = ::ensurePlayingWhenReady,
                                    onZeroWrite = onZeroWrite,
                                )
                                if (!completedChunk || cancelled.get()) break
                                offset += count
                                val framesInChunk = count / frameSize
                                writtenFrames = (offset / frameSize).coerceAtMost(segAudio.numFrames)
                                totalFramesWrittenOnTrack += framesInChunk.toLong()
                                startTrackIfReady(totalFramesWrittenOnTrack, false)
                                val headNow = if (startedPlayback) (newTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL) else 0L
                                publishSpectrumAnchor(totalFramesWrittenOnTrack, headNow, startedPlayback && shouldPlay)
                                if (startedPlayback && shouldPlay) {
                                    schedulePositionPublish(trackPlayedFrame(), activeNumFrames)
                                }
                            }
                        }
                        if (cancelled.get() || writtenFrames < segAudio.numFrames) {
                            stateLock.withLock {
                                if (stopToken === cancelled) acceptingGapless = false
                            }
                            break
                        }

                        // Check if a format-compatible gapless successor is already decoded and queued.
                        val nextEntry = stateLock.withLock {
                            val candidate = gaplessNext
                            if (candidate != null &&
                                candidate.audio.sampleRate == audio.sampleRate &&
                                candidate.audio.channels == audio.channels &&
                                candidate.audio.sampleWidth == audio.sampleWidth
                            ) {
                                gaplessNext = null
                                candidate
                            } else {
                                if (stopToken === cancelled) acceptingGapless = false
                                null
                            }
                        }
                        if (nextEntry != null) {
                            val boundaryHead = totalFramesWrittenOnTrack
                            pendingBoundaries.addLast(
                                TrackBoundary(
                                    headFrame = boundaryHead,
                                    numFrames = nextEntry.audio.numFrames,
                                    onTransition = nextEntry.onTransition,
                                ),
                            )
                            currentSegAudio = nextEntry.audio
                            currentAudio = nextEntry.audio
                            activeReplayGainLinear = nextEntry.replayGainLinear
                            replayGainLinear = nextEntry.replayGainLinear
                            segStartFrame = 0
                            continue
                        }
                        break
                    }
                    startTrackIfReady(totalFramesWrittenOnTrack, finishedWriting = true)
                    if (!cancelled.get() && totalFramesWrittenOnTrack > 0L) {
                        val targetHead = totalFramesWrittenOnTrack
                        var lastHead = -1L
                        var stallTicks = 0
                        while (!cancelled.get()) {
                            if (!shouldPlay || newTrack.playState == AudioTrack.PLAYSTATE_PAUSED) {
                                stallTicks = 0
                                if (!awaitShouldPlay(cancelled)) break
                                ensurePlayingWhenReady()
                                continue
                            }
                            if (newTrack.playState != AudioTrack.PLAYSTATE_PLAYING) {
                                break
                            }
                            val head = newTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL
                            publishSpectrumAnchor(targetHead, head, shouldPlay)
                            drainCrossedBoundaries(head)
                            val played = (currentSegBaseFrame.toLong() + (head - currentSegHeadOrigin).coerceAtLeast(0L))
                                .coerceIn(currentSegBaseFrame.toLong(), activeNumFrames.toLong())
                                .toInt()
                            schedulePositionPublish(played, activeNumFrames)
                            if (head >= targetHead) break
                            if (head == lastHead) {
                                stallTicks++
                                if (stallTicks >= 25) break
                            } else {
                                lastHead = head
                                stallTicks = 0
                            }
                            Thread.sleep(20)
                        }
                        if (!cancelled.get()) {
                            val finalDur = activeNumFrames
                            drainCrossedBoundaries(Long.MAX_VALUE)
                            mainHandler.post {
                                if (!cancelled.get() && track === newTrack) {
                                    onPositionChanged?.invoke(finalDur, finalDur)
                                    onCompleted?.invoke()
                                }
                            }
                        }
                    }
                } catch (_: InterruptedException) {
                    // Normal stop/seek interruption.
                } catch (oom: OutOfMemoryError) {
                    if (!cancelled.get()) {
                        val err = IOException("Out of memory during audio playback", oom)
                        mainHandler.post {
                            if (!cancelled.get() && track === newTrack) onPlaybackError?.invoke(err)
                        }
                    }
                } catch (error: Exception) {
                    if (!cancelled.get()) {
                        mainHandler.post {
                            if (!cancelled.get() && track === newTrack) onPlaybackError?.invoke(error)
                        }
                    }
                } finally {
                    stateLock.withLock {
                        if (stopToken === cancelled) acceptingGapless = false
                    }
                    releaseTrackOnce()
                }
            },
            "ZlafUrgentAudio",
        )
        worker.isDaemon = true
        playbackThread = worker
        try {
            worker.start()
        } catch (t: Throwable) {
            stateLock.withLock {
                if (stopToken === cancelled) {
                    stopToken = null
                    acceptingGapless = false
                }
                if (playbackThread === worker) playbackThread = null
                if (track === newTrack) track = null
            }
            releaseTrackOnce()
            throw t
        }
    }

    fun pause(): Int? {
        val activeTrack = stateLock.withLock {
            shouldPlay = false
            stateCondition.signalAll()
            track
        }
        if (activeTrack != null && activeTrack.state == AudioTrack.STATE_INITIALIZED) {
            runCatching { activeTrack.pause() }
            if (spectrumEnabled && activeSampleRate > 0) {
                val headNow = runCatching { activeTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL }.getOrDefault(0L)
                spectrumTap.publishAnchor(
                    writtenFrames = activeWrittenFrames,
                    playbackHeadFrames = headNow,
                    anchorRealtimeNs = SystemClock.elapsedRealtimeNanos(),
                    sampleRate = activeSampleRate,
                    playing = false,
                )
            }
        }
        stateLock.withLock {
            stateCondition.signalAll()
        }
        return currentPlayedFrame()
    }

    fun resume() {
        val focusGranted = requestAudioFocus()
        if (!focusGranted) {
            return
        }
        val activeTrack = stateLock.withLock {
            shouldPlay = true
            stateCondition.signalAll()
            track
        }
        if (activeTrack != null && activeTrack.state == AudioTrack.STATE_INITIALIZED) {
            runCatching { activeTrack.play() }
            if (spectrumEnabled && activeSampleRate > 0) {
                val headNow = runCatching { activeTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL }.getOrDefault(0L)
                spectrumTap.publishAnchor(
                    writtenFrames = activeWrittenFrames,
                    playbackHeadFrames = headNow,
                    anchorRealtimeNs = SystemClock.elapsedRealtimeNanos(),
                    sampleRate = activeSampleRate,
                    playing = true,
                )
            }
        }
        stateLock.withLock {
            stateCondition.signalAll()
        }
    }

    fun seek(frame: Int) {
        val audio = currentAudio ?: return
        play(audio, frame)
    }

    fun stop(keepSpectrum: Boolean = true, clearAudio: Boolean = true) {
        val oldThread: Thread?
        val oldTrack: AudioTrack?
        stateLock.withLock {
            stopToken?.set(true)
            stopToken = null
            acceptingGapless = false
            gaplessNext = null
            oldThread = playbackThread
            playbackThread = null
            oldTrack = track
            track = null
            stateCondition.signalAll()
        }
        if (oldTrack != null) {
            if (oldTrack.state == AudioTrack.STATE_INITIALIZED) {
                runCatching { oldTrack.pause() }
                runCatching { oldTrack.flush() }
                runCatching { oldTrack.stop() }
            }
        }
        if (oldThread != null && oldThread !== Thread.currentThread()) {
            oldThread.interrupt()
            runCatching { oldThread.join(250) }
            // oldThread's finally block owns newTrack.release() so we never race native AudioTrack JNI.
        } else {
            runCatching { oldTrack?.release() }
        }
        if (clearAudio) {
            currentAudio = null
            activeBaseStartFrame = 0
            activeNumFrames = 0
            activeHeadOrigin = 0L
        }
        if (!keepSpectrum) spectrumTap.clear()
        equalizer.reset()
    }

    fun release() {
        abandonAudioFocus()
        stop(keepSpectrum = false, clearAudio = true)
    }

    private fun processAndWriteChunk(
        audioTrack: AudioTrack,
        pcm: ByteArray,
        offset: Int,
        byteCount: Int,
        sampleWidth: Int,
        channels: Int,
        encoding: Int,
        floatScratch: FloatArray,
        writeByteScratch: ByteArray,
        cancelled: AtomicBoolean,
        onBeforeWrite: () -> Unit,
        onZeroWrite: () -> Unit,
    ): Boolean {
        // Bit-exact direct integer fast path when DSP bypass is active or 10-band EQ & ReplayGain are bypassed.
        val bypassDsp = dspBypass || (equalizer.bypassed && ReplayGain.isUnity(activeReplayGainLinear))
        if (bypassDsp &&
            (encoding == AudioFormat.ENCODING_PCM_16BIT || encoding == AudioFormat.ENCODING_PCM_8BIT)
        ) {
            if (spectrumEnabled) {
                spectrumTap.pushPcmBytes(pcm, offset, byteCount, sampleWidth, channels)
            }
            return writeAllLoop(
                totalUnits = byteCount,
                cancelled = cancelled,
                awaitPlayable = ::awaitShouldPlay,
                onBeforeWrite = onBeforeWrite,
                onZeroWrite = onZeroWrite,
            ) { done, remaining ->
                audioTrack.write(pcm, offset + done, remaining, AudioTrack.WRITE_BLOCKING)
            }
        }
        val sampleCount = processChunk(pcm, offset, byteCount, sampleWidth, channels, floatScratch)
        return writeProcessed(
            audioTrack = audioTrack,
            samples = floatScratch,
            sampleCount = sampleCount,
            encoding = encoding,
            sampleWidth = sampleWidth,
            byteScratch = writeByteScratch,
            cancelled = cancelled,
            onBeforeWrite = onBeforeWrite,
            onZeroWrite = onZeroWrite,
        )
    }

    private fun processChunk(
        pcm: ByteArray,
        offset: Int,
        byteCount: Int,
        sampleWidth: Int,
        channels: Int,
        out: FloatArray,
    ): Int {
        val sampleCount = byteCount / sampleWidth
        if (out.size < sampleCount) throw IllegalStateException("Scratch buffer too small")
        var p = offset
        when (sampleWidth) {
            2 -> {
                for (i in 0 until sampleCount) {
                    val u = (pcm[p].toInt() and 0xff) or ((pcm[p + 1].toInt() and 0xff) shl 8)
                    val s = if ((u and 0x8000) != 0) (u or -0x10000) else u
                    out[i] = s * INV_32768F
                    p += 2
                }
            }
            3 -> {
                for (i in 0 until sampleCount) {
                    val u = (pcm[p].toInt() and 0xff) or
                        ((pcm[p + 1].toInt() and 0xff) shl 8) or
                        ((pcm[p + 2].toInt() and 0xff) shl 16)
                    val s = if ((u and 0x800000) != 0) u or -0x1000000 else u
                    out[i] = s * INV_8388608F
                    p += 3
                }
            }
            4 -> {
                for (i in 0 until sampleCount) {
                    val s = (pcm[p].toInt() and 0xff) or
                        ((pcm[p + 1].toInt() and 0xff) shl 8) or
                        ((pcm[p + 2].toInt() and 0xff) shl 16) or
                        ((pcm[p + 3].toInt() and 0xff) shl 24)
                    out[i] = s * INV_2147483648F
                    p += 4
                }
            }
            1 -> {
                for (i in 0 until sampleCount) {
                    out[i] = ((pcm[p++].toInt() and 0xff) - 128) * INV_128F
                }
            }
            else -> throw IOException("Unsupported sample width")
        }
        if (!dspBypass) {
            val rgLinear = activeReplayGainLinear
            if (!ReplayGain.isUnity(rgLinear)) ReplayGain.applyInPlace(out, sampleCount, rgLinear)
            if (!equalizer.bypassed) equalizer.process(out, sampleCount)
        }
        if (spectrumEnabled) spectrumTap.push(out, sampleCount, channels)
        return sampleCount
    }

    private fun writeProcessed(
        audioTrack: AudioTrack,
        samples: FloatArray,
        sampleCount: Int,
        encoding: Int,
        sampleWidth: Int,
        byteScratch: ByteArray,
        cancelled: AtomicBoolean,
        onBeforeWrite: () -> Unit,
        onZeroWrite: () -> Unit,
    ): Boolean = when {
        encoding == AudioFormat.ENCODING_PCM_FLOAT -> {
            writeAllLoop(
                totalUnits = sampleCount,
                cancelled = cancelled,
                awaitPlayable = ::awaitShouldPlay,
                onBeforeWrite = onBeforeWrite,
                onZeroWrite = onZeroWrite,
            ) { done, remaining ->
                audioTrack.write(samples, done, remaining, AudioTrack.WRITE_BLOCKING)
            }
        }
        sampleWidth == 2 -> {
            val byteLen = sampleCount * 2
            var bi = 0
            for (i in 0 until sampleCount) {
                val clean = if (samples[i].isFinite()) samples[i].coerceIn(-1f, 1f) else 0f
                val s = (clean * 32767f).toInt()
                byteScratch[bi++] = (s and 0xff).toByte()
                byteScratch[bi++] = ((s shr 8) and 0xff).toByte()
            }
            writeAllLoop(
                totalUnits = byteLen,
                cancelled = cancelled,
                awaitPlayable = ::awaitShouldPlay,
                onBeforeWrite = onBeforeWrite,
                onZeroWrite = onZeroWrite,
            ) { done, remaining ->
                audioTrack.write(byteScratch, done, remaining, AudioTrack.WRITE_BLOCKING)
            }
        }
        sampleWidth == 1 -> {
            for (i in 0 until sampleCount) {
                val clean = if (samples[i].isFinite()) samples[i].coerceIn(-1f, 1f) else 0f
                byteScratch[i] = (clean * 127f + 128f).toInt().toByte()
            }
            writeAllLoop(
                totalUnits = sampleCount,
                cancelled = cancelled,
                awaitPlayable = ::awaitShouldPlay,
                onBeforeWrite = onBeforeWrite,
                onZeroWrite = onZeroWrite,
            ) { done, remaining ->
                audioTrack.write(byteScratch, done, remaining, AudioTrack.WRITE_BLOCKING)
            }
        }
        else -> throw IOException("Unsupported write format")
    }

    private fun readSample(pcm: ByteArray, pos: Int, sampleWidth: Int): Float = when (sampleWidth) {
        1 -> ((pcm[pos].toInt() and 0xff) - 128) / 128f
        2 -> {
            val signed = (pcm[pos].toInt() and 0xff) or ((pcm[pos + 1].toInt() and 0xff) shl 8)
            val v = if (signed and 0x8000 != 0) signed or -0x10000 else signed
            v / 32768f
        }
        3 -> {
            val u = (pcm[pos].toInt() and 0xff) or
                ((pcm[pos + 1].toInt() and 0xff) shl 8) or
                ((pcm[pos + 2].toInt() and 0xff) shl 16)
            val signed = if (u and 0x800000 != 0) u or -0x1000000 else u
            signed / 8388608f
        }
        4 -> {
            val signed = (pcm[pos].toInt() and 0xff) or
                ((pcm[pos + 1].toInt() and 0xff) shl 8) or
                ((pcm[pos + 2].toInt() and 0xff) shl 16) or
                ((pcm[pos + 3].toInt() and 0xff) shl 24)
            signed / 2147483648f
        }
        else -> throw IOException("Unsupported sample width")
    }

    companion object {
        const val PLAYBACK_CHUNK_FRAMES = 2048
        const val DUCK_GAIN = 0.22f
        private const val POSITION_PUBLISH_INTERVAL_MS = 250L
        private const val INV_128F = 1.0f / 128.0f
        private const val INV_32768F = 1.0f / 32768.0f
        private const val INV_8388608F = 1.0f / 8388608.0f
        private const val INV_2147483648F = 1.0f / 2147483648.0f

        /**
         * Writes all [totalUnits] (bytes or float samples) across pause/resume boundaries.
         * On Android (especially Samsung One UI / Android 15-16), `AudioTrack.write(..., WRITE_BLOCKING)`
         * unblocks immediately and returns `0` (or a partial count `< remaining`) whenever `AudioTrack.pause()`
         * transitions the track out of `PLAYSTATE_PLAYING`. Looping with [awaitPlayable] prevents advancing
         * the file cursor on `0`/partial writes and avoids dropping samples or jumping to end-of-track.
         */
        internal inline fun writeAllLoop(
            totalUnits: Int,
            cancelled: AtomicBoolean,
            awaitPlayable: (AtomicBoolean) -> Boolean,
            onBeforeWrite: () -> Unit = {},
            onZeroWrite: () -> Unit = {},
            writeSlice: (done: Int, remaining: Int) -> Int,
        ): Boolean {
            var done = 0
            while (done < totalUnits) {
                if (!awaitPlayable(cancelled)) return false
                onBeforeWrite()
                val written = writeSlice(done, totalUnits - done)
                if (cancelled.get()) return false
                if (written < 0) throw IOException("AudioTrack write failed: $written")
                if (written == 0) {
                    onZeroWrite()
                    continue
                }
                done += written
            }
            return true
        }

        fun softClip(x: Float): Float = RbjPeakingEqualizer.softClip(x)

        fun nearlyFlat(gains: FloatArray): Boolean =
            gains.all { abs(it) <= EqBands.BYPASS_EPSILON_DB }
    }
}
