package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.XZInputStream
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.IOException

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
    const val HEADER_BYTES = 16
    const val MAX_FRAME_COUNT = 262_144
    const val MAX_CHANNELS = 8
    const val MAX_INNER_BYTES = 16 * 1024 * 1024
    const val MAX_LPC_ORDER = 12
    const val MIN_PART_SIZE = 16
    const val MAX_RICE_K = 30
    private const val XZ_MEM_LIMIT_KIB = 64 * 1024

    val MAGIC = byteArrayOf('Z'.code.toByte(), 'C'.code.toByte(), 'K'.code.toByte(), 0x06)

    data class ChunkHeader(
        val frameCount: Int,
        val channels: Int,
        val bitDepth: Int,
        val decorrMode: Int,
        val compFlags: Int,
        val uncompressedInnerBytes: Int,
    ) {
        val sampleWidth: Int get() = bitDepth / 8
    }

    data class DecodedChunk(
        val header: ChunkHeader,
        val channels: Array<LongArray>,
    )

    fun isZckMagic(data: ByteArray, offset: Int = 0): Boolean =
        data.size - offset >= 4 &&
            data[offset] == MAGIC[0] &&
            data[offset + 1] == MAGIC[1] &&
            data[offset + 2] == MAGIC[2] &&
            data[offset + 3] == MAGIC[3]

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

    fun decodeChunk(chunkBytes: ByteArray, offset: Int = 0, length: Int = chunkBytes.size - offset): DecodedChunk {
        val header = parseHeader(chunkBytes, offset, length)
        val payloadOffset = offset + HEADER_BYTES
        val payloadLen = length - HEADER_BYTES
        if (payloadLen <= 0) {
            throw IllegalArgumentException("Empty ZCK6 chunk payload")
        }
        val inner = if (header.compFlags == 0) {
            if (payloadLen != header.uncompressedInnerBytes) {
                throw IllegalArgumentException(
                    "ZCK6 raw payload length mismatch: expected ${header.uncompressedInnerBytes}, got $payloadLen",
                )
            }
            if (payloadOffset == 0 && payloadLen == chunkBytes.size) {
                chunkBytes
            } else {
                chunkBytes.copyOfRange(payloadOffset, payloadOffset + payloadLen)
            }
        } else {
            decompressXzExact(chunkBytes, payloadOffset, payloadLen, header.uncompressedInnerBytes)
        }

        val n = header.frameCount
        val channelSamples = Array(header.channels) { LongArray(n) }
        var pos = 0
        for (ch in 0 until header.channels) {
            pos = decodeChannelBlock(inner, pos, n, channelSamples[ch])
        }
        if (pos != inner.size) {
            throw IllegalArgumentException("Trailing bytes in ZCK6 inner payload: consumed $pos of ${inner.size}")
        }

        if (header.channels == 2 && header.decorrMode != 0) {
            inverseDecorrelateStereo(channelSamples[0], channelSamples[1], n, header.decorrMode)
        }
        return DecodedChunk(header, channelSamples)
    }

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
                val scratch = ByteArray(minOf(32768, expectedBytes.coerceAtLeast(1)))
                while (true) {
                    val read = xz.read(scratch)
                    if (read < 0) break
                    if (read == 0) continue
                    if (written.toLong() + read.toLong() > expectedBytes.toLong()) {
                        throw IllegalArgumentException("ZCK6 XZ stream exceeds declared uncompressed_inner_bytes ($expectedBytes)")
                    }
                    System.arraycopy(scratch, 0, out, written, read)
                    written += read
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

    private fun decodeChannelBlock(inner: ByteArray, startPos: Int, n: Int, out: LongArray): Int {
        if (startPos >= inner.size) throw IllegalArgumentException("Truncated ZCK6 channel sub_mode")
        var pos = startPos
        val subMode = inner[pos++].toInt() and 0xFF
        return when (subMode) {
            0 -> decodeConstant(inner, pos, n, out)
            1 -> decodeBytePlanes(inner, pos, n, out)
            2 -> decodeLpcLmsRice(inner, pos, n, out)
            else -> throw IllegalArgumentException("Unknown ZCK6 channel sub_mode: $subMode")
        }
    }

    private fun decodeConstant(inner: ByteArray, startPos: Int, n: Int, out: LongArray): Int {
        if (inner.size - startPos < 8) throw IllegalArgumentException("Truncated ZCK6 Constant block")
        val value = readI64Le(inner, startPos)
        out.fill(value)
        return startPos + 8
    }

    private fun decodeBytePlanes(inner: ByteArray, startPos: Int, n: Int, out: LongArray): Int {
        var pos = startPos
        if (pos >= inner.size) throw IllegalArgumentException("Truncated ZCK6 BytePlanes elem_bytes")
        val elemBytes = inner[pos++].toInt() and 0xFF
        if (elemBytes !in 1..5) throw IllegalArgumentException("Invalid ZCK6 BytePlanes elem_bytes: $elemBytes")
        val needed = elemBytes.toLong() * n.toLong()
        if ((inner.size - pos).toLong() < needed) {
            throw IllegalArgumentException("Truncated ZCK6 BytePlanes payload")
        }
        val signShift = 64 - elemBytes * 8
        for (i in 0 until n) {
            var v = 0L
            for (b in 0 until elemBytes) {
                val byteVal = inner[pos + b * n + i].toLong() and 0xFFL
                v = v or (byteVal shl (b * 8))
            }
            // Sign-extend from bit 7 of plane[elem_bytes - 1][i].
            out[i] = (v shl signShift) shr signShift
        }
        return pos + needed.toInt()
    }

    private fun decodeLpcLmsRice(inner: ByteArray, startPos: Int, n: Int, out: LongArray): Int {
        var pos = startPos
        if (inner.size - pos < 4) throw IllegalArgumentException("Truncated ZCK6 LpcLmsRice header")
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
        if (inner.size - pos < qlpcBytes + warmupBytes) {
            throw IllegalArgumentException("Truncated ZCK6 LPC coefficients/warmup")
        }
        val qlpc = LongArray(lpcOrder) { j ->
            readI16Le(inner, pos + j * 2).toLong()
        }
        pos += qlpcBytes
        for (j in 0 until lpcOrder) {
            out[j] = readI64Le(inner, pos + j * 8)
        }
        pos += warmupBytes

        val r = n - lpcOrder
        val pCount = if (r == 0) 0 else (r + partSize - 1) / partSize
        if (inner.size - pos < pCount) {
            throw IllegalArgumentException("Truncated ZCK6 rice_k array")
        }
        val riceK = IntArray(pCount) { p ->
            val k = inner[pos + p].toInt() and 0xFF
            if (k > MAX_RICE_K) throw IllegalArgumentException("Invalid ZCK6 rice_k: $k")
            k
        }
        pos += pCount

        if (inner.size - pos < 4) throw IllegalArgumentException("Truncated ZCK6 q_nibbles_len")
        val qNibblesLenLong = readU32Le(inner, pos)
        pos += 4
        val expectedQNibbles = (r + 1) / 2
        if (qNibblesLenLong != expectedQNibbles.toLong() || (inner.size - pos).toLong() < qNibblesLenLong) {
            throw IllegalArgumentException("Invalid ZCK6 q_nibbles_len: $qNibblesLenLong (expected $expectedQNibbles)")
        }
        val qNibblesPos = pos
        val qNibblesLen = qNibblesLenLong.toInt()
        pos += qNibblesLen

        if (inner.size - pos < 4) throw IllegalArgumentException("Truncated ZCK6 esc_len")
        val escLenLong = readU32Le(inner, pos)
        pos += 4
        if ((inner.size - pos).toLong() < escLenLong) {
            throw IllegalArgumentException("Truncated ZCK6 esc_bytes")
        }
        val escPos = pos
        val escLen = escLenLong.toInt()
        pos += escLen

        if (inner.size - pos < 4) throw IllegalArgumentException("Truncated ZCK6 rem_len")
        val remLenLong = readU32Le(inner, pos)
        pos += 4
        if ((inner.size - pos).toLong() < remLenLong) {
            throw IllegalArgumentException("Truncated ZCK6 rem_bytes")
        }
        val remPos = pos
        val remLen = remLenLong.toInt()
        pos += remLen

        // Decode residuals sequentially with LSB-first bit reader across partitions.
        var escCursor = escPos
        val escEnd = escPos + escLen
        var remByteIdx = remPos
        val remEnd = remPos + remLen
        var remBitPos = 0

        fun readEscLeb128(): Long {
            var value = 0L
            var shift = 0
            while (true) {
                if (escCursor >= escEnd) throw IllegalArgumentException("Truncated ZCK6 escape LEB128")
                val b = inner[escCursor++].toInt() and 0xFF
                value = value or ((b and 0x7F).toLong() shl shift)
                if ((b and 0x80) == 0) return value
                shift += 7
                if (shift >= 64) throw IllegalArgumentException("ZCK6 escape LEB128 exceeds 64 bits")
            }
        }

        fun readRemBits(bits: Int): Long {
            if (bits == 0) return 0L
            var value = 0L
            var filled = 0
            while (filled < bits) {
                if (remByteIdx >= remEnd) throw IllegalArgumentException("Truncated ZCK6 remainder bitstream")
                val curByte = inner[remByteIdx].toInt() and 0xFF
                val avail = 8 - remBitPos
                val take = minOf(bits - filled, avail)
                val mask = (1 shl take) - 1
                val chunk = (curByte ushr remBitPos) and mask
                value = value or (chunk.toLong() shl filled)
                filled += take
                remBitPos += take
                if (remBitPos == 8) {
                    remBitPos = 0
                    remByteIdx++
                }
            }
            return value
        }

        val w4 = LongArray(4)
        val w8 = LongArray(8)
        val hist = LongArray(8)

        for (ri in 0 until r) {
            val part = ri / partSize
            val k = riceK[part]
            val packed = inner[qNibblesPos + (ri ushr 1)].toInt() and 0xFF
            val nibble = if ((ri and 1) == 0) (packed and 0x0F) else (packed ushr 4)
            val q = if (nibble == 15) 15L + readEscLeb128() else nibble.toLong()
            val rem = readRemBits(k)
            val z = (q shl k) or rem
            val res = (z ushr 1) xor -(z and 1L)

            val i = lpcOrder + ri
            val predLpc = if (lpcOrder == 0) {
                0L
            } else {
                var acc = 0L
                for (j in 0 until lpcOrder) {
                    acc += qlpc[j] * out[i - 1 - j]
                }
                (acc + 2048L) shr 12
            }
            if (useLms == 1) {
                val predLms = (
                    (w4[0] * hist[0] + w4[1] * hist[1] + w4[2] * hist[2] + w4[3] * hist[3]) +
                        (
                            w8[0] * hist[0] + w8[1] * hist[1] + w8[2] * hist[2] + w8[3] * hist[3] +
                                w8[4] * hist[4] + w8[5] * hist[5] + w8[6] * hist[6] + w8[7] * hist[7]
                            ) +
                        512L
                    ) shr 10
                val pred = predLpc + predLms
                val sample = pred + res
                out[i] = sample
                val errLpc = sample - predLpc
                val sgn = when {
                    res > 0L -> 1L
                    res < 0L -> -1L
                    else -> 0L
                }
                for (m in 0 until 4) {
                    val h = hist[m]
                    if (h != 0L) {
                        val step = if (h > 0L) 4L else -4L
                        w4[m] = (w4[m] + sgn * step).coerceIn(-4096L, 4096L)
                    }
                }
                for (m in 0 until 8) {
                    val h = hist[m]
                    if (h != 0L) {
                        val step = if (h > 0L) 2L else -2L
                        w8[m] = (w8[m] + sgn * step).coerceIn(-4096L, 4096L)
                    }
                }
                for (m in 7 downTo 1) {
                    hist[m] = hist[m - 1]
                }
                hist[0] = errLpc
            } else {
                out[i] = predLpc + res
            }
        }
        return pos
    }

    private fun inverseDecorrelateStereo(c0: LongArray, c1: LongArray, n: Int, mode: Int) {
        when (mode) {
            1 -> { // LeftSide: (L, L - R) -> (L, R)
                for (i in 0 until n) {
                    val l = c0[i]
                    c1[i] = l - c1[i]
                }
            }
            2 -> { // RightSide: (L - R, R) -> (L, R)
                for (i in 0 until n) {
                    val r = c1[i]
                    c0[i] = r + c0[i]
                }
            }
            3 -> { // MidSide: S = L - R; M = R + (S >> 1) -> R = M - (S >> 1); L = R + S
                for (i in 0 until n) {
                    val m = c0[i]
                    val s = c1[i]
                    val r = m - (s shr 1)
                    val l = r + s
                    c0[i] = l
                    c1[i] = r
                }
            }
        }
    }

    private fun readU16Le(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xFF) or ((data[pos + 1].toInt() and 0xFF) shl 8)

    private fun readI16Le(data: ByteArray, pos: Int): Short = readU16Le(data, pos).toShort()

    private fun readU32Le(data: ByteArray, pos: Int): Long =
        (data[pos].toLong() and 0xFFL) or
            ((data[pos + 1].toLong() and 0xFFL) shl 8) or
            ((data[pos + 2].toLong() and 0xFFL) shl 16) or
            ((data[pos + 3].toLong() and 0xFFL) shl 24)

    private fun readI64Le(data: ByteArray, pos: Int): Long {
        var v = 0L
        for (b in 0 until 8) {
            v = v or ((data[pos + b].toLong() and 0xFFL) shl (b * 8))
        }
        return v
    }
}
