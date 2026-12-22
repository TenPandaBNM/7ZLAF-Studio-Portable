#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>

namespace zlaf::studio {

/**
 * Thread-safe session log behind Settings > Diagnostics. Lines are formatted as
 * `[HH:MM:SS.mmm] [SUBSYSTEM] detail` and kept in a bounded ring. Verbose lines are
 * dropped unless verbose logging is on; normal lines are always kept.
 */
class SessionDiagnosticsBuffer {
public:
    static constexpr size_t kMaxLines = 2000;

    using Listener = std::function<void(std::string_view subsystem, std::string_view formatted_line)>;

    void set_verbose(bool verbose) noexcept { verbose_.store(verbose); }
    bool verbose() const noexcept { return verbose_.load(); }

    void set_listener(Listener listener);

    /**
     * Resolves the auto-export directory: probes `exe_dir / "ZLAF Logs"` for write access
     * (creating directories and writing/removing `.zlaf_write_probe`); falls back to
     * `fallback_app_dir / "ZLAF Logs"` when `exe_dir` is empty or not writable.
     */
    static std::filesystem::path resolve_auto_export_logs_dir(
        const std::filesystem::path &exe_dir,
        const std::filesystem::path &fallback_app_dir,
        bool *used_fallback = nullptr
    );

    /**
     * Enables or disables continuous session log appending to
     * `<logs_dir>/zlaf_studio_YYYY-MM-DD.log`. Enabling mid-session writes a session header
     * followed by any buffered session lines not yet flushed.
     */
    bool set_auto_export(
        bool enabled,
        const std::filesystem::path &exe_dir,
        const std::filesystem::path &fallback_app_dir,
        std::filesystem::path *active_log_file_out = nullptr,
        bool *used_fallback_out = nullptr
    );

    bool auto_export_enabled() const noexcept { return auto_export_enabled_.load(); }
    std::filesystem::path auto_export_path() const;

    /** Maps a diagnostics subsystem name (case-insensitive) to its `terminal_*_all` toggle key. */
    static std::string_view terminal_toggle_key_for_subsystem(std::string_view subsystem) noexcept;

    /** Returns the newest buffered formatted line whose `terminal_*_all` toggle is enabled, or "". */
    std::string latest_line_for_enabled_terminals(
        const std::function<bool(std::string_view toggle_key)> &is_enabled
    ) const;

    void log(std::string_view subsystem, std::string_view detail);
    void log_verbose(std::string_view subsystem, std::string_view detail);
    void clear();

    size_t size() const;
    /** Bumps on every append/clear so UI timers can skip unchanged refreshes. */
    uint64_t revision() const noexcept { return revision_.load(); }

    /** Newest `max_lines` lines joined with '\n' (all lines when 0). */
    std::string text(size_t max_lines = 0) const;

    /** Writes the full log (with a header) to `path`. Returns false and sets `err` on failure. */
    bool export_to(const std::filesystem::path &path, std::string &err) const;

    static std::string format_line(
        std::chrono::system_clock::time_point when,
        std::string_view subsystem,
        std::string_view detail
    );

    /** `7ZLAF-diagnostics-YYYYMMDD-HHMMSS.log` for the given time. */
    static std::string default_export_name(std::chrono::system_clock::time_point when);

private:
    struct Entry {
        uint64_t seq = 0;
        std::string subsystem;
        std::string formatted_line;
    };

    void append(std::string_view subsystem, std::string line);

    mutable std::mutex mutex_;
    std::deque<Entry> entries_;
    uint64_t next_seq_ = 0;
    uint64_t flushed_seq_ = 0;
    Listener listener_;
    std::filesystem::path auto_export_path_;
    std::atomic<bool> auto_export_enabled_{false};
    std::atomic<bool> verbose_{false};
    std::atomic<uint64_t> revision_{0};
};

} // namespace zlaf::studio
