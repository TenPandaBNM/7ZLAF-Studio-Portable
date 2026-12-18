#pragma once

#include <QString>
#include <array>

namespace zlaf::qt {

inline constexpr const char *kPreviewVersion = "0.0.6.1-beta9";

inline constexpr const char *kPreviewChanges =
    "0.0.6.1-beta9: Bit-perfect WASAPI/ALSA output routing, Full Screen blurred album-art backdrop, dual-hue visualizer & Mini Player enhancements — clamps and retries WASAPI Exclusive DMA periods (<= 40 ms) to resolve high-rate DAC init failures, adds Audio output device selector, Refresh audio devices, Verify bit-perfect capability, live output status, and EQ/volume DSP-bypass UI in Settings > Playback with legacy audio/exclusive migration and AudioDevicePoller wiring while preserving strict zero-fallback routing, connects Full Screen to the shared 512 px soft_blur_backdrop() pipeline (0–24 px, 80 ms debounced) while preserving foreground cover art and dynamic tinting when background blur is off, adds album-art 24-bin dual-hue SpectrumVisualiser re-colouring and optional Full Screen / Mini Player live visualizer overlays, adds Mini Player auto-hide play controls and an always-on wrapped dynamic top vignette, and synchronizes identity (MSI ProductVersion 0.6.17).\n"
    "0.0.6.1-beta8: Inner-workspace blurred album-art background & CD ripper/detection fixes — confines soft-focus 512 px album-art wash (stride-safe 3-pass separable box blur with alpha-weighted fill) and palette-bound scrim strictly to the inner workspace behind frosted cards while keeping outer header/tabs/sidebar/transport chrome clean, wires Blurred album art background toggle and Simulated background blur (0–24 px, 80 ms debounced) with independent dynamic colour retheming, fixes CD ripper 11+-track table overflow with a clipped inner ScrollView and non-clipping two-row checkboxes, restores passive background DiscMonitor optical CD insertion/removal detection and default-enabled automatic online disc lookup with live queue/player metadata & artwork sync, ships elevated Windows 7ZLAF-Studio-Uninstall.exe and Linux 7ZLAF-Studio-Uninstall.sh cleanup utilities, Discogs API attribution disclosures, and synchronized identity (MSI ProductVersion 0.6.16).\n"
    "0.0.6.1-beta7: Slint functional regressions fixed — Linux Add audio files / Add folder / Browse... pickers (zenity, kdialog, yad/qarma with case-insensitive filters), live Windows Mica + Aero alpha and Linux composited window transparency with edge refraction, wired Look up disc online, batch missing-metadata lookup and page-aware Manual online search apply, Settings > Diagnostics session log viewer with verbose logging and export, live encoder telemetry on Single/Batch, and synchronized identity (MSI ProductVersion 0.6.15).\n"
    "0.0.6.1-beta6: Slint parity finish — Studio UI parity with Qt/rc1 pages (player, queue, Settings, About, changelog), transport/queue wired to studio logic, CD/conversion/metadata controls connected to lib7zlaf APIs, and synchronized app/lib7zlaf/benchmark/MusicBrainz/Windows PE identity (MSI ProductVersion 0.6.14).\n"
    "0.0.6.1-beta5: Audit remediation & hardware hardening: bounded LZMA2/7ZART decode, Linux ALSA S24_LE LSB alignment, UTF-8 metadata similarity, offline Flatpak xz v5.8.5 staging, MSI unplugged-drive resilience + VC++ 14.44+ check, and Android Player 0.0.0.5-a universal hardware-aware progressive .7ZLAF decode, disk-streamed Hi-Res playback with pause/resume parking, unified Settings/About/Changelog menu, and Android 8+ to 16+ Dark/Light design schemes with live preview cards (MSI ProductVersion 0.6.13).\n"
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
    "Beta 3 completion: whole-disc CTDB v3 verify/RS repair, Windows SPTD && Linux SG_IO C2 pointers, non-concealing direct CD playback, shared MusicBrainz rate limiting, loop/shuffle/clear-queue controls, and live Appearance/Metadata/Diagnostics migration.";

inline constexpr const char *kAboutAiDisclosure =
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

inline constexpr std::array<ToggleSpec, 31> kLegacyToggles = {{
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
    {"Playback", "cd_bitperfect_var", "Direct CD DSP bypass (bypass volume && EQ)", true,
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

inline constexpr const char *kStyleLight = R"QSS(
QMainWindow, QWidget { color: #1d3445; font-family: 'Segoe UI'; font-size: 13px; }
QMainWindow, QWidget#previewContent { background: #8eb6ce; }
QDialog#appearanceDialog, QWidget#settingsContent, QScrollArea#settingsScroll { background: #f3faff; }
QDialog#aboutDialog, QScrollArea#aboutScroll, QLabel#aboutChanges, QScrollArea#aboutLicenseScroll, QLabel#aboutLicenses, QDialog#licensesDialog, QTextBrowser#licenseText { background: #f3faff; }
QDialog#changelogDialog, QDialog#miniPlayer, QDialog#fullScreenPlayer, QMessageBox, QTextBrowser#fullChangelog, QTextBrowser#systemInfoReport { background: #f3faff; }
QToolTip { color: #1d3445; background: #f3faff; border: 1px solid #729db4; padding: 5px; }
QCheckBox { spacing: 6px; }
QCheckBox:focus { color: #0067a3; }
QCheckBox:disabled { color: #657b87; }
QLabel#fullChangelogLink { color: #0067a3; }
QTabWidget::pane { border: 1px solid #91b4c7; background: #f3faff; }
QTabBar::tab { color: #1d3445; background: #dceefa; padding: 7px 10px; border: 1px solid #91b4c7; }
QTabBar::tab:selected { background: #f3faff; border-bottom-color: #f3faff; }
QTabBar::tab:focus { border-color: #287ba6; }
QToolButton#settingsTab { color: #1d3445; background: #dceefa; padding: 7px 10px; border: 1px solid #91b4c7; border-radius: 0; }
QToolButton#settingsTab:checked { background: #f3faff; border-bottom-color: #f3faff; }
QToolButton#settingsTab:focus { border: 1px solid #287ba6; }
QComboBox { color: #1d3445; background: #ffffff; border: 1px solid #8dabbc; border-radius: 2px; padding: 4px 6px; }
QComboBox:hover, QComboBox:focus { border: 1px solid #3c96c4; background: #f4fcff; }
QComboBox QAbstractItemView { color: #1d3445; background: #ffffff; selection-background-color: #b2ddf1; selection-color: #173f58; }
QFrame#header { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f7fdff, stop:0.46 #d0e9f5, stop:0.49 #b9dbe9, stop:0.5 #a3cbe0, stop:1 #d6ecf6); border: 1px solid #729db4; border-top: 1px solid #f7fdff; }
QFrame#transport { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #eefaff, stop:0.45 #c6e4f3, stop:0.49 #add3e6, stop:0.5 #8fbcd5, stop:1 #cfe7f3); border: 1px solid #749eb4; border-top: 1px solid #ffffff; }
QLabel#brand { font-size: 18px; font-weight: bold; color: #173c55; }
QLabel#notice { color: #31566a; }
QWidget#sidebar { background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #e7f2f8, stop:1 #d4e8f3); border-right: 1px solid #9bbdce; }
QListWidget { background: transparent; border: 0; outline: 0; padding: 5px; }
QListWidget::item { min-height: 32px; padding-left: 10px; border: 1px solid transparent; border-radius: 3px; }
QListWidget::item:hover { background: #d9eef9; border: 1px solid #add0e2; }
QListWidget::item:selected { color: #173f58; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #eefaff, stop:0.48 #ccebf9, stop:0.5 #b2ddf1, stop:1 #d6effa); border: 1px solid #91bbd0; }
QLabel#previewNote { background: #e5f2f9; border-left: 3px solid #3286b3; padding: 10px; color: #304f61; }
QStackedWidget { background: #dceefa; }
QFrame#panel { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #f5fbfe, stop:0.5 #edf7fc, stop:1 #f7fcff); border: 1px solid #aecbdd; border-top: 1px solid #ffffff; border-radius: 3px; }
QFrame#stage { background: qradialgradient(cx:0.6,cy:0.5,radius:0.8, stop:0 #08768d, stop:0.6 #073753, stop:1 #050c16); border: 1px solid #477995; }
QFrame#stage QLabel { color: #f4fbff; }
QLabel#title { font-size: 21px; font-weight: 600; color: #193d56; }
QLabel#subtitle { color: #50697a; }
QPushButton { min-height: 23px; padding: 3px 12px; border: 1px solid #8296a3; border-radius: 3px; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #f4f6f7, stop:0.5 #e3e9ed, stop:1 #f1f5f7); }
QPushButton:hover, QPushButton:focus { border: 1px solid #3d9bce; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f6fdff, stop:0.48 #dbf4ff, stop:0.5 #b4e3f8, stop:1 #dcf4ff); }
QPushButton:pressed { border: 1px solid #287ba6; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #b5dceb, stop:0.48 #8fc9e3, stop:0.5 #67b4d7, stop:1 #b9e8f7); }
QPushButton:disabled { color: #657b87; border: 1px solid #bccbd3; background: #e8eef1; }
QPushButton#mediaControl { min-height: 34px; padding: 0; border: 1px solid #709fb9; border-radius: 18px; color: #245c7a; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f5fcff, stop:0.48 #cceaf7, stop:0.5 #9bcbe2, stop:1 #d9eff9); }
QPushButton#mediaControl:disabled { color: #698899; border-color: #a4bfcd; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #edf7fb, stop:0.48 #d1e6ef, stop:0.5 #bfd8e3, stop:1 #dcecf2); }
QPushButton#play { min-height: 40px; padding: 0; border: 2px solid #d5f1ff; border-radius: 22px; background: qradialgradient(cx:0.5,cy:0.15,radius:0.9, stop:0 #ddf8ff, stop:0.35 #61bce9, stop:0.55 #0763ae, stop:1 #32b9ea); color: white; font-size: 19px; }
QPushButton#play:disabled { color: #daeaf2; border-color: #c1d9e5; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #b8dce9, stop:0.48 #8ebed3, stop:0.5 #6b9eb6, stop:1 #9ac6d8); }
QLineEdit, QSpinBox, QPlainTextEdit { padding: 5px; background: #ffffff; border: 1px solid #8da7b7; border-top: 1px solid #708c9d; border-radius: 1px; }
QLineEdit:focus, QSpinBox:focus, QPlainTextEdit:focus { border: 1px solid #3896c4; }
QTableWidget { background: #ffffff; alternate-background-color: #f2f8fb; border: 1px solid #a4bdcc; gridline-color: #d9e7ee; selection-background-color: #c4e6f6; selection-color: #193d56; }
QHeaderView::section { padding: 6px; color: #35566a; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #f3f8fb, stop:0.5 #e4eff5, stop:1 #d5e7f0); border: 1px solid #b7cfdd; }
QFrame#toolbar { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f4fbff, stop:0.48 #e1f1f9, stop:0.5 #d2e8f4, stop:1 #e3f2f9); border-left: 1px solid #91b4c7; border-right: 1px solid #91b4c7; border-bottom: 1px solid #a7c7d7; }
QToolButton { color: #1d425a; padding: 5px 10px; border: 1px solid transparent; border-radius: 3px; }
QToolButton:hover, QToolButton:focus { border: 1px solid #81b6d2; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #e4f6fd, stop:0.5 #c4e8f8, stop:1 #e5f7fd); }
QToolButton:checked, QToolButton:pressed { border: 1px solid #6aa9cb; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #d1eefb, stop:0.5 #a5dbf1, stop:1 #e0f6fd); }
QToolButton#appearanceSettings { border: 1px solid #9ab8c8; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #e9f5fb, stop:0.5 #cee5f0, stop:1 #e8f4fa); }
QToolButton#appearanceSettings:hover, QToolButton#appearanceSettings:focus { border: 1px solid #609fc2; background: #d1eefb; }
QMenu { color: #1d3445; background: #f3faff; border: 1px solid #87aabd; padding: 3px; }
QMenu::item { padding: 5px 24px; }
QMenu::item:selected { color: #173f58; background: #c4e6f6; border: 1px solid #91bbd0; }
QLabel#sectionTitle { font-weight: bold; color: #193e55; }
QLabel#terminal { color: #edf8ff; background: #08121b; padding: 10px; font-family: Consolas; }
QProgressBar { background: #c5dbe6; border: 1px solid #88aaba; border-radius: 2px; }
QProgressBar::chunk { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #a9e3f7, stop:0.48 #66c1e7, stop:0.5 #3598cb, stop:1 #76c8e9); border-radius: 1px; }
QSlider::groove:horizontal { height: 5px; background: #d4e4eb; border: 1px solid #94b3c2; border-radius: 3px; }
QSlider::sub-page:horizontal { background: #8bc7e4; border: 1px solid #77a9c0; border-radius: 3px; }
QSlider::handle:horizontal { width: 12px; margin: -5px 0; border: 1px solid #7794a3; border-radius: 3px; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #eaf5fa, stop:0.5 #cde5ef, stop:1 #eef9fd); }
QSlider::handle:horizontal:hover, QSlider::handle:horizontal:focus { border: 1px solid #3c9cc9; background: #d0effc; }
QSlider::handle:horizontal:disabled { background: #d2e1e8; border-color: #b2c7d1; }
QScrollArea { border: 0; background: #edf6fb; }
)QSS";

inline constexpr const char *kStyleDark = R"QSS(
QMainWindow, QWidget { color: #e4f0f7; }
QMainWindow, QWidget#previewContent { background: #243f51; }
QDialog#appearanceDialog, QWidget#settingsContent, QScrollArea#settingsScroll { background: #1d303e; }
QDialog#aboutDialog, QScrollArea#aboutScroll, QLabel#aboutChanges, QScrollArea#aboutLicenseScroll, QLabel#aboutLicenses, QDialog#licensesDialog, QTextBrowser#licenseText { background: #1d303e; }
QDialog#changelogDialog, QDialog#miniPlayer, QDialog#fullScreenPlayer, QMessageBox, QTextBrowser#fullChangelog, QTextBrowser#systemInfoReport { background: #1d303e; }
QToolTip { color: #e4f0f7; background: #263d4c; border: 1px solid #91c8e1; }
QCheckBox:focus { color: #8ed7ff; }
QCheckBox:disabled { color: #b6c8d1; }
QMenu { color: #e4f0f7; background: #263d4c; border: 1px solid #668da3; }
QMenu::item:selected { color: #ffffff; background: #356a86; border: 1px solid #83b4cb; }
QLabel#fullChangelogLink { color: #8ed7ff; }
QTabWidget::pane { border-color: #668da3; background: #1d303e; }
QTabBar::tab { color: #e4f0f7; background: #263d4c; border-color: #668da3; }
QTabBar::tab:selected { background: #1d303e; border-bottom-color: #1d303e; }
QTabBar::tab:focus { border-color: #91c8e1; }
QToolButton#settingsTab { color: #e4f0f7; background: #263d4c; border-color: #668da3; }
QToolButton#settingsTab:checked { background: #1d303e; border-bottom-color: #1d303e; }
QToolButton#settingsTab:focus { border-color: #91c8e1; }
QComboBox { color: #e4f0f7; background: #263d4c; border: 1px solid #668da3; }
QComboBox:hover, QComboBox:focus { color: #f4fbff; background: #304c5d; border: 1px solid #91c8e1; }
QComboBox QAbstractItemView { color: #e4f0f7; background: #263d4c; selection-background-color: #356a86; selection-color: white; }
QFrame#header, QFrame#transport { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #41677d, stop:0.48 #2c536b, stop:0.5 #1e4057, stop:1 #294a5e); border: 1px solid #61899e; }
QLabel#brand, QLabel#title, QLabel#sectionTitle { color: #e4f4ff; }
QLabel#notice, QLabel#subtitle { color: #c3d9e7; }
QWidget#sidebar { background: #223b4b; border-right: 1px solid #55788c; }
QListWidget { background: transparent; }
QListWidget::item:hover { background: #385e73; border: 1px solid #7297aa; }
QListWidget::item:selected { color: #ffffff; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #55839b, stop:0.5 #356b88, stop:1 #345e76); border: 1px solid #83b4cb; }
QLabel#previewNote { background: #2b4657; color: #d7e8f3; border-left: 3px solid #76b8df; }
QStackedWidget { background: #203847; }
QFrame#panel { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #385364, stop:0.5 #2b4555, stop:1 #253d4d); border: 1px solid #668b9e; border-radius: 3px; }
QPushButton { color: #edf7fc; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #58788a, stop:0.48 #426477, stop:0.5 #304e60, stop:1 #38596b); border: 1px solid #7898a8; }
QPushButton:hover, QPushButton:focus { color: white; border: 1px solid #9edcf7; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #6793a9, stop:0.48 #4b819c, stop:0.5 #316983, stop:1 #4d849c); }
QPushButton:pressed { color: white; border: 1px solid #a6d9ed; background: #285d78; }
QPushButton:disabled { color: #b6c8d1; background: #304958; border: 1px solid #597586; }
QPushButton#mediaControl:disabled { color: #a8c1cd; border-color: #668899; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #55788a, stop:0.48 #3b5f72, stop:0.5 #304e60, stop:1 #426476); }
QPushButton#play { color: white; }
QPushButton#play:disabled { color: #c0d7e2; border-color: #7da2b5; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #6b94a7, stop:0.48 #50798e, stop:0.5 #395f74, stop:1 #5c8497); }
QLineEdit, QSpinBox, QPlainTextEdit { color: #e6f4fb; background: #1e3442; border: 1px solid #638397; }
QLineEdit:focus, QSpinBox:focus, QPlainTextEdit:focus { border: 1px solid #91c8e1; }
QTableWidget { color: #e7f2f8; background: #233947; alternate-background-color: #2d4858; gridline-color: #4a6879; border: 1px solid #638397; selection-background-color: #386e8c; selection-color: #ffffff; }
QHeaderView::section { color: #e2eff6; background: #355366; border: 1px solid #638397; }
QFrame#toolbar { background: #2b4a5d; border: 1px solid #60879b; }
QToolButton { color: #e4f0f7; }
QToolButton:hover, QToolButton:focus { color: white; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #608ba0, stop:0.48 #486f83, stop:0.5 #315a71, stop:1 #456f85); border: 1px solid #86b4ca; }
QToolButton:checked, QToolButton:pressed { color: white; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #6a9bb2, stop:0.48 #4b819b, stop:0.5 #306985, stop:1 #5289a0); border: 1px solid #9ac7db; }
QToolButton#appearanceSettings { color: #eff8fc; background: #365c72; border: 1px solid #80a9bc; }
QToolButton#appearanceSettings:hover, QToolButton#appearanceSettings:focus { background: #477a95; }
QScrollArea { background: #203847; }
)QSS";

inline constexpr const char *kStyleFlatLight = R"QSS(
QFrame#header, QFrame#transport, QFrame#toolbar { background: #dceefa; border: 1px solid #91b4c7; }
QFrame#panel { background: #f7fcff; border: 1px solid #aecbdd; border-radius: 2px; }
QPushButton { background: #eef6fa; border: 1px solid #8ca4b3; border-radius: 2px; }
QPushButton:hover, QPushButton:focus { background: #d9effa; border: 1px solid #3d9bce; }
)QSS";

inline constexpr const char *kStyleFlatDark = R"QSS(
QFrame#header, QFrame#transport, QFrame#toolbar { background: #233c4c; border: 1px solid #61899e; }
QFrame#panel { background: #263f4f; border: 1px solid #668b9e; border-radius: 2px; }
QPushButton { background: #335264; border: 1px solid #7898a8; border-radius: 2px; }
QPushButton:hover, QPushButton:focus { background: #3f6a82; border: 1px solid #9edcf7; }
)QSS";

inline QString changelog_link_html(bool dark) {
    const char *color = dark ? "#8ed7ff" : "#0067a3";
    return QStringLiteral("<a href=\"changelog\" style=\"color: %1; text-decoration: underline;\">View full change log</a>")
        .arg(QString::fromLatin1(color));
}

} // namespace zlaf::qt
