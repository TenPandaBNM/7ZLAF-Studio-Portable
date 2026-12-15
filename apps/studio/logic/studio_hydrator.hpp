#pragma once

#include "logic/studio_types.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::studio {

class MetadataHydrator {
public:
    MetadataHydrator() = default;

    uint64_t current_generation() const noexcept { return generation_; }
    uint64_t begin_session() noexcept { return ++generation_; }
    void bump_generation() noexcept { ++generation_; }

    static bool upgrade_field(HydratedField &field, std::string_view value, MetaProvenance rank);
    static bool upgrade_art(
        HydratedArtwork &art,
        std::span<const uint8_t> bytes,
        std::string_view source,
        MetaProvenance rank
    );

    HydratedTrackMeta hydrate_from_local(std::string_view path, uint64_t generation_id);
    bool merge_online(
        HydratedTrackMeta &target,
        const OnlineMetadataCandidate &cand,
        std::span<const uint8_t> art_bytes,
        uint64_t generation_id
    );
    static void mark_user_edited(
        HydratedTrackMeta &target,
        bool title,
        bool artist,
        bool album,
        bool year,
        bool art
    );

private:
    uint64_t generation_ = 0;
};

std::string sha256_hex_of(std::span<const uint8_t> bytes);
std::vector<uint8_t> encode_cover_7zart_bytes(std::span<const uint8_t> image_bytes);

/**
 * Write cover.7zart (or sanitized <album>_cover.7zart / <album>_cover_N.7zart on SHA mismatch)
 * atomically into output_dir. Returns validated basename or empty string on error.
 */
std::string write_sidecar_7zart(
    std::string_view output_dir,
    std::span<const uint8_t> image_bytes,
    std::string_view album_hint,
    std::string *error_out = nullptr
);

} // namespace zlaf::studio
