#include "logic/studio_json.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace zlaf::studio {

namespace {

const JsonValue kNullJsonValue{};
const JsonArray kEmptyJsonArray{};
const JsonObject kEmptyJsonObject{};

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : src_(src) {}

    bool parse_root(JsonValue &out, std::string &err) {
        skip_ws();
        if (!parse_value(out, err, 0)) return false;
        skip_ws();
        if (pos_ != src_.size()) {
            err = "Trailing characters after JSON root value";
            return false;
        }
        return true;
    }

private:
    static constexpr int kMaxDepth = 64;
    std::string_view src_;
    size_t pos_ = 0;

    void skip_ws() noexcept {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
        /* Skip UTF-8 BOM at start if present */
        if (pos_ == 0 && src_.size() >= 3 &&
            static_cast<uint8_t>(src_[0]) == 0xEF &&
            static_cast<uint8_t>(src_[1]) == 0xBB &&
            static_cast<uint8_t>(src_[2]) == 0xBF) {
            pos_ = 3;
            while (pos_ < src_.size()) {
                const char c = src_[pos_];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
                else break;
            }
        }
    }

    static void append_utf8(std::string &out, uint32_t cp) {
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

    bool parse_hex4(uint16_t &out) noexcept {
        if (pos_ + 4 > src_.size()) return false;
        uint16_t val = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = src_[pos_++];
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint16_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint16_t>(10 + (c - 'a'));
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint16_t>(10 + (c - 'A'));
            else return false;
        }
        out = val;
        return true;
    }

    bool parse_string(std::string &out, std::string &err) {
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            err = "Expected '\"'";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    err = "Unterminated escape sequence";
                    return false;
                }
                const char esc = src_[pos_++];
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
                    uint16_t u1 = 0;
                    if (!parse_hex4(u1)) {
                        err = "Invalid \\uXXXX escape";
                        return false;
                    }
                    uint32_t cp = u1;
                    if (u1 >= 0xD800u && u1 <= 0xDBFFu) {
                        if (pos_ + 2 <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint16_t u2 = 0;
                            if (!parse_hex4(u2) || u2 < 0xDC00u || u2 > 0xDFFFu) {
                                err = "Invalid UTF-16 surrogate pair";
                                return false;
                            }
                            cp = 0x10000u + ((static_cast<uint32_t>(u1 - 0xD800u) << 10) |
                                             static_cast<uint32_t>(u2 - 0xDC00u));
                        }
                    }
                    append_utf8(out, cp);
                    break;
                }
                default:
                    err = "Unknown string escape";
                    return false;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated JSON string";
        return false;
    }

    bool parse_number(JsonValue &out, std::string &err) {
        const size_t start = pos_;
        if (pos_ < src_.size() && src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
            err = "Invalid JSON number";
            return false;
        }
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
                err = "Invalid fractional number";
                return false;
            }
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
                err = "Invalid exponent";
                return false;
            }
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        const std::string token(src_.substr(start, pos_ - start));
        char *end_ptr = nullptr;
        const double val = std::strtod(token.c_str(), &end_ptr);
        if (!end_ptr || *end_ptr != '\0' || !std::isfinite(val)) {
            err = "Out-of-range JSON number";
            return false;
        }
        out = JsonValue(val);
        return true;
    }

    bool parse_value(JsonValue &out, std::string &err, int depth) {
        if (depth > kMaxDepth) {
            err = "JSON nesting depth exceeded";
            return false;
        }
        skip_ws();
        if (pos_ >= src_.size()) {
            err = "Unexpected end of JSON";
            return false;
        }
        const char c = src_[pos_];
        if (c == '"') {
            std::string s;
            if (!parse_string(s, err)) return false;
            out = JsonValue(std::move(s));
            return true;
        }
        if (c == '{') {
            ++pos_;
            JsonObject obj;
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                out = JsonValue(std::move(obj));
                return true;
            }
            while (true) {
                skip_ws();
                std::string key;
                if (!parse_string(key, err)) return false;
                skip_ws();
                if (pos_ >= src_.size() || src_[pos_] != ':') {
                    err = "Expected ':' after object key";
                    return false;
                }
                ++pos_;
                JsonValue val;
                if (!parse_value(val, err, depth + 1)) return false;
                obj[std::move(key)] = std::move(val);
                skip_ws();
                if (pos_ < src_.size() && src_[pos_] == ',') {
                    ++pos_;
                    continue;
                }
                if (pos_ < src_.size() && src_[pos_] == '}') {
                    ++pos_;
                    out = JsonValue(std::move(obj));
                    return true;
                }
                err = "Expected ',' or '}' in JSON object";
                return false;
            }
        }
        if (c == '[') {
            ++pos_;
            JsonArray arr;
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                out = JsonValue(std::move(arr));
                return true;
            }
            while (true) {
                JsonValue item;
                if (!parse_value(item, err, depth + 1)) return false;
                arr.push_back(std::move(item));
                skip_ws();
                if (pos_ < src_.size() && src_[pos_] == ',') {
                    ++pos_;
                    continue;
                }
                if (pos_ < src_.size() && src_[pos_] == ']') {
                    ++pos_;
                    out = JsonValue(std::move(arr));
                    return true;
                }
                err = "Expected ',' or ']' in JSON array";
                return false;
            }
        }
        if (src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out = JsonValue(true);
            return true;
        }
        if (src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out = JsonValue(false);
            return true;
        }
        if (src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            out = JsonValue(nullptr);
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return parse_number(out, err);
        }
        err = "Unexpected token in JSON";
        return false;
    }
};

void write_escaped_json_string(std::string &out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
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
                char buf[8]{};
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

void serialize_impl(const JsonValue &val, std::string &out, bool pretty, int indent) {
    const auto pad = [&](int lvl) {
        if (pretty) out.append(static_cast<size_t>(lvl) * 2u, ' ');
    };
    if (val.is_null()) {
        out += "null";
    } else if (val.is_bool()) {
        out += std::get<bool>(val.data) ? "true" : "false";
    } else if (val.is_number()) {
        const double d = std::get<double>(val.data);
        if (!std::isfinite(d)) {
            out += "0";
        } else {
            const double rounded = std::round(d);
            if (std::fabs(d - rounded) == 0.0 && d >= -9007199254740992.0 && d <= 9007199254740992.0) {
                out += std::to_string(static_cast<int64_t>(rounded));
            } else {
                char buf[64]{};
                std::snprintf(buf, sizeof(buf), "%.15g", d);
                out += buf;
            }
        }
    } else if (val.is_string()) {
        write_escaped_json_string(out, std::get<std::string>(val.data));
    } else if (val.is_array()) {
        const auto &arr = std::get<JsonArray>(val.data);
        if (arr.empty()) {
            out += "[]";
            return;
        }
        out += pretty ? "[\n" : "[";
        for (size_t i = 0; i < arr.size(); ++i) {
            pad(indent + 1);
            serialize_impl(arr[i], out, pretty, indent + 1);
            if (i + 1 < arr.size()) out.push_back(',');
            if (pretty) out.push_back('\n');
        }
        pad(indent);
        out.push_back(']');
    } else if (val.is_object()) {
        const auto &obj = std::get<JsonObject>(val.data);
        if (obj.empty()) {
            out += "{}";
            return;
        }
        out += pretty ? "{\n" : "{";
        size_t i = 0;
        for (const auto &[k, v] : obj) {
            pad(indent + 1);
            write_escaped_json_string(out, k);
            out += pretty ? ": " : ":";
            serialize_impl(v, out, pretty, indent + 1);
            if (++i < obj.size()) out.push_back(',');
            if (pretty) out.push_back('\n');
        }
        pad(indent);
        out.push_back('}');
    }
}

inline uint32_t rotr32(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

} // namespace

bool JsonValue::as_bool(bool fallback) const noexcept {
    if (const auto *b = std::get_if<bool>(&data)) return *b;
    if (const auto *d = std::get_if<double>(&data)) return *d != 0.0;
    if (const auto *s = std::get_if<std::string>(&data)) {
        if (ascii_iequals(*s, "true") || *s == "1") return true;
        if (ascii_iequals(*s, "false") || *s == "0") return false;
    }
    return fallback;
}

double JsonValue::as_double(double fallback) const noexcept {
    if (const auto *d = std::get_if<double>(&data)) return *d;
    if (const auto *b = std::get_if<bool>(&data)) return *b ? 1.0 : 0.0;
    if (const auto *s = std::get_if<std::string>(&data)) {
        char *end_ptr = nullptr;
        const double v = std::strtod(s->c_str(), &end_ptr);
        if (end_ptr && *end_ptr == '\0' && std::isfinite(v)) return v;
    }
    return fallback;
}

int JsonValue::as_int(int fallback) const noexcept {
    return static_cast<int>(std::lround(as_double(static_cast<double>(fallback))));
}

int64_t JsonValue::as_int64(int64_t fallback) const noexcept {
    return static_cast<int64_t>(std::llround(as_double(static_cast<double>(fallback))));
}

std::string JsonValue::as_string(std::string_view fallback) const {
    if (const auto *s = std::get_if<std::string>(&data)) return *s;
    if (const auto *b = std::get_if<bool>(&data)) return *b ? "true" : "false";
    if (const auto *d = std::get_if<double>(&data)) {
        const double rounded = std::round(*d);
        if (std::fabs(*d - rounded) == 0.0) return std::to_string(static_cast<int64_t>(rounded));
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "%.15g", *d);
        return std::string(buf);
    }
    return std::string(fallback);
}

const JsonArray &JsonValue::as_array() const noexcept {
    if (const auto *a = std::get_if<JsonArray>(&data)) return *a;
    return kEmptyJsonArray;
}

const JsonObject &JsonValue::as_object() const noexcept {
    if (const auto *o = std::get_if<JsonObject>(&data)) return *o;
    return kEmptyJsonObject;
}

const JsonValue &JsonValue::field(std::string_view key) const noexcept {
    if (const auto *o = std::get_if<JsonObject>(&data)) {
        auto it = o->find(std::string(key));
        if (it != o->end()) return it->second;
    }
    return kNullJsonValue;
}

bool parse_json(std::string_view text, JsonValue &out, std::string *error_out) {
    JsonParser parser(text);
    std::string err;
    if (!parser.parse_root(out, err)) {
        if (error_out) *error_out = std::move(err);
        return false;
    }
    if (error_out) error_out->clear();
    return true;
}

std::string serialize_json(const JsonValue &val, bool pretty) {
    std::string out;
    out.reserve(512);
    serialize_impl(val, out, pretty, 0);
    if (pretty) out.push_back('\n');
    return out;
}

std::string url_encode_component(std::string_view raw) {
    static constexpr const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(raw.size() * 2);
    for (unsigned char c : raw) {
        const bool unreserved =
            (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0Fu]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

std::string ascii_to_lower(std::string_view s) {
    std::string out(s);
    for (char &c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string ascii_to_upper(std::string_view s) {
    std::string out(s);
    for (char &c : out) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return out;
}

std::string trim_ascii(std::string_view s) {
    size_t b = 0;
    while (b < s.size() && static_cast<unsigned char>(s[b]) <= 0x20u) ++b;
    size_t e = s.size();
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= 0x20u) --e;
    return std::string(s.substr(b, e - b));
}

std::string sanitize_display_text(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if ((c & 0xC0u) == 0x80u) { ++i; continue; } /* stray continuation byte */
        size_t len = 1;
        uint32_t cp = c;
        if (c >= 0xF0u) { len = 4; cp = c & 0x07u; }
        else if (c >= 0xE0u) { len = 3; cp = c & 0x0Fu; }
        else if (c >= 0xC0u) { len = 2; cp = c & 0x1Fu; }
        if (i + len > s.size()) {
            /* Truncated sequence: keep what decoded, drop the rest. */
            len = s.size() - i;
        }
        for (size_t k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0u) != 0x80u) { len = k; break; }
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        i += len;
        /* C0/C1 controls (incl. \n \r \t) become a single space. */
        if (cp < 0x20u || (cp >= 0x7Fu && cp <= 0x9Fu)) {
            if (!out.empty() && out.back() != ' ') out += ' ';
            continue;
        }
        /* BiDi embedding/override/isolate/marks: strip entirely. */
        if (cp == 0x061Cu || cp == 0x200Eu || cp == 0x200Fu ||
            (cp >= 0x202Au && cp <= 0x202Eu) ||
            (cp >= 0x2066u && cp <= 0x2069u)) {
            continue;
        }
        out.append(s.data() + (i - len), len);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

bool ascii_iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

bool ascii_istarts_with(std::string_view s, std::string_view prefix) noexcept {
    return s.size() >= prefix.size() && ascii_iequals(s.substr(0, prefix.size()), prefix);
}

bool ascii_iends_with(std::string_view s, std::string_view suffix) noexcept {
    return s.size() >= suffix.size() && ascii_iequals(s.substr(s.size() - suffix.size()), suffix);
}

bool ascii_icontains(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) return true;
    if (haystack.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        if (ascii_iequals(haystack.substr(i, needle.size()), needle)) return true;
    }
    return false;
}

std::string sha256_hex_bytes(std::span<const uint8_t> bytes) {
    static constexpr std::array<uint32_t, 64> kK = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffaU, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };

    std::array<uint32_t, 8> h = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    auto process_block = [&](const uint8_t blk[64]) {
        uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(blk[i * 4]) << 24) |
                   (static_cast<uint32_t>(blk[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(blk[i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(blk[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = hh + S1 + ch + kK[static_cast<size_t>(i)] + w[i];
            const uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    };

    const size_t full_blocks = bytes.size() / 64u;
    for (size_t i = 0; i < full_blocks; ++i) {
        process_block(bytes.data() + i * 64u);
    }

    uint8_t tail[128]{};
    const size_t rem = bytes.size() - full_blocks * 64u;
    if (rem > 0) {
        std::memcpy(tail, bytes.data() + full_blocks * 64u, rem);
    }
    tail[rem] = 0x80u;
    const size_t pad_blocks = (rem >= 56u) ? 2u : 1u;
    const uint64_t bit_len = static_cast<uint64_t>(bytes.size()) * 8ull;
    const size_t len_off = pad_blocks * 64u - 8u;
    for (int i = 0; i < 8; ++i) {
        tail[len_off + i] = static_cast<uint8_t>((bit_len >> (56 - i * 8)) & 0xFFu);
    }
    for (size_t b = 0; b < pad_blocks; ++b) {
        process_block(tail + b * 64u);
    }

    static constexpr const char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (uint32_t word : h) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            hex.push_back(kHex[(word >> shift) & 0x0Fu]);
        }
    }
    return hex;
}

} // namespace zlaf::studio
