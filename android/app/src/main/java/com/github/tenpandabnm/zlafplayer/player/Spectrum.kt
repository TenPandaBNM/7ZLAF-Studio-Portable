package com.github.tenpandabnm.zlafplayer.player

import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.log10
import kotlin.math.pow
import kotlin.math.sin

/**
 * Immutable timing snapshot published by [AudioEngine] so the visualiser can smoothly
 * interpolate the hardware playback head at 60–120 FPS between AudioTrack chunk writes.
 *
 * @property writtenFrames Cumulative frames written to the active `AudioTrack` at anchor time.
 * @property playbackHeadFrames Observed hardware playback head position in frames (`<= writtenFrames`).
 * @property anchorRealtimeNs Monotonic timestamp in nanoseconds matching [SpectrumTap.realtimeNanosProvider].
 * @property sampleRate Active stream sample rate in Hz used to extrapolate elapsed frames.
 * @property playing Whether audio playback was actively advancing when the anchor was captured.
 */
data class AudibleClockAnchor(
    val writtenFrames: Long,
    val playbackHeadFrames: Long,
    val anchorRealtimeNs: Long,
    val sampleRate: Int,
    val playing: Boolean,
)

/**
 * Single-producer / single-consumer lock-free ring buffer of post-EQ mono samples.
 *
 * The audio worker thread writes into the pre-allocated power-of-two ring (zero allocations, zero
 * locks) and publishes [written] with volatile release semantics; the UI/visualiser thread copies
 * out windows aligned to the interpolated audible cursor (or [audibleLagFrames] fallback) with
 * zero per-frame allocations.
 *
 * @param capacityPow2 Ring buffer length in mono frames; must be a positive power of two.
 * @throws IllegalArgumentException If [capacityPow2] is not a positive power of two.
 */
class SpectrumTap(capacityPow2: Int = 1 shl 17) {
    private val mask = capacityPow2 - 1
    private val ring = FloatArray(capacityPow2)

    @Volatile
    private var written = 0L

    /** Fallback frame lag (`writtenFrames - playbackHeadFrames`) used when [clockAnchor] is `null`. */
    @Volatile
    var audibleLagFrames: Long = 0L

    /** Latest immutable hardware-clock anchor published by [AudioEngine], or `null` before playback. */
    @Volatile
    var clockAnchor: AudibleClockAnchor? = null

    /** Clock source matching [AudibleClockAnchor.anchorRealtimeNs] (overridable for deterministic JVM tests). */
    @Volatile
    var realtimeNanosProvider: () -> Long = System::nanoTime

    @Volatile
    private var lastInterpolatedHead = 0L

    @Volatile
    private var lastAnchorWritten = -1L

    init {
        require(capacityPow2 > 0 && capacityPow2 and mask == 0) { "capacity must be a power of two" }
    }

    /**
     * Atomically publishes a new playback-head timing anchor for 60–120 FPS cursor interpolation.
     *
     * Resets the monotonic interpolation watermark if [writtenFrames] regressed (new track/seek).
     *
     * @param writtenFrames Total frames written to the active `AudioTrack` so far.
     * @param playbackHeadFrames Hardware `AudioTrack.playbackHeadPosition` in frames.
     * @param anchorRealtimeNs Monotonic capture timestamp in nanoseconds.
     * @param sampleRate Active stream sample rate in Hz.
     * @param playing Whether the `AudioTrack` is currently playing (enables forward extrapolation).
     */
    fun publishAnchor(
        writtenFrames: Long,
        playbackHeadFrames: Long,
        anchorRealtimeNs: Long,
        sampleRate: Int,
        playing: Boolean,
    ) {
        val safeWritten = writtenFrames.coerceAtLeast(0L)
        val safeHead = playbackHeadFrames.coerceIn(0L, safeWritten)
        if (safeWritten < lastAnchorWritten) {
            lastInterpolatedHead = safeHead
        }
        lastAnchorWritten = safeWritten
        audibleLagFrames = (safeWritten - safeHead).coerceAtLeast(0L)
        clockAnchor = AudibleClockAnchor(
            writtenFrames = safeWritten,
            playbackHeadFrames = safeHead,
            anchorRealtimeNs = anchorRealtimeNs,
            sampleRate = sampleRate,
            playing = playing,
        )
    }

    /**
     * Down-mixes [count] interleaved normalized float samples to mono (averaging across
     * [channels]), sanitizes non-finite values to `0f`, and appends them to the ring buffer.
     *
     * Must only be called from the single producer (audio worker) thread.
     *
     * @param samples Interleaved float PCM buffer.
     * @param count Number of float samples (frames * channels) to consume.
     * @param channels Interleaved channel count (clamped to `>= 1`).
     */
    fun push(samples: FloatArray, count: Int, channels: Int) {
        val ch = channels.coerceAtLeast(1)
        var w = written
        val m = mask
        val r = ring
        when (ch) {
            2 -> {
                var i = 0
                val limit = count - 1
                while (i < limit) {
                    val s = (samples[i] + samples[i + 1]) * 0.5f
                    r[(w.toInt()) and m] = if (s.isFinite()) s else 0f
                    w++
                    i += 2
                }
            }
            1 -> {
                for (i in 0 until count) {
                    val s = samples[i]
                    r[(w.toInt()) and m] = if (s.isFinite()) s else 0f
                    w++
                }
            }
            else -> {
                val scale = 1f / ch
                var i = 0
                while (i + ch <= count) {
                    var sum = 0f
                    for (c in 0 until ch) sum += samples[i + c]
                    val s = sum * scale
                    r[(w.toInt()) and m] = if (s.isFinite()) s else 0f
                    w++
                    i += ch
                }
            }
        }
        written = w
    }

    /**
     * Single-pass down-mix and append directly from raw little-endian PCM bytes on the bypassed
     * audio fast path (eliminates the redundant two-pass `readSample` + floatScratch copy).
     *
     * Supports unsigned 8-bit (`sampleWidth == 1`, offset-128) and signed 16/24/32-bit
     * little-endian PCM, with unrolled fast paths for mono/stereo 8-bit and 16-bit formats.
     * Must only be called from the single producer thread.
     *
     * @param pcm Source byte buffer containing interleaved little-endian PCM.
     * @param offset Starting byte offset into [pcm].
     * @param byteCount Number of valid PCM bytes starting at [offset].
     * @param sampleWidth Bytes per sample per channel (`1`, `2`, `3`, or `4`).
     * @param channels Interleaved channel count (clamped to `>= 1`).
     */
    fun pushPcmBytes(pcm: ByteArray, offset: Int, byteCount: Int, sampleWidth: Int, channels: Int) {
        val ch = channels.coerceAtLeast(1)
        var w = written
        val m = mask
        val r = ring
        val end = offset + byteCount
        when {
            sampleWidth == 2 && ch == 2 -> {
                var p = offset
                while (p + 4 <= end) {
                    val u0 = (pcm[p].toInt() and 0xFF) or ((pcm[p + 1].toInt() and 0xFF) shl 8)
                    val s0 = if ((u0 and 0x8000) != 0) (u0 or -0x10000) else u0
                    val u1 = (pcm[p + 2].toInt() and 0xFF) or ((pcm[p + 3].toInt() and 0xFF) shl 8)
                    val s1 = if ((u1 and 0x8000) != 0) (u1 or -0x10000) else u1
                    r[(w.toInt()) and m] = (s0 + s1) * INV_65536F
                    w++
                    p += 4
                }
            }
            sampleWidth == 2 && ch == 1 -> {
                var p = offset
                while (p + 2 <= end) {
                    val u0 = (pcm[p].toInt() and 0xFF) or ((pcm[p + 1].toInt() and 0xFF) shl 8)
                    val s0 = if ((u0 and 0x8000) != 0) (u0 or -0x10000) else u0
                    r[(w.toInt()) and m] = s0 * INV_32768F
                    w++
                    p += 2
                }
            }
            sampleWidth == 1 && ch == 2 -> {
                var p = offset
                while (p + 2 <= end) {
                    val s0 = (pcm[p].toInt() and 0xFF) - 128
                    val s1 = (pcm[p + 1].toInt() and 0xFF) - 128
                    r[(w.toInt()) and m] = (s0 + s1) * INV_256F
                    w++
                    p += 2
                }
            }
            sampleWidth == 1 && ch == 1 -> {
                var p = offset
                while (p < end) {
                    r[(w.toInt()) and m] = ((pcm[p].toInt() and 0xFF) - 128) * INV_128F
                    w++
                    p++
                }
            }
            else -> {
                val frameBytes = sampleWidth * ch
                if (frameBytes <= 0) return
                val scale = 1f / ch
                var p = offset
                while (p + frameBytes <= end) {
                    var sum = 0f
                    for (c in 0 until ch) {
                        val sp = p + c * sampleWidth
                        sum += when (sampleWidth) {
                            1 -> ((pcm[sp].toInt() and 0xFF) - 128) * INV_128F
                            2 -> {
                                val u = (pcm[sp].toInt() and 0xFF) or ((pcm[sp + 1].toInt() and 0xFF) shl 8)
                                val s = if ((u and 0x8000) != 0) (u or -0x10000) else u
                                s * INV_32768F
                            }
                            3 -> {
                                val u = (pcm[sp].toInt() and 0xFF) or
                                    ((pcm[sp + 1].toInt() and 0xFF) shl 8) or
                                    ((pcm[sp + 2].toInt() and 0xFF) shl 16)
                                val s = if ((u and 0x800000) != 0) (u or -0x1000000) else u
                                s * INV_8388608F
                            }
                            4 -> {
                                val s = (pcm[sp].toInt() and 0xFF) or
                                    ((pcm[sp + 1].toInt() and 0xFF) shl 8) or
                                    ((pcm[sp + 2].toInt() and 0xFF) shl 16) or
                                    ((pcm[sp + 3].toInt() and 0xFF) shl 24)
                                s * INV_2147483648F
                            }
                            else -> 0f
                        }
                    }
                    r[(w.toInt()) and m] = sum * scale
                    w++
                    p += frameBytes
                }
            }
        }
        written = w
    }

    /** Resets write/clock counters and clears the active [clockAnchor] without reallocating the ring. */
    fun clear() {
        written = 0L
        audibleLagFrames = 0L
        clockAnchor = null
        lastInterpolatedHead = 0L
        lastAnchorWritten = -1L
    }

    /** Copies [count] frames from the circular ring starting at [startFrame] into [dst] at [dstOffset], handling wrap-around in at most two `System.arraycopy` calls. */
    private fun copyRingSlice(startFrame: Long, count: Int, dst: FloatArray, dstOffset: Int) {
        if (count <= 0) return
        val srcIdx = (startFrame and mask.toLong()).toInt()
        val first = minOf(count, ring.size - srcIdx)
        System.arraycopy(ring, srcIdx, dst, dstOffset, first)
        val remaining = count - first
        if (remaining > 0) {
            System.arraycopy(ring, 0, dst, dstOffset + first, remaining)
        }
    }

    /**
     * Copies the most recent `dst.size` mono frames from the ring into [dst].
     *
     * @param dst Destination sample buffer.
     * @return `true` if at least `dst.size` frames were available and copied, `false` otherwise.
     */
    fun copyLatest(dst: FloatArray): Boolean {
        val end = written
        if (end < dst.size) return false
        copyRingSlice(end - dst.size, dst.size, dst, 0)
        return true
    }

    /**
     * Copies a window of `dst.size` samples aligned to the interpolated audible playback cursor
     * (centered `[audibleNow - size/2, audibleNow + size/2)` when a [clockAnchor] is present, or
     * trailing `[audibleEnd - size, audibleEnd)` via [audibleLagFrames] in legacy fallback mode),
     * zero-padding leading samples near the start of a stream. Zero per-frame allocations.
     *
     * @param dst Destination sample window filled in place.
     * @return Resolved audible cursor frame (`<= 0L` if no audio has been written yet).
     */
    fun copyAtAudibleCursor(dst: FloatArray): Long {
        val w = written
        if (w <= 0L) return 0L
        val anchor = clockAnchor
        if (anchor != null) {
            val estimatedHead = resolveInterpolatedHead(anchor)
            val maxLag = (ring.size - dst.size).coerceAtLeast(0).toLong()
            val lag = (anchor.writtenFrames - estimatedHead).coerceIn(0L, maxLag)
            val audibleCenter = (w - lag).coerceAtLeast(0L)
            if (audibleCenter <= 0L) return 0L

            val half = dst.size / 2
            var windowStart = audibleCenter - half.toLong()
            val maxStart = (w - dst.size.toLong()).coerceAtLeast(0L)
            if (windowStart > maxStart) windowStart = maxStart
            val minStart = (w - ring.size.toLong()).coerceAtLeast(0L)
            if (windowStart < minStart) windowStart = minStart

            val windowEnd = (windowStart + dst.size.toLong()).coerceAtMost(w)
            if (windowStart >= 0L) {
                val available = (windowEnd - windowStart).toInt().coerceAtLeast(0)
                if (available < dst.size) {
                    val pad = dst.size - available
                    dst.fill(0f, 0, pad)
                    copyRingSlice(windowStart, available, dst, pad)
                } else {
                    copyRingSlice(windowStart, dst.size, dst, 0)
                }
            } else {
                val available = windowEnd.toInt().coerceIn(0, dst.size)
                val pad = dst.size - available
                dst.fill(0f, 0, pad)
                if (available > 0) {
                    copyRingSlice(0L, available, dst, pad)
                }
            }
            return audibleCenter
        }

        val maxLag = (ring.size - dst.size).coerceAtLeast(0).toLong()
        val lag = audibleLagFrames.coerceIn(0L, maxLag)
        val audibleEnd = (w - lag).coerceAtLeast(0L)
        if (audibleEnd <= 0L) return 0L
        if (audibleEnd >= dst.size.toLong()) {
            copyRingSlice(audibleEnd - dst.size.toLong(), dst.size, dst, 0)
        } else {
            val available = audibleEnd.toInt()
            val pad = dst.size - available
            dst.fill(0f, 0, pad)
            copyRingSlice(0L, available, dst, pad)
        }
        return audibleEnd
    }

    /**
     * Extrapolates the current hardware playback head from [anchor] using [realtimeNanosProvider],
     * splitting seconds and remainder nanoseconds to prevent 64-bit overflow at high sample rates.
     *
     * Clamps the estimate to `[anchor.playbackHeadFrames, anchor.writtenFrames]` and preserves
     * monotonicity against [lastInterpolatedHead] while playing so visualiser bars never jitter
     * backwards between AudioTrack head updates.
     *
     * @param anchor Latest published playback clock anchor.
     * @return Interpolated playback head position in frames.
     */
    internal fun resolveInterpolatedHead(anchor: AudibleClockAnchor): Long {
        val rawHead = if (anchor.playing && anchor.sampleRate > 0) {
            val elapsedNs = (realtimeNanosProvider() - anchor.anchorRealtimeNs).coerceAtLeast(0L)
            val secs = elapsedNs / NANOS_PER_SEC
            val remNs = elapsedNs - secs * NANOS_PER_SEC
            val sr = anchor.sampleRate.toLong()
            val deltaFrames = secs * sr + (remNs * sr) / NANOS_PER_SEC
            (anchor.playbackHeadFrames + deltaFrames)
                .coerceIn(anchor.playbackHeadFrames, anchor.writtenFrames)
        } else {
            anchor.playbackHeadFrames.coerceIn(0L, anchor.writtenFrames)
        }
        val prev = lastInterpolatedHead
        val monotonic = if (anchor.playing && prev >= anchor.playbackHeadFrames && prev <= anchor.writtenFrames) {
            maxOf(prev, rawHead)
        } else {
            rawHead
        }
        lastInterpolatedHead = monotonic
        return monotonic
    }

    companion object {
        private const val NANOS_PER_SEC = 1_000_000_000L
        private const val INV_128F = 1.0f / 128.0f
        private const val INV_256F = 1.0f / 256.0f
        private const val INV_32768F = 1.0f / 32768.0f
        private const val INV_65536F = 1.0f / 65536.0f
        private const val INV_8388608F = 1.0f / 8388608.0f
        private const val INV_2147483648F = 1.0f / 2147483648.0f
    }
}

/**
 * Hann-windowed radix-2 FFT analyser that collapses mono audio from [tap] into [BANDS]
 * logarithmically spaced (`40 Hz`–`16 kHz`), dBFS-scaled, exponentially smoothed bar levels.
 *
 * Pre-allocates all FFT and band buffers once so [update] runs allocation-free at 60–120 FPS.
 *
 * @param tap Lock-free mono sample ring feeding time-domain windows.
 */
class SpectrumAnalyzer(private val tap: SpectrumTap) {
    private val samples = FloatArray(FFT_SIZE)
    private val re = FloatArray(FFT_SIZE)
    private val im = FloatArray(FFT_SIZE)
    private val smoothed = FloatArray(BANDS)
    private val targetLevels = FloatArray(BANDS)
    private val bandLo = IntArray(BANDS)
    private val bandHi = IntArray(BANDS)
    private val bandValid = BooleanArray(BANDS)
    private var cachedSampleRate = -1
    private var lastAnalyzedCursor = -1L

    /**
     * Recomputes inclusive FFT bin ranges `[bandLo[b], bandHi[b]]` for [BANDS] log-spaced bands
     * whenever [sampleRate] changes, marking bands whose lower edge meets or exceeds Nyquist as
     * invalid (`0f` output).
     */
    private fun ensureBandBins(sampleRate: Int) {
        if (sampleRate == cachedSampleRate) return
        cachedSampleRate = sampleRate
        val nyquist = sampleRate / 2.0
        val binWidth = sampleRate.toDouble() / FFT_SIZE
        val maxBin = FFT_SIZE / 2 - 1
        for (band in 0 until BANDS) {
            if (sampleRate > 0 && EDGES[band] < nyquist) {
                val lo = (EDGES[band] / binWidth).toInt().coerceIn(1, maxBin)
                val hi = (EDGES[band + 1] / binWidth).toInt().coerceIn(lo, maxBin)
                bandLo[band] = lo
                bandHi[band] = hi
                bandValid[band] = true
            } else {
                bandValid[band] = false
            }
        }
    }

    /**
     * Advances the spectrum analyser by [dtSeconds] and writes [BANDS] smoothed bar heights in
     * `[0f, 1f]` into [out].
     *
     * Skips redundant FFT work when the audible cursor has not moved since the previous call, and
     * applies frame-rate-independent exponential attack/release smoothing (`1 - exp(-dt / tau)`).
     * When not [playing], targets drop to `0f` so bars decay smoothly to floor. Synchronized to
     * guard internal scratch buffers if invoked across UI/render threads.
     *
     * @param sampleRate Active stream sample rate in Hz.
     * @param dtSeconds Elapsed frame delta in seconds (clamped to `[0.001f, 0.25f]`).
     * @param playing Whether playback is actively running.
     * @param out Destination array of at least [BANDS] floats populated in place.
     */
    @Synchronized
    fun update(sampleRate: Int, dtSeconds: Float, playing: Boolean, out: FloatArray) {
        ensureBandBins(sampleRate)
        if (playing && sampleRate > 0) {
            val cursor = tap.copyAtAudibleCursor(samples)
            if (cursor > 0L) {
                if (cursor != lastAnalyzedCursor) {
                    analyze()
                    lastAnalyzedCursor = cursor
                }
            } else {
                targetLevels.fill(0f)
                lastAnalyzedCursor = -1L
            }
        } else {
            targetLevels.fill(0f)
            lastAnalyzedCursor = -1L
        }
        val dt = dtSeconds.coerceIn(0.001f, 0.25f)
        val attack = 1f - exp(-dt / ATTACK_SECONDS)
        val release = 1f - exp(-dt / RELEASE_SECONDS)
        for (band in 0 until BANDS) {
            val level = targetLevels[band]
            val current = smoothed[band]
            val coefficient = if (level > current) attack else release
            val next = current + coefficient * (level - current)
            smoothed[band] = next
            out[band] = next
        }
    }

    /** Zeroes all smoothed and target bar levels and invalidates the last analyzed cursor. */
    fun reset() {
        smoothed.fill(0f)
        targetLevels.fill(0f)
        lastAnalyzedCursor = -1L
    }

    /**
     * Applies a fused bit-reversal permutation and Hann window to [samples], runs the in-place
     * radix-2 [fft], and maps each band's peak bin power to a normalized `[0f, 1f]` target level
     * over `[FLOOR_DB, 0 dBFS]` using `10 * log10(peakPower * SCALE_SQ)` (avoiding `sqrt`).
     */
    private fun analyze() {
        // Fused bit-reversal + Hann windowing in one pass (no post-load swap loop).
        val s = samples
        val r = re
        val imag = im
        val rev = BIT_REV
        val win = WINDOW
        for (i in 0 until FFT_SIZE) {
            val src = rev[i]
            r[i] = s[src] * win[src]
            imag[i] = 0f
        }
        fft()
        // Peak power per band with zero sqrt() calls: 10 * log10(peakPower * SCALE_SQ) == 20 * log10(peakMag * SCALE).
        for (band in 0 until BANDS) {
            if (!bandValid[band]) {
                targetLevels[band] = 0f
                continue
            }
            var peakPower = 0f
            val lo = bandLo[band]
            val hi = bandHi[band]
            for (bin in lo..hi) {
                val rb = r[bin]
                val ib = imag[bin]
                val power = rb * rb + ib * ib
                if (power > peakPower) peakPower = power
            }
            val db = if (peakPower > 1e-18f) 10f * log10(peakPower * SCALE_SQ) else FLOOR_DB
            targetLevels[band] = ((db - FLOOR_DB) * INV_NEG_FLOOR_DB).coerceIn(0f, 1f)
        }
    }

    /**
     * In-place iterative Cooley-Tukey decimation-in-time radix-2 FFT over bit-reversed `re`/`im`
     * arrays of length [FFT_SIZE].
     *
     * Stage 1 (`size = 2`) is multiplication-free, Stage 2 (`size = 4`) specializes the `(1, 0)`
     * and `(0, -1)` twiddles, and Stages 3..`log2(FFT_SIZE)` consume contiguous per-stage
     * precomputed cosine/sine tables (`STAGE_COS`, `STAGE_SIN`).
     */
    private fun fft() {
        val r = re
        val imag = im
        // Stage 1 (size = 2): multiplication-free.
        var i = 0
        while (i < FFT_SIZE) {
            val r0 = r[i]
            val r1 = r[i + 1]
            r[i] = r0 + r1
            r[i + 1] = r0 - r1
            i += 2
        }
        // Stage 2 (size = 4): twiddles are (1, 0) and (0, -1).
        i = 0
        while (i < FFT_SIZE) {
            val r0 = r[i]; val i0 = imag[i]
            val r1 = r[i + 1]; val i1 = imag[i + 1]
            val r2 = r[i + 2]; val i2 = imag[i + 2]
            val r3 = r[i + 3]; val i3 = imag[i + 3]

            r[i] = r0 + r2; imag[i] = i0 + i2
            r[i + 2] = r0 - r2; imag[i + 2] = i0 - i2
            val xr = i3
            val xi = -r3
            r[i + 1] = r1 + xr; imag[i + 1] = i1 + xi
            r[i + 3] = r1 - xr; imag[i + 3] = i1 - xi
            i += 4
        }
        // Stages 3..log2(FFT_SIZE) (size = 8..2048): contiguous unit-stride twiddle arrays.
        var stageIdx = 0
        var size = 8
        while (size <= FFT_SIZE) {
            val half = size shr 1
            val sCos = STAGE_COS[stageIdx]
            val sSin = STAGE_SIN[stageIdx]
            var start = 0
            while (start < FFT_SIZE) {
                for (j in 0 until half) {
                    val idx0 = start + j
                    val idx1 = idx0 + half
                    val wr = sCos[j]
                    val wi = sSin[j]
                    val r1 = r[idx1]
                    val i1 = imag[idx1]
                    val xr = r1 * wr - i1 * wi
                    val xi = r1 * wi + i1 * wr
                    val r0 = r[idx0]
                    val i0 = imag[idx0]
                    r[idx1] = r0 - xr
                    imag[idx1] = i0 - xi
                    r[idx0] = r0 + xr
                    imag[idx0] = i0 + xi
                }
                start += size
            }
            size = size shl 1
            stageIdx++
        }
    }

    companion object {
        /** Number of logarithmically spaced visualiser bands (`40 Hz` to `16 kHz`). */
        const val BANDS = 15

        /** Radix-2 FFT window size in mono samples (`2048`). */
        const val FFT_SIZE = 2048

        /** Noise-floor cutoff in dBFS mapped to bar height `0f` (`-64 dBFS`). */
        const val FLOOR_DB = -64f
        private const val INV_NEG_FLOOR_DB = 1f / -FLOOR_DB
        // Amplitude normalisation: a full-scale sine reads 0 dBFS (Hann coherent gain is 0.5).
        private const val SCALE = 4f / FFT_SIZE
        private const val SCALE_SQ = SCALE * SCALE
        private const val MIN_HZ = 40.0
        private const val MAX_HZ = 16000.0

        /** Exponential rise time constant in seconds for upward bar ballistics (`22 ms`). */
        const val ATTACK_SECONDS = 0.022f

        /** Exponential decay time constant in seconds for downward bar ballistics (`75 ms`). */
        const val RELEASE_SECONDS = 0.075f

        private val WINDOW = FloatArray(FFT_SIZE) {
            (0.5 - 0.5 * cos(2.0 * PI * it / (FFT_SIZE - 1))).toFloat()
        }
        private val EDGES = DoubleArray(BANDS + 1) {
            MIN_HZ * (MAX_HZ / MIN_HZ).pow(it.toDouble() / BANDS)
        }
        private val BIT_REV = IntArray(FFT_SIZE).also { table ->
            val bits = Integer.numberOfTrailingZeros(FFT_SIZE)
            for (i in 0 until FFT_SIZE) {
                var x = i
                var r = 0
                for (b in 0 until bits) {
                    r = (r shl 1) or (x and 1)
                    x = x ushr 1
                }
                table[i] = r
            }
        }
        private val STAGE_COS: Array<FloatArray>
        private val STAGE_SIN: Array<FloatArray>

        init {
            val stages = Integer.numberOfTrailingZeros(FFT_SIZE) - 2 // sizes 8..FFT_SIZE
            val cosArr = Array(stages) { FloatArray(0) }
            val sinArr = Array(stages) { FloatArray(0) }
            var size = 8
            for (s in 0 until stages) {
                val half = size shr 1
                cosArr[s] = FloatArray(half) { j -> cos(2.0 * PI * j / size).toFloat() }
                sinArr[s] = FloatArray(half) { j -> -sin(2.0 * PI * j / size).toFloat() }
                size = size shl 1
            }
            STAGE_COS = cosArr
            STAGE_SIN = sinArr
        }
    }
}
