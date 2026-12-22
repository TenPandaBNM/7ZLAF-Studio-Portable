package com.github.tenpandabnm.zlafplayer.prefs

import android.content.Context
import com.github.tenpandabnm.zlafplayer.player.EqPreset
import com.github.tenpandabnm.zlafplayer.player.EqBands
import com.github.tenpandabnm.zlafplayer.player.ReplayGainMode
import com.github.tenpandabnm.zlafplayer.queue.LoopMode
import com.github.tenpandabnm.zlafplayer.ui.AndroidDesignScheme
import com.github.tenpandabnm.zlafplayer.ui.AndroidThemeMode

/** SharedPreferences-backed playback, DSP, appearance, and privacy settings. */
class PlayerPreferences(context: Context) {
    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
    private val appearance = context.getSharedPreferences("appearance", Context.MODE_PRIVATE)

    var expressive: Boolean
        get() = appearance.getBoolean("expressive", true)
        set(value) = appearance.edit().putBoolean("expressive", value).apply()

    var designScheme: AndroidDesignScheme
        get() {
            val saved = appearance.getString(KEY_DESIGN_SCHEME, null)
            if (saved != null) return AndroidDesignScheme.fromName(saved)
            // Seamless migration if the user previously opted out of Expressive UI explicitly.
            if (appearance.contains("expressive") && !appearance.getBoolean("expressive", true)) {
                return AndroidDesignScheme.ANDROID_12_MATERIAL_3_CLASSIC
            }
            return AndroidDesignScheme.AUTO
        }
        set(value) {
            appearance.edit()
                .putString(KEY_DESIGN_SCHEME, value.name)
                .putBoolean(
                    "expressive",
                    value == AndroidDesignScheme.AUTO || value == AndroidDesignScheme.ANDROID_16_EXPRESSIVE,
                )
                .apply()
        }

    var themeMode: AndroidThemeMode
        get() {
            val saved = appearance.getString(KEY_THEME_MODE, null)
            if (saved != null) return AndroidThemeMode.fromName(saved)
            if (appearance.contains("expressive") && !appearance.getBoolean("expressive", true)) {
                return AndroidThemeMode.DARK
            }
            return AndroidThemeMode.SYSTEM
        }
        set(value) {
            appearance.edit().putString(KEY_THEME_MODE, value.name).apply()
        }

    var developerOptionsUnlocked: Boolean
        get() = appearance.getBoolean(KEY_DEV_OPTIONS_UNLOCKED, false)
        set(value) = appearance.edit().putBoolean(KEY_DEV_OPTIONS_UNLOCKED, value).apply()

    var oledBlackEnabled: Boolean
        get() = appearance.getBoolean(KEY_OLED_BLACK, false)
        set(value) = appearance.edit().putBoolean(KEY_OLED_BLACK, value).apply()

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

    var replayGainMode: ReplayGainMode
        get() = ReplayGainMode.fromName(prefs.getString(KEY_REPLAYGAIN_MODE, ReplayGainMode.OFF.name))
        set(value) = prefs.edit().putString(KEY_REPLAYGAIN_MODE, value.name).apply()

    var replayGainPreventClipping: Boolean
        get() = prefs.getBoolean(KEY_REPLAYGAIN_PREVENT_CLIPPING, true)
        set(value) = prefs.edit().putBoolean(KEY_REPLAYGAIN_PREVENT_CLIPPING, value).apply()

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
        private const val KEY_REPLAYGAIN_MODE = "replaygain_mode"
        private const val KEY_REPLAYGAIN_PREVENT_CLIPPING = "replaygain_prevent_clipping"
        private const val KEY_DESIGN_SCHEME = "design_scheme"
        private const val KEY_THEME_MODE = "theme_mode"
        private const val KEY_DEV_OPTIONS_UNLOCKED = "developer_options_unlocked"
        private const val KEY_OLED_BLACK = "oled_black_enabled"
    }
}