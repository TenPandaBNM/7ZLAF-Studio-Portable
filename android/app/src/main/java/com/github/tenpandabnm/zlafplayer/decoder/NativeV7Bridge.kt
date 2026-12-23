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
    const val LIBRARY_NAME = "7zlaf_v7_jni"
    const val BACKEND_LABEL = "7ZLAF Native V7"

    val V7_MAGIC = byteArrayOf(0x37, 0x5A, 0x4C, 0x41, 0x46, 0x07)

    const val DEFAULT_BUFFER_CAPACITY_BYTES = 256 * 1024
    private const val MAX_POOLED_BUFFERS = 4

    private val loadAttempted = AtomicBoolean(false)
    @Volatile
    private var loaded: Boolean = false

    private val bufferPool = ArrayBlockingQueue<ByteBuffer>(MAX_POOLED_BUFFERS)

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

    @JvmStatic
    fun isLoaded(): Boolean = loaded

    fun isV7Magic(header: ByteArray): Boolean =
        header.size >= 6 &&
            header[0] == V7_MAGIC[0] &&
            header[1] == V7_MAGIC[1] &&
            header[2] == V7_MAGIC[2] &&
            header[3] == V7_MAGIC[3] &&
            header[4] == V7_MAGIC[4] &&
            header[5] == V7_MAGIC[5]

    /** Computes a bounded native V7 worker count in `1..4` from CPU cores and JVM heap. */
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

    /** Borrows a pooled direct [ByteBuffer] sized at least [minCapacity] bytes. */
    fun acquireDirectBuffer(minCapacity: Int = DEFAULT_BUFFER_CAPACITY_BYTES): ByteBuffer {
        val target = maxOf(minCapacity, DEFAULT_BUFFER_CAPACITY_BYTES)
        val pooled = bufferPool.poll()
        if (pooled != null && (pooled as Buffer).capacity() >= target) {
            (pooled as Buffer).clear()
            return pooled
        }
        return ByteBuffer.allocateDirect(target)
    }

    /** Returns a direct [ByteBuffer] to the bounded pool when it matches standard sizing. */
    fun releaseDirectBuffer(buffer: ByteBuffer) {
        if (!buffer.isDirect) return
        val asBuf = buffer as Buffer
        if (asBuf.capacity() < DEFAULT_BUFFER_CAPACITY_BYTES) return
        if (asBuf.capacity() > DEFAULT_BUFFER_CAPACITY_BYTES * 4) return
        asBuf.clear()
        bufferPool.offer(buffer)
    }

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
        val sampleWidth: Int get() = (bitDepth / 8).coerceAtLeast(1)
    }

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
        val sampleWidth: Int get() = (bitDepth / 8).coerceAtLeast(1)
        val frameCount: Long get() = (endSample - startSample).coerceAtLeast(0L)
    }

    data class StreamFormat(
        val sampleRate: Int,
        val channels: Int,
        val bitDepth: Int,
    ) {
        val sampleWidth: Int get() = (bitDepth / 8).coerceAtLeast(1)
        val bytesPerFrame: Int get() = channels.coerceAtLeast(1) * sampleWidth
    }

    @JvmStatic
    private external fun nativeGetSimdIsa(): String

    @JvmStatic
    private external fun nativeGetLastError(): String

    @JvmStatic
    private external fun nativeOpenFd(fd: Int, offset: Long, length: Long, maxWorkers: Int): Long

    @JvmStatic
    private external fun nativeGetProbeInfo(handle: Long): LongArray?

    @JvmStatic
    private external fun nativeGetManifestJson(handle: Long): String?

    @JvmStatic
    private external fun nativeGetTrackInfo(handle: Long, trackIndex: Int): LongArray?

    @JvmStatic
    private external fun nativeGetTrackStrings(handle: Long, trackIndex: Int): Array<String>?

    @JvmStatic
    private external fun nativeGetArtworkIds(handle: Long): Array<String>?

    @JvmStatic
    private external fun nativeExtractArtwork(handle: Long, artId: String): ByteArray?

    @JvmStatic
    private external fun nativeSeek(handle: Long, sampleIndex: Long): Int

    @JvmStatic
    private external fun nativeCurrentFormat(handle: Long): IntArray?

    @JvmStatic
    private external fun nativeReadInto(handle: Long, directOut: ByteBuffer, maxFrames: Int): Int

    @JvmStatic
    private external fun nativeClose(handle: Long)

    fun simdIsa(): String = if (tryLoad()) runCatching { nativeGetSimdIsa() }.getOrDefault("unknown") else "unloaded"

    fun lastError(): String = if (tryLoad()) runCatching { nativeGetLastError() }.getOrDefault("") else "Native V7 library not loaded"

    /**
     * Opens a `7ZLAF\x07` container from a POSIX file descriptor (duplicated natively;
     * caller retains ownership). Throws [IOException] on failure.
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

    fun openParcelFileDescriptor(
        pfd: ParcelFileDescriptor,
        offset: Long = 0L,
        length: Long = pfd.statSize.coerceAtLeast(0L),
        maxWorkers: Int = recommendedWorkers(),
    ): Session = openFd(pfd.fd, offset, length, maxWorkers)

    /**
     * Opens a `7ZLAF\x07` container from a Java [FileDescriptor] using reflection to retrieve
     * the underlying POSIX int fd (API 26–37 safe). Caller retains ownership of [fd].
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

    fun openFile(
        file: java.io.File,
        maxWorkers: Int = recommendedWorkers(),
    ): Session {
        val pfd = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
        return pfd.use {
            openFd(it.fd, offset = 0L, length = file.length(), maxWorkers = maxWorkers)
        }
    }

    /** Utility to probe whether a [RandomAccessFile] starts with `7ZLAF\x07`. */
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

    class Session internal constructor(
        handle: Long,
        val probe: ProbeInfo,
    ) : Closeable {
        private val lock = ReentrantLock()
        private var nativeHandle: Long = handle
        private val closed = AtomicBoolean(false)

        val isClosed: Boolean get() = closed.get()

        fun manifestJson(): String? = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L) null else nativeGetManifestJson(h)
        }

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

        fun getArtworkIds(): List<String> = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L) return@withLock emptyList()
            nativeGetArtworkIds(h)?.toList().orEmpty()
        }

        fun extractArtwork(artId: String): ByteArray? = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L || artId.isBlank()) return@withLock null
            nativeExtractArtwork(h, artId)
        }

        fun seek(sampleIndex: Long): Int = lock.withLock {
            val h = nativeHandle
            if (closed.get() || h == 0L) return@withLock -1
            nativeSeek(h, sampleIndex.coerceAtLeast(0L))
        }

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
         * Reads up to [maxFrames] interleaved PCM frames into [directOut], setting `position = 0`
         * and `limit = framesRead * currentFormat().bytesPerFrame`.
         * Returns frames read (`>= 0`, `0` on EOF) or negative `ZLAF_ERR_*`.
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
