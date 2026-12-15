#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf {

class Sha256 {
public:
    Sha256() noexcept;
    void update(const uint8_t *data, size_t len) noexcept;
    std::array<uint8_t, 32> finalize() noexcept;
    std::string finalize_hex() noexcept;

    static std::string hex_of(const uint8_t *data, size_t len) noexcept;

private:
    void transform(const uint8_t block[64]) noexcept;
    uint64_t total_bits_ = 0;
    std::array<uint32_t, 8> state_{};
    std::array<uint8_t, 64> buf_{};
    size_t buf_len_ = 0;
};

std::string detect_image_mime(const uint8_t *data, size_t len);

/* Minimal RFC 8259 flat string-valued JSON map parser & writer for .7ZLAF tags */
using TagMap = std::map<std::string, std::string>;

bool parse_flat_json_object(std::string_view json_text, TagMap &out_map);
std::string serialize_flat_json_object(const TagMap &tags);

TagMap apply_v6_provenance_tags(const TagMap &input_tags, std::string_view canonical_backend);
TagMap preserve_existing_v6_provenance_tags(const TagMap &existing_tags, const TagMap &updated_tags);
bool resolve_stored_v6_provenance(const TagMap &tags, std::string &backend_id, std::string &mode_label);

/* UTF-8 filesystem helpers (handles UTF-8 paths cleanly on Windows & POSIX) */
std::filesystem::path path_from_utf8(const char *utf8_path);
inline std::string path_to_utf8(const std::filesystem::path &path) {
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
}
bool read_file_bytes(const std::filesystem::path &path, std::vector<uint8_t> &out);
bool write_file_bytes_atomic(const std::filesystem::path &path, const uint8_t *data, size_t len, bool overwrite, int &err_code);
bool find_folder_cover_art(
    const std::filesystem::path &file_or_dir,
    std::vector<uint8_t> &out_bytes,
    std::string &out_filename,
    std::string &out_mime
);

} // namespace zlaf
