package com.github.tenpandabnm.zlafplayer.decoder

import org.junit.Assert.assertEquals
import org.junit.Assert.fail
import org.junit.Test

class AlbumManifestParserTest {
    @Test
    fun parsesMixedFormatPerTrackAudioOverridesAndDefaults() {
        val json = """
            {
              "schema_version": 1,
              "container_mode": "album",
              "encoder": { "name": "7ZLAF", "version": "0.0.6.2", "profile": "lossless" },
              "audio": { "sample_rate": 44100, "channels": 2, "bit_depth": 16, "total_samples": 192000 },
              "album_metadata": { "album": "Mixed Sampler", "album_artist": "Various" },
              "tracks": [
                {
                  "index": 1,
                  "title": "CD Track",
                  "start_sample": 0,
                  "end_sample": 44100,
                  "first_chunk_index": 0
                },
                {
                  "index": 2,
                  "title": "Hi-Res Track",
                  "start_sample": 44100,
                  "end_sample": 140100,
                  "first_chunk_index": 1,
                  "sample_rate": 96000,
                  "channels": 1,
                  "bit_depth": 24
                }
              ]
            }
        """.trimIndent()

        val manifest = AlbumManifestParser.parseManifestJson(json)
        assertEquals(2, manifest.tracks.size)

        val t1 = manifest.tracks[0]
        assertEquals(44100, t1.sampleRate)
        assertEquals(2, t1.channels)
        assertEquals(16, t1.bitDepth)
        assertEquals(2, t1.sampleWidth)

        val t2 = manifest.tracks[1]
        assertEquals(96000, t2.sampleRate)
        assertEquals(1, t2.channels)
        assertEquals(24, t2.bitDepth)
        assertEquals(3, t2.sampleWidth)
    }

    @Test
    fun rejectsInvalidPerTrackAudioParameters() {
        val badCases = listOf(
            "\"sample_rate\": 0",
            "\"channels\": 0",
            "\"channels\": 9",
            "\"bit_depth\": 12",
        )
        for (fieldOverride in badCases) {
            val json = """
                {
                  "schema_version": 1,
                  "container_mode": "album",
                  "audio": { "sample_rate": 48000, "channels": 2, "bit_depth": 24, "total_samples": 48000 },
                  "tracks": [
                    {
                      "index": 1,
                      "start_sample": 0,
                      "end_sample": 48000,
                      "first_chunk_index": 0,
                      $fieldOverride
                    }
                  ]
                }
            """.trimIndent()
            try {
                AlbumManifestParser.parseManifestJson(json)
                fail("Expected IllegalArgumentException for $fieldOverride")
            } catch (_: IllegalArgumentException) {
            }
        }
    }
}
