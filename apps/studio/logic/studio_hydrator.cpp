#include "logic/studio_hydrator.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_track_readout.hpp"

#include <cstdio>
#include <fstream>
#include <system_error>

namespace zlaf::studio {

namespace {

std::vector<uint8_t> read_file_bytes(const std::filesystem::path &p) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) return {};
    const auto sz = ifs.tellg();
    if (sz <= 0) return {};
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char *>(buf.data()), sz);
    if (!ifs) return {};
    return buf;
}

bool atomic_write_file_bytes(const std::filesystem::path &target, std::span<const uint8_t> bytes) {
    std::error_code ec;
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    std::filesystem::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        ofs.flush();
        if (!ofs) return false;
    }
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(target, ec);
        ec.clear();
        std::filesystem::rename(tmp, target, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    return true;
}

} // namespace

bool MetadataHydrator::upgrade_field(HydratedField &field, std::string_view value, MetaProvenance rank) {
    const std::string v = trim_ascii(value);
    if (rank == MetaProvenance::UserEdited) {
        const bool changed = (field.value != v) || (field.rank != MetaProvenance::UserEdited);
        field.value = v;
        field.rank = MetaProvenance::UserEdited;
        return changed;
    }
    if (v.empty()) return false;
    if (field.rank == MetaProvenance::UserEdited) return false;
    if (static_cast<int>(rank) < static_cast<int>(field.rank)) return false;
    if (field.value == v && field.rank == rank) return false;
    field.value = v;
    field.rank = rank;
    return true;
}

bool MetadataHydrator::upgrade_art(
    HydratedArtwork &art,
    std::span<const uint8_t> bytes,
    std::string_view source,
    MetaProvenance rank
) {
    if (bytes.empty()) return false;
    if (art.rank == MetaProvenance::UserEdited && rank != MetaProvenance::UserEdited) return false;
    if (static_cast<int>(rank) < static_cast<int>(art.rank)) return false;
    if (static_cast<int>(rank) == static_cast<int>(art.rank) && !art.bytes.empty() &&
        rank != MetaProvenance::UserEdited) {
        return false;
    }
    art.bytes.assign(bytes.begin(), bytes.end());
    art.source = std::string(source);
    art.rank = rank;
    return true;
}

HydratedTrackMeta MetadataHydrator::hydrate_from_local(std::string_view path, uint64_t generation_id) {
    HydratedTrackMeta out;
    out.generation_id = generation_id;
    if (generation_id != generation_) return out;

    const TrackMetadataInfo info = inspect_audio_tags_and_art(path);
    const auto fp = u8_to_path(path);
    upgrade_field(out.title, path_to_u8(fp.stem()), MetaProvenance::FilenameHeuristic);

    auto take_tag = [&](const char *key, HydratedField &field) {
        const std::string v = trim_ascii(info.tag_value(key));
        if (!v.empty()) {
            upgrade_field(field, v, MetaProvenance::EmbeddedTags);
        }
    };
    take_tag("title", out.title);
    take_tag("artist", out.artist);
    take_tag("album", out.album);
    take_tag("year", out.year);
    if (out.year.value.empty()) {
        take_tag("date", out.year);
    }

    if (!info.art_bytes.empty()) {
        const MetaProvenance r =
            (ascii_icontains(info.art_source, "Folder") || ascii_icontains(info.art_source, "7zart"))
                ? MetaProvenance::FolderArtHeuristic
                : MetaProvenance::EmbeddedTags;
        upgrade_art(out.art, info.art_bytes, info.art_source, r);
    } else {
        std::error_code ec;
        const auto sibling = std::filesystem::absolute(fp, ec).parent_path() / "cover.7zart";
        if (std::filesystem::is_regular_file(sibling, ec)) {
            uint8_t *pix = nullptr;
            size_t pix_len = 0;
            char mime[32]{};
            int32_t w = 0, h = 0;
            const std::string sib_u8 = path_to_u8(sibling);
            if (zlaf_decode_7zart_file(sib_u8.c_str(), &pix, &pix_len, mime, sizeof(mime), &w, &h) == ZLAF_OK &&
                pix && pix_len > 0) {
                upgrade_art(
                    out.art,
                    std::span<const uint8_t>(pix, pix_len),
                    "Sidecar 7ZART: cover.7zart",
                    MetaProvenance::FolderArtHeuristic
                );
                zlaf_free_buffer(pix);
            }
        }
    }
    return out;
}

bool MetadataHydrator::merge_online(
    HydratedTrackMeta &target,
    const OnlineMetadataCandidate &cand,
    std::span<const uint8_t> art_bytes,
    uint64_t generation_id
) {
    if (generation_id != generation_ || target.generation_id != generation_id) return false;
    bool changed = false;
    changed |= upgrade_field(target.title, cand.title, MetaProvenance::OnlineLookup);
    changed |= upgrade_field(target.artist, cand.artist, MetaProvenance::OnlineLookup);
    changed |= upgrade_field(target.album, cand.album, MetaProvenance::OnlineLookup);
    changed |= upgrade_field(target.year, cand.year, MetaProvenance::OnlineLookup);
    if (!art_bytes.empty()) {
        changed |= upgrade_art(target.art, art_bytes, cand.source + " art", MetaProvenance::OnlineLookup);
    }
    return changed;
}

void MetadataHydrator::mark_user_edited(
    HydratedTrackMeta &target,
    bool title,
    bool artist,
    bool album,
    bool year,
    bool art
) {
    if (title) target.title.rank = MetaProvenance::UserEdited;
    if (artist) target.artist.rank = MetaProvenance::UserEdited;
    if (album) target.album.rank = MetaProvenance::UserEdited;
    if (year) target.year.rank = MetaProvenance::UserEdited;
    if (art) target.art.rank = MetaProvenance::UserEdited;
}

std::string sha256_hex_of(std::span<const uint8_t> bytes) {
    if (bytes.empty()) return {};
    return sha256_hex_bytes(bytes);
}

std::vector<uint8_t> encode_cover_7zart_bytes(std::span<const uint8_t> image_bytes) {
    if (image_bytes.empty()) return {};
    constexpr uint32_t sr = 48000;
    constexpr uint16_t ch = 1;
    constexpr uint16_t sw = 2;
    std::vector<uint8_t> pcm(static_cast<size_t>(ch) * sw, 0);
    zlaf_encode_options_t opts{};
    opts.backend = ZLAF_BACKEND_V6_POTATO;
    opts.artwork_data = image_bytes.data();
    opts.artwork_len = image_bytes.size();
    uint8_t *out = nullptr;
    size_t out_len = 0;
    if (zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), ch, sw, sr, &opts, &out, &out_len, nullptr) != ZLAF_OK ||
        !out || out_len < 40) {
        zlaf_free_buffer(out);
        return {};
    }
    const uint32_t tlen =
        static_cast<uint32_t>(out[32]) |
        (static_cast<uint32_t>(out[33]) << 8) |
        (static_cast<uint32_t>(out[34]) << 16) |
        (static_cast<uint32_t>(out[35]) << 24);
    const uint32_t alen =
        static_cast<uint32_t>(out[36]) |
        (static_cast<uint32_t>(out[37]) << 8) |
        (static_cast<uint32_t>(out[38]) << 16) |
        (static_cast<uint32_t>(out[39]) << 24);
    std::vector<uint8_t> art;
    if (alen > 0 && 40ull + tlen + alen <= out_len) {
        art.assign(out + 40 + tlen, out + 40 + tlen + alen);
    }
    zlaf_free_buffer(out);
    return art;
}

std::string write_sidecar_7zart(
    std::string_view output_dir,
    std::span<const uint8_t> image_bytes,
    std::string_view album_hint,
    std::string *error_out
) {
    if (image_bytes.empty()) {
        if (error_out) *error_out = "No artwork bytes";
        return {};
    }
    std::error_code ec;
    const auto dir = u8_to_path(output_dir);
    if (!std::filesystem::exists(dir, ec) && !std::filesystem::create_directories(dir, ec)) {
        if (error_out) *error_out = "Cannot create output folder";
        return {};
    }
    const auto encoded = encode_cover_7zart_bytes(image_bytes);
    if (encoded.empty()) {
        if (error_out) *error_out = "Failed to encode 7ZART sidecar";
        return {};
    }
    const std::string new_sha = sha256_hex_of(encoded);
    std::string basename = "cover.7zart";
    std::filesystem::path target = dir / u8_to_path(basename);

    if (std::filesystem::exists(target, ec)) {
        const auto existing = read_file_bytes(target);
        if (!existing.empty() && sha256_hex_of(existing) == new_sha) {
            return basename;
        }
        char sanitized[160]{};
        const std::string album_trim = trim_ascii(album_hint);
        if (zlaf_sanitize_path_component(
                album_trim.empty() ? "album" : album_trim.c_str(), sanitized, sizeof(sanitized)
            ) != ZLAF_OK ||
            sanitized[0] == '\0') {
            std::snprintf(sanitized, sizeof(sanitized), "album");
        }
        std::string stem = sanitized;
        if (zlaf_validate_art_filename((stem + "_cover.7zart").c_str()) != ZLAF_OK) {
            stem = "album";
        }
        basename = stem + "_cover.7zart";
        target = dir / u8_to_path(basename);
        if (std::filesystem::exists(target, ec)) {
            const auto existing2 = read_file_bytes(target);
            if (!existing2.empty() && sha256_hex_of(existing2) == new_sha) {
                return basename;
            }
            bool found_slot = false;
            for (int suffix = 2; suffix <= 999; ++suffix) {
                const std::string cand_base = stem + "_cover_" + std::to_string(suffix) + ".7zart";
                if (zlaf_validate_art_filename(cand_base.c_str()) != ZLAF_OK) {
                    continue;
                }
                const auto cand_path = dir / u8_to_path(cand_base);
                if (!std::filesystem::exists(cand_path, ec)) {
                    basename = cand_base;
                    target = cand_path;
                    found_slot = true;
                    break;
                }
                const auto existing_n = read_file_bytes(cand_path);
                if (!existing_n.empty() && sha256_hex_of(existing_n) == new_sha) {
                    return cand_base;
                }
            }
            if (!found_slot) {
                if (error_out) *error_out = "Exhausted unique sidecar cover filenames in " + std::string(output_dir);
                return {};
            }
        }
    }

    if (!atomic_write_file_bytes(target, encoded)) {
        if (error_out) *error_out = "Atomic write failed for " + basename;
        return {};
    }
    return basename;
}

} // namespace zlaf::studio
