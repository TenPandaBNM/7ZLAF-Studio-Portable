package com.github.tenpandabnm.zlafplayer.decoder

import com.github.tenpandabnm.zlafplayer.prefs.StandardDecoderPreference
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class InprocMediaCodecProberTest {

    @Test
    fun recognisesAllFourInprocDecodersOnAndroid17Qpr2Plus() {
        val codecs = listOf(
            // Legacy sandboxed Codec2 decoders present alongside in-proc decoders.
            CodecDescriptor(
                name = "c2.android.aac.decoder",
                supportedTypes = listOf("audio/mp4a-latm"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_SANDBOXED,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.aac.decoder",
                supportedTypes = listOf("audio/mp4a-latm"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.opus.decoder",
                supportedTypes = listOf("audio/opus"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.flac.decoder",
                supportedTypes = listOf("audio/flac"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.mp3.decoder",
                supportedTypes = listOf("audio/mpeg"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
            CodecDescriptor(
                name = "c2.android.aac.encoder",
                supportedTypes = listOf("audio/mp4a-latm"),
                isEncoder = true,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_SANDBOXED,
            ),
        )

        val expected = mapOf(
            "audio/mp4a-latm" to "c2.android.inproc.aac.decoder",
            "audio/opus" to "c2.android.inproc.opus.decoder",
            "audio/flac" to "c2.android.inproc.flac.decoder",
            "audio/mpeg" to "c2.android.inproc.mp3.decoder",
        )
        assertEquals(expected, InprocMediaCodecProber.availableInprocDecoders(codecs))

        assertEquals(
            "c2.android.inproc.flac.decoder",
            InprocMediaCodecProber.findInprocDecoderName(" AUDIO/FLAC ", codecs),
        )
        assertTrue(InprocMediaCodecProber.hasInprocDecoder("audio/opus", codecs))
        assertFalse(InprocMediaCodecProber.hasInprocDecoder("audio/vorbis", codecs))
        assertNull(InprocMediaCodecProber.findInprocDecoderName("audio/alac", codecs))
    }

    @Test
    fun android17PreQpr2MatchesOnlyQualifyingInprocDecoders() {
        val codecs = listOf(
            CodecDescriptor(
                name = "c2.android.aac.decoder",
                supportedTypes = listOf("audio/mp4a-latm"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_SANDBOXED,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.opus.decoder",
                supportedTypes = listOf("audio/opus"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
            // Explicitly sandboxed in-proc name must be rejected.
            CodecDescriptor(
                name = "c2.android.inproc.flac.decoder",
                supportedTypes = listOf("audio/flac"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_SANDBOXED,
            ),
            CodecDescriptor(
                name = "c2.android.mp3.decoder",
                supportedTypes = listOf("audio/mpeg"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_SANDBOXED,
            ),
        )

        val available = InprocMediaCodecProber.availableInprocDecoders(codecs)
        assertEquals(mapOf("audio/opus" to "c2.android.inproc.opus.decoder"), available)
        assertNull(InprocMediaCodecProber.findInprocDecoder("audio/mp4a-latm", codecs))
        assertNull(InprocMediaCodecProber.findInprocDecoder("audio/flac", codecs))
        assertNull(InprocMediaCodecProber.findInprocDecoder("audio/mpeg", codecs))
    }

    @Test
    fun android16SandboxedCodec2ListExposesNoInprocDecoders() {
        val codecs = listOf(
            CodecDescriptor("c2.android.aac.decoder", listOf("audio/mp4a-latm"), isEncoder = false),
            CodecDescriptor("c2.android.opus.decoder", listOf("audio/opus"), isEncoder = false),
            CodecDescriptor("c2.android.flac.decoder", listOf("audio/flac"), isEncoder = false),
            CodecDescriptor("c2.android.mp3.decoder", listOf("audio/mpeg"), isEncoder = false),
            CodecDescriptor("c2.qti.aac.decoder", listOf("audio/mp4a-latm"), isEncoder = false, isHardwareAccelerated = true),
        )

        assertTrue(InprocMediaCodecProber.availableInprocDecoders(codecs).isEmpty())
    }

    @Test
    fun stockAndroid8AospOmxListExposesNoInprocDecoders() {
        val codecs = listOf(
            CodecDescriptor("OMX.google.aac.decoder", listOf("audio/mp4a-latm"), isEncoder = false),
            CodecDescriptor("OMX.google.opus.decoder", listOf("audio/opus"), isEncoder = false),
            CodecDescriptor("OMX.google.flac.decoder", listOf("audio/flac"), isEncoder = false),
            CodecDescriptor("OMX.google.mp3.decoder", listOf("audio/mpeg"), isEncoder = false),
        )

        assertTrue(InprocMediaCodecProber.availableInprocDecoders(codecs).isEmpty())
        assertEquals(emptyMap<String, String>(), InprocMediaCodecProber.availableInprocDecoders(codecs))
    }

    @Test
    fun rejectsEncodersHardwareCodecsAndMimeMismatches() {
        val codecs = listOf(
            CodecDescriptor(
                name = "c2.android.inproc.aac.decoder",
                supportedTypes = listOf("audio/mp4a-latm"),
                isEncoder = true,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.opus.decoder",
                supportedTypes = listOf("audio/opus"),
                isEncoder = false,
                isHardwareAccelerated = true,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.flac.decoder",
                supportedTypes = listOf("audio/mpeg"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
        )

        assertTrue(InprocMediaCodecProber.availableInprocDecoders(codecs).isEmpty())
    }

    @Test
    fun prefersMemorySafeOverUnknownSecurityModelAndAllowsUnknownFallback() {
        val duplicateCodecs = listOf(
            CodecDescriptor(
                name = "c2.android.inproc.aac.decoder",
                supportedTypes = listOf("audio/mp4a-latm"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_UNKNOWN,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.aac.decoder",
                supportedTypes = listOf("audio/mp4a-latm"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE,
            ),
            CodecDescriptor(
                name = "c2.android.inproc.mp3.decoder",
                supportedTypes = listOf("audio/mpeg"),
                isEncoder = false,
                isHardwareAccelerated = false,
                securityModel = InprocMediaCodecProber.SECURITY_MODEL_UNKNOWN,
            ),
        )

        val aac = InprocMediaCodecProber.findInprocDecoder("audio/mp4a-latm", duplicateCodecs)
        assertNotNull(aac)
        assertTrue(aac!!.isMemorySafe)
        assertEquals(InprocMediaCodecProber.SECURITY_MODEL_MEMORY_SAFE, aac.securityModel)

        val mp3 = InprocMediaCodecProber.findInprocDecoder("audio/mpeg", duplicateCodecs)
        assertNotNull(mp3)
        assertFalse(mp3!!.isMemorySafe)
        assertEquals(InprocMediaCodecProber.SECURITY_MODEL_UNKNOWN, mp3.securityModel)
    }

    @Test
    fun configuresFloatPcmOnlyWhenSourceExceeds16Bits() {
        val recorded = linkedMapOf<String, Int>()
        val setter: (String, Int) -> Unit = { key, value -> recorded[key] = value }

        assertFalse(InprocMediaCodecProber.configureHighPrecisionPcmFormat(0, setter))
        assertFalse(InprocMediaCodecProber.configureHighPrecisionPcmFormat(-1, setter))
        assertFalse(InprocMediaCodecProber.configureHighPrecisionPcmFormat(8, setter))
        assertFalse(InprocMediaCodecProber.configureHighPrecisionPcmFormat(16, setter))
        assertTrue(recorded.isEmpty())

        for (bits in listOf(20, 24, 32)) {
            recorded.clear()
            assertTrue(InprocMediaCodecProber.configureHighPrecisionPcmFormat(bits, setter))
            assertEquals(
                mapOf(InprocMediaCodecProber.KEY_PCM_ENCODING to InprocMediaCodecProber.ENCODING_PCM_FLOAT),
                recorded,
            )
        }
    }

    @Test
    fun standardDecoderPreferenceRoundTripsAndDefaultsToAuto() {
        assertEquals(
            listOf(
                StandardDecoderPreference.AUTO,
                StandardDecoderPreference.PREFER_OS_INPROC,
                StandardDecoderPreference.PREFER_SYMPHONIA,
                StandardDecoderPreference.FORCE_PLATFORM_MEDIACODEC,
            ),
            StandardDecoderPreference.entries,
        )
        for (pref in StandardDecoderPreference.entries) {
            assertEquals(pref, StandardDecoderPreference.fromName(pref.name))
        }
        assertEquals(StandardDecoderPreference.AUTO, StandardDecoderPreference.fromName(null))
        assertEquals(StandardDecoderPreference.AUTO, StandardDecoderPreference.fromName(""))
        assertEquals(StandardDecoderPreference.AUTO, StandardDecoderPreference.fromName("UNKNOWN_VALUE"))
    }
}
