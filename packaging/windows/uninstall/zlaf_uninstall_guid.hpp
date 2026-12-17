#pragma once

// Windows Installer stores product/upgrade/component codes "packed" in the registry: the
// first three GUID groups reversed and every byte of the last two groups nibble-swapped,
// with braces and dashes removed.

#include <algorithm>
#include <cwctype>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace zlaf_uninstall {

inline std::wstring upper(std::wstring_view s) {
    std::wstring out(s);
    for (auto& c : out) c = static_cast<wchar_t>(std::towupper(c));
    return out;
}

// Accepts {8-4-4-4-12} with or without braces; returns upper-case "{...}".
inline std::optional<std::wstring> canonical_guid(std::wstring_view s) {
    if (s.size() == 38 && s.front() == L'{' && s.back() == L'}') s = s.substr(1, 36);
    if (s.size() != 36) return std::nullopt;
    for (size_t i = 0; i < s.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? s[i] != L'-' : !std::iswxdigit(s[i])) return std::nullopt;
    }
    return L"{" + upper(s) + L"}";
}

// The packing permutation is its own inverse.
inline std::wstring scramble_hex32(std::wstring_view h) {
    std::wstring p;
    p.reserve(32);
    auto reversed = [&](size_t pos, size_t len) {
        for (size_t i = pos + len; i-- > pos;) p += h[i];
    };
    reversed(0, 8);
    reversed(8, 4);
    reversed(12, 4);
    for (size_t i = 16; i < 32; i += 2) {
        p += h[i + 1];
        p += h[i];
    }
    return p;
}

inline std::wstring pack_guid(std::wstring_view canonical) {
    std::wstring hex;
    for (wchar_t c : canonical) {
        if (std::iswxdigit(c)) hex += static_cast<wchar_t>(std::towupper(c));
    }
    return hex.size() == 32 ? scramble_hex32(hex) : std::wstring();
}

inline std::optional<std::wstring> unpack_guid(std::wstring_view packed) {
    if (packed.size() != 32 || !std::all_of(packed.begin(), packed.end(), [](wchar_t c) { return std::iswxdigit(c) != 0; })) {
        return std::nullopt;
    }
    const std::wstring h = scramble_hex32(upper(packed));
    return std::format(L"{{{}-{}-{}-{}-{}}}", h.substr(0, 8), h.substr(8, 4), h.substr(12, 4), h.substr(16, 4), h.substr(20, 12));
}

}  // namespace zlaf_uninstall
