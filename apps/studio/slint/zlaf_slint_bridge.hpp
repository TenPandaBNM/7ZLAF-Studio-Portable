#pragma once

#include "logic/studio_dispatcher.hpp"
#include "logic/studio_player.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_types.hpp"
#include "platform/win_platform_bridge.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::slint_bridge {

/** Optional hardware repro log when env ZLAF_TRACE_INPUT=1 (stderr). */
bool input_trace_enabled() noexcept;
void input_trace(std::string_view event, std::string_view detail = {});

/**
 * Suppress Play/Pause double-fire from touch→mouse synthesis or bounce.
 * Accepts the first tap; rejects another within `window` (default 280 ms).
 */
class TapGuard {
public:
    explicit TapGuard(std::chrono::milliseconds window = std::chrono::milliseconds(280)) noexcept;

    /** Returns true if this tap should fire the action. */
    bool accept_tap(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) noexcept;

    void reset() noexcept;
    std::chrono::milliseconds window() const noexcept { return window_; }

private:
    std::chrono::milliseconds window_;
    std::chrono::steady_clock::time_point last_{};
    bool have_last_ = false;
};

/** Pointer kind for capture-session tracing (mouse / touch / pen). */
enum class PointerKind : std::uint8_t { None = 0, Mouse, Touch, Pen };

/**
 * Models slider/button pointer capture begin → move → end/cancel so self-tests
 * can verify release without a physical touchscreen (#52).
 */
class PointerCaptureSession {
public:
    bool active() const noexcept { return active_; }
    PointerKind kind() const noexcept { return kind_; }
    int finger_id() const noexcept { return finger_id_; }

    /** Begin capture. Fails if already active. finger_id ignored unless Touch. */
    bool begin(PointerKind kind, int finger_id = 0) noexcept;
    /** Move while captured. Fails if inactive. */
    bool move() noexcept;
    /** End matching capture. Fails if inactive or kind/finger mismatch for Touch. */
    bool end(PointerKind kind, int finger_id = 0) noexcept;
    /** Cancel any active capture (finger leave / PointerEventKind.cancel). */
    bool cancel() noexcept;

private:
    bool active_ = false;
    PointerKind kind_ = PointerKind::None;
    int finger_id_ = 0;
};

/**
 * Settings > Appearance. Keys stay on the rc1/Qt names (appearance/mica, glass/...) so
 * existing settings.json files carry over; aero_glass is the Vista/7 DWM glass chrome.
 */
struct AppearanceSettings {
    bool mica = true;
    bool transparent_window = false;   /* glass/enabled: whole-window alpha */
    int window_opacity_percent = 94;   /* glass/opacity, [40, 100] */
    bool light_shafts = true;          /* glass/shafts */
    int shaft_intensity_percent = 55;  /* glass/shaft_strength, [0, 100] */
    bool album_art_background = true;  /* appearance/blurred_album_art_background */
    int background_blur_px = 8;        /* glass/blur, [0, 24] */
    int edge_refraction_percent = 60;  /* glass/edges, [0, 100] */
    bool aero_glass = true;            /* appearance/aero_glass */
    int glass_intensity_percent = 62;  /* appearance/aero_glass_intensity, [20, 95] */
    bool visualizer_art_colors = true;     /* appearance/visualizer_art_colors */
    bool overlay_visualizer = false;       /* appearance/fullscreen_mini_visualizer */
    bool mini_auto_hide_controls = false;  /* appearance/mini_player_auto_hide_controls */

    void clamp() noexcept;
};

/** Settings > Diagnostics (Qt placeholders/... keys so both frontends agree). */
struct DiagnosticsSettings {
    bool verbose = false;      /* placeholders/verbose_logging_var */
    bool auto_export = false;  /* placeholders/export_logs_var */
};

/** Resolve settings.json and surface status for the Slint shell (Phase 0/1). */
struct ShellModel {
    zlaf::studio::SettingsStore store;
    std::string version{zlaf::studio::kStudioVersion};
    std::string status{"Ready"};
    std::filesystem::path settings_path;

    explicit ShellModel(std::filesystem::path json_path, bool allow_ambient_migration = false);

    void set_last_page(int page_index);
    int last_page() const;

    /** 0 = Auto; otherwise 100–200. Persisted as appearance/ui_scale_percent. */
    int ui_scale_percent() const;
    void set_ui_scale_percent(int percent);

    /** "dark" or "light" — Phase 4 (#49); persisted as appearance/theme. */
    std::string color_theme() const;
    void set_color_theme(std::string_view theme);

    AppearanceSettings appearance() const;
    void set_appearance(AppearanceSettings settings);

    DiagnosticsSettings diagnostics() const;
    void set_diagnostics(const DiagnosticsSettings &settings);

    bool xdg_installed() const;
    bool show_linux_setup_controls() const;
    bool should_show_first_run(bool force = false) const;

    /**
     * Complete first-run / Settings XDG apply. When `install_xdg` is true, resolves a
     * verified executable ($APPIMAGE → hint → /proc/self/exe) via linux_platform_bridge
     * and only stamps setup/xdg_desktop_installed on success.
     */
    bool complete_setup(bool install_xdg, const std::filesystem::path &xdg_override = {});
};

std::string path_display(const std::filesystem::path &path);

/** Clamp preferred min window size to the primary monitor work area when known. */
void clamp_shell_min_size(int &min_width, int &min_height);

/**
 * Supported audio globs. Each extension is listed lower- and upper-case because GTK and
 * Qt file filters on Linux are case-sensitive.
 */
std::vector<zlaf::studio::platform::FileDialogFilter> audio_open_filters();
std::vector<zlaf::studio::platform::FileDialogFilter> image_open_filters();
std::vector<zlaf::studio::platform::FileDialogFilter> zlaf_file_filters();
std::vector<zlaf::studio::platform::FileDialogFilter> cue_file_filters();
std::vector<zlaf::studio::platform::FileDialogFilter> playlist_open_filters();
std::vector<zlaf::studio::platform::FileDialogFilter> playlist_save_filters();

/**
 * Win32 COM dialogs are modal on the UI thread and pump messages themselves. Linux
 * helper processes block, so callers run them on a worker and post the result back.
 */
bool file_dialogs_run_on_worker() noexcept;

/** True when a native picker exists (Win32 always; Linux needs zenity/kdialog/yad/qarma). */
bool native_file_dialog_available() noexcept;

/** Shown instead of a silent no-op when no picker helper is installed. */
std::string file_dialog_unavailable_hint();

/** Cross-platform pickers (Win32 COM or Linux helper). Empty on cancel. */
std::vector<std::string> pick_open_paths(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_dir,
    const std::vector<zlaf::studio::platform::FileDialogFilter> &filters,
    bool allow_multiple
);
std::string pick_folder_path(void *owner_hwnd, std::string_view title, std::string_view initial_dir);
std::string pick_save_path(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_path,
    std::string_view default_ext,
    const std::vector<zlaf::studio::platform::FileDialogFilter> &filters
);

/** Multi-select open dialog for supported audio extensions. */
std::vector<std::string> pick_audio_files(void *owner_hwnd = nullptr);

/** Folder picker for Add folder. */
std::string pick_audio_folder(void *owner_hwnd = nullptr);

/** Build queue row labels from AudioQueue items (display_name). */
std::vector<std::string> queue_display_labels(const zlaf::studio::AudioQueue &queue);

/** Human loop-mode label for transport UI ("Loop: Off|All|One"). */
std::string loop_mode_label(std::string_view mode);

/**
 * Slint visualiser bind (#54): drives spectrum/waveform from PlayerController's
 * audible cursor (`get_audible_frame_position` / `sample_spectrum_frame`), never
 * from the written `played_frames_` feeder cursor. Seek/pause/EOF semantics stay
 * inside the player API.
 */
class VisualiserBridge {
public:
    static constexpr int kBandCount = 15;

    explicit VisualiserBridge(zlaf::studio::PlayerController &player) noexcept;

    zlaf::studio::PlayerController &player() noexcept { return player_; }
    const zlaf::studio::PlayerController &player() const noexcept { return player_; }

    /** Enable FFT sampling only while the Player page (or FS) wants a live visualiser. */
    void set_visualizer_wanted(bool wanted) noexcept;

    /**
     * UI-thread tick (~16 ms): poll transport EOF, sample spectrum at the audible
     * playhead, and refresh band/RMS caches. Returns true if spectrum bands changed.
     */
    bool tick(bool album_mode = false);

    /** Source-rate frames at the audible (device-compensated) playhead — not written cursor. */
    uint64_t audible_frame_position() const noexcept;

    /**
     * Audible playhead in seconds locked to the transport scrubber in both Track and Album
     * modes (subtracts active track stream offset on gapless v6 playback; never clamps album
     * cumulative time to Track 1's duration).
     */
    double audible_position_seconds(bool album_mode) const noexcept;
    double audible_position_seconds() const noexcept;

    /** Written/feeder cursor seconds — transport seek UI; do not use for spectrum/waveform. */
    double written_position_seconds() const noexcept;

    const std::array<int, kBandCount> &spectrum_bands() const noexcept { return bands_; }
    float waveform_rms_l() const noexcept { return rms_l_; }
    float waveform_rms_r() const noexcept { return rms_r_; }

    bool is_active() const noexcept;

private:
    zlaf::studio::PlayerController &player_;
    std::array<int, kBandCount> bands_{};
    float rms_l_ = 0.0f;
    float rms_r_ = 0.0f;
    bool wanted_ = false;
    bool last_album_mode_ = false;

    void clear_levels() noexcept;
};

/** Post player callbacks onto the Slint UI event loop. */
struct SlintUiDispatcher final : zlaf::studio::UiDispatcher {
    void post(std::move_only_function<void()> task) override;
};

/** Tag fields copied from one online catalogue hit. Empty strings are left unchanged on apply. */
struct OnlineTagFields {
    std::string title;
    std::string artist;
    std::string album;
    std::string year;
    std::string source;
    bool has_artwork = false;
};

/** 0 "musicbrainz" (default, TLS-pinned), 1 "itunes", 2 "discogs" (needs a Settings token). */
std::string_view online_metadata_provider_id(int provider_index) noexcept;

/** Artist, album, then title, skipping blanks. Used to pre-fill the search box. */
std::string seed_online_search_query(
    std::string_view artist,
    std::string_view album,
    std::string_view title
);

OnlineTagFields tags_from_online_candidate(const zlaf::studio::OnlineMetadataCandidate &candidate);

/** One result row: `[Source] Artist - Title (Album, Year)`. */
std::string format_online_candidate_label(const zlaf::studio::OnlineMetadataCandidate &candidate);

/** Discogs API Terms attribution, shown in About and Settings. */
inline constexpr std::string_view kDiscogsNonAffiliationNotice =
    "This application uses Discogs' API but is not affiliated with, sponsored or endorsed by Discogs. "
    "'Discogs' is a trademark of Zink Media, LLC.";

/** `https://www.discogs.com/release/<id>` for a Discogs candidate with a numeric release id, else "". */
std::string discogs_release_url(const zlaf::studio::OnlineMetadataCandidate &candidate);

}  // namespace zlaf::slint_bridge
