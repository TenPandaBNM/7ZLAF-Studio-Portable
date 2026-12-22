package com.github.tenpandabnm.zlafplayer.decoder

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Assume
import org.junit.Test
import org.tukaani.xz.LZMA2Options
import org.tukaani.xz.XZOutputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.file.Files
import java.security.MessageDigest
import java.util.concurrent.atomic.AtomicBoolean

class ZckV6AndAlbumContainerTest {
    @Test
    fun decodesConstantBytePlanesAndAllStereoDecorrModes() {
        // 1. Constant 8-bit mono (unsigned shift: internal -10 -> container 118)
        val constInner = ByteArrayOutputStream().apply {
            write(0) // sub_mode = Constant
            writeI64Le(-10L)
        }.toByteArray()
        val constChunk = wrapZckChunk(frameCount = 16, channels = 1, bitDepth = 8, decorrMode = 0, compFlags = 0, inner = constInner)
        val constPcm = ZckV6ChunkDecoder.decodeChunkToInterleavedPcm(constChunk)
        assertEquals(16, constPcm.size)
        assertTrue(constPcm.all { (it.toInt() and 0xFF) == 118 })

        // 2. BytePlanes 24-bit stereo with LeftSide (1), RightSide (2), and MidSide (3) including negative odd S!
        val left = longArrayOf(0L, 12345L, -8388608L, 8388607L, -1L, 42L, -1000L, 777L)
        val right = longArrayOf(1L, -54321L, 8388607L, -8388608L, 0L, -43L, 1001L, -778L)

        for (mode in 0..3) {
            val n = left.size
            val c0 = LongArray(n)
            val c1 = LongArray(n)
            for (i in 0 until n) {
                when (mode) {
                    0 -> { c0[i] = left[i]; c1[i] = right[i] }
                    1 -> { c0[i] = left[i]; c1[i] = left[i] - right[i] }
                    2 -> { c0[i] = left[i] - right[i]; c1[i] = right[i] }
                    3 -> {
                        val s = left[i] - right[i]
                        c0[i] = right[i] + (s shr 1)
                        c1[i] = s
                    }
                }
            }
            val inner = ByteArrayOutputStream().apply {
                writeBytePlanesChannel(c0, elemBytes = 4) // 24-bit difference fits in 25 bits -> 4 bytes
                writeBytePlanesChannel(c1, elemBytes = 4)
            }.toByteArray()
            val chunk = wrapZckChunk(n, channels = 2, bitDepth = 24, decorrMode = mode, compFlags = if (mode == 3) 1 else 0, inner = inner)
            val decoded = ZckV6ChunkDecoder.decodeChunk(chunk)
            assertArrayEquals("mode=$mode L", left, decoded.channels[0])
            assertArrayEquals("mode=$mode R", right, decoded.channels[1])
        }
    }

    @Test
    fun decodesLpcLmsRiceWithAndWithoutLmsAndXzCompressionAndEscapes() {
        val n = 64
        val qlpc = shortArrayOf(3072, -1024, 512) // order 3, Q12
        val samples = LongArray(n) { i ->
            when {
                i == 0 -> 100L
                i == 1 -> -250L
                i == 2 -> 400L
                i == 20 -> 18000L // large jump forces escape LEB128 nibbles!
                i == 21 -> -15000L
                else -> ((i * 73) % 900 - 450).toLong()
            }
        }
        val riceK = intArrayOf(3, 0, 5) // partition size 24 -> 61 residuals => 3 partitions

        for (useLms in listOf(0, 1)) {
            for (compFlags in listOf(0, 1)) {
                val inner = encodeLpcLmsRiceChannel(samples, qlpc, useLms, partSize = 24, riceK = riceK)
                val chunk = wrapZckChunk(n, channels = 1, bitDepth = 16, decorrMode = 0, compFlags = compFlags, inner = inner)
                val decoded = ZckV6ChunkDecoder.decodeChunk(chunk)
                assertArrayEquals("useLms=$useLms compFlags=$compFlags", samples, decoded.channels[0])
            }
        }
    }

    @Test
    fun rejectsMalformedZckChunks() {
        try {
            ZckV6ChunkDecoder.decodeChunk(byteArrayOf(0, 1, 2, 3))
            fail("Expected rejection on truncated chunk")
        } catch (_: IllegalArgumentException) {
        }
        val inner = ByteArrayOutputStream().apply {
            write(0)
            writeI64Le(0L)
        }.toByteArray()
        val badMonoDecorr = wrapZckChunk(8, channels = 1, bitDepth = 16, decorrMode = 3, compFlags = 0, inner = inner)
        try {
            ZckV6ChunkDecoder.decodeChunk(badMonoDecorr)
            fail("Expected rejection for MidSide decorr on mono")
        } catch (_: IllegalArgumentException) {
        }
    }

    @Test
    fun parsesMultiTrackContainerVerifiesCrcAndDecodesChunkSlicedTracks() {
        val tempDir = Files.createTempDirectory("zlaf-v6-test").toFile()
        try {
            // Chunk 0: 32 frames stereo 16-bit (track 1 = 0..20, track 2 starts at offset 20 in chunk 0!)
            val ch0L = LongArray(32) { i -> (i * 100 - 1600).toLong() }
            val ch0R = LongArray(32) { i -> (1600 - i * 100).toLong() }
            val ch1L = LongArray(16) { i -> (i * 200).toLong() }
            val ch1R = LongArray(16) { i -> (-i * 200).toLong() }

            val chunk0 = wrapZckChunk(
                frameCount = 32,
                channels = 2,
                bitDepth = 16,
                decorrMode = 3,
                compFlags = 0,
                inner = ByteArrayOutputStream().apply {
                    writeBytePlanesChannel(LongArray(32) { i -> ch0R[i] + ((ch0L[i] - ch0R[i]) shr 1) }, 3)
                    writeBytePlanesChannel(LongArray(32) { i -> ch0L[i] - ch0R[i] }, 3)
                }.toByteArray(),
            )
            val chunk1 = wrapZckChunk(
                frameCount = 16,
                channels = 2,
                bitDepth = 16,
                decorrMode = 0,
                compFlags = 1,
                inner = ByteArrayOutputStream().apply {
                    writeBytePlanesChannel(ch1L, 3)
                    writeBytePlanesChannel(ch1R, 3)
                }.toByteArray(),
            )
            val artBytes = byteArrayOf(0x89.toByte(), 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 1, 2, 3, 4)
            val manifestJson = """
                {
                  "schema_version": 1,
                  "container_mode": "album",
                  "encoder": {"name": "test-cpp-emu", "version": "0.0.0.6", "profile": "lossless"},
                  "audio": {"sample_rate": 48000, "channels": 2, "bit_depth": 16, "total_samples": 48},
                  "album_metadata": {
                    "album": "Test Album",
                    "album_artist": "Test Artist",
                    "release_date": "2026-12-22",
                    "genre": "Test",
                    "disc_number": 1,
                    "disc_total": 1,
                    "replaygain_album_db": -6.5,
                    "replaygain_album_peak": 0.91
                  },
                  "artwork_blobs": [
                    {"id": "art0", "mime": "image/png", "role": "front_cover", "width": 1, "height": 1, "byte_offset": 0, "byte_length": ${artBytes.size}}
                  ],
                  "tracks": [
                    {"index": 1, "title": "First", "artist": "A1", "isrc": null, "start_sample": 0, "end_sample": 20, "pregap_samples": 0, "first_chunk_index": 0, "chunk_sample_offset": 0, "art_id": "art0", "replaygain_track_db": -5.0, "replaygain_track_peak": 0.8},
                    {"index": 2, "title": "Second", "artist": null, "isrc": "XX1234567890", "start_sample": 20, "end_sample": 48, "pregap_samples": 0, "first_chunk_index": 0, "chunk_sample_offset": 20, "art_id": "art0", "replaygain_track_db": -7.2, "replaygain_track_peak": 0.91}
                  ]
                }
            """.trimIndent()

            val containerFile = File(tempDir, "album.7zlaf")
            containerFile.writeBytes(
                buildV6Container(
                    flags = AlbumManifestParser.FLAG_ALBUM_CONTAINER,
                    chunks = listOf(chunk0 to 32, chunk1 to 16),
                    artworkSection = artBytes,
                    manifestJson = manifestJson,
                ),
            )

            val parsed = AlbumManifestParser.parseFile(containerFile, verifyAllChunkCrcs = true)
            assertEquals("album", parsed.manifest.containerMode)
            assertEquals(2, parsed.manifest.tracks.size)
            assertEquals(-6.5, parsed.manifest.albumMetadata.replaygainAlbumDb!!, 1e-6)

            val t1 = SevenZlafDecoder.decodeV6TrackFile(containerFile, trackIndex = 1, cacheDir = tempDir)
            assertEquals(20, t1.numFrames)
            assertEquals(6, t1.metadata["version"])
            assertArrayEquals(artBytes, t1.metadata["art_bytes"] as ByteArray)
            assertArrayEquals(
                PcmCodec.int64ToPcm(Array(20) { i -> longArrayOf(ch0L[i], ch0R[i]) }, 2),
                t1.pcmFile!!.readBytes(),
            )
            assertArrayEquals(artBytes, SevenZlafDecoder.extractEmbeddedArtworkFile(containerFile, trackIndex = 2))
            t1.pcmFile.delete()

            val t2 = SevenZlafDecoder.decodeV6TrackFile(containerFile, trackIndex = 2, cacheDir = tempDir)
            assertEquals(28, t2.numFrames)
            val expectedT2 = Array(28) { i ->
                if (i < 12) longArrayOf(ch0L[20 + i], ch0R[20 + i])
                else longArrayOf(ch1L[i - 12], ch1R[i - 12])
            }
            assertArrayEquals(PcmCodec.int64ToPcm(expectedT2, 2), t2.pcmFile!!.readBytes())
            t2.pcmFile.delete()

            // Header CRC-32 tamper must be rejected.
            val badHeader = containerFile.readBytes()
            badHeader[10] = (badHeader[10].toInt() xor 0x01).toByte()
            val badHeaderFile = File(tempDir, "bad_hdr.7zlaf").apply { writeBytes(badHeader) }
            try {
                AlbumManifestParser.parseFile(badHeaderFile)
                fail("Expected header CRC-32 failure")
            } catch (_: IllegalArgumentException) {
            }

            // Chunk CRC-32 tamper must be rejected.
            val badChunk = containerFile.readBytes()
            badChunk[AlbumManifestParser.HEADER_BYTES + 16] = (badChunk[AlbumManifestParser.HEADER_BYTES + 16].toInt() xor 0x04).toByte()
            val badChunkFile = File(tempDir, "bad_chunk.7zlaf").apply { writeBytes(badChunk) }
            try {
                AlbumManifestParser.parseFile(badChunkFile, verifyAllChunkCrcs = true)
                fail("Expected chunk CRC-32 failure")
            } catch (_: IllegalArgumentException) {
            }

            // Unsupported schema_version must be rejected.
            try {
                AlbumManifestParser.parseManifestJson(manifestJson.replace("\"schema_version\": 1", "\"schema_version\": 2"))
                fail("Expected schema_version rejection")
            } catch (_: IllegalArgumentException) {
            }
        } finally {
            tempDir.deleteRecursively()
        }
    }

    @Test
    fun decodesWrappedV5TrackFrameInsideV6ContainerBitIdentically() {
        val demoFile = File("src/main/res/raw/demo_track.7zlaf")
        assertTrue("demo_track.7zlaf missing", demoFile.exists())
        val v5Bytes = demoFile.readBytes()
        val probe = SevenZlafProbe.peekAudioInfo(v5Bytes)

        val manifestJson = """
            {
              "schema_version": 1,
              "container_mode": "single",
              "encoder": {"name": "v5-wrapper", "version": "0.0.0.6"},
              "audio": {"sample_rate": ${probe.sampleRate}, "channels": ${probe.channels}, "bit_depth": ${probe.sampleWidth * 8}, "total_samples": ${probe.numFrames}},
              "album_metadata": {},
              "artwork_blobs": [],
              "tracks": [
                {"index": 1, "title": "Wrapped Demo", "start_sample": 0, "end_sample": ${probe.numFrames}, "pregap_samples": 0, "first_chunk_index": 0, "chunk_sample_offset": 0}
              ]
            }
        """.trimIndent()

        val tempDir = Files.createTempDirectory("zlaf-v6-wrap-v5").toFile()
        try {
            val containerFile = File(tempDir, "wrapped_v5.7zlaf")
            containerFile.writeBytes(
                buildV6Container(
                    flags = AlbumManifestParser.FLAG_V5_TRACK_FRAMES,
                    chunks = listOf(v5Bytes to probe.numFrames),
                    artworkSection = ByteArray(0),
                    manifestJson = manifestJson,
                ),
            )
            val decoded = SevenZlafDecoder.decodeV6TrackFile(containerFile, trackIndex = 1, cacheDir = tempDir)
            val sha = sha256Hex(decoded.pcmFile!!.readBytes())
            decoded.pcmFile.delete()
            assertEquals("d8e25ee42a9d526f10db42875f466d4ba8abdafcb613de4d626e2865b4468e57", sha)

            val decodedNoArt = SevenZlafDecoder.decodeFile(demoFile, cacheDir = tempDir, includeArtwork = false)
            val noArtSha = sha256Hex(decodedNoArt.pcmFile!!.readBytes())
            decodedNoArt.pcmFile.delete()
            assertEquals("d8e25ee42a9d526f10db42875f466d4ba8abdafcb613de4d626e2865b4468e57", noArtSha)
            assertTrue((decodedNoArt.metadata["art_bytes"] as ByteArray).isEmpty())
            assertEquals(null, SevenZlafDecoder.extractEmbeddedArtworkFile(containerFile, trackIndex = 1))
            val demoWithArt = SevenZlafDecoder.decodeFile(demoFile, cacheDir = tempDir, includeArtwork = true)
            val expectedDemoArt = (demoWithArt.metadata["art_bytes"] as? ByteArray)?.takeIf { it.isNotEmpty() }
            demoWithArt.pcmFile!!.delete()
            assertArrayEquals(expectedDemoArt, SevenZlafDecoder.extractEmbeddedArtworkFile(demoFile))
        } finally {
            tempDir.deleteRecursively()
        }
    }

    @Test
    fun decodesOptionalCppCrossLanguageFixture() {
        val fixturePath = System.getenv("ZLAF_V6_CROSS_FIXTURE")?.trim().orEmpty()
        Assume.assumeTrue("ZLAF_V6_CROSS_FIXTURE not set; skipping cross-language test", fixturePath.isNotEmpty())
        val fixture = File(fixturePath)
        assertTrue("Fixture does not exist: $fixturePath", fixture.isFile)

        val tempDir = Files.createTempDirectory("zlaf-v6-cross").toFile()
        try {
            val parsed = AlbumManifestParser.parseFile(fixture, verifyAllChunkCrcs = true)
            assertEquals(1, parsed.manifest.schemaVersion)
            assertTrue("Expected at least one track in cross fixture", parsed.manifest.tracks.isNotEmpty())
            assertTrue("Expected artwork blobs in cross fixture", parsed.manifest.artworkBlobs.isNotEmpty())

            for (track in parsed.manifest.tracks) {
                val decoded = SevenZlafDecoder.decodeV6TrackFile(
                    inputFile = fixture,
                    trackIndex = track.index,
                    cacheDir = tempDir,
                    verifyChunkCrcs = true,
                )
                assertEquals(track.frameCount.toInt(), decoded.numFrames)
                val pcmFile = decoded.pcmFile
                assertNotNull("Expected disk-backed PCM file for track ${track.index}", pcmFile)
                val pcmBytes = pcmFile!!.readBytes()
                val expectedBytes = track.frameCount * decoded.channels.toLong() * decoded.sampleWidth.toLong()
                assertEquals(expectedBytes, pcmBytes.size.toLong())
                val sha = sha256Hex(pcmBytes)
                println("ZLAF_V6_CROSS_TRACK index=${track.index} title=${track.title} frames=${decoded.numFrames} sha256=$sha")
                pcmFile.delete()
            }
        } finally {
            tempDir.deleteRecursively()
        }
    }

    @Test
    fun decodesMultiChunkLpcLmsRiceParallelProgressiveAndBoundaryCacheBitIdentically() {
        val tempDir = Files.createTempDirectory("zlaf-v6-multichunk").toFile()
        try {
            val chunkCount = 6
            val chunkFrames = 24_576 // >= 16_384 to exercise parallel stereo channel decode as well
            val totalFrames = chunkCount * chunkFrames
            val partSize = 4096
            val qlpc = shortArrayOf(3072, -1536, 1024, -512, 256, -128, 64, -32) // order 8, Q12
            val allLeft = LongArray(totalFrames)
            val allRight = LongArray(totalFrames)

            val chunks = ArrayList<Pair<ByteArray, Int>>(chunkCount)
            for (c in 0 until chunkCount) {
                val chL = LongArray(chunkFrames)
                val chR = LongArray(chunkFrames)
                val mid = LongArray(chunkFrames)
                val side = LongArray(chunkFrames)
                for (i in 0 until chunkFrames) {
                    val g = c * chunkFrames + i
                    val base = ((g * 37) % 1200 - 600).toLong()
                    val spike = if (i % 5000 == 1234) 14000L else if (i % 5000 == 1235) -13500L else 0L
                    val l = (base + spike + ((g / 17) % 150 - 75)).coerceIn(-32768L, 32767L)
                    val r = (-base / 2 + spike / 2 + ((g * 13) % 700 - 350)).coerceIn(-32768L, 32767L)
                    chL[i] = l
                    chR[i] = r
                    allLeft[g] = l
                    allRight[g] = r
                    val s = l - r
                    mid[i] = r + (s shr 1)
                    side[i] = s
                }
                val numParts = (chunkFrames - qlpc.size + partSize - 1) / partSize
                val riceK = IntArray(numParts) { p -> (p + c) % 6 }
                val inner = ByteArrayOutputStream().apply {
                    write(encodeLpcLmsRiceChannel(mid, qlpc, useLms = 1, partSize = partSize, riceK = riceK))
                    write(encodeLpcLmsRiceChannel(side, qlpc, useLms = 1, partSize = partSize, riceK = riceK))
                }.toByteArray()
                val chunkBytes = wrapZckChunk(
                    frameCount = chunkFrames,
                    channels = 2,
                    bitDepth = 16,
                    decorrMode = 3, // MidSide
                    compFlags = 1, // XZ
                    inner = inner,
                )
                // Also cross-check single-chunk decode with parallel stereo channels enabled.
                if (c == 0) {
                    val singleDecoded = ZckV6ChunkDecoder.decodeChunk(chunkBytes, allowParallelChannels = true)
                    assertArrayEquals("chunk0 parallel stereo L", chL, singleDecoded.channels[0])
                    assertArrayEquals("chunk0 parallel stereo R", chR, singleDecoded.channels[1])
                }
                chunks += chunkBytes to chunkFrames
            }

            // Track 1 covers full album (all 6 chunks) for sync vs progressive comparison.
            // Track 2 & Track 3 split right inside Chunk 2 to verify boundary-chunk cache hits.
            val splitSample = 2 * chunkFrames + 12_345
            val manifestJson = """
                {
                  "schema_version": 1,
                  "container_mode": "album",
                  "encoder": {"name": "test-multichunk", "version": "0.0.0.6", "profile": "lossless"},
                  "audio": {"sample_rate": 48000, "channels": 2, "bit_depth": 16, "total_samples": $totalFrames},
                  "album_metadata": {"album": "MultiChunk Stress"},
                  "artwork_blobs": [],
                  "tracks": [
                    {"index": 1, "title": "Full", "start_sample": 0, "end_sample": $totalFrames, "pregap_samples": 0, "first_chunk_index": 0, "chunk_sample_offset": 0},
                    {"index": 2, "title": "SplitA", "start_sample": ${2 * chunkFrames}, "end_sample": $splitSample, "pregap_samples": 0, "first_chunk_index": 2, "chunk_sample_offset": 0},
                    {"index": 3, "title": "SplitB", "start_sample": $splitSample, "end_sample": ${3 * chunkFrames}, "pregap_samples": 0, "first_chunk_index": 2, "chunk_sample_offset": 12345}
                  ]
                }
            """.trimIndent()

            val containerFile = File(tempDir, "multichunk.7zlaf")
            containerFile.writeBytes(
                buildV6Container(
                    flags = AlbumManifestParser.FLAG_ALBUM_CONTAINER,
                    chunks = chunks,
                    artworkSection = ByteArray(0),
                    manifestJson = manifestJson,
                ),
            )

            // Build exact reference PCM for full track.
            val refPcm = ByteArray(totalFrames * 4)
            for (i in 0 until totalFrames) {
                val l = allLeft[i].toInt()
                val r = allRight[i].toInt()
                val off = i * 4
                refPcm[off] = (l and 0xFF).toByte()
                refPcm[off + 1] = ((l ushr 8) and 0xFF).toByte()
                refPcm[off + 2] = (r and 0xFF).toByte()
                refPcm[off + 3] = ((r ushr 8) and 0xFF).toByte()
            }
            val refSha = sha256Hex(refPcm)

            // 1. Parallel synchronous decode
            val sync = SevenZlafDecoder.decodeV6TrackFile(
                inputFile = containerFile,
                trackIndex = 1,
                cacheDir = tempDir,
                progressive = false,
            )
            assertEquals(totalFrames, sync.numFrames)
            val syncFile = requireNotNull(sync.pcmFile)
            assertEquals(refSha, sha256Hex(syncFile.readBytes()))
            assertTrue(syncFile.delete())

            // 2. Progressive decode
            val prog = SevenZlafDecoder.decodeV6TrackFile(
                inputFile = containerFile,
                trackIndex = 1,
                cacheDir = tempDir,
                progressive = true,
            )
            assertEquals(totalFrames, prog.numFrames)
            val progFile = requireNotNull(prog.pcmFile)
            val handle = prog.progressive
            if (handle != null) {
                val initialReady = handle.readyFrames
                assertTrue("Expected initialReady in 1..$totalFrames, got $initialReady", initialReady in 1..totalFrames)
                assertTrue(handle.awaitFrames(totalFrames))
            }
            assertEquals(refSha, sha256Hex(progFile.readBytes()))
            var cleaned = false
            for (attempt in 0 until 40) {
                val extra = tempDir.listFiles()?.filter { it.name != progFile.name && it.name != containerFile.name }.orEmpty()
                if (extra.isEmpty()) {
                    cleaned = true
                    break
                }
                Thread.sleep(20)
            }
            assertTrue("Expected zero leftover progressive temp files", cleaned)
            assertTrue(progFile.delete())

            // 3. Boundary-chunk cache hit across SplitA + SplitB straddling Chunk 2
            val splitA = SevenZlafDecoder.decodeV6TrackFile(
                inputFile = containerFile,
                trackIndex = 2,
                cacheDir = tempDir,
                progressive = false,
            )
            val splitB = SevenZlafDecoder.decodeV6TrackFile(
                inputFile = containerFile,
                trackIndex = 3,
                cacheDir = tempDir,
                progressive = false,
            )
            val bytesA = requireNotNull(splitA.pcmFile).readBytes()
            val bytesB = requireNotNull(splitB.pcmFile).readBytes()
            assertTrue(requireNotNull(splitA.pcmFile).delete())
            assertTrue(requireNotNull(splitB.pcmFile).delete())
            val expectedChunk2 = refPcm.copyOfRange(2 * chunkFrames * 4, 3 * chunkFrames * 4)
            assertArrayEquals("Boundary-cached SplitA+SplitB mismatch", expectedChunk2, bytesA + bytesB)
        } finally {
            SevenZlafDecoder.clearV6Caches()
            tempDir.deleteRecursively()
        }
    }

    // ---- Test fixture builders ----

    private fun buildV6Container(
        flags: Int,
        chunks: List<Pair<ByteArray, Int>>,
        artworkSection: ByteArray,
        manifestJson: String,
    ): ByteArray {
        val manifestBytes = manifestJson.toByteArray(Charsets.UTF_8)
        val audioOffset = AlbumManifestParser.HEADER_BYTES.toLong()
        val audioBuf = ByteArrayOutputStream()
        val tableBuf = ByteArrayOutputStream()
        var relOffset = 0L
        for ((bytes, frameCount) in chunks) {
            audioBuf.write(bytes)
            tableBuf.writeU64Le(relOffset)
            tableBuf.writeU32Le(bytes.size.toLong())
            tableBuf.writeU32Le(frameCount.toLong())
            tableBuf.writeU32Le(AlbumManifestParser.crc32(bytes))
            relOffset += bytes.size.toLong()
        }
        val audioSection = audioBuf.toByteArray()
        val tableSection = tableBuf.toByteArray()
        val chunkTableOffset = audioOffset + audioSection.size.toLong()
        val artworkOffset = chunkTableOffset + tableSection.size.toLong()
        val manifestOffset = artworkOffset + artworkSection.size.toLong()

        val header = ByteArray(AlbumManifestParser.HEADER_BYTES)
        AlbumManifestParser.V6_MAGIC.copyInto(header, 0)
        putU16Le(header, 6, flags)
        putU64Le(header, 8, audioOffset)
        putU64Le(header, 16, chunkTableOffset)
        putU64Le(header, 24, artworkOffset)
        putU64Le(header, 32, manifestOffset)
        putU64Le(header, 40, manifestBytes.size.toLong())
        putU32Le(header, 48, chunks.size.toLong())
        val crc = AlbumManifestParser.crc32(header, 0, 60)
        putU32Le(header, 60, crc)

        return ByteArrayOutputStream().apply {
            write(header)
            write(audioSection)
            write(tableSection)
            write(artworkSection)
            write(manifestBytes)
        }.toByteArray()
    }

    private fun wrapZckChunk(
        frameCount: Int,
        channels: Int,
        bitDepth: Int,
        decorrMode: Int,
        compFlags: Int,
        inner: ByteArray,
    ): ByteArray {
        val payload = if (compFlags == 1) {
            ByteArrayOutputStream().use { baos ->
                XZOutputStream(baos, LZMA2Options(1)).use { xz -> xz.write(inner) }
                baos.toByteArray()
            }
        } else {
            inner
        }
        val hdr = ByteArray(ZckV6ChunkDecoder.HEADER_BYTES)
        ZckV6ChunkDecoder.MAGIC.copyInto(hdr, 0)
        putU32Le(hdr, 4, frameCount.toLong())
        hdr[8] = channels.toByte()
        hdr[9] = bitDepth.toByte()
        hdr[10] = decorrMode.toByte()
        hdr[11] = compFlags.toByte()
        putU32Le(hdr, 12, inner.size.toLong())
        return hdr + payload
    }

    private fun ByteArrayOutputStream.writeBytePlanesChannel(samples: LongArray, elemBytes: Int) {
        write(1) // sub_mode = BytePlanes
        write(elemBytes)
        val n = samples.size
        for (b in 0 until elemBytes) {
            for (i in 0 until n) {
                write(((samples[i] ushr (b * 8)) and 0xFFL).toInt())
            }
        }
    }

    private fun encodeLpcLmsRiceChannel(
        samples: LongArray,
        qlpc: ShortArray,
        useLms: Int,
        partSize: Int,
        riceK: IntArray,
    ): ByteArray {
        val n = samples.size
        val order = qlpc.size
        val r = n - order
        val residuals = LongArray(r)
        val w4 = LongArray(4)
        val w8 = LongArray(8)
        val hist = LongArray(8)

        for (i in order until n) {
            var acc = 0L
            for (j in 0 until order) acc += qlpc[j].toLong() * samples[i - 1 - j]
            val predLpc = if (order == 0) 0L else (acc + 2048L) shr 12
            if (useLms == 1) {
                val predLms = (
                    (w4[0] * hist[0] + w4[1] * hist[1] + w4[2] * hist[2] + w4[3] * hist[3]) +
                        (
                            w8[0] * hist[0] + w8[1] * hist[1] + w8[2] * hist[2] + w8[3] * hist[3] +
                                w8[4] * hist[4] + w8[5] * hist[5] + w8[6] * hist[6] + w8[7] * hist[7]
                            ) +
                        512L
                    ) shr 10
                val res = samples[i] - (predLpc + predLms)
                residuals[i - order] = res
                val errLpc = samples[i] - predLpc
                val sgn = when {
                    res > 0L -> 1L
                    res < 0L -> -1L
                    else -> 0L
                }
                for (m in 0 until 4) {
                    if (hist[m] != 0L) w4[m] = (w4[m] + sgn * (if (hist[m] > 0L) 4L else -4L)).coerceIn(-4096L, 4096L)
                }
                for (m in 0 until 8) {
                    if (hist[m] != 0L) w8[m] = (w8[m] + sgn * (if (hist[m] > 0L) 2L else -2L)).coerceIn(-4096L, 4096L)
                }
                for (m in 7 downTo 1) hist[m] = hist[m - 1]
                hist[0] = errLpc
            } else {
                residuals[i - order] = samples[i] - predLpc
            }
        }

        val qNibbles = ByteArray((r + 1) / 2)
        val escOut = ByteArrayOutputStream()
        val remOut = ByteArrayOutputStream()
        var remByte = 0
        var remBit = 0
        fun writeRemBits(value: Long, bits: Int) {
            for (b in 0 until bits) {
                if (((value ushr b) and 1L) != 0L) {
                    remByte = remByte or (1 shl remBit)
                }
                remBit++
                if (remBit == 8) {
                    remOut.write(remByte)
                    remByte = 0
                    remBit = 0
                }
            }
        }

        for (ri in 0 until r) {
            val k = riceK[ri / partSize]
            val res = residuals[ri]
            val z = (res shl 1) xor (res shr 63)
            val q = z ushr k
            val rem = z and ((1L shl k) - 1L)
            val nibble = minOf(q, 15L).toInt()
            if ((ri and 1) == 0) {
                qNibbles[ri ushr 1] = nibble.toByte()
            } else {
                qNibbles[ri ushr 1] = (qNibbles[ri ushr 1].toInt() or (nibble shl 4)).toByte()
            }
            if (nibble == 15) {
                var v = q - 15L
                while (true) {
                    var b = (v and 0x7FL).toInt()
                    v = v ushr 7
                    if (v != 0L) b = b or 0x80
                    escOut.write(b)
                    if (v == 0L) break
                }
            }
            writeRemBits(rem, k)
        }
        if (remBit > 0) remOut.write(remByte)
        val escBytes = escOut.toByteArray()
        val remBytes = remOut.toByteArray()

        return ByteArrayOutputStream().apply {
            write(2) // sub_mode = LpcLmsRice
            write(order)
            write(useLms)
            writeU16Le(partSize)
            for (c in qlpc) writeU16Le(c.toInt() and 0xFFFF)
            for (j in 0 until order) writeI64Le(samples[j])
            for (k in riceK) write(k)
            writeU32Le(qNibbles.size.toLong())
            write(qNibbles)
            writeU32Le(escBytes.size.toLong())
            write(escBytes)
            writeU32Le(remBytes.size.toLong())
            write(remBytes)
        }.toByteArray()
    }

    private fun ByteArrayOutputStream.writeU16Le(v: Int) {
        write(v and 0xFF)
        write((v ushr 8) and 0xFF)
    }

    private fun ByteArrayOutputStream.writeU32Le(v: Long) {
        for (b in 0 until 4) write(((v ushr (b * 8)) and 0xFFL).toInt())
    }

    private fun ByteArrayOutputStream.writeU64Le(v: Long) {
        for (b in 0 until 8) write(((v ushr (b * 8)) and 0xFFL).toInt())
    }

    private fun ByteArrayOutputStream.writeI64Le(v: Long) = writeU64Le(v)

    private fun putU16Le(arr: ByteArray, pos: Int, v: Int) {
        arr[pos] = (v and 0xFF).toByte()
        arr[pos + 1] = ((v ushr 8) and 0xFF).toByte()
    }

    private fun putU32Le(arr: ByteArray, pos: Int, v: Long) {
        for (b in 0 until 4) arr[pos + b] = ((v ushr (b * 8)) and 0xFFL).toByte()
    }

    private fun putU64Le(arr: ByteArray, pos: Int, v: Long) {
        for (b in 0 until 8) arr[pos + b] = ((v ushr (b * 8)) and 0xFFL).toByte()
    }

    private fun sha256Hex(bytes: ByteArray): String =
        MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }
}
