#include "zlaf/zlaf_core.h"

#include <cctype>
#include <cstring>
#include <string>

namespace {

bool is_windows_reserved_stem(const std::string &stem_upper) {
    static const char *kReserved[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
        "COM\xC2\xB9", "COM\xC2\xB2", "COM\xC2\xB3",
        "LPT\xC2\xB9", "LPT\xC2\xB2", "LPT\xC2\xB3",
        nullptr
    };
    for (const char **p = kReserved; *p; ++p) {
        if (stem_upper == *p) return true;
    }
    return false;
}

std::string to_upper_ascii(std::string s) {
    for (char &c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

bool ends_with_ci(const std::string &s, const char *ext) {
    const size_t n = std::strlen(ext);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
        const unsigned char a = static_cast<unsigned char>(s[s.size() - n + i]);
        const unsigned char b = static_cast<unsigned char>(ext[i]);
        if (std::tolower(a) != std::tolower(b)) return false;
    }
    return true;
}

size_t utf8_truncate_codepoints(const std::string &in, size_t max_chars) {
    size_t i = 0;
    size_t chars = 0;
    while (i < in.size() && chars < max_chars) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        size_t step = 1;
        if ((c & 0x80u) == 0) {
            step = 1;
        } else if ((c & 0xE0u) == 0xC0u) {
            step = 2;
        } else if ((c & 0xF0u) == 0xE0u) {
            step = 3;
        } else if ((c & 0xF8u) == 0xF0u) {
            step = 4;
        } else {
            step = 1;
        }
        if (i + step > in.size()) break;
        i += step;
        ++chars;
    }
    return i;
}

} // namespace

extern "C" {

ZLAF_API int zlaf_validate_art_filename(const char *basename) {
    if (!basename || basename[0] == '\0') return ZLAF_ERR_INVALID_ARG;
    const size_t n = std::strlen(basename);
    if (n > 128) return ZLAF_ERR_INVALID_ARG;
    if (basename[0] == ' ' || basename[n - 1] == ' ' || basename[n - 1] == '.') {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (std::strcmp(basename, ".") == 0 || std::strcmp(basename, "..") == 0) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (std::strstr(basename, "..") != nullptr) return ZLAF_ERR_INVALID_ARG;
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(basename[i]);
        if (c < 0x20u || c == 0x7Fu ||
            c == '/' || c == '\\' || c == ':' ||
            c == '<' || c == '>' || c == '"' ||
            c == '|' || c == '?' || c == '*') {
            return ZLAF_ERR_INVALID_ARG;
        }
    }
    const std::string s(basename);
    const bool ok_ext =
        ends_with_ci(s, ".7zart") ||
        ends_with_ci(s, ".jpg") ||
        ends_with_ci(s, ".jpeg") ||
        ends_with_ci(s, ".png") ||
        ends_with_ci(s, ".webp");
    if (!ok_ext) return ZLAF_ERR_INVALID_ARG;

    const size_t last_dot = s.rfind('.');
    if (last_dot == std::string::npos || last_dot == 0) {
        return ZLAF_ERR_INVALID_ARG;
    }
    const std::string stem = s.substr(0, last_dot);
    if (stem.empty() || stem.back() == ' ' || stem.back() == '.') {
        return ZLAF_ERR_INVALID_ARG;
    }
    bool has_non_ws = false;
    for (char ch : stem) {
        if (ch != ' ' && ch != '.') {
            has_non_ws = true;
            break;
        }
    }
    if (!has_non_ws) return ZLAF_ERR_INVALID_ARG;

    const size_t first_dot = s.find('.');
    std::string device_stem = s.substr(0, first_dot);
    while (!device_stem.empty() && (device_stem.back() == ' ' || device_stem.back() == '.')) {
        device_stem.pop_back();
    }
    if (device_stem.empty() || is_windows_reserved_stem(to_upper_ascii(device_stem))) {
        return ZLAF_ERR_INVALID_ARG;
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_sanitize_path_component(
    const char *utf8_in,
    char *utf8_out,
    size_t out_cap
) {
    if (!utf8_out || out_cap == 0) return ZLAF_ERR_INVALID_ARG;
    utf8_out[0] = '\0';
    std::string s = utf8_in ? utf8_in : "";
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '.')) s.pop_back();

    std::string out;
    out.reserve(s.size());
    bool prev_space = false;
    for (unsigned char c : s) {
        if (c < 0x20u || c == 0x7Fu ||
            c == '<' || c == '>' || c == ':' || c == '"' || c == '/' ||
            c == '\\' || c == '|' || c == '?' || c == '*') {
            out.push_back('_');
            prev_space = false;
            continue;
        }
        if (c == ' ') {
            if (prev_space) continue;
            out.push_back(' ');
            prev_space = true;
            continue;
        }
        out.push_back(static_cast<char>(c));
        prev_space = false;
    }

    auto trim_edges = [](std::string &str) {
        while (!str.empty() && (str.back() == ' ' || str.back() == '.')) str.pop_back();
        while (!str.empty() && str.front() == ' ') str.erase(str.begin());
    };

    /* Truncate to 120 UTF-8 codepoints FIRST, then strip trailing spaces/dots exposed by truncation. */
    out.resize(utf8_truncate_codepoints(out, 120));
    trim_edges(out);

    /* Reserved Windows device stems (case-insensitive), checked after truncation + trim. */
    {
        std::string stem = out;
        const size_t dot = stem.find('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
        if (is_windows_reserved_stem(to_upper_ascii(stem))) {
            out.insert(out.begin(), '_');
            out.resize(utf8_truncate_codepoints(out, 120));
            trim_edges(out);
        }
    }

    if (out.empty()) {
        out = "Unknown Album";
    }

    if (out.size() + 1 > out_cap) return ZLAF_ERR_INVALID_ARG;
    std::memcpy(utf8_out, out.data(), out.size());
    utf8_out[out.size()] = '\0';
    return ZLAF_OK;
}

} // extern "C"
