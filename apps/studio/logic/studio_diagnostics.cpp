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

} // namespace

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

void SessionDiagnosticsBuffer::append(std::string line) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        lines_.push_back(std::move(line));
        while (lines_.size() > kMaxLines) {
            lines_.pop_front();
        }
    }
    revision_.fetch_add(1);
}

void SessionDiagnosticsBuffer::log(std::string_view subsystem, std::string_view detail) {
    append(format_line(std::chrono::system_clock::now(), subsystem, detail));
}

void SessionDiagnosticsBuffer::log_verbose(std::string_view subsystem, std::string_view detail) {
    if (!verbose_.load()) return;
    append(format_line(std::chrono::system_clock::now(), subsystem, detail));
}

void SessionDiagnosticsBuffer::clear() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        lines_.clear();
    }
    revision_.fetch_add(1);
}

size_t SessionDiagnosticsBuffer::size() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return lines_.size();
}

std::string SessionDiagnosticsBuffer::text(size_t max_lines) const {
    std::lock_guard<std::mutex> lk(mutex_);
    const size_t start = (max_lines == 0 || max_lines >= lines_.size()) ? 0 : lines_.size() - max_lines;
    std::string out;
    for (size_t i = start; i < lines_.size(); ++i) {
        if (!out.empty()) out.push_back('\n');
        out += lines_[i];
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
