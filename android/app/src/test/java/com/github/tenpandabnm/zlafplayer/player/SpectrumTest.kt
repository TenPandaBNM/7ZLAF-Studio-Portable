package com.github.tenpandabnm.zlafplayer.player

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.sin

class SpectrumTest {
    @Test
    fun fullScaleOneKhzSinePeaksNearUnityAndIsolatesDistantBands() {
        val sr = 48_000
        val tap = SpectrumTap(1 shl 14)
        val analyzer = SpectrumAnalyzer(tap)
        val mono = FloatArray(SpectrumAnalyzer.FFT_SIZE * 2) { i ->
            sin(2.0 * PI * 1000.0 * i / sr).toFloat()
        }
        tap.push(mono, mono.size, channels = 1)
        val out = FloatArray(SpectrumAnalyzer.BANDS)
        // Step enough dt for attack ballistics to settle at steady-state target.
        repeat(6) { analyzer.update(sr, 0.05f, playing = true, out) }
        val peakBand = out.indices.maxByOrNull { out[it] } ?: -1
        assertTrue("Expected 1 kHz sine peak > 0.92, got ${out[peakBand]} at band $peakBand", out[peakBand] > 0.92f)
        // Low bass (band 0) and high treble (last band) should be near floor.
        assertTrue("Expected band 0 near floor, got ${out[0]}", out[0] < 0.25f)
        assertTrue("Expected top band near floor, got ${out.last()}", out.last() < 0.25f)
    }

    @Test
    fun pushPcmBytesMatchesPushFloatAcrossFormats() {
        val n = 256
        val pcm16Stereo = ByteArray(n * 4)
        val floats16Stereo = FloatArray(n * 2)
        for (i in 0 until n) {
            val l = (sin(i * 0.1) * 20000).toInt().toShort()
            val r = (sin(i * 0.25) * -15000).toInt().toShort()
            pcm16Stereo[i * 4] = (l.toInt() and 0xFF).toByte()
            pcm16Stereo[i * 4 + 1] = ((l.toInt() ushr 8) and 0xFF).toByte()
            pcm16Stereo[i * 4 + 2] = (r.toInt() and 0xFF).toByte()
            pcm16Stereo[i * 4 + 3] = ((r.toInt() ushr 8) and 0xFF).toByte()
            floats16Stereo[i * 2] = l / 32768f
            floats16Stereo[i * 2 + 1] = r / 32768f
        }
        val tapBytes = SpectrumTap(1024)
        val tapFloat = SpectrumTap(1024)
        tapBytes.pushPcmBytes(pcm16Stereo, 0, pcm16Stereo.size, sampleWidth = 2, channels = 2)
        tapFloat.push(floats16Stereo, floats16Stereo.size, channels = 2)
        val a = FloatArray(n)
        val b = FloatArray(n)
        assertTrue(tapBytes.copyLatest(a))
        assertTrue(tapFloat.copyLatest(b))
        for (i in 0 until n) {
            assertTrue("16-bit stereo mismatch at $i: ${a[i]} vs ${b[i]}", abs(a[i] - b[i]) < 1e-4f)
        }

        // 16-bit mono
        val pcm16Mono = ByteArray(n * 2)
        val floats16Mono = FloatArray(n)
        for (i in 0 until n) {
            val s = ((i * 137) % 32000 - 16000).toShort()
            pcm16Mono[i * 2] = (s.toInt() and 0xFF).toByte()
            pcm16Mono[i * 2 + 1] = ((s.toInt() ushr 8) and 0xFF).toByte()
            floats16Mono[i] = s / 32768f
        }
        tapBytes.clear()
        tapFloat.clear()
        tapBytes.pushPcmBytes(pcm16Mono, 0, pcm16Mono.size, sampleWidth = 2, channels = 1)
        tapFloat.push(floats16Mono, floats16Mono.size, channels = 1)
        assertTrue(tapBytes.copyLatest(a))
        assertTrue(tapFloat.copyLatest(b))
        for (i in 0 until n) {
            assertTrue("16-bit mono mismatch at $i", abs(a[i] - b[i]) < 1e-4f)
        }

        // 8-bit stereo
        val pcm8Stereo = ByteArray(n * 2)
        val floats8Stereo = FloatArray(n * 2)
        for (i in 0 until n) {
            val u0 = (i * 7) and 0xFF
            val u1 = (255 - i * 3) and 0xFF
            pcm8Stereo[i * 2] = u0.toByte()
            pcm8Stereo[i * 2 + 1] = u1.toByte()
            floats8Stereo[i * 2] = (u0 - 128) / 128f
            floats8Stereo[i * 2 + 1] = (u1 - 128) / 128f
        }
        tapBytes.clear()
        tapFloat.clear()
        tapBytes.pushPcmBytes(pcm8Stereo, 0, pcm8Stereo.size, sampleWidth = 1, channels = 2)
        tapFloat.push(floats8Stereo, floats8Stereo.size, channels = 2)
        assertTrue(tapBytes.copyLatest(a))
        assertTrue(tapFloat.copyLatest(b))
        for (i in 0 until n) {
            assertTrue("8-bit stereo mismatch at $i", abs(a[i] - b[i]) < 1e-4f)
        }
    }

    @Test
    fun audibleLagFramesAlignsWindowToPlaybackCursorAndSilenceDecays() {
        val sr = 48_000
        val tap = SpectrumTap(1 shl 15)
        val analyzer = SpectrumAnalyzer(tap)
        val tone = FloatArray(4096) { i -> sin(2.0 * PI * 1000.0 * i / sr).toFloat() }
        val silence = FloatArray(8192)
        tap.push(tone, tone.size, channels = 1)
        tap.push(silence, silence.size, channels = 1)

        // Point audible cursor back past the 8192 silence frames onto the tone.
        tap.audibleLagFrames = 8192L
        val out = FloatArray(SpectrumAnalyzer.BANDS)
        repeat(6) { analyzer.update(sr, 0.05f, playing = true, out) }
        val maxOnTone = out.maxOrNull() ?: 0f
        assertTrue("Expected audible cursor to still see the tone (> 0.85), got $maxOnTone", maxOnTone > 0.85f)

        // Advance audible cursor to the end (into silence) and confirm decay to floor.
        tap.audibleLagFrames = 0L
        repeat(15) { analyzer.update(sr, 0.10f, playing = true, out) }
        assertTrue("Expected bars to decay to floor in silence, got ${out.maxOrNull()}", (out.maxOrNull() ?: 1f) < 0.002f)

        // Verify stopped playback also decays cleanly.
        tap.audibleLagFrames = 8192L
        repeat(6) { analyzer.update(sr, 0.05f, playing = true, out) }
        assertTrue((out.maxOrNull() ?: 0f) > 0.85f)
        repeat(20) { analyzer.update(sr, 0.10f, playing = false, out) }
        assertEquals(0, out.count { it > 0.002f })
    }

    @Test
    fun clockAnchorInterpolatesMonotonicallyClampsAndReadsCentredWindow() {
        val sr = 48_000
        var fakeNowNs = 1_000_000_000L
        val tap = SpectrumTap(1 shl 15).apply {
            realtimeNanosProvider = { fakeNowNs }
        }
        // Write 8192 samples with linear ramp values 0, 1, 2, ...
        val ramp = FloatArray(8192) { it.toFloat() }
        tap.push(ramp, ramp.size, channels = 1)

        tap.publishAnchor(
            writtenFrames = 8192L,
            playbackHeadFrames = 4096L,
            anchorRealtimeNs = fakeNowNs,
            sampleRate = sr,
            playing = true,
        )

        val window = FloatArray(SpectrumAnalyzer.FFT_SIZE)
        val c0 = tap.copyAtAudibleCursor(window)
        assertEquals(4096L, c0)
        // Centred window around 4096 is [3072, 5120)
        assertEquals(3072f, window[0], 0.001f)
        assertEquals(5119f, window.last(), 0.001f)

        // Advance clock by 20 ms -> +960 frames at 48 kHz -> cursor = 5056
        fakeNowNs += 20_000_000L
        val c1 = tap.copyAtAudibleCursor(window)
        assertEquals(5056L, c1)
        assertTrue(c1 > c0)
        assertEquals(5056f - SpectrumAnalyzer.FFT_SIZE / 2f, window[0], 0.001f)

        // Advance clock far past writtenFrames -> clamped cleanly to writtenFrames (8192)
        fakeNowNs += 5_000_000_000L
        val c2 = tap.copyAtAudibleCursor(window)
        assertEquals(8192L, c2)
        assertEquals(8191f, window.last(), 0.001f)

        // Clock moving backwards must never regress cursor while playing
        fakeNowNs = 1_000_000_000L
        val c3 = tap.copyAtAudibleCursor(window)
        assertEquals(8192L, c3)

        // Paused anchor freezes at playbackHeadFrames without extrapolating
        tap.publishAnchor(
            writtenFrames = 8192L,
            playbackHeadFrames = 3000L,
            anchorRealtimeNs = 2_000_000_000L,
            sampleRate = sr,
            playing = false,
        )
        fakeNowNs = 9_000_000_000L
        val cPaused = tap.copyAtAudibleCursor(window)
        assertEquals(3000L, cPaused)

        // Verify updated responsive constants
        assertEquals(-64f, SpectrumAnalyzer.FLOOR_DB, 0.001f)
        assertEquals(0.022f, SpectrumAnalyzer.ATTACK_SECONDS, 0.0001f)
        assertEquals(0.075f, SpectrumAnalyzer.RELEASE_SECONDS, 0.0001f)
    }
}
