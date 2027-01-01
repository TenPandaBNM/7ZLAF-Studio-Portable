#include "zlaf_json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>

namespace zlaf::json {

namespace {

int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

void append_utf8(std::string &out, uint32_t cp) {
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

class Parser {
public:
    Parser(std::string_view src, int max_depth) noexcept : s_(src), max_depth_(max_depth) {}

    bool parse_root(Value &out, std::string &err) noexcept {
        skip_ws();
        if (!parse_value(out, 0, err)) return false;
        skip_ws();
        if (pos_ != s_.size()) {
            err = "Unexpected trailing characters in JSON";
            return false;
        }
        return true;
    }

private:
    std::string_view s_;
    size_t pos_ = 0;
    int max_depth_ = 64;

    void skip_ws() noexcept {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool parse_value(Value &out, int depth, std::string &err) noexcept {
        if (depth > max_depth_) {
            err = "JSON nesting depth exceeded";
            return false;
        }
        skip_ws();
        if (pos_ >= s_.size()) {
            err = "Unexpected end of JSON input";
            return false;
        }
        char c = s_[pos_];
        if (c == '{') return parse_object(out, depth + 1, err);
        if (c == '[') return parse_array(out, depth + 1, err);
        if (c == '"') {
            std::string str;
            if (!parse_string(str, err)) return false;
            out = Value::make_string(std::move(str));
            return true;
        }
        if (c == 't') return parse_literal("true", Value::make_bool(true), out, err);
        if (c == 'f') return parse_literal("false", Value::make_bool(false), out, err);
        if (c == 'n') return parse_literal("null", Value::make_null(), out, err);
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out, err);
        err = "Invalid JSON token";
        return false;
    }

    bool parse_literal(std::string_view lit, Value val, Value &out, std::string &err) noexcept {
        if (s_.substr(pos_, lit.size()) != lit) {
            err = "Invalid JSON literal";
            return false;
        }
        pos_ += lit.size();
        out = std::move(val);
        return true;
    }

    bool parse_string(std::string &out, std::string &err) noexcept {
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            err = "Expected '\"'";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            unsigned char uc = static_cast<unsigned char>(s_[pos_++]);
            if (uc == '"') return true;
            if (uc < 0x20u) {
                err = "Unescaped control character in JSON string";
                return false;
            }
            if (uc == '\\') {
                if (pos_ >= s_.size()) {
                    err = "Unterminated escape in JSON string";
                    return false;
                }
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t u1 = 0;
                        if (!parse_hex4(u1, err)) return false;
                        if (u1 >= 0xD800u && u1 <= 0xDBFFu) {
                            if (pos_ + 6 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u') {
                                err = "Invalid UTF-16 surrogate pair";
                                return false;
                            }
                            pos_ += 2;
                            uint32_t u2 = 0;
                            if (!parse_hex4(u2, err)) return false;
                            if (u2 < 0xDC00u || u2 > 0xDFFFu) {
                                err = "Invalid UTF-16 low surrogate";
                                return false;
                            }
                            uint32_t cp = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                            append_utf8(out, cp);
                        } else if (u1 >= 0xDC00u && u1 <= 0xDFFFu) {
                            err = "Unexpected UTF-16 low surrogate";
                            return false;
                        } else {
                            append_utf8(out, u1);
                        }
                        break;
                    }
                    default:
                        err = "Invalid JSON escape character";
                        return false;
                }
            } else {
                out.push_back(static_cast<char>(uc));
            }
        }
        err = "Unterminated JSON string";
        return false;
    }

    bool parse_hex4(uint32_t &out, std::string &err) noexcept {
        if (pos_ + 4 > s_.size()) {
            err = "Truncated \\uXXXX escape";
            return false;
        }
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            int d = hex_digit(s_[pos_++]);
            if (d < 0) {
                err = "Invalid hex digit in \\uXXXX escape";
                return false;
            }
            v = (v << 4) | static_cast<uint32_t>(d);
        }
        out = v;
        return true;
    }

    bool parse_number(Value &out, std::string &err) noexcept {
        size_t start = pos_;
        bool neg = false;
        if (s_[pos_] == '-') {
            neg = true;
            ++pos_;
            if (pos_ >= s_.size()) {
                err = "Incomplete negative number";
                return false;
            }
        }
        if (s_[pos_] == '0') {
            ++pos_;
            if (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') {
                err = "Leading zeros not permitted in JSON number";
                return false;
            }
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        } else {
            err = "Invalid JSON number";
            return false;
        }

        bool is_float = false;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            is_float = true;
            ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
                err = "Missing fractional digits in JSON number";
                return false;
            }
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
                err = "Missing exponent digits in JSON number";
                return false;
            }
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }

        std::string token(s_.substr(start, pos_ - start));
        if (!is_float) {
            if (!neg) {
                uint64_t u = 0;
                bool overflow = false;
                for (char ch : token) {
                    uint64_t d = static_cast<uint64_t>(ch - '0');
                    if (u > (UINT64_MAX - d) / 10ULL) { overflow = true; break; }
                    u = u * 10ULL + d;
                }
                if (!overflow) {
                    out = Value::make_uint(u);
                    return true;
                }
            } else {
                uint64_t mag = 0;
                bool overflow = false;
                const uint64_t limit = static_cast<uint64_t>(INT64_MAX) + 1ULL;
                for (size_t i = 1; i < token.size(); ++i) {
                    uint64_t d = static_cast<uint64_t>(token[i] - '0');
                    if (mag > (limit - d) / 10ULL) { overflow = true; break; }
                    mag = mag * 10ULL + d;
                }
                if (!overflow) {
                    int64_t val = (mag == limit) ? INT64_MIN : -static_cast<int64_t>(mag);
                    out = Value::make_int(val);
                    return true;
                }
            }
        }

        char *endp = nullptr;
        double dv = std::strtod(token.c_str(), &endp);
        if (endp != token.c_str() + token.size() || !std::isfinite(dv)) {
            err = "Invalid or non-finite floating-point JSON number";
            return false;
        }
        out = Value::make_double(dv);
        return true;
    }

    bool parse_array(Value &out, int depth, std::string &err) noexcept {
        ++pos_; // skip '['
        Value::Array arr;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            out = Value::make_array(std::move(arr));
            return true;
        }
        for (;;) {
            Value elem;
            if (!parse_value(elem, depth, err)) return false;
            arr.push_back(std::move(elem));
            skip_ws();
            if (pos_ >= s_.size()) {
                err = "Unterminated JSON array";
                return false;
            }
            if (s_[pos_] == ']') {
                ++pos_;
                out = Value::make_array(std::move(arr));
                return true;
            }
            if (s_[pos_] != ',') {
                err = "Expected ',' or ']' in JSON array";
                return false;
            }
            ++pos_;
        }
    }

    bool parse_object(Value &out, int depth, std::string &err) noexcept {
        ++pos_; // skip '{'
        Value::Object obj;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            out = Value::make_object(std::move(obj));
            return true;
        }
        for (;;) {
            skip_ws();
            std::string key;
            if (!parse_string(key, err)) return false;
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') {
                err = "Expected ':' after JSON object key";
                return false;
            }
            ++pos_;
            Value val;
            if (!parse_value(val, depth, err)) return false;
            obj[std::move(key)] = std::move(val);
            skip_ws();
            if (pos_ >= s_.size()) {
                err = "Unterminated JSON object";
                return false;
            }
            if (s_[pos_] == '}') {
                ++pos_;
                out = Value::make_object(std::move(obj));
                return true;
            }
            if (s_[pos_] != ',') {
                err = "Expected ',' or '}' in JSON object";
                return false;
            }
            ++pos_;
        }
    }
};

void append_escaped_string(std::string &out, std::string_view sv) {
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
}

void write_value(std::string &out, const Value &v, bool pretty, int indent) {
    auto add_indent = [&](int lvl) {
        if (!pretty) return;
        for (int i = 0; i < lvl; ++i) out += "  ";
    };

    switch (v.type) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += v.bool_val ? "true" : "false"; break;
        case Type::Int: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v.int_val));
            out += buf;
            break;
        }
        case Type::UInt: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(v.uint_val));
            out += buf;
            break;
        }
        case Type::Double: {
            if (!std::isfinite(v.double_val)) {
                out += "null";
            } else {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.6f", v.double_val);
                // Trim trailing zeroes safely while keeping at least one decimal digit for floats
                char *dot = std::strchr(buf, '.');
                if (dot) {
                    char *end = buf + std::strlen(buf) - 1;
                    while (end > dot + 1 && *end == '0') *end-- = '\0';
                }
                out += buf;
            }
            break;
        }
        case Type::String: append_escaped_string(out, v.string_val); break;
        case Type::Array: {
            if (v.array_val.empty()) { out += "[]"; break; }
            out += pretty ? "[\n" : "[";
            for (size_t i = 0; i < v.array_val.size(); ++i) {
                add_indent(indent + 1);
                write_value(out, v.array_val[i], pretty, indent + 1);
                if (i + 1 < v.array_val.size()) out += ',';
                if (pretty) out += '\n';
            }
            add_indent(indent);
            out += ']';
            break;
        }
        case Type::Object: {
            if (v.object_val.empty()) { out += "{}"; break; }
            out += pretty ? "{\n" : "{";
            size_t idx = 0;
            for (const auto &[k, val] : v.object_val) {
                add_indent(indent + 1);
                append_escaped_string(out, k);
                out += pretty ? ": " : ":";
                write_value(out, val, pretty, indent + 1);
                if (++idx < v.object_val.size()) out += ',';
                if (pretty) out += '\n';
            }
            add_indent(indent);
            out += '}';
            break;
        }
    }
}

bool check_allowed_keys(const Value::Object &obj, const std::set<std::string_view> &allowed, std::string_view ctx, std::string &err) {
    for (const auto &[k, v] : obj) {
        if (allowed.find(k) == allowed.end()) {
            err = std::string("Unexpected property '") + k + "' in " + std::string(ctx);
            return false;
        }
    }
    return true;
}

bool check_nullable_string(const Value *v, std::string_view name, std::string &err) {
    if (!v || v->is_null() || v->is_string()) return true;
    err = std::string("Expected string or null for '") + std::string(name) + "'";
    return false;
}

bool check_nullable_number(const Value *v, std::string_view name, std::string &err) {
    if (!v || v->is_null()) return true;
    double d = 0.0;
    if (!v->as_double(d) || !std::isfinite(d)) {
        err = std::string("Expected finite number or null for '") + std::string(name) + "'";
        return false;
    }
    return true;
}

bool check_nullable_uint(const Value *v, uint64_t min_v, uint64_t max_v, std::string_view name, std::string &err) {
    if (!v || v->is_null()) return true;
    uint64_t u = 0;
    if (!v->as_uint64(u, min_v, max_v)) {
        err = std::string("Unsigned integer out of range for '") + std::string(name) + "'";
        return false;
    }
    return true;
}

} // namespace

bool parse(std::string_view text, Value &out, std::string &err_out, int max_depth) noexcept {
    try {
        err_out.clear();
        out = Value{};
        Parser p(text, max_depth);
        return p.parse_root(out, err_out);
    } catch (...) {
        err_out = "Allocation failure parsing JSON";
        return false;
    }
}

std::string serialize(const Value &val, bool pretty) noexcept {
    try {
        std::string out;
        write_value(out, val, pretty, 0);
        return out;
    } catch (...) {
        return {};
    }
}

bool validate_album_manifest(const Value &root, std::string &err_out) noexcept {
    try {
        err_out.clear();
        if (!root.is_object()) {
            err_out = "Manifest root must be a JSON object";
            return false;
        }
        static const std::set<std::string_view> kRootKeys = {
            "schema_version", "container_mode", "encoder", "audio",
            "album_metadata", "artwork_blobs", "tracks",
            "pcm_sha256" /* optional v8 key: SHA-256 of concatenated track PCM */
        };
        if (!check_allowed_keys(root.object_val, kRootKeys, "manifest", err_out)) return false;

        // pcm_sha256: optional; string or null when present (v8 writers include it,
        // readers tolerate absence in any v8 file)
        if (!check_nullable_string(root.find("pcm_sha256"), "pcm_sha256", err_out)) return false;

        // schema_version == 1
        uint64_t sv = 0;
        const Value *v_sv = root.find("schema_version");
        if (!v_sv || !v_sv->as_uint64(sv, 1, 1)) {
            err_out = "Manifest schema_version must be integer 1";
            return false;
        }

        // container_mode: "single" | "album"
        const Value *v_mode = root.find("container_mode");
        if (!v_mode || !v_mode->is_string() ||
            (v_mode->string_val != "single" && v_mode->string_val != "album")) {
            err_out = "Manifest container_mode must be 'single' or 'album'";
            return false;
        }

        // encoder
        const Value *v_enc = root.find("encoder");
        if (!v_enc || !v_enc->is_object()) {
            err_out = "Manifest 'encoder' object required";
            return false;
        }
        static const std::set<std::string_view> kEncKeys = {"name", "version", "profile"};
        if (!check_allowed_keys(v_enc->object_val, kEncKeys, "encoder", err_out)) return false;
        const Value *v_ename = v_enc->find("name");
        const Value *v_ever = v_enc->find("version");
        if (!v_ename || !v_ename->is_string() || !v_ever || !v_ever->is_string()) {
            err_out = "encoder.name and encoder.version must be strings";
            return false;
        }
        if (!check_nullable_string(v_enc->find("profile"), "encoder.profile", err_out)) return false;

        // audio
        const Value *v_audio = root.find("audio");
        if (!v_audio || !v_audio->is_object()) {
            err_out = "Manifest 'audio' object required";
            return false;
        }
        static const std::set<std::string_view> kAudioKeys = {"sample_rate", "channels", "bit_depth", "total_samples"};
        if (!check_allowed_keys(v_audio->object_val, kAudioKeys, "audio", err_out)) return false;
        uint64_t sr = 0, ch = 0, bd = 0, ts = 0;
        if (!v_audio->find("sample_rate") || !v_audio->find("sample_rate")->as_uint64(sr, 1, 768000)) {
            err_out = "audio.sample_rate out of range (1..768000)";
            return false;
        }
        if (!v_audio->find("channels") || !v_audio->find("channels")->as_uint64(ch, 1, 8)) {
            err_out = "audio.channels out of range (1..8)";
            return false;
        }
        if (!v_audio->find("bit_depth") || !v_audio->find("bit_depth")->as_uint64(bd, 8, 32) ||
            (bd != 8 && bd != 16 && bd != 24 && bd != 32)) {
            err_out = "audio.bit_depth must be 8, 16, 24, or 32";
            return false;
        }
        if (!v_audio->find("total_samples") || !v_audio->find("total_samples")->as_uint64(ts, 0, UINT64_MAX)) {
            err_out = "audio.total_samples must be unsigned integer";
            return false;
        }

        // album_metadata
        const Value *v_am = root.find("album_metadata");
        if (v_am && !v_am->is_null()) {
            if (!v_am->is_object()) {
                err_out = "album_metadata must be an object or null";
                return false;
            }
            static const std::set<std::string_view> kAlbumKeys = {
                "album", "album_artist", "release_date", "genre",
                "disc_number", "disc_total", "replaygain_album_db", "replaygain_album_peak"
            };
            if (!check_allowed_keys(v_am->object_val, kAlbumKeys, "album_metadata", err_out)) return false;
            if (!check_nullable_string(v_am->find("album"), "album_metadata.album", err_out)) return false;
            if (!check_nullable_string(v_am->find("album_artist"), "album_metadata.album_artist", err_out)) return false;
            if (!check_nullable_string(v_am->find("release_date"), "album_metadata.release_date", err_out)) return false;
            if (!check_nullable_string(v_am->find("genre"), "album_metadata.genre", err_out)) return false;
            if (!check_nullable_uint(v_am->find("disc_number"), 0, 9999, "album_metadata.disc_number", err_out)) return false;
            if (!check_nullable_uint(v_am->find("disc_total"), 0, 9999, "album_metadata.disc_total", err_out)) return false;
            if (!check_nullable_number(v_am->find("replaygain_album_db"), "album_metadata.replaygain_album_db", err_out)) return false;
            if (!check_nullable_number(v_am->find("replaygain_album_peak"), "album_metadata.replaygain_album_peak", err_out)) return false;
        }

        // artwork_blobs
        std::set<std::string> art_ids;
        const Value *v_arts = root.find("artwork_blobs");
        if (!v_arts || !v_arts->is_array()) {
            err_out = "Manifest 'artwork_blobs' array required";
            return false;
        }
        static const std::set<std::string_view> kArtKeys = {
            "id", "mime", "role", "width", "height", "byte_offset", "byte_length"
        };
        for (const auto &a : v_arts->array_val) {
            if (!a.is_object()) {
                err_out = "artwork_blobs entry must be an object";
                return false;
            }
            if (!check_allowed_keys(a.object_val, kArtKeys, "artwork_blobs[]", err_out)) return false;
            const Value *aid = a.find("id");
            const Value *amime = a.find("mime");
            const Value *arole = a.find("role");
            if (!aid || !aid->is_string() || aid->string_val.empty()) {
                err_out = "artwork_blobs[].id must be non-empty string";
                return false;
            }
            if (!art_ids.insert(aid->string_val).second) {
                err_out = "Duplicate artwork_blobs id: " + aid->string_val;
                return false;
            }
            if (!amime || !amime->is_string()) {
                err_out = "artwork_blobs[].mime must be string";
                return false;
            }
            if (!check_nullable_string(arole, "artwork_blobs[].role", err_out)) return false;
            if (!check_nullable_uint(a.find("width"), 0, 65535, "artwork_blobs[].width", err_out)) return false;
            if (!check_nullable_uint(a.find("height"), 0, 65535, "artwork_blobs[].height", err_out)) return false;
            uint64_t bo = 0, bl = 0;
            if (!a.find("byte_offset") || !a.find("byte_offset")->as_uint64(bo, 0, UINT64_MAX)) {
                err_out = "artwork_blobs[].byte_offset must be unsigned integer";
                return false;
            }
            if (!a.find("byte_length") || !a.find("byte_length")->as_uint64(bl, 0, UINT64_MAX)) {
                err_out = "artwork_blobs[].byte_length must be unsigned integer";
                return false;
            }
        }

        // tracks
        const Value *v_tracks = root.find("tracks");
        if (!v_tracks || !v_tracks->is_array() || v_tracks->array_val.empty()) {
            err_out = "Manifest 'tracks' must be a non-empty array";
            return false;
        }
        static const std::set<std::string_view> kTrackKeys = {
            "index", "title", "artist", "isrc", "start_sample", "end_sample",
            "pregap_samples", "first_chunk_index", "chunk_sample_offset",
            "art_id", "replaygain_track_db", "replaygain_track_peak",
            "sample_rate", "channels", "bit_depth"
        };
        for (const auto &t : v_tracks->array_val) {
            if (!t.is_object()) {
                err_out = "tracks entry must be an object";
                return false;
            }
            if (!check_allowed_keys(t.object_val, kTrackKeys, "tracks[]", err_out)) return false;
            uint64_t idx = 0, ss = 0, es = 0, pg = 0, fc = 0, co = 0;
            if (!t.find("index") || !t.find("index")->as_uint64(idx, 0, UINT32_MAX)) {
                err_out = "tracks[].index must be uint32";
                return false;
            }
            if (!check_nullable_string(t.find("title"), "tracks[].title", err_out)) return false;
            if (!check_nullable_string(t.find("artist"), "tracks[].artist", err_out)) return false;
            if (!check_nullable_string(t.find("isrc"), "tracks[].isrc", err_out)) return false;
            if (!t.find("start_sample") || !t.find("start_sample")->as_uint64(ss, 0, UINT64_MAX)) {
                err_out = "tracks[].start_sample must be unsigned integer";
                return false;
            }
            if (!t.find("end_sample") || !t.find("end_sample")->as_uint64(es, ss, UINT64_MAX)) {
                err_out = "tracks[].end_sample must be >= start_sample";
                return false;
            }
            if (!check_nullable_uint(t.find("pregap_samples"), 0, UINT64_MAX, "tracks[].pregap_samples", err_out)) return false;
            (void)pg;
            if (!t.find("first_chunk_index") || !t.find("first_chunk_index")->as_uint64(fc, 0, UINT32_MAX)) {
                err_out = "tracks[].first_chunk_index must be uint32";
                return false;
            }
            if (!t.find("chunk_sample_offset") || !t.find("chunk_sample_offset")->as_uint64(co, 0, UINT32_MAX)) {
                err_out = "tracks[].chunk_sample_offset must be uint32";
                return false;
            }
            const Value *art_id = t.find("art_id");
            if (!check_nullable_string(art_id, "tracks[].art_id", err_out)) return false;
            if (art_id && art_id->is_string() && !art_id->string_val.empty()) {
                if (art_ids.find(art_id->string_val) == art_ids.end()) {
                    err_out = "tracks[].art_id references unknown artwork blob: " + art_id->string_val;
                    return false;
                }
            }
            if (!check_nullable_number(t.find("replaygain_track_db"), "tracks[].replaygain_track_db", err_out)) return false;
            if (!check_nullable_number(t.find("replaygain_track_peak"), "tracks[].replaygain_track_peak", err_out)) return false;
            if (!check_nullable_uint(t.find("sample_rate"), 1, 768000, "tracks[].sample_rate", err_out)) return false;
            if (!check_nullable_uint(t.find("channels"), 1, 8, "tracks[].channels", err_out)) return false;
            if (const Value *v_tbd = t.find("bit_depth"); v_tbd && !v_tbd->is_null()) {
                uint64_t tbd = 0;
                if (!v_tbd->as_uint64(tbd, 8, 32) || (tbd != 8 && tbd != 16 && tbd != 24 && tbd != 32)) {
                    err_out = "tracks[].bit_depth must be 8, 16, 24, or 32";
                    return false;
                }
            }
        }

        return true;
    } catch (...) {
        err_out = "Allocation failure validating manifest";
        return false;
    }
}

} // namespace zlaf::json
