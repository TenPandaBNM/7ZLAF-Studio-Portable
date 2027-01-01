package com.github.tenpandabnm.zlafplayer.decoder

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.pow
import kotlin.math.roundToLong

/**
 * Stream metadata, Vorbis comments, and optional embedded cover artwork probed from a native FLAC header.
 *
 * @property sampleRate Sample rate in Hz parsed from `STREAMINFO`.
 * @property channels Channel count (`1..8`) parsed from `STREAMINFO`.
 * @property bitsPerSample Bit depth per sample (`4..32`) parsed from `STREAMINFO`.
 * @property totalSamples Total inter-channel sample count (`0L` if unspecified in the stream).
 * @property tags Normalized lowercase tag map (`title`, `artist`, `album`, `year`, `genre`, `tracknumber`, `comment`).
 * @property artwork Raw encoded image bytes from the first `METADATA_BLOCK_PICTURE`, or `null` if absent.
 */
internal data class FlacProbeMetadata(
    val sampleRate: Int,
    val channels: Int,
    val bitsPerSample: Int,
    val totalSamples: Long,
    val tags: Map<String, String>,
    val artwork: ByteArray?,
)

/**
 * Pure-Kotlin reader for uncompressed linear PCM containers (RIFF/WAVE, AIFF/AIFC, Apple CAF)
 * plus lightweight metadata probing for FLAC and ISO-BMFF/MP4 DRM detection.
 */
internal object UncompressedAudioReader {
    /**
     * Sniffs the 12-byte container header of [inputFile] and, when it is a supported uncompressed
     * RIFF/WAVE, FORM/AIFF, FORM/AIFC, or Apple CAF (`caff`) linear PCM file, transcodes its
     * audio samples into [outputFile] as interleaved little-endian PCM.
     *
     * @param inputFile Candidate audio file to inspect and decode.
     * @param outputFile Destination file overwritten with raw interleaved little-endian PCM bytes
     *   (unsigned 8-bit for 1-byte PCM, signed 16/24/32-bit LE for 2/3/4-byte PCM; 32-bit float
     *   inputs are clamped to `[-1, 1]` and converted to signed 32-bit LE).
     * @param checkCancelled Periodic cancellation hook invoked during streaming I/O loops.
     * @return [DecodedAudio] pointing at [outputFile], or `null` if [inputFile] is not a recognized
     *   uncompressed container (caller should fall back to another decoder).
     * @throws IOException If a recognized container is malformed, uses an unsupported codec/channel count, or fails I/O.
     */
    fun tryDecodeToPcmFile(
        inputFile: File,
        outputFile: File,
        checkCancelled: () -> Unit,
    ): DecodedAudio? {
        if (inputFile.length() < 12L) return null
        val header = ByteArray(12)
        RandomAccessFile(inputFile, "r").use { raf ->
            raf.readFully(header)
        }
        val magic4 = String(header, 0, 4, Charsets.ISO_8859_1)
        val formType = String(header, 8, 4, Charsets.ISO_8859_1)
        return when {
            magic4 == "RIFF" && formType == "WAVE" -> decodeWave(inputFile, outputFile, checkCancelled)
            magic4 == "FORM" && (formType == "AIFF" || formType == "AIFC") ->
                decodeAiff(inputFile, outputFile, formType == "AIFC", checkCancelled)
            magic4 == "caff" -> decodeCaf(inputFile, outputFile, checkCancelled)
            else -> null
        }
    }

    /**
     * Probes metadata blocks of a native `fLaC` stream without decoding audio frames.
     *
     * Parses `STREAMINFO` (block type 0), `VORBIS_COMMENT` (block type 4, up to 4 MiB), and the
     * first `PICTURE` block (block type 6, up to 16 MiB).
     *
     * @param inputFile Candidate FLAC file.
     * @return Parsed [FlacProbeMetadata], or `null` if [inputFile] lacks `fLaC` magic or valid `STREAMINFO`.
     */
    fun probeFlacMetadata(inputFile: File): FlacProbeMetadata? {
        if (inputFile.length() < 42L) return null
        RandomAccessFile(inputFile, "r").use { raf ->
            val magic = ByteArray(4)
            raf.readFully(magic)
            if (String(magic, Charsets.ISO_8859_1) != "fLaC") return null

            var sampleRate = 0
            var channels = 0
            var bitsPerSample = 0
            var totalSamples = 0L
            val tags = LinkedHashMap<String, String>()
            var artwork: ByteArray? = null

            var isLast = false
            while (!isLast && raf.filePointer + 4 <= raf.length()) {
                val blockHdr = raf.readUnsignedByte()
                isLast = (blockHdr and 0x80) != 0
                val blockType = blockHdr and 0x7f
                val blockLen = (raf.readUnsignedByte() shl 16) or
                    (raf.readUnsignedByte() shl 8) or
                    raf.readUnsignedByte()
                val nextPos = raf.filePointer + blockLen
                if (nextPos > raf.length()) break

                if (blockType == 0 && blockLen >= 34) {
                    val si = ByteArray(34)
                    raf.readFully(si)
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
                    val vc = ByteArray(blockLen)
                    raf.readFully(vc)
                    parseVorbisComments(vc, tags)
                } else if (blockType == 6 && artwork == null && blockLen in 32..16_777_216) {
                    artwork = readFlacPictureFromRaf(raf, nextPos)
                }
                raf.seek(nextPos)
            }
            if (sampleRate <= 0 || channels <= 0) return null
            return FlacProbeMetadata(sampleRate, channels, bitsPerSample, totalSamples, tags, artwork)
        }
    }

    /**
     * Scans the leading 512 KiB of an ISO-BMFF/MP4 (`ftyp`) file for DRM-protected sample-entry codec boxes.
     *
     * @param inputFile Candidate MP4/M4A file.
     * @return `true` if the file starts with an `ftyp` box and contains a protected codec tag (e.g. FairPlay/CENC).
     */
    fun detectMp4ProtectedCodecTag(inputFile: File): Boolean {
        val len = inputFile.length()
        if (len < 16L) return false
        val scanBytes = minOf(len, 512_000L).toInt()
        val buf = ByteArray(scanBytes)
        RandomAccessFile(inputFile, "r").use { it.readFully(buf) }
        val isIsoBmff = scanBytes >= 12 &&
            buf[4] == 'f'.code.toByte() &&
            buf[5] == 't'.code.toByte() &&
            buf[6] == 'y'.code.toByte() &&
            buf[7] == 'p'.code.toByte()
        if (!isIsoBmff) return false
        return scanIsoBmffBoxesForProtection(buf, 0, scanBytes)
    }

    /**
     * Recursively walks ISO-BMFF boxes within `buf[start until limit]` looking for protected codec FourCCs.
     *
     * Descends into container boxes (`moov`, `trak`, `mdia`, `minf`, `stbl`, `udta`) and skips the
     * 8-byte FullBox header (`version`/`flags` + `entry_count`) before inspecting `stsd` child entries.
     */
    private fun scanIsoBmffBoxesForProtection(buf: ByteArray, start: Int, limit: Int): Boolean {
        var pos = start
        while (pos + 8 <= limit) {
            val size32 = readU32BeLong(buf, pos)
            val type = String(buf, pos + 4, 4, Charsets.ISO_8859_1)
            val headerLen = if (size32 == 1L) 16 else 8
            val boxSize = when {
                size32 == 0L -> (limit - pos).toLong()
                size32 == 1L -> {
                    if (pos + 16 > limit) return false
                    (readU32BeLong(buf, pos + 8) shl 32) or readU32BeLong(buf, pos + 12)
                }
                else -> size32
            }
            if (boxSize < headerLen || pos + boxSize > limit) break
            if (isProtectedCodecTag(type)) return true
            val boxEnd = (pos + boxSize).toInt()
            when (type) {
                "moov", "trak", "mdia", "minf", "stbl", "udta" -> {
                    if (scanIsoBmffBoxesForProtection(buf, pos + headerLen, boxEnd)) return true
                }
                "stsd" -> {
                    if (pos + headerLen + 8 <= boxEnd &&
                        scanIsoBmffBoxesForProtection(buf, pos + headerLen + 8, boxEnd)
                    ) return true
                }
            }
            pos = boxEnd
        }
        return false
    }

    /**
     * Parses a little-endian Vorbis comment payload into normalized lowercase keys in [tags].
     *
     * First occurrence of each normalized key wins; `year`/`date` values longer than 4 characters are
     * truncated to the 4-digit year prefix.
     */
    private fun parseVorbisComments(vc: ByteArray, tags: MutableMap<String, String>) {
        if (vc.size < 8) return
        var p = 0
        val vendorLen = readI32Le(vc, p); p += 4
        if (vendorLen < 0 || p + vendorLen + 4 > vc.size) return
        p += vendorLen
        val count = readI32Le(vc, p); p += 4
        if (count < 0 || count > 4096) return
        repeat(count) {
            if (p + 4 > vc.size) return
            val cLen = readI32Le(vc, p); p += 4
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
                        "year" -> "year"
                        "date" -> "year"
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
     * Reads raw embedded artwork bytes from a FLAC `METADATA_BLOCK_PICTURE` at the current [raf] position.
     *
     * Enforces [blockEnd] bounds and a 16 MiB payload cap, returning `null` on malformed lengths.
     */
    private fun readFlacPictureFromRaf(raf: RandomAccessFile, blockEnd: Long): ByteArray? {
        if (raf.filePointer + 8 > blockEnd) return null
        raf.skipBytes(4) // skip picture type
        val mimeLen = raf.readInt()
        if (mimeLen < 0 || raf.filePointer + mimeLen + 4 > blockEnd) return null
        raf.skipBytes(mimeLen)
        val descLen = raf.readInt()
        if (descLen < 0 || raf.filePointer + descLen + 20 > blockEnd) return null
        raf.skipBytes(descLen + 16) // skip description + width, height, depth, colors
        val dataLen = raf.readInt()
        if (dataLen <= 0 || dataLen > 16_777_216 || raf.filePointer + dataLen > blockEnd) return null
        val out = ByteArray(dataLen)
        raf.readFully(out)
        return out
    }

    /**
     * Parses a RIFF/WAVE file (`fmt `, `data`, and `LIST`/`INFO` chunks) and streams PCM to [outputFile].
     *
     * Supports mono/stereo linear PCM (`formatTag = 1`), 32-bit IEEE float (`formatTag = 3`), and
     * `WAVE_FORMAT_EXTENSIBLE` (`0xFFFE`) with the standard `KSDATAFORMAT_SUBTYPE` GUID tail. Handles
     * sub-byte/non-packed valid bit depths via MSB alignment and bitmasking, and passes through exact
     * little-endian integer PCM without re-packing.
     *
     * @throws IOException If required chunks are missing, the format/channel count is unsupported, or data is empty.
     */
    private fun decodeWave(
        inputFile: File,
        outputFile: File,
        checkCancelled: () -> Unit,
    ): DecodedAudio {
        RandomAccessFile(inputFile, "r").use { raf ->
            raf.seek(12L)
            var audioFormat = 0
            var channels = 0
            var sampleRate = 0
            var containerBitsPerSample = 0
            var validBitsPerSample = 0
            var isFloat = false
            var dataOffset = -1L
            var dataSize = 0L
            val tags = LinkedHashMap<String, String>()

            while (raf.filePointer + 8 <= raf.length()) {
                val idBytes = ByteArray(4)
                raf.readFully(idBytes)
                val id = String(idBytes, Charsets.ISO_8859_1)
                val chunkSize = readU32LeRaf(raf)
                val chunkStart = raf.filePointer
                val boundedEnd = minOf(raf.length(), chunkStart + chunkSize)

                when (id) {
                    "fmt " -> {
                        if (chunkSize < 16L) throw IOException("Truncated WAV fmt chunk")
                        audioFormat = readU16LeRaf(raf)
                        channels = readU16LeRaf(raf)
                        sampleRate = readU32LeRaf(raf).toInt()
                        raf.skipBytes(4) // byteRate
                        val blockAlign = readU16LeRaf(raf)
                        val fmtBitsPerSample = readU16LeRaf(raf)
                        containerBitsPerSample = if (blockAlign > 0 && channels > 0) {
                            (blockAlign / channels) * 8
                        } else {
                            fmtBitsPerSample
                        }
                        validBitsPerSample = fmtBitsPerSample
                        if (audioFormat == 0xfffe && chunkSize >= 40L) {
                            val cbSize = readU16LeRaf(raf)
                            if (cbSize >= 22) {
                                val validBits = readU16LeRaf(raf)
                                if (validBits > 0) validBitsPerSample = validBits
                                raf.skipBytes(4) // channelMask
                                val subFmt = readU16LeRaf(raf)
                                val guidTail = ByteArray(14)
                                raf.readFully(guidTail)
                                val ksMediaTail = byteArrayOf(
                                    0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                                    0x80.toByte(), 0x00, 0x00, 0xAA.toByte(), 0x00, 0x38, 0x9B.toByte(), 0x71,
                                )
                                if (!guidTail.contentEquals(ksMediaTail)) {
                                    throw IOException("Unsupported extensible WAV subformat")
                                }
                                audioFormat = subFmt
                            }
                        }
                        isFloat = when (audioFormat) {
                            1 -> false
                            3 -> true
                            else -> throw IOException("Unsupported WAV format tag: $audioFormat")
                        }
                    }
                    "data" -> {
                        dataOffset = chunkStart
                        dataSize = boundedEnd - chunkStart
                    }
                    "LIST" -> {
                        if (chunkSize >= 4L) {
                            val listType = ByteArray(4)
                            raf.readFully(listType)
                            if (String(listType, Charsets.ISO_8859_1) == "INFO") {
                                parseRiffInfoTags(raf, boundedEnd, tags)
                            }
                        }
                    }
                }
                val paddedNext = chunkStart + chunkSize + (chunkSize and 1L)
                if (paddedNext < chunkStart || paddedNext >= raf.length()) break
                raf.seek(paddedNext)
            }

            if (dataOffset < 0 || sampleRate <= 0) throw IOException("Invalid WAV file: missing fmt or data chunk")
            if (channels !in 1..2) throw IOException("Only mono and stereo audio are supported")
            val containerBytesPerSample = when {
                isFloat && containerBitsPerSample == 32 -> 4
                !isFloat && containerBitsPerSample == 8 -> 1
                !isFloat && containerBitsPerSample == 16 -> 2
                !isFloat && containerBitsPerSample == 24 -> 3
                !isFloat && containerBitsPerSample == 32 -> 4
                else -> throw IOException("Unsupported WAV container bit depth: $containerBitsPerSample")
            }
            if (validBitsPerSample <= 0 || validBitsPerSample > containerBitsPerSample) {
                throw IOException("Invalid WAV valid bits per sample ($validBitsPerSample in $containerBitsPerSample-bit container)")
            }
            val dstSampleWidth = if (isFloat) {
                4
            } else {
                when (validBitsPerSample) {
                    in 1..8 -> 1
                    in 9..16 -> 2
                    in 17..24 -> 3
                    in 25..32 -> 4
                    else -> throw IOException("Unsupported WAV bit depth: $validBitsPerSample")
                }
            }
            val srcFrameSize = channels * containerBytesPerSample
            val validBytes = dataSize - (dataSize % srcFrameSize)
            if (validBytes <= 0L) throw IOException("Decoded WAV audio is empty")
            val framesLong = validBytes / srcFrameSize
            if (framesLong > Int.MAX_VALUE) throw IOException("Decoded audio is too long")

            raf.seek(dataOffset)
            outputFile.outputStream().buffered().use { out ->
                val chunkFrames = 8192
                val inBuf = ByteArray(srcFrameSize * chunkFrames)
                val exactRawPassThrough = !isFloat &&
                    containerBytesPerSample == dstSampleWidth &&
                    validBitsPerSample == dstSampleWidth * 8
                val msbMask = if (validBitsPerSample >= 32) -1 else (-1 shl (32 - validBitsPerSample))
                val outBuf = if (exactRawPassThrough) {
                    ByteArray(0)
                } else {
                    ByteArray(channels * dstSampleWidth * chunkFrames)
                }
                var remaining = validBytes
                while (remaining > 0L) {
                    checkCancelled()
                    val toRead = minOf(remaining, inBuf.size.toLong()).toInt()
                    raf.readFully(inBuf, 0, toRead)
                    if (exactRawPassThrough) {
                        out.write(inBuf, 0, toRead)
                    } else if (isFloat) {
                        val bbIn = ByteBuffer.wrap(inBuf, 0, toRead).order(ByteOrder.LITTLE_ENDIAN)
                        val bbOut = ByteBuffer.wrap(outBuf, 0, toRead).order(ByteOrder.LITTLE_ENDIAN)
                        repeat(toRead / 4) {
                            val rawF = bbIn.float
                            val f = if (rawF.isFinite()) rawF.coerceIn(-1.0f, 1.0f) else 0.0f
                            val s32 = (f.toDouble() * 2147483647.0).roundToLong()
                                .coerceIn(-2147483648L, 2147483647L).toInt()
                            bbOut.putInt(s32)
                        }
                        out.write(outBuf, 0, toRead)
                    } else {
                        val samplesInChunk = toRead / containerBytesPerSample
                        var r = 0
                        var w = 0
                        repeat(samplesInChunk) {
                            val msb32 = when (containerBytesPerSample) {
                                1 -> ((inBuf[r++].toInt() and 0xff) - 128) shl 24
                                2 -> {
                                    val b0 = inBuf[r++].toInt() and 0xff
                                    val b1 = inBuf[r++].toInt() and 0xff
                                    (b0 or (b1 shl 8)) shl 16
                                }
                                3 -> {
                                    val b0 = inBuf[r++].toInt() and 0xff
                                    val b1 = inBuf[r++].toInt() and 0xff
                                    val b2 = inBuf[r++].toInt() and 0xff
                                    (b0 shl 8) or (b1 shl 16) or (b2 shl 24)
                                }
                                else -> {
                                    val b0 = inBuf[r++].toInt() and 0xff
                                    val b1 = inBuf[r++].toInt() and 0xff
                                    val b2 = inBuf[r++].toInt() and 0xff
                                    val b3 = inBuf[r++].toInt() and 0xff
                                    b0 or (b1 shl 8) or (b2 shl 16) or (b3 shl 24)
                                }
                            } and msbMask
                            when (dstSampleWidth) {
                                1 -> outBuf[w++] = (((msb32 shr 24) + 128) and 0xff).toByte()
                                2 -> {
                                    val s16 = msb32 shr 16
                                    outBuf[w++] = s16.toByte()
                                    outBuf[w++] = (s16 ushr 8).toByte()
                                }
                                3 -> {
                                    val s24 = msb32 shr 8
                                    outBuf[w++] = s24.toByte()
                                    outBuf[w++] = (s24 ushr 8).toByte()
                                    outBuf[w++] = (s24 ushr 16).toByte()
                                }
                                else -> {
                                    outBuf[w++] = msb32.toByte()
                                    outBuf[w++] = (msb32 ushr 8).toByte()
                                    outBuf[w++] = (msb32 ushr 16).toByte()
                                    outBuf[w++] = (msb32 ushr 24).toByte()
                                }
                            }
                        }
                        out.write(outBuf, 0, w)
                    }
                    remaining -= toRead
                }
            }

            return DecodedAudio(
                metadata = mapOf("tags" to tags, "art_bytes" to null),
                channels = channels,
                sampleWidth = dstSampleWidth,
                sampleRate = sampleRate,
                numFrames = framesLong.toInt(),
                pcm = ByteArray(0),
                pcmFile = outputFile,
            )
        }
    }

    /**
     * Parses RIFF `LIST`/`INFO` metadata sub-chunks (`INAM`, `IART`, `IPRD`, `ICRD`, `IGNR`, `ITRK`/`IPRT`, `ICMT`)
     * up to [endPos], respecting 2-byte word alignment padding.
     */
    private fun parseRiffInfoTags(raf: RandomAccessFile, endPos: Long, tags: MutableMap<String, String>) {
        while (raf.filePointer + 8 <= endPos) {
            val idBytes = ByteArray(4)
            raf.readFully(idBytes)
            val id = String(idBytes, Charsets.ISO_8859_1)
            val sz = readU32LeRaf(raf)
            val start = raf.filePointer
            val mappedKey = when (id) {
                "INAM" -> "title"
                "IART" -> "artist"
                "IPRD" -> "album"
                "ICRD" -> "year"
                "IGNR" -> "genre"
                "ITRK", "IPRT" -> "tracknumber"
                "ICMT" -> "comment"
                else -> null
            }
            if (sz in 1..65536 && start + sz <= endPos && mappedKey != null) {
                val raw = ByteArray(sz.toInt())
                raf.readFully(raw)
                val str = String(raw, Charsets.UTF_8).trimEnd('\u0000', ' ', '\r', '\n')
                if (str.isNotBlank() && !tags.containsKey(mappedKey)) {
                    tags[mappedKey] = if (mappedKey == "year" && str.length > 4) str.take(4) else str
                }
            }
            val next = start + sz + (sz and 1L)
            if (next < start || next > endPos) break
            raf.seek(next)
        }
    }

    /**
     * Parses a big-endian IFF `FORM`/`AIFF` or `AIFC` file (`COMM`, `SSND`, and `NAME`/`AUTH`/`ANNO` chunks)
     * and transcodes linear PCM (`NONE`, `twos`, `sowt`, `fl32`/`FL32`) to little-endian PCM in [outputFile].
     *
     * @param isAifc `true` when the form type is `AIFC` (reads the 4-byte compression FourCC in `COMM`).
     * @throws IOException If chunks are malformed, compression or channel count is unsupported, or audio is empty.
     */
    private fun decodeAiff(
        inputFile: File,
        outputFile: File,
        isAifc: Boolean,
        checkCancelled: () -> Unit,
    ): DecodedAudio {
        RandomAccessFile(inputFile, "r").use { raf ->
            raf.seek(12L)
            var channels = 0
            var numFrames = 0L
            var sampleSizeBits = 0
            var sampleRate = 0
            var compression = "NONE"
            var ssndDataOffset = -1L
            var ssndDataBytes = 0L
            val tags = LinkedHashMap<String, String>()

            while (raf.filePointer + 8 <= raf.length()) {
                val idBytes = ByteArray(4)
                raf.readFully(idBytes)
                val id = String(idBytes, Charsets.ISO_8859_1)
                val sz = readU32BeRaf(raf)
                val start = raf.filePointer
                val boundedEnd = minOf(raf.length(), start + sz)

                when (id) {
                    "COMM" -> {
                        if (sz < 18L) throw IOException("Truncated AIFF COMM chunk")
                        channels = raf.readUnsignedShort()
                        numFrames = readU32BeRaf(raf)
                        sampleSizeBits = raf.readUnsignedShort()
                        val ext80 = ByteArray(10)
                        raf.readFully(ext80)
                        sampleRate = parseIeee80ExtendedSampleRate(ext80)
                        if (isAifc && sz >= 22L) {
                            val compBytes = ByteArray(4)
                            raf.readFully(compBytes)
                            compression = String(compBytes, Charsets.ISO_8859_1)
                        }
                    }
                    "SSND" -> {
                        if (sz >= 8L) {
                            val offset = readU32BeRaf(raf)
                            raf.skipBytes(4) // blockSize
                            ssndDataOffset = raf.filePointer + offset
                            ssndDataBytes = maxOf(0L, boundedEnd - ssndDataOffset)
                        }
                    }
                    "NAME", "AUTH", "ANNO" -> {
                        if (sz in 1..65536 && start + sz <= raf.length()) {
                            val raw = ByteArray(sz.toInt())
                            raf.readFully(raw)
                            val str = String(raw, Charsets.UTF_8).trimEnd('\u0000', ' ')
                            val key = when (id) {
                                "NAME" -> "title"
                                "AUTH" -> "artist"
                                else -> "comment"
                            }
                            if (str.isNotBlank() && !tags.containsKey(key)) {
                                tags[key] = str
                            }
                        }
                    }
                }
                val next = start + sz + (sz and 1L)
                if (next < start || next >= raf.length()) break
                raf.seek(next)
            }

            if (ssndDataOffset < 0 || sampleRate <= 0 || numFrames <= 0L) {
                throw IOException("Invalid AIFF file")
            }
            if (channels !in 1..2) throw IOException("Only mono and stereo audio are supported")
            val littleEndian = when (compression) {
                "NONE", "twos", "fl32", "FL32" -> false
                "sowt" -> true
                else -> throw IOException("Unsupported AIFC compression: $compression")
            }
            val isFloat = compression.equals("fl32", ignoreCase = true)
            val sampleWidth = when (sampleSizeBits) {
                in 1..8 -> 1
                in 9..16 -> 2
                in 17..24 -> 3
                in 25..32 -> 4
                else -> throw IOException("Unsupported AIFF sample size: $sampleSizeBits")
            }
            val frameSize = channels * sampleWidth
            val maxFramesFromData = ssndDataBytes / frameSize
            val actualFrames = minOf(numFrames, maxFramesFromData)
            if (actualFrames <= 0L || actualFrames > Int.MAX_VALUE) {
                throw IOException("Decoded AIFF audio is empty or too long")
            }

            raf.seek(ssndDataOffset)
            transcodeLinearPcmToLittleEndian(
                raf = raf,
                outputFile = outputFile,
                totalBytes = actualFrames * frameSize,
                sampleWidth = sampleWidth,
                isLittleEndian = littleEndian,
                isFloat = isFloat,
                signedEightBit = true,
                checkCancelled = checkCancelled,
            )

            return DecodedAudio(
                metadata = mapOf("tags" to tags, "art_bytes" to null),
                channels = channels,
                sampleWidth = sampleWidth,
                sampleRate = sampleRate,
                numFrames = actualFrames.toInt(),
                pcm = ByteArray(0),
                pcmFile = outputFile,
            )
        }
    }

    /**
     * Parses an Apple Core Audio Format v1 (`caff`) file (`desc`, `data`, and `info` chunks) and
     * transcodes packed linear PCM (`lpcm`, 8/16/24/32-bit integer or 32-bit float) to little-endian
     * PCM in [outputFile].
     *
     * Supports streaming `data` chunks with `chunkSize == -1` (extending to EOF) and skips the leading
     * 4-byte `mEditCount` field in `data`.
     *
     * @throws IOException If the CAF version, codec, channel count, or frame packing is unsupported.
     */
    private fun decodeCaf(
        inputFile: File,
        outputFile: File,
        checkCancelled: () -> Unit,
    ): DecodedAudio {
        RandomAccessFile(inputFile, "r").use { raf ->
            raf.seek(4L)
            val version = raf.readUnsignedShort()
            raf.skipBytes(2) // flags
            if (version != 1) throw IOException("Unsupported CAF version: $version")

            var sampleRate = 0
            var formatId = ""
            var formatFlags = 0
            var bytesPerPacket = 0
            var framesPerPacket = 0
            var channels = 0
            var bitsPerChannel = 0
            var dataOffset = -1L
            var dataBytes = 0L
            val tags = LinkedHashMap<String, String>()

            while (raf.filePointer + 12 <= raf.length()) {
                val typeBytes = ByteArray(4)
                raf.readFully(typeBytes)
                val chunkType = String(typeBytes, Charsets.ISO_8859_1)
                val chunkSize = raf.readLong()
                val start = raf.filePointer
                val effectiveSize = if (chunkSize < 0L) (raf.length() - start) else chunkSize
                val boundedEnd = minOf(raf.length(), start + effectiveSize)

                when (chunkType) {
                    "desc" -> {
                        if (effectiveSize < 32L) throw IOException("Truncated CAF desc chunk")
                        sampleRate = java.lang.Double.longBitsToDouble(raf.readLong()).roundToLong().toInt()
                        val fmtBytes = ByteArray(4)
                        raf.readFully(fmtBytes)
                        formatId = String(fmtBytes, Charsets.ISO_8859_1)
                        formatFlags = raf.readInt()
                        bytesPerPacket = raf.readInt()
                        framesPerPacket = raf.readInt()
                        channels = raf.readInt()
                        bitsPerChannel = raf.readInt()
                    }
                    "data" -> {
                        if (effectiveSize >= 4L) {
                            raf.skipBytes(4) // mEditCount
                            dataOffset = raf.filePointer
                            dataBytes = maxOf(0L, boundedEnd - dataOffset)
                        }
                    }
                    "info" -> {
                        if (effectiveSize in 4..262_144) {
                            val numEntries = raf.readInt()
                            val raw = ByteArray((boundedEnd - raf.filePointer).toInt())
                            raf.readFully(raw)
                            parseCafInfoStrings(raw, numEntries, tags)
                        }
                    }
                }
                if (chunkSize < 0L || boundedEnd < start || boundedEnd >= raf.length()) break
                raf.seek(boundedEnd)
            }

            if (formatId != "lpcm" || framesPerPacket != 1) {
                throw IOException("Unsupported CAF codec: $formatId")
            }
            if (dataOffset < 0 || sampleRate <= 0) throw IOException("Invalid CAF audio stream")
            if (channels !in 1..2) throw IOException("Only mono and stereo audio are supported")
            val isFloat = (formatFlags and 1) != 0
            val isLittleEndian = (formatFlags and 2) != 0
            val sampleWidth = when (bitsPerChannel) {
                8 -> 1
                16 -> 2
                24 -> 3
                32 -> 4
                else -> throw IOException("Unsupported CAF bit depth: $bitsPerChannel")
            }
            val frameSize = if (bytesPerPacket > 0) bytesPerPacket else (channels * sampleWidth)
            if (frameSize != channels * sampleWidth) {
                throw IOException("Unsupported non-packed CAF frame layout")
            }
            val validBytes = dataBytes - (dataBytes % frameSize)
            if (validBytes <= 0L) throw IOException("Decoded CAF audio is empty")
            val framesLong = validBytes / frameSize
            if (framesLong > Int.MAX_VALUE) throw IOException("Decoded audio is too long")

            raf.seek(dataOffset)
            transcodeLinearPcmToLittleEndian(
                raf = raf,
                outputFile = outputFile,
                totalBytes = validBytes,
                sampleWidth = sampleWidth,
                isLittleEndian = isLittleEndian,
                isFloat = isFloat,
                signedEightBit = true,
                checkCancelled = checkCancelled,
            )

            return DecodedAudio(
                metadata = mapOf("tags" to tags, "art_bytes" to null),
                channels = channels,
                sampleWidth = sampleWidth,
                sampleRate = sampleRate,
                numFrames = framesLong.toInt(),
                pcm = ByteArray(0),
                pcmFile = outputFile,
            )
        }
    }

    /**
     * Parses up to 512 null-terminated UTF-8 key/value pairs from a CAF `info` chunk into [tags].
     */
    private fun parseCafInfoStrings(raw: ByteArray, numEntries: Int, tags: MutableMap<String, String>) {
        var p = 0
        fun nextCString(): String? {
            if (p >= raw.size) return null
            val start = p
            while (p < raw.size && raw[p].toInt() != 0) p++
            val s = String(raw, start, p - start, Charsets.UTF_8)
            if (p < raw.size) p++
            return s
        }
        repeat(numEntries.coerceIn(0, 512)) {
            val k = nextCString()?.trim()?.lowercase() ?: return
            val v = nextCString()?.trim() ?: return
            val mapped = when (k) {
                "title", "artist", "album", "genre", "year", "comment" -> k
                "date", "recorded date" -> "year"
                "track number", "tracknumber" -> "tracknumber"
                "comments" -> "comment"
                else -> null
            }
            if (mapped != null && v.isNotEmpty() && !tags.containsKey(mapped)) {
                tags[mapped] = if (mapped == "year" && v.length > 4) v.take(4) else v
            }
        }
    }

    /**
     * Streams [totalBytes] of linear PCM from [raf] into [outputFile], normalizing to little-endian
     * integer PCM (unsigned 8-bit for `sampleWidth == 1`, signed 16/24/32-bit LE for `2..4`).
     *
     * 32-bit IEEE float inputs are clamped to `[-1.0, 1.0]` (with non-finite values zeroed) and scaled
     * to signed 32-bit integers; big-endian multi-byte integers are byte-swapped; signed 8-bit inputs
     * are offset by `+128` when [signedEightBit] is `true`.
     */
    private fun transcodeLinearPcmToLittleEndian(
        raf: RandomAccessFile,
        outputFile: File,
        totalBytes: Long,
        sampleWidth: Int,
        isLittleEndian: Boolean,
        isFloat: Boolean,
        signedEightBit: Boolean,
        checkCancelled: () -> Unit,
    ) {
        outputFile.outputStream().buffered().use { out ->
            val bufSize = sampleWidth * 16384
            val inBuf = ByteArray(bufSize)
            val outBuf = ByteArray(bufSize)
            var remaining = totalBytes
            while (remaining > 0L) {
                checkCancelled()
                val toRead = minOf(remaining, inBuf.size.toLong()).toInt()
                raf.readFully(inBuf, 0, toRead)
                if (isFloat && sampleWidth == 4) {
                    val bbIn = ByteBuffer.wrap(inBuf, 0, toRead)
                        .order(if (isLittleEndian) ByteOrder.LITTLE_ENDIAN else ByteOrder.BIG_ENDIAN)
                    val bbOut = ByteBuffer.wrap(outBuf, 0, toRead).order(ByteOrder.LITTLE_ENDIAN)
                    repeat(toRead / 4) {
                        val rawF = bbIn.float
                        val f = if (rawF.isFinite()) rawF.coerceIn(-1.0f, 1.0f) else 0.0f
                        val s32 = (f.toDouble() * 2147483647.0).roundToLong()
                            .coerceIn(-2147483648L, 2147483647L).toInt()
                        bbOut.putInt(s32)
                    }
                    out.write(outBuf, 0, toRead)
                } else if (sampleWidth == 1) {
                    if (signedEightBit) {
                        for (i in 0 until toRead) {
                            outBuf[i] = ((inBuf[i].toInt() + 128) and 0xff).toByte()
                        }
                        out.write(outBuf, 0, toRead)
                    } else {
                        out.write(inBuf, 0, toRead)
                    }
                } else if (isLittleEndian) {
                    out.write(inBuf, 0, toRead)
                } else {
                    when (sampleWidth) {
                        2 -> {
                            var i = 0
                            while (i < toRead) {
                                outBuf[i] = inBuf[i + 1]
                                outBuf[i + 1] = inBuf[i]
                                i += 2
                            }
                        }
                        3 -> {
                            var i = 0
                            while (i < toRead) {
                                outBuf[i] = inBuf[i + 2]
                                outBuf[i + 1] = inBuf[i + 1]
                                outBuf[i + 2] = inBuf[i]
                                i += 3
                            }
                        }
                        4 -> {
                            var i = 0
                            while (i < toRead) {
                                outBuf[i] = inBuf[i + 3]
                                outBuf[i + 1] = inBuf[i + 2]
                                outBuf[i + 2] = inBuf[i + 1]
                                outBuf[i + 3] = inBuf[i]
                                i += 4
                            }
                        }
                    }
                    out.write(outBuf, 0, toRead)
                }
                remaining -= toRead
            }
        }
    }

    /**
     * Decodes a 10-byte big-endian IEEE 754 80-bit extended-precision floating-point sample rate
     * as stored in AIFF `COMM` chunks, returning `0` if zero or out of valid exponent bounds.
     */
    private fun parseIeee80ExtendedSampleRate(bytes: ByteArray): Int {
        val exp = (((bytes[0].toInt() and 0x7f) shl 8) or (bytes[1].toInt() and 0xff)) - 16383
        var mantissa = 0UL
        for (i in 2 until 10) {
            mantissa = (mantissa shl 8) or (bytes[i].toInt() and 0xff).toULong()
        }
        if (mantissa == 0UL || exp < -30 || exp > 40) return 0
        val rate = mantissa.toDouble() * 2.0.pow(exp - 63)
        return rate.roundToLong().coerceIn(0L, Int.MAX_VALUE.toLong()).toInt()
    }

    /** Reads an unsigned 16-bit little-endian integer from [raf]. */
    private fun readU16LeRaf(raf: RandomAccessFile): Int {
        val b0 = raf.readUnsignedByte()
        val b1 = raf.readUnsignedByte()
        return b0 or (b1 shl 8)
    }

    /** Reads an unsigned 32-bit little-endian integer from [raf] as a non-negative [Long]. */
    private fun readU32LeRaf(raf: RandomAccessFile): Long {
        val b0 = raf.readUnsignedByte().toLong()
        val b1 = raf.readUnsignedByte().toLong()
        val b2 = raf.readUnsignedByte().toLong()
        val b3 = raf.readUnsignedByte().toLong()
        return b0 or (b1 shl 8) or (b2 shl 16) or (b3 shl 24)
    }

    /** Reads an unsigned 32-bit big-endian integer from [raf] as a non-negative [Long]. */
    private fun readU32BeRaf(raf: RandomAccessFile): Long =
        raf.readInt().toLong() and 0xffffffffL

    /** Reads a signed 32-bit little-endian integer from [b] starting at offset [p]. */
    private fun readI32Le(b: ByteArray, p: Int): Int =
        (b[p].toInt() and 0xff) or
            ((b[p + 1].toInt() and 0xff) shl 8) or
            ((b[p + 2].toInt() and 0xff) shl 16) or
            ((b[p + 3].toInt() and 0xff) shl 24)

    /** Reads a signed 32-bit big-endian integer from [b] starting at offset [p]. */
    private fun readI32Be(b: ByteArray, p: Int): Int =
        ((b[p].toInt() and 0xff) shl 24) or
            ((b[p + 1].toInt() and 0xff) shl 16) or
            ((b[p + 2].toInt() and 0xff) shl 8) or
            (b[p + 3].toInt() and 0xff)

    /** Reads an unsigned 32-bit big-endian integer from [b] at offset [p] as a non-negative [Long]. */
    private fun readU32BeLong(b: ByteArray, p: Int): Long =
        readI32Be(b, p).toLong() and 0xffffffffL
}
