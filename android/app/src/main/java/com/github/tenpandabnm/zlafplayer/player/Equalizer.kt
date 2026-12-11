package com.github.tenpandabnm.zlafplayer.player

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.pow
import kotlin.math.sin

/** Ten-band equalizer layout shared with 7ZLAF Studio. */
object EqBands {
    const val COUNT = 10
    const val MIN_DB = -12f
    const val MAX_DB = 12f
    const val Q = 1.414
    const val BYPASS_EPSILON_DB = 0.01f
    val FREQUENCIES: FloatArray = floatArrayOf(31f, 62f, 125f, 250f, 500f, 1000f, 2000f, 4000f, 8000f, 16000f)
    val LABELS: List<String> = listOf("31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k")

    fun flat(): FloatArray = FloatArray(COUNT)
    fun clamp(gains: FloatArray): FloatArray =
        FloatArray(COUNT) { i -> gains.getOrElse(i) { 0f }.coerceIn(MIN_DB, MAX_DB) }
}

enum class EqPreset(val label: String, private val gains: FloatArray?) {
    FLAT("Flat", FloatArray(EqBands.COUNT)),
    BASS_BOOST("Bass Boost", floatArrayOf(6f, 5f, 4f, 2f, 0f, 0f, 0f, 0f, 0f, 0f)),
    VOCAL("Vocal", floatArrayOf(-2f, -2f, -1f, 1f, 3f, 4f, 3f, 1f, 0f, -1f)),
    TREBLE("Treble", floatArrayOf(0f, 0f, 0f, 0f, 0f, 1f, 2f, 4f, 5f, 6f)),
    CUSTOM("Custom", null);

    /** Preset gains, or null for [CUSTOM]. */
    fun gains(): FloatArray? = gains?.copyOf()

    companion object {
        fun fromName(name: String?): EqPreset = entries.firstOrNull { it.name == name } ?: FLAT

        /** The preset whose gains equal [gains], or [CUSTOM]. */
        fun match(gains: FloatArray): EqPreset =
            entries.firstOrNull { preset ->
                val g = preset.gains ?: return@firstOrNull false
                g.indices.all { abs(g[it] - gains.getOrElse(it) { 0f }) < 0.001f }
            } ?: CUSTOM
    }
}

/** Immutable snapshot handed from the UI thread to the audio thread. */
class EqSettings(val enabled: Boolean, gains: FloatArray) {
    val gains: FloatArray = EqBands.clamp(gains)

    companion object {
        val OFF = EqSettings(false, EqBands.flat())
    }
}

/**
 * Cascade of RBJ peaking biquads (Direct Form II Transposed, Double state).
 *
 * Bands at 0 dB and bands at or above 0.49 * fs are skipped; when nothing is left the whole
 * cascade is bypassed with no per-sample work.
 */
class RbjPeakingEqualizer {
    private val b0 = DoubleArray(EqBands.COUNT)
    private val b1 = DoubleArray(EqBands.COUNT)
    private val b2 = DoubleArray(EqBands.COUNT)
    private val a1 = DoubleArray(EqBands.COUNT)
    private val a2 = DoubleArray(EqBands.COUNT)
    private val activeBands = IntArray(EqBands.COUNT)
    private var activeCount = 0
    private var channels = 2
    private var z1 = DoubleArray(0)
    private var z2 = DoubleArray(0)

    val bypassed: Boolean get() = activeCount == 0

    fun configure(sampleRate: Int, channels: Int, settings: EqSettings) {
        this.channels = channels.coerceAtLeast(1)
        if (z1.size != EqBands.COUNT * this.channels) {
            z1 = DoubleArray(EqBands.COUNT * this.channels)
            z2 = DoubleArray(EqBands.COUNT * this.channels)
        }
        activeCount = 0
        if (settings.enabled && sampleRate > 0) {
            for (band in 0 until EqBands.COUNT) {
                val gainDb = settings.gains[band]
                val f0 = EqBands.FREQUENCIES[band]
                if (abs(gainDb) <= EqBands.BYPASS_EPSILON_DB || f0 >= 0.49 * sampleRate) continue
                computeCoefficients(band, sampleRate, f0.toDouble(), gainDb.toDouble())
                activeBands[activeCount++] = band
            }
        }
        reset()
    }

    /** Clears filter memory (call on seek and track change). */
    fun reset() {
        z1.fill(0.0)
        z2.fill(0.0)
    }

    private fun computeCoefficients(band: Int, sampleRate: Int, f0: Double, gainDb: Double) {
        val a = 10.0.pow(gainDb / 40.0)
        val w0 = 2.0 * PI * f0 / sampleRate
        val alpha = sin(w0) / (2.0 * EqBands.Q)
        val cosW0 = cos(w0)
        val a0 = 1.0 + alpha / a
        b0[band] = (1.0 + alpha * a) / a0
        b1[band] = (-2.0 * cosW0) / a0
        b2[band] = (1.0 - alpha * a) / a0
        a1[band] = (-2.0 * cosW0) / a0
        a2[band] = (1.0 - alpha / a) / a0
    }

    /** Filters [count] interleaved samples in place and soft-limits the result. */
    fun process(buffer: FloatArray, count: Int) {
        if (activeCount == 0) return
        val frames = count / channels
        for (frame in 0 until frames) {
            for (ch in 0 until channels) {
                val index = frame * channels + ch
                var x = buffer[index].toDouble()
                for (k in 0 until activeCount) {
                    val band = activeBands[k]
                    val s = band * channels + ch
                    val y = b0[band] * x + z1[s]
                    z1[s] = b1[band] * x - a1[band] * y + z2[s]
                    z2[s] = b2[band] * x - a2[band] * y
                    x = y
                }
                buffer[index] = softClip(x.toFloat())
            }
        }
    }

    companion object {
        private const val KNEE = 0.95f

        /** Transparent below 0.95 FS, smoothly saturating towards +/-1.0 above it. */
        fun softClip(x: Float): Float {
            val magnitude = abs(x)
            if (magnitude <= KNEE) return x
            val limited = KNEE + (1f - KNEE) * Math.tanh(((magnitude - KNEE) / (1f - KNEE)).toDouble()).toFloat()
            return if (x < 0f) -limited else limited
        }
    }
}
