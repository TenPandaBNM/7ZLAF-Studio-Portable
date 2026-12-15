package com.github.tenpandabnm.zlafplayer.player

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import com.github.tenpandabnm.zlafplayer.decoder.DecodedAudio
import java.io.IOException
import java.io.RandomAccessFile
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.abs

class AudioEngine {
    private val mainHandler = Handler(Looper.getMainLooper())
    @Volatile
    private var track: AudioTrack? = null
    @Volatile
    private var playbackThread: Thread? = null
    @Volatile
    private var stopToken: AtomicBoolean? = null
    @Volatile
    private var shouldPlay: Boolean = true
    private var currentAudio: DecodedAudio? = null
    private var startFrame = 0
    private val equalizer = RbjPeakingEqualizer()
    val spectrumTap = SpectrumTap()

    @Volatile
    var spectrumEnabled: Boolean = true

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

    var onPositionChanged: ((Int, Int) -> Unit)? = null
    var onCompleted: (() -> Unit)? = null
    var onPlaybackError: ((Exception) -> Unit)? = null

    private fun effectiveVolume(): Float = if (muted) 0f else volume

    fun play(audio: DecodedAudio, fromFrame: Int = 0) {
        stop(keepSpectrum = false, clearAudio = true)
        currentAudio = audio
        startFrame = fromFrame.coerceIn(0, audio.numFrames)
        equalizer.configure(audio.sampleRate, audio.channels, eqSettings)
        equalizer.reset()
        spectrumTap.clear()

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
        track = newTrack
        val baseStartFrame = startFrame
        onPositionChanged?.invoke(baseStartFrame, audio.numFrames)

        val frameSize = audio.channels * audio.sampleWidth
        val pcmOffset = baseStartFrame * frameSize
        val chunkFrames = 4096
        val floatScratch = FloatArray(audio.channels * chunkFrames)
        val writeByteScratch = if (encoding == AudioFormat.ENCODING_PCM_FLOAT) {
            ByteArray(0)
        } else {
            ByteArray(audio.channels * chunkFrames * audio.sampleWidth)
        }
        val cancelled = AtomicBoolean(false)
        stopToken = cancelled
        shouldPlay = true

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
                var lastUiPostElapsedMs = 0L

                fun schedulePositionPublish(played: Int, force: Boolean = false) {
                    if (cancelled.get()) return
                    val now = SystemClock.elapsedRealtime()
                    if (!force && now - lastUiPostElapsedMs < POSITION_PUBLISH_INTERVAL_MS) return
                    lastUiPostElapsedMs = now
                    latestPlayedForUi.set(played)
                    if (uiPostPending.compareAndSet(false, true)) {
                        mainHandler.post {
                            uiPostPending.set(false)
                            if (!cancelled.get()) {
                                onPositionChanged?.invoke(latestPlayedForUi.get(), audio.numFrames)
                            }
                        }
                    }
                }

                fun currentPlayedFrame(): Int {
                    val head = newTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL
                    return (baseStartFrame.toLong() + head)
                        .coerceIn(baseStartFrame.toLong(), audio.numFrames.toLong())
                        .toInt()
                }

                fun startTrackIfReady(writtenFrames: Int, finishedWriting: Boolean) {
                    if (!startedPlayback && !cancelled.get()) {
                        val queued = writtenFrames - baseStartFrame
                        if (queued >= prefillTargetFrames || finishedWriting) {
                            startedPlayback = true
                            if (shouldPlay) {
                                newTrack.play()
                            }
                        }
                    }
                }

                try {
                    var writtenFrames = baseStartFrame
                    if (audio.pcmFile != null) {
                        val prog = audio.progressive
                        if (prog != null && baseStartFrame > 0) {
                            val seekTarget = minOf(audio.numFrames, baseStartFrame + chunkFrames)
                            if (!prog.awaitFrames(seekTarget, cancelled)) return@Thread
                        }
                        RandomAccessFile(audio.pcmFile, "r").use { input ->
                            input.seek(baseStartFrame.toLong() * frameSize.toLong())
                            val buffer = ByteArray(frameSize * chunkFrames)
                            while (writtenFrames < audio.numFrames && !cancelled.get()) {
                                val frames = minOf(chunkFrames, audio.numFrames - writtenFrames)
                                if (prog != null && !prog.awaitFrames(writtenFrames + frames, cancelled)) {
                                    break
                                }
                                val byteCount = frames * frameSize
                                input.readFully(buffer, 0, byteCount)
                                val written = processAndWriteChunk(
                                    newTrack,
                                    buffer,
                                    0,
                                    byteCount,
                                    audio.sampleWidth,
                                    audio.channels,
                                    encoding,
                                    floatScratch,
                                    writeByteScratch,
                                )
                                if (cancelled.get()) break
                                if (written < 0) throw IOException("AudioTrack write failed: $written")
                                writtenFrames += frames
                                startTrackIfReady(writtenFrames, writtenFrames >= audio.numFrames)
                                if (startedPlayback) {
                                    schedulePositionPublish(currentPlayedFrame())
                                }
                            }
                        }
                    } else {
                        var offset = pcmOffset
                        val maxBytes = frameSize * chunkFrames
                        while (offset < audio.pcm.size && !cancelled.get()) {
                            val count = minOf(maxBytes, audio.pcm.size - offset)
                            val written = processAndWriteChunk(
                                newTrack,
                                audio.pcm,
                                offset,
                                count,
                                audio.sampleWidth,
                                audio.channels,
                                encoding,
                                floatScratch,
                                writeByteScratch,
                            )
                            if (cancelled.get()) break
                            if (written < 0) throw IOException("AudioTrack write failed: $written")
                            offset += count
                            writtenFrames = (offset / frameSize).coerceAtMost(audio.numFrames)
                            startTrackIfReady(writtenFrames, offset >= audio.pcm.size)
                            if (startedPlayback) {
                                schedulePositionPublish(currentPlayedFrame())
                            }
                        }
                    }
                    startTrackIfReady(writtenFrames, finishedWriting = true)
                    if (!cancelled.get() && writtenFrames >= audio.numFrames) {
                        val targetHead = (audio.numFrames - baseStartFrame).coerceAtLeast(0).toLong()
                        var lastHead = -1L
                        var stallTicks = 0
                        while (!cancelled.get() && newTrack.playState == AudioTrack.PLAYSTATE_PLAYING) {
                            val head = newTrack.playbackHeadPosition.toLong() and 0xFFFF_FFFFL
                            val played = (baseStartFrame.toLong() + head)
                                .coerceIn(baseStartFrame.toLong(), audio.numFrames.toLong())
                                .toInt()
                            schedulePositionPublish(played)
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
                            mainHandler.post {
                                if (!cancelled.get()) {
                                    onPositionChanged?.invoke(audio.numFrames, audio.numFrames)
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
                        mainHandler.post { if (!cancelled.get()) onPlaybackError?.invoke(err) }
                    }
                } catch (error: Exception) {
                    if (!cancelled.get()) {
                        mainHandler.post { if (!cancelled.get()) onPlaybackError?.invoke(error) }
                    }
                }
            },
            "ZlafUrgentAudio",
        )
        worker.isDaemon = true
        playbackThread = worker
        worker.start()
    }

    fun pause() {
        shouldPlay = false
        track?.pause()
    }

    fun resume() {
        shouldPlay = true
        track?.play()
    }

    fun seek(frame: Int) {
        val audio = currentAudio ?: return
        play(audio, frame)
    }

    fun stop(keepSpectrum: Boolean = true, clearAudio: Boolean = true) {
        stopToken?.set(true)
        stopToken = null
        val oldThread = playbackThread
        playbackThread = null
        val oldTrack = track
        track = null
        if (oldTrack != null) {
            if (oldTrack.state == AudioTrack.STATE_INITIALIZED) {
                runCatching { oldTrack.pause() }
                runCatching { oldTrack.flush() }
                runCatching { oldTrack.stop() }
            }
        }
        if (oldThread != null && oldThread !== Thread.currentThread()) {
            oldThread.interrupt()
            runCatching { oldThread.join(150) }
        }
        oldTrack?.release()
        if (clearAudio) {
            currentAudio = null
        }
        if (!keepSpectrum) spectrumTap.clear()
        equalizer.reset()
    }

    fun release() {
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
    ): Int {
        // Bit-exact direct integer fast path when 10-band EQ is bypassed (avoids redundant
        // ByteArray -> FloatArray -> ByteArray round-trip on 8/16-bit PCM).
        if (equalizer.bypassed && (encoding == AudioFormat.ENCODING_PCM_16BIT || encoding == AudioFormat.ENCODING_PCM_8BIT)) {
            if (spectrumEnabled) {
                val sampleCount = byteCount / sampleWidth
                var p = offset
                for (i in 0 until sampleCount) {
                    val raw = readSample(pcm, p, sampleWidth)
                    p += sampleWidth
                    floatScratch[i] = if (raw.isFinite()) raw else 0f
                }
                spectrumTap.push(floatScratch, sampleCount, channels)
            }
            return audioTrack.write(pcm, offset, byteCount, AudioTrack.WRITE_BLOCKING)
        }
        val sampleCount = processChunk(pcm, offset, byteCount, sampleWidth, channels, floatScratch)
        return writeProcessed(audioTrack, floatScratch, sampleCount, encoding, sampleWidth, writeByteScratch)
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
                    val s = if ((u and 0x800000) != 0) (u or -0x1000000) else u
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
        if (!equalizer.bypassed) equalizer.process(out, sampleCount)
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
    ): Int = when {
        encoding == AudioFormat.ENCODING_PCM_FLOAT -> {
            audioTrack.write(samples, 0, sampleCount, AudioTrack.WRITE_BLOCKING)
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
            audioTrack.write(byteScratch, 0, byteLen, AudioTrack.WRITE_BLOCKING)
        }
        sampleWidth == 1 -> {
            for (i in 0 until sampleCount) {
                val clean = if (samples[i].isFinite()) samples[i].coerceIn(-1f, 1f) else 0f
                byteScratch[i] = (clean * 127f + 128f).toInt().toByte()
            }
            audioTrack.write(byteScratch, 0, sampleCount, AudioTrack.WRITE_BLOCKING)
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
        private const val POSITION_PUBLISH_INTERVAL_MS = 250L
        private const val INV_128F = 1.0f / 128.0f
        private const val INV_32768F = 1.0f / 32768.0f
        private const val INV_8388608F = 1.0f / 8388608.0f
        private const val INV_2147483648F = 1.0f / 2147483648.0f

        fun softClip(x: Float): Float = RbjPeakingEqualizer.softClip(x)

        fun nearlyFlat(gains: FloatArray): Boolean =
            gains.all { abs(it) <= EqBands.BYPASS_EPSILON_DB }
    }
}
