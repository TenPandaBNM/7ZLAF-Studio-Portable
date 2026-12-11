package com.github.tenpandabnm.zlafplayer.player

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import com.github.tenpandabnm.zlafplayer.decoder.DecodedAudio
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.IOException
import java.io.RandomAccessFile
import kotlin.math.abs

class AudioEngine {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private var track: AudioTrack? = null
    private var playbackJob: Job? = null
    private var currentAudio: DecodedAudio? = null
    private var startFrame = 0
    private val equalizer = RbjPeakingEqualizer()
    val spectrumTap = SpectrumTap()

    var volume: Float = 1f
        set(value) {
            field = value.coerceIn(0f, 1f)
            track?.setVolume(effectiveVolume())
        }
    var muted: Boolean = false
        set(value) {
            field = value
            track?.setVolume(effectiveVolume())
        }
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
        stop(keepSpectrum = false)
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
        val bufferBytes = maxOf(
            minBytes,
            audio.sampleRate * audio.channels * outputBytesPerSample / 2,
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
        onPositionChanged?.invoke(startFrame, audio.numFrames)

        val frameSize = audio.channels * audio.sampleWidth
        val pcmOffset = startFrame * frameSize
        val useFloatOut = encoding == AudioFormat.ENCODING_PCM_FLOAT
        val floatScratch = FloatArray(audio.channels * 8192)
        newTrack.play()
        playbackJob = scope.launch {
            try {
                var writtenFrames = startFrame
                var gain = effectiveVolume()
                if (audio.pcmFile != null) {
                    RandomAccessFile(audio.pcmFile, "r").use { input ->
                        input.seek(startFrame.toLong() * frameSize)
                        val buffer = ByteArray(frameSize * 8192)
                        while (writtenFrames < audio.numFrames && isActive) {
                            val frames = minOf(8192, audio.numFrames - writtenFrames)
                            val byteCount = frames * frameSize
                            input.readFully(buffer, 0, byteCount)
                            val sampleCount = processChunk(
                                buffer,
                                byteCount,
                                audio.sampleWidth,
                                audio.channels,
                                floatScratch,
                                gain,
                            )
                            gain = effectiveVolume()
                            val written = writeProcessed(
                                newTrack,
                                floatScratch,
                                sampleCount,
                                encoding,
                                audio.sampleWidth,
                            )
                            if (written < 0) throw IOException("AudioTrack write failed: $written")
                            writtenFrames += frames
                            withContext(Dispatchers.Main) {
                                onPositionChanged?.invoke(writtenFrames, audio.numFrames)
                            }
                        }
                    }
                } else {
                    var offset = pcmOffset
                    while (offset < audio.pcm.size && isActive) {
                        val count = minOf(32768, audio.pcm.size - offset)
                        val sampleCount = processChunk(
                            audio.pcm,
                            offset,
                            count,
                            audio.sampleWidth,
                            audio.channels,
                            floatScratch,
                            gain,
                        )
                        gain = effectiveVolume()
                        val written = writeProcessed(
                            newTrack,
                            floatScratch,
                            sampleCount,
                            encoding,
                            audio.sampleWidth,
                        )
                        if (written < 0) throw IOException("AudioTrack write failed: $written")
                        offset += count
                        writtenFrames = (offset / frameSize).coerceAtMost(audio.numFrames)
                        withContext(Dispatchers.Main) {
                            onPositionChanged?.invoke(writtenFrames, audio.numFrames)
                        }
                    }
                }
                if (isActive && writtenFrames >= audio.numFrames) {
                    withContext(Dispatchers.Main) { onCompleted?.invoke() }
                }
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                withContext(Dispatchers.Main) { onPlaybackError?.invoke(error) }
            }
        }
    }

    fun pause() {
        track?.pause()
    }

    fun resume() {
        track?.play()
    }

    fun seek(frame: Int) {
        val audio = currentAudio ?: return
        play(audio, frame)
    }

    fun stop(keepSpectrum: Boolean = true) {
        playbackJob?.cancel()
        playbackJob = null
        val oldTrack = track
        track = null
        if (oldTrack != null) {
            if (oldTrack.state == AudioTrack.STATE_INITIALIZED) oldTrack.stop()
            oldTrack.release()
        }
        if (!keepSpectrum) spectrumTap.clear()
        equalizer.reset()
    }

    fun release() {
        stop(keepSpectrum = false)
        scope.cancel()
    }

    private fun processChunk(
        pcm: ByteArray,
        offset: Int,
        byteCount: Int,
        sampleWidth: Int,
        channels: Int,
        out: FloatArray,
        startGain: Float,
    ): Int {
        val sampleCount = byteCount / sampleWidth
        if (out.size < sampleCount) throw IllegalStateException("Scratch buffer too small")
        var p = offset
        val endGain = effectiveVolume()
        repeat(sampleCount) { i ->
            val raw = readSample(pcm, p, sampleWidth)
            p += sampleWidth
            val t = if (sampleCount <= 1) 1f else i.toFloat() / (sampleCount - 1)
            out[i] = raw * (startGain + (endGain - startGain) * t)
        }
        if (!equalizer.bypassed) equalizer.process(out, sampleCount)
        spectrumTap.push(out, sampleCount, channels)
        return sampleCount
    }

    private fun processChunk(
        pcm: ByteArray,
        byteCount: Int,
        sampleWidth: Int,
        channels: Int,
        out: FloatArray,
        startGain: Float,
    ): Int = processChunk(pcm, 0, byteCount, sampleWidth, channels, out, startGain)

    private fun writeProcessed(
        audioTrack: AudioTrack,
        samples: FloatArray,
        sampleCount: Int,
        encoding: Int,
        sampleWidth: Int,
    ): Int = when {
        encoding == AudioFormat.ENCODING_PCM_FLOAT -> {
            audioTrack.write(samples, 0, sampleCount, AudioTrack.WRITE_BLOCKING)
        }
        sampleWidth == 2 -> {
            val bytes = ByteArray(sampleCount * 2)
            var bi = 0
            for (i in 0 until sampleCount) {
                val s = (samples[i].coerceIn(-1f, 1f) * 32767f).toInt()
                bytes[bi++] = (s and 0xff).toByte()
                bytes[bi++] = ((s shr 8) and 0xff).toByte()
            }
            audioTrack.write(bytes, 0, bytes.size, AudioTrack.WRITE_BLOCKING)
        }
        sampleWidth == 1 -> {
            val bytes = ByteArray(sampleCount)
            for (i in 0 until sampleCount) {
                bytes[i] = (samples[i].coerceIn(-1f, 1f) * 127f + 128f).toInt().toByte()
            }
            audioTrack.write(bytes, 0, bytes.size, AudioTrack.WRITE_BLOCKING)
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
        fun softClip(x: Float): Float = RbjPeakingEqualizer.softClip(x)

        fun nearlyFlat(gains: FloatArray): Boolean =
            gains.all { abs(it) <= EqBands.BYPASS_EPSILON_DB }
    }
}