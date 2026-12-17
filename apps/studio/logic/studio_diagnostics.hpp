#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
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

    void set_verbose(bool verbose) noexcept { verbose_.store(verbose); }
    bool verbose() const noexcept { return verbose_.load(); }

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
    void append(std::string line);

    mutable std::mutex mutex_;
    std::deque<std::string> lines_;
    std::atomic<bool> verbose_{false};
    std::atomic<uint64_t> revision_{0};
};

} // namespace zlaf::studio
