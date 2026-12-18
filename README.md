<p align="center">
  <img src="assets/7zlaf-studio-icon.png" alt="7ZLAF Studio logo" width="200">
</p>

# 7ZLAF Studio

7ZLAF Studio is a desktop music player, audio CD ripper, and lossless audio encoder built around the custom `.7ZLAF` format. It combines a play queue, spectrum visualizer, 10-band equalizer, album-art and tag tools, hardware C2 optical ripping, and single-track or batch conversion in a native **C11/C++23** application.

The current release is **[v0.0.6.1](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1)** (GitHub **Latest**), powered by the toolkit-free `zlaf_studio_logic` + `lib7zlaf` engine and the **Slint** (`Royalty-Free Desktop 2.0`, `AboutSlint`) desktop UI — keeping first-party code MIT-licensed (see [ADR-002](docs/adr/ADR-002-slint-desktop-ui.md)), packaging Windows strictly as **MSI only**, and shipping alongside the **`0.0.0.5-a`** Android player. The legacy Python-era **v0.0.5.37** archive remains available on [GitHub Releases](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.37-r2).

### `0.0.6.1` highlights

- **In-process C11/C++23 `lib7zlaf` engine (`include/`, `src/`, `apps/`):** Runs `.7ZLAF` v1–v5 multi-threaded decode, V6 CPU/RAM-bounded parallel encode (`v6_standard`, `v6_potato`, `v6_high`, `v6_experimental`, and `classic`), deterministic 1–10 local encoder benchmark, Cooley-Tukey/Bluestein FFT spectrum analyzer, 10-band RBJ peaking biquad EQ, lock-free SPSC WASAPI Exclusive / Direct ALSA `hw:` bit-perfect audio engine, first-party multi-format tagger, strict-TLS WinHTTP/`libcurl` metadata lookup, and Win32 SPTD / Linux `SG_IO` hardware C2 optical ripping with zero Python or GPL runtime dependencies.
- **Bit-exact `7ZART` v1/v2/v3 cover art & dynamic theming:** Restores embedded `7ZART\x03` Baseline/Progressive JPEGs bit-for-bit, `7ZART\x02` planar art, `7ZART\x01` raw art, and sibling `cover.jpg`/`folder.jpg` images, driving shared `512 px` soft-blur backdrops across main and Full Screen views and dual-hue album-art visualizer re-colouring.
- **Full-featured Windows MSI wizard & Linux setup:** The Windows WiX v5 MSI (`0.6.18`, upgrading `0.6.x` installs cleanly) lets users configure install and default output folders, shortcuts, `.7ZLAF` file associations, File Explorer folder context-menu integration, `7zlaf-cli.exe` (`PATH`), and initial theme/V6/CD defaults. On Linux (Wayland/X11), a fresh-install setup dialog configures output folders, translucency, PipeWire vs direct ALSA routing, and `~/.local/share` desktop integration without touching existing configs.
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

- **Playback & queue:** Open individual files or folders, manage the play queue, seek, shuffle, loop (`Off`, `Loop All`, `Loop One`), adjust volume, and control playback across main, **Mini player**, and **Full screen** views (with Windows SMTC & taskbar controls).
- **Bit-perfect output & DSP:** Configure shared desktop routing or strict zero-fallback **WASAPI Exclusive** (Windows) / **Direct ALSA `hw:`** (Linux) bit-perfect hardware output in **Settings > Playback**, alongside a 10-band equalizer and live 60 FPS FFT visualizer (optionally re-coloured from album art and visible in Full Screen and Mini Player).
- **Lossless encoding (`v5` & V6 multi-threaded):** Convert WAV, FLAC, AIFF, MP3, M4A, OGG, and Opus into `.7ZLAF` v5 files with post-encode SHA-256 PCM round-trip verification and V6 concurrency modes (`v6_potato`, `v6_standard`, `v6_high`, `v6_experimental`).
- **CD ripping:** Scan audio CDs, edit tags, choose Secure (paranoia re-read) or Fast/Burst mode, set drive offsets, probe hardware C2 error pointers, optionally verify/repair whole discs via CUETools Database (CTDB), write rip logs, and load CDs into the player queue without auto-play.
- **Tags & artwork:** Edit `.7ZLAF` metadata and cover art non-destructively, restore `7ZART` artwork, or search iTunes, MusicBrainz / Cover Art Archive, and (with a personal token in **Settings > Metadata**) Discogs online.
- **Diagnostics & benchmarks:** Inspect live logs and `lfreist/hwinfo` hardware inventories in **Settings > Diagnostics** and **Settings > System info**, verify archives with `7zlaf-cli verify <file|folder> --tamper`, and inspect codec/size comparisons in [docs/benchmarks/](docs/benchmarks/README.md) and [docs/PCM_BEFORE_LZMA2.md](docs/PCM_BEFORE_LZMA2.md).

## Install and run

### Windows x64

1. Ensure the **Microsoft Visual C++ 2015–2022 Redistributable (x64) 14.44+** is installed (standard on updated Windows 10/11 systems; the MSI checks `msvcp140.dll >= 14.44.35207.0` up front on clean systems).
2. Download `7ZLAF-Studio-0.0.6.1-x64.msi` from the [v0.0.6.1 release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1).
3. Run the MSI to install for the current Windows user, then launch **7ZLAF Studio** from the Start menu (MSI `ProductVersion` `0.6.18`, upgrading `0.6.x` installs).
4. Uninstall via Windows Settings, or download `7ZLAF-Studio-Uninstall.ps1` from the release page and run `powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1` to remove leftover installations cleanly; see [docs/INSTALLERS.md](docs/INSTALLERS.md).

### Linux x86_64 Flatpak & AppImage (Wayland / X11)

Install Flatpak for your distribution, download `7ZLAF-Studio-0.0.6.1-x86_64.flatpak` from the [v0.0.6.1 release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.6.1), and run:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user flathub org.freedesktop.Platform//25.08
flatpak install --user ./7ZLAF-Studio-0.0.6.1-x86_64.flatpak
flatpak run com.github.TenPandaBNM.ZLAFStudio
```

Or download the portable AppImage (`chmod +x 7ZLAF-Studio-0.0.6.1-x86_64.AppImage && ./7ZLAF-Studio-0.0.6.1-x86_64.AppImage`, or pass `--appimage-extract-and-run` without FUSE). To remove Flatpak/AppImage installs and desktop associations in one step, run `bash 7ZLAF-Studio-Uninstall.sh` (add `--purge` to delete settings); see [docs/INSTALLERS.md](docs/INSTALLERS.md).

### macOS and other environments

The source includes macOS paths (`drutil` / `cdparanoia`), but pre-built installers are currently published only for Windows x64, Linux x86_64, and Android.

## Getting started

### Play music

1. Open **Music player** and click **Add audio files** or **Add folder** (or pass paths on the command line).
2. Double-click a track in **Play queue** to start playback, or use **Settings > Playback** to choose an audio output device and toggle **Bit-perfect output** (hardware exclusive mode bypasses EQ and software volume).
3. Customize themes, blur, visualizer album-art colours, Full Screen/Mini Player visualizer overlay, and Mini Player auto-hide controls under **Settings > Appearance**.
4. Click **Artwork & tags** or open **Metadata** to view or edit tags and cover art.

Keyboard shortcuts outside text inputs: `Space` play/pause, `Left`/`Right` seek, `Up`/`Down` volume, `M` mute, `L` cycle loop mode, and `Esc` exit Full screen.

### Rip an audio CD

1. Insert an audio CD, open **CD ripper**, select your optical drive, and click **Load / scan audio CD**.
2. Review or edit track/album metadata, or use **Look up disc online** / **Manual online search...**.
3. Pick **Save WAV tracks to**, output format (`WAV` or `.7ZLAF`), read mode, offset, C2, CTDB, and art options, then click **Rip selected tracks**.

### Convert audio

- **Single track:** Choose a source file, destination path, encoder backend (**Settings > Conversion**), and optional tag/art overrides, then click **Start conversion**.
- **Batch converter:** Choose an input folder and destination folder, configure subfolder/override/art options, and click **Start conversion**.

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
├── include/zlaf/         # Public C11 ABI header (zlaf_core.h)
├── src/                  # Core C11/C++23 lib7zlaf implementation
├── apps/
│   ├── studio/           # Native C++23 Slint desktop application (7ZLAF-Studio)
│   └── cli/              # Standalone command-line tool (7zlaf-cli)
├── assets/               # Icons, default album art, changelog_history.json & full-changelog.html
├── third_party/          # Pinned MIT lfreist/hwinfo builder & third-party license notices
├── android/              # Kotlin + Jetpack Compose Android player (gradle/libs.versions.toml)
├── packaging/
│   ├── windows/          # WiX v5 x64 MSI installer (build_msi.ps1, build_msi.wxs, WINDOWS_BUILD.md)
│   └── linux/            # Native Wayland/X11 Flatpak & AppImage packaging
├── scripts/              # build.py, sync_changelog.py, audit_artifacts.py, virustotal_gate.py, compare_flac.py
├── tests/
│   ├── cpp/              # C++23 lib7zlaf CTest verification suite
│   ├── parity/           # Native lib7zlaf parity, legacy_v0 fixtures, audit, changelog & installer tests
│   └── playback_harness/ # Native 7zlaf-cli headless playback harness (--sink null|default)
└── docs/                 # HOW_IT_WORKS.md, INSTALLERS.md, AI_DISCLOSURE.md, screenshots/, licensing/, audits/
```

- **Native C11/C++23 Desktop Build (`0.0.6.1`):** requires CMake >= 3.22, Ninja, a C11/C++23 compiler, and Rust (or an installed Slint package). Build and run CTest with `python scripts/build.py --ui slint --test` (`auto` requires Slint; `--ui qt` / `win32` remain optional source-only tracks).
- **Windows MSI & Linux Packaging:** package the Windows MSI (`packaging\windows\dist\7ZLAF-Studio-0.0.6.1-x64.msi`, `ProductVersion` `0.6.18`) with WiX CLI 5.0.2 and `packaging\windows\build_msi.ps1`. See [packaging/windows/WINDOWS_BUILD.md](packaging/windows/WINDOWS_BUILD.md) and [docs/INSTALLERS.md](docs/INSTALLERS.md).
- **Android Build (`android/`, `0.0.0.5-a`):** run `./gradlew :app:copyNamedDebugApk` inside `android/`. See [android/README.md](android/README.md).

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
  - Tukaani `liblzma` `v5.8.5` (desktop static) & XZ for Java `1.12` (Android) — **Zero-Clause BSD (`0BSD`)** / Public Domain.
  - `lfreist/hwinfo` `2.0.0` (desktop static) — **MIT License**, with the embedded PCI ID database under **3-Clause BSD (`BSD-3-Clause`)**.
  - SVG Repo Orchid Line Interface Icons (`apps/studio/slint/icons/`) — **MIT License**.
  - AndroidX, Jetpack Compose, AndroidX Media3, and Kotlin libraries (`android/`) — **Apache License 2.0 (`Apache-2.0`)**.
- **OS & Platform Runtimes:** Windows APIs (WASAPI, Media Foundation, WinHTTP, DXGI, SPTD, WinRT SMTC) and Microsoft Visual C++ Runtime, Linux Wayland/X11/ALSA/PipeWire/`libcurl`/`SG_IO`, and Android platform `MediaExtractor`/`MediaCodec`/`AudioTrack` remain governed by their respective platform terms.
- **Online Metadata, Cover Art & Rip Verification:** Opt-in HTTPS queries to MusicBrainz (CC0 core / CC BY-NC-SA non-core), Cover Art Archive (per-image copyright), Apple iTunes Search API (Apple promotional API terms), Discogs (user-supplied personal access token; Discogs API Terms of Use at [discogs.com/developers](https://www.discogs.com/developers), "Data provided by Discogs" attribution with release links, cover images are Restricted Data), and CUETools Database (`https://db.cue.tools`; parity via `https://s3.amazonaws.com/p.cuetools.net/<id>`) remain subject to each provider's terms; retrieved metadata and artwork are not licensed under this repository's MIT License. This application uses Discogs' API but is not affiliated with, sponsored or endorsed by Discogs. 'Discogs' is a trademark of Zink Media, LLC.
