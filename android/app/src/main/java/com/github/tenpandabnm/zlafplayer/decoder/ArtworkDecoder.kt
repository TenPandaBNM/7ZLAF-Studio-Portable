package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.XZInputStream
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream

/**
 * Decoder for embedded `7ZART` artwork payloads stored in `.7ZLAF` containers.
 *
 * Supports three container-specific encodings identified by a 6-byte magic prefix:
 * - `7ZART\x01` (v1): raw image bytes (JPEG/PNG/etc.) compressed in a single XZ/LZMA2 stream.
 * - `7ZART\x02` (v2): planar spatially-filtered 8-bit pixels compressed with XZ and re-encoded to PNG.
 * - `7ZART\x03` (v3): lossless JPEG recompression splitting marker metadata and entropy substreams.
 *
 * Unrecognized payloads (such as raw JPEG or PNG bytes) are returned verbatim.
 */
object ArtworkDecoder {
    private val MAGIC_V1 = byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x01)
    private val MAGIC_V2 = byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x02)
    private val MAGIC_V3 = byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x03)
    private const val XZ_ART_MEM_LIMIT_KIB = 32 * 1024 // 32 MiB dictionary cap
    private const val MAX_ART_DECOMPRESSED_BYTES = 32 * 1024 * 1024 // 32 MiB output cap
    private const val MAX_PIXELS = 32_000_000L

    /**
     * Decodes a stored `7ZART` artwork payload back to standard image bytes (e.g., JPEG or PNG),
     * or returns [stored] unchanged if it is empty or does not begin with a `7ZART` magic header.
     *
     * @param stored Raw or `7ZART`-wrapped artwork bytes read from a `.7ZLAF` container.
     * @return Standard image bytes suitable for platform image decoding.
     * @throws IllegalArgumentException If a `7ZART` payload is truncated, corrupt, or exceeds size/pixel caps.
     */
    fun decompressArtwork(stored: ByteArray): ByteArray {
        if (stored.isEmpty()) return stored
        if (hasPrefix(stored, MAGIC_V1)) {
            return xzDecompress(stored, 6, stored.size - 6, MAX_ART_DECOMPRESSED_BYTES)
        }
        if (hasPrefix(stored, MAGIC_V2)) {
            return decodePlanarPng(stored)
        }
        if (hasPrefix(stored, MAGIC_V3)) {
            return decodeLosslessJpegV3(stored)
        }
        return stored
    }

    private fun hasPrefix(data: ByteArray, prefix: ByteArray): Boolean =
        data.size >= prefix.size && prefix.indices.all { data[it] == prefix[it] }

    /**
     * Decompresses an XZ/LZMA2 slice from `[offset, offset + length)` while enforcing both a
     * 32 MiB decoder dictionary limit and [maxOutputBytes] to protect against decompression bombs.
     */
    private fun xzDecompress(
        data: ByteArray,
        offset: Int = 0,
        length: Int = data.size - offset,
        maxOutputBytes: Int = MAX_ART_DECOMPRESSED_BYTES,
    ): ByteArray {
        if (length <= 0) return ByteArray(0)
        val out = ByteArrayOutputStream(length.coerceIn(4096, 262144))
        XZInputStream(ByteArrayInputStream(data, offset, length), XZ_ART_MEM_LIMIT_KIB).use { input ->
            val buf = ByteArray(32 * 1024)
            var total = 0L
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                total += n
                if (total > maxOutputBytes.toLong()) {
                    throw IllegalArgumentException("7ZART payload exceeds maximum decompressed size ($maxOutputBytes bytes)")
                }
                out.write(buf, 0, n)
            }
        }
        return out.toByteArray()
    }

    /**
     * Decodes a `7ZART\x02` planar image into an uncompressed-filter PNG.
     *
     * Binary header (16 bytes): `[0..5]` magic, `[6..9]` width (u32 LE), `[10..13]` height (u32 LE),
     * `[14]` channel count (`1..4`), `[15]` flags (bit 0: subtract-green transform; bits 1..2:
     * spatial prediction filter `0 = none`, `1 = horizontal`, `2 = vertical`, `3 = horizontal + vertical`),
     * followed at offset `16` by XZ-compressed planar channel bytes.
     */
    private fun decodePlanarPng(stored: ByteArray): ByteArray {
        if (stored.size < 16) throw IllegalArgumentException("Truncated 7ZART planar artwork")
        val w = readU32Le(stored, 6)
        val h = readU32Le(stored, 10)
        val ch = stored[14].toInt() and 0xff
        val flags = stored[15].toInt() and 0xff
        if (w <= 0 || h <= 0 || ch !in 1..4 || w.toLong() * h.toLong() > MAX_PIXELS) {
            throw IllegalArgumentException("Invalid 7ZART planar dimensions")
        }
        val planeSize = w * h
        val maxPlanarBytes = minOf(MAX_ART_DECOMPRESSED_BYTES.toLong(), planeSize.toLong() * ch.toLong() + 4096L).toInt()
        val raw = xzDecompress(stored, 16, stored.size - 16, maxPlanarBytes)
        if (raw.size < planeSize * ch) throw IllegalArgumentException("Truncated 7ZART planar pixels")
        val planes = Array(ch) { ByteArray(planeSize) }
        for (i in 0 until ch) raw.copyInto(planes[i], 0, i * planeSize, (i + 1) * planeSize)
        val fid = (flags ushr 1) and 3
        for (i in 0 until ch) {
            val p = planes[i]
            if (fid == 1 || fid == 3) {
                for (y in 0 until h) {
                    for (x in 1 until w) {
                        p[y * w + x] = ((p[y * w + x].toInt() and 0xff) + (p[y * w + x - 1].toInt() and 0xff)).toByte()
                    }
                }
            }
            if (fid == 2 || fid == 3) {
                for (y in 1 until h) {
                    for (x in 0 until w) {
                        p[y * w + x] = ((p[y * w + x].toInt() and 0xff) + (p[(y - 1) * w + x].toInt() and 0xff)).toByte()
                    }
                }
            }
        }
        return PngEncoder.encode(w, h, ch, planes, (flags and 1) != 0 && ch >= 3)
    }

    /** Segment entry in a `7ZART\x03` metadata table: raw JPEG marker (`stype == 0`) or ECS scan (`stype != 0`). */
    private class JpegSegment(
        val stype: Int,
        val raw: ByteArray? = null,
        val pads: ByteArray? = null,
        val rsts: ByteArray? = null,
        val niv: Int = 0,
    )

    /** Sequential unsigned-byte cursor over an unpacked `7ZART\x03` DC/AC symbol substream. */
    private class ByteCursor(val data: ByteArray, var pos: Int = 0) {
        fun nextU8(): Int {
            if (pos >= data.size) throw IllegalArgumentException("Corrupt 7ZART v3 stream")
            return data[pos++].toInt() and 0xff
        }
    }

    /** MSB-first bitstream reader for `7ZART\x03` sign, magnitude, and progressive misc substreams. */
    private class BitReader(private val data: ByteArray) {
        private var pos = 0
        private var buf = 0L
        private var cnt = 0

        fun readBits(k: Int): Int {
            if (k <= 0) return 0
            while (cnt < k && pos < data.size) {
                buf = (buf shl 8) or (data[pos++].toLong() and 0xffL)
                cnt += 8
            }
            if (cnt < k) throw IllegalArgumentException("Truncated 7ZART v3 bit stream")
            cnt -= k
            val mask = (1L shl k) - 1L
            val value = ((buf ushr cnt) and mask).toInt()
            buf = if (cnt > 0) buf and ((1L shl cnt) - 1L) else 0L
            return value
        }
    }

    /**
     * JPEG Entropy-Coded Segment (ECS) bit writer implementing MSB-first bit packing,
     * `0xFF -> 0xFF 0x00` byte stuffing, and restart-interval padding + `RSTn` markers.
     */
    private class EcsWriter {
        val out = ByteArrayOutputStream()
        private var bitBuf = 0L
        private var bitCnt = 0

        fun writeBits(value: Int, k: Int) {
            if (k <= 0) return
            val mask = if (k >= 32) 0xffffffffL else (1L shl k) - 1L
            bitBuf = (bitBuf shl k) or (value.toLong() and mask)
            bitCnt += k
            while (bitCnt >= 8) {
                bitCnt -= 8
                val b = ((bitBuf ushr bitCnt) and 0xffL).toInt()
                out.write(b)
                if (b == 0xff) out.write(0x00)
            }
            bitBuf = if (bitCnt > 0) bitBuf and ((1L shl bitCnt) - 1L) else 0L
        }

        fun finishInterval(padVal: Int, rstMarker: Int) {
            if (bitCnt > 0) writeBits(padVal, 8 - bitCnt)
            if (rstMarker != 0) {
                out.write(0xff)
                out.write(rstMarker and 0xff)
            }
        }
    }

    private data class SofComp(val cid: Int, val hs: Int, val vs: Int)
    private data class SosComp(val cIdx: Int, val hs: Int, val vs: Int, val td: Int, val ta: Int)
    private data class BlockSpec(val cIdx: Int, val td: Int, val ta: Int)

    /**
     * Losslessly reconstructs a bit-exact baseline (`SOF0`) or progressive (`SOF2`) JPEG bitstream
     * from a `7ZART\x03` container.
     *
     * Binary layout: `[0..5]` magic, `[6]` compression flags (bits 0..2 indicate XZ compression
     * for the sign, magnitude, and misc substreams respectively), followed by 6 u32-LE length-prefixed
     * blobs: `meta` (XZ), `dc` (XZ), `ac` (XZ), `sign`, `mag`, and `misc`. Replays marker segments
     * (rebuilding canonical Huffman tables from `DHT`, frame geometry from `SOF`, restart interval
     * from `DRI`, and scan selectors from `SOS`) and re-encodes each scan's entropy-coded segments.
     */
    private fun decodeLosslessJpegV3(stored: ByteArray): ByteArray {
        if (stored.size < 31) throw IllegalArgumentException("Truncated 7ZART v3 JPEG header")
        val flags = stored[6].toInt() and 0xff
        var pos = 7
        val blobs = Array(6) { ByteArray(0) }
        for (i in 0 until 6) {
            if (pos + 4 > stored.size) throw IllegalArgumentException("Truncated 7ZART v3 blob length")
            val len = readU32Le(stored, pos)
            pos += 4
            if (len < 0 || pos + len > stored.size) throw IllegalArgumentException("Truncated 7ZART v3 blob payload")
            blobs[i] = stored.copyOfRange(pos, pos + len)
            pos += len
        }

        var remainingBudget = MAX_ART_DECOMPRESSED_BYTES
        fun decodeOpt(raw: ByteArray, isXz: Boolean): ByteArray {
            if (raw.isEmpty()) return ByteArray(0)
            val res = if (isXz) {
                xzDecompress(raw, 0, raw.size, remainingBudget)
            } else {
                if (raw.size > remainingBudget) {
                    throw IllegalArgumentException("7ZART v3 substreams exceed total size budget")
                }
                raw
            }
            remainingBudget -= res.size
            return res
        }

        val metaRaw = decodeOpt(blobs[0], true)
        val dcRaw = decodeOpt(blobs[1], true)
        val acRaw = decodeOpt(blobs[2], true)
        val signRaw = decodeOpt(blobs[3], (flags and 1) != 0)
        val magRaw = decodeOpt(blobs[4], (flags and 2) != 0)
        val miscRaw = decodeOpt(blobs[5], (flags and 4) != 0)

        if (metaRaw.size < 2) throw IllegalArgumentException("Corrupt 7ZART v3 metadata")
        var mp = 0
        val nSegs = readU16Le(metaRaw, 0)
        mp += 2
        val segments = ArrayList<JpegSegment>(nSegs)
        repeat(nSegs) {
            if (mp >= metaRaw.size) throw IllegalArgumentException("Corrupt 7ZART v3 segment table")
            val stype = metaRaw[mp++].toInt() and 0xff
            if (stype == 0) {
                if (mp + 4 > metaRaw.size) throw IllegalArgumentException("Corrupt 7ZART v3 marker segment")
                val slen = readU32Le(metaRaw, mp)
                mp += 4
                if (slen < 0 || mp + slen > metaRaw.size) throw IllegalArgumentException("Corrupt 7ZART v3 marker bytes")
                segments += JpegSegment(0, raw = metaRaw.copyOfRange(mp, mp + slen))
                mp += slen
            } else {
                if (mp + 2 > metaRaw.size) throw IllegalArgumentException("Corrupt 7ZART v3 scan segment")
                val niv = readU16Le(metaRaw, mp)
                mp += 2
                if (mp + niv * 2 > metaRaw.size) throw IllegalArgumentException("Corrupt 7ZART v3 interval table")
                val pads = metaRaw.copyOfRange(mp, mp + niv)
                val rsts = metaRaw.copyOfRange(mp + niv, mp + niv * 2)
                segments += JpegSegment(1, pads = pads, rsts = rsts, niv = niv)
                mp += niv * 2
            }
        }

        fun unpackStreams(src: ByteArray): List<ByteCursor> {
            val list = ArrayList<ByteCursor>()
            var p = 0
            while (p < src.size) {
                if (p + 4 > src.size) throw IllegalArgumentException("Corrupt 7ZART v3 substream")
                val len = readU32Le(src, p)
                p += 4
                if (len < 0 || p + len > src.size) throw IllegalArgumentException("Corrupt 7ZART v3 substream payload")
                list += ByteCursor(src.copyOfRange(p, p + len))
                p += len
            }
            return list
        }

        val dcStreams = unpackStreams(dcRaw)
        val acStreams = unpackStreams(acRaw)
        val signR = BitReader(signRaw)
        val magR = BitReader(magRaw)
        val miscR = BitReader(miscRaw)

        var sofValid = false
        var sofProg = false
        var sofW = 0
        var sofH = 0
        var sofMaxH = 1
        var sofMaxV = 1
        val sofComps = ArrayList<SofComp>()

        var sosValid = false
        val sosComps = ArrayList<SosComp>()
        var sosSs = 0
        var sosSe = 0
        var sosAh = 0

        val dhtCodes = Array(8) { IntArray(256) }
        val dhtLens = Array(8) { IntArray(256) }
        val dhtValid = BooleanArray(8)
        var dri = 0
        val nzMaps = ArrayList<ByteArray>()

        val out = ByteArrayOutputStream(stored.size * 2)
        for (seg in segments) {
            if (seg.stype == 0) {
                val raw = seg.raw!!
                out.write(raw)
                if (raw.size >= 4 && (raw[0].toInt() and 0xff) == 0xff) {
                    var q = 1
                    while (q < raw.size && (raw[q].toInt() and 0xff) == 0xff) q++
                    if (q < raw.size) {
                        val marker = raw[q].toInt() and 0xff
                        val plOff = q + 3
                        val plen = if (plOff <= raw.size) raw.size - plOff else 0
                        if ((marker == 0xc0 || marker == 0xc2) && plen >= 6) {
                            if ((raw[plOff].toInt() and 0xff) != 8) throw IllegalArgumentException("Unsupported 7ZART v3 precision")
                            sofProg = (marker == 0xc2)
                            sofH = ((raw[plOff + 1].toInt() and 0xff) shl 8) or (raw[plOff + 2].toInt() and 0xff)
                            sofW = ((raw[plOff + 3].toInt() and 0xff) shl 8) or (raw[plOff + 4].toInt() and 0xff)
                            if (sofW <= 0 || sofH <= 0 || sofW.toLong() * sofH.toLong() > MAX_PIXELS) {
                                throw IllegalArgumentException("Invalid 7ZART v3 SOF dimensions: ${sofW}x${sofH}")
                            }
                            val nc = raw[plOff + 5].toInt() and 0xff
                            if (nc !in 1..4 || plen < 6 + 3 * nc) throw IllegalArgumentException("Invalid 7ZART v3 SOF")
                            sofComps.clear()
                            sofMaxH = 1
                            sofMaxV = 1
                            for (i in 0 until nc) {
                                val cid = raw[plOff + 6 + 3 * i].toInt() and 0xff
                                val hv = raw[plOff + 7 + 3 * i].toInt() and 0xff
                                val hs = hv ushr 4
                                val vs = hv and 0x0f
                                if (hs !in 1..4 || vs !in 1..4) throw IllegalArgumentException("Invalid 7ZART v3 sampling")
                                sofMaxH = maxOf(sofMaxH, hs)
                                sofMaxV = maxOf(sofMaxV, vs)
                                sofComps += SofComp(cid, hs, vs)
                            }
                            sofValid = true
                            nzMaps.clear()
                            if (sofProg) {
                                for (c in sofComps) {
                                    val cw = (sofW.toLong() * c.hs.toLong() + sofMaxH.toLong() - 1L) / sofMaxH.toLong()
                                    val chDim = (sofH.toLong() * c.vs.toLong() + sofMaxV.toLong() - 1L) / sofMaxV.toLong()
                                    val nzSize = ((cw + 7L) / 8L) * ((chDim + 7L) / 8L) * 64L
                                    if (nzSize < 0L || nzSize > MAX_ART_DECOMPRESSED_BYTES.toLong() * 2L) {
                                        throw IllegalArgumentException("7ZART v3 progressive map too large")
                                    }
                                    nzMaps += ByteArray(nzSize.toInt())
                                }
                            }
                        } else if (marker == 0xc4 && plen > 0) {
                            var hp = 0
                            while (hp < plen) {
                                if (hp + 17 > plen) throw IllegalArgumentException("Invalid 7ZART v3 DHT")
                                val tcth = raw[plOff + hp].toInt() and 0xff
                                val tc = (tcth ushr 4) and 1
                                val th = tcth and 3
                                val counts = IntArray(16) { raw[plOff + hp + 1 + it].toInt() and 0xff }
                                hp += 17
                                val tot = counts.sum()
                                if (hp + tot > plen) throw IllegalArgumentException("Invalid 7ZART v3 DHT symbols")
                                val tblIdx = (tc shl 2) or th
                                dhtCodes[tblIdx].fill(0)
                                dhtLens[tblIdx].fill(0)
                                var code = 0
                                var sIdx = 0
                                for (blen in 1..16) {
                                    repeat(counts[blen - 1]) {
                                        val sym = raw[plOff + hp + sIdx++].toInt() and 0xff
                                        dhtCodes[tblIdx][sym] = code
                                        dhtLens[tblIdx][sym] = blen
                                        code++
                                    }
                                    code = code shl 1
                                }
                                hp += tot
                                dhtValid[tblIdx] = true
                            }
                        } else if (marker == 0xdd && plen >= 2) {
                            dri = ((raw[plOff].toInt() and 0xff) shl 8) or (raw[plOff + 1].toInt() and 0xff)
                        } else if (marker == 0xda && sofValid && plen >= 1) {
                            val ns = raw[plOff].toInt() and 0xff
                            if (ns < 1 || plen != 1 + 2 * ns + 3) throw IllegalArgumentException("Invalid 7ZART v3 SOS")
                            sosComps.clear()
                            for (j in 0 until ns) {
                                val cid = raw[plOff + 1 + 2 * j].toInt() and 0xff
                                val tdta = raw[plOff + 2 + 2 * j].toInt() and 0xff
                                val foundIdx = sofComps.indexOfFirst { it.cid == cid }
                                val td = tdta ushr 4
                                val ta = tdta and 0x0f
                                if (foundIdx < 0 || td > 3 || ta > 3) throw IllegalArgumentException("Invalid 7ZART v3 SOS selector")
                                sosComps += SosComp(foundIdx, sofComps[foundIdx].hs, sofComps[foundIdx].vs, td, ta)
                            }
                            sosSs = raw[plOff + 1 + 2 * ns].toInt() and 0xff
                            sosSe = raw[plOff + 2 + 2 * ns].toInt() and 0xff
                            val ahal = raw[plOff + 3 + 2 * ns].toInt() and 0xff
                            sosAh = ahal ushr 4
                            sosValid = true
                        }
                    }
                }
                continue
            }

            if (!sofValid || !sosValid || seg.niv == 0) throw IllegalArgumentException("Unexpected 7ZART v3 scan")
            val mcuBlocks = ArrayList<BlockSpec>()
            val totalMcus: Int
            if (sosComps.size > 1) {
                val mcuCols = (sofW + 8 * sofMaxH - 1) / (8 * sofMaxH)
                val mcuRows = (sofH + 8 * sofMaxV - 1) / (8 * sofMaxV)
                totalMcus = Math.toIntExact(mcuCols.toLong() * mcuRows.toLong())
                for (sc in sosComps) {
                    repeat(sc.hs * sc.vs) { mcuBlocks += BlockSpec(sc.cIdx, sc.td, sc.ta) }
                }
            } else {
                val sc = sosComps[0]
                val cw = (sofW.toLong() * sc.hs.toLong() + sofMaxH.toLong() - 1L) / sofMaxH.toLong()
                val chDim = (sofH.toLong() * sc.vs.toLong() + sofMaxV.toLong() - 1L) / sofMaxV.toLong()
                totalMcus = Math.toIntExact(((cw + 7L) / 8L) * ((chDim + 7L) / 8L))
                mcuBlocks += BlockSpec(sc.cIdx, sc.td, sc.ta)
            }

            if (sosSs < 0 || sosSe >= 64 || sosSs > sosSe) throw IllegalArgumentException("Invalid 7ZART v3 spectral bounds")
            val ew = EcsWriter()
            var ivIdx = 0
            var eobrun = 0

            fun writeCoefMag(s: Int) {
                val sign = signR.readBits(1)
                if (s == 1) {
                    ew.writeBits(sign, 1)
                } else {
                    val mask = (1 shl (s - 1)) - 1
                    var mag = magR.readBits(s - 1)
                    if (sign == 0) mag = mag xor mask
                    ew.writeBits((sign shl (s - 1)) or mag, s)
                }
            }

            for (mcuI in 0 until totalMcus) {
                if (!sofProg) {
                    for (blk in mcuBlocks) {
                        val dcTi = blk.td
                        val acTi = 4 or blk.ta
                        if (!dhtValid[dcTi] || !dhtValid[acTi] || blk.cIdx >= dcStreams.size || blk.cIdx >= acStreams.size) {
                            throw IllegalArgumentException("Missing 7ZART v3 table")
                        }
                        val dcs = dcStreams[blk.cIdx]
                        val acs = acStreams[blk.cIdx]
                        val s = dcs.nextU8()
                        if (s > 15 || dhtLens[dcTi][s] == 0) throw IllegalArgumentException("Invalid 7ZART v3 DC symbol")
                        ew.writeBits(dhtCodes[dcTi][s], dhtLens[dcTi][s])
                        if (s > 0) writeCoefMag(s)

                        var k = 1
                        while (k < 64) {
                            val rs = acs.nextU8()
                            if (dhtLens[acTi][rs] == 0) throw IllegalArgumentException("Invalid 7ZART v3 AC symbol")
                            ew.writeBits(dhtCodes[acTi][rs], dhtLens[acTi][rs])
                            if (rs == 0) break
                            val r = rs ushr 4
                            val aSize = rs and 0x0f
                            if (aSize == 0) {
                                k += 16
                            } else {
                                writeCoefMag(aSize)
                                k += r + 1
                            }
                        }
                    }
                } else if (sosSs == 0 && sosSe == 0) {
                    if (sosAh == 0) {
                        for (blk in mcuBlocks) {
                            val dcTi = blk.td
                            if (!dhtValid[dcTi] || blk.cIdx >= dcStreams.size) throw IllegalArgumentException("Missing 7ZART v3 DC stream")
                            val s = dcStreams[blk.cIdx].nextU8()
                            if (s > 15 || dhtLens[dcTi][s] == 0) throw IllegalArgumentException("Invalid 7ZART v3 prog DC")
                            ew.writeBits(dhtCodes[dcTi][s], dhtLens[dcTi][s])
                            if (s > 0) writeCoefMag(s)
                        }
                    } else {
                        repeat(mcuBlocks.size) { ew.writeBits(miscR.readBits(1), 1) }
                    }
                } else {
                    val blk = mcuBlocks[0]
                    val acTi = 4 or blk.ta
                    if (!dhtValid[acTi] || blk.cIdx >= acStreams.size || blk.cIdx >= nzMaps.size) {
                        throw IllegalArgumentException("Missing 7ZART v3 prog AC stream")
                    }
                    val acs = acStreams[blk.cIdx]
                    val nz = nzMaps[blk.cIdx]
                    val bBaseLong = mcuI.toLong() * 64L
                    if (bBaseLong < 0L || bBaseLong + 64L > nz.size.toLong()) {
                        throw IllegalArgumentException("7ZART v3 block overflow")
                    }
                    val bBase = bBaseLong.toInt()
                    if (sosAh == 0) {
                        if (eobrun > 0) {
                            eobrun--
                        } else {
                            var k = sosSs
                            while (k <= sosSe) {
                                val rs = acs.nextU8()
                                if (dhtLens[acTi][rs] == 0) throw IllegalArgumentException("Invalid 7ZART v3 prog AC")
                                ew.writeBits(dhtCodes[acTi][rs], dhtLens[acTi][rs])
                                val r = rs ushr 4
                                val aSize = rs and 0x0f
                                if (aSize > 0) {
                                    k += r
                                    if (k > sosSe) throw IllegalArgumentException("7ZART v3 spectral overflow")
                                    writeCoefMag(aSize)
                                    nz[bBase + k] = 1
                                    k++
                                } else if (r == 15) {
                                    k += 16
                                } else {
                                    val extra = if (r > 0) miscR.readBits(r) else 0
                                    if (r > 0) ew.writeBits(extra, r)
                                    eobrun = (1 shl r) + extra - 1
                                    break
                                }
                            }
                        }
                    } else {
                        var k = sosSs
                        if (eobrun == 0) {
                            while (k <= sosSe) {
                                val rs = acs.nextU8()
                                if (dhtLens[acTi][rs] == 0) throw IllegalArgumentException("Invalid 7ZART v3 refine AC")
                                ew.writeBits(dhtCodes[acTi][rs], dhtLens[acTi][rs])
                                var r = rs ushr 4
                                val aSize = rs and 0x0f
                                if (aSize != 0) {
                                    ew.writeBits(miscR.readBits(1), 1)
                                } else if (r < 15) {
                                    val extra = if (r > 0) miscR.readBits(r) else 0
                                    if (r > 0) ew.writeBits(extra, r)
                                    eobrun = (1 shl r) + extra
                                    break
                                }
                                while (k <= sosSe) {
                                    if (nz[bBase + k].toInt() != 0) {
                                        ew.writeBits(miscR.readBits(1), 1)
                                    } else {
                                        if (r == 0) break
                                        r--
                                    }
                                    k++
                                }
                                if (aSize != 0 && k <= sosSe) {
                                    nz[bBase + k] = 1
                                }
                                k++
                            }
                        }
                        if (eobrun > 0) {
                            while (k <= sosSe) {
                                if (nz[bBase + k].toInt() != 0) {
                                    ew.writeBits(miscR.readBits(1), 1)
                                }
                                k++
                            }
                            eobrun--
                        }
                    }
                }

                if (dri > 0 && ((mcuI + 1) % dri == 0) && (mcuI + 1) < totalMcus) {
                    if (ivIdx >= seg.niv) throw IllegalArgumentException("7ZART v3 restart overflow")
                    ew.finishInterval(seg.pads!![ivIdx].toInt() and 0xff, seg.rsts!![ivIdx].toInt() and 0xff)
                    ivIdx++
                    eobrun = 0
                }
            }
            if (ivIdx >= seg.niv) throw IllegalArgumentException("7ZART v3 missing scan trailer")
            ew.finishInterval(seg.pads!![ivIdx].toInt() and 0xff, seg.rsts!![ivIdx].toInt() and 0xff)
            out.write(ew.out.toByteArray())
        }
        return out.toByteArray()
    }

    /** Reads an unsigned 16-bit little-endian integer at `[pos, pos + 2)`. */
    private fun readU16Le(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8)

    /** Reads a 32-bit little-endian integer at `[pos, pos + 4)`. */
    private fun readU32Le(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8) or
            ((data[pos + 2].toInt() and 0xff) shl 16) or ((data[pos + 3].toInt() and 0xff) shl 24)
}
