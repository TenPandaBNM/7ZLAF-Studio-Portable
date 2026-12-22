package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.LZMA2Options
import org.tukaani.xz.XZOutputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.file.Files
import java.security.MessageDigest
import java.util.concurrent.atomic.AtomicBoolean
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class DecoderTest {
    @Test
    fun bundledDemoTrackMatchesReferenceDecoderInMemoryAndStreamingToDisk() {
        val file = File("src/main/res/raw/demo_track.7zlaf")
        assertTrue("Bundled demo track is missing", file.exists())
        val raw = file.readBytes()
        val decoded = SevenZlafDecoder.decode(raw, AtomicBoolean(false))
        val actual = MessageDigest.getInstance("SHA-256").digest(decoded.pcm)
            .joinToString("") { "%02x".format(it) }
        assertEquals("d8e25ee42a9d526f10db42875f466d4ba8abdafcb613de4d626e2865b4468e57", actual)

        val tempDir = Files.createTempDirectory("zlaf-decoder-test").toFile()
        try {
            val streamed = SevenZlafDecoder.decode(raw, AtomicBoolean(false), cacheDir = tempDir)
            assertEquals(0, streamed.pcm.size)
            val pcmFile = streamed.pcmFile
            assertNotNull("Expected disk-backed pcmFile", pcmFile)
            val streamedSha = MessageDigest.getInstance("SHA-256").digest(pcmFile!!.readBytes())
                .joinToString("") { "%02x".format(it) }
            assertEquals("d8e25ee42a9d526f10db42875f466d4ba8abdafcb613de4d626e2865b4468e57", streamedSha)
            assertTrue(pcmFile.delete())

            val fileDecoded = SevenZlafDecoder.decodeFile(file, AtomicBoolean(false), cacheDir = tempDir)
            assertEquals(0, fileDecoded.pcm.size)
            val mappedPcmFile = fileDecoded.pcmFile
            assertNotNull("Expected disk-backed pcmFile from decodeFile", mappedPcmFile)
            val fileDecodedSha = MessageDigest.getInstance("SHA-256").digest(mappedPcmFile!!.readBytes())
                .joinToString("") { "%02x".format(it) }
            assertEquals("d8e25ee42a9d526f10db42875f466d4ba8abdafcb613de4d626e2865b4468e57", fileDecodedSha)
            val leftovers = tempDir.listFiles()?.filter { it.name != mappedPcmFile.name }.orEmpty()
            assertTrue("Expected zero leftover temporary blob/residue files, got: $leftovers", leftovers.isEmpty())
            assertTrue(mappedPcmFile.delete())

            // Verify zero-copy FileDescriptor decode + progressive background decode bit-exactness
            java.io.RandomAccessFile(file, "r").use { raf ->
                val progDecoded = SevenZlafDecoder.decodeFileDescriptor(
                    fd = raf.fd,
                    length = file.length(),
                    cancelled = AtomicBoolean(false),
                    cacheDir = tempDir,
                    progressive = true,
                )
                val progFile = progDecoded.pcmFile
                assertNotNull("Expected progressive pcmFile", progFile)
                progDecoded.progressive?.let { handle ->
                    assertTrue(handle.awaitFrames(progDecoded.numFrames))
                }
                val progSha = MessageDigest.getInstance("SHA-256").digest(progFile!!.readBytes())
                    .joinToString("") { "%02x".format(it) }
                assertEquals("d8e25ee42a9d526f10db42875f466d4ba8abdafcb613de4d626e2865b4468e57", progSha)
                // Allow coordinator thread cleanup if it just completed on the final batch
                var cleaned = false
                for (attempt in 0 until 25) {
                    val extra = tempDir.listFiles()?.filter { it.name != progFile.name }.orEmpty()
                    if (extra.isEmpty()) {
                        cleaned = true
                        break
                    }
                    Thread.sleep(20)
                }
                assertTrue("Expected progressive decode temp files to be cleaned up", cleaned)
                assertTrue(progFile.delete())
            }

            // Verify progressive decode mid-stream cancellation cleans up background threads and temp files
            val cancelFlag = AtomicBoolean(false)
            java.io.RandomAccessFile(file, "r").use { raf ->
                val cancelledProg = SevenZlafDecoder.decodeFileDescriptor(
                    fd = raf.fd,
                    length = file.length(),
                    cancelled = cancelFlag,
                    cacheDir = tempDir,
                    progressive = true,
                )
                val handle = cancelledProg.progressive
                if (handle != null) {
                    assertTrue(handle.readyFrames > 0)
                    handle.cancelAndDeleteFile(cancelledProg.pcmFile)
                } else {
                    cancelFlag.set(true)
                    cancelledProg.pcmFile?.delete()
                }
                var cancelCleaned = false
                for (attempt in 0 until 50) {
                    if (tempDir.listFiles().isNullOrEmpty()) {
                        cancelCleaned = true
                        break
                    }
                    Thread.sleep(20)
                }
                assertTrue(
                    "Expected cancelled progressive decode files to be deleted, got: ${tempDir.listFiles()?.toList()}",
                    cancelCleaned,
                )
            }
        } finally {
            tempDir.deleteRecursively()
        }
    }

    @Test
    fun sequentialEightTrackDecodeLeavesZeroTempFiles() {
        val file = File("src/main/res/raw/demo_track.7zlaf")
        assertTrue("Bundled demo track is missing", file.exists())
        val expectedSha = "d8e25ee42a9d526f10db42875f466d4ba8abdafcb613de4d626e2865b4468e57"
        val tempDir = Files.createTempDirectory("zlaf-seq-8-test").toFile()
        try {
            repeat(4) {
                val decoded = SevenZlafDecoder.decodeFile(file, AtomicBoolean(false), cacheDir = tempDir)
                val pcmFile = requireNotNull(decoded.pcmFile)
                val sha = MessageDigest.getInstance("SHA-256").digest(pcmFile.readBytes())
                    .joinToString("") { "%02x".format(it) }
                assertEquals(expectedSha, sha)
                assertTrue(pcmFile.delete())
                assertTrue(
                    "Leftover sync decode temp files: ${tempDir.listFiles()?.toList()}",
                    tempDir.listFiles().isNullOrEmpty(),
                )
            }
            repeat(4) { idx ->
                val cancel = AtomicBoolean(false)
                java.io.RandomAccessFile(file, "r").use { raf ->
                    val decoded = SevenZlafDecoder.decodeChannel(
                        channel = raf.channel,
                        length = file.length(),
                        cancelled = cancel,
                        cacheDir = tempDir,
                        progressive = true,
                        closeOnExit = null,
                    )
                    val pcmFile = requireNotNull(decoded.pcmFile)
                    val prog = decoded.progressive
                    if (idx % 2 == 0) {
                        if (prog != null) assertTrue(prog.awaitFrames(decoded.numFrames))
                        val sha = MessageDigest.getInstance("SHA-256").digest(pcmFile.readBytes())
                            .joinToString("") { "%02x".format(it) }
                        assertEquals(expectedSha, sha)
                        if (prog != null) prog.cancelAndDeleteFile(pcmFile) else pcmFile.delete()
                    } else {
                        if (prog != null) prog.cancelAndDeleteFile(pcmFile) else pcmFile.delete()
                    }
                    var clean = false
                    for (attempt in 0 until 60) {
                        if (tempDir.listFiles().isNullOrEmpty()) {
                            clean = true
                            break
                        }
                        Thread.sleep(25)
                    }
                    assertTrue(
                        "Leftover progressive decode temp files on iter=$idx: ${tempDir.listFiles()?.toList()}",
                        clean,
                    )
                }
            }
        } finally {
            tempDir.deleteRecursively()
        }
    }

    @Test
    fun rejectsRiceKAbove32AndOversized7zartPayload() {
        try {
            RiceK.decodeKDelta(byteArrayOf(66)) // zig-zag 66 -> +33 > 32
            fail("Expected Rice k > 32 rejection")
        } catch (_: IllegalArgumentException) {
        }

        // 7ZARTv1 payload expanding beyond 32 MiB must be rejected without OOM
        val bombCompressed = ByteArrayOutputStream().use { baos ->
            baos.write(byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x01))
            XZOutputStream(baos, LZMA2Options(1)).use { xz ->
                val chunk = ByteArray(1024 * 1024)
                repeat(33) { xz.write(chunk) } // 33 MiB > 32 MiB cap
            }
            baos.toByteArray()
        }
        try {
            ArtworkDecoder.decompressArtwork(bombCompressed)
            fail("Expected 7ZART decompression bomb rejection")
        } catch (_: IllegalArgumentException) {
        }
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
