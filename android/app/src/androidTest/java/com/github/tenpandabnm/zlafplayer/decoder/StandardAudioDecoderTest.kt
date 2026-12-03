package com.github.tenpandabnm.zlafplayer.decoder

import android.net.Uri
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.arthenica.ffmpegkit.FFmpegKit
import com.arthenica.ffmpegkit.ReturnCode
import java.io.File
import java.io.IOException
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
    fun decodesFormatsAndMetadata() = runBlocking {
        val cases = listOf(
            "wav" to "pcm_s16le",
            "flac" to "flac",
            "m4a" to "aac",
            "aac" to "aac",
            "ogg" to "vorbis",
            "opus" to "opus",
            "aiff" to "pcm_s16be",
            "aif" to "pcm_s16be",
            "wv" to "wavpack",
            "wma" to "wmav2",
            "caf" to "pcm_s16le",
        )
        var wavPcm: ByteArray? = null
        for ((extension, codec) in cases) {
            val fixture = File.createTempFile("zlaf-test-", ".$extension", context.cacheDir)
            try {
                val encoded = FFmpegKit.executeWithArguments(arrayOf(
                    "-v", "error", "-y", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=1",
                    "-ac", "2", "-c:a", codec, "-strict", "-2", "-metadata", "title=Test track", fixture.absolutePath,
                ))
                assertTrue("Cannot generate $extension fixture: ${encoded.output}", ReturnCode.isSuccess(encoded.returnCode))
                val decoded = StandardAudioDecoder(context).decode(Uri.fromFile(fixture))
                try {
                    val pcm = requireNotNull(decoded.pcmFile).readBytes()
                    assertEquals(extension, if (extension == "opus") 48000 else 44100, decoded.sampleRate)
                    assertEquals(extension, 2, decoded.channels)
                    assertTrue(extension, decoded.numFrames in 43000..52000)
                    assertTrue(extension, pcm.any { it.toInt() != 0 })
                    if (extension == "wav") wavPcm = pcm
                    if (extension == "flac") assertArrayEquals(wavPcm, pcm)
                    if (extension == "flac" || extension == "m4a") {
                        val tags = decoded.metadata["tags"] as Map<*, *>
                        assertEquals("Test track", tags["title"])
                    }
                } finally {
                    decoded.pcmFile?.delete()
                }
            } finally {
                fixture.delete()
            }
        }
    }

    @Test
    fun preserves24BitFlac() = runBlocking {
        val fixture = File.createTempFile("zlaf-test-24-", ".flac", context.cacheDir)
        val reference = File.createTempFile("zlaf-test-24-", ".wav", context.cacheDir)
        try {
            val encoded = FFmpegKit.executeWithArguments(arrayOf(
                "-v", "error", "-y", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=1",
                "-c:a", "flac", "-sample_fmt", "s32", fixture.absolutePath,
            ))
            assertTrue(encoded.output, ReturnCode.isSuccess(encoded.returnCode))
            val encodedReference = FFmpegKit.executeWithArguments(arrayOf(
                "-v", "error", "-y", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=1",
                "-c:a", "pcm_s24le", reference.absolutePath,
            ))
            assertTrue(encodedReference.output, ReturnCode.isSuccess(encodedReference.returnCode))
            val decoded = StandardAudioDecoder(context).decode(Uri.fromFile(fixture))
            val decodedReference = StandardAudioDecoder(context).decode(Uri.fromFile(reference))
            try {
                assertEquals(3, decoded.sampleWidth)
                assertEquals(44100, decoded.sampleRate)
                assertArrayEquals(requireNotNull(decodedReference.pcmFile).readBytes(), requireNotNull(decoded.pcmFile).readBytes())
            } finally {
                decoded.pcmFile?.delete()
                decodedReference.pcmFile?.delete()
            }
        } finally {
            fixture.delete()
            reference.delete()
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
}
