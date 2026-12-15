<p align="center">
  <img src="assets/7zlaf-studio-icon.png" alt="7ZLAF Studio logo" width="200">
</p>

# 7ZLAF Studio

7ZLAF Studio is a desktop music player, audio CD ripper, and lossless audio encoder built around the custom `.7ZLAF` format. It combines a playlist, spectrum visualizer, equalizer, album-art and tag tools, and single-track and album-folder conversion in one application.

The **latest security patch** is **[v0.0.6.1-beta5](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1-beta5)** (GitHub **Latest**). It is the security-update ship of the native C++ rewrite — not a separate stable LTS cut. The older packaged Python-era stable remains **v0.0.5.37** ([release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.37-r2)).

**Current C++23 security-update / rewrite line: `0.0.6.1-beta5`** (the fifth beta of the C++ rewrite after `0.0.6.1-beta1-cpp` / `0.0.6.1-beta2-cpp` / `0.0.6.1-beta3` / `0.0.6.1-beta4`, succeeding the Qt-only `0.0.6.0-rc1` / `0.0.6.0beta7` line). It replaces the Python / PyInstaller / PySide6 / NumPy / SciPy / OpenBLAS / Mutagen / PortAudio / Tcl-Tk desktop runtime with a **100% native C11/C++23 desktop application** (`7ZLAF-Studio.exe` on Windows x64 built with statically linked `BSD-2-Clause` **Ultimate++ `v2026.1`**, and `7zlaf-studio` on native Wayland Linux built with **Qt 6 Widgets**, both sharing the toolkit-free C++23 `zlaf_studio_logic` core; see [ADR-001](docs/adr/ADR-001-desktop-ui-toolkit.md)) powered in-process by `lib7zlaf` (`7zlaf_core.dll` / `7zlaf_static`). It statically embeds `0BSD` `liblzma` (`5.8.5`) and `MIT` `lfreist/hwinfo` (`2.0.0`), uses a first-party GPL-free multi-format tagger (`.7ZLAF` v5, WAV, FLAC, MP3, M4A/MP4, Ogg Vorbis, Opus), restores `7ZART` v1/v2/v3 cover art bit-for-bit, and packages a Qt-free single-executable Windows MSI (`7ZLAF-Studio-0.0.6.1-beta5-x64.msi`, numeric MSI `ProductVersion` `0.6.13`) while automatically migrating existing `QSettings` user preferences, preserving MSI `UpgradeCode` and directory preferences, and enforcing native-Wayland-only fractional scaling on Linux. Published earlier beta/RC packages and the older stable **v0.0.5.37** release remain unchanged.

The `0.0.6.1-beta5` logo banner, Settings, About dialog, CLI (`7zlaf-cli`), hardware report, encoder benchmark logs, MusicBrainz `User-Agent`, and Windows PE version metadata share one synchronized version string (`0.0.6.1-beta5`). The player artwork and track details stay top-aligned in a compact card; full-screen playback reserves space for the transport controls and puts long titles on a separate line with the full title available in a tooltip. Settings categories fill aligned grid cells, CD actions use multiple rows, and Cancel is disabled when idle. Saved transparency, encoder and playback choices are preserved.

Audio-output discovery scans at startup without prompting for existing devices. Newly connected outputs offer a Yes/No selection prompt; No preserves the current route. Confirming a switch uses the selected output and existing exclusive/shared rules, not a silent fallback. Automated inventory tests do not replace physical DAC/hot-plug acceptance.

### Native C11/C++23 `0.0.6.1-beta5` highlights (built on `0.0.6.0-rc1` / `beta7`)

- **In-process C11/C++23 `lib7zlaf` engine (`include/`, `src/`, `apps/`):** Ports the `.7ZLAF` v1–v5 multi-threaded decoder, V6 CPU/RAM-bounded parallel encoder (`v6_standard`, `v6_potato`, `v6_high`, `v6_experimental`, plus `classic`), deterministic 1–10 local encoder benchmark, Cooley-Tukey/Bluestein FFT spectrum analyzer, 10-band RBJ peaking biquad equalizer, lock-free SPSC WASAPI/ALSA audio engine, first-party multi-format tagger, strict-TLS WinHTTP/libcurl metadata client, and Win32 SPTD / Linux `SG_IO` hardware C2 optical engine to native C11/C++23 with zero Python or GPL runtime dependencies.
- **Bit-exact `7ZART` v1/v2/v3 & sibling folder cover art:** Restores embedded `7ZART\x03` Baseline (`SOF0`) and Progressive (`SOF2`) JPEGs bit-for-bit via DCT-Huffman-to-LZMA2 reconstruction, pixel-exact `7ZART\x02` `SubtractGreen` (`[G, R-G, B-G]`) planar images, `7ZART\x01` raw LZMA2 art, and sibling folder `cover.jpg`/`folder.jpg` fallbacks, alongside rich `Cov-LPC (...) + Cross + 2-LMS + ... [C-SIMD]` mode labels.
- **Full-featured Windows MSI wizard & fresh-install Linux setup window:** The Windows WiX v5 MSI (`0.6.13`) lets users configure install and default output folders, Start Menu and Desktop shortcuts, per-user `.7ZLAF` file association, File Explorer `"Open folder in 7ZLAF Studio"` context menu, `7zlaf-cli.exe` installation with optional user `PATH` integration, initial theme/V6 encoder/CD defaults (without overwriting existing user settings), and post-install launch. On Linux (native Wayland), a first-run setup window (`LinuxFirstRunSetupDialog`) appears only on fresh installs to configure default output folder, Wayland appearance/translucency, PipeWire vs direct ALSA bit-perfect hardware routing, V6 encoder budget, CD defaults, and user `~/.local/share` `.desktop`/MIME integration (existing upgraded configurations are preserved untouched).
- **Android `0.0.0.5-a` universal hardware-aware decode & multi-era design gallery (`android/`):** Scales progressive `.7ZLAF` decoding dynamically across `1..128+` homogeneous, 4-core, and big.LITTLE / Prime+Mid+Little SoCs with pipelined LZMA2 + Rice early-start and zero-copy SAF `mmap`, streams Hi-Res (`96 kHz / 24-bit`) PCM via a dedicated `URGENT_AUDIO` `AudioTrack` writer (`0` `AudioFlinger` underruns and pause/resume partial-write parking), unifies `About`, `Software changelog`, and `Open-source licences` into a searchable Android `Settings` hierarchy, and supports all Android 8.0+ to 16+ design schemes (`Material 3 Expressive`, `Material You`, `Material 3 Classic`, `Google Material 2`, `Android 9 Pie`, `Material 1 Quantum Paper`, and `Holo Classic`) in `System`, `Light`, and `Dark` modes with interactive live preview cards.

Linux direct ALSA setup checks exact rate, channels and integer format separately, adapting only period/buffer sizes to hardware limits. Exclusive playback suspends matching PipeWire card sinks and sources and restores them afterward. Rejected constraints report format/rate/channel details without shared-output or resampling fallback. Regression and silent libasound ABI tests are not physical Bazzite/DAC acceptance; issue #23 remains open pending that check.

New V6 output stores encoder generation and selected mode in metadata, and playback identifies that V6 mode. The binary container remains v5-compatible; old unmarked files and classic-encoder output are not relabelled V6. Metadata/artwork-only copies retain encoder provenance.

The player Load CD and ripper Load / scan audio CD actions close the selected tray when no disc is ready, then wait up to 30 seconds for an audio CD and retry the TOC read. The operation can be cancelled in the ripper. Drives without motorized tray loading must be closed manually; tray errors are reported. A Pioneer drive and 10-track audio CD were tested on Windows and WSL; native Bazzite optical testing remains outstanding.

## Screenshots

Captured from the v0.0.6.0-rc1 Qt app on Windows 11 (still current gallery assets; native `0.0.6.1-beta5` re-captures are outstanding — see [docs/screenshots/README.md](docs/screenshots/README.md)). Main pages are a maximised 1920×1009 window; the mini player is 320×640 and full screen is 1920×1080. No music files or CD were loaded. Appearance and available devices depend on your system.

### Music player

![Music player](docs/screenshots/rc1-win11-music-player.png)

### Play queue

![Play queue](docs/screenshots/rc1-win11-play-queue.png)

### CD ripper

![CD ripper](docs/screenshots/rc1-win11-cd-ripper.png)

### Single-track conversion

![Single-track conversion](docs/screenshots/rc1-win11-single-track.png)

### Batch album conversion

![Batch album conversion](docs/screenshots/rc1-win11-batch-converter.png)

### Metadata editor

![Metadata editor](docs/screenshots/rc1-win11-metadata.png)

### Mini player

![Mini player](docs/screenshots/rc1-win11-mini-player.png)

### Full screen

![Full screen](docs/screenshots/rc1-win11-fullscreen.png)

### About

![About](docs/screenshots/rc1-win11-about.png)

<details>
<summary>Settings tabs</summary>

### Appearance

![Settings — Appearance](docs/screenshots/rc1-win11-settings-appearance.png)

### Playback

![Settings — Playback](docs/screenshots/rc1-win11-settings-playback.png)

### CD ripper

![Settings — CD ripper](docs/screenshots/rc1-win11-settings-cd-ripper.png)

### Conversion

![Settings — Conversion](docs/screenshots/rc1-win11-settings-conversion.png)

### Batch converter

![Settings — Batch converter](docs/screenshots/rc1-win11-settings-batch-converter.png)

### Metadata

![Settings — Metadata](docs/screenshots/rc1-win11-settings-metadata.png)

### Diagnostics

![Settings — Diagnostics](docs/screenshots/rc1-win11-settings-diagnostics.png)

### System info

![Settings — System info](docs/screenshots/rc1-win11-settings-system-info.png)

</details>

## Features

- **Playback and queue:** open individual files or folders, play a playlist, seek, shuffle, loop, mute, adjust volume, and export the current track to WAV. Folder Queue can automatically load sibling tracks.
- **Supported audio:** plays `.7ZLAF` versions 1 through 5, WAV, FLAC, MP3, M4A, OGG, Opus, AIFF, and other formats where the necessary decoder is available. Single-track and batch conversion accept common audio inputs, including WAV, FLAC, AIFF, MP3, M4A and OGG.
- **Lossless encoding:** convert audio into `.7ZLAF` v5 with selectable profiles. The encoder decodes its result and compares SHA-256 hashes of the decoded PCM. Encoding an already-lossy input preserves its decoded PCM; it cannot restore audio lost in the original encoding. `.7ZLAF` is an application-specific format, not a standard `.7z` archive.
- **CD ripping:** scan audio CDs, choose tracks, edit metadata, select a ripping engine and error-correction mode, and encode to `.7ZLAF`. Options include drive read offsets, C2 error-pointer probing where supported, CUETools Database (CTDB) verification/repair where data is available, a rip log, and loading results into the player.
- **Tags and artwork:** use local or embedded artwork, edit track/album information, save cover art, or search iTunes and MusicBrainz/Cover Art Archive online. Lookup requires an internet connection and availability of the external services.
- **Sound and appearance:** a 10-band equalizer with presets, output-device selection, an exclusive/bit-perfect mode where supported, a real-time spectrum visualizer, and configurable Aero-style effects. OpenGL is used when available, with a CPU rendering fallback.
- **Diagnostics:** each tab includes a collapsible verbose terminal. Press `F12` to show or hide it.
- **Verification and benchmarks:** `7zlaf-cli verify <file|folder> --tamper` runs an independent bit-exact round-trip check (source PCM → `.7ZLAF` → PCM, byte-for-byte plus SHA-256). Published size and speed comparisons against FLAC, the plain-LZMA2 baseline and an explanation of how PCM is prepared before LZMA2 are in [docs/benchmarks/](docs/benchmarks/README.md) and [docs/PCM_BEFORE_LZMA2.md](docs/PCM_BEFORE_LZMA2.md).

## Install and run

### Windows x64

1. Ensure the **Microsoft Visual C++ 2015–2022 Redistributable (x64) 14.44+** is installed (standard on updated Windows 10/11 systems; the MSI checks `msvcp140.dll >= 14.44.35207.0` up front on clean systems).
2. Download `7ZLAF-Studio-0.0.6.1-beta5-x64.msi` from the [v0.0.6.1-beta5 release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1-beta5).
3. Open the MSI to install for the current Windows user, then launch **7ZLAF Studio** from the Start menu.
4. Uninstall through Windows Settings under installed apps.

In the `0.0.6.1-beta5` MSI (`packaging\windows\dist\7ZLAF-Studio-0.0.6.1-beta5-x64.msi`, numeric `ProductVersion` `0.6.13`), the per-user installer wizard defaults to `%LOCALAPPDATA%\Programs\7ZLAF Studio` and provides installation folder and default rip/conversion output folder pages, Start Menu and Desktop shortcut toggles, per-user `.7ZLAF` file association, File Explorer folder context-menu integration, `7zlaf-cli.exe` + optional user `PATH` registration, initial theme/V6 encoder/CD preference defaults, and a `"Launch 7ZLAF Studio"` finish checkbox (all also controllable via unattended `msiexec /qn` properties; see [docs/INSTALLERS.md](docs/INSTALLERS.md)). The older Python-era [v0.0.5.37 release](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.37-r2) and [v0.0.5.31 portable ZIP](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.31) remain archived on GitHub Releases.

### Linux x86_64 Flatpak (GTK3 Wayland / X11)

Install Flatpak for your distribution, download `7ZLAF-Studio-0.0.6.1-beta5-x86_64.flatpak` from the [v0.0.6.1-beta5 release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1-beta5), and run the following in the download directory:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user flathub org.freedesktop.Platform//24.08
flatpak install --user ./7ZLAF-Studio-0.0.6.1-beta5-x86_64.flatpak
flatpak run com.github.TenPandaBNM.ZLAFStudio
```

To remove the app, run `flatpak uninstall --user com.github.TenPandaBNM.ZLAFStudio`. The `0.0.6.1-beta5` Flatpak runs the unified C++23 **Ultimate++ `v2026.1` (`BSD-2-Clause`)** desktop application on Wayland (with automatic X11 fallback via `--socket=fallback-x11`) and requests network (for opt-in HTTPS metadata/CTDB lookup), home-directory, audio (`pulseaudio`), Wayland/fallback-X11, GPU/device access, and read-only access to `/media` and `/run/media`. Optical-drive access still depends on host permissions and hardware. See [docs/INSTALLERS.md](docs/INSTALLERS.md) for full Flatpak and AppImage details.

### macOS and other environments

The source contains platform-specific paths for Windows, Linux and macOS, but this release supplies packaged installers only for Windows x64 and Linux x86_64. The macOS CD path relies on `drutil` and `cdparanoia`; it is not a packaged or verified macOS release.

## Getting started

### Play music

1. Open **Music Player & Visualizer** and select **Add Audio Files** or **Add Folder**.
2. Double-click a queue entry, then use the playback controls and seek bar. Choose an output device if needed.
3. Use **EQ: Show/Hide** for the equalizer and the Aero toolbar to adjust the visual effects. Exclusive mode bypasses the equalizer and software volume controls when supported.
4. Use **Online Art & Tags**, **Set Art**, or **Save Art** to manage artwork and metadata.

Shortcuts outside text fields: `Space` plays/pauses, Left/Right seek, Up/Down adjust volume, `M` toggles mute, `L` cycles loop modes, and `F12` toggles the terminal.

### Playback regression harness

With Python and NumPy installed, run from the repository root:

```sh
python -m unittest discover -s tests/playback_harness -p test_playback.py -v
```

The headless harness exercises both platform source copies using generated WAV and `.7ZLAF` v1 fixtures, playback controls and a fake audio backend.

#### Standalone playback and encoder test app

The standalone tester detects the configured Desktop when it opens and writes a timestamped text report there after each run. Select a `.7ZLAF` file or directory and optionally a rip log for PCM CRC32 comparisons. Without a rip log, CRC values are informational. The optional encoder benchmark uses a representative middle-track excerpt (30 seconds where available, shorter for short tracks), a temporary WAV, and the unchanged Fast v5 profile. It reports excerpt position/duration, silence, elapsed time, size, throughput and exact round-trip integrity without modifying source files. Encoding time includes the encoder's built-in verification; it is not an isolated codec-only measurement.

The optional hardware test plays up to one second in shared and requested exclusive modes. **Lower the output device's volume first**: exclusive mode bypasses software volume. Use **Refresh output devices** to select a PortAudio endpoint, preferably WASAPI on Windows or direct ALSA on Linux. The report records device details, actual stream routes, rates, attempts and underflows. A selected-endpoint mismatch, changed stream rate or exclusive fallback is a failure, not a pass. WASAPI shared playback permits Windows mixer conversion on the selected endpoint; this is not bit-perfect. PipeWire clock-setting success alone is never proof of exclusive output. A successful exclusive stream is not independent proof of bit-perfect DAC output or long-term playback reliability.

Reports include the upstream [lfreist/hwinfo](https://github.com/lfreist/hwinfo) system inventory and the audio endpoints reported by PortAudio. **The report can contain serial numbers, network addresses and other identifying details; review it before sharing.** It remains local and is not uploaded. The inventory is limited to information the OS exposes and the upstream hwinfo example reports; inaccessible fields appear unknown or as errors, and a missing helper is explicitly logged.

Build each artifact on its target platform with Python, NumPy, sounddevice, PySide6, PyInstaller, Git, CMake and a C++23 compiler installed. The build downloads the pinned MIT-licensed hwinfo dependency and includes its license. On Windows run `powershell -NoProfile -ExecutionPolicy Bypass -File tests\playback_harness\build_playback_windows.ps1`; the executable is in `build\playback-harness\dist`. On Linux, also install `xdg-user-dir` (for default Desktop lookup), `libportaudio2` and `appimagetool`, then run `bash tests/playback_harness/build_playback_linux.sh`; the AppImage is in `build/playback-harness`. The Qt GUI uses native Wayland only on Linux, with no X11 fallback. Running an AppImage uses FUSE (`libfuse2`), or pass `--appimage-extract-and-run` where FUSE is unavailable; `--headless` with `--log-dir` runs without a display or `xdg-user-dir`. Linux builds depend on target architecture and system libraries (including host `glibc`, ALSA `libasound2` and Wayland); build on a compatible target distribution. Helper execution failures report permissions/noexec/security-policy checks, never silently change host permissions. This legacy Python harness utility is separate from the native C++23 production installer and player.

To test existing `.7ZLAF` files without changing them, use the real-file harness (requires NumPy and sounddevice). Provide one file or a directory and optionally a rip log with track CRC32 values:

```sh
python tests/playback_harness/playback_real_files.py --source windows --rip-log "PATH_TO_RIP_LOG" "PATH_TO_ALBUM"
```

Use `--source linux` to test the Linux source. The tool decodes each file, checks its PCM length, optionally compares its CRC32 with the log, and verifies sample blocks at the beginning, middle and end using the playback renderer. Without a log, the CRC is informational, not an independent losslessness check. The tool does not open an audio device; GUI operation, other codecs, full real-time output and hardware bit-perfect behavior still require separate testing.

### Rip an audio CD

1. Insert an audio CD, open **CD Ripper**, refresh/select the optical drive, and choose **Scan Audio CD**.
2. Select tracks, adjust titles and album metadata, and optionally look up the disc or artwork online.
3. Choose **Save To**, a profile, and the desired correction, C2, CTDB, and logging options.
4. Choose **Rip Selected CD Tracks → .7ZLAF v5** and review the progress and rip log.

A physical drive and disc are required. Drive detection, raw CD reads, C2 reporting, and secure-rip behavior vary by OS, drive, driver, permissions, and disc condition. Online verification and repair depend on a matching CTDB entry and available parity data; they are not guaranteed. Back up important discs and inspect the log.

### Convert audio

- **Single Track:** select a source, profile, tags and optional artwork, then choose **Encode to .7ZLAF v5** and pick the destination in the save dialog.
- **Batch Album Folder:** select an album folder and output folder, choose whether to include subfolders, skip existing files, embed art, look up missing metadata, or load results in the player, then start conversion.

By default, the app uses the configured default output folder (from the `0.0.6.1-beta5` Windows MSI `OUTPUTFOLDER` / Linux first-run setup `setup/default_output_dir` preference when set, or the OS-resolved Music folder including XDG Music on Linux; the older stable **v0.0.5.37** MSI did not prompt for output locations) as a starting point for rip and conversion output. The batch converter suggests an album subfolder. Choose another destination in the relevant tab whenever needed.

## UI design reference & `0.0.6.0` -> `0.0.6.1-beta5` feature notes

The [Windows Media Player-inspired CSS style guide](docs/design-preview/windows-media-inspired-style-guide.css) defines original design tokens and component states used as the visual specification for the Qt 6 overhaul. It is a static web design reference rather than a runtime stylesheet: the native C++23 Qt 6 Widgets desktop application renders via Qt QSS and `QPainter` (the earlier `v0.0.5.37` Tk interface has been retired on `7ZLAF-in-C-Major`). The [7.css documentation](https://khang-nd.github.io/7.css/) is an additional reference for Windows 7-style controls; the preview uses its own CSS and does not require the framework.

Open [the static UI preview](docs/design-preview/ui-preview.html) in a browser to see the player, queue, CD ripper, and converter concepts. It runs locally without a server; navigation opens separate pages, but the application controls are mock-ups and do not perform actions.

The historical Python [Qt prototype](legacy/python_qt_preview/qt_preview.py) (preserved under `legacy/` for cross-language parity verification) served as the design baseline for the active native C++23 Qt 6 desktop application (`apps/studio/`). The supplied 7ZLAF logo is the default album artwork (`assets/default-album-art.png`). Its original styles also draw inspiration from [Aero10](https://github.com/vaporvance/aero10); it does not bundle Aero10 assets or require system theme modifications. Add files or a folder (or pass file/folder paths on the command line), then double-click a queued track to play. Play/pause, stop, previous/next, **Loop** (`Off`, `Loop All`, `Loop One`), deterministic **Shuffle**, seek and volume stay synchronized across the main, **Mini player** and **Full screen** views, with live track metadata, artwork and spectrum, plus a **Clear queue** button on both the Player inspector and Play Queue page that safely cancels any in-flight decode. **Artwork & tags** opens the **Metadata** page directly. Use close or Escape to return to the main window. On Linux, direct launches require a working Wayland session and use Qt's Wayland backend, not X11 or XWayland.

The `0.0.6.1-beta5` Linux Flatpak (`org.freedesktop.Platform//24.08`) and AppImage run the unified C++23 **Ultimate++ (`v2026.1`, `BSD-2-Clause`)** desktop application (`7zlaf-studio`) with theme-tinted **SVG Repo Orchid (`MIT`)** vector icons over GTK3 (`GDK_BACKEND=wayland,x11`); the retired Python/Tk classic player and 40+ MB Qt 6 shared-library bundle are no longer shipped. The Flatpak uses the same application ID (`com.github.TenPandaBNM.ZLAFStudio`) and branch as the stable release and upgrades it cleanly when installed.

For the AppImage, make the downloaded file executable (`chmod +x 7ZLAF-Studio-0.0.6.1-beta5-x86_64.AppImage`) and run it from a Wayland session. It is an x86_64 Linux build, so older distributions may not provide compatible system libraries. FUSE is normally required; if unavailable, run it with `--appimage-extract-and-run`. See [docs/INSTALLERS.md](docs/INSTALLERS.md) for build and compatibility details.

**Queue, conversion & job safety (`0.0.6.0` beta 2+ / `0.0.6.1-beta5`):** the in-memory queue supports files/folders, removal and clearing. Single-track and batch conversion use the `.7ZLAF` v5 profiles with SHA-256 lossless verification before publishing outputs. Existing tags are copied, and artwork embedding can be independently enabled for single and batch conversion in Settings. Single conversion permits title/artist/album/year overrides; batch conversion can override nonempty artist, album and year fields when enabled in Settings. Batch conversion optionally includes subfolders, preserves relative folders and skips existing outputs. Its load-in-player option queues newly created tracks only after the batch succeeds, without starting playback. Existing files are never overwritten, and source files are not edited. Conversion defaults to the Fast profile. Single conversion, batch conversion and CD ripping share one task slot; batch and CD tracks are processed sequentially. The codec uses multiple worker threads within a track according to the selected V6 mode. Decoder/device failures appear in Activity, the status bar and an error dialog. Jobs run off the UI thread; cancellation is cooperative and can wait for a codec stage to finish. Closing requests cancellation and waits safely for worker threads to stop. Completed output files are retained after cancellation or a later failure.

**V6 encoder modes, profile gating, and local 1–10 benchmark (`src/zlaf_encoder.cpp`, `src/budget.cpp`, `src/encoder_benchmark.cpp`; historical Python reference in `legacy/python_qt_preview/low_end_encoder.py` and `legacy/python_qt_preview/encoder_benchmark.py`):** **Settings > Conversion > Encoder backend** defaults to **V6 - Standard (8 Threads mode)** (`v6_standard`) for new installs and **Reset all settings...**, alongside **V6 - Potato (1 Thread Mode)** (`v6_potato`, retaining the single-worker Low-End Compatible budget, migrating saved `low_end`), **V6 - High (1/2 CPU Mode)** (`v6_high`, targeting `max(1, logical_threads // 2)`), **V6 - Experimental (ALL THE THREADS)** (`v6_experimental`, targeting `max(1, logical_threads)`), and preserved **Standard v5 (multi-core)** (`classic`). Logical CPU thread counts query in-process `lfreist/hwinfo` with OS fallback, while worker budgets clamp safely against OS CPU affinity and available RAM without nested thread oversubscription, surfacing active clamping in logs/notices (thread counts are concurrency targets, not guaranteed CPU percentages). Compression-profile UI controls (`Fast` / `Aggressive` / `Insane`) are enabled only when **Standard v5 (multi-core)** (`classic`) is selected and are grayed out across all four V6 modes—using `Fast` effectively for V6 UI jobs without deleting or overwriting the user's saved `classic` profile choice, while programmatic codec APIs still accept all three profiles. All V6 modes write bit-exact standard `.7ZLAF` v5 files (`7ZLAF\x05`) compatible with native C++23, Android Kotlin, and legacy Python v5 decoders across supported 8/16/24/32-bit mono, stereo and multichannel integer PCM, preserve tags/artwork and SHA-256 round-trip verification, require no GPU or AVX/AVX-512 instructions, cap LZMA2 dictionaries to 4–8 MiB, and run in-process C++23 worker threads with zero Python or `multiprocessing` subprocesses (`1` worker in **V6 - Potato**). The non-destructive local **Encoder Benchmark** (`zlaf_run_encoder_benchmark` / **Run Encoder Benchmark (1-10 Score)**) benchmarks either a bounded up-to-30 s non-silent excerpt of a local file (preserving the source file untouched) or a deterministic stereo reference signal, verifies independent post-encode SHA-256 and byte-exact PCM round-trip reconstruction (`score=None` with an explicit error on any failure), writes local `.txt` raw log and `.json` structured reports without network uploads, and computes a deterministic `[1.00, 10.00]` score from fixed reference curves (`60%` raw PCM throughput normalized against `1.25 MiB/s`, `40%` lossless compression factor normalized against `1.38x`)—explicitly disclosing that scores depend on input audio, sample format, background load, and mode/profile rather than serving as a universal calibrated hardware rating. Historically, during the `0.0.6.0` beta6 Python baseline on an 8-core / 16-thread Windows desktop (Ryzen 7 7800X3D) using a deterministic `180 s` (`30.28 MiB`, `31`-chunk) synthetic 44.1 kHz / 16-bit stereo WAV fixture, 8-worker V6/parallel encoding produced byte-for-bit identical `.7ZLAF` audio streams to single-worker Potato/`low_end` while reducing wall time from `44.10 s` to `11.63 s` (`3.79x`, `Fast`), `72.26 s` to `14.08 s` (`5.13x`, `Aggressive`), and `84.35 s` to `15.72 s` (`5.37x`, `Insane`); see [docs/benchmarks/](docs/benchmarks/README.md) for native C++23 (`0.0.6.1-beta1-cpp` through `0.0.6.1-beta5`) speed and compression measurements against FLAC. Synthetic fixtures do not replace varied real-world recordings, and low-end target CPUs have not been physically benchmarked in this environment.

**Optional batch online lookup:** **Settings > Batch converter > Auto-lookup missing tags/art** is off by default. When enabled, missing fields or artwork cause the track title and artist to be sent to iTunes, and artwork may be downloaded from the returned URLs. The lookup requires an existing artist and title (the filename is used when title metadata is missing), matches those fields exactly ignoring case and whitespace, and checks an existing album if present. It refuses ambiguous albums or years, unavailable requested metadata/artwork, and failed requests rather than publishing a speculative result. Existing fields and batch overrides are preserved. A failure stops the batch; previously completed files remain. Existing outputs are skipped without lookup, and cancellation may wait for a network timeout. Exact matching cannot guarantee that releases with identical metadata are the same recording.

**Conversion-page metadata and artwork:** both **Single track** and **Batch converter** have an explicit **Look up missing metadata and album art online** button and an optional replacement-cover file chooser. Single-track conversion includes title, artist, album and year overrides. Lookup fills missing album/year and artwork using the exact-match rules above and shows a cover preview; the result is applied only if the source has not changed. For a batch album, lookup reads the first top-level audio file, enables common album-tag overrides for review, and applies the selected cover to every output without copying that track's title to the other tracks. Use one album per folder and review the returned album before encoding. Online lookup is user-initiated; no upload of source audio is performed. Artwork embedding still follows the corresponding Conversion/Batch converter setting. A source change clears downloaded artwork, and selecting a local cover explicitly overrides it.

**Codec, audio output & spectrum architecture (`0.0.6.1-beta5` native `lib7zlaf`):** Native C11/C++23 `lib7zlaf` (`src/zlaf_decoder.cpp`, `src/audio_decode_any.cpp`, `src/audio_backend.cpp`, `src/spectrum.cpp`) compiles baseline x86_64 binaries on Windows and Linux without requiring AVX, AVX-512, an AMD APU, shared GPU memory, or external Python/FFmpeg subprocesses (the historical Python-era C11 decoder source remains archived at `legacy/python_classic/codec/_7zlaf_fast.c` solely for the legacy playback harness). On Windows, standard formats (FLAC, MP3, M4A, Ogg, Opus, AIFF) decode losslessly in-process via Windows Media Foundation alongside native RIFF WAV and `.7ZLAF` v1–v5. On Linux, shared playback connects directly to PulseAudio / PipeWire's Pulse server (with direct ALSA `libasound.so.2` `hw:CARD=...,DEV=...` for exclusive bit-perfect hardware output). Spectrum updates run independently at 30 Hz, calculate one Cooley-Tukey/Bluestein FFT for visible views and do not repaint hidden players, mapping the actual sample rate to 15 logarithmic bands from 20 Hz to 20 kHz (limited by Nyquist and the 4096-frame FFT resolution), with Hann-window amplitude normalization and a -72 to 0 dBFS display range. Channels are analyzed separately so opposite-phase stereo is not cancelled; displayed levels follow rendered output volume/EQ, except in direct integer mode where these controls are bypassed. Intel Pentium Silver N5030 hardware has not been physically tested.

The **Mini player** now has a 1:2 portrait client area, with synchronized square album artwork at the top and the playhead, time and playback controls below. Resizing preserves these proportions on Windows and Linux; compositor/title-bar decorations are outside the client-area ratio.

On **Windows**, the preview registers native System Media Transport Controls for keyboard/headset and system-flyout commands, title/artist/album/artwork and seek timeline updates. The main window's taskbar thumbnail has previous, play/pause and next buttons and reconnects after Explorer restarts. These APIs control the existing audio engine rather than replacing Windows audio output. Failures are reported in Activity/status; media-key callbacks are queued onto Qt's GUI thread. This integration is separate from taskbar thumbnail controls and requires the native Windows Qt backend, not offscreen mode.

For **Windows bit-perfect playback**, open **Settings > Playback**, refresh audio devices, select a unique **WASAPI** endpoint and enable **Bit-perfect output (WASAPI exclusive)**. The player requests the source rate and an explicit integer hardware format with software volume, EQ, fades, dithering and clipping bypassed. Eight-bit PCM is expanded losslessly to 16-bit. Unsupported formats or a busy endpoint fail without shared fallback; identical device names are rejected as ambiguous. Exclusive access may prevent other applications from using the device. Actual DAC output has not been physically verified.

**Beta5 shared endpoint selection:** leave exclusive output off and select any listed output, or explicitly choose **System Default (Shared)** for desktop routing. Saved selections resolve against refreshed device identities rather than stale PortAudio indices. Removed or ambiguous endpoints fail visibly instead of switching devices. WASAPI shared streams enable Windows automatic format conversion on that same endpoint (for example 44.1 kHz source on a 48 kHz desktop mix); shared status is explicitly non-bit-perfect. Linux's desktop default prefers PulseAudio/PipeWire, with a reported PortAudio fallback only when no explicit endpoint was selected.

For **Linux bit-perfect playback**, open **Settings > Playback**, select **Refresh audio devices**, choose the DAC's **ALSA hw** device, then enable **Bit-perfect output (direct ALSA hardware)** and play a track. Kernel `/proc/asound/pcm` discovery includes wired analog/headphone and USB playback devices which PortAudio can omit while PipeWire owns them. These additional endpoints open directly through `libasound.so.2` with a stable `hw:CARD=...,DEV=...` identity, no conversion plugins, and checked hardware rate/channel/integer-format parameters. Refresh and reselect previously saved numeric card identities after this update. Direct hardware output preserves the source rate and integer PCM and bypasses software volume, EQ and fades. A missing/busy DAC or unsupported rate is an error, never a silent fallback to shared output. Bazzite normally routes desktop audio through PipeWire over ALSA; Bluetooth audio generally cannot use this raw ALSA mode. Shared PipeWire/PulseAudio playback is not labelled bit-perfect: desktop mixers can change the rate/volume. Direct ALSA access may be unavailable in a Flatpak or may need the selected DAC released by the desktop sound server; do not assume every sandbox or device supports it.

For **gamescope**, enable its native xdg-shell clients: `gamescope --expose-wayland -- ./7ZLAF-Studio.AppImage` (substitute the actual filename), or `gamescope --expose-wayland -- flatpak run com.github.TenPandaBNM.ZLAFStudio`. The AppImage also accepts `--gamescope` to launch a nested native-Wayland gamescope instance from a Wayland desktop. For Steam launch options use `gamescope --expose-wayland -- %command%` where appropriate for the session. A compositor that does not expose a native Wayland socket cannot run this Wayland-only preview; there is no XWayland workaround. Startup preserves gamescope's socket name, refuses stale/ambiguous endpoints and writes actionable preflight failures to `$XDG_STATE_HOME/7zlaf-studio/startup.log` (default `~/.local/state/7zlaf-studio/startup.log`; Flatpak uses its own state directory). Steam app IDs are passed to Qt for native window identification.

The **Media Player** CD playback panel provides drive refresh, disc loading, eject and **Play selected CD tracks**. The CD ripper retains drive refresh, disc scan, eject, a persistent **Drive read offset** (`-4096` to `+4096` samples), a **Read mode** selector (**Secure (multi-pass / paranoia)** by default, or **Fast / Burst (1-pass, no re-read — unverified)** for known-good discs), and an **Output format** selector (**WAV (uncompressed PCM)** by default, or **.7ZLAF v5 (lossless)** using the selected global **Settings > Conversion > Encoder backend** and compression profile) with optional CUETools Database (**CTDB**) whole-disc verification and Reed-Solomon repair. **Fast / Burst** mode reads each Red Book sector once (`1x` sector reads, e.g. `192` sectors vs `390` sectors in **Secure** mode on a 192-sector fixture) without redundant cache-defeated re-reads or overlap jitter passes, explicitly labels the CD read as unverified in the UI and `rip_log.txt`, preserves independent **C2** and **CTDB** toggles without silent overrides, and still fails closed on short/truncated or unreadable sectors without error concealment while retaining full SHA-256 PCM verification on `.7ZLAF` outputs. **Settings > Playback > CD Playback** provides **Automatically load inserted CDs into queue (never auto-play)** plus playback C2/DSP controls; the independent online metadata/artwork toggle remains available under **Settings > CD ripper**. Both automatic toggles are enabled by default and restored by **Reset all settings...**. Disabling player auto-load never disables ripper detection or online lookup. Inline ripper artist/album/year/title edits and manual online corrections propagate to the same disc already queued; eject clears both views and invalidates late lookups without deleting completed rips. When enabled, startup or newly inserted audio CDs are queued in `"stopped"` state (never auto-playing until explicit **Play** or double-click), existing local files in the queue are preserved, disc removal invalidates stale CD entries for that drive, and online TOC lookup updates queued track titles, artist, album, year, and main/mini/full-screen cover art while protecting any manual release selection against late automatic lookup responses. **Single track**, **Batch converter**, and **CD ripper** also include **Manual online search...** to search iTunes, MusicBrainz/Cover Art Archive, and CD TOC catalogues without uploading audio, preview candidate tags and cover art without auto-applying the first hit, and explicitly override detected metadata/artwork (preserving per-track titles in batch mode). All MusicBrainz and Cover Art Archive requests use an app-specific `User-Agent` (`7ZLAF-Studio/0.0.6.1-beta5 ( https://github.com/TenPandaBNM )`), share a cross-thread monotonic rate limiter (~1.1 s spacing), honor numeric and HTTP-date `Retry-After` headers, and report HTTP 503 rate caps clearly. Per official MusicBrainz rate-limiting policy, proper `User-Agent` identification avoids the shared anonymous bucket (per-agent caps are aggregate), while the separate ~1 request/second per-IP limit applies equally to authenticated and anonymous requests; logging in does not raise MusicBrainz rate limits, so account login credentials are not requested or stored.

Track and album fields on the CD page are editable. Both WAV and `.7ZLAF` output embed resolved or manually corrected title, artist, album, year, track number and available validated cover art; filenames use `NN - <Title>` when a title is known. WAV uses supported ID3v2 metadata; `.7ZLAF` uses v5 header metadata and verifies exact decoded PCM SHA-256 against the staged rip before publishing. Enhanced/mixed-mode CDs clamp the audio lead-out before trailing data sessions. When **Verify/repair via CUETools DB (CTDB)** is enabled in **Settings > CD ripper** (opt-in, off by default because it sends disc TOC/CRC queries to `https://db.cue.tools`; parity downloads use `https://s3.amazonaws.com/p.cuetools.net/<id>`), ripping requires all audio tracks on the disc, stages the whole disc in a temporary folder with the configured read offset, verifies track/disc CRCs before attempting canonical CUETools v3 GF($2^{16}$) Reed-Solomon parity repair, logs any detected CTDB offset, independently re-verifies repaired audio before publishing WAV or `.7ZLAF` outputs, never labels unverified or concealed audio bit-perfect, and never publishes partial or corrupt files on failure or cancellation. Opt-in **Use hardware C2 error pointers** uses Win32 `IOCTL_SCSI_PASS_THROUGH_DIRECT` (`READ CD` `0xBE` with 294-byte C2 pointer blocks) on Windows and `SG_IO` on Linux, failing explicitly with actionable guidance if privileges, USB bridges, or drive support reject C2 reads rather than silently downgrading. **Play selected CD tracks** streams Red Book sectors through the preview `AudioEngine` (integrating with selected WASAPI exclusive / direct ALSA hardware output or shared output without silent fallback, and stopping on unrecovered sector/C2 errors without zero-fill concealment) while coordinating drive ownership with scan, lookup, rip, and eject. **Direct CD DSP bypass** bypasses software EQ and fades during CD playback; shared desktop output is still explicitly reported as non-bit-perfect unless exclusive hardware output is active. When **Embed album art in ripped tracks** is enabled, available lookup artwork is saved as ID3 artwork in WAV files or v5 header artwork in `.7ZLAF` files, with PCM and artwork checked before publication; if artwork is unavailable, the rip proceeds without it and reports this. Optional automatic ejection and `rip_log.txt` publication happen only after all selected tracks succeed, and existing logs/files are never overwritten. Physical optical-drive detection, Windows SPTD / Linux SG_IO C2 pointers, CTDB repair against physical pressed discs, ejection, and DAC bit-perfect output are not hardware-validated in this environment; automated tests use deterministic mocks and real GF($2^{16}$) fixtures. Queue persistence is not implemented; shared-mode output-device selection is connected on both systems in beta5. Browse dialogs start in the OS-resolved Music folder.

If CTDB reports a TLS certificate hostname mismatch, the provider's HTTPS identity could not be verified. Certificate verification remains enabled and there is no plaintext HTTP fallback. Retry when the provider fixes HTTPS, or explicitly disable **CTDB verify and RS repair** to rip without independent CTDB verification; staged audio is not published when requested verification fails. A drive advertising C2 in its capability page may still reject actual C2 reads through a USB bridge or on a damaged sector; the application does not silently disable requested C2 or conceal unreadable audio.

The **Metadata** page edits title, artist, album, year and embedded artwork for .7ZLAF v5 files by creating a new output file. The source and existing destination are never overwritten, and the encoded audio fields and payload are compared before publishing. Enable or disable applying tags and artwork in **Settings > Metadata**; this editor does not yet write other formats.

The **0.0.6.1-beta5** native Qt 6 **Settings** dialog offers system, light and dark themes, simulated Windows 7-inspired light shafts, adjustable background blur and edge refraction, and window transparency. Full-screen playback uses the same blurred artwork-based glass background as the main player. Enable **Transparent window** and adjust the opacity slider to apply the appearance to the main, settings, About, change-log, mini-player and full-screen windows. On Wayland, a client-rendered effect makes their content and controls translucent; compositor-drawn decorations may remain opaque, and desktop blur is not provided. On other supported platforms transparency applies to the whole window and can interfere with Mica. Pop-up menus and tooltips use matching light/dark styling; their native window opacity is controlled by the platform. Settings persist under `QSettings("7ZLAF Studio", "Qt Preview")` so existing `0.0.6.0` beta/RC preferences carry over automatically. **About 7ZLAF Studio**, at the bottom of Settings, shows the `0.0.6.1-beta5` version and release history. The `0.0.6.1-beta5` Windows MSI uses numeric ProductVersion `0.6.13` (`0.0.6.1-beta4` used `0.6.12`, `0.0.6.0-rc1` used `0.6.8`, beta 7 used `0.6.7`, beta 6 used `0.6.6`, beta 5 used `0.6.5`, beta 4 used `0.6.4`, beta 3 used `0.6.3`, Media Hotfix 1 used `0.6.2`, original beta 2 used `0.6.1`, and beta 1 used `0.6.0`) because Windows Installer cannot encode pre-release suffixes; the increment lets it upgrade earlier releases cleanly.

Settings has **Appearance**, **Playback**, **CD ripper**, **Conversion**, **Batch converter**, **Metadata**, **Diagnostics** and **System info** tabs on both Windows and Linux. The category tabs wrap into multiple visible rows as the dialog width changes; Ctrl+Tab and Ctrl+Shift+Tab also switch categories. Page contents and the main window can scroll when space is limited. The player has a persistent 10-band equalizer (-12 to +12 dB), enabled in **Settings > Playback**; exclusive output bypasses it. Exclusive output is connected to the ALSA device selector on Linux and the WASAPI selector on Windows. All **Appearance** (`Windows 7 theme`, `Artwork background`, `Aero FX`), **Playback** (`Exclusive output`, `Folder queue` sibling auto-load, `10-band equalizer`), **CD ripper** (`Direct CD DSP bypass`, `Use hardware C2 error pointers`, opt-in `Verify/repair via CUETools DB`, `Save rip_log.txt`, `Load ripped tracks`, `Eject CD when rip finishes`, `Auto-detect CD`, `Embed album art`), **Conversion**, **Batch converter**, **Metadata**, and **Diagnostics** (live event log and optional cross-tab status bar) settings are now connected in the preview with no remaining `(placeholder)` toggles. The batch page's functional **Include subfolders** control handles recursive folder scanning; existing outputs are always skipped. **Reset all settings...** asks for confirmation (No by default), restores appearance, EQ, CD read offset and toggle defaults, and persists them. It does not change classic-player settings, installer/output folders or media files. About and Reset remain outside the tab scroll areas.

**System info** is a working diagnostic section, not a placeholder. CPU, memory and GPU inventory runs in a background worker at preview startup and can be repeated with **Detect / refresh system info**; the page includes Qt/OS/display-backend details, provider selection, GPU driver information where exposed, and explicit failures/timeouts. **Copy report** copies the displayed plain text only when clicked. Nothing is uploaded. Detected hardware is not a claim that the Qt Widgets/QPainter interface or audio engine uses that GPU.

Both platform installers statically link [lfreist/hwinfo](https://github.com/lfreist/hwinfo), an **MIT-licensed C++ library**, pinned to commit `1a77a8088919b98b417ab3ffd0ac5d0eb3a6ba96` (2.0.0), directly into `lib7zlaf` (`src/system_hwinfo.cpp`). This is unrelated to commercial HWiNFO/HWiNFO Pro or the distribution `hwinfo` CLI: **no separate hardware-tool installation, paid licence, elevation or runtime download is required**. The report includes CPU, RAM and GPU inventory only; it does not include serial numbers, UUIDs, disk/network identity or sensor readings. GPU detection uses OS-only APIs (DXGI on Windows; sysfs on Linux) with optional vendor compute backends disabled, avoiding loading CUDA/OpenCL/vendor runtimes. Upstream MIT (`third_party/licenses/lfreist-hwinfo-MIT.txt`) and embedded PCI ID database BSD notices/source (`third_party/hwinfo/PCI-IDS-LICENSE.txt`, `pci.ids-source.txt`) accompany every packaged distribution in `licenses/`.

When `lfreist/hwinfo` omits or fails on a field, `lib7zlaf` falls back to native OS queries (Windows DXGI / `GlobalMemoryStatusEx` / CPUID; Linux `/proc` and PCI `/sys/bus/pci/devices` sysfs). No sudo, X11/XWayland, `glxinfo` or privileged probing is used. VMs, WSL and Flatpak can limit device visibility; reports reflect the adapters exposed by the OS/library rather than guessing physical GPU names. Flatpak does not execute host commands to bypass its sandbox.

Maintainers need Git, CMake >= 3.22, Ninja, and a C11/C++23 compiler (tested with Visual Studio 2022/2026 MSVC and GCC 14/15). On Windows and host Linux builds, `python scripts/build.py --test` automatically builds and stages the pinned `lfreist/hwinfo` library via `third_party/hwinfo/build_hwinfo.py` when `third_party/hwinfo/prebuilt` is not yet present; the Flatpak manifest (`packaging/linux/linux-flatpak.yaml`) compiles `lfreist/hwinfo` and `7zlaf-studio` directly inside `org.kde.Sdk//6.11`.

On Windows, the `0.0.6.1-beta5` MSI installs the single **7ZLAF Studio** application (`7ZLAF-Studio.exe`, plus optional `7zlaf-cli.exe`) with Start Menu and optional Desktop shortcuts—retiring the earlier beta-era separate `7ZLAF Qt Preview` shortcut and classic Tk executable. The full change-log HTML (`assets/full-changelog.html`) is both embedded in `7ZLAF-Studio.exe` via Qt resources and staged in the MSI, Flatpak, and AppImage; `packaging/windows/test_msi.ps1` verifies its inclusion.

The About window's underlined **View full change log from master** link opens a separate, scrollable offline page with all release notes and benchmarks from the fetched master snapshot, including its source commit and date. Production `0.0.5.x` release history is kept distinct from the `0.0.6.x` summary. Maintainers refresh the bundled page before packaging with `git fetch origin master`, then `python scripts/sync_changelog.py` (or verify with `python scripts/sync_changelog.py --ref origin/master --check`); this extracts `CHANGELOG_DATA` from the master players without importing or executing them and preserves separate Windows/Linux histories if they differ. The page ships in the EXE/MSI, Flatpak and AppImage and needs no network access at runtime.

**Linux Aero alpha troubleshooting:** early UI review installers disabled this checkbox on Wayland. Use a transparency-capable review build, not the superseded review installers. Review 2 shows its version, Qt version, OS and actual **Display backend** at the top of Settings and in About; include these details in reports. The backend must be `wayland` or `wayland-egl` for native Wayland. At the default 94% opacity the effect is subtle; try 60% with a contrasting window behind the main preview (Settings itself remains opaque). The main window's four-pixel content border now follows the selected opacity instead of leaving a fully transparent gap; it is opaque when transparency is off. Support is selected by the Qt backend, not a distribution-name allowlist: Bazzite/Fedora, Ubuntu/Debian, Arch and openSUSE use the same path. Automated distribution-name tests only verify that selection logic; they do not prove native compositor compatibility on each distribution. Never switch to X11/XWayland as a workaround.

Review 2 validation includes the Bazzite Deck stable live image `45.20261125` (KDE/KWin, native Wayland), booted with OVMF UEFI and KVM inside Docker, plus Ubuntu 26.04 under WSLg Wayland. The 25-test Qt suite passes in both environments. Eight real KWin framebuffer captures verify light/dark themes, transparency on/off and contrasting backgrounds, including the window edges. This is virtual-machine/software-graphics coverage, not certification of every distro or physical GPU/driver combination. Windows and Docker offscreen regression runs pass with the real-Wayland-only surface test skipped.

The main and full-screen players use the loaded track's artwork as a tinted, center-cropped backdrop beneath the light shafts, falling back to the supplied logo when artwork is unavailable; the blur setting controls its softness. The blur and refraction apply only to the preview's painted background; they do not capture, blur or bend the desktop. On Windows 11 build 22621 or later the preview also requests native Mica for the window frame; the opaque Qt page backgrounds remain simulated, not Mica or Acrylic. Windows may substitute a solid color depending on system settings.

Beta 2 regression coverage includes real WAV/24-bit FLAC decoding, v5 PCM round trips, metadata/artwork preservation, batch output and cancellation safeguards, shared playback controls and automatic queue advance on Windows and native WSLg Wayland. Media hotfix service tests converted a real 44.1 kHz stereo WAV on both systems, independently decoded the resulting PCM, and verified format and available metadata/artwork; both systems also decoded a 13-track v5 album and verified single and two-track batch round trips from temporary WAV copies. Original input hashes were unchanged. A silent real-device output check passed on Windows. Media hotfix validation adds byte-exact integer-output tests, missing-accelerator failures, native Wayland socket checks, a measured 30 Hz visualizer regression, deterministic tone/dBFS/sample-rate/opposite-phase tests and portrait mini-player layout checks. Windows native tests verify real SMTC registration and metadata/artwork/timeline publication, real taskbar thumbnail creation and queued synthetic button clicks, including the complete preview lifecycle. Physical keyboard/headset presses are not yet manually verified. Five rate/channel changes with pause/resume passed against a real, isolated PulseAudio server and null sink; this checks client/server output, not audible DAC output. The WSLg audio-server socket is absent in this environment, and physical DAC/optical-drive behavior remains unverified. Gamescope could not initialize on this WSL GPU (`VK_EXT_physical_device_drm` unavailable), so gamescope session compatibility is not claimed as hardware-validated.

To build the native Windows desktop application and MSI installer from source, run `python scripts\build.py --test` from the repository root (producing `build\7ZLAF-Studio.exe`, `build\7zlaf_core.dll`, and `build\7zlaf-cli.exe`), then run `powershell -NoProfile -ExecutionPolicy Bypass -File packaging\windows\build_msi.ps1`. See [Windows build instructions](packaging/windows/WINDOWS_BUILD.md) and [docs/INSTALLERS.md](docs/INSTALLERS.md); test the MSI in a disposable Windows environment when verifying upgrade flows because it shares the production `UpgradeCode` and upgrades an existing installation.

## Repository Layout & Build from Source

```text
7ZLAF-Studio-Portable/
├── LICENSE               # First-party project MIT License
├── NOTICE                # Third-party licence caveats, Qt 6 LGPLv3 & API notices
├── CMakeLists.txt        # Root C11/C++23 CMake project (lib7zlaf, 7ZLAF-Studio, 7zlaf-cli)
├── include/zlaf/         # Public C11 ABI header (zlaf_core.h)
├── src/                  # Core C11/C++23 lib7zlaf implementation
├── apps/
│   ├── studio/           # Native C++23 Qt 6 Widgets desktop application (7ZLAF-Studio)
│   └── cli/              # Standalone command-line tool (7zlaf-cli)
├── assets/               # Application icons, default album art & bundled full-changelog.html
├── third_party/          # Pinned MIT lfreist/hwinfo builder & third-party license notices
├── android/              # Kotlin + Jetpack Compose Android player (gradle/libs.versions.toml)
├── packaging/
│   ├── windows/          # WiX v5 x64 MSI installer (build_msi.ps1, build_msi.wxs, WINDOWS_BUILD.md)
│   └── linux/            # Native-Wayland Flatpak & AppImage packaging
├── scripts/              # build.py, sync_changelog.py, audit_artifacts.py, compare_flac.py
├── tests/
│   ├── cpp/              # C++23 lib7zlaf CTest verification suite
│   ├── parity/           # C++23 <-> Python bit-exact parity, audit, changelog & installer tests
│   └── playback_harness/ # Standalone hardware & real-file playback verification harness
├── docs/                 # HOW_IT_WORKS.md, INSTALLERS.md, AI_DISCLOSURE.md, screenshots/, licensing/, audits/
└── legacy/               # Isolated historical Python prototypes (python_qt_preview/, python_classic/)
```

- **Native C11/C++23 + Unified Ultimate++ Desktop Build (`0.0.6.1-beta5`):** requires CMake >= 3.22, Ninja, and a C11/C++23 compiler (MSVC 2022/2026 on Windows x64; GCC 14/15 or Clang 18+ plus `libgtk-3-dev`, X11/Fontconfig/Freetype dev headers, `libasound2-dev`, and `libcurl4-openssl-dev` on Linux x86_64) — zero Qt SDK required for default Windows or Linux builds (`third_party/upp/uppsrc` is vendored under `BSD-2-Clause`; Flatpak uses `org.freedesktop.Platform//24.08`). Run `python scripts/build.py --test` from the repository root to compile `7zlaf_core.dll` / `7zlaf_static`, `7ZLAF-Studio.exe` / `7zlaf-studio`, and `7zlaf-cli`, and execute all three CTest suites (`test_lib7zlaf`, `test_studio_logic`, and `test_7zlaf_studio_gui`).
- **Windows MSI & Linux Wayland Packaging:** on Windows, package the single-app MSI (`packaging\windows\dist\7ZLAF-Studio-0.0.6.1-beta5-x64.msi`, numeric `ProductVersion` `0.6.13`) with WiX CLI 5.0.2 and `packaging\windows\build_msi.ps1`. See [packaging/windows/WINDOWS_BUILD.md](packaging/windows/WINDOWS_BUILD.md) and [docs/INSTALLERS.md](docs/INSTALLERS.md).
- **Android Build (`android/`, `0.0.0.5-a`):** run `./gradlew :app:copyNamedDebugApk` inside `android/` (`android/gradle/libs.versions.toml` is auto-discovered by Gradle). See [android/README.md](android/README.md).

For full architecture and implementation notes across the C11/C++23 `lib7zlaf` codec, `7ZART` v1–v3 cover-art restoration, WASAPI/ALSA bit-perfect audio engine, hardware C2 + CTDB optical ripper, Qt 6 Studio UI, Android app, and packaging, see [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md).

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

- **Qt 6 Desktop UI (`LGPL-3.0`, dynamic):** Desktop builds (`7ZLAF-Studio` on Windows x64 and native Wayland Linux) dynamically link unmodified Qt 6 shared libraries (`Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Network`, `Qt6Svg`, `Qt6WaylandClient` and standard plugins) under **GNU LGPL v3.0** (`GPL`-only modules such as `QtVirtualKeyboard` are excluded). Nothing in the project's MIT License restricts your LGPL-3.0 rights to replace, relink, or debug modifications to those Qt shared libraries (`licenses/LGPL-3.0.txt`, `licenses/GPL-3.0.txt`, `licenses/Qt6-LGPL-NOTICE.txt`, and `licenses/qt*-*.spdx`).
- **Permissive Bundled Libraries (not relicensed; governed by upstream terms):**
  - Tukaani `liblzma` `v5.8.5` (desktop static) & XZ for Java `1.12` (Android) — **Zero-Clause BSD (`0BSD`)** / Public Domain.
  - `lfreist/hwinfo` `2.0.0` (desktop static) — **MIT License**, with the embedded PCI ID database elected under **3-Clause BSD (`BSD-3-Clause`)**.
  - AndroidX, Jetpack Compose, AndroidX Media3, and Kotlin libraries (`android/`) — **Apache License 2.0 (`Apache-2.0`)** (JUnit 4 under `EPL-1.0` is unit-test-only and never shipped in the APK; WiX Toolset v5 under `MS-RL` is a build-only MSI compiler).
- **OS & Platform Runtimes:** Windows APIs (WASAPI, Media Foundation, WinHTTP, DXGI, SPTD, WinRT SMTC) and the Microsoft Visual C++ Runtime, Linux Wayland/ALSA/PipeWire/`libcurl`/`SG_IO`, and Android platform `MediaExtractor`/`MediaCodec`/`AudioTrack` are external platform components governed by their respective OS/platform terms.
- **Online Metadata, Cover Art & Rip Verification:** Opt-in HTTPS queries to MusicBrainz (CC0 core / CC BY-NC-SA non-core), Cover Art Archive (per-image copyright), the Apple iTunes Search API (Apple promotional API terms), and the CUETools Database (`https://db.cue.tools`; parity via `https://s3.amazonaws.com/p.cuetools.net/<id>`) remain subject to each provider's terms; retrieved metadata and artwork are not licensed under this repository's MIT License.
- **Isolated Legacy Python Prototypes (`legacy/`):** First-party `.py` and `.c` source files under `legacy/` are covered by the project's MIT License, **however** installing or distributing external packages from `legacy/python_classic/requirements/` — specifically `mutagen` (**GPL-2.0-or-later**) — subjects any combined distribution of those legacy Python prototypes with `mutagen` to `GPL-2.0-or-later`.
