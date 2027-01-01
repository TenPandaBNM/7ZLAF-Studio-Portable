package com.github.tenpandabnm.zlafplayer.decoder

import android.media.AudioFormat
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Build
import java.util.Locale

/**
 * Pure JVM-testable snapshot of a [MediaCodecInfo] entry without retaining framework objects.
 *
 * @property name Component name reported by `MediaCodecInfo.getName()` (e.g., `"c2.android.inproc.flac.decoder"`).
 * @property supportedTypes MIME types advertised by this codec component.
 * @property isEncoder `true` for encoders, `false` for decoders.
 * @property isHardwareAccelerated `true` if `MediaCodecInfo.isHardwareAccelerated()` reports hardware backing (API 29+).
 * @property securityModel One of [InprocMediaCodecProber.SECURITY_MODEL_UNKNOWN],
 *   [InprocMediaCodecProber.SECURITY_MODEL_SANDBOXED], or [InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE].
 */
data class CodecDescriptor(
    val name: String,
    val supportedTypes: List<String>,
    val isEncoder: Boolean,
    val isHardwareAccelerated: Boolean = false,
    val securityModel: Int = InprocMediaCodecProber.SECURITY_MODEL_UNKNOWN,
) {
    /** Returns `true` if [supportedTypes] contains [mime] (case-insensitive). */
    fun supportsMime(mime: String): Boolean =
        supportedTypes.any { it.equals(mime, ignoreCase = true) }

    /** `true` when [securityModel] equals [InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE]. */
    val isMemorySafe: Boolean
        get() = securityModel == InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE
}

/**
 * Runtime prober for Android 17+ / 17 QPR2+ OS in-process software audio decoders
 * (`c2.android.inproc.*.decoder`) with strict API 26 (Android 8.0 AOSP) compatibility.
 *
 * Security-model and hardware-acceleration queries on [MediaCodecInfo] are guarded by
 * `Build.VERSION.SDK_INT` checks and reflection so older ART runtimes never throw
 * `NoSuchMethodError` or `NoSuchFieldError`.
 */
object InprocMediaCodecProber {
    private const val API_LEVEL_ANDROID_Q = 29
    private const val API_LEVEL_ANDROID_17 = 37

    /** Security model could not be determined (e.g., pre-API-37 device or unavailable API). */
    const val SECURITY_MODEL_UNKNOWN = -1

    /** Mirrors `MediaCodecInfo.SECURITY_MODEL_SANDBOXED` (API 37). */
    const val SECURITY_MODEL_SANDBOXED = 0

    /** Mirrors `MediaCodecInfo.SECURITY_MODEL_MEMORY_SAFE` (API 37). */
    const val SECURITY_MODEL_MEMORY_SAFE = 1

    /** Mirrors `MediaFormat.KEY_PCM_ENCODING` (API 24) for JVM unit tests. */
    const val KEY_PCM_ENCODING = "pcm-encoding"

    /** Mirrors `AudioFormat.ENCODING_PCM_FLOAT` (API 21) for JVM unit tests. */
    const val ENCODING_PCM_FLOAT = 4

    /** Normalized MIME type for AAC audio (`"audio/mp4a-latm"`). */
    const val MIME_AAC = "audio/mp4a-latm"

    /** Normalized MIME type for Opus audio (`"audio/opus"`). */
    const val MIME_OPUS = "audio/opus"

    /** Normalized MIME type for FLAC audio (`"audio/flac"`). */
    const val MIME_FLAC = "audio/flac"

    /** Normalized MIME type for MP3 audio (`"audio/mpeg"`). */
    const val MIME_MP3 = "audio/mpeg"

    /**
     * Canonical mapping from normalized MIME type to expected Android 17+ / 17 QPR2+
     * OS in-process decoder component name.
     */
    val INPROC_DECODERS_BY_MIME: Map<String, String> = linkedMapOf(
        MIME_AAC to "c2.android.inproc.aac.decoder",
        MIME_OPUS to "c2.android.inproc.opus.decoder",
        MIME_FLAC to "c2.android.inproc.flac.decoder",
        MIME_MP3 to "c2.android.inproc.mp3.decoder",
    )

    @Volatile
    private var cachedCodecs: List<CodecDescriptor>? = null

    private val isHardwareAcceleratedMethod by lazy {
        if (Build.VERSION.SDK_INT < API_LEVEL_ANDROID_Q) return@lazy null
        try {
            MediaCodecInfo::class.java.getMethod("isHardwareAccelerated")
        } catch (_: Throwable) {
            null
        }
    }

    private val securityModelMethod by lazy {
        if (Build.VERSION.SDK_INT < API_LEVEL_ANDROID_17) return@lazy null
        try {
            MediaCodecInfo::class.java.getMethod("getSecurityModel")
        } catch (_: Throwable) {
            null
        }
    }

    private val memorySafeConstant by lazy {
        if (Build.VERSION.SDK_INT < API_LEVEL_ANDROID_17) return@lazy SECURITY_MODEL_MEMORY_SAFE
        try {
            MediaCodecInfo::class.java.getField("SECURITY_MODEL_MEMORY_SAFE").getInt(null)
        } catch (_: Throwable) {
            SECURITY_MODEL_MEMORY_SAFE
        }
    }

    private val sandboxedConstant by lazy {
        if (Build.VERSION.SDK_INT < API_LEVEL_ANDROID_17) return@lazy SECURITY_MODEL_SANDBOXED
        try {
            MediaCodecInfo::class.java.getField("SECURITY_MODEL_SANDBOXED").getInt(null)
        } catch (_: Throwable) {
            SECURITY_MODEL_SANDBOXED
        }
    }

    /**
     * Returns the process-cached codec list probed from `MediaCodecList(ALL_CODECS).codecInfos`.
     * Safe on API 21+ (including stock Android 8.0 AOSP API 26).
     */
    fun getCachedCodecs(): List<CodecDescriptor> {
        cachedCodecs?.let { return it }
        synchronized(this) {
            cachedCodecs?.let { return it }
            val probed = probeSystemCodecs()
            cachedCodecs = probed
            return probed
        }
    }

    /** Clears the process-level codec cache (intended for tests or diagnostics). */
    fun clearCache() {
        synchronized(this) {
            cachedCodecs = null
        }
    }

    /** Returns the expected `c2.android.inproc.*.decoder` component name for [mime], if known. */
    fun expectedInprocDecoderName(mime: String): String? =
        INPROC_DECODERS_BY_MIME[normalizeMime(mime)]

    /**
     * Finds the matching OS in-process decoder descriptor for [mime] within [descriptors],
     * or returns `null` if unavailable or explicitly marked [SECURITY_MODEL_SANDBOXED].
     */
    fun findInprocDecoder(
        mime: String,
        descriptors: List<CodecDescriptor> = getCachedCodecs(),
    ): CodecDescriptor? {
        val normalized = normalizeMime(mime)
        val expectedName = INPROC_DECODERS_BY_MIME[normalized] ?: return null
        var best: CodecDescriptor? = null
        for (codec in descriptors) {
            if (codec.isEncoder) continue
            if (codec.isHardwareAccelerated) continue
            if (!codec.name.equals(expectedName, ignoreCase = true)) continue
            if (!codec.supportsMime(normalized)) continue
            if (codec.securityModel == SECURITY_MODEL_SANDBOXED) continue
            if (best == null || (codec.isMemorySafe && !best.isMemorySafe)) {
                best = codec
                if (best.isMemorySafe) break
            }
        }
        return best
    }

    /** Returns the available in-process decoder component name for [mime], or `null`. */
    fun findInprocDecoderName(
        mime: String,
        descriptors: List<CodecDescriptor> = getCachedCodecs(),
    ): String? = findInprocDecoder(mime, descriptors)?.name

    /** Returns `true` if a qualifying OS in-process decoder exists for [mime]. */
    fun hasInprocDecoder(
        mime: String,
        descriptors: List<CodecDescriptor> = getCachedCodecs(),
    ): Boolean = findInprocDecoder(mime, descriptors) != null

    /**
     * Probes all recognised MIME types and returns an ordered map of `mime -> decoderName`
     * containing only MIMEs backed by an available OS in-process decoder.
     */
    fun availableInprocDecoders(
        descriptors: List<CodecDescriptor> = getCachedCodecs(),
    ): Map<String, String> {
        val result = linkedMapOf<String, String>()
        for (mime in INPROC_DECODERS_BY_MIME.keys) {
            findInprocDecoderName(mime, descriptors)?.let { result[mime] = it }
        }
        return result
    }

    /** Returns `true` when [sourceBitsPerSample] exceeds 16 bits and requires float PCM output. */
    fun shouldRequestFloatPcm(sourceBitsPerSample: Int): Boolean = sourceBitsPerSample > 16

    /**
     * Configures [format] with [MediaFormat.KEY_PCM_ENCODING] = [AudioFormat.ENCODING_PCM_FLOAT]
     * whenever [sourceBitsPerSample] > 16 so 24-bit/32-bit streams never silently truncate to 16-bit.
     *
     * @return `true` if float PCM encoding was applied to [format], `false` otherwise.
     */
    fun configureHighPrecisionPcmFormat(
        format: MediaFormat,
        sourceBitsPerSample: Int,
    ): Boolean {
        if (!shouldRequestFloatPcm(sourceBitsPerSample)) return false
        format.setInteger(MediaFormat.KEY_PCM_ENCODING, AudioFormat.ENCODING_PCM_FLOAT)
        return true
    }

    /** Pure JVM-testable variant of [configureHighPrecisionPcmFormat]. */
    fun configureHighPrecisionPcmFormat(
        sourceBitsPerSample: Int,
        setInteger: (key: String, value: Int) -> Unit,
    ): Boolean {
        if (!shouldRequestFloatPcm(sourceBitsPerSample)) return false
        setInteger(KEY_PCM_ENCODING, ENCODING_PCM_FLOAT)
        return true
    }

    /** Safely converts an Android [MediaCodecInfo] into a [CodecDescriptor] across API 26–37+. */
    fun toDescriptor(info: MediaCodecInfo): CodecDescriptor = CodecDescriptor(
        name = info.name.orEmpty(),
        supportedTypes = info.supportedTypes?.filterNotNull().orEmpty(),
        isEncoder = info.isEncoder,
        isHardwareAccelerated = readIsHardwareAccelerated(info),
        securityModel = readSecurityModel(info),
    )

    /**
     * Reflectively reads `MediaCodecInfo.isHardwareAccelerated()` on API 29+, returning `false`
     * on older platforms or if reflection fails.
     */
    internal fun readIsHardwareAccelerated(info: MediaCodecInfo): Boolean {
        if (Build.VERSION.SDK_INT < API_LEVEL_ANDROID_Q) return false
        val method = isHardwareAcceleratedMethod ?: return false
        return try {
            (method.invoke(info) as? Boolean) ?: false
        } catch (_: Throwable) {
            false
        }
    }

    /**
     * Reflectively reads `MediaCodecInfo.getSecurityModel()` on API 37+ and normalizes the result
     * to [SECURITY_MODEL_MEMORY_SAFE], [SECURITY_MODEL_SANDBOXED], or [SECURITY_MODEL_UNKNOWN].
     */
    internal fun readSecurityModel(info: MediaCodecInfo): Int {
        if (Build.VERSION.SDK_INT < API_LEVEL_ANDROID_17) return SECURITY_MODEL_UNKNOWN
        val method = securityModelMethod ?: return SECURITY_MODEL_UNKNOWN
        return try {
            when (val raw = method.invoke(info) as? Int) {
                memorySafeConstant -> SECURITY_MODEL_MEMORY_SAFE
                sandboxedConstant -> SECURITY_MODEL_SANDBOXED
                null -> SECURITY_MODEL_UNKNOWN
                else -> raw
            }
        } catch (_: Throwable) {
            SECURITY_MODEL_UNKNOWN
        }
    }

    /** Queries [MediaCodecList] for all device codecs, isolating per-entry and platform errors. */
    private fun probeSystemCodecs(): List<CodecDescriptor> {
        return try {
            val infos = MediaCodecList(MediaCodecList.ALL_CODECS).codecInfos ?: return emptyList()
            infos.mapNotNull { info ->
                try {
                    toDescriptor(info)
                } catch (_: Throwable) {
                    null
                }
            }
        } catch (_: Throwable) {
            emptyList()
        }
    }

    private fun normalizeMime(mime: String): String = mime.trim().lowercase(Locale.ROOT)
}
