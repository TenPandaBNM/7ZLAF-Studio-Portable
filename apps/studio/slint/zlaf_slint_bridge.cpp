#include "slint/zlaf_slint_bridge.hpp"

#include "logic/studio_json.hpp"
#include "logic/studio_track_readout.hpp"
#include "platform/linux_platform_bridge.hpp"
#include "platform/win_platform_bridge.hpp"

#include <slint.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <sstream>

namespace zlaf::slint_bridge {

namespace {

bool env_flag_enabled(const char *name) {
    const char *v = std::getenv(name);
    if (v == nullptr || v[0] == '\0') {
        return false;
    }
    return !(v[0] == '0' && v[1] == '\0');
}

}  // namespace

bool input_trace_enabled() noexcept {
    static const bool enabled = env_flag_enabled("ZLAF_TRACE_INPUT");
    return enabled;
}

void input_trace(std::string_view event, std::string_view detail) {
    if (!input_trace_enabled()) {
        return;
    }
    static std::mutex mu;
    std::lock_guard<std::mutex> lock(mu);
    if (detail.empty()) {
        std::fprintf(stderr, "[ZLAF_TRACE_INPUT] %.*s\n",
                     static_cast<int>(event.size()), event.data());
    } else {
        std::fprintf(stderr, "[ZLAF_TRACE_INPUT] %.*s %.*s\n",
                     static_cast<int>(event.size()), event.data(),
                     static_cast<int>(detail.size()), detail.data());
    }
    std::fflush(stderr);
}

TapGuard::TapGuard(std::chrono::milliseconds window) noexcept
    : window_(window) {}

bool TapGuard::accept_tap(std::chrono::steady_clock::time_point now) noexcept {
    if (have_last_ && (now - last_) < window_) {
        input_trace("tap-guard-reject", "within-window");
        return false;
    }
    have_last_ = true;
    last_ = now;
    input_trace("tap-guard-accept");
    return true;
}

void TapGuard::reset() noexcept {
    have_last_ = false;
    last_ = {};
}

bool PointerCaptureSession::begin(PointerKind kind, int finger_id) noexcept {
    if (active_ || kind == PointerKind::None) {
        input_trace("capture-begin-reject");
        return false;
    }
    active_ = true;
    kind_ = kind;
    finger_id_ = (kind == PointerKind::Touch) ? finger_id : 0;
    input_trace("capture-begin", kind == PointerKind::Touch ? "touch" :
                                 kind == PointerKind::Pen ? "pen" : "mouse");
    return true;
}

bool PointerCaptureSession::move() noexcept {
    if (!active_) {
        input_trace("capture-move-reject");
        return false;
    }
    input_trace("capture-move");
    return true;
}

bool PointerCaptureSession::end(PointerKind kind, int finger_id) noexcept {
    if (!active_ || kind != kind_) {
        input_trace("capture-end-reject");
        return false;
    }
    if (kind_ == PointerKind::Touch && finger_id != finger_id_) {
        input_trace("capture-end-reject", "finger-mismatch");
        return false;
    }
    active_ = false;
    kind_ = PointerKind::None;
    finger_id_ = 0;
    input_trace("capture-end");
    return true;
}

bool PointerCaptureSession::cancel() noexcept {
    if (!active_) {
        input_trace("capture-cancel-idle");
        return false;
    }
    active_ = false;
    kind_ = PointerKind::None;
    finger_id_ = 0;
    input_trace("capture-cancel");
    return true;
}

namespace {

int normalize_ui_scale_percent(int percent) {
    if (percent <= 0) return 0;
    static constexpr int kSteps[] = {100, 125, 150, 175, 200};
    int best = 100;
    int best_dist = std::abs(percent - 100);
    for (int step : kSteps) {
        const int d = std::abs(percent - step);
        if (d < best_dist) {
            best = step;
            best_dist = d;
        }
    }
    return best;
}

std::string_view normalize_color_theme(std::string_view theme) {
    if (theme == "light" || theme == "extra-dark" || theme == "extra-light") {
        return theme;
    }
    return "dark";
}

std::filesystem::path current_process_executable_hint() {
#if defined(__linux__) && !defined(__ANDROID__)
    std::error_code ec;
    const auto self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && !self.empty()) {
        return self;
    }
#endif
    const auto dir = zlaf::studio::platform::get_win32_executable_dir();
#ifdef _WIN32
    return dir / "7ZLAF-Studio.exe";
#else
    return dir / "7zlaf-studio";
#endif
}

}  // namespace

ShellModel::ShellModel(std::filesystem::path json_path, bool allow_ambient_migration)
    : store(std::move(json_path), allow_ambient_migration)
    , settings_path(store.file_path()) {
    store.reload();
    if (store.migrated_from_qt6()) {
        status = "Migrated QSettings → settings.json";
    }
}

void ShellModel::set_last_page(int page_index) {
    store.set_int("ui/slint_last_page", page_index);
    store.save();
}

int ShellModel::last_page() const {
    return store.get_int("ui/slint_last_page", 0);
}

int ShellModel::ui_scale_percent() const {
    return normalize_ui_scale_percent(store.get_int("appearance/ui_scale_percent", 0));
}

void ShellModel::set_ui_scale_percent(int percent) {
    store.set_int("appearance/ui_scale_percent", normalize_ui_scale_percent(percent));
    store.save();
}

std::string ShellModel::color_theme() const {
    return std::string(normalize_color_theme(store.get_string("appearance/theme", "dark")));
}

void ShellModel::set_color_theme(std::string_view theme) {
    store.set_string("appearance/theme", std::string(normalize_color_theme(theme)));
    store.save();
}

void AppearanceSettings::clamp() noexcept {
    window_opacity_percent = std::clamp(window_opacity_percent, 40, 100);
    shaft_intensity_percent = std::clamp(shaft_intensity_percent, 0, 100);
    background_blur_px = std::clamp(background_blur_px, 0, 24);
    edge_refraction_percent = std::clamp(edge_refraction_percent, 0, 100);
    glass_intensity_percent = std::clamp(glass_intensity_percent, 20, 95);
}

AppearanceSettings ShellModel::appearance() const {
    AppearanceSettings a;
    a.mica = store.get_bool("appearance/mica", a.mica);
    a.transparent_window = store.get_bool("glass/enabled", a.transparent_window);
    a.window_opacity_percent = store.get_int("glass/opacity", a.window_opacity_percent);
    a.light_shafts = store.get_bool("glass/shafts", a.light_shafts);
    a.shaft_intensity_percent = store.get_int("glass/shaft_strength", a.shaft_intensity_percent);
    a.album_art_background =
        store.get_bool("appearance/blurred_album_art_background", a.album_art_background);
    a.background_blur_px = store.get_int("glass/blur", a.background_blur_px);
    a.edge_refraction_percent = store.get_int("glass/edges", a.edge_refraction_percent);
    a.aero_glass = store.get_bool("appearance/aero_glass", a.aero_glass);
    a.glass_intensity_percent = store.get_int("appearance/aero_glass_intensity", a.glass_intensity_percent);
    a.visualizer_art_colors =
        store.get_bool("appearance/visualizer_art_colors", a.visualizer_art_colors);
    a.overlay_visualizer =
        store.get_bool("appearance/fullscreen_mini_visualizer", a.overlay_visualizer);
    a.mini_auto_hide_controls =
        store.get_bool("appearance/mini_player_auto_hide_controls", a.mini_auto_hide_controls);
    a.clamp();
    return a;
}

void ShellModel::set_appearance(AppearanceSettings a) {
    a.clamp();
    store.set_bool("appearance/mica", a.mica);
    store.set_bool("glass/enabled", a.transparent_window);
    store.set_int("glass/opacity", a.window_opacity_percent);
    store.set_bool("glass/shafts", a.light_shafts);
    store.set_int("glass/shaft_strength", a.shaft_intensity_percent);
    store.set_bool("appearance/blurred_album_art_background", a.album_art_background);
    store.set_int("glass/blur", a.background_blur_px);
    store.set_int("glass/edges", a.edge_refraction_percent);
    store.set_bool("appearance/aero_glass", a.aero_glass);
    store.set_int("appearance/aero_glass_intensity", a.glass_intensity_percent);
    store.set_bool("appearance/visualizer_art_colors", a.visualizer_art_colors);
    store.set_bool("appearance/fullscreen_mini_visualizer", a.overlay_visualizer);
    store.set_bool("appearance/mini_player_auto_hide_controls", a.mini_auto_hide_controls);
    store.save();
}

DiagnosticsSettings ShellModel::diagnostics() const {
    DiagnosticsSettings d;
    d.verbose = store.get_bool("placeholders/verbose_logging_var", d.verbose);
    d.auto_export = store.get_bool("placeholders/export_logs_var", d.auto_export);
    return d;
}

void ShellModel::set_diagnostics(const DiagnosticsSettings &d) {
    store.set_bool("placeholders/verbose_logging_var", d.verbose);
    store.set_bool("placeholders/export_logs_var", d.auto_export);
    store.save();
}

bool ShellModel::xdg_installed() const {
    return store.get_bool("setup/xdg_desktop_installed", false);
}

bool ShellModel::show_linux_setup_controls() const {
#if defined(__linux__) && !defined(__ANDROID__)
    return true;
#else
    return false;
#endif
}

bool ShellModel::should_show_first_run(bool force) const {
    return zlaf::studio::should_show_linux_initial_setup(
        const_cast<zlaf::studio::SettingsStore &>(store),
        force,
        false
    );
}

bool ShellModel::complete_setup(bool install_xdg, const std::filesystem::path &xdg_override) {
    store.set_bool("setup/initial_setup_completed", true);

    bool ok = true;
    if (install_xdg) {
        const auto xdg_home = xdg_override.empty()
                                  ? zlaf::studio::platform::resolve_linux_xdg_data_home()
                                  : xdg_override;
        const auto hint = current_process_executable_hint();
        const bool installed = zlaf::studio::platform::install_user_xdg_integration(
            xdg_home,
            zlaf::studio::path_to_u8(hint)
        );
        if (installed) {
            store.set_bool("setup/xdg_desktop_installed", true);
            status = "XDG desktop launcher installed";
        } else {
            ok = false;
            status = "XDG install skipped (no verified executable)";
        }
    }
    store.save();
    return ok;
}

std::string path_display(const std::filesystem::path &path) {
    return zlaf::studio::path_to_native_u8(path);
}

void clamp_shell_min_size(int &min_width, int &min_height) {
    min_width = std::max(320, min_width);
    min_height = std::max(240, min_height);
    const auto mons = zlaf::studio::platform::enumerate_win32_monitors();
    if (mons.empty()) {
        return;
    }
    const auto &wa = mons.front();
    if (wa.width > 0) {
        min_width = std::min(min_width, std::max(320, wa.width));
    }
    if (wa.height > 0) {
        min_height = std::min(min_height, std::max(240, wa.height));
    }
}

namespace {

using zlaf::studio::platform::FileDialogFilter;

std::string both_case_globs(std::initializer_list<std::string_view> exts) {
    std::string pattern;
    auto add = [&](std::string glob) {
        if (pattern.find(glob) != std::string::npos) return;
        if (!pattern.empty()) pattern.push_back(';');
        pattern += glob;
    };
    for (std::string_view ext : exts) {
        std::string lower(ext);
        std::string upper(ext);
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) {
            return static_cast<char>(std::toupper(c));
        });
        add("*" + lower);
        add("*" + upper);
    }
    return pattern;
}

FileDialogFilter all_files_filter() {
#ifdef _WIN32
    return {"All files", "*.*"};
#else
    return {"All files", "*"};
#endif
}

std::string parent_dir_of(std::string_view path) {
    const std::string trimmed = zlaf::studio::trim_ascii(path);
    if (trimmed.empty()) return {};
    const auto p = zlaf::studio::u8_to_path(trimmed);
    std::error_code ec;
    if (std::filesystem::is_directory(p, ec)) return trimmed;
    return zlaf::studio::path_to_u8(p.parent_path());
}

}  // namespace

std::vector<FileDialogFilter> audio_open_filters() {
    std::string pattern;
    for (const auto &ext : zlaf::studio::supported_audio_extensions()) {
        const std::string globs = both_case_globs({ext});
        if (!pattern.empty()) pattern.push_back(';');
        pattern += globs;
    }
    const std::string cue_globs = both_case_globs({".cue"});
    if (!pattern.empty()) pattern.push_back(';');
    pattern += cue_globs;
    return {
        FileDialogFilter{"Audio & CUE files", pattern},
        FileDialogFilter{"CUE sheets", cue_globs},
        all_files_filter(),
    };
}

std::vector<FileDialogFilter> image_open_filters() {
    return {
        FileDialogFilter{"Images", both_case_globs({".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp"})},
        all_files_filter(),
    };
}

std::vector<FileDialogFilter> zlaf_file_filters() {
    return {FileDialogFilter{"7ZLAF files", both_case_globs({".7zlaf"})}};
}

std::vector<FileDialogFilter> cue_file_filters() {
    return {
        FileDialogFilter{"CUE sheets", both_case_globs({".cue"})},
        all_files_filter(),
    };
}

std::vector<FileDialogFilter> playlist_open_filters() {
    return {
        FileDialogFilter{"Playlists (.zlafpl, .m3u8)", both_case_globs({".zlafpl", ".m3u8", ".m3u"})},
        FileDialogFilter{"7ZLAF JSON playlist (.zlafpl)", both_case_globs({".zlafpl"})},
        FileDialogFilter{"M3U8 playlist (.m3u8)", both_case_globs({".m3u8", ".m3u"})},
        all_files_filter(),
    };
}

std::vector<FileDialogFilter> playlist_save_filters() {
    return {
        FileDialogFilter{"7ZLAF JSON playlist (.zlafpl)", both_case_globs({".zlafpl"})},
        FileDialogFilter{"Extended M3U8 playlist (.m3u8)", both_case_globs({".m3u8"})},
    };
}

bool file_dialogs_run_on_worker() noexcept {
#ifdef _WIN32
    return false;
#else
    return true;
#endif
}

bool native_file_dialog_available() noexcept {
#ifdef _WIN32
    return true;
#else
    return zlaf::studio::platform::has_native_linux_file_dialog();
#endif
}

std::string file_dialog_unavailable_hint() {
    return "No file chooser found. Install xdg-desktop-portal (with a GTK/KDE backend), zenity "
           "or kdialog, or type a path into the field.";
}

std::vector<std::string> pick_open_paths(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_dir,
    const std::vector<FileDialogFilter> &filters,
    bool allow_multiple
) {
#ifdef _WIN32
    return zlaf::studio::platform::pick_open_files_win32(owner_hwnd, title, initial_dir, filters, allow_multiple);
#else
    (void)owner_hwnd;
    return zlaf::studio::platform::pick_open_files_linux(title, parent_dir_of(initial_dir), filters, allow_multiple);
#endif
}

std::string pick_folder_path(void *owner_hwnd, std::string_view title, std::string_view initial_dir) {
#ifdef _WIN32
    return zlaf::studio::platform::pick_folder_win32(owner_hwnd, title, initial_dir);
#else
    (void)owner_hwnd;
    return zlaf::studio::platform::pick_folder_linux(title, initial_dir);
#endif
}

std::string pick_save_path(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_path,
    std::string_view default_ext,
    const std::vector<FileDialogFilter> &filters
) {
#ifdef _WIN32
    return zlaf::studio::platform::pick_save_file_win32(owner_hwnd, title, initial_path, default_ext, filters);
#else
    (void)owner_hwnd;
    const std::string trimmed = zlaf::studio::trim_ascii(initial_path);
    std::string dir = parent_dir_of(trimmed);
    std::string name;
    if (!trimmed.empty() && dir != trimmed) {
        name = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(trimmed).filename());
    }
    std::string picked = zlaf::studio::platform::pick_save_file_linux(title, dir, name, filters);
    if (!picked.empty() && !default_ext.empty() &&
        zlaf::studio::u8_to_path(picked).extension().empty()) {
        picked += "." + std::string(default_ext);
    }
    return picked;
#endif
}

std::vector<std::string> pick_audio_files(void *owner_hwnd) {
    return pick_open_paths(owner_hwnd, "Add audio files", {}, audio_open_filters(), true);
}

std::string pick_audio_folder(void *owner_hwnd) {
    return pick_folder_path(owner_hwnd, "Add audio folder", {});
}

std::vector<std::string> queue_display_labels(const zlaf::studio::AudioQueue &queue) {
    std::vector<std::string> labels;
    labels.reserve(queue.items.size());
    for (const auto &item : queue.items) {
        labels.push_back(item.display_name());
    }
    return labels;
}

std::string loop_mode_label(std::string_view mode) {
    if (mode == "all") {
        return "Loop: All";
    }
    if (mode == "one") {
        return "Loop: One";
    }
    return "Loop: Off";
}

void clear_levels_into(std::array<int, VisualiserBridge::kBandCount> &bands, float &l, float &r) noexcept {
    bands.fill(0);
    l = 0.0f;
    r = 0.0f;
}

VisualiserBridge::VisualiserBridge(zlaf::studio::PlayerController &player) noexcept
    : player_(player) {}

void VisualiserBridge::set_visualizer_wanted(bool wanted) noexcept {
    wanted_ = wanted;
    player_.set_spectrum_visualizer_wanted(wanted);
    if (!wanted) {
        clear_levels();
    }
}

bool VisualiserBridge::tick(bool album_mode) {
    last_album_mode_ = album_mode;
    player_.poll_playback_tick();

    if (!wanted_ || !is_active()) {
        const bool had_signal =
            rms_l_ > 0.0f || rms_r_ > 0.0f ||
            std::any_of(bands_.begin(), bands_.end(), [](int v) { return v != 0; });
        if (had_signal) {
            clear_levels();
            return true;
        }
        return false;
    }

    if (!player_.sample_spectrum_frame()) {
        return false;
    }

    const auto frame = player_.spectrum_snapshot().read();
    bands_ = frame.bands;
    rms_l_ = frame.rms_l;
    rms_r_ = frame.rms_r;
    return true;
}

uint64_t VisualiserBridge::audible_frame_position() const noexcept {
    return player_.get_audible_frame_position();
}

double VisualiserBridge::audible_position_seconds(bool album_mode) const noexcept {
    const auto snap = player_.audible_position_snapshot();
    return album_mode ? snap.album_seconds : snap.track_seconds;
}

double VisualiserBridge::audible_position_seconds() const noexcept {
    return audible_position_seconds(last_album_mode_);
}

double VisualiserBridge::written_position_seconds() const noexcept {
    return player_.position_seconds();
}

bool VisualiserBridge::is_active() const noexcept {
    return player_.is_playing() && !player_.is_paused() && player_.has_loaded_track();
}

void VisualiserBridge::clear_levels() noexcept {
    clear_levels_into(bands_, rms_l_, rms_r_);
}

void SlintUiDispatcher::post(std::move_only_function<void()> task) {
    if (!task) {
        return;
    }
    auto shared = std::make_shared<std::move_only_function<void()>>(std::move(task));
    slint::invoke_from_event_loop([shared]() {
        if (*shared) {
            (*shared)();
        }
    });
}

std::string_view online_metadata_provider_id(int provider_index) noexcept {
    switch (provider_index) {
    case 1: return "itunes";
    case 2: return "discogs";
    default: return "musicbrainz";
    }
}

std::string seed_online_search_query(
    std::string_view artist,
    std::string_view album,
    std::string_view title
) {
    std::string query;
    const auto add = [&](std::string_view part) {
        const std::string trimmed = zlaf::studio::trim_ascii(part);
        if (trimmed.empty()) {
            return;
        }
        if (!query.empty()) {
            query.push_back(' ');
        }
        query += trimmed;
    };
    add(artist);
    add(album);
    add(title);
    return query;
}

OnlineTagFields tags_from_online_candidate(const zlaf::studio::OnlineMetadataCandidate &candidate) {
    OnlineTagFields fields;
    fields.title = zlaf::studio::trim_ascii(candidate.title);
    fields.artist = zlaf::studio::trim_ascii(candidate.artist);
    fields.album = zlaf::studio::trim_ascii(candidate.album);
    fields.year = zlaf::studio::trim_ascii(candidate.year);
    fields.source = zlaf::studio::trim_ascii(candidate.source);
    if (fields.source.empty()) {
        fields.source = "online";
    }
    fields.has_artwork = !candidate.art_bytes.empty() || !candidate.art_urls.empty();
    return fields;
}

std::string discogs_release_url(const zlaf::studio::OnlineMetadataCandidate &candidate) {
    if (candidate.source != "Discogs") {
        return {};
    }
    const std::string id = zlaf::studio::trim_ascii(candidate.release_id);
    if (id.empty() || id.size() > 12 ||
        !std::all_of(id.begin(), id.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return {};
    }
    return "https://www.discogs.com/release/" + id;
}

std::string format_online_candidate_label(const zlaf::studio::OnlineMetadataCandidate &candidate) {
    const OnlineTagFields fields = tags_from_online_candidate(candidate);
    std::string label = "[";
    label += (fields.source == "online" && zlaf::studio::trim_ascii(candidate.source).empty())
                 ? "Online"
                 : fields.source;
    label += "]";
    if (!fields.artist.empty()) {
        label.push_back(' ');
        label += fields.artist;
    }
    if (!fields.title.empty()) {
        label += " - ";
        label += fields.title;
    }
    if (!fields.album.empty()) {
        label += " (";
        label += fields.album;
        if (!fields.year.empty()) {
            label += ", ";
            label += fields.year;
        }
        label += ")";
    } else if (!fields.year.empty()) {
        label += " (";
        label += fields.year;
        label += ")";
    }
    const std::string genre = zlaf::studio::trim_ascii(candidate.genre);
    if (!genre.empty()) {
        label += " · ";
        label += genre;
    }
    return label;
}

}  // namespace zlaf::slint_bridge
