package com.github.tenpandabnm.zlafplayer.decoder

import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.file.Files
import java.util.zip.InflaterInputStream
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import org.tukaani.xz.LZMA2Options
import org.tukaani.xz.XZOutputStream

class UncompressedAndArtworkDecoderTest {
    @Test
    fun decodesWav16And24BitWithRiffInfoTags() {
        val dir = Files.createTempDirectory("zlaf-jvm-wav").toFile()
        try {
            val pcm24 = byteArrayOf(
                0x12, 0x34, 0x56, 0x78.toByte(), 0x9A.toByte(), 0xBC.toByte(),
                0x00, 0x00, 0x80.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0x7F,
            )
            val wav = File(dir, "sample24.wav")
            val out = File(dir, "out24.pcm")

            val title = "Crystal Track\u0000".toByteArray(Charsets.UTF_8)
            val artist = "TenPanda\u0000".toByteArray(Charsets.UTF_8)
            val infoBody = ByteBuffer.allocate(
                4 + 8 + title.size + (title.size and 1) + 8 + artist.size + (artist.size and 1),
            ).order(ByteOrder.LITTLE_ENDIAN).apply {
                put("INFO".toByteArray(Charsets.ISO_8859_1))
                put("INAM".toByteArray(Charsets.ISO_8859_1))
                putInt(title.size)
                put(title)
                if ((title.size and 1) == 1) put(0)
                put("IART".toByteArray(Charsets.ISO_8859_1))
                putInt(artist.size)
                put(artist)
                if ((artist.size and 1) == 1) put(0)
            }.array()

            val riffSize = 4 + 24 + (8 + infoBody.size) + 8 + pcm24.size
            val bb = ByteBuffer.allocate(8 + riffSize).order(ByteOrder.LITTLE_ENDIAN).apply {
                put("RIFF".toByteArray(Charsets.ISO_8859_1))
                putInt(riffSize)
                put("WAVE".toByteArray(Charsets.ISO_8859_1))
                put("fmt ".toByteArray(Charsets.ISO_8859_1))
                putInt(16)
                putShort(1)
                putShort(2)
                putInt(96000)
                putInt(96000 * 6)
                putShort(6)
                putShort(24)
                put("LIST".toByteArray(Charsets.ISO_8859_1))
                putInt(infoBody.size)
                put(infoBody)
                put("data".toByteArray(Charsets.ISO_8859_1))
                putInt(pcm24.size)
                put(pcm24)
            }
            wav.writeBytes(bb.array())

            val decoded = UncompressedAudioReader.tryDecodeToPcmFile(wav, out) {}
            assertNotNull(decoded)
            assertEquals(96000, decoded!!.sampleRate)
            assertEquals(2, decoded.channels)
            assertEquals(3, decoded.sampleWidth)
            assertEquals(2, decoded.numFrames)
            assertArrayEquals(pcm24, out.readBytes())
            val tags = decoded.metadata["tags"] as Map<*, *>
            assertEquals("Crystal Track", tags["title"])
            assertEquals("TenPanda", tags["artist"])
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun decodesBigEndianAiffAndLittleEndianCaf() {
        val dir = Files.createTempDirectory("zlaf-jvm-aiff-caf").toFile()
        try {
            val expectedLe = byteArrayOf(0x34, 0x12, 0xCD.toByte(), 0xAB.toByte(), 0x01, 0x00, 0xFF.toByte(), 0x7F)
            val pcmBe = byteArrayOf(0x12, 0x34, 0xAB.toByte(), 0xCD.toByte(), 0x00, 0x01, 0x7F, 0xFF.toByte())

            val aiff = File(dir, "in.aiff")
            val aiffOut = File(dir, "aiff.pcm")
            val aiffBytes = ByteBuffer.allocate(12 + 26 + 16 + pcmBe.size).order(ByteOrder.BIG_ENDIAN).apply {
                put("FORM".toByteArray(Charsets.ISO_8859_1))
                putInt(4 + 26 + 16 + pcmBe.size)
                put("AIFF".toByteArray(Charsets.ISO_8859_1))
                put("COMM".toByteArray(Charsets.ISO_8859_1))
                putInt(18)
                putShort(2)
                putInt(2)
                putShort(16)
                put(byteArrayOf(0x40, 0x0E, 0xAC.toByte(), 0x44, 0, 0, 0, 0, 0, 0))
                put("SSND".toByteArray(Charsets.ISO_8859_1))
                putInt(8 + pcmBe.size)
                putInt(0)
                putInt(0)
                put(pcmBe)
            }.array()
            aiff.writeBytes(aiffBytes)

            val decAiff = UncompressedAudioReader.tryDecodeToPcmFile(aiff, aiffOut) {}
            assertNotNull(decAiff)
            assertEquals(44100, decAiff!!.sampleRate)
            assertArrayEquals(expectedLe, aiffOut.readBytes())

            val caf = File(dir, "in.caf")
            val cafOut = File(dir, "caf.pcm")
            val cafBytes = ByteBuffer.allocate(8 + 44 + 16 + expectedLe.size).order(ByteOrder.BIG_ENDIAN).apply {
                put("caff".toByteArray(Charsets.ISO_8859_1))
                putShort(1)
                putShort(0)
                put("desc".toByteArray(Charsets.ISO_8859_1))
                putLong(32L)
                putLong(java.lang.Double.doubleToRawLongBits(48000.0))
                put("lpcm".toByteArray(Charsets.ISO_8859_1))
                putInt(2)
                putInt(4)
                putInt(1)
                putInt(2)
                putInt(16)
                put("data".toByteArray(Charsets.ISO_8859_1))
                putLong((4 + expectedLe.size).toLong())
                putInt(0)
                put(expectedLe)
            }.array()
            caf.writeBytes(cafBytes)

            val decCaf = UncompressedAudioReader.tryDecodeToPcmFile(caf, cafOut) {}
            assertNotNull(decCaf)
            assertEquals(48000, decCaf!!.sampleRate)
            assertArrayEquals(expectedLe, cafOut.readBytes())
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun probesFlac24BitStreamInfoAndMp4ProtectionAtoms() {
        val dir = Files.createTempDirectory("zlaf-jvm-probes").toFile()
        try {
            val flac = File(dir, "probe.flac")
            val vendor = "7zlaf".toByteArray()
            val c1 = "TITLE=Lossless Song".toByteArray()
            val c2 = "ARTIST=Studio C++".toByteArray()
            val vc = ByteBuffer.allocate(4 + vendor.size + 4 + 4 + c1.size + 4 + c2.size)
                .order(ByteOrder.LITTLE_ENDIAN).apply {
                    putInt(vendor.size); put(vendor)
                    putInt(2)
                    putInt(c1.size); put(c1)
                    putInt(c2.size); put(c2)
                }.array()
            val si = ByteArray(34)
            // 48000 Hz (0xBB80), 2 ch (ch-1 = 1), 24-bit (bps-1 = 23 = 0x17), totalSamples = 48000 (0xBB80)
            si[10] = 0x0B
            si[11] = 0xB8.toByte()
            si[12] = ((0x0 shl 4) or (1 shl 1) or 1).toByte() // low nibble sr=0, ch-1=1, top bit of 23=1
            si[13] = ((7 shl 4) or 0).toByte() // low 4 bits of 23 = 7
            si[16] = 0xBB.toByte()
            si[17] = 0x80.toByte()

            val flacOut = ByteArrayOutputStream()
            flacOut.write("fLaC".toByteArray())
            flacOut.write(byteArrayOf(0x00, 0x00, 0x00, 34))
            flacOut.write(si)
            flacOut.write(byteArrayOf(0x84.toByte(), ((vc.size ushr 16) and 0xff).toByte(), ((vc.size ushr 8) and 0xff).toByte(), (vc.size and 0xff).toByte()))
            flacOut.write(vc)
            flacOut.write(ByteArray(16))
            flac.writeBytes(flacOut.toByteArray())

            val meta = UncompressedAudioReader.probeFlacMetadata(flac)
            assertNotNull(meta)
            assertEquals(48000, meta!!.sampleRate)
            assertEquals(2, meta.channels)
            assertEquals(24, meta.bitsPerSample)
            assertEquals("Lossless Song", meta.tags["title"])
            assertEquals("Studio C++", meta.tags["artist"])

            val drmM4a = File(dir, "drm.m4a")
            val encaBox = ByteBuffer.allocate(16).order(ByteOrder.BIG_ENDIAN).apply {
                putInt(16); put("enca".toByteArray()); putLong(0L)
            }.array()
            val stsdBox = ByteBuffer.allocate(16 + encaBox.size).order(ByteOrder.BIG_ENDIAN).apply {
                putInt(16 + encaBox.size); put("stsd".toByteArray()); putInt(0); putInt(1); put(encaBox)
            }.array()
            val moovBox = ByteBuffer.allocate(8 + stsdBox.size).order(ByteOrder.BIG_ENDIAN).apply {
                putInt(8 + stsdBox.size); put("moov".toByteArray()); put(stsdBox)
            }.array()
            val ftypBox = ByteBuffer.allocate(16).order(ByteOrder.BIG_ENDIAN).apply {
                putInt(16); put("ftyp".toByteArray()); put("M4A ".toByteArray()); putInt(0)
            }.array()
            drmM4a.writeBytes(ftypBox + moovBox)
            assertTrue(UncompressedAudioReader.detectMp4ProtectedCodecTag(drmM4a))
            assertFalse(UncompressedAudioReader.detectMp4ProtectedCodecTag(flac))
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun decompresses7zartV1AndV2SubtractGreen() {
        val payload = "PNG-PAYLOAD-TEST".toByteArray()
        val xzPayload = ByteArrayOutputStream().also { bos ->
            XZOutputStream(bos, LZMA2Options(3)).use { it.write(payload) }
        }.toByteArray()
        val v1 = byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x01) + xzPayload
        assertArrayEquals(payload, ArtworkDecoder.decompressArtwork(v1))

        // 2x1 RGB planar with SubtractGreen (flags = 1): G=[10, 20], R-G=[5, 6], B-G=[2, 3] => RGB=(15,10,12), (26,20,23)
        val rawPlanes = byteArrayOf(10, 20, 5, 6, 2, 3)
        val xzPlanes = ByteArrayOutputStream().also { bos ->
            XZOutputStream(bos, LZMA2Options(3)).use { it.write(rawPlanes) }
        }.toByteArray()
        val hdr = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN).apply {
            put(byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x02))
            putInt(2)
            putInt(1)
            put(3.toByte())
            put(1.toByte())
        }.array()
        val png = ArtworkDecoder.decompressArtwork(hdr + xzPlanes)
        assertTrue(png.size > 24)
        assertArrayEquals(
            byteArrayOf(0x89.toByte(), 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A),
            png.copyOfRange(0, 8),
        )
    }

    @Test
    fun decodes24In32WaveFormatExtensible() {
        val dir = Files.createTempDirectory("zlaf-jvm-wav-ext24in32").toFile()
        try {
            // 2 stereo frames in 32-bit LE container with validBitsPerSample = 24 (low 8 bits are padding, including non-zero 0x5A pad)
            val raw32Container = byteArrayOf(
                0x5A, 0x12, 0x34, 0x56,                   // L0: +0x563412 with 0x5A pad LSB
                0x00, 0xAA.toByte(), 0xCB.toByte(), 0xED.toByte(), // R0: -0x123456
                0xFF.toByte(), 0x00, 0x00, 0x80.toByte(), // L1: -0x800000 (min 24-bit) with 0xFF pad LSB
                0x00, 0xFF.toByte(), 0xFF.toByte(), 0x7F, // R1: +0x7FFFFF (max 24-bit)
            )
            val expectedPacked24 = byteArrayOf(
                0x12, 0x34, 0x56,
                0xAA.toByte(), 0xCB.toByte(), 0xED.toByte(),
                0x00, 0x00, 0x80.toByte(),
                0xFF.toByte(), 0xFF.toByte(), 0x7F,
            )

            val ksMediaPcmTail = byteArrayOf(
                0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                0x80.toByte(), 0x00, 0x00, 0xAA.toByte(), 0x00, 0x38, 0x9B.toByte(), 0x71,
            )
            val fmtSize = 40
            val riffSize = 4 + (8 + fmtSize) + (8 + raw32Container.size)
            val wavBytes = ByteBuffer.allocate(8 + riffSize).order(ByteOrder.LITTLE_ENDIAN).apply {
                put("RIFF".toByteArray(Charsets.ISO_8859_1))
                putInt(riffSize)
                put("WAVE".toByteArray(Charsets.ISO_8859_1))
                put("fmt ".toByteArray(Charsets.ISO_8859_1))
                putInt(fmtSize)
                putShort(0xFFFE.toShort()) // WAVE_FORMAT_EXTENSIBLE
                putShort(2)                // channels
                putInt(96000)              // sampleRate
                putInt(96000 * 8)          // byteRate (2 * 4 bytes)
                putShort(8)                // blockAlign (2 * 4 bytes)
                putShort(32)               // container wBitsPerSample = 32
                putShort(22)               // cbSize
                putShort(24)               // wValidBitsPerSample = 24
                putInt(3)                  // dwChannelMask (FL | FR)
                putShort(1)                // SubFormat = KSDATAFORMAT_SUBTYPE_PCM (1)
                put(ksMediaPcmTail)
                put("data".toByteArray(Charsets.ISO_8859_1))
                putInt(raw32Container.size)
                put(raw32Container)
            }.array()

            val wavFile = File(dir, "ext24in32.wav")
            val outFile = File(dir, "ext24in32.pcm")
            wavFile.writeBytes(wavBytes)

            val decoded = UncompressedAudioReader.tryDecodeToPcmFile(wavFile, outFile) {}
            assertNotNull(decoded)
            assertEquals(96000, decoded!!.sampleRate)
            assertEquals(2, decoded.channels)
            assertEquals(3, decoded.sampleWidth)
            assertEquals(2, decoded.numFrames)
            assertArrayEquals(expectedPacked24, outFile.readBytes())
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun encodesGrayscaleAndGrayscaleAlphaPngColorTypes() {
        fun inflateFirstIdat(png: ByteArray): ByteArray {
            var pos = 8
            while (pos + 8 <= png.size) {
                val len = ByteBuffer.wrap(png, pos, 4).order(ByteOrder.BIG_ENDIAN).int
                val type = String(png, pos + 4, 4, Charsets.ISO_8859_1)
                if (type == "IDAT") {
                    return InflaterInputStream(ByteArrayInputStream(png, pos + 8, len)).use { it.readBytes() }
                }
                pos += 12 + len
            }
            throw AssertionError("Missing IDAT chunk")
        }

        // 1-channel grayscale (3x2) -> PNG color type 0
        val gray = byteArrayOf(0x00, 0x40, 0x80.toByte(), 0xC0.toByte(), 0xFF.toByte(), 0x20)
        val png1 = PngEncoder.encode(3, 2, 1, arrayOf(gray), subtractGreen = true)
        assertEquals(0, png1[25].toInt() and 0xff)
        assertArrayEquals(
            byteArrayOf(
                0x00, 0x00, 0x40, 0x80.toByte(),
                0x00, 0xC0.toByte(), 0xFF.toByte(), 0x20,
            ),
            inflateFirstIdat(png1),
        )

        // 2-channel grayscale + alpha (2x2) -> PNG color type 4
        val g2 = byteArrayOf(0x10, 0x20, 0x30, 0x40)
        val a2 = byteArrayOf(0xFF.toByte(), 0x80.toByte(), 0x40, 0x00)
        val png2 = PngEncoder.encode(2, 2, 2, arrayOf(g2, a2), subtractGreen = false)
        assertEquals(4, png2[25].toInt() and 0xff)
        assertArrayEquals(
            byteArrayOf(
                0x00, 0x10, 0xFF.toByte(), 0x20, 0x80.toByte(),
                0x00, 0x30, 0x40, 0x40, 0x00,
            ),
            inflateFirstIdat(png2),
        )

        assertThrows(IllegalArgumentException::class.java) {
            PngEncoder.encode(1, 1, 5, Array(5) { byteArrayOf(0) }, subtractGreen = false)
        }
    }

    @Test
    fun reconstructsLossless7zartV3BaselineAndProgressiveJpegs() {
        fun xz(data: ByteArray): ByteArray =
            if (data.isEmpty()) ByteArray(0) else ByteArrayOutputStream().also { bos ->
                XZOutputStream(bos, LZMA2Options(1)).use { it.write(data) }
            }.toByteArray()

        fun packSubstream(stream: ByteArray): ByteArray =
            ByteBuffer.allocate(4 + stream.size).order(ByteOrder.LITTLE_ENDIAN).apply {
                putInt(stream.size)
                put(stream)
            }.array()

        fun build7zartV3(
            metaRaw: ByteArray,
            dcStream: ByteArray,
            acStream: ByteArray,
            signBits: ByteArray,
            magBits: ByteArray,
            miscBits: ByteArray,
        ): ByteArray {
            val blobs = arrayOf(
                xz(metaRaw),
                xz(packSubstream(dcStream)),
                xz(packSubstream(acStream)),
                signBits,
                magBits,
                miscBits,
            )
            val out = ByteArrayOutputStream()
            out.write(byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x03, 0x00)) // flags = 0 (raw sign/mag/misc)
            for (b in blobs) {
                out.write(ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(b.size).array())
                out.write(b)
            }
            return out.toByteArray()
        }

        // Common DQT + DHT (DC table 0: sym 0x00->'0', sym 0x03->'1'; AC table 0: sym 0x00->'0', sym 0x02->'1')
        val soi = byteArrayOf(0xFF.toByte(), 0xD8.toByte())
        val dqt = byteArrayOf(0xFF.toByte(), 0xDB.toByte(), 0x00, 0x43, 0x00) + ByteArray(64) { 1 }
        val dhtCounts = ByteArray(16).also { it[0] = 2 }
        val dht = ByteArrayOutputStream().apply {
            write(byteArrayOf(0xFF.toByte(), 0xC4.toByte(), 0x00, 0x28))
            write(0x00); write(dhtCounts); write(byteArrayOf(0x00, 0x03))
            write(0x10); write(dhtCounts); write(byteArrayOf(0x00, 0x02))
        }.toByteArray()
        val eoi = byteArrayOf(0xFF.toByte(), 0xD9.toByte())

        fun ByteArrayOutputStream.writeMarkerSeg(seg: ByteArray) {
            write(0)
            write(ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(seg.size).array())
            write(seg)
        }
        fun ByteArrayOutputStream.writeScanSeg(padByte: Byte, rstByte: Byte = 0) {
            write(1)
            write(ByteBuffer.allocate(2).order(ByteOrder.LITTLE_ENDIAN).putShort(1).array())
            write(byteArrayOf(padByte, rstByte))
        }

        // 1. Baseline SOF0 (0xFFC0) 8x8 grayscale with 0xFF->0xFF 0x00 byte stuffing and pad bits
        val sof0 = byteArrayOf(
            0xFF.toByte(), 0xC0.toByte(), 0x00, 0x0B,
            0x08, 0x00, 0x08, 0x00, 0x08, 0x01,
            0x01, 0x11, 0x00,
        )
        val sosBaseline = byteArrayOf(
            0xFF.toByte(), 0xDA.toByte(), 0x00, 0x08,
            0x01, 0x01, 0x00, 0x00, 0x3F, 0x00,
        )
        val baselineHdr = soi + dqt + sof0 + dht + sosBaseline
        val baselineMeta = ByteArrayOutputStream().apply {
            write(ByteBuffer.allocate(2).order(ByteOrder.LITTLE_ENDIAN).putShort(7).array())
            writeMarkerSeg(soi)
            writeMarkerSeg(dqt)
            writeMarkerSeg(sof0)
            writeMarkerSeg(dht)
            writeMarkerSeg(sosBaseline)
            writeScanSeg(0x1F)
            writeMarkerSeg(eoi)
        }.toByteArray()

        val v3Baseline = build7zartV3(
            metaRaw = baselineMeta,
            dcStream = byteArrayOf(0x03),
            acStream = byteArrayOf(0x02, 0x02, 0x00),
            signBits = byteArrayOf(0xC0.toByte()),
            magBits = byteArrayOf(0xE0.toByte()),
            miscBits = ByteArray(0),
        )
        val expectedBaselineJpeg = baselineHdr + byteArrayOf(0xFF.toByte(), 0x00, 0x5F) + eoi
        assertArrayEquals(expectedBaselineJpeg, ArtworkDecoder.decompressArtwork(v3Baseline))

        // 2. Progressive SOF2 (0xFFC2) 8x8 grayscale with DC first, DC refine, and AC first scans
        val sof2 = byteArrayOf(
            0xFF.toByte(), 0xC2.toByte(), 0x00, 0x0B,
            0x08, 0x00, 0x08, 0x00, 0x08, 0x01,
            0x01, 0x11, 0x00,
        )
        val sosProgDcFirst = byteArrayOf(0xFF.toByte(), 0xDA.toByte(), 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01)
        val sosProgDcRefine = byteArrayOf(0xFF.toByte(), 0xDA.toByte(), 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x00, 0x10)
        val sosProgAcFirst = byteArrayOf(0xFF.toByte(), 0xDA.toByte(), 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3F, 0x00)
        val progPrefix = soi + dqt + sof2 + dht + sosProgDcFirst

        val progMeta = ByteArrayOutputStream().apply {
            write(ByteBuffer.allocate(2).order(ByteOrder.LITTLE_ENDIAN).putShort(11).array())
            writeMarkerSeg(soi)
            writeMarkerSeg(dqt)
            writeMarkerSeg(sof2)
            writeMarkerSeg(dht)
            writeMarkerSeg(sosProgDcFirst)
            writeScanSeg(0x7F)
            writeMarkerSeg(sosProgDcRefine)
            writeScanSeg(0x00)
            writeMarkerSeg(sosProgAcFirst)
            writeScanSeg(0x0F)
            writeMarkerSeg(eoi)
        }.toByteArray()

        val v3Prog = build7zartV3(
            metaRaw = progMeta,
            dcStream = byteArrayOf(0x00),
            acStream = byteArrayOf(0x02, 0x00),
            signBits = byteArrayOf(0x80.toByte()),
            magBits = byteArrayOf(0x80.toByte()),
            miscBits = byteArrayOf(0x80.toByte()),
        )
        val expectedProgJpeg = progPrefix +
            byteArrayOf(0x7F) +
            sosProgDcRefine +
            byteArrayOf(0x80.toByte()) +
            sosProgAcFirst +
            byteArrayOf(0xEF.toByte()) +
            eoi
        assertArrayEquals(expectedProgJpeg, ArtworkDecoder.decompressArtwork(v3Prog))
    }
}
