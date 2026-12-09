package com.github.tenpandabnm.zlafplayer.decoder

import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.file.Files
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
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
}
