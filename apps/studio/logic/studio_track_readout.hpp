#pragma once

#include "logic/studio_types.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::studio {

/* Supported audio extensions & encoder backend specs */
const std::vector<std::string> &supported_audio_extensions();
bool is_supported_audio_extension(std::string_view path);

const std::vector<EncoderBackendSpec> &encoder_backend_specs();
EncoderBackendSpec v7_encoder_backend_spec();
std::vector<EncoderBackendSpec> encoder_backend_specs_for_ui(bool include_v7);
EncoderBackendSpec get_encoder_backend_spec(std::string_view id_or_alias);
std::string normalize_encoder_backend_id(
    std::string_view raw,
    bool *was_invalid = nullptr,
    std::string *warning_out = nullptr
);
std::string resolve_effective_encoder_profile(std::string_view backend_id, std::string_view ui_profile);
std::string format_encoder_budget_notice(std::string_view backend_id);
bool is_v6_encoder_backend(std::string_view backend_id);
std::string encoder_generation_ui_label(std::string_view backend_id);
std::string encoder_container_ui_label(std::string_view backend_id = {});

/* Track readout & size / bitrate formatters */
std::string fmt_size_auto(uint64_t num_bytes);
std::string format_channel_layout_label(uint16_t channels);
std::string format_sample_rate_readout(uint32_t sample_rate_hz);
std::string join_middle_dots(const std::vector<std::string> &parts);
std::string format_track_codec_line(const TrackMetadataInfo &meta, bool is_7zlaf_track);
std::string format_track_size_metrics(const TrackMetadataInfo &meta);
void finalize_track_derived_metrics(TrackMetadataInfo &info);
void enrich_track_file_metrics(TrackMetadataInfo &info, std::string_view path);

/* Hardware audio device inventory & optical drive lock */
std::vector<AudioEndpointChoice> enumerate_audio_endpoints();

std::string normalize_optical_device_id(std::string_view device);
std::string optical_drive_owner(std::string_view device);
bool try_claim_optical_drive(
    std::string_view device,
    std::string_view owner,
    std::string *busy_owner_out = nullptr
);
void release_optical_drive(std::string_view device, std::string_view owner);

/**
 * Discogs personal access token (Settings > Metadata). Empty disables the "discogs"
 * provider and drops Discogs from "auto" / "cd_all". Never logged.
 */
void set_discogs_user_token(std::string_view token);
bool discogs_token_configured();

/* Online metadata search, MusicBrainz DiscID lookup, and tag/art inspection.
   provider: "musicbrainz", "itunes", "discogs", "auto" (all three), "cd_toc", "cd_all". */
std::vector<OnlineMetadataCandidate> search_online_metadata(
    std::string_view query,
    std::string_view mode,
    std::string_view provider,
    const CdDiscToc *toc,
    CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress,
    const OnlineMetadataSearchHints *hints = nullptr
);
std::vector<uint8_t> download_first_available_artwork(
    const std::vector<std::string> &urls,
    CancellationToken &cancel
);
OnlineMetadataCandidate lookup_cd_disc_online(
    const CdDiscToc &toc,
    CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress
);
TrackMetadataInfo inspect_audio_tags_and_art(std::string_view path);
bool resolve_sidecar_7zart_artwork(
    std::string_view track_path,
    TrackMetadataInfo &info,
    bool decode_pixels = true
);
/* Another track in the same folder already carries this album's embedded cover. */
bool resolve_sibling_album_artwork(std::string_view track_path, TrackMetadataInfo &info);
/* Display-only cover when the file and its folder have no artwork.
   Ranked MusicBrainz Cover Art Archive + iTunes search. Does not write the file. */
std::vector<uint8_t> fetch_album_cover_for_display(
    std::string_view artist,
    std::string_view album,
    std::string_view title,
    int32_t duration_ms,
    CancellationToken &cancel
);

} // namespace zlaf::studio
