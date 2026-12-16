package com.github.tenpandabnm.zlafplayer.decoder

import android.content.Context
import android.media.AudioFormat
import android.media.MediaCodec
import android.media.MediaExtractor
import android.media.MediaFormat
import android.media.MediaMetadataRetriever
import android.net.Uri
import android.os.Build
import android.util.Log
import java.io.BufferedOutputStream
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.roundToInt
import kotlin.math.roundToLong
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

class StandardAudioDecoder(private val context: Context) {
    companion object {
        private const val ENCODING_PCM_24BIT_PACKED_Compat = 21
        private const val ENCODING_PCM_32BIT_Compat = 22

        fun clearStaleCache(context: Context) {
            val files = context.cacheDir.listFiles()
            if (files == null) {
                Log.w("StandardAudioDecoder", "Unable to list audio cache")
                return
            }
            val temporaryNames = listOf(
                "zlaf-input-" to ".audio",
                "zlaf-src-" to ".7zlaf",
                "zlaf-tag-" to ".7zlaf",
                "zlaf-blob-" to ".tmp",
                "zlaf-res-" to ".tmp",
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
        if (uri.scheme == "file") {
            val directFile = uri.path?.let(::File)?.takeIf { it.isFile && it.canRead() }
            if (directFile != null) {
                return decodeFile(directFile)
            }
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
            return decodeFile(input)
        } finally {
            input.delete()
        }
    }

    private suspend fun decodeFile(input: File): DecodedAudio {
        val ctx = currentCoroutineContext()
        val checkCancelled: () -> Unit = { ctx.ensureActive() }

        if (UncompressedAudioReader.detectMp4ProtectedCodecTag(input)) {
            throw IOException("DRM-protected audio is not supported")
        }

        val output = File.createTempFile("zlaf-audio-", ".pcm", context.cacheDir)
        var retained = false
        try {
            val direct = UncompressedAudioReader.tryDecodeToPcmFile(input, output, checkCancelled)
            if (direct != null) {
                val enriched = enrichMetadataWithRetriever(input, direct)
                ctx[Job]?.invokeOnCompletion { error ->
                    if (error is CancellationException) output.delete()
                }
                retained = true
                return enriched
            }

            val flacProbe = UncompressedAudioReader.probeFlacMetadata(input)
            val decoded = decodeWithMediaCodec(input, output, flacProbe, checkCancelled)
            ctx[Job]?.invokeOnCompletion { error ->
                if (error is CancellationException) output.delete()
            }
            retained = true
            return decoded
        } finally {
            if (!retained) output.delete()
        }
    }

    private fun enrichMetadataWithRetriever(input: File, base: DecodedAudio): DecodedAudio {
        val existingTags = LinkedHashMap<String, String>()
        (base.metadata["tags"] as? Map<*, *>)?.forEach { (k, v) ->
            if (k is String && v is String && v.isNotBlank()) existingTags[k] = v
        }
        var art = base.metadata["art_bytes"] as? ByteArray
        extractRetrieverMetadata(input, existingTags, needArtwork = art == null)?.let { if (art == null) art = it }
        return base.copy(metadata = mapOf("tags" to existingTags, "art_bytes" to art))
    }

    private fun extractRetrieverMetadata(
        input: File,
        tagsOut: MutableMap<String, String>,
        needArtwork: Boolean = true,
    ): ByteArray? {
        val retriever = MediaMetadataRetriever()
        return try {
            retriever.setDataSource(input.absolutePath)
            retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_TITLE)
                ?.takeIf { it.isNotBlank() && !tagsOut.containsKey("title") }
                ?.let { tagsOut["title"] = it }
            retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ARTIST)
                ?.takeIf { it.isNotBlank() && !tagsOut.containsKey("artist") }
                ?.let { tagsOut["artist"] = it }
            for ((key, tag) in listOf(
                "album" to MediaMetadataRetriever.METADATA_KEY_ALBUM,
                "year" to MediaMetadataRetriever.METADATA_KEY_YEAR,
                "genre" to MediaMetadataRetriever.METADATA_KEY_GENRE,
            )) {
                retriever.extractMetadata(tag)
                    ?.takeIf { it.isNotBlank() && !tagsOut.containsKey(key) }
                    ?.let { tagsOut[key] = it }
            }
            if (needArtwork) {
                retriever.embeddedPicture?.takeIf { it.isNotEmpty() }
            } else {
                null
            }
        } catch (_: Exception) {
            null
        } finally {
            try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    retriever.close()
                } else {
                    retriever.release()
                }
            } catch (_: Exception) {
            }
        }
    }

    private fun decodeWithMediaCodec(
        input: File,
        output: File,
        flacProbe: FlacProbeMetadata?,
        checkCancelled: () -> Unit,
    ): DecodedAudio {
        val extractor = MediaExtractor()
        var codec: MediaCodec? = null
        try {
            try {
                extractor.setDataSource(input.absolutePath)
            } catch (e: Exception) {
                throw IOException("Unable to read audio container: ${e.message}", e)
            }
            if (extractor.psshInfo != null && extractor.psshInfo!!.isNotEmpty()) {
                throw IOException("DRM-protected audio is not supported")
            }

            var audioTrackIndex = -1
            var trackFormat: MediaFormat? = null
            var mime = ""
            for (i in 0 until extractor.trackCount) {
                val fmt = extractor.getTrackFormat(i)
                val m = fmt.getString(MediaFormat.KEY_MIME) ?: continue
                if (m.startsWith("audio/")) {
                    audioTrackIndex = i
                    trackFormat = fmt
                    mime = m
                    break
                }
            }
            if (audioTrackIndex < 0 || trackFormat == null) {
                throw IOException("No audio stream found")
            }
            extractor.selectTrack(audioTrackIndex)

            var sampleRate = trackFormat.getIntOrDefault(MediaFormat.KEY_SAMPLE_RATE, flacProbe?.sampleRate ?: 0)
            var channels = trackFormat.getIntOrDefault(MediaFormat.KEY_CHANNEL_COUNT, flacProbe?.channels ?: 0)
            if (sampleRate <= 0) throw IOException("Audio sample rate is missing")
            if (channels !in 1..2) throw IOException("Only mono and stereo audio are supported")

            val sourceBits = flacProbe?.bitsPerSample
                ?: trackFormat.getIntOrDefault("bits-per-raw-sample", 0)
                    .takeIf { it > 0 }
                ?: trackFormat.getIntOrDefault("bits-per-sample", 16)

            val targetSampleWidth = when {
                sourceBits in 17..24 -> 3
                sourceBits > 24 -> 4
                else -> 2
            }

            if (targetSampleWidth >= 3) {
                trackFormat.setInteger(MediaFormat.KEY_PCM_ENCODING, AudioFormat.ENCODING_PCM_FLOAT)
            }

            codec = try {
                MediaCodec.createDecoderByType(mime)
            } catch (e: Exception) {
                throw IOException("Unsupported audio codec ($mime): ${e.message}", e)
            }
            try {
                codec.configure(trackFormat, null, null, 0)
            } catch (_: Exception) {
                if (targetSampleWidth >= 3) {
                    trackFormat.setInteger(MediaFormat.KEY_PCM_ENCODING, AudioFormat.ENCODING_PCM_16BIT)
                }
                try {
                    codec.reset()
                    codec.configure(trackFormat, null, null, 0)
                } catch (e2: Exception) {
                    throw IOException("Unable to configure decoder ($mime): ${e2.message}", e2)
                }
            }
            codec.start()

            var activePcmEncoding = trackFormat.getIntOrDefault(
                MediaFormat.KEY_PCM_ENCODING,
                AudioFormat.ENCODING_PCM_16BIT,
            )
            val bufferInfo = MediaCodec.BufferInfo()
            var inputDone = false
            var outputDone = false

            val codecScratch = CodecScratchBuffers()
            BufferedOutputStream(output.outputStream(), 65536).use { pcmOut ->
                while (!outputDone) {
                    checkCancelled()
                    if (!inputDone) {
                        val inIdx = codec.dequeueInputBuffer(10_000L)
                        if (inIdx >= 0) {
                            val inBuf = codec.getInputBuffer(inIdx)!!
                            inBuf.clear()
                            val sampleSize = extractor.readSampleData(inBuf, 0)
                            if (sampleSize < 0) {
                                codec.queueInputBuffer(
                                    inIdx,
                                    0,
                                    0,
                                    0L,
                                    MediaCodec.BUFFER_FLAG_END_OF_STREAM,
                                )
                                inputDone = true
                            } else {
                                val pts = extractor.sampleTime.coerceAtLeast(0L)
                                codec.queueInputBuffer(inIdx, 0, sampleSize, pts, 0)
                                extractor.advance()
                            }
                        }
                    }

                    val outIdx = codec.dequeueOutputBuffer(bufferInfo, 10_000L)
                    when {
                        outIdx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                            val newFmt = codec.outputFormat
                            val newSr = newFmt.getIntOrDefault(MediaFormat.KEY_SAMPLE_RATE, sampleRate)
                            val newCh = newFmt.getIntOrDefault(MediaFormat.KEY_CHANNEL_COUNT, channels)
                            if (newCh !in 1..2) {
                                throw IOException("Only mono and stereo audio are supported")
                            }
                            if (newSr > 0) sampleRate = newSr
                            channels = newCh
                            activePcmEncoding = newFmt.getIntOrDefault(
                                MediaFormat.KEY_PCM_ENCODING,
                                AudioFormat.ENCODING_PCM_16BIT,
                            )
                        }
                        outIdx >= 0 -> {
                            try {
                                if (bufferInfo.size > 0) {
                                    val outBuf = codec.getOutputBuffer(outIdx)
                                    if (outBuf != null) {
                                        outBuf.position(bufferInfo.offset)
                                        outBuf.limit(bufferInfo.offset + bufferInfo.size)
                                        writeCodecBufferAsTargetPcm(
                                            src = outBuf,
                                            byteLen = bufferInfo.size,
                                            srcEncoding = activePcmEncoding,
                                            dstSampleWidth = targetSampleWidth,
                                            scratch = codecScratch,
                                            out = pcmOut,
                                        )
                                    }
                                }
                                if ((bufferInfo.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                                    outputDone = true
                                }
                            } finally {
                                codec.releaseOutputBuffer(outIdx, false)
                            }
                        }
                    }
                }
            }

            checkCancelled()
            val frameSize = channels * targetSampleWidth
            val byteCount = output.length()
            if (byteCount == 0L || byteCount % frameSize != 0L) {
                throw IOException("Decoded audio is empty or contains an incomplete frame")
            }
            val frames = byteCount / frameSize
            if (frames > Int.MAX_VALUE) throw IOException("Decoded audio is too long")

            val tags = LinkedHashMap<String, String>()
            flacProbe?.tags?.forEach { (k, v) -> tags[k] = v }
            val retrieverArt = extractRetrieverMetadata(input, tags, needArtwork = flacProbe?.artwork == null)
            val artwork = flacProbe?.artwork ?: retrieverArt

            return DecodedAudio(
                metadata = mapOf("tags" to tags, "art_bytes" to artwork),
                channels = channels,
                sampleWidth = targetSampleWidth,
                sampleRate = sampleRate,
                numFrames = frames.toInt(),
                pcm = ByteArray(0),
                pcmFile = output,
            )
        } finally {
            try {
                codec?.stop()
            } catch (_: Exception) {
            }
            try {
                codec?.release()
            } catch (_: Exception) {
            }
            try {
                extractor.release()
            } catch (_: Exception) {
            }
        }
    }

    private class CodecScratchBuffers {
        var raw = ByteArray(65536)
        var conv = ByteArray(98304)

        fun ensureRaw(minSize: Int): ByteArray {
            if (raw.size < minSize) raw = ByteArray(maxOf(minSize, raw.size * 2))
            return raw
        }

        fun ensureConv(minSize: Int): ByteArray {
            if (conv.size < minSize) conv = ByteArray(maxOf(minSize, conv.size * 2))
            return conv
        }
    }

    private fun writeCodecBufferAsTargetPcm(
        src: ByteBuffer,
        byteLen: Int,
        srcEncoding: Int,
        dstSampleWidth: Int,
        scratch: CodecScratchBuffers,
        out: BufferedOutputStream,
    ) {
        val raw = scratch.ensureRaw(byteLen)
        src.get(raw, 0, byteLen)
        when (srcEncoding) {
            AudioFormat.ENCODING_PCM_16BIT -> {
                if (dstSampleWidth == 2) {
                    out.write(raw, 0, byteLen)
                } else {
                    val bb = ByteBuffer.wrap(raw, 0, byteLen).order(ByteOrder.LITTLE_ENDIAN)
                    val samples = byteLen / 2
                    val outLen = samples * dstSampleWidth
                    val conv = scratch.ensureConv(outLen)
                    var p = 0
                    repeat(samples) {
                        val s16 = bb.short.toInt()
                        if (dstSampleWidth == 3) {
                            val s24 = s16 shl 8
                            conv[p++] = s24.toByte()
                            conv[p++] = (s24 ushr 8).toByte()
                            conv[p++] = (s24 ushr 16).toByte()
                        } else {
                            val s32 = s16 shl 16
                            conv[p++] = s32.toByte()
                            conv[p++] = (s32 ushr 8).toByte()
                            conv[p++] = (s32 ushr 16).toByte()
                            conv[p++] = (s32 ushr 24).toByte()
                        }
                    }
                    out.write(conv, 0, outLen)
                }
            }
            AudioFormat.ENCODING_PCM_FLOAT -> {
                val bb = ByteBuffer.wrap(raw, 0, byteLen).order(ByteOrder.LITTLE_ENDIAN)
                val samples = byteLen / 4
                val outLen = samples * dstSampleWidth
                val conv = scratch.ensureConv(outLen)
                var p = 0
                repeat(samples) {
                    val rawF = bb.float
                    val f = if (rawF.isFinite()) rawF.toDouble().coerceIn(-1.0, 1.0) else 0.0
                    when (dstSampleWidth) {
                        2 -> {
                            val q = (f * 32768.0).roundToInt().coerceIn(-32768, 32767)
                            conv[p++] = q.toByte()
                            conv[p++] = (q ushr 8).toByte()
                        }
                        3 -> {
                            val q = (f * 8388608.0).roundToInt().coerceIn(-8388608, 8388607)
                            conv[p++] = q.toByte()
                            conv[p++] = (q ushr 8).toByte()
                            conv[p++] = (q ushr 16).toByte()
                        }
                        else -> {
                            val q = (f * 2147483648.0).roundToLong()
                                .coerceIn(-2147483648L, 2147483647L).toInt()
                            conv[p++] = q.toByte()
                            conv[p++] = (q ushr 8).toByte()
                            conv[p++] = (q ushr 16).toByte()
                            conv[p++] = (q ushr 24).toByte()
                        }
                    }
                }
                out.write(conv, 0, outLen)
            }
            ENCODING_PCM_24BIT_PACKED_Compat -> {
                if (dstSampleWidth == 3) {
                    out.write(raw, 0, byteLen)
                } else {
                    val samples = byteLen / 3
                    val outLen = samples * dstSampleWidth
                    val conv = scratch.ensureConv(outLen)
                    var r = 0
                    var p = 0
                    repeat(samples) {
                        val u = (raw[r++].toInt() and 0xff) or
                            ((raw[r++].toInt() and 0xff) shl 8) or
                            ((raw[r++].toInt() and 0xff) shl 16)
                        val s24 = if ((u and 0x800000) != 0) (u or -0x1000000) else u
                        if (dstSampleWidth == 2) {
                            val s16 = (s24 shr 8).coerceIn(-32768, 32767)
                            conv[p++] = s16.toByte()
                            conv[p++] = (s16 ushr 8).toByte()
                        } else {
                            val s32 = s24 shl 8
                            conv[p++] = s32.toByte()
                            conv[p++] = (s32 ushr 8).toByte()
                            conv[p++] = (s32 ushr 16).toByte()
                            conv[p++] = (s32 ushr 24).toByte()
                        }
                    }
                    out.write(conv, 0, outLen)
                }
            }
            ENCODING_PCM_32BIT_Compat -> {
                if (dstSampleWidth == 4) {
                    out.write(raw, 0, byteLen)
                } else {
                    val bb = ByteBuffer.wrap(raw, 0, byteLen).order(ByteOrder.LITTLE_ENDIAN)
                    val samples = byteLen / 4
                    val outLen = samples * dstSampleWidth
                    val conv = scratch.ensureConv(outLen)
                    var p = 0
                    repeat(samples) {
                        val s32 = bb.int
                        if (dstSampleWidth == 3) {
                            val s24 = s32 shr 8
                            conv[p++] = s24.toByte()
                            conv[p++] = (s24 ushr 8).toByte()
                            conv[p++] = (s24 ushr 16).toByte()
                        } else {
                            val s16 = s32 shr 16
                            conv[p++] = s16.toByte()
                            conv[p++] = (s16 ushr 8).toByte()
                        }
                    }
                    out.write(conv, 0, outLen)
                }
            }
            AudioFormat.ENCODING_PCM_8BIT -> {
                if (dstSampleWidth == 1) {
                    out.write(raw, 0, byteLen)
                } else {
                    val outLen = byteLen * dstSampleWidth
                    val conv = scratch.ensureConv(outLen)
                    var p = 0
                    for (idx in 0 until byteLen) {
                        val s8 = (raw[idx].toInt() and 0xff) - 128
                        when (dstSampleWidth) {
                            2 -> {
                                val s16 = s8 shl 8
                                conv[p++] = s16.toByte()
                                conv[p++] = (s16 ushr 8).toByte()
                            }
                            3 -> {
                                val s24 = s8 shl 16
                                conv[p++] = s24.toByte()
                                conv[p++] = (s24 ushr 8).toByte()
                                conv[p++] = (s24 ushr 16).toByte()
                            }
                            4 -> {
                                val s32 = s8 shl 24
                                conv[p++] = s32.toByte()
                                conv[p++] = (s32 ushr 8).toByte()
                                conv[p++] = (s32 ushr 16).toByte()
                                conv[p++] = (s32 ushr 24).toByte()
                            }
                            else -> throw IOException("Unsupported target sample width: $dstSampleWidth")
                        }
                    }
                    out.write(conv, 0, outLen)
                }
            }
            else -> throw IOException("Unsupported PCM output encoding from MediaCodec: $srcEncoding")
        }
    }
}

private fun MediaFormat.getIntOrDefault(key: String, defaultValue: Int): Int =
    if (containsKey(key)) {
        try {
            getInteger(key)
        } catch (_: Exception) {
            defaultValue
        }
    } else {
        defaultValue
    }
