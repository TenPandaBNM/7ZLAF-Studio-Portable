#pragma once

#include "logic/studio_types.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::slint_v6 {

struct V6AlbumGroup {
    std::string album_key;
    std::string artist_key;
    std::string genre_key;
    std::string title;
    std::string artist;
    std::string year;
    std::string genre;
    std::string count_label;
    std::string length_label;
    int first_queue_index = -1;
    std::vector<int> queue_indices;
    int track_count = 0;
    double total_duration_sec = 0.0;
    bool playing = false;
    bool concept_sample = false;
    std::vector<uint8_t> cover_bytes;
};

struct V6MusicTrackEntry {
    int queue_index = -1;
    std::string track_label;
    std::string title;
    std::string artist;
    std::string length_label;
    std::string badge_text;
    bool is_album_track = false;
    bool playing = false;
    bool unresolved = false;
};

struct V6MusicAlbumSection {
    V6AlbumGroup album;
    std::vector<V6MusicTrackEntry> tracks;
};

struct V6GroupSummary {
    std::string name;
    std::string key;
    int album_count = 0;
    int track_count = 0;
    std::string album_count_label;
    std::string track_count_label;
    std::string count_label;
    bool playing = false;
    std::vector<uint8_t> cover_bytes;
};

struct V6PlaylistEntry {
    std::string name;
    std::string path;
    std::string format_label;
    std::string folder_label;
    int track_count = -1;
    std::string count_label;
    bool missing = false;
};

/** Trim ASCII whitespace and collapse internal whitespace runs to single spaces. */
std::string normalize_library_label(std::string_view raw);

/** Normalized case-insensitive grouping key (trimmed, collapsed whitespace, lowercased). */
std::string normalize_library_key(std::string_view raw);

enum class V6DemoPalette {
    Sunset,
    Teal,
    Magenta,
    Green,
    NightDrive,
    NorthernLight,
    GlassTides,
    AnalogSkies,
    MorningFog,
    Evergreen,
    DesertBloom,
    CityPulse,
    OceanMind,
    AutumnPaths,
    SilentPeaks,
};

struct V6MultiAlbumFixture {
    std::vector<std::filesystem::path> track_paths;
    std::filesystem::path primary_album_path;
};

/**
 * Group real AudioQueue items into V6 album cards with accurate track count pluralization,
 * normalized grouping (single "Unknown Album" group regardless of artist or whitespace),
 * formatted durations, optional case-insensitive search filtering (matching album title,
 * artist, genre, year, or any contained track title/artist), deterministic sorting,
 * real cover art extraction (never fabricating art for real no-artwork tracks), and optional
 * clearly marked concept preview albums.
 *
 * sort_mode:
 *   < 0 : discovery order
 *     0 : Album A-Z
 *     1 : Artist A-Z
 *     2 : Genre A-Z
 *     3 : Year descending
 *     4 : Track count descending
 *     5 : Length descending
 */
std::vector<V6AlbumGroup> build_v6_album_groups(
    const zlaf::studio::AudioQueue &queue,
    int active_queue_idx,
    std::string_view search_query,
    int sort_mode,
    bool include_concept_preview,
    double active_track_duration_sec = 0.0
);

/**
 * Build full Music view sections: every queued track grouped under its normalized album,
 * carrying album cover art bytes, track numbers, badges, and formatted lengths. Live search
 * keeps an album if its metadata matches (all tracks shown) or keeps only matching tracks.
 */
std::vector<V6MusicAlbumSection> build_v6_music_sections(
    const zlaf::studio::AudioQueue &queue,
    int active_queue_idx,
    std::string_view search_query,
    int sort_mode,
    double active_track_duration_sec = 0.0
);

/** Group real album groups by normalized artist (empty -> "Unknown Artist"). */
std::vector<V6GroupSummary> build_v6_artist_groups(
    const std::vector<V6AlbumGroup> &albums,
    std::string_view search_query
);

/** Group real album groups by normalized genre (empty -> "Unknown Genre"). */
std::vector<V6GroupSummary> build_v6_genre_groups(
    const std::vector<V6AlbumGroup> &albums,
    std::string_view search_query
);

/** Filter a full album list down to a single artist_key or genre_key plus optional search query. */
std::vector<V6AlbumGroup> filter_v6_albums_by_group(
    const std::vector<V6AlbumGroup> &albums,
    std::string_view group_kind, /* "artist" or "genre" */
    std::string_view group_key,
    std::string_view search_query
);

/**
 * Discover `.zlafpl`, `.m3u8`, and `.m3u` playlists across bounded user/library directories
 * (session playlist paths, extra_dirs, and queued track parent folders / Playlists subfolders).
 */
std::vector<V6PlaylistEntry> discover_v6_playlists(
    const zlaf::studio::AudioQueue &queue,
    const std::vector<std::string> &extra_dirs,
    const std::vector<std::string> &session_paths,
    std::string_view search_query
);

/**
 * Generate a self-contained valid RGB PNG using uncompressed DEFLATE stored blocks,
 * IEEE CRC-32, and Adler-32. Saturated gradients and subtle horizon geometry yield
 * deterministic primary/secondary hues from sample_art_tint().
 */
std::vector<uint8_t> make_v6_cover_png(
    V6DemoPalette palette,
    uint32_t width = 256,
    uint32_t height = 256
);

/**
 * Build real playable .7ZLAF files on disk for V6 screenshot verification.
 *
 * Primary album (`Lossless_Horizons_Album.7zlaf`, stored at `out.primary_album_path` and
 * `out.track_paths[0]`) is packed as a real 6-track `.7ZLAF v6` single-file gapless album
 * container via `zlaf_album_pack_files()` with ReplayGain 2.0 tags and in-place Tier 1
 * artwork attachment via `zlaf_album_edit_inplace()`. Secondary single-track albums are
 * appended to `out.track_paths` after `out.primary_album_path`.
 *
 * Supported modes:
 *   "full" / "sunset" : 12 real albums (Lossless Horizons [6-track v6 album, Sunset] + 11 singles)
 *   "album-mode"      : 12 real albums with ~1s tracks + Track 3 custom Teal per-track cover override
 *   "teal"            : 12 real albums with Teal primary cover art
 *   "magenta"         : 12 real albums with Magenta primary cover art
 *   "green"           : 12 real albums with Green primary cover art
 *   "small-2"         : 2 real albums (Lossless Horizons [6-track v6 album, Sunset] + Night Drive)
 *   "no-artwork"      : 12 real albums with NO embedded cover artwork on primary or secondary albums
 */
bool build_v6_screenshot_library_fixture(
    const std::filesystem::path &dir,
    std::string_view mode,
    V6MultiAlbumFixture &out,
    std::string &err_out
);

struct V6LibraryFolderTreeEntry {
    std::string rel_path;
    bool is_dir = false;
    uint64_t size_bytes = 0;
    std::string role;
    std::string detail;
};

struct V6LibraryFolderTestReport {
    std::filesystem::path chosen_root;
    std::filesystem::path unpacked_sibling_root;
    std::vector<V6LibraryFolderTreeEntry> entries;
    int queued_tracks = 0;
    int album_groups = 0;
    int playlist_reloaded_tracks = 0;
    int hidden_files_found = 0;
    int total_files = 0;
    uint64_t total_bytes = 0;
    std::vector<std::string> album_summaries;
    bool ok = false;
    std::string error;
};

/**
 * Create a realistic user-chosen music library tree inside `<sandbox_root>/ChosenMusicLibrary/`
 * (plus a sibling `<sandbox_root>/Unpacked_Album_Check/` fast-unpack verification copy) using
 * 7ZLAF Studio's real C/C++ APIs, ingest via `AudioQueue::add_folder(..., true)`, verify grouping,
 * playlists, fast unpack, and zero hidden/DB files inside the user's folder.
 */
bool run_v6_user_folder_library_structure_test(
    const std::filesystem::path &sandbox_root,
    V6LibraryFolderTestReport &report_out,
    std::string &err_out
);

/**
 * Format a `V6LibraryFolderTestReport` as a clean human-readable Markdown report including
 * summary metrics, grouped album tiles, and the sorted directory/file table.
 */
std::string format_v6_library_folder_report_markdown(
    const V6LibraryFolderTestReport &report
);

} // namespace zlaf::slint_v6
