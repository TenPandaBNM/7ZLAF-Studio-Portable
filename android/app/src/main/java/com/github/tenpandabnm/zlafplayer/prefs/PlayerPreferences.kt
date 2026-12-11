package com.github.tenpandabnm.zlafplayer.prefs

import android.content.Context
import com.github.tenpandabnm.zlafplayer.player.EqPreset
import com.github.tenpandabnm.zlafplayer.player.EqBands
import com.github.tenpandabnm.zlafplayer.queue.LoopMode

/** SharedPreferences-backed playback, DSP, appearance, and privacy settings. */
class PlayerPreferences(context: Context) {
    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
    private val appearance = context.getSharedPreferences("appearance", Context.MODE_PRIVATE)

    var expressive: Boolean
        get() = appearance.getBoolean("expressive", true)
        set(value) = appearance.edit().putBoolean("expressive", value).apply()

    var spectrumEnabled: Boolean
        get() = prefs.getBoolean(KEY_SPECTRUM, true)
        set(value) = prefs.edit().putBoolean(KEY_SPECTRUM, value).apply()

    var loopMode: LoopMode
        get() = LoopMode.fromName(prefs.getString(KEY_LOOP, LoopMode.OFF.name))
        set(value) = prefs.edit().putString(KEY_LOOP, value.name).apply()

    var shuffle: Boolean
        get() = prefs.getBoolean(KEY_SHUFFLE, false)
        set(value) = prefs.edit().putBoolean(KEY_SHUFFLE, value).apply()

    var volume: Float
        get() = prefs.getFloat(KEY_VOLUME, 1f).coerceIn(0f, 1f)
        set(value) = prefs.edit().putFloat(KEY_VOLUME, value.coerceIn(0f, 1f)).apply()

    var muted: Boolean
        get() = prefs.getBoolean(KEY_MUTED, false)
        set(value) = prefs.edit().putBoolean(KEY_MUTED, value).apply()

    var eqEnabled: Boolean
        get() = prefs.getBoolean(KEY_EQ_ENABLED, false)
        set(value) = prefs.edit().putBoolean(KEY_EQ_ENABLED, value).apply()

    var eqPreset: EqPreset
        get() = EqPreset.fromName(prefs.getString(KEY_EQ_PRESET, EqPreset.FLAT.name))
        set(value) = prefs.edit().putString(KEY_EQ_PRESET, value.name).apply()

    var onlineLookupEnabled: Boolean
        get() = prefs.getBoolean(KEY_ONLINE_LOOKUP, false)
        set(value) = prefs.edit().putBoolean(KEY_ONLINE_LOOKUP, value).apply()

    fun readEqGains(): FloatArray {
        val raw = prefs.getString(KEY_EQ_GAINS, null) ?: return EqPreset.FLAT.gains() ?: EqBands.flat()
        return EqBands.clamp(raw.split(',').map { it.toFloatOrNull() ?: 0f }.toFloatArray())
    }

    fun writeEqGains(gains: FloatArray) {
        prefs.edit().putString(KEY_EQ_GAINS, EqBands.clamp(gains).joinToString(",")).apply()
    }

    fun effectiveEqGains(): FloatArray =
        when (val preset = eqPreset) {
            EqPreset.CUSTOM -> readEqGains()
            else -> preset.gains() ?: EqBands.flat()
        }

    companion object {
        private const val PREFS_NAME = "zlaf_player"
        private const val KEY_SPECTRUM = "spectrum_enabled"
        private const val KEY_LOOP = "loop_mode"
        private const val KEY_SHUFFLE = "shuffle"
        private const val KEY_VOLUME = "volume"
        private const val KEY_MUTED = "muted"
        private const val KEY_EQ_ENABLED = "eq_enabled"
        private const val KEY_EQ_PRESET = "eq_preset"
        private const val KEY_EQ_GAINS = "eq_gains"
        private const val KEY_ONLINE_LOOKUP = "online_lookup"
    }
}