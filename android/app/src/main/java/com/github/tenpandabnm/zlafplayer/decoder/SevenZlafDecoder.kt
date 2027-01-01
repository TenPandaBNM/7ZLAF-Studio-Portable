package com.github.tenpandabnm.zlafplayer.decoder

import android.graphics.Bitmap
import android.os.Process
import android.util.LruCache
import org.tukaani.xz.XZInputStream
import java.io.BufferedOutputStream
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileDescriptor
import java.io.FileInputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicReference
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/**
 * Primary decoder for 7ZLAF lossless audio containers across format versions v1 through v7.
 *
 * Dispatch strategy:
 * - **v7**: Delegates to the native decoder via [NativeV7Bridge] with optional progressive
 *   prefetching (`ZlafV7Prefetch` / `ZlafV7ProgWriter`).
 * - **v6**: Parses album/multi-track manifests with [AlbumManifestParser] and decodes `ZCK6`
 *   chunks via [ZckV6ChunkDecoder] (or wrapped v5 chunks), caching parsed manifests and shared
 *   gapless boundary chunks.
 * - **v1–v5**: Decodes single-track streams in pure Kotlin using XZ/LZMA2, byte planes or
 *   Golomb-Rice residual unpacking, LMS/LPC/cross-channel prediction, and stereo inverse
 *   decorrelation, with pipelined progressive early-start support for v5 streams.
 *
 * Also manages process-wide caches for decoded cover-art bitmaps (16 MiB LRU) and parsed v6
 * container headers. Callers may supply a [File] `cacheDir` to stream temporary buffers and PCM
 * output to disk so large high-resolution tracks stay within Android JVM heap caps.
 */
object SevenZlafDecoder {
    private const val HEAP_CAP_NUMERATOR = 9L
    private const val HEAP_CAP_DENOMINATOR = 10L
    private const val STREAMING_WORKING_OVERHEAD_BYTES = 16L * 1024L * 1024L
    private const val STREAMING_DISK_HEADROOM_BYTES = 32L * 1024L * 1024L
    private const val IN_MEMORY_WORKING_OVERHEAD_BYTES = 24L * 1024L * 1024L
    private const val XZ_MEM_LIMIT_KIB = 64 * 1024 // 64 MiB max LZMA2 dictionary
    private const val MAX_XZ_BLOB_BYTES = 512L * 1024L * 1024L
    private const val MAX_CHANNELS = 16
    private const val FUSED_BATCH_BLOCKS = 16
    private const val COVER_ART_CACHE_MAX_BYTES = 16 * 1024 * 1024

    // Lazily allocated so JVM unit tests that don't touch Android Bitmap/LruCache never trigger stub errors.
    private val coverArtCache: LruCache<String, Bitmap> by lazy {
        object : LruCache<String, Bitmap>(COVER_ART_CACHE_MAX_BYTES) {
            override fun sizeOf(key: String, value: Bitmap): Int = value.byteCount.coerceAtLeast(1)
        }
    }

    /**
     * Builds the composite cache key (`"<containerUri>\u0000<artId>"`) used to store and retrieve
     * decoded artwork bitmaps in the process-wide cover-art LRU cache.
     */
    fun coverArtCacheKey(containerUri: String, artId: String): String = "$containerUri\u0000$artId"

    /**
     * Returns a cached decoded cover-art [Bitmap] for `(containerUri, artId)`, or `null` on a
     * cache miss (or when running on JVM unit tests without Android [LruCache] implementations).
     */
    fun getCachedArtworkBitmap(containerUri: String, artId: String): Bitmap? =
        runCatching { coverArtCache.get(coverArtCacheKey(containerUri, artId)) }.getOrNull()

    /**
     * Stores [bitmap] in the 16 MiB cover-art LRU cache under `(containerUri, artId)` if its
     * [Bitmap.getByteCount] fits within the cache capacity.
     */
    fun putCachedArtworkBitmap(containerUri: String, artId: String, bitmap: Bitmap) {
        if (bitmap.byteCount <= COVER_ART_CACHE_MAX_BYTES) {
            runCatching { coverArtCache.put(coverArtCacheKey(containerUri, artId), bitmap) }
        }
    }

    /** Evicts all cached cover-art bitmaps and clears cached v6 container/boundary-chunk state. */
    fun clearArtworkCache() {
        runCatching { coverArtCache.evictAll() }
        clearV6Caches()
    }

    /**
     * Holds the most recently decoded v6 `ZCK6` chunk that ends mid-chunk at a track boundary so
     * the immediately following gapless track can reuse it without re-decoding.
     *
     * @property key Stable container URI/path key identifying the source v6 file.
     * @property chunkIndex 0-based index of the cached chunk in the v6 chunk table.
     * @property decoded Decoded multi-channel PCM samples for the entire chunk.
     */
    private data class CachedV6BoundaryChunk(
        val key: String,
        val chunkIndex: Int,
        val decoded: ZckV6ChunkDecoder.DecodedChunk,
    )

    private const val PARSED_V6_CACHE_MAX_ENTRIES = 4
    private val parsedV6CacheLock = Any()
    private val parsedV6Cache = object : LinkedHashMap<String, AlbumManifestParser.ParsedContainer>(8, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, AlbumManifestParser.ParsedContainer>?): Boolean =
            size > PARSED_V6_CACHE_MAX_ENTRIES
    }
    @Volatile
    private var lastV6BoundaryChunk: CachedV6BoundaryChunk? = null

    /** Clears both the parsed v6 container manifest LRU cache and the cached boundary chunk. */
    fun clearV6Caches() {
        synchronized(parsedV6CacheLock) {
            parsedV6Cache.clear()
        }
        lastV6BoundaryChunk = null
    }

    /** Looks up a previously parsed v6 container keyed by `(containerUriKey, fileSize)`. */
    private fun getCachedParsedV6(containerUriKey: String, fileSize: Long): AlbumManifestParser.ParsedContainer? =
        synchronized(parsedV6CacheLock) { parsedV6Cache["$containerUriKey\u0000$fileSize"] }

    /** Stores a parsed v6 container manifest in the thread-safe 4-entry LRU cache. */
    private fun putCachedParsedV6(containerUriKey: String, fileSize: Long, parsed: AlbumManifestParser.ParsedContainer) {
        synchronized(parsedV6CacheLock) { parsedV6Cache["$containerUriKey\u0000$fileSize"] = parsed }
    }

    /** Returns 90% of the JVM max heap in bytes, or `0L` when the runtime reports no finite cap. */
    private fun jvmMaxHeapCapBytes(): Long {
        val maxHeap = Runtime.getRuntime().maxMemory()
        if (maxHeap <= 0L || maxHeap == Long.MAX_VALUE) return 0L
        return (maxHeap / HEAP_CAP_DENOMINATOR) * HEAP_CAP_NUMERATOR
    }

    /**
     * Validates audio stream geometry and checks that decoding fits within JVM heap (in-memory mode)
     * or free disk space (streaming mode) before allocating decode buffers.
     *
     * @param channels Channel count (must be in `1..MAX_CHANNELS`).
     * @param sampleWidth Bytes per sample (must be in `1..4`).
     * @param numFrames Total frame count (must be in `0..Int.MAX_VALUE`).
     * @param cacheDir Temporary directory for disk-backed decoding, or `null` for in-memory decoding.
     * @return [numFrames] validated as an [Int].
     * @throws IllegalArgumentException if [channels], [sampleWidth], or [numFrames] is out of range.
     * @throws DecodeOutOfMemory if sample count/PCM byte length overflows [Int.MAX_VALUE] or exceeds
     *   available heap or [cacheDir] disk headroom.
     */
    private fun validateAndCheckHeapBudget(
        channels: Int,
        sampleWidth: Int,
        numFrames: Long,
        cacheDir: File?,
    ): Int {
        if (channels !in 1..MAX_CHANNELS || sampleWidth !in 1..4 || numFrames < 0L || numFrames > Int.MAX_VALUE.toLong()) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val totalSamples = numFrames * channels.toLong()
        if (totalSamples > Int.MAX_VALUE.toLong()) {
            throw DecodeOutOfMemory()
        }
        val pcmBytes = totalSamples * sampleWidth.toLong()
        val residueElemBytes = if (sampleWidth <= 3) 4L else 8L
        val residueBytes = totalSamples * residueElemBytes
        val streamingToDisk = cacheDir != null
        if (!streamingToDisk && pcmBytes > Int.MAX_VALUE.toLong()) {
            throw DecodeOutOfMemory()
        }
        val cap = jvmMaxHeapCapBytes()
        if (cap > 0L) {
            val neededHeap = if (streamingToDisk) {
                STREAMING_WORKING_OVERHEAD_BYTES
            } else {
                pcmBytes + residueBytes + IN_MEMORY_WORKING_OVERHEAD_BYTES
            }
            if (neededHeap > cap) {
                throw DecodeOutOfMemory()
            }
        }
        if (cacheDir != null) {
            val usableDisk = cacheDir.usableSpace
            val neededDisk = pcmBytes + residueBytes + STREAMING_DISK_HEADROOM_BYTES
            if (usableDisk > 0L && neededDisk > usableDisk) {
                throw DecodeOutOfMemory()
            }
        }
        return numFrames.toInt()
    }

    /**
     * Positionally reads exactly [length] bytes from [channel] starting at [position] into [dest]
     * at [destOffset] without mutating the channel's shared file cursor.
     *
     * @throws IllegalArgumentException if EOF is reached before [length] bytes are read.
     */
    private fun readFullyFromChannel(
        channel: FileChannel,
        position: Long,
        dest: ByteArray,
        destOffset: Int,
        length: Int,
    ) {
        if (length <= 0) return
        val bb = ByteBuffer.wrap(dest, destOffset, length)
        var pos = position
        while (bb.hasRemaining()) {
            val read = channel.read(bb, pos)
            if (read < 0) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            if (read == 0) continue
            pos += read.toLong()
        }
    }

    /**
     * Positionally fills all remaining bytes of [buffer] from [channel] starting at [position]
     * without mutating the channel's shared file cursor.
     *
     * @throws IllegalArgumentException if EOF is reached before [buffer] is filled.
     */
    private fun readFullyFromChannel(
        channel: FileChannel,
        position: Long,
        buffer: ByteBuffer,
    ) {
        var pos = position
        while (buffer.hasRemaining()) {
            val read = channel.read(buffer, pos)
            if (read < 0) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            if (read == 0) continue
            pos += read.toLong()
        }
    }

    /**
     * Positionally writes all remaining bytes of [buffer] to [channel] starting at [position].
     *
     * @throws IOException if the underlying channel makes no forward progress (`write <= 0`).
     */
    private fun writeFullyToChannel(
        channel: FileChannel,
        position: Long,
        buffer: ByteBuffer,
    ) {
        var pos = position
        while (buffer.hasRemaining()) {
            val written = channel.write(buffer, pos)
            if (written <= 0) throw IOException("Failed to write temporary decoder buffer")
            pos += written.toLong()
        }
    }

    /**
     * Random-access, 32-bit indexed positional byte source abstraction backing in-memory arrays,
     * sub-ranges, file channels, and progressive LZMA2 streams.
     */
    private interface ByteSource : AutoCloseable {
        val size: Int
        operator fun get(pos: Int): Byte
        fun readBytes(pos: Int, dest: ByteArray, destOffset: Int, len: Int)
        fun copyRange(pos: Int, len: Int): ByteArray
        fun openStream(pos: Int = 0, len: Int = size - pos): InputStream
        override fun close() {}
    }

    /** [ByteSource] backed directly by a slice of an in-memory [ByteArray]. */
    private class ArrayByteSource(
        private val data: ByteArray,
        private val baseOffset: Int = 0,
        override val size: Int = data.size - baseOffset,
    ) : ByteSource {
        override fun get(pos: Int): Byte = data[baseOffset + pos]

        override fun readBytes(pos: Int, dest: ByteArray, destOffset: Int, len: Int) {
            if (len <= 0) return
            System.arraycopy(data, baseOffset + pos, dest, destOffset, len)
        }

        override fun copyRange(pos: Int, len: Int): ByteArray {
            if (len == 0) return ByteArray(0)
            return data.copyOfRange(baseOffset + pos, baseOffset + pos + len)
        }

        override fun openStream(pos: Int, len: Int): InputStream =
            ByteArrayInputStream(data, baseOffset + pos, len)
    }

    /** Zero-copy view exposing `[baseOffset, baseOffset + size)` of a [parent] [ByteSource]. */
    private class SubByteSource(
        private val parent: ByteSource,
        private val baseOffset: Int,
        override val size: Int,
    ) : ByteSource {
        override fun get(pos: Int): Byte = parent[baseOffset + pos]

        override fun readBytes(pos: Int, dest: ByteArray, destOffset: Int, len: Int) {
            parent.readBytes(baseOffset + pos, dest, destOffset, len)
        }

        override fun copyRange(pos: Int, len: Int): ByteArray = parent.copyRange(baseOffset + pos, len)

        override fun openStream(pos: Int, len: Int): InputStream = parent.openStream(baseOffset + pos, len)
    }

    /**
     * Buffered [InputStream] over a positional `[position, endPosition)` byte range backed by
     * [readRange], using a 64 KiB read-ahead cache for small reads and bypassing it for large reads.
     */
    private class ChannelRangeInputStream(
        private val readRange: (pos: Int, dest: ByteArray, destOffset: Int, len: Int) -> Unit,
        private var position: Int,
        private val endPosition: Int,
    ) : InputStream() {
        private val cache = ByteArray(minOf(65536, (endPosition - position).coerceAtLeast(1)))
        private var cachePos = 0
        private var cacheLen = 0

        private fun refill(): Boolean {
            val rem = endPosition - position
            if (rem <= 0) return false
            val take = minOf(cache.size, rem)
            readRange(position, cache, 0, take)
            position += take
            cachePos = 0
            cacheLen = take
            return true
        }

        override fun read(): Int {
            if (cachePos >= cacheLen && !refill()) return -1
            return cache[cachePos++].toInt() and 0xff
        }

        override fun read(b: ByteArray, off: Int, len: Int): Int {
            if (len == 0) return 0
            if (cachePos < cacheLen) {
                val avail = minOf(len, cacheLen - cachePos)
                System.arraycopy(cache, cachePos, b, off, avail)
                cachePos += avail
                return avail
            }
            if (len >= cache.size) {
                val rem = endPosition - position
                if (rem <= 0) return -1
                val take = minOf(len, rem)
                readRange(position, b, off, take)
                position += take
                return take
            }
            if (!refill()) return -1
            val avail = minOf(len, cacheLen)
            System.arraycopy(cache, 0, b, off, avail)
            cachePos = avail
            return avail
        }

        override fun available(): Int = (cacheLen - cachePos) + (endPosition - position).coerceAtLeast(0)
    }

    /**
     * Streaming [ByteSource] populated progressively by a background [XZInputStream] producer
     * (either into an in-RAM [ByteArray] when within hardware heap allowance, or into a disk-backed
     * [FileChannel] temporary file in `cacheDir` when larger), allowing Rice unpacking and early audio
     * playback to run concurrently in lockstep with LZMA2 decompression without leaking ART `mmap`s.
     */
    private class ProgressiveXzByteSource private constructor(
        override val size: Int,
        private val ramArray: ByteArray?,
        private val raf: RandomAccessFile?,
        private val channel: FileChannel?,
        private val tempFile: File?,
        private val cancelToken: AtomicBoolean,
    ) : ByteSource {
        private val lock = ReentrantLock()
        private val condition = lock.newCondition()
        private val closed = AtomicBoolean(false)

        @Volatile
        var availableBytes: Int = 0
            private set

        @Volatile
        private var producerDone: Boolean = false

        @Volatile
        private var producerError: Throwable? = null

        @Volatile
        private var targetNiceDelta: Int = -4

        private var producerThread: Thread? = null

        /** Adjusts the background producer thread's Android nice delta once playback has started. */
        fun enterBackgroundPriority(niceDelta: Int) {
            targetNiceDelta = niceDelta
        }

        /**
         * Blocks until at least [requiredEnd] inflated bytes (clamped to [size]) have been produced
         * by the background XZ thread, propagating cancellation, producer errors, or premature EOF.
         *
         * @throws DecodeCancelled if cancelled, closed, or interrupted while waiting.
         * @throws IllegalArgumentException if the XZ stream finished with fewer than [requiredEnd] bytes.
         */
        fun awaitBytes(requiredEnd: Int) {
            val target = requiredEnd.coerceAtMost(size)
            if (availableBytes >= target && producerError == null) return
            lock.withLock {
                while (availableBytes < target && !producerDone) {
                    if (cancelToken.get() || closed.get()) throw DecodeCancelled()
                    try {
                        condition.await(15L, TimeUnit.MILLISECONDS)
                    } catch (_: InterruptedException) {
                        Thread.currentThread().interrupt()
                        throw DecodeCancelled()
                    }
                }
                if (cancelToken.get() || closed.get()) throw DecodeCancelled()
                producerError?.let { throw it }
                if (availableBytes < target) {
                    throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                }
            }
        }

        override fun get(pos: Int): Byte {
            if (pos >= availableBytes) awaitBytes(pos + 1)
            if (ramArray != null) return ramArray[pos]
            val single = ByteArray(1)
            readFullyFromChannel(channel!!, pos.toLong(), single, 0, 1)
            return single[0]
        }

        override fun readBytes(pos: Int, dest: ByteArray, destOffset: Int, len: Int) {
            if (len <= 0) return
            val end = pos + len
            if (end > availableBytes) awaitBytes(end)
            if (ramArray != null) {
                System.arraycopy(ramArray, pos, dest, destOffset, len)
            } else {
                readFullyFromChannel(channel!!, pos.toLong(), dest, destOffset, len)
            }
        }

        override fun copyRange(pos: Int, len: Int): ByteArray {
            if (len <= 0) return ByteArray(0)
            val out = ByteArray(len)
            readBytes(pos, out, 0, len)
            return out
        }

        override fun openStream(pos: Int, len: Int): InputStream {
            if (ramArray != null) {
                awaitBytes(pos + len)
                return ByteArrayInputStream(ramArray, pos, len)
            }
            return ChannelRangeInputStream(::readBytes, pos, pos + len)
        }

        override fun close() {
            closed.set(true)
            lock.withLock { condition.signalAll() }
            producerThread?.let { t ->
                if (t !== Thread.currentThread()) {
                    runCatching { t.join(500) }
                }
            }
            runCatching { raf?.setLength(0L) }
            runCatching { raf?.close() }
            if (tempFile != null && !tempFile.delete() && tempFile.exists()) {
                tempFile.deleteOnExit()
            }
        }

        companion object {
            /**
             * Launches a daemon XZ producer thread inflating `[offset, offset + compressedLength)`
             * of [data] into either an in-RAM array (if [expectedOutputBytes] fits within
             * [inMemoryAllowanceBytes]) or a pre-sized temporary file in [cacheDir].
             */
            fun start(
                data: ByteSource,
                offset: Int,
                compressedLength: Int,
                expectedOutputBytes: Int,
                cacheDir: File,
                inMemoryAllowanceBytes: Long,
                cancelled: AtomicBoolean,
                threadName: String,
            ): ProgressiveXzByteSource {
                if (expectedOutputBytes <= 0 || compressedLength <= 0) {
                    return ProgressiveXzByteSource(0, ByteArray(0), null, null, null, cancelled).also {
                        it.producerDone = true
                    }
                }
                val useRam = expectedOutputBytes.toLong() <= inMemoryAllowanceBytes
                val ram: ByteArray?
                var raf: RandomAccessFile? = null
                var channel: FileChannel? = null
                var temp: File? = null
                if (useRam) {
                    ram = ByteArray(expectedOutputBytes)
                } else {
                    ram = null
                    temp = File.createTempFile("zlaf-blob-", ".tmp", cacheDir)
                    try {
                        raf = RandomAccessFile(temp, "rw")
                        raf.setLength(expectedOutputBytes.toLong())
                        channel = raf.channel
                    } catch (t: Throwable) {
                        runCatching { raf?.setLength(0L) }
                        runCatching { raf?.close() }
                        temp.delete()
                        throw t
                    }
                }
                val src = ProgressiveXzByteSource(expectedOutputBytes, ram, raf, channel, temp, cancelled)
                val worker = Thread(
                    {
                        var appliedDelta = Int.MIN_VALUE
                        fun syncPriority() {
                            val want = src.targetNiceDelta
                            if (want != appliedDelta) {
                                appliedDelta = want
                                runCatching {
                                    Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + want)
                                }
                            }
                        }
                        syncPriority()
                        try {
                            XZInputStream(data.openStream(offset, compressedLength), XZ_MEM_LIMIT_KIB).use { xz ->
                                val ioBuf = ByteArray(65536)
                                var written = 0
                                while (!cancelled.get() && !src.closed.get()) {
                                    syncPriority()
                                    val n = xz.read(ioBuf)
                                    if (n < 0) break
                                    if (n == 0) continue
                                    if (written.toLong() + n.toLong() > expectedOutputBytes.toLong()) {
                                        // Allow harmless trailing zero padding up to MAX_XZ_BLOB_BYTES only if exact
                                        val keep = (expectedOutputBytes - written).coerceAtLeast(0)
                                        if (keep > 0) {
                                            if (ram != null) {
                                                System.arraycopy(ioBuf, 0, ram, written, keep)
                                            } else {
                                                writeFullyToChannel(channel!!, written.toLong(), ByteBuffer.wrap(ioBuf, 0, keep))
                                            }
                                            written += keep
                                            src.lock.withLock {
                                                src.availableBytes = written
                                                src.condition.signalAll()
                                            }
                                        }
                                        if (written.toLong() + (n - keep).toLong() > MAX_XZ_BLOB_BYTES) {
                                            throw DecodeOutOfMemory()
                                        }
                                        continue
                                    }
                                    if (ram != null) {
                                        System.arraycopy(ioBuf, 0, ram, written, n)
                                    } else {
                                        writeFullyToChannel(channel!!, written.toLong(), ByteBuffer.wrap(ioBuf, 0, n))
                                    }
                                    written += n
                                    src.lock.withLock {
                                        src.availableBytes = written
                                        src.condition.signalAll()
                                    }
                                }
                            }
                            src.lock.withLock {
                                src.producerDone = true
                                src.condition.signalAll()
                            }
                        } catch (t: Throwable) {
                            src.lock.withLock {
                                src.producerError = t
                                src.producerDone = true
                                src.condition.signalAll()
                            }
                        }
                    },
                    threadName,
                ).apply {
                    isDaemon = true
                    start()
                }
                src.producerThread = worker
                return src
            }
        }
    }

    /**
     * Positional [FileChannel]-backed [ByteSource] that avoids `mmap` and caches the leading
     * 4 KiB header in RAM to eliminate syscalls during header inspection.
     */
    private class ChannelByteSource private constructor(
        private val channel: FileChannel,
        private val closeTarget: AutoCloseable?,
        override val size: Int,
        private val deleteOnClose: File?,
        private val headerCache: ByteArray,
    ) : ByteSource {
        override fun get(pos: Int): Byte {
            if (pos in 0 until headerCache.size) return headerCache[pos]
            val single = ByteArray(1)
            readFullyFromChannel(channel, pos.toLong(), single, 0, 1)
            return single[0]
        }

        override fun readBytes(pos: Int, dest: ByteArray, destOffset: Int, len: Int) {
            if (len <= 0) return
            if (pos >= 0 && pos + len <= headerCache.size) {
                System.arraycopy(headerCache, pos, dest, destOffset, len)
                return
            }
            readFullyFromChannel(channel, pos.toLong(), dest, destOffset, len)
        }

        override fun copyRange(pos: Int, len: Int): ByteArray {
            if (len == 0) return ByteArray(0)
            val out = ByteArray(len)
            readBytes(pos, out, 0, len)
            return out
        }

        override fun openStream(pos: Int, len: Int): InputStream =
            ChannelRangeInputStream(::readBytes, pos, pos + len)

        override fun close() {
            runCatching { closeTarget?.close() }
            if (deleteOnClose != null && !deleteOnClose.delete() && deleteOnClose.exists()) {
                deleteOnClose.deleteOnExit()
            }
        }

        companion object {
            private const val HEADER_CACHE_BYTES = 4096

            /**
             * Opens [file] as a read-only [ChannelByteSource], optionally deleting it on [close].
             *
             * @throws IllegalArgumentException if [file] is not a regular file.
             * @throws DecodeOutOfMemory if [file] exceeds [Int.MAX_VALUE] bytes or header allocation fails.
             */
            fun open(file: File, deleteOnClose: Boolean = false): ByteSource {
                if (!file.isFile) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                val len = file.length()
                if (len < 0L) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                if (len > Int.MAX_VALUE.toLong()) {
                    if (deleteOnClose) file.delete()
                    throw DecodeOutOfMemory()
                }
                if (len == 0L) {
                    if (deleteOnClose) file.delete()
                    return ArrayByteSource(ByteArray(0))
                }
                val raf = RandomAccessFile(file, "r")
                try {
                    val headerLen = minOf(len.toInt(), HEADER_CACHE_BYTES)
                    val header = ByteArray(headerLen)
                    readFullyFromChannel(raf.channel, 0L, header, 0, headerLen)
                    return ChannelByteSource(raf.channel, raf, len.toInt(), if (deleteOnClose) file else null, header)
                } catch (t: Throwable) {
                    runCatching { raf.close() }
                    if (deleteOnClose) file.delete()
                    if (t is OutOfMemoryError) throw DecodeOutOfMemory()
                    throw t
                }
            }

            /**
             * Wraps a caller-provided seekable [FileChannel] using positional reads with zero `mmap`.
             * Closes [closeTarget] (when non-null) once reading completes.
             */
            fun openChannel(
                channel: FileChannel,
                length: Long,
                closeTarget: AutoCloseable? = null,
            ): ByteSource {
                if (length < 0L) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                if (length > Int.MAX_VALUE.toLong()) throw DecodeOutOfMemory()
                if (length == 0L) {
                    runCatching { closeTarget?.close() }
                    return ArrayByteSource(ByteArray(0))
                }
                val headerLen = minOf(length.toInt(), HEADER_CACHE_BYTES)
                val header = ByteArray(headerLen)
                readFullyFromChannel(channel, 0L, header, 0, headerLen)
                return ChannelByteSource(channel, closeTarget, length.toInt(), deleteOnClose = null, headerCache = header)
            }

            /**
             * Reads a caller-owned seekable [FileDescriptor] using positional reads without closing [fd].
             */
            fun openDescriptor(fd: FileDescriptor, length: Long): ByteSource =
                openChannel(FileInputStream(fd).channel, length, closeTarget = null)
        }
    }

    /**
     * Mutable sliding-window byte cache over a [ByteSource] used by Rice escape scanners and
     * partition unpackers to amortize positional reads. Not thread-safe; allocate one per worker.
     */
    private class ByteSourceWindow(private val source: ByteSource, initialCap: Int = 65536) {
        var buf = ByteArray(minOf(maxOf(initialCap, 1024), source.size.coerceAtLeast(1)))
        var windowStart = 0
        var windowEnd = 0

        /**
         * Ensures `[pos, pos + len)` is buffered in [buf], refilling (and growing [buf] if needed)
         * on a window miss, and returns the offset of [pos] within [buf].
         *
         * @throws IllegalArgumentException if `[pos, pos + len)` exceeds [source] bounds.
         */
        fun ensureSpan(pos: Int, len: Int): Int {
            if (len <= 0) return 0
            if (pos >= windowStart && pos + len <= windowEnd) {
                return pos - windowStart
            }
            if (pos < 0 || len < 0 || pos > source.size - len) {
                throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            }
            if (len > buf.size) {
                buf = ByteArray(maxOf(len, buf.size * 2))
            }
            val take = minOf(buf.size, source.size - pos)
            source.readBytes(pos, buf, 0, take)
            windowStart = pos
            windowEnd = pos + take
            return 0
        }

        /**
         * Returns the unsigned byte (`0..255`) at [pos], refilling the sliding window on a miss.
         *
         * @throws IllegalArgumentException with [truncatedMessage] if [pos] is out of bounds.
         */
        fun byteAt(pos: Int, truncatedMessage: String = DecodeConstants.INVALID_HEADER): Int {
            if (pos < windowStart || pos >= windowEnd) {
                if (pos < 0 || pos >= source.size) throw IllegalArgumentException(truncatedMessage)
                val take = minOf(buf.size, source.size - pos)
                source.readBytes(pos, buf, 0, take)
                windowStart = pos
                windowEnd = pos + take
            }
            return buf[pos - windowStart].toInt() and 0xff
        }
    }

    /**
     * Thread-safe indexed storage for unpacked signed prediction residuals, storing either compact
     * 32-bit `Int` elements (`compact == true`, for `<= 24-bit` PCM) or 64-bit `Long` elements.
     *
     * Backed by a heap array when within the caller's RAM allowance, or by a pre-sized little-endian
     * temporary [FileChannel] file in `cacheDir` using per-thread scratch [ByteBuffer]s for
     * lock-free concurrent tile writes and block reads.
     */
    private class ResidueBuffer private constructor(
        private val longs: LongArray? = null,
        private val ints: IntArray? = null,
        private val raf: RandomAccessFile? = null,
        private val channel: FileChannel? = null,
        private val tempFile: File? = null,
        private val compact: Boolean = false,
    ) : AutoCloseable {
        private val elemBytes: Long = if (compact) 4L else 8L
        private val ioScratch = ThreadLocal.withInitial {
            ByteBuffer.allocate(IO_CHUNK_BYTES).order(ByteOrder.LITTLE_ENDIAN)
        }
        private val scalarScratch = ThreadLocal.withInitial {
            ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
        }

        operator fun get(index: Int): Long {
            if (ints != null) return ints[index].toLong()
            if (longs != null) return longs[index]
            val bb = scalarScratch.get()!!
            bb.clear()
            val byteLen = if (compact) 4 else 8
            bb.limit(byteLen)
            readFullyFromChannel(channel!!, index.toLong() * elemBytes, bb)
            bb.flip()
            return if (compact) bb.int.toLong() else bb.long
        }

        operator fun set(index: Int, value: Long) {
            if (ints != null) {
                ints[index] = Math.toIntExact(value)
                return
            }
            if (longs != null) {
                longs[index] = value
                return
            }
            val bb = scalarScratch.get()!!
            bb.clear()
            if (compact) {
                bb.putInt(Math.toIntExact(value))
            } else {
                bb.putLong(value)
            }
            bb.flip()
            writeFullyToChannel(channel!!, index.toLong() * elemBytes, bb)
        }

        fun putInts(startIndex: Int, src: IntArray, count: Int) {
            if (count <= 0) return
            if (ints != null) {
                src.copyInto(ints, startIndex, 0, count)
                return
            }
            if (longs != null) {
                for (i in 0 until count) longs[startIndex + i] = src[i].toLong()
                return
            }
            val ch = channel!!
            val bb = ioScratch.get()!!
            var srcOff = 0
            var dstIdx = startIndex
            var remaining = count
            val maxElems = if (compact) IO_CHUNK_INTS else IO_CHUNK_LONGS
            while (remaining > 0) {
                val take = minOf(remaining, maxElems)
                bb.clear()
                if (compact) {
                    bb.asIntBuffer().put(src, srcOff, take)
                    bb.position(take * 4)
                } else {
                    for (i in 0 until take) bb.putLong(src[srcOff + i].toLong())
                }
                bb.flip()
                writeFullyToChannel(ch, dstIdx.toLong() * elemBytes, bb)
                srcOff += take
                dstIdx += take
                remaining -= take
            }
        }

        fun putLongs(startIndex: Int, src: LongArray, count: Int) {
            if (count <= 0) return
            if (longs != null) {
                src.copyInto(longs, startIndex, 0, count)
                return
            }
            if (ints != null) {
                for (i in 0 until count) ints[startIndex + i] = Math.toIntExact(src[i])
                return
            }
            val ch = channel!!
            val bb = ioScratch.get()!!
            var srcOff = 0
            var dstIdx = startIndex
            var remaining = count
            val maxElems = if (compact) IO_CHUNK_INTS else IO_CHUNK_LONGS
            while (remaining > 0) {
                val take = minOf(remaining, maxElems)
                bb.clear()
                if (compact) {
                    for (i in 0 until take) bb.putInt(Math.toIntExact(src[srcOff + i]))
                } else {
                    bb.asLongBuffer().put(src, srcOff, take)
                    bb.position(take * 8)
                }
                bb.flip()
                writeFullyToChannel(ch, dstIdx.toLong() * elemBytes, bb)
                srcOff += take
                dstIdx += take
                remaining -= take
            }
        }

        fun getToLongs(startIndex: Int, dest: LongArray, count: Int, intScratch: IntArray?) {
            if (count <= 0) return
            if (ints != null) {
                for (i in 0 until count) dest[i] = ints[startIndex + i].toLong()
                return
            }
            if (longs != null) {
                longs.copyInto(dest, 0, startIndex, startIndex + count)
                return
            }
            val ch = channel!!
            val bb = ioScratch.get()!!
            var dstOff = 0
            var srcIdx = startIndex
            var remaining = count
            val maxElems = if (compact) IO_CHUNK_INTS else IO_CHUNK_LONGS
            while (remaining > 0) {
                val take = minOf(remaining, maxElems)
                bb.clear()
                bb.limit(take * elemBytes.toInt())
                readFullyFromChannel(ch, srcIdx.toLong() * elemBytes, bb)
                bb.flip()
                if (compact) {
                    if (intScratch != null && intScratch.size >= take) {
                        bb.asIntBuffer().get(intScratch, 0, take)
                        for (i in 0 until take) dest[dstOff + i] = intScratch[i].toLong()
                    } else {
                        for (i in 0 until take) dest[dstOff + i] = bb.int.toLong()
                    }
                } else {
                    bb.asLongBuffer().get(dest, dstOff, take)
                }
                dstOff += take
                srcIdx += take
                remaining -= take
            }
        }

        override fun close() {
            runCatching { raf?.setLength(0L) }
            runCatching { raf?.close() }
            if (tempFile != null && !tempFile.delete() && tempFile.exists()) {
                tempFile.deleteOnExit()
            }
        }

        companion object {
            private const val IO_CHUNK_BYTES = 64 * 1024
            private const val IO_CHUNK_INTS = IO_CHUNK_BYTES / 4
            private const val IO_CHUNK_LONGS = IO_CHUNK_BYTES / 8

            /**
             * Allocates a [ResidueBuffer] for [count] signed residuals in RAM when [cacheDir] is
             * `null` or total bytes fit within [inMemoryAllowanceBytes], automatically falling back
             * to a delete-on-close temporary file in [cacheDir] on heap pressure or [OutOfMemoryError].
             *
             * @throws DecodeOutOfMemory if heap allocation fails without [cacheDir] or disk space is exhausted.
             */
            fun allocate(
                count: Int,
                compact: Boolean,
                cacheDir: File?,
                inMemoryAllowanceBytes: Long = 0L,
            ): ResidueBuffer {
                if (count < 0) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                if (count == 0) {
                    return if (compact) ResidueBuffer(ints = IntArray(0), compact = true) else ResidueBuffer(longs = LongArray(0), compact = false)
                }
                val elemBytes = if (compact) 4L else 8L
                val totalBytes = count.toLong() * elemBytes
                if (cacheDir == null || totalBytes <= inMemoryAllowanceBytes) {
                    try {
                        return if (compact) {
                            ResidueBuffer(ints = IntArray(count), compact = true)
                        } else {
                            ResidueBuffer(longs = LongArray(count), compact = false)
                        }
                    } catch (_: OutOfMemoryError) {
                        if (cacheDir == null) throw DecodeOutOfMemory()
                        // Fall through to disk-backed FileChannel residue buffer if heap spikes.
                    }
                }
                val tempFile = File.createTempFile("zlaf-res-", ".tmp", cacheDir)
                var raf: RandomAccessFile? = null
                try {
                    raf = RandomAccessFile(tempFile, "rw")
                    raf.setLength(totalBytes)
                    return ResidueBuffer(
                        raf = raf,
                        channel = raf.channel,
                        tempFile = tempFile,
                        compact = compact,
                    )
                } catch (t: Throwable) {
                    runCatching { raf?.setLength(0L) }
                    runCatching { raf?.close() }
                    tempFile.delete()
                    if (t is OutOfMemoryError ||
                        (t is IOException && t.message?.contains("No space", ignoreCase = true) == true)
                    ) {
                        throw DecodeOutOfMemory()
                    }
                    throw t
                }
            }
        }
    }

    private const val BACKEND_KOTLIN_V5_V6 = "7ZLAF Kotlin V5/V6"
    private const val V7_PREBUFFER_NUMERATOR = 35L
    private const val V7_PREBUFFER_DENOMINATOR = 100L
    private const val V7_PREFETCH_CHUNKS = 2

    /**
     * Checks whether [channel] starts with the 6-byte 7ZLAF v7 magic header using positional reads
     * at offset 0 (leaving the channel's current position unchanged).
     */
    fun isV7Channel(channel: FileChannel): Boolean {
        val buf = ByteBuffer.allocate(6)
        var pos = 0L
        return try {
            while ((buf as java.nio.Buffer).hasRemaining()) {
                val n = channel.read(buf, pos)
                if (n < 0) return false
                pos += n.toLong()
            }
            NativeV7Bridge.isV7Magic(buf.array())
        } catch (_: Exception) {
            false
        }
    }

    /** Returns `true` if the seekable [FileDescriptor] [fd] starts with the 7ZLAF v7 magic header. */
    fun isV7FileDescriptor(fd: FileDescriptor): Boolean =
        try {
            isV7Channel(FileInputStream(fd).channel)
        } catch (_: Exception) {
            false
        }

    /**
     * Decodes a complete 7ZLAF container held in memory ([data]) across format versions v1–v7.
     *
     * For v6 and v7 containers, [data] is spooled to a temporary file before delegating to the
     * corresponding container decoder and deleted before returning.
     *
     * @param data Complete 7ZLAF container bytes.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Optional directory for temporary files and disk-backed PCM output, or `null`
     *   for in-memory PCM decoding.
     * @param trackIndex Track index for multi-track v6/v7 containers, or `-1` for the first track.
     * @param includeArtwork Whether to extract embedded cover artwork into [DecodedAudio.metadata].
     * @return Decoded audio samples (in-memory or temp-file-backed) and metadata.
     * @throws DecodeCancelled if [cancelled] is set.
     * @throws DecodeOutOfMemory if decoding exceeds heap or disk budgets.
     * @throws IllegalArgumentException if the header or stream data is malformed.
     */
    fun decode(
        data: ByteArray,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = null,
        trackIndex: Int = -1,
        includeArtwork: Boolean = true,
    ): DecodedAudio {
        if (NativeV7Bridge.isV7Magic(data)) {
            val tmp = File.createTempFile("zlaf-v7-", ".7zlaf", cacheDir)
            try {
                tmp.writeBytes(data)
                return decodeV7File(
                    inputFile = tmp,
                    trackIndex = trackIndex,
                    cancelled = cancelled,
                    cacheDir = cacheDir,
                    includeArtwork = includeArtwork,
                    progressive = false,
                )
            } finally {
                tmp.delete()
            }
        }
        if (AlbumManifestParser.isV6Magic(data)) {
            val tmp = File.createTempFile("zlaf-v6-", ".7zlaf", cacheDir)
            try {
                tmp.writeBytes(data)
                return decodeV6TrackFile(
                    inputFile = tmp,
                    trackIndex = trackIndex,
                    cancelled = cancelled,
                    cacheDir = cacheDir,
                    includeArtwork = includeArtwork,
                ).copy(decoderBackend = BACKEND_KOTLIN_V5_V6)
            } finally {
                tmp.delete()
            }
        }
        val source = ArrayByteSource(data)
        return decodeSource(
            source,
            cancelled,
            cacheDir,
            progressive = false,
            closeSourceOnExit = true,
            includeArtwork = includeArtwork,
        ).copy(decoderBackend = BACKEND_KOTLIN_V5_V6)
    }

    /**
     * Decodes a 7ZLAF file on disk across format versions v1–v7, automatically selecting the
     * native v7, Kotlin v6, or Kotlin v1–v5 decoder.
     *
     * @param inputFile 7ZLAF file to decode.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for temporary decode/PCM files (defaults to [inputFile]'s parent),
     *   or `null` for in-memory PCM decoding.
     * @param progressive When `true` and [cacheDir] is non-null, returns a [DecodedAudio] backed
     *   by a [ProgressiveDecodeHandle] as soon as the initial prebuffer is ready (v5/v6/v7).
     * @param trackIndex Track index for multi-track v6/v7 containers, or `-1` for the first track.
     * @param includeArtwork Whether to extract embedded artwork into metadata.
     * @param verifyChunkCrcs Whether to verify per-chunk CRC-32 checksums on v6 containers.
     * @return Decoded audio and metadata.
     */
    fun decodeFile(
        inputFile: File,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = inputFile.parentFile,
        progressive: Boolean = false,
        trackIndex: Int = -1,
        includeArtwork: Boolean = true,
        verifyChunkCrcs: Boolean = true,
    ): DecodedAudio {
        if (NativeV7Bridge.isV7File(inputFile)) {
            return decodeV7File(
                inputFile = inputFile,
                trackIndex = trackIndex,
                cancelled = cancelled,
                cacheDir = cacheDir,
                includeArtwork = includeArtwork,
                progressive = progressive,
            )
        }
        if (AlbumManifestParser.isV6File(inputFile)) {
            return decodeV6TrackFile(
                inputFile = inputFile,
                trackIndex = trackIndex,
                cancelled = cancelled,
                cacheDir = cacheDir,
                verifyChunkCrcs = verifyChunkCrcs,
                includeArtwork = includeArtwork,
                progressive = progressive,
            ).copy(decoderBackend = BACKEND_KOTLIN_V5_V6)
        }
        val source = ChannelByteSource.open(inputFile, deleteOnClose = false)
        return decodeSource(
            source,
            cancelled,
            cacheDir,
            progressive = progressive,
            closeSourceOnExit = true,
            includeArtwork = includeArtwork,
        ).copy(decoderBackend = BACKEND_KOTLIN_V5_V6)
    }

    /**
     * Decodes a 7ZLAF stream from a seekable [FileChannel] across format versions v1–v7.
     *
     * Takes ownership of closing [closeOnExit]: closes it upon synchronous completion or error,
     * or transfers closing responsibility to background workers when progressive decoding starts.
     * For v7 channels, spools the stream into a temporary `.7zlaf` file before opening the native
     * decoder session (closing [closeOnExit] immediately after spooling).
     *
     * @param channel Seekable channel reading the 7ZLAF stream via positional reads.
     * @param length Known byte length of the stream, or `<= 0` to query [FileChannel.size] for v6/v7.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for temporary files and disk-backed PCM, or `null` for in-memory PCM.
     * @param progressive Whether to allow early-start progressive decoding when [cacheDir] is non-null.
     * @param trackIndex Track index for multi-track v6/v7 containers, or `-1` for the first track.
     * @param closeOnExit Optional owner resource to close when reading is finished.
     * @param containerUriKey Optional cache key for parsed v6 headers and gapless boundary-chunk reuse.
     * @param includeArtwork Whether to extract embedded artwork into metadata.
     * @param verifyChunkCrcs Whether to verify per-chunk CRC-32 checksums on v6 containers.
     * @return Decoded audio and metadata.
     */
    fun decodeChannel(
        channel: FileChannel,
        length: Long,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = null,
        progressive: Boolean = false,
        trackIndex: Int = -1,
        closeOnExit: AutoCloseable? = null,
        containerUriKey: String? = null,
        includeArtwork: Boolean = true,
        verifyChunkCrcs: Boolean = true,
    ): DecodedAudio {
        var transferred = false
        try {
            if (isV7Channel(channel)) {
                val effectiveLen = if (length > 0L) length else channel.size()
                val tmp = spoolChannelToTempFile(channel, effectiveLen, cacheDir, cancelled)
                runCatching { closeOnExit?.close() }
                transferred = true
                return decodeV7File(
                    inputFile = tmp,
                    trackIndex = trackIndex,
                    cancelled = cancelled,
                    cacheDir = cacheDir,
                    includeArtwork = includeArtwork,
                    progressive = progressive,
                    deleteInputWhenDone = true,
                )
            }
            if (AlbumManifestParser.isV6Channel(channel)) {
                val effectiveLen = if (length > 0L) length else channel.size()
                transferred = true
                return decodeV6TrackChannel(
                    channel = channel,
                    fileSize = effectiveLen,
                    trackIndex = trackIndex,
                    cancelled = cancelled,
                    cacheDir = cacheDir,
                    verifyChunkCrcs = verifyChunkCrcs,
                    containerUriKey = containerUriKey,
                    includeArtwork = includeArtwork,
                    progressive = progressive,
                    closeOnExit = closeOnExit,
                ).copy(decoderBackend = BACKEND_KOTLIN_V5_V6)
            }
            val source = ChannelByteSource.openChannel(channel, length, closeTarget = closeOnExit)
            transferred = true
            return decodeSource(
                source,
                cancelled,
                cacheDir,
                progressive = progressive,
                closeSourceOnExit = true,
                includeArtwork = includeArtwork,
            ).copy(decoderBackend = BACKEND_KOTLIN_V5_V6)
        } finally {
            if (!transferred) {
                runCatching { closeOnExit?.close() }
            }
        }
    }

    /**
     * Decodes a 7ZLAF stream from a caller-owned seekable [FileDescriptor] across versions v1–v7
     * without closing [fd].
     *
     * Note that v6 descriptors always decode synchronously; v5 and v7 honor [progressive] when
     * [cacheDir] is non-null.
     *
     * @param fd Seekable file descriptor (caller remains responsible for closing it).
     * @param length Known byte length of the stream.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for disk-backed temporary PCM output, or `null` for in-memory PCM.
     * @param progressive Whether to allow progressive decoding on supported formats.
     * @param trackIndex Track index for multi-track v6/v7 containers, or `-1` for the first track.
     * @param includeArtwork Whether to extract embedded artwork into metadata.
     * @return Decoded audio and metadata.
     */
    fun decodeFileDescriptor(
        fd: FileDescriptor,
        length: Long,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = null,
        progressive: Boolean = false,
        trackIndex: Int = -1,
        includeArtwork: Boolean = true,
    ): DecodedAudio {
        if (isV7FileDescriptor(fd)) {
            return decodeV7FileDescriptor(
                fd = fd,
                length = length,
                trackIndex = trackIndex,
                cancelled = cancelled,
                cacheDir = cacheDir,
                includeArtwork = includeArtwork,
                progressive = progressive,
            )
        }
        if (AlbumManifestParser.isV6FileDescriptor(fd)) {
            return decodeV6TrackFileDescriptor(
                fd = fd,
                length = length,
                trackIndex = trackIndex,
                cancelled = cancelled,
                cacheDir = cacheDir,
                includeArtwork = includeArtwork,
            ).copy(decoderBackend = BACKEND_KOTLIN_V5_V6)
        }
        val source = ChannelByteSource.openDescriptor(fd, length)
        return decodeSource(
            source,
            cancelled,
            cacheDir,
            progressive = progressive,
            closeSourceOnExit = true,
            includeArtwork = includeArtwork,
        ).copy(decoderBackend = BACKEND_KOTLIN_V5_V6)
    }

    /**
     * Decodes a track from a 7ZLAF v7 container file via [NativeV7Bridge].
     *
     * @param inputFile 7ZLAF v7 file on disk.
     * @param trackIndex Target track index in the v7 manifest, or `-1` for the first track.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for disk-backed PCM output, or `null` for in-memory PCM.
     * @param includeArtwork Whether to extract embedded artwork bytes into metadata.
     * @param progressive When `true` and [cacheDir] is non-null, prebuffers ~350 ms of PCM and
     *   streams the remainder on background prefetch/writer threads.
     * @param deleteInputWhenDone If `true`, deletes [inputFile] once decoding (including any
     *   progressive background workers) completes or fails.
     * @return Decoded audio tagged with [NativeV7Bridge.BACKEND_LABEL].
     */
    fun decodeV7File(
        inputFile: File,
        trackIndex: Int = -1,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = inputFile.parentFile,
        includeArtwork: Boolean = true,
        progressive: Boolean = false,
        deleteInputWhenDone: Boolean = false,
    ): DecodedAudio {
        val cleanup: AutoCloseable? = if (deleteInputWhenDone) AutoCloseable { inputFile.delete() } else null
        var ownsCleanup = false
        try {
            val session = NativeV7Bridge.openFile(inputFile)
            val (decoded, transferred) = decodeV7FromSession(
                session = session,
                trackIndex = trackIndex,
                cancelled = cancelled,
                cacheDir = cacheDir,
                includeArtwork = includeArtwork,
                progressive = progressive,
                cleanupOnFinish = cleanup,
            )
            ownsCleanup = transferred
            return decoded
        } finally {
            if (!ownsCleanup) {
                runCatching { cleanup?.close() }
            }
        }
    }

    /**
     * Decodes a track from a seekable 7ZLAF v7 [FileDescriptor] via [NativeV7Bridge].
     *
     * @param fd Seekable file descriptor (duplicated/managed by [NativeV7Bridge.openFileDescriptor]).
     * @param length Known stream length in bytes, or `0L` to auto-detect.
     * @param trackIndex Target track index in the v7 manifest, or `-1` for the first track.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for disk-backed PCM output, or `null` for in-memory PCM.
     * @param includeArtwork Whether to extract embedded artwork bytes into metadata.
     * @param progressive When `true` and [cacheDir] is non-null, enables progressive prebuffering.
     * @return Decoded audio tagged with [NativeV7Bridge.BACKEND_LABEL].
     */
    fun decodeV7FileDescriptor(
        fd: FileDescriptor,
        length: Long = 0L,
        trackIndex: Int = -1,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = null,
        includeArtwork: Boolean = true,
        progressive: Boolean = false,
    ): DecodedAudio {
        val session = NativeV7Bridge.openFileDescriptor(fd, length)
        return decodeV7FromSession(
            session = session,
            trackIndex = trackIndex,
            cancelled = cancelled,
            cacheDir = cacheDir,
            includeArtwork = includeArtwork,
            progressive = progressive,
            cleanupOnFinish = null,
        ).first
    }

    /**
     * Copies up to [length] bytes (or until EOF if `length <= 0`) from [channel] into a temporary
     * `.7zlaf` file in [cacheDir], checking [cancelled] between 64 KiB reads and deleting the temp
     * file if copying fails or is cancelled.
     */
    private fun spoolChannelToTempFile(
        channel: FileChannel,
        length: Long,
        cacheDir: File?,
        cancelled: AtomicBoolean,
    ): File {
        val tmp = File.createTempFile("zlaf-v7-", ".7zlaf", cacheDir)
        try {
            RandomAccessFile(tmp, "rw").use { outRaf ->
                val outCh = outRaf.channel
                val buf = ByteBuffer.allocate(65536)
                val asBuf = buf as java.nio.Buffer
                var pos = 0L
                while (length <= 0L || pos < length) {
                    if (cancelled.get()) throw DecodeCancelled()
                    asBuf.clear()
                    val n = channel.read(buf, pos)
                    if (n < 0) break
                    if (n == 0) continue
                    asBuf.flip()
                    while (asBuf.hasRemaining()) {
                        outCh.write(buf)
                    }
                    pos += n.toLong()
                }
            }
            return tmp
        } catch (t: Throwable) {
            tmp.delete()
            throw t
        }
    }

    /**
     * Drives an opened [NativeV7Bridge.Session] to decode the selected track (`trackIndex` or
     * first track): extracts tags, album/track ReplayGain, and optional artwork from the v7 JSON
     * manifest, seeks to `startSample`, and streams interleaved PCM via a pooled direct buffer.
     *
     * When [progressive] is `true` and [cacheDir] is non-null, prebuffers ~350 ms (minimum 2048
     * frames) synchronously to a temp `.pcm` file and hands off the remaining frames plus ownership
     * of [session], the direct buffer, and [cleanupOnFinish] to a 2-thread pipeline
     * (`ZlafV7Prefetch` -> `ZlafV7ProgWriter`).
     *
     * @return Pair of `(decodedAudio, transferredOwnership)` where the second element is `true` iff
     *   [session] and [cleanupOnFinish] are now owned by the progressive background threads.
     * @throws DecodeCancelled if [cancelled] is signaled.
     * @throws DecodeOutOfMemory if the track exceeds heap or disk budgets.
     * @throws IOException if native seeking or PCM reading fails.
     * @throws IllegalArgumentException if [trackIndex] does not exist in the v7 manifest.
     */
    private fun decodeV7FromSession(
        session: NativeV7Bridge.Session,
        trackIndex: Int,
        cancelled: AtomicBoolean,
        cacheDir: File?,
        includeArtwork: Boolean,
        progressive: Boolean,
        cleanupOnFinish: AutoCloseable?,
    ): Pair<DecodedAudio, Boolean> {
        var transferred = false
        try {
            if (cancelled.get()) throw DecodeCancelled()
            val probe = session.probe
            val tracks = session.getTracks()
            val track = when {
                tracks.isEmpty() -> null
                trackIndex < 0 -> tracks.first()
                else -> tracks.firstOrNull { it.index == trackIndex }
                    ?: tracks.getOrNull(trackIndex)
                    ?: throw IllegalArgumentException("Track index $trackIndex not found in 7ZLAF v7 container")
            }

            val startSample = track?.startSample ?: 0L
            val endSample = track?.endSample ?: probe.totalSamples
            val frameCountLong = (endSample - startSample).coerceAtLeast(0L)
            val sr = track?.sampleRate ?: probe.sampleRate
            val ch = track?.channels ?: probe.channels
            val sw = track?.sampleWidth ?: probe.sampleWidth
            val totalFrames = validateAndCheckHeapBudget(ch, sw, frameCountLong, cacheDir)
            val frameSize = ch * sw

            val seekRc = session.seek(startSample)
            if (seekRc != 0) {
                throw IOException("Native V7 seek failed (rc=$seekRc): ${NativeV7Bridge.lastError()}")
            }

            val tags = LinkedHashMap<String, String>()
            if (track != null) {
                if (track.title.isNotBlank()) tags["title"] = track.title
                if (track.artist.isNotBlank()) tags["artist"] = track.artist
                if (track.isrc.isNotBlank()) tags["isrc"] = track.isrc
            }
            val manifestJson = session.manifestJson()
            if (!manifestJson.isNullOrBlank()) {
                runCatching {
                    val root = org.json.JSONObject(manifestJson)
                    val albumObj = root.optJSONObject("album")
                    if (albumObj != null) {
                        albumObj.optString("title").takeIf { it.isNotBlank() }?.let { tags.putIfAbsent("album", it) }
                        albumObj.optString("album_artist").takeIf { it.isNotBlank() }?.let { tags.putIfAbsent("album_artist", it) }
                        albumObj.optString("genre").takeIf { it.isNotBlank() }?.let { tags.putIfAbsent("genre", it) }
                        albumObj.optString("release_date").takeIf { it.isNotBlank() }?.let { tags.putIfAbsent("year", it.take(4)) }
                    }
                    val rgObj = root.optJSONObject("replaygain")
                    if (rgObj != null) {
                        if (rgObj.has("album_gain_db")) tags["replaygain_album_gain"] = "%.2f dB".format(rgObj.optDouble("album_gain_db"))
                        if (rgObj.has("album_peak")) tags["replaygain_album_peak"] = "%.6f".format(rgObj.optDouble("album_peak"))
                    }
                    val trkArr = root.optJSONArray("tracks")
                    val targetIdx = track?.index ?: 0
                    if (trkArr != null) {
                        for (i in 0 until trkArr.length()) {
                            val tObj = trkArr.optJSONObject(i) ?: continue
                            if (tObj.optInt("index", i) == targetIdx) {
                                val tRg = tObj.optJSONObject("replaygain")
                                if (tRg != null) {
                                    if (tRg.has("track_gain_db")) tags["replaygain_track_gain"] = "%.2f dB".format(tRg.optDouble("track_gain_db"))
                                    if (tRg.has("track_peak")) tags["replaygain_track_peak"] = "%.6f".format(tRg.optDouble("track_peak"))
                                }
                                break
                            }
                        }
                    }
                }
            }

            val artId = track?.artId?.takeIf { it.isNotBlank() } ?: session.getArtworkIds().firstOrNull()
            val artBytes = if (includeArtwork && !artId.isNullOrBlank()) {
                session.extractArtwork(artId)?.takeIf { it.isNotEmpty() }
            } else {
                null
            }

            val metadata = LinkedHashMap<String, Any?>()
            metadata["tags"] = tags
            metadata["art_bytes"] = artBytes
            metadata["has_embedded_artwork"] = (artBytes != null) || !artId.isNullOrBlank()
            metadata["container_version"] = 7

            val chunkFrames = (NativeV7Bridge.DEFAULT_BUFFER_CAPACITY_BYTES / frameSize.coerceAtLeast(1))
                .coerceIn(1024, 32768)
            val prebufferTargetFrames = if (progressive && cacheDir != null && totalFrames > chunkFrames) {
                minOf(
                    totalFrames.toLong(),
                    maxOf(2048L, (sr.toLong() * V7_PREBUFFER_NUMERATOR) / V7_PREBUFFER_DENOMINATOR),
                ).toInt()
            } else {
                Int.MAX_VALUE
            }

            val streamingToDisk = cacheDir != null
            val outFile: File? = if (streamingToDisk) File.createTempFile("zlaf-audio-", ".pcm", cacheDir) else null
            var outStream: BufferedOutputStream? = null
            val memOut: ByteArrayOutputStream? = if (!streamingToDisk) ByteArrayOutputStream(totalFrames * frameSize) else null
            val directBuf = NativeV7Bridge.acquireDirectBuffer(NativeV7Bridge.DEFAULT_BUFFER_CAPACITY_BYTES)
            var releaseDirectHere = true
            var transferScratch = ByteArray(minOf(NativeV7Bridge.DEFAULT_BUFFER_CAPACITY_BYTES, 65536))

            fun drainChunkToOut(target: OutputStream, framesRead: Int) {
                val byteCount = framesRead * frameSize
                val asBuf = directBuf as java.nio.Buffer
                asBuf.position(0)
                asBuf.limit(byteCount)
                var copied = 0
                while (copied < byteCount) {
                    val take = minOf(transferScratch.size, byteCount - copied)
                    directBuf.get(transferScratch, 0, take)
                    target.write(transferScratch, 0, take)
                    copied += take
                }
            }

            var retainedFile = false
            try {
                val sink: OutputStream = if (outFile != null) {
                    BufferedOutputStream(outFile.outputStream(), 65536).also { outStream = it }
                } else {
                    memOut!!
                }
                var framesWritten = 0
                while (framesWritten < totalFrames) {
                    if (cancelled.get()) throw DecodeCancelled()
                    val want = minOf(chunkFrames, totalFrames - framesWritten)
                    val got = session.readInto(directBuf, want)
                    if (got < 0) throw IOException("Native V7 read failed (rc=$got): ${NativeV7Bridge.lastError()}")
                    if (got == 0) break
                    drainChunkToOut(sink, got)
                    framesWritten += got

                    if (outFile != null && progressive && framesWritten >= prebufferTargetFrames && framesWritten < totalFrames) {
                        sink.flush()
                        val handle = ProgressiveDecodeHandle(totalFrames, cancelled)
                        handle.publishProgress(framesWritten)
                        val bgFile = outFile
                        val bgStream = outStream!!
                        val bgStartWritten = framesWritten
                        val bgDirect = directBuf
                        outStream = null
                        releaseDirectHere = false
                        transferred = true
                        retainedFile = true

                        // 1–2 chunk prefetch producer feeding background PCM writer thread.
                        val prefetchQueue = java.util.concurrent.ArrayBlockingQueue<ByteArray?>(V7_PREFETCH_CHUNKS)
                        val producerError = AtomicReference<Throwable?>(null)
                        val eofMarker = ByteArray(0)
                        val prefetchThread = Thread(
                            {
                                runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + 2) }
                                try {
                                    var remaining = totalFrames - bgStartWritten
                                    while (remaining > 0 && !cancelled.get()) {
                                        val req = minOf(chunkFrames, remaining)
                                        val n = session.readInto(bgDirect, req)
                                        if (n < 0) {
                                            throw IOException("Native V7 read failed (rc=$n): ${NativeV7Bridge.lastError()}")
                                        }
                                        if (n == 0) break
                                        val chunk = ByteArray(n * frameSize)
                                        bgDirect.get(chunk)
                                        prefetchQueue.put(chunk)
                                        remaining -= n
                                    }
                                } catch (t: Throwable) {
                                    producerError.set(t)
                                } finally {
                                    runCatching { NativeV7Bridge.releaseDirectBuffer(bgDirect) }
                                    runCatching { session.close() }
                                    runCatching { cleanupOnFinish?.close() }
                                    while (!prefetchQueue.offer(eofMarker, 20L, TimeUnit.MILLISECONDS)) {
                                        if (cancelled.get()) break
                                    }
                                }
                            },
                            "ZlafV7Prefetch",
                        ).apply {
                            isDaemon = true
                            start()
                        }

                        Thread(
                            {
                                runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + 4) }
                                var succeeded = false
                                var written = bgStartWritten
                                try {
                                    while (!cancelled.get()) {
                                        val next = prefetchQueue.poll(25L, TimeUnit.MILLISECONDS) ?: continue
                                        if (next.isEmpty()) break
                                        bgStream.write(next)
                                        written += next.size / frameSize
                                        handle.publishProgress(written.coerceAtMost(totalFrames))
                                    }
                                    bgStream.flush()
                                    val err = producerError.get()
                                    when {
                                        cancelled.get() -> handle.markFailed(DecodeCancelled())
                                        err != null -> handle.markFailed(err)
                                        else -> {
                                            succeeded = true
                                            handle.markCompleted()
                                        }
                                    }
                                } catch (t: Throwable) {
                                    handle.markFailed(t)
                                } finally {
                                    runCatching { bgStream.close() }
                                    runCatching { prefetchThread.join(500L) }
                                    if (!succeeded) bgFile.delete()
                                    handle.onWorkerCleanupFinished()
                                }
                            },
                            "ZlafV7ProgWriter",
                        ).apply {
                            isDaemon = true
                            start()
                        }

                        return DecodedAudio(
                            metadata = metadata,
                            channels = ch,
                            sampleWidth = sw,
                            sampleRate = sr,
                            numFrames = totalFrames,
                            pcm = ByteArray(0),
                            pcmFile = bgFile,
                            progressive = handle,
                            decoderBackend = NativeV7Bridge.BACKEND_LABEL,
                        ) to true
                    }
                }

                sink.flush()
                outStream?.close()
                outStream = null
                retainedFile = true
                return if (outFile != null) {
                    DecodedAudio(
                        metadata = metadata,
                        channels = ch,
                        sampleWidth = sw,
                        sampleRate = sr,
                        numFrames = framesWritten,
                        pcm = ByteArray(0),
                        pcmFile = outFile,
                        decoderBackend = NativeV7Bridge.BACKEND_LABEL,
                    ) to false
                } else {
                    DecodedAudio(
                        metadata = metadata,
                        channels = ch,
                        sampleWidth = sw,
                        sampleRate = sr,
                        numFrames = framesWritten,
                        pcm = memOut!!.toByteArray(),
                        decoderBackend = NativeV7Bridge.BACKEND_LABEL,
                    ) to false
                }
            } finally {
                if (releaseDirectHere) {
                    NativeV7Bridge.releaseDirectBuffer(directBuf)
                }
                if (!transferred) {
                    runCatching { outStream?.close() }
                    if (!retainedFile) outFile?.delete()
                }
            }
        } finally {
            if (!transferred) {
                runCatching { session.close() }
                runCatching { cleanupOnFinish?.close() }
            }
        }
    }

    /**
     * Extracts raw embedded cover-artwork image bytes (e.g., JPEG/PNG) from a 7ZLAF v5, v6, or v7
     * file without decoding audio.
     *
     * @param inputFile 7ZLAF container file on disk.
     * @param trackIndex Track index whose artwork should be resolved in multi-track v6/v7 containers,
     *   or `-1` to select the first track / primary album artwork.
     * @param containerUriKey Optional stable URI key for caching parsed v6 container headers; defaults
     *   to [inputFile]'s absolute path.
     * @return Non-empty raw image bytes, or `null` if no artwork is embedded or extraction fails.
     */
    fun extractEmbeddedArtworkFile(
        inputFile: File,
        trackIndex: Int = -1,
        containerUriKey: String? = null,
    ): ByteArray? {
        if (NativeV7Bridge.isV7File(inputFile)) {
            return runCatching {
                NativeV7Bridge.openFile(inputFile, maxWorkers = 1).use { session ->
                    val tracks = session.getTracks()
                    val trk = when {
                        tracks.isEmpty() -> null
                        trackIndex < 0 -> tracks.first()
                        else -> tracks.firstOrNull { it.index == trackIndex } ?: tracks.getOrNull(trackIndex)
                    }
                    val artId = trk?.artId?.takeIf { it.isNotBlank() } ?: session.getArtworkIds().firstOrNull()
                    if (artId.isNullOrBlank()) null else session.extractArtwork(artId)?.takeIf { it.isNotEmpty() }
                }
            }.getOrNull()
        }
        return RandomAccessFile(inputFile, "r").use { raf ->
            extractEmbeddedArtworkChannel(
                channel = raf.channel,
                length = raf.length(),
                trackIndex = trackIndex,
                containerUriKey = containerUriKey ?: inputFile.absolutePath,
            )
        }
    }

    /**
     * Extracts raw embedded cover-artwork image bytes from a seekable [FileChannel] across 7ZLAF
     * v5, v6, and v7 containers without decoding audio.
     *
     * For v5 streams, reads the tag/artwork lengths from the 40-byte header and decompresses the
     * `7ZART` payload via [ArtworkDecoder.decompressArtwork]. For v6 containers, consults the cached
     * or parsed [AlbumManifestParser] artwork table and decompresses `7ZART` payloads when present.
     * For v7 containers, spools the channel to a temporary file and delegates to [extractEmbeddedArtworkFile].
     *
     * @param channel Seekable channel positioned over a 7ZLAF container (channel position is not modified).
     * @param length Known byte length of the container, or `<= 0` to query [FileChannel.size].
     * @param trackIndex Track index in multi-track v6/v7 containers, or `-1` for the first track.
     * @param containerUriKey Optional cache key for parsed v6 headers.
     * @return Non-empty raw image bytes, or `null` if the stream has no embedded artwork or is invalid.
     */
    fun extractEmbeddedArtworkChannel(
        channel: FileChannel,
        length: Long,
        trackIndex: Int = -1,
        containerUriKey: String? = null,
    ): ByteArray? {
        val effectiveLen = if (length > 0L) length else channel.size()
        if (effectiveLen < 40L) return null
        if (isV7Channel(channel)) {
            val tmp = runCatching { spoolChannelToTempFile(channel, effectiveLen, null, AtomicBoolean(false)) }.getOrNull()
                ?: return null
            return try {
                extractEmbeddedArtworkFile(tmp, trackIndex, containerUriKey)
            } finally {
                tmp.delete()
            }
        }
        if (AlbumManifestParser.isV6Channel(channel)) {
            val cachedParsed = if (containerUriKey != null) getCachedParsedV6(containerUriKey, effectiveLen) else null
            val parsed = cachedParsed ?: AlbumManifestParser.parseChannel(channel, effectiveLen, verifyAllChunkCrcs = false).also {
                if (containerUriKey != null) putCachedParsedV6(containerUriKey, effectiveLen, it)
            }
            val tracks = parsed.manifest.tracks
            if (tracks.isEmpty()) return null
            val track = if (trackIndex < 0) {
                tracks.first()
            } else {
                tracks.firstOrNull { it.index == trackIndex }
                    ?: tracks.getOrNull(trackIndex)
                    ?: return null
            }
            val artBlob = parsed.manifest.primaryArtwork(track.artId) ?: return null
            val raw = AlbumManifestParser.readArtworkBytes(channel, parsed.header, artBlob)
            val decoded = if (is7zartMagic(raw)) {
                runCatching { ArtworkDecoder.decompressArtwork(raw) }.getOrNull()
            } else {
                raw
            }
            return decoded?.takeIf { it.isNotEmpty() }
        }
        if (effectiveLen < 64L) return null
        fun readExactAt(offset: Long, size: Int): ByteArray? {
            val buf = ByteArray(size)
            val bb = ByteBuffer.wrap(buf)
            var pos = offset
            while (bb.hasRemaining()) {
                val n = channel.read(bb, pos)
                if (n < 0) return null
                pos += n.toLong()
            }
            return buf
        }
        val hdr = readExactAt(0L, 40) ?: return null
        if (hdr[0] != 0x37.toByte() ||
            hdr[1] != 0x5A.toByte() ||
            hdr[2] != 0x4C.toByte() ||
            hdr[3] != 0x41.toByte() ||
            hdr[4] != 0x46.toByte() ||
            hdr[5] != 0x05.toByte()
        ) {
            return null
        }
        val tlen = u32(hdr, 32)
        val alen = u32(hdr, 36)
        if (alen <= 0L || alen > MAX_XZ_BLOB_BYTES || 40L + tlen + alen > effectiveLen) {
            return null
        }
        val raw = readExactAt(40L + tlen, alen.toInt()) ?: return null
        return runCatching { ArtworkDecoder.decompressArtwork(raw) }.getOrNull()?.takeIf { it.isNotEmpty() }
    }

    /**
     * Decodes a single track from a 7ZLAF v6 container file on disk.
     *
     * @param inputFile Seekable v6 container file.
     * @param trackIndex Target track index (matched by `TrackEntry.index`, falling back to 0-based
     *   list position), or `-1` for the first track.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for disk-backed temporary PCM output, or `null` for in-memory PCM.
     * @param verifyChunkCrcs Whether to verify per-chunk CRC-32 checksums when reading ZCK6/v5 chunks.
     * @param containerUriKey Optional cache key for parsed container headers and boundary-chunk reuse;
     *   defaults to [inputFile]'s absolute path.
     * @param includeArtwork Whether to read and decompress embedded artwork into [DecodedAudio.metadata].
     * @param progressive When `true` and [cacheDir] is non-null, prebuffers the leading chunks and
     *   decodes remaining chunks asynchronously via [ProgressiveDecodeHandle].
     * @return Decoded track audio and metadata.
     * @throws DecodeCancelled if [cancelled] is set.
     * @throws DecodeOutOfMemory if the track exceeds heap or disk budgets.
     * @throws IllegalArgumentException if the container or requested track is invalid.
     */
    fun decodeV6TrackFile(
        inputFile: File,
        trackIndex: Int = -1,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = inputFile.parentFile,
        verifyChunkCrcs: Boolean = true,
        containerUriKey: String? = null,
        includeArtwork: Boolean = true,
        progressive: Boolean = false,
    ): DecodedAudio {
        val raf = RandomAccessFile(inputFile, "r")
        return try {
            decodeV6TrackChannel(
                channel = raf.channel,
                fileSize = raf.length(),
                trackIndex = trackIndex,
                cancelled = cancelled,
                cacheDir = cacheDir,
                verifyChunkCrcs = verifyChunkCrcs,
                containerUriKey = containerUriKey ?: inputFile.absolutePath,
                includeArtwork = includeArtwork,
                progressive = progressive,
                closeOnExit = raf,
            )
        } catch (t: Throwable) {
            runCatching { raf.close() }
            throw t
        }
    }

    /**
     * Synchronously decodes a single track from a caller-owned seekable 7ZLAF v6 [FileDescriptor]
     * without closing [fd].
     *
     * @param fd Seekable file descriptor for a v6 container.
     * @param length Container length in bytes, or `<= 0` to query the channel size.
     * @param trackIndex Target track index, or `-1` for the first track.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for disk-backed temporary PCM output, or `null` for in-memory PCM.
     * @param verifyChunkCrcs Whether to verify per-chunk CRC-32 checksums.
     * @param containerUriKey Optional cache key for parsed v6 headers and boundary-chunk reuse.
     * @param includeArtwork Whether to extract embedded artwork into metadata.
     * @return Decoded track audio and metadata.
     */
    fun decodeV6TrackFileDescriptor(
        fd: FileDescriptor,
        length: Long = -1L,
        trackIndex: Int = -1,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = null,
        verifyChunkCrcs: Boolean = true,
        containerUriKey: String? = null,
        includeArtwork: Boolean = true,
    ): DecodedAudio {
        val channel = FileInputStream(fd).channel
        val effectiveLen = if (length > 0L) length else channel.size()
        return decodeV6TrackChannel(
            channel = channel,
            fileSize = effectiveLen,
            trackIndex = trackIndex,
            cancelled = cancelled,
            cacheDir = cacheDir,
            verifyChunkCrcs = verifyChunkCrcs,
            containerUriKey = containerUriKey,
            includeArtwork = includeArtwork,
            progressive = false,
            closeOnExit = null,
        )
    }

    /**
     * Decodes a single track from a seekable 7ZLAF v6 [FileChannel], reusing cached parsed container
     * manifests when [containerUriKey] matches.
     *
     * Takes ownership of closing [closeOnExit]: closes it immediately on synchronous return or
     * error, or transfers closing responsibility to the progressive background coordinator when
     * [progressive] handoff occurs.
     *
     * @param channel Seekable channel reading the v6 container via positional reads.
     * @param fileSize Total container size in bytes.
     * @param trackIndex Target track index, or `-1` for the first track.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for temporary `.pcm` output, or `null` for in-memory decoding.
     * @param verifyChunkCrcs Whether to verify per-chunk CRC-32 checksums.
     * @param containerUriKey Optional cache key for parsed v6 headers and boundary-chunk caching.
     * @param includeArtwork Whether to extract embedded artwork bytes into metadata.
     * @param progressive Whether to allow multi-chunk progressive handoff when [cacheDir] is non-null.
     * @param closeOnExit Optional resource (such as the owning [RandomAccessFile]) to close once
     *   decoding finishes.
     * @return Decoded track audio and metadata.
     */
    fun decodeV6TrackChannel(
        channel: FileChannel,
        fileSize: Long = channel.size(),
        trackIndex: Int = -1,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = null,
        verifyChunkCrcs: Boolean = true,
        containerUriKey: String? = null,
        includeArtwork: Boolean = true,
        progressive: Boolean = false,
        closeOnExit: AutoCloseable? = null,
    ): DecodedAudio {
        var transferred = false
        try {
            if (cancelled.get()) throw DecodeCancelled()
            val cachedParsed = if (containerUriKey != null) getCachedParsedV6(containerUriKey, fileSize) else null
            val parsed = cachedParsed ?: AlbumManifestParser.parseChannel(channel, fileSize, verifyAllChunkCrcs = false).also {
                if (containerUriKey != null) putCachedParsedV6(containerUriKey, fileSize, it)
            }
            val (audio, ownsClose) = decodeV6TrackFromParsed(
                channel = channel,
                parsed = parsed,
                trackIndex = trackIndex,
                cancelled = cancelled,
                cacheDir = cacheDir,
                verifyChunkCrcs = verifyChunkCrcs,
                containerUriKey = containerUriKey,
                includeArtwork = includeArtwork,
                progressive = progressive,
                closeOnExit = closeOnExit,
            )
            transferred = ownsClose
            return audio
        } finally {
            if (!transferred) {
                runCatching { closeOnExit?.close() }
            }
        }
    }

    /**
     * Decodes a track from an already-parsed 7ZLAF v6 container ([parsed]).
     *
     * Plans the ordered chunk slices (`V6SlicePlan`) covering the track's sample span, handling
     * both native `ZCK6` chunks ([ZckV6ChunkDecoder]) and wrapped v5 chunks, and caching any
     * partial tail chunk in [lastV6BoundaryChunk] so consecutive gapless tracks avoid re-decoding
     * shared boundary chunks. Multi-chunk tracks run either progressively (`ZlafV6ProgCoord` +
     * worker threads) or in parallel synchronously via [parallelFor].
     *
     * @return Pair of `(decodedAudio, transferredCloseOwnership)` where the second value is `true`
     *   iff [closeOnExit] was handed off to the progressive background coordinator.
     * @throws IllegalArgumentException if the track is missing, chunk bounds are invalid, or a chunk
     *   format/frame count mismatches the manifest.
     * @throws DecodeCancelled if [cancelled] is signaled.
     * @throws DecodeOutOfMemory if track PCM exceeds heap or disk budgets.
     */
    private fun decodeV6TrackFromParsed(
        channel: FileChannel,
        parsed: AlbumManifestParser.ParsedContainer,
        trackIndex: Int,
        cancelled: AtomicBoolean,
        cacheDir: File?,
        verifyChunkCrcs: Boolean,
        containerUriKey: String?,
        includeArtwork: Boolean,
        progressive: Boolean,
        closeOnExit: AutoCloseable?,
    ): Pair<DecodedAudio, Boolean> {
        val manifest = parsed.manifest
        val tracks = manifest.tracks
        if (tracks.isEmpty()) {
            throw IllegalArgumentException("7ZLAF v6 container contains no tracks")
        }
        val track = if (trackIndex < 0) {
            tracks.first()
        } else {
            tracks.firstOrNull { it.index == trackIndex }
                ?: tracks.getOrNull(trackIndex)
                ?: throw IllegalArgumentException("Track index $trackIndex not found in 7ZLAF v6 container")
        }

        val ch = track.channels.takeIf { it > 0 } ?: manifest.audio.channels
        val sr = track.sampleRate.takeIf { it > 0 } ?: manifest.audio.sampleRate
        val sw = track.sampleWidth.takeIf { it > 0 } ?: manifest.audio.sampleWidth
        val totalFrames = validateAndCheckHeapBudget(ch, sw, track.frameCount, cacheDir)
        val frameSize = ch * sw

        val artBlob = manifest.primaryArtwork(track.artId)
        val artBytes = if (includeArtwork && artBlob != null) {
            val raw = AlbumManifestParser.readArtworkBytes(channel, parsed.header, artBlob)
            if (is7zartMagic(raw)) {
                runCatching { ArtworkDecoder.decompressArtwork(raw) }.getOrNull()
            } else {
                raw
            }
        } else {
            null
        }

        val tags = buildMap<String, String> {
            track.title?.let { put("title", it) }
            (track.artist ?: manifest.albumMetadata.albumArtist)?.let { put("artist", it) }
            manifest.albumMetadata.album?.let { put("album", it) }
            manifest.albumMetadata.releaseDate?.let { put("date", it) }
            manifest.albumMetadata.genre?.let { put("genre", it) }
            put("tracknumber", track.index.toString())
            track.isrc?.let { put("isrc", it) }
            track.replaygainTrackDb?.let { put("replaygain_track_gain", "%.2f dB".format(it)) }
            track.replaygainTrackPeak?.let { put("replaygain_track_peak", "%.6f".format(it)) }
            manifest.albumMetadata.replaygainAlbumDb?.let { put("replaygain_album_gain", "%.2f dB".format(it)) }
            manifest.albumMetadata.replaygainAlbumPeak?.let { put("replaygain_album_peak", "%.6f".format(it)) }
        }

        val metadata = buildMap<String, Any?> {
            put("version", 6)
            put("container_mode", manifest.containerMode)
            put("tags", tags)
            put("has_embedded_artwork", artBlob != null)
            if (artBytes != null && artBytes.isNotEmpty()) {
                put("art_bytes", artBytes)
                put("art_id", artBlob?.id)
                put("art_mime", artBlob?.mime)
            }
            if (manifest.encoder.name.isNotBlank()) {
                put("encoder_generation", "V6")
                put("encoder_backend", manifest.encoder.name)
                manifest.encoder.profile?.let { put("encoder_mode", it) }
            }
            put("track_index", track.index)
            put("start_sample", track.startSample)
            put("end_sample", track.endSample)
            put("album_total_samples", manifest.audio.totalSamples)
            put("replaygain_track_db", track.replaygainTrackDb)
            put("replaygain_track_peak", track.replaygainTrackPeak)
            put("replaygain_album_db", manifest.albumMetadata.replaygainAlbumDb)
            put("replaygain_album_peak", manifest.albumMetadata.replaygainAlbumPeak)
        }

        if (totalFrames == 0) {
            return DecodedAudio(metadata, ch, sw, sr, 0, ByteArray(0), null, null) to false
        }

        // Pre-plan all chunk slices touched by this track so chunks can run in parallel or progressively.
        class V6SlicePlan(
            val chunkIdx: Int,
            val entry: AlbumManifestParser.ChunkEntry,
            val skipFrames: Int,
            val takeFrames: Int,
            val destFrameOffset: Int,
        )

        val slices = ArrayList<V6SlicePlan>(8)
        run {
            var plannedFrames = 0
            var chunkIdx = track.firstChunkIndex
            var skipInChunk = track.chunkSampleOffset
            while (plannedFrames < totalFrames) {
                if (chunkIdx !in parsed.chunks.indices) {
                    throw IllegalArgumentException(
                        "7ZLAF v6 track ${track.index} ran past chunk table (chunk=$chunkIdx, planned=$plannedFrames/$totalFrames)",
                    )
                }
                val entry = parsed.chunks[chunkIdx]
                if (entry.frameCount <= 0) {
                    throw IllegalArgumentException("ZCK6 chunk $chunkIdx has invalid frame_count=${entry.frameCount}")
                }
                if (skipInChunk >= entry.frameCount.toLong()) {
                    skipInChunk -= entry.frameCount.toLong()
                    chunkIdx++
                    continue
                }
                val skipFrames = skipInChunk.toInt()
                val takeFrames = minOf(entry.frameCount - skipFrames, totalFrames - plannedFrames)
                slices += V6SlicePlan(chunkIdx, entry, skipFrames, takeFrames, plannedFrames)
                plannedFrames += takeFrames
                skipInChunk = 0L
                chunkIdx++
            }
        }

        val sliceCount = slices.size
        val streamingToDisk = cacheDir != null
        val hw = HardwareCapabilities.snapshot()
        val totalBytes = totalFrames.toLong() * frameSize.toLong()
        val maxSliceFrames = slices.maxOf { it.takeFrames }
        val maxChunkFrames = slices.maxOf { it.entry.frameCount }
        val perWorkerBytes = maxChunkFrames.toLong() * ch.toLong() * 8L +
            maxSliceFrames.toLong() * frameSize.toLong() + 131_072L

        class V6SliceWorkspace {
            var channels: Array<LongArray>? = null
            var pcmBuf = ByteArray(0)
            var v5CopyBuf: ByteArray? = null

            fun ensureChannels(chCount: Int, minFrames: Int): Array<LongArray> {
                val existing = channels
                if (existing != null && existing.size == chCount && existing[0].size >= minFrames) {
                    return existing
                }
                val created = Array(chCount) { LongArray(minFrames) }
                channels = created
                return created
            }

            fun ensurePcm(minBytes: Int): ByteArray {
                if (pcmBuf.size < minBytes) pcmBuf = ByteArray(minBytes)
                return pcmBuf
            }
        }

        fun decodeSliceToTarget(
            slice: V6SlicePlan,
            ws: V6SliceWorkspace,
            outChannel: FileChannel?,
            memOut: ByteArray?,
            allowParallelChannels: Boolean,
        ) {
            if (cancelled.get()) throw DecodeCancelled()
            val cachedBoundary = if (containerUriKey != null) lastV6BoundaryChunk else null
            val boundaryHit = cachedBoundary != null &&
                cachedBoundary.key == containerUriKey &&
                cachedBoundary.chunkIndex == slice.chunkIdx
            val entry = slice.entry
            if (boundaryHit) {
                val decodedChunk = cachedBoundary.decoded
                if (decodedChunk.header.channels != ch || decodedChunk.header.sampleWidth != sw) {
                    throw IllegalArgumentException(
                        "ZCK6 chunk ${slice.chunkIdx} format mismatch " +
                            "(got ${decodedChunk.header.channels}ch/${decodedChunk.header.bitDepth}bit, " +
                            "expected ${ch}ch/${sw * 8}bit)",
                    )
                }
                val srcChannels = if (slice.skipFrames == 0) {
                    decodedChunk.channels
                } else {
                    Array(ch) { c -> decodedChunk.channels[c].copyOfRange(slice.skipFrames, slice.skipFrames + slice.takeFrames) }
                }
                if (outChannel != null) {
                    val neededBytes = slice.takeFrames * frameSize
                    val pcm = ws.ensurePcm(neededBytes)
                    PcmCodec.writeInterleavedPcm(srcChannels, slice.takeFrames, sw, pcm, 0)
                    writeFullyToChannel(outChannel, slice.destFrameOffset.toLong() * frameSize.toLong(), ByteBuffer.wrap(pcm, 0, neededBytes))
                } else {
                    PcmCodec.writeInterleavedPcm(srcChannels, slice.takeFrames, sw, memOut!!, slice.destFrameOffset)
                }
                return
            }

            val chunkBytes = AlbumManifestParser.readChunkBytes(
                channel = channel,
                header = parsed.header,
                entry = entry,
                verifyCrc = verifyChunkCrcs,
            )
            if (isV5TrackFrameMagic(chunkBytes)) {
                val v5 = decodeSource(
                    data = ArrayByteSource(chunkBytes),
                    cancelled = cancelled,
                    cacheDir = cacheDir,
                    progressive = false,
                    closeSourceOnExit = true,
                    includeArtwork = false,
                    includeTags = false,
                )
                try {
                    if (v5.channels != ch || v5.sampleWidth != sw || v5.sampleRate != sr) {
                        throw IllegalArgumentException(
                            "7ZLAF v6 wrapped v5 chunk ${slice.chunkIdx} format mismatch " +
                                "(got ${v5.sampleRate}Hz/${v5.channels}ch/${v5.sampleWidth * 8}bit, " +
                                "expected ${sr}Hz/${ch}ch/${sw * 8}bit)",
                        )
                    }
                    val byteStart = slice.skipFrames.toLong() * frameSize.toLong()
                    val byteCount = slice.takeFrames.toLong() * frameSize.toLong()
                    if (v5.pcmFile != null) {
                        RandomAccessFile(v5.pcmFile, "r").use { v5Raf ->
                            v5Raf.seek(byteStart)
                            val copyBuf = ws.v5CopyBuf ?: ByteArray(65536).also { ws.v5CopyBuf = it }
                            var left = byteCount
                            var filePos = slice.destFrameOffset.toLong() * frameSize.toLong()
                            var dstOffset = slice.destFrameOffset * frameSize
                            while (left > 0L) {
                                if (cancelled.get()) throw DecodeCancelled()
                                val want = minOf(copyBuf.size.toLong(), left).toInt()
                                v5Raf.readFully(copyBuf, 0, want)
                                if (outChannel != null) {
                                    writeFullyToChannel(outChannel, filePos, ByteBuffer.wrap(copyBuf, 0, want))
                                    filePos += want.toLong()
                                } else {
                                    System.arraycopy(copyBuf, 0, memOut!!, dstOffset, want)
                                    dstOffset += want
                                }
                                left -= want.toLong()
                            }
                        }
                    } else {
                        val srcOff = byteStart.toInt()
                        val srcLen = byteCount.toInt()
                        if (outChannel != null) {
                            writeFullyToChannel(
                                outChannel,
                                slice.destFrameOffset.toLong() * frameSize.toLong(),
                                ByteBuffer.wrap(v5.pcm, srcOff, srcLen),
                            )
                        } else {
                            System.arraycopy(v5.pcm, srcOff, memOut!!, slice.destFrameOffset * frameSize, srcLen)
                        }
                    }
                } finally {
                    v5.pcmFile?.delete()
                }
            } else if (ZckV6ChunkDecoder.isZckMagic(chunkBytes)) {
                val shouldCacheBoundary = containerUriKey != null &&
                    (slice.skipFrames + slice.takeFrames < entry.frameCount)
                val reuse = if (shouldCacheBoundary) null else ws.ensureChannels(ch, entry.frameCount)
                val decodedChunk = ZckV6ChunkDecoder.decodeChunk(
                    chunkBytes = chunkBytes,
                    allowParallelChannels = allowParallelChannels,
                    reuseChannels = reuse,
                )
                if (decodedChunk.header.channels != ch || decodedChunk.header.sampleWidth != sw) {
                    throw IllegalArgumentException(
                        "ZCK6 chunk ${slice.chunkIdx} format mismatch " +
                            "(got ${decodedChunk.header.channels}ch/${decodedChunk.header.bitDepth}bit, " +
                            "expected ${ch}ch/${sw * 8}bit)",
                    )
                }
                if (decodedChunk.header.frameCount != entry.frameCount) {
                    throw IllegalArgumentException(
                        "ZCK6 chunk ${slice.chunkIdx} frame_count mismatch " +
                            "(chunk=${decodedChunk.header.frameCount}, table=${entry.frameCount})",
                    )
                }
                if (shouldCacheBoundary) {
                    lastV6BoundaryChunk = CachedV6BoundaryChunk(containerUriKey, slice.chunkIdx, decodedChunk)
                }
                val chunkChannels = if (slice.skipFrames == 0) {
                    decodedChunk.channels
                } else {
                    Array(ch) { c -> decodedChunk.channels[c].copyOfRange(slice.skipFrames, slice.skipFrames + slice.takeFrames) }
                }
                if (outChannel != null) {
                    val neededBytes = slice.takeFrames * frameSize
                    val pcm = ws.ensurePcm(neededBytes)
                    PcmCodec.writeInterleavedPcm(chunkChannels, slice.takeFrames, sw, pcm, 0)
                    writeFullyToChannel(outChannel, slice.destFrameOffset.toLong() * frameSize.toLong(), ByteBuffer.wrap(pcm, 0, neededBytes))
                } else {
                    PcmCodec.writeInterleavedPcm(chunkChannels, slice.takeFrames, sw, memOut!!, slice.destFrameOffset)
                }
            } else {
                throw IllegalArgumentException("Unrecognized chunk format at chunk index ${slice.chunkIdx}")
            }
        }

        // Case B: Progressive multi-chunk V6 decode for instant playback start on active track loads.
        if (streamingToDisk && progressive && sliceCount > 1) {
            val prebufferTarget = hw.progressivePrebufferFrames(
                sampleRate = sr,
                minBatchFrames = slices[0].takeFrames,
                totalFrames = totalFrames,
            )
            var initialSlices = 1
            while (initialSlices < sliceCount &&
                (slices[initialSlices - 1].destFrameOffset + slices[initialSlices - 1].takeFrames) < prebufferTarget
            ) {
                initialSlices++
            }
            if (initialSlices < sliceCount) {
                val prevPriority = runCatching { Process.getThreadPriority(Process.myTid()) }.getOrNull()
                runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY) }
                var outFile: File? = null
                var outRaf: RandomAccessFile? = null
                var handedOff = false
                try {
                    val createdOut = File.createTempFile("zlaf-audio-", ".pcm", cacheDir)
                    outFile = createdOut
                    val createdRaf = RandomAccessFile(createdOut, "rw")
                    outRaf = createdRaf
                    createdRaf.setLength(totalBytes)
                    val outChannel = createdRaf.channel

                    val startupWorkers = hw.fusedBlockWorkers(
                        numBatches = initialSlices,
                        perWorkerWorkspaceBytes = perWorkerBytes,
                        progressive = false,
                    )
                    val tlStartupWs = ThreadLocal.withInitial { V6SliceWorkspace() }
                    parallelFor(initialSlices, maxWorkers = startupWorkers) { sIdx ->
                        decodeSliceToTarget(
                            slice = slices[sIdx],
                            ws = tlStartupWs.get()!!,
                            outChannel = outChannel,
                            memOut = null,
                            allowParallelChannels = (startupWorkers == 1),
                        )
                    }

                    val handle = ProgressiveDecodeHandle(totalFrames, cancelled)
                    val sliceDone = BooleanArray(sliceCount)
                    for (i in 0 until initialSlices) sliceDone[i] = true
                    var contiguousCursor = initialSlices
                    handle.publishProgress(slices[initialSlices - 1].destFrameOffset + slices[initialSlices - 1].takeFrames)

                    val niceDelta = hw.progressiveNiceDelta()
                    val bgWorkers = hw.fusedBlockWorkers(
                        numBatches = sliceCount - initialSlices,
                        perWorkerWorkspaceBytes = perWorkerBytes,
                        progressive = true,
                    )
                    val nextSlice = AtomicInteger(initialSlices)
                    val firstError = AtomicReference<Throwable?>(null)
                    val progressLock = Any()

                    fun bgWorker() {
                        runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + niceDelta) }
                        try {
                            val ws = V6SliceWorkspace()
                            while (!cancelled.get() && firstError.get() == null) {
                                val sIdx = nextSlice.getAndIncrement()
                                if (sIdx >= sliceCount) break
                                decodeSliceToTarget(
                                    slice = slices[sIdx],
                                    ws = ws,
                                    outChannel = outChannel,
                                    memOut = null,
                                    allowParallelChannels = (bgWorkers == 1),
                                )
                                var newReady = -1
                                synchronized(progressLock) {
                                    sliceDone[sIdx] = true
                                    while (contiguousCursor < sliceCount && sliceDone[contiguousCursor]) {
                                        val doneSlice = slices[contiguousCursor]
                                        newReady = doneSlice.destFrameOffset + doneSlice.takeFrames
                                        contiguousCursor++
                                    }
                                }
                                if (newReady >= 0) handle.publishProgress(newReady)
                            }
                        } catch (t: Throwable) {
                            firstError.compareAndSet(null, t)
                        }
                    }

                    Thread(
                        {
                            runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + niceDelta) }
                            var succeeded = false
                            val helpers = Array((bgWorkers - 1).coerceAtLeast(0)) { idx ->
                                Thread({ bgWorker() }, "ZlafV6Bg-$idx").apply {
                                    isDaemon = true
                                    start()
                                }
                            }
                            try {
                                bgWorker()
                                for (h in helpers) runCatching { h.join() }
                                val err = firstError.get()
                                when {
                                    cancelled.get() -> handle.markFailed(DecodeCancelled())
                                    err != null -> handle.markFailed(err)
                                    else -> {
                                        succeeded = true
                                        handle.markCompleted()
                                    }
                                }
                            } finally {
                                runCatching { outChannel.close() }
                                runCatching { createdRaf.close() }
                                runCatching { closeOnExit?.close() }
                                if (!succeeded) createdOut.delete()
                                handle.onWorkerCleanupFinished()
                            }
                        },
                        "ZlafV6ProgCoord",
                    ).apply {
                        isDaemon = true
                        start()
                    }
                    handedOff = true
                    return DecodedAudio(metadata, ch, sw, sr, totalFrames, ByteArray(0), createdOut, handle) to true
                } finally {
                    if (prevPriority != null) runCatching { Process.setThreadPriority(prevPriority) }
                    if (!handedOff) {
                        runCatching { outRaf?.close() }
                        outFile?.delete()
                    }
                }
            }
        }

        // Case A (single slice) & Case C (parallel synchronous multi-slice)
        val outFile: File? = if (streamingToDisk) File.createTempFile("zlaf-audio-", ".pcm", cacheDir) else null
        val outRaf: RandomAccessFile? = if (outFile != null) {
            try {
                RandomAccessFile(outFile, "rw").also { it.setLength(totalBytes) }
            } catch (t: Throwable) {
                outFile.delete()
                throw t
            }
        } else {
            null
        }
        val memOut: ByteArray? = if (!streamingToDisk) ByteArray(Math.toIntExact(totalBytes)) else null
        var succeeded = false
        try {
            val outChannel = outRaf?.channel
            val syncWorkers = if (sliceCount <= 1) {
                1
            } else {
                hw.fusedBlockWorkers(
                    numBatches = sliceCount,
                    perWorkerWorkspaceBytes = perWorkerBytes,
                    progressive = false,
                )
            }
            val tlWs = ThreadLocal.withInitial { V6SliceWorkspace() }
            parallelFor(sliceCount, maxWorkers = syncWorkers) { sIdx ->
                decodeSliceToTarget(
                    slice = slices[sIdx],
                    ws = tlWs.get()!!,
                    outChannel = outChannel,
                    memOut = memOut,
                    allowParallelChannels = (syncWorkers == 1),
                )
            }
            succeeded = true
            return if (outFile != null) {
                DecodedAudio(metadata, ch, sw, sr, totalFrames, ByteArray(0), outFile, null) to false
            } else {
                DecodedAudio(metadata, ch, sw, sr, totalFrames, memOut!!, null, null) to false
            }
        } finally {
            runCatching { outRaf?.close() }
            if (!succeeded) {
                outFile?.delete()
            }
        }
    }

    /** Returns `true` if [data] starts with the 5-byte ASCII `"7ZART"` compressed artwork header. */
    private fun is7zartMagic(data: ByteArray): Boolean =
        data.size >= 5 &&
            data[0] == 0x37.toByte() &&
            data[1] == 0x5A.toByte() &&
            data[2] == 0x41.toByte() &&
            data[3] == 0x52.toByte() &&
            data[4] == 0x54.toByte()

    /** Returns `true` if [data] starts with the 6-byte `"7ZLAF\x05"` magic of a v5 stream or wrapped v6 chunk. */
    private fun isV5TrackFrameMagic(data: ByteArray): Boolean =
        data.size >= 6 &&
            data[0] == 0x37.toByte() &&
            data[1] == 0x5A.toByte() &&
            data[2] == 0x4C.toByte() &&
            data[3] == 0x41.toByte() &&
            data[4] == 0x46.toByte() &&
            data[5] == 0x05.toByte()

    /**
     * Parses the common 22-byte 7ZLAF v1–v5 header (`"7ZLAF"` + version byte, channels, sample width,
     * sample rate, frame count), validates heap/disk budgets, and dispatches to [decodeV1]–[decodeV5].
     *
     * Closes [data] on exit when [closeSourceOnExit] is `true`, unless ownership is handed off to
     * a v5 progressive background coordinator.
     *
     * @throws DecodeCancelled if [cancelled] is signaled.
     * @throws DecodeOutOfMemory if the decoded stream exceeds heap or disk budgets.
     * @throws IllegalArgumentException if the magic prefix, version, or header fields are invalid.
     */
    private fun decodeSource(
        data: ByteSource,
        cancelled: AtomicBoolean,
        cacheDir: File?,
        progressive: Boolean,
        closeSourceOnExit: Boolean,
        includeArtwork: Boolean = true,
        includeTags: Boolean = true,
    ): DecodedAudio {
        var transferredToBackground = false
        try {
            if (cancelled.get()) throw DecodeCancelled()
            if (data.size < 22) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            val magic = data.copyRange(0, 6)
            val version = when {
                magic.contentEquals(byteArrayOf(0x37, 0x5a, 0x4c, 0x41, 0x46, 0x01)) -> 1
                magic.contentEquals(byteArrayOf(0x37, 0x5a, 0x4c, 0x41, 0x46, 0x02)) -> 2
                magic.contentEquals(byteArrayOf(0x37, 0x5a, 0x4c, 0x41, 0x46, 0x03)) -> 3
                magic.contentEquals(byteArrayOf(0x37, 0x5a, 0x4c, 0x41, 0x46, 0x04)) -> 4
                magic.contentEquals(byteArrayOf(0x37, 0x5a, 0x4c, 0x41, 0x46, 0x05)) -> 5
                else -> throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            }
            val channels = u16(data, 6)
            val sampleWidth = u16(data, 8)
            val srLong = u32(data, 10)
            if (srLong <= 0L || srLong > Int.MAX_VALUE.toLong()) {
                throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            }
            val numFrames = u64(data, 14)
            validateAndCheckHeapBudget(channels, sampleWidth, numFrames, cacheDir = cacheDir)
            return when (version) {
                1 -> decodeV1(data, cancelled, cacheDir)
                2 -> decodeV2(data, cancelled, cacheDir)
                3 -> decodeV3(data, cancelled, cacheDir)
                4 -> decodeV4(data, cancelled, cacheDir)
                else -> {
                    val allowProg = progressive && cacheDir != null
                    val (audio, ownsInput) = decodeV5(
                        data = data,
                        cancelled = cancelled,
                        cacheDir = cacheDir,
                        progressive = allowProg,
                        closeInputInBackground = closeSourceOnExit,
                        includeArtwork = includeArtwork,
                        includeTags = includeTags,
                    )
                    transferredToBackground = ownsInput
                    audio
                }
            }
        } finally {
            if (closeSourceOnExit && !transferredToBackground) {
                data.close()
            }
        }
    }

    /** Throws [DecodeCancelled] if [cancelled] is currently `true`. */
    private fun check(cancelled: AtomicBoolean) {
        if (cancelled.get()) throw DecodeCancelled()
    }

    /**
     * Validates that `[pos, pos + length)` lies within `[0, totalSize]` without integer overflow
     * and returns [length] as an [Int].
     *
     * @throws IllegalArgumentException if [pos] or [length] is negative or exceeds [totalSize].
     */
    private fun requireSpan(totalSize: Int, pos: Int, length: Long): Int {
        if (pos < 0 || pos > totalSize || length < 0L || length > (totalSize - pos).toLong()) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        return length.toInt()
    }

    /** Reads an unsigned 8-bit integer at [pos]. */
    private fun u8(data: ByteSource, pos: Int) = data[pos].toInt() and 0xff
    /** Reads a little-endian unsigned 16-bit integer at [pos]. */
    private fun u16(data: ByteSource, pos: Int) =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)
    /** Reads a little-endian unsigned 32-bit integer at [pos] as a non-negative [Long]. */
    private fun u32(data: ByteSource, pos: Int): Long =
        ((u16(data, pos).toLong()) or (u16(data, pos + 2).toLong() shl 16)) and 0xffffffffL
    /** Reads a little-endian 64-bit integer at [pos]. */
    private fun u64(data: ByteSource, pos: Int): Long =
        u32(data, pos) or (u32(data, pos + 4) shl 32)

    /** Reads an unsigned 8-bit integer from [data] at [pos]. */
    private fun u8(data: ByteArray, pos: Int) = data[pos].toInt() and 0xff
    /** Reads a little-endian unsigned 16-bit integer from [data] at [pos]. */
    private fun u16(data: ByteArray, pos: Int) =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)
    /** Reads a little-endian signed 16-bit integer from [data] at [pos], sign-extended to [Int]. */
    private fun i16(data: ByteArray, pos: Int): Int {
        val v = u16(data, pos)
        return if (v and 0x8000 != 0) v or -0x10000 else v
    }
    /** Reads a little-endian unsigned 32-bit integer from [data] at [pos] as a non-negative [Long]. */
    private fun u32(data: ByteArray, pos: Int): Long =
        ((u16(data, pos).toLong()) or (u16(data, pos + 2).toLong() shl 16)) and 0xffffffffL
    /** Reads a little-endian 64-bit integer from [data] at [pos]. */
    private fun u64(data: ByteArray, pos: Int): Long =
        u32(data, pos) or (u32(data, pos + 4) shl 32)

    /**
     * Inflates an XZ/LZMA2-compressed slice `[offset, offset + length)` of [data] into a [ByteArray].
     *
     * Enforces [XZ_MEM_LIMIT_KIB] on the LZMA2 dictionary, cooperative cancellation via [cancelled],
     * and an upper bound of [maxOutputBytes] (and [Int.MAX_VALUE]).
     *
     * @throws DecodeCancelled if [cancelled] becomes `true` while inflating.
     * @throws DecodeOutOfMemory if the inflated output exceeds [maxOutputBytes] or [Int.MAX_VALUE].
     * @throws IllegalArgumentException if `[offset, offset + length)` is out of bounds.
     */
    private fun xzBytes(
        data: ByteSource,
        offset: Int = 0,
        length: Int = data.size - offset,
        cancelled: AtomicBoolean? = null,
        maxOutputBytes: Long = MAX_XZ_BLOB_BYTES,
    ): ByteArray {
        if (length == 0) return ByteArray(0)
        if (offset < 0 || length < 0 || offset > data.size - length) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val output = ByteArrayOutputStream(length.coerceIn(4096, 262144))
        XZInputStream(data.openStream(offset, length), XZ_MEM_LIMIT_KIB).use { input ->
            val buffer = ByteArray(64 * 1024)
            var total = 0L
            while (true) {
                if (cancelled != null) check(cancelled)
                val count = input.read(buffer)
                if (count < 0) break
                total += count
                if (total > maxOutputBytes || total > Int.MAX_VALUE.toLong()) {
                    throw DecodeOutOfMemory()
                }
                output.write(buffer, 0, count)
            }
        }
        return output.toByteArray()
    }

    /**
     * Inflates an XZ/LZMA2-compressed slice of [data] into a [ByteSource], keeping the output in
     * RAM when [cacheDir] is `null` or the inflated size stays within [inMemoryAllowanceBytes], and
     * spilling seamlessly to a delete-on-close temporary file in [cacheDir] otherwise.
     *
     * @param data Source containing the compressed XZ blob.
     * @param offset Byte offset of the XZ blob within [data].
     * @param length Compressed byte length.
     * @param cancelled Optional cooperative cancellation flag.
     * @param cacheDir Directory for spilled temporary files, or `null` to force in-memory inflation.
     * @param inMemoryAllowanceBytes Maximum inflated bytes permitted in RAM before spilling to disk.
     * @param maxOutputBytes Hard safety cap on inflated byte length.
     * @return [ByteSource] over the inflated payload; caller must close it to delete any temp file.
     * @throws DecodeCancelled if [cancelled] is signaled.
     * @throws DecodeOutOfMemory if the inflated size exceeds [maxOutputBytes] or [Int.MAX_VALUE].
     * @throws IllegalArgumentException if `[offset, offset + length)` is out of bounds.
     */
    private fun xzToByteSource(
        data: ByteSource,
        offset: Int,
        length: Int,
        cancelled: AtomicBoolean?,
        cacheDir: File?,
        inMemoryAllowanceBytes: Long = 0L,
        maxOutputBytes: Long = MAX_XZ_BLOB_BYTES,
    ): ByteSource {
        if (length == 0) return ArrayByteSource(ByteArray(0))
        if (offset < 0 || length < 0 || offset > data.size - length) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        if (cacheDir == null || (inMemoryAllowanceBytes > 0L && length.toLong() * 4L <= inMemoryAllowanceBytes)) {
            if (cacheDir == null) {
                return ArrayByteSource(xzBytes(data, offset, length, cancelled, maxOutputBytes))
            }
            // Try inflating in memory up to inMemoryAllowanceBytes; spill seamlessly to disk if output exceeds allowance.
            val memCap = inMemoryAllowanceBytes.coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
            val memOut = ByteArrayOutputStream(minOf(memCap, (length * 2).coerceIn(4096, 1048576)))
            XZInputStream(data.openStream(offset, length), XZ_MEM_LIMIT_KIB).use { input ->
                val buffer = ByteArray(64 * 1024)
                var total = 0L
                while (true) {
                    if (cancelled != null) check(cancelled)
                    val count = input.read(buffer)
                    if (count < 0) {
                        return ArrayByteSource(memOut.toByteArray())
                    }
                    total += count
                    if (total > maxOutputBytes || total > Int.MAX_VALUE.toLong()) {
                        throw DecodeOutOfMemory()
                    }
                    if (total > inMemoryAllowanceBytes) {
                        val tempFile = File.createTempFile("zlaf-blob-", ".tmp", cacheDir)
                        try {
                            BufferedOutputStream(tempFile.outputStream(), 65536).use { diskOut ->
                                memOut.writeTo(diskOut)
                                memOut.reset()
                                diskOut.write(buffer, 0, count)
                                while (true) {
                                    if (cancelled != null) check(cancelled)
                                    val more = input.read(buffer)
                                    if (more < 0) break
                                    total += more
                                    if (total > maxOutputBytes || total > Int.MAX_VALUE.toLong()) {
                                        throw DecodeOutOfMemory()
                                    }
                                    diskOut.write(buffer, 0, more)
                                }
                                diskOut.flush()
                            }
                            return ChannelByteSource.open(tempFile, deleteOnClose = true)
                        } catch (t: Throwable) {
                            tempFile.delete()
                            throw t
                        }
                    }
                    memOut.write(buffer, 0, count)
                }
            }
        }
        val tempFile = File.createTempFile("zlaf-blob-", ".tmp", cacheDir)
        try {
            XZInputStream(data.openStream(offset, length), XZ_MEM_LIMIT_KIB).use { input ->
                BufferedOutputStream(tempFile.outputStream(), 65536).use { output ->
                    val buffer = ByteArray(64 * 1024)
                    var total = 0L
                    while (true) {
                        if (cancelled != null) check(cancelled)
                        val count = input.read(buffer)
                        if (count < 0) break
                        total += count
                        if (total > maxOutputBytes || total > Int.MAX_VALUE.toLong()) {
                            throw DecodeOutOfMemory()
                        }
                        output.write(buffer, 0, count)
                    }
                    output.flush()
                }
            }
            return ChannelByteSource.open(tempFile, deleteOnClose = true)
        } catch (t: Throwable) {
            tempFile.delete()
            throw t
        }
    }

    /**
     * Reconstructs [totalElements] signed 64-bit zigzag-encoded residuals stored across [planeCount]
     * length-prefixed XZ/LZMA2 byte planes (LSB plane 0 to MSB plane `planeCount - 1`) in
     * `[startOffset, endOffset)` of [data].
     *
     * Used by v2 streams and `emode == 0` byte-plane tracks in v4 and v5.
     *
     * @return Newly allocated 64-bit [ResidueBuffer] containing inverse-zigzag-decoded signed
     *   residuals; caller must close it.
     * @throws DecodeCancelled if [cancelled] is signaled.
     * @throws DecodeOutOfMemory if any plane inflates past `totalElements + 4096` bytes or buffer allocation fails.
     * @throws IllegalArgumentException if plane headers are truncated or out of range.
     */
    private fun inflateBytePlanesIntoResidue(
        data: ByteSource,
        startOffset: Int,
        endOffset: Int,
        planeCount: Int,
        totalElements: Int,
        cancelled: AtomicBoolean,
        cacheDir: File?,
    ): ResidueBuffer {
        val zigzag = ResidueBuffer.allocate(totalElements, compact = false, cacheDir = cacheDir)
        var succeeded = false
        try {
            var planePos = startOffset
            val ioBuf = ByteArray(64 * 1024)
            val chunkLongs = LongArray(8192)
            val maxPlaneBytes = totalElements.toLong() + 4096L
            for (plane in 0 until planeCount) {
                if (planePos + 4 > endOffset) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                val planeLength = requireSpan(endOffset, planePos + 4, u32(data, planePos))
                planePos += 4
                if (planeLength > 0) {
                    val shift = plane * 8
                    XZInputStream(data.openStream(planePos, planeLength), XZ_MEM_LIMIT_KIB).use { input ->
                        var totalRead = 0L
                        var elemIdx = 0
                        while (true) {
                            check(cancelled)
                            val count = input.read(ioBuf)
                            if (count < 0) break
                            totalRead += count
                            if (totalRead > maxPlaneBytes) throw DecodeOutOfMemory()
                            var consumed = 0
                            val totalTake = minOf(count, totalElements - elemIdx)
                            while (consumed < totalTake) {
                                val chunk = minOf(chunkLongs.size, totalTake - consumed)
                                if (plane == 0) {
                                    for (i in 0 until chunk) {
                                        chunkLongs[i] = (ioBuf[consumed + i].toLong() and 0xffL)
                                    }
                                } else {
                                    zigzag.getToLongs(elemIdx, chunkLongs, chunk, null)
                                    for (i in 0 until chunk) {
                                        chunkLongs[i] = chunkLongs[i] or ((ioBuf[consumed + i].toLong() and 0xffL) shl shift)
                                    }
                                }
                                zigzag.putLongs(elemIdx, chunkLongs, chunk)
                                elemIdx += chunk
                                consumed += chunk
                            }
                        }
                    }
                }
                planePos += planeLength
            }
            var idx = 0
            while (idx < totalElements) {
                check(cancelled)
                val chunk = minOf(chunkLongs.size, totalElements - idx)
                zigzag.getToLongs(idx, chunkLongs, chunk, null)
                for (i in 0 until chunk) {
                    val value = chunkLongs[i]
                    chunkLongs[i] = (value ushr 1) xor -(value and 1L)
                }
                zigzag.putLongs(idx, chunkLongs, chunk)
                idx += chunk
            }
            succeeded = true
            return zigzag
        } finally {
            if (!succeeded) zigzag.close()
        }
    }

    /**
     * Opens either a 64 KiB-buffered temporary `.pcm` file in [cacheDir] or an exact-sized in-memory
     * [ByteArrayOutputStream], passes it to [writeBlocks], and deletes any temp file on failure.
     *
     * @return Pair of `(pcmBytes, pcmFile)` where only one of the two is populated depending on [cacheDir].
     */
    private fun writePcmSink(
        cacheDir: File?,
        expectedPcmBytes: Long,
        writeBlocks: (OutputStream) -> Unit,
    ): Pair<ByteArray, File?> {
        if (cacheDir != null) {
            val outFile = File.createTempFile("zlaf-audio-", ".pcm", cacheDir)
            try {
                BufferedOutputStream(outFile.outputStream(), 65536).use { out ->
                    writeBlocks(out)
                    out.flush()
                }
                return ByteArray(0) to outFile
            } catch (t: Throwable) {
                outFile.delete()
                throw t
            }
        } else {
            val exactBytes = Math.toIntExact(expectedPcmBytes)
            val out = ByteArrayOutputStream(exactBytes.coerceAtLeast(0))
            writeBlocks(out)
            return out.toByteArray() to null
        }
    }

    /**
     * Runs [size] indexed tasks dynamically across up to [maxWorkers] threads (caller + helpers),
     * avoiding Android ForkJoinPool.commonPool() boot-time core-count pinning, supporting any core/thread
     * count (1..128+), and naturally load-balancing heterogeneous big.LITTLE / Prime+Mid+Little cores.
     */
    private fun parallelFor(
        size: Int,
        maxWorkers: Int = HardwareCapabilities.snapshot().usableLogicalCores,
        threadPriorityDelta: Int = 0,
        action: (Int) -> Unit,
    ) {
        if (size <= 0) return
        val workers = minOf(size, maxWorkers.coerceAtLeast(1))
        if (workers <= 1) {
            for (index in 0 until size) action(index)
            return
        }
        val nextIndex = AtomicInteger(0)
        val firstError = AtomicReference<Throwable?>(null)

        fun drain() {
            if (threadPriorityDelta != 0) {
                runCatching {
                    Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + threadPriorityDelta)
                }
            }
            while (firstError.get() == null) {
                val i = nextIndex.getAndIncrement()
                if (i >= size) break
                try {
                    action(i)
                } catch (t: Throwable) {
                    firstError.compareAndSet(null, t)
                    break
                }
            }
        }

        val helpers = Array(workers - 1) { idx ->
            Thread({ drain() }, "ZlafPar-$idx").apply {
                isDaemon = true
                start()
            }
        }
        try {
            while (firstError.get() == null) {
                val i = nextIndex.getAndIncrement()
                if (i >= size) break
                action(i)
            }
        } catch (t: Throwable) {
            firstError.compareAndSet(null, t)
        } finally {
            for (h in helpers) {
                runCatching { h.join() }
            }
        }
        firstError.get()?.let { throw it }
    }

    /** Builds the common metadata map shared by v1–v5 [DecodedAudio] results. */
    private fun baseMeta(version: Int, ch: Int, sw: Int, sr: Int, frames: Int, mode: String): Map<String, Any?> =
        mapOf(
            "version" to version,
            "channels" to ch,
            "sample_width" to sw,
            "sample_rate" to sr,
            "num_frames" to frames,
            "duration" to if (sr > 0) frames.toDouble() / sr else 0.0,
            "mode_label" to mode,
        )

    /**
     * Decodes a 7ZLAF v1 stream: raw interleaved PCM stored directly inside a single XZ/LZMA2
     * payload starting at byte offset 23.
     */
    private fun decodeV1(data: ByteSource, cancelled: AtomicBoolean, cacheDir: File?): DecodedAudio {
        check(cancelled)
        if (data.size < 23) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        val wantBytes = frames.toLong() * ch.toLong() * sw.toLong()
        val (pcm, pcmFile) = writePcmSink(cacheDir, wantBytes) { out ->
            XZInputStream(data.openStream(23, data.size - 23), XZ_MEM_LIMIT_KIB).use { input ->
                val buf = ByteArray(64 * 1024)
                var remaining = wantBytes
                while (remaining > 0L) {
                    check(cancelled)
                    val toRead = minOf(buf.size.toLong(), remaining).toInt()
                    val count = input.read(buf, 0, toRead)
                    if (count < 0) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                    out.write(buf, 0, count)
                    remaining -= count.toLong()
                }
            }
        }
        check(cancelled)
        return DecodedAudio(baseMeta(1, ch, sw, sr, frames, "v1 Raw LZMA2"), ch, sw, sr, frames, pcm, pcmFile)
    }

    /**
     * Decodes a 7ZLAF v2 stream: fixed-size blocks with XZ-compressed stereo modes and LPC
     * orders/shifts/coefficients followed by byte-plane XZ residuals and legacy stereo inverse.
     */
    private fun decodeV2(data: ByteSource, cancelled: AtomicBoolean, cacheDir: File?): DecodedAudio {
        check(cancelled)
        if (data.size < 32) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        val blockSize = u16(data, 22)
        val planeCount = u16(data, 24)
        if (blockSize <= 0 || planeCount > 8) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        var pos = 28
        val mlen = requireSpan(data.size, pos + 4, u32(data, pos))
        pos += 4
        val mraw = xzBytes(data, pos, mlen, cancelled)
        pos += mlen
        val fullBlocks = frames / blockSize
        val tail = frames % blockSize
        val blockCount = fullBlocks + if (tail > 0) 1 else 0
        val totalChannels = blockCount * ch
        if (mraw.size < blockCount + totalChannels * 2) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val stereoModes = mraw.copyOfRange(0, blockCount)
        var mp = blockCount
        val orders = IntArray(totalChannels) { mraw[mp + it].toInt() and 0xff }; mp += totalChannels
        val shifts = IntArray(totalChannels) { mraw[mp + it].toInt() and 0xff }; mp += totalChannels
        val coeffCount = shifts.indices.sumOf { orders[it] }
        if (mraw.size < mp + coeffCount * 2) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val scfs = IntArray(coeffCount) { i16(mraw, mp + it * 2) }
        val scfOffsets = IntArray(totalChannels)
        var cp = 0
        for (i in 0 until totalChannels) {
            if (shifts[i] >= 64) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            scfOffsets[i] = cp
            cp += orders[i]
        }

        val totalSamples = frames * ch
        val maxOrder = (orders.maxOrNull() ?: 0).coerceAtLeast(1)
        val (pcm, pcmFile) = inflateBytePlanesIntoResidue(
            data = data,
            startOffset = pos,
            endOffset = data.size,
            planeCount = planeCount,
            totalElements = totalSamples,
            cancelled = cancelled,
            cacheDir = cacheDir,
        ).use { zigzag ->
            val wantBytes = frames.toLong() * ch.toLong() * sw.toLong()
            writePcmSink(cacheDir, wantBytes) { out ->
                val scratch = ByteArray(blockSize * ch * sw)
                val blockChannels = Array(ch) { LongArray(blockSize) }
                val residualScratch = LongArray(blockSize)
                val revCoeffScratch = IntArray(maxOrder)
                val historyScratch = LongArray(maxOrder + blockSize)
                val blockInterleavedScratch = LongArray(blockSize * ch)
                for (b in 0 until blockCount) {
                    check(cancelled)
                    val len = if (b < fullBlocks) blockSize else tail
                    val baseFrame = b * blockSize
                    zigzag.getToLongs(baseFrame * ch, blockInterleavedScratch, len * ch, null)
                    for (c in 0 until ch) {
                        val idx = b * ch + c
                        val ord = orders[idx]
                        if (ord > len) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                        for (t in 0 until len) {
                            residualScratch[t] = blockInterleavedScratch[t * ch + c]
                        }
                        LpcDecoder.decodeLpcInto(
                            residual = residualScratch,
                            frameCount = len,
                            order = ord,
                            shift = shifts[idx],
                            scfs = scfs,
                            scfOffset = scfOffsets[idx],
                            cross = null,
                            reversedCoeffsScratch = revCoeffScratch,
                            historyScratch = historyScratch,
                            out = blockChannels[c],
                        )
                    }
                    if (ch == 2) {
                        val inv = StereoInverse.inverseLegacy(
                            blockChannels[0].copyOf(len),
                            blockChannels[1].copyOf(len),
                            stereoModes[b].toInt() and 0xff,
                        )
                        for (t in 0 until len) {
                            blockChannels[0][t] = inv[t][0]
                            blockChannels[1][t] = inv[t][1]
                        }
                    }
                    PcmCodec.writeInterleavedPcm(blockChannels, len, sw, scratch, 0)
                    out.write(scratch, 0, len * ch * sw)
                }
            }
        }
        check(cancelled)
        return DecodedAudio(baseMeta(2, ch, sw, sr, frames, "v2 LPC + ${planeCount}P LZMA2"), ch, sw, sr, frames, pcm, pcmFile)
    }

    /** Decodes a 7ZLAF v3 stream via [decodeLegacyRice]. */
    private fun decodeV3(data: ByteSource, cancelled: AtomicBoolean, cacheDir: File?): DecodedAudio =
        decodeLegacyRice(data, 3, cancelled, cacheDir)

    /** Decodes a 7ZLAF v4 stream via [decodeLegacyRice]. */
    private fun decodeV4(data: ByteSource, cancelled: AtomicBoolean, cacheDir: File?): DecodedAudio =
        decodeLegacyRice(data, 4, cancelled, cacheDir)

    /**
     * Decodes a 7ZLAF v3 or v4 stream containing 6 length-prefixed blobs: block/LPC/cross-channel
     * metadata, Rice `k` deltas, warmup samples, quotients (or v4 `emode == 0` byte planes),
     * LEB128 escapes, and raw/XZ Rice remainders.
     *
     * For v4 streams, additionally applies multi-mode LMS residual decoding (`lmodes` 1..3),
     * cross-channel FIR prediction on channel 1, and v4/v5 stereo inverse decorrelation.
     *
     * @param version Container format version (`3` or `4`).
     * @throws DecodeCancelled if [cancelled] is set.
     * @throws DecodeOutOfMemory if blob inflation or buffer allocation exceeds limits.
     * @throws IllegalArgumentException if header fields, metadata lengths, or stream blobs are corrupt.
     */
    private fun decodeLegacyRice(data: ByteSource, version: Int, cancelled: AtomicBoolean, cacheDir: File?): DecodedAudio {
        check(cancelled)
        val minHdr = if (version == 3) 54 else 56
        if (data.size < minHdr) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        val nBlksLong = u32(data, 22)
        val psz = u16(data, 26)
        if (nBlksLong <= 0L || nBlksLong > (frames.toLong() + 1L) || psz <= 0) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val nBlks = nBlksLong.toInt()
        val emode = if (version == 4) u8(data, 28) else 2
        val crad = if (version == 4) u8(data, 29) else 0
        val lmsTaps = if (version == 4) u8(data, 30) else 0
        val flags = if (version == 4) u8(data, 31) else 0
        var pos = if (version == 3) 30 else 32
        val blobOffsets = IntArray(6)
        val blobLengths = IntArray(6)
        for (i in 0 until 6) {
            if (pos + 4 > data.size) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            val len = requireSpan(data.size, pos + 4, u32(data, pos))
            pos += 4
            blobOffsets[i] = pos
            blobLengths[i] = len
            pos += len
        }
        fun inflateSmallBlob(idx: Int): ByteArray =
            if (blobLengths[idx] == 0) ByteArray(0) else xzBytes(data, blobOffsets[idx], blobLengths[idx], cancelled)

        val meta = inflateSmallBlob(0)
        val tch = nBlks * ch
        val minMetaHdr = nBlks * 2 + nBlks + (if (version == 3) nBlks * 2 else 0) + tch * 2
        if (meta.size < minMetaHdr) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        var mp = 0
        val blens = IntArray(nBlks) { u16(meta, mp + it * 2) }; mp += nBlks * 2
        if (blens.sumOf { it.toLong() } != frames.toLong() || blens.any { it <= 0 }) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val smodes = IntArray(nBlks) { u8(meta, mp + it) }; mp += nBlks
        val sscales = if (version == 3) IntArray(nBlks) { i16(meta, mp + it * 2) }.also { mp += nBlks * 2 } else IntArray(nBlks)
        val od = IntArray(tch) { u8(meta, mp + it) }; mp += tch
        for (b in 0 until nBlks) for (c in 0 until ch) {
            if (od[b * ch + c] > blens[b]) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val channelFlags = IntArray(tch) { u8(meta, mp + it) }.also { mp += tch }
        val coeffCount = od.sum()
        val ctaps = if (crad > 0) 2 * crad + 1 else 0
        val hc = IntArray(tch) { if (version == 4) (channelFlags[it] ushr 4) and 1 else 0 }
        val lmodes = IntArray(tch) { if (version == 4) (channelFlags[it] ushr 5) and 3 else 0 }
        val shifts = IntArray(tch) { if (version == 4) channelFlags[it] and 0x0f else channelFlags[it] }
        if (shifts.any { it >= 64 }) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val ccCount = hc.sum() * ctaps
        if (meta.size < mp + coeffCount * 2 + ccCount * 2) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val scfs = IntArray(coeffCount) { i16(meta, mp + it * 2) }; mp += coeffCount * 2
        val ccfs = IntArray(ccCount) { i16(meta, mp + it * 2) }
        val ccfOffsets = IntArray(tch)
        var ccPos = 0
        for (i in hc.indices) {
            if (hc[i] != 0) {
                ccfOffsets[i] = ccPos
                ccPos += ctaps
            }
        }

        val warm = inflateSmallBlob(2)
        val warmElem = if (sw <= 3) 4 else 8
        if (warm.size < coeffCount * warmElem) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val warmFrames = if (sw <= 3) {
            LongArray(coeffCount) { i -> i32(warm, i * 4).toLong() }
        } else {
            LongArray(coeffCount) { i -> u64(warm, i * 8) }
        }

        val totalResiduals = frames * ch - coeffCount
        val residue = if (version == 4 && emode == 0) {
            if (flags > 8) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            inflateBytePlanesIntoResidue(
                data = data,
                startOffset = blobOffsets[3],
                endOffset = blobOffsets[3] + blobLengths[3],
                planeCount = flags,
                totalElements = totalResiduals,
                cancelled = cancelled,
                cacheDir = cacheDir,
            )
        } else {
            val hw = HardwareCapabilities.snapshot()
            val allK = RiceK.decodeKDelta(inflateSmallBlob(1))
            val remCompressed = if (version == 3) u8(data, 28) != 0 else (flags and 1) != 0
            val sources = arrayOfNulls<ByteSource>(3)
            try {
                if (!remCompressed) {
                    sources[2] = SubByteSource(data, blobOffsets[5], blobLengths[5])
                }
                val xzBlobs = ArrayList<Int>(3)
                if (blobLengths[3] > 0) xzBlobs += 3 else sources[0] = ArrayByteSource(ByteArray(0))
                if (blobLengths[4] > 0) xzBlobs += 4 else sources[1] = ArrayByteSource(ByteArray(0))
                if (remCompressed) {
                    if (blobLengths[5] > 0) xzBlobs += 5 else sources[2] = ArrayByteSource(ByteArray(0))
                }
                if (xzBlobs.isNotEmpty()) {
                    val dicts = LongArray(xzBlobs.size) { k ->
                        val bIdx = xzBlobs[k]
                        HardwareCapabilities.peekXzDictionaryBytes(
                            readByte = { rel -> u8(data, blobOffsets[bIdx] + rel) },
                            availableLength = blobLengths[bIdx],
                        )
                    }
                    val xzWorkers = hw.xzInflationWorkers(xzBlobs.size, dicts)
                    parallelFor(xzBlobs.size, maxWorkers = xzWorkers) { k ->
                        val bIdx = xzBlobs[k]
                        sources[bIdx - 3] = xzToByteSource(data, blobOffsets[bIdx], blobLengths[bIdx], cancelled, cacheDir)
                    }
                }
                unpackResidues(
                    qMain = sources[0]!!,
                    qEsc = sources[1]!!,
                    rem = sources[2]!!,
                    emode = emode,
                    allK = allK,
                    blens = blens,
                    orders = od,
                    ch = ch,
                    psz = psz,
                    channelMajor = false,
                    compact = sw <= 3,
                    cacheDir = cacheDir,
                    hw = hw,
                )
            } finally {
                sources.forEach { it?.close() }
            }
        }

        val (pcm, pcmFile) = residue.use { resBuf ->
            val residueOffsets = IntArray(tch)
            var residuePos = 0
            for (b in 0 until nBlks) {
                for (c in 0 until ch) {
                    val idx = b * ch + c
                    residueOffsets[idx] = residuePos
                    residuePos += blens[b] - od[idx]
                }
            }

            if (version == 4) {
                val shiftsByMode = intArrayOf(0, 11, 9, 7)
                for (mode in 1..3) {
                    check(cancelled)
                    val indexes = lmodes.indices.filter { lmodes[it] == mode }
                    if (indexes.isEmpty()) continue
                    val maxLength = indexes.maxOf { idx -> blens[idx / ch] - od[idx] }
                    val matrix = Array(maxLength) { LongArray(indexes.size) }
                    val colBuf = LongArray(maxLength)
                    val intScratch = IntArray(maxLength)
                    for (column in indexes.indices) {
                        val idx = indexes[column]
                        val start = residueOffsets[idx]
                        val len = blens[idx / ch] - od[idx]
                        resBuf.getToLongs(start, colBuf, len, intScratch)
                        for (t in 0 until len) matrix[t][column] = colBuf[t]
                    }
                    val decoded = LmsDecoder.lmsDecodeStage(matrix, lmsTaps, shiftsByMode[mode])
                    for (column in indexes.indices) {
                        val idx = indexes[column]
                        val start = residueOffsets[idx]
                        val len = blens[idx / ch] - od[idx]
                        for (t in 0 until len) colBuf[t] = decoded[t][column]
                        resBuf.putLongs(start, colBuf, len)
                    }
                }
            }

            val maxBlk = blens.maxOrNull() ?: 0
            val maxOrder = (od.maxOrNull() ?: 0).coerceAtLeast(1)
            val wantBytes = frames.toLong() * ch.toLong() * sw.toLong()
            writePcmSink(cacheDir, wantBytes) { out ->
                val scratch = ByteArray(maxBlk * ch * sw)
                val blockChannels = Array(ch) { LongArray(maxBlk) }
                val residualScratch = LongArray(maxBlk)
                val intReadScratch = IntArray(maxBlk)
                val crossScratch = LongArray(maxBlk)
                val revCoeffScratch = IntArray(maxOrder)
                val historyScratch = LongArray(maxOrder + maxBlk)
                var warmPos = 0
                var coeffPos = 0
                for (b in 0 until nBlks) {
                    check(cancelled)
                    val len = blens[b]
                    for (c in 0 until ch) {
                        val idx = b * ch + c
                        val order = od[idx]
                        val scfOff = coeffPos
                        coeffPos += order
                        for (t in 0 until order) residualScratch[t] = warmFrames[warmPos++]
                        val nRes = len - order
                        if (nRes > 0) {
                            resBuf.getToLongs(residueOffsets[idx], crossScratch, nRes, intReadScratch)
                            crossScratch.copyInto(residualScratch, order, 0, nRes)
                        }
                        val cross = if (version == 4 && c == 1 && hc[idx] != 0) {
                            val ccfOff = ccfOffsets[idx]
                            for (t in 0 until len) {
                                var sum = 0L
                                for (tap in 0 until ctaps) {
                                    val source = t - crad + tap
                                    if (source in 0 until len) {
                                        sum += ccfs[ccfOff + tap].toLong() * blockChannels[0][source]
                                    }
                                }
                                crossScratch[t] = sum
                            }
                            crossScratch
                        } else {
                            null
                        }
                        LpcDecoder.decodeLpcInto(
                            residual = residualScratch,
                            frameCount = len,
                            order = order,
                            shift = shifts[idx],
                            scfs = scfs,
                            scfOffset = scfOff,
                            cross = cross,
                            reversedCoeffsScratch = revCoeffScratch,
                            historyScratch = historyScratch,
                            out = blockChannels[c],
                        )
                    }
                    if (ch == 2) {
                        val c0 = blockChannels[0].copyOf(len)
                        val c1 = blockChannels[1].copyOf(len)
                        val inverse = if (version == 4) {
                            StereoInverse.inverseV45(c0, c1, smodes[b])
                        } else {
                            StereoInverse.inverseLegacy(c0, c1, smodes[b], sscales[b])
                        }
                        for (t in 0 until len) {
                            blockChannels[0][t] = inverse[t][0]
                            blockChannels[1][t] = inverse[t][1]
                        }
                    }
                    PcmCodec.writeInterleavedPcm(blockChannels, len, sw, scratch, 0)
                    out.write(scratch, 0, len * ch * sw)
                }
            }
        }
        check(cancelled)
        return DecodedAudio(baseMeta(version, ch, sw, sr, frames, "v$version Rice/LPC"), ch, sw, sr, frames, pcm, pcmFile)
    }

    /**
     * Counts Golomb-Rice escape sentinel values in [qMain] across sample indices `[sampleStart, sampleEnd)`.
     *
     * Used during tiled parallel Rice unpacking to locate each tile's starting offset in the
     * LEB128-encoded escape stream (`qEsc`). Escape sentinels depend on [emode]: `15` for 4-bit
     * nibbles (`emode == 1`), `3` for 2-bit crumbs (`emode == 3`), and `255` for 8-bit bytes (otherwise).
     *
     * @param qMain Packed quotient byte stream.
     * @param emode Quotient packing mode (`1` = 4-bit nibbles, `3` = 2-bit crumbs, else 8-bit bytes).
     * @param sampleStart Inclusive start sample index.
     * @param sampleEnd Exclusive end sample index.
     * @return Number of escape sentinels in the requested range, or `0` if empty.
     * @throws IllegalArgumentException if [qMain] is truncated within the scanned range.
     */
    private fun countEscapesInRange(
        qMain: ByteSource,
        emode: Int,
        sampleStart: Int,
        sampleEnd: Int,
    ): Int {
        if (sampleStart >= sampleEnd) return 0
        val win = ByteSourceWindow(qMain, 65536)
        var count = 0
        when (emode) {
            1 -> {
                var s = sampleStart
                if ((s and 1) != 0) {
                    val b = win.byteAt(s ushr 1)
                    if (((b ushr 4) and 0x0f) == 15) count++
                    s++
                }
                val alignedEnd = sampleEnd and -2
                var bytePos = s ushr 1
                val byteEnd = alignedEnd ushr 1
                while (bytePos < byteEnd) {
                    val chunkBytes = minOf(65536, byteEnd - bytePos)
                    val base = win.ensureSpan(bytePos, chunkBytes)
                    val buf = win.buf
                    for (i in 0 until chunkBytes) {
                        val b = buf[base + i].toInt() and 0xff
                        if ((b and 0x0f) == 15) count++
                        if ((b ushr 4) == 15) count++
                    }
                    bytePos += chunkBytes
                }
                if (alignedEnd < sampleEnd) {
                    val b = win.byteAt(alignedEnd ushr 1)
                    if ((b and 0x0f) == 15) count++
                }
            }
            3 -> {
                var s = sampleStart
                while (s < sampleEnd && (s and 3) != 0) {
                    val b = win.byteAt(s ushr 2)
                    if (((b ushr ((s and 3) shl 1)) and 3) == 3) count++
                    s++
                }
                val alignedEnd = sampleStart + ((sampleEnd - s) and -4)
                val fullEnd = if (s <= sampleEnd) (sampleEnd and -4) else s
                var bytePos = s ushr 2
                val byteEnd = fullEnd ushr 2
                while (bytePos < byteEnd) {
                    val chunkBytes = minOf(65536, byteEnd - bytePos)
                    val base = win.ensureSpan(bytePos, chunkBytes)
                    val buf = win.buf
                    for (i in 0 until chunkBytes) {
                        val b = buf[base + i].toInt() and 0xff
                        if ((b and 3) == 3) count++
                        if (((b ushr 2) and 3) == 3) count++
                        if (((b ushr 4) and 3) == 3) count++
                        if ((b ushr 6) == 3) count++
                    }
                    bytePos += chunkBytes
                }
                @Suppress("UNUSED_VARIABLE")
                val ignored = alignedEnd
                s = maxOf(s, fullEnd)
                while (s < sampleEnd) {
                    val b = win.byteAt(s ushr 2)
                    if (((b ushr ((s and 3) shl 1)) and 3) == 3) count++
                    s++
                }
            }
            else -> {
                var bytePos = sampleStart
                while (bytePos < sampleEnd) {
                    val chunkBytes = minOf(65536, sampleEnd - bytePos)
                    val base = win.ensureSpan(bytePos, chunkBytes)
                    val buf = win.buf
                    for (i in 0 until chunkBytes) {
                        if ((buf[base + i].toInt() and 0xff) == 255) count++
                    }
                    bytePos += chunkBytes
                }
            }
        }
        return count
    }

    /**
     * Unpacks Golomb-Rice + zigzag encoded prediction residuals in parallel tiles into a [ResidueBuffer].
     *
     * Partitions are grouped into tiles according to [HardwareSnapshot.riceUnpackPlan]. For each tile,
     * quotient and bit-packed remainder byte offsets are computed analytically from [blens], [orders],
     * [psz], and [allK], escape counts are tallied in parallel via [countEscapesInRange], and LEB128 escape
     * boundaries are scanned sequentially before workers decode all tiles concurrently.
     *
     * @param qMain Packed quotient stream (2-bit, 4-bit, or 8-bit depending on [emode]).
     * @param qEsc Unsigned LEB128 overflow quotients for each escape sentinel in [qMain].
     * @param rem Bit-packed (or byte/word-aligned for `k == 8` / `16`) Rice remainder stream.
     * @param emode Quotient packing mode (`1` = 4-bit, `3` = 2-bit, else 8-bit).
     * @param allK Decoded Rice parameter `k` (`0..32`) per partition.
     * @param blens Frame length of each audio block.
     * @param orders LPC warmup order per `(block, channel)` entry (`orders[b * ch + c]`).
     * @param ch Channel count.
     * @param psz Maximum number of residual samples per Rice partition (must be positive).
     * @param channelMajor `true` for v5 channel-major partition order; `false` for v3/v4 block-major order.
     * @param compact When `true`, stores unpacked residuals as 32-bit `Int`s (`sampleWidth <= 3`); otherwise 64-bit `Long`s.
     * @param cacheDir Optional directory for spilling the [ResidueBuffer] to a temporary file when exceeding heap allowance.
     * @param hw Hardware capability snapshot governing worker and tile counts.
     * @return Newly allocated [ResidueBuffer] holding signed residuals; caller must close it.
     * @throws IllegalArgumentException if partition metadata, Rice `k` values, or stream lengths are corrupt/truncated.
     * @throws ArithmeticException if a compact residual overflows 32-bit signed range.
     */
    private fun unpackResidues(
        qMain: ByteSource,
        qEsc: ByteSource,
        rem: ByteSource,
        emode: Int,
        allK: IntArray,
        blens: IntArray,
        orders: IntArray,
        ch: Int,
        psz: Int,
        channelMajor: Boolean = false,
        compact: Boolean = false,
        cacheDir: File? = null,
        hw: HardwareSnapshot = HardwareCapabilities.snapshot(),
    ): ResidueBuffer {
        if (psz <= 0) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        var totalParts = 0
        var residueCount = 0
        if (channelMajor) {
            for (c in 0 until ch) for (b in blens.indices) {
                val remain = blens[b] - orders[b * ch + c]
                if (remain > 0) {
                    totalParts += (remain + psz - 1) / psz
                    residueCount += remain
                }
            }
        } else {
            for (b in blens.indices) for (c in 0 until ch) {
                val remain = blens[b] - orders[b * ch + c]
                if (remain > 0) {
                    totalParts += (remain + psz - 1) / psz
                    residueCount += remain
                }
            }
        }
        if (allK.size < totalParts) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val partLengths = IntArray(totalParts)
        var pWrite = 0
        if (channelMajor) {
            for (c in 0 until ch) for (b in blens.indices) {
                val remain = blens[b] - orders[b * ch + c]
                if (remain > 0) {
                    val full = remain / psz
                    for (f in 0 until full) partLengths[pWrite++] = psz
                    val tail = remain % psz
                    if (tail != 0) partLengths[pWrite++] = tail
                }
            }
        } else {
            for (b in blens.indices) for (c in 0 until ch) {
                val remain = blens[b] - orders[b * ch + c]
                if (remain > 0) {
                    val full = remain / psz
                    for (f in 0 until full) partLengths[pWrite++] = psz
                    val tail = remain % psz
                    if (tail != 0) partLengths[pWrite++] = tail
                }
            }
        }

        val minQBytes = when (emode) {
            3 -> (residueCount + 3) / 4
            1 -> (residueCount + 1) / 2
            else -> residueCount
        }
        if (qMain.size < minQBytes) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        if (totalParts == 0 || residueCount == 0) {
            return ResidueBuffer.allocate(0, compact = compact, cacheDir = cacheDir)
        }

        val (riceWorkers, numTiles) = hw.riceUnpackPlan(totalParts)
        val tilePartStart = IntArray(numTiles)
        val tilePartEnd = IntArray(numTiles)
        val tileQStart = IntArray(numTiles)
        val tileQEnd = IntArray(numTiles)
        val tileRemStart = LongArray(numTiles)
        val tileResStart = IntArray(numTiles)

        var qCursor = 0
        var remCursor = 0L
        var resCursor = 0
        for (t in 0 until numTiles) {
            val pStart = ((t.toLong() * totalParts.toLong()) / numTiles.toLong()).toInt()
            val pEnd = (((t + 1).toLong() * totalParts.toLong()) / numTiles.toLong()).toInt()
            tilePartStart[t] = pStart
            tilePartEnd[t] = pEnd
            tileQStart[t] = qCursor
            tileRemStart[t] = remCursor
            tileResStart[t] = resCursor
            for (i in pStart until pEnd) {
                val len = partLengths[i]
                val k = allK[i]
                if (k !in 0..32) throw IllegalArgumentException("Corrupt Rice k parameter: $k")
                qCursor += len
                resCursor += len
                remCursor += when (k) {
                    0 -> 0L
                    8 -> len.toLong()
                    16 -> len.toLong() * 2L
                    else -> (len.toLong() * k.toLong() + 7L) ushr 3
                }
            }
            tileQEnd[t] = qCursor
        }
        if (remCursor > rem.size.toLong()) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }

        val tileEscCounts = IntArray(numTiles)
        parallelFor(numTiles, maxWorkers = riceWorkers) { t ->
            tileEscCounts[t] = countEscapesInRange(qMain, emode, tileQStart[t], tileQEnd[t])
        }

        val tileEscByteStart = IntArray(numTiles)
        run {
            val escScanWin = ByteSourceWindow(qEsc, 65536)
            val qEscSize = qEsc.size
            var escPos = 0
            for (t in 0 until numTiles) {
                tileEscByteStart[t] = escPos
                var remainingEscapes = tileEscCounts[t]
                while (remainingEscapes > 0) {
                    var shift = 0
                    while (true) {
                        if (escPos >= qEscSize) throw IllegalArgumentException("Truncated LEB128 data")
                        val b = escScanWin.byteAt(escPos++, "Truncated LEB128 data")
                        if ((b and 0x80) == 0) break
                        shift += 7
                        if (shift >= 64) throw IllegalArgumentException("LEB128 value exceeds 64 bits")
                    }
                    remainingEscapes--
                }
            }
        }

        val escapeValue = if (emode == 3) 3 else if (emode == 1) 15 else 255
        val ecap = escapeValue.toLong()
        val residues = ResidueBuffer.allocate(
            count = residueCount,
            compact = compact,
            cacheDir = cacheDir,
            inMemoryAllowanceBytes = hw.inMemoryResidueAllowanceBytes(0L),
        )
        var succeeded = false
        try {
            class RiceTileScratch {
                val qWin = ByteSourceWindow(qMain, 65536)
                val escWin = ByteSourceWindow(qEsc, 65536)
                val remWin = ByteSourceWindow(rem, 65536)
                val outInts = if (compact) IntArray(8192) else null
                val outLongs = if (compact) null else LongArray(8192)
            }
            val tlScratch = ThreadLocal.withInitial { RiceTileScratch() }

            parallelFor(numTiles, maxWorkers = riceWorkers) { t ->
                val pStart = tilePartStart[t]
                val pEnd = tilePartEnd[t]
                if (pStart >= pEnd) return@parallelFor

                val scratch = tlScratch.get()!!
                val qWin = scratch.qWin
                val escWin = scratch.escWin
                val remWin = scratch.remWin
                val flushCap = 8192
                val outInts = scratch.outInts
                val outLongs = scratch.outLongs
                var outCount = 0
                var flushResStart = tileResStart[t]

                var qp = tileQStart[t]
                var rp = tileRemStart[t].toInt()
                var ep = tileEscByteStart[t]

                for (i in pStart until pEnd) {
                    val len = partLengths[i]
                    val k = allK[i]
                    val qFirstByte = when (emode) {
                        3 -> qp ushr 2
                        1 -> qp ushr 1
                        else -> qp
                    }
                    val qLastByte = when (emode) {
                        3 -> (qp + len - 1) ushr 2
                        1 -> (qp + len - 1) ushr 1
                        else -> qp + len - 1
                    }
                    qWin.ensureSpan(qFirstByte, qLastByte - qFirstByte + 1)
                    val qBuf = qWin.buf
                    val qWinStart = qWin.windowStart

                    val nb = when (k) {
                        0 -> 0
                        8 -> len
                        16 -> len shl 1
                        else -> ((len.toLong() * k.toLong() + 7L) ushr 3).toInt()
                    }
                    val rBase = if (nb > 0) remWin.ensureSpan(rp, nb) else 0
                    val rBuf = remWin.buf

                    var bitbuf = 0L
                    var bitcnt = 0
                    var bpos = 0
                    val mask = if (k == 0) 0L else (1L shl k) - 1L

                    for (s in 0 until len) {
                        val qIndex = qp++
                        var q = when (emode) {
                            1 -> {
                                val b = qBuf[(qIndex ushr 1) - qWinStart].toInt() and 0xff
                                (if ((qIndex and 1) == 0) (b and 15) else (b ushr 4)).toLong()
                            }
                            3 -> {
                                val b = qBuf[(qIndex ushr 2) - qWinStart].toInt() and 0xff
                                ((b ushr ((qIndex and 3) shl 1)) and 3).toLong()
                            }
                            else -> (qBuf[qIndex - qWinStart].toInt() and 0xff).toLong()
                        }
                        if (q == ecap) {
                            var escVal = 0L
                            var shift = 0
                            while (true) {
                                val b = escWin.byteAt(ep++, "Truncated LEB128 data")
                                escVal = escVal or ((b and 0x7f).toLong() shl shift)
                                if ((b and 0x80) == 0) break
                                shift += 7
                            }
                            q += escVal
                        }
                        val remValue = when (k) {
                            0 -> 0L
                            8 -> rBuf[rBase + s].toLong() and 0xffL
                            16 -> {
                                val off = rBase + (s shl 1)
                                ((rBuf[off].toInt() and 0xff) or ((rBuf[off + 1].toInt() and 0xff) shl 8)).toLong()
                            }
                            else -> {
                                while (bitcnt < k && bpos < nb) {
                                    bitbuf = bitbuf or ((rBuf[rBase + bpos++].toLong() and 0xffL) shl bitcnt)
                                    bitcnt += 8
                                }
                                val v = bitbuf and mask
                                bitbuf = bitbuf ushr k
                                bitcnt -= k
                                v
                            }
                        }
                        val zz = if (k == 0) q else (q shl k) or remValue
                        val value = (zz ushr 1) xor -(zz and 1L)
                        if (outInts != null) {
                            outInts[outCount++] = Math.toIntExact(value)
                        } else {
                            outLongs!![outCount++] = value
                        }
                        if (outCount == flushCap) {
                            if (outInts != null) {
                                residues.putInts(flushResStart, outInts, flushCap)
                            } else {
                                residues.putLongs(flushResStart, outLongs!!, flushCap)
                            }
                            flushResStart += flushCap
                            outCount = 0
                        }
                    }
                    rp += nb
                }
                if (outCount > 0) {
                    if (outInts != null) {
                        residues.putInts(flushResStart, outInts, outCount)
                    } else {
                        residues.putLongs(flushResStart, outLongs!!, outCount)
                    }
                }
            }
            succeeded = true
            return residues
        } finally {
            if (!succeeded) residues.close()
        }
    }

    /** Reads a little-endian signed 32-bit integer from [data] starting at [pos]. */
    private fun i32(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8) or
            ((data[pos + 2].toInt() and 0xff) shl 16) or ((data[pos + 3].toInt() and 0xff) shl 24)

    /**
     * Reusable per-worker scratch workspace for fused v5 block reconstruction (LMS, LPC, cross-channel
     * prediction, stereo inverse, and interleaved PCM packing) to avoid per-block heap allocations.
     */
    private class FusedV5Workspace(
        ch: Int,
        maxBlk: Int,
        maxOrder: Int,
        crad: Int,
        compact: Boolean,
        batchPcmBytes: Int,
    ) {
        val block = Array(ch) { LongArray(maxBlk) }
        val res = LongArray(maxBlk)
        val intReadScratch = if (compact) IntArray(maxBlk) else null
        val c0Pad = if (crad > 0) LongArray(maxBlk + 2 * crad + 4) else null
        val lmsScratch = LmsScratch(maxBlk)
        val revCoeffs = IntArray(maxOrder.coerceAtLeast(1))
        val batchPcm = if (batchPcmBytes > 0) ByteArray(batchPcmBytes) else ByteArray(0)
    }

    /**
     * Mutable sliding-window and cursor state preserved across incremental [streamUnpackPartitions]
     * invocations during pipelined v5 progressive decoding.
     *
     * @property compact Whether residuals are buffered as 32-bit `Int`s (`true`) or 64-bit `Long`s (`false`).
     */
    private class StreamRiceState(
        qMain: ByteSource,
        qEsc: ByteSource,
        rem: ByteSource,
        val compact: Boolean,
    ) {
        val qWin = ByteSourceWindow(qMain, 65536)
        val escWin = ByteSourceWindow(qEsc, 65536)
        val remWin = ByteSourceWindow(rem, 65536)
        val qEscSize = qEsc.size
        val outInts = if (compact) IntArray(8192) else null
        val outLongs = if (compact) null else LongArray(8192)
        var qp = 0
        var rp = 0
        var ep = 0
        var zi = 0
    }

    /**
     * Sequentially unpacks Golomb-Rice partitions `[pStart, pEnd)` into [residues] using incremental
     * cursors in [state], allowing unpacking to run concurrently behind [ProgressiveXzByteSource]
     * inflation of `qMain` and `rem`.
     *
     * @param partLengths Residual sample count of each partition.
     * @param allK Rice parameter `k` (`0..32`) per partition.
     * @param pStart Inclusive starting partition index.
     * @param pEnd Exclusive ending partition index.
     * @param emode Quotient packing mode (`1` = 4-bit, `3` = 2-bit, else 8-bit).
     * @param state Cursor and window state updated in place on return.
     * @param residues Destination buffer receiving unpacked signed residuals.
     * @param cancelled Cooperative cancellation flag checked periodically.
     * @throws DecodeCancelled if [cancelled] is set.
     * @throws IllegalArgumentException if LEB128 escape data is truncated or overflows 64 bits.
     */
    private fun streamUnpackPartitions(
        partLengths: IntArray,
        allK: IntArray,
        pStart: Int,
        pEnd: Int,
        emode: Int,
        state: StreamRiceState,
        residues: ResidueBuffer,
        cancelled: AtomicBoolean,
    ) {
        if (pStart >= pEnd) return
        val ecap = (if (emode == 3) 3 else if (emode == 1) 15 else 255).toLong()
        val flushCap = 8192
        val outInts = state.outInts
        val outLongs = state.outLongs
        val qWin = state.qWin
        val escWin = state.escWin
        val remWin = state.remWin
        val qEscSize = state.qEscSize

        var outCount = 0
        var flushResStart = state.zi
        var qp = state.qp
        var rp = state.rp
        var ep = state.ep

        for (i in pStart until pEnd) {
            if ((i and 255) == 0) check(cancelled)
            val len = partLengths[i]
            val k = allK[i]
            val qFirstByte = when (emode) {
                3 -> qp ushr 2
                1 -> qp ushr 1
                else -> qp
            }
            val qLastByte = when (emode) {
                3 -> (qp + len - 1) ushr 2
                1 -> (qp + len - 1) ushr 1
                else -> qp + len - 1
            }
            qWin.ensureSpan(qFirstByte, qLastByte - qFirstByte + 1)
            val qBuf = qWin.buf
            val qWinStart = qWin.windowStart

            val nb = when (k) {
                0 -> 0
                8 -> len
                16 -> len shl 1
                else -> ((len.toLong() * k.toLong() + 7L) ushr 3).toInt()
            }
            val rBase = if (nb > 0) remWin.ensureSpan(rp, nb) else 0
            val rBuf = remWin.buf

            var bitbuf = 0L
            var bitcnt = 0
            var bpos = 0
            val mask = if (k == 0) 0L else (1L shl k) - 1L

            for (s in 0 until len) {
                val qIndex = qp++
                var q = when (emode) {
                    1 -> {
                        val b = qBuf[(qIndex ushr 1) - qWinStart].toInt() and 0xff
                        (if ((qIndex and 1) == 0) (b and 15) else (b ushr 4)).toLong()
                    }
                    3 -> {
                        val b = qBuf[(qIndex ushr 2) - qWinStart].toInt() and 0xff
                        ((b ushr ((qIndex and 3) shl 1)) and 3).toLong()
                    }
                    else -> (qBuf[qIndex - qWinStart].toInt() and 0xff).toLong()
                }
                if (q == ecap) {
                    var escVal = 0L
                    var shift = 0
                    while (true) {
                        if (ep >= qEscSize) throw IllegalArgumentException("Truncated LEB128 data")
                        val b = escWin.byteAt(ep++, "Truncated LEB128 data")
                        escVal = escVal or ((b and 0x7f).toLong() shl shift)
                        if ((b and 0x80) == 0) break
                        shift += 7
                        if (shift >= 64) throw IllegalArgumentException("LEB128 value exceeds 64 bits")
                    }
                    q += escVal
                }
                val remValue = when (k) {
                    0 -> 0L
                    8 -> rBuf[rBase + s].toLong() and 0xffL
                    16 -> {
                        val off = rBase + (s shl 1)
                        ((rBuf[off].toInt() and 0xff) or ((rBuf[off + 1].toInt() and 0xff) shl 8)).toLong()
                    }
                    else -> {
                        while (bitcnt < k && bpos < nb) {
                            bitbuf = bitbuf or ((rBuf[rBase + bpos++].toLong() and 0xffL) shl bitcnt)
                            bitcnt += 8
                        }
                        val v = bitbuf and mask
                        bitbuf = bitbuf ushr k
                        bitcnt -= k
                        v
                    }
                }
                val zz = if (k == 0) q else (q shl k) or remValue
                val value = (zz ushr 1) xor -(zz and 1L)
                if (outInts != null) {
                    outInts[outCount++] = Math.toIntExact(value)
                } else {
                    outLongs!![outCount++] = value
                }
                if (outCount == flushCap) {
                    if (outInts != null) {
                        residues.putInts(flushResStart, outInts, flushCap)
                    } else {
                        residues.putLongs(flushResStart, outLongs!!, flushCap)
                    }
                    flushResStart += flushCap
                    outCount = 0
                }
            }
            rp += nb
        }
        if (outCount > 0) {
            if (outInts != null) {
                residues.putInts(flushResStart, outInts, outCount)
            } else {
                residues.putLongs(flushResStart, outLongs!!, outCount)
            }
            flushResStart += outCount
        }
        state.qp = qp
        state.rp = rp
        state.ep = ep
        state.zi = flushResStart
    }

    /**
     * Decodes a 7ZLAF v5 single-track stream (`>= 64`-byte header with flat JSON tags, optional
     * `7ZART` artwork, and 6 XZ/raw blobs using channel-major Golomb-Rice or byte-plane residuals,
     * 0–7 single/dual-stage LMS modes, cross-channel FIR prediction, fused LPC, and stereo inverse).
     *
     * Supports three execution modes:
     * 1. **Pipelined progressive mode** ([progressive] `&& cacheDir != null && emode != 0` with
     *    multiple batches): overlaps `qMain`/`rem` LZMA2 inflation with Rice unpacking, decodes the
     *    initial prebuffer batches synchronously for early playback, and hands off remaining batches
     *    to background workers (`ZlafProgCoord` + `ZlafV5Bg-*`).
     * 2. **Synchronous in-memory mode** (`cacheDir == null`): reconstructs all blocks into a heap `ByteArray`.
     * 3. **Synchronous disk-backed mode** (`cacheDir != null`): writes batched PCM to a temporary `.pcm` file.
     *
     * @param data Seekable source positioned at the start of the v5 stream.
     * @param cancelled Cooperative cancellation flag.
     * @param cacheDir Directory for temporary decode/PCM files, or `null` for in-memory decoding.
     * @param progressive Whether to enable early-start progressive handoff when eligible.
     * @param closeInputInBackground When `true` and progressive handoff succeeds, background workers
     *   take ownership of closing [data] once Rice unpacking completes.
     * @param includeArtwork Whether to decompress and attach embedded artwork bytes in metadata.
     * @param includeTags Whether to parse and attach embedded UTF-8 JSON tags in metadata.
     * @return Pair of `(decodedAudio, ownsInputSource)` where the second element is `true` iff
     *   ownership of closing [data] was transferred to the progressive background coordinator.
     * @throws DecodeCancelled if [cancelled] is set during decoding.
     * @throws DecodeOutOfMemory if blob inflation, residue allocation, or temporary disk space fails.
     * @throws IllegalArgumentException if header fields, block metadata, or blob spans are invalid.
     */
    private fun decodeV5(
        data: ByteSource,
        cancelled: AtomicBoolean,
        cacheDir: File?,
        progressive: Boolean,
        closeInputInBackground: Boolean,
        includeArtwork: Boolean = true,
        includeTags: Boolean = true,
    ): Pair<DecodedAudio, Boolean> {
        check(cancelled)
        if (data.size < 64) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        val nBlksLong = u32(data, 22)
        val psz = u16(data, 26)
        if (nBlksLong <= 0L || nBlksLong > (frames.toLong() + 1L) || psz <= 0) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val nBlks = nBlksLong.toInt()
        val emode = u8(data, 28)
        val crad = u8(data, 29)
        val fbyte = u8(data, 30)
        val tlen = requireSpan(data.size, 40, u32(data, 32))
        var pos = 40 + tlen
        val alen = requireSpan(data.size, pos, u32(data, 36))
        val tags = if (includeTags && tlen > 0) parseTags(data.copyRange(40, tlen)) else emptyMap()
        val art = if (includeArtwork && alen > 0) {
            try {
                ArtworkDecoder.decompressArtwork(data.copyRange(pos, alen))
            } catch (_: Exception) {
                ByteArray(0)
            }
        } else {
            ByteArray(0)
        }
        pos += alen

        val blobOffsets = IntArray(6)
        val blobLengths = IntArray(6)
        for (i in 0 until 6) {
            if (pos + 4 > data.size) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            val len = requireSpan(data.size, pos + 4, u32(data, pos))
            pos += 4
            blobOffsets[i] = pos
            blobLengths[i] = len
            pos += len
        }

        val hw = HardwareCapabilities.snapshot()
        val tch = nBlks * ch
        val ctaps = if (crad > 0) 2 * crad + 1 else 0

        // Boost caller thread slightly during synchronous pre-playback header/startup burst so Android EAS
        // places startup work on a Performance core rather than an idle LITTLE core.
        val prevPriority = runCatching { Process.getThreadPriority(Process.myTid()) }.getOrNull()
        if (progressive) {
            runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY) }
        }
        try {
            val smallBlobs = Array(3) { ByteArray(0) }
            val smallIndices = intArrayOf(0, 1, 2)
            parallelFor(smallIndices.size, maxWorkers = minOf(3, hw.usableLogicalCores)) { k ->
                val idx = smallIndices[k]
                if (blobLengths[idx] > 0 && (idx != 1 || emode != 0)) {
                    smallBlobs[idx] = xzBytes(data, blobOffsets[idx], blobLengths[idx], cancelled)
                }
            }

            val blens: IntArray
            val smodes: IntArray
            val od: IntArray
            val sh: IntArray
            val hc: IntArray
            val lmodes: IntArray
            val tself: Int
            val scfs: IntArray
            val ccfs: IntArray
            run {
                val meta = smallBlobs[0]
                if (meta.size < nBlks * 3 + tch * 2) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                var mp = 0
                blens = IntArray(nBlks) { u16(meta, mp + it * 2) }; mp += nBlks * 2
                if (blens.sumOf { it.toLong() } != frames.toLong() || blens.any { it <= 0 }) {
                    throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                }
                smodes = IntArray(nBlks) { u8(meta, mp + it) }; mp += nBlks
                od = IntArray(tch) { u8(meta, mp + it) }; mp += tch
                for (b in 0 until nBlks) for (c in 0 until ch) {
                    if (od[b * ch + c] > blens[b]) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                }
                val cbFlags = IntArray(tch) { u8(meta, mp + it) }; mp += tch
                sh = IntArray(tch) { cbFlags[it] and 0x0f }
                hc = IntArray(tch) { (cbFlags[it] ushr 4) and 1 }
                lmodes = IntArray(tch) { (cbFlags[it] ushr 5) and 7 }
                tself = od.sum()
                val ccCount = hc.sum() * ctaps
                if (meta.size < mp + tself * 2 + ccCount * 2) {
                    throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                }
                scfs = IntArray(tself) { i16(meta, mp + it * 2) }; mp += tself * 2
                ccfs = IntArray(ccCount) { i16(meta, mp + it * 2) }
                smallBlobs[0] = ByteArray(0)
            }

            val warmFrames: LongArray = run {
                val warm = smallBlobs[2]
                val warmElem = if (sw <= 3) 4 else 8
                if (warm.size < tself * warmElem) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                val parsed = if (sw <= 3) {
                    LongArray(tself) { i -> i32(warm, i * 4).toLong() }
                } else {
                    LongArray(tself) { i -> u64(warm, i * 8) }
                }
                smallBlobs[2] = ByteArray(0)
                parsed
            }

            val frameOffsets = IntArray(nBlks)
            val residueOffsets = IntArray(tch)
            val scfOffsets = IntArray(tch)
            val ccfOffsets = IntArray(tch)
            val warmOffsets = IntArray(tch)
            var fp = 0
            var sp = 0
            var cp = 0
            var wp = 0
            for (b in 0 until nBlks) {
                frameOffsets[b] = fp
                fp += blens[b]
                for (c in 0 until ch) {
                    val idx = b * ch + c
                    val order = od[idx]
                    scfOffsets[idx] = sp
                    sp += order
                    warmOffsets[idx] = wp
                    wp += order
                    if (hc[idx] != 0) {
                        ccfOffsets[idx] = cp
                        cp += ctaps
                    }
                }
            }
            var rpOff = 0
            for (c in 0 until ch) for (b in 0 until nBlks) {
                val idx = b * ch + c
                residueOffsets[idx] = rpOff
                rpOff += blens[b] - od[idx]
            }

            fun decodeV5BlockFused(b: Int, resBuf: ResidueBuffer, ws: FusedV5Workspace) {
                val len = blens[b]
                for (c in 0 until ch) {
                    val idx = b * ch + c
                    val order = od[idx]
                    val nRes = len - order
                    if (nRes > 0) {
                        resBuf.getToLongs(residueOffsets[idx], ws.res, nRes, ws.intReadScratch)
                        when (lmodes[idx]) {
                            1 -> LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 16, 10, ws.lmsScratch)
                            2 -> LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 16, 8, ws.lmsScratch)
                            3 -> LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 32, 9, ws.lmsScratch)
                            4 -> LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 64, 10, ws.lmsScratch)
                            5 -> LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 64, 8, ws.lmsScratch)
                            6 -> {
                                LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 64, 10, ws.lmsScratch)
                                LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 16, 10, ws.lmsScratch)
                            }
                            7 -> {
                                LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 64, 9, ws.lmsScratch)
                                LmsDecoder.lmsDecodeStageWithScratch(ws.res, nRes, 16, 8, ws.lmsScratch)
                            }
                        }
                    }
                    val x = ws.block[c]
                    if (order > 0) {
                        warmFrames.copyInto(x, 0, warmOffsets[idx], warmOffsets[idx] + order)
                    }
                    val useCross = (c == 1 && hc[idx] != 0 && ctaps > 0 && ws.c0Pad != null)
                    if (useCross) {
                        val pad = ws.c0Pad
                        pad.fill(0L, 0, crad)
                        ws.block[0].copyInto(pad, crad, 0, len)
                        pad.fill(0L, crad + len, crad + len + crad)
                    }
                    LpcDecoder.decodeV5ChannelFused(
                        x = x,
                        residuals = ws.res,
                        frameCount = len,
                        order = order,
                        shift = sh[idx],
                        scfs = scfs,
                        scfOffset = scfOffsets[idx],
                        reversedCoeffsScratch = ws.revCoeffs,
                        ccfs = if (useCross) ccfs else null,
                        ccfOffset = ccfOffsets[idx],
                        ctaps = if (useCross) ctaps else 0,
                        c0Padded = if (useCross) ws.c0Pad else null,
                    )
                }
                if (ch == 2) {
                    val c0 = ws.block[0]
                    val c1 = ws.block[1]
                    when (smodes[b]) {
                        2 -> for (t in 0 until len) {
                            val left = c0[t]
                            c0[t] = c1[t]
                            c1[t] = left
                        }
                        3 -> for (t in 0 until len) {
                            val right = c1[t]
                            val middle = c0[t] - (right shr 1)
                            c0[t] = middle + right
                            c1[t] = middle
                        }
                    }
                }
            }

            val maxBlk = blens.maxOrNull() ?: 0
            val maxOrder = od.maxOrNull() ?: 0
            val wantBytes = frames.toLong() * ch.toLong() * sw.toLong()
            val metadata = baseMeta(5, ch, sw, sr, frames, "v5 Decoder").toMutableMap()
            metadata["tags"] = tags
            metadata["has_embedded_artwork"] = (alen > 0)
            metadata["art_bytes"] = art
            metadata["encoder_generation"] = tags["encoder_generation"]
            metadata["encoder_backend"] = tags["encoder_backend"]
            metadata["encoder_mode"] = tags["encoder_mode"]

            val frameByteStride = ch * sw
            val numBatches = (nBlks + FUSED_BATCH_BLOCKS - 1) / FUSED_BATCH_BLOCKS
            val batchEndFrames = IntArray(numBatches) { bi ->
                val lastBlk = minOf(nBlks, (bi + 1) * FUSED_BATCH_BLOCKS) - 1
                frameOffsets[lastBlk] + blens[lastBlk]
            }
            val baseWorkspaceBytes =
                (ch.toLong() + 1L) * maxBlk.toLong() * 8L +
                    (maxBlk.toLong() + 64L) * 9L +
                    (if (sw <= 3) maxBlk.toLong() * 4L else 0L) +
                    (if (crad > 0) (maxBlk.toLong() + 2L * crad.toLong() + 4L) * 8L else 0L) +
                    65536L

            val initialReadyTarget = if (progressive && cacheDir != null) {
                hw.progressivePrebufferFrames(
                    sampleRate = sr,
                    minBatchFrames = maxBlk * FUSED_BATCH_BLOCKS,
                    totalFrames = frames,
                )
            } else {
                frames
            }
            var initialBatches = 1
            while (initialBatches < numBatches && batchEndFrames[initialBatches - 1] < initialReadyTarget) {
                initialBatches++
            }

            // Fast pipelined early-start progressive path for multi-batch Rice tracks:
            // overlaps qMain/rem LZMA2 inflation with Channel 0..ch-2 Rice unpacking and starts audio playback
            // as soon as Channel ch-1's first [initialBatches] (~50.15% of stereo qMain, ~0.5% of mono qMain) arrive!
            if (progressive && cacheDir != null && emode != 0 && initialBatches < numBatches) {
                val allK = RiceK.decodeKDelta(smallBlobs[1])
                smallBlobs[1] = ByteArray(0)

                var totalParts = 0
                var residueCount = 0
                for (c in 0 until ch) for (b in 0 until nBlks) {
                    val remain = blens[b] - od[b * ch + c]
                    if (remain > 0) {
                        totalParts += (remain + psz - 1) / psz
                        residueCount += remain
                    }
                }
                if (allK.size < totalParts) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                val partLengths = IntArray(totalParts)
                val batchLastChPartEnd = IntArray(numBatches)
                var pWrite = 0
                for (c in 0 until ch) {
                    for (b in 0 until nBlks) {
                        val remain = blens[b] - od[b * ch + c]
                        if (remain > 0) {
                            val full = remain / psz
                            for (f in 0 until full) partLengths[pWrite++] = psz
                            val tail = remain % psz
                            if (tail != 0) partLengths[pWrite++] = tail
                        }
                        if (c == ch - 1 && (((b + 1) % FUSED_BATCH_BLOCKS == 0) || b == nBlks - 1)) {
                            batchLastChPartEnd[b / FUSED_BATCH_BLOCKS] = pWrite
                        }
                    }
                }

                var totalRemBytesLong = 0L
                for (i in 0 until totalParts) {
                    val len = partLengths[i]
                    val k = allK[i]
                    if (k !in 0..32) throw IllegalArgumentException("Corrupt Rice k parameter: $k")
                    totalRemBytesLong += when (k) {
                        0 -> 0L
                        8 -> len.toLong()
                        16 -> len.toLong() * 2L
                        else -> (len.toLong() * k.toLong() + 7L) ushr 3
                    }
                }
                if (totalRemBytesLong > Int.MAX_VALUE.toLong()) throw DecodeOutOfMemory()
                val exactRemBytes = totalRemBytesLong.toInt()
                val exactQBytes = when (emode) {
                    3 -> (residueCount + 3) / 4
                    1 -> (residueCount + 1) / 2
                    else -> residueCount
                }
                val remCompressed = (fbyte and 1) != 0
                if (!remCompressed && exactRemBytes > blobLengths[5]) {
                    throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                }

                val qDict = if (blobLengths[3] > 0) {
                    HardwareCapabilities.peekXzDictionaryBytes(
                        readByte = { rel -> u8(data, blobOffsets[3] + rel) },
                        availableLength = blobLengths[3],
                    )
                } else 0L
                val remDict = if (remCompressed && blobLengths[5] > 0) {
                    HardwareCapabilities.peekXzDictionaryBytes(
                        readByte = { rel -> u8(data, blobOffsets[5] + rel) },
                        availableLength = blobLengths[5],
                    )
                } else 0L
                val ramAllowance = hw.inMemoryBlobAllowanceBytes(qDict + remDict)

                var qEscSource: ByteSource? = null
                var qMainProg: ProgressiveXzByteSource? = null
                var remProg: ProgressiveXzByteSource? = null
                var remSource: ByteSource? = null
                var resBuf: ResidueBuffer? = null
                var outFile: File? = null
                var outRaf: RandomAccessFile? = null
                var handedOff = false

                try {
                    qEscSource = if (blobLengths[4] > 0) {
                        xzToByteSource(
                            data = data,
                            offset = blobOffsets[4],
                            length = blobLengths[4],
                            cancelled = cancelled,
                            cacheDir = cacheDir,
                            inMemoryAllowanceBytes = minOf(ramAllowance, 16L * 1024L * 1024L),
                        )
                    } else {
                        ArrayByteSource(ByteArray(0))
                    }
                    val remainingAllowance = (ramAllowance - qEscSource.size.toLong()).coerceAtLeast(0L)
                    qMainProg = ProgressiveXzByteSource.start(
                        data = data,
                        offset = blobOffsets[3],
                        compressedLength = blobLengths[3],
                        expectedOutputBytes = exactQBytes,
                        cacheDir = cacheDir,
                        inMemoryAllowanceBytes = remainingAllowance,
                        cancelled = cancelled,
                        threadName = "ZlafXzQMain",
                    )
                    if (remCompressed) {
                        val remAllowance = (remainingAllowance - exactQBytes.toLong()).coerceAtLeast(0L)
                        remProg = ProgressiveXzByteSource.start(
                            data = data,
                            offset = blobOffsets[5],
                            compressedLength = blobLengths[5],
                            expectedOutputBytes = exactRemBytes,
                            cacheDir = cacheDir,
                            inMemoryAllowanceBytes = remAllowance,
                            cancelled = cancelled,
                            threadName = "ZlafXzRem",
                        )
                        remSource = remProg
                    } else {
                        remSource = SubByteSource(data, blobOffsets[5], blobLengths[5])
                    }

                    val activeRes = ResidueBuffer.allocate(
                        count = residueCount,
                        compact = sw <= 3,
                        cacheDir = cacheDir,
                        inMemoryAllowanceBytes = hw.inMemoryResidueAllowanceBytes(qDict + remDict),
                    )
                    resBuf = activeRes
                    val streamState = StreamRiceState(
                        qMain = qMainProg,
                        qEsc = qEscSource,
                        rem = remSource,
                        compact = sw <= 3,
                    )

                    // Phase 1: Stream-unpack partitions 0 ..< phase1PartEnd right behind qMain/rem inflation!
                    val phase1PartEnd = batchLastChPartEnd[initialBatches - 1]
                    var pCur = 0
                    val chunkStep = 2048
                    while (pCur < phase1PartEnd) {
                        val pNext = minOf(phase1PartEnd, pCur + chunkStep)
                        streamUnpackPartitions(
                            partLengths = partLengths,
                            allK = allK,
                            pStart = pCur,
                            pEnd = pNext,
                            emode = emode,
                            state = streamState,
                            residues = activeRes,
                            cancelled = cancelled,
                        )
                        pCur = pNext
                    }

                    // Decode the initial [initialBatches] (~1.0-1.5 s of audio) immediately across cores!
                    val createdOut = File.createTempFile("zlaf-audio-", ".pcm", cacheDir)
                    outFile = createdOut
                    val createdRaf = RandomAccessFile(createdOut, "rw")
                    outRaf = createdRaf
                    createdRaf.setLength(wantBytes)
                    val outChannel = createdRaf.channel
                    val maxBatchPcmBytes = maxBlk * FUSED_BATCH_BLOCKS * frameByteStride

                    val startupWorkers = hw.fusedBlockWorkers(
                        numBatches = initialBatches,
                        perWorkerWorkspaceBytes = baseWorkspaceBytes + maxBatchPcmBytes.toLong(),
                        progressive = false,
                    )
                    val tlStartupWs = ThreadLocal.withInitial {
                        FusedV5Workspace(ch, maxBlk, maxOrder, crad, compact = sw <= 3, batchPcmBytes = maxBatchPcmBytes)
                    }
                    parallelFor(initialBatches, maxWorkers = startupWorkers) { bi ->
                        val ws = tlStartupWs.get()!!
                        val bStart = bi * FUSED_BATCH_BLOCKS
                        val bEnd = minOf(nBlks, bStart + FUSED_BATCH_BLOCKS)
                        var batchFramesWritten = 0
                        for (b in bStart until bEnd) {
                            check(cancelled)
                            val len = blens[b]
                            decodeV5BlockFused(b, activeRes, ws)
                            PcmCodec.writeInterleavedPcm(ws.block, len, sw, ws.batchPcm, batchFramesWritten)
                            batchFramesWritten += len
                        }
                        var filePos = frameOffsets[bStart].toLong() * frameByteStride.toLong()
                        val bb = ByteBuffer.wrap(ws.batchPcm, 0, batchFramesWritten * frameByteStride)
                        while (bb.hasRemaining()) {
                            check(cancelled)
                            val w = outChannel.write(bb, filePos)
                            if (w <= 0) throw IOException("Failed to write initial PCM batch")
                            filePos += w.toLong()
                        }
                    }

                    val handle = ProgressiveDecodeHandle(frames, cancelled)
                    val batchDone = BooleanArray(numBatches)
                    for (bi in 0 until initialBatches) batchDone[bi] = true
                    var contiguousCursor = initialBatches
                    handle.publishProgress(batchEndFrames[initialBatches - 1])

                    val niceDelta = hw.progressiveNiceDelta()
                    qMainProg.enterBackgroundPriority(niceDelta)
                    remProg?.enterBackgroundPriority(niceDelta)

                    val unpackGateLock = ReentrantLock()
                    val unpackGateCond = unpackGateLock.newCondition()
                    var unpackedBatchLimit = initialBatches
                    val nextBatch = AtomicInteger(initialBatches)
                    val firstError = AtomicReference<Throwable?>(null)
                    val bgWorkers = hw.fusedBlockWorkers(
                        numBatches = numBatches - initialBatches,
                        perWorkerWorkspaceBytes = baseWorkspaceBytes + maxBatchPcmBytes.toLong(),
                        progressive = true,
                    )
                    val batchLock = Any()
                    val capQMain = qMainProg
                    val capQEsc = qEscSource
                    val capRem = remSource

                    fun awaitBatchUnpacked(bi: Int): Boolean {
                        if (unpackedBatchLimit > bi && firstError.get() == null) return true
                        unpackGateLock.withLock {
                            while (unpackedBatchLimit <= bi && firstError.get() == null && !cancelled.get()) {
                                try {
                                    unpackGateCond.await(15L, TimeUnit.MILLISECONDS)
                                } catch (_: InterruptedException) {
                                    Thread.currentThread().interrupt()
                                    return false
                                }
                            }
                            return unpackedBatchLimit > bi && !cancelled.get() && firstError.get() == null
                        }
                    }

                    fun bgBlockWorker() {
                        runCatching {
                            Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + niceDelta)
                        }
                        try {
                            val ws = FusedV5Workspace(
                                ch = ch,
                                maxBlk = maxBlk,
                                maxOrder = maxOrder,
                                crad = crad,
                                compact = sw <= 3,
                                batchPcmBytes = maxBatchPcmBytes,
                            )
                            while (!cancelled.get() && firstError.get() == null) {
                                val bi = nextBatch.getAndIncrement()
                                if (bi >= numBatches) break
                                if (!awaitBatchUnpacked(bi)) return
                                val bStart = bi * FUSED_BATCH_BLOCKS
                                val bEnd = minOf(nBlks, bStart + FUSED_BATCH_BLOCKS)
                                var batchFramesWritten = 0
                                for (b in bStart until bEnd) {
                                    if (cancelled.get() || firstError.get() != null) return
                                    val len = blens[b]
                                    decodeV5BlockFused(b, activeRes, ws)
                                    PcmCodec.writeInterleavedPcm(
                                        channels = ws.block,
                                        frameCount = len,
                                        sampleWidth = sw,
                                        output = ws.batchPcm,
                                        startFrame = batchFramesWritten,
                                    )
                                    batchFramesWritten += len
                                }
                                var filePos = frameOffsets[bStart].toLong() * frameByteStride.toLong()
                                val bb = ByteBuffer.wrap(ws.batchPcm, 0, batchFramesWritten * frameByteStride)
                                while (bb.hasRemaining()) {
                                    if (cancelled.get()) return
                                    val written = outChannel.write(bb, filePos)
                                    if (written <= 0) throw IOException("Failed to write decoded PCM batch")
                                    filePos += written.toLong()
                                }
                                var newReady = -1
                                synchronized(batchLock) {
                                    batchDone[bi] = true
                                    while (contiguousCursor < numBatches && batchDone[contiguousCursor]) {
                                        newReady = batchEndFrames[contiguousCursor]
                                        contiguousCursor++
                                    }
                                }
                                if (newReady >= 0) {
                                    handle.publishProgress(newReady)
                                }
                            }
                        } catch (t: Throwable) {
                            firstError.compareAndSet(null, t)
                            unpackGateLock.withLock { unpackGateCond.signalAll() }
                        }
                    }

                    // Phase 2: Background coordinator finishes unpacking Channel ch-1's remaining batches
                    // in lockstep with qMain/rem completion while [bgBlockWorker] threads reconstruct PCM concurrently!
                    Thread(
                        {
                            runCatching {
                                Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + niceDelta)
                            }
                            var succeeded = false
                            val helpers = Array((bgWorkers - 1).coerceAtLeast(1)) { idx ->
                                Thread({ bgBlockWorker() }, "ZlafV5Bg-$idx").apply {
                                    isDaemon = true
                                    start()
                                }
                            }
                            try {
                                try {
                                    var partPos = phase1PartEnd
                                    for (bi in initialBatches until numBatches) {
                                        if (cancelled.get() || firstError.get() != null) break
                                        val targetPartEnd = batchLastChPartEnd[bi]
                                        if (targetPartEnd > partPos) {
                                            streamUnpackPartitions(
                                                partLengths = partLengths,
                                                allK = allK,
                                                pStart = partPos,
                                                pEnd = targetPartEnd,
                                                emode = emode,
                                                state = streamState,
                                                residues = activeRes,
                                                cancelled = cancelled,
                                            )
                                            partPos = targetPartEnd
                                        }
                                        unpackGateLock.withLock {
                                            unpackedBatchLimit = bi + 1
                                            unpackGateCond.signalAll()
                                        }
                                    }
                                } catch (t: Throwable) {
                                    firstError.compareAndSet(null, t)
                                    unpackGateLock.withLock { unpackGateCond.signalAll() }
                                } finally {
                                    // Eagerly release Rice blobs + mapped input source as soon as unpacking finishes!
                                    runCatching { capQMain.close() }
                                    runCatching { capQEsc.close() }
                                    runCatching { capRem.close() }
                                    if (closeInputInBackground) {
                                        runCatching { data.close() }
                                    }
                                }

                                // Coordinator thread helps drain remaining block batches until completion.
                                if (!cancelled.get() && firstError.get() == null) {
                                    bgBlockWorker()
                                }
                                for (h in helpers) {
                                    runCatching { h.join() }
                                }
                                val err = firstError.get()
                                when {
                                    cancelled.get() -> handle.markFailed(DecodeCancelled())
                                    err != null -> handle.markFailed(err)
                                    else -> {
                                        succeeded = true
                                        handle.markCompleted()
                                    }
                                }
                            } finally {
                                runCatching { outChannel.close() }
                                runCatching { createdRaf.close() }
                                runCatching { activeRes.close() }
                                if (!succeeded) {
                                    createdOut.delete()
                                }
                                handle.onWorkerCleanupFinished()
                            }
                        },
                        "ZlafProgCoord",
                    ).apply {
                        isDaemon = true
                        start()
                    }

                    handedOff = true
                    return DecodedAudio(metadata, ch, sw, sr, frames, ByteArray(0), createdOut, handle) to closeInputInBackground
                } finally {
                    if (!handedOff) {
                        runCatching { outRaf?.close() }
                        outFile?.delete()
                        runCatching { resBuf?.close() }
                        runCatching { qMainProg?.close() }
                        runCatching { qEscSource?.close() }
                        runCatching { remSource?.close() }
                    }
                }
            }

            // Synchronous full-track path (for non-progressive callers, byte-planes emode==0, or very short <=1.5s clips)
            val riceSources = arrayOfNulls<ByteSource>(3)
            val residue: ResidueBuffer
            try {
                if (emode != 0) {
                    if (blobLengths[5] > 0 && (fbyte and 1) == 0) {
                        riceSources[2] = SubByteSource(data, blobOffsets[5], blobLengths[5])
                    } else if (blobLengths[5] <= 0) {
                        riceSources[2] = ArrayByteSource(ByteArray(0))
                    }
                    val xzIndices = ArrayList<Int>(3)
                    if (blobLengths[3] > 0) xzIndices += 3 else riceSources[0] = ArrayByteSource(ByteArray(0))
                    if (blobLengths[4] > 0) xzIndices += 4 else riceSources[1] = ArrayByteSource(ByteArray(0))
                    if (blobLengths[5] > 0 && (fbyte and 1) != 0) xzIndices += 5

                    if (xzIndices.isNotEmpty()) {
                        xzIndices.sortByDescending { blobLengths[it] }
                        val dictSizes = LongArray(xzIndices.size) { k ->
                            val blobIdx = xzIndices[k]
                            HardwareCapabilities.peekXzDictionaryBytes(
                                readByte = { rel -> u8(data, blobOffsets[blobIdx] + rel) },
                                availableLength = blobLengths[blobIdx],
                            )
                        }
                        val xzWorkers = hw.xzInflationWorkers(xzIndices.size, dictSizes)
                        val perBlobMemAllowance = hw.inMemoryBlobAllowanceBytes(dictSizes.sum()) / xzIndices.size.toLong()
                        parallelFor(xzIndices.size, maxWorkers = xzWorkers) { k ->
                            val blobIdx = xzIndices[k]
                            riceSources[blobIdx - 3] = xzToByteSource(
                                data = data,
                                offset = blobOffsets[blobIdx],
                                length = blobLengths[blobIdx],
                                cancelled = cancelled,
                                cacheDir = cacheDir,
                                inMemoryAllowanceBytes = perBlobMemAllowance,
                            )
                        }
                    }
                }

                val totalResiduals = frames * ch - tself
                residue = if (emode == 0) {
                    if (fbyte > 8) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                    inflateBytePlanesIntoResidue(
                        data = data,
                        startOffset = blobOffsets[3],
                        endOffset = blobOffsets[3] + blobLengths[3],
                        planeCount = fbyte,
                        totalElements = totalResiduals,
                        cancelled = cancelled,
                        cacheDir = cacheDir,
                    )
                } else {
                    val allK = RiceK.decodeKDelta(smallBlobs[1])
                    smallBlobs[1] = ByteArray(0)
                    unpackResidues(
                        qMain = riceSources[0]!!,
                        qEsc = riceSources[1]!!,
                        rem = riceSources[2]!!,
                        emode = emode,
                        allK = allK,
                        blens = blens,
                        orders = od,
                        ch = ch,
                        psz = psz,
                        channelMajor = true,
                        compact = sw <= 3,
                        cacheDir = cacheDir,
                        hw = hw,
                    )
                }
            } finally {
                riceSources.forEach { it?.close() }
            }

            if (cacheDir == null) {
                val memPcm = residue.use { resBuf ->
                    val outBytes = ByteArray(Math.toIntExact(wantBytes))
                    val workers = hw.fusedBlockWorkers(numBatches, baseWorkspaceBytes, progressive = false)
                    val tlWs = ThreadLocal.withInitial {
                        FusedV5Workspace(ch, maxBlk, maxOrder, crad, compact = sw <= 3, batchPcmBytes = 0)
                    }
                    parallelFor(numBatches, maxWorkers = workers) { bi ->
                        val bStart = bi * FUSED_BATCH_BLOCKS
                        val bEnd = minOf(nBlks, bStart + FUSED_BATCH_BLOCKS)
                        val ws = tlWs.get()!!
                        for (b in bStart until bEnd) {
                            check(cancelled)
                            decodeV5BlockFused(b, resBuf, ws)
                            PcmCodec.writeInterleavedPcm(ws.block, blens[b], sw, outBytes, frameOffsets[b])
                        }
                    }
                    outBytes
                }
                check(cancelled)
                return DecodedAudio(metadata, ch, sw, sr, frames, memPcm, null, null) to false
            }

            val outFile = File.createTempFile("zlaf-audio-", ".pcm", cacheDir)
            val outRaf: RandomAccessFile
            try {
                outRaf = RandomAccessFile(outFile, "rw")
                outRaf.setLength(wantBytes)
            } catch (t: Throwable) {
                residue.close()
                outFile.delete()
                if (t is IOException && t.message?.contains("No space", ignoreCase = true) == true) {
                    throw DecodeOutOfMemory()
                }
                throw t
            }
            val maxBatchPcmBytes = maxBlk * FUSED_BATCH_BLOCKS * frameByteStride
            val syncWorkers = hw.fusedBlockWorkers(
                numBatches = numBatches,
                perWorkerWorkspaceBytes = baseWorkspaceBytes + maxBatchPcmBytes.toLong(),
                progressive = false,
            )
            var syncOk = false
            try {
                val outChannel = outRaf.channel
                val tlWs = ThreadLocal.withInitial {
                    FusedV5Workspace(ch, maxBlk, maxOrder, crad, compact = sw <= 3, batchPcmBytes = maxBatchPcmBytes)
                }
                parallelFor(numBatches, maxWorkers = syncWorkers) { bi ->
                    val ws = tlWs.get()!!
                    val bStart = bi * FUSED_BATCH_BLOCKS
                    val bEnd = minOf(nBlks, bStart + FUSED_BATCH_BLOCKS)
                    var batchFramesWritten = 0
                    for (b in bStart until bEnd) {
                        check(cancelled)
                        val len = blens[b]
                        decodeV5BlockFused(b, residue, ws)
                        PcmCodec.writeInterleavedPcm(ws.block, len, sw, ws.batchPcm, batchFramesWritten)
                        batchFramesWritten += len
                    }
                    var filePos = frameOffsets[bStart].toLong() * frameByteStride.toLong()
                    val bb = ByteBuffer.wrap(ws.batchPcm, 0, batchFramesWritten * frameByteStride)
                    while (bb.hasRemaining()) {
                        check(cancelled)
                        val written = outChannel.write(bb, filePos)
                        if (written <= 0) throw IOException("Failed to write decoded PCM batch")
                        filePos += written.toLong()
                    }
                }
                check(cancelled)
                syncOk = true
                return DecodedAudio(metadata, ch, sw, sr, frames, ByteArray(0), outFile, null) to false
            } finally {
                runCatching { outRaf.close() }
                residue.close()
                if (!syncOk) outFile.delete()
            }
        } finally {
            if (progressive && prevPriority != null) {
                runCatching { Process.setThreadPriority(prevPriority) }
            }
        }
    }

    /** Parses a v5 UTF-8 flat JSON tag payload into a string-keyed metadata map. */
    private fun parseTags(raw: ByteArray): Map<String, Any?> =
        FlatTagJson.parse(raw).mapValues { it.value as Any? }
}

/**
 * Lightweight header prober for 7ZLAF audio streams that inspects basic stream geometry without
 * decompressing payload blobs.
 */
object SevenZlafProbe {
    /**
     * Parses the leading 22-byte header of a 7ZLAF v1–v5 or v7 stream and returns its audio properties.
     *
     * Note that 7ZLAF v6 album containers use a separate binary container header parsed by
     * [AlbumManifestParser] and are rejected here. Frame counts exceeding [Int.MAX_VALUE] are
     * clamped to [Int.MAX_VALUE].
     *
     * @param data Byte array containing at least the first 22 bytes of the 7ZLAF stream.
     * @param name Optional source display name (currently unused, retained for call-site clarity).
     * @return [ProbeInfo] with format version, channel count, sample width in bytes, sample rate in Hz,
     *   frame count, and computed duration in seconds (`0.0` if sample rate is non-positive).
     * @throws IllegalArgumentException if [data] is shorter than 22 bytes, lacks the `"7ZLAF"` magic
     *   prefix, or specifies an unsupported version byte.
     */
    fun peekAudioInfo(data: ByteArray, name: String = ""): ProbeInfo {
        if (data.size < 22) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val magic = data.copyOfRange(0, 6)
        val prefixOk = magic[0] == 0x37.toByte() && magic[1] == 0x5a.toByte() &&
            magic[2] == 0x4c.toByte() && magic[3] == 0x41.toByte() && magic[4] == 0x46.toByte()
        if (!prefixOk) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val version = when (val v = magic[5].toInt() and 0xff) {
            in 1..5, 7 -> v
            else -> throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).coerceIn(0L, Int.MAX_VALUE.toLong()).toInt()
        return ProbeInfo(version, ch, sw, sr, frames, if (sr > 0) frames.toDouble() / sr else 0.0)
    }

    /** Reads a little-endian unsigned 16-bit integer at [pos]. */
    private fun u16(data: ByteArray, pos: Int) =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)
    /** Reads a little-endian unsigned 32-bit integer at [pos]. */
    private fun u32(data: ByteArray, pos: Int) =
        (u16(data, pos).toLong() or (u16(data, pos + 2).toLong() shl 16)) and 0xffffffffL
    /** Reads a little-endian 64-bit integer at [pos]. */
    private fun u64(data: ByteArray, pos: Int): Long =
        u32(data, pos) or (u32(data, pos + 4) shl 32)
}
