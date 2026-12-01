<p align="center">
  <img src="docs/logo.png" alt="7ZLAF Studio logo" width="200">
</p>

# 7ZLAF Studio

7ZLAF Studio is a desktop music player, audio CD ripper, and lossless audio encoder built around the custom `.7ZLAF` format. It combines a playlist, spectrum visualizer, equalizer, album-art and tag tools, and single-track and album-folder conversion in one application.

The current packaged release is **v0.0.5.37**. Download the Windows x64 MSI or Linux x86_64 Flatpak from the [release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.37-r2).

## Screenshots

Captured from the v0.0.5.37 Linux Flatpak in an isolated virtual display with software OpenGL; no music files or CD were loaded. Appearance and available devices depend on your system.

### Music player and visualizer

![Linux music player with spectrum visualizer and equalizer](docs/screenshots/linux-player.png)

### Audio CD ripper

![Linux CD ripper with drive selection, metadata and error-correction options](docs/screenshots/linux-cd-ripper.png)

### Batch album conversion

![Linux batch album converter with input, output, metadata and conversion settings](docs/screenshots/linux-batch-converter.png)

## Features

- **Playback and queue:** open individual files or folders, play a playlist, seek, shuffle, loop, mute, adjust volume, and export the current track to WAV. Folder Queue can automatically load sibling tracks.
- **Supported audio:** plays `.7ZLAF` versions 1 through 5, WAV, FLAC, MP3, M4A, OGG, Opus, AIFF, and other formats where the necessary decoder is available. Single-track and batch conversion accept common audio inputs, including WAV, FLAC, AIFF, MP3, M4A and OGG.
- **Lossless encoding:** convert audio into `.7ZLAF` v5 with selectable profiles. The encoder decodes its result and compares SHA-256 hashes of the decoded PCM. Encoding an already-lossy input preserves its decoded PCM; it cannot restore audio lost in the original encoding. `.7ZLAF` is an application-specific format, not a standard `.7z` archive.
- **CD ripping:** scan audio CDs, choose tracks, edit metadata, select a ripping engine and error-correction mode, and encode to `.7ZLAF`. Options include drive read offsets, C2 error-pointer probing where supported, CUETools Database (CTDB) verification/repair where data is available, a rip log, and loading results into the player.
- **Tags and artwork:** use local or embedded artwork, edit track/album information, save cover art, or search iTunes and MusicBrainz/Cover Art Archive online. Lookup requires an internet connection and availability of the external services.
- **Sound and appearance:** a 10-band equalizer with presets, output-device selection, an exclusive/bit-perfect mode where supported, a real-time spectrum visualizer, and configurable Aero-style effects. OpenGL is used when available, with a CPU rendering fallback.
- **Diagnostics:** each tab includes a collapsible verbose terminal. Press `F12` to show or hide it.

## Install and run

### Windows x64

1. Download `7ZLAF-Studio-v0.0.5.37-x64.msi` from the [release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.37-r2).
2. Open the MSI to install for the current Windows user, then launch **7ZLAF Studio** from the Start menu.
3. Uninstall through Windows Settings under installed apps.

The current MSI installs to `%LOCALAPPDATA%\Programs\7ZLAF Studio`. It does **not** currently offer an installer menu for selecting the installation or output folders. CD and batch output folders can be chosen in the application; single-track encoding opens a save dialog. The earlier [v0.0.5.31 release](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.31) also has a portable Windows ZIP: extract it and keep the executable and its accompanying files together.

### Linux x86_64 Flatpak

Install Flatpak for your distribution, download `7ZLAF-Studio-v0.0.5.37-x86_64.flatpak` from the [release page](https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/releases/tag/v0.0.5.37-r2), and run the following from the download directory:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user flathub org.freedesktop.Platform//26.08
flatpak install --user ./7ZLAF-Studio-v0.0.5.37-x86_64.flatpak
flatpak run com.github.TenPandaBNM.ZLAFStudio
```

To remove the app, run `flatpak uninstall --user com.github.TenPandaBNM.ZLAFStudio`. The Flatpak requests network, home-directory, audio, X11/Wayland, GPU and device access, plus read-only access to `/media` and `/run/media`. Optical-drive access still depends on host permissions and hardware. See [INSTALLERS.txt](INSTALLERS.txt) for the full build and runtime details.

### macOS and other environments

The source contains platform-specific paths for Windows, Linux and macOS, but this release supplies packaged installers only for Windows x64 and Linux x86_64. The macOS CD path relies on `drutil` and `cdparanoia`; it is not a packaged or verified macOS release.

## Getting started

### Play music

1. Open **Music Player & Visualizer** and select **Add Audio Files** or **Add Folder**.
2. Double-click a queue entry, then use the playback controls and seek bar. Choose an output device if needed.
3. Use **EQ: Show/Hide** for the equalizer and the Aero toolbar to adjust the visual effects. Exclusive mode bypasses the equalizer and software volume controls when supported.
4. Use **Online Art & Tags**, **Set Art**, or **Save Art** to manage artwork and metadata.

Shortcuts outside text fields: `Space` plays/pauses, Left/Right seek, Up/Down adjust volume, `M` toggles mute, `L` cycles loop modes, and `F12` toggles the terminal.

### Rip an audio CD

1. Insert an audio CD, open **CD Ripper**, refresh/select the optical drive, and choose **Scan Audio CD**.
2. Select tracks, adjust titles and album metadata, and optionally look up the disc or artwork online.
3. Choose **Save To**, a profile, and the desired correction, C2, CTDB, and logging options.
4. Choose **Rip Selected CD Tracks → .7ZLAF v5** and review the progress and rip log.

A physical drive and disc are required. Drive detection, raw CD reads, C2 reporting, and secure-rip behavior vary by OS, drive, driver, permissions, and disc condition. Online verification and repair depend on a matching CTDB entry and available parity data; they are not guaranteed. Back up important discs and inspect the log.

### Convert audio

- **Single Track:** select a source, profile, tags and optional artwork, then choose **Encode to .7ZLAF v5** and pick the destination in the save dialog.
- **Batch Album Folder:** select an album folder and output folder, choose whether to include subfolders, skip existing files, embed art, look up missing metadata, or load results in the player, then start conversion.

By default, the app uses the system Music folder (including the configured XDG Music folder on Linux) as a starting point for rip and conversion output. The batch converter suggests an album subfolder. Choose another destination in the relevant tab when needed; the installer does not set these locations.

## UI design reference

The [Windows Media Player-inspired CSS style guide](UI-Overhaul%20preview/windows-media-inspired-style-guide.css) defines original design tokens and component states for a future UI overhaul. It is a design reference, not an active theme: the current Tk UI does not load CSS. The [7.css documentation](https://khang-nd.github.io/7.css/) is an additional reference for Windows 7-style controls; the preview uses its own CSS and does not require the framework.

Open [the static UI preview](UI-Overhaul%20preview/ui-preview.html) in a browser to see the player, queue, CD ripper, and converter concepts. It runs locally without a server; navigation opens separate pages, but the application controls are mock-ups and do not perform actions.

An experimental [Qt preview](UI-Overhaul%20preview/qt_preview.py) offers the same page structure as a native Qt Widgets window. The supplied 7ZLAF logo is the preview's default album artwork. Its original styles also draw inspiration from [Aero10](https://github.com/vaporvance/aero10); it does not bundle Aero10 assets or require system theme modifications. Install its separate dependencies with `python -m pip install -r "UI-Overhaul preview/requirements-qt-preview.txt"`, then run `python "UI-Overhaul preview/qt_preview.py"`. Beta 2 connects the platform-specific classic codecs and shared audio engine without starting the Tk interface. Add files or a folder, then double-click a queued track to play. Play/pause, stop, previous/next, seek and volume stay synchronized across the main, **Mini player** and **Full screen** views, with live track metadata, artwork and spectrum. Use close or Escape to return to the main window. This initial migration is not yet a complete replacement for the classic application. On Linux, direct launches require a working Wayland session and use Qt's Wayland backend, not X11 or XWayland.

The review Flatpak and AppImage open the experimental Qt preview on **native Wayland only**; X11 and XWayland are not supported. The preview now uses the classic media backend for playback, conversion and basic WAV ripping. Although the classic application files are also bundled, review launchers do not start its X11-based interface. The review Flatpak uses the same application ID and branch as the current release and can replace it when installed.

For the review AppImage, make the downloaded file executable (`chmod +x 7ZLAF-Studio-UI-Preview-x86_64.AppImage`) and run it from a Wayland session. It is an x86_64 Linux build made on Ubuntu 26.04, so older distributions may not provide compatible system libraries. FUSE is normally required; if unavailable, run it with `--appimage-extract-and-run`. See [INSTALLERS.txt](INSTALLERS.txt) for build and compatibility details.

**Beta 2 migration scope:** the in-memory queue supports files/folders, removal and clearing. Single-track and batch conversion use the existing v5 profiles with SHA-256 lossless verification before publishing outputs. Existing tags are copied, and artwork embedding can be independently enabled for single and batch conversion in Settings. Single conversion permits title/artist overrides; batch conversion can override nonempty artist, album and year fields when enabled in Settings. Batch conversion optionally includes subfolders, preserves relative folders and skips existing outputs. Its load-in-player option queues newly created tracks only after the batch succeeds, without starting playback. Existing files are never overwritten, and source files are not edited. Conversion defaults to the Fast profile. Decoder/device failures appear in Activity, the status bar and an error dialog. Jobs run off the UI thread; cancellation is cooperative and can wait for a codec stage to finish. Closing requests cancellation and asks you to close again after pending work stops. Completed output files are retained after cancellation or a later failure.

**Media hotfix 1:** Linux builds now compile and bundle `libs/_7zlaf_fast.so`; the original beta 2 packages omitted it and silently used the extremely slow decoder fallback. The Qt bridge now reports a missing/unloadable v5 accelerator explicitly; older .7ZLAF formats remain playable without it. Linux conversion workers use the preview's pinned dependencies instead of inheriting the classic portable app's incompatible vendor wheels. FLAC decoding uses libsndfile in-process, preserving integer PCM without starting FFmpeg/FFprobe for normal FLAC files. Shared playback connects directly to the desktop PulseAudio API (including PipeWire's Pulse server), rather than depending on PortAudio's ALSA plugins. A PortAudio fallback is explicitly identified in the output status. Output writes use smaller blocks and roughly 50 ms desktop buffering instead of the previous quarter-second buffer. Spectrum updates run independently at 30 Hz, calculate one FFT for visible views and do not repaint hidden players. On both platforms the visualizer maps the actual sample rate to 15 logarithmic bands from 20 Hz to 20 kHz (limited by Nyquist and the 4096-frame FFT resolution), with Hann-window amplitude normalization and a -72 to 0 dBFS display range. Channels are analyzed separately so opposite-phase stereo is not cancelled; displayed levels follow rendered output volume/EQ, except in direct integer mode where these controls are bypassed.

**Beta 3:** Windows builds compile the same native v5 decoder as a baseline x64 DLL for both the classic app and the preview. It does not require AVX, AVX-512, an AMD APU or shared GPU memory, and it does not select a GPU zero-copy decoding path. A test on one Windows machine decoded a 212-second v5 track in 0.64 seconds versus 40.07 seconds with the Python fallback, with identical PCM; performance varies by hardware and file. Intel Pentium Silver N5030 hardware has not been tested. Source users on Windows must run `windows\build_native_decoder.ps1` before playing v5 files in the preview; a missing DLL is reported. The preview starts a background local lfreist/hwinfo inventory at launch and reports NumPy's usable CPU feature flags. These flags describe individual instruction subsets, not a universal definition of full AVX-512 support; zero-copy support is not inferred from a CPU or GPU model.

The **Mini player** now has a 1:2 portrait client area, with synchronized square album artwork at the top and the playhead, time and playback controls below. Resizing preserves these proportions on Windows and Linux; compositor/title-bar decorations are outside the client-area ratio.

On **Windows**, the preview registers native System Media Transport Controls for keyboard/headset and system-flyout commands, title/artist/album/artwork and seek timeline updates. The main window's taskbar thumbnail has previous, play/pause and next buttons and reconnects after Explorer restarts. These APIs control the existing audio engine rather than replacing Windows audio output. Failures are reported in Activity/status; media-key callbacks are queued onto Qt's GUI thread. This integration is separate from taskbar thumbnail controls and requires the native Windows Qt backend, not offscreen mode.

For **Windows bit-perfect playback**, open **Settings > Playback**, refresh audio devices, select a unique **WASAPI** endpoint and enable **Bit-perfect output (WASAPI exclusive)**. The player requests the source rate and an explicit integer hardware format with software volume, EQ, fades, dithering and clipping bypassed. Eight-bit PCM is expanded losslessly to 16-bit. Unsupported formats or a busy endpoint fail without shared fallback; identical device names are rejected as ambiguous. Exclusive access may prevent other applications from using the device. Actual DAC output has not been physically verified.

For **Linux bit-perfect playback**, open **Settings > Playback**, select **Refresh audio devices**, choose the DAC's **ALSA hw** device, then enable **Bit-perfect output (direct ALSA hardware)** and play a track. The setting is no longer a placeholder on Linux. Direct hardware output preserves the source rate and integer PCM, disables dithering/clipping and bypasses software volume, EQ and fades. A missing/busy DAC or unsupported rate is an error, never a silent fallback to shared output. Shared PipeWire/PulseAudio playback is not labelled bit-perfect: desktop mixers can change the rate/volume. Direct ALSA access may be unavailable in a Flatpak or may need the selected DAC released by the desktop sound server; do not assume every sandbox or device supports it.

For **gamescope**, enable its native xdg-shell clients: `gamescope --expose-wayland -- ./7ZLAF-Studio.AppImage` (substitute the actual filename), or `gamescope --expose-wayland -- flatpak run com.github.TenPandaBNM.ZLAFStudio`. The AppImage also accepts `--gamescope` to launch a nested native-Wayland gamescope instance from a Wayland desktop. For Steam launch options use `gamescope --expose-wayland -- %command%` where appropriate for the session. A compositor that does not expose a native Wayland socket cannot run this Wayland-only preview; there is no XWayland workaround. Startup preserves gamescope's socket name, refuses stale/ambiguous endpoints and writes actionable preflight failures to `$XDG_STATE_HOME/7zlaf-studio/startup.log` (default `~/.local/state/7zlaf-studio/startup.log`; Flatpak uses its own state directory). Steam app IDs are passed to Qt for native window identification.

The CD page supports drive refresh, disc scan, eject and selected-track secure WAV ripping. With **Auto-detect CD and look up metadata online** enabled (the default), the preview discovers a drive, monitors the selected drive, and automatically sends a newly detected disc's table of contents to external metadata providers. Detection also works for a disc already inserted at startup. Disable the option in **Settings > CD ripper** to stop automatic checks and network lookups; manual lookup remains available. Results are displayed only and are not written into ripped WAV files. Provider failures are reported; a manual lookup can retry. Opt-in C2 probing uses Linux SG_IO and fails explicitly if unavailable; Windows C2 is not implemented. Optional automatic ejection happens only after all selected rips and any requested log succeed. When **Save rip_log.txt** is enabled, a new log with per-track CRC and read details is published only after all selected tracks complete; an existing log is never overwritten. **Load ripped tracks in player** adds successfully completed WAV files to the queue without automatically playing them. Incomplete tracks and reported unresolved/concealed sectors are rejected rather than published. Physical-drive detection, C2, ejection and ripping are not hardware-validated for this beta; automated tests use simulated drives and provider responses. CTDB repair, direct CD playback and shared-mode Windows output-device selection remain unconnected. Queue persistence and file-manager launch arguments are not implemented. Supported extensions do not guarantee a file can be decoded. Browse dialogs start in the OS-resolved Music folder; the preview does not yet read the Windows installer's saved output-folder preference.

The **Metadata** page edits title, artist, album, year and embedded artwork for .7ZLAF v5 files by creating a new output file. The source and existing destination are never overwritten, and the encoded audio fields and payload are compared before publishing. Enable or disable applying tags and artwork in **Settings > Metadata**; this editor does not yet write other formats.

The **0.0.6.0beta 3** preview's **Settings** dialog offers system, light and dark themes, simulated Windows 7-inspired light shafts, adjustable background blur and edge refraction, and window transparency. Full-screen playback uses the same blurred artwork-based glass background as the main player. Enable **Transparent window** and adjust the opacity slider to apply the appearance to the preview's main, settings, About, change-log, mini-player and full-screen windows. On Wayland, a client-rendered effect makes their content and controls translucent; compositor-drawn decorations may remain opaque, and desktop blur is not provided. On other supported platforms transparency applies to the whole window and can interfere with Mica. Pop-up menus and tooltips use matching light/dark styling; their native window opacity is controlled by the platform. Settings are saved separately from the original app. **About 7ZLAF Studio**, at the bottom of Settings, shows the preview version and review change log. The beta version identifies the experimental Qt preview and installer; it does not change the bundled classic player. The beta 3 MSI uses numeric ProductVersion `0.6.3` (Media Hotfix 1 used `0.6.2`, original beta 2 used `0.6.1`, and beta 1 used `0.6.0`) because Windows Installer cannot encode the beta suffix; the increment lets it upgrade earlier betas.

Settings has **Appearance**, **Playback**, **CD ripper**, **Conversion**, **Batch converter**, **Metadata**, **Diagnostics** and **System info** tabs on both Windows and Linux. The category tabs wrap into multiple visible rows as the dialog width changes; Ctrl+Tab and Ctrl+Shift+Tab also switch categories. Page contents and the main window can scroll when space is limited. The player has a persistent 10-band equalizer (-12 to +12 dB), enabled in **Settings > Playback**; exclusive output bypasses it. Exclusive output is connected to the ALSA device selector on Linux and the WASAPI selector on Windows. The remaining review toggles are explicitly labelled **placeholder** and do not enable media processing, online lookups, device access or terminal execution. The batch page's functional **Include subfolders** control replaces its duplicate placeholder; existing outputs are always skipped. **Reset all settings...** asks for confirmation (No by default), restores appearance, EQ and placeholder defaults, and persists them. It does not change classic-player settings, installer/output folders or media files. About and Reset remain outside the tab scroll areas.

**System info** is a working diagnostic section, not a placeholder. CPU, memory and GPU inventory runs in a background worker at preview startup and can be repeated with **Detect / refresh system info**; the page includes Qt/OS/display-backend details, provider selection, GPU driver information where exposed, and explicit failures/timeouts. **Copy report** copies the displayed plain text only when clicked. Nothing is uploaded. Detected hardware is not a claim that the Qt Widgets/QPainter interface or audio engine uses that GPU.

Both platform installers bundle a native helper built from [lfreist/hwinfo](https://github.com/lfreist/hwinfo), an **MIT-licensed C++ library**, pinned to commit `1a77a8088919b98b417ab3ffd0ac5d0eb3a6ba96` (2.0.0). This is unrelated to commercial HWiNFO/HWiNFO Pro or the distribution `hwinfo` CLI: **no separate hardware-tool installation, paid licence, elevation or runtime download is required**. The report includes CPU, RAM and GPU inventory only; it does not include serial numbers, UUIDs, disk/network identity or sensor readings. GPU detection uses OS-only APIs with optional vendor compute backends disabled, avoiding loading CUDA/OpenCL/vendor runtimes. Upstream MIT and embedded PCI ID database BSD notices/source accompany the helper in `hardware/licenses`.

Missing, failed, malformed or timed-out helpers explicitly fall back to Windows CIM (`Win32_ComputerSystem`, `Win32_Processor`, `Win32_VideoController`) or Linux `/proc`, optional `lspci -nnk` and PCI sysfs. No sudo, X11/XWayland, `glxinfo` or privileged probing is used. Linux subprocesses do not receive DISPLAY; frozen packages restore the original library search path for native tools. VMs, WSL and Flatpak can limit device visibility; reports reflect the adapters exposed by the OS/library rather than guessing physical GPU names. Flatpak does not execute host commands to bypass its sandbox. Refresh cancels safely when the preview closes, with per-provider time limits.

Maintainers need Git, CMake >= 3.22 and a C++23 compiler (tested with Visual Studio 2026 MSVC and GCC 15). Both preview build scripts build the pinned dependency before packaging and fail if it cannot be built. For source runs, use `python "UI-Overhaul preview/build_hwinfo.py" --build-dir <build-cache> --output-dir "UI-Overhaul preview/hardware"`; that generated directory is ignored. CMake fetches upstream only at build time. The Windows builder can locate Visual Studio's bundled CMake automatically. Linux statically links libstdc++/libgcc, but retains the existing host-libc compatibility requirement.

On Windows, use the separate **7ZLAF Qt Preview** Start menu shortcut installed by the review MSI (not the classic player shortcut). The full change-log HTML is bundled in the Windows preview EXE folder and MSI; packaging now rejects a preview missing that resource and the MSI test checks it is included.

The About window's underlined **View full change log from master** link opens a separate, scrollable offline page with all release notes and benchmarks from the latest fetched master snapshot, including its source commit and date. Production release history is kept distinct from the experimental preview's own summary. Maintainers refresh the bundled page before packaging with `git fetch origin master`, then `python "UI-Overhaul preview\sync_changelog.py"`; this extracts `CHANGELOG_DATA` from both master players without importing or executing them and preserves separate Windows/Linux histories if they differ. The page ships in the EXE/MSI, Flatpak and AppImage and needs no network access at runtime.

**Linux Aero alpha troubleshooting:** early UI review installers disabled this checkbox on Wayland. Use a transparency-capable review build, not the superseded review installers. Review 2 shows its version, Qt version, OS and actual **Display backend** at the top of Settings and in About; include these details in reports. The backend must be `wayland` or `wayland-egl` for native Wayland. At the default 94% opacity the effect is subtle; try 60% with a contrasting window behind the main preview (Settings itself remains opaque). The main window's four-pixel content border now follows the selected opacity instead of leaving a fully transparent gap; it is opaque when transparency is off. Support is selected by the Qt backend, not a distribution-name allowlist: Bazzite/Fedora, Ubuntu/Debian, Arch and openSUSE use the same path. Automated distribution-name tests only verify that selection logic; they do not prove native compositor compatibility on each distribution. Never switch to X11/XWayland as a workaround.

Review 2 validation includes the Bazzite Deck stable live image `45.20261125` (KDE/KWin, native Wayland), booted with OVMF UEFI and KVM inside Docker, plus Ubuntu 26.04 under WSLg Wayland. The 25-test Qt suite passes in both environments. Eight real KWin framebuffer captures verify light/dark themes, transparency on/off and contrasting backgrounds, including the window edges. This is virtual-machine/software-graphics coverage, not certification of every distro or physical GPU/driver combination. Windows and Docker offscreen regression runs pass with the real-Wayland-only surface test skipped.

The main and full-screen players use the loaded track's artwork as a tinted, center-cropped backdrop beneath the light shafts, falling back to the supplied logo when artwork is unavailable; the blur setting controls its softness. The blur and refraction apply only to the preview's painted background; they do not capture, blur or bend the desktop. On Windows 11 build 22621 or later the preview also requests native Mica for the window frame; the opaque Qt page backgrounds remain simulated, not Mica or Acrylic. Windows may substitute a solid color depending on system settings.

Beta 2 regression coverage includes real WAV/24-bit FLAC decoding, v5 PCM round trips, metadata/artwork preservation, batch output and cancellation safeguards, shared playback controls and automatic queue advance on Windows and native WSLg Wayland. Media hotfix service tests converted a real 44.1 kHz stereo WAV on both systems, independently decoded the resulting PCM, and verified format and available metadata/artwork; both systems also decoded a 13-track v5 album and verified single and two-track batch round trips from temporary WAV copies. Original input hashes were unchanged. A silent real-device output check passed on Windows. Media hotfix validation adds byte-exact integer-output tests, missing-accelerator failures, native Wayland socket checks, a measured 30 Hz visualizer regression, deterministic tone/dBFS/sample-rate/opposite-phase tests and portrait mini-player layout checks. Windows native tests verify real SMTC registration and metadata/artwork/timeline publication, real taskbar thumbnail creation and queued synthetic button clicks, including the complete preview lifecycle. Physical keyboard/headset presses are not yet manually verified. Five rate/channel changes with pause/resume passed against a real, isolated PulseAudio server and null sink; this checks client/server output, not audible DAC output. The WSLg audio-server socket is absent in this environment, and physical DAC/optical-drive behavior remains unverified. Gamescope could not initialize on this WSL GPU (`VK_EXT_physical_device_drm` unavailable), so gamescope session compatibility is not claimed as hardware-validated.

To build the separate Windows preview executable, install those requirements in `windows/.windows-build-venv` along with the Windows build requirements (including PyInstaller), then run `powershell -NoProfile -ExecutionPolicy Bypass -File "UI-Overhaul preview\build_qt_preview.ps1"`. The output is under `windows/build/qt-preview/dist/`; it does not replace the app. The review MSI includes it alongside the production application with a separate Start menu shortcut, and provides installation and default output folder choices. See [Windows build instructions](windows/WINDOWS_BUILD.txt); test the MSI in a disposable Windows environment because it can upgrade an existing installation.

## Build from source

- **Windows** (in `windows/`): run `build_windows.ps1` with Python, Visual Studio C++ build tools and the Windows SDK installed, and a BtbN static LGPL FFmpeg build available. Then build the MSI using WiX CLI 5.0.2 and `build_msi.ps1`. See [WINDOWS_BUILD.txt](windows/WINDOWS_BUILD.txt) and [INSTALLERS.txt](INSTALLERS.txt).
- **Linux** (in `linux/`): `build_linux_flatpak.sh` builds an x86_64 PyInstaller bundle and Flatpak using Python 3.15, Flatpak/flatpak-builder, the Freedesktop 26.08 SDK/runtime, and the Linux development dependencies listed in [INSTALLERS.txt](INSTALLERS.txt). Run `bash build_linux_flatpak.sh` on Linux or WSL2 after installing the prerequisites.

The repository is split by platform so a change for one OS cannot break the other: `windows/` and `linux/` each hold their own copy of the application source and build files. A fix that applies to both must be made in both copies.

The sources are [windows/src/7zlaf_player.py](windows/src/7zlaf_player.py) and [linux/7ZLAF_Studio_Portable/7zlaf_player.py](linux/7ZLAF_Studio_Portable/7zlaf_player.py); [HOW_IT_WORKS.txt](linux/7ZLAF_Studio_Portable/HOW_IT_WORKS.txt) provides deeper implementation notes, although some historical version and platform details may be outdated. Build dependencies are listed in `windows/requirements-windows.txt` and `linux/requirements-linux.txt`.
