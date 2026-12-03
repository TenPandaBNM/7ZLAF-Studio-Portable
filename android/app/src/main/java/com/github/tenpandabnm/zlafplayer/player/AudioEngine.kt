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

class AudioEngine {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private var track: AudioTrack? = null
    private var playbackJob: Job? = null
    private var currentAudio: DecodedAudio? = null
    private var startFrame = 0

    var onPositionChanged: ((Int, Int) -> Unit)? = null
    var onCompleted: (() -> Unit)? = null
    var onPlaybackError: ((Exception) -> Unit)? = null

    fun play(audio: DecodedAudio, fromFrame: Int = 0) {
        stop()
        currentAudio = audio
        startFrame = fromFrame.coerceIn(0, audio.numFrames)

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

        track = newTrack
        onPositionChanged?.invoke(startFrame, audio.numFrames)
        val frameSize = audio.channels * audio.sampleWidth
        val pcmOffset = startFrame * frameSize
        val floatData = if (encoding == AudioFormat.ENCODING_PCM_FLOAT && audio.pcmFile == null) {
            pcmToFloat(audio.pcm, audio.sampleWidth, audio.channels)
        } else {
            null
        }
        newTrack.play()
        playbackJob = scope.launch {
            try {
                var writtenFrames = startFrame
                if (audio.pcmFile != null) {
                    RandomAccessFile(audio.pcmFile, "r").use { input ->
                        input.seek(startFrame.toLong() * frameSize)
                        val buffer = ByteArray(frameSize * 8192)
                        while (writtenFrames < audio.numFrames && isActive) {
                            val frames = minOf(8192, audio.numFrames - writtenFrames)
                            val byteCount = frames * frameSize
                            input.readFully(buffer, 0, byteCount)
                            if (encoding == AudioFormat.ENCODING_PCM_FLOAT) {
                                val samples = pcmToFloat(buffer.copyOf(byteCount), audio.sampleWidth, audio.channels)
                                var offset = 0
                                while (offset < samples.size && isActive) {
                                    val written = newTrack.write(samples, offset, samples.size - offset, AudioTrack.WRITE_BLOCKING)
                                    if (written < 0) throw IOException("AudioTrack write failed: $written")
                                    if (written == 0) continue
                                    offset += written
                                    withContext(Dispatchers.Main) {
                                        onPositionChanged?.invoke(writtenFrames + offset / audio.channels, audio.numFrames)
                                    }
                                }
                            } else {
                                var offset = 0
                                while (offset < byteCount && isActive) {
                                    val written = newTrack.write(buffer, offset, byteCount - offset, AudioTrack.WRITE_BLOCKING)
                                    if (written < 0) throw IOException("AudioTrack write failed: $written")
                                    if (written == 0) continue
                                    offset += written
                                    withContext(Dispatchers.Main) {
                                        onPositionChanged?.invoke(writtenFrames + offset / frameSize, audio.numFrames)
                                    }
                                }
                            }
                            writtenFrames += frames
                        }
                    }
                } else if (floatData != null) {
                    var offset = startFrame * audio.channels
                    while (offset < floatData.size && isActive) {
                        val count = minOf(audio.channels * 8192, floatData.size - offset)
                        val written = newTrack.write(floatData, offset, count, AudioTrack.WRITE_BLOCKING)
                        if (written < 0) throw IOException("AudioTrack write failed: $written")
                        if (written == 0) continue
                        offset += written
                        writtenFrames = (offset / audio.channels).coerceAtMost(audio.numFrames)
                        withContext(Dispatchers.Main) {
                            onPositionChanged?.invoke(writtenFrames, audio.numFrames)
                        }
                    }
                } else {
                    var offset = pcmOffset
                    while (offset < audio.pcm.size && isActive) {
                        val count = minOf(32768, audio.pcm.size - offset)
                        val written = newTrack.write(audio.pcm, offset, count, AudioTrack.WRITE_BLOCKING)
                        if (written < 0) throw IOException("AudioTrack write failed: $written")
                        if (written == 0) continue
                        offset += written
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

    fun stop() {
        playbackJob?.cancel()
        playbackJob = null
        val oldTrack = track
        track = null
        if (oldTrack != null) {
            if (oldTrack.state == AudioTrack.STATE_INITIALIZED) oldTrack.stop()
            oldTrack.release()
        }
    }

    fun release() {
        stop()
        scope.cancel()
    }

    private fun pcmToFloat(pcm: ByteArray, sampleWidth: Int, channels: Int): FloatArray {
        val sampleCount = pcm.size / sampleWidth
        val out = FloatArray(sampleCount)
        var p = 0
        repeat(sampleCount) { i ->
            val value = when (sampleWidth) {
                3 -> {
                    val u = (pcm[p++].toInt() and 0xff) or
                        ((pcm[p++].toInt() and 0xff) shl 8) or
                        ((pcm[p++].toInt() and 0xff) shl 16)
                    val signed = if (u and 0x800000 != 0) u or -0x1000000 else u
                    signed.toFloat() / 8388608f
                }
                4 -> {
                    val signed = (pcm[p++].toInt() and 0xff) or
                        ((pcm[p++].toInt() and 0xff) shl 8) or
                        ((pcm[p++].toInt() and 0xff) shl 16) or
                        ((pcm[p++].toInt() and 0xff) shl 24)
                    signed.toFloat() / 2147483648f
                }
                else -> throw IOException("Float conversion is unsupported for ${sampleWidth * 8}-bit PCM")
            }
            out[i] = value
        }
        return out
    }
}
