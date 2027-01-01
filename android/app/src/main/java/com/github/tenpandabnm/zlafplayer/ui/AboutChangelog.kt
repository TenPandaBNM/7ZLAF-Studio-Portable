package com.github.tenpandabnm.zlafplayer.ui

/** Offline Android release history displayed in Settings -> Software changelog and About 7ZLAF Player. */
internal object AboutChangelog {
    /**
     * A single release entry in the offline Android changelog.
     *
     * @property version Semantic release version string without a leading `v` prefix (for example `"0.0.0.8-a"`).
     * @property title Short headline summarizing the release focus.
     * @property highlights Ordered bullet points detailing notable additions, fixes, and behavioral changes.
     */
    data class ReleaseEntry(
        val version: String,
        val title: String,
        val highlights: List<String>,
    )

    /** Reverse-chronological list of Android releases, with the newest release at index `0`. */
    val RELEASES: List<ReleaseEntry> = listOf(
        ReleaseEntry(
            version = "0.0.0.8-a",
            title = "Native V7 Codec, Tiered In-Process Decoding & Offline MPL-2.0 Licences Viewer",
            highlights = listOf(
                "Added the native C++23 7ZLAF v7 chunked (Cov-LPC-36) JNI decoder (lib7zlaf_v7_jni.so) with static liblzma 5.8.5 across arm64-v8a, armeabi-v7a, x86_64, and x86 (API 26+).",
                "Added tiered standard-format in-process decoding: Android 17+ OS in-process software decoders (c2.android.inproc.* with float PCM for >16-bit audio), an isolated MPL-2.0 Symphonia 0.5.5 Rust/JNI engine (libzlaf_symphonia_jni.so) down to Android 8.0 AOSP (API 26) across 4 ABIs, and platform MediaCodec fallback.",
                "Added a standard-decoder backend selector (Auto / Prefer OS In-Process / Prefer Symphonia / Force Platform MediaCodec) and active decoder telemetry readout in Developer options.",
                "Added a searchable, 100% offline Open-source licences viewer with component cards, expandable verbatim MIT / 0BSD / Apache-2.0 / MPL-2.0 licence texts, transitive Cargo crate attributions, and MPL-2.0 §§3.1–3.2 source retrieval instructions.",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.7-a+",
            title = "Companion Release Version Bump for 7ZLAF Studio 0.0.6.2-b4",
            highlights = listOf(
                "Synchronised companion Android version bump for desktop 7ZLAF Studio 0.0.6.2-b4 (versionCode 9, 7ZLAF-Player-V0.0.0.7-a-plus.apk).",
                "Note: the deduplicated Now Playing provenance badge (<rate> kHz • <bit>-bit · <V6 mode>) originally shipped in 0.0.0.7-a (commit 304bd3d), not 0.0.0.7-a+.",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.7-a",
            title = "Android Auto, Media3 Notifications, Mixed-Format V6 & RGBA_F16 Dithered Backdrop",
            highlights = listOf(
                "Added Android Auto integration via MediaLibraryService with a browse tree, voice search, caller verification, and car head-unit audio focus handling.",
                "Restored Media3 playback notifications and lock-screen transport controls with consistent session command availability.",
                "Added progressive zero-copy non-.7zlaf decoding and all-format next-track prefetch for lower startup latency and smoother transitions.",
                "Upgraded the spectrum visualiser to 60–120 FPS interpolated updates and replaced opaque idle background slots with subtle translucent baseline ticks centred cleanly under the cover art.",
                "Added lossless mixed-format 7ZLAF v6 album playback without resampling or bit-depth padding, preserving each track's native format.",
                "Refined Now Playing UI (64 dp Play/Pause, 52 dp Prev/Next, 44 dp Loop/Shuffle toggles with explicit active highlights and Loop mode badges, frosted 44 dp Queue pill, two-line title, permanent Artist • Album line with dedicated format/provenance pill, and balanced seek/volume spacing) plus portrait 360x640 linear-light RGBA_F16 backdrop blur with highlight knee compression, chroma boost, and API 33+ AGSL triangular-PDF dithering.",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.6-a+",
            title = "OLED Black Mode, Anti-Banding Float Blur, Collapsible Queue & 10x Faster Decode",
            highlights = listOf(
                "Accelerated .7ZLAF v5/v6 playback startup by ~10-13x by skipping redundant inner 7ZART inflation during audio decode and moving ArtworkCompactor off the critical path, paired with a VSync-paced 15-band spectrum visualiser, multi-track mmap/Binder/FD crash fixes, and Loop ONE prefetched-PCM retention.",
                "Redesigned collapsible Queue sheet (Split / Expanded / Collapsed full-screen) featuring a prominent NOW PLAYING hero card, UP NEXT and EARLIER dividers, LRU-cached cover-art thumbnails, and live vertical drag-to-reorder handles.",
                "Added quad-tap Version unlock in About 7ZLAF Player for Developer options, introducing pure #000000 pixel-off OLED Black mode across all Android 8.0+-16+ dark design schemes (preserving Light mode) and high-contrast SettingsFilterChip selection chips.",
                "Ported desktop experimental controls to Developer options: 384x384 32-bit float 4-pass B-spline blurred album-art backdrop (4-24 px) with pre-composited float scrim, monochromatic TPDF IGN anti-banding dither, and 1:1 screen-space dither shader; 420/520 ms Now Playing cover and backdrop dissolves; directional shared-axis screen and queue transitions; 24-bin dual-hue visualiser colours; proportional UI scale (90%-125%); direct DSP bypass; V6 chunk CRC-32 toggle; and live session diagnostics & hardware inventory.",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.6-a",
            title = "7ZLAF v6 Album Containers, Gapless Playback & ReplayGain 2.0",
            highlights = listOf(
                "Added pure-Kotlin 7ZLAF\\x06 Album container support with positional FileChannel reads, IEEE CRC-32 header and chunk validation, and schema_version=1 JSON manifest parsing (zero full-file heap load).",
                "Added streaming per-track decoding for both wrapped 7ZLAF\\x05 track frames and native 'Z','C','K',0x06 V6 chunks (Constant, BytePlanes, and LPC+LMS+Rice with raw or XZ payloads and L/S, R/S, M/S stereo decorrelation), plus LRU-cached deduplicated cover art.",
                "Expanded multi-track Album containers into persistent virtual #track=N queue entries with safe handling for '#' in filenames and seamless gapless AudioTrack transitions + live Media3 metadata/artwork updates across adjacent tracks.",
                "Added opt-in ReplayGain 2.0 (Off / Auto / Track / Album) with peak-based clip prevention and a compact-touch Track | Album segmented scrubber toggle with boundary tick marks.",
            ),
        ),
        ReleaseEntry(
            version = "0.0.0.5-a",
            title = "Universal Hardware-Aware Decode, Android 8+–16+ Design Schemes & Hi-Res Hardening",
            highlights = listOf(
                "Universal hardware-aware progressive .7ZLAF decode (1..128+ cores): runtime /proc & /sys EAS CPU capacity, affinity, and live ART/OS RAM discovery scaling dynamically across homogeneous, 4-core, and big.LITTLE / Prime+Mid+Little SoCs.",
                "Pipelined streaming LZMA2 inflation with concurrent Rice early-start, 64 KiB slice buffering, zero-allocation fused LMS + Cross-FIR + LPC + PCM reconstruction, and zero-copy SAF FileDescriptor mmap (4.38x faster time-to-first-audio on HiBy M500).",
                "Full compatibility with Android 8.0+ to 16+ design schemes (Auto OS match, Material 3 Expressive, Material You Dynamic Monet, Material 3 Classic, Google Material 2, Android 9 Pie, Material 1 Quantum Paper, and Holo Classic heritage), each with System, Light, and Dark modes, adaptive system-bar contrast, era-accurate shapes, and interactive dual-mode visual preview selection cards.",
                "Unified hierarchical Android Settings menu with live Search settings pill bar and dedicated Display & appearance, Playback, Audio & equalizer, Security & privacy, Software changelog, About 7ZLAF Player, and Open-source licences sub-pages.",
                "Eliminated OutOfMemoryError on full-length and Hi-Res (96 kHz / 24-bit) .7ZLAF and WAV/FLAC tracks via disk-streamed PCM, bounded 7ZART v1-v3 / Rice k <= 32 hardening, and R8 release minification.",
                "Dedicated URGENT_AUDIO AudioTrack writer (>= 1.0 s buffer, zero AudioFlinger underruns), pause/resume zero- and partial-write parking (fixing One UI / Android 15-16 pause jump-to-end), extrapolating Media3 PositionSupplier, paused-seek retention, started-service rotation survival, and responsive compact-DAP & tablet layouts.",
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
                "Added full open-source licence summary and bundled OPEN_SOURCE_LICENSES.txt viewer (MIT first-party with caveats, 0BSD XZ for Java 1.12, Apache-2.0 AndroidX/Compose/Media3/Kotlin) to the About page.",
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

    /**
     * Returns the most recent Android release entry from [RELEASES].
     *
     * @return The first (newest) [ReleaseEntry] in [RELEASES].
     */
    fun latest(): ReleaseEntry = RELEASES.first()

    /**
     * Renders the complete release history as a plain-text changelog separated by blank lines.
     *
     * @return Multi-line text formatted as `v<version> — <title>` followed by `•`-prefixed highlights.
     */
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
