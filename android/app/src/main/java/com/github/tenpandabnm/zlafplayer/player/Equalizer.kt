package com.github.tenpandabnm.zlafplayer.player

import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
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
        FloatArray(COUNT) { i ->
            val g = gains.getOrElse(i) { 0f }
            if (g.isFinite()) g.coerceIn(MIN_DB, MAX_DB) else 0f
        }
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
 * Thread-safe cascade of RBJ peaking biquads (Direct Form II Transposed, Double state).
 *
 * Coefficient updates publish an immutable snapshot via [AtomicReference] without zeroing filter
 * delay lines, preventing data races and mid-slider clicks between the UI thread and audio thread.
 */
class RbjPeakingEqualizer {
    private class CoeffSnapshot(
        val channels: Int,
        val activeBands: IntArray,
        val activeCount: Int,
        val b0: DoubleArray,
        val b1: DoubleArray,
        val b2: DoubleArray,
        val a1: DoubleArray,
        val a2: DoubleArray,
    ) {
        companion object {
            val BYPASSED = CoeffSnapshot(
                channels = 2,
                activeBands = IntArray(0),
                activeCount = 0,
                b0 = DoubleArray(0),
                b1 = DoubleArray(0),
                b2 = DoubleArray(0),
                a1 = DoubleArray(0),
                a2 = DoubleArray(0),
            )
        }
    }

    private val snapshotRef = AtomicReference(CoeffSnapshot.BYPASSED)
    private val resetRequested = AtomicBoolean(false)
    private var z1 = DoubleArray(0)
    private var z2 = DoubleArray(0)

    val bypassed: Boolean get() = snapshotRef.get().activeCount == 0

    fun configure(sampleRate: Int, channels: Int, settings: EqSettings) {
        val ch = channels.coerceAtLeast(1)
        val b0 = DoubleArray(EqBands.COUNT)
        val b1 = DoubleArray(EqBands.COUNT)
        val b2 = DoubleArray(EqBands.COUNT)
        val a1 = DoubleArray(EqBands.COUNT)
        val a2 = DoubleArray(EqBands.COUNT)
        val activeBands = IntArray(EqBands.COUNT)
        var activeCount = 0

        if (settings.enabled && sampleRate > 0) {
            for (band in 0 until EqBands.COUNT) {
                val gainDb = settings.gains[band]
                val f0 = EqBands.FREQUENCIES[band]
                if (!gainDb.isFinite() || abs(gainDb) <= EqBands.BYPASS_EPSILON_DB || f0 >= 0.49 * sampleRate) continue
                val a = 10.0.pow(gainDb.toDouble() / 40.0)
                val w0 = 2.0 * PI * f0.toDouble() / sampleRate.toDouble()
                val alpha = sin(w0) / (2.0 * EqBands.Q)
                val cosW0 = cos(w0)
                val a0 = 1.0 + alpha / a
                b0[band] = (1.0 + alpha * a) / a0
                b1[band] = (-2.0 * cosW0) / a0
                b2[band] = (1.0 - alpha * a) / a0
                a1[band] = (-2.0 * cosW0) / a0
                a2[band] = (1.0 - alpha / a) / a0
                activeBands[activeCount++] = band
            }
        }
        snapshotRef.set(
            CoeffSnapshot(
                channels = ch,
                activeBands = activeBands,
                activeCount = activeCount,
                b0 = b0,
                b1 = b1,
                b2 = b2,
                a1 = a1,
                a2 = a2,
            ),
        )
    }

    /** Requests a lock-free filter delay-line clear on the audio thread (call on seek and track change). */
    fun reset() {
        resetRequested.set(true)
    }

    /** Filters [count] interleaved samples in place on the audio thread and soft-limits the result. */
    fun process(buffer: FloatArray, count: Int) {
        val snap = snapshotRef.get()
        val chCount = snap.channels
        val neededState = EqBands.COUNT * chCount
        if (z1.size != neededState) {
            z1 = DoubleArray(neededState)
            z2 = DoubleArray(neededState)
            resetRequested.set(false)
        } else if (resetRequested.getAndSet(false)) {
            z1.fill(0.0)
            z2.fill(0.0)
        }
        if (snap.activeCount == 0) {
            for (i in 0 until minOf(count, buffer.size)) {
                if (!buffer[i].isFinite()) buffer[i] = 0f
            }
            return
        }
        val frames = minOf(count, buffer.size) / chCount
        for (frame in 0 until frames) {
            for (ch in 0 until chCount) {
                val index = frame * chCount + ch
                val raw = buffer[index]
                var x = if (raw.isFinite()) raw.toDouble() else 0.0
                for (k in 0 until snap.activeCount) {
                    val band = snap.activeBands[k]
                    val s = band * chCount + ch
                    var y = snap.b0[band] * x + z1[s]
                    if (!y.isFinite()) {
                        y = 0.0
                        z1[s] = 0.0
                        z2[s] = 0.0
                    } else {
                        z1[s] = snap.b1[band] * x - snap.a1[band] * y + z2[s]
                        z2[s] = snap.b2[band] * x - snap.a2[band] * y
                    }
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
            if (!x.isFinite()) return 0f
            val magnitude = abs(x)
            if (magnitude <= KNEE) return x
            val limited = KNEE + (1f - KNEE) * Math.tanh(((magnitude - KNEE) / (1f - KNEE)).toDouble()).toFloat()
            return if (x < 0f) -limited else limited
        }
    }
}
