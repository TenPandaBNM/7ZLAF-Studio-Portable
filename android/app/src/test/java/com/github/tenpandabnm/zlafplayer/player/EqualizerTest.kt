package com.github.tenpandabnm.zlafplayer.player

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class EqualizerTest {
    @Test
    fun flatEqBypassesProcessing() {
        val eq = RbjPeakingEqualizer()
        eq.configure(48_000, 2, EqSettings(false, EqBands.flat()))
        assertTrue(eq.bypassed)
        val buffer = floatArrayOf(0.25f, -0.25f, 0.5f, -0.5f)
        val before = buffer.copyOf()
        eq.process(buffer, buffer.size)
        assertTrue(buffer.zip(before).all { (a, b) -> abs(a - b) < 1e-6f })
    }

    @Test
    fun bassBoostChangesLowFrequencyEnergy() {
        val eq = RbjPeakingEqualizer()
        val settings = EqSettings(true, EqPreset.BASS_BOOST.gains()!!)
        eq.configure(48_000, 2, settings)
        assertTrue(!eq.bypassed)
        val low = FloatArray(512) { if (it % 2 == 0) kotlin.math.sin(2.0 * Math.PI * 60.0 * (it / 2) / 48_000.0).toFloat() else 0f }
        val reference = low.copyOf()
        eq.process(low, low.size)
        val delta = low.zip(reference).sumOf { abs(it.first - it.second).toDouble() }
        assertTrue(delta > 1.0)
    }
}