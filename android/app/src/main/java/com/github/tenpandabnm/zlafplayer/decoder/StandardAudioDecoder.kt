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
import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import android.util.Log
import com.github.tenpandabnm.zlafplayer.prefs.PlayerPreferences
import com.github.tenpandabnm.zlafplayer.prefs.StandardDecoderPreference
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileDescriptor
import java.io.FileInputStream
import java.io.IOException
import java.nio.Buffer
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Locale
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.roundToInt
import kotlin.math.roundToLong
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

/**
 * Decoder backend tier for standard (non-`.7ZLAF`) audio formats, ordered by [StandardDecoderRouter].
 */
enum class StandardDecoderTier {
    /** OS-provided in-process software `MediaCodec` (`c2.android.inproc.*`, Android 17 QPR2+). */
    INPROC_MEDIACODEC,
    /** Bundled native Symphonia 0.5.5 JNI decoder (API 26+). */
    SYMPHONIA_JNI,
    /** Default Android platform `MediaCodec` decoder fallback. */
    PLATFORM_MEDIACODEC,
}

/**
 * Pure JVM-testable 3-tier routing policy for standard (non-`.7ZLAF`) audio streams:
 * 1. OS in-process software decoder (`c2.android.inproc.*`, Android 17 QPR2+)
 * 2. Bundled `Symphonia 0.5.5 (JNI)` (Android 8.0 AOSP–17 pre-QPR2, API 26+)
 * 3. Platform `MediaCodec` fallback (Opus on API 26–36, xHE-AAC, unsupported profiles)
 */
object StandardDecoderRouter {
    /** Display label recorded for [DecodedAudio.decoderBackend] when decoding via Symphonia JNI. */
    const val BACKEND_SYMPHONIA = "Symphonia 0.5.5 (JNI)"

    private val SYMPHONIA_SUPPORTED_MIMES = setOf(
        "audio/flac",
        "audio/x-flac",
        "audio/mpeg",
        "audio/mp3",
        "audio/mp4a-latm",
        "audio/mp4",
        "audio/m4a",
        "audio/aac",
        "audio/alac",
        "audio/ogg",
        "audio/vorbis",
        "audio/wav",
        "audio/x-wav",
        "audio/wave",
        "audio/vnd.wave",
        "audio/aiff",
        "audio/x-aiff",
    )

    /**
     * Returns `true` if [mime] matches an audio MIME type supported by the bundled Symphonia decoder.
     *
     * Matching trims surrounding whitespace and folds ASCII case using [Locale.ROOT].
     *
     * @param mime Candidate audio MIME type, or `null`/blank when unknown.
     * @return `true` if Symphonia can attempt decoding this MIME type.
     */
    fun isSymphoniaCandidateMime(mime: String?): Boolean {
        if (mime.isNullOrBlank()) return false
        return mime.trim().lowercase(Locale.ROOT) in SYMPHONIA_SUPPORTED_MIMES
    }

    /**
     * Computes the ordered fallback chain of [StandardDecoderTier] backends to attempt for a stream.
     *
     * When [mime] is `null` or blank, [StandardDecoderTier.SYMPHONIA_JNI] remains eligible whenever
     * [symphoniaLoaded] is `true` so container probing can proceed. [StandardDecoderTier.PLATFORM_MEDIACODEC]
     * is always included as the terminal fallback.
     *
     * @param mime Sniffed or declared audio MIME type, or `null` if unknown.
     * @param inprocName Resolved in-process software `MediaCodec` component name, or `null` if unavailable.
     * @param symphoniaLoaded Whether the native Symphonia JNI library loaded successfully.
     * @param pref User or diagnostic decoder selection preference.
     * @return Non-empty list of tiers ordered from highest to lowest priority.
     */
    fun decideOrder(
        mime: String?,
        inprocName: String?,
        symphoniaLoaded: Boolean,
        pref: StandardDecoderPreference = StandardDecoderPreference.AUTO,
    ): List<StandardDecoderTier> {
        val hasInproc = !inprocName.isNullOrBlank()
        val symphoniaEligible = symphoniaLoaded && (mime.isNullOrBlank() || isSymphoniaCandidateMime(mime))

        return when (pref) {
            StandardDecoderPreference.FORCE_PLATFORM_MEDIACODEC -> {
                listOf(StandardDecoderTier.PLATFORM_MEDIACODEC)
            }
            StandardDecoderPreference.PREFER_SYMPHONIA -> buildList {
                if (symphoniaEligible) add(StandardDecoderTier.SYMPHONIA_JNI)
                if (hasInproc) add(StandardDecoderTier.INPROC_MEDIACODEC)
                add(StandardDecoderTier.PLATFORM_MEDIACODEC)
            }
            StandardDecoderPreference.PREFER_OS_INPROC,
            StandardDecoderPreference.AUTO -> buildList {
                if (hasInproc) add(StandardDecoderTier.INPROC_MEDIACODEC)
                if (symphoniaEligible) add(StandardDecoderTier.SYMPHONIA_JNI)
                add(StandardDecoderTier.PLATFORM_MEDIACODEC)
            }
        }
    }

    /**
     * Formats a resolved `MediaCodec` component name into a displayable backend label.
     *
     * @param codecName Platform codec name from `MediaCodec.getName()`, or `null`/blank.
     * @return `"MediaCodec (<codecName>)"`, or `"MediaCodec (default)"` when [codecName] is null or blank.
     */
    fun formatMediaCodecBackend(codecName: String?): String =
        if (codecName.isNullOrBlank()) "MediaCodec (default)" else "MediaCodec ($codecName)"
}

/**
 * Decodes standard (non-`.7ZLAF`) audio files and SAF `content://` URIs into interleaved signed
 * little-endian PCM temporary files in [Context.getCacheDir].
 *
 * Decoding routes through:
 * - [UncompressedAudioReader] for bit-exact WAV/AIFF/CAF reads (unless [StandardDecoderPreference.PREFER_SYMPHONIA] is active).
 * - Zero-copy seekable file descriptors for `content://` URIs, falling back to a cached stream copy for
 *   non-seekable pipes or uncompressed containers.
 * - The 3-tier [StandardDecoderRouter] chain (`INPROC_MEDIACODEC`, `SYMPHONIA_JNI`, `PLATFORM_MEDIACODEC`),
 *   supporting progressive playback startup, high-precision (16/24/32-bit) PCM output, stereo fold-down
 *   for `>2ch` streams, DRM rejection, and FLAC/retriever metadata extraction.
 *
 * @param context Android context used for `ContentResolver`, cache temp files, and [PlayerPreferences].
 */
class StandardAudioDecoder(private val context: Context) {
    private val playerPrefs by lazy { runCatching { PlayerPreferences(context) }.getOrNull() }

    /** Reads the user's [StandardDecoderPreference], defaulting to [StandardDecoderPreference.AUTO]. */
    private fun currentPreference(): StandardDecoderPreference =
        playerPrefs?.standardDecoderPreference ?: StandardDecoderPreference.AUTO

    /** Persists the active decoder backend label for diagnostics if [backend] is non-blank. */
    private fun recordActiveBackend(backend: String) {
        if (backend.isNotBlank()) {
            runCatching { playerPrefs?.lastActiveDecoderBackend = backend }
        }
    }

    /**
     * Checks whether [fd] supports random seeking via `lseek(SEEK_CUR, 0)` without moving its offset.
     */
    private fun isSeekableFd(fd: FileDescriptor): Boolean =
        try {
            Os.lseek(fd, 0L, OsConstants.SEEK_CUR) >= 0L
        } catch (_: ErrnoException) {
            false
        } catch (_: Throwable) {
            false
        }

    /**
     * Infers an audio MIME hint from leading container magic bytes, falling back to the file extension.
     *
     * Recognizes `fLaC`, `RIFF`/`WAVE`, `FORM`/`AIFF`|`AIFC`, `OggS` (distinguishing `OpusHead` vs `vorbis`),
     * `ID3`/MPEG frame sync (`0xFFE0`), and ISO BMFF `ftyp` boxes before checking [fallbackName].
     *
     * @param header Leading bytes read from the stream (up to 64 bytes recommended), or `null`.
     * @param fallbackName Optional filename or URI path segment used for extension fallback.
     * @return Sniffed audio MIME type string, or `null` if unrecognized.
     */
    private fun sniffMimeHintFromHeader(header: ByteArray?, fallbackName: String? = null): String? {
        if (header != null && header.size >= 4) {
            val h4 = String(header, 0, 4, Charsets.ISO_8859_1)
            when {
                h4 == "fLaC" -> return InprocMediaCodecProber.MIME_FLAC
                h4 == "RIFF" && header.size >= 12 &&
                    String(header, 8, 4, Charsets.ISO_8859_1) == "WAVE" -> return "audio/wav"
                h4 == "FORM" && header.size >= 12 &&
                    String(header, 8, 4, Charsets.ISO_8859_1).let { it == "AIFF" || it == "AIFC" } -> return "audio/aiff"
                h4 == "OggS" -> {
                    val text = String(header, 0, minOf(header.size, 64), Charsets.ISO_8859_1)
                    if (text.contains("OpusHead")) return InprocMediaCodecProber.MIME_OPUS
                    if (text.contains("vorbis")) return "audio/vorbis"
                    return "audio/ogg"
                }
                h4.startsWith("ID3") -> return InprocMediaCodecProber.MIME_MP3
                (header[0].toInt() and 0xFF) == 0xFF && (header[1].toInt() and 0xE0) == 0xE0 ->
                    return InprocMediaCodecProber.MIME_MP3
                header.size >= 8 &&
                    header[4] == 'f'.code.toByte() &&
                    header[5] == 't'.code.toByte() &&
                    header[6] == 'y'.code.toByte() &&
                    header[7] == 'p'.code.toByte() -> return InprocMediaCodecProber.MIME_AAC
            }
        }
        val ext = fallbackName?.substringAfterLast('.', "")?.lowercase(Locale.ROOT)
        return when (ext) {
            "flac" -> InprocMediaCodecProber.MIME_FLAC
            "mp3" -> InprocMediaCodecProber.MIME_MP3
            "m4a", "mp4", "aac" -> InprocMediaCodecProber.MIME_AAC
            "opus" -> InprocMediaCodecProber.MIME_OPUS
            "ogg", "oga" -> "audio/ogg"
            "wav" -> "audio/wav"
            "aif", "aiff", "aifc" -> "audio/aiff"
            else -> null
        }
    }

    companion object {
        private const val TAG = "StandardAudioDecoder"
        private const val ENCODING_PCM_24BIT_PACKED_Compat = 21
        private const val ENCODING_PCM_32BIT_Compat = 22
        private const val PREBUFFER_NUMERATOR = 35L
        private const val PREBUFFER_DENOMINATOR = 100L
        private const val INV_SQRT2 = 0.70710677f

        /**
         * Deletes leftover temporary input, PCM, archive, and artwork cache files (`zlaf-*`)
         * in [context]'s cache directory from previous or interrupted playback sessions.
         *
         * @param context Context providing [Context.getCacheDir].
         */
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

    /**
     * Decodes the entire audio stream at [uri] into a temporary PCM file with embedded artwork included.
     *
     * Equivalent to calling [decodeProgressive] with `progressive = false` and `includeArtwork = true`.
     *
     * @param uri `file://` or `content://` URI of the audio document.
     * @return Fully decoded [DecodedAudio] backed by a temporary `.pcm` file in cache.
     * @throws IOException If the source cannot be read, is DRM-protected, or no backend can decode it.
     * @throws CancellationException If the calling coroutine is cancelled.
     */
    suspend fun decode(uri: Uri): DecodedAudio =
        decodeProgressive(
            uri = uri,
            cancelled = AtomicBoolean(false),
            progressive = false,
            includeArtwork = true,
        )

    /**
     * Decodes [uri] using zero-copy `openFileDescriptor` across Tiers 1/2/3 whenever a `content://`
     * provider exposes a seekable descriptor for a compressed stream, falling back to a temporary
     * stream copy in cache for non-seekable pipes or uncompressed containers needing random file access.
     *
     * When [progressive] is `true` and the stream exposes a total frame/duration estimate, returns
     * once ~0.35 s (minimum 2048 frames) of PCM is flushed to the backing file while a background
     * daemon thread finishes decoding (`MediaCodec` with greedy `0 µs` inner output loops, or
     * Symphonia JNI) and owns closing the source descriptor/temp input.
     *
     * @param uri `file://` or `content://` URI of the audio document.
     * @param cancelled Shared cancellation flag polled during decoding and background streaming.
     * @param progressive Whether to return early with a [ProgressiveDecodeHandle] once prebuffered.
     * @param includeArtwork Whether to extract embedded cover art bytes into `metadata["art_bytes"]`.
     * @return [DecodedAudio] backed by a temporary `.pcm` file; callers own deleting `pcmFile` once done.
     * @throws IOException If the document cannot be opened, is DRM-protected, or decoding fails.
     * @throws DecodeCancelled If [cancelled] is set during foreground decoding.
     * @throws CancellationException If the calling coroutine is cancelled.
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

        // Fast zero-copy path for seekable SAF content:// URIs across Tiers 1/2/3.
        if (uri.scheme == "content") {
            val pfd = runCatching { context.contentResolver.openFileDescriptor(uri, "r") }.getOrNull()
            if (pfd != null) {
                val statSize = pfd.statSize
                val seekable = statSize >= 12L && isSeekableFd(pfd.fileDescriptor)
                if (seekable) {
                    val header = peekHeader(pfd.fileDescriptor, 64)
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
                                val mimeHint = sniffMimeHintFromHeader(header, uri.lastPathSegment)
                                val decoded = decodeWithRouter(
                                    mimeHint = mimeHint,
                                    symphoniaOpener = {
                                        SymphoniaJniBridge.openFd(
                                            fd = pfd.fileDescriptor.let {
                                                // ParcelFileDescriptor.fd duplicates cleanly inside Symphonia.
                                                pfd.fd
                                            },
                                            offset = 0L,
                                            length = statSize,
                                            mimeHint = mimeHint,
                                        )
                                    },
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
                                recordActiveBackend(decoded.decoderBackend)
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
                            // Fall through to stream copy if provider FD isn't truly seekable.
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

    /**
     * Extracts embedded cover artwork bytes from [uri] off the critical playback-start path.
     *
     * Prefers direct FLAC `PICTURE` metadata block parsing before falling back to
     * [MediaMetadataRetriever.getEmbeddedPicture].
     *
     * @param uri `file://` or `content://` URI to inspect.
     * @param cancelled Cancellation flag checked before opening the source.
     * @return Raw encoded image bytes (e.g., JPEG/PNG), or `null` if absent, unreadable, or cancelled.
     */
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

    /**
     * Decodes a local [input] file into a newly created temporary `.pcm` file in cache.
     *
     * Rejects DRM-protected ISO BMFF files upfront, routes uncompressed WAV/AIFF/CAF containers through
     * [UncompressedAudioReader] (or Symphonia first when [StandardDecoderPreference.PREFER_SYMPHONIA]
     * is selected), and delegates all other formats to [decodeWithRouter]. When [deleteInputWhenDone]
     * is `true`, deletion of [input] is handed off to the progressive background worker if one starts.
     *
     * @param input Readable local audio file to decode.
     * @param cancelled Shared cancellation flag checked across foreground and progressive worker loops.
     * @param progressive Whether to permit progressive handoff after prebuffering.
     * @param includeArtwork Whether to populate `metadata["art_bytes"]`.
     * @param checkCancelled Callback enforcing coroutine and [cancelled] checks.
     * @param deleteInputWhenDone If `true`, deletes [input] once decoding (or background streaming) finishes.
     * @return [DecodedAudio] pointing to the generated temporary PCM file.
     * @throws IOException If the file is DRM-protected or decoding fails across all candidate backends.
     */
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
            val pref = currentPreference()
            val header = runCatching {
                FileInputStream(input).use { fis ->
                    val buf = ByteArray(64)
                    val n = fis.read(buf)
                    if (n > 0) buf.copyOf(n) else null
                }
            }.getOrNull()
            val mimeHint = sniffMimeHintFromHeader(header, input.name)
            val isUncompressed = header != null && isUncompressedContainerMagic(header)
            val symphoniaLoaded = SymphoniaJniBridge.tryLoad()

            // For uncompressed WAV/AIFF/CAF, preserve bit-exact UncompressedAudioReader unless user prefers Symphonia.
            if (isUncompressed && pref != StandardDecoderPreference.PREFER_SYMPHONIA) {
                val direct = UncompressedAudioReader.tryDecodeToPcmFile(input, output, checkCancelled)
                if (direct != null) {
                    val enriched = enrichMetadataWithRetriever(input, direct, includeArtwork)
                        .copy(decoderBackend = "Direct PCM Reader")
                    recordActiveBackend(enriched.decoderBackend)
                    ctx[Job]?.invokeOnCompletion { error ->
                        if (error is CancellationException) output.delete()
                    }
                    retained = true
                    if (deleteInputWhenDone) input.delete()
                    return enriched
                }
            } else if (isUncompressed && pref == StandardDecoderPreference.PREFER_SYMPHONIA && symphoniaLoaded) {
                val symPfd = runCatching { ParcelFileDescriptor.open(input, ParcelFileDescriptor.MODE_READ_ONLY) }.getOrNull()
                if (symPfd != null) {
                    val symDecoded = runCatching {
                        decodeWithSymphoniaSession(
                            sessionOpener = {
                                SymphoniaJniBridge.openFd(symPfd.fd, 0L, input.length(), mimeHint)
                            },
                            closeSourceInBackground = if (deleteInputWhenDone) {
                                AutoCloseable {
                                    runCatching { symPfd.close() }
                                    input.delete()
                                }
                            } else {
                                symPfd
                            },
                            retrieverSource = { retriever -> retriever.setDataSource(input.absolutePath) },
                            output = output,
                            flacProbe = null,
                            cancelled = cancelled,
                            progressive = progressive,
                            includeArtwork = includeArtwork,
                            checkCancelled = checkCancelled,
                        )
                    }.getOrNull()
                    if (symDecoded != null) {
                        recordActiveBackend(symDecoded.decoderBackend)
                        if (symDecoded.progressive == null) {
                            ctx[Job]?.invokeOnCompletion { error ->
                                if (error is CancellationException) output.delete()
                            }
                            runCatching { symPfd.close() }
                            if (deleteInputWhenDone) input.delete()
                        }
                        retained = true
                        return symDecoded
                    } else {
                        runCatching { symPfd.close() }
                        val direct = UncompressedAudioReader.tryDecodeToPcmFile(input, output, checkCancelled)
                        if (direct != null) {
                            val enriched = enrichMetadataWithRetriever(input, direct, includeArtwork)
                                .copy(decoderBackend = "Direct PCM Reader")
                            recordActiveBackend(enriched.decoderBackend)
                            ctx[Job]?.invokeOnCompletion { error ->
                                if (error is CancellationException) output.delete()
                            }
                            retained = true
                            if (deleteInputWhenDone) input.delete()
                            return enriched
                        }
                    }
                }
            }

            val flacProbe = UncompressedAudioReader.probeFlacMetadata(input)
            val cleanupFile: AutoCloseable? = if (deleteInputWhenDone) {
                AutoCloseable { input.delete() }
            } else {
                null
            }
            val decoded = decodeWithRouter(
                mimeHint = mimeHint,
                symphoniaOpener = {
                    val pfd = runCatching {
                        ParcelFileDescriptor.open(input, ParcelFileDescriptor.MODE_READ_ONLY)
                    }.getOrNull() ?: return@decodeWithRouter null
                    pfd.use {
                        SymphoniaJniBridge.openFd(it.fd, 0L, input.length(), mimeHint)
                    }
                },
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
            recordActiveBackend(decoded.decoderBackend)
            if (decoded.progressive == null) {
                runCatching { cleanupFile?.close() }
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

    /**
     * Supplements tags and optional embedded artwork on [base] using [MediaMetadataRetriever] for [input],
     * preserving any non-blank tags already parsed from container headers.
     *
     * Sets `has_embedded_artwork` to `true` when artwork was found or when [includeArtwork] is `false`
     * (signalling to callers that artwork probing was deferred rather than confirmed absent).
     */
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

    /**
     * Populates missing standard metadata tags (`title`, `artist`, `album`, `year`, `genre`) into
     * [tagsOut] via [MediaMetadataRetriever] and optionally extracts embedded artwork bytes.
     *
     * Existing keys in [tagsOut] are never overwritten. All retriever errors are swallowed and the
     * retriever is safely closed/released across API levels.
     *
     * @param configure Lambda that binds the data source on the fresh [MediaMetadataRetriever].
     * @param tagsOut Destination map updated in-place for missing tag keys.
     * @param needArtwork Whether to query [MediaMetadataRetriever.getEmbeddedPicture].
     * @return Non-empty embedded artwork bytes if [needArtwork] is `true` and present, else `null`.
     */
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

    /**
     * Attempts each [StandardDecoderTier] returned by [StandardDecoderRouter.decideOrder] in priority
     * order until one succeeds.
     *
     * [DecodeCancelled] propagates immediately without fallback; all other tier errors are logged and
     * fall through to the next tier. [closeSourceInBackground] is only closed on failure by the final
     * tier (`ownCloseOnError`) so earlier fallback attempts retain a valid source descriptor.
     *
     * @param mimeHint Sniffed audio MIME hint used for in-process codec probing and tier eligibility.
     * @param symphoniaOpener Factory that opens a native [SymphoniaJniBridge.Session], or returns `null`.
     * @param setDataSource Callback configuring [MediaExtractor] for MediaCodec tiers.
     * @param closeSourceInBackground Resource closed when a progressive background worker finishes (or on final failure).
     * @param retrieverSource Callback configuring [MediaMetadataRetriever] for tags/artwork.
     * @param output Destination temporary `.pcm` file written by whichever tier succeeds.
     * @param flacProbe Pre-parsed FLAC header metadata when the input is FLAC, else `null`.
     * @param cancelled Shared cancellation flag.
     * @param progressive Whether progressive background decoding is allowed.
     * @param includeArtwork Whether embedded artwork should be loaded into metadata.
     * @param checkCancelled Cancellation check callback.
     * @return [DecodedAudio] produced by the first succeeding tier.
     * @throws IOException If every candidate tier fails.
     * @throws DecodeCancelled If decoding is cancelled.
     */
    private fun decodeWithRouter(
        mimeHint: String?,
        symphoniaOpener: () -> SymphoniaJniBridge.Session?,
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
        val pref = currentPreference()
        val inprocName = mimeHint?.let { InprocMediaCodecProber.findInprocDecoderName(it) }
        val symphoniaLoaded = SymphoniaJniBridge.tryLoad()
        val tiers = StandardDecoderRouter.decideOrder(
            mime = mimeHint,
            inprocName = inprocName,
            symphoniaLoaded = symphoniaLoaded,
            pref = pref,
        )

        var lastError: Throwable? = null
        for ((index, tier) in tiers.withIndex()) {
            val isLastTier = index == tiers.lastIndex
            when (tier) {
                StandardDecoderTier.INPROC_MEDIACODEC -> {
                    if (inprocName.isNullOrBlank()) continue
                    try {
                        return decodeWithMediaCodec(
                            setDataSource = setDataSource,
                            closeSourceInBackground = closeSourceInBackground,
                            retrieverSource = retrieverSource,
                            output = output,
                            flacProbe = flacProbe,
                            cancelled = cancelled,
                            progressive = progressive,
                            includeArtwork = includeArtwork,
                            checkCancelled = checkCancelled,
                            forcedCodecName = inprocName,
                            ownCloseOnError = isLastTier,
                        )
                    } catch (c: DecodeCancelled) {
                        throw c
                    } catch (t: Throwable) {
                        Log.w(TAG, "Tier 1 inproc decoder ($inprocName) failed, falling back: ${t.message}")
                        lastError = t
                    }
                }
                StandardDecoderTier.SYMPHONIA_JNI -> {
                    try {
                        val decoded = decodeWithSymphoniaSession(
                            sessionOpener = symphoniaOpener,
                            closeSourceInBackground = closeSourceInBackground,
                            retrieverSource = retrieverSource,
                            output = output,
                            flacProbe = flacProbe,
                            cancelled = cancelled,
                            progressive = progressive,
                            includeArtwork = includeArtwork,
                            checkCancelled = checkCancelled,
                            ownCloseOnError = isLastTier,
                        )
                        if (decoded != null) return decoded
                    } catch (c: DecodeCancelled) {
                        throw c
                    } catch (t: Throwable) {
                        Log.w(TAG, "Tier 2 Symphonia JNI decode failed ($mimeHint), falling back: ${t.message}")
                        lastError = t
                    }
                }
                StandardDecoderTier.PLATFORM_MEDIACODEC -> {
                    return decodeWithMediaCodec(
                        setDataSource = setDataSource,
                        closeSourceInBackground = closeSourceInBackground,
                        retrieverSource = retrieverSource,
                        output = output,
                        flacProbe = flacProbe,
                        cancelled = cancelled,
                        progressive = progressive,
                        includeArtwork = includeArtwork,
                        checkCancelled = checkCancelled,
                        forcedCodecName = null,
                        ownCloseOnError = true,
                    )
                }
            }
        }
        throw (lastError as? IOException) ?: IOException("No decoder available for $mimeHint", lastError)
    }

    /**
     * Decodes a stream using an opened [SymphoniaJniBridge.Session] into signed little-endian PCM in [output].
     *
     * Selects a 2-, 3-, or 4-byte target sample width from the stream's bit depth and encoding type,
     * folds `>2ch` streams down to stereo via [writeCodecBufferAsTargetPcm], and — when [progressive]
     * is `true` with a known frame count — hands off remaining decoding once ~0.35 s (at least 2048 frames)
     * is flushed to daemon thread `"ZlafSymphoniaProgDec"` (`THREAD_PRIORITY_DEFAULT + 4`), publishing
     * progress every 4096+ frames.
     *
     * @param sessionOpener Factory returning a new Symphonia session, or `null` if unsupported.
     * @param closeSourceInBackground Resource owned and closed by the background worker once handed off,
     *   or closed in `finally` on failure when [ownCloseOnError] is `true`.
     * @param retrieverSource Callback configuring [MediaMetadataRetriever] when tags/artwork are needed.
     * @param output Destination temporary `.pcm` file.
     * @param flacProbe Optional pre-parsed FLAC metadata supplying authoritative bit depth, frame count, and tags.
     * @param cancelled Shared cancellation flag polled in foreground and background decode loops.
     * @param progressive Whether to hand off decoding to a background thread after prebuffering.
     * @param includeArtwork Whether to populate `metadata["art_bytes"]`.
     * @param checkCancelled Foreground cancellation guard.
     * @param ownCloseOnError Whether to close [closeSourceInBackground] if this attempt exits without handoff.
     * @return [DecodedAudio] on success, or `null` if [sessionOpener] returned `null`.
     * @throws IOException On invalid stream metadata, native decode error, or empty/truncated PCM output.
     */
    private fun decodeWithSymphoniaSession(
        sessionOpener: () -> SymphoniaJniBridge.Session?,
        closeSourceInBackground: AutoCloseable?,
        retrieverSource: (MediaMetadataRetriever) -> Unit,
        output: File,
        flacProbe: FlacProbeMetadata?,
        cancelled: AtomicBoolean,
        progressive: Boolean,
        includeArtwork: Boolean,
        checkCancelled: () -> Unit,
        ownCloseOnError: Boolean = true,
    ): DecodedAudio? {
        val session = sessionOpener() ?: return null
        var transferredToBackground = false
        var pcmOut: BufferedOutputStream? = null
        try {
            val info = session.streamInfo
            val sampleRate = info.sampleRate
            val srcChannels = info.channels
            if (sampleRate <= 0 || srcChannels <= 0) {
                throw IOException("Symphonia reported invalid stream format: ${sampleRate}Hz/${srcChannels}ch")
            }
            val sourceBits = maxOf(flacProbe?.bitsPerSample ?: 0, info.bitsPerSample).let {
                if (it > 0) it else 16
            }
            val targetSampleWidth = when {
                info.encodingType == SymphoniaJniBridge.ENCODING_PCM_FLOAT && sourceBits > 24 -> 4
                info.encodingType == SymphoniaJniBridge.ENCODING_PCM_FLOAT -> 3
                sourceBits in 17..24 -> 3
                sourceBits > 24 -> 4
                else -> 2
            }
            val srcEncoding = if (info.encodingType == SymphoniaJniBridge.ENCODING_PCM_FLOAT) {
                AudioFormat.ENCODING_PCM_FLOAT
            } else {
                AudioFormat.ENCODING_PCM_16BIT
            }
            val outChannels = if (srcChannels > 2) 2 else srcChannels
            val estimatedFrames = when {
                info.totalFrames > 0L -> info.totalFrames.coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
                flacProbe != null && flacProbe.totalSamples > 0L ->
                    flacProbe.totalSamples.coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
                else -> 0
            }

            val directBuf = ByteBuffer.allocateDirect(256 * 1024).order(ByteOrder.LITTLE_ENDIAN)
            val codecScratch = CodecScratchBuffers()
            val outStream = BufferedOutputStream(output.outputStream(), 65536)
            pcmOut = outStream

            val canGoProgressive = progressive && estimatedFrames > 0
            val prebufferTargetFrames = if (canGoProgressive) {
                minOf(
                    estimatedFrames.toLong(),
                    maxOf(2048L, (sampleRate.toLong() * PREBUFFER_NUMERATOR) / PREBUFFER_DENOMINATOR),
                )
            } else {
                Long.MAX_VALUE
            }

            var writtenFrames = 0L
            while (true) {
                checkCancelled()
                val nBytes = session.decodeInto(directBuf, (directBuf as Buffer).capacity())
                if (nBytes == 0) break
                if (nBytes < 0) {
                    throw IOException("Symphonia decode error ($nBytes)")
                }
                val buf = directBuf as Buffer
                buf.position(0)
                buf.limit(nBytes)
                val frames = writeCodecBufferAsTargetPcm(
                    src = directBuf,
                    byteLen = nBytes,
                    srcEncoding = srcEncoding,
                    srcChannels = srcChannels,
                    dstSampleWidth = targetSampleWidth,
                    scratch = codecScratch,
                    out = outStream,
                )
                writtenFrames += frames.toLong()

                if (canGoProgressive && writtenFrames >= prebufferTargetFrames) {
                    outStream.flush()
                    val tags = LinkedHashMap<String, String>()
                    flacProbe?.tags?.forEach { (k, v) -> tags[k] = v }
                    if (tags.isEmpty()) {
                        extractRetrieverMetadata(retrieverSource, tags, needArtwork = false)
                    }
                    val reportedFrames = maxOf(writtenFrames, estimatedFrames.toLong())
                        .coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
                    val handle = ProgressiveDecodeHandle(reportedFrames, cancelled)
                    handle.publishProgress(writtenFrames.coerceAtMost(reportedFrames.toLong()).toInt())

                    val bgStream = outStream
                    val bgCloseSource = closeSourceInBackground
                    val bgOutChannels = outChannels
                    val bgTargetSw = targetSampleWidth
                    val bgReportedFrames = reportedFrames
                    pcmOut = null
                    transferredToBackground = true

                    Thread(
                        {
                            runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + 4) }
                            var succeeded = false
                            var lastFlushed = writtenFrames
                            try {
                                while (!cancelled.get()) {
                                    val more = session.decodeInto(directBuf, (directBuf as Buffer).capacity())
                                    if (more == 0) break
                                    if (more < 0) throw IOException("Symphonia decode error ($more)")
                                    val bb = directBuf as Buffer
                                    bb.position(0)
                                    bb.limit(more)
                                    val f = writeCodecBufferAsTargetPcm(
                                        src = directBuf,
                                        byteLen = more,
                                        srcEncoding = srcEncoding,
                                        srcChannels = srcChannels,
                                        dstSampleWidth = bgTargetSw,
                                        scratch = codecScratch,
                                        out = bgStream,
                                    )
                                    writtenFrames += f.toLong()
                                    if (writtenFrames - lastFlushed >= 4096L) {
                                        bgStream.flush()
                                        lastFlushed = writtenFrames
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
                                runCatching { session.close() }
                                runCatching { bgCloseSource?.close() }
                                if (!succeeded) output.delete()
                                handle.onWorkerCleanupFinished()
                            }
                        },
                        "ZlafSymphoniaProgDec",
                    ).apply {
                        isDaemon = true
                        start()
                    }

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
                        decoderBackend = StandardDecoderRouter.BACKEND_SYMPHONIA,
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
                throw IOException("Symphonia decoded audio is empty or contains an incomplete frame")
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
                decoderBackend = StandardDecoderRouter.BACKEND_SYMPHONIA,
            )
        } finally {
            if (!transferredToBackground) {
                runCatching { pcmOut?.close() }
                runCatching { session.close() }
                if (ownCloseOnError) {
                    runCatching { closeSourceInBackground?.close() }
                }
            }
        }
    }

    /**
     * Demuxes the first `audio/` track via [MediaExtractor] and decodes it via [MediaCodec] into
     * signed little-endian PCM in [output].
     *
     * Rejects DRM-protected streams (`psshInfo`), negotiates high-precision (`>16-bit`) PCM output
     * with automatic fallback to `ENCODING_PCM_16BIT` if codec configuration fails, drains output
     * buffers greedily (`0 µs` inner timeout) while adapting to `INFO_OUTPUT_FORMAT_CHANGED`, and —
     * when [progressive] is `true` with an estimated frame count — hands off remaining work to daemon
     * thread `"ZlafStdProgDec"` once ~0.35 s (at least 2048 frames) is buffered.
     *
     * @param setDataSource Callback attaching the input source to [MediaExtractor].
     * @param closeSourceInBackground Resource closed by the background worker after handoff, or on exit
     *   when [ownCloseOnError] is `true`.
     * @param retrieverSource Callback configuring [MediaMetadataRetriever] for tag/artwork extraction.
     * @param output Destination temporary `.pcm` file.
     * @param flacProbe Optional FLAC header probe supplying fallback format info, exact frame count, and tags.
     * @param cancelled Shared cancellation flag.
     * @param progressive Whether to return early with a [ProgressiveDecodeHandle] once prebuffered.
     * @param includeArtwork Whether to include embedded artwork bytes in `metadata["art_bytes"]`.
     * @param checkCancelled Foreground cancellation guard.
     * @param forcedCodecName Explicit `MediaCodec` name (e.g. `c2.android.inproc.*`) for Tier 1, or `null`
     *   for platform default codec resolution by MIME type.
     * @param ownCloseOnError Whether to close [closeSourceInBackground] when returning or throwing without handoff.
     * @return [DecodedAudio] backed by [output] (either complete or actively streaming).
     * @throws IOException If the container is unreadable, DRM-protected, lacks an audio track, or fails decoding.
     */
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
        forcedCodecName: String? = null,
        ownCloseOnError: Boolean = true,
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
                InprocMediaCodecProber.configureHighPrecisionPcmFormat(trackFormat, sourceBits)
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
                if (!forcedCodecName.isNullOrBlank()) {
                    MediaCodec.createByCodecName(forcedCodecName)
                } else {
                    MediaCodec.createDecoderByType(mime)
                }
            } catch (e: Exception) {
                throw IOException("Unsupported audio codec ($mime): ${e.message}", e)
            }
            val resolvedCodecName = runCatching { codec.name }.getOrNull() ?: forcedCodecName
            val activeBackendLabel = if (!forcedCodecName.isNullOrBlank() && forcedCodecName.startsWith("c2.android.inproc.", ignoreCase = true)) {
                forcedCodecName
            } else {
                StandardDecoderRouter.formatMediaCodecBackend(resolvedCodecName)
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
                        decoderBackend = activeBackendLabel,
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
                decoderBackend = activeBackendLabel,
            )
        } finally {
            if (!transferredToBackground) {
                runCatching { pcmOut?.close() }
                runCatching { codec?.stop() }
                runCatching { codec?.release() }
                runCatching { extractor.release() }
                if (ownCloseOnError) {
                    runCatching { closeSourceInBackground?.close() }
                }
            }
        }
    }

    /**
     * Per-session reusable scratch arrays for [writeCodecBufferAsTargetPcm] and [writeFloatsWithFoldDown],
     * growing geometrically to avoid per-buffer heap allocations in the hot decode loop.
     */
    private class CodecScratchBuffers {
        var raw = ByteArray(65536)
        var shorts = ShortArray(32768)
        var floats = FloatArray(16384)
        var conv = ByteArray(98304)

        /** Ensures [raw] has at least [minSize] bytes, reallocating with >=2x growth if needed. */
        fun ensureRaw(minSize: Int): ByteArray {
            if (raw.size < minSize) raw = ByteArray(maxOf(minSize, raw.size * 2))
            return raw
        }

        /** Ensures [shorts] has at least [minSize] elements, reallocating with >=2x growth if needed. */
        fun ensureShorts(minSize: Int): ShortArray {
            if (shorts.size < minSize) shorts = ShortArray(maxOf(minSize, shorts.size * 2))
            return shorts
        }

        /** Ensures [floats] has at least [minSize] elements, reallocating with >=2x growth if needed. */
        fun ensureFloats(minSize: Int): FloatArray {
            if (floats.size < minSize) floats = FloatArray(maxOf(minSize, floats.size * 2))
            return floats
        }

        /** Ensures [conv] has at least [minSize] bytes, reallocating with >=2x growth if needed. */
        fun ensureConv(minSize: Int): ByteArray {
            if (conv.size < minSize) conv = ByteArray(maxOf(minSize, conv.size * 2))
            return conv
        }
    }

    /**
     * Folds a single interleaved multichannel float frame (`channels > 2`) into stereo `[L, R]` in [outLr].
     *
     * Applies layout-specific attenuation (`0.5858f` for 3/4ch, `0.4142f` for 5ch/5.1+) with `-3 dB`
     * ([INV_SQRT2]) center/surround mixing, skips LFE channel index 3 for 5.1+, alternates any extra
     * channels (`>= 6`) into L/R at `0.5f`, replaces non-finite values with `0f`, and clamps to `[-1f, 1f]`.
     *
     * @param src Interleaved normalized float sample buffer.
     * @param base Starting element index of the frame in [src].
     * @param channels Source channel count for the frame.
     * @param outLr 2-element output array receiving `[left, right]` in `[-1f, 1f]`.
     */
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
     * Converts a decoded PCM output buffer (`MediaCodec` or Symphonia JNI) into signed little-endian
     * PCM of width [dstSampleWidth] bytes per sample, folding `>2ch` layouts down to stereo.
     *
     * Supports `PCM_16BIT`, `PCM_FLOAT`, packed 24-bit (`21`), 32-bit (`22`), and unsigned `PCM_8BIT`
     * inputs, using a direct pass-through write whenever `srcChannels <= 2` and sample width matches.
     *
     * @param src Source buffer positioned at the start of the decoded bytes.
     * @param byteLen Number of valid bytes to consume from [src].
     * @param srcEncoding Android `AudioFormat.ENCODING_PCM_*` encoding constant of [src].
     * @param srcChannels Interleaved channel count in [src].
     * @param dstSampleWidth Target signed PCM width in bytes (`2`, `3`, or `4`; `1` only for 8-bit passthrough).
     * @param scratch Reusable conversion buffers owned by the current decode loop.
     * @param out Buffered destination stream receiving converted PCM bytes.
     * @return Number of output frames written to [out].
     * @throws IOException If [srcEncoding] or [dstSampleWidth] is unsupported.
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

    /**
     * Folds [frames] interleaved multichannel float frames (`srcChannels > 2`) down to stereo via
     * [foldDownFrameToStereo] and quantizes each sample to signed little-endian 16-, 24-, or 32-bit PCM.
     *
     * @param floats Interleaved normalized float samples (`frames * srcChannels` elements).
     * @param frames Number of multichannel frames to convert.
     * @param srcChannels Number of interleaved channels per input frame.
     * @param dstSampleWidth Target PCM width in bytes (`2`, `3`, or `4`).
     * @param scratch Reusable byte buffer pool.
     * @param out Buffered output stream receiving `frames * 2 * dstSampleWidth` bytes.
     */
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

    /**
     * Reads the first [len] bytes at offset 0 of [fd] via positional `FileChannel.read` without
     * modifying the descriptor's current stream position.
     *
     * @return Exact [len]-byte array, or `null` if the stream is shorter than [len] or unreadable.
     */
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

    /**
     * Returns `true` if [header] (at least 12 bytes) identifies an uncompressed container
     * (`RIFF`/`WAVE`, `FORM`/`AIFF`, `FORM`/`AIFC`, or Apple `caff`).
     */
    private fun isUncompressedContainerMagic(header: ByteArray): Boolean {
        if (header.size < 12) return false
        val magic4 = String(header, 0, 4, Charsets.ISO_8859_1)
        val formType = String(header, 8, 4, Charsets.ISO_8859_1)
        return (magic4 == "RIFF" && formType == "WAVE") ||
            (magic4 == "FORM" && (formType == "AIFF" || formType == "AIFC")) ||
            magic4 == "caff"
    }

    /**
     * Scans up to the first 512 KiB of an ISO BMFF (`ftyp`) stream on [fd] for DRM-protected
     * sample-entry codec tags without advancing the descriptor's file offset.
     *
     * @param fd Seekable descriptor for the audio document.
     * @param length Total stream length in bytes.
     * @return `true` if a protected codec tag is detected, `false` otherwise or on read error.
     */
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

    /**
     * Recursively walks big-endian ISO BMFF boxes in `buf[start until limit]` (supporting 32-bit,
     * 64-bit extended, and to-EOF sizes) inside container boxes (`moov`, `trak`, `mdia`, `minf`,
     * `stbl`, `udta`, and `stsd` sample descriptions) to detect DRM codec tags via `isProtectedCodecTag`.
     */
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

    /**
     * Parses FLAC metadata blocks (`STREAMINFO` type 0, `VORBIS_COMMENT` type 4 up to 4 MiB, and
     * optionally the first `PICTURE` type 6 up to 16 MiB) directly from [fd] via positional reads.
     *
     * @param fd Seekable descriptor positioned anywhere (stream offset is left unchanged).
     * @param length Total stream length in bytes (must be at least 42 for a valid FLAC header).
     * @param includeArtwork Whether to extract embedded `PICTURE` block bytes.
     * @return Parsed [FlacProbeMetadata], or `null` if [fd] is not a valid FLAC stream.
     */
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

    /**
     * Parses a little-endian Vorbis Comment payload [vc] (up to 4096 entries) into normalized lowercase
     * keys (`title`, `artist`, `album`, `genre`, `tracknumber`, `comment`, `year` truncated to 4 chars)
     * in [tags] without overwriting existing entries.
     */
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

    /**
     * Extracts raw encoded image bytes (up to 16 MiB) from a big-endian FLAC `METADATA_BLOCK_PICTURE`
     * body [pic], skipping picture type, MIME string, description, and 16-byte image dimension fields.
     *
     * @return Copied image payload bytes, or `null` if the block is malformed or exceeds size bounds.
     */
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

/**
 * Safely reads an integer property [key] from this [MediaFormat], returning [defaultValue] if the
 * key is absent or holds a non-integer value.
 */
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

/**
 * Safely reads a 64-bit long property [key] from this [MediaFormat], returning [defaultValue] if
 * the key is absent or holds a non-long value.
 */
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
