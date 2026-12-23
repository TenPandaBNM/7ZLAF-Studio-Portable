// SPDX-License-Identifier: MIT
package com.github.tenpandabnm.zlafplayer.decoder

import com.github.tenpandabnm.zlafplayer.prefs.StandardDecoderPreference
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class StandardDecoderRouterTest {

    @Test
    fun autoOrderAndroid17Qpr2UsesInprocThenSymphoniaThenPlatform() {
        val order = StandardDecoderRouter.decideOrder(
            mime = InprocMediaCodecProber.MIME_FLAC,
            inprocName = "c2.android.inproc.flac.decoder",
            symphoniaLoaded = true,
            pref = StandardDecoderPreference.AUTO,
        )
        assertEquals(
            listOf(
                StandardDecoderTier.INPROC_MEDIACODEC,
                StandardDecoderTier.SYMPHONIA_JNI,
                StandardDecoderTier.PLATFORM_MEDIACODEC,
            ),
            order,
        )
    }

    @Test
    fun autoOrderAndroid8To17PreQpr2UsesSymphoniaThenPlatform() {
        for (mime in listOf("audio/flac", "audio/mpeg", "audio/mp4a-latm", "audio/alac", "audio/vorbis", "audio/wav", "audio/aiff")) {
            val order = StandardDecoderRouter.decideOrder(
                mime = mime,
                inprocName = null,
                symphoniaLoaded = true,
                pref = StandardDecoderPreference.AUTO,
            )
            assertEquals(
                "mime=$mime",
                listOf(
                    StandardDecoderTier.SYMPHONIA_JNI,
                    StandardDecoderTier.PLATFORM_MEDIACODEC,
                ),
                order,
            )
        }
    }

    @Test
    fun autoOrderOpusWithoutInprocFallsStraightToPlatformMediaCodec() {
        val order = StandardDecoderRouter.decideOrder(
            mime = InprocMediaCodecProber.MIME_OPUS,
            inprocName = null,
            symphoniaLoaded = true,
            pref = StandardDecoderPreference.AUTO,
        )
        assertEquals(listOf(StandardDecoderTier.PLATFORM_MEDIACODEC), order)
    }

    @Test
    fun autoOrderOpusWithAndroid17Qpr2InprocTriesInprocThenPlatform() {
        val order = StandardDecoderRouter.decideOrder(
            mime = InprocMediaCodecProber.MIME_OPUS,
            inprocName = "c2.android.inproc.opus.decoder",
            symphoniaLoaded = true,
            pref = StandardDecoderPreference.AUTO,
        )
        assertEquals(
            listOf(
                StandardDecoderTier.INPROC_MEDIACODEC,
                StandardDecoderTier.PLATFORM_MEDIACODEC,
            ),
            order,
        )
    }

    @Test
    fun preferSymphoniaPlacesSymphoniaAheadOfInproc() {
        val order = StandardDecoderRouter.decideOrder(
            mime = InprocMediaCodecProber.MIME_FLAC,
            inprocName = "c2.android.inproc.flac.decoder",
            symphoniaLoaded = true,
            pref = StandardDecoderPreference.PREFER_SYMPHONIA,
        )
        assertEquals(
            listOf(
                StandardDecoderTier.SYMPHONIA_JNI,
                StandardDecoderTier.INPROC_MEDIACODEC,
                StandardDecoderTier.PLATFORM_MEDIACODEC,
            ),
            order,
        )
    }

    @Test
    fun preferOsInprocFallsThroughWhenInprocMissing() {
        val order = StandardDecoderRouter.decideOrder(
            mime = InprocMediaCodecProber.MIME_MP3,
            inprocName = null,
            symphoniaLoaded = true,
            pref = StandardDecoderPreference.PREFER_OS_INPROC,
        )
        assertEquals(
            listOf(
                StandardDecoderTier.SYMPHONIA_JNI,
                StandardDecoderTier.PLATFORM_MEDIACODEC,
            ),
            order,
        )
    }

    @Test
    fun forcePlatformMediaCodecBypassesInprocAndSymphonia() {
        val order = StandardDecoderRouter.decideOrder(
            mime = InprocMediaCodecProber.MIME_FLAC,
            inprocName = "c2.android.inproc.flac.decoder",
            symphoniaLoaded = true,
            pref = StandardDecoderPreference.FORCE_PLATFORM_MEDIACODEC,
        )
        assertEquals(listOf(StandardDecoderTier.PLATFORM_MEDIACODEC), order)
    }

    @Test
    fun symphoniaUnavailableFallsBackToPlatformOrInproc() {
        assertEquals(
            listOf(StandardDecoderTier.PLATFORM_MEDIACODEC),
            StandardDecoderRouter.decideOrder(
                mime = InprocMediaCodecProber.MIME_FLAC,
                inprocName = null,
                symphoniaLoaded = false,
                pref = StandardDecoderPreference.AUTO,
            ),
        )
        assertEquals(
            listOf(
                StandardDecoderTier.INPROC_MEDIACODEC,
                StandardDecoderTier.PLATFORM_MEDIACODEC,
            ),
            StandardDecoderRouter.decideOrder(
                mime = InprocMediaCodecProber.MIME_FLAC,
                inprocName = "c2.android.inproc.flac.decoder",
                symphoniaLoaded = false,
                pref = StandardDecoderPreference.PREFER_SYMPHONIA,
            ),
        )
    }

    @Test
    fun symphoniaMimeClassificationMatchesBundledFeatures() {
        assertTrue(StandardDecoderRouter.isSymphoniaCandidateMime("audio/flac"))
        assertTrue(StandardDecoderRouter.isSymphoniaCandidateMime("AUDIO/MPEG"))
        assertTrue(StandardDecoderRouter.isSymphoniaCandidateMime("audio/alac"))
        assertTrue(StandardDecoderRouter.isSymphoniaCandidateMime("audio/wav"))
        assertTrue(StandardDecoderRouter.isSymphoniaCandidateMime("audio/aiff"))
        assertFalse(StandardDecoderRouter.isSymphoniaCandidateMime("audio/opus"))
        assertFalse(StandardDecoderRouter.isSymphoniaCandidateMime("video/mp4"))
        assertFalse(StandardDecoderRouter.isSymphoniaCandidateMime(null))
    }

    @Test
    fun nativeV7RecommendedWorkersStaysBounded() {
        assertEquals(1, NativeV7Bridge.recommendedWorkers(availableProcessors = 1, maxHeapBytes = 512L * 1024 * 1024))
        assertEquals(1, NativeV7Bridge.recommendedWorkers(availableProcessors = 2, maxHeapBytes = 512L * 1024 * 1024))
        assertEquals(2, NativeV7Bridge.recommendedWorkers(availableProcessors = 4, maxHeapBytes = 512L * 1024 * 1024))
        assertEquals(2, NativeV7Bridge.recommendedWorkers(availableProcessors = 8, maxHeapBytes = 128L * 1024 * 1024))
        assertEquals(4, NativeV7Bridge.recommendedWorkers(availableProcessors = 8, maxHeapBytes = 512L * 1024 * 1024))
        assertEquals(4, NativeV7Bridge.recommendedWorkers(availableProcessors = 16, maxHeapBytes = 1024L * 1024 * 1024))
    }

    @Test
    fun formatMediaCodecBackendProducesReadableLabel() {
        assertEquals(
            "MediaCodec (OMX.google.opus.decoder)",
            StandardDecoderRouter.formatMediaCodecBackend("OMX.google.opus.decoder"),
        )
        assertEquals(
            "MediaCodec (default)",
            StandardDecoderRouter.formatMediaCodecBackend(null),
        )
    }
}
