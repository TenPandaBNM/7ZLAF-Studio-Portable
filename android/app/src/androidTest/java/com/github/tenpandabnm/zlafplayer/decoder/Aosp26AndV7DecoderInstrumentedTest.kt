// SPDX-License-Identifier: MIT
package com.github.tenpandabnm.zlafplayer.decoder

import android.media.MediaCodecList
import android.os.Build
import android.os.ParcelFileDescriptor
import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.github.tenpandabnm.zlafplayer.prefs.StandardDecoderPreference
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import org.junit.runner.RunWith
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.nio.Buffer
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.PI
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Instrumented verification targeting both stock Android 8.0 AOSP (API 26)
 * and Android 17 (API 37+). Logs measured timings via `Log.i("ZlafBench", ...)`.
 */
@RunWith(AndroidJUnit4::class)
class Aosp26AndV7DecoderInstrumentedTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext

    companion object {
        private const val BENCH_TAG = "ZlafBench"
    }

    @Test
    fun nativeLibrariesLoadCleanly() {
        val symOk = SymphoniaJniBridge.tryLoad()
        val v7Ok = NativeV7Bridge.tryLoad()
        val isa = NativeV7Bridge.simdIsa()
        Log.i(
            BENCH_TAG,
            "API=${Build.VERSION.SDK_INT} abi=${Build.SUPPORTED_ABIS.firstOrNull()} symphoniaLoaded=$symOk v7Loaded=$v7Ok v7Simd=$isa",
        )
        assertTrue("libzlaf_symphonia_jni.so should load on API ${Build.VERSION.SDK_INT}", symOk)
        assertTrue("lib7zlaf_v7_jni.so should load on API ${Build.VERSION.SDK_INT}", v7Ok)
    }

    @Test
    fun tier1InprocProberIsApi26Safe() {
        InprocMediaCodecProber.clearCache()
        val all = InprocMediaCodecProber.getCachedCodecs()
        val inproc = InprocMediaCodecProber.availableInprocDecoders(all)
        Log.i(BENCH_TAG, "API=${Build.VERSION.SDK_INT} totalCodecs=${all.size} inproc=$inproc")
        assertTrue("Device should expose at least one audio/video codec", all.isNotEmpty())
        if (Build.VERSION.SDK_INT < 37) {
            assertTrue("Pre-API-37 codec securityModel should stay UNKNOWN", all.all {
                it.securityModel == InprocMediaCodecProber.SECURITY_MODEL_UNKNOWN
            })
        }
    }

    @Test
    fun symphoniaDecodesWav16And24AndFlacSeekCorruptAnd50xStress() {
        assertTrue("Symphonia JNI must load", SymphoniaJniBridge.tryLoad())

        val wav16 = File.createTempFile("zlaf-sym16-", ".wav", context.cacheDir)
        val wav24 = File.createTempFile("zlaf-sym24-", ".wav", context.cacheDir)
        val flac = File.createTempFile("zlaf-symflac-", ".flac", context.cacheDir)
        val corrupt = File.createTempFile("zlaf-symbad-", ".wav", context.cacheDir)
        val truncated = File.createTempFile("zlaf-symtrunc-", ".wav", context.cacheDir)

        try {
            val sr = 48_000
            val ch = 2
            val frames = 12_000
            writeWavPcm(wav16, sr, ch, 16, generateSinePcm16(sr, ch, frames))
            writeWavPcm(wav24, sr, ch, 24, generateSinePcm24(sr, ch, frames))
            writeVerbatimFlac16(flac, sr, ch, 1024, generateSinePcm16(sr, ch, 1024))
            corrupt.writeText("NOT_AUDIO_DATA_FOR_SYMPHONIA")
            truncated.writeBytes(wav16.readBytes().copyOf(64))

            val direct = ByteBuffer.allocateDirect(64 * 1024).order(ByteOrder.LITTLE_ENDIAN)

            // 16-bit WAV decode + seek + timing
            val t0 = System.nanoTime()
            ParcelFileDescriptor.open(wav16, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                val session = SymphoniaJniBridge.openParcelFileDescriptor(pfd, 0L, wav16.length(), "audio/wav")
                assertNotNull("Symphonia should open 16-bit WAV", session)
                session!!.use {
                    assertEquals(sr, it.streamInfo.sampleRate)
                    assertEquals(ch, it.streamInfo.channels)
                    assertEquals(SymphoniaJniBridge.ENCODING_PCM_16BIT, it.streamInfo.encodingType)
                    var totalBytes = 0
                    while (true) {
                        val n = it.decodeInto(direct, (direct as Buffer).capacity())
                        if (n == 0) break
                        assertTrue("Expected positive byte count, got $n", n > 0)
                        totalBytes += n
                    }
                    assertTrue("Decoded 16-bit WAV should contain PCM frames", totalBytes >= frames * ch * 2 / 2)
                    val sought = it.seekFrame(2048L)
                    assertTrue("Seek should succeed, got $sought", sought >= 0L)
                }
            }
            val wav16Ms = (System.nanoTime() - t0) / 1_000_000.0
            Log.i(BENCH_TAG, "Symphonia WAV16 decode+seek=${"%.2f".format(wav16Ms)} ms")

            // 24-bit WAV must decode as ENCODING_PCM_FLOAT
            val t1 = System.nanoTime()
            ParcelFileDescriptor.open(wav24, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                val session = SymphoniaJniBridge.openParcelFileDescriptor(pfd, 0L, wav24.length(), "audio/wav")
                assertNotNull("Symphonia should open 24-bit WAV", session)
                session!!.use {
                    assertEquals(SymphoniaJniBridge.ENCODING_PCM_FLOAT, it.streamInfo.encodingType)
                    val n = it.decodeInto(direct, (direct as Buffer).capacity())
                    assertTrue("Expected float PCM bytes from 24-bit WAV, got $n", n > 0)
                    val buf = direct as Buffer
                    buf.position(0)
                    val sample0 = direct.float
                    assertTrue("Float sample must be finite", sample0.isFinite())
                }
            }
            val wav24Ms = (System.nanoTime() - t1) / 1_000_000.0
            Log.i(BENCH_TAG, "Symphonia WAV24->float decode=${"%.2f".format(wav24Ms)} ms")

            // Verbatim FLAC decode
            ParcelFileDescriptor.open(flac, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                val session = SymphoniaJniBridge.openParcelFileDescriptor(pfd, 0L, flac.length(), "audio/flac")
                assertNotNull("Symphonia should open verbatim FLAC", session)
                session!!.use {
                    assertEquals(sr, it.streamInfo.sampleRate)
                    assertEquals(ch, it.streamInfo.channels)
                    val n = it.decodeInto(direct, (direct as Buffer).capacity())
                    assertTrue("Expected FLAC PCM bytes, got $n", n > 0)
                }
            }

            // Corrupt input must be rejected cleanly
            ParcelFileDescriptor.open(corrupt, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                val session = SymphoniaJniBridge.openParcelFileDescriptor(pfd, 0L, corrupt.length(), "audio/wav")
                assertNull("Corrupt WAV must return null", session)
            }

            // Truncated WAV must not crash
            ParcelFileDescriptor.open(truncated, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                val session = SymphoniaJniBridge.openParcelFileDescriptor(pfd, 0L, truncated.length(), "audio/wav")
                session?.use {
                    it.decodeInto(direct, (direct as Buffer).capacity())
                }
            }

            // 50x rapid open/close stress test
            val tStress = System.nanoTime()
            repeat(50) {
                ParcelFileDescriptor.open(wav16, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                    val s = SymphoniaJniBridge.openParcelFileDescriptor(pfd, 0L, wav16.length(), "audio/wav")
                    assertNotNull("Stress iteration $it open failed", s)
                    s!!.use {
                        val n = it.decodeInto(direct, 1024)
                        assertTrue("Stress iteration $it decode failed: $n", n >= 0)
                    }
                }
            }
            val stressMs = (System.nanoTime() - tStress) / 1_000_000.0
            Log.i(BENCH_TAG, "Symphonia 50x open/decode/close=${"%.2f".format(stressMs)} ms")
        } finally {
            listOf(wav16, wav24, flac, corrupt, truncated).forEach { it.delete() }
        }
    }

    @Test
    fun tier3OpusMediaCodecFallbackAvailable() {
        val opusOrder = StandardDecoderRouter.decideOrder(
            mime = InprocMediaCodecProber.MIME_OPUS,
            inprocName = InprocMediaCodecProber.findInprocDecoderName(InprocMediaCodecProber.MIME_OPUS),
            symphoniaLoaded = SymphoniaJniBridge.tryLoad(),
            pref = StandardDecoderPreference.AUTO,
        )
        assertTrue("Opus must have a viable decoder tier", opusOrder.isNotEmpty())
        val opusCodecs = MediaCodecList(MediaCodecList.ALL_CODECS).codecInfos
            .filter { !it.isEncoder && it.supportedTypes.any { t -> t.equals("audio/opus", ignoreCase = true) } }
            .map { it.name }
        Log.i(BENCH_TAG, "API=${Build.VERSION.SDK_INT} opusOrder=$opusOrder opusCodecs=$opusCodecs")
        assertTrue("Android API ${Build.VERSION.SDK_INT} should expose an Opus decoder", opusCodecs.isNotEmpty())
    }

    @Test
    fun nativeV7BridgeRejectsCorruptFileAndPoolsDirectBuffers() {
        assertTrue("Native V7 JNI must load", NativeV7Bridge.tryLoad())
        val workers = NativeV7Bridge.recommendedWorkers()
        assertTrue("recommendedWorkers must be bounded 1..4, got $workers", workers in 1..4)

        val buf = NativeV7Bridge.acquireDirectBuffer()
        assertTrue(buf.isDirect)
        assertTrue((buf as Buffer).capacity() >= NativeV7Bridge.DEFAULT_BUFFER_CAPACITY_BYTES)
        NativeV7Bridge.releaseDirectBuffer(buf)

        val bad = File.createTempFile("zlaf-badv7-", ".7zlaf", context.cacheDir)
        try {
            bad.writeBytes(byteArrayOf(0x37, 0x5A, 0x4C, 0x41, 0x46, 0x07, 0, 0, 0, 0))
            try {
                NativeV7Bridge.openFile(bad)
                fail("Truncated V7 file should throw IOException")
            } catch (_: IOException) {
                Log.i(BENCH_TAG, "Native V7 rejected corrupt input safely: ${NativeV7Bridge.lastError()}")
            }
        } finally {
            bad.delete()
        }
    }

    @Test
    fun nativeV7DecodesSingleAndMixedAlbumSeekAnd50xStress() {
        assertTrue("Native V7 JNI must load", NativeV7Bridge.tryLoad())
        val testAssets = InstrumentationRegistry.getInstrumentation().context.assets
        val singleFile = File.createTempFile("zlaf-v7-single-", ".7zlaf", context.cacheDir)
        val albumFile = File.createTempFile("zlaf-v7-mixed-", ".7zlaf", context.cacheDir)
        val direct = NativeV7Bridge.acquireDirectBuffer()
        try {
            testAssets.open("v7_single_44k16.7zlaf").use { src ->
                singleFile.outputStream().use { dst -> src.copyTo(dst) }
            }
            testAssets.open("v7_mixed_album.7zlaf").use { src ->
                albumFile.outputStream().use { dst -> src.copyTo(dst) }
            }

            // 1. Single-track V7 decode + seek
            val tSingle = System.nanoTime()
            NativeV7Bridge.openFile(singleFile).use { session ->
                assertEquals(7, session.probe.version)
                assertEquals(44_100, session.probe.sampleRate)
                assertEquals(2, session.probe.channels)
                assertEquals(16, session.probe.bitDepth)
                var framesReadTotal = 0L
                while (true) {
                    val f = session.readInto(direct, 2048)
                    if (f == 0) break
                    assertTrue("Expected positive V7 single frames, got $f", f > 0)
                    framesReadTotal += f
                }
                assertEquals(8_820L, framesReadTotal)
                assertEquals(0, session.seek(4_410L))
                val afterSeek = session.readInto(direct, 1024)
                assertTrue("Expected frames after V7 single seek, got $afterSeek", afterSeek > 0)
            }
            val singleMs = (System.nanoTime() - tSingle) / 1_000_000.0
            Log.i(BENCH_TAG, "NativeV7 single 44.1k/16 decode+seek=${"%.2f".format(singleMs)} ms")

            // 2. Heterogeneous 2-track V7 album decode + seek across format boundary
            val tAlbum = System.nanoTime()
            NativeV7Bridge.openFile(albumFile).use { session ->
                assertEquals(7, session.probe.version)
                assertTrue("Expected album flag", session.probe.isAlbum)
                val tracks = session.getTracks()
                assertEquals(2, tracks.size)
                assertEquals(44_100, tracks[0].sampleRate)
                assertEquals(16, tracks[0].bitDepth)
                assertEquals(48_000, tracks[1].sampleRate)
                assertEquals(24, tracks[1].bitDepth)

                assertEquals(0, session.seek(tracks[0].startSample))
                val f0 = session.readInto(direct, 1024)
                assertTrue("Expected track 0 frames, got $f0", f0 > 0)
                val fmt0 = session.currentFormat()
                assertEquals(44_100, fmt0.sampleRate)
                assertEquals(16, fmt0.bitDepth)

                assertEquals(0, session.seek(tracks[1].startSample))
                val f1 = session.readInto(direct, 1024)
                assertTrue("Expected track 1 frames, got $f1", f1 > 0)
                val fmt1 = session.currentFormat()
                assertEquals(48_000, fmt1.sampleRate)
                assertEquals(24, fmt1.bitDepth)
            }
            val albumMs = (System.nanoTime() - tAlbum) / 1_000_000.0
            Log.i(BENCH_TAG, "NativeV7 mixed-album (44.1k16 + 48k24) seek+decode=${"%.2f".format(albumMs)} ms")

            // 3. 50x rapid open/decode/close stress loop
            val tStress = System.nanoTime()
            repeat(50) {
                NativeV7Bridge.openFile(singleFile).use { session ->
                    val f = session.readInto(direct, 512)
                    assertTrue("Stress iteration $it expected frames, got $f", f > 0)
                }
            }
            val stressMs = (System.nanoTime() - tStress) / 1_000_000.0
            Log.i(BENCH_TAG, "NativeV7 50x open/decode/close=${"%.2f".format(stressMs)} ms")
        } finally {
            NativeV7Bridge.releaseDirectBuffer(direct)
            singleFile.delete()
            albumFile.delete()
        }
    }

    private fun generateSinePcm16(sr: Int, ch: Int, frames: Int): ByteArray {
        val bb = ByteBuffer.allocate(frames * ch * 2).order(ByteOrder.LITTLE_ENDIAN)
        for (i in 0 until frames) {
            val s = (sin(2.0 * PI * 440.0 * i / sr) * 16_000.0).roundToInt().toShort()
            repeat(ch) { bb.putShort(s) }
        }
        return bb.array()
    }

    private fun generateSinePcm24(sr: Int, ch: Int, frames: Int): ByteArray {
        val out = ByteArray(frames * ch * 3)
        var p = 0
        for (i in 0 until frames) {
            val s = (sin(2.0 * PI * 440.0 * i / sr) * 4_000_000.0).roundToInt()
            repeat(ch) {
                out[p++] = s.toByte()
                out[p++] = (s ushr 8).toByte()
                out[p++] = (s ushr 16).toByte()
            }
        }
        return out
    }

    private fun writeWavPcm(file: File, sr: Int, ch: Int, bits: Int, pcm: ByteArray) {
        val blockAlign = ch * (bits / 8)
        val riffSize = 36 + pcm.size
        val bb = ByteBuffer.allocate(44 + pcm.size).order(ByteOrder.LITTLE_ENDIAN)
        bb.put("RIFF".toByteArray(Charsets.ISO_8859_1))
        bb.putInt(riffSize)
        bb.put("WAVE".toByteArray(Charsets.ISO_8859_1))
        bb.put("fmt ".toByteArray(Charsets.ISO_8859_1))
        bb.putInt(16)
        bb.putShort(1)
        bb.putShort(ch.toShort())
        bb.putInt(sr)
        bb.putInt(sr * blockAlign)
        bb.putShort(blockAlign.toShort())
        bb.putShort(bits.toShort())
        bb.put("data".toByteArray(Charsets.ISO_8859_1))
        bb.putInt(pcm.size)
        bb.put(pcm)
        file.writeBytes(bb.array())
    }

    private fun writeVerbatimFlac16(file: File, sr: Int, ch: Int, frames: Int, pcm16Le: ByteArray) {
        val out = ByteArrayOutputStream()
        out.write("fLaC".toByteArray(Charsets.ISO_8859_1))
        // STREAMINFO metadata block (last=true, type=0, length=34)
        out.write(byteArrayOf(0x80.toByte(), 0x00, 0x00, 34))
        val si = ByteArray(34)
        si[0] = ((frames ushr 8) and 0xFF).toByte()
        si[1] = (frames and 0xFF).toByte()
        si[2] = si[0]
        si[3] = si[1]
        si[10] = ((sr ushr 12) and 0xFF).toByte()
        si[11] = ((sr ushr 4) and 0xFF).toByte()
        si[12] = (((sr and 0x0F) shl 4) or (((ch - 1) and 0x07) shl 1) or 0).toByte()
        si[13] = (0xF0).toByte() // bps = 16 -> (15 = 0b01111) -> top 4 bits 1111
        si[14] = ((frames ushr 24) and 0xFF).toByte()
        si[15] = ((frames ushr 16) and 0xFF).toByte()
        si[16] = ((frames ushr 8) and 0xFF).toByte()
        si[17] = (frames and 0xFF).toByte()
        out.write(si)

        // Single fixed-blocksize verbatim FLAC frame
        val frame = ByteArrayOutputStream()
        frame.write(0xFF)
        frame.write(0xF8) // sync + blocking=fixed
        frame.write(0x7A) // blocksize code=7 (16-bit), sample rate code=0xA (48 kHz)
        frame.write(0x18) // channel assign=(ch-1)=1 (stereo), bps code=4 (16-bit), reserved=0
        frame.write(0x00) // coded frame number = 0
        frame.write(((frames - 1) ushr 8) and 0xFF)
        frame.write((frames - 1) and 0xFF)
        frame.write(crc8(frame.toByteArray()))
        for (c in 0 until ch) {
            frame.write(0x02) // subframe header: verbatim (000001 << 1)
            for (f in 0 until frames) {
                val off = (f * ch + c) * 2
                frame.write(pcm16Le[off + 1].toInt() and 0xFF) // big-endian signed 16-bit
                frame.write(pcm16Le[off].toInt() and 0xFF)
            }
        }
        val crc16Val = crc16(frame.toByteArray())
        frame.write((crc16Val ushr 8) and 0xFF)
        frame.write(crc16Val and 0xFF)
        out.write(frame.toByteArray())
        file.writeBytes(out.toByteArray())
    }

    private fun crc8(data: ByteArray): Int {
        var crc = 0
        for (b in data) {
            crc = crc xor (b.toInt() and 0xFF)
            repeat(8) {
                crc = if ((crc and 0x80) != 0) ((crc shl 1) xor 0x07) else (crc shl 1)
                crc = crc and 0xFF
            }
        }
        return crc
    }

    private fun crc16(data: ByteArray): Int {
        var crc = 0
        for (b in data) {
            crc = crc xor ((b.toInt() and 0xFF) shl 8)
            repeat(8) {
                crc = if ((crc and 0x8000) != 0) ((crc shl 1) xor 0x8005) else (crc shl 1)
                crc = crc and 0xFFFF
            }
        }
        return crc
    }
}
