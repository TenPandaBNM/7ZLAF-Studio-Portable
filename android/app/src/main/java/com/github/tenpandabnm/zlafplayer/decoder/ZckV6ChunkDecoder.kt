package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.XZInputStream
import java.io.ByteArrayInputStream
import java.io.IOException
import java.util.concurrent.atomic.AtomicReference

/**
 * Pure-Kotlin decoder for `7ZLAF\x06` Case B audio chunks (`'Z','C','K',0x06`).
 *
 * Strictly enforces bounds matching the frozen C++/Kotlin wire format:
 * - `frame_count` in `1..262144`
 * - `channels` in `1..8`
 * - `bit_depth` in `{8, 16, 24, 32}`
 * - `decorr_mode` in `0..3` (1..3 valid only when `channels == 2`)
 * - `comp_flags` in `{0x00, 0x01}` (raw or `.xz` LZMA2)
 * - `uncompressed_inner_bytes` `<= 16 MiB`
 */
object ZckV6ChunkDecoder {
    /** Fixed size in bytes of the little-endian ZCK6 chunk header. */
    const val HEADER_BYTES = 16

    /** Maximum permitted sample frames per chunk (`262,144`). */
    const val MAX_FRAME_COUNT = 262_144

    /** Maximum permitted audio channels per chunk (`8`). */
    const val MAX_CHANNELS = 8

    /** Upper bound in bytes on the decompressed inner payload (`16 MiB`). */
    const val MAX_INNER_BYTES = 16 * 1024 * 1024

    /** Maximum LPC predictor order supported in sub-mode 2 (`12`). */
    const val MAX_LPC_ORDER = 12

    /** Minimum Rice partition size in samples (`16`). */
    const val MIN_PART_SIZE = 16

    /** Maximum Golomb-Rice parameter `k` (`30`). */
    const val MAX_RICE_K = 30
    private const val XZ_MEM_LIMIT_KIB = 64 * 1024
    private const val PARALLEL_STEREO_MIN_FRAMES = 16_384

    /** Four-byte ZCK6 chunk magic signature (`'Z','C','K',0x06`). */
    val MAGIC = byteArrayOf('Z'.code.toByte(), 'C'.code.toByte(), 'K'.code.toByte(), 0x06)

    /**
     * Parsed and validated 16-byte ZCK6 chunk header.
     *
     * @property frameCount Number of audio frames in the chunk (`1..MAX_FRAME_COUNT`).
     * @property channels Channel count (`1..MAX_CHANNELS`).
     * @property bitDepth PCM bit depth (`8`, `16`, `24`, or `32`).
     * @property decorrMode Stereo decorrelation mode (`0` independent, `1` Left-Side, `2` Right-Side, `3` Mid-Side).
     * @property compFlags Inner payload compression (`0x00` raw uncompressed, `0x01` `.xz` LZMA2).
     * @property uncompressedInnerBytes Exact expected byte size of the inner payload (`1..MAX_INNER_BYTES`).
     */
    data class ChunkHeader(
        val frameCount: Int,
        val channels: Int,
        val bitDepth: Int,
        val decorrMode: Int,
        val compFlags: Int,
        val uncompressedInnerBytes: Int,
    ) {
        /** Bytes per PCM sample (`bitDepth / 8`, in `1..4`). */
        val sampleWidth: Int get() = bitDepth / 8
    }

    /**
     * Decoded ZCK6 chunk containing its validated [header] and planar per-channel signed PCM samples.
     *
     * @property header Parsed chunk header metadata.
     * @property channels Planar sample arrays (`channels.size == header.channels`, each with at least
     *   `header.frameCount` valid entries starting at index `0`).
     */
    data class DecodedChunk(
        val header: ChunkHeader,
        val channels: Array<LongArray>,
    )

    /**
     * Checks whether [data] starting at [offset] begins with the 4-byte [MAGIC] (`'Z','C','K',0x06`) header.
     *
     * @param data Source buffer.
     * @param offset Byte offset within [data] to test.
     * @return `true` if at least 4 bytes remain from [offset] and match [MAGIC].
     */
    fun isZckMagic(data: ByteArray, offset: Int = 0): Boolean =
        data.size - offset >= 4 &&
            data[offset] == MAGIC[0] &&
            data[offset + 1] == MAGIC[1] &&
            data[offset + 2] == MAGIC[2] &&
            data[offset + 3] == MAGIC[3]

    /**
     * Parses and validates the 16-byte little-endian ZCK6 chunk header at `data[offset until offset + length]`.
     *
     * @param data Buffer containing the encoded chunk.
     * @param offset Start offset of the chunk header in [data].
     * @param length Available byte length from [offset].
     * @return Validated [ChunkHeader].
     * @throws IllegalArgumentException If the header is truncated, magic mismatches, or any field violates wire bounds.
     */
    fun parseHeader(data: ByteArray, offset: Int = 0, length: Int = data.size - offset): ChunkHeader {
        if (length < HEADER_BYTES || offset < 0 || offset > data.size - HEADER_BYTES) {
            throw IllegalArgumentException("Truncated ZCK6 chunk header")
        }
        if (!isZckMagic(data, offset)) {
            throw IllegalArgumentException("Invalid ZCK6 chunk magic")
        }
        val frameCountLong = readU32Le(data, offset + 4)
        if (frameCountLong !in 1L..MAX_FRAME_COUNT.toLong()) {
            throw IllegalArgumentException("Invalid ZCK6 frame_count: $frameCountLong")
        }
        val channels = data[offset + 8].toInt() and 0xFF
        if (channels !in 1..MAX_CHANNELS) {
            throw IllegalArgumentException("Invalid ZCK6 channels: $channels")
        }
        val bitDepth = data[offset + 9].toInt() and 0xFF
        if (bitDepth != 8 && bitDepth != 16 && bitDepth != 24 && bitDepth != 32) {
            throw IllegalArgumentException("Invalid ZCK6 bit_depth: $bitDepth")
        }
        val decorrMode = data[offset + 10].toInt() and 0xFF
        if (decorrMode !in 0..3 || (decorrMode != 0 && channels != 2)) {
            throw IllegalArgumentException("Invalid ZCK6 decorr_mode $decorrMode for $channels channels")
        }
        val compFlags = data[offset + 11].toInt() and 0xFF
        if (compFlags != 0 && compFlags != 1) {
            throw IllegalArgumentException("Unsupported ZCK6 comp_flags: $compFlags")
        }
        val uncompressedLong = readU32Le(data, offset + 12)
        if (uncompressedLong <= 0L || uncompressedLong > MAX_INNER_BYTES.toLong()) {
            throw IllegalArgumentException("Invalid ZCK6 uncompressed_inner_bytes: $uncompressedLong")
        }
        return ChunkHeader(
            frameCount = frameCountLong.toInt(),
            channels = channels,
            bitDepth = bitDepth,
            decorrMode = decorrMode,
            compFlags = compFlags,
            uncompressedInnerBytes = uncompressedLong.toInt(),
        )
    }

    /**
     * Decodes a complete ZCK6 chunk into planar per-channel signed PCM samples.
     *
     * Decompresses the inner payload (raw or exact-length `.xz`), decodes each channel block
     * (optionally parallelizing stereo chunks with `>= 16,384` frames on devices with `>= 2`
     * usable logical cores), verifies zero trailing bytes, and applies inverse stereo decorrelation.
     *
     * @param chunkBytes Buffer holding the ZCK6 header and payload.
     * @param offset Byte offset of the chunk start in [chunkBytes].
     * @param length Total byte length of the chunk (header + payload).
     * @param allowParallelChannels Enables a background worker thread (`ZlafZckCh1`) for large stereo chunks.
     * @param reuseChannels Optional caller-owned planar buffers reused when channel count and capacities suffice.
     * @return [DecodedChunk] with validated header and decoded planar samples.
     * @throws IllegalArgumentException If header, XZ stream, channel framing, or trailing byte checks fail.
     */
    fun decodeChunk(
        chunkBytes: ByteArray,
        offset: Int = 0,
        length: Int = chunkBytes.size - offset,
        allowParallelChannels: Boolean = true,
        reuseChannels: Array<LongArray>? = null,
    ): DecodedChunk {
        val header = parseHeader(chunkBytes, offset, length)
        val payloadOffset = offset + HEADER_BYTES
        val payloadLen = length - HEADER_BYTES
        if (payloadLen <= 0) {
            throw IllegalArgumentException("Empty ZCK6 chunk payload")
        }
        val inner: ByteArray
        val innerStart: Int
        val innerEnd: Int
        if (header.compFlags == 0) {
            if (payloadLen != header.uncompressedInnerBytes) {
                throw IllegalArgumentException(
                    "ZCK6 raw payload length mismatch: expected ${header.uncompressedInnerBytes}, got $payloadLen",
                )
            }
            inner = chunkBytes
            innerStart = payloadOffset
            innerEnd = payloadOffset + payloadLen
        } else {
            inner = decompressXzExact(chunkBytes, payloadOffset, payloadLen, header.uncompressedInnerBytes)
            innerStart = 0
            innerEnd = inner.size
        }

        val n = header.frameCount
        val channelSamples = if (
            reuseChannels != null &&
            reuseChannels.size == header.channels &&
            reuseChannels.all { it.size >= n }
        ) {
            reuseChannels
        } else {
            Array(header.channels) { LongArray(n) }
        }

        if (allowParallelChannels &&
            header.channels == 2 &&
            n >= PARALLEL_STEREO_MIN_FRAMES &&
            HardwareCapabilities.snapshot().usableLogicalCores >= 2
        ) {
            val ch0End = scanChannelBlockEnd(inner, innerStart, innerEnd, n)
            val ch1End = scanChannelBlockEnd(inner, ch0End, innerEnd, n)
            if (ch1End != innerEnd) {
                throw IllegalArgumentException(
                    "Trailing bytes in ZCK6 inner payload: consumed ${ch1End - innerStart} of ${innerEnd - innerStart}",
                )
            }
            val workerError = AtomicReference<Throwable?>(null)
            val ch1Thread = Thread(
                {
                    try {
                        decodeChannelBlock(inner, ch0End, innerEnd, n, channelSamples[1])
                    } catch (t: Throwable) {
                        workerError.set(t)
                    }
                },
                "ZlafZckCh1",
            ).apply {
                isDaemon = true
                start()
            }
            try {
                decodeChannelBlock(inner, innerStart, innerEnd, n, channelSamples[0])
            } catch (t: Throwable) {
                workerError.compareAndSet(null, t)
            } finally {
                runCatching { ch1Thread.join() }
            }
            workerError.get()?.let { throw it }
        } else {
            var pos = innerStart
            for (ch in 0 until header.channels) {
                pos = decodeChannelBlock(inner, pos, innerEnd, n, channelSamples[ch])
            }
            if (pos != innerEnd) {
                throw IllegalArgumentException(
                    "Trailing bytes in ZCK6 inner payload: consumed ${pos - innerStart} of ${innerEnd - innerStart}",
                )
            }
        }

        if (header.channels == 2 && header.decorrMode != 0) {
            inverseDecorrelateStereo(channelSamples[0], channelSamples[1], n, header.decorrMode)
        }
        return DecodedChunk(header, channelSamples)
    }

    /**
     * Decodes a ZCK6 chunk and packs its planar samples directly into interleaved little-endian PCM bytes.
     *
     * @param chunkBytes Buffer holding the encoded ZCK6 chunk.
     * @param offset Start byte offset in [chunkBytes].
     * @param length Byte length of the chunk.
     * @return Newly allocated interleaved PCM byte array of size `frameCount * channels * sampleWidth`.
     * @throws IllegalArgumentException If the chunk header or payload is malformed.
     */
    fun decodeChunkToInterleavedPcm(
        chunkBytes: ByteArray,
        offset: Int = 0,
        length: Int = chunkBytes.size - offset,
    ): ByteArray {
        val decoded = decodeChunk(chunkBytes, offset, length)
        val sw = decoded.header.sampleWidth
        val out = ByteArray(decoded.header.frameCount * decoded.header.channels * sw)
        PcmCodec.writeInterleavedPcm(decoded.channels, decoded.header.frameCount, sw, out, 0)
        return out
    }

    /**
     * Decompresses an `.xz` (LZMA2) inner payload enforcing a 64 MiB memory limit and exact output size.
     *
     * Rejects both truncated streams (fewer than [expectedBytes]) and overlong streams (extra data
     * beyond [expectedBytes]) to guard against malformed chunks or decompression bombs.
     *
     * @throws IllegalArgumentException If decompression fails or output length does not match [expectedBytes].
     */
    private fun decompressXzExact(
        data: ByteArray,
        offset: Int,
        length: Int,
        expectedBytes: Int,
    ): ByteArray {
        val out = ByteArray(expectedBytes)
        var written = 0
        try {
            XZInputStream(ByteArrayInputStream(data, offset, length), XZ_MEM_LIMIT_KIB).use { xz ->
                while (written < expectedBytes) {
                    val read = xz.read(out, written, expectedBytes - written)
                    if (read < 0) break
                    if (read == 0) continue
                    written += read
                }
                if (written == expectedBytes && xz.read() != -1) {
                    throw IllegalArgumentException("ZCK6 XZ stream exceeds declared uncompressed_inner_bytes ($expectedBytes)")
                }
            }
        } catch (e: IOException) {
            throw IllegalArgumentException("Corrupt ZCK6 XZ stream: ${e.message}", e)
        }
        if (written != expectedBytes) {
            throw IllegalArgumentException("ZCK6 XZ stream truncated: expected $expectedBytes bytes, got $written")
        }
        return out
    }

    /**
     * Validates framing and locates the end byte offset of a single encoded channel block without
     * decoding samples, enabling concurrent stereo decoding of channels 0 and 1.
     *
     * @return Exclusive end offset in [inner] immediately following this channel block.
     * @throws IllegalArgumentException If the channel sub-mode or section lengths are invalid or truncated.
     */
    private fun scanChannelBlockEnd(inner: ByteArray, startPos: Int, endPos: Int, n: Int): Int {
        if (startPos >= endPos) throw IllegalArgumentException("Truncated ZCK6 channel sub_mode")
        var pos = startPos
        val subMode = inner[pos++].toInt() and 0xFF
        return when (subMode) {
            0 -> {
                if (endPos - pos < 8) throw IllegalArgumentException("Truncated ZCK6 Constant block")
                pos + 8
            }
            1 -> {
                if (pos >= endPos) throw IllegalArgumentException("Truncated ZCK6 BytePlanes elem_bytes")
                val elemBytes = inner[pos++].toInt() and 0xFF
                if (elemBytes !in 1..5) throw IllegalArgumentException("Invalid ZCK6 BytePlanes elem_bytes: $elemBytes")
                val needed = elemBytes.toLong() * n.toLong()
                if ((endPos - pos).toLong() < needed) throw IllegalArgumentException("Truncated ZCK6 BytePlanes payload")
                pos + needed.toInt()
            }
            2 -> {
                if (endPos - pos < 4) throw IllegalArgumentException("Truncated ZCK6 LpcLmsRice header")
                val lpcOrder = inner[pos++].toInt() and 0xFF
                val useLms = inner[pos++].toInt() and 0xFF
                val partSize = readU16Le(inner, pos)
                pos += 2
                if (lpcOrder > MAX_LPC_ORDER || lpcOrder > n) {
                    throw IllegalArgumentException("Invalid ZCK6 lpc_order: $lpcOrder (n=$n)")
                }
                if (useLms != 0 && useLms != 1) {
                    throw IllegalArgumentException("Invalid ZCK6 use_lms: $useLms")
                }
                if (partSize < MIN_PART_SIZE) {
                    throw IllegalArgumentException("Invalid ZCK6 part_size: $partSize")
                }
                val fixedBytes = lpcOrder.toLong() * 10L
                val r = n - lpcOrder
                val pCount = if (r == 0) 0 else (r + partSize - 1) / partSize
                val skipMeta = fixedBytes + pCount.toLong()
                if ((endPos - pos).toLong() < skipMeta) {
                    throw IllegalArgumentException("Truncated ZCK6 LPC/Rice header")
                }
                pos += skipMeta.toInt()
                if (endPos - pos < 4) throw IllegalArgumentException("Truncated ZCK6 q_nibbles_len")
                val qNibblesLen = readU32Le(inner, pos)
                pos += 4
                val expectedQNibbles = (r + 1) / 2
                if (qNibblesLen != expectedQNibbles.toLong() || (endPos - pos).toLong() < qNibblesLen) {
                    throw IllegalArgumentException("Invalid ZCK6 q_nibbles_len: $qNibblesLen (expected $expectedQNibbles)")
                }
                pos += qNibblesLen.toInt()
                if (endPos - pos < 4) throw IllegalArgumentException("Truncated ZCK6 esc_len")
                val escLen = readU32Le(inner, pos)
                pos += 4
                if ((endPos - pos).toLong() < escLen) throw IllegalArgumentException("Truncated ZCK6 esc_bytes")
                pos += escLen.toInt()
                if (endPos - pos < 4) throw IllegalArgumentException("Truncated ZCK6 rem_len")
                val remLen = readU32Le(inner, pos)
                pos += 4
                if ((endPos - pos).toLong() < remLen) throw IllegalArgumentException("Truncated ZCK6 rem_bytes")
                pos + remLen.toInt()
            }
            else -> throw IllegalArgumentException("Unknown ZCK6 channel sub_mode: $subMode")
        }
    }

    /**
     * Reads a channel's 1-byte `sub_mode` tag (`0` Constant, `1` BytePlanes, `2` LpcLmsRice) and
     * dispatches decoding of [n] samples into [out].
     *
     * @return Exclusive end byte offset in [inner] consumed by this channel block.
     */
    private fun decodeChannelBlock(
        inner: ByteArray,
        startPos: Int,
        endPos: Int,
        n: Int,
        out: LongArray,
    ): Int {
        if (startPos >= endPos) throw IllegalArgumentException("Truncated ZCK6 channel sub_mode")
        var pos = startPos
        val subMode = inner[pos++].toInt() and 0xFF
        return when (subMode) {
            0 -> decodeConstant(inner, pos, endPos, n, out)
            1 -> decodeBytePlanes(inner, pos, endPos, n, out)
            2 -> decodeLpcLmsRice(inner, pos, endPos, n, out)
            else -> throw IllegalArgumentException("Unknown ZCK6 channel sub_mode: $subMode")
        }
    }

    /**
     * Decodes sub-mode `0` (Constant): fills `out[0 until n]` with a single signed 64-bit LE value.
     */
    private fun decodeConstant(inner: ByteArray, startPos: Int, endPos: Int, n: Int, out: LongArray): Int {
        if (endPos - startPos < 8) throw IllegalArgumentException("Truncated ZCK6 Constant block")
        val value = readI64Le(inner, startPos)
        out.fill(value, 0, n)
        return startPos + 8
    }

    /**
     * Decodes sub-mode `1` (BytePlanes): reassembles `1..5` byte-striped planar slices (LSB plane
     * first) and sign-extends each `elemBytes`-wide sample into `out[0 until n]`.
     */
    private fun decodeBytePlanes(inner: ByteArray, startPos: Int, endPos: Int, n: Int, out: LongArray): Int {
        var pos = startPos
        if (pos >= endPos) throw IllegalArgumentException("Truncated ZCK6 BytePlanes elem_bytes")
        val elemBytes = inner[pos++].toInt() and 0xFF
        if (elemBytes !in 1..5) throw IllegalArgumentException("Invalid ZCK6 BytePlanes elem_bytes: $elemBytes")
        val needed = elemBytes.toLong() * n.toLong()
        if ((endPos - pos).toLong() < needed) {
            throw IllegalArgumentException("Truncated ZCK6 BytePlanes payload")
        }
        when (elemBytes) {
            2 -> {
                val p1 = pos + n
                for (i in 0 until n) {
                    val v = (inner[pos + i].toLong() and 0xFFL) or
                        ((inner[p1 + i].toLong() and 0xFFL) shl 8)
                    out[i] = (v shl 48) shr 48
                }
            }
            3 -> {
                val p1 = pos + n
                val p2 = p1 + n
                for (i in 0 until n) {
                    val v = (inner[pos + i].toLong() and 0xFFL) or
                        ((inner[p1 + i].toLong() and 0xFFL) shl 8) or
                        ((inner[p2 + i].toLong() and 0xFFL) shl 16)
                    out[i] = (v shl 40) shr 40
                }
            }
            4 -> {
                val p1 = pos + n
                val p2 = p1 + n
                val p3 = p2 + n
                for (i in 0 until n) {
                    val v = (inner[pos + i].toLong() and 0xFFL) or
                        ((inner[p1 + i].toLong() and 0xFFL) shl 8) or
                        ((inner[p2 + i].toLong() and 0xFFL) shl 16) or
                        ((inner[p3 + i].toLong() and 0xFFL) shl 24)
                    out[i] = (v shl 32) shr 32
                }
            }
            else -> {
                val signShift = 64 - elemBytes * 8
                for (i in 0 until n) {
                    var v = 0L
                    for (b in 0 until elemBytes) {
                        val byteVal = inner[pos + b * n + i].toLong() and 0xFFL
                        v = v or (byteVal shl (b * 8))
                    }
                    out[i] = (v shl signShift) shr signShift
                }
            }
        }
        return pos + needed.toInt()
    }

    /** Clamps a ZCK6 adaptive LMS tap weight to `[-4096, 4096]`. */
    private fun clamp4096(v: Long): Long =
        if (v > 4096L) 4096L else if (v < -4096L) -4096L else v

    /**
     * Decodes sub-mode `2` (LpcLmsRice) into `out[0 until n]`.
     *
     * Wire layout after `sub_mode`:
     * 1. Header (`lpc_order: u8`, `use_lms: u8`, `part_size: u16le`).
     * 2. Quantized Q12 LPC coefficients (`lpc_order * i16le`) and warm-up samples (`lpc_order * i64le`).
     * 3. Per-partition Golomb-Rice parameters `rice_k[pCount]` (`0..30`).
     * 4. Length-prefixed nibble-packed quotients (`q_nibbles`, low nibble = even sample), unsigned
     *    LEB128 escape quotients (`esc_bytes`, used when nibble == 15), and LSB-first Rice remainders (`rem_bytes`).
     *
     * Residuals are un-zigzagged from `(q << k) | rem`, added to the Q12 rounded LPC prediction
     * (`(dot + 2048) >> 12`), and optionally combined with a dual-bank (4-tap fast step ±4 + 8-tap
     * slow step ±2) Q10 sign-sign LMS predictor operating on LPC prediction errors.
     *
     * @return Exclusive end byte offset in [inner] consumed by this channel block.
     * @throws IllegalArgumentException If any header field, Rice parameter, or bitstream section is invalid/truncated.
     */
    private fun decodeLpcLmsRice(inner: ByteArray, startPos: Int, endPos: Int, n: Int, out: LongArray): Int {
        var pos = startPos
        if (endPos - pos < 4) throw IllegalArgumentException("Truncated ZCK6 LpcLmsRice header")
        val lpcOrder = inner[pos++].toInt() and 0xFF
        val useLms = inner[pos++].toInt() and 0xFF
        val partSize = readU16Le(inner, pos)
        pos += 2
        if (lpcOrder > MAX_LPC_ORDER || lpcOrder > n) {
            throw IllegalArgumentException("Invalid ZCK6 lpc_order: $lpcOrder (n=$n)")
        }
        if (useLms != 0 && useLms != 1) {
            throw IllegalArgumentException("Invalid ZCK6 use_lms: $useLms")
        }
        if (partSize < MIN_PART_SIZE) {
            throw IllegalArgumentException("Invalid ZCK6 part_size: $partSize")
        }

        val qlpcBytes = lpcOrder * 2
        val warmupBytes = lpcOrder * 8
        if (endPos - pos < qlpcBytes + warmupBytes) {
            throw IllegalArgumentException("Truncated ZCK6 LPC coefficients/warmup")
        }
        val qlpc = LongArray(lpcOrder) { j -> readI16Le(inner, pos + j * 2).toLong() }
        pos += qlpcBytes
        for (j in 0 until lpcOrder) {
            out[j] = readI64Le(inner, pos + j * 8)
        }
        pos += warmupBytes

        val r = n - lpcOrder
        val pCount = if (r == 0) 0 else (r + partSize - 1) / partSize
        if (endPos - pos < pCount) {
            throw IllegalArgumentException("Truncated ZCK6 rice_k array")
        }
        val riceK = IntArray(pCount) { p ->
            val k = inner[pos + p].toInt() and 0xFF
            if (k > MAX_RICE_K) throw IllegalArgumentException("Invalid ZCK6 rice_k: $k")
            k
        }
        pos += pCount

        if (endPos - pos < 4) throw IllegalArgumentException("Truncated ZCK6 q_nibbles_len")
        val qNibblesLenLong = readU32Le(inner, pos)
        pos += 4
        val expectedQNibbles = (r + 1) / 2
        if (qNibblesLenLong != expectedQNibbles.toLong() || (endPos - pos).toLong() < qNibblesLenLong) {
            throw IllegalArgumentException("Invalid ZCK6 q_nibbles_len: $qNibblesLenLong (expected $expectedQNibbles)")
        }
        val qNibblesPos = pos
        val qNibblesLen = qNibblesLenLong.toInt()
        pos += qNibblesLen

        if (endPos - pos < 4) throw IllegalArgumentException("Truncated ZCK6 esc_len")
        val escLenLong = readU32Le(inner, pos)
        pos += 4
        if ((endPos - pos).toLong() < escLenLong) {
            throw IllegalArgumentException("Truncated ZCK6 esc_bytes")
        }
        val escPos = pos
        val escLen = escLenLong.toInt()
        pos += escLen

        if (endPos - pos < 4) throw IllegalArgumentException("Truncated ZCK6 rem_len")
        val remLenLong = readU32Le(inner, pos)
        pos += 4
        if ((endPos - pos).toLong() < remLenLong) {
            throw IllegalArgumentException("Truncated ZCK6 rem_bytes")
        }
        val remPos = pos
        val remLen = remLenLong.toInt()
        pos += remLen

        // Register-buffered cursor state — zero closure capture / Ref$IntRef boxing.
        var escCursor = escPos
        val escEnd = escPos + escLen
        var remCursor = remPos
        val remEnd = remPos + remLen
        var bitBuf = 0L
        var bitCnt = 0

        val c0 = if (lpcOrder > 0) qlpc[0] else 0L
        val c1 = if (lpcOrder > 1) qlpc[1] else 0L
        val c2 = if (lpcOrder > 2) qlpc[2] else 0L
        val c3 = if (lpcOrder > 3) qlpc[3] else 0L
        val c4 = if (lpcOrder > 4) qlpc[4] else 0L
        val c5 = if (lpcOrder > 5) qlpc[5] else 0L
        val c6 = if (lpcOrder > 6) qlpc[6] else 0L
        val c7 = if (lpcOrder > 7) qlpc[7] else 0L
        val c8 = if (lpcOrder > 8) qlpc[8] else 0L
        val c9 = if (lpcOrder > 9) qlpc[9] else 0L
        val c10 = if (lpcOrder > 10) qlpc[10] else 0L
        val c11 = if (lpcOrder > 11) qlpc[11] else 0L

        if (useLms == 0) {
            var ri = 0
            for (part in 0 until pCount) {
                val partEnd = minOf(r, ri + partSize)
                val k = riceK[part]
                val kMask = if (k == 0) 0L else (1L shl k) - 1L
                while (ri < partEnd) {
                    val packed = inner[qNibblesPos + (ri ushr 1)].toInt() and 0xFF
                    val nibble = if ((ri and 1) == 0) (packed and 0x0F) else (packed ushr 4)
                    val q: Long
                    if (nibble == 15) {
                        var escVal = 0L
                        var shift = 0
                        while (true) {
                            if (escCursor >= escEnd) throw IllegalArgumentException("Truncated ZCK6 escape LEB128")
                            val b = inner[escCursor++].toInt() and 0xFF
                            escVal = escVal or ((b and 0x7F).toLong() shl shift)
                            if ((b and 0x80) == 0) break
                            shift += 7
                            if (shift >= 64) throw IllegalArgumentException("ZCK6 escape LEB128 exceeds 64 bits")
                        }
                        q = 15L + escVal
                    } else {
                        q = nibble.toLong()
                    }
                    val rem: Long
                    if (k == 0) {
                        rem = 0L
                    } else {
                        if (bitCnt < k) {
                            if (remEnd - remCursor >= 4 && bitCnt <= 32) {
                                val word = (inner[remCursor].toLong() and 0xFFL) or
                                    ((inner[remCursor + 1].toLong() and 0xFFL) shl 8) or
                                    ((inner[remCursor + 2].toLong() and 0xFFL) shl 16) or
                                    ((inner[remCursor + 3].toLong() and 0xFFL) shl 24)
                                bitBuf = bitBuf or (word shl bitCnt)
                                bitCnt += 32
                                remCursor += 4
                            } else {
                                while (bitCnt < k) {
                                    if (remCursor >= remEnd) throw IllegalArgumentException("Truncated ZCK6 remainder bitstream")
                                    val b = inner[remCursor++].toLong() and 0xFFL
                                    bitBuf = bitBuf or (b shl bitCnt)
                                    bitCnt += 8
                                }
                            }
                        }
                        rem = bitBuf and kMask
                        bitBuf = bitBuf ushr k
                        bitCnt -= k
                    }
                    val z = (q shl k) or rem
                    val res = (z ushr 1) xor -(z and 1L)
                    val i = lpcOrder + ri
                    val predLpc = when (lpcOrder) {
                        0 -> 0L
                        4 -> (
                            c0 * out[i - 1] + c1 * out[i - 2] + c2 * out[i - 3] + c3 * out[i - 4] + 2048L
                            ) shr 12
                        8 -> (
                            c0 * out[i - 1] + c1 * out[i - 2] + c2 * out[i - 3] + c3 * out[i - 4] +
                                c4 * out[i - 5] + c5 * out[i - 6] + c6 * out[i - 7] + c7 * out[i - 8] + 2048L
                            ) shr 12
                        12 -> (
                            c0 * out[i - 1] + c1 * out[i - 2] + c2 * out[i - 3] + c3 * out[i - 4] +
                                c4 * out[i - 5] + c5 * out[i - 6] + c6 * out[i - 7] + c7 * out[i - 8] +
                                c8 * out[i - 9] + c9 * out[i - 10] + c10 * out[i - 11] + c11 * out[i - 12] + 2048L
                            ) shr 12
                        else -> {
                            var acc = 0L
                            for (j in 0 until lpcOrder) {
                                acc += qlpc[j] * out[i - 1 - j]
                            }
                            (acc + 2048L) shr 12
                        }
                    }
                    out[i] = predLpc + res
                    ri++
                }
            }
        } else {
            var w40 = 0L; var w41 = 0L; var w42 = 0L; var w43 = 0L
            var w80 = 0L; var w81 = 0L; var w82 = 0L; var w83 = 0L
            var w84 = 0L; var w85 = 0L; var w86 = 0L; var w87 = 0L
            var h0 = 0L; var h1 = 0L; var h2 = 0L; var h3 = 0L
            var h4 = 0L; var h5 = 0L; var h6 = 0L; var h7 = 0L

            var ri = 0
            for (part in 0 until pCount) {
                val partEnd = minOf(r, ri + partSize)
                val k = riceK[part]
                val kMask = if (k == 0) 0L else (1L shl k) - 1L
                while (ri < partEnd) {
                    val packed = inner[qNibblesPos + (ri ushr 1)].toInt() and 0xFF
                    val nibble = if ((ri and 1) == 0) (packed and 0x0F) else (packed ushr 4)
                    val q: Long
                    if (nibble == 15) {
                        var escVal = 0L
                        var shift = 0
                        while (true) {
                            if (escCursor >= escEnd) throw IllegalArgumentException("Truncated ZCK6 escape LEB128")
                            val b = inner[escCursor++].toInt() and 0xFF
                            escVal = escVal or ((b and 0x7F).toLong() shl shift)
                            if ((b and 0x80) == 0) break
                            shift += 7
                            if (shift >= 64) throw IllegalArgumentException("ZCK6 escape LEB128 exceeds 64 bits")
                        }
                        q = 15L + escVal
                    } else {
                        q = nibble.toLong()
                    }
                    val rem: Long
                    if (k == 0) {
                        rem = 0L
                    } else {
                        if (bitCnt < k) {
                            if (remEnd - remCursor >= 4 && bitCnt <= 32) {
                                val word = (inner[remCursor].toLong() and 0xFFL) or
                                    ((inner[remCursor + 1].toLong() and 0xFFL) shl 8) or
                                    ((inner[remCursor + 2].toLong() and 0xFFL) shl 16) or
                                    ((inner[remCursor + 3].toLong() and 0xFFL) shl 24)
                                bitBuf = bitBuf or (word shl bitCnt)
                                bitCnt += 32
                                remCursor += 4
                            } else {
                                while (bitCnt < k) {
                                    if (remCursor >= remEnd) throw IllegalArgumentException("Truncated ZCK6 remainder bitstream")
                                    val b = inner[remCursor++].toLong() and 0xFFL
                                    bitBuf = bitBuf or (b shl bitCnt)
                                    bitCnt += 8
                                }
                            }
                        }
                        rem = bitBuf and kMask
                        bitBuf = bitBuf ushr k
                        bitCnt -= k
                    }
                    val z = (q shl k) or rem
                    val res = (z ushr 1) xor -(z and 1L)
                    val i = lpcOrder + ri
                    val predLpc = when (lpcOrder) {
                        0 -> 0L
                        4 -> (
                            c0 * out[i - 1] + c1 * out[i - 2] + c2 * out[i - 3] + c3 * out[i - 4] + 2048L
                            ) shr 12
                        8 -> (
                            c0 * out[i - 1] + c1 * out[i - 2] + c2 * out[i - 3] + c3 * out[i - 4] +
                                c4 * out[i - 5] + c5 * out[i - 6] + c6 * out[i - 7] + c7 * out[i - 8] + 2048L
                            ) shr 12
                        12 -> (
                            c0 * out[i - 1] + c1 * out[i - 2] + c2 * out[i - 3] + c3 * out[i - 4] +
                                c4 * out[i - 5] + c5 * out[i - 6] + c6 * out[i - 7] + c7 * out[i - 8] +
                                c8 * out[i - 9] + c9 * out[i - 10] + c10 * out[i - 11] + c11 * out[i - 12] + 2048L
                            ) shr 12
                        else -> {
                            var acc = 0L
                            for (j in 0 until lpcOrder) {
                                acc += qlpc[j] * out[i - 1 - j]
                            }
                            (acc + 2048L) shr 12
                        }
                    }
                    val predLms = (
                        (w40 + w80) * h0 + (w41 + w81) * h1 + (w42 + w82) * h2 + (w43 + w83) * h3 +
                            w84 * h4 + w85 * h5 + w86 * h6 + w87 * h7 + 512L
                        ) shr 10
                    val sample = predLpc + predLms + res
                    out[i] = sample
                    val errLpc = sample - predLpc
                    if (res != 0L) {
                        val sgn = if (res > 0L) 1L else -1L
                        val s4 = sgn shl 2
                        val s2 = sgn shl 1
                        if (h0 != 0L) {
                            val d = if (h0 > 0L) 1L else -1L
                            w40 = clamp4096(w40 + s4 * d)
                            w80 = clamp4096(w80 + s2 * d)
                        }
                        if (h1 != 0L) {
                            val d = if (h1 > 0L) 1L else -1L
                            w41 = clamp4096(w41 + s4 * d)
                            w81 = clamp4096(w81 + s2 * d)
                        }
                        if (h2 != 0L) {
                            val d = if (h2 > 0L) 1L else -1L
                            w42 = clamp4096(w42 + s4 * d)
                            w82 = clamp4096(w82 + s2 * d)
                        }
                        if (h3 != 0L) {
                            val d = if (h3 > 0L) 1L else -1L
                            w43 = clamp4096(w43 + s4 * d)
                            w83 = clamp4096(w83 + s2 * d)
                        }
                        if (h4 != 0L) w84 = clamp4096(w84 + if (h4 > 0L) s2 else -s2)
                        if (h5 != 0L) w85 = clamp4096(w85 + if (h5 > 0L) s2 else -s2)
                        if (h6 != 0L) w86 = clamp4096(w86 + if (h6 > 0L) s2 else -s2)
                        if (h7 != 0L) w87 = clamp4096(w87 + if (h7 > 0L) s2 else -s2)
                    }
                    h7 = h6
                    h6 = h5
                    h5 = h4
                    h4 = h3
                    h3 = h2
                    h2 = h1
                    h1 = h0
                    h0 = errLpc
                    ri++
                }
            }
        }
        return pos
    }

    /**
     * Applies in-place inverse stereo decorrelation to planar channels [c0] and [c1] over `0 until n`
     * for modes `1` (Left-Side), `2` (Right-Side), and `3` (Mid-Side).
     */
    private fun inverseDecorrelateStereo(c0: LongArray, c1: LongArray, n: Int, mode: Int) {
        when (mode) {
            1 -> { // LeftSide: (L, L - R) -> (L, R)
                for (i in 0 until n) {
                    c1[i] = c0[i] - c1[i]
                }
            }
            2 -> { // RightSide: (L - R, R) -> (L, R)
                for (i in 0 until n) {
                    c0[i] = c1[i] + c0[i]
                }
            }
            3 -> { // MidSide: S = L - R; M = R + (S >> 1) -> R = M - (S >> 1); L = R + S
                for (i in 0 until n) {
                    val m = c0[i]
                    val s = c1[i]
                    val r = m - (s shr 1)
                    c0[i] = r + s
                    c1[i] = r
                }
            }
        }
    }

    /** Reads an unsigned 16-bit little-endian integer from [data] at [pos]. */
    private fun readU16Le(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xFF) or ((data[pos + 1].toInt() and 0xFF) shl 8)

    /** Reads a signed 16-bit little-endian integer from [data] at [pos]. */
    private fun readI16Le(data: ByteArray, pos: Int): Short = readU16Le(data, pos).toShort()

    /** Reads an unsigned 32-bit little-endian integer from [data] at [pos] as a non-negative [Long]. */
    private fun readU32Le(data: ByteArray, pos: Int): Long =
        (data[pos].toLong() and 0xFFL) or
            ((data[pos + 1].toLong() and 0xFFL) shl 8) or
            ((data[pos + 2].toLong() and 0xFFL) shl 16) or
            ((data[pos + 3].toLong() and 0xFFL) shl 24)

    /** Reads a signed 64-bit little-endian integer from [data] at [pos]. */
    private fun readI64Le(data: ByteArray, pos: Int): Long {
        var v = 0L
        for (b in 0 until 8) {
            v = v or ((data[pos + b].toLong() and 0xFFL) shl (b * 8))
        }
        return v
    }
}
