"""Generate the offline Qt change log from frozen JSON history + a fetched git revision.

Phase 5.1: release notes load from ``assets/changelog_history.json`` only (no legacy
player AST reads). Preview/RC notes remain in ``PREVIEW_HISTORY`` below.
"""

import argparse
from datetime import datetime, timezone
from html import escape
import json
from pathlib import Path
import re
import subprocess


ROOT = Path(__file__).resolve().parent.parent
CHANGELOG_JSON = ROOT / "assets" / "changelog_history.json"


def normalize_commit_date(date):
    """Normalize Git ``%cI`` timestamps so UTC uses ``Z`` instead of ``+00:00``/``-00:00``.

    Stored changelog snapshots historically use the ``Z`` suffix. Newer Git builds may emit
    an equivalent aware offset (``+00:00``), which must compare equal to the stored form.
    """
    text = (date or "").strip()
    if not text:
        return text
    if text.endswith(("+00:00", "-00:00")):
        return f"{text[:-6]}Z"
    if text.endswith("Z"):
        return text
    try:
        parsed = datetime.fromisoformat(text)
    except ValueError:
        return text
    if parsed.tzinfo is None:
        return text
    if parsed.utcoffset() != timezone.utc.utcoffset(None):
        return text
    utc = parsed.astimezone(timezone.utc)
    if utc.microsecond:
        return utc.strftime("%Y-%m-%dT%H:%M:%S.%f").rstrip("0").rstrip(".") + "Z"
    return utc.strftime("%Y-%m-%dT%H:%M:%SZ")


def commit_dates_equivalent(left, right):
    """Return True when two commit-date strings represent the same aware instant."""
    normalized_left = normalize_commit_date(left)
    normalized_right = normalize_commit_date(right)
    if normalized_left == normalized_right:
        return True
    try:
        left_dt = datetime.fromisoformat(normalized_left.replace("Z", "+00:00"))
        right_dt = datetime.fromisoformat(normalized_right.replace("Z", "+00:00"))
    except ValueError:
        return False
    if left_dt.tzinfo is None or right_dt.tzinfo is None:
        return False
    return left_dt.astimezone(timezone.utc) == right_dt.astimezone(timezone.utc)


PREVIEW_HISTORY = (
    ("0.0.7.0-b4", (
        "b3 failure-hunt fix stack (DEF-02..DEF-13): lands the b3 failure-hunt defect batch — decoder bounds and sample-rate limits, unique-tmp publish fallbacks that no longer fail the whole encode at publish time, read-only attribute preservation across container publishes, and the related decoder/library fixes found hunting b3's failure modes.",
        "Warn-on-decode & v8 single-track integrity trailer: the CLI now warns when decoding a v5/v8 single-track file that stores no integrity checksum (exit code unchanged), and v8 single-track files gain an optional 40-byte 7ZLAFSHA trailer storing the decoded PCM's SHA-256 — a mismatch exits with rc=3 (the Android player plays v8 singles but does not yet compare the trailer).",
        "Album merge_fast u64-wrap OOB fix & artwork DoS guards: subtraction-form bounds checks reject crafted chunk/artwork offsets wrapping near 2^64 instead of reading out of bounds, wrapped artwork blobs are skipped cleanly (art_id nulled, output stays valid), and huge byte_length spans (e.g. 2^40) are rejected as corrupt in edit/unpack instead of allocating; covered by new bounds-regression tests.",
        "2 Jan follow-on fixes: the Linux portability fix for the unique-tmp fallback (getpid + steady_clock instead of Windows-only GetCurrentProcessId/GetTickCount64), the merge regression-test dangling-c_str fix (Linux CTest), and the v6 decorr signed-overflow fix found by the CI fuzzer — crafted v6 files with residuals near the int64 extremes are now rejected as corrupt instead of invoking undefined behaviour (all three decorr modes, the LPC/LMS reconstruction path, and the 8-bit PCM writer checked), with the fuzzer's crash input regression-tested. DEF-01 remains investigated-not-fixed with crash dumps armed.",
        "Synchronised 0.0.7.0-b4 desktop identity: desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE/MSI version identity synchronise to 0.0.7.0-b4 (Windows MSI ProductVersion 0.7.3, Linux AppStream 0.0.7.0~b4, Flatpak-only Linux releases, companion Android Player 0.0.0.8-a, versionCode 10, 7ZLAF-Player-V0.0.0.8-a.apk).",
    )),
    ("0.0.7.0-b3", (
        "libbamboozmr (BZMR) codec cutover (Phase 2): vendored libbamboozmr replaces liblzma everywhere on the C/C++ side — 86-file hash-verified snapshot at third_party/pandaco-lzma/, static bamboozmr CMake target (root + Android, no network for the codec); v8 is the only written encode format (wire magic 7ZLAF\\x08, BZMR payloads, CRC-64 trailer, optional pcm_sha256 manifest key), v5/v6/v7 remain readable through the single pandaco_decode entry point, and the symbol audit shows zero lzma_* API/linkage in every built binary.",
        "Blocker-B1 re-vendor & encode cancel restored: the B1 encode-cancel fix is re-vendored from the library tree (exactly-one-file delta, 85/85 hash-verified) and the codec shim's eo.cancel = NULL workaround is removed — the live cancel pointer is wired through to pandaco_encode (mid-encode cooperative cancel restored), covered by the library's t22 and a new 7ZLAF-side shim regression test.",
        "Synchronised 0.0.7.0-b3 desktop identity: desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE/MSI version identity synchronise to 0.0.7.0-b3 (Windows MSI ProductVersion 0.7.2, Linux AppStream 0.0.7.0~b3, Flatpak-only Linux releases, companion Android Player 0.0.0.8-a, versionCode 10, 7ZLAF-Player-V0.0.0.8-a.apk).",
    )),
    ("0.0.7.0-b2", (
        "Headphone lockup & UI-thread stall fixes (P0): moves WASAPI endpoint resolution and format negotiation off the UI/STA thread onto the MTA worker with a bounded 4 s timeout, guards uninitialised IAudioClient Stop()/Reset(), adds Shared-mode dur=0 retry and thread_local staging buffer, offloads device handback asynchronously, and moves hardware-volume probes, About loading, and startup system-info detection off the UI thread.",
        "Native AIFF/AIFC, Ogg Vorbis & Ogg Opus decoding, EOF fix & M4A speed (P1): adds first-party MIT aiff_reader, vendored MIT/Unlicense stb_vorbis.c v1.25 (Unicode paths), and BSD-3-Clause xiph/opus v1.5.2 (zero GPL/LGPL/FFmpeg); fixes the Windows WASAPI dev_q EOF auto-advance stall and legacy/V7 0:00/0:00 hang; clears stale Now Playing state on playback errors; adds MP3/AIFF duration probing and streaming tag/M4A fast-probe optimizations.",
        "Library views overhaul & live search (P2): implements distinct Music (grouped track list with left cover art), Album (crisp 5-col grid, box-downsampled thumbnails, wordmark-free app-emblem, single normalised Unknown Album), Artist (grid to albums drill-down), Genre (grid to albums drill-down), and Playlist pages with live search filtering.",
        "Synchronised 0.0.7.0-b2 desktop identity: desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE/MSI version identity synchronise to 0.0.7.0-b2 (Windows MSI ProductVersion 0.7.1, Linux AppStream 0.0.7.0~b2, Flatpak-only Linux releases, companion Android Player 0.0.0.8-a, versionCode 10, 7ZLAF-Player-V0.0.0.8-a.apk).",
    )),
    ("0.0.7.0-b1", (
        "Slint V6 desktop UI overhaul: delivers 4 cohesive V6 themes, a wordmark-free app-emblem mark, 33 monochrome V6 SVG icons, the Right-Rail 4-theme Visualiser, refreshed Queue and Album library views, and Mini/Fullscreen V6 visual parity.",
        "Fixes & V7 workflow polish (#76-#86): adds Album Tools universal V7 pack and fast container probe, bit-perfect hardware volume handling, V7 chunk streaming and Enhanced CD TOC stability, Windows/Linux audio handback and seek watchdog improvements, V7 Now Playing readout, compression profiles across all encoding surfaces, a unified Settings > Conversion V7 selector, 6-stage V7 pipeline verbosity, and responsive 860x620 Settings layouts at 150%/200% scaling.",
        "Flatpak-only Linux releases from 0.0.7.0-b1: Linux releases ship the org.freedesktop.Platform//25.08 .flatpak bundle and 7ZLAF-Studio-Uninstall.sh only (no .AppImage release asset; build_linux_appimage.sh remains in-tree as an unshipped script, and historical releases <= 0.0.6.2-b5 retain their original asset notes).",
        "Synchronised 0.0.7.0-b1 desktop identity: desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE/MSI version identity synchronise to 0.0.7.0-b1 (Windows MSI ProductVersion 0.7.0, Linux AppStream 0.0.7.0~b1, companion Android Player 0.0.0.8-a, versionCode 10, 7ZLAF-Player-V0.0.0.8-a.apk).",
    )),
    ("0.0.6.2-b5", (
        "Unified chunked 7ZLAF v7 (Cov-LPC-36) codec & CLI: adds the 7ZLAF\\x07 container and ZCK\\x07 chunk engine with 64-byte CRC-32 header, 32-byte O(1) seek table, Cov-LPC-36/48/64 + cross-FIR + Sign-LMS predictors, chunk-bounded LZMA2, runtime AVX2/SSE4.1/scalar dispatch, mmap/POSIX FD random-access reader, parallel chunk encode/decode, and CLI --v7 / --chunk-ms / benchmark-v7 support.",
        "Studio universal V7 playback & opt-in Developer Mode V7 encoders: enables 7ZLAF\\x07 single-track and Album playback, gapless transitions, O(1) seeking, and ZCK v7 (Cov-LPC-36) chunk/bitrate readout unconditionally for all users (honouring developer/v7_decode_workers), while gating experimental V7 encoders behind quad-tap Developer options (developer/enabled, developer/enable_v7_encoders, developer/v7_chunk_ms, developer/v7_decode_workers) in Single-track, Batch, CD ripper, and Album Tools.",
        "Settings info popups & System info layout (#72, #73, #74): restores the soft-focus artwork blur description (#72), reflows System info header and responsive action buttons (#73), and enables single-click/tap switching between SettingInfoIcon popups inside the clipped viewport with light-dismiss fallthrough (#74). (Note: PRs #69, #70, and #71 landed in 0.0.6.2-b3.)",
        "Bit-perfect audio device handback on exit (Windows & Linux): immediately releases WASAPI Exclusive (Stop + Reset + wake event + Shared-mode mix-format re-prime) and Direct ALSA hw: devices (snd_pcm_hw_free + FD_CLOEXEC + child FD close + bounded PipeWire/PulseAudio unsuspend and silent wake) on explicit Stop, end of queue, disabling Exclusive mode, window close, and termination signals (SIGTERM/SIGINT/SIGHUP/console close) before D-Bus/SMTC/log teardown.",
        "Android Symphonia crate & API-26-safe decoder preference: adds the isolated MPL-2.0 Symphonia Rust/JNI crate (API 26, 4 ABIs) and an API-26-safe c2.android.inproc prober with user decoder preference for companion Android Player 0.0.0.8-a (versionCode 10, 7ZLAF-Player-V0.0.0.8-a.apk).",
        "Synchronised 0.0.6.2-b5 desktop identity: desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE/MSI version identity synchronise to 0.0.6.2-b5 (Windows MSI ProductVersion 0.6.23, Linux AppStream 0.0.6.2~b5, companion Android Player 0.0.0.8-a, versionCode 10, 7ZLAF-Player-V0.0.0.8-a.apk).",
    )),
    ("0.0.6.2-b4", (
        "Release tag-push rebuild protection: removes on.push.tags: ['v*'] from release-packages.yml so publishing a vetted GitHub Draft release no longer triggers a redundant rebuild and --clobber asset re-upload.",
        "Carried forward from 0.0.6.2-b3: Settings SettingInfoIcon buttons (#69), About 7ZLAF Studio Beta 3 '&' fix ('Windows SPTD & Linux SG_IO', #70), and drag-driven album scrubber track bubble (#71) originally landed in 0.0.6.2-b3.",
        "Companion Android Player 0.0.0.7-a+ (versionCode 9, 7ZLAF-Player-V0.0.0.7-a-plus.apk): synchronised companion release carrying the Android Auto MediaLibraryService, restored Media3 notifications, 60-120 FPS visualiser, mixed-format v6 playback, progressive zero-copy StandardAudioDecoder, RGBA_F16 + AGSL dithered backdrop blur, and deduplicated Now Playing provenance badge.",
        "Synchronised 0.0.6.2-b4 desktop identity: desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE/MSI version identity synchronise to 0.0.6.2-b4 (Windows MSI ProductVersion 0.6.22, Linux AppStream 0.0.6.2~b4, companion Android Player 0.0.0.7-a+, versionCode 9, 7ZLAF-Player-V0.0.0.7-a-plus.apk).",
    )),
    ("0.0.6.2-b3", (
        "Settings info icons (#69), About '&' fix (#70), drag-driven album scrubber track bubble (#71) & row-height fix: replaces hover-only Settings helper tooltips across all 8 tabs with touch- and keyboard-accessible SettingInfoIcon buttons (8b20d5c, #69), fixes the Beta 3 'Windows SPTD & Linux SG_IO' ampersand (#70), adds the live album-scrubber drag track bubble (#71), preserves required Discogs attribution and 1-line audio output status, and binds ControlledCheckBox height to its inner layout so wrapped labels never overlap sibling rows.",
        "Full-window edge-to-edge blurred album-art & Aero backdrop: promotes main-art-backdrop, scrim gradient, and AeroBackdrop to the root shell-surface with frosted translucent chrome bands across Header, Top Tab Bar, Left Sidebar, Bottom Transport Dock, and Status Footer so blurred artwork reaches all four window edges (fixing the 16:10 Linux compositor transport-dock cut-off).",
        "Visualiser Audible: timer sync & touch-cancel fix (#52): adds AudiblePositionSnapshot in PlayerController so VisualiserBridge tracks gapless v6 Track and Album audible positions accurately without clamping to Track 1 duration, and handles PointerEventKind.cancel before left-button filtering in DragSlider, AlbumTrackScrubber, and QueueGridRow.",
        "Lossless mixed-format 7ZLAF v6 compilation containers: lifts the uniform-format restriction across lib7zlaf, 7zlaf-cli, Studio, and Android via ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS (0x0008u) and optional per-track sample_rate/channels/bit_depth manifest fields (omitted on uniform albums for byte-identical compatibility), BS.1770-4 energy-block R128 merging, per-track unpack/verify/split-WAV export, SwitchContainer hardware reopen on format boundaries, and wall-clock-normalised album scrubber markers.",
        "Companion Android Player 0.0.0.7-a (versionCode 8, 7ZLAF-Player-V0.0.0.7-a.apk): adds Android Auto MediaLibraryService support (3-action manifest, automotive_app_desc.xml + keep.xml, signing-cert-verified AutomotiveCallerVerifier, SAF-free Queue/Albums browse tree, cold-start QueueStore hydration, AudioFocusRequest duck/pause/resume), restores Media3 playback notifications (commands 14/15/16/17/18/21, setSessionActivity, STATE_IDLE), overhauls Now Playing UI (circular 64/52/44dp transport, clean spectrum bars, frosted Queue pill, deduplicated format pill) and 360x640 RGBA_F16 + API 33+ AGSL dithered blur, adds 60-120 FPS VSync-interpolated visualiser clock, mixed-format v6 playback, progressive zero-copy StandardAudioDecoder, and all-format prefetch.",
        "Synchronised 0.0.6.2-b3 desktop identity: desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE/MSI version identity synchronise to 0.0.6.2-b3 (Windows MSI ProductVersion 0.6.21, Linux AppStream 0.0.6.2~b3, companion Android Player 0.0.0.7-a, versionCode 8, 7ZLAF-Player-V0.0.0.7-a.apk).",
    )),
    ("0.0.6.2-b2", (
        "Now Playing codec provenance & compression metrics: the Slint Music player displays live codec and encoder-provenance details alongside start-to-finish compression-metrics lines (Audio: PCM -> compressed (-XX.X%) | Art [...] | kbps) backed by exact per-track ZCK\\x06 and wrapped-v5 chunk byte accounting via zlaf_album_get_chunks_file().",
        "Live 6-stage encoding pipeline stepper & granular progress telemetry: surfaces real-time monotonic ZLAF_PHASE_* stage progress events across Single track, Batch converter, 7ZLAF\\x06 Album Pack/Merge/Unpack wizard, and CD ripper, with synchronous completion log draining.",
        "49-toggle Settings & Batch converter remediation: wires all 16 previously unwired Settings toggles (Batch/Single art & sidecar, Metadata apply tags/art, Folder queue autoload, live daily diagnostics log auto-export, cross-tab pinned terminals), unifies conversion/sidecar_cover_art, replaces Batch and CD ripper checkboxes with cobalt ControlledCheckBox bindings, adds Batch tag-override gating, and resets all 31 legacy toggle keys cleanly.",
        "Companion Android Player 0.0.0.6-a+ (versionCode 7): adds ~10-13x faster .7ZLAF v5/v6 decode, multi-track mmap/Binder/FD and Loop ONE PCM-retention fixes, redesigned collapsible Queue with NOW PLAYING hero card, cover thumbnails, and drag-reorder, quad-tap Developer options with pure #000000 OLED Black mode, 384x384 float B-spline anti-banding blur with TPDF IGN dithering, 420/520 ms artwork and backdrop dissolves, directional shared-axis screen/queue transitions, dual-hue visualiser colours, 90%-125% UI scale, direct DSP bypass, V6 chunk CRC-32 toggle, and live diagnostics.",
        "Synchronised 0.0.6.2-b2 desktop identity: desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronise to 0.0.6.2-b2 (Windows MSI ProductVersion 0.6.20, Linux AppStream 0.0.6.2~b2, companion Android Player 0.0.0.6-a+, versionCode 7, 7ZLAF-Player-V0.0.0.6-a-plus.apk).",
    )),
    ("0.0.6.2-b1", (
        "Single-File Album .7ZLAF v6 containers & ZCK v6 chunk codec: lossless multi-track 7ZLAF\\x06 containers with random-access ZCK\\x06 sample chunks, per-chunk and whole-stream SHA-256 verification, deduplicated album and track cover-art blobs, non-throwing JSON manifest validation, and backward-compatible v1-v5 single-track playback.",
        "Track | Album clickable scrubber & zero-seek gapless transitions: ring-buffered cross-track streaming across contiguous 7ZLAF\\x06 virtual tracks with sample-accurate audible boundary updates (queue row, Now Playing, cover-art backdrop blur, Windows SMTC, and Linux MPRIS2) plus a toggleable Track | Album transport scrubber with clickable track markers and hover tooltips.",
        "ReplayGain 2.0 (EBU R128) & 4x true-peak limiter: ITU-R BS.1770-4 / EBU R128 track and album loudness/true-peak scanning with Off, Auto (Album / Track), Track, and Album playback modes and an oversampled -0.3 dBFS 4x true-peak limiter (bypassed alongside EQ and software volume during WASAPI/ALSA Exclusive bit-perfect or direct CD DSP-bypass output).",
        "Zero-reencode pack/unpack, live in-place edit/rg-tag & mixed-mode playlists: 7zlaf-cli and Studio GUI Pack / Unpack Album Wizard and Multi-Track Metadata & Artwork Editor re-mux existing .7ZLAF tracks or edit album/track tags, artwork, and ReplayGain 2.0 loudness in place via atomic tail rewrites and hot_swap_container_handle() without playback interruption, alongside .zlafpl and #EXTZLAF: .m3u8 playlists with 3-tier recovery and one-click batch container relinking.",
        "RFC 9639 FLAC, RF64/CUE import/export, DOS CLI/uninstaller shells (#44) & HiDPI UI scaling (#55): first-party RFC 9639 FLAC reader, 64-bit RF64/WAVE64 large-album PCM I/O, CUE sheet import/export, opt-in single-file Album .7ZLAF output in CD Ripper and Batch Converter, verify --quick structural checks, interactive DOS-style keyboard menus for 7zlaf-cli and the Windows/Linux uninstall utilities, and Theme.ui-scale shell/dialog clamping from 100% to 200%.",
        "Android Player 0.0.0.6-a & synchronized desktop identity: Android Player 0.0.0.6-a adds 7ZLAF\\x06 multi-track album container and ZCK\\x06 decoding, gapless album transitions, and ReplayGain 2.0 + true-peak limiting; desktop application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity synchronize to 0.0.6.2-b1 (MSI ProductVersion 0.6.19).",
    )),
    ("0.0.6.1", (
        "Bit-perfect playback & Settings > Playback output routing: clamps and retries WASAPI Exclusive event-driven DMA periods (<= 40 ms down to device default/minimum periods) with null-guarded re-activation, adds the Audio output device selector, Refresh audio devices, Verify bit-perfect capability, live output status, and EQ/volume DSP-bypass UI in Settings > Playback and the Player view, maps and migrates legacy exclusive/EQ toggles to audio/exclusive and audio/eq_enabled, and wires AudioDevicePoller and ~100 ms playback telemetry while preserving strict zero-fallback routing.",
        "Full Screen background blur & foreground cover preservation: connects appearance/blurred_album_art_background and glass/blur (0-24 px, 80 ms debounced) to the Full Screen stage via the unified 512 px soft_blur_backdrop() pipeline (retiring the legacy 96 px blur path), while preserving unconditional cover-art dynamic tinting and center-stage foreground cover art when background blur is turned off.",
        "Album-art visualizer re-colouring & Full Screen / Mini Player display: adds appearance/visualizer_art_colors (default on) to tint the shared SpectrumVisualiser bars, L/R RMS meters, groove, and frame from the cover-art 24-bin dual-hue HSL histogram (with classic Studio Aero fallback) and appearance/fullscreen_mini_visualizer (default off) to display the live 60 FPS audible-synced visualizer in Full Screen and Mini Player.",
        "Mini Player auto-hide controls & dynamic top vignette: adds appearance/mini_player_auto_hide_controls (default off) to fade and park the bottom transport dock when idle (2.2 s tap reveal, pinned during seek/volume drags), and wraps long Mini Player titles/artists inside an always-on 5-stop top vignette sized dynamically to rendered text height and fill ratio.",
        "Synchronizes application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity to 0.0.6.1 (MSI ProductVersion 0.6.18).",
    )),
    ("0.0.6.1-beta8", (
        "Workspace album-art backdrop: removes the root-level whole-window 96 px ambient wash so the top title bar, secondary tab strip, left navigation sidebar, and bottom transport dock stay clean of album-art bleed, and renders a 512 px soft-focus cover-art backdrop (stride-safe 3-pass separable box blur with alpha-weighted transparent-pixel fill and neutral zero-alpha fallback) plus a palette-reactive scrim gradient inside the inner workspace behind frosted cards while keeping recessed data and input wells legible.",
        "Appearance blur controls & retheme independence: adds a Blurred album art background toggle (appearance/blurred_album_art_background, default on) above Simulated background blur (glass/blur, 0-24 px, 80 ms live-state debounced), with forced track-change backdrop cache invalidation and unconditional dynamic cover-art colour retheming.",
        "CD ripper layout, auto CD detection & online lookup fixes: confines the CD ripper track table inside a clipped container with a pinned header and inner ScrollView so 11+ tracks never overflow onto progress/log/cancel controls, splits ripper option checkboxes across two non-clipping rows, restores passive background DiscMonitor optical disc insertion/removal polling (never auto-playing or closing open trays), enables automatic MusicBrainz DiscID + Cover Art Archive lookup on CD load by default, and syncs resolved CD titles/tags/cover art live into the player queue and active CD playback.",
        "Cleanup utilities & Discogs disclosures: ships the elevated 7ZLAF-Studio-Uninstall.exe Windows MSI cleanup utility and 7ZLAF-Studio-Uninstall.sh Linux AppImage/Flatpak cleanup script alongside Discogs API attribution and non-affiliation disclosures.",
        "Synchronizes application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity to 0.0.6.1-beta8 (MSI ProductVersion 0.6.16).",
    )),
    ("0.0.6.1-beta7", (
        "Linux file pickers: Add audio files, Add folder, and every Browse... / save button now open zenity, kdialog, or yad/qarma choosers on a worker thread with case-insensitive extension filters (previously no-ops on Linux).",
        "Window transparency: Transparent window (Aero alpha) and Window opacity (40-100%) apply live to the Studio and Mini player windows, Windows Mica is requested through DWM, composited Linux sessions get a translucent surface, and Simulated edge refraction drives the glass card borders.",
        "Online metadata: Look up disc online queries MusicBrainz DiscID with Cover Art Archive art for the CD ripper, Batch converter gains Look up missing metadata and album art online, and Manual online search applies tags and artwork to the page that opened it.",
        "Diagnostics and telemetry: Settings > Diagnostics adds a session log viewer with Verbose logging, Clear and Export now (plus optional auto-export on exit); Single track and Batch converter stream live encoder telemetry; previously unbound Settings checkboxes now persist.",
        "Synchronizes application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity to 0.0.6.1-beta7 (MSI ProductVersion 0.6.15).",
    )),
    ("0.0.6.1-beta6", (
        "Slint parity finish: Studio UI parity with Qt/rc1 pages (player, queue, Settings, About, changelog), transport/queue wired to studio logic, and CD/conversion/metadata controls connected to existing lib7zlaf APIs.",
        "Synchronizes application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity to 0.0.6.1-beta6 (MSI ProductVersion 0.6.14).",
    )),
    ("0.0.6.1-beta5", (
        "Slint Royalty-Free Desktop 2.0 ship UI (AboutSlint required; app stays MIT) & SVG Repo Orchid (MIT) vector icons: sole default Studio frontend on Windows x64 (MSI) and Linux x86_64 (AppImage & org.freedesktop.Platform//24.08 Flatpak) over decoupled C++23 zlaf_studio_logic; Ultimate++ retired/removed.",
        "Audit remediation & hardware hardening: bounded LZMA2 dictionary/output caps, strict 7ZART v3 SOF & PNG header validation, Linux ALSA S24_LE LSB alignment, UTF-8 codepoint metadata similarity, and Windows reserved device-stem rejection.",
        "Packaging & Android 0.0.0.5-a parity: offline Flatpak xz v5.8.5 staging, MSI unplugged-drive CostFinalize resilience + VC++ 14.44+ check (MSI ProductVersion 0.6.13), and Android 0.0.0.5-a universal hardware-aware progressive .7ZLAF decode (1..128+ homogeneous, 4-core & big.LITTLE SoCs), disk-streamed Hi-Res (96 kHz / 24-bit) URGENT_AUDIO playback with pause/resume partial-write parking, Media3 rotation survival, compact-DAP/tablet layouts, searchable hierarchical Android Settings/About/Changelog menu, and Android 8+ to 16+ Dark/Light design schemes with live visual preview selection cards.",
    )),
    ("0.0.6.1-beta4", (
        "Studio Eight Fixes: UiRefreshGuard zero-invalidation polls, rate-scaled FFT spectrum with fractional low bands, ABI-safe encode progress events, Python-parity player readout, ranked online metadata search with MusicBrainz politeness, MetadataHydrator + art_file/.7ZART sidecar (desktop + Android), and CD ripper album subfolders.",
        "Fourth C++ rewrite beta: synchronizes application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity to 0.0.6.1-beta4 (MSI ProductVersion 0.6.12).",
    )),
    ("0.0.6.1-beta3", (
        "Latest security patch for the native C++ rewrite (third beta of that rewrite) bumping synchronized application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity to 0.0.6.1-beta3 (MSI ProductVersion 0.6.11).",
    )),
    ("0.0.6.1-beta2-cpp", (
        "Bumps FetchContent liblzma from v5.8.1 to v5.8.5 with build.py cache purge/--refresh-deps and test_lib7zlaf version gates.",
        "Recommends the latest available Qt 6 for packaging (Windows MSI / Flatpak org.kde.Platform / AppImage aqtinstall) with LGPL notice refresh.",
        "Adds Diagnostics verbose telemetry and ZLAF Logs export under applicationDirPath with read-only fallback.",
        "Decouples spectrum visualizer FFT from the transport tick (PreciseTimer pacing) and syncs V5/V6 encoder UI chrome to Settings.",
        "Elevates Android 7ZLAF Player to 0.0.0.4-a with loop/shuffle/volume/EQ/spectrum, Settings, SAF tag writer, and opt-in HTTPS lookup.",
        "Points CTDB rip verification at https://db.cue.tools with parity downloads from https://s3.amazonaws.com/p.cuetools.net/<id>.",
        "Hardens Linux multi-sector C2 SG_IO reads with aligned buffers, an 8-sector cap, and 1-sector step-down on sense failures.",
        "Lets MSI --self-test use the qwindows platform plugin when qoffscreen.dll is stripped from the installer payload.",
        "Synchronizes application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity to 0.0.6.1-beta2-cpp (MSI ProductVersion 0.6.10).",
    )),
    ("0.0.6.1-beta1-cpp", (
        "Ports the full 0.0.6.0-rc1 Qt 6 Widgets desktop interface 1:1 to native C++23 over in-process C11/C++23 lib7zlaf (0BSD liblzma + MIT lfreist/hwinfo) with zero Python, PyInstaller, NumPy, SciPy, Mutagen, or Tcl/Tk runtime dependencies.",
        "Restores bit-exact 7ZART v3 Baseline/Progressive JPEG cover art, 7ZART v2 SubtractGreen planar cover art, sibling folder artwork fallback, and rich Cov-LPC [C-SIMD] format labels.",
        "Synchronizes application, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE version identity to 0.0.6.1-beta1-cpp (MSI ProductVersion 0.6.9).",
    )),
    ("0.0.6.0-rc1", (
        "Promotes the merged beta 7 baseline (75ccd95) to release candidate 0.0.6.0-rc1 across the Qt application, encoder benchmark, MusicBrainz User-Agent, and Windows/Linux package output defaults.",
        "Retires the legacy Tk/X11 classic player interface and packages only the Qt interface over Tk-free Windows and Linux media/codec backends across MSI, Flatpak, and AppImage.",
        "MSI ProductVersion advances to 0.6.8; native Wayland remains the Linux display backend, and physical Bazzite DAC/optical-drive acceptance remains outstanding.",
    )),
    ("0.0.6.0 beta 7", (
        "Linux exclusive ALSA negotiates exact hardware formats, with adaptive buffering and actionable device diagnostics; physical DAC acceptance remains outstanding.",
        "V6 output stores encoder and mode provenance while retaining v5-compatible container encoding.",
        "Player and ripper load actions close supported trays, wait for the disc and retry TOC reads; eject remains available on both platforms.",
        "Pioneer optical tray and audio CD TOC were tested on Windows and WSL; native Bazzite optical testing remains outstanding.",
        "MSI ProductVersion advances to 0.6.7; native Wayland remains the Linux preview display backend.",
    )),
    ("0.0.6.0 beta 6", (
        "The logo banner, Settings and About share one release version; Windows no longer displays a Wayland alpha version suffix.",
        "Player artwork and metadata stay top-aligned in a compact card; full-screen transport reserves space for controls and separates long titles from buttons.",
        "Settings category buttons fill aligned grid cells, CD actions use multiple rows, and Cancel is disabled when idle.",
        "Direct CD playback lives in Media Player with Playback > CD Playback settings; auto-load never disables ripper detection or starts playback.",
        "Shared disc metadata/artwork and manual corrections update queued tracks; ejection invalidates stale results, and resolved tags/titles persist to WAV and .7ZLAF rips.",
        "V6 Standard, Potato, High and Experimental modes provide CPU/RAM-bounded thread budgets; Potato retains Low-End Compatible and compression profiles remain editable only for classic Standard v5.",
        "A local encoder benchmark provides raw text/JSON logs and a verified 1-10 speed/compression score; audio outputs scan on launch and new devices require Yes/No confirmation.",
        "Encoder and CD help text covers .7ZLAF ripping, HTTPS verification and DSP bypass accurately; saved user settings are preserved.",
        "MSI ProductVersion advances to 0.6.6; native Wayland remains the only Linux preview display backend.",
    )),
    ("0.0.6.0 beta 5", (
        "CPU/RAM-bounded parallel low-end v5 encoding is the new-settings default, preserving saved classic and single-worker choices.",
        "Linux discovers kernel ALSA analog/USB outputs omitted by PortAudio and checks exact hardware stream formats.",
        "CD ripping supports verified .7ZLAF output and Secure/Fast reads with independent C2/CTDB controls.",
        "Manual online metadata and artwork selection is available for CD, single-track and batch conversion.",
        "Separate saved automatic CD playback and online metadata/artwork toggles never start playback automatically.",
        "MSI ProductVersion advances to 0.6.5 for upgrades from beta 4; physical DAC/optical-drive acceptance remains outstanding.",
    )),
    ("0.0.6.0 beta 4", (
        "Selected shared endpoints are retained on both systems; WASAPI shared output permits Windows mixer format conversion without switching devices.",
        "Exclusive modes require the explicit native hardware backend; stream routing and sample-rate mismatches fail instead of being called bit-perfect.",
        "The standalone tester uses Qt on native Wayland, representative middle-track encoder excerpts and actionable native inventory helper errors.",
        "An opt-in single-worker v5 encoder in Conversion settings preserves legacy decoder compatibility and uses less CPU work and memory. Six full-track tests were 0.62% smaller but slower in wall time than multi-core Fast on the test desktop; results are content-dependent.",
        "MSI ProductVersion advances to 0.6.4; physical DAC, optical-drive and installer-lifecycle checks remain separate acceptance tests.",
    )),
    ("0.0.6.0 beta 3 (3924233)", (
        "Added Windows native decoding and strict WASAPI exclusive playback, whole-disc CTDB verification/repair and native C2 pointer probing.",
        "Connected direct CD playback, loop/shuffle, metadata and diagnostics settings, and honest rate-limited MusicBrainz requests.",
    )),
    ("0.0.6.0 beta 2 media hotfix 1 (0077a76)", (
        "Restored the bundled Linux native v5 decoder and repaired preview conversion dependencies and FLAC decoding.",
        "Added desktop PulseAudio and PipeWire shared playback, explicit direct ALSA output, and native gamescope launch checks.",
        "Improved sample-rate-aware spectrum analysis and the portrait mini player; added Windows system media and taskbar transport controls.",
        "Windows and Linux automated suites and real-file decoding and conversion checks passed; physical optical drives and direct DAC output remained unverified.",
    )),
    ("0.0.6.0 beta 2 (0064c18)", (
        "Connected the Qt preview queue, shared playback, seeking, volume, artwork, metadata and spectrum.",
        "Added single and batch v5 conversion with lossless verification and initial selected-track secure WAV ripping.",
        "Advanced CD features and other explicitly marked legacy settings remained placeholders.",
    )),
    ("0.0.6.0 beta 1 (b2fb48c)", (
        "Added shared appearance controls and artwork-based glass backgrounds for the main and full-screen preview.",
        "Made preview pages responsive and settings categories wrap; bundled local hardware diagnostics and an offline master release history.",
        "Media controls and legacy settings were still preview or placeholder features at this stage.",
    )),
    ("Earlier UI review builds (9f2185a - 6679eed)", (
        "Introduced the Qt interface preview and Windows MSI installation and output-folder choices.",
        "Added native Wayland review packages and an AppImage, window transparency, the About dialog, and appearance fixes.",
        "These builds were experimental and did not connect the preview media controls.",
    )),
)


def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args]).decode("utf-8")


def _notes_list(entry):
    notes = entry.get("changes")
    if notes is None:
        notes = entry.get("highlights")
    if not isinstance(notes, (list, tuple)) or not notes:
        raise ValueError("Master change log has invalid release notes")
    if any(not isinstance(item, str) or not item for item in notes):
        raise ValueError("Master change log has invalid release notes")
    return tuple(notes)


def normalize_history_entry(entry):
    if not isinstance(entry, dict):
        raise ValueError("Master change log has invalid release metadata")
    version = entry.get("version")
    title = entry.get("title")
    if not isinstance(version, str) or not version or not isinstance(title, str) or not title:
        raise ValueError("Master change log has invalid release metadata")
    date = entry.get("date", "")
    if date is None:
        date = ""
    if not isinstance(date, str):
        raise ValueError("Master change log has invalid release date")
    benchmark = entry.get("benchmark", "")
    if benchmark is None:
        benchmark = ""
    if not isinstance(benchmark, str):
        raise ValueError("Master change log has invalid release benchmark")
    notes = _notes_list(entry)
    return {
        "version": version,
        "date": date,
        "title": title,
        "benchmark": benchmark,
        "changes": notes,
        "highlights": notes,
    }


def load_changelog_history(path=None):
    """Load and schema-validate ``assets/changelog_history.json`` (UTF-8)."""
    target = Path(path) if path is not None else CHANGELOG_JSON
    if not target.is_file():
        raise FileNotFoundError(f"Changelog history JSON missing: {target}")
    raw = json.loads(target.read_text(encoding="utf-8"))
    if not isinstance(raw, dict):
        raise ValueError("changelog_history.json must be a JSON object")
    windows_raw = raw.get("windows")
    linux_raw = raw.get("linux")
    if windows_raw is None and linux_raw is None and isinstance(raw.get("releases"), list):
        windows_raw = linux_raw = raw["releases"]
    if not isinstance(windows_raw, list) or not windows_raw:
        raise ValueError("changelog_history.json Windows history is empty or invalid")
    if not isinstance(linux_raw, list) or not linux_raw:
        raise ValueError("changelog_history.json Linux history is empty or invalid")
    windows = tuple(normalize_history_entry(entry) for entry in windows_raw)
    linux = tuple(normalize_history_entry(entry) for entry in linux_raw)
    return windows, linux


# Backward-compatible name used by unit tests; now validates a JSON document string.
def extract_history(source):
    """Validate changelog history from a JSON string (or legacy AST source is rejected)."""
    text = source if isinstance(source, str) else str(source)
    stripped = text.lstrip()
    if not stripped.startswith(("{", "[")):
        raise ValueError("Expected changelog history JSON (legacy AST player sources are no longer supported)")
    data = json.loads(text)
    if isinstance(data, dict) and ("windows" in data or "linux" in data or "releases" in data):
        windows, _linux = load_changelog_history_from_obj(data)
        return windows
    if isinstance(data, list):
        if not data:
            raise ValueError("Master change log is empty or invalid")
        return tuple(normalize_history_entry(entry) for entry in data)
    raise ValueError("Master change log is empty or invalid")


def load_changelog_history_from_obj(raw):
    windows_raw = raw.get("windows")
    linux_raw = raw.get("linux")
    if windows_raw is None and linux_raw is None and isinstance(raw.get("releases"), list):
        windows_raw = linux_raw = raw["releases"]
    if not isinstance(windows_raw, list) or not windows_raw:
        raise ValueError("Master change log is empty or invalid")
    if not isinstance(linux_raw, list) or not linux_raw:
        raise ValueError("Master change log is empty or invalid")
    windows = tuple(normalize_history_entry(entry) for entry in windows_raw)
    linux = tuple(normalize_history_entry(entry) for entry in linux_raw)
    return windows, linux


def render_page(commit, date, histories, preview_history=PREVIEW_HISTORY):
    parts = [
        '<!DOCTYPE html><html><head><meta charset="utf-8"><title>7ZLAF Studio - Full change log</title></head><body>',
        '<h1>7ZLAF Studio - Full change log</h1>',
        '<h2>Release candidate and Experimental Qt preview test builds</h2>',
        '<p>Release candidate and historical preview notes describe each build at that stage; hardware acceptance items remain noted explicitly.</p>',
    ]
    for version, changes in preview_history:
        parts.append(f'<h3>{escape(version)}</h3><ul>')
        parts.extend(f'<li>{escape(item)}</li>' for item in changes)
        parts.append('</ul>')
    parts.extend([
        f'<p>Master build source: {escape(commit)}<br>Commit date: {escape(date)}</p>',
        '<p>Release notes and benchmarks reproduced from master. These describe the production player, not features connected in the experimental Qt preview.</p>',
    ])
    for platform, history in histories:
        parts.append(f'<h2>{escape(platform)}</h2>')
        for entry in history:
            parts.append(f'<h3>{escape(entry["version"])} - {escape(entry["title"])}</h3>')
            if entry.get("benchmark"):
                parts.append(f'<p><b>Benchmark:</b> {escape(entry["benchmark"])}</p><ul>')
            else:
                parts.append('<ul>')
            parts.extend(f'<li>{escape(item)}</li>' for item in entry["changes"])
            parts.append('</ul>')
    parts.append('</body></html>')
    return '\n'.join(parts) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ref", default="origin/master", help="Fetched master revision for commit metadata (default: origin/master)")
    parser.add_argument("--check", action="store_true", help="Verify assets/full-changelog.html matches changelog JSON + --ref without modifying disk")
    parser.add_argument(
        "--history",
        default=str(CHANGELOG_JSON),
        help="Path to changelog_history.json (default: assets/changelog_history.json)",
    )
    args = parser.parse_args()
    commit = git("rev-parse", "--verify", f"{args.ref}^{{commit}}").strip()
    date = normalize_commit_date(git("show", "-s", "--format=%cI", commit).strip())
    windows, linux = load_changelog_history(args.history)
    histories = (
        [("Windows and Linux release history", windows)]
        if windows == linux
        else [("Windows release history", windows), ("Linux release history", linux)]
    )
    rendered = render_page(commit, date, histories)
    output = ROOT / "assets" / "full-changelog.html"
    if args.check:
        if not output.is_file():
            raise SystemExit(f"{output.name} is missing")
        existing = output.read_text(encoding="utf-8").replace("\r\n", "\n")
        source_line_re = re.compile(
            r"<p>Master build source: (?P<commit>[0-9a-f]{7,40})<br>Commit date: (?P<date>[^<]+)</p>"
        )
        existing_match = source_line_re.search(existing)
        # Release-note content is authoritative. Do not require the stamped commit
        # date to match --ref tip dates: that breaks (1) pull_request merge-commit
        # checkouts and (2) the follow-up commit that lands a refreshed snapshot.
        # When the stamped revision is present (full clones), require self-consistency.
        if existing_match:
            stamped = existing_match.group("commit")
            try:
                stamped_date = normalize_commit_date(
                    git("show", "-s", "--format=%cI", f"{stamped}^{{commit}}").strip()
                )
            except subprocess.CalledProcessError:
                stamped_date = None
            if stamped_date and not commit_dates_equivalent(existing_match.group("date"), stamped_date):
                raise SystemExit(
                    f"{output.name} commit date is inconsistent with stamped {stamped}: "
                    f"{existing_match.group('date')!r} vs {stamped_date!r}"
                )
        existing_norm = source_line_re.sub("<p>Master build source: SNAPSHOT</p>", existing)
        rendered_norm = source_line_re.sub("<p>Master build source: SNAPSHOT</p>", rendered)
        if existing_norm != rendered_norm:
            raise SystemExit(f"{output.name} release notes are out of sync with changelog JSON / {args.ref} ({commit}); re-run scripts/sync_changelog.py")
        print(f"Verified {output.name} release history matches changelog JSON + {args.ref} ({commit}): {len(windows)} Windows / {len(linux)} Linux releases")
        return
    with output.open("w", encoding="utf-8", newline="\n") as page:
        page.write(rendered)
    print(f"Updated {output.name} from changelog JSON + master {commit}: {len(windows)} Windows / {len(linux)} Linux releases")


if __name__ == "__main__":
    main()
