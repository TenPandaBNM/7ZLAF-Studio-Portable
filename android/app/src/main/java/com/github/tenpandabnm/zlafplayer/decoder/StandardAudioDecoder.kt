package com.github.tenpandabnm.zlafplayer.decoder

import android.content.Context
import android.net.Uri
import android.os.Process
import android.util.Log
import com.arthenica.ffmpegkit.FFmpegKit
import com.arthenica.ffmpegkit.FFmpegSession
import com.arthenica.ffmpegkit.FFprobeKit
import com.arthenica.ffmpegkit.MediaInformationSession
import com.arthenica.ffmpegkit.ReturnCode
import java.io.File
import java.io.IOException
import kotlin.coroutines.resume
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.suspendCancellableCoroutine
import org.json.JSONObject

class StandardAudioDecoder(private val context: Context) {
    companion object {
        fun clearStaleCache(context: Context) {
            val files = context.cacheDir.listFiles()
            if (files == null) {
                Log.w("StandardAudioDecoder", "Unable to list audio cache")
                return
            }
            val temporaryNames = listOf(
                "zlaf-input-" to ".audio",
                "zlaf-audio-" to ".pcm",
                "zlaf-art-" to ".png",
            )
            for (file in files) {
                if (file.isFile && temporaryNames.any { (prefix, suffix) ->
                        file.name.startsWith(prefix) && file.name.endsWith(suffix)
                    } && !file.delete() && file.exists()
                ) {
                    Log.w("StandardAudioDecoder", "Unable to remove stale audio cache: ${file.name}")
                }
            }
        }
    }

    suspend fun decode(uri: Uri): DecodedAudio {
        if (!Process.is64Bit()) {
            throw IOException("Standard audio formats require a 64-bit Android device; .7ZLAF remains supported")
        }
        val input = File.createTempFile("zlaf-input-", ".audio", context.cacheDir)
        try {
            val source = context.contentResolver.openInputStream(uri)
                ?: throw IOException("Cannot open selected document")
            source.use { stream ->
                input.outputStream().use { output ->
                    val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
                    while (true) {
                        currentCoroutineContext().ensureActive()
                        val count = stream.read(buffer)
                        if (count < 0) break
                        output.write(buffer, 0, count)
                    }
                }
            }
            return decodeFile(input.absolutePath)
        } finally {
            input.delete()
        }
    }

    private suspend fun decodeFile(input: String): DecodedAudio {
        val probe = probe(input)
        if (!ReturnCode.isSuccess(probe.returnCode)) {
            throw IOException("Unable to read audio information: ${probe.failStackTrace ?: probe.output}")
        }
        val info = probe.mediaInformation ?: throw IOException("No audio information found")
        val stream = info.streams.firstOrNull { it.type == "audio" }
            ?: throw IOException("No audio stream found")
        if (isProtectedCodecTag(stream.getStringProperty("codec_tag_string"))) {
            throw IOException("DRM-protected audio is not supported")
        }
        val sampleRate = stream.sampleRate?.toIntOrNull()?.takeIf { it > 0 }
            ?: throw IOException("Audio sample rate is missing")
        val channels = stream.getNumberProperty("channels")?.toInt()
            ?.takeIf { it in 1..2 } ?: throw IOException("Only mono and stereo audio are supported")
        val bits = stream.getStringProperty("bits_per_raw_sample")?.toIntOrNull()
            ?.takeIf { it > 0 } ?: stream.getNumberProperty("bits_per_sample")?.toInt() ?: 0
        val sampleWidth = when {
            bits == 8 && stream.codec == "pcm_u8" -> 1
            bits == 24 -> 3
            bits == 32 && stream.sampleFormat == "s32" -> 4
            else -> 2
        }
        val pcmFormat = when (sampleWidth) {
            1 -> "u8"
            3 -> "s24le"
            4 -> "s32le"
            else -> "s16le"
        }
        val output = File.createTempFile("zlaf-audio-", ".pcm", context.cacheDir)
        var retained = false
        try {
            val result = execute(
                arrayOf("-v", "error", "-y", "-i", input, "-vn", "-map", "0:a:0",
                    "-f", pcmFormat, "-acodec", "pcm_$pcmFormat", output.absolutePath),
                output,
            )
            if (!ReturnCode.isSuccess(result.returnCode)) {
                throw IOException("Unable to decode audio: ${result.failStackTrace ?: result.output}")
            }
            currentCoroutineContext().ensureActive()
            val frameSize = channels * sampleWidth
            val byteCount = output.length()
            if (byteCount == 0L || byteCount % frameSize != 0L) {
                throw IOException("Decoded audio is empty or contains an incomplete frame")
            }
            val frames = byteCount / frameSize
            if (frames > Int.MAX_VALUE) throw IOException("Decoded audio is too long")
            val tags = mutableMapOf<String, String>()
            for (source in listOf(info.tags, stream.tags)) {
                if (source != null) {
                    for (key in listOf("title", "artist")) {
                        source.findTag(key)?.let { tags[key] = it }
                    }
                }
            }
            val artwork = info.streams.firstOrNull {
                it.type == "video" &&
                    it.allProperties.optJSONObject("disposition")?.optInt("attached_pic") == 1
            }?.let { artStream ->
                try {
                    extractArtwork(input, artStream.index ?: throw IOException("Artwork stream has no index"))
                } catch (cancelled: CancellationException) {
                    throw cancelled
                } catch (error: IOException) {
                    Log.w("StandardAudioDecoder", "Unable to extract embedded artwork", error)
                    null
                }
            }
            currentCoroutineContext().ensureActive()
            currentCoroutineContext()[Job]?.invokeOnCompletion { error ->
                if (error is CancellationException) output.delete()
            }
            retained = true
            return DecodedAudio(
                metadata = mapOf("tags" to tags, "art_bytes" to artwork),
                channels = channels,
                sampleWidth = sampleWidth,
                sampleRate = sampleRate,
                numFrames = frames.toInt(),
                pcm = ByteArray(0),
                pcmFile = output,
            )
        } finally {
            if (!retained) output.delete()
        }
    }

    private suspend fun extractArtwork(input: String, index: Long): ByteArray {
        val output = File.createTempFile("zlaf-art-", ".png", context.cacheDir)
        try {
            val result = execute(
                arrayOf("-v", "error", "-y", "-i", input, "-map", "0:$index",
                    "-frames:v", "1", "-c:v", "png", "-update", "1", output.absolutePath),
                output,
            )
            if (!ReturnCode.isSuccess(result.returnCode)) {
                throw IOException("Unable to decode artwork: ${result.failStackTrace ?: result.output}")
            }
            return output.readBytes().takeIf { it.isNotEmpty() }
                ?: throw IOException("Decoded artwork is empty")
        } finally {
            output.delete()
        }
    }

    private suspend fun probe(input: String): MediaInformationSession =
        suspendCancellableCoroutine { continuation ->
            val session = FFprobeKit.getMediaInformationAsync(input) {
                if (continuation.isActive) continuation.resume(it)
            }
            continuation.invokeOnCancellation { session.cancel() }
        }

    private suspend fun execute(arguments: Array<String>, output: File): FFmpegSession =
        suspendCancellableCoroutine { continuation ->
            val session = FFmpegKit.executeWithArgumentsAsync(arguments) {
                if (continuation.isActive) continuation.resume(it) else output.delete()
            }
            continuation.invokeOnCancellation { session.cancel() }
        }
}

private fun JSONObject.findTag(name: String): String? {
    val keys = keys()
    while (keys.hasNext()) {
        val key = keys.next()
        if (key.equals(name, ignoreCase = true)) {
            return optString(key).takeIf { it.isNotBlank() }
        }
    }
    return null
}
