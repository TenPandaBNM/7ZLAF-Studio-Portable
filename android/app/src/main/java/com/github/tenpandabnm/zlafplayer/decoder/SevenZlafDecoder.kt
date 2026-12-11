package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.XZInputStream
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.io.File
import java.util.concurrent.atomic.AtomicBoolean
import java.util.stream.IntStream

object SevenZlafDecoder {
    private const val RAM_CAP_NUMERATOR = 4L
    private const val RAM_CAP_DENOMINATOR = 5L
    private const val DECODER_WORKING_OVERHEAD_BYTES = 64L * 1024L * 1024L

    private fun physicalRamBytes(): Long {
        return try {
            val meminfo = File("/proc/meminfo").readText()
            val match = Regex("MemTotal:\\s+(\\d+)\\s+kB").find(meminfo) ?: return 0L
            match.groupValues[1].toLong() * 1024L
        } catch (_: Exception) {
            0L
        }
    }

    private fun decoderRamCapBytes(): Long {
        val total = physicalRamBytes()
        if (total <= 0L) return 0L
        return (total / RAM_CAP_DENOMINATOR) * RAM_CAP_NUMERATOR
    }

    private fun estimatedPcmBytes(channels: Int, sampleWidth: Int, numFrames: Long): Long {
        if (channels <= 0 || sampleWidth <= 0 || numFrames <= 0L) return 0L
        val frameBytes = channels.toLong() * sampleWidth.toLong()
        return frameBytes * numFrames
    }

    private fun ensureDecodeRamBudget(channels: Int, sampleWidth: Int, numFrames: Long) {
        val cap = decoderRamCapBytes()
        if (cap <= 0L) return
        val pcm = estimatedPcmBytes(channels, sampleWidth, numFrames)
        val need = pcm + DECODER_WORKING_OVERHEAD_BYTES
        if (need > cap) throw DecodeOutOfMemory()
    }

    private fun u64(data: ByteArray, pos: Int): Long {
        var v = 0L
        for (i in 0 until 8) {
            v = v or ((data[pos + i].toLong() and 0xff) shl (8 * i))
        }
        return v
    }
    private class ResidueBuffer(
        private val longs: LongArray? = null,
        private val ints: IntArray? = null,
    ) {
        operator fun get(index: Int): Long = longs?.get(index) ?: ints!![index].toLong()

        operator fun set(index: Int, value: Long) {
            if (longs != null) longs[index] = value else ints!![index] = Math.toIntExact(value)
        }
    }

    fun decode(data: ByteArray, cancelled: AtomicBoolean = AtomicBoolean(false)): DecodedAudio {
        if (cancelled.get()) throw DecodeCancelled()
        if (data.size < 6) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        if (data.size >= 22) {
            val channels = u16(data, 6)
            val sampleWidth = u16(data, 8)
            val numFrames = u64(data, 14)
            ensureDecodeRamBudget(channels, sampleWidth, numFrames)
        }
        val magic = data.copyOfRange(0, 6)
        val version = when {
            magic.contentEquals(byteArrayOf(0x37,0x5a,0x4c,0x41,0x46,0x01)) -> 1
            magic.contentEquals(byteArrayOf(0x37,0x5a,0x4c,0x41,0x46,0x02)) -> 2
            magic.contentEquals(byteArrayOf(0x37,0x5a,0x4c,0x41,0x46,0x03)) -> 3
            magic.contentEquals(byteArrayOf(0x37,0x5a,0x4c,0x41,0x46,0x04)) -> 4
            magic.contentEquals(byteArrayOf(0x37,0x5a,0x4c,0x41,0x46,0x05)) -> 5
            else -> throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        }
        return when (version) {
            1 -> decodeV1(data, cancelled)
            2 -> decodeV2(data, cancelled)
            3 -> decodeV3(data, cancelled)
            4 -> decodeV4(data, cancelled)
            else -> decodeV5(data, cancelled)
        }
    }

    private fun check(cancelled: AtomicBoolean) {
        if (cancelled.get()) throw DecodeCancelled()
    }

    private fun u8(data: ByteArray, pos: Int) = data[pos].toInt() and 0xff
    private fun u16(data: ByteArray, pos: Int) =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)
    private fun i16(data: ByteArray, pos: Int): Int {
        val v = u16(data, pos)
        return if (v and 0x8000 != 0) v or -0x10000 else v
    }
    private fun u32(data: ByteArray, pos: Int) =
        (u16(data, pos) or (u16(data, pos + 2) shl 16)).toLong() and 0xffffffffL
    private fun u64(data: ByteArray, pos: Int): Long =
        u32(data, pos) or (u32(data, pos + 4) shl 32)

    private fun xz(data: ByteArray): ByteArray {
        val output = ByteArrayOutputStream(data.size.coerceAtLeast(8192))
        XZInputStream(ByteArrayInputStream(data), -1).use { input ->
            val buffer = ByteArray(64 * 1024)
            while (true) {
                val count = input.read(buffer)
                if (count < 0) break
                output.write(buffer, 0, count)
            }
        }
        return output.toByteArray()
    }

    private fun parallelFor(size: Int, action: (Int) -> Unit) {
        if (size < 2 || Runtime.getRuntime().availableProcessors() < 2) {
            for (index in 0 until size) action(index)
        } else {
            IntStream.range(0, size).parallel().forEach { action(it) }
        }
    }

    private fun pcmFromFrames(frames: Array<LongArray>, sampleWidth: Int): ByteArray =
        PcmCodec.int64ToPcm(frames, sampleWidth)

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

    private fun decodeV1(data: ByteArray, cancelled: AtomicBoolean): DecodedAudio {
        check(cancelled)
        if (data.size < 23) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        val pcm = xz(data.copyOfRange(23, data.size))
        check(cancelled)
        val normalized = if (pcm.size >= frames * ch * sw) pcm.copyOf(frames * ch * sw) else pcm
        return DecodedAudio(baseMeta(1, ch, sw, sr, frames, "v1 Raw LZMA2"), ch, sw, sr, frames, normalized)
    }

    private fun decodeV2(data: ByteArray, cancelled: AtomicBoolean): DecodedAudio {
        check(cancelled)
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        val blockSize = u16(data, 22)
        val planeCount = u16(data, 24)
        var pos = 28
        val mlen = u32(data, pos).toInt(); pos += 4
        val mraw = xz(data.copyOfRange(pos, pos + mlen)); pos += mlen
        val fullBlocks = frames / blockSize
        val tail = frames % blockSize
        val blockCount = fullBlocks + if (tail > 0) 1 else 0
        val stereoModes = mraw.copyOfRange(0, blockCount)
        val totalChannels = blockCount * ch
        var mp = blockCount
        val orders = IntArray(totalChannels) { mraw[mp + it].toInt() and 0xff }; mp += totalChannels
        val shifts = IntArray(totalChannels) { mraw[mp + it].toInt() and 0xff }; mp += totalChannels
        val coeffCount = shifts.indices.sumOf { orders[it] }
        val coeffBytes = mraw.copyOfRange(mp, mp + coeffCount * 2)
        val coeffs = Array(totalChannels) { IntArray(0) }
        var cp = 0
        for (i in 0 until totalChannels) {
            coeffs[i] = IntArray(orders[i]) { i16(coeffBytes, cp + it * 2) }
            cp += orders[i] * 2
        }
        var zigzag = LongArray(frames * ch)
        for (i in 0 until planeCount) {
            val plen = u32(data, pos).toInt(); pos += 4
            val plane = xz(data.copyOfRange(pos, pos + plen)); pos += plen
            for (j in plane.indices) {
                val z = (plane[j].toInt() and 0xff).toLong()
                zigzag[j] = zigzag[j] or ((z shl (8 * i)) and ((0xffL shl (8 * i))))
            }
        }
        val residual = Array(frames) { LongArray(ch) }
        val residualFlat = LongArray(frames * ch)
        for (i in residualFlat.indices) residualFlat[i] = (zigzag[i] ushr 1) xor -(zigzag[i] and 1)
        for (i in residual.indices) for (c in 0 until ch) residual[i][c] = residualFlat[i * ch + c]
        val framesOut = Array(frames) { LongArray(ch) }
        for (b in 0 until blockCount) {
            val len = if (b < fullBlocks) blockSize else tail
            for (c in 0 until ch) {
                val idx = b * ch + c
                val r = Array(len) { LongArray(1) }
                for (t in 0 until len) r[t][0] = residual[b * blockSize + t][c]
                val decoded = LpcDecoder.decodeLpcBatch(r, intArrayOf(orders[idx]), intArrayOf(shifts[idx]), arrayOf(coeffs[idx]))
                for (t in 0 until len) framesOut[b * blockSize + t][c] = decoded[t][0]
            }
            if (ch == 2) {
                val c0 = LongArray(len); val c1 = LongArray(len)
                for (t in 0 until len) { c0[t] = framesOut[b * blockSize + t][0]; c1[t] = framesOut[b * blockSize + t][1] }
                val inv = StereoInverse.inverseLegacy(c0, c1, stereoModes[b].toInt() and 0xff)
                for (t in 0 until len) { framesOut[b * blockSize + t][0] = inv[t][0]; framesOut[b * blockSize + t][1] = inv[t][1] }
            }
        }
        check(cancelled)
        val pcm = pcmFromFrames(framesOut, sw)
        return DecodedAudio(baseMeta(2, ch, sw, sr, frames, "v2 LPC + ${planeCount}P LZMA2"), ch, sw, sr, frames, pcm)
    }

    private fun decodeV3(data: ByteArray, cancelled: AtomicBoolean): DecodedAudio =
        decodeLegacyRice(data, 3, cancelled)

    private fun decodeV4(data: ByteArray, cancelled: AtomicBoolean): DecodedAudio =
        decodeLegacyRice(data, 4, cancelled)

    private fun decodeLegacyRice(data: ByteArray, version: Int, cancelled: AtomicBoolean): DecodedAudio {
        check(cancelled)
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        val nBlks = u32(data, 22).toInt()
        val psz = u16(data, 26).toInt()
        val emode = if (version == 4) u8(data, 28) else 2
        val crad = if (version == 4) u8(data, 29) else 0
        val lmsTaps = if (version == 4) u8(data, 30) else 0
        val flags = if (version == 4) u8(data, 31) else 0
        var pos = if (version == 3) 30 else 32
        val blobs = mutableListOf<ByteArray>()
        repeat(6) {
            val len = u32(data, pos).toInt(); pos += 4
            blobs += data.copyOfRange(pos, pos + len); pos += len
        }
        val d = { b: ByteArray -> if (b.isEmpty()) ByteArray(0) else xz(b) }
        val meta = d(blobs[0])
        val warm = d(blobs[2])
        var mp = 0
        val blens = IntArray(nBlks) { u16(meta, mp + it * 2) }; mp += nBlks * 2
        val smodes = IntArray(nBlks) { u8(meta, mp + it) }; mp += nBlks
        val sscales = if (version == 3) IntArray(nBlks) { i16(meta, mp + it * 2) }.also { mp += nBlks * 2 } else IntArray(nBlks)
        val od = IntArray(nBlks * ch) { u8(meta, mp + it) }; mp += nBlks * ch
        val channelFlags = IntArray(nBlks * ch) { u8(meta, mp + it) }.also { mp += nBlks * ch }
        val coeffCount = od.sum()
        val scfs = IntArray(coeffCount) { i16(meta, mp + it * 2) }; mp += coeffCount * 2
        val ctaps = if (crad > 0) 2 * crad + 1 else 0
        val hc = IntArray(nBlks * ch) { if (version == 4) (channelFlags[it] ushr 4) and 1 else 0 }
        val lmodes = IntArray(nBlks * ch) {
            if (version == 4) (channelFlags[it] ushr 5) and 3 else 0
        }
        val shifts = IntArray(nBlks * ch) {
            if (version == 4) channelFlags[it] and 0x0f else channelFlags[it]
        }
        val ccCount = hc.sum() * ctaps
        val ccfs = IntArray(ccCount) { i16(meta, mp + it * 2) }
        val crossCoefficients = Array(nBlks * ch) { IntArray(0) }
        var ccPos = 0
        for (i in hc.indices) {
            if (hc[i] != 0) {
                crossCoefficients[i] = IntArray(ctaps) { ccfs[ccPos + it] }
                ccPos += ctaps
            }
        }

        val totalResiduals = frames * ch - coeffCount
        val residue = if (version == 4 && emode == 0) {
            val packed = blobs[3]
            val zigzag = LongArray(totalResiduals)
            var planePos = 0
            for (plane in 0 until flags) {
                val planeLength = u32(packed, planePos).toInt()
                planePos += 4
                val rawPlane = d(packed.copyOfRange(planePos, planePos + planeLength))
                planePos += planeLength
                for (i in rawPlane.indices) {
                    if (i < zigzag.size) {
                        zigzag[i] = zigzag[i] or
                            ((rawPlane[i].toLong() and 0xffL) shl (plane * 8))
                    }
                }
            }
            ResidueBuffer(longs = LongArray(totalResiduals) { i ->
                val value = zigzag[i]
                (value ushr 1) xor -(value and 1L)
            })
        } else {
            val kRaw = d(blobs[1])
            val allK = RiceK.decodeKDelta(kRaw)
            val qMain = d(blobs[3])
            val qEsc = d(blobs[4])
            val remCompressed = if (version == 3) u8(data, 28) != 0 else flags and 1 != 0
            val remRaw = if (remCompressed) d(blobs[5]) else blobs[5]
            unpackResidues(qMain, qEsc, remRaw, emode, allK, blens, od, ch, psz, frames)
        }
        val warmFrames = if (sw <= 3) {
            val out = LongArray(warm.size / 4)
            for (i in out.indices) out[i] = i32(warm, i * 4).toLong()
            out
        } else {
            val out = LongArray(warm.size / 8)
            for (i in out.indices) out[i] = u64(warm, i * 8)
            out
        }
        val residuesByChannel = Array(nBlks * ch) { LongArray(0) }
        var residuePos = 0
        for (b in 0 until nBlks) {
            for (c in 0 until ch) {
                val idx = b * ch + c
                val remain = blens[b] - od[idx]
                residuesByChannel[idx] = LongArray(remain) { residue[residuePos + it] }
                residuePos += remain
            }
        }

        if (version == 4) {
            for (mode in 1..3) {
                check(cancelled)
                val indexes = lmodes.indices.filter { lmodes[it] == mode }
                if (indexes.isEmpty()) continue
                val maxLength = indexes.maxOf { residuesByChannel[it].size }
                val matrix = Array(maxLength) { LongArray(indexes.size) }
                for (column in indexes.indices) {
                    val samples = residuesByChannel[indexes[column]]
                    for (t in samples.indices) matrix[t][column] = samples[t]
                }
                val shiftsByMode = intArrayOf(0, 11, 9, 7)
                val decoded = LmsDecoder.lmsDecodeStage(matrix, lmsTaps, shiftsByMode[mode])
                for (column in indexes.indices) {
                    val index = indexes[column]
                    residuesByChannel[index] = LongArray(residuesByChannel[index].size) { decoded[it][column] }
                }
            }
        }

        val pcm = ByteArray(frames * ch * sw)
        var warmPos = 0
        var coeffPos = 0
        var framePos = 0
        for (b in 0 until nBlks) {
            check(cancelled)
            val len = blens[b]
            val block = Array(len) { LongArray(ch) }
            for (c in 0 until ch) {
                val idx = b * ch + c
                val order = od[idx]
                val coeff = IntArray(order) { scfs[coeffPos + it] }
                coeffPos += order
                val residual = Array(len) { LongArray(1) }
                for (t in 0 until order) residual[t][0] = warmFrames[warmPos++]
                for (t in order until len) residual[t][0] = residuesByChannel[idx][t - order]
                val cross = if (version == 4 && c == 1 && hc[idx] != 0) {
                    Array(len) { LongArray(1) { t ->
                        var sum = 0L
                        for (tap in 0 until ctaps) {
                            val source = t - crad + tap
                            if (source in 0 until len) {
                                sum += crossCoefficients[idx][tap].toLong() * block[source][0]
                            }
                        }
                        sum
                    } }
                } else {
                    null
                }
                val decoded = LpcDecoder.decodeLpcBatch(
                    residual,
                    intArrayOf(order),
                    intArrayOf(shifts[idx]),
                    arrayOf(coeff),
                    cross,
                )
                for (t in 0 until len) block[t][c] = decoded[t][0]
            }
            if (ch == 2) {
                val c0 = LongArray(len) { block[it][0] }
                val c1 = LongArray(len) { block[it][1] }
                val inverse = if (version == 4) {
                    StereoInverse.inverseV45(c0, c1, smodes[b])
                } else {
                    StereoInverse.inverseLegacy(c0, c1, smodes[b], sscales[b])
                }
                for (t in 0 until len) {
                    block[t][0] = inverse[t][0]
                    block[t][1] = inverse[t][1]
                }
            }
            PcmCodec.int64ToPcm(block, sw).copyInto(pcm, framePos * ch * sw)
            framePos += len
        }
        check(cancelled)
        return DecodedAudio(baseMeta(version, ch, sw, sr, frames, "v$version Rice/LPC"), ch, sw, sr, frames, pcm)
    }

    private fun unpackResidues(qMain: ByteArray, qEsc: ByteArray, rem: ByteArray, emode: Int, allK: IntArray, blens: IntArray, orders: IntArray, ch: Int, psz: Int, frames: Int, channelMajor: Boolean = false, compact: Boolean = false): ResidueBuffer {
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
        val residueCount = parts.sum()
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
        val escapeOffsets = IntArray(partLengths.size)
        val remainderOffsets = IntArray(partLengths.size)
        val residueOffsets = IntArray(partLengths.size)
        var quotientOffset = 0
        var remainderOffset = 0
        var residueOffset = 0
        for (i in partLengths.indices) {
            val len = partLengths[i]
            val k = if (i < allK.size) allK[i] else 0
            quotientOffsets[i] = quotientOffset
            remainderOffsets[i] = remainderOffset
            residueOffsets[i] = residueOffset
            quotientOffset += len
            residueOffset += len
            remainderOffset += when (k) {
                8 -> len
                16 -> len * 2
                0 -> 0
                else -> (len * k + 7) / 8
            }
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
        var escapeOffset = 0
        for (i in escapeCounts.indices) {
            escapeOffsets[i] = escapeOffset
            escapeOffset += escapeCounts[i]
        }
        val esc = Leb128.decode(qEsc, escapeOffset)
        val ecap = if (emode == 3) 3 else if (emode == 1) 15 else 255
        val compactResidues = if (compact) IntArray(residueCount) else null
        val longResidues = if (compact) null else LongArray(residueCount)
        parallelFor(partLengths.size) { i ->
            val len = partLengths[i]
            val k = if (i < allK.size) allK[i] else 0
            var ei = escapeOffsets[i]
            val arbitraryStart = remainderOffsets[i]
            var rp = arbitraryStart
            var qp = quotientOffsets[i]
            var zi = residueOffsets[i]
            for (s in 0 until len) {
                var q = quotientAt(qp++).toLong()
                if (q == ecap.toLong()) q += esc[ei++]
                val remValue = when (k) {
                    0 -> 0L
                    8 -> rem[rp++].toLong() and 0xff
                    16 -> { val v = u16(rem, rp).toLong(); rp += 2; v }
                    else -> {
                        val mask = (1L shl k) - 1
                        var v = 0L
                        for (b in 0 until k) {
                            val pos = arbitraryStart * 8 + s * k + b
                            val bit = ((rem[pos / 8].toInt() ushr (pos % 8)) and 1).toLong()
                            v = v or (bit shl b)
                        }
                        v and mask
                    }
                }
                val zz = if (k == 0) q else (q shl k) or remValue
                val value = (zz ushr 1) xor -(zz and 1)
                if (compactResidues != null) compactResidues[zi++] = Math.toIntExact(value)
                else longResidues!![zi++] = value
            }
        }
        return ResidueBuffer(longs = longResidues, ints = compactResidues)
    }

    private fun expandCrumb(raw: ByteArray, count: Int): ByteArray {
        val out = ByteArray(count)
        for (i in 0 until count) out[i] = ((raw[i ushr 2].toInt() ushr ((i and 3) * 2)) and 3).toByte()
        return out
    }

    private fun expandNibble(raw: ByteArray, count: Int): ByteArray {
        val out = ByteArray(count)
        for (i in 0 until count) {
            out[i] = (if ((i and 1) == 0) raw[i ushr 1].toInt() and 15 else (raw[i ushr 1].toInt() ushr 4) and 15).toByte()
        }
        return out
    }

    private fun i32(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8) or
            ((data[pos + 2].toInt() and 0xff) shl 16) or ((data[pos + 3].toInt() and 0xff) shl 24)

    private fun decodeV5(data: ByteArray, cancelled: AtomicBoolean): DecodedAudio {
        check(cancelled)
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        val nBlks = u32(data, 22).toInt()
        val psz = u16(data, 26).toInt()
        val emode = u8(data, 28)
        val crad = u8(data, 29)
        val fbyte = u8(data, 30)
        val tlen = u32(data, 32).toInt()
        val alen = u32(data, 36).toInt()
        var pos = 40
        val tagsRaw = if (tlen > 0) data.copyOfRange(pos, pos + tlen) else ByteArray(0)
        pos += tlen
        val artRaw = if (alen > 0) data.copyOfRange(pos, pos + alen) else ByteArray(0)
        pos += alen
        val tags = if (tagsRaw.isNotEmpty()) parseTags(tagsRaw) else emptyMap()
        val art = if (artRaw.isNotEmpty()) ArtworkDecoder.decompressArtwork(artRaw) else ByteArray(0)
        val blobs = mutableListOf<ByteArray>()
        repeat(6) {
            val len = u32(data, pos).toInt(); pos += 4
            blobs += data.copyOfRange(pos, pos + len); pos += len
        }
        val d = { b: ByteArray -> if (b.isEmpty()) ByteArray(0) else xz(b) }
        val decodedBlobs = Array(6) { ByteArray(0) }
        parallelFor(decodedBlobs.size) { index ->
            decodedBlobs[index] = if (index == 5 && (fbyte and 1) == 0) blobs[index] else d(blobs[index])
        }
        val meta = decodedBlobs[0]
        val warm = decodedBlobs[2]
        val kRaw = decodedBlobs[1]
        val qm = decodedBlobs[3]
        val qe = decodedBlobs[4]
        val rem = decodedBlobs[5]
        if (emode != 0) blobs.clear()
        var mp = 0
        val blens = IntArray(nBlks) { u16(meta, mp + it * 2) }; mp += nBlks * 2
        val smodes = IntArray(nBlks) { u8(meta, mp + it) }; mp += nBlks
        val tch = nBlks * ch
        val od = IntArray(tch) { u8(meta, mp + it) }; mp += tch
        val cbFlags = IntArray(tch) { u8(meta, mp + it) }; mp += tch
        val sh = IntArray(tch) { cbFlags[it] and 0x0f }
        val hc = IntArray(tch) { (cbFlags[it] ushr 4) and 1 }
        val lmodes = IntArray(tch) { (cbFlags[it] ushr 5) and 7 }
        val tself = od.sum()
        val scfs = IntArray(tself) { i16(meta, mp + it * 2) }; mp += tself * 2
        val ctaps = if (crad > 0) 2 * crad + 1 else 0
        val ccCount = hc.sum() * ctaps
        val ccfs = IntArray(ccCount) { i16(meta, mp + it * 2) }
        val totalResiduals = frames * ch - tself
        val residue = if (emode == 0) {
            val zigzag = LongArray(totalResiduals)
            var planePos = 0
            for (plane in 0 until fbyte) {
                val planeLength = u32(blobs[3], planePos).toInt()
                planePos += 4
                val rawPlane = xz(blobs[3].copyOfRange(planePos, planePos + planeLength))
                planePos += planeLength
                for (i in rawPlane.indices) {
                    if (i < zigzag.size) {
                        zigzag[i] = zigzag[i] or
                            ((rawPlane[i].toLong() and 0xffL) shl (plane * 8))
                    }
                }
            }
            val decoded = LongArray(totalResiduals) { i ->
                val value = zigzag[i]
                (value ushr 1) xor -(value and 1L)
            }
            ResidueBuffer(longs = decoded)
        } else {
            val allK = RiceK.decodeKDelta(kRaw)
            unpackResidues(qm, qe, rem, emode, allK, blens, od, ch, psz, frames, true, compact = true)
        }
        fun residueAt(index: Int): Long = residue[index]
        fun setResidue(index: Int, value: Long) { residue[index] = value }
        val warmFrames = if (sw <= 3) {
            val out = LongArray(warm.size / 4)
            for (i in out.indices) out[i] = i32(warm, i * 4).toLong()
            out
        } else {
            val out = LongArray(warm.size / 8)
            for (i in out.indices) out[i] = u64(warm, i * 8)
            out
        }
        val residueOffsets = IntArray(tch)
        val coeffsByBlock = Array(tch) { IntArray(0) }
        val crossByBlock = Array(tch) { IntArray(ctaps) }
        var sp = 0; var cp = 0; var rp = 0
        for (b in 0 until nBlks) for (c in 0 until ch) {
            val idx = b * ch + c
            val order = od[idx]
            coeffsByBlock[idx] = IntArray(order) { scfs[sp + it] }.also { sp += order }
            if (hc[idx] != 0) {
                for (i in 0 until ctaps) crossByBlock[idx][i] = ccfs[cp + i]
                cp += ctaps
            }
        }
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
                var decoded = LongArray(length) { residueAt(start + it) }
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
                for (i in decoded.indices) setResidue(start + i, decoded[i])
            }
        }
        val warmOffsets = IntArray(tch)
        var warmOffset = 0
        for (b in 0 until nBlks) for (c in 0 until ch) {
            val idx = b * ch + c
            warmOffsets[idx] = warmOffset
            warmOffset += od[idx]
        }
        val frameOffsets = IntArray(nBlks)
        var frameOffset = 0
        for (b in 0 until nBlks) {
            frameOffsets[b] = frameOffset
            frameOffset += blens[b]
        }
        val pcm = ByteArray(frames * ch * sw)
        parallelFor(nBlks) { b ->
            check(cancelled)
            val len = blens[b]
            val block = Array(ch) { LongArray(len) }
            for (c in 0 until ch) {
                val idx = b * ch + c
                val order = od[idx]
                val r = LongArray(len)
                for (t in 0 until order) r[t] = warmFrames[warmOffsets[idx] + t]
                val residueStart = residueOffsets[idx]
                for (t in order until len) r[t] = residueAt(residueStart + t - order)
                var cross: LongArray? = null
                if (c == 1 && hc[idx] != 0) {
                    val values = LongArray(len)
                    for (t in 0 until len) {
                        var acc = 0L
                        for (j in 0 until ctaps) {
                            val source = t - crad + j
                            val v = if (source in 0 until len) block[0][source] else 0L
                            acc += crossByBlock[idx][j].toLong() * v
                        }
                        values[t] = acc
                    }
                    cross = values
                }
                LpcDecoder.decodeLpcSingle(
                    r,
                    order,
                    sh[idx],
                    coeffsByBlock[idx],
                    cross,
                )
                    .copyInto(block[c])
            }
            if (ch == 2) {
                when (smodes[b]) {
                    2 -> for (t in 0 until len) {
                        val left = block[0][t]
                        block[0][t] = block[1][t]
                        block[1][t] = left
                    }
                    3 -> for (t in 0 until len) {
                        val right = block[1][t]
                        val middle = block[0][t] - (right shr 1)
                        block[0][t] = middle + right
                        block[1][t] = middle
                    }
                }
            }
            PcmCodec.writeInterleavedPcm(block, sw, pcm, frameOffsets[b])
        }
        check(cancelled)
        val metadata = baseMeta(5, ch, sw, sr, frames, "v5 Decoder").toMutableMap()
        metadata["tags"] = tags
        metadata["art_bytes"] = art
        metadata["encoder_generation"] = tags["encoder_generation"]
        metadata["encoder_backend"] = tags["encoder_backend"]
        metadata["encoder_mode"] = tags["encoder_mode"]
        return DecodedAudio(metadata, ch, sw, sr, frames, pcm)
    }

    private fun parseTags(raw: ByteArray): Map<String, Any?> =
        FlatTagJson.parse(raw).mapValues { it.value as Any? }
}

object SevenZlafProbe {
    fun peekAudioInfo(data: ByteArray, name: String = ""): ProbeInfo {
        if (data.size < 22) throw IllegalArgumentException(DecodeConstants.INVALID_HEADER)
        val magic = data.copyOfRange(0, 6)
        val version = when (magic.last().toInt() and 0xff) { in 1..5 -> magic.last().toInt() and 0xff; else -> 0 }
        val ch = u16(data, 6)
        val sw = u16(data, 8)
        val sr = u32(data, 10).toInt()
        val frames = u64(data, 14).toInt()
        return ProbeInfo(version, ch, sw, sr, frames, if (sr > 0) frames.toDouble() / sr else 0.0)
    }

    private fun u16(data: ByteArray, pos: Int) =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)
    private fun u32(data: ByteArray, pos: Int) =
        (u16(data, pos) or (u16(data, pos + 2) shl 16)).toLong() and 0xffffffffL
    private fun u64(data: ByteArray, pos: Int): Long =
        u32(data, pos) or (u32(data, pos + 4) shl 32)
}
