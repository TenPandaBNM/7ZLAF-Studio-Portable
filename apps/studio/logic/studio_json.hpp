#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace zlaf::studio {

struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

struct JsonValue {
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject>;
    Storage data = nullptr;

    JsonValue() = default;
    JsonValue(std::nullptr_t) : data(nullptr) {}
    JsonValue(bool b) : data(b) {}
    JsonValue(int v) : data(static_cast<double>(v)) {}
    JsonValue(int64_t v) : data(static_cast<double>(v)) {}
    JsonValue(double d) : data(d) {}
    JsonValue(std::string s) : data(std::move(s)) {}
    JsonValue(std::string_view sv) : data(std::string(sv)) {}
    JsonValue(const char *s) : data(std::string(s ? s : "")) {}
    JsonValue(JsonArray arr) : data(std::move(arr)) {}
    JsonValue(JsonObject obj) : data(std::move(obj)) {}

    bool is_null() const noexcept { return std::holds_alternative<std::nullptr_t>(data); }
    bool is_bool() const noexcept { return std::holds_alternative<bool>(data); }
    bool is_number() const noexcept { return std::holds_alternative<double>(data); }
    bool is_string() const noexcept { return std::holds_alternative<std::string>(data); }
    bool is_array() const noexcept { return std::holds_alternative<JsonArray>(data); }
    bool is_object() const noexcept { return std::holds_alternative<JsonObject>(data); }

    bool as_bool(bool fallback = false) const noexcept;
    double as_double(double fallback = 0.0) const noexcept;
    int as_int(int fallback = 0) const noexcept;
    int64_t as_int64(int64_t fallback = 0) const noexcept;
    std::string as_string(std::string_view fallback = {}) const;
    const JsonArray &as_array() const noexcept;
    const JsonObject &as_object() const noexcept;

    const JsonValue &field(std::string_view key) const noexcept;
};

bool parse_json(std::string_view text, JsonValue &out, std::string *error_out = nullptr);
std::string serialize_json(const JsonValue &val, bool pretty = true);

/** URL percent-encoding (RFC 3986 unreserved characters kept raw). */
std::string url_encode_component(std::string_view raw);

/** Lowercase ASCII helper (UTF-8 non-ASCII bytes preserved intact). */
std::string ascii_to_lower(std::string_view s);
std::string ascii_to_upper(std::string_view s);
std::string trim_ascii(std::string_view s);
/** DEF-13(a): display-time sanitizer for hostile tag text. Replaces C0/C1
 *  control characters (incl. \n \r \t that overflow single-height queue
 *  rows) with spaces and strips BiDi embedding/override/isolate/format
 *  characters (U+202E extension spoofing et al). UTF-8 aware; all other
 *  code points (CJK, emoji) pass through unchanged — font fallback for
 *  exotic scripts is best-effort at the render layer. */
std::string sanitize_display_text(std::string_view s);
bool ascii_iequals(std::string_view a, std::string_view b) noexcept;
bool ascii_istarts_with(std::string_view s, std::string_view prefix) noexcept;
bool ascii_iends_with(std::string_view s, std::string_view suffix) noexcept;
bool ascii_icontains(std::string_view haystack, std::string_view needle) noexcept;

/** Self-contained FIPS 180-4 SHA-256 lowercase 64-char hex digest. */
std::string sha256_hex_bytes(std::span<const uint8_t> bytes);

} // namespace zlaf::studio
