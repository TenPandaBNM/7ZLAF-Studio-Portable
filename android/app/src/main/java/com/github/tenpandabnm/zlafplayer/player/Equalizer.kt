package com.github.tenpandabnm.zlafplayer.player

import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.pow
import kotlin.math.sin

/** Ten-band octave-spaced graphic equalizer layout shared with 7ZLAF Studio. */
object EqBands {
    /** Number of equalizer bands (`10`). */
    const val COUNT = 10

    /** Minimum per-band cut in decibels (`-12 dB`). */
    const val MIN_DB = -12f

    /** Maximum per-band boost in decibels (`+12 dB`). */
    const val MAX_DB = 12f

    /** Peaking filter quality factor (`sqrt(2)` ≈ `1.414`, ~1 octave bandwidth). */
    const val Q = 1.414

    /** Absolute gain threshold in dB at or below which a band is treated as unity and bypassed. */
    const val BYPASS_EPSILON_DB = 0.01f

    /** Nominal center frequencies in Hz for each of the [COUNT] bands (31 Hz to 16 kHz). */
    val FREQUENCIES: FloatArray = floatArrayOf(31f, 62f, 125f, 250f, 500f, 1000f, 2000f, 4000f, 8000f, 16000f)

    /** Short UI labels corresponding one-to-one with [FREQUENCIES]. */
    val LABELS: List<String> = listOf("31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k")

    /** Returns a fresh [COUNT]-element array of `0 dB` gains. */
    fun flat(): FloatArray = FloatArray(COUNT)

    /**
     * Normalizes [gains] to length [COUNT], clamping finite values to `[MIN_DB, MAX_DB]` and
     * replacing missing or non-finite entries with `0f`.
     *
     * @param gains Raw per-band gain array in dB (may be shorter or longer than [COUNT]).
     * @return New sanitized [COUNT]-element gain array in dB.
     */
    fun clamp(gains: FloatArray): FloatArray =
        FloatArray(COUNT) { i ->
            val g = gains.getOrElse(i) { 0f }
            if (g.isFinite()) g.coerceIn(MIN_DB, MAX_DB) else 0f
        }
}

/**
 * Built-in 10-band equalizer presets matching 7ZLAF Studio.
 *
 * @property label Human-readable preset name displayed in the UI.
 */
enum class EqPreset(val label: String, private val gains: FloatArray?) {
    /** All bands at `0 dB`. */
    FLAT("Flat", FloatArray(EqBands.COUNT)),

    /** Low-end emphasis across 31–250 Hz. */
    BASS_BOOST("Bass Boost", floatArrayOf(6f, 5f, 4f, 2f, 0f, 0f, 0f, 0f, 0f, 0f)),

    /** Midrange presence boost (500 Hz–4 kHz) with gentle sub-bass reduction. */
    VOCAL("Vocal", floatArrayOf(-2f, -2f, -1f, 1f, 3f, 4f, 3f, 1f, 0f, -1f)),

    /** High-frequency shelf-like rise from 1 kHz through 16 kHz. */
    TREBLE("Treble", floatArrayOf(0f, 0f, 0f, 0f, 0f, 1f, 2f, 4f, 5f, 6f)),

    /** Sentinel representing user-modified gains that do not match any built-in curve. */
    CUSTOM("Custom", null);

    /**
     * Returns a defensive copy of this preset's [EqBands.COUNT]-band gains in dB, or `null` for
     * [CUSTOM].
     */
    fun gains(): FloatArray? = gains?.copyOf()

    companion object {
        /**
         * Resolves a persisted enum [name] to an [EqPreset], defaulting to [FLAT] if unrecognized
         * or `null`.
         */
        fun fromName(name: String?): EqPreset = entries.firstOrNull { it.name == name } ?: FLAT

        /**
         * Returns the built-in preset whose per-band gains match [gains] within `0.001 dB`, or
         * [CUSTOM] if none match.
         */
        fun match(gains: FloatArray): EqPreset =
            entries.firstOrNull { preset ->
                val g = preset.gains ?: return@firstOrNull false
                g.indices.all { abs(g[it] - gains.getOrElse(it) { 0f }) < 0.001f }
            } ?: CUSTOM
    }
}

/**
 * Immutable equalizer configuration snapshot handed from the UI thread to the audio thread.
 *
 * @property enabled Whether the equalizer cascade is active; when `false`, all bands bypass.
 * @property gains Sanitized [EqBands.COUNT]-element per-band gains in dB, clamped to
 * `[EqBands.MIN_DB, EqBands.MAX_DB]`.
 */
class EqSettings(val enabled: Boolean, gains: FloatArray) {
    val gains: FloatArray = EqBands.clamp(gains)

    companion object {
        /** Disabled equalizer preset with all bands at `0 dB`. */
        val OFF = EqSettings(false, EqBands.flat())
    }
}

/**
 * Thread-safe cascade of Robert Bristow-Johnson (RBJ) Audio EQ Cookbook peaking biquad filters
 * implemented in Direct Form II Transposed with `Double` delay-line state.
 *
 * Coefficient updates publish an immutable [CoeffSnapshot] via [AtomicReference] without zeroing
 * filter delay lines (`z1`/`z2`), preventing data races and mid-slider zipper clicks between the
 * UI/control thread and the real-time audio worker thread.
 */
class RbjPeakingEqualizer {
    /**
     * Immutable biquad coefficient bundle atomically swapped from [configure] and read lock-free
     * by [process]. Only non-bypassed band indices in `activeBands[0 until activeCount]` are
     * evaluated per sample.
     */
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

    /** `true` when the currently published coefficient snapshot has zero active bands. */
    val bypassed: Boolean get() = snapshotRef.get().activeCount == 0

    /**
     * Recomputes normalized RBJ peaking-EQ biquad coefficients (`b0, b1, b2, a1, a2` divided by
     * `a0`) for all active bands and publishes them atomically for the audio thread.
     *
     * For each band with `|gainDb| > EqBands.BYPASS_EPSILON_DB` and center frequency
     * `f0 < 0.49 * sampleRate` (Nyquist stability guard):
     * - `A = 10^(gainDb / 40)`
     * - `w0 = 2 * pi * f0 / sampleRate`
     * - `alpha = sin(w0) / (2 * Q)`
     * - `a0 = 1 + alpha / A`, `b0 = (1 + alpha * A) / a0`, `b1 = a1 = -2 * cos(w0) / a0`,
     *   `b2 = (1 - alpha * A) / a0`, `a2 = (1 - alpha / A) / a0`.
     *
     * Safe to call from any thread without locking against [process].
     *
     * @param sampleRate Stream sample rate in Hz; non-positive values result in full bypass.
     * @param channels Interleaved channel count (clamped to `>= 1`).
     * @param settings Desired enable state and per-band dB gains.
     */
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

    /**
     * Filters [count] interleaved normalized float samples in place on the single audio worker
     * thread and applies [softClip] to prevent inter-band boost clipping.
     *
     * Evaluates each active band via Direct Form II Transposed recurrence:
     * `y = b0 * x + z1`, `z1 = b1 * x - a1 * y + z2`, `z2 = b2 * x - a2 * y`.
     * Non-finite inputs or filter outputs are sanitized to `0.0` (clearing that band's delay state).
     * When bypassed, still scrubs non-finite samples to `0f`.
     *
     * Must only be invoked from the audio playback thread because `z1`/`z2` are unsynchronized.
     *
     * @param buffer Interleaved PCM float buffer modified in place.
     * @param count Number of float samples (frames * channels) to process, clamped to `buffer.size`.
     */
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

        /**
         * Memoryless soft-clipping transfer function: linear (`y = x`) for `|x| <= 0.95`, and
         * smoothly asymptotic toward `+/-1.0` via `0.95 + 0.05 * tanh((|x| - 0.95) / 0.05)` above
         * the knee. Non-finite inputs map to `0f`.
         *
         * @param x Input sample in full-scale float units.
         * @return Bounded sample in `[-1f, 1f]`.
         */
        fun softClip(x: Float): Float {
            if (!x.isFinite()) return 0f
            val magnitude = abs(x)
            if (magnitude <= KNEE) return x
            val limited = KNEE + (1f - KNEE) * Math.tanh(((magnitude - KNEE) / (1f - KNEE)).toDouble()).toFloat()
            return if (x < 0f) -limited else limited
        }
    }
}
