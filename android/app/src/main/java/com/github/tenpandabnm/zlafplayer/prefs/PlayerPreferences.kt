package com.github.tenpandabnm.zlafplayer.prefs

import android.content.Context
import com.github.tenpandabnm.zlafplayer.player.EqPreset
import com.github.tenpandabnm.zlafplayer.player.EqBands
import com.github.tenpandabnm.zlafplayer.player.ReplayGainMode
import com.github.tenpandabnm.zlafplayer.queue.LoopMode
import com.github.tenpandabnm.zlafplayer.ui.AndroidDesignScheme
import com.github.tenpandabnm.zlafplayer.ui.AndroidThemeMode

/** User preference for which decoder backend handles standard (non-7ZLAF) audio formats. */
enum class StandardDecoderPreference(val label: String) {
    AUTO("Auto"),
    PREFER_OS_INPROC("Prefer OS In-Process"),
    PREFER_SYMPHONIA("Prefer Symphonia"),
    FORCE_PLATFORM_MEDIACODEC("Force Platform MediaCodec");

    companion object {
        fun fromName(name: String?): StandardDecoderPreference =
            entries.firstOrNull { it.name == name } ?: AUTO
    }
}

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

    var blurredArtBackground: Boolean
        get() = appearance.getBoolean(KEY_BLURRED_ART_BG, false)
        set(value) = appearance.edit().putBoolean(KEY_BLURRED_ART_BG, value).apply()

    var artBlurRadiusPx: Int
        get() = appearance.getInt(KEY_ART_BLUR_RADIUS, 16).coerceIn(4, 24)
        set(value) = appearance.edit().putInt(KEY_ART_BLUR_RADIUS, value.coerceIn(4, 24)).apply()

    var visualizerArtColors: Boolean
        get() = appearance.getBoolean(KEY_VISUALIZER_ART_COLORS, false)
        set(value) = appearance.edit().putBoolean(KEY_VISUALIZER_ART_COLORS, value).apply()

    var uiScalePercent: Int
        get() = appearance.getInt(KEY_UI_SCALE_PERCENT, 100).coerceIn(85, 130)
        set(value) = appearance.edit().putInt(KEY_UI_SCALE_PERCENT, value.coerceIn(85, 130)).apply()

    var dspBypassEnabled: Boolean
        get() = prefs.getBoolean(KEY_DSP_BYPASS, false)
        set(value) = prefs.edit().putBoolean(KEY_DSP_BYPASS, value).apply()

    var verifyV6ChunkCrcs: Boolean
        get() = prefs.getBoolean(KEY_VERIFY_V6_CRCS, true)
        set(value) = prefs.edit().putBoolean(KEY_VERIFY_V6_CRCS, value).apply()

    var verboseDiagnostics: Boolean
        get() = prefs.getBoolean(KEY_VERBOSE_DIAGNOSTICS, false)
        set(value) = prefs.edit().putBoolean(KEY_VERBOSE_DIAGNOSTICS, value).apply()

    fun resetExperimentalControls(resetOled: Boolean = false) {
        blurredArtBackground = false
        artBlurRadiusPx = 16
        visualizerArtColors = false
        uiScalePercent = 100
        dspBypassEnabled = false
        verifyV6ChunkCrcs = true
        verboseDiagnostics = false
        if (resetOled) oledBlackEnabled = false
    }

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

    var standardDecoderPreference: StandardDecoderPreference
        get() = StandardDecoderPreference.fromName(
            prefs.getString(KEY_STANDARD_DECODER_PREFERENCE, StandardDecoderPreference.AUTO.name),
        )
        set(value) = prefs.edit().putString(KEY_STANDARD_DECODER_PREFERENCE, value.name).apply()

    var lastActiveDecoderBackend: String?
        get() = prefs.getString(KEY_LAST_ACTIVE_DECODER_BACKEND, null)
        set(value) {
            val editor = prefs.edit()
            if (value.isNullOrBlank()) {
                editor.remove(KEY_LAST_ACTIVE_DECODER_BACKEND)
            } else {
                editor.putString(KEY_LAST_ACTIVE_DECODER_BACKEND, value.trim())
            }
            editor.apply()
        }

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
        private const val KEY_BLURRED_ART_BG = "blurred_art_background"
        private const val KEY_ART_BLUR_RADIUS = "art_blur_radius_px"
        private const val KEY_VISUALIZER_ART_COLORS = "visualizer_art_colors"
        private const val KEY_UI_SCALE_PERCENT = "ui_scale_percent"
        private const val KEY_DSP_BYPASS = "dsp_bypass_enabled"
        private const val KEY_VERIFY_V6_CRCS = "verify_v6_chunk_crcs"
        private const val KEY_VERBOSE_DIAGNOSTICS = "verbose_diagnostics"
        private const val KEY_STANDARD_DECODER_PREFERENCE = "standard_decoder_preference"
        private const val KEY_LAST_ACTIVE_DECODER_BACKEND = "last_active_decoder_backend"
    }
}