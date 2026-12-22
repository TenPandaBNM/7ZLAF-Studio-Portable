#include "logic/studio_diagnostics.hpp"
#include "logic/studio_types.hpp"

#include <cstdio>
#include <ctime>
#include <fstream>

namespace zlaf::studio {

namespace {

std::tm local_tm(std::time_t t) {
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

bool ascii_iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

bool try_probe_logs_dir(const std::filesystem::path &dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) return false;
    const auto probe = dir / ".zlaf_write_probe";
    {
        std::ofstream ofs(probe, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write("ok", 2);
        ofs.flush();
        if (!ofs) return false;
    }
    std::filesystem::remove(probe, ec);
    return true;
}

std::string daily_log_filename(const std::tm &tm) {
    char name[64]{};
    std::snprintf(name, sizeof(name), "zlaf_studio_%04d-%02d-%02d.log",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    return name;
}

std::string session_header_line(const std::tm &tm) {
    char stamp[32]{};
    std::snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    return std::string("=== 7ZLAF Studio ") + kStudioVersion + " Session " + stamp + " ===\n";
}

} // namespace

std::filesystem::path SessionDiagnosticsBuffer::resolve_auto_export_logs_dir(
    const std::filesystem::path &exe_dir,
    const std::filesystem::path &fallback_app_dir,
    bool *used_fallback
) {
    if (!exe_dir.empty()) {
        const auto primary = exe_dir / "ZLAF Logs";
        if (try_probe_logs_dir(primary)) {
            if (used_fallback) *used_fallback = false;
            return primary;
        }
    }
    const auto fallback = fallback_app_dir / "ZLAF Logs";
    std::error_code ec;
    std::filesystem::create_directories(fallback, ec);
    if (used_fallback) *used_fallback = true;
    return fallback;
}

bool SessionDiagnosticsBuffer::set_auto_export(
    bool enabled,
    const std::filesystem::path &exe_dir,
    const std::filesystem::path &fallback_app_dir,
    std::filesystem::path *active_log_file_out,
    bool *used_fallback_out
) {
    if (!enabled) {
        std::lock_guard<std::mutex> lk(mutex_);
        auto_export_enabled_.store(false);
        auto_export_path_.clear();
        if (active_log_file_out) active_log_file_out->clear();
        if (used_fallback_out) *used_fallback_out = false;
        return true;
    }

    bool used_fallback = false;
    const auto logs_dir = resolve_auto_export_logs_dir(exe_dir, fallback_app_dir, &used_fallback);
    const std::tm tm = local_tm(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
    const auto target_path = logs_dir / daily_log_filename(tm);

    std::lock_guard<std::mutex> lk(mutex_);
    if (auto_export_enabled_.load() && auto_export_path_ == target_path) {
        if (active_log_file_out) *active_log_file_out = target_path;
        if (used_fallback_out) *used_fallback_out = used_fallback;
        return true;
    }

    std::error_code ec;
    std::filesystem::create_directories(logs_dir, ec);
    std::ofstream out(target_path, std::ios::binary | std::ios::app);
    if (!out) {
        auto_export_enabled_.store(false);
        auto_export_path_.clear();
        if (active_log_file_out) active_log_file_out->clear();
        if (used_fallback_out) *used_fallback_out = used_fallback;
        return false;
    }

    const std::string header = session_header_line(tm);
    out.write(header.data(), static_cast<std::streamsize>(header.size()));
    for (const auto &entry : entries_) {
        if (entry.seq > flushed_seq_) {
            out.write(entry.formatted_line.data(), static_cast<std::streamsize>(entry.formatted_line.size()));
            out.put('\n');
        }
    }
    out.flush();
    if (!out) {
        auto_export_enabled_.store(false);
        auto_export_path_.clear();
        if (active_log_file_out) active_log_file_out->clear();
        if (used_fallback_out) *used_fallback_out = used_fallback;
        return false;
    }

    flushed_seq_ = next_seq_;
    auto_export_path_ = target_path;
    auto_export_enabled_.store(true);
    if (active_log_file_out) *active_log_file_out = target_path;
    if (used_fallback_out) *used_fallback_out = used_fallback;
    return true;
}

std::filesystem::path SessionDiagnosticsBuffer::auto_export_path() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return auto_export_path_;
}

void SessionDiagnosticsBuffer::set_listener(Listener listener) {
    std::lock_guard<std::mutex> lk(mutex_);
    listener_ = std::move(listener);
}

std::string_view SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem(std::string_view subsystem) noexcept {
    if (ascii_iequals(subsystem, "cd")) {
        return "terminal_cd_all";
    }
    if (ascii_iequals(subsystem, "batch")) {
        return "terminal_batch_all";
    }
    if (ascii_iequals(subsystem, "encoder") ||
        ascii_iequals(subsystem, "metadata") ||
        ascii_iequals(subsystem, "album")) {
        return "terminal_encoder_all";
    }
    if (ascii_iequals(subsystem, "changelog")) {
        return "terminal_changelog_all";
    }
    return "terminal_player_all";
}

std::string SessionDiagnosticsBuffer::latest_line_for_enabled_terminals(
    const std::function<bool(std::string_view toggle_key)> &is_enabled
) const {
    if (!is_enabled) return {};
    std::lock_guard<std::mutex> lk(mutex_);
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
        if (is_enabled(terminal_toggle_key_for_subsystem(it->subsystem))) {
            return it->formatted_line;
        }
    }
    return {};
}

std::string SessionDiagnosticsBuffer::format_line(
    std::chrono::system_clock::time_point when,
    std::string_view subsystem,
    std::string_view detail
) {
    const auto secs = std::chrono::system_clock::to_time_t(when);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(when.time_since_epoch()).count() % 1000;
    const std::tm tm = local_tm(secs);
    char stamp[32]{};
    std::snprintf(stamp, sizeof(stamp), "[%02d:%02d:%02d.%03d] ", tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms));
    std::string line(stamp);
    line += '[';
    for (char c : subsystem) {
        line.push_back((c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c);
    }
    line += "] ";
    for (char c : detail) {
        line.push_back((c == '\n' || c == '\r') ? ' ' : c);
    }
    return line;
}

std::string SessionDiagnosticsBuffer::default_export_name(std::chrono::system_clock::time_point when) {
    const std::tm tm = local_tm(std::chrono::system_clock::to_time_t(when));
    char name[64]{};
    std::snprintf(name, sizeof(name), "7ZLAF-diagnostics-%04d%02d%02d-%02d%02d%02d.log",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return name;
}

void SessionDiagnosticsBuffer::append(std::string_view subsystem, std::string line) {
    Listener listener_copy;
    std::string subsystem_copy(subsystem);
    std::string line_copy = line;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        const uint64_t seq = ++next_seq_;
        entries_.push_back(Entry{seq, subsystem_copy, std::move(line)});
        while (entries_.size() > kMaxLines) {
            entries_.pop_front();
        }
        if (auto_export_enabled_.load() && !auto_export_path_.empty()) {
            std::ofstream out(auto_export_path_, std::ios::binary | std::ios::app);
            if (out) {
                out.write(line_copy.data(), static_cast<std::streamsize>(line_copy.size()));
                out.put('\n');
                out.flush();
                if (out) {
                    flushed_seq_ = seq;
                }
            }
        }
        listener_copy = listener_;
    }
    revision_.fetch_add(1);
    if (listener_copy) {
        listener_copy(subsystem_copy, line_copy);
    }
}

void SessionDiagnosticsBuffer::log(std::string_view subsystem, std::string_view detail) {
    append(subsystem, format_line(std::chrono::system_clock::now(), subsystem, detail));
}

void SessionDiagnosticsBuffer::log_verbose(std::string_view subsystem, std::string_view detail) {
    if (!verbose_.load()) return;
    append(subsystem, format_line(std::chrono::system_clock::now(), subsystem, detail));
}

void SessionDiagnosticsBuffer::clear() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        entries_.clear();
        flushed_seq_ = next_seq_;
    }
    revision_.fetch_add(1);
}

size_t SessionDiagnosticsBuffer::size() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return entries_.size();
}

std::string SessionDiagnosticsBuffer::text(size_t max_lines) const {
    std::lock_guard<std::mutex> lk(mutex_);
    const size_t start = (max_lines == 0 || max_lines >= entries_.size()) ? 0 : entries_.size() - max_lines;
    std::string out;
    for (size_t i = start; i < entries_.size(); ++i) {
        if (!out.empty()) out.push_back('\n');
        out += entries_[i].formatted_line;
    }
    return out;
}

bool SessionDiagnosticsBuffer::export_to(const std::filesystem::path &path, std::string &err) const {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = "Cannot write " + path_to_u8(path);
        return false;
    }
    const std::string header = std::string("7ZLAF Studio ") + kStudioVersion + " session diagnostics (" +
                               (verbose_.load() ? "verbose" : "standard") + ")\n";
    const std::string body = text();
    out.write(header.data(), static_cast<std::streamsize>(header.size()));
    out.write(body.data(), static_cast<std::streamsize>(body.size()));
    out.put('\n');
    out.flush();
    if (!out) {
        err = "Write failed for " + path_to_u8(path);
        return false;
    }
    return true;
}

} // namespace zlaf::studio
