package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.XZInputStream
import java.io.BufferedOutputStream
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.IntBuffer
import java.nio.LongBuffer
import java.nio.MappedByteBuffer
import java.nio.channels.FileChannel
import java.util.concurrent.atomic.AtomicBoolean
import java.util.stream.IntStream

object SevenZlafDecoder {
    private const val HEAP_CAP_NUMERATOR = 9L
    private const val HEAP_CAP_DENOMINATOR = 10L
    private const val STREAMING_WORKING_OVERHEAD_BYTES = 16L * 1024L * 1024L
    private const val STREAMING_DISK_HEADROOM_BYTES = 32L * 1024L * 1024L
    private const val IN_MEMORY_WORKING_OVERHEAD_BYTES = 24L * 1024L * 1024L
    private const val XZ_MEM_LIMIT_KIB = 64 * 1024 // 64 MiB max LZMA2 dictionary
    private const val MAX_XZ_BLOB_BYTES = 512L * 1024L * 1024L
    private const val MAX_CHANNELS = 16

    private fun jvmMaxHeapCapBytes(): Long {
        val maxHeap = Runtime.getRuntime().maxMemory()
        if (maxHeap <= 0L || maxHeap == Long.MAX_VALUE) return 0L
        return (maxHeap / HEAP_CAP_DENOMINATOR) * HEAP_CAP_NUMERATOR
    }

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
                // In disk-streaming mode, input, inflated Rice blobs, ResidueBuffer, and output PCM
                // are all file/mmap-backed outside the JVM heap; only one LZMA2 stream or small block
                // metadata arrays reside on the JVM heap at any point.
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

    private fun unmapBuffer(buffer: ByteBuffer) {
        if (!buffer.isDirect) return
        runCatching {
            val unsafeClass = Class.forName("sun.misc.Unsafe")
            val field = unsafeClass.getDeclaredField("theUnsafe").apply { isAccessible = true }
            val unsafe = field.get(null)
            val invokeCleaner = unsafeClass.getMethod("invokeCleaner", ByteBuffer::class.java)
            invokeCleaner.invoke(unsafe, buffer)
            return
        }
        runCatching {
            val cleanerMethod = buffer.javaClass.getMethod("cleaner").apply { isAccessible = true }
            val cleaner = cleanerMethod.invoke(buffer) ?: return
            val cleanMethod = cleaner.javaClass.getMethod("clean").apply { isAccessible = true }
            cleanMethod.invoke(cleaner)
        }
    }

    private interface ByteSource : AutoCloseable {
        val size: Int
        operator fun get(pos: Int): Byte
        fun copyRange(pos: Int, len: Int): ByteArray
        fun openStream(pos: Int = 0, len: Int = size - pos): InputStream
        override fun close() {}
    }

    private class ArrayByteSource(
        private val data: ByteArray,
        private val baseOffset: Int = 0,
        override val size: Int = data.size - baseOffset,
    ) : ByteSource {
        override fun get(pos: Int): Byte = data[baseOffset + pos]

        override fun copyRange(pos: Int, len: Int): ByteArray {
            if (len == 0) return ByteArray(0)
            return data.copyOfRange(baseOffset + pos, baseOffset + pos + len)
        }

        override fun openStream(pos: Int, len: Int): InputStream =
            ByteArrayInputStream(data, baseOffset + pos, len)
    }

    private class SubByteSource(
        private val parent: ByteSource,
        private val baseOffset: Int,
        override val size: Int,
    ) : ByteSource {
        override fun get(pos: Int): Byte = parent[baseOffset + pos]

        override fun copyRange(pos: Int, len: Int): ByteArray = parent.copyRange(baseOffset + pos, len)

        override fun openStream(pos: Int, len: Int): InputStream = parent.openStream(baseOffset + pos, len)
    }

    private class ByteBufferSliceInputStream(private val buffer: ByteBuffer) : InputStream() {
        override fun read(): Int =
            if (buffer.hasRemaining()) buffer.get().toInt() and 0xff else -1

        override fun read(b: ByteArray, off: Int, len: Int): Int {
            if (len == 0) return 0
            val rem = buffer.remaining()
            if (rem <= 0) return -1
            val count = minOf(len, rem)
            buffer.get(b, off, count)
            return count
        }

        override fun available(): Int = buffer.remaining()
    }

    private class MappedFileByteSource private constructor(
        private val raf: RandomAccessFile,
        private val buffer: MappedByteBuffer,
        override val size: Int,
        private val deleteOnClose: File?,
    ) : ByteSource {
        override fun get(pos: Int): Byte = buffer.get(pos)

        override fun copyRange(pos: Int, len: Int): ByteArray {
            if (len == 0) return ByteArray(0)
            val out = ByteArray(len)
            val dup = buffer.duplicate()
            dup.position(pos)
            dup.limit(pos + len)
            dup.get(out)
            return out
        }

        override fun openStream(pos: Int, len: Int): InputStream {
            val dup = buffer.duplicate()
            dup.position(pos)
            dup.limit(pos + len)
            return ByteBufferSliceInputStream(dup)
        }

        override fun close() {
            unmapBuffer(buffer)
            runCatching { raf.close() }
            if (deleteOnClose != null && !deleteOnClose.delete() && deleteOnClose.exists()) {
                deleteOnClose.deleteOnExit()
            }
        }

        companion object {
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
                    val mapped = raf.channel.map(FileChannel.MapMode.READ_ONLY, 0L, len)
                    return MappedFileByteSource(raf, mapped, len.toInt(), if (deleteOnClose) file else null)
                } catch (t: Throwable) {
                    runCatching { raf.close() }
                    if (deleteOnClose) file.delete()
                    if (t is OutOfMemoryError || (t is IOException && t.message?.contains("Map failed", ignoreCase = true) == true)) {
                        throw DecodeOutOfMemory()
                    }
                    throw t
                }
            }
        }
    }

    private class ResidueBuffer private constructor(
        private val longs: LongArray? = null,
        private val ints: IntArray? = null,
        private val raf: RandomAccessFile? = null,
        private val tempFile: File? = null,
        private val rawSegments: Array<MappedByteBuffer>? = null,
        private val intSegments: Array<IntBuffer>? = null,
        private val longSegments: Array<LongBuffer>? = null,
    ) : AutoCloseable {
        operator fun get(index: Int): Long {
            if (ints != null) return ints[index].toLong()
            if (longs != null) return longs[index]
            val seg = index ushr SEGMENT_SHIFT
            val off = index and SEGMENT_MASK
            return if (intSegments != null) {
                intSegments[seg].get(off).toLong()
            } else {
                longSegments!![seg].get(off)
            }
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
            val seg = index ushr SEGMENT_SHIFT
            val off = index and SEGMENT_MASK
            if (intSegments != null) {
                intSegments[seg].put(off, Math.toIntExact(value))
            } else {
                longSegments!![seg].put(off, value)
            }
        }

        override fun close() {
            rawSegments?.forEach(::unmapBuffer)
            runCatching { raf?.close() }
            if (tempFile != null && !tempFile.delete() && tempFile.exists()) {
                tempFile.deleteOnExit()
            }
        }

        companion object {
            // 64M elements per mmap segment = 256 MiB (Int) or 512 MiB (Long), safely below Int.MAX_VALUE bytes.
            private const val SEGMENT_SHIFT = 26
            private const val SEGMENT_SIZE = 1 shl SEGMENT_SHIFT
            private const val SEGMENT_MASK = SEGMENT_SIZE - 1

            fun allocate(count: Int, compact: Boolean, cacheDir: File?): ResidueBuffer {
                if (count < 0) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                if (count == 0) {
                    return if (compact) ResidueBuffer(ints = IntArray(0)) else ResidueBuffer(longs = LongArray(0))
                }
                if (cacheDir == null) {
                    return if (compact) {
                        ResidueBuffer(ints = IntArray(count))
                    } else {
                        ResidueBuffer(longs = LongArray(count))
                    }
                }
                val elemBytes = if (compact) 4L else 8L
                val totalBytes = count.toLong() * elemBytes
                val tempFile = File.createTempFile("zlaf-res-", ".tmp", cacheDir)
                var raf: RandomAccessFile? = null
                val mappedList = ArrayList<MappedByteBuffer>()
                try {
                    raf = RandomAccessFile(tempFile, "rw")
                    raf.setLength(totalBytes)
                    val channel = raf.channel
                    val segCount = ((count - 1) ushr SEGMENT_SHIFT) + 1
                    val rawSegments = Array(segCount) { s ->
                        val segStartElem = s.toLong() shl SEGMENT_SHIFT
                        val segElems = minOf(SEGMENT_SIZE.toLong(), count.toLong() - segStartElem)
                        val mapped = channel.map(
                            FileChannel.MapMode.READ_WRITE,
                            segStartElem * elemBytes,
                            segElems * elemBytes,
                        )
                        mapped.order(ByteOrder.LITTLE_ENDIAN)
                        mappedList += mapped
                        mapped
                    }
                    return if (compact) {
                        ResidueBuffer(
                            raf = raf,
                            tempFile = tempFile,
                            rawSegments = rawSegments,
                            intSegments = Array(segCount) { rawSegments[it].asIntBuffer() },
                        )
                    } else {
                        ResidueBuffer(
                            raf = raf,
                            tempFile = tempFile,
                            rawSegments = rawSegments,
                            longSegments = Array(segCount) { rawSegments[it].asLongBuffer() },
                        )
                    }
                } catch (t: Throwable) {
                    mappedList.forEach(::unmapBuffer)
                    runCatching { raf?.close() }
                    tempFile.delete()
                    if (t is OutOfMemoryError ||
                        (t is IOException && (
                            t.message?.contains("Map failed", ignoreCase = true) == true ||
                                t.message?.contains("No space", ignoreCase = true) == true
                            ))
                    ) {
                        throw DecodeOutOfMemory()
                    }
                    throw t
                }
            }
        }
    }

    fun decode(
        data: ByteArray,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = null,
    ): DecodedAudio = ArrayByteSource(data).use { source ->
        decodeSource(source, cancelled, cacheDir)
    }

    fun decodeFile(
        inputFile: File,
        cancelled: AtomicBoolean = AtomicBoolean(false),
        cacheDir: File? = inputFile.parentFile,
    ): DecodedAudio = MappedFileByteSource.open(inputFile, deleteOnClose = false).use { source ->
        decodeSource(source, cancelled, cacheDir)
    }

    private fun decodeSource(
        data: ByteSource,
        cancelled: AtomicBoolean,
        cacheDir: File?,
    ): DecodedAudio {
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
            else -> decodeV5(data, cancelled, cacheDir)
        }
    }

    private fun check(cancelled: AtomicBoolean) {
        if (cancelled.get()) throw DecodeCancelled()
    }

    private fun requireSpan(totalSize: Int, pos: Int, length: Long): Int {
        if (pos < 0 || pos > totalSize || length < 0L || length > (totalSize - pos).toLong()) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        return length.toInt()
    }

    private fun u8(data: ByteSource, pos: Int) = data[pos].toInt() and 0xff
    private fun u16(data: ByteSource, pos: Int) =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)
    private fun u32(data: ByteSource, pos: Int): Long =
        ((u16(data, pos).toLong()) or (u16(data, pos + 2).toLong() shl 16)) and 0xffffffffL
    private fun u64(data: ByteSource, pos: Int): Long =
        u32(data, pos) or (u32(data, pos + 4) shl 32)

    private fun u8(data: ByteArray, pos: Int) = data[pos].toInt() and 0xff
    private fun u16(data: ByteArray, pos: Int) =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)
    private fun i16(data: ByteArray, pos: Int): Int {
        val v = u16(data, pos)
        return if (v and 0x8000 != 0) v or -0x10000 else v
    }
    private fun u32(data: ByteArray, pos: Int): Long =
        ((u16(data, pos).toLong()) or (u16(data, pos + 2).toLong() shl 16)) and 0xffffffffL
    private fun u64(data: ByteArray, pos: Int): Long =
        u32(data, pos) or (u32(data, pos + 4) shl 32)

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

    private fun xzToByteSource(
        data: ByteSource,
        offset: Int,
        length: Int,
        cancelled: AtomicBoolean?,
        cacheDir: File?,
        maxOutputBytes: Long = MAX_XZ_BLOB_BYTES,
    ): ByteSource {
        if (length == 0) return ArrayByteSource(ByteArray(0))
        if (offset < 0 || length < 0 || offset > data.size - length) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        if (cacheDir == null) {
            return ArrayByteSource(xzBytes(data, offset, length, cancelled, maxOutputBytes))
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
            return MappedFileByteSource.open(tempFile, deleteOnClose = true)
        } catch (t: Throwable) {
            tempFile.delete()
            throw t
        }
    }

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
                            val lim = minOf(count, totalElements - elemIdx)
                            for (i in 0 until lim) {
                                val z = (ioBuf[i].toLong() and 0xffL) shl shift
                                zigzag[elemIdx] = zigzag[elemIdx] or z
                                elemIdx++
                            }
                        }
                    }
                }
                planePos += planeLength
            }
            for (i in 0 until totalElements) {
                val value = zigzag[i]
                zigzag[i] = (value ushr 1) xor -(value and 1L)
            }
            succeeded = true
            return zigzag
        } finally {
            if (!succeeded) zigzag.close()
        }
    }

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

    private fun parallelFor(size: Int, action: (Int) -> Unit) {
        if (size < 2 || Runtime.getRuntime().availableProcessors() < 2) {
            for (index in 0 until size) action(index)
        } else {
            IntStream.range(0, size).parallel().forEach { action(it) }
        }
    }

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
                for (b in 0 until blockCount) {
                    check(cancelled)
                    val len = if (b < fullBlocks) blockSize else tail
                    val baseFrame = b * blockSize
                    for (c in 0 until ch) {
                        val idx = b * ch + c
                        val ord = orders[idx]
                        if (ord > len) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
                        for (t in 0 until len) {
                            residualScratch[t] = zigzag[(baseFrame + t) * ch + c]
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

    private fun decodeV3(data: ByteSource, cancelled: AtomicBoolean, cacheDir: File?): DecodedAudio =
        decodeLegacyRice(data, 3, cancelled, cacheDir)

    private fun decodeV4(data: ByteSource, cancelled: AtomicBoolean, cacheDir: File?): DecodedAudio =
        decodeLegacyRice(data, 4, cancelled, cacheDir)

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
            val allK = RiceK.decodeKDelta(inflateSmallBlob(1))
            val remCompressed = if (version == 3) u8(data, 28) != 0 else (flags and 1) != 0
            val qMain = xzToByteSource(data, blobOffsets[3], blobLengths[3], cancelled, cacheDir)
            try {
                val qEsc = xzToByteSource(data, blobOffsets[4], blobLengths[4], cancelled, cacheDir)
                try {
                    val remRaw = if (remCompressed) {
                        xzToByteSource(data, blobOffsets[5], blobLengths[5], cancelled, cacheDir)
                    } else {
                        SubByteSource(data, blobOffsets[5], blobLengths[5])
                    }
                    try {
                        unpackResidues(
                            qMain = qMain,
                            qEsc = qEsc,
                            rem = remRaw,
                            emode = emode,
                            allK = allK,
                            blens = blens,
                            orders = od,
                            ch = ch,
                            psz = psz,
                            channelMajor = false,
                            compact = sw <= 3,
                            cacheDir = cacheDir,
                        )
                    } finally {
                        remRaw.close()
                    }
                } finally {
                    qEsc.close()
                }
            } finally {
                qMain.close()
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
                    for (column in indexes.indices) {
                        val idx = indexes[column]
                        val start = residueOffsets[idx]
                        val len = blens[idx / ch] - od[idx]
                        for (t in 0 until len) matrix[t][column] = resBuf[start + t]
                    }
                    val decoded = LmsDecoder.lmsDecodeStage(matrix, lmsTaps, shiftsByMode[mode])
                    for (column in indexes.indices) {
                        val idx = indexes[column]
                        val start = residueOffsets[idx]
                        val len = blens[idx / ch] - od[idx]
                        for (t in 0 until len) resBuf[start + t] = decoded[t][column]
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
                        val resStart = residueOffsets[idx]
                        for (t in order until len) residualScratch[t] = resBuf[resStart + t - order]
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
    ): ResidueBuffer {
        if (psz <= 0) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val parts = mutableListOf<Int>()
        if (channelMajor) {
            for (c in 0 until ch) for (b in blens.indices) {
                val remain = blens[b] - orders[b * ch + c]
                if (remain > 0) {
                    val full = remain / psz
                    repeat(full) { parts += psz }
                    if (remain % psz != 0) parts += remain % psz
                }
            }
        } else {
            for (b in blens.indices) for (c in 0 until ch) {
                val remain = blens[b] - orders[b * ch + c]
                if (remain > 0) {
                    val full = remain / psz
                    repeat(full) { parts += psz }
                    if (remain % psz != 0) parts += remain % psz
                }
            }
        }
        if (allK.size < parts.size) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val residueCount = parts.sum()
        val minQBytes = when (emode) {
            3 -> (residueCount + 3) / 4
            1 -> (residueCount + 1) / 2
            else -> residueCount
        }
        if (qMain.size < minQBytes) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val partLengths = parts.toIntArray()
        fun quotientAt(index: Int): Int = when (emode) {
            3 -> (qMain[index ushr 2].toInt() ushr ((index and 3) * 2)) and 3
            1 -> if ((index and 1) == 0) {
                qMain[index ushr 1].toInt() and 15
            } else {
                (qMain[index ushr 1].toInt() ushr 4) and 15
            }
            else -> qMain[index].toInt() and 0xff
        }
        val escapeValue = if (emode == 3) 3 else if (emode == 1) 15 else 255
        val quotientOffsets = IntArray(partLengths.size)
        val remainderOffsets = LongArray(partLengths.size)
        val residueOffsets = IntArray(partLengths.size)
        var quotientOffset = 0
        var remainderOffset = 0L
        var residueOffset = 0
        for (i in partLengths.indices) {
            val len = partLengths[i]
            val k = allK[i]
            if (k !in 0..32) throw IllegalArgumentException("Corrupt Rice k parameter: $k")
            quotientOffsets[i] = quotientOffset
            remainderOffsets[i] = remainderOffset
            residueOffsets[i] = residueOffset
            quotientOffset += len
            residueOffset += len
            remainderOffset += when (k) {
                8 -> len.toLong()
                16 -> len.toLong() * 2L
                0 -> 0L
                else -> (len.toLong() * k.toLong() + 7L) / 8L
            }
        }
        if (remainderOffset > rem.size.toLong()) {
            throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val escapeCounts = IntArray(partLengths.size)
        parallelFor(partLengths.size) { i ->
            val start = quotientOffsets[i]
            var count = 0
            for (s in 0 until partLengths[i]) {
                if (quotientAt(start + s) == escapeValue) count++
            }
            escapeCounts[i] = count
        }

        // Index per-partition LEB128 byte offsets in qEsc without allocating a multi-megabyte LongArray!
        val escapeByteOffsets = IntArray(partLengths.size)
        val qEscSize = qEsc.size
        var qEscBytePos = 0
        for (i in escapeCounts.indices) {
            escapeByteOffsets[i] = qEscBytePos
            var remainingEscapes = escapeCounts[i]
            while (remainingEscapes > 0) {
                var shift = 0
                while (true) {
                    if (qEscBytePos >= qEscSize) throw IllegalArgumentException("Truncated LEB128 data")
                    val b = qEsc[qEscBytePos++].toInt() and 0xff
                    if ((b and 0x80) == 0) break
                    shift += 7
                    if (shift >= 64) throw IllegalArgumentException("LEB128 value exceeds 64 bits")
                }
                remainingEscapes--
            }
        }

        val ecap = escapeValue.toLong()
        val residues = ResidueBuffer.allocate(residueCount, compact = compact, cacheDir = cacheDir)
        var succeeded = false
        try {
            parallelFor(partLengths.size) { i ->
                val len = partLengths[i]
                val k = allK[i]
                var ep = escapeByteOffsets[i]
                val arbitraryStart = remainderOffsets[i]
                var rp = arbitraryStart.toInt()
                var qp = quotientOffsets[i]
                var zi = residueOffsets[i]
                val mask = if (k == 0) 0L else (1L shl k) - 1L
                for (s in 0 until len) {
                    var q = quotientAt(qp++).toLong()
                    if (q == ecap) {
                        var escVal = 0L
                        var shift = 0
                        while (true) {
                            val b = qEsc[ep++].toInt() and 0xff
                            escVal = escVal or ((b and 0x7f).toLong() shl shift)
                            if ((b and 0x80) == 0) break
                            shift += 7
                        }
                        q += escVal
                    }
                    val remValue = when (k) {
                        0 -> 0L
                        8 -> rem[rp++].toLong() and 0xffL
                        16 -> {
                            val v = u16(rem, rp).toLong()
                            rp += 2
                            v
                        }
                        else -> {
                            val bitPos = arbitraryStart * 8L + s.toLong() * k.toLong()
                            val byteIdx = (bitPos ushr 3).toInt()
                            val bitShift = bitPos.toInt() and 7
                            val neededBytes = (bitShift + k + 7) ushr 3
                            var rawBits = 0L
                            for (by in 0 until neededBytes) {
                                rawBits = rawBits or ((rem[byteIdx + by].toLong() and 0xffL) shl (by shl 3))
                            }
                            (rawBits ushr bitShift) and mask
                        }
                    }
                    val zz = if (k == 0) q else (q shl k) or remValue
                    val value = (zz ushr 1) xor -(zz and 1L)
                    residues[zi++] = value
                }
            }
            succeeded = true
            return residues
        } finally {
            if (!succeeded) residues.close()
        }
    }

    private fun i32(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8) or
            ((data[pos + 2].toInt() and 0xff) shl 16) or ((data[pos + 3].toInt() and 0xff) shl 24)

    private class BlockWorkspace(ch: Int, maxBlk: Int, maxOrder: Int) {
        val block = Array(ch) { LongArray(maxBlk) }
        val r = LongArray(maxBlk)
        val cross = LongArray(maxBlk)
        val revCoeffs = IntArray(maxOrder.coerceAtLeast(1))
        val history = LongArray(maxOrder.coerceAtLeast(1) + maxBlk)
    }

    private fun decodeV5(data: ByteSource, cancelled: AtomicBoolean, cacheDir: File?): DecodedAudio {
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
        val tags = if (tlen > 0) parseTags(data.copyRange(40, tlen)) else emptyMap()
        val art = if (alen > 0) {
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

        val tch = nBlks * ch
        val blens: IntArray
        val smodes: IntArray
        val od: IntArray
        val sh: IntArray
        val hc: IntArray
        val lmodes: IntArray
        val tself: Int
        val ctaps = if (crad > 0) 2 * crad + 1 else 0
        val scfs: IntArray
        val ccfs: IntArray
        run {
            val meta = if (blobLengths[0] > 0) xzBytes(data, blobOffsets[0], blobLengths[0], cancelled) else ByteArray(0)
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
        }

        val warmFrames: LongArray = run {
            val warm = if (blobLengths[2] > 0) xzBytes(data, blobOffsets[2], blobLengths[2], cancelled) else ByteArray(0)
            val warmElem = if (sw <= 3) 4 else 8
            if (warm.size < tself * warmElem) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
            if (sw <= 3) {
                LongArray(tself) { i -> i32(warm, i * 4).toLong() }
            } else {
                LongArray(tself) { i -> u64(warm, i * 8) }
            }
        }

        val totalResiduals = frames * ch - tself
        val residue: ResidueBuffer = if (emode == 0) {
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
        } else if (cacheDir != null) {
            // Sequential single-dictionary LZMA2 inflation directly to temporary mmap files (~0 B JVM heap).
            val allK = run {
                val kRaw = if (blobLengths[1] > 0) xzBytes(data, blobOffsets[1], blobLengths[1], cancelled) else ByteArray(0)
                RiceK.decodeKDelta(kRaw)
            }
            val qMain = xzToByteSource(data, blobOffsets[3], blobLengths[3], cancelled, cacheDir)
            try {
                val qEsc = xzToByteSource(data, blobOffsets[4], blobLengths[4], cancelled, cacheDir)
                try {
                    val rem = if ((fbyte and 1) != 0) {
                        xzToByteSource(data, blobOffsets[5], blobLengths[5], cancelled, cacheDir)
                    } else {
                        SubByteSource(data, blobOffsets[5], blobLengths[5])
                    }
                    try {
                        unpackResidues(
                            qMain = qMain,
                            qEsc = qEsc,
                            rem = rem,
                            emode = emode,
                            allK = allK,
                            blens = blens,
                            orders = od,
                            ch = ch,
                            psz = psz,
                            channelMajor = true,
                            compact = sw <= 3,
                            cacheDir = cacheDir,
                        )
                    } finally {
                        rem.close()
                    }
                } finally {
                    qEsc.close()
                }
            } finally {
                qMain.close()
            }
        } else {
            // In-memory parallel blob inflation for desktop/JVM callers without cacheDir.
            val indices = intArrayOf(1, 3, 4, 5)
            val sources = arrayOfNulls<ByteSource>(6)
            try {
                parallelFor(indices.size) { k ->
                    val idx = indices[k]
                    sources[idx] = if (blobLengths[idx] == 0) {
                        ArrayByteSource(ByteArray(0))
                    } else if (idx == 5 && (fbyte and 1) == 0) {
                        SubByteSource(data, blobOffsets[5], blobLengths[5])
                    } else {
                        ArrayByteSource(xzBytes(data, blobOffsets[idx], blobLengths[idx], cancelled))
                    }
                }
                val kBlob = sources[1]!!
                val allK = RiceK.decodeKDelta(kBlob.copyRange(0, kBlob.size))
                sources[1] = null
                kBlob.close()
                unpackResidues(
                    qMain = sources[3]!!,
                    qEsc = sources[4]!!,
                    rem = sources[5]!!,
                    emode = emode,
                    allK = allK,
                    blens = blens,
                    orders = od,
                    ch = ch,
                    psz = psz,
                    channelMajor = true,
                    compact = sw <= 3,
                    cacheDir = null,
                )
            } finally {
                sources.forEach { it?.close() }
            }
        }

        val (pcm, pcmFile) = residue.use { resBuf ->
            val residueOffsets = IntArray(tch)
            val scfOffsets = IntArray(tch)
            val ccfOffsets = IntArray(tch)
            val warmOffsets = IntArray(tch)
            var sp = 0
            var cp = 0
            var wp = 0
            for (b in 0 until nBlks) for (c in 0 until ch) {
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
            var rp = 0
            for (c in 0 until ch) for (b in 0 until nBlks) {
                val idx = b * ch + c
                residueOffsets[idx] = rp
                rp += blens[b] - od[idx]
            }

            parallelFor(tch) { idx ->
                val mode = lmodes[idx]
                if (mode > 0) {
                    check(cancelled)
                    val start = residueOffsets[idx]
                    val length = blens[idx / ch] - od[idx]
                    val decoded = LongArray(length) { resBuf[start + it] }
                    when (mode) {
                        1 -> LmsDecoder.lmsDecodeStageInPlace(decoded, 16, 10)
                        2 -> LmsDecoder.lmsDecodeStageInPlace(decoded, 16, 8)
                        3 -> LmsDecoder.lmsDecodeStageInPlace(decoded, 32, 9)
                        4 -> LmsDecoder.lmsDecodeStageInPlace(decoded, 64, 10)
                        5 -> LmsDecoder.lmsDecodeStageInPlace(decoded, 64, 8)
                        6 -> {
                            LmsDecoder.lmsDecodeStageInPlace(decoded, 64, 10)
                            LmsDecoder.lmsDecodeStageInPlace(decoded, 16, 10)
                        }
                        7 -> {
                            LmsDecoder.lmsDecodeStageInPlace(decoded, 64, 9)
                            LmsDecoder.lmsDecodeStageInPlace(decoded, 16, 8)
                        }
                    }
                    for (i in 0 until length) resBuf[start + i] = decoded[i]
                }
            }

            fun decodeBlockInto(b: Int, ws: BlockWorkspace) {
                val len = blens[b]
                for (c in 0 until ch) {
                    val idx = b * ch + c
                    val order = od[idx]
                    val wOff = warmOffsets[idx]
                    for (t in 0 until order) ws.r[t] = warmFrames[wOff + t]
                    val residueStart = residueOffsets[idx]
                    for (t in order until len) ws.r[t] = resBuf[residueStart + t - order]
                    val cross = if (c == 1 && hc[idx] != 0) {
                        val cOff = ccfOffsets[idx]
                        for (t in 0 until len) {
                            var acc = 0L
                            for (j in 0 until ctaps) {
                                val source = t - crad + j
                                val v = if (source in 0 until len) ws.block[0][source] else 0L
                                acc += ccfs[cOff + j].toLong() * v
                            }
                            ws.cross[t] = acc
                        }
                        ws.cross
                    } else {
                        null
                    }
                    LpcDecoder.decodeLpcInto(
                        residual = ws.r,
                        frameCount = len,
                        order = order,
                        shift = sh[idx],
                        scfs = scfs,
                        scfOffset = scfOffsets[idx],
                        cross = cross,
                        reversedCoeffsScratch = ws.revCoeffs,
                        historyScratch = ws.history,
                        out = ws.block[c],
                    )
                }
                if (ch == 2) {
                    when (smodes[b]) {
                        2 -> for (t in 0 until len) {
                            val left = ws.block[0][t]
                            ws.block[0][t] = ws.block[1][t]
                            ws.block[1][t] = left
                        }
                        3 -> for (t in 0 until len) {
                            val right = ws.block[1][t]
                            val middle = ws.block[0][t] - (right shr 1)
                            ws.block[0][t] = middle + right
                            ws.block[1][t] = middle
                        }
                    }
                }
            }

            val maxBlk = blens.maxOrNull() ?: 0
            val maxOrder = od.maxOrNull() ?: 0
            val wantBytes = frames.toLong() * ch.toLong() * sw.toLong()
            if (cacheDir != null) {
                writePcmSink(cacheDir, wantBytes) { out ->
                    val ws = BlockWorkspace(ch, maxBlk, maxOrder)
                    val scratchPcm = ByteArray(maxBlk * ch * sw)
                    for (b in 0 until nBlks) {
                        check(cancelled)
                        val len = blens[b]
                        decodeBlockInto(b, ws)
                        PcmCodec.writeInterleavedPcm(ws.block, len, sw, scratchPcm, 0)
                        out.write(scratchPcm, 0, len * ch * sw)
                    }
                }
            } else {
                val frameOffsets = IntArray(nBlks)
                var frameOffset = 0
                for (b in 0 until nBlks) {
                    frameOffsets[b] = frameOffset
                    frameOffset += blens[b]
                }
                val memPcm = ByteArray(Math.toIntExact(wantBytes))
                val tlWorkspace = ThreadLocal.withInitial { BlockWorkspace(ch, maxBlk, maxOrder) }
                parallelFor(nBlks) { b ->
                    check(cancelled)
                    val ws = tlWorkspace.get()!!
                    decodeBlockInto(b, ws)
                    PcmCodec.writeInterleavedPcm(ws.block, blens[b], sw, memPcm, frameOffsets[b])
                }
                memPcm to null
            }
        }

        check(cancelled)
        val metadata = baseMeta(5, ch, sw, sr, frames, "v5 Decoder").toMutableMap()
        metadata["tags"] = tags
        metadata["art_bytes"] = art
        metadata["encoder_generation"] = tags["encoder_generation"]
        metadata["encoder_backend"] = tags["encoder_backend"]
        metadata["encoder_mode"] = tags["encoder_mode"]
        return DecodedAudio(metadata, ch, sw, sr, frames, pcm, pcmFile)
    }

    private fun parseTags(raw: ByteArray): Map<String, Any?> =
        FlatTagJson.parse(raw).mapValues { it.value as Any? }
}

object SevenZlafProbe {
    fun peekAudioInfo(data: ByteArray, name: String = ""): ProbeInfo {
        if (data.size < 22) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val magic = data.copyOfRange(0, 6)
        val prefixOk = magic[0] == 0x37.toByte() && magic[1] == 0x5a.toByte() &&
            magic[2] == 0x4c.toByte() && magic[3] == 0x41.toByte() && magic[4] == 0x46.toByte()
        if (!prefixOk) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val version = when (val v = magic[5].toInt() and 0xff) {
            in 1..5 -> v
            else -> throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).coerceIn(0L, Int.MAX_VALUE.toLong()).toInt()
        return ProbeInfo(version, ch, sw, sr, frames, if (sr > 0) frames.toDouble() / sr else 0.0)
    }

    private fun u16(data: ByteArray, pos: Int) =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)
    private fun u32(data: ByteArray, pos: Int) =
        (u16(data, pos).toLong() or (u16(data, pos + 2).toLong() shl 16)) and 0xffffffffL
    private fun u64(data: ByteArray, pos: Int): Long =
        u32(data, pos) or (u32(data, pos + 4) shl 32)
}
