package com.github.tenpandabnm.zlafplayer.ui

/** Offline Android release history displayed in the About page and Changelog dialog. */
internal object AboutChangelog {
    data class ReleaseEntry(
        val version: String,
        val title: String,
        val highlights: List<String>,
    )

    val RELEASES: List<ReleaseEntry> = listOf(
        ReleaseEntry(
            version = "0.0.0.5-a",
            title = "Universal Hardware-Aware Progressive Decode & Hi-Res DAP Hardening",
            highlights = listOf(
                "Added runtime hardware topology and RAM discovery (/proc & /sys EAS CPU capacities, core affinity, and live ART/OS memory headroom) scaling dynamically across 1..128+ homogeneous, 4-core, and big.LITTLE / Prime+Mid+Little SoCs.",
                "Pipelined streaming LZMA2 inflation with concurrent Rice early-start, 64 KiB slice buffering, zero-allocation fused LMS + Cross-FIR + LPC + PCM reconstruction, and zero-copy SAF FileDescriptor mmap.",
                "Eliminated OutOfMemoryError on full-length and Hi-Res (96 kHz / 24-bit) .7ZLAF and WAV/FLAC tracks via disk-streamed PCM and bounded 7ZART v1-v3 / Rice k <= 32 checks.",
                "Added dedicated URGENT_AUDIO AudioTrack writer (>= 1.0 s buffer, zero AudioFlinger underruns, pause/resume partial-write parking), extrapolating Media3 PositionSupplier, paused-seek retention, started-service rotation survival, unified Android Settings menu with live visual previews for all Android 8+ to 16+ design schemes (Dark & Light modes), responsive compact-DAP & tablet layouts, and R8 release minification.",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.4-a",
            title = "10-Band EQ, Spectrum Visualizer, SAF Tag Writer & HTTPS Metadata Lookup",
            highlights = listOf(
                "Added loop modes (Off / All / One), Fisher-Yates shuffle, volume/mute controls, 10-band RBJ peaking EQ with presets, 15-band log-frequency post-EQ spectrum visualizer, and persisted Settings screen.",
                "Added non-destructive .7ZLAF v5 SAF tag and 7ZART cover art saving (Save tagged copy) without re-encoding audio.",
                "Added sibling art_file / .7zart folder sidecar artwork resolution, V6 encoder provenance badges, 80% system RAM decode guards, and opt-in HTTPS metadata lookup (MusicBrainz, Cover Art Archive, iTunes).",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.3-a",
            title = "Zero-Copyleft Platform MediaCodec Pipeline & Licence Disclosures",
            highlights = listOf(
                "Replaced bundled FFmpegKit native libraries with Android platform MediaExtractor + MediaCodec and UncompressedAudioReader (WAV/AIFF/CAF) so zero GPL/LGPL native binaries are shipped.",
                "Added full open-source licence summary and bundled OPEN_SOURCE_LICENSES.txt viewer (MIT first-party with caveats, 0BSD XZ for Java 1.12, Apache-2.0 AndroidX/Compose/Media3/Kotlin) to the About dialog.",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.2-a",
            title = "Adaptive Launcher Icon, Versioned APK Output & Unit Test Suite",
            highlights = listOf(
                "Added Android adaptive launcher icon, versioned 7ZLAF-Player-V<version>.apk build artifact naming, and folder cover-art discovery heuristics.",
                "Added unit test coverage for audio format recognition, sample rate / bit depth formatting, folder artwork precedence, and Material 3 Expressive version gating.",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.1-a",
            title = "Initial Android Port of 7ZLAF Studio",
            highlights = listOf(
                "Initial Kotlin + Jetpack Compose Android player with first-party .7ZLAF v1-v5 and 7ZART cover art decoding (org.tukaani:xz).",
                "Storage Access Framework file and folder queue persistence, Media3 MediaSession lock-screen transport controls, and optional Android 16+ Material 3 Expressive wallpaper theming.",
            ),
        ),
    )

    fun latest(): ReleaseEntry = RELEASES.first()

    fun fullText(): String =
        RELEASES.joinToString("\n\n") { entry ->
            buildString {
                append("v").append(entry.version).append(" — ").append(entry.title)
                entry.highlights.forEach { bullet ->
                    append("\n• ").append(bullet)
                }
            }
        }
}
