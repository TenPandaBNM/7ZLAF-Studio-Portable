package com.github.tenpandabnm.zlafplayer.queue

import com.github.tenpandabnm.zlafplayer.decoder.AlbumManifestParser
import com.github.tenpandabnm.zlafplayer.player.ReplayGain
import com.github.tenpandabnm.zlafplayer.player.ReplayGainMode
import com.github.tenpandabnm.zlafplayer.ui.AlbumScrubberSpan
import com.github.tenpandabnm.zlafplayer.ui.AlbumTrackBoundary
import com.github.tenpandabnm.zlafplayer.ui.ScrubberMath
import com.github.tenpandabnm.zlafplayer.ui.ScrubberMode
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.pow

class VirtualTrackAndScrubberTest {
    @Test
    fun virtualTrackUriHandlesHashesInFilenamesAndStrictSuffixParsing() {
        val baseWithHash = "file:///storage/emulated/0/Music/Symphony #9 (Live).7zlaf"
        assertNull(VirtualTrackUri.parse(baseWithHash))
        assertEquals(baseWithHash, VirtualTrackUri.stripVirtualSuffix(baseWithHash))

        val virtual = VirtualTrackUri.format(baseWithHash, 3)
        assertEquals("file:///storage/emulated/0/Music/Symphony #9 (Live).7zlaf#track=3", virtual)

        val parsed = VirtualTrackUri.parse(virtual)
        assertNotNull(parsed)
        assertEquals(baseWithHash, parsed!!.containerUri)
        assertEquals(3, parsed.trackIndex)

        // Re-formatting replaces only the trailing #track=<digits> suffix.
        assertEquals(
            "file:///storage/emulated/0/Music/Symphony #9 (Live).7zlaf#track=7",
            VirtualTrackUri.format(virtual, 7),
        )

        // Non-numeric #track=foo suffix in a filename is NOT misclassified.
        val tricky = "file:///music/Demo#track=final.7zlaf"
        assertNull(VirtualTrackUri.parse(tricky))

        // Android URI encoding preserves literal '#' in the path.
        assertEquals(
            "file:///storage/emulated/0/Music/Symphony %239 (Live).7zlaf",
            VirtualTrackUri.encodeHashesForAndroidUri(baseWithHash),
        )
    }

    @Test
    fun albumQueueExpanderPreservesOffsetsArtworkAndReplayGain() {
        val manifest = AlbumManifestParser.AlbumManifest(
            schemaVersion = 1,
            containerMode = "album",
            encoder = AlbumManifestParser.EncoderInfo("zlaf-cli", "0.0.0.6", "archival"),
            audio = AlbumManifestParser.AudioInfo(sampleRate = 48000, channels = 2, bitDepth = 24, totalSamples = 144000L),
            albumMetadata = AlbumManifestParser.AlbumMetadata(
                album = "Midnight #1",
                albumArtist = "Unit Artist",
                releaseDate = "2026-12-22",
                genre = "Electronic",
                discNumber = 1,
                discTotal = 1,
                replaygainAlbumDb = -7.25,
                replaygainAlbumPeak = 0.99,
            ),
            artworkBlobs = listOf(
                AlbumManifestParser.ArtworkBlob("cover0", "image/png", "front_cover", 64, 64, 0L, 128L),
                AlbumManifestParser.ArtworkBlob("cover1", "image/jpeg", "back_cover", 64, 64, 128L, 256L),
            ),
            tracks = listOf(
                AlbumManifestParser.TrackEntry(1, "Intro", null, "USXXX2600001", 0L, 48000L, 0L, 0, 0L, "cover0", -6.5, 0.92),
                AlbumManifestParser.TrackEntry(2, "Main #2", "Guest", null, 48000L, 144000L, 2400L, 1, 0L, null, -8.0, 0.98),
            ),
        )
        val container = "content://provider/doc/Album #1.7zlaf"
        val expanded = AlbumQueueExpander.expand(container, "Album #1.7zlaf", manifest)
        assertEquals(2, expanded.size)

        assertEquals("$container#track=1", expanded[0].virtualUriString)
        assertEquals(container, expanded[0].containerUriString)
        assertEquals("Intro", expanded[0].displayName)
        assertEquals(1, expanded[0].trackIndex)
        assertEquals(0L, expanded[0].startSample)
        assertEquals(48000L, expanded[0].endSample)
        assertEquals("cover0", expanded[0].artId)
        assertEquals(-6.5, expanded[0].replaygainTrackDb!!, 1e-6)
        assertEquals(0.92, expanded[0].replaygainTrackPeak!!, 1e-6)
        assertEquals(-7.25, expanded[0].replaygainAlbumDb!!, 1e-6)
        assertEquals(0.99, expanded[0].replaygainAlbumPeak!!, 1e-6)
        assertEquals("Unit Artist", expanded[0].trackArtist)
        assertEquals(48000, expanded[0].sampleRate)
        assertEquals(48000L, expanded[0].durationFrames)

        assertEquals("$container#track=2", expanded[1].virtualUriString)
        assertEquals("Main #2", expanded[1].displayName)
        assertEquals("Guest", expanded[1].trackArtist)
        assertEquals(48000, expanded[1].sampleRate)
        assertEquals(96000L, expanded[1].durationFrames)
        // Missing art_id falls back to front_cover blob.
        assertEquals("cover0", expanded[1].artId)
    }

    @Test
    fun scrubberMathComputesTrackAndAlbumProgressTicksAndSeekTargets() {
        val span = AlbumScrubberSpan(
            containerKey = "album://1",
            totalSamples = 1000L,
            tracks = listOf(
                AlbumTrackBoundary(queueIndex = 2, title = "T1", startSample = 0L, endSample = 250L),
                AlbumTrackBoundary(queueIndex = 3, title = "T2", startSample = 250L, endSample = 750L),
                AlbumTrackBoundary(queueIndex = 4, title = "T3", startSample = 750L, endSample = 1000L),
            ),
        )

        val ticks = ScrubberMath.interiorTickFractions(span)
        assertEquals(2, ticks.size)
        assertEquals(0.25f, ticks[0], 1e-5f)
        assertEquals(0.75f, ticks[1], 1e-5f)

        assertEquals(0.5f, ScrubberMath.progressFraction(ScrubberMode.TRACK, 250, 500, 250L, 1000L), 1e-5f)
        assertEquals(0.5f, ScrubberMath.progressFraction(ScrubberMode.ALBUM, 250, 500, 250L, 1000L), 1e-5f)
        assertEquals(0.85f, ScrubberMath.progressFraction(ScrubberMode.ALBUM, 100, 250, 750L, 1000L), 1e-5f)

        val seekT1 = ScrubberMath.resolveSeek(ScrubberMode.ALBUM, 0.1f, currentQueueIndex = 3, trackDurationFrames = 500, albumSpan = span)
        assertEquals(2, seekT1.queueIndex)
        assertEquals(100, seekT1.localFrame)

        val seekT3 = ScrubberMath.resolveSeek(ScrubberMode.ALBUM, 0.8f, currentQueueIndex = 2, trackDurationFrames = 250, albumSpan = span)
        assertEquals(4, seekT3.queueIndex)
        assertEquals(50, seekT3.localFrame)

        val seekEnd = ScrubberMath.resolveSeek(ScrubberMode.ALBUM, 1.0f, currentQueueIndex = 2, trackDurationFrames = 250, albumSpan = span)
        assertEquals(4, seekEnd.queueIndex)
        assertEquals(250, seekEnd.localFrame)

        assertEquals(500L, ScrubberMath.displayedPositionFrames(ScrubberMode.ALBUM, 250, 250L))
        assertEquals(1000L, ScrubberMath.displayedDurationFrames(ScrubberMode.ALBUM, 500, span))
        assertEquals(250L, ScrubberMath.displayedPositionFrames(ScrubberMode.TRACK, 250, 250L))
        assertEquals(500L, ScrubberMath.displayedDurationFrames(ScrubberMode.TRACK, 500, span))
    }

    @Test
    fun replayGainSelectsModesPreventsClippingAndAppliesCleanly() {
        assertNull(ReplayGain.selectGain(ReplayGainMode.OFF, true, -6.0, 0.9, -7.0, 0.95))
        assertEquals(-7.0, ReplayGain.selectGain(ReplayGainMode.AUTO, true, -6.0, 0.9, -7.0, 0.95)!!.first, 1e-9)
        assertEquals(-6.0, ReplayGain.selectGain(ReplayGainMode.AUTO, false, -6.0, 0.9, -7.0, 0.95)!!.first, 1e-9)
        assertEquals(-6.0, ReplayGain.selectGain(ReplayGainMode.TRACK, true, -6.0, 0.9, -7.0, 0.95)!!.first, 1e-9)
        assertEquals(-7.0, ReplayGain.selectGain(ReplayGainMode.ALBUM, false, -6.0, 0.9, -7.0, 0.95)!!.first, 1e-9)

        val expectedAtten = 10.0.pow(-6.0 / 20.0).toFloat()
        assertEquals(expectedAtten, ReplayGain.computeLinearGain(-6.0, 0.95, preventClipping = true), 1e-5f)
        // +6 dB (~1.995x) with peak 0.8 would clip to 1.596 -> clamped to 1.0 / 0.8 = 1.25.
        assertEquals(1.25f, ReplayGain.computeLinearGain(6.0, 0.8, preventClipping = true), 1e-5f)
        assertTrue(ReplayGain.isUnity(ReplayGain.computeLinearGain(null, null)))
        assertFalse(ReplayGain.isUnity(expectedAtten))

        val buf = floatArrayOf(0.5f, -0.5f, 0.99f)
        ReplayGain.applyInPlace(buf, buf.size, 2.0f)
        assertTrue(buf[2] <= 1.0f && buf[2] >= 0.95f)
        assertEquals(-0.99f, buf[1], 0.02f)
    }
}
