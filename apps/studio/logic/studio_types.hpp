#pragma once

#include "zlaf/zlaf_core.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::studio {

struct ContainerHandle;

enum class UnresolvedReason : uint8_t {
    None = 0,
    FileMissing = 1,
    CorruptFile = 2,
    TrackMissing = 3
};

inline constexpr const char *kStudioVersion = "0.0.7.0-b4";

inline constexpr const char *kStudioPreviewChanges =
    "0.0.7.0-b4: b3 failure-hunt fix stack, v8 single-track integrity trailer & decode guards — lands the b3 failure-hunt defect batch (DEF-02..DEF-13: decoder bounds & sample-rate limits, unique-tmp publish fallbacks, read-only attribute preservation across publishes, and related decoder/library fixes), a CLI warn-on-decode for v5/v8 single-track files with no stored integrity checksum (exit code unchanged), an optional 40-byte 7ZLAFSHA trailer storing the PCM SHA-256 for v8 single-track files (mismatch exits rc=3; the Android player plays but does not yet compare), subtraction-form u64 bounds checks in the album merge_fast path (crafted chunk/artwork offsets wrapping near 2^64 are rejected instead of read out of bounds) plus artwork-blob DoS guards (wrapped blobs skipped cleanly, huge byte_length spans rejected as corrupt in edit/unpack), the Linux portability fix for the unique-tmp fallback (getpid + steady_clock instead of Windows-only calls), the merge regression-test dangling-c_str fix, and the v6 decorr signed-overflow fix found by the CI fuzzer (crafted v6 files with residuals near the int64 extremes are now rejected as corrupt instead of invoking undefined behaviour, with the fuzzer's crash input regression-tested); DEF-01 remains investigated-not-fixed with crash dumps armed, and 0.0.7.0-b4 identity is synchronised (MSI ProductVersion 0.7.3, Linux AppStream 0.0.7.0~b4, Flatpak-only Linux releases, companion Android 0.0.0.8-a).\n"
    "0.0.7.0-b3: BZMR/v8 codec cutover, vendored libbamboozmr & encode cancel restored — libbamboozmr replaces liblzma everywhere on the C/C++ side (86-file hash-verified vendored snapshot, static bamboozmr CMake target root + Android), v8 is the only written encode format (wire magic 7ZLAF\x08, BZMR payloads, CRC-64 trailer, optional pcm_sha256 manifest key) with v5/v6/v7 legacy-readable through the single pandaco_decode entry point, the blocker-B1 encode-cancel fix is re-vendored (exactly-one-file delta, 85/85 hash-verified) and the codec shim's eo.cancel = NULL workaround is removed (live cancel pointer wired; mid-encode cooperative cancel restored; new shim regression test), and 0.0.7.0-b3 identity is synchronised (MSI ProductVersion 0.7.2, Linux AppStream 0.0.7.0~b3, Flatpak-only Linux releases, companion Android 0.0.0.8-a).\n"
    "0.0.7.0-b2: Headphone lockup & UI-thread stall fixes, native AIFF/OGG Vorbis/Opus decoders, EOF stall & Library views overhaul — moves WASAPI open/negotiation off the UI thread with bounded timeouts and async handback (fixes headphone lockup & UI freezes), fixes the Windows WASAPI dev_q EOF auto-advance stall and legacy/V7 0:00/0:00 hang, clears stale Now Playing state on playback errors, adds permissive native AIFF/AIFC (MIT), Ogg Vorbis (stb_vorbis v1.25, MIT/Unlicense), and Ogg Opus (libopus v1.5.2, BSD-3-Clause) decoding plus MP3/AIFF duration probing and streaming tag/M4A fast-probe optimizations, implements distinct Music, Album, Artist (+ drill-down), Genre (+ drill-down), and Playlist Library views with live Search filtering, and synchronises 0.0.7.0-b2 identity (MSI ProductVersion 0.7.1, Linux AppStream 0.0.7.0~b2, Flatpak-only Linux releases, companion Android 0.0.0.8-a).\n"
    "0.0.7.0-b1: Slint V6 desktop UI overhaul, #76–#86 fixes & 0.0.7.0-b1 identity sync — ships the Slint V6 desktop UI overhaul (4 themes, wordmark-free emblem, 33 monochrome V6 SVGs, Right-Rail 4-theme Visualiser, Queue/Album library views, Mini/Fullscreen V6 parity), lands #76–#86 fixes (Album Tools universal V7 pack & fast probe, bit-perfect hardware volume, V7 chunk streaming & Enhanced CD TOC stability, Windows/Linux audio handback & seek watchdog, V7 Now Playing readout, compression profiles across all encoding surfaces, unified Settings > Conversion V7 selector, 6-stage V7 verbosity, responsive 860x620 @ 150%/200% Settings), and synchronises 0.0.7.0-b1 identity (MSI ProductVersion 0.7.0, Linux AppStream 0.0.7.0~b1, companion Android 0.0.0.8-a).\n"
    "0.0.6.2-b5: Settings info popup fixes (#72/#73/#74), bit-perfect exit device handback, quad-tap Developer options & V7 chunked-encoder UI gate — restores Blurred album art background helper wording (#72), reflows System info controls so Copy report and the info icon stay unclipped at 860x620 across 100%–200% UI scale (#73), enables single-press switching between pinned Settings info popups via coordinate hit-probing (#74), fixes Windows WASAPI Exclusive and Linux Direct ALSA bit-perfect mode handing the audio device back to the OS shared mixer immediately on exit/stop/disabling Exclusive mode (Stop+Reset+wake event + Shared-mode re-prime on Windows; snd_pcm_hw_free + FD_CLOEXEC + PipeWire/PulseAudio unsuspend/wake on Linux; quit-first close ordering + SIGTERM/SIGINT/SIGHUP/console handlers), and adds a quad-tap Developer options tab (Settings > Developer) with persisted developer/enabled, developer/enable_v7_encoders, developer/v7_chunk_ms, and developer/v7_decode_workers settings plus opt-in V7 container checkboxes across Single-track, Batch converter, CD ripper, and Album Pack dialog.\n"
    "0.0.6.2-b4: Release tag-push rebuild protection, Android 0.0.0.7-a+ & carried-forward #69/#70/#71 fixes — removes on.push.tags ['v*'] from release-packages.yml so publishing a vetted Draft release never triggers a redundant rebuild and --clobber asset re-upload, updates companion Android Player to 0.0.0.7-a+ (versionCode 9, 7ZLAF-Player-V0.0.0.7-a-plus.apk), synchronises desktop packaging identity (0.0.6.2-b4, MSI ProductVersion 0.6.22, Linux AppStream 0.0.6.2~b4), and carries forward the touch-friendly Settings info icons (#69), About '&' fix ('Windows SPTD & Linux SG_IO', #70), and drag-driven album scrubber track bubble (#71) that originally landed in 0.0.6.2-b3.\n"
    "0.0.6.2-b3: Settings info icons (#69), About '&' fix (#70), drag-driven album scrubber track bubble (#71), edge-to-edge backdrop, mixed-format 7ZLAF v6, #52 touch-cancel fix, Audible timer sync & Android 0.0.0.7-a — replaces hover-only Settings helper tooltips across all 8 tabs with touch- and keyboard-accessible SettingInfoIcon buttons (8b20d5c, #69), fixes the Beta 3 'Windows SPTD & Linux SG_IO' ampersand (#70), adds the live album-scrubber drag track bubble (#71), and fixes ControlledCheckBox row-height overlaps, promotes the blurred album-art backdrop and Aero light shafts to the full-window shell surface with frosted translucent chrome bands (fixing Linux 16:10 transport-dock cut-offs), fixes VisualiserBridge Audible: timer clamping across gapless v6 Track/Album modes, handles PointerEventKind.cancel before left-button filtering in DragSlider, AlbumTrackScrubber, and QueueGridRow (#52), adds lossless heterogeneous-track 7ZLAF\\x06 compilation containers (per-track sample rate/channels/bit depth, ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS, BS.1770-4 energy-block merge, split-WAV export, SwitchContainer hardware reopen, wall-clock album scrubber), updates companion Android Player to 0.0.0.7-a (versionCode 8, 7ZLAF-Player-V0.0.0.7-a.apk: Android Auto MediaLibraryService + AudioFocusRequest, restored Media3 playback notifications, circular Now Playing transport & clean spectrum bars, 360x640 RGBA_F16 + AGSL dithered backdrop blur, 60-120 FPS interpolated visualiser, mixed-format v6 playback, progressive zero-copy StandardAudioDecoder & all-format prefetch), and synchronises desktop packaging identity (MSI ProductVersion 0.6.21, Linux AppStream 0.0.6.2~b3).\n"
    "0.0.6.2-b2: Now Playing provenance & compression metrics, live 6-stage encoding stepper, 49-toggle remediation & Android 0.0.0.6-a+ — restores codec provenance and compression/bitrate/art readouts beneath Now Playing (and codec provenance in Full Screen) backed by exact per-track ZCK v6 chunk byte accounting from zlaf_album_get_chunks_file() with non-shadowing chunk-mode labelling (including XZ-compressed ZCK v6) and shared/track artwork formatting, adds a responsive 6-stage Encoding Pipeline stepper and live stage metrics to Single/Batch Operation telemetry, Batch album packing, and AlbumToolsDialog with granular 6-stage events, synchronous completion/failure drain, and live CD rip album-pack progress streaming, wires all 16 previously unwired Settings toggles plus Batch page ControlledCheckBox toggles, tag-override gate, unified conversion/sidecar_cover_art key, live daily diagnostics log auto-export, cross-tab pinned terminals, and full Reset all settings..., updates companion Android Player to 0.0.0.6-a+ (versionCode 7, 7ZLAF-Player-V0.0.0.6-a-plus.apk: ~10–13x faster decode, multi-track & Loop ONE fixes, redesigned collapsible Queue with thumbnails & drag-reorder, quad-tap Developer options + pure #000000 OLED Black mode, 384x384 float anti-banding blur with TPDF IGN dithering, artwork dissolve & shared-axis transitions, dual-hue visualiser, UI scale, direct DSP bypass, and live diagnostics), and synchronises desktop packaging identity (MSI ProductVersion 0.6.20, Linux AppStream 0.0.6.2~b2).\n"
    "0.0.6.2-b1: Single-File Album .7ZLAF v6 containers, Track | Album gapless scrubber, ReplayGain 2.0 & playlist relinking — introduces multi-track Album .7ZLAF (7ZLAF\\x06) containers with random-access ZCK\\x06 chunks, SHA-256 chunk/stream verification, and deduplicated album/track cover art, adds ring-buffered zero-seek gapless playback with live SMTC/MPRIS2 & cover-art blur transitions and a clickable Track | Album transport scrubber with boundary markers and hover tooltips, adds ReplayGain 2.0 (EBU R128) track/album scanning with a -0.3 dBFS 4x true-peak limiter (bypassed during Exclusive bit-perfect / CD DSP bypass), adds zero-reencode pack/unpack and live in-place edit/rg-tag with hot_swap_container_handle(), adds .zlafpl & #EXTZLAF: .m3u8 mixed-mode playlists with 3-tier recovery and one-click batch container relinking, adds native RFC 9639 FLAC, RF64/BW64, and CUE sheet import/export, ships interactive DOS CLI/uninstaller shells (#44) and HiDPI UI scaling fixes (#55), updates Android Player to 0.0.0.6-a, and synchronizes desktop identity (MSI ProductVersion 0.6.19).\n"
    "0.0.6.1: Bit-perfect WASAPI/ALSA output routing, Full Screen blurred album-art backdrop, dual-hue visualizer & Mini Player enhancements — clamps and retries WASAPI Exclusive DMA periods (<= 40 ms) to resolve high-rate DAC init failures, adds Audio output device selector, Refresh audio devices, Verify bit-perfect capability, live output status, and EQ/volume DSP-bypass UI in Settings > Playback with legacy audio/exclusive migration and AudioDevicePoller wiring while preserving strict zero-fallback routing, connects Full Screen to the shared 512 px soft_blur_backdrop() pipeline (0–24 px, 80 ms debounced) while preserving foreground cover art and dynamic tinting when background blur is off, adds album-art 24-bin dual-hue SpectrumVisualiser re-colouring and optional Full Screen / Mini Player live visualizer overlays, adds Mini Player auto-hide play controls and an always-on wrapped dynamic top vignette, and synchronizes identity (MSI ProductVersion 0.6.18).\n"
    "0.0.6.1-beta8: Inner-workspace blurred album-art background & CD ripper/detection fixes — confines soft-focus 512 px album-art wash (stride-safe 3-pass separable box blur with alpha-weighted fill) and palette-bound scrim strictly to the inner workspace behind frosted cards while keeping outer header/tabs/sidebar/transport chrome clean, wires Blurred album art background toggle and Simulated background blur (0–24 px, 80 ms debounced) with independent dynamic colour retheming, fixes CD ripper 11+-track table overflow with a clipped inner ScrollView and non-clipping two-row checkboxes, restores passive background DiscMonitor optical CD insertion/removal detection and default-enabled automatic online disc lookup with live queue/player metadata & artwork sync, ships elevated Windows 7ZLAF-Studio-Uninstall.exe and Linux 7ZLAF-Studio-Uninstall.sh cleanup utilities, Discogs API attribution disclosures, and synchronized identity (MSI ProductVersion 0.6.16).\n"
    "0.0.6.1-beta7: Slint functional regressions fixed — Linux Add audio files / Add folder / Browse... pickers (zenity, kdialog, yad/qarma with case-insensitive filters), live Windows Mica + Aero alpha and Linux composited window transparency with edge refraction, wired Look up disc online, batch missing-metadata lookup and page-aware Manual online search apply, Settings > Diagnostics session log viewer with verbose logging and export, live encoder telemetry on Single/Batch, and synchronized identity (MSI ProductVersion 0.6.15).\n"
    "0.0.6.1-beta6: Slint parity finish — Studio UI parity with Qt/rc1 pages (player, queue, Settings, About, changelog), transport/queue wired to studio logic, CD/conversion/metadata controls connected to lib7zlaf APIs, and synchronized app/lib7zlaf/benchmark/MusicBrainz/Windows PE identity (MSI ProductVersion 0.6.14).\n"
    "0.0.6.1-beta5: Slint Royalty-Free Desktop 2.0 ship UI (AboutSlint required; app stays MIT) with SVG Repo Orchid (MIT) vector icons over decoupled C++23 zlaf_studio_logic, retiring the earlier desktop frontend; audit remediation (bounded LZMA2/7ZART decode, Linux ALSA S24_LE LSB alignment, UTF-8 metadata similarity), offline org.freedesktop.Platform//24.08 Flatpak xz v5.8.5 staging, MSI unplugged-drive resilience + VC++ 14.44+ check, and Android Player 0.0.0.5-a universal hardware-aware progressive .7ZLAF decode, disk-streamed Hi-Res playback with pause/resume parking, unified Settings/About/Changelog menu, and Android 8+ to 16+ Dark/Light design schemes with live preview cards (MSI ProductVersion 0.6.13).\n"
    "0.0.6.1-beta4: Studio Eight Fixes (UI refresh guard, rate-scaled spectrum, encode telemetry, ranked online search, art_file/.7ZART sidecar, CD album subfolders) plus fourth C++ rewrite beta identity sync (MSI ProductVersion 0.6.12).\n"
    "0.0.6.1-beta3: Latest security patch / third C++ rewrite beta; synchronizes app, lib7zlaf, benchmark, MusicBrainz User-Agent, and Windows PE/MSI identity (ProductVersion 0.6.11).\n"
    "0.0.6.1-beta2-cpp: liblzma 5.8.5 security pin + version gates; Qt 6.12.1 packaging target; Diagnostics verbose/ZLAF Logs; smoother visualizer; V5/V6 encoder UI sync; Android Player 0.0.0.4-a parity; CTDB via db.cue.tools; Linux C2 SG_IO hardened (MSI ProductVersion 0.6.10).\n"
    "0.0.6.1-beta1-cpp: Native C11/C++23 Qt 6 desktop beta build powered in-process by lib7zlaf (0BSD liblzma + MIT lfreist/hwinfo), zero Python/PyInstaller/NumPy/Mutagen runtime, bit-perfect WASAPI/ALSA, hardware C2 optical engine, and 7ZART v1/v2/v3 lossless artwork restoration.\n"
    "0.0.6.0-rc1: Qt-only release candidate built from merged beta 7 over Tk-free Windows/Linux backends, retiring the legacy Tk/X11 classic UI with synchronized app, benchmark, MusicBrainz and installer version identity (MSI ProductVersion 0.6.8).\n"
    "Beta 7: exact Linux ALSA negotiation, V6 encoder provenance, and optical drive tray loading and readiness checks.\n"
    "Beta 6: synchronized version/layouts, shared CD metadata and player controls, V6 encoder modes, local scored benchmark and confirmed audio hot-plug selection.\n"
    "Beta 5: parallel encoding, direct .7ZLAF CD ripping, selectable read modes and manual online metadata/artwork selection.\n"
    "Beta 4: same-endpoint Windows shared playback with WASAPI conversion; no silent output-device fallback.\n"
    "Strict exclusive output checks and honest shared output status on Windows and Linux.\n"
    "CPU/RAM-bounded parallel low-end .7ZLAF v5 encoding is the new-settings default; single-worker and classic modes remain selectable.\n"
    "Kernel ALSA discovery includes wired/USB outputs hidden from PortAudio while desktop audio owns them.\n"
    "CD WAV/.7ZLAF output, Secure/Fast read modes, separate automatic CD queue/online metadata settings, and no automatic playback.\n"
    "Manual online metadata and artwork search, preview and explicit result selection on CD, single-track and batch pages.\n"
    "Native-Wayland Qt playback harness, representative encoder benchmarks and actionable hardware-helper diagnostics.\n"
    "Experimental Qt interface with player, queue, CD ripper and conversion previews.\n"
    "Mini player and full-screen example views.\n"
    "Aero-inspired artwork, light shafts, blur and adjustable transparency.\n"
    "Wayland alpha support, with version and display backend visible in Settings.\n"
    "Window edges now follow the selected opacity without a transparent gap.\n"
    "Full master change log available offline on Windows and Linux.\n"
    "Startup and on-demand system/GPU inventory with bundled MIT-licensed lfreist/hwinfo and native OS fallbacks.\n"
    "Responsive page scrolling and settings categories in wrapping tab rows.\n"
    "Shared window appearance and artwork glass background in full-screen preview.\n"
    "Beta 3 completion: whole-disc CTDB v3 verify/RS repair, Windows SPTD & Linux SG_IO C2 pointers, non-concealing direct CD playback, shared MusicBrainz rate limiting, loop/shuffle/clear-queue controls, and live Appearance/Metadata/Diagnostics migration.";

inline constexpr const char *kStudioAboutAiDisclosure =
    "7ZLAF Studio was developed with assistance from AI development and research tools "
    "(including code review, debugging, documentation, testing ideas, and UI concepts); "
    "final design, implementation, review, testing, and release decisions remained under human control.\n"
    "Confirmed from project records: GitHub Copilot (including Copilot Coding Agent, Copilot Code Review, "
    "and Copilot Autofix), Cursor Agent, and Gemini 4 Carbon.\n"
    "Manually declared: Gemini 4 Hydrogen, Gemini 4 Neon, Gemini 4 Carbon (also confirmed in project records), and GrokBot.\n"
    "Usage may have varied over the project lifetime, and model availability, names, and versions may change. "
    "AI assistance does not imply ownership, endorsement, sponsorship, certification, partnership, or affiliation with any AI provider.";

struct ToggleSpec {
    const char *category;
    const char *key;
    const char *label;
    bool default_val;
    const char *tooltip;
};

inline constexpr std::array<ToggleSpec, 31> kStudioLegacyToggles = {{
    {"Appearance", "aero_theme_var", "Windows 7 theme (Win7)", true,
     "Use glossy Windows 7 Aero gradients on bars and panels; uncheck for flat modern chrome."},
    {"Appearance", "aero_art_bg_var", "Artwork background (Art BG)", true,
     "Composite blurred album artwork into page and full-screen glass backgrounds."},
    {"Appearance", "aero_fx_var", "Aero FX", true,
     "Enable simulated glass blur, edge refraction and light shafts on page backgrounds."},
    {"Playback", "exclusive_var",
#ifdef _WIN32
     "Bit-perfect output (WASAPI exclusive)",
#else
     "Bit-perfect output (direct ALSA hardware)",
#endif
     false,
     "Requires a selected exclusive device; bypasses volume and EQ. No shared fallback."},
    {"Playback", "autoload_sibling_folder_var", "Folder queue", true,
     "When opening a single audio file into an empty queue or via CLI, also queue sibling audio files from its folder."},
    {"Playback", "eq_on_var", "10-band equalizer", true,
     "10-band software equalizer (bypassed during exclusive bit-perfect or direct CD DSP-bypass playback)."},
    {"Playback", "cd_auto_load_var", "Automatically load inserted CDs into player queue (never auto-play)", true,
     "Automatically load inserted audio CDs into the player queue in stopped state (never auto-plays). Turning this off leaves CD ripper disc detection and online metadata lookup active."},
    {"Playback", "cd_bitperfect_var", "Direct CD DSP bypass (bypass volume & EQ)", true,
     "Bypass software volume and EQ for direct CD playback. Hardware bit-perfect output also requires exclusive WASAPI or direct ALSA."},
    {"CD ripper", "cd_use_c2_var", "C2 error pointers (Windows SPTD / Linux SG_IO)", false,
     "Probe optical drive C2 error pointers via Windows SCSI pass-through or Linux SG_IO; fail rather than silently downgrading if unsupported."},
    {"CD ripper", "cd_ctdb_var", "CTDB whole-disc verify and Reed-Solomon repair (online)", false,
     "Stage all disc audio tracks, query CUETools DB (db.cue.tools) over HTTPS to verify CRCs, and attempt GF(2^16) RS repair before publishing WAV or .7ZLAF tracks. Certificate failures stop verification."},
    {"CD ripper", "cd_embed_art_var", "Embed album art in ripped tracks", true,
     "Embed available artwork in ripped WAV or .7ZLAF tracks without changing audio."},
    {"CD ripper", "cd_savelog_var", "Save rip_log.txt", true,
     "Save a new log after all selected tracks succeed; existing logs are never overwritten."},
    {"CD ripper", "cd_eject_done_var", "Auto-eject after successful rip", false,
     "Eject only after all tracks and the requested log are saved."},
    {"CD ripper", "cd_autoload_var", "Load ripped tracks in player", true,
     "Add newly completed tracks to the player queue without starting playback."},
    {"Conversion", "embed_art_var", "Embed album art in .7ZLAF container (single track)", true,
     "Copy available artwork into converted files."},
    {"Conversion", "sidecar_cover_art_var", "Save external .7ZART cover art file next to encoded tracks", false,
     "Write cover.7zart beside outputs, set art_file metadata, and omit embedded 7ZART bytes when enabled."},
    {"Batch converter", "batch_embed_art_var", "Embed album art", true,
     "Copy available artwork into converted files."},
    {"Batch converter", "batch_sidecar_cover_art_var", "Save external .7ZART cover art file next to encoded tracks", false,
     "Write cover.7zart beside batch outputs with SHA dedupe across albums."},
    {"CD ripper", "cd_sidecar_cover_art_var", "Save external .7ZART cover art file next to ripped tracks", false,
     "Write cover.7zart into the album output folder and omit embedded art when enabled."},
    {"Batch converter", "batch_online_missing_var", "Auto-lookup missing tags/art", false,
     "Send track title and artist to iTunes to fill missing tags or artwork; requires a unique exact match."},
    {"Batch converter", "batch_autoload_var", "Load converted tracks in player", true,
     "Add newly completed tracks to the player queue without starting playback."},
    {"Batch converter", "batch_override_tags_var", "Force-override artist/album/year tags", false,
     "Apply nonempty artist, album and year fields from the batch page."},
    {"Metadata", "apply_tags_var", "Apply metadata tags", true,
     "Apply metadata tag edits when saving a verified v5 copy."},
    {"Metadata", "apply_art_var", "Apply album art", true,
     "Apply album art changes when saving a verified v5 copy."},
    {"Diagnostics", "terminal_player_all", "Player terminal: all tabs", false,
     "Pin live Player status and error events to the cross-tab diagnostics bar."},
    {"Diagnostics", "terminal_cd_all", "CD ripper terminal: all tabs", false,
     "Pin live CD ripper and direct CD events to the cross-tab diagnostics bar."},
    {"Diagnostics", "terminal_batch_all", "Batch terminal: all tabs", false,
     "Pin live Batch converter events to the cross-tab diagnostics bar."},
    {"Diagnostics", "terminal_encoder_all", "Encoder terminal: all tabs", false,
     "Pin live Single-track encoder and Metadata events to the cross-tab diagnostics bar."},
    {"Diagnostics", "terminal_changelog_all", "Change-log terminal: all tabs", true,
     "Pin Change-log viewer events to the cross-tab diagnostics bar."},
    {"Diagnostics", "verbose_logging_var", "Verbose logging", false,
     "Show full subsystem telemetry in the Diagnostics terminal (container headers, encode timings, audio negotiation)."},
    {"Diagnostics", "export_logs_var", "Auto-export logs", false,
     "Continuously append session diagnostics under applicationDirPath/ZLAF Logs (falls back if install is read-only)."}
}};

struct RgbaImageBuffer {
    std::vector<uint8_t> pixels; /* RGBA8888 unpremultiplied row-major (width * height * 4) */
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    uint64_t cache_id = 0;

    bool empty() const noexcept { return width == 0 || height == 0 || pixels.empty(); }
};

struct EncoderBackendSpec {
    std::string id;
    std::string label;
    std::string short_label;
    std::string description;
    bool supports_profile_selection = false;
};

struct CdTrackEntry {
    int track_number = 1;
    int32_t start_lba = 0;
    int32_t sectors = 0;
    double duration_sec = 0.0;
    std::string title;
};

struct CdDiscToc {
    std::string device;
    int32_t audio_leadout_lba = 0;
    int32_t raw_leadout_lba = 0;
    std::string musicbrainz_disc_id;
    std::string cddb_disc_id;
    std::string ctdb_toc;
    std::vector<CdTrackEntry> tracks;

    std::string signature() const;
};

struct OnlineMetadataCandidate {
    std::string source;
    std::string title;
    std::string artist;
    std::string album;
    std::string year;
    std::string genre;
    std::string release_id; /* provider-specific id (Discogs release id) for detail fetches */
    std::vector<std::string> art_urls;
    std::vector<uint8_t> art_bytes;
    std::vector<CdTrackEntry> tracks;
    double score = 0.0;
    int32_t duration_ms = -1;
    int32_t track_number = 0;
    std::string release_status;
    std::string release_primary_type;
};

struct OnlineMetadataSearchHints {
    std::string title;
    std::string artist;
    std::string album;
    int track_number = 0;
    int32_t duration_ms = -1;
};

struct TrackMetadataInfo {
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t sample_width = 0;
    uint16_t bits_per_sample = 0;
    uint64_t num_frames = 0;
    double duration_sec = 0.0;
    std::string mode_label;
    std::string encoder_generation;
    std::string encoder_backend;
    std::string encoder_mode;
    std::string container_version;
    uint32_t container_version_num = 0;
    std::map<std::string, std::string> tags;
    std::vector<uint8_t> art_bytes;
    std::string art_source;
    std::string art_codec;
    std::string art_provenance;
    uint64_t raw_pcm_bytes = 0;
    uint64_t file_total_bytes = 0;
    uint64_t compressed_audio_bytes = 0;
    uint64_t metadata_art_bytes = 0;
    uint64_t art_stored_bytes = 0;
    uint64_t art_orig_bytes = 0;
    double effective_kbps = 0.0;
    double compression_ratio_pct = 0.0;
    std::string source_path;

    std::string tag_value(std::string_view key) const {
        for (const auto &[k, v] : tags) {
            if (k.size() != key.size()) continue;
            bool match = true;
            for (size_t i = 0; i < k.size(); ++i) {
                unsigned char a = static_cast<unsigned char>(k[i]);
                unsigned char b = static_cast<unsigned char>(key[i]);
                if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b - 'A' + 'a');
                if (a != b) {
                    match = false;
                    break;
                }
            }
            if (match) return v;
        }
        return {};
    }
};

struct QueueItem {
    bool is_cd_track = false;
    bool is_album_track = false;
    bool unresolved = false;
    UnresolvedReason unresolved_reason = UnresolvedReason::None;
    std::string unresolved_detail;

    std::string file_path;
    std::shared_ptr<const ContainerHandle> album_container;
    uint32_t album_track_vec_index = 0;
    uint64_t start_sample = 0;
    uint64_t end_sample = 0;
    std::string art_id;
    std::optional<double> replaygain_track_db;
    std::optional<double> replaygain_track_peak;
    std::optional<double> replaygain_album_db;
    std::optional<double> replaygain_album_peak;

    std::string cd_device;
    std::string disc_signature;
    int track_number = 0;
    int32_t start_lba = 0;
    int32_t sectors = 0;
    double duration_sec = 0.0;
    std::string title;
    std::string artist;
    std::string album;
    std::string year;
    std::vector<uint8_t> art_bytes;

    std::string identity() const;
    std::string playlist_uri() const;
    std::string display_name() const;
    std::string tooltip_text() const;
};

class AudioQueue {
public:
    std::vector<QueueItem> items;

    int add_files(const std::vector<std::string> &paths);
    int add_folder(const std::string &folder_path, bool recursive = false);

    bool has_cd_tracks(const std::string &device) const;
    std::vector<QueueItem> sync_cd_disc_tracks(
        const CdDiscToc &toc,
        const OnlineMetadataCandidate *meta,
        const std::vector<uint8_t> &artwork,
        bool only_if_present = false
    );
    bool remove_cd_tracks(const std::string &device);

    void remove_rows(std::vector<int> rows);
    bool reorder_row(int from_index, int to_index);
    void clear() { items.clear(); }
    int index_of_identity(const std::string &id) const;

    /** Live in-place metadata/artwork editor refresh across all virtual tracks of a container. */
    int hot_swap_container_handle(
        std::string_view canonical_or_raw_path,
        std::shared_ptr<const ContainerHandle> new_handle
    );

    /**
     * Batch-restore every unresolved virtual track (or standalone track) belonging to the
     * moved album container at `row_index` in one pass. Returns count of restored rows.
     */
    int relink_unresolved_container(
        int row_index,
        std::string_view new_file_path,
        std::string *error_out = nullptr
    );

    /** Save mixed-mode queue to `.zlafpl` (JSON) or `.m3u8` (`#EXTZLAF:` + `#EXTINF:`). */
    bool save_playlist(
        std::string_view playlist_path,
        std::string_view playlist_name = {},
        std::string *error_out = nullptr
    ) const;

    /**
     * Load mixed-mode `.zlafpl` or `.m3u8` playlist with per-load ContainerHandle cache
     * and 3-tier missing-file recovery (`relative_uri` -> `absolute_uri` -> lazy `search_roots`).
     */
    bool load_playlist(
        std::string_view playlist_path,
        const std::vector<std::string> &search_roots = {},
        bool append = false,
        std::string *error_out = nullptr
    );
};

struct AudioEndpointChoice {
    std::string key;
    std::string name;
    std::string host_api;
    bool supports_exclusive = false;
    bool is_default = false;
    uint32_t default_sample_rate = 48000;
    uint16_t max_channels = 2;
};

struct CancellationToken {
    std::atomic<int> flag{0};
    volatile int c_flag = 0;

    void cancel() noexcept {
        c_flag = 1;
        flag.store(1, std::memory_order_relaxed);
    }
    bool is_cancelled() const noexcept {
        return flag.load(std::memory_order_relaxed) != 0 || c_flag != 0;
    }
};

enum class MetaProvenance : int {
    Empty = 0,
    FilenameHeuristic = 1,
    FolderArtHeuristic = 2,
    EmbeddedTags = 3,
    OnlineLookup = 4,
    UserEdited = 5
};

struct HydratedField {
    std::string value;
    MetaProvenance rank = MetaProvenance::Empty;
};

struct HydratedArtwork {
    std::vector<uint8_t> bytes;
    std::string source;
    MetaProvenance rank = MetaProvenance::Empty;
};

struct HydratedTrackMeta {
    HydratedField title;
    HydratedField artist;
    HydratedField album;
    HydratedField year;
    HydratedArtwork art;
    uint64_t generation_id = 0;
};

struct EncoderLogEntry {
    zlaf_encode_phase_t phase = ZLAF_PHASE_PROBE;
    float progress_01 = 0.0f;
    std::string message;
    std::string detail;
};

/** UTF-8 std::filesystem::path conversion helpers across Windows UTF-16 and POSIX UTF-8. */
std::filesystem::path u8_to_path(std::string_view utf8);
std::string path_to_u8(const std::filesystem::path &p);
std::string path_to_native_u8(const std::filesystem::path &p);

} // namespace zlaf::studio
