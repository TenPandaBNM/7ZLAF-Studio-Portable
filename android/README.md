# Android player

Open this directory in Android Studio with JDK 17. The project uses the Android
Gradle Plugin, Gradle wrapper, Kotlin Compose plugin, and SDK levels specified
in `gradle/libs.versions.toml`.

```bash
./gradlew :app:copyNamedDebugApk
```

The command writes a debug-signed APK to `dist/7ZLAF-Player-V0.0.0.8-a.apk`
with version `0.0.0.8-a` (`versionCode = 10`).

## Playback

Single-File Album `.7ZLAF` (`7ZLAF\x06`) containers open via positional
`FileChannel` reads (zero full-file heap load) with IEEE CRC-32 header/chunk
validation and `schema_version=1` JSON manifest parsing, expanding multi-track
containers into persistent virtual `#track=N` queue entries (with safe handling
for `#` in filenames). Per-track streaming supports both wrapped `7ZLAF\x05`
track frames and random-access `ZCK\x06` (`'Z','C','K',0x06`) V6 chunks
(Constant, BytePlanes, and LPC+LMS+Rice with raw or XZ payloads and L/S, R/S,
M/S stereo decorrelation) plus LRU-cached deduplicated cover art.

Adjacent tracks in an album container transition seamlessly via gapless
`AudioTrack` enqueueing with live `Media3` metadata and artwork updates. When
playing an album container, `PlayerScreen` shows a toggleable `Track | Album`
segmented scrubber with visual track-boundary tick marks along the rail.

Loop modes (Off / All / One), Fisher-Yates shuffle, volume and mute, and
lock-screen MediaSession controls stay in sync with in-app transport. The queue
list remains canonical while shuffle only permutes play order.

The player alternates the subtitle badge between album/year/genre, V6 encoder
provenance (when present), and decoded sample rate / bit depth.

## DSP

A 10-band RBJ peaking EQ (Studio band layout) runs in `AudioEngine` with a
zero-cost bypass when disabled or flat. **Settings → Audio & equalizer** also
provides opt-in **ReplayGain 2.0** loudness normalisation (`Off` / `Auto` /
`Track` / `Album`; `Auto` uses album gain sequentially inside multi-track
`7ZLAF\x06` albums and track gain otherwise) with peak-based clip prevention
(`Prevent clipping`) and smooth `tanh` soft peak limiting above `0.95 FS`
(`RbjPeakingEqualizer.softClip`), keeping a bit-exact bypass when unity or off.
`PlayerScreen` shows a 15-band log-frequency spectrum visualiser driven by
post-EQ mono samples (toggle in Settings).

## Tags

`.7ZLAF` v5 metadata and `7ZART` artwork can be edited and saved as a **new**
SAF document (`Save tagged copy`); the LZMA audio stream is never re-encoded.
Online lookup (opt-in) queries MusicBrainz, Cover Art Archive, and iTunes over
HTTPS only, with `User-Agent: 7ZLAF-Player/0.0.0.8-a` and ≥ 1100 ms spacing.

## Appearance

`Settings → Display & appearance` provides full compatibility across Android 8.0+
(`minSdk 26` through Android 16+) design languages, each with its respective
`System`, `Light`, and `Dark` modes and an interactive live visual preview card
for selecting any Android version's look:

- **Automatic (Match Android OS)**: Selects the native design scheme for the
  device's Android release automatically.
- **Material 3 Expressive (`Android 16+`)**: Expressive spring shapes, segmented
  card groups, pill switches, and dynamic wallpaper colours (tonal fallback on
  Android 8–11).
- **Material You (`Android 12 – 15`)**: Wallpaper-extracted Monet dynamic
  surfaces (Pixel tonal fallback on Android 8–11).
- **Material 3 Classic (`Android 12 – 15`)**: Static Material 3 tonal surfaces
  with 7ZLAF cyan-indigo accents independent of wallpaper.
- **Google Material 2 (`Android 10 – 11`)**: Google Blue & Teal surfaces
  introduced with Android 10 system-wide Dark/Light theme.
- **Android 9 Pie (`Android 9.0`)**: Pie pill controls and vibrant Pixel Blue /
  Mint card surfaces.
- **Material 1 Quantum Paper (`Android 8.0 – 8.1`)**: Classic Oreo / Lollipop
  `4 dp` Quantum Paper cards and Indigo/Teal bars.
- **Holo Classic (`Android 4.x` heritage)**: Sharp `2 dp` rectangular panels
  with `#33B5E5` / `#0099CC` Holo Blue highlights.

The Android app package is `com.github.tenpandabnm.zlafplayer`. It opens
`.7ZLAF`, WAV, FLAC, MP3, M4A, AAC, Ogg, Opus, AIFF and CAF files and folder
document trees through the Storage Access Framework. `.7ZLAF` decoding uses the
first-party hardware-aware progressive decoder (`HardwareCapabilities` +
`SevenZlafDecoder`, scaling dynamically across `1..128+` homogeneous, 4-core,
and big.LITTLE / Prime+Mid+Little cores and live heap/RAM headroom) with
`org.tukaani:xz` (0BSD); uncompressed WAV/AIFF/CAF use
`UncompressedAudioReader`; compressed standard formats use Android platform
`MediaExtractor` and `MediaCodec` (zero FFmpeg / copyleft runtime dependencies).

Playback uses a dedicated `THREAD_PRIORITY_URGENT_AUDIO` `AudioTrack` stream
with mono and stereo PCM (including Hi-Res `96 kHz / 24-bit` float output). Cover art
precedence is embedded `7ZART` in the track, then the validated `art_file`
sidecar (for example `cover.7zart`) in the same folder, then folder heuristics
(`cover.7zart`, `cover.jpg`, stem-matched images, and similar names discovered
during a folder-tree scan).

**SAF scope:** Opening a **folder** (`Open document tree`) retains tree access
so the player can list sibling files and decode external `.7zart` sidecars.
Opening **individual files** (`Open document`) keeps read access only to those
files; without a persisted tree URI the app cannot read sibling `art_file`
sidecars and will show the default placeholder unless artwork is embedded in
the track. Missing folder permission never crashes playback—the resolver
fails closed with a warning log and no cover image.

## Changelog

The full offline Android release history (`0.0.0.1-a` through `0.0.0.8-a`) is
bundled in `AboutChangelog.kt` and accessible directly in-app via **Settings
(`⚙️`) → Software changelog** (or **Settings → About 7ZLAF Player**):

- **`0.0.0.8-a`**: Synchronised companion release for desktop `7ZLAF Studio
  0.0.6.2-b5` (`versionCode 10`, `7ZLAF-Player-V0.0.0.8-a.apk`), adding the
  isolated MPL-2.0 Symphonia Rust/JNI crate (API 26, 4 ABIs) and the
  API-26-safe `c2.android.inproc` prober with decoder preference.
- **`0.0.0.7-a+`**: Synchronised companion release for desktop `7ZLAF Studio
  0.0.6.2-b4` (`versionCode 9`, `7ZLAF-Player-V0.0.0.7-a-plus.apk`), carrying
  the deduplicated Now Playing `<rate> kHz • <bit>-bit · <V6 mode>` provenance
  badge alongside the `0.0.0.7-a` Android Auto `MediaLibraryService`, Media3
  playback notifications, `60–120 FPS` visualiser, mixed-format v6 playback,
  progressive zero-copy decoder, and `RGBA_F16` + AGSL dithered backdrop set.
- **`0.0.0.7-a`**: Android Auto `MediaLibraryService` support (`Queue` /
  `Albums` SAF-free browse tree, `automotive_app_desc.xml` + `keep.xml`,
  signing-cert-verified `AutomotiveCallerVerifier`, cold-start `QueueStore`,
  voice search, `AudioFocusRequest` duck/pause/resume), restored Media3
  playback notifications & lock-screen transport, Now Playing circular
  `64/52/44 dp` transport & clean spectrum bars, frosted `Queue · N` pill,
  deduplicated format pill, `360×640` `RGBA_F16` + API 33+ AGSL dithered
  backdrop blur, `60–120 FPS` interpolated visualiser clock, mixed-format
  `7ZLAF v6` album playback, progressive zero-copy `StandardAudioDecoder`, and
  all-format prefetch.
- **`0.0.0.6-a+`**: ~10–13× faster `.7ZLAF` v5/v6 decode (skipping redundant inner
  `7ZART` inflation and moving `ArtworkCompactor` off the critical path),
  VSync-paced 15-band spectrum visualiser, multi-track mmap/Binder/FD crash fixes,
  and `Loop ONE` prefetched-PCM retention; redesigned collapsible Queue sheet
  (`Split` / `Expanded` / `Collapsed` full-screen) with `NOW PLAYING` hero card,
  LRU-cached cover thumbnails, and vertical drag-to-reorder handles; quad-tap
  `Version` unlock in **About 7ZLAF Player** for **Developer options** with
  pure `#000000` pixel-off **OLED Black mode** across all Android 8.0+–16+ dark
  schemes and high-contrast `SettingsFilterChip` chips; plus ported desktop
  experimental controls (`384×384` 32-bit float 4-pass B-spline blurred backdrop
  with pre-composited float scrim, monochromatic TPDF IGN anti-banding dither, and
  `1:1` screen-space dither shader, `420/520 ms` Now Playing cover and backdrop
  dissolves, directional shared-axis screen and queue transitions, 24-bin
  dual-hue visualiser colours, `90%–125%` UI scale, direct DSP bypass, V6 chunk
  CRC-32 toggle, and live session diagnostics & hardware inventory).
- **`0.0.0.6-a`**: Pure-Kotlin `.7ZLAF` v6 (`7ZLAF\x06`) Album container
  support with positional `FileChannel` reads, IEEE CRC-32 header and chunk
  validation, and `schema_version=1` JSON manifest parsing (zero full-file heap
  load); streaming per-track decoding for both wrapped `7ZLAF\x05` track frames
  and native `'Z','C','K',0x06` (`ZCK\x06`) V6 chunks (Constant, BytePlanes, and
  LPC+LMS+Rice with raw or XZ payloads and L/S, R/S, M/S stereo decorrelation)
  plus LRU-cached deduplicated cover art; persistent virtual `#track=N` queue
  entries (safe handling for `#` in filenames) with seamless gapless
  `AudioTrack` cross-track transitions and live `Media3` metadata/artwork
  updates; opt-in ReplayGain 2.0 (`Off` / `Auto` / `Track` / `Album`) with
  peak-based clip prevention (`Prevent clipping`) and soft peak limiting above
  `0.95 FS` in **Settings → Audio & equalizer**; and a compact-touch
  `Track | Album` segmented scrubber toggle with boundary tick marks.
- **`0.0.0.5-a`**: Universal hardware-aware progressive `.7ZLAF` decode pipeline
  (`1..128+` homogeneous, 4-core, and big.LITTLE / Prime+Mid+Little SoCs),
  pipelined streaming LZMA2 + Rice early-start, zero-copy SAF `mmap`,
  full Android 8.0+–16+ design scheme compatibility (`Auto`, `Material 3
  Expressive`, `Material You`, `Material 3 Classic`, `Google Material 2`,
  `Android 9 Pie`, `Material 1 Quantum Paper`, `Holo Classic`) with `System` /
  `Light` / `Dark` modes and interactive dual-mode visual preview selection
  cards, searchable hierarchical `Settings` menu (integrating `About 7ZLAF
  Player`, `Software changelog`, and `Open-source licences`), disk-streamed
  Hi-Res (`96 kHz / 24-bit`) PCM eliminating Dalvik heap OOMs, dedicated
  `URGENT_AUDIO` `AudioTrack` writer (`0` `AudioFlinger` underruns + pause/resume
  zero/partial-write parking), extrapolating `Media3` `PositionSupplier`,
  paused-seek retention, started-service rotation survival, responsive
  compact-DAP & tablet layouts, and R8 release minification.
- **`0.0.0.4-a`**: Loop/shuffle/volume/mute, 10-band RBJ peaking EQ, 15-band
  post-EQ spectrum visualiser, Settings screen, non-destructive `.7ZLAF` v5 SAF
  tag & `7ZART` writer, `art_file` / `.7zart` folder sidecars, V6 provenance
  badges, RAM budget guards, and opt-in HTTPS metadata lookup.
- **`0.0.0.3-a`**: Zero-copyleft platform `MediaExtractor` + `MediaCodec` +
  `UncompressedAudioReader` pipeline (all bundled FFmpegKit `.so` files removed)
  and full in-app open-source licence disclosures (`OPEN_SOURCE_LICENSES.txt`).
- **`0.0.0.2-a`**: Adaptive launcher icon, versioned
  `7ZLAF-Player-V<version>.apk` output naming, folder artwork heuristics, and
  unit test suite.
- **`0.0.0.1-a`**: Initial Kotlin + Jetpack Compose Android player port of 7ZLAF
  Studio with `.7ZLAF` v1–v5 & `7ZART` decoding, SAF queue persistence, `Media3`
  `MediaSession`, and Android 16+ Material 3 Expressive support.
