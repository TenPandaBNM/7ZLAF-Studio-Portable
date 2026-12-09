package com.github.tenpandabnm.zlafplayer.decoder

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.media.MediaMuxer
import android.net.Uri
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.PI
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class StandardAudioDecoderTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext

    @Test
    fun removesOnlyStaleDecoderCacheFiles() {
        val stale = listOf(
            File.createTempFile("zlaf-input-", ".audio", context.cacheDir),
            File.createTempFile("zlaf-audio-", ".pcm", context.cacheDir),
            File.createTempFile("zlaf-art-", ".png", context.cacheDir),
        )
        val unrelated = File.createTempFile("zlaf-test-", ".pcm", context.cacheDir)
        try {
            StandardAudioDecoder.clearStaleCache(context)
            stale.forEach { assertFalse(it.exists()) }
            assertTrue(unrelated.exists())
        } finally {
            (stale + unrelated).forEach { it.delete() }
        }
    }

    @Test
    fun decodesUncompressedAndMediaCodecFormats() = runBlocking {
        val sampleRate = 44100
        val channels = 2
        val numFrames = 22050
        val pcm16Le = generateSinePcm16Le(sampleRate, channels, numFrames)

        val wavFile = File.createTempFile("zlaf-test-", ".wav", context.cacheDir)
        val aiffFile = File.createTempFile("zlaf-test-", ".aiff", context.cacheDir)
        val cafFile = File.createTempFile("zlaf-test-", ".caf", context.cacheDir)
        val m4aFile = File.createTempFile("zlaf-test-", ".m4a", context.cacheDir)
        try {
            writeWav16Le(wavFile, sampleRate, channels, pcm16Le, "Test track")
            writeAiff16Be(aiffFile, sampleRate, channels, pcm16Le, "Test track")
            writeCaf16Le(cafFile, sampleRate, channels, pcm16Le)
            encodeAacM4aWithMediaCodec(m4aFile, sampleRate, channels, pcm16Le)

            for ((ext, file) in listOf("wav" to wavFile, "aiff" to aiffFile, "caf" to cafFile)) {
                val decoded = StandardAudioDecoder(context).decode(Uri.fromFile(file))
                try {
                    val outBytes = requireNotNull(decoded.pcmFile).readBytes()
                    assertEquals(ext, sampleRate, decoded.sampleRate)
                    assertEquals(ext, channels, decoded.channels)
                    assertEquals(ext, 2, decoded.sampleWidth)
                    assertArrayEquals(ext, pcm16Le, outBytes)
                } finally {
                    decoded.pcmFile?.delete()
                }
            }

            val decodedM4a = StandardAudioDecoder(context).decode(Uri.fromFile(m4aFile))
            try {
                val outBytes = requireNotNull(decodedM4a.pcmFile).readBytes()
                assertEquals(sampleRate, decodedM4a.sampleRate)
                assertEquals(channels, decodedM4a.channels)
                assertTrue(decodedM4a.numFrames in 20000..26000)
                assertTrue(outBytes.any { it.toInt() != 0 })
            } finally {
                decodedM4a.pcmFile?.delete()
            }
        } finally {
            listOf(wavFile, aiffFile, cafFile, m4aFile).forEach { it.delete() }
        }
    }

    @Test
    fun preserves24BitWavPcm() = runBlocking {
        val sampleRate = 44100
        val channels = 2
        val frames = 4096
        val pcm24Le = ByteArray(frames * channels * 3)
        var p = 0
        for (f in 0 until frames) {
            val s = (sin(2.0 * PI * 440.0 * f / sampleRate) * 6_000_000.0).roundToInt()
            repeat(channels) {
                pcm24Le[p++] = s.toByte()
                pcm24Le[p++] = (s ushr 8).toByte()
                pcm24Le[p++] = (s ushr 16).toByte()
            }
        }
        val wav24 = File.createTempFile("zlaf-test-24-", ".wav", context.cacheDir)
        try {
            writeWavPcm(wav24, sampleRate, channels, 24, pcm24Le, null)
            val decoded = StandardAudioDecoder(context).decode(Uri.fromFile(wav24))
            try {
                assertEquals(3, decoded.sampleWidth)
                assertEquals(44100, decoded.sampleRate)
                assertArrayEquals(pcm24Le, requireNotNull(decoded.pcmFile).readBytes())
            } finally {
                decoded.pcmFile?.delete()
            }
        } finally {
            wav24.delete()
        }
    }

    @Test
    fun rejectsInvalidAudio() = runBlocking {
        val fixture = File.createTempFile("zlaf-test-invalid-", ".flac", context.cacheDir)
        try {
            fixture.writeText("not audio")
            try {
                StandardAudioDecoder(context).decode(Uri.fromFile(fixture))
                fail("Invalid audio should be rejected")
            } catch (_: IOException) {
            }
        } finally {
            fixture.delete()
        }
    }

    private fun generateSinePcm16Le(sampleRate: Int, channels: Int, frames: Int): ByteArray {
        val bb = ByteBuffer.allocate(frames * channels * 2).order(ByteOrder.LITTLE_ENDIAN)
        for (i in 0 until frames) {
            val v = (sin(2.0 * PI * 440.0 * i / sampleRate) * 18000.0).roundToInt().toShort()
            repeat(channels) { bb.putShort(v) }
        }
        return bb.array()
    }

    private fun writeWav16Le(file: File, sampleRate: Int, channels: Int, pcm: ByteArray, title: String?) =
        writeWavPcm(file, sampleRate, channels, 16, pcm, title)

    private fun writeWavPcm(
        file: File,
        sampleRate: Int,
        channels: Int,
        bitsPerSample: Int,
        pcm: ByteArray,
        title: String?,
    ) {
        val blockAlign = channels * (bitsPerSample / 8)
        val byteRate = sampleRate * blockAlign
        val infoPayload = if (title != null) {
            val tBytes = (title + "\u0000").toByteArray(Charsets.UTF_8)
            val pad = tBytes.size and 1
            ByteBuffer.allocate(4 + 8 + tBytes.size + pad).order(ByteOrder.LITTLE_ENDIAN).apply {
                put("INFO".toByteArray(Charsets.ISO_8859_1))
                put("INAM".toByteArray(Charsets.ISO_8859_1))
                putInt(tBytes.size)
                put(tBytes)
                if (pad == 1) put(0)
            }.array()
        } else {
            ByteArray(0)
        }
        val listTotal = if (infoPayload.isNotEmpty()) 8 + infoPayload.size else 0
        val riffSize = 4 + 24 + listTotal + 8 + pcm.size
        val bb = ByteBuffer.allocate(8 + riffSize).order(ByteOrder.LITTLE_ENDIAN)
        bb.put("RIFF".toByteArray(Charsets.ISO_8859_1))
        bb.putInt(riffSize)
        bb.put("WAVE".toByteArray(Charsets.ISO_8859_1))
        bb.put("fmt ".toByteArray(Charsets.ISO_8859_1))
        bb.putInt(16)
        bb.putShort(1)
        bb.putShort(channels.toShort())
        bb.putInt(sampleRate)
        bb.putInt(byteRate)
        bb.putShort(blockAlign.toShort())
        bb.putShort(bitsPerSample.toShort())
        if (infoPayload.isNotEmpty()) {
            bb.put("LIST".toByteArray(Charsets.ISO_8859_1))
            bb.putInt(infoPayload.size)
            bb.put(infoPayload)
        }
        bb.put("data".toByteArray(Charsets.ISO_8859_1))
        bb.putInt(pcm.size)
        bb.put(pcm)
        file.writeBytes(bb.array())
    }

    private fun writeAiff16Be(file: File, sampleRate: Int, channels: Int, pcmLe: ByteArray, title: String) {
        val pcmBe = ByteArray(pcmLe.size)
        var i = 0
        while (i < pcmLe.size) {
            pcmBe[i] = pcmLe[i + 1]
            pcmBe[i + 1] = pcmLe[i]
            i += 2
        }
        val frames = pcmLe.size / (channels * 2)
        val nameBytes = title.toByteArray(Charsets.UTF_8)
        val namePad = nameBytes.size and 1
        val out = ByteArrayOutputStream()
        val comm = ByteBuffer.allocate(26).order(ByteOrder.BIG_ENDIAN).apply {
            put("COMM".toByteArray(Charsets.ISO_8859_1))
            putInt(18)
            putShort(channels.toShort())
            putInt(frames)
            putShort(16)
            // 44100.0 Hz in 80-bit IEEE 754 extended: 0x400E AC44 0000 0000 0000
            put(byteArrayOf(0x40, 0x0E, 0xAC.toByte(), 0x44, 0, 0, 0, 0, 0, 0))
        }.array()
        val nameChunk = ByteBuffer.allocate(8 + nameBytes.size + namePad).order(ByteOrder.BIG_ENDIAN).apply {
            put("NAME".toByteArray(Charsets.ISO_8859_1))
            putInt(nameBytes.size)
            put(nameBytes)
            if (namePad == 1) put(0)
        }.array()
        val ssnd = ByteBuffer.allocate(16 + pcmBe.size).order(ByteOrder.BIG_ENDIAN).apply {
            put("SSND".toByteArray(Charsets.ISO_8859_1))
            putInt(8 + pcmBe.size)
            putInt(0)
            putInt(0)
            put(pcmBe)
        }.array()
        val formSize = 4 + comm.size + nameChunk.size + ssnd.size
        val hdr = ByteBuffer.allocate(12).order(ByteOrder.BIG_ENDIAN).apply {
            put("FORM".toByteArray(Charsets.ISO_8859_1))
            putInt(formSize)
            put("AIFF".toByteArray(Charsets.ISO_8859_1))
        }.array()
        out.write(hdr)
        out.write(comm)
        out.write(nameChunk)
        out.write(ssnd)
        file.writeBytes(out.toByteArray())
    }

    private fun writeCaf16Le(file: File, sampleRate: Int, channels: Int, pcmLe: ByteArray) {
        val bb = ByteBuffer.allocate(8 + 44 + 16 + pcmLe.size).order(ByteOrder.BIG_ENDIAN)
        bb.put("caff".toByteArray(Charsets.ISO_8859_1))
        bb.putShort(1)
        bb.putShort(0)
        bb.put("desc".toByteArray(Charsets.ISO_8859_1))
        bb.putLong(32L)
        bb.putLong(java.lang.Double.doubleToRawLongBits(sampleRate.toDouble()))
        bb.put("lpcm".toByteArray(Charsets.ISO_8859_1))
        bb.putInt(2) // kCAFLinearPCMFormatFlagIsLittleEndian
        bb.putInt(channels * 2)
        bb.putInt(1)
        bb.putInt(channels)
        bb.putInt(16)
        bb.put("data".toByteArray(Charsets.ISO_8859_1))
        bb.putLong((4 + pcmLe.size).toLong())
        bb.putInt(0)
        bb.put(pcmLe)
        file.writeBytes(bb.array())
    }

    private fun encodeAacM4aWithMediaCodec(file: File, sampleRate: Int, channels: Int, pcmLe: ByteArray) {
        val mime = MediaFormat.MIMETYPE_AUDIO_AAC
        val format = MediaFormat.createAudioFormat(mime, sampleRate, channels).apply {
            setInteger(MediaFormat.KEY_AAC_PROFILE, MediaCodecInfo.CodecProfileLevel.AACObjectLC)
            setInteger(MediaFormat.KEY_BIT_RATE, 128_000)
        }
        val encoder = MediaCodec.createEncoderByType(mime)
        val muxer = MediaMuxer(file.absolutePath, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
        var trackIdx = -1
        var muxerStarted = false
        try {
            encoder.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            encoder.start()
            val info = MediaCodec.BufferInfo()
            var readPos = 0
            var inputDone = false
            var outputDone = false
            val frameBytes = channels * 2
            while (!outputDone) {
                if (!inputDone) {
                    val inIdx = encoder.dequeueInputBuffer(10_000L)
                    if (inIdx >= 0) {
                        val inBuf = encoder.getInputBuffer(inIdx)!!
                        inBuf.clear()
                        val remaining = pcmLe.size - readPos
                        if (remaining <= 0) {
                            encoder.queueInputBuffer(inIdx, 0, 0, 0L, MediaCodec.BUFFER_FLAG_END_OF_STREAM)
                            inputDone = true
                        } else {
                            val take = minOf(remaining, inBuf.remaining())
                            inBuf.put(pcmLe, readPos, take)
                            val ptsUs = (readPos / frameBytes) * 1_000_000L / sampleRate
                            encoder.queueInputBuffer(inIdx, 0, take, ptsUs, 0)
                            readPos += take
                        }
                    }
                }
                val outIdx = encoder.dequeueOutputBuffer(info, 10_000L)
                when {
                    outIdx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                        trackIdx = muxer.addTrack(encoder.outputFormat)
                        muxer.start()
                        muxerStarted = true
                    }
                    outIdx >= 0 -> {
                        val outBuf = encoder.getOutputBuffer(outIdx)!!
                        if ((info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG) == 0 && info.size > 0 && muxerStarted) {
                            outBuf.position(info.offset)
                            outBuf.limit(info.offset + info.size)
                            muxer.writeSampleData(trackIdx, outBuf, info)
                        }
                        if ((info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                            outputDone = true
                        }
                        encoder.releaseOutputBuffer(outIdx, false)
                    }
                }
            }
        } finally {
            try {
                encoder.stop()
            } catch (_: Exception) {
            }
            encoder.release()
            if (muxerStarted) {
                try {
                    muxer.stop()
                } catch (_: Exception) {
                }
            }
            muxer.release()
        }
    }
}
