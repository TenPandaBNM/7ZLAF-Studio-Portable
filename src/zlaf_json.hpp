#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace zlaf::json {

enum class Type {
    Null,
    Bool,
    Int,
    UInt,
    Double,
    String,
    Array,
    Object
};

struct Value {
    using Array = std::vector<Value>;
    using Object = std::map<std::string, Value>;

    Type type = Type::Null;
    bool bool_val = false;
    int64_t int_val = 0;
    uint64_t uint_val = 0;
    double double_val = 0.0;
    std::string string_val;
    Array array_val;
    Object object_val;

    static Value make_null() { return Value{}; }
    static Value make_bool(bool b) { Value v; v.type = Type::Bool; v.bool_val = b; return v; }
    static Value make_int(int64_t i) { Value v; v.type = Type::Int; v.int_val = i; v.double_val = static_cast<double>(i); return v; }
    static Value make_uint(uint64_t u) { Value v; v.type = Type::UInt; v.uint_val = u; v.double_val = static_cast<double>(u); return v; }
    static Value make_double(double d) { Value v; v.type = Type::Double; v.double_val = d; return v; }
    static Value make_string(std::string s) { Value v; v.type = Type::String; v.string_val = std::move(s); return v; }
    static Value make_array(Array a = {}) { Value v; v.type = Type::Array; v.array_val = std::move(a); return v; }
    static Value make_object(Object o = {}) { Value v; v.type = Type::Object; v.object_val = std::move(o); return v; }

    bool is_null() const noexcept { return type == Type::Null; }
    bool is_bool() const noexcept { return type == Type::Bool; }
    bool is_int() const noexcept { return type == Type::Int || type == Type::UInt; }
    bool is_number() const noexcept { return type == Type::Int || type == Type::UInt || type == Type::Double; }
    bool is_string() const noexcept { return type == Type::String; }
    bool is_array() const noexcept { return type == Type::Array; }
    bool is_object() const noexcept { return type == Type::Object; }

    const Value *find(std::string_view key) const noexcept {
        if (type != Type::Object) return nullptr;
        auto it = object_val.find(std::string(key));
        return (it == object_val.end()) ? nullptr : &it->second;
    }

    bool as_uint64(uint64_t &out, uint64_t min_v = 0, uint64_t max_v = UINT64_MAX) const noexcept {
        if (type == Type::UInt) {
            if (uint_val < min_v || uint_val > max_v) return false;
            out = uint_val;
            return true;
        }
        if (type == Type::Int) {
            if (int_val < 0) return false;
            uint64_t u = static_cast<uint64_t>(int_val);
            if (u < min_v || u > max_v) return false;
            out = u;
            return true;
        }
        return false;
    }

    bool as_double(double &out) const noexcept {
        if (type == Type::Double) { out = double_val; return true; }
        if (type == Type::Int) { out = static_cast<double>(int_val); return true; }
        if (type == Type::UInt) { out = static_cast<double>(uint_val); return true; }
        return false;
    }
};

/* Non-throwing RFC 8259 recursive-descent parser with depth limit */
bool parse(std::string_view text, Value &out, std::string &err_out, int max_depth = 64) noexcept;

/* Deterministic serializer (object keys emitted in std::map sorted order) */
std::string serialize(const Value &val, bool pretty = true) noexcept;

/* Strict validator for 7ZLAF\x06 manifest (schema_version=1, additionalProperties: false) */
bool validate_album_manifest(const Value &root, std::string &err_out) noexcept;

} // namespace zlaf::json
