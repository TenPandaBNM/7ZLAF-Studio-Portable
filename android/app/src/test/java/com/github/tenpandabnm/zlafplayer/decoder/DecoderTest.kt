package com.github.tenpandabnm.zlafplayer.decoder

import java.util.concurrent.atomic.AtomicBoolean
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.io.File
import java.security.MessageDigest

class DecoderTest {
    @Test
    fun suppliedV5FixturesMatchPythonGoldens() {
        val cases = mapOf(
            "/home/chamilton/Music/7ZLAF CD Rips/Track.7ZLAF" to "aa55a85dbcd059fa0a905c4f1aed13f9ca13e1161918c6d3a5b281d282fe7fbb",
            "/home/chamilton/Music/Glitch Core: Memory Bank, Vol. 01/05 - Battle Pass.7ZLAF" to "03d9f8f6890c99bfefdd9b7bd63f5892e59ebc672fdd5555a5436ce2bd6e8b15",
            "/home/chamilton/Music/アイドル/01_01_アイドル_YOASOBI.7ZLAF" to "c7cb942fb40177ec118290bf533e171b2baaa85ad330921cca6d9a60c4268d8d",
        )
        for ((path, expected) in cases) {
            val file = File(path)
            if (!file.exists()) continue
            val decoded = SevenZlafDecoder.decode(file.readBytes(), AtomicBoolean(false))
            val actual = MessageDigest.getInstance("SHA-256").digest(decoded.pcm).joinToString("") { "%02x".format(it) }
            assertEquals(expected, actual)
        }
    }

    @Test
    fun bundledDemoTrackMatchesReferenceDecoder() {
        val file = File("src/main/res/raw/demo_track.7zlaf")
        assertTrue("Bundled demo track is missing", file.exists())
        val decoded = SevenZlafDecoder.decode(file.readBytes(), AtomicBoolean(false))
        val actual = MessageDigest.getInstance("SHA-256").digest(decoded.pcm)
            .joinToString("") { "%02x".format(it) }
        assertEquals("d8e25ee42a9d526f10db42875f466d4ba8abdafcb613de4d626e2865b4468e57", actual)
    }

    @Test
    fun rejectsInvalidHeader() {
        try {
            SevenZlafDecoder.decode(byteArrayOf(1, 2, 3), AtomicBoolean(false))
            fail("Expected invalid header")
        } catch (_: IllegalArgumentException) {
        }
    }

    @Test
    fun leb128DecodesOrderedValues() {
        assertEquals(longArrayOf(0, 127, 128, 300).toList(), Leb128.decode(byteArrayOf(0,127,0x80.toByte(),0x01,0xac.toByte(),0x02), 4).toList())
    }

    @Test
    fun riceDeltaMatchesZigZagDeltas() {
        assertEquals(listOf(0, 1, 0, 3), RiceK.decodeKDelta(byteArrayOf(0,2,1,6)).toList())
    }

    @Test
    fun pcm24BitRoundTripsAcrossRange() {
        val frames = arrayOf(longArrayOf(-8388608, 8388607), longArrayOf(0, 1))
        val pcm = PcmCodec.int64ToPcm(frames, 3)
        val decoded = PcmCodec.pcmToInt64(pcm, 3, 2)
        assertEquals(frames[0][0], decoded[0][0])
        assertEquals(frames[0][1], decoded[0][1])
        assertEquals(frames[1][0], decoded[1][0])
    }

    @Test
    fun interleavedBlockWriterMatchesFrameMajorPcm() {
        val frames = arrayOf(
            longArrayOf(-8388608, 8388607),
            longArrayOf(-1, 1),
            longArrayOf(1234, -2345),
        )
        val channels = Array(2) { channel -> LongArray(frames.size) { frames[it][channel] } }

        for (sampleWidth in 1..4) {
            val expected = PcmCodec.int64ToPcm(frames, sampleWidth)
            val output = ByteArray(expected.size + sampleWidth * 4)
            val frameOffset = 2
            PcmCodec.writeInterleavedPcm(channels, sampleWidth, output, frameOffset)
            assertArrayEquals(
                expected,
                output.copyOfRange(
                    frameOffset * channels.size * sampleWidth,
                    frameOffset * channels.size * sampleWidth + expected.size,
                ),
            )
        }
    }
}
