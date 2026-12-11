package com.github.tenpandabnm.zlafplayer.player

import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.log10
import kotlin.math.pow
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Single-producer / single-consumer ring of post-EQ mono samples. The audio thread writes into a
 * pre-allocated buffer (no allocations, no locks); the analyzer copies out the most recent window.
 * A torn read can at worst smear one frame of the display, which is acceptable for a visualizer.
 */
class SpectrumTap(capacityPow2: Int = 1 shl 14) {
    private val mask = capacityPow2 - 1
    private val ring = FloatArray(capacityPow2)

    @Volatile
    private var written = 0L

    init {
        require(capacityPow2 > 0 && capacityPow2 and mask == 0) { "capacity must be a power of two" }
    }

    /** Down-mixes [count] interleaved samples to mono and appends them. */
    fun push(samples: FloatArray, count: Int, channels: Int) {
        val ch = channels.coerceAtLeast(1)
        var w = written
        val scale = 1f / ch
        var i = 0
        while (i + ch <= count) {
            var sum = 0f
            for (c in 0 until ch) sum += samples[i + c]
            ring[(w and mask.toLong()).toInt()] = sum * scale
            w++
            i += ch
        }
        written = w
    }

    fun clear() {
        written = 0L
    }

    /** Copies the latest [dst].size samples; returns false when fewer have been written. */
    fun copyLatest(dst: FloatArray): Boolean {
        val end = written
        if (end < dst.size) return false
        val start = end - dst.size
        for (i in dst.indices) dst[i] = ring[((start + i) and mask.toLong()).toInt()]
        return true
    }
}

/** Hann-windowed radix-2 FFT collapsed into [BANDS] log-spaced, dBFS-scaled, smoothed bars. */
class SpectrumAnalyzer(private val tap: SpectrumTap) {
    private val window = FloatArray(FFT_SIZE) { (0.5 - 0.5 * cos(2.0 * PI * it / (FFT_SIZE - 1))).toFloat() }
    private val cosTable = FloatArray(FFT_SIZE / 2) { cos(2.0 * PI * it / FFT_SIZE).toFloat() }
    private val sinTable = FloatArray(FFT_SIZE / 2) { -sin(2.0 * PI * it / FFT_SIZE).toFloat() }
    private val samples = FloatArray(FFT_SIZE)
    private val re = FloatArray(FFT_SIZE)
    private val im = FloatArray(FFT_SIZE)
    private val magnitudes = FloatArray(FFT_SIZE / 2)
    private val smoothed = FloatArray(BANDS)
    private val edges = DoubleArray(BANDS + 1) { MIN_HZ * (MAX_HZ / MIN_HZ).pow(it.toDouble() / BANDS) }

    /**
     * Fills [out] (size [BANDS]) with 0..1 bar heights. [dtSeconds] drives the attack/release
     * ballistics so motion is frame-rate independent. When not [playing] the bars decay to floor.
     */
    @Synchronized
    fun update(sampleRate: Int, dtSeconds: Float, playing: Boolean, out: FloatArray) {
        val haveData = playing && sampleRate > 0 && tap.copyLatest(samples)
        if (haveData) analyze(sampleRate)
        val dt = dtSeconds.coerceIn(0.001f, 0.25f)
        val attack = 1f - exp(-dt / ATTACK_SECONDS)
        val release = 1f - exp(-dt / RELEASE_SECONDS)
        val nyquist = sampleRate / 2.0
        for (band in 0 until BANDS) {
            var level = 0f
            if (haveData && edges[band] < nyquist) {
                val binWidth = sampleRate.toDouble() / FFT_SIZE
                val lo = (edges[band] / binWidth).toInt().coerceIn(1, FFT_SIZE / 2 - 1)
                val hi = (edges[band + 1] / binWidth).toInt().coerceIn(lo, FFT_SIZE / 2 - 1)
                var peak = 0f
                for (bin in lo..hi) if (magnitudes[bin] > peak) peak = magnitudes[bin]
                val db = if (peak > 1e-9f) 20f * log10(peak) else FLOOR_DB
                level = ((db - FLOOR_DB) / -FLOOR_DB).coerceIn(0f, 1f)
            }
            val coefficient = if (level > smoothed[band]) attack else release
            smoothed[band] += coefficient * (level - smoothed[band])
            out[band] = smoothed[band]
        }
    }

    fun reset() {
        smoothed.fill(0f)
    }

    private fun analyze(sampleRate: Int) {
        for (i in 0 until FFT_SIZE) {
            re[i] = samples[i] * window[i]
            im[i] = 0f
        }
        fft()
        // Amplitude normalisation: a full-scale sine reads 0 dBFS (Hann coherent gain is 0.5).
        val scale = 4f / FFT_SIZE
        for (bin in 0 until FFT_SIZE / 2) {
            magnitudes[bin] = sqrt(re[bin] * re[bin] + im[bin] * im[bin]) * scale
        }
    }

    private fun fft() {
        var j = 0
        for (i in 1 until FFT_SIZE) {
            var bit = FFT_SIZE shr 1
            while (j and bit != 0) {
                j = j xor bit
                bit = bit shr 1
            }
            j = j xor bit
            if (i < j) {
                val tr = re[i]; re[i] = re[j]; re[j] = tr
                val ti = im[i]; im[i] = im[j]; im[j] = ti
            }
        }
        var size = 2
        while (size <= FFT_SIZE) {
            val half = size shr 1
            val step = FFT_SIZE / size
            var start = 0
            while (start < FFT_SIZE) {
                var k = 0
                for (n in start until start + half) {
                    val wr = cosTable[k]
                    val wi = sinTable[k]
                    val xr = re[n + half] * wr - im[n + half] * wi
                    val xi = re[n + half] * wi + im[n + half] * wr
                    re[n + half] = re[n] - xr
                    im[n + half] = im[n] - xi
                    re[n] += xr
                    im[n] += xi
                    k += step
                }
                start += size
            }
            size = size shl 1
        }
    }

    companion object {
        const val BANDS = 15
        const val FFT_SIZE = 2048
        const val FLOOR_DB = -80f
        private const val MIN_HZ = 40.0
        private const val MAX_HZ = 16000.0
        private const val ATTACK_SECONDS = 0.012f
        private const val RELEASE_SECONDS = 0.140f
    }
}
