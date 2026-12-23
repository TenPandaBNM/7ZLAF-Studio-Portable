#pragma once

// CD rip workstream (0.0.6.1-beta6): toolkit-free port of DiscPage::rip()
// (apps/studio/zlaf_qt_pages.cpp). Other Slint workstreams should not need to edit this file.
// Online lookup may feed cover bytes through the Slint bridge setter; this module only embeds
// artwork that is already present on the job.

#include "logic/studio_types.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::studio {

enum class CdRipFormat {
    Wav = 0,
    SevenZlaf = 1,
    Both = 2
};

struct CdRipSelection {
    CdTrackEntry track;
    std::string title;
};

/** Fully resolved rip request. Settings and UI state are applied by the caller. */
struct CdRipJob {
    std::string device;
    int32_t audio_leadout_lba = 0;
    std::string musicbrainz_disc_id;
    std::string ctdb_toc;
    std::vector<CdTrackEntry> disc_tracks;
    std::vector<CdRipSelection> selected;
    std::string output_root;
    std::string artist;
    std::string album;
    std::string year;
    CdRipFormat format = CdRipFormat::Wav;
    bool fast_read = false;
    int read_offset_samples = 0;
    bool use_c2 = false;
    bool use_ctdb = false;
    bool save_log = true;
    bool auto_eject = false;
    bool embed_art = true;
    bool sidecar_art = false;
    std::vector<uint8_t> artwork;
    std::string encoder_backend;
    std::string compression_profile;
    bool single_file_album = false;
    bool use_v7 = false;
    int v7_chunk_ms = 0;       /* 0 -> 4000 ms (valid: 0/2000/4000/8000) */
    int v7_worker_threads = 0; /* 0 -> auto (effective cores), or 1/2/4/8 */
};

struct CdRipPlannedTrack {
    CdTrackEntry track;
    std::string title;
    std::string wav_path;
    std::string zlaf_path;
};

struct CdRipPlan {
    std::string album_dir;
    std::string log_path;
    std::string album_zlaf_path;
    std::vector<CdRipPlannedTrack> tracks;
};

struct CdRipOutcome {
    std::vector<std::string> created_files;
    std::string summary;
    std::string log_text;
    bool ejected = false;
};

/** `log_line` is false for high-frequency sector progress (status/percent only). */
using CdRipProgressFn = std::function<void(std::string_view message, int percent, bool log_line)>;

bool cd_rip_format_writes_wav(CdRipFormat format) noexcept;
bool cd_rip_format_writes_7zlaf(CdRipFormat format) noexcept;

std::string cd_album_subfolder_name(std::string_view album, std::string_view disc_id);
std::string cd_rip_track_filename(int track_number, bool is_7zlaf, std::string_view title);

/**
 * Resolve sanitized output paths and refuse duplicates or existing files.
 * Does not create directories and does not touch an optical drive.
 */
bool plan_cd_rip_outputs(const CdRipJob &job, CdRipPlan &out, std::string &error_out);

/**
 * Rip selected audio tracks to WAV and/or .7ZLAF.
 * Claims the optical drive, optionally runs CTDB verify/repair, embeds cover art when
 * `artwork` is non-empty and embed/sidecar is requested, and releases the drive on every exit.
 * Cancellation leaves already published tracks and deletes the in-progress staging directory.
 */
bool rip_selected_cd_tracks(
    const CdRipJob &job,
    CancellationToken &cancel,
    const CdRipProgressFn &progress,
    CdRipOutcome &out,
    std::string &error_out
);

}  // namespace zlaf::studio
