package com.github.tenpandabnm.zlafplayer.decoder

import android.content.Context
import android.media.AudioFormat
import android.media.MediaCodec
import android.media.MediaExtractor
import android.media.MediaFormat
import android.media.MediaMetadataRetriever
import android.net.Uri
import android.os.Build
import android.os.ParcelFileDescriptor
import android.os.Process
import android.util.Log
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileDescriptor
import java.io.FileInputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.roundToInt
import kotlin.math.roundToLong
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

class StandardAudioDecoder(private val context: Context) {
    companion object {
        private const val TAG = "StandardAudioDecoder"
        private const val ENCODING_PCM_24BIT_PACKED_Compat = 21
        private const val ENCODING_PCM_32BIT_Compat = 22
        private const val PREBUFFER_NUMERATOR = 35L
        private const val PREBUFFER_DENOMINATOR = 100L
        private const val INV_SQRT2 = 0.70710677f

        fun clearStaleCache(context: Context) {
            val files = context.cacheDir.listFiles()
            if (files == null) {
                Log.w(TAG, "Unable to list audio cache")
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
                    Log.w(TAG, "Unable to remove stale audio cache: ${file.name}")
                }
            }
        }
    }

    suspend fun decode(uri: Uri): DecodedAudio =
        decodeProgressive(
            uri = uri,
            cancelled = AtomicBoolean(false),
            progressive = false,
            includeArtwork = true,
        )

    /**
     * Decodes [uri] using zero-copy `openFileDescriptor` + `MediaExtractor.setDataSource(fd, 0, len)`
     * whenever the provider exposes a seekable descriptor (falling back to a temp stream copy only
     * for non-seekable pipes or uncompressed containers needing random file access).
     *
     * When [progressive] is true and the stream exposes a duration, returns once ~0.35 s of PCM
     * is flushed to the backing file while a background worker drains `MediaCodec` with greedy
     * `0 µs` inner output loops.
     */
    suspend fun decodeProgressive(
        uri: Uri,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        progressive: Boolean = true,
        includeArtwork: Boolean = false,
    ): DecodedAudio {
        val ctx = currentCoroutineContext()
        val checkCancelled: () -> Unit = {
            ctx.ensureActive()
            if (cancelled.get()) throw DecodeCancelled()
        }

        if (uri.scheme == "file") {
            val directFile = uri.path?.let(::File)?.takeIf { it.isFile && it.canRead() }
            if (directFile != null) {
                return decodeFile(
                    input = directFile,
                    cancelled = cancelled,
                    progressive = progressive,
                    includeArtwork = includeArtwork,
                    checkCancelled = checkCancelled,
                )
            }
        }

        // Fast zero-copy path for seekable SAF content:// URIs on MediaCodec formats (FLAC/MP3/M4A/ALAC/OGG/Opus).
        if (uri.scheme == "content") {
            val pfd = runCatching { context.contentResolver.openFileDescriptor(uri, "r") }.getOrNull()
            if (pfd != null) {
                val statSize = pfd.statSize
                if (statSize >= 12L) {
                    val header = peekHeader(pfd.fileDescriptor, 12)
                    val isUncompressed = header != null && isUncompressedContainerMagic(header)
                    if (!isUncompressed && header != null) {
                        var ownsPfd = true
                        try {
                            if (detectMp4ProtectedCodecTag(pfd.fileDescriptor, statSize)) {
                                throw IOException("DRM-protected audio is not supported")
                            }
                            val output = File.createTempFile("zlaf-audio-", ".pcm", context.cacheDir)
                            var retained = false
                            try {
                                val flacProbe = probeFlacHeaderFromFd(pfd.fileDescriptor, statSize, includeArtwork)
                                val decoded = decodeWithMediaCodec(
                                    setDataSource = { extractor ->
                                        extractor.setDataSource(pfd.fileDescriptor, 0L, statSize)
                                    },
                                    closeSourceInBackground = pfd,
                                    retrieverSource = { retriever ->
                                        retriever.setDataSource(pfd.fileDescriptor, 0L, statSize)
                                    },
                                    output = output,
                                    flacProbe = flacProbe,
                                    cancelled = cancelled,
                                    progressive = progressive,
                                    includeArtwork = includeArtwork,
                                    checkCancelled = checkCancelled,
                                )
                                ownsPfd = decoded.progressive == null
                                retained = true
                                if (decoded.progressive == null) {
                                    ctx[Job]?.invokeOnCompletion { error ->
                                        if (error is CancellationException) output.delete()
                                    }
                                }
                                return decoded
                            } finally {
                                if (!retained) output.delete()
                            }
                        } catch (bad: IllegalArgumentException) {
                            if (ownsPfd) runCatching { pfd.close() }
                            throw bad
                        } catch (io: IOException) {
                            if (ownsPfd) runCatching { pfd.close() }
                            if (io.message?.contains("DRM", ignoreCase = true) == true) throw io
                            // Fall through to stream copy if provider FD isn't truly seekable for MediaExtractor.
                            Log.d(TAG, "FD zero-copy decode failed for $uri, falling back to stream copy: ${io.message}")
                        } catch (t: Throwable) {
                            if (ownsPfd) runCatching { pfd.close() }
                            throw t
                        } finally {
                            if (ownsPfd) runCatching { pfd.close() }
                        }
                    } else {
                        runCatching { pfd.close() }
                    }
                } else {
                    runCatching { pfd.close() }
                }
            }
        }

        // Fallback: stream copy into cacheDir (uncompressed WAV/AIFF/CAF or non-seekable pipes).
        val input = File.createTempFile("zlaf-input-", ".audio", context.cacheDir)
        var handoffDeleteToWorker = false
        try {
            val source = context.contentResolver.openInputStream(uri)
                ?: throw IOException("Cannot open selected document")
            source.use { stream ->
                BufferedOutputStream(input.outputStream(), 65536).use { output ->
                    val buffer = ByteArray(65536)
                    while (true) {
                        checkCancelled()
                        val count = stream.read(buffer)
                        if (count < 0) break
                        output.write(buffer, 0, count)
                    }
                    output.flush()
                }
            }
            val result = decodeFile(
                input = input,
                cancelled = cancelled,
                progressive = progressive,
                includeArtwork = includeArtwork,
                checkCancelled = checkCancelled,
                deleteInputWhenDone = true,
            )
            handoffDeleteToWorker = result.progressive != null
            return result
        } finally {
            if (!handoffDeleteToWorker) {
                input.delete()
            }
        }
    }

    /** Extracts embedded artwork off the critical playback-start path. */
    fun extractArtwork(uri: Uri, cancelled: AtomicBoolean = AtomicBoolean(false)): ByteArray? {
        if (cancelled.get()) return null
        if (uri.scheme == "file") {
            val file = uri.path?.let(::File)?.takeIf { it.isFile && it.canRead() } ?: return null
            val flacArt = UncompressedAudioReader.probeFlacMetadata(file)?.artwork
            if (flacArt != null && flacArt.isNotEmpty()) return flacArt
            return extractRetrieverMetadata(
                configure = { it.setDataSource(file.absolutePath) },
                tagsOut = LinkedHashMap(),
                needArtwork = true,
            )
        }
        if (uri.scheme == "content") {
            val pfd = runCatching { context.contentResolver.openFileDescriptor(uri, "r") }.getOrNull()
            if (pfd != null) {
                return pfd.use { fd ->
                    val len = fd.statSize
                    if (len >= 12L) {
                        probeFlacHeaderFromFd(fd.fileDescriptor, len, includeArtwork = true)?.artwork
                            ?.takeIf { it.isNotEmpty() }
                            ?: extractRetrieverMetadata(
                                configure = { it.setDataSource(fd.fileDescriptor, 0L, len) },
                                tagsOut = LinkedHashMap(),
                                needArtwork = true,
                            )
                    } else {
                        null
                    }
                }
            }
        }
        return null
    }

    private suspend fun decodeFile(
        input: File,
        cancelled: AtomicBoolean,
        progressive: Boolean,
        includeArtwork: Boolean,
        checkCancelled: () -> Unit,
        deleteInputWhenDone: Boolean = false,
    ): DecodedAudio {
        val ctx = currentCoroutineContext()
        if (UncompressedAudioReader.detectMp4ProtectedCodecTag(input)) {
            throw IOException("DRM-protected audio is not supported")
        }

        val output = File.createTempFile("zlaf-audio-", ".pcm", context.cacheDir)
        var retained = false
        try {
            val direct = UncompressedAudioReader.tryDecodeToPcmFile(input, output, checkCancelled)
            if (direct != null) {
                val enriched = enrichMetadataWithRetriever(input, direct, includeArtwork)
                ctx[Job]?.invokeOnCompletion { error ->
                    if (error is CancellationException) output.delete()
                }
                retained = true
                if (deleteInputWhenDone) input.delete()
                return enriched
            }

            val flacProbe = UncompressedAudioReader.probeFlacMetadata(input)
            val cleanupFile: AutoCloseable? = if (deleteInputWhenDone) {
                AutoCloseable { input.delete() }
            } else {
                null
            }
            val decoded = decodeWithMediaCodec(
                setDataSource = { extractor -> extractor.setDataSource(input.absolutePath) },
                closeSourceInBackground = cleanupFile,
                retrieverSource = { retriever -> retriever.setDataSource(input.absolutePath) },
                output = output,
                flacProbe = flacProbe,
                cancelled = cancelled,
                progressive = progressive,
                includeArtwork = includeArtwork,
                checkCancelled = checkCancelled,
            )
            if (decoded.progressive == null) {
                ctx[Job]?.invokeOnCompletion { error ->
                    if (error is CancellationException) output.delete()
                }
            }
            retained = true
            return decoded
        } finally {
            if (!retained) output.delete()
        }
    }

    private fun enrichMetadataWithRetriever(
        input: File,
        base: DecodedAudio,
        includeArtwork: Boolean,
    ): DecodedAudio {
        val existingTags = LinkedHashMap<String, String>()
        (base.metadata["tags"] as? Map<*, *>)?.forEach { (k, v) ->
            if (k is String && v is String && v.isNotBlank()) existingTags[k] = v
        }
        var art = base.metadata["art_bytes"] as? ByteArray
        val needArt = includeArtwork && art == null
        extractRetrieverMetadata(
            configure = { it.setDataSource(input.absolutePath) },
            tagsOut = existingTags,
            needArtwork = needArt,
        )?.let { if (art == null) art = it }
        val meta = LinkedHashMap<String, Any?>()
        meta["tags"] = existingTags
        meta["art_bytes"] = if (includeArtwork) art else null
        meta["has_embedded_artwork"] = (art != null) || !includeArtwork
        return base.copy(metadata = meta)
    }

    private fun extractRetrieverMetadata(
        configure: (MediaMetadataRetriever) -> Unit,
        tagsOut: MutableMap<String, String>,
        needArtwork: Boolean = true,
    ): ByteArray? {
        val retriever = MediaMetadataRetriever()
        return try {
            configure(retriever)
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
        setDataSource: (MediaExtractor) -> Unit,
        closeSourceInBackground: AutoCloseable?,
        retrieverSource: (MediaMetadataRetriever) -> Unit,
        output: File,
        flacProbe: FlacProbeMetadata?,
        cancelled: AtomicBoolean,
        progressive: Boolean,
        includeArtwork: Boolean,
        checkCancelled: () -> Unit,
    ): DecodedAudio {
        val extractor = MediaExtractor()
        var codec: MediaCodec? = null
        var transferredToBackground = false
        var pcmOut: BufferedOutputStream? = null
        try {
            try {
                setDataSource(extractor)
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
            var srcChannels = trackFormat.getIntOrDefault(MediaFormat.KEY_CHANNEL_COUNT, flacProbe?.channels ?: 0)
            if (sampleRate <= 0) throw IOException("Audio sample rate is missing")
            if (srcChannels <= 0) throw IOException("Audio channel count is missing")

            val sourceBits = flacProbe?.bitsPerSample
                ?: trackFormat.getIntOrDefault("bits-per-raw-sample", 0).takeIf { it > 0 }
                ?: trackFormat.getIntOrDefault("bits-per-sample", 16)

            val targetSampleWidth = when {
                sourceBits in 17..24 -> 3
                sourceBits > 24 -> 4
                else -> 2
            }

            if (targetSampleWidth >= 3) {
                trackFormat.setInteger(MediaFormat.KEY_PCM_ENCODING, AudioFormat.ENCODING_PCM_FLOAT)
            }

            val durationUs = trackFormat.getLongOrDefault(MediaFormat.KEY_DURATION, 0L)
            val estimatedFrames = when {
                flacProbe != null && flacProbe.totalSamples > 0L ->
                    flacProbe.totalSamples.coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
                durationUs > 0L ->
                    ((durationUs * sampleRate.toLong()) / 1_000_000L).coerceIn(1L, Int.MAX_VALUE.toLong()).toInt()
                else -> 0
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
            val activeCodec = codec

            var activePcmEncoding = trackFormat.getIntOrDefault(
                MediaFormat.KEY_PCM_ENCODING,
                AudioFormat.ENCODING_PCM_16BIT,
            )
            var outChannels = if (srcChannels > 2) 2 else srcChannels
            val bufferInfo = MediaCodec.BufferInfo()
            var inputDone = false
            var outputDone = false
            var writtenFrames = 0L

            val codecScratch = CodecScratchBuffers()
            val outStream = BufferedOutputStream(output.outputStream(), 65536)
            pcmOut = outStream

            fun drainOutputGreedy(allowWaitUs: Long): Boolean {
                var drainedAny = false
                var first = true
                while (!outputDone) {
                    val timeout = if (first) allowWaitUs else 0L
                    first = false
                    val outIdx = activeCodec.dequeueOutputBuffer(bufferInfo, timeout)
                    when {
                        outIdx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                            val newFmt = activeCodec.outputFormat
                            val newSr = newFmt.getIntOrDefault(MediaFormat.KEY_SAMPLE_RATE, sampleRate)
                            val newCh = newFmt.getIntOrDefault(MediaFormat.KEY_CHANNEL_COUNT, srcChannels)
                            if (newSr > 0) sampleRate = newSr
                            if (newCh > 0) {
                                srcChannels = newCh
                                outChannels = if (newCh > 2) 2 else newCh
                            }
                            activePcmEncoding = newFmt.getIntOrDefault(
                                MediaFormat.KEY_PCM_ENCODING,
                                AudioFormat.ENCODING_PCM_16BIT,
                            )
                        }
                        outIdx >= 0 -> {
                            drainedAny = true
                            try {
                                if (bufferInfo.size > 0) {
                                    val outBuf = activeCodec.getOutputBuffer(outIdx)
                                    if (outBuf != null) {
                                        outBuf.position(bufferInfo.offset)
                                        outBuf.limit(bufferInfo.offset + bufferInfo.size)
                                        val framesWritten = writeCodecBufferAsTargetPcm(
                                            src = outBuf,
                                            byteLen = bufferInfo.size,
                                            srcEncoding = activePcmEncoding,
                                            srcChannels = srcChannels,
                                            dstSampleWidth = targetSampleWidth,
                                            scratch = codecScratch,
                                            out = outStream,
                                        )
                                        writtenFrames += framesWritten.toLong()
                                    }
                                }
                                if ((bufferInfo.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                                    outputDone = true
                                }
                            } finally {
                                activeCodec.releaseOutputBuffer(outIdx, false)
                            }
                        }
                        else -> break
                    }
                }
                return drainedAny
            }

            fun feedInput(): Boolean {
                if (inputDone) return false
                val inIdx = activeCodec.dequeueInputBuffer(5_000L)
                if (inIdx < 0) return false
                val inBuf = activeCodec.getInputBuffer(inIdx) ?: return false
                inBuf.clear()
                val sampleSize = extractor.readSampleData(inBuf, 0)
                return if (sampleSize < 0) {
                    activeCodec.queueInputBuffer(inIdx, 0, 0, 0L, MediaCodec.BUFFER_FLAG_END_OF_STREAM)
                    inputDone = true
                    true
                } else {
                    val pts = extractor.sampleTime.coerceAtLeast(0L)
                    activeCodec.queueInputBuffer(inIdx, 0, sampleSize, pts, 0)
                    extractor.advance()
                    true
                }
            }

            val canGoProgressive = progressive && estimatedFrames > 0
            val prebufferTargetFrames = if (canGoProgressive) {
                minOf(
                    estimatedFrames.toLong(),
                    maxOf(2048L, (sampleRate.toLong() * PREBUFFER_NUMERATOR) / PREBUFFER_DENOMINATOR),
                )
            } else {
                Long.MAX_VALUE
            }

            while (!outputDone) {
                checkCancelled()
                feedInput()
                drainOutputGreedy(allowWaitUs = if (inputDone) 10_000L else 5_000L)
                if (canGoProgressive && writtenFrames >= prebufferTargetFrames && !outputDone) {
                    outStream.flush()
                    val tags = LinkedHashMap<String, String>()
                    flacProbe?.tags?.forEach { (k, v) -> tags[k] = v }
                    if (tags.isEmpty()) {
                        // Fast tag-only metadata probe without decoding embedded artwork on critical path.
                        extractRetrieverMetadata(retrieverSource, tags, needArtwork = false)
                    }
                    val reportedFrames = maxOf(writtenFrames, estimatedFrames.toLong())
                        .coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
                    val handle = ProgressiveDecodeHandle(reportedFrames, cancelled)
                    handle.publishProgress(writtenFrames.coerceAtMost(reportedFrames.toLong()).toInt())

                    val bgCodec = activeCodec
                    val bgExtractor = extractor
                    val bgStream = outStream
                    val bgCloseSource = closeSourceInBackground
                    val bgOutChannels = outChannels
                    val bgTargetSw = targetSampleWidth
                    val bgReportedFrames = reportedFrames
                    pcmOut = null
                    codec = null
                    transferredToBackground = true

                    val worker = Thread(
                        {
                            runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + 4) }
                            var succeeded = false
                            var lastFlushedFrames = writtenFrames
                            try {
                                while (!outputDone && !cancelled.get()) {
                                    feedInput()
                                    val drained = drainOutputGreedy(allowWaitUs = if (inputDone) 10_000L else 2_000L)
                                    if (drained && writtenFrames - lastFlushedFrames >= 4096L) {
                                        bgStream.flush()
                                        lastFlushedFrames = writtenFrames
                                        handle.publishProgress(
                                            writtenFrames.coerceAtMost(bgReportedFrames.toLong()).toInt(),
                                        )
                                    }
                                }
                                bgStream.flush()
                                if (cancelled.get()) {
                                    handle.markFailed(DecodeCancelled())
                                } else {
                                    val actualBytes = output.length()
                                    val frameSize = bgOutChannels * bgTargetSw
                                    if (actualBytes == 0L || frameSize <= 0) {
                                        handle.markFailed(IOException("Decoded audio is empty"))
                                    } else {
                                        succeeded = true
                                        handle.markCompleted()
                                    }
                                }
                            } catch (t: Throwable) {
                                handle.markFailed(t)
                            } finally {
                                runCatching { bgStream.close() }
                                runCatching { bgCodec.stop() }
                                runCatching { bgCodec.release() }
                                runCatching { bgExtractor.release() }
                                runCatching { bgCloseSource?.close() }
                                if (!succeeded) output.delete()
                                handle.onWorkerCleanupFinished()
                            }
                        },
                        "ZlafStdProgDec",
                    )
                    worker.isDaemon = true
                    worker.start()

                    val meta = LinkedHashMap<String, Any?>()
                    meta["tags"] = tags
                    meta["has_embedded_artwork"] = (flacProbe?.artwork != null) || !includeArtwork
                    if (includeArtwork && flacProbe?.artwork != null) {
                        meta["art_bytes"] = flacProbe.artwork
                    }
                    return DecodedAudio(
                        metadata = meta,
                        channels = outChannels,
                        sampleWidth = targetSampleWidth,
                        sampleRate = sampleRate,
                        numFrames = reportedFrames,
                        pcm = ByteArray(0),
                        pcmFile = output,
                        progressive = handle,
                    )
                }
            }

            outStream.flush()
            outStream.close()
            pcmOut = null

            checkCancelled()
            val frameSize = outChannels * targetSampleWidth
            val byteCount = output.length()
            if (byteCount == 0L || byteCount % frameSize != 0L) {
                throw IOException("Decoded audio is empty or contains an incomplete frame")
            }
            val frames = byteCount / frameSize
            if (frames > Int.MAX_VALUE) throw IOException("Decoded audio is too long")

            val tags = LinkedHashMap<String, String>()
            flacProbe?.tags?.forEach { (k, v) -> tags[k] = v }
            val retrieverArt = extractRetrieverMetadata(
                configure = retrieverSource,
                tagsOut = tags,
                needArtwork = includeArtwork && flacProbe?.artwork == null,
            )
            val artwork = if (includeArtwork) (flacProbe?.artwork ?: retrieverArt) else null

            val meta = LinkedHashMap<String, Any?>()
            meta["tags"] = tags
            meta["art_bytes"] = artwork
            meta["has_embedded_artwork"] = (artwork != null) || (flacProbe?.artwork != null) || !includeArtwork
            return DecodedAudio(
                metadata = meta,
                channels = outChannels,
                sampleWidth = targetSampleWidth,
                sampleRate = sampleRate,
                numFrames = frames.toInt(),
                pcm = ByteArray(0),
                pcmFile = output,
            )
        } finally {
            if (!transferredToBackground) {
                runCatching { pcmOut?.close() }
                runCatching { codec?.stop() }
                runCatching { codec?.release() }
                runCatching { extractor.release() }
                runCatching { closeSourceInBackground?.close() }
            }
        }
    }

    private class CodecScratchBuffers {
        var raw = ByteArray(65536)
        var shorts = ShortArray(32768)
        var floats = FloatArray(16384)
        var conv = ByteArray(98304)

        fun ensureRaw(minSize: Int): ByteArray {
            if (raw.size < minSize) raw = ByteArray(maxOf(minSize, raw.size * 2))
            return raw
        }

        fun ensureShorts(minSize: Int): ShortArray {
            if (shorts.size < minSize) shorts = ShortArray(maxOf(minSize, shorts.size * 2))
            return shorts
        }

        fun ensureFloats(minSize: Int): FloatArray {
            if (floats.size < minSize) floats = FloatArray(maxOf(minSize, floats.size * 2))
            return floats
        }

        fun ensureConv(minSize: Int): ByteArray {
            if (conv.size < minSize) conv = ByteArray(maxOf(minSize, conv.size * 2))
            return conv
        }
    }

    private fun foldDownFrameToStereo(src: FloatArray, base: Int, channels: Int, outLr: FloatArray) {
        var l = src[base]
        var r = if (channels > 1) src[base + 1] else l
        var norm = 1f
        when (channels) {
            3 -> {
                val c = src[base + 2] * INV_SQRT2
                l += c; r += c
                norm = 0.5858f
            }
            4 -> {
                l += src[base + 2] * INV_SQRT2
                r += src[base + 3] * INV_SQRT2
                norm = 0.5858f
            }
            5 -> {
                val c = src[base + 2] * INV_SQRT2
                l += c + src[base + 3] * INV_SQRT2
                r += c + src[base + 4] * INV_SQRT2
                norm = 0.4142f
            }
            else -> {
                // 5.1+ (L, R, C, LFE, SL, SR, ...): skip LFE channel 3, fold C equally and surrounds pairwise.
                val c = src[base + 2] * INV_SQRT2
                l += c + src[base + 4] * INV_SQRT2
                r += c + src[base + 5] * INV_SQRT2
                var extra = 6
                while (extra < channels) {
                    if ((extra and 1) == 0) l += src[base + extra] * 0.5f
                    else r += src[base + extra] * 0.5f
                    extra++
                }
                norm = 0.4142f
            }
        }
        outLr[0] = if (l.isFinite()) (l * norm).coerceIn(-1f, 1f) else 0f
        outLr[1] = if (r.isFinite()) (r * norm).coerceIn(-1f, 1f) else 0f
    }

    /**
     * Converts a `MediaCodec` PCM output buffer to target little-endian PCM using bulk buffer
     * reads and folds down `>2ch` layouts to stereo. Returns the number of output frames written.
     */
    private fun writeCodecBufferAsTargetPcm(
        src: ByteBuffer,
        byteLen: Int,
        srcEncoding: Int,
        srcChannels: Int,
        dstSampleWidth: Int,
        scratch: CodecScratchBuffers,
        out: BufferedOutputStream,
    ): Int {
        val ch = srcChannels.coerceAtLeast(1)
        val outCh = if (ch > 2) 2 else ch
        val foldDown = ch > 2

        when (srcEncoding) {
            AudioFormat.ENCODING_PCM_16BIT -> {
                val samples = byteLen / 2
                val frames = samples / ch
                if (frames <= 0) return 0
                if (!foldDown && dstSampleWidth == 2) {
                    val raw = scratch.ensureRaw(byteLen)
                    src.get(raw, 0, byteLen)
                    out.write(raw, 0, byteLen)
                    return frames
                }
                val sBuf = src.order(ByteOrder.LITTLE_ENDIAN).asShortBuffer()
                val shorts = scratch.ensureShorts(samples)
                sBuf.get(shorts, 0, samples)
                if (foldDown) {
                    val floats = scratch.ensureFloats(samples)
                    for (i in 0 until samples) floats[i] = shorts[i] * (1f / 32768f)
                    writeFloatsWithFoldDown(floats, frames, ch, dstSampleWidth, scratch, out)
                    return frames
                }
                val outLen = samples * dstSampleWidth
                val conv = scratch.ensureConv(outLen)
                var p = 0
                if (dstSampleWidth == 3) {
                    for (i in 0 until samples) {
                        val s24 = shorts[i].toInt() shl 8
                        conv[p++] = s24.toByte()
                        conv[p++] = (s24 ushr 8).toByte()
                        conv[p++] = (s24 ushr 16).toByte()
                    }
                } else {
                    for (i in 0 until samples) {
                        val s32 = shorts[i].toInt() shl 16
                        conv[p++] = s32.toByte()
                        conv[p++] = (s32 ushr 8).toByte()
                        conv[p++] = (s32 ushr 16).toByte()
                        conv[p++] = (s32 ushr 24).toByte()
                    }
                }
                out.write(conv, 0, outLen)
                return frames
            }
            AudioFormat.ENCODING_PCM_FLOAT -> {
                val samples = byteLen / 4
                val frames = samples / ch
                if (frames <= 0) return 0
                val fBuf = src.order(ByteOrder.LITTLE_ENDIAN).asFloatBuffer()
                val floats = scratch.ensureFloats(samples)
                fBuf.get(floats, 0, samples)
                if (foldDown) {
                    writeFloatsWithFoldDown(floats, frames, ch, dstSampleWidth, scratch, out)
                    return frames
                }
                val outLen = samples * dstSampleWidth
                val conv = scratch.ensureConv(outLen)
                var p = 0
                when (dstSampleWidth) {
                    2 -> {
                        for (i in 0 until samples) {
                            val rawF = floats[i]
                            val f = if (rawF.isFinite()) rawF.coerceIn(-1f, 1f) else 0f
                            val q = (f * 32767f).roundToInt().coerceIn(-32768, 32767)
                            conv[p++] = q.toByte()
                            conv[p++] = (q ushr 8).toByte()
                        }
                    }
                    3 -> {
                        for (i in 0 until samples) {
                            val rawF = floats[i]
                            val f = if (rawF.isFinite()) rawF.toDouble().coerceIn(-1.0, 1.0) else 0.0
                            val q = (f * 8388608.0).roundToInt().coerceIn(-8388608, 8388607)
                            conv[p++] = q.toByte()
                            conv[p++] = (q ushr 8).toByte()
                            conv[p++] = (q ushr 16).toByte()
                        }
                    }
                    else -> {
                        for (i in 0 until samples) {
                            val rawF = floats[i]
                            val f = if (rawF.isFinite()) rawF.toDouble().coerceIn(-1.0, 1.0) else 0.0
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
                return frames
            }
            ENCODING_PCM_24BIT_PACKED_Compat -> {
                val samples = byteLen / 3
                val frames = samples / ch
                if (frames <= 0) return 0
                val raw = scratch.ensureRaw(byteLen)
                src.get(raw, 0, byteLen)
                if (!foldDown && dstSampleWidth == 3) {
                    out.write(raw, 0, byteLen)
                    return frames
                }
                if (foldDown) {
                    val floats = scratch.ensureFloats(samples)
                    var r = 0
                    for (i in 0 until samples) {
                        val u = (raw[r++].toInt() and 0xff) or
                            ((raw[r++].toInt() and 0xff) shl 8) or
                            ((raw[r++].toInt() and 0xff) shl 16)
                        val s24 = if ((u and 0x800000) != 0) (u or -0x1000000) else u
                        floats[i] = s24 * (1f / 8388608f)
                    }
                    writeFloatsWithFoldDown(floats, frames, ch, dstSampleWidth, scratch, out)
                    return frames
                }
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
                return frames
            }
            ENCODING_PCM_32BIT_Compat -> {
                val samples = byteLen / 4
                val frames = samples / ch
                if (frames <= 0) return 0
                val raw = scratch.ensureRaw(byteLen)
                src.get(raw, 0, byteLen)
                if (!foldDown && dstSampleWidth == 4) {
                    out.write(raw, 0, byteLen)
                    return frames
                }
                val bb = ByteBuffer.wrap(raw, 0, byteLen).order(ByteOrder.LITTLE_ENDIAN)
                if (foldDown) {
                    val floats = scratch.ensureFloats(samples)
                    for (i in 0 until samples) floats[i] = (bb.int.toDouble() / 2147483648.0).toFloat()
                    writeFloatsWithFoldDown(floats, frames, ch, dstSampleWidth, scratch, out)
                    return frames
                }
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
                return frames
            }
            AudioFormat.ENCODING_PCM_8BIT -> {
                val frames = byteLen / ch
                if (frames <= 0) return 0
                val raw = scratch.ensureRaw(byteLen)
                src.get(raw, 0, byteLen)
                if (!foldDown && dstSampleWidth == 1) {
                    out.write(raw, 0, byteLen)
                    return frames
                }
                if (foldDown) {
                    val floats = scratch.ensureFloats(byteLen)
                    for (i in 0 until byteLen) floats[i] = ((raw[i].toInt() and 0xff) - 128) * (1f / 128f)
                    writeFloatsWithFoldDown(floats, frames, ch, dstSampleWidth, scratch, out)
                    return frames
                }
                val outLen = outCh * frames * dstSampleWidth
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
                return frames
            }
            else -> throw IOException("Unsupported PCM output encoding from MediaCodec: $srcEncoding")
        }
    }

    private fun writeFloatsWithFoldDown(
        floats: FloatArray,
        frames: Int,
        srcChannels: Int,
        dstSampleWidth: Int,
        scratch: CodecScratchBuffers,
        out: BufferedOutputStream,
    ) {
        val outLen = frames * 2 * dstSampleWidth
        val conv = scratch.ensureConv(outLen)
        val lr = FloatArray(2)
        var p = 0
        for (f in 0 until frames) {
            foldDownFrameToStereo(floats, f * srcChannels, srcChannels, lr)
            for (c in 0..1) {
                val v = lr[c].toDouble()
                when (dstSampleWidth) {
                    2 -> {
                        val q = (v * 32767.0).roundToInt().coerceIn(-32768, 32767)
                        conv[p++] = q.toByte()
                        conv[p++] = (q ushr 8).toByte()
                    }
                    3 -> {
                        val q = (v * 8388608.0).roundToInt().coerceIn(-8388608, 8388607)
                        conv[p++] = q.toByte()
                        conv[p++] = (q ushr 8).toByte()
                        conv[p++] = (q ushr 16).toByte()
                    }
                    else -> {
                        val q = (v * 2147483648.0).roundToLong()
                            .coerceIn(-2147483648L, 2147483647L).toInt()
                        conv[p++] = q.toByte()
                        conv[p++] = (q ushr 8).toByte()
                        conv[p++] = (q ushr 16).toByte()
                        conv[p++] = (q ushr 24).toByte()
                    }
                }
            }
        }
        out.write(conv, 0, outLen)
    }

    private fun peekHeader(fd: FileDescriptor, len: Int): ByteArray? =
        try {
            val ch = FileInputStream(fd).channel
            val bb = ByteBuffer.allocate(len)
            var pos = 0L
            while (bb.hasRemaining()) {
                val n = ch.read(bb, pos)
                if (n < 0) break
                pos += n.toLong()
            }
            if (bb.position() < len) null else bb.array()
        } catch (_: Exception) {
            null
        }

    private fun isUncompressedContainerMagic(header: ByteArray): Boolean {
        if (header.size < 12) return false
        val magic4 = String(header, 0, 4, Charsets.ISO_8859_1)
        val formType = String(header, 8, 4, Charsets.ISO_8859_1)
        return (magic4 == "RIFF" && formType == "WAVE") ||
            (magic4 == "FORM" && (formType == "AIFF" || formType == "AIFC")) ||
            magic4 == "caff"
    }

    private fun detectMp4ProtectedCodecTag(fd: FileDescriptor, length: Long): Boolean {
        if (length < 16L) return false
        val scan = minOf(length, 512_000L).toInt()
        val buf = ByteArray(scan)
        return try {
            val ch = FileInputStream(fd).channel
            val bb = ByteBuffer.wrap(buf)
            var pos = 0L
            while (bb.hasRemaining()) {
                val n = ch.read(bb, pos)
                if (n < 0) break
                pos += n.toLong()
            }
            val filled = bb.position()
            if (filled < 12) return false
            val isIsoBmff = buf[4] == 'f'.code.toByte() &&
                buf[5] == 't'.code.toByte() &&
                buf[6] == 'y'.code.toByte() &&
                buf[7] == 'p'.code.toByte()
            if (!isIsoBmff) return false
            scanIsoBmff(buf, 0, filled)
        } catch (_: Exception) {
            false
        }
    }

    private fun scanIsoBmff(buf: ByteArray, start: Int, limit: Int): Boolean {
        var pos = start
        while (pos + 8 <= limit) {
            val size32 = ((buf[pos].toLong() and 0xffL) shl 24) or
                ((buf[pos + 1].toLong() and 0xffL) shl 16) or
                ((buf[pos + 2].toLong() and 0xffL) shl 8) or
                (buf[pos + 3].toLong() and 0xffL)
            val type = String(buf, pos + 4, 4, Charsets.ISO_8859_1)
            val headerLen = if (size32 == 1L) 16 else 8
            val boxSize = when {
                size32 == 0L -> (limit - pos).toLong()
                size32 == 1L -> {
                    if (pos + 16 > limit) return false
                    var v = 0L
                    for (b in 0 until 8) v = (v shl 8) or (buf[pos + 8 + b].toLong() and 0xffL)
                    v
                }
                else -> size32
            }
            if (boxSize < headerLen || pos + boxSize > limit) break
            if (isProtectedCodecTag(type)) return true
            val boxEnd = (pos + boxSize).toInt()
            when (type) {
                "moov", "trak", "mdia", "minf", "stbl", "udta" -> {
                    if (scanIsoBmff(buf, pos + headerLen, boxEnd)) return true
                }
                "stsd" -> {
                    if (pos + headerLen + 8 <= boxEnd &&
                        scanIsoBmff(buf, pos + headerLen + 8, boxEnd)
                    ) return true
                }
            }
            pos = boxEnd
        }
        return false
    }

    private fun probeFlacHeaderFromFd(
        fd: FileDescriptor,
        length: Long,
        includeArtwork: Boolean,
    ): FlacProbeMetadata? {
        if (length < 42L) return null
        return try {
            val ch = FileInputStream(fd).channel
            fun readAt(pos: Long, len: Int): ByteArray? {
                if (pos < 0L || pos + len > length) return null
                val out = ByteArray(len)
                val bb = ByteBuffer.wrap(out)
                var cur = pos
                while (bb.hasRemaining()) {
                    val n = ch.read(bb, cur)
                    if (n < 0) return null
                    cur += n.toLong()
                }
                return out
            }
            val magic = readAt(0L, 4) ?: return null
            if (String(magic, Charsets.ISO_8859_1) != "fLaC") return null
            var pos = 4L
            var sampleRate = 0
            var channels = 0
            var bitsPerSample = 0
            var totalSamples = 0L
            val tags = LinkedHashMap<String, String>()
            var artwork: ByteArray? = null
            var isLast = false
            while (!isLast && pos + 4L <= length) {
                val hdr = readAt(pos, 4) ?: break
                pos += 4L
                val blockHdr = hdr[0].toInt() and 0xff
                isLast = (blockHdr and 0x80) != 0
                val blockType = blockHdr and 0x7f
                val blockLen = ((hdr[1].toInt() and 0xff) shl 16) or
                    ((hdr[2].toInt() and 0xff) shl 8) or
                    (hdr[3].toInt() and 0xff)
                val nextPos = pos + blockLen.toLong()
                if (nextPos > length) break
                if (blockType == 0 && blockLen >= 34) {
                    val si = readAt(pos, 34) ?: break
                    sampleRate = ((si[10].toInt() and 0xff) shl 12) or
                        ((si[11].toInt() and 0xff) shl 4) or
                        ((si[12].toInt() and 0xf0) ushr 4)
                    channels = (((si[12].toInt() and 0x0e) ushr 1) + 1)
                    bitsPerSample = (((si[12].toInt() and 0x01) shl 4) or
                        ((si[13].toInt() and 0xf0) ushr 4)) + 1
                    totalSamples = ((si[13].toLong() and 0x0fL) shl 32) or
                        ((si[14].toLong() and 0xffL) shl 24) or
                        ((si[15].toLong() and 0xffL) shl 16) or
                        ((si[16].toLong() and 0xffL) shl 8) or
                        (si[17].toLong() and 0xffL)
                } else if (blockType == 4 && blockLen in 8..4_194_304) {
                    val vc = readAt(pos, blockLen) ?: break
                    parseVorbisComments(vc, tags)
                } else if (includeArtwork && blockType == 6 && artwork == null && blockLen in 32..16_777_216) {
                    val pic = readAt(pos, blockLen)
                    if (pic != null) artwork = extractFlacPictureBytes(pic)
                }
                pos = nextPos
            }
            if (sampleRate <= 0 || channels <= 0) null
            else FlacProbeMetadata(sampleRate, channels, bitsPerSample, totalSamples, tags, artwork)
        } catch (_: Exception) {
            null
        }
    }

    private fun parseVorbisComments(vc: ByteArray, tags: MutableMap<String, String>) {
        if (vc.size < 8) return
        fun i32le(p: Int) = (vc[p].toInt() and 0xff) or
            ((vc[p + 1].toInt() and 0xff) shl 8) or
            ((vc[p + 2].toInt() and 0xff) shl 16) or
            ((vc[p + 3].toInt() and 0xff) shl 24)
        var p = 0
        val vendorLen = i32le(p); p += 4
        if (vendorLen < 0 || p + vendorLen + 4 > vc.size) return
        p += vendorLen
        val count = i32le(p); p += 4
        if (count < 0 || count > 4096) return
        repeat(count) {
            if (p + 4 > vc.size) return
            val cLen = i32le(p); p += 4
            if (cLen < 0 || p + cLen > vc.size) return
            val entry = String(vc, p, cLen, Charsets.UTF_8)
            p += cLen
            val eq = entry.indexOf('=')
            if (eq > 0) {
                val rawKey = entry.substring(0, eq).trim().lowercase()
                val v = entry.substring(eq + 1).trim()
                if (v.isNotEmpty()) {
                    val mapped = when (rawKey) {
                        "title", "artist", "album", "genre", "tracknumber", "comment" -> rawKey
                        "track" -> "tracknumber"
                        "description" -> "comment"
                        "year", "date" -> "year"
                        else -> null
                    }
                    if (mapped != null && !tags.containsKey(mapped)) {
                        tags[mapped] = if (mapped == "year" && v.length > 4) v.take(4) else v
                    }
                }
            }
        }
    }

    private fun extractFlacPictureBytes(pic: ByteArray): ByteArray? {
        if (pic.size < 32) return null
        fun i32be(p: Int) = ((pic[p].toInt() and 0xff) shl 24) or
            ((pic[p + 1].toInt() and 0xff) shl 16) or
            ((pic[p + 2].toInt() and 0xff) shl 8) or
            (pic[p + 3].toInt() and 0xff)
        var p = 4 // skip picture type
        val mimeLen = i32be(p); p += 4
        if (mimeLen < 0 || p + mimeLen + 4 > pic.size) return null
        p += mimeLen
        val descLen = i32be(p); p += 4
        if (descLen < 0 || p + descLen + 20 > pic.size) return null
        p += descLen + 16
        val dataLen = i32be(p); p += 4
        if (dataLen <= 0 || dataLen > 16_777_216 || p + dataLen > pic.size) return null
        return pic.copyOfRange(p, p + dataLen)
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

private fun MediaFormat.getLongOrDefault(key: String, defaultValue: Long): Long =
    if (containsKey(key)) {
        try {
            getLong(key)
        } catch (_: Exception) {
            defaultValue
        }
    } else {
        defaultValue
    }
