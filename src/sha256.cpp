#include "sha256.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace zlaf {

namespace {

constexpr std::array<uint32_t, 64> K256 = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

inline uint32_t rotr32(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

inline std::string trim_ascii(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && static_cast<unsigned char>(sv[b]) <= 0x20u) ++b;
    size_t e = sv.size();
    while (e > b && static_cast<unsigned char>(sv[e - 1]) <= 0x20u) --e;
    return std::string(sv.substr(b, e - b));
}

void append_utf8_codepoint(std::string &out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

void skip_ws(std::string_view s, size_t &pos) {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) {
        ++pos;
    }
}

bool parse_json_string(std::string_view s, size_t &pos, std::string &out) {
    if (pos >= s.size() || s[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < s.size()) {
        char c = s[pos++];
        if (c == '"') return true;
        if (c == '\\') {
            if (pos >= s.size()) return false;
            char esc = s[pos++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (pos + 4 > s.size()) return false;
                    uint32_t u = 0;
                    for (int i = 0; i < 4; ++i) {
                        int d = hex_digit(s[pos++]);
                        if (d < 0) return false;
                        u = (u << 4) | static_cast<uint32_t>(d);
                    }
                    if (u >= 0xD800u && u <= 0xDBFFu && pos + 6 <= s.size() && s[pos] == '\\' && s[pos + 1] == 'u') {
                        uint32_t u2 = 0;
                        bool ok2 = true;
                        for (int i = 0; i < 4; ++i) {
                            int d = hex_digit(s[pos + 2 + i]);
                            if (d < 0) { ok2 = false; break; }
                            u2 = (u2 << 4) | static_cast<uint32_t>(d);
                        }
                        if (ok2 && u2 >= 0xDC00u && u2 <= 0xDFFFu) {
                            pos += 6;
                            u = 0x10000u + (((u - 0xD800u) << 10) | (u2 - 0xDC00u));
                        }
                    }
                    append_utf8_codepoint(out, u);
                    break;
                }
                default:
                    return false;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

bool parse_json_scalar_as_string(std::string_view s, size_t &pos, std::string &out) {
    skip_ws(s, pos);
    if (pos >= s.size()) return false;
    if (s[pos] == '"') {
        return parse_json_string(s, pos, out);
    }
    if (s[pos] == '{' || s[pos] == '[') {
        char open_c = s[pos];
        char close_c = (open_c == '{') ? '}' : ']';
        int depth = 0;
        size_t start = pos;
        while (pos < s.size()) {
            if (s[pos] == '"') {
                std::string dummy;
                if (!parse_json_string(s, pos, dummy)) return false;
                continue;
            }
            if (s[pos] == open_c) ++depth;
            else if (s[pos] == close_c) {
                --depth;
                if (depth == 0) {
                    ++pos;
                    out = std::string(s.substr(start, pos - start));
                    return true;
                }
            }
            ++pos;
        }
        return false;
    }
    size_t start = pos;
    while (pos < s.size() && s[pos] != ',' && s[pos] != '}' &&
           s[pos] != ' ' && s[pos] != '\t' && s[pos] != '\r' && s[pos] != '\n') {
        ++pos;
    }
    std::string tok(s.substr(start, pos - start));
    if (tok.empty()) return false;
    out = (tok == "null") ? std::string{} : tok;
    return true;
}

} // namespace

Sha256::Sha256() noexcept {
    state_ = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
}

void Sha256::transform(const uint8_t block[64]) noexcept {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];

    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;

        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }

    state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
    state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
}

void Sha256::update(const uint8_t *data, size_t len) noexcept {
    if (!data || len == 0) return;
    total_bits_ += static_cast<uint64_t>(len) * 8ULL;
    size_t pos = 0;
    if (buf_len_ > 0) {
        size_t take = std::min(64 - buf_len_, len);
        std::memcpy(buf_.data() + buf_len_, data, take);
        buf_len_ += take;
        pos += take;
        if (buf_len_ == 64) {
            transform(buf_.data());
            buf_len_ = 0;
        }
    }
    while (pos + 64 <= len) {
        transform(data + pos);
        pos += 64;
    }
    if (pos < len) {
        buf_len_ = len - pos;
        std::memcpy(buf_.data(), data + pos, buf_len_);
    }
}

std::array<uint8_t, 32> Sha256::finalize() noexcept {
    buf_[buf_len_++] = 0x80u;
    if (buf_len_ > 56) {
        while (buf_len_ < 64) buf_[buf_len_++] = 0;
        transform(buf_.data());
        buf_len_ = 0;
    }
    while (buf_len_ < 56) buf_[buf_len_++] = 0;
    for (int i = 0; i < 8; ++i) {
        buf_[56 + i] = static_cast<uint8_t>((total_bits_ >> (56 - 8 * i)) & 0xFFu);
    }
    transform(buf_.data());
    buf_len_ = 0;

    std::array<uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i) {
        out[i * 4]     = static_cast<uint8_t>((state_[i] >> 24) & 0xFFu);
        out[i * 4 + 1] = static_cast<uint8_t>((state_[i] >> 16) & 0xFFu);
        out[i * 4 + 2] = static_cast<uint8_t>((state_[i] >> 8) & 0xFFu);
        out[i * 4 + 3] = static_cast<uint8_t>(state_[i] & 0xFFu);
    }
    return out;
}

std::string Sha256::finalize_hex() noexcept {
    static constexpr char HEX[] = "0123456789abcdef";
    auto raw = finalize();
    std::string out(64, '0');
    for (size_t i = 0; i < 32; ++i) {
        out[2 * i]     = HEX[(raw[i] >> 4) & 0x0Fu];
        out[2 * i + 1] = HEX[raw[i] & 0x0Fu];
    }
    return out;
}

std::string Sha256::hex_of(const uint8_t *data, size_t len) noexcept {
    Sha256 h;
    h.update(data, len);
    return h.finalize_hex();
}

std::string detect_image_mime(const uint8_t *data, size_t len) {
    if (!data || len < 4) return "application/octet-stream";
    if (len >= 8 && std::memcmp(data, "\x89PNG\r\n\x1a\n", 8) == 0) return "image/png";
    if (len >= 3 && data[0] == 0xFFu && data[1] == 0xD8u && data[2] == 0xFFu) return "image/jpeg";
    if (len >= 12 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0) return "image/webp";
    if (len >= 6 && (std::memcmp(data, "GIF87a", 6) == 0 || std::memcmp(data, "GIF89a", 6) == 0)) return "image/gif";
    if (len >= 2 && data[0] == 'B' && data[1] == 'M') return "image/bmp";
    return "application/octet-stream";
}

bool parse_flat_json_object(std::string_view json_text, TagMap &out_map) {
    out_map.clear();
    size_t pos = 0;
    skip_ws(json_text, pos);
    if (pos >= json_text.size()) return true;
    if (json_text[pos] != '{') return false;
    ++pos;
    skip_ws(json_text, pos);
    if (pos < json_text.size() && json_text[pos] == '}') {
        ++pos;
        return true;
    }
    while (pos < json_text.size()) {
        skip_ws(json_text, pos);
        std::string key;
        if (!parse_json_string(json_text, pos, key)) return false;
        skip_ws(json_text, pos);
        if (pos >= json_text.size() || json_text[pos] != ':') return false;
        ++pos;
        std::string val;
        if (!parse_json_scalar_as_string(json_text, pos, val)) return false;
        out_map[key] = val;
        skip_ws(json_text, pos);
        if (pos >= json_text.size()) return false;
        if (json_text[pos] == '}') {
            ++pos;
            return true;
        }
        if (json_text[pos] != ',') return false;
        ++pos;
    }
    return false;
}

std::string serialize_flat_json_object(const TagMap &tags) {
    if (tags.empty()) return {};
    std::string out = "{";
    bool first = true;
    auto append_escaped = [&out](std::string_view sv) {
        out.push_back('"');
        for (unsigned char c : sv) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20u) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                        out += buf;
                    } else {
                        out.push_back(static_cast<char>(c));
                    }
                    break;
            }
        }
        out.push_back('"');
    };
    for (const auto &[k, v] : tags) {
        if (k.empty() || v.empty()) continue;
        if (!first) out += ", ";
        first = false;
        append_escaped(k);
        out += ": ";
        append_escaped(v);
    }
    if (first) return {};
    out.push_back('}');
    return out;
}

bool resolve_stored_v6_provenance(const TagMap &tags, std::string &backend_id, std::string &mode_label) {
    auto it_gen = tags.find("encoder_generation");
    std::string gen = (it_gen != tags.end()) ? trim_ascii(it_gen->second) : "";
    if (!gen.empty() && gen != "V6" && gen != "v6") {
        return false;
    }
    auto it_back = tags.find("encoder_backend");
    if (it_back != tags.end() && !trim_ascii(it_back->second).empty()) {
        char id_buf[32]{}, lbl_buf[64]{};
        if (zlaf_normalize_backend(it_back->second.c_str(), id_buf, sizeof(id_buf), lbl_buf, sizeof(lbl_buf)) == ZLAF_OK) {
            if (std::strcmp(id_buf, ZLAF_BACKEND_CLASSIC) != 0) {
                backend_id = id_buf;
                mode_label = lbl_buf;
                return true;
            }
        }
        return false;
    }
    auto it_mode = tags.find("encoder_mode");
    if ((gen == "V6" || gen == "v6") && it_mode != tags.end()) {
        char id_buf[32]{}, lbl_buf[64]{};
        if (zlaf_normalize_backend(it_mode->second.c_str(), id_buf, sizeof(id_buf), lbl_buf, sizeof(lbl_buf)) == ZLAF_OK) {
            if (std::strcmp(id_buf, ZLAF_BACKEND_CLASSIC) != 0) {
                backend_id = id_buf;
                mode_label = lbl_buf;
                return true;
            }
        }
    }
    return false;
}

TagMap apply_v6_provenance_tags(const TagMap &input_tags, std::string_view canonical_backend) {
    TagMap clean;
    for (const auto &[k, v] : input_tags) {
        std::string ks = trim_ascii(k);
        std::string vs = trim_ascii(v);
        if (!ks.empty() && !vs.empty()) clean[ks] = vs;
    }
    clean.erase("encoder_generation");
    clean.erase("encoder_backend");
    clean.erase("encoder_mode");

    char id_buf[32]{}, lbl_buf[64]{};
    std::string back_s(canonical_backend);
    if (zlaf_normalize_backend(back_s.c_str(), id_buf, sizeof(id_buf), lbl_buf, sizeof(lbl_buf)) == ZLAF_OK) {
        if (std::strcmp(id_buf, ZLAF_BACKEND_CLASSIC) != 0) {
            clean["encoder_generation"] = "V6";
            clean["encoder_backend"] = id_buf;
            clean["encoder_mode"] = lbl_buf;
        }
    }
    return clean;
}

TagMap preserve_existing_v6_provenance_tags(const TagMap &existing_tags, const TagMap &updated_tags) {
    TagMap clean;
    for (const auto &[k, v] : updated_tags) {
        std::string ks = trim_ascii(k);
        std::string vs = trim_ascii(v);
        if (!ks.empty() && !vs.empty()) clean[ks] = vs;
    }
    clean.erase("encoder_generation");
    clean.erase("encoder_backend");
    clean.erase("encoder_mode");

    std::string b_id, b_lbl;
    if (resolve_stored_v6_provenance(existing_tags, b_id, b_lbl)) {
        clean["encoder_generation"] = "V6";
        clean["encoder_backend"] = b_id;
        clean["encoder_mode"] = b_lbl;
    }
    return clean;
}

std::filesystem::path path_from_utf8(const char *utf8_path) {
    if (!utf8_path) return {};
#ifdef _WIN32
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, nullptr, 0);
    if (len <= 0) return std::filesystem::path(utf8_path);
    std::wstring wbuf(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wbuf.data(), len);
    return std::filesystem::path(wbuf);
#else
    return std::filesystem::path(utf8_path);
#endif
}

bool read_file_bytes(const std::filesystem::path &path, std::vector<uint8_t> &out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    auto end_pos = ifs.tellg();
    if (end_pos < 0) return false;
    size_t sz = static_cast<size_t>(end_pos);
    out.resize(sz);
    ifs.seekg(0, std::ios::beg);
    if (sz > 0 && !ifs.read(reinterpret_cast<char *>(out.data()), static_cast<std::streamsize>(sz))) {
        return false;
    }
    return true;
}

bool write_file_bytes_atomic(
    const std::filesystem::path &path,
    const uint8_t *data,
    size_t len,
    bool overwrite,
    int &err_code
) {
    std::error_code ec;
    if (!overwrite && std::filesystem::exists(path, ec)) {
        err_code = ZLAF_ERR_FILE_EXISTS;
        return false;
    }
    auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
    }
    std::filesystem::path tmp_path = path;
    tmp_path += ".zlaf-tmp";
    {
        /* DEF-11(b): a stale or externally locked "<out>.zlaf-tmp" used to
         * make the publish fail at the very end of an encode (after all
         * compression was done) with File I/O failure (-3). Clear the stale
         * tmp first; if it cannot be removed (locked/foreign handle), fall
         * back to a unique per-call tmp name instead of failing. */
        std::error_code rm_ec;
        std::filesystem::remove(tmp_path, rm_ec);
        if (std::filesystem::exists(tmp_path, rm_ec)) {
#ifdef _WIN32
            tmp_path += "." + std::to_string(::GetCurrentProcessId()) +
                      "." + std::to_string(::GetTickCount64());
#else
            tmp_path += "." + std::to_string(static_cast<long long>(
                std::chrono::steady_clock::now().time_since_epoch().count()));
#endif
        }
    }
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            err_code = ZLAF_ERR_IO;
            return false;
        }
        if (len > 0 && !ofs.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(len))) {
            ofs.close();
            std::filesystem::remove(tmp_path, ec);
            err_code = ZLAF_ERR_IO;
            return false;
        }
        ofs.flush();
        if (!ofs) {
            ofs.close();
            std::filesystem::remove(tmp_path, ec);
            err_code = ZLAF_ERR_IO;
            return false;
        }
    }
    if (!overwrite && std::filesystem::exists(path, ec)) {
        std::filesystem::remove(tmp_path, ec);
        err_code = ZLAF_ERR_FILE_EXISTS;
        return false;
    }
#ifdef _WIN32
    /* DEF-13(c): publishing over a read-only target used to silently strip its
     * +R attribute (the rename installs the tmp file's attributes). Remember
     * the target's attribute and restore it after a successful publish. */
    bool target_was_readonly = false;
    {
        const DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
            target_was_readonly = true;
        }
    }
#endif
    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        if (overwrite) {
            std::filesystem::remove(path, ec);
            ec.clear();
            std::filesystem::rename(tmp_path, path, ec);
        }
        if (ec) {
            std::filesystem::remove(tmp_path, ec);
            err_code = ZLAF_ERR_IO;
            return false;
        }
    }
#ifdef _WIN32
    if (target_was_readonly) {
        DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            SetFileAttributesW(path.c_str(), attrs | FILE_ATTRIBUTE_READONLY);
        }
    }
#endif
    err_code = ZLAF_OK;
    return true;
}

bool find_folder_cover_art(
    const std::filesystem::path &file_or_dir,
    std::vector<uint8_t> &out_bytes,
    std::string &out_filename,
    std::string &out_mime
) {
    out_bytes.clear();
    out_filename.clear();
    out_mime.clear();

    std::error_code ec;
    std::filesystem::path folder;
    std::string stem_low;
    if (std::filesystem::is_directory(file_or_dir, ec)) {
        folder = file_or_dir;
    } else {
        folder = file_or_dir.parent_path();
        auto u8stem = file_or_dir.stem().u8string();
        stem_low.assign(reinterpret_cast<const char *>(u8stem.data()), u8stem.size());
        for (char &c : stem_low) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
    }
    if (folder.empty() || !std::filesystem::is_directory(folder, ec)) {
        return false;
    }

    static constexpr std::array<std::string_view, 7> kImageExts = {
        ".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp", ".7zart"
    };

    auto readable_file = [](const std::filesystem::directory_entry &de) {
        std::error_code fec;
        const auto link = de.symlink_status(fec);
        if (fec) return false;
        if (std::filesystem::is_symlink(link)) {
#ifdef _WIN32
            WIN32_FIND_DATAW data{};
            const HANDLE found = FindFirstFileW(de.path().c_str(), &data);
            if (found == INVALID_HANDLE_VALUE) return false;
            FindClose(found);
            const DWORD tag = data.dwReserved0;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                (tag == IO_REPARSE_TAG_SYMLINK || tag == IO_REPARSE_TAG_MOUNT_POINT)) {
                return false;
            }
            const auto followed = std::filesystem::status(de.path(), fec);
            return !fec && std::filesystem::is_regular_file(followed);
#else
            return false;
#endif
        }
        return std::filesystem::is_regular_file(link);
    };

    auto cover_rank = [](const std::string &base) {
        if (base == "cover") return 0;
        if (base == "folder") return 1;
        if (base == "front") return 2;
        if (base.find("albumart") != std::string::npos && base.find("large") != std::string::npos) return 3;
        if (base.find("cover") != std::string::npos) return 4;
        if (base.find("folder") != std::string::npos) return 5;
        if (base.find("front") != std::string::npos) return 6;
        if (base == "album" || base == "artwork" || base == "thumb") return 7;
        if (base.find("albumart") != std::string::npos && base.find("small") != std::string::npos) return 12;
        if (base.find("artwork") != std::string::npos || base.find("thumb") != std::string::npos ||
            base.find("album") != std::string::npos) {
            return 8;
        }
        return 99;
    };

    struct Cand {
        int rank = 99;
        uintmax_t size = 0;
        std::string name_utf8;
        std::filesystem::path full;
    };
    std::vector<Cand> named;
    std::vector<Cand> any;
    std::vector<Cand> exact;
    for (std::filesystem::directory_iterator it(
             folder, std::filesystem::directory_options::skip_permission_denied, ec
         ), end;
         it != end;
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (!readable_file(*it)) continue;
        auto u8n = it->path().filename().u8string();
        std::string name(reinterpret_cast<const char *>(u8n.data()), u8n.size());
        std::string low = name;
        for (char &c : low) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        const size_t dot = low.rfind('.');
        if (dot == std::string::npos) continue;
        const std::string base = low.substr(0, dot);
        const std::string ext = low.substr(dot);
        if (std::find(kImageExts.begin(), kImageExts.end(), ext) == kImageExts.end()) continue;
        const uintmax_t fsz = it->file_size(ec);
        if (ec || fsz == 0 || fsz > (20ull * 1024ull * 1024ull)) {
            ec.clear();
            continue;
        }
        Cand cand;
        cand.size = fsz;
        cand.name_utf8 = std::move(name);
        cand.full = it->path();
        if (!stem_low.empty() && base == stem_low) {
            cand.rank = -1;
            exact.push_back(std::move(cand));
            continue;
        }
        cand.rank = cover_rank(base);
        if (cand.rank < 99) named.push_back(std::move(cand));
        else any.push_back(std::move(cand));
    }

    std::stable_sort(exact.begin(), exact.end(), [](const Cand &a, const Cand &b) {
        return a.name_utf8 < b.name_utf8;
    });
    std::stable_sort(named.begin(), named.end(), [](const Cand &a, const Cand &b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        return a.name_utf8 < b.name_utf8;
    });
    std::stable_sort(any.begin(), any.end(), [](const Cand &a, const Cand &b) {
        return a.size > b.size;
    });

    auto take = [&](const Cand &cand) {
        std::vector<uint8_t> bytes;
        if (!read_file_bytes(cand.full, bytes) || bytes.empty()) return false;
        if (bytes.size() >= 6 && std::memcmp(bytes.data(), "7ZART", 5) == 0) {
            uint8_t *pix = nullptr;
            size_t plen = 0;
            const int rc = zlaf_decode_7zart_buffer(bytes.data(), bytes.size(), &pix, &plen, nullptr, 0, nullptr, nullptr);
            if (rc != ZLAF_OK || !pix || plen == 0) {
                if (pix) zlaf_free_buffer(pix);
                return false;
            }
            bytes.assign(pix, pix + plen);
            zlaf_free_buffer(pix);
        }
        out_bytes = std::move(bytes);
        out_filename = cand.name_utf8;
        out_mime = detect_image_mime(out_bytes.data(), out_bytes.size());
        return true;
    };
    for (const auto &cand : exact) {
        if (take(cand)) return true;
    }
    for (const auto &cand : named) {
        if (take(cand)) return true;
    }
    for (const auto &cand : any) {
        if (take(cand)) return true;
    }
    out_bytes.clear();
    return false;
}

} // namespace zlaf

extern "C" ZLAF_API int zlaf_find_folder_artwork(
    const char *utf8_path_or_dir,
    uint8_t **out_artwork,
    size_t *out_artwork_len,
    char *source_out,
    size_t source_cap,
    char *mime_out,
    size_t mime_cap
) {
    if (!utf8_path_or_dir || !out_artwork || !out_artwork_len) {
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_artwork = nullptr;
    *out_artwork_len = 0;
    if (source_out && source_cap > 0) source_out[0] = '\0';
    if (mime_out && mime_cap > 0) mime_out[0] = '\0';

    std::vector<uint8_t> art;
    std::string fname;
    std::string mime;
    if (!zlaf::find_folder_cover_art(zlaf::path_from_utf8(utf8_path_or_dir), art, fname, mime) || art.empty()) {
        return ZLAF_OK;
    }
    uint8_t *buf = static_cast<uint8_t *>(std::malloc(art.size()));
    if (!buf) return ZLAF_ERR_OOM;
    std::memcpy(buf, art.data(), art.size());
    *out_artwork = buf;
    *out_artwork_len = art.size();
    if (source_out && source_cap > 0) {
        std::string src = "Folder (" + fname + ")";
        size_t n = std::min(source_cap - 1, src.size());
        std::memcpy(source_out, src.data(), n);
        source_out[n] = '\0';
    }
    if (mime_out && mime_cap > 0) {
        size_t n = std::min(mime_cap - 1, mime.size());
        std::memcpy(mime_out, mime.data(), n);
        mime_out[n] = '\0';
    }
    return ZLAF_OK;
}
