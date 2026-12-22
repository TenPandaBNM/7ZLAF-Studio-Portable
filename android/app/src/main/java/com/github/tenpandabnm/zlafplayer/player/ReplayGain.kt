package com.github.tenpandabnm.zlafplayer.player

import kotlin.math.abs
import kotlin.math.pow

/** ReplayGain 2.0 playback normalization mode. */
enum class ReplayGainMode(val label: String) {
    OFF("Off"),
    AUTO("Auto"),
    TRACK("Track"),
    ALBUM("Album");

    companion object {
        fun fromName(name: String?): ReplayGainMode =
            entries.firstOrNull { it.name == name } ?: OFF
    }
}

/** ReplayGain 2.0 gain calculation and peak-limiting DSP helper. */
object ReplayGain {
    const val MAX_BOOST_DB = 15.0
    const val MAX_ATTENUATION_DB = -30.0
    private const val UNITY_EPSILON = 1e-5f

    /**
     * Selects the `(gainDb, peak)` pair for a track given [mode] and whether the player is
     * playing sequentially inside the same album container ([useAlbumGainWhenAuto]).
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
     * Computes linear ReplayGain multiplier with optional peak-based clip prevention.
     * Returns `1.0f` when [gainDb] is null/non-finite.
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

    /** True when [linearGain] differs negligibly from unity (enables bit-exact bypass). */
    fun isUnity(linearGain: Float): Boolean = !linearGain.isFinite() || abs(linearGain - 1.0f) <= UNITY_EPSILON

    /** Applies [linearGain] in place with soft peak limiting above 0.95 FS when needed. */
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
