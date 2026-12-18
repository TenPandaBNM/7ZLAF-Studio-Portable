# 7ZLAF Studio (`0.0.6.1`) — How It Works

7ZLAF Studio is a lossless audio compressor, desktop and mobile music player, real-time spectrum visualizer, 10-band equalizer, multi-format metadata/artwork editor, and Audio CD player/ripper built around the custom **`.7ZLAF`** (7-Zip Lossless Audio Format) container.

**Current Desktop Architecture (`0.0.6.1`):**
The primary desktop application (`7ZLAF-Studio.exe` on Windows x64, `7zlaf-studio` on Linux x86_64) is a **100% native C11/C++23 application** (`apps/studio/`) built over toolkit-free **`zlaf_studio_logic`** + **`zlaf_studio_platform`** and linked in-process against **`lib7zlaf`**. The **sole default ship UI is Slint** under Royalty-Free Desktop 2.0 with `AboutSlint` attribution (app stays MIT; see [ADR-002](adr/ADR-002-slint-desktop-ui.md)). Ultimate++ is retired/removed; optional dual-track remains Qt/`win32` only ([ADR-001](adr/ADR-001-desktop-ui-toolkit.md) historical). Preferences migrate from legacy `QSettings` into atomic `settings.json`.

---

## 1. Repository & Project Structure

- **`CMakeLists.txt`, `include/`, `src/`, `apps/` — Primary C11/C++23 Core Library (`lib7zlaf`), CLI & Qt 6 Desktop Application (`0.0.6.1-beta7`)**
  - `include/zlaf/zlaf_core.h`: Pure C11 ABI boundary exported by `7zlaf_core` (`7zlaf_core.dll` / `lib7zlaf_core.so`) with explicit `zlaf_free_*` ownership functions so `/MD` Qt 6 binaries and `/MT` static hardware libraries interoperate cleanly without CRT heap mismatches.
  - `src/zlaf_encoder.cpp`: Multi-threaded C++23 `.7ZLAF` v5 & V6 (`v6_standard`, `v6_potato`, `v6_high`, `v6_experimental`, `classic`) lossless encoder with mandatory post-encode SHA-256 round-trip verification.
  - `src/zlaf_decoder.cpp`: Unified `.7ZLAF` v1–v5 multi-threaded decoder, bit-exact `7ZART` v1/v2/v3 lossless cover-art restorer, rich `Cov-LPC (...) [C-SIMD]` mode-label formatter, and zero-reencode `.7ZLAF` v5 metadata/artwork updater.
  - `src/media_tags.cpp`: First-party, GPL-free multi-format metadata & cover-art reader/writer supporting `.7ZLAF` v5, RIFF WAV (`LIST/INFO` + `ID3 `), FLAC (`VORBIS_COMMENT` + `PICTURE`), MP3 (`ID3v2.3`/`ID3v2.4` `APIC`), M4A/MP4 (`ilst` with exact `stco`/`co64` chunk-offset recalculation), Ogg Vorbis, and Opus (`METADATA_BLOCK_PICTURE`).
  - `src/audio_decode_any.cpp`: Native RIFF WAV (8/16/24/32-bit PCM) and OS codec decoding (Windows Media Foundation `IMFSourceReader` for FLAC, MP3, M4A/AAC, Ogg, Opus, WMA, AIFF) with automatic sibling folder cover-art (`cover.jpg`/`folder.jpg`) fallback.
  - `src/audio_backend.cpp` & `src/audio_ring.cpp`: Lock-free single-producer/single-consumer (SPSC) ring-buffer audio engine driving Windows WASAPI (shared & strict bit-perfect exclusive) and Linux ALSA (`libasound.so.2` direct `hw:CARD=...,DEV=...` bit-perfect & shared), bypassing all software DSP in exclusive and direct CD DSP-bypass modes.
  - `src/spectrum.cpp`: Dependency-free Cooley-Tukey radix-2 + Bluestein chirp-Z FFT spectrum analyzer producing 15 logarithmic stereo-preserving bands (20 Hz – 20 kHz, Hann window, -72 to 0 dBFS).
  - `src/cd_optical.cpp` & `src/ctdb_verify.cpp`: Native Win32 (`IOCTL_CDROM_READ_TOC_EX`, `IOCTL_CDROM_RAW_READ`, `IOCTL_SCSI_PASS_THROUGH_DIRECT` `READ CD` `0xBE`, `IOCTL_STORAGE_LOAD_MEDIA` / `EJECT_MEDIA`) and Linux (`CDROMREADTOCHDR`/`ENTRY`, `CDROMREADAUDIO`, `SG_IO`, `CDROMEJECT`/`CDROMCLOSETRAY`) optical drive engine, Enhanced-CD session clamping, MusicBrainz SHA-1 DiscID calculator, multi-pass C2 pointer byte stitcher, and native CUETools DB (`https://db.cue.tools`; parity via `https://s3.amazonaws.com/p.cuetools.net/<id>`) whole-disc CRC32 verification + `GF(2^16)` Reed-Solomon parity repair.
  - `src/online_lookup.cpp`: Strict TLS-verified HTTPS client (Windows WinHTTP + Schannel; Linux `libcurl` with `CURLOPT_SSL_VERIFYPEER=1` and `VERIFYHOST=2`, refusing cleartext `http://` fallback) with `User-Agent: 7ZLAF-Studio/0.0.6.1`.
  - `src/system_hwinfo.cpp` & `src/budget.cpp`: In-process `MIT` `lfreist/hwinfo` (2.0.0) + OS DXGI/sysfs hardware inventory and CPU/affinity/RAM-clamped V6 worker budget resolver.
  - `src/encoder_benchmark.cpp`: Deterministic local 1–10 `.7ZLAF` encoder benchmark (60% throughput vs `1.25 MiB/s`, 40% compression ratio vs `1.38x`, zero network uploads).
  - `apps/studio/logic/` (`zlaf_studio_logic`): Zero-UI-header C++23 desktop engine (`PlayerController`, `SettingsStore` with lossless `QSettings` Registry/INI importer, `AudioDevicePoller`, `MetadataHydrator`, `EncoderLogBuffer`, `AeroBackdropRenderer`, `UiDispatcher`, `AtomicSpectrumSnapshot`).
  - `apps/studio/platform/` (`zlaf_studio_platform`): Pure Win32/WinRT `WinPlatformBridge` (`ISystemMediaTransportControls` + `ITaskbarList3` thumbnail buttons/progress + DWM Mica/Dark/Alpha + COM `IFileOpenDialog` + WIC image decoding) and `linux_platform_bridge` (XDG `.desktop`/MIME integration).
  - `apps/studio/slint/`: **Slint** Studio shell (`studio_shell.slint`, `touch_controls.slint`, `zlaf_slint_main.cpp`, bridge to `zlaf_studio_logic`; `-DZLAF_STUDIO_UI=slint` / `auto`). Phase 3 (#52) touch: `DragSlider` / `QueueTrackRow`, C++ `TapGuard` + `PointerCaptureSession`; optional `ZLAF_TRACE_INPUT=1`. Manual hardware checklist is documented in `touch_controls.slint`.
  - `apps/studio/zlaf_qt_*`: Dual-track Qt 6 Widgets frontend, plus Windows `.rc`/`.manifest` and minimal Win32 fallback in `apps/studio/win32/`.
  - `apps/cli/zlaf_cli.cpp`: Standalone `7zlaf-cli` binary.
- **`assets/` — Canonical Application Assets**
  - Canonical app mark: `7zlaf-studio.ico`, `7zlaf-studio-icon.png`, `7zlaf-studio-icon-512.png` (same original branding). `default-album-art.png` is player artwork fallback only. Also `full-changelog.html` (embedded into `7ZLAF-Studio` via Qt `AUTORCC`).
- **`third_party/` — Pinned Native C/C++ Builders & License Notices**
  - `third_party/hwinfo/`: CMake builder for pinned `MIT` `lfreist/hwinfo` 2.0.0 + `PCI-IDS-LICENSE.txt`.
  - `third_party/licenses/`: Tracked third-party license texts including `liblzma-COPYING.0BSD.txt` (`0BSD` license notice for Tukaani `liblzma` `v5.8.5`), `lfreist-hwinfo-MIT.txt`, `LGPL-3.0.txt`, `GPL-3.0.txt`, and `Qt6-LGPL-NOTICE.txt`.
- **`scripts/` — Build & Maintenance Tooling**
  - `scripts/build.py`: Cross-platform CMake + Ninja + `hwinfo` + `windeployqt` builder and CTest runner.
  - `scripts/sync_changelog.py`: Offline `assets/full-changelog.html` generator from `assets/changelog_history.json`.
  - `scripts/audit_artifacts.py`: Repeatable PE/ELF binary, Gradle dependency, and Android APK license/provenance auditor.
  - `scripts/compare_flac.py`: Reproducible `.7ZLAF` vs FLAC size, throughput, and round-trip SHA-256 benchmark runner.
- **`tests/` — C++23 Unit Tests, Native Parity & Playback Harnesses**
  - `tests/cpp/test_lib7zlaf.cpp`: Primary C++23 `lib7zlaf` CTest verification suite.
  - `tests/parity/`: `native_core.py` `ctypes` binding + `test_native_c_major.py` (frozen `fixtures/legacy_v0/`), `test_audit_artifacts.py`, `test_sync_changelog.py`, and `test_installer.py`.
  - `tests/playback_harness/`: Native `7zlaf-cli --headless-playback-test` null/default sink verification.
- **`packaging/` — Platform Installers**
  - `packaging/windows/`: WiX v5 x64 MSI pipeline (`build_msi.ps1`, `build_msi.wxs`, `installer_ui.wxs`, `test_msi.ps1`, `WINDOWS_BUILD.md`) outputting `packaging\windows\dist\7ZLAF-Studio-0.0.6.1-x64.msi` (numeric MSI `ProductVersion` `0.6.18`, upgrading `0.6.16` and earlier `0.6.x` installs).
  - `packaging/linux/`: Native-Wayland Flatpak (compiled offline inside `org.kde.Sdk//6.11` with pre-staged `xz` `v5.8.5`) & AppImage scripts (`build_linux_flatpak.sh`, `build_linux_appimage.sh`, `linux-flatpak.yaml`).
- **`android/` — Android Player (`0.0.0.5-a`, Kotlin + Jetpack Compose)**
  - Self-contained Gradle project with standard `android/gradle/libs.versions.toml`, pure-Kotlin `.7ZLAF` v1–v5 & `7ZART` decoders, pure-Kotlin `UncompressedAudioReader` (WAV/AIFF/CAF), and Android OS `MediaExtractor`/`MediaCodec` standard audio decoding (`0BSD` `org.tukaani:xz` + `Apache-2.0` AndroidX/Media3/Kotlin; zero FFmpegKit or copyleft native libraries).
- **`docs/`**
  - `docs/`: `HOW_IT_WORKS.md`, `PCM_BEFORE_LZMA2.md`, `INSTALLERS.md`, `AI_DISCLOSURE.md`, `AI_RULES.md`, `benchmarks/`, `screenshots/`, `design-preview/`, `licensing/`, and `audits/`.
  - Historical Python prototypes formerly under `legacy/` were removed in Phase 5.4; parity uses frozen `tests/parity/fixtures/legacy_v0/` and native `lib7zlaf`.

---

## 2. The `.7ZLAF` v5 Lossless Codec, V6 Modes & 1–10 Benchmark

### Binary Container Layout (`.7ZLAF` v5)
- **`[0..5]` (6 B):** Magic `"7ZLAF\x05"`
- **`[6..39]` (34 B):** Little-endian header (`channels`, `sample_width`, `sample_rate`, `num_frames`, `num_blocks`, `part_size`, `entropy_mode`, `cross_radius`, `flags_byte`, `reserved`, `tag_len`, `art_len`)
- **`[40 .. 40+tag_len]`:** UTF-8 JSON metadata (`title`, `artist`, `album`, `year`, `genre`, `tracknumber`, `art_codec`, plus V6 `encoder_version` / `encoder_backend` / `encoder_mode` provenance)
- **`[40+tag_len .. 40+tag_len+art_len]`:** Embedded cover art (raw or `7ZART\x01` / `7ZART\x02` / `7ZART\x03` losslessly compressed)
- **6 length-prefixed (`uint32_t`) compressed streams:**
  1. `meta_blob`: Block lengths, stereo decorrelation modes, LPC orders, LMS flags, quantized `int16` LPC & cross-channel coefficients
  2. `k_blob`: Delta-coded adaptive Rice $k$ parameters
  3. `warmup_blob`: Raw LPC warm-up samples
  4. `q_main_blob`: Packed Rice quotients (`Crumb-Rice` 2-bit `lc=2`, `Nibble-Rice` 4-bit `lc=4`, `Byte-Rice` 8-bit `lc=0`, or `Byte-Planes`)
  5. `q_esc_blob`: LEB128 overflow quotients
  6. `rem_blob`: Bit-packed Rice remainders (raw or LZMA2-compressed per `flags_byte & 1`)

### Prediction & Verification Pipeline
*(Plain-language walkthrough: [PCM_BEFORE_LZMA2.md](PCM_BEFORE_LZMA2.md). Reproducible round-trip check and FLAC comparison: [benchmarks/](benchmarks/README.md).)*
1. **Variable Block Splitting:** Subdivides transients from `16384` down to `2048` frames in `Aggressive`/`Insane` (`8192 -> 4096 -> 2048` in V6 modes and `Fast`).
2. **Joint Stereo Decorrelation + Regularized Covariance LPC (up to Order 64):** Evaluates `L + (R|L)`, `R + (L|R)`, and exact lifting `Mid + (Side|Mid)` ($S = L - R$, $M = R + \lfloor S/2 \rfloor$) with L2-regularized Cholesky Covariance LPC (up to order 64 in `Insane`, 48 in `Aggressive`, 36 in `Fast`/V6) and up to 21 cross-channel taps ($t-10 \dots t+10$ in `Insane`, 17 in `Aggressive`, 13 in `Fast`/V6).
3. **2-Stage Cascaded Adaptive Sign-LMS Post-Filter:** Evaluates 5 encoder-evaluated integer Sign-LMS modes (16-tap, 64-tap, and 16->64 cascades; plus 2 legacy decoder modes) per channel-block.
4. **Parallel LZMA2 Entropy Race & Mandatory SHA-256 Gate:** Races Rice/Byte-Plane candidates via `0BSD` `liblzma`, then independently decodes the finished `.7ZLAF` v5 container back to PCM and verifies an exact SHA-256 match against the input PCM before publishing.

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
- **First-Party Multi-Format Tagger (`media_tags.cpp`):** Reads and writes UTF-8 tags and cover art across `.7ZLAF` v5 (zero audio re-encode, preserving V6 provenance tags), WAV, FLAC, MP3, M4A/MP4, Ogg Vorbis, and Opus without GPL Mutagen.
- **Online Metadata (`online_lookup.cpp` & `zlaf_qt_media.cpp`):** Queries iTunes Search API, MusicBrainz API v2, Cover Art Archive, and CUETools DB (`https://db.cue.tools`; parity via `https://s3.amazonaws.com/p.cuetools.net/<id>`) strictly over verified HTTPS with a shared ~1.1 s MusicBrainz rate limiter and `Retry-After` handling, plus previewable manual candidate search on the CD, Single-track, and Batch pages.

---

## 4. Audio Engine, 10-Band Equalizer, Spectrum & Bit-Perfect Output

- **Lock-Free SPSC Playback (`audio_backend.cpp`, `audio_ring.cpp` & `zlaf_qt_media.cpp`):** A dedicated feeder thread decodes audio (or streams Red Book CD sectors without error concealment) into a lock-free ring buffer consumed by WASAPI (Windows) or ALSA/PulseAudio (Linux).
- **10-Band Equalizer:** Cascaded RBJ peaking biquad filters (`31 Hz` – `16 kHz`, `-12` to `+12 dB`) active only on shared desktop output.
- **Strict Bit-Perfect Hardware Output:**
  - **Windows WASAPI Exclusive** and **Linux Direct ALSA (`hw:CARD=...,DEV=...`)** negotiate exact source sample rate, channel count, and integer PCM container without resampling, automatically bypassing software volume and the 10-band EQ.
  - **No Silent Fallback:** Missing, busy, or format-incompatible endpoints fail visibly with actionable diagnostics rather than silently switching devices or claiming shared OS-mixer playback is bit-perfect.
  - **Hot-Plug Detection (`AudioDeviceMonitor`):** Prompts with a `Yes/No` dialog when a new audio endpoint appears; `No` keeps the active route untouched.

---

## 5. Optical CD Playback, Hardware C2 Pointers & CTDB Repair

- **Tray & Watcher (`DiscPage` + `cd_optical.cpp`):** Supports motorized tray close (`Load CD` / `Load / scan audio CD` with up to 30 s readiness polling) and `Eject`, clamps Enhanced/mixed-mode CDs before trailing data sessions, and auto-queues inserted discs in stopped state (never auto-playing) when enabled.
- **Ripping Modes & C2 Pointers:** Offers **Secure (re-read & verify sectors)** and **Fast / Burst (1-pass, unverified)** ripping to WAV or verified `.7ZLAF` v5, persistent drive read offset (`-4096` to `+4096` samples), opt-in Win32 SPTD / Linux `SG_IO` `READ CD` (`0xBE`) 294-byte C2 error-pointer verification/stitching (failing closed if unsupported), and opt-in CTDB v3 verification.

---

## 6. Slint Studio Frontend (`apps/studio/slint/`) & Platform Bridges

- **Shell:** `studio_shell.slint` (pages, Settings, About, change log, mini player) over `zlaf_slint_main.cpp` (callbacks, `std::jthread` jobs via `PlayerController::run_job`, 16 ms UI timer) and the header-light `zlaf_slint_bridge.{hpp,cpp}` (`ShellModel`, pickers, `SlintUiDispatcher`). Qt (`zlaf_qt_*`) remains an optional dual-track reference only.
- **Vista/7 Aero glass (Windows, `win_platform_bridge.cpp` `apply_win32_aero_glass`):** Slint's winit window is created with a per-pixel-alpha surface. When `Aero glass frame and chrome` is on and `DwmIsCompositionEnabled` reports composition, the bridge extends the DWM frame over the whole client area (`DwmExtendFrameIntoClientArea`, `MARGINS{-1}`) and enables `DwmEnableBlurBehindWindow`; the Slint header, tab bar, sidebar, content well and transport dock are then tinted at the `Glass color intensity` alpha so the blurred desktop shows through while cards stay near-opaque. Vista/7 blur natively; Windows 8+ removed blur-behind's blur, so Windows 10 adds `SetWindowCompositionAttribute(ACCENT_ENABLE_BLURBEHIND)` and Windows 11 22H2+ requests `DWMWA_SYSTEMBACKDROP_TYPE` (Acrylic, or Mica when `Windows Mica window frame` is on). High contrast, RDP or composition-off fall back to solid themed chrome. `Transparent window (Aero alpha)` separately applies `WS_EX_LAYERED` + `SetLayeredWindowAttributes` (40–100%) to the Studio and Mini player windows.
- **Linux transparency:** On Wayland or known compositing X11 desktops (`is_linux_compositor_active`, override with `ZLAF_FORCE_TRANSLUCENT=0/1`) the same glass tint and whole-window opacity are applied client-side; desktop blur depends on the compositor. Uncomposited X11 stays opaque.
- **File pickers:** Win32 COM `IFileOpenDialog`/`IFileSaveDialog` on Windows; on Linux `linux_platform_bridge.cpp` runs `zenity` / `kdialog` (preferred on KDE) / `yad` / `qarma` through `pipe`+`fork`+`execvp` on a worker thread and posts the result back with `slint::invoke_from_event_loop`. Filters list every extension in lower and upper case.
- **Diagnostics:** `SessionDiagnosticsBuffer` (`logic/studio_diagnostics.*`) keeps a 2,000-line `[HH:MM:SS.mmm] [SUBSYSTEM] detail` ring shown in `Settings > Diagnostics`, gated by `Verbose logging` (`placeholders/verbose_logging_var`), with `Export now` and optional auto-export to `ZLAF Logs/` on exit. Single track and Batch converter stream `EncoderLogBuffer` phases into an `Operation telemetry & log` card.
- **Qt dual-track only — Linux Native Wayland & Fresh-Install Initial Setup (`zlaf_qt_setup.*`):** Enforces `QT_QPA_PLATFORM=wayland` (`wayland` / `wayland-egl`, including `gamescope --expose-wayland`) and refuses X11/XWayland (`xcb`) fallback. On a brand-new Linux install (empty `QSettings` with `setup/initial_setup_completed` unset), `LinuxFirstRunSetupDialog` presents a one-time setup window for the default rip/conversion output folder (`setup/default_output_dir`), Wayland color theme and client translucency, PipeWire/PulseAudio vs direct ALSA (`hw:CARD=...,DEV=...`) bit-perfect output, default V6 encoder mode, CD auto-load and online HTTPS metadata toggles, and optional user `~/.local/share` `.desktop`/MIME integration (existing upgraded configs skip the dialog automatically without modifying saved preferences).
- **Windows WiX v5 MSI Integration (`packaging/windows/` & `zlaf_qt_media.cpp`):** Persists per-user install and default output folders, Start Menu and Desktop shortcuts, `.7ZLAF` file association, File Explorer folder context menu, `7zlaf-cli.exe` + opt-in user `PATH`, and initial theme/encoder/CD defaults under `HKCU\Software\TenPandaBNM\7ZLAFStudio` (seeded into `QSettings` only when unset).

---

## 7. Licensing Profile of the Native C++23 Build (`0.0.6.1`)

| Component | License | Linkage in `7ZLAF-Studio` (`0.0.6.1`) |
|---|---|---|
| `lib7zlaf` + `zlaf_studio_logic` + `zlaf_studio_platform` | `MIT` (first-party `LICENSE`; caveats in `NOTICE`) | In-process C11/C++23 (`7zlaf_core.dll` / `7zlaf_static`) |
| Slint `1.x` (C++ API) | Royalty-Free Desktop 2.0 (AboutSlint required; app stays MIT) | Default ship Studio UI (`-DZLAF_STUDIO_UI=slint` / `auto`; may ship `slint*.dll` on Windows) |
| Tukaani `liblzma` (`v5.8.5`, `third_party/licenses/liblzma-COPYING.0BSD.txt`) | `0BSD` (Zero-Clause BSD) | Statically compiled into `7zlaf_core` |
| `lfreist/hwinfo` 2.0.0 + PCI IDs | `MIT` + `BSD-3-Clause` | Statically linked into `7zlaf_core` |
| Qt 6 (`Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Network`, `Qt6Svg`, `Qt6WaylandClient`) | `LGPL-3.0-only` / `LGPL-3.0-or-later` | Dynamically linked shared libraries on **Linux native Wayland** (`-DZLAF_STUDIO_UI=qt`; excludes `Qt6VirtualKeyboard`) |
| Windows / Linux OS APIs (WASAPI, Media Foundation, WinHTTP, DXGI, WinRT SMTC, ALSA) | System runtime | Dynamic OS system interfaces |

*(GPL Mutagen, PyInstaller, CPython, NumPy/OpenBLAS, PortAudio, and bundled FFmpeg binaries are completely absent from the native C++23 desktop build.)*

---

## 8. Building, Testing & Packaging

```powershell
# Build 7zlaf_core, 7ZLAF-Studio, 7zlaf-cli, deploy Qt 6 plugins, and run CTest (Windows & Linux)
python scripts/build.py --test

# Headless GUI self-test (6 pages, 8 Settings tabs, About, Full change log, Mini player, Full screen, First-run setup)
.\build\7ZLAF-Studio.exe --self-test

# Cross-language C++23 <-> Python bit-exact parity & FFmpeg container tagger verification
.\.windows-build-venv\Scripts\python.exe -m unittest discover -s tests/parity -p "test_*.py" -v

# Package Windows x64 MSI (7ZLAF-Studio-0.0.6.1-x64.msi, numeric ProductVersion 0.6.18)
cd packaging\windows
.\build_msi.ps1
.\test_msi.ps1 -MsiPath .\dist\7ZLAF-Studio-0.0.6.1-x64.msi
```
