package com.github.tenpandabnm.zlafplayer.player

import kotlin.math.abs
import kotlin.math.pow

/**
 * ReplayGain 2.0 playback loudness normalization mode.
 *
 * @property label Human-readable mode name shown in player settings.
 */
enum class ReplayGainMode(val label: String) {
    /** Disable ReplayGain normalization (unity gain). */
    OFF("Off"),

    /** Prefer album gain during sequential same-album playback and track gain otherwise. */
    AUTO("Auto"),

    /** Always prefer per-track ReplayGain tags, falling back to album tags if absent. */
    TRACK("Track"),

    /** Always prefer album ReplayGain tags, falling back to track tags if absent. */
    ALBUM("Album");

    companion object {
        /**
         * Resolves a persisted enum [name] to a [ReplayGainMode], defaulting to [OFF] if unknown
         * or `null`.
         */
        fun fromName(name: String?): ReplayGainMode =
            entries.firstOrNull { it.name == name } ?: OFF
    }
}

/** ReplayGain 2.0 gain selection, dB-to-linear conversion, and peak-limiting DSP helper. */
object ReplayGain {
    /** Upper safety clamp on positive ReplayGain boost (`+15.0 dB`). */
    const val MAX_BOOST_DB = 15.0

    /** Lower safety clamp on ReplayGain attenuation (`-30.0 dB`). */
    const val MAX_ATTENUATION_DB = -30.0
    private const val UNITY_EPSILON = 1e-5f

    /**
     * Selects the effective `(gainDb, peak)` pair for a track given [mode] and whether the player
     * is playing sequentially inside the same album container ([useAlbumGainWhenAuto]).
     *
     * Non-finite gains are ignored and cause fallback to the alternate tag pair; non-finite or
     * non-positive peak values are normalized to `null`.
     *
     * @param mode Active [ReplayGainMode].
     * @param useAlbumGainWhenAuto Whether [ReplayGainMode.AUTO] should prefer album gain over track gain.
     * @param trackGainDb Per-track ReplayGain adjustment in dB, or `null`.
     * @param trackPeak Per-track linear sample peak (`> 0.0`, where `1.0` is 0 dBFS), or `null`.
     * @param albumGainDb Album-wide ReplayGain adjustment in dB, or `null`.
     * @param albumPeak Album-wide linear sample peak (`> 0.0`), or `null`.
     * @return Selected `(gainDb, optionalPeak)` pair, or `null` when [mode] is [ReplayGainMode.OFF]
     * or no finite gain tags are present.
     */
    fun selectGain(
        mode: ReplayGainMode,
        useAlbumGainWhenAuto: Boolean,
        trackGainDb: Double?,
        trackPeak: Double?,
        albumGainDb: Double?,
        albumPeak: Double?,
    ): Pair<Double, Double?>? = when (mode) {
        ReplayGainMode.OFF -> null
        ReplayGainMode.TRACK -> trackGainDb?.takeIf { it.isFinite() }?.let { it to trackPeak?.takeIf { p -> p.isFinite() && p > 0.0 } }
            ?: albumGainDb?.takeIf { it.isFinite() }?.let { it to albumPeak?.takeIf { p -> p.isFinite() && p > 0.0 } }
        ReplayGainMode.ALBUM -> albumGainDb?.takeIf { it.isFinite() }?.let { it to albumPeak?.takeIf { p -> p.isFinite() && p > 0.0 } }
            ?: trackGainDb?.takeIf { it.isFinite() }?.let { it to trackPeak?.takeIf { p -> p.isFinite() && p > 0.0 } }
        ReplayGainMode.AUTO -> {
            if (useAlbumGainWhenAuto) {
                albumGainDb?.takeIf { it.isFinite() }?.let { it to albumPeak?.takeIf { p -> p.isFinite() && p > 0.0 } }
                    ?: trackGainDb?.takeIf { it.isFinite() }?.let { it to trackPeak?.takeIf { p -> p.isFinite() && p > 0.0 } }
            } else {
                trackGainDb?.takeIf { it.isFinite() }?.let { it to trackPeak?.takeIf { p -> p.isFinite() && p > 0.0 } }
                    ?: albumGainDb?.takeIf { it.isFinite() }?.let { it to albumPeak?.takeIf { p -> p.isFinite() && p > 0.0 } }
            }
        }
    }

    /**
     * Converts [gainDb] to a linear amplitude multiplier (`10^(gainDb / 20)`), clamped to
     * `[MAX_ATTENUATION_DB, MAX_BOOST_DB]`, with optional peak-based clip prevention capping the
     * multiplier at `ceiling / peak`.
     *
     * @param gainDb ReplayGain adjustment in dB; `null` or non-finite returns `1.0f`.
     * @param peak Optional linear peak amplitude (`> 0.0`) from ReplayGain metadata.
     * @param preventClipping If `true` and [peak] is valid, caps gain so `peak * linear <= ceiling`.
     * @param ceiling Maximum allowed post-gain peak in linear full-scale units (clamped to `[0.1, 1.0]`).
     * @return Positive finite linear gain multiplier, or `1.0f` if input is invalid.
     */
    fun computeLinearGain(
        gainDb: Double?,
        peak: Double? = null,
        preventClipping: Boolean = true,
        ceiling: Double = 1.0,
    ): Float {
        if (gainDb == null || !gainDb.isFinite()) return 1.0f
        val clampedDb = gainDb.coerceIn(MAX_ATTENUATION_DB, MAX_BOOST_DB)
        var linear = 10.0.pow(clampedDb / 20.0)
        if (preventClipping && peak != null && peak.isFinite() && peak > 0.0) {
            val maxAllowed = ceiling.coerceIn(0.1, 1.0) / peak
            if (linear > maxAllowed) {
                linear = maxAllowed
            }
        }
        if (!linear.isFinite() || linear <= 0.0) return 1.0f
        return linear.toFloat()
    }

    /**
     * Returns `true` when [linearGain] is non-finite or within `1e-5` of `1.0f`, allowing callers
     * to take the bit-exact DSP bypass path.
     */
    fun isUnity(linearGain: Float): Boolean = !linearGain.isFinite() || abs(linearGain - 1.0f) <= UNITY_EPSILON

    /**
     * Scales [sampleCount] float samples in [buffer] in place by [linearGain].
     *
     * No-ops when [isUnity] is `true`. Uses direct multiplication for attenuation (`<= 1.0f`),
     * routes boosts (`> 1.0f`) through [RbjPeakingEqualizer.softClip] above `0.95 FS`, and replaces
     * non-finite input samples with `0f`.
     *
     * @param buffer Interleaved normalized PCM float buffer modified in place.
     * @param sampleCount Number of float samples to process, clamped to `buffer.size`.
     * @param linearGain Linear amplitude multiplier from [computeLinearGain].
     */
    fun applyInPlace(buffer: FloatArray, sampleCount: Int, linearGain: Float) {
        if (isUnity(linearGain)) return
        val end = minOf(sampleCount, buffer.size)
        if (linearGain <= 1.0f) {
            for (i in 0 until end) {
                val v = buffer[i]
                buffer[i] = if (v.isFinite()) v * linearGain else 0f
            }
        } else {
            for (i in 0 until end) {
                val v = buffer[i]
                buffer[i] = if (v.isFinite()) RbjPeakingEqualizer.softClip(v * linearGain) else 0f
            }
        }
    }
}
