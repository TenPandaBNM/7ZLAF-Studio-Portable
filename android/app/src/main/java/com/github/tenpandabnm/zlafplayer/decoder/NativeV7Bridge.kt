// SPDX-License-Identifier: MIT
package com.github.tenpandabnm.zlafplayer.decoder

import android.os.ParcelFileDescriptor
import java.io.Closeable
import java.io.FileDescriptor
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.Buffer
import java.nio.ByteBuffer
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/**
 * MIT-licensed JNI bridge to the native `lib7zlaf_v7_jni.so` `7ZLAF\x07` (Cov-LPC-36) decoder.
 *
 * Uses bounded worker counts (2..4 clamped by CPU cores & heap budget), pooled direct
 * [ByteBuffer]s, deterministic [Closeable] teardown, and explicit `(buf as Buffer)` casts
 * for Android 8.0 (API 26) ART bytecode compatibility.
 */
object NativeV7Bridge {
    /** Native shared library name loaded via `System.loadLibrary` (`lib7zlaf_v7_jni.so`). */
    const val LIBRARY_NAME = "7zlaf_v7_jni"

    /** Human-readable decoder backend identifier shown in player diagnostics. */
    const val BACKEND_LABEL = "7ZLAF Native V7"

    /** Six-byte `7ZLAF\x07` container header magic signature. */
    val V7_MAGIC = byteArrayOf(0x37, 0x5A, 0x4C, 0x41, 0x46, 0x07)

    /** Default capacity (256 KiB) for pooled direct PCM transfer buffers. */
    const val DEFAULT_BUFFER_CAPACITY_BYTES = 256 * 1024
    private const val MAX_POOLED_BUFFERS = 4

    private val loadAttempted = AtomicBoolean(false)
    @Volatile
    private var loaded: Boolean = false

    private val bufferPool = ArrayBlockingQueue<ByteBuffer>(MAX_POOLED_BUFFERS)

    /**
     * Attempts to load `lib7zlaf_v7_jni.so` at most once per process.
     *
     * Thread-safe and safe to invoke in pure JVM unit tests where native libraries are absent.
     *
     * @return `true` if the native library is loaded and ready for JNI calls, `false` otherwise.
     */
    @JvmStatic
    fun tryLoad(): Boolean {
        if (loadAttempted.compareAndSet(false, true)) {
            loaded = try {
                System.loadLibrary(LIBRARY_NAME)
                true
            } catch (_: UnsatisfiedLinkError) {
                false
            } catch (_: SecurityException) {
                false
            }
        }
        return loaded
    }

    /**
     * Returns whether `lib7zlaf_v7_jni.so` has been loaded successfully.
     *
     * Does not trigger loading; call [tryLoad] first to initialize.
     */
    @JvmStatic
    fun isLoaded(): Boolean = loaded

    /**
     * Checks whether [header] begins with the 6-byte [V7_MAGIC] (`7ZLAF\x07`) signature.
     *
     * @param header Leading bytes read from a candidate container.
     * @return `true` if [header] has at least 6 bytes matching [V7_MAGIC].
     */
    fun isV7Magic(header: ByteArray): Boolean =
        header.size >= 6 &&
            header[0] == V7_MAGIC[0] &&
            header[1] == V7_MAGIC[1] &&
            header[2] == V7_MAGIC[2] &&
            header[3] == V7_MAGIC[3] &&
            header[4] == V7_MAGIC[4] &&
            header[5] == V7_MAGIC[5]

    /**
     * Computes a bounded native V7 decoder worker count in `1..4` from CPU cores and JVM heap limits.
     *
     * @param availableProcessors Logical processor count available to the runtime.
     * @param maxHeapBytes Maximum JVM heap size in bytes (`<= 0` or `Long.MAX_VALUE` disables heap cap).
     * @return Recommended worker thread count clamped to `1..4` (capped at `2` when heap `< 256 MiB`).
     */
    fun recommendedWorkers(
        availableProcessors: Int = Runtime.getRuntime().availableProcessors(),
        maxHeapBytes: Long = Runtime.getRuntime().maxMemory(),
    ): Int {
        val cpuBounded = when {
            availableProcessors <= 2 -> 1
            availableProcessors <= 4 -> 2
            else -> minOf(4, availableProcessors / 2)
        }
        val memBounded = when {
            maxHeapBytes <= 0L || maxHeapBytes == Long.MAX_VALUE -> cpuBounded
            maxHeapBytes < 256L * 1024L * 1024L -> 2
            else -> 4
        }
        return cpuBounded.coerceIn(1, 4).coerceAtMost(memBounded)
    }

    /**
     * Borrows a cleared direct [ByteBuffer] sized to at least `maxOf(minCapacity, DEFAULT_BUFFER_CAPACITY_BYTES)`.
     *
     * Reuses a buffer from the bounded pool when one with sufficient capacity is available; otherwise
     * allocates a fresh direct buffer. Return borrowed buffers via [releaseDirectBuffer].
     *
     * @param minCapacity Minimum required buffer capacity in bytes.
     * @return Cleared direct [ByteBuffer] ready for [Session.readInto].
     */
    fun acquireDirectBuffer(minCapacity: Int = DEFAULT_BUFFER_CAPACITY_BYTES): ByteBuffer {
        val target = maxOf(minCapacity, DEFAULT_BUFFER_CAPACITY_BYTES)
        val pooled = bufferPool.poll()
        if (pooled != null && (pooled as Buffer).capacity() >= target) {
            (pooled as Buffer).clear()
            return pooled
        }
        return ByteBuffer.allocateDirect(target)
    }

    /**
     * Returns a direct [ByteBuffer] to the bounded pool if its capacity falls within
     * `DEFAULT_BUFFER_CAPACITY_BYTES..(4 * DEFAULT_BUFFER_CAPACITY_BYTES)`.
     *
     * Non-direct, undersized, or oversized buffers, as well as buffers offered when the pool is full,
     * are silently discarded for GC.
     *
     * @param buffer Previously acquired direct buffer.
     */
    fun releaseDirectBuffer(buffer: ByteBuffer) {
        if (!buffer.isDirect) return
        val asBuf = buffer as Buffer
        if (asBuf.capacity() < DEFAULT_BUFFER_CAPACITY_BYTES) return
        if (asBuf.capacity() > DEFAULT_BUFFER_CAPACITY_BYTES * 4) return
        asBuf.clear()
        bufferPool.offer(buffer)
    }

    /**
     * Header-level stream and container summary probed when opening a `7ZLAF\x07` container.
     *
     * @property version Container format version number (expected `7`).
     * @property flags Raw container header bitflags.
     * @property isAlbum `true` when the container stores a multi-track album with a manifest.
     * @property sampleRate Default stream sample rate in Hz.
     * @property channels Default interleaved channel count.
     * @property bitDepth Default PCM bit depth per sample (e.g. `16`, `24`, `32`).
     * @property totalSamples Total audio frames across the container.
     * @property chunkCount Number of independently seekable coded chunks.
     * @property chunkDurationMs Nominal duration of each chunk in milliseconds.
     * @property trackCount Number of track entries exposed by [Session.getTracks].
     * @property artworkCount Number of embedded artwork assets exposed by [Session.getArtworkIds].
     */
    data class ProbeInfo(
        val version: Int,
        val flags: Int,
        val isAlbum: Boolean,
        val sampleRate: Int,
        val channels: Int,
        val bitDepth: Int,
        val totalSamples: Long,
        val chunkCount: Int,
        val chunkDurationMs: Int,
        val trackCount: Int,
        val artworkCount: Int,
    ) {
        /** Bytes per sample for [bitDepth], clamped to at least `1`. */
        val sampleWidth: Int get() = (bitDepth / 8).coerceAtLeast(1)
    }

    /**
     * Metadata and timeline boundaries for a single track inside a `7ZLAF\x07` container.
     *
     * @property index Track index as recorded in the container manifest.
     * @property startSample Inclusive start sample frame index in the container timeline.
     * @property endSample Exclusive end sample frame index in the container timeline.
     * @property sampleRate Track sample rate in Hz (falls back to [ProbeInfo.sampleRate]).
     * @property channels Track channel count (falls back to [ProbeInfo.channels]).
     * @property bitDepth Track PCM bit depth (falls back to [ProbeInfo.bitDepth]).
     * @property title Track title, or empty string if absent.
     * @property artist Track artist, or empty string if absent.
     * @property isrc Track ISRC code, or empty string if absent.
     * @property artId Artwork identifier usable with [Session.extractArtwork], or empty string if absent.
     */
    data class TrackInfo(
        val index: Int,
        val startSample: Long,
        val endSample: Long,
        val sampleRate: Int,
        val channels: Int,
        val bitDepth: Int,
        val title: String,
        val artist: String,
        val isrc: String,
        val artId: String,
    ) {
        /** Bytes per sample for [bitDepth], clamped to at least `1`. */
        val sampleWidth: Int get() = (bitDepth / 8).coerceAtLeast(1)

        /** Duration of the track in sample frames (`(endSample - startSample).coerceAtLeast(0L)`). */
        val frameCount: Long get() = (endSample - startSample).coerceAtLeast(0L)
    }

    /**
     * Active PCM format for the current decoder read position (may vary across tracks in mixed-format albums).
     *
     * @property sampleRate Active sample rate in Hz.
     * @property channels Active interleaved channel count.
     * @property bitDepth Active PCM bit depth per sample.
     */
    data class StreamFormat(
        val sampleRate: Int,
        val channels: Int,
        val bitDepth: Int,
    ) {
        /** Bytes per sample (`(bitDepth / 8).coerceAtLeast(1)`). */
        val sampleWidth: Int get() = (bitDepth / 8).coerceAtLeast(1)

        /** Total bytes per interleaved multi-channel PCM frame. */
        val bytesPerFrame: Int get() = channels.coerceAtLeast(1) * sampleWidth
    }

    /** Returns the active native SIMD instruction set name (e.g., `"neon"`, `"avx2"`, `"scalar"`). */
    @JvmStatic
    private external fun nativeGetSimdIsa(): String

    /** Returns the calling thread's last native JNI error message, or an empty string. */
    @JvmStatic
    private external fun nativeGetLastError(): String

    /** Opens a native `V7Handle` by duplicating POSIX [fd] at byte [offset]/[length]; returns `0L` on error. */
    @JvmStatic
    private external fun nativeOpenFd(fd: Int, offset: Long, length: Long, maxWorkers: Int): Long

    /** Returns the 11-element probe summary array for [handle], or `null` if invalid/closed. */
    @JvmStatic
    private external fun nativeGetProbeInfo(handle: Long): LongArray?

    /** Returns the raw album manifest JSON UTF-8 string for [handle], or `null` if unavailable. */
    @JvmStatic
    private external fun nativeGetManifestJson(handle: Long): String?

    /** Returns the 6-element numeric metadata array `[index, start, end, sr, ch, bd]` for [trackIndex]. */
    @JvmStatic
    private external fun nativeGetTrackInfo(handle: Long, trackIndex: Int): LongArray?

    /** Returns `[title, artist, isrc, artId]` strings for [trackIndex], or `null` if out of range. */
    @JvmStatic
    private external fun nativeGetTrackStrings(handle: Long, trackIndex: Int): Array<String>?

    /** Returns all embedded artwork IDs in container order, or `null` on error. */
    @JvmStatic
    private external fun nativeGetArtworkIds(handle: Long): Array<String>?

    /** Extracts raw encoded image bytes for [artId], or `null` if not found. */
    @JvmStatic
    private external fun nativeExtractArtwork(handle: Long, artId: String): ByteArray?

    /** Seeks the native reader to [sampleIndex]; returns `0` (`ZLAF_OK`) or a negative `ZLAF_ERR_*` code. */
    @JvmStatic
    private external fun nativeSeek(handle: Long, sampleIndex: Long): Int

    /** Returns `[sampleRate, channels, bitDepth]` at the current read cursor, or `null` on error. */
    @JvmStatic
    private external fun nativeCurrentFormat(handle: Long): IntArray?

    /** Decodes up to [maxFrames] interleaved little-endian PCM frames into [directOut]; returns frames read (`>= 0`) or negative `ZLAF_ERR_*`. */
    @JvmStatic
    private external fun nativeReadInto(handle: Long, directOut: ByteBuffer, maxFrames: Int): Int

    /** Closes and frees the native `V7Handle` allocated by [nativeOpenFd]. */
    @JvmStatic
    private external fun nativeClose(handle: Long)

    /**
     * Reports the SIMD instruction set selected by the native V7 library, `"unloaded"` if the library
     * is unavailable, or `"unknown"` on unexpected failure.
     */
    fun simdIsa(): String = if (tryLoad()) runCatching { nativeGetSimdIsa() }.getOrDefault("unknown") else "unloaded"

    /**
     * Returns the calling thread's most recent native error string from `lib7zlaf_v7_jni.so`,
     * or a diagnostic string when the library is not loaded.
     */
    fun lastError(): String = if (tryLoad()) runCatching { nativeGetLastError() }.getOrDefault("") else "Native V7 library not loaded"

    /**
     * Opens a `7ZLAF\x07` container from a POSIX file descriptor.
     *
     * Native code duplicates [fd] internally, so the caller retains ownership and may close [fd]
     * after this call returns.
     *
     * @param fd Readable POSIX file descriptor.
     * @param offset Byte offset where the container begins (`>= 0`).
     * @param length Container byte length, or `0L` to read through EOF.
     * @param maxWorkers Decoder worker thread budget (clamped to `1..4`).
     * @return Open, thread-safe [Session] that must be closed via [Session.close].
     * @throws IOException If the native library cannot be loaded, opening fails, or header probing fails.
     */
    fun openFd(
        fd: Int,
        offset: Long = 0L,
        length: Long = 0L,
        maxWorkers: Int = recommendedWorkers(),
    ): Session {
        if (!tryLoad()) {
            throw IOException("Native 7ZLAF V7 library (lib$LIBRARY_NAME.so) is unavailable")
        }
        val clampedWorkers = maxWorkers.coerceIn(1, 4)
        val handle = nativeOpenFd(fd, offset, length, clampedWorkers)
        if (handle == 0L) {
            throw IOException(lastError().ifBlank { "Unable to open 7ZLAF v7 container" })
        }
        val rawProbe = nativeGetProbeInfo(handle)
        if (rawProbe == null || rawProbe.size < 11) {
            nativeClose(handle)
            throw IOException("Unable to probe 7ZLAF v7 container header")
        }
        val probe = ProbeInfo(
            version = rawProbe[0].toInt(),
            flags = rawProbe[1].toInt(),
            isAlbum = rawProbe[2] != 0L,
            sampleRate = rawProbe[3].toInt(),
            channels = rawProbe[4].toInt(),
            bitDepth = rawProbe[5].toInt(),
            totalSamples = rawProbe[6],
            chunkCount = rawProbe[7].toInt(),
            chunkDurationMs = rawProbe[8].toInt(),
            trackCount = rawProbe[9].toInt(),
            artworkCount = rawProbe[10].toInt(),
        )
        return Session(handle, probe)
    }

    /**
     * Opens a `7ZLAF\x07` container from an Android [ParcelFileDescriptor].
     *
     * Caller retains ownership of [pfd] because native code duplicates the underlying descriptor.
     *
     * @param pfd Open read-only [ParcelFileDescriptor].
     * @param offset Byte offset where the container begins.
     * @param length Container byte length (defaults to `pfd.statSize`, or `0L` if unknown).
     * @param maxWorkers Decoder worker thread budget (clamped to `1..4`).
     * @return Open [Session] that must be closed by the caller.
     * @throws IOException On native load, open, or header probe failure.
     */
    fun openParcelFileDescriptor(
        pfd: ParcelFileDescriptor,
        offset: Long = 0L,
        length: Long = pfd.statSize.coerceAtLeast(0L),
        maxWorkers: Int = recommendedWorkers(),
    ): Session = openFd(pfd.fd, offset, length, maxWorkers)

    /**
     * Opens a `7ZLAF\x07` container from a Java [FileDescriptor] via [ParcelFileDescriptor.dup]
     * (API 26+ safe without reflection). Caller retains ownership of [fd].
     *
     * @param fd Readable Java [FileDescriptor].
     * @param length Container byte length, or `0L` to read through EOF.
     * @param maxWorkers Decoder worker thread budget (clamped to `1..4`).
     * @return Open [Session] that must be closed by the caller.
     * @throws IOException On descriptor duplication, native open, or header probe failure.
     */
    fun openFileDescriptor(
        fd: FileDescriptor,
        length: Long = 0L,
        maxWorkers: Int = recommendedWorkers(),
    ): Session {
        val dupPfd = ParcelFileDescriptor.dup(fd)
        return dupPfd.use { pfd ->
            openFd(pfd.fd, offset = 0L, length = length.coerceAtLeast(0L), maxWorkers = maxWorkers)
        }
    }

    /**
     * Opens a `7ZLAF\x07` container directly from a filesystem [java.io.File].
     *
     * @param file Readable local `.7zlaf` file.
     * @param maxWorkers Decoder worker thread budget (clamped to `1..4`).
     * @return Open [Session] that must be closed by the caller.
     * @throws IOException On file open, native open, or header probe failure.
     */
    fun openFile(
        file: java.io.File,
        maxWorkers: Int = recommendedWorkers(),
    ): Session {
        val pfd = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
        return pfd.use {
            openFd(it.fd, offset = 0L, length = file.length(), maxWorkers = maxWorkers)
        }
    }

    /**
     * Probes whether [file] is a regular file beginning with the 6-byte `7ZLAF\x07` magic header.
     *
     * @param file Candidate file to inspect.
     * @return `true` if the first 6 bytes match [V7_MAGIC], `false` on mismatch or I/O error.
     */
    fun isV7File(file: java.io.File): Boolean {
        if (!file.isFile || file.length() < 6L) return false
        return runCatching {
            RandomAccessFile(file, "r").use { raf ->
                val hdr = ByteArray(6)
                raf.readFully(hdr)
                isV7Magic(hdr)
            }
        }.getOrDefault(false)
    }

    /**
     * Thread-safe, [Closeable] decoding session backed by a native `V7Handle`.
     *
     * All native calls are serialized by an internal [ReentrantLock] and guarded by an atomic
     * closed flag so concurrent calls and idempotent [close] invocations cannot use-after-free.
     *
     * @property probe Header-level container metadata captured when the session was opened.
     */
    class Session internal constructor(
        handle: Long,
        val probe: ProbeInfo,
    ) : Closeable {
        private val lock = ReentrantLock()
        private var nativeHandle: Long = handle
        private val closed = AtomicBoolean(false)

        /** `true` once [close] has been invoked on this session. */
        val isClosed: Boolean get() = closed.get()

        /**
         * Returns the raw UTF-8 album manifest JSON embedded in the container, or `null` if closed
         * or absent.
         */
        fun manifestJson(): String? = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L) null else nativeGetManifestJson(h)
        }

        /**
         * Returns metadata for all tracks declared in the container (or an empty list if closed).
         *
         * Missing per-track sample rate, channel count, or bit depth values fall back to [probe].
         */
        fun getTracks(): List<TrackInfo> = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L) return@withLock emptyList()
            val out = ArrayList<TrackInfo>(probe.trackCount.coerceAtLeast(0))
            for (i in 0 until probe.trackCount) {
                val nums = nativeGetTrackInfo(h, i) ?: continue
                if (nums.size < 6) continue
                val strs = nativeGetTrackStrings(h, i) ?: arrayOf("", "", "", "")
                out.add(
                    TrackInfo(
                        index = nums[0].toInt(),
                        startSample = nums[1],
                        endSample = nums[2],
                        sampleRate = nums[3].toInt().takeIf { it > 0 } ?: probe.sampleRate,
                        channels = nums[4].toInt().takeIf { it > 0 } ?: probe.channels,
                        bitDepth = nums[5].toInt().takeIf { it > 0 } ?: probe.bitDepth,
                        title = strs.getOrElse(0) { "" },
                        artist = strs.getOrElse(1) { "" },
                        isrc = strs.getOrElse(2) { "" },
                        artId = strs.getOrElse(3) { "" },
                    ),
                )
            }
            out
        }

        /**
         * Returns the list of embedded artwork IDs available in this container, or an empty list if closed.
         */
        fun getArtworkIds(): List<String> = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L) return@withLock emptyList()
            nativeGetArtworkIds(h)?.toList().orEmpty()
        }

        /**
         * Extracts the raw encoded image bytes (PNG/JPEG/WebP/GIF) for [artId].
         *
         * @param artId Artwork identifier from [getArtworkIds] or [TrackInfo.artId].
         * @return Encoded image bytes, or `null` if the session is closed, [artId] is blank, or not found.
         */
        fun extractArtwork(artId: String): ByteArray? = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L || artId.isBlank()) return@withLock null
            nativeExtractArtwork(h, artId)
        }

        /**
         * Seeks the decoder to the specified container-wide sample frame index.
         *
         * @param sampleIndex Target 0-based sample frame (negative values are clamped to `0L`).
         * @return `0` (`ZLAF_OK`) on success, `-1` if closed, or a negative `ZLAF_ERR_*` code.
         */
        fun seek(sampleIndex: Long): Int = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L) return@withLock -1
            nativeSeek(h, sampleIndex.coerceAtLeast(0L))
        }

        /**
         * Queries the active PCM format at the current playback cursor, falling back to [probe]
         * if the session is closed or the native query returns `null`.
         */
        fun currentFormat(): StreamFormat = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L) {
                return@withLock StreamFormat(probe.sampleRate, probe.channels, probe.bitDepth)
            }
            val fmt = nativeCurrentFormat(h)
            if (fmt != null && fmt.size >= 3) {
                StreamFormat(fmt[0], fmt[1], fmt[2])
            } else {
                StreamFormat(probe.sampleRate, probe.channels, probe.bitDepth)
            }
        }

        /**
         * Reads up to [maxFrames] interleaved little-endian PCM frames into [directOut], setting
         * `position = 0` and `limit = framesRead * currentFormat().bytesPerFrame` (or `0` on EOF/error).
         *
         * @param directOut Direct [ByteBuffer] large enough for at least one frame.
         * @param maxFrames Maximum number of frames to decode (`<= 0` resets limit to `0` and returns `0`).
         * @return Frames read (`> 0`), `0` on EOF, `-1` if closed, or a negative `ZLAF_ERR_*` code.
         * @throws IllegalArgumentException If [directOut] is not a direct [ByteBuffer].
         */
        fun readInto(directOut: ByteBuffer, maxFrames: Int): Int {
            require(directOut.isDirect) { "directOut must be a direct ByteBuffer" }
            val buf = directOut as Buffer
            if (maxFrames <= 0) {
                buf.position(0)
                buf.limit(0)
                return 0
            }
            return lock.withLock {
                val h = nativeHandle
                if (closed.get() || h == 0L) {
                    buf.position(0)
                    buf.limit(0)
                    return@withLock -1
                }
                buf.clear()
                val fmt = nativeCurrentFormat(h)
                val frameBytes = if (fmt != null && fmt.size >= 3) {
                    fmt[1].coerceAtLeast(1) * (fmt[2] / 8).coerceAtLeast(1)
                } else {
                    probe.channels.coerceAtLeast(1) * probe.sampleWidth
                }
                val framesRead = nativeReadInto(h, directOut, maxFrames)
                if (framesRead >= 0) {
                    val bytesWritten = (framesRead.toLong() * frameBytes.toLong())
                        .coerceAtMost(buf.capacity().toLong())
                        .toInt()
                    buf.position(0)
                    buf.limit(bytesWritten)
                } else {
                    buf.position(0)
                    buf.limit(0)
                }
                framesRead
            }
        }

        /**
         * Idempotently closes the underlying native reader and releases its native handle.
         *
         * Safe to call multiple times or concurrently with other [Session] methods.
         */
        override fun close() {
            if (!closed.compareAndSet(false, true)) return
            lock.withLock {
                val h = nativeHandle
                nativeHandle = 0L
                if (h != 0L) {
                    nativeClose(h)
                }
            }
        }
    }
}
