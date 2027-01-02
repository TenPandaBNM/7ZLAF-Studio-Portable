# 7ZLAF Studio (`0.0.7.0-b4`) — How It Works

7ZLAF Studio is a lossless audio compressor, desktop and mobile music player, real-time spectrum visualiser, 10-band equaliser, multi-format metadata/artwork editor, and Audio CD player/ripper built around the custom **`.7ZLAF`** (7-Zip Lossless Audio Format) single-track (`v1–v5`) and single-file multi-track album (`v6`) containers.

**Current Desktop Architecture (`0.0.7.0-b4`, staged on `master`):**
The primary desktop application (`7ZLAF-Studio.exe` on Windows x64, `7zlaf-studio` on Linux x86_64) is a **100% native C11/C++23 application** (`apps/studio/`) built over toolkit-free **`zlaf_studio_logic`** + **`zlaf_studio_platform`** and linked in-process against **`lib7zlaf`**. The **sole default ship UI on both Windows and Linux is Slint** under Royalty-Free Desktop 2.0 with `AboutSlint` attribution (first-party code stays MIT; see [ADR-002](adr/ADR-002-slint-desktop-ui.md)). Ultimate++ is retired/removed; optional `-DZLAF_STUDIO_UI=qt` / `win32` source builds remain reference-only ([ADR-001](adr/ADR-001-desktop-ui-toolkit.md) historical). Preferences migrate from legacy `QSettings` into atomic `settings.json`. *(The latest **published** GitHub Release remains `v0.0.6.1`.)*

---

## 1. Repository & Project Structure

- **`CMakeLists.txt`, `include/`, `src/`, `apps/` — Primary C11/C++23 Core Library (`lib7zlaf`), CLI & Slint Desktop Application (`0.0.7.0-b4`)**
  - `include/zlaf/zlaf_core.h`: Pure C11 ABI boundary (**88** `ZLAF_API` exports) exported by `7zlaf_core` (`7zlaf_core.dll` / `lib7zlaf_core.so`) with explicit `zlaf_free_*` ownership functions so `/MD` frontends and `/MT` static hardware libraries interoperate cleanly without CRT heap mismatches.
  - `include/zlaf/zlaf_album.h`: Pure C11 ABI header (**30** `ZLAF_API` exports) defining the frozen `.7ZLAF` v6 container constants, POD ABI structs, IEEE CRC-32 helpers, probe/verify APIs, `zlaf_album_get_chunks_file()` chunk inspection API, `ZCK\x06` chunk codec, pack/merge/unpack/export, two-tier in-place editing, ReplayGain 2.0 & limiter, streaming positional reader, RFC 9639 FLAC slice decoder, Red Book `.cue` parser, and image header sniffer.
  - `src/zlaf_encoder.cpp`: Multi-threaded C++23 `.7ZLAF` v5 & V6 (`v6_standard`, `v6_potato`, `v6_high`, `v6_experimental`, `classic`) lossless encoder with mandatory post-encode SHA-256 round-trip verification.
  - `src/zlaf_decoder.cpp`: Unified `.7ZLAF` v1–v5 multi-threaded decoder, bit-exact `7ZART` v1/v2/v3 lossless cover-art restorer, rich `Cov-LPC (...) [C-SIMD]` mode-label formatter, and zero-re-encode `.7ZLAF` v5 metadata/artwork updater.
  - `src/zlaf_v6_chunk.{hpp,cpp}`: Random-access `ZCK\x06` chunk codec (`16`-byte header, `1..262,144` frames per chunk, `65,536` default, `16 MiB` max inner payload, `1..8` channels, `8/16/24/32`-bit integer PCM) with stereo decorrelation (`Independent`, `Left/Side`, `Right/Side`, `Mid/Side`), `Constant` / `Byte-Planes` / `LPC+LMS+Rice` sub-modes, and raw or `.xz` LZMA2 compression.
  - `src/zlaf_album_container.cpp`: `.7ZLAF` v6 (`7ZLAF\x06`) container packer, zero-re-encode merger/unpacker, WAV/RF64 + `.cue` exporter, content-addressed cover-art deduplicator (FNV-1a 64-bit hash + exact byte equality), two-tier in-place metadata/artwork editor (Tier 1 tail manifest rewrite; Tier 2 artwork garbage-collection compaction), positional streaming reader, and CRC-32 verifier (`zlaf_album_verify_file`).
  - `src/zlaf_json.{hpp,cpp}`: Non-throwing first-party JSON parser, serialiser, and `.7ZLAF` v6 manifest schema validator.
  - `src/r128_replaygain.{hpp,cpp}`: First-party ITU-R BS.1770-4 / EBU R128 ReplayGain 2.0 loudness meter (`-18.0 LUFS` reference, streaming `Meter` accumulator for album-wide gating) and linked multi-channel 4× Catmull-Rom true-peak limiter (`-0.3 dBFS` default ceiling, 5 ms gain smoother).
  - `src/flac_reader.{hpp,cpp}`: First-party MIT RFC 9639 FLAC probe & slice decoder (`1..8` channels, `8/16/24/32`-bit, `CONSTANT`/`VERBATIM`/`FIXED`/`LPC`, Rice/Rice2, stereo decorrelation, Vorbis comments, `PICTURE`, and `SEEKTABLE` positional seek).
  - `src/wav_io.{hpp,cpp}` & `src/cue_wav_codec.cpp`: RIFF WAV and transparent 64-bit **RF64 (`ds64`)** header/slice reader and writer (auto-upgrades above `0xFFFFFF00` bytes or when `force_rf64` is set), plus Red Book `.cue` sheet parsing/export including Track 01 `INDEX 00` HTOA handling.
  - `src/media_tags.cpp`: First-party, GPL-free multi-format metadata & cover-art reader/writer supporting `.7ZLAF` v5, RIFF WAV (`LIST/INFO` + `ID3 `), FLAC (`VORBIS_COMMENT` + `PICTURE`), MP3 (`ID3v2.3`/`ID3v2.4` `APIC`), M4A/MP4 (`ilst` with exact `stco`/`co64` chunk-offset recalculation), Ogg Vorbis, and Opus (`METADATA_BLOCK_PICTURE`).
  - `src/audio_decode_any.cpp`: Native RIFF/RF64 WAV and RFC 9639 FLAC decoding plus OS codec decoding (Windows Media Foundation `IMFSourceReader` for MP3, M4A/AAC, Ogg, Opus, WMA, AIFF) with automatic sibling folder cover-art (`cover.jpg`/`folder.jpg`) fallback.
  - `src/audio_backend.cpp` & `src/audio_ring.cpp`: Lock-free single-producer/single-consumer (SPSC) ring-buffer audio engine driving Windows WASAPI (shared & strict bit-perfect exclusive) and Linux ALSA (`libasound.so.2` direct `hw:CARD=...,DEV=...` bit-perfect & shared), bypassing all software DSP in exclusive and direct CD DSP-bypass modes.
  - `src/spectrum.cpp`: Dependency-free Cooley-Tukey radix-2 + Bluestein chirp-Z FFT spectrum analyser producing 15 logarithmic stereo-preserving bands (20 Hz – 20 kHz, Hann window, -72 to 0 dBFS).
  - `src/cd_optical.cpp` & `src/ctdb_verify.cpp`: Native Win32 (`IOCTL_CDROM_READ_TOC_EX`, `IOCTL_CDROM_RAW_READ`, `IOCTL_SCSI_PASS_THROUGH_DIRECT` `READ CD` `0xBE`, `IOCTL_STORAGE_LOAD_MEDIA` / `EJECT_MEDIA`) and Linux (`CDROMREADTOCHDR`/`ENTRY`, `CDROMREADAUDIO`, `SG_IO`, `CDROMEJECT`/`CDROMCLOSETRAY`) optical drive engine, Enhanced-CD session clamping, MusicBrainz SHA-1 DiscID calculator, multi-pass C2 pointer byte stitcher, and native CUETools DB (`https://db.cue.tools`; parity via `https://s3.amazonaws.com/p.cuetools.net/<id>`) whole-disc CRC32 verification + `GF(2^16)` Reed-Solomon parity repair.
  - `src/online_lookup.cpp`: Strict TLS-verified HTTPS client (Windows WinHTTP + Schannel; Linux `libcurl` with `CURLOPT_SSL_VERIFYPEER=1` and `VERIFYHOST=2`, refusing cleartext `http://` fallback) with `User-Agent: 7ZLAF-Studio/0.0.7.0-b4 ( https://github.com/TenPandaBNM )`.
  - `src/system_hwinfo.cpp` & `src/budget.cpp`: In-process `MIT` `lfreist/hwinfo` (2.0.0) + OS DXGI/sysfs hardware inventory and CPU/affinity/RAM-clamped V6 worker budget resolver (`zlaf_version_string()` returns `"0.0.7.0-b4"`).
  - `src/encoder_benchmark.cpp`: Deterministic local 1–10 `.7ZLAF` encoder benchmark (60% throughput vs `1.25 MiB/s`, 40% compression ratio vs `1.38x`, zero network uploads).
  - `apps/studio/logic/` (`zlaf_studio_logic`): Zero-UI-header C++23 desktop engine (`PlayerController`, `SettingsStore` with lossless `QSettings` Registry/INI importer, `AudioDevicePoller`, `MetadataHydrator`, `EncoderLogBuffer`, `AeroBackdropRenderer`, `UiDispatcher`, `AtomicSpectrumSnapshot`, plus `studio_album.{hpp,cpp}` implementing immutable `ContainerHandle` caching, trailing `#track=N` URI parsing, `O(log N)` album marker/click resolution, `.zlafpl` / `#EXTZLAF:` `.m3u8` mixed-mode playlists, ReplayGain 2.0 DSP/bypass gating, `hot_swap_container_handle()`, and `relink_unresolved_container()`).
  - `apps/studio/platform/` (`zlaf_studio_platform`): Pure Win32/WinRT `WinPlatformBridge` (`ISystemMediaTransportControls` + `ITaskbarList3` thumbnail buttons/progress + DWM Mica/Dark/Alpha + COM `IFileOpenDialog` + WIC image decoding), `linux_platform_bridge` (XDG `.desktop`/MIME integration & portal/dialog pickers), and `linux_mpris.{hpp,cpp}` (non-blocking `org.mpris.MediaPlayer2.zlaf_studio` D-Bus service over `gio-2.0` when `ZLAF_HAS_GIO` is enabled, with deduplicated artwork staging under `$XDG_RUNTIME_DIR/7zlaf-studio-<pid>/`).
  - `apps/studio/slint/`: **Slint** Studio shell (`studio_shell.slint`, `album_scrubber.slint`, `album_dialogs.slint`, `touch_controls.slint`, `zlaf_slint_main.cpp`, bridge to `zlaf_studio_logic`; `-DZLAF_STUDIO_UI=slint` / `auto`). Includes `AlbumTrackScrubber` (`Track | Album` toggle + clickable chapter markers), `AlbumToolsDialog` (zero-re-encode Pack/Unpack wizard), `AlbumMetadataDialog` (live multi-track metadata, artwork & ReplayGain 2.0 editor), `Theme.ui-scale` shell/dialog clamping (`#55`), and Phase 3 (`#52`) touch controls (`DragSlider` / `QueueTrackRow`, C++ `TapGuard` + `PointerCaptureSession`; optional `ZLAF_TRACE_INPUT=1`).
  - `apps/studio/zlaf_qt_*`: Optional source-only Qt 6 Widgets dual-track frontend, plus Windows `.rc`/`.manifest` and minimal Win32 fallback in `apps/studio/win32/`.
  - `apps/cli/zlaf_cli.cpp`: Standalone `7zlaf-cli` binary featuring an interactive DOS-style shell (`shell` or bare TTY launch), per-command `--help`, strict flag validation, `completion <bash|zsh|fish|powershell>`, album commands (`pack`, `unpack`, `edit`, `rg-tag`), `--single-file` / `--keep-htoa` on `encode`/`convert`, `--cue` / `--split` / `--no-art` on `decode`, and `--quick` on `verify`.
- **`assets/` — Canonical Application Assets**
  - Canonical app mark: `7zlaf-studio.ico`, `7zlaf-studio-icon.png`, `7zlaf-studio-icon-512.png` (same original branding). `default-album-art.png` is player artwork fallback only. Also `changelog_history.json` and generated offline `full-changelog.html` (loaded from app/package share resources by Slint; embedded via `AUTORCC` only in optional Qt source builds).
- **`third_party/` — Pinned Native C/C++ Builders & License Notices**
  - `third_party/hwinfo/`: CMake builder for pinned `MIT` `lfreist/hwinfo` 2.0.0 + `PCI-IDS-LICENSE.txt`.
  - `third_party/licenses/`: Tracked third-party licence texts including `libbamboozmr-MIT.txt` (`MIT`), `lzma-sdk-26.07-PUBLIC-DOMAIN.txt` (Public Domain), `liblzma-COPYING.0BSD.txt` (`0BSD`, legacy text retained on disk), `Slint-Royalty-Free-2.0.txt`, `SVGRepo-Orchid-MIT.txt`, `lfreist-hwinfo-MIT.txt`, `LGPL-3.0.txt`, `GPL-3.0.txt`, and `Qt6-LGPL-NOTICE.txt`.
- **`.github/workflows/` — CI & Container Verification**
  - `ci-build-self-test.yml`, `codeql.yml`, `release-packages.yml`, and `container-ci.yml` (Linux Clang C++23 CTest under ASan+UBSan, Windows MSVC `/W4 /sdl /GS /guard:cf` CTest, and `fuzz_container_parser` LibFuzzer smoke test).
- **`scripts/` — Build & Maintenance Tooling**
  - `scripts/build.py`: Cross-platform CMake + Ninja + `hwinfo` builder and CTest runner.
  - `scripts/sync_changelog.py`: Offline `assets/full-changelog.html` generator from `assets/changelog_history.json`.
  - `scripts/audit_artifacts.py`: Repeatable PE/ELF binary, Gradle dependency, and Android APK licence/provenance auditor.
  - `scripts/virustotal_gate.py`: Release artifact VirusTotal scan gate.
  - `scripts/compare_flac.py`: Reproducible `.7ZLAF` vs FLAC size, throughput, and round-trip SHA-256 benchmark runner.
- **`tests/` — C++23 Unit Tests, Fuzzing, Native Parity & Playback Harnesses**
  - `tests/cpp/`: `test_lib7zlaf.cpp`, `test_album_container.cpp`, `test_studio_logic.cpp`, and `fuzz_container_parser.cpp` (LibFuzzer target).
  - `tests/parity/`: `native_core.py` `ctypes` binding + `test_native_c_major.py` (frozen `fixtures/legacy_v0/`), `test_album_cli.py`, `test_cli_usability.py`, `test_verify_cli.py`, `test_virustotal_gate.py`, `test_audit_artifacts.py`, `test_sync_changelog.py`, and `test_installer.py`.
  - `tests/playback_harness/`: Native `7zlaf-cli --headless-playback-test` null/default sink verification.
- **`packaging/` — Platform Installers & Interactive Uninstallers**
  - `packaging/windows/`: WiX v5 x64 MSI pipeline (`build_msi.ps1`, `build_msi.wxs`, `installer_ui.wxs`, `test_msi.ps1`, `WINDOWS_BUILD.md`) outputting `packaging\windows\dist\7ZLAF-Studio-0.0.7.0-b4-x64.msi` (numeric MSI `ProductVersion` `0.7.3`, upgrading `0.7.2` and earlier `0.6.x` installs; `0.0.7.0-b3` used `0.7.2`, `0.0.7.0-b2` used `0.7.1`, `0.0.7.0-b1` used `0.7.0`, `0.0.6.2-b5` used `0.6.23`, `0.0.6.2-b4` used `0.6.22`, `0.0.6.2-b3` used `0.6.21`, `0.0.6.2-b2` used `0.6.20`, `0.0.6.2-b1` used `0.6.19`, and `0.0.6.1` used `0.6.18`). Includes `uninstall/7ZLAF-Studio-Uninstall.ps1` with an interactive DOS-style keyboard menu.
  - `packaging/linux/`: Slint Flatpak (`org.freedesktop.Platform//25.08` runtime + `org.freedesktop.Sdk//25.08` + `org.freedesktop.Sdk.Extension.rust-stable`, pre-staged `slint`, `corrosion`, and `lfreist-hwinfo` (the codec is vendored under `third_party/pandaco-lzma` — no `xz` staging); releases from `0.0.7.0-b1` ship the Flatpak and `7ZLAF-Studio-Uninstall.sh` only), `linux-flatpak.yaml`, `uninstall/7ZLAF-Studio-Uninstall.sh` with an interactive DOS-style menu, and `build_linux_appimage.sh` (retained in-tree, unshipped).
- **`android/` — Android Player (`0.0.0.8-a`, Kotlin + Jetpack Compose)**
  - Self-contained Gradle project (`versionCode = 10`, `versionName = "0.0.0.8-a"`, APK `7ZLAF-Player-V0.0.0.8-a.apk`, `android/gradle/libs.versions.toml`) featuring pure-Kotlin `.7ZLAF` v1–v5 & `7ZART` decoders, `AlbumManifestParser.kt` & `ZckV6ChunkDecoder.kt` (`.7ZLAF` v6 album container support), `VirtualTrackUri.kt`, `ReplayGain.kt` (ReplayGain 2.0 mode selection & soft-clipping gain DSP), `ScrubberMath.kt`, `ExperimentalVisuals.kt` (`384×384` float B-spline blur with TPDF IGN dithering & 24-bin dual-hue visualiser extraction), `StudioDiagnosticsLog.kt`, redesigned collapsible Queue sheet, quad-tap Developer options with `#000000` OLED Black mode, directional screen/queue transitions, `UncompressedAudioReader.kt` (WAV/AIFF/CAF), and Android OS `MediaExtractor`/`MediaCodec` standard audio decoding (`0BSD` `org.tukaani:xz` + `Apache-2.0` AndroidX/Media3/Kotlin; zero FFmpegKit or copyleft native libraries).
- **`docs/`**
  - `docs/`: `HOW_IT_WORKS.md`, `PCM_BEFORE_LZMA2.md`, `INSTALLERS.md`, `AI_DISCLOSURE.md`, `AI_RULES.md`, `benchmarks/`, `screenshots/`, `design-preview/`, `licensing/`, and `audits/`.
  - Historical Python prototypes formerly under `legacy/` were removed in Phase 5.4; parity uses frozen `tests/parity/fixtures/legacy_v0/` and native `lib7zlaf`.

---

## 2. The `.7ZLAF` Lossless Containers (v5 Single-Track & v6 Album)

### Binary Container Layout (`.7ZLAF` v5 — Single Track)
- **`[0..5]` (6 B):** Magic `"7ZLAF\x05"`
- **`[6..39]` (34 B):** Little-endian header (`channels`, `sample_width`, `sample_rate`, `num_frames`, `num_blocks`, `part_size`, `entropy_mode`, `cross_radius`, `flags_byte`, `reserved`, `tag_len`, `art_len`)
- **`[40 .. 40+tag_len]`:** UTF-8 JSON metadata (`title`, `artist`, `album`, `year`, `genre`, `tracknumber`, `art_codec`, plus V6 `encoder_version` / `encoder_backend` / `encoder_mode` provenance)
- **`[40+tag_len .. 40+tag_len+art_len]`:** Embedded cover art (raw or `7ZART\x01` / `7ZART\x02` / `7ZART\x03` losslessly compressed)
- **6 length-prefixed (`uint32_t`) compressed streams:**
  1. `meta_blob`: Block lengths, stereo decorrelation modes, LPC orders, LMS flags, quantised `int16` LPC & cross-channel coefficients
  2. `k_blob`: Delta-coded adaptive Rice $k$ parameters
  3. `warmup_blob`: Raw LPC warm-up samples
  4. `q_main_blob`: Packed Rice quotients (`Crumb-Rice` 2-bit `lc=2`, `Nibble-Rice` 4-bit `lc=4`, `Byte-Rice` 8-bit `lc=0`, or `Byte-Planes`)
  5. `q_esc_blob`: LEB128 overflow quotients
  6. `rem_blob`: Bit-packed Rice remainders (raw or LZMA2-compressed per `flags_byte & 1`)

### Binary Container Layout (`.7ZLAF` v6 — Single-File Album & `ZCK\x06` Chunks)

Defined as a frozen little-endian wire format in `include/zlaf/zlaf_album.h`, `src/zlaf_v6_chunk.{hpp,cpp}`, and `src/zlaf_album_container.cpp`:

- **Section order:** `[64 B Header] -> [Audio Section (ZCK\x06 chunks or v5 track frames)] -> [Chunk Seek Table] -> [Artwork Blobs] -> [UTF-8 JSON Manifest]`
- **64-byte Container Header (`ZLAF_V6_HEADER_SIZE = 64`):**
  - **`[0..5]` (6 B):** Magic `"7ZLAF\x06"`
  - **`[6..7]` (2 B):** `uint16_t flags` (`0x0001` = album container, `0x0002` = chunk-aligned tracks, `0x0004` = embedded v5 track frames)
  - **`[8..15]` (8 B):** `uint64_t audio_section_offset` (must equal `64`)
  - **`[16..23]` (8 B):** `uint64_t chunk_table_offset`
  - **`[24..31]` (8 B):** `uint64_t artwork_section_offset`
  - **`[32..39]` (8 B):** `uint64_t manifest_offset`
  - **`[40..47]` (8 B):** `uint64_t manifest_length` (`1 .. 64 MiB`)
  - **`[48..51]` (4 B):** `uint32_t chunk_count`
  - **`[52..59]` (8 B):** Reserved (`0`)
  - **`[60..63]` (4 B):** `uint32_t header_crc32` (IEEE CRC-32 over bytes `[0..59]`, polynomial `0xEDB88320`)
- **Chunk Seek Table (`chunk_count × 20 B`, `ZLAF_V6_CHUNK_ENTRY_SIZE = 20`):**
  - **`[0..7]` (8 B):** `uint64_t relative_offset` (relative to `audio_section_offset`)
  - **`[8..11]` (4 B):** `uint32_t compressed_bytes`
  - **`[12..15]` (4 B):** `uint32_t frame_count`
  - **`[16..19]` (4 B):** `uint32_t chunk_crc32` (IEEE CRC-32 over the raw stored chunk bytes)
- **`ZCK\x06` Audio Chunk Header (`ZLAF_V6_CHUNK_HEADER_SIZE = 16`):**
  - **`[0..3]` (4 B):** Magic `"ZCK\x06"`
  - **`[4..7]` (4 B):** `uint32_t frame_count` (`1 .. 262,144`; default `65,536` frames)
  - **`[8]` (1 B):** `uint8_t channels` (`1 .. 8`)
  - **`[9]` (1 B):** `uint8_t bit_depth` (`8`, `16`, `24`, or `32`; 8-bit PCM is unsigned `[0..255]`, 16/24/32-bit are signed LE)
  - **`[10]` (1 B):** `uint8_t decorr_mode` (`0` = independent, `1` = left/side, `2` = right/side, `3` = mid/side; `1..3` valid only when `channels == 2`)
  - **`[11]` (1 B):** `uint8_t comp_flags` (`0x00` = raw inner payload, `0x01` = `.xz` LZMA2-compressed inner payload)
  - **`[12..15]` (4 B):** `uint32_t inner_bytes` (uncompressed inner payload size, `1 .. 16 MiB`)
  - **Per-channel inner sub-modes:** `0` = `CONSTANT` (`int64_t` value), `1` = `BYTE_PLANES` (`eb` in `1..5` + planar bytes), `2` = `LPC_LMS` (`lpc_order` in `0..12`, `use_lms` `0/1`, `part_size >= 16`, Q12 `int16_t` LPC coeffs, `int64_t` warm-up samples, per-partition Rice `k`, packed 4-bit nibble quotients, ULEB128 escapes, bit-packed remainders).
- **Deduplicated Artwork Section:** Concatenated raw image blobs (PNG/JPEG/WebP, auto-sniffed via `zlaf_sniff_image_info`). Identical blobs across tracks are deduplicated using FNV-1a 64-bit hashing plus full byte comparison and referenced by `art_id` (`byte_offset`, `byte_length`).
- **UTF-8 JSON Manifest (`schema_version: 1`):** Holds `container_mode` (`"single"` | `"album"`), `encoder` (`name`, `version`, optional `profile`), `audio` (`sample_rate`, `channels`, `bit_depth`, `total_samples`), `album_metadata` (album, album_artist, release_date, genre, disc_number/total, `replaygain_album_db`, `replaygain_album_peak`), `artwork_blobs[]`, and `tracks[]` (`index`, `title`, `artist`, `isrc`, `start_sample`, `end_sample`, `pregap_samples`, `first_chunk_index`, `chunk_sample_offset`, `art_id`, `replaygain_track_db`, `replaygain_track_peak`). Parsed and schema-validated without throwing by `src/zlaf_json.{hpp,cpp}`.
- **Two-tier in-place editing & verification:** Pure metadata edits rewrite only the tail manifest (and appended cover art if new) without touching audio chunks (**Tier 1**). Artwork replacement/removal compacts only live artwork blobs before rewriting the manifest (**Tier 2**). `zlaf_album_verify_file()` checks header CRC-32, section bounds, and manifest JSON (`--quick`), and in full mode verifies every chunk's IEEE CRC-32; `zlaf_album_decode_track_to_pcm()` also computes the decoded track's SHA-256 PCM digest.

### Prediction & Verification Pipeline (v5 / V6)
*(Plain-language walkthrough: [PCM_BEFORE_LZMA2.md](PCM_BEFORE_LZMA2.md). Reproducible round-trip check and FLAC comparison: [benchmarks/](benchmarks/README.md).)*
1. **Variable Block Splitting:** Subdivides transients from `16384` down to `2048` frames in `Aggressive`/`Insane` (`8192 -> 4096 -> 2048` in V6 modes and `Fast`).
2. **Joint Stereo Decorrelation + Regularised Covariance LPC (up to Order 64):** Evaluates `L + (R|L)`, `R + (L|R)`, and exact lifting `Mid + (Side|Mid)` ($S = L - R$, $M = R + \lfloor S/2 \rfloor$) with L2-regularised Cholesky Covariance LPC (up to order 64 in `Insane`, 48 in `Aggressive`, 36 in `Fast`/V6) and up to 21 cross-channel taps ($t-10 \dots t+10$ in `Insane`, 17 in `Aggressive`, 13 in `Fast`/V6).
3. **2-Stage Cascaded Adaptive Sign-LMS Post-Filter:** Evaluates 5 encoder-evaluated integer Sign-LMS modes (16-tap, 64-tap, and 16->64 cascades; plus 2 legacy decoder modes) per channel-block.
4. **Parallel LZMA2 Entropy Race & Mandatory SHA-256 Gate:** Races Rice/Byte-Plane candidates via vendored `libbamboozmr` (`MIT`), then independently decodes the finished `.7ZLAF` v5 container back to PCM and verifies an exact SHA-256 match against the input PCM before publishing.

### V6 Hardware-Bounded Worker Modes
- `v6_standard`: **V6 - Standard (8 Threads mode)** *(default)*
- `v6_potato`: **V6 - Potato (1 Thread Mode)** *(single worker, minimal memory footprint)*
- `v6_high`: **V6 - High (1/2 CPU Mode)** *(targets half of logical CPUs)*
- `v6_experimental`: **V6 - Experimental (ALL THE THREADS)** *(targets all logical CPUs)*
- `classic`: **Standard v5 (multi-core)** *(unlocks manual `Fast` / `Aggressive` / `Insane` profile selection)*

Worker budgets query in-process `lfreist/hwinfo` logical CPUs (with OS fallback) and clamp against OS process CPU affinity and available RAM (`256K`-frame chunks, `4–8 MiB` LZMA2 dictionaries, zero nested thread oversubscription).

---

## 3. Lossless Artwork (`7ZART` v1/v2/v3), Multi-Format Tagger & Strict-TLS Lookup

- **`7ZART` Restoration (`zlaf_decoder.cpp`):**
  - `7ZART\x01`: Raw image bytes wrapped in LZMA2.
  - `7ZART\x02`: Pixel-exact planar `SubtractGreen` (`[G, R-G, B-G]` / `[G, R-G, B-G, A]`) + 2D spatial predictors (`None`, `Sub`, `Up`, `Avg`, `Paeth`, `Sub+Up`) restored losslessly to PNG.
  - `7ZART\x03` (`7ZART-JPEG`): Bit-for-bit Baseline (`SOF0`) and Progressive (`SOF2`) JPEG reconstruction from LZMA2-compressed DCT DC-delta, nonzero bitmaps, sign/magnitude bitstreams, and stuffed raw headers/markers.
  - **Folder Cover Fallback (`zlaf_find_folder_artwork`):** Automatically discovers sibling `cover` / `folder` / `front` / `album` / `artwork` / `thumb` images (`.jpg`, `.jpeg`, `.png`, `.webp`) when a track has no embedded cover art.
- **First-Party Multi-Format Tagger (`media_tags.cpp` & `zlaf_album_container.cpp`):** Reads and writes UTF-8 tags and cover art across `.7ZLAF` v5 (zero audio re-encode, preserving V6 provenance tags), `.7ZLAF` v6 (two-tier in-place tail/GC rewrites with live `hot_swap_container_handle()` queue refresh), WAV, FLAC, MP3, M4A/MP4, Ogg Vorbis, and Opus without GPL Mutagen.
- **Online Metadata (`online_lookup.cpp`):** Queries iTunes Search API, MusicBrainz API v2, Cover Art Archive, Discogs (user-supplied personal access token), and CUETools DB (`https://db.cue.tools`; parity via `https://s3.amazonaws.com/p.cuetools.net/<id>`) strictly over verified HTTPS with a shared ~1.1 s MusicBrainz rate limiter and `Retry-After` handling, plus previewable manual candidate search on the CD, Single-track, and Batch pages.

---

## 4. Audio Engine, Gapless Playback, ReplayGain 2.0, Spectrum & Bit-Perfect Output

- **Lock-Free SPSC Playback & Zero-Seek Gapless Album Transitions (`audio_backend.cpp`, `audio_ring.cpp`, `studio_player.cpp`):** A dedicated feeder thread decodes audio (or streams Red Book CD sectors without error concealment) into a lock-free ring buffer consumed by WASAPI (Windows) or ALSA/PulseAudio (Linux). Sequential virtual tracks inside the same `.7ZLAF` v6 container (`TrackTransitionKind::ContiguousSameContainer`) keep the streaming `zlaf_album_reader_t` open across boundaries with zero seek or gap, switching the active queue row, Now Playing tags, cover-art blur backdrop, Windows SMTC, and Linux MPRIS2 at the sample-accurate audible transition point.
- **Audible-Cursor Spectrum Synchronisation (`#54`):** Maintains an ~8 s ring/device/FFT lookback window (with 40 ms interpolation clamp) so the 15-band FFT visualiser tracks the audio currently exiting the speakers rather than leading by the hardware buffer latency.
- **ReplayGain 2.0 & True-Peak Limiter (`r128_replaygain.{hpp,cpp}`, `studio_album.{hpp,cpp}`):** Supports `Off`, `Auto (Album / Track)` (uses album gain for sequential unshuffled album runs, track gain otherwise), `Track`, and `Album` modes referenced to `-18.0 LUFS` (ITU-R BS.1770-4 / EBU R128), followed by a linked multi-channel 4× Catmull-Rom `-0.3 dBFS` true-peak limiter and a 64-frame post-seek micro-fade in shared desktop output.
- **10-Band Equaliser:** Cascaded RBJ peaking biquad filters (`31 Hz` – `16 kHz`, `-12` to `+12 dB`) active only on shared desktop output.
- **Strict Bit-Perfect Hardware Output:**
  - **Windows WASAPI Exclusive** and **Linux Direct ALSA (`hw:CARD=...,DEV=...`)** negotiate exact source sample rate, channel count, and integer PCM container without resampling, automatically bypassing software volume, the 10-band EQ, ReplayGain 2.0, the true-peak limiter, and seek micro-fades (as does direct CD DSP-bypass mode).
  - **No Silent Fallback:** Missing, busy, or format-incompatible endpoints fail visibly with actionable diagnostics rather than silently switching devices or claiming shared OS-mixer playback is bit-perfect.
  - **Hot-Plug Detection (`AudioDeviceMonitor`):** Prompts with a `Yes/No` dialog when a new audio endpoint appears; `No` keeps the active route untouched.

---

## 5. Optical CD Playback, Hardware C2 Pointers & CTDB Repair

- **Tray & Watcher (`DiscPage` + `cd_optical.cpp`):** Supports motorised tray close (`Load CD` / `Load / scan audio CD` with up to 30 s readiness polling) and `Eject`, clamps Enhanced/mixed-mode CDs before trailing data sessions, and auto-queues inserted discs in stopped state (never auto-playing) when enabled.
- **Ripping Modes, C2 Pointers & Album Output:** Offers **Secure (re-read & verify sectors)** and **Fast / Burst (1-pass, unverified)** ripping to WAV, per-track `.7ZLAF` v5, or single-file Album `.7ZLAF` v6 (preserving Track 01 `INDEX 00` HTOA where enabled), persistent drive read offset (`-4096` to `+4096` samples), opt-in Win32 SPTD / Linux `SG_IO` `READ CD` (`0xBE`) 294-byte C2 error-pointer verification/stitching (failing closed if unsupported), and opt-in CTDB v3 verification.

---

## 6. Slint Studio Frontend (`apps/studio/slint/`) & Platform Bridges

- **Shell:** `studio_shell.slint` (pages, Settings, About, change log, mini player), `album_scrubber.slint` (`Track | Album` transport scrubber & chapter markers), and `album_dialogs.slint` (`AlbumToolsDialog` pack/unpack wizard & `AlbumMetadataDialog` live multi-track editor) over `zlaf_slint_main.cpp` (callbacks, `std::jthread` jobs via `PlayerController::run_job`, 16 ms UI timer) and the header-light `zlaf_slint_bridge.{hpp,cpp}` (`ShellModel`, pickers, `SlintUiDispatcher`). All shell minimum sizes and modal dialogs clamp against `Theme.ui-scale` (`#55`) with inner `ScrollView`s so controls remain reachable at 100%–200% scaling.
- **Vista/7 Aero glass (Windows, `win_platform_bridge.cpp` `apply_win32_aero_glass`):** Slint's winit window is created with a per-pixel-alpha surface. When `Aero glass frame and chrome` is on and `DwmIsCompositionEnabled` reports composition, the bridge extends the DWM frame over the whole client area (`DwmExtendFrameIntoClientArea`, `MARGINS{-1}`) and enables `DwmEnableBlurBehindWindow`; the Slint header, tab bar, sidebar, content well and transport dock are then tinted at the `Glass color intensity` alpha so the blurred desktop shows through while cards stay near-opaque. Vista/7 blur natively; Windows 8+ removed blur-behind's blur, so Windows 10 adds `SetWindowCompositionAttribute(ACCENT_ENABLE_BLURBEHIND)` and Windows 11 22H2+ requests `DWMWA_SYSTEMBACKDROP_TYPE` (Acrylic, or Mica when `Windows Mica window frame` is on). High contrast, RDP or composition-off fall back to solid themed chrome. `Transparent window (Aero alpha)` separately applies `WS_EX_LAYERED` + `SetLayeredWindowAttributes` (40–100%) to the Studio and Mini player windows.
- **Linux transparency & MPRIS2:** On Wayland or known compositing X11 desktops (`is_linux_compositor_active`, override with `ZLAF_FORCE_TRANSLUCENT=0/1`) the same glass tint and whole-window opacity are applied client-side; desktop blur depends on the compositor. Uncomposited X11 stays opaque. `linux_mpris.{hpp,cpp}` exposes `org.mpris.MediaPlayer2.zlaf_studio` over `gio-2.0` (`GDBusConnection`) and stages shared album cover-art blobs once per `(container_path, art_id)` under `$XDG_RUNTIME_DIR/7zlaf-studio-<pid>/`.
- **File pickers:** Win32 COM `IFileOpenDialog`/`IFileSaveDialog` on Windows; on Linux `linux_platform_bridge.cpp` runs `zenity` / `kdialog` (preferred on KDE) / `yad` / `qarma` through `pipe`+`fork`+`execvp` on a worker thread and posts the result back with `slint::invoke_from_event_loop`. Filters list every extension in lower and upper case.
- **Diagnostics:** `SessionDiagnosticsBuffer` (`logic/studio_diagnostics.*`) keeps a 2,000-line `[HH:MM:SS.mmm] [SUBSYSTEM] detail` ring shown in `Settings > Diagnostics`, gated by `Verbose logging` (`placeholders/verbose_logging_var`), with `Export now` and optional auto-export to `ZLAF Logs/` on exit. Single track and Batch converter stream `EncoderLogBuffer` phases into an `Operation telemetry & log` card.
- **Windows WiX v5 MSI Integration (`packaging/windows/`):** Persists per-user install and default output folders, Start Menu and Desktop shortcuts, `.7ZLAF` file association, File Explorer folder context menu, `7zlaf-cli.exe` + opt-in user `PATH`, and initial theme/encoder/CD defaults under `HKCU\Software\TenPandaBNM\7ZLAFStudio` (seeded into `settings.json` when unset).
- **Optional Qt dual-track reference (`-DZLAF_STUDIO_UI=qt`, source builds only):** Retains legacy `zlaf_qt_setup.*` native-Wayland setup dialogs for historical reference; default Linux and Windows release builds do **not** link or bundle Qt.

---

## 7. Licensing Profile of the Native C++23 Build (`0.0.7.0-b4`)

| Component | Licence | Linkage in `7ZLAF-Studio` (`0.0.7.0-b4`) |
|---|---|---|
| `lib7zlaf` + `zlaf_studio_logic` + `zlaf_studio_platform` | `MIT` (first-party `LICENSE`; caveats in `NOTICE`) | In-process C11/C++23 (`7zlaf_core.dll` / `7zlaf_static`) |
| Slint `1.x` (C++ API) | Royalty-Free Desktop 2.0 (AboutSlint required; app stays MIT) | Default shipped Studio UI on Windows & Linux (`-DZLAF_STUDIO_UI=slint` / `auto`; may ship `slint*.dll` on Windows) |
| `libbamboozmr` (PandaCo, vendored `v0.1.0`, `third_party/licenses/libbamboozmr-MIT.txt` + `lzma-sdk-26.07-PUBLIC-DOMAIN.txt`) | `MIT` (+ Public-Domain LZMA SDK 26.07 core) | Statically compiled into `7zlaf_core` |
| `lfreist/hwinfo` 2.0.0 + PCI IDs | `MIT` + `BSD-3-Clause` | Statically linked into `7zlaf_core` |
| Qt 6 (`Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Network`, `Qt6Svg`, `Qt6WaylandClient`) | `LGPL-3.0-only` / `LGPL-3.0-or-later` | **Optional `-DZLAF_STUDIO_UI=qt` source builds only** (absent from default Windows & Linux Slint builds) |
| Windows / Linux OS APIs (WASAPI, Media Foundation, WinHTTP, DXGI, WinRT SMTC, ALSA, `gio-2.0`) | System runtime | Dynamic OS system interfaces |

*(GPL Mutagen, PyInstaller, CPython, NumPy/OpenBLAS, PortAudio, bundled FFmpeg binaries, and Qt 6 shared libraries are completely absent from the default native C++23 Slint desktop build.)*

---

## 8. Building, Testing & Packaging

```powershell
# Build 7zlaf_core, 7ZLAF-Studio (Slint), 7zlaf-cli, and run CTest (test_lib7zlaf, test_album_container, test_studio_logic, self-test)
python scripts/build.py --ui slint --test

# Run the album container test binary directly
ctest --test-dir build -R test_album_container --output-on-failure --verbose

# Headless GUI self-test (6 pages, 8 Settings tabs, Album dialogs/scrubber, About, Full change log, Mini player, Full screen)
.\build\7ZLAF-Studio.exe --self-test

# Native parity, album CLI, usability, verify CLI, VirusTotal gate, audit & installer tests
.\.windows-build-venv\Scripts\python.exe -m unittest discover -s tests/parity -p "test_*.py" -v

# Package Windows x64 MSI (7ZLAF-Studio-0.0.7.0-b4-x64.msi, numeric ProductVersion 0.7.3)
cd packaging\windows
.\build_msi.ps1
.\test_msi.ps1 -MsiPath .\dist\7ZLAF-Studio-0.0.7.0-b4-x64.msi
```
