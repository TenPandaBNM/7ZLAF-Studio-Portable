#pragma once

#include "logic/studio_json.hpp"
#include "logic/studio_types.hpp"

#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::studio {

struct WindowGeometry {
    int x = 100;
    int y = 80;
    int width = 1200;
    int height = 800;
    bool maximized = false;
    bool valid = false;
};

struct MonitorWorkArea {
    int x = 0;
    int y = 0;
    int width = 1920;
    int height = 1080;
};

/**
 * Clamp restored window geometry onto visible monitor work areas (multi-monitor safe).
 * Defaults match the Slint shell minimum at 100% UI scale (860x620); callers
 * restoring geometry at a higher UI scale must pass the scaled minimum
 * (860/620 * scale) so a saved small window cannot force clipped content (#55).
 * The result is still capped to the monitor work area.
 */
WindowGeometry clamp_window_geometry(
    const WindowGeometry &saved,
    const std::vector<MonitorWorkArea> &monitors,
    int min_width = 860,
    int min_height = 620
);

class SettingsStore {
public:
    /**
     * Construct a SettingsStore backed by an explicit JSON file path.
     * If `allow_ambient_migration` is true and `json_path` does not yet exist on disk,
     * runs one-shot lossless QSettings migration (HKCU\Software\7ZLAF Studio\Qt Preview on Windows,
     * ~/.config/7ZLAF Studio/Qt Preview.conf on Linux).
     */
    explicit SettingsStore(
        std::filesystem::path json_path,
        bool allow_ambient_migration = false
    );

    /** Resolve default production settings.json path (portable_settings.json if present alongside exe). */
    static std::filesystem::path resolve_default_settings_path(const std::filesystem::path &exe_dir = {});

    const std::filesystem::path &file_path() const noexcept { return path_; }
    bool is_isolated() const noexcept { return !allow_ambient_; }
    bool migrated_from_qt6() const noexcept;

    bool reload();
    bool save();

    bool contains(std::string_view key) const;
    std::vector<std::string> all_keys() const;
    bool has_any_user_keys() const;

    std::string get_string(std::string_view key, std::string_view fallback = {}) const;
    bool get_bool(std::string_view key, bool fallback = false) const;
    int get_int(std::string_view key, int fallback = 0) const;

    void set_string(std::string_view key, std::string_view value);
    void set_bool(std::string_view key, bool value);
    void set_int(std::string_view key, int value);
    void remove(std::string_view key);
    void clear();

    /** Reset preferences while preserving setup/default_output_dir, setup/initial_setup_completed, setup/xdg_desktop_installed. */
    void reset_preserving_setup_keys();

    WindowGeometry get_window_geometry() const;
    void set_window_geometry(const WindowGeometry &geom);

    /** ReplayGain 2.0 mode ("off" | "auto" | "track" | "album") & -0.3 dBFS true-peak limiter persistence. */
    std::string get_replaygain_mode(std::string_view fallback = "off") const;
    void set_replaygain_mode(std::string_view mode);
    bool get_true_peak_limiter(bool fallback = true) const;
    void set_true_peak_limiter(bool enabled);

    /** Developer options & experimental 7ZLAF v7 chunked-encoder/decoder settings. */
    bool get_developer_enabled() const;
    void set_developer_enabled(bool enabled);
    bool get_v7_encoders_enabled() const;
    void set_v7_encoders_enabled(bool enabled);
    int get_v7_chunk_ms() const;
    void set_v7_chunk_ms(int chunk_ms);
    int get_v7_decode_workers() const;
    void set_v7_decode_workers(int workers);
    void reset_developer_options();

    /** Explicit lossless QSettings INI importer (Organization="7ZLAF Studio", App="Qt Preview"). */
    bool import_from_qsettings_ini(const std::filesystem::path &ini_path);

#ifdef _WIN32
    /** Explicit lossless QSettings Windows Registry importer (default: HKCU\Software\7ZLAF Studio\Qt Preview). */
    bool import_from_qsettings_registry(std::wstring_view subkey = L"Software\\7ZLAF Studio\\Qt Preview");
#endif

private:
    bool load_from_disk_unlocked();
    bool save_to_disk_unlocked();
    void apply_qt_raw_key_value_unlocked(const std::string &key, const std::string &raw_val);

    std::filesystem::path path_;
    bool allow_ambient_ = false;
    mutable std::mutex mutex_;
    JsonObject values_;
    bool migrated_from_qt6_ = false;
};

bool is_valid_absolute_output_path(std::string_view raw);
std::string normalize_replaygain_mode(std::string_view raw);
int normalize_v7_chunk_ms(int raw_ms);
int normalize_v7_decode_workers(int raw_workers);
std::string default_music_folder();
bool has_configured_default_output_folder(const SettingsStore *store = nullptr);
std::string default_output_folder(const SettingsStore *store = nullptr);

/** Seed unset settings keys from Windows MSI installer choices without overwriting pre-existing user preferences. */
bool apply_windows_installer_defaults(
    SettingsStore &store,
    const std::map<std::string, std::string> &installer_values
);

/** Live Windows HKCU\Software\TenPandaBNM\7ZLAFStudio overload (no-op on non-Windows or isolated stores). */
bool apply_windows_installer_defaults(SettingsStore &store);

/**
 * Determine whether the Linux first-run setup dialog should be presented.
 * On upgrade (store already has saved keys), silently marks setup/initial_setup_completed=true and returns false.
 */
bool should_show_linux_initial_setup(
    SettingsStore &store,
    bool force_show = false,
    bool simulate_linux_platform = false
);

} // namespace zlaf::studio
