<p align="center">
  <img src="assets/7zlaf-studio-icon.png" alt="7ZLAF Studio logo" width="200">
</p>

# 7ZLAF Studio

7ZLAF Studio is a desktop music player, audio CD ripper, and lossless audio encoder built around the custom `.7ZLAF` format. It combines a play queue, spectrum visualiser, 10-band equaliser, album-art and tag tools, hardware C2 optical ripping, and single-track, batch, or single-file album conversion in a native **C11/C++23** application.

The latest **published** GitHub Release is **[v0.0.6.1](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1)** (with Android **`0.0.0.5-a`**). On `master`, this repository currently stages **`0.0.7.0-b4`** (Windows MSI `ProductVersion` **`0.7.3`**, Linux AppStream **`0.0.7.0~b4`**) alongside companion Android player **`0.0.0.8-a`** (`versionCode 10`, `7ZLAF-Player-V0.0.0.8-a.apk`) — not yet published as a GitHub Release. It is powered by the toolkit-free `zlaf_studio_logic` + `lib7zlaf` engine and the **Slint** (`Royalty-Free Desktop 2.0`, `AboutSlint`) desktop UI — keeping first-party code MIT-licensed (see [ADR-002](docs/adr/ADR-002-slint-desktop-ui.md)) and packaging Windows strictly as **MSI only**. The legacy Python-era **v0.0.5.37** archive remains available on [GitHub Releases](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.37-r2).

### `0.0.7.0-b4` highlights *(staged on `master` — not yet published)*
- **b3 failure-hunt fix stack (`DEF-02`..`DEF-13`):** lands the b3 failure-hunt defect batch — decoder bounds and sample-rate limits, unique-tmp publish fallbacks that no longer fail the whole encode at publish time, read-only attribute preservation across container publishes, and the related decoder/library fixes found hunting b3's failure modes.
- **Warn-on-decode & v8 single-track integrity trailer:** the CLI now warns when decoding a v5/v8 single-track file that stores no integrity checksum (exit code unchanged), and v8 single-track files gain an optional 40-byte `7ZLAFSHA` trailer storing the decoded PCM's SHA-256 — a mismatch exits with rc=3 (the Android player plays v8 singles but does not yet compare the trailer).
- **Album merge_fast u64-wrap OOB fix & artwork DoS guards:** subtraction-form bounds checks reject crafted chunk/artwork offsets wrapping near 2^64 instead of reading out of bounds, wrapped artwork blobs are skipped cleanly, and huge `byte_length` spans (e.g. 2^40) are rejected as corrupt in edit/unpack; covered by new bounds-regression tests.
- **2 Jan follow-on fixes:** the Linux portability fix for the unique-tmp fallback (`getpid` + `steady_clock` instead of Windows-only calls), the merge regression-test dangling-`c_str` fix (Linux CTest), and the v6 decorr signed-overflow fix found by the CI fuzzer — crafted v6 files with residuals near the int64 extremes are now rejected as corrupt instead of invoking undefined behaviour, with the fuzzer's crash input regression-tested. **DEF-01 remains investigated-not-fixed with crash dumps armed.**
- **Synchronised `0.0.7.0-b4` desktop identity:** Desktop application, `lib7zlaf`, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronise to `0.0.7.0-b4` (MSI `ProductVersion` `0.7.3`, Linux AppStream `0.0.7.0~b4`, Flatpak-only Linux releases, companion Android `0.0.0.8-a` / `versionCode 10` / `7ZLAF-Player-V0.0.0.8-a.apk`).

### `0.0.7.0-b3` highlights *(superseded draft — not published)*
- **libbamboozmr (BZMR) codec cutover:** vendored libbamboozmr replaces liblzma everywhere on the C/C++ side (86-file hash-verified snapshot at `third_party/pandaco-lzma/`, static `bamboozmr` CMake target on root + Android); v8 is the only written encode format (wire magic `7ZLAF\x08`, BZMR payloads, CRC-64 trailer, optional `pcm_sha256` manifest key), v5/v6/v7 remain readable through the single `pandaco_decode` entry point, and the symbol audit shows zero `lzma_*` API/linkage.
- **Blocker-B1 re-vendor & encode cancel restored:** the B1 encode-cancel fix is re-vendored from the library tree (exactly-one-file delta, 85/85 hash-verified) and the codec shim's `eo.cancel = NULL` workaround is removed — the live cancel pointer is wired through to `pandaco_encode` (mid-encode cooperative cancel restored), covered by the library's t22 and a new 7ZLAF-side shim regression test.
- **Synchronised `0.0.7.0-b3` desktop identity:** Desktop application, `lib7zlaf`, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronise to `0.0.7.0-b3` (MSI `ProductVersion` `0.7.2`, Linux AppStream `0.0.7.0~b3`, Flatpak-only Linux releases, companion Android `0.0.0.8-a` / `versionCode 10` / `7ZLAF-Player-V0.0.0.8-a.apk`).

### `0.0.7.0-b2` highlights *(superseded draft — not published)*
- **Headphone lockup & UI-thread stall fixes:** Offloads WASAPI open/negotiation and device handback off the UI thread with bounded timeouts, fixes the Windows WASAPI `dev_q` EOF auto-advance stall, and clears stale Now Playing state on playback errors.
- **Native AIFF/AIFC, Ogg Vorbis & Ogg Opus decoders:** Adds permissive MIT `aiff_reader`, MIT/Unlicense `stb_vorbis.c` v1.25, and BSD-3-Clause `xiph/opus` v1.5.2 (zero GPL/LGPL/FFmpeg), plus MP3/AIFF duration probing and fast streaming M4A probing.
- **Five Library views & live search:** Distinct Music, Album, Artist (+ drill-down), Genre (+ drill-down), and Playlist views with live search filtering and crisp `app-emblem` placeholders.
- **Synchronised `0.0.7.0-b2` desktop identity:** Desktop application, `lib7zlaf`, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronise to `0.0.7.0-b2` (MSI `ProductVersion` `0.7.1`, Linux AppStream `0.0.7.0~b2`, Flatpak-only Linux releases, companion Android `0.0.0.8-a` / `versionCode 10` / `7ZLAF-Player-V0.0.0.8-a.apk`).

### `0.0.7.0-b1` highlights *(superseded draft — not published)*
- **Slint V6 desktop UI overhaul:** Introduces 4 cohesive V6 themes, a wordmark-free `app-emblem`, 33 monochrome V6 SVG icons, the Right-Rail 4-theme Visualiser, refreshed Queue and Album library views, and Mini/Fullscreen V6 parity.
- **Fixes & V7 workflow polish (`#76`–`#86`):** Adds Album Tools universal V7 pack and fast probe, bit-perfect hardware volume handling, V7 chunk streaming and Enhanced CD TOC stability, Windows/Linux audio handback and seek watchdog improvements, V7 Now Playing readout, compression profiles across all encoding surfaces, a unified **Settings > Conversion** V7 selector, 6-stage V7 verbosity, and responsive `860×620` Settings layouts at `150%`/`200%` scaling.
- **Synchronised `0.0.7.0-b1` desktop identity:** Desktop application, `lib7zlaf`, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronise to `0.0.7.0-b1` (MSI `ProductVersion` `0.7.0`, Linux AppStream `0.0.7.0~b1`, companion Android `0.0.0.8-a` / `versionCode 10` / `7ZLAF-Player-V0.0.0.8-a.apk`).

### `0.0.6.2-b5` highlights *(earlier staged preview)*
- **Unified chunked `7ZLAF\x07` (Cov-LPC-36) codec & CLI:** Adds the `7ZLAF\x07` / `ZCK\x07` container codec with 64-byte CRC-32 header, 32-byte `O(1)` seek table, `Cov-LPC-36/48/64` + cross-FIR + Sign-LMS predictors, chunk-bounded LZMA2, runtime AVX2/SSE4.1/scalar dispatch, mmap/POSIX FD random-access reader, parallel chunk encode/decode, and `7zlaf-cli` `--v7` / `--chunk-ms` / `benchmark-v7`.
- **Universal V7 playback & opt-in Developer Mode V7 encoders:** Always enables `7ZLAF\x07` single-track and Album playback, gapless transitions, `O(1)` seeking, and `7ZLAF v7 · ZCK v7 (Cov-LPC-36)` readout (honouring `developer/v7_decode_workers`), while gating experimental V7 encoders behind quad-tap **Developer options** in Single-track, Batch, CD ripper, and Album Tools.
- **Settings info popups & System info layout (`#72`, `#73`, `#74`):** Restores the soft-focus artwork blur description (`#72`), reflows the System info header and responsive action buttons (`#73`), and enables single-click/tap switching between `SettingInfoIcon` popups inside the viewport with light-dismiss fallthrough (`#74`). *(PRs `#69`, `#70`, and `#71` landed in `0.0.6.2-b3`.)*
- **Companion Android player `0.0.0.8-a` (`versionCode 10`):** Adds the isolated MPL-2.0 Symphonia Rust/JNI crate (API 26, 4 ABIs) and API-26-safe `c2.android.inproc` prober with decoder preference (`7ZLAF-Player-V0.0.0.8-a.apk`).
- **Synchronised `0.0.6.2-b5` desktop identity:** Desktop application, `lib7zlaf`, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronise to `0.0.6.2-b5` (MSI `ProductVersion` `0.6.23`, Linux AppStream `0.0.6.2~b5`, Android `0.0.0.8-a` / `versionCode 10` / `7ZLAF-Player-V0.0.0.8-a.apk`).

### `0.0.6.2-b4` highlights *(earlier staged preview)*
- **Touch- & keyboard-accessible Settings info icons (`#69`):** Replaces hover-only Settings helper tooltips with `OrchidIcons.info` `SettingInfoIcon` buttons opening on hover, click, tap, and `Enter`/`Space`, with `Escape`, light-dismiss, scroll, tab, and reset close paths plus `accessible-description` exposure.
- **About `&` fix & drag-driven album scrubber track bubble (`#70`, `#71`):** Fixes literal `&&` in `About 7ZLAF Studio` Beta 3 history (`Windows SPTD & Linux SG_IO`), and adds a thumb-following per-marker `[start, end)` track bubble and press-on-marker drag-to-scrub in `album_scrubber.slint` (preserving click-to-jump and `#52` cancel-before-button handling).
- **Release tag-push rebuild protection:** Removes `on.push.tags: ['v*']` from `release-packages.yml` so publishing a vetted GitHub Draft release no longer triggers a redundant rebuild and `--clobber` asset re-upload.
- **Companion Android player `0.0.0.7-a+` (`versionCode 9`):** Synchronised companion release (`7ZLAF-Player-V0.0.0.7-a-plus.apk`) carrying Android Auto `MediaLibraryService`, restored Media3 notifications, `60–120 FPS` visualiser, mixed-format v6 playback, progressive zero-copy `StandardAudioDecoder`, `RGBA_F16` + AGSL dithered backdrop blur, and deduplicated Now Playing provenance badge.
- **Synchronised `0.0.6.2-b4` desktop identity:** Desktop application, `lib7zlaf`, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronise to `0.0.6.2-b4` (MSI `ProductVersion` `0.6.22`, Linux AppStream `0.0.6.2~b4`, Android `0.0.0.7-a+` / `versionCode 9` / `7ZLAF-Player-V0.0.0.7-a-plus.apk`).

### `0.0.6.2-b3` highlights *(earlier staged preview)*
- **Settings hover tooltips & row-height fix:** Moves permanent Settings helper text across all 8 tabs into an unclipped floating hover tooltip card (retaining Discogs attribution and 1-line audio status) and fixes `ControlledCheckBox` row-height overlaps.
- **Full-window edge-to-edge backdrop:** Promotes the blurred album-art backdrop and Aero light shafts to the root shell surface with frosted translucent chrome bands (fixing Linux 16:10 transport-dock cut-offs).
- **Visualiser `Audible:` sync & `#52` touch-cancel fix:** Fixes gapless v6 `Audible:` timer clamping in `Track` / `Album` modes and handles `PointerEventKind.cancel` before left-button filtering across sliders and queue drag handles.
- **Lossless mixed-format `7ZLAF\x06` compilations:** Packs, merges, unpacks, verifies, and plays mixed sample-rate / bit-depth / channel compilation albums bit-exactly with zero silent resampling or bit padding (`ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS`, split-WAV export, wall-clock album scrubber).
- **Companion Android player `0.0.0.7-a` (`versionCode 8`):** Adds Android Auto `MediaLibraryService` (`Queue` / `Albums`, `AudioFocusRequest`, signing-cert verification), restores Media3 playback notifications, overhauls Now Playing UI & `360×640` `RGBA_F16` + AGSL dithered blur, adds `60–120 FPS` interpolated visualiser clock, mixed-format v6 playback, progressive zero-copy `StandardAudioDecoder`, and all-format prefetch.
- **Synchronised `0.0.6.2-b3` desktop identity:** Desktop application, `lib7zlaf`, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronise to `0.0.6.2-b3` (MSI `ProductVersion` `0.6.21`, Linux AppStream `0.0.6.2~b3`, Android `0.0.0.7-a` / `7ZLAF-Player-V0.0.0.7-a.apk`).

### `0.0.6.2-b2` highlights *(earlier staged preview)*

- **Now Playing codec provenance & compression metrics:** The Slint Music player surfaces live codec and encoder-provenance details alongside start-to-finish compression-metrics lines (`Audio: PCM -> compressed (-XX.X%) | Art [...] | kbps`) backed by exact per-track `ZCK\x06` and wrapped-v5 chunk byte accounting via `zlaf_album_get_chunks_file()`.
- **Live 6-stage encoding pipeline stepper & granular progress telemetry:** Displays real-time monotonic `ZLAF_PHASE_*` stage progress events across Single track, Batch converter, `7ZLAF\x06` Album Pack/Merge/Unpack wizard, and CD ripper, with synchronous completion log draining.
- **49-toggle Settings & Batch converter remediation:** Wires all 16 previously unwired Settings toggles (Batch/Single art & sidecar, Metadata apply tags/art, Folder queue autoload, live daily diagnostics log auto-export, cross-tab pinned terminals), unifies `conversion/sidecar_cover_art`, replaces Batch and CD ripper checkboxes with cobalt `ControlledCheckBox` bindings, adds Batch tag-override gating, and resets all 31 legacy toggle keys cleanly.
- **Companion Android player `0.0.0.6-a+` (`versionCode 7`):** Adds ~10–13× faster `.7ZLAF` v5/v6 decode, multi-track mmap/Binder/FD and `Loop ONE` PCM-retention fixes, redesigned collapsible Queue with `NOW PLAYING` hero card, cover thumbnails, and drag-reorder, quad-tap **Developer options** with pure `#000000` **OLED Black mode**, `384×384` float B-spline anti-banding blur with TPDF IGN dithering, `420/520 ms` artwork/backdrop dissolves, directional shared-axis transitions, dual-hue visualiser colours, `90%–125%` UI scale, direct DSP bypass, V6 chunk CRC-32 toggle, and live diagnostics.
- **Synchronised `0.0.6.2-b2` desktop identity:** Synchronises desktop application, `lib7zlaf`, benchmark, MusicBrainz User-Agent, and Windows PE version identity to `0.0.6.2-b2` (Windows MSI `ProductVersion` `0.6.20`, Linux AppStream `0.0.6.2~b2`, companion Android Player `0.0.0.6-a+` / `7ZLAF-Player-V0.0.0.6-a-plus.apk`).

### `0.0.6.2-b1` highlights *(staged history — not yet published)*

- **Single-file Album `.7ZLAF` v6 containers (`7ZLAF\x06`) & random-access `ZCK\x06` chunks:** Packs multi-track albums into one seekable container with a CRC-32–protected 64-byte header, 20-byte chunk seek table (`65,536`-frame default, `16..262,144`-frame range, `16 MiB` inner-payload cap), content-addressed deduplicated cover-art blobs (FNV-1a 64-bit hash + byte comparison), non-throwing JSON manifest validation, per-chunk IEEE CRC-32 verification (`7zlaf-cli verify --quick` for header + manifest only), and SHA-256 PCM digests on decoded virtual tracks.
- **Zero-seek gapless playback & `Track | Album` scrubber:** Ring-buffered contiguous decoding drives sample-accurate audible boundary transitions across the play queue row, Now Playing metadata, shared `512 px` blurred cover-art backdrop, Windows SMTC, and Linux MPRIS2 (`org.mpris.MediaPlayer2.zlaf_studio`). The bottom transport dock adds a toggleable **`Track | Album`** scrubber with clickable chapter markers and hover tooltips (up to 24 marker hitboxes on wider windows).
- **ReplayGain 2.0 & `-0.3 dBFS` true-peak limiter:** Built-in ITU-R BS.1770-4 / EBU R128 loudness analyser (`-18.0 LUFS` target) supports `Off`, `Auto (Album / Track)`, `Track`, and `Album` modes with a linked 4× Catmull-Rom `-0.3 dBFS` true-peak limiter in shared desktop output — strictly bypassed in WASAPI/ALSA Exclusive and direct CD DSP-bypass modes.
- **Zero-re-encode album tooling & live in-place editing:** `7zlaf-cli pack` / `unpack` and Studio's **Pack / Unpack Album Wizard** (`AlbumToolsDialog`) merge or split `.7ZLAF` tracks without re-encoding audio. **Multi-Track Album Metadata & Artwork Editor** (`AlbumMetadataDialog`) and `7zlaf-cli edit` / `rg-tag` perform two-tier in-place edits (Tier 1 tail manifest rewrite; Tier 2 artwork garbage-collection compaction) and live `hot_swap_container_handle()` queue refreshes.
- **Mixed-mode playlists & missing-file recovery:** Saves and loads `.zlafpl` JSON and `#EXTZLAF:` `.m3u8` playlists combining standalone tracks and album virtual tracks (`#track=N`), displays `Single` / `Album #NN` queue badges with gapless group connectors, and offers 3-tier missing-file recovery plus one-click batch **`Relink...`**.
- **Native RFC 9639 FLAC, RF64 WAV & Red Book `.cue` I/O:** Adds a first-party MIT RFC 9639 FLAC reader, transparent 64-bit RF64 (`ds64`) WAV reading/writing for > 4 GiB albums, and Red Book `.cue` import/export (including Track 01 `INDEX 00` HTOA preservation) via `7zlaf-cli encode|convert <file.cue|dir> <out.7zlaf> --single-file [--keep-htoa]`, `7zlaf-cli decode <album.7zlaf> <out.wav|out_dir> [--cue|--split]`, the CD Ripper, and the Batch Converter.
- **Interactive DOS-style CLI shell, uninstallers & HiDPI scaling:** `7zlaf-cli shell` (or bare TTY invocation) provides an interactive DOS-style menu alongside per-command `--help`, strict argument validation, and `completion <bash|zsh|fish|powershell>`. Both `7ZLAF-Studio-Uninstall.ps1` and `7ZLAF-Studio-Uninstall.sh` open interactive DOS-style menus by default when run in a terminal (`#44`), and `Theme.ui-scale` clamps shell minimum sizes and modal dialogs so buttons remain reachable at 100%–200% scaling (`#55`).
- **Companion Android player `0.0.0.6-a` (`android/`):** Adds `7ZLAF\x06` / `ZCK\x06` album container decoding (`AlbumManifestParser`, `ZckV6ChunkDecoder`), virtual-track queue URIs, ReplayGain 2.0 playback normalisation, and album scrubber maths.

### `0.0.6.1` highlights *(latest published release)*

- **In-process C11/C++23 `lib7zlaf` engine (`include/`, `src/`, `apps/`):** Runs `.7ZLAF` v1–v5 multi-threaded decode, V6 CPU/RAM-bounded parallel encode (`v6_standard`, `v6_potato`, `v6_high`, `v6_experimental`, and `classic`), deterministic 1–10 local encoder benchmark, Cooley-Tukey/Bluestein FFT spectrum analyser, 10-band RBJ peaking biquad EQ, lock-free SPSC WASAPI Exclusive / Direct ALSA `hw:` bit-perfect audio engine, first-party multi-format tagger, strict-TLS WinHTTP/`libcurl` metadata lookup, and Win32 SPTD / Linux `SG_IO` hardware C2 optical ripping with zero Python or GPL runtime dependencies.
- **Bit-exact `7ZART` v1/v2/v3 cover art & dynamic theming:** Restores embedded `7ZART\x03` Baseline/Progressive JPEGs bit-for-bit, `7ZART\x02` planar art, `7ZART\x01` raw art, and sibling `cover.jpg`/`folder.jpg` images, driving shared `512 px` soft-blur backdrops across main and Full Screen views and dual-hue album-art visualiser re-colouring.
- **Full-featured Windows MSI wizard & Linux setup:** The Windows WiX v5 MSI (`0.6.18` in published `v0.0.6.1`; `0.6.19` in staged `0.0.6.2-b1`; `0.6.20` in staged `0.0.6.2-b2`; `0.6.21` in staged `0.0.6.2-b3`; `0.6.22` in staged `0.0.6.2-b4`; `0.6.23` in staged `0.0.6.2-b5`; `0.7.0` in `0.0.7.0-b1`; `0.7.1` in `0.0.7.0-b2`; `0.7.3` in staged `0.0.7.0-b4`; `0.7.2` in `0.0.7.0-b3`, upgrading `0.6.x` / `0.7.0` / `0.7.1` / `0.7.2` installs cleanly) lets users configure install and default output folders, shortcuts, `.7ZLAF` file associations, File Explorer folder context-menu integration, `7zlaf-cli.exe` (`PATH`), and initial theme/V6/CD defaults. On Linux (Wayland/X11), a fresh-install setup dialog configures output folders, translucency, PipeWire vs direct ALSA routing, and `~/.local/share` desktop integration without touching existing configs.
- **Android `0.0.0.5-a` companion player (`android/`):** Scales progressive `.7ZLAF` decode with pipelined LZMA2 + Rice early-start and zero-copy SAF `mmap`, streams Hi-Res PCM via `URGENT_AUDIO` `AudioTrack`, and supports Android 8–16+ themes (`Material 3 Expressive`, `Material You`, `Holo Classic`, and more).

## Screenshots

Captured from the v0.0.6.1 native C++23 Slint app on Windows 11 (maximised on a 2560×1440 display — see [docs/screenshots/README.md](docs/screenshots/README.md)). Main pages are a maximised 2560×1417 window, the mini player is 320×320, and full screen is 2560×1440. No music files or CD were loaded. Appearance and available devices depend on your system.

### Music player

![Music player](docs/screenshots/slint-win11-music-player.png)

### Play queue

![Play queue](docs/screenshots/slint-win11-play-queue.png)

### CD ripper

![CD ripper](docs/screenshots/slint-win11-cd-ripper.png)

### Single-track conversion

![Single-track conversion](docs/screenshots/slint-win11-single-track.png)

### Batch album conversion

![Batch album conversion](docs/screenshots/slint-win11-batch-converter.png)

### Metadata editor

![Metadata editor](docs/screenshots/slint-win11-metadata.png)

### Mini player

![Mini player](docs/screenshots/slint-win11-mini-player.png)

### Full screen

![Full screen](docs/screenshots/slint-win11-fullscreen.png)

### About

![About](docs/screenshots/slint-win11-about.png)

<details>
<summary>Settings tabs</summary>

### Appearance

![Settings — Appearance](docs/screenshots/slint-win11-settings-appearance.png)

### Playback

![Settings — Playback](docs/screenshots/slint-win11-settings-playback.png)

### CD ripper

![Settings — CD ripper](docs/screenshots/slint-win11-settings-cd-ripper.png)

### Conversion

![Settings — Conversion](docs/screenshots/slint-win11-settings-conversion.png)

### Batch converter

![Settings — Batch converter](docs/screenshots/slint-win11-settings-batch-converter.png)

### Metadata

![Settings — Metadata](docs/screenshots/slint-win11-settings-metadata.png)

### Diagnostics

![Settings — Diagnostics](docs/screenshots/slint-win11-settings-diagnostics.png)

### System info

![Settings — System info](docs/screenshots/slint-win11-settings-system-info.png)

</details>

## Features

- **Playback, album containers & queue:** Open individual files, folders, single-file `.7ZLAF` v6 album containers, or mixed-mode `.zlafpl` / `#EXTZLAF:` `.m3u8` playlists; manage the play queue with `Single` / `Album #NN` badges, gapless connectors, and batch **`Relink...`** recovery; scrub with the toggleable **`Track | Album`** bar and chapter markers; shuffle, loop (`Off`, `Loop All`, `Loop One`), adjust volume, and control playback across main, **Mini player**, and **Full screen** views (with Windows SMTC, taskbar controls, and Linux MPRIS2).
- **Bit-perfect output, ReplayGain 2.0 & DSP:** Configure shared desktop routing or strict zero-fallback **WASAPI Exclusive** (Windows) / **Direct ALSA `hw:`** (Linux) bit-perfect hardware output in **Settings > Playback**, alongside ReplayGain 2.0 (`Off`, `Auto (Album / Track)`, `Track`, `Album`) with a `-0.3 dBFS` 4× true-peak limiter (bypassed in exclusive and direct CD DSP-bypass modes), a 10-band equaliser, and a live 60 FPS FFT visualiser (optionally re-coloured from album art and visible in Full Screen and Mini Player).
- **Lossless encoding (`v5`, V6 modes & `7ZLAF\x06` albums):** Convert WAV/RF64, native RFC 9639 FLAC, AIFF, MP3, M4A, OGG, and Opus into `.7ZLAF` v5 tracks or single-file `.7ZLAF` v6 albums (including Red Book `.cue` sheets with HTOA support) with SHA-256 PCM round-trip verification and V6 concurrency modes (`v6_potato`, `v6_standard`, `v6_high`, `v6_experimental`). Zero-re-encode `pack` / `unpack` works in both Studio (**Pack / Unpack Album Wizard**) and `7zlaf-cli`.
- **CD ripping:** Scan audio CDs, edit tags, choose Secure (paranoia re-read) or Fast/Burst mode, set drive offsets, probe hardware C2 error pointers, optionally verify/repair whole discs via CUETools Database (CTDB), output individual files or a single-file Album `.7ZLAF` v6 container, write rip logs, and load CDs into the player queue without auto-play.
- **Tags, artwork & in-place editing:** Edit standalone `.7ZLAF` metadata and cover art non-destructively, edit multi-track Album `.7ZLAF` containers live via two-tier in-place tail/GC rewrites (`AlbumMetadataDialog` or `7zlaf-cli edit` / `rg-tag`), restore `7ZART` artwork, or search iTunes, MusicBrainz / Cover Art Archive, and (with a personal token in **Settings > Metadata**) Discogs online.
- **CLI shell, diagnostics & benchmarks:** Run `7zlaf-cli shell` (or launch `7zlaf-cli` in an interactive terminal) for a DOS-style menu, use `<command> --help` or `completion <bash|zsh|fish|powershell>`, verify archives with `7zlaf-cli verify <file|dir> [--quick] [--tamper]`, inspect live logs and `lfreist/hwinfo` hardware inventories in **Settings > Diagnostics** and **Settings > System info**, and review codec/size comparisons in [docs/benchmarks/](docs/benchmarks/README.md) and [docs/PCM_BEFORE_LZMA2.md](docs/PCM_BEFORE_LZMA2.md).

## Install and run

Pre-built download links below point to **[v0.0.6.1](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1)**, the latest **published** GitHub Release (`0.0.7.0-b4` is staged on `master` and not yet published).

### Windows x64

1. Ensure the **Microsoft Visual C++ 2015–2022 Redistributable (x64) 14.44+** is installed (standard on updated Windows 10/11 systems; the MSI checks `msvcp140.dll >= 14.44.35207.0` up front on clean systems).
2. Download `7ZLAF-Studio-0.0.6.1-x64.msi` from the [v0.0.6.1 release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1).
3. Run the MSI to install for the current Windows user, then launch **7ZLAF Studio** from the Start menu (published `v0.0.6.1` uses MSI `ProductVersion` `0.6.18`, upgrading `0.6.x` installs; staged `0.0.7.0-b4` bumps this to `0.7.3`, after `0.7.2` in `0.0.7.0-b3`, `0.7.1` in `0.0.7.0-b2`, `0.7.0` in `0.0.7.0-b1`, `0.6.23` in `0.0.6.2-b5`, `0.6.22` in `0.0.6.2-b4`, `0.6.21` in `0.0.6.2-b3`, `0.6.20` in `0.0.6.2-b2`, and `0.6.19` in `0.0.6.2-b1`).
4. Uninstall via Windows Settings, or download `7ZLAF-Studio-Uninstall.ps1` from the release page and run `powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1` (opens an interactive DOS-style keyboard menu when run in a terminal without `-Yes` / `-DryRun` / `-NoUI`, or pass `-Purge` to remove leftover settings) to remove leftover installations cleanly; see [docs/INSTALLERS.md](docs/INSTALLERS.md).

### Linux x86_64 Flatpak (Wayland / X11)

> **Packaging note:** From `0.0.7.0-b1` onwards, Linux releases are **Flatpak-only** (`.flatpak` + `7ZLAF-Studio-Uninstall.sh`; no `.AppImage` release asset). The latest published release (**v0.0.6.1**) shipped both Flatpak and AppImage, so both commands remain below for that release.

Install Flatpak for your distribution, download `7ZLAF-Studio-0.0.6.1-x86_64.flatpak` from the [v0.0.6.1 release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1), and run:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user flathub org.freedesktop.Platform//25.08
flatpak install --user ./7ZLAF-Studio-0.0.6.1-x86_64.flatpak
flatpak run com.github.TenPandaBNM.ZLAFStudio
```

For the published **v0.0.6.1** release only, you can also download the legacy portable AppImage (`chmod +x 7ZLAF-Studio-0.0.6.1-x86_64.AppImage && ./7ZLAF-Studio-0.0.6.1-x86_64.AppImage`, or pass `--appimage-extract-and-run` without FUSE). To remove Flatpak installs (and any legacy AppImage installs or desktop associations) in one step, run `bash 7ZLAF-Studio-Uninstall.sh` (opens an interactive DOS-style menu in a terminal; add `--purge` to delete settings or `--no-ui` for non-interactive use); see [docs/INSTALLERS.md](docs/INSTALLERS.md).

### macOS and other environments

The source includes macOS paths (`drutil` / `cdparanoia`), but pre-built installers are currently published only for Windows x64, Linux x86_64, and Android.

## Getting started

### Play music

1. Open **Music player** and click **Add audio files** or **Add folder** (or open a single-file `.7ZLAF` v6 album container, `.zlafpl`/`.m3u8` playlist, or pass paths on the command line).
2. Double-click a track in **Play queue** to start playback. For Album `.7ZLAF` containers, toggle **`Track | Album`** on the bottom transport dock to scrub within the active track or across the whole album with clickable chapter markers. If a playlist references a moved file, click **`Relink...`** to reconnect all affected tracks in one step.
3. Use **Settings > Playback** to choose an audio output device, configure **ReplayGain 2.0** (`Off`, `Auto (Album / Track)`, `Track`, `Album`), and toggle **Bit-perfect output** (hardware exclusive mode bypasses EQ, ReplayGain, the true-peak limiter, and software volume).
4. Customise themes, blur, visualiser album-art colours, Full Screen/Mini Player visualiser overlay, and Mini Player auto-hide controls under **Settings > Appearance**.
5. Click **Artwork & tags** or open **Metadata** to view or edit tags and cover art (or open the **Multi-Track Album Metadata & Artwork Editor** for live in-place `.7ZLAF` v6 edits and ReplayGain 2.0 scanning).

Keyboard shortcuts outside text inputs: `Space` play/pause, `Left`/`Right` seek, `Up`/`Down` volume, `M` mute, `L` cycle loop mode, and `Esc` exit Full screen.

### Rip an audio CD

1. Insert an audio CD, open **CD ripper**, select your optical drive, and click **Load / scan audio CD**.
2. Review or edit track/album metadata, or use **Look up disc online** / **Manual online search...**.
3. Pick **Save WAV tracks to**, output format (`WAV`, per-track `.7ZLAF`, or single-file Album `.7ZLAF` v6), read mode, offset, C2, CTDB, and art options, then click **Rip selected tracks**.

### Convert audio

- **Single track:** Choose a source file, destination path, encoder backend (**Settings > Conversion**), and optional tag/art overrides, then click **Start conversion**.
- **Batch converter:** Choose an input folder and destination folder, configure subfolder/override/art options (or enable single-file Album `.7ZLAF` v6 output), and click **Start conversion**.
- **Pack / Unpack Album Wizard & CLI:** Merge a folder of existing `.7ZLAF` tracks into an Album `.7ZLAF` v6 container — or split one back out — with zero audio re-encoding via Studio's **Pack / Unpack Album Wizard** or `7zlaf-cli pack <input_dir> <output.7zlaf>` / `7zlaf-cli unpack <album.7zlaf> <output_dir>`. To pack a folder of WAV/FLAC files or a Red Book `.cue` sheet directly, run `7zlaf-cli encode <file.cue|dir> <out.7zlaf> --single-file [--keep-htoa]` (or `convert`), and export back with `7zlaf-cli decode <album.7zlaf> <out.wav|out_dir> [--cue|--split]`.

### Playback regression harness (native)

Build the native CLI (`7zlaf-cli`) first (`python scripts/build.py`), then run from the repository root:

```sh
python -m unittest discover -s tests/playback_harness -p test_playback.py -v
```

CI uses the software-clocked **null sink** via `7zlaf-cli --headless-playback-test <file> --sink null` (pass `--sink default` for a local hardware smoke check). Wrapper scripts exist at `tests/playback_harness/build_playback_linux.sh` and `tests\playback_harness\build_playback_windows.ps1`, and existing `.7ZLAF` albums can be checked with:

```sh
python tests/playback_harness/playback_real_files.py --sink null --rip-log "PATH_TO_RIP_LOG" "PATH_TO_ALBUM"
```

Frozen golden fixtures live under `tests/parity/fixtures/legacy_v0/`.

## Repository Layout & Build from Source

```text
7ZLAF-Studio-Portable/
├── LICENSE               # First-party project MIT License
├── NOTICE                # Third-party licence caveats, Slint RF & API notices
├── CMakeLists.txt        # Root C11/C++23 CMake project (lib7zlaf, 7ZLAF-Studio, 7zlaf-cli)
├── include/zlaf/         # Public C11 ABI headers (zlaf_core.h, zlaf_album.h)
├── src/                  # Core C11/C++23 lib7zlaf implementation
├── apps/
│   ├── studio/           # Native C++23 Slint desktop application (7ZLAF-Studio)
│   └── cli/              # Standalone command-line tool (7zlaf-cli)
├── assets/               # Icons, default album art, changelog_history.json & full-changelog.html
├── third_party/          # Pinned MIT lfreist/hwinfo builder & third-party license notices
├── android/              # Kotlin + Jetpack Compose Android player (gradle/libs.versions.toml)
├── packaging/
│   ├── windows/          # WiX v5 x64 MSI installer (build_msi.ps1, build_msi.wxs, WINDOWS_BUILD.md)
│   └── linux/            # Native Wayland/X11 Flatpak packaging (Flatpak-only from 0.0.7.0-b1; unshipped AppImage script retained)
├── scripts/              # build.py, sync_changelog.py, audit_artifacts.py, virustotal_gate.py, compare_flac.py
├── tests/
│   ├── cpp/              # C++23 lib7zlaf CTest verification suite
│   ├── parity/           # Native lib7zlaf parity, legacy_v0 fixtures, audit, changelog & installer tests
│   └── playback_harness/ # Native 7zlaf-cli headless playback harness (--sink null|default)
└── docs/                 # HOW_IT_WORKS.md, INSTALLERS.md, AI_DISCLOSURE.md, screenshots/, licensing/, audits/
```

- **Native C11/C++23 Desktop Build (`0.0.7.0-b4` staged on `master`):** requires CMake >= 3.22, Ninja, a C11/C++23 compiler, and Rust (or an installed Slint package). Build and run CTest with `python scripts/build.py --ui slint --test` (`auto` requires Slint; `--ui qt` / `win32` remain optional source-only tracks).
- **Windows MSI & Linux Packaging:** package the Windows MSI (`packaging\windows\dist\7ZLAF-Studio-0.0.7.0-b4-x64.msi`, `ProductVersion` `0.7.3`) with WiX CLI 5.0.2 and `packaging\windows\build_msi.ps1`. See [packaging/windows/WINDOWS_BUILD.md](packaging/windows/WINDOWS_BUILD.md) and [docs/INSTALLERS.md](docs/INSTALLERS.md).
- **Android Build (`android/`, `0.0.0.8-a`):** run `./gradlew :app:copyNamedDebugApk` inside `android/` (outputs `dist/7ZLAF-Player-V0.0.0.8-a.apk`). See [android/README.md](android/README.md).

For full architecture and implementation details across `lib7zlaf`, `7ZART` cover-art restoration, WASAPI/ALSA bit-perfect audio, C2 + CTDB ripping, the Slint Studio UI, Android, and packaging, see [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md).

### AI Disclosure

7ZLAF Studio was developed with assistance from multiple AI-powered development and research tools. AI systems were used to assist with tasks such as code review, debugging, documentation, architecture discussion, testing ideas, UI concepts, and general development support. Final design, implementation, review, testing, and release decisions remained under human control.

Confirmed from project records:
- GitHub Copilot (assistant commits and co-authored changes)
- GitHub Copilot Coding Agent (`copilot-swe-agent[bot]`)
- GitHub Copilot Code Review (`copilot-pull-request-reviewer[bot]`)
- GitHub Copilot Autofix (`Copilot Autofix powered by AI`)
- Cursor Agent (Cursor Cloud Agents)
- Gemini 4 Carbon

Manually declared AI systems:
- Gemini 4 Hydrogen
- Gemini 4 Neon
- Gemini 4 Carbon (also confirmed in project records)
- GrokBot

AI assistance does not imply ownership, endorsement, sponsorship, certification, partnership, or affiliation with any AI provider. References to specific AI systems are included solely for transparency regarding development tooling. Model usage may have varied over the project lifetime, and model availability, names, capabilities, and versions may change over time.

For the full disclosure, evidence inventory, release-notes text, and website documentation page, see [docs/AI_DISCLOSURE.md](docs/AI_DISCLOSURE.md) and [docs/ai-disclosure.html](docs/ai-disclosure.html).

## License & Third-Party Caveats

First-party source code, build/packaging scripts, documentation, and original visual assets in this repository are licensed under the **[MIT License](LICENSE)** (`Copyright (c) 2026 TenPandaBNM, AceHercules1196 and 7ZLAF Studio contributors`), subject to the scope and third-party caveats detailed in **[NOTICE](NOTICE)** and **[docs/licensing/THIRD_PARTY_LICENSES.md](docs/licensing/THIRD_PARTY_LICENSES.md)**:

- **Slint Desktop UI (`Royalty-Free Desktop 2.0`):** Default shipped desktop builds (`7ZLAF-Studio` on Windows x64 and Linux x86_64) statically link Slint under **Slint Royalty-Free Desktop 2.0** with mandatory **AboutSlint** attribution; first-party application code stays **MIT** ([ADR-002](docs/adr/ADR-002-slint-desktop-ui.md)). Optional `-DZLAF_STUDIO_UI=qt` source builds dynamically link unmodified Qt 6 shared libraries under **GNU LGPL v3.0**.
- **Permissive Bundled Libraries & Assets (governed by upstream terms):**
  - `libbamboozmr` (PandaCo, vendored `v0.1.0`; desktop + Android native static) — **MIT License**.
  - XZ for Java `1.12` (Android legacy Kotlin decode paths) — **Zero-Clause BSD (`0BSD`)** / Public Domain.
  - `lfreist/hwinfo` `2.0.0` (desktop static) — **MIT License**, with the embedded PCI ID database under **3-Clause BSD (`BSD-3-Clause`)**.
  - SVG Repo Orchid Line Interface Icons (`apps/studio/slint/icons/`) — **MIT License**.
  - AndroidX, Jetpack Compose, AndroidX Media3, and Kotlin libraries (`android/`) — **Apache License 2.0 (`Apache-2.0`)**.
- **OS & Platform Runtimes:** Windows APIs (WASAPI, Media Foundation, WinHTTP, DXGI, SPTD, WinRT SMTC) and Microsoft Visual C++ Runtime, Linux Wayland/X11/ALSA/PipeWire/`libcurl`/`SG_IO`, and Android platform `MediaExtractor`/`MediaCodec`/`AudioTrack` remain governed by their respective platform terms.
- **Online Metadata, Cover Art & Rip Verification:** Opt-in HTTPS queries to MusicBrainz (CC0 core / CC BY-NC-SA non-core), Cover Art Archive (per-image copyright), Apple iTunes Search API (Apple promotional API terms), Discogs (user-supplied personal access token; Discogs API Terms of Use at [discogs.com/developers](https://www.discogs.com/developers), "Data provided by Discogs" attribution with release links, cover images are Restricted Data), and CUETools Database (`https://db.cue.tools`; parity via `https://s3.amazonaws.com/p.cuetools.net/<id>`) remain subject to each provider's terms; retrieved metadata and artwork are not licensed under this repository's MIT License. This application uses Discogs' API but is not affiliated with, sponsored or endorsed by Discogs. 'Discogs' is a trademark of Zink Media, LLC.
