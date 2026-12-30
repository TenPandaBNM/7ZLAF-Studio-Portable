#include "logic/studio_cd_rip.hpp"

#include "logic/studio_hydrator.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_track_readout.hpp"
#include "zlaf/zlaf_core.h"
#include "zlaf/zlaf_v7.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <utility>

namespace zlaf::studio {
namespace {

std::string iso_utc_now() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    char buf[40];
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm) == 0) {
        return "unknown-time";
    }
    return buf;
}

std::string local_stamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char buf[32];
    if (std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm) == 0) {
        return "00000000-000000";
    }
    return buf;
}

std::string sanitize_component(std::string_view text) {
    const std::string in(text);
    char out[512];
    if (zlaf_sanitize_path_component(in.c_str(), out, sizeof(out)) != ZLAF_OK || out[0] == '\0') {
        return {};
    }
    return out;
}

void copy_field(char *dst, size_t cap, std::string_view src) {
    if (dst == nullptr || cap == 0) {
        return;
    }
    const size_t n = std::min(cap - 1, src.size());
    if (n > 0) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

std::string tags_json_for(
    std::string_view title,
    std::string_view artist,
    std::string_view album,
    std::string_view year,
    int track_number
) {
    JsonObject obj;
    const std::string title_s = trim_ascii(title);
    const std::string artist_s = trim_ascii(artist);
    const std::string album_s = trim_ascii(album);
    const std::string year_s = trim_ascii(year);
    if (!title_s.empty()) {
        obj["title"] = title_s;
    }
    if (!artist_s.empty()) {
        obj["artist"] = artist_s;
    }
    if (!album_s.empty()) {
        obj["album"] = album_s;
    }
    if (!year_s.empty()) {
        obj["year"] = year_s;
    }
    obj["tracknumber"] = std::to_string(track_number);
    return serialize_json(JsonValue(std::move(obj)), false);
}

std::string path_key(const std::filesystem::path &path) {
    return ascii_to_lower(path_to_u8(path));
}

int parse_trailing_percent(std::string_view message) {
    const auto close = message.rfind("%)");
    const auto open = message.rfind('(');
    if (open == std::string_view::npos || close == std::string_view::npos || close <= open + 1) {
        return -1;
    }
    int value = 0;
    const std::string number(message.substr(open + 1, close - open - 1));
    try {
        value = std::stoi(number);
    } catch (...) {
        return -1;
    }
    return std::clamp(value, 0, 100);
}

struct StageDir {
    std::filesystem::path path;
    ~StageDir() {
        if (!path.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    }
};

struct DriveClaim {
    std::string device;
    bool held = false;
    ~DriveClaim() {
        if (held) {
            release_optical_drive(device, "CD rip");
        }
    }
};

std::string ctdb_toc_string(const CdRipJob &job) {
    const std::string given = trim_ascii(job.ctdb_toc);
    if (!given.empty()) {
        return given;
    }
    std::string built;
    for (const auto &track : job.disc_tracks) {
        if (!built.empty()) {
            built.push_back(':');
        }
        built += std::to_string(track.start_lba);
    }
    if (!built.empty()) {
        built.push_back(':');
    }
    built += std::to_string(job.audio_leadout_lba);
    return built;
}

bool remove_file(const std::filesystem::path &path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return !ec;
}

void resolve_raw_art_bytes(
    const std::vector<uint8_t> &artwork,
    std::vector<uint8_t> &decoded_scratch,
    const uint8_t *&out_ptr,
    size_t &out_len
) {
    out_ptr = artwork.data();
    out_len = artwork.size();
    if (out_len >= 6 && std::memcmp(out_ptr, "7ZART", 5) == 0) {
        uint8_t *dec_pix = nullptr;
        size_t dec_len = 0;
        if (zlaf_decode_7zart_buffer(out_ptr, out_len, &dec_pix, &dec_len, nullptr, 0, nullptr, nullptr) == ZLAF_OK &&
            dec_pix && dec_len > 0) {
            decoded_scratch.assign(dec_pix, dec_pix + dec_len);
            out_ptr = decoded_scratch.data();
            out_len = decoded_scratch.size();
        }
        if (dec_pix) {
            zlaf_free_buffer(dec_pix);
        }
    }
}

enum class Step { Ok, Failed, Cancelled };

Step publish_staged_track(
    const CdRipJob &job,
    const CdRipPlannedTrack &planned,
    const std::filesystem::path &stage_wav,
    const zlaf_cd_rip_result_t &stats,
    std::string_view sidecar_basename,
    CancellationToken &cancel,
    std::vector<std::string> &created,
    std::string &log_line,
    std::string &error_out
) {
    const std::string stage_u8 = path_to_u8(stage_wav);
    const bool want_wav = cd_rip_format_writes_wav(job.format);
    const bool want_7z = cd_rip_format_writes_7zlaf(job.format);
    const bool have_art = !job.artwork.empty();
    const std::string tags_json = tags_json_for(
        planned.title, job.artist, job.album, job.year, planned.track.track_number
    );
    const std::string sidecar_base(sidecar_basename);

    auto fail_cleanup = [&](const std::filesystem::path &extra) {
        if (!extra.empty()) {
            remove_file(extra);
        }
        remove_file(stage_wav);
    };

    if (want_7z) {
        if (cancel.is_cancelled()) {
            fail_cleanup({});
            return Step::Cancelled;
        }
        const std::string backend = job.encoder_backend.empty() ? std::string(ZLAF_BACKEND_V6_STANDARD) : job.encoder_backend;
        const std::string profile = job.compression_profile.empty() ? std::string("Fast") : job.compression_profile;
        const auto dst = u8_to_path(planned.zlaf_path);
        int rc = ZLAF_OK;
        char v7_err[512]{};
        if (job.use_v7) {
            zlaf_v7_encode_options_t v7opts{};
            zlaf_v7_default_encode_options(&v7opts);
            v7opts.chunk_duration_ms = static_cast<uint32_t>(normalize_v7_chunk_ms(job.v7_chunk_ms));
            zlaf_worker_budget_t budget{};
            zlaf_resolve_worker_budget(backend.c_str(), zlaf_detect_hwi_logical_cpus(), 0, 0, 0, 0, &budget);
            v7opts.worker_threads = normalize_v7_decode_workers(job.v7_worker_threads);
            if (v7opts.worker_threads <= 0) {
                v7opts.worker_threads = std::max<int32_t>(1, budget.effective_workers);
            }
            v7opts.is_album = 0;
            v7opts.compute_replaygain = 1;
            v7opts.overwrite = 1;
            v7opts.verify_after_encode = 1;
            v7opts.backend = backend.c_str();
            v7opts.profile_name = profile.c_str();
            v7opts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
            std::vector<uint8_t> raw_art;
            const bool sidecar_written = !sidecar_base.empty();
            if (have_art && job.embed_art && !sidecar_written) {
                const uint8_t *art_ptr = nullptr;
                size_t art_len = 0;
                resolve_raw_art_bytes(job.artwork, raw_art, art_ptr, art_len);
                v7opts.artwork_data = art_ptr;
                v7opts.artwork_len = art_len;
            }
            v7opts.cancel_flag = &cancel.c_flag;

            zlaf_v7_encode_stats_t v7stats{};
            rc = zlaf_v7_encode_wav_to_file(
                stage_u8.c_str(), planned.zlaf_path.c_str(), &v7opts, &v7stats, v7_err, sizeof(v7_err)
            );
        } else {
            zlaf_encode_options_t opts{};
            opts.backend = backend.c_str();
            opts.classic_profile = profile.c_str();
            opts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
            if (have_art && (job.embed_art || job.sidecar_art)) {
                opts.artwork_data = job.artwork.data();
                opts.artwork_len = job.artwork.size();
            }
            if (!sidecar_base.empty()) {
                opts.art_file = sidecar_base.c_str();
            }
            opts.cancel_flag = &cancel.c_flag;
            opts.source_path = stage_u8.c_str();
            opts.cd_track_number = planned.track.track_number;

            zlaf_encode_stats_t estats{};
            rc = zlaf_encode_wav_to_v5_file(stage_u8.c_str(), planned.zlaf_path.c_str(), 0, &opts, &estats);
        }
        if (rc != ZLAF_OK) {
            fail_cleanup(dst);
            if (cancel.is_cancelled() || rc == ZLAF_ERR_CANCELLED) {
                return Step::Cancelled;
            }
            error_out = std::string(".7ZLAF") + (job.use_v7 ? " v7" : "") + " encode failed on track " +
                        std::to_string(planned.track.track_number) + " (" +
                        (v7_err[0] ? std::string(v7_err) : std::string(zlaf_status_message(rc))) + ").";
            return Step::Failed;
        }
        created.push_back(planned.zlaf_path);
    }

    if (want_wav) {
        zlaf_media_tags_t tags{};
        copy_field(tags.title, sizeof(tags.title), planned.title);
        copy_field(tags.artist, sizeof(tags.artist), job.artist);
        copy_field(tags.album, sizeof(tags.album), job.album);
        copy_field(tags.year, sizeof(tags.year), job.year);
        copy_field(tags.track_number, sizeof(tags.track_number), std::to_string(planned.track.track_number));
        const bool apply_art = job.embed_art && have_art;
        if (apply_art) {
            tags.artwork_data = const_cast<uint8_t *>(job.artwork.data());
            tags.artwork_len = job.artwork.size();
        }
        const int tag_rc = zlaf_write_media_tags(stage_u8.c_str(), &tags, 1, apply_art ? 1 : 0, 0);
        tags.artwork_data = nullptr;
        if (tag_rc != ZLAF_OK) {
            if (want_7z) {
                remove_file(u8_to_path(planned.zlaf_path));
                if (!created.empty() && created.back() == planned.zlaf_path) {
                    created.pop_back();
                }
            }
            fail_cleanup({});
            error_out = std::string("Failed writing WAV metadata/artwork on track ") +
                        std::to_string(planned.track.track_number) + " (" + zlaf_status_message(tag_rc) + ").";
            return Step::Failed;
        }
        std::error_code ec;
        std::filesystem::rename(stage_wav, u8_to_path(planned.wav_path), ec);
        if (ec) {
            if (want_7z) {
                remove_file(u8_to_path(planned.zlaf_path));
                if (!created.empty() && created.back() == planned.zlaf_path) {
                    created.pop_back();
                }
            }
            fail_cleanup({});
            error_out = "Could not publish WAV output: " + planned.wav_path;
            return Step::Failed;
        }
        created.push_back(planned.wav_path);
    } else {
        remove_file(stage_wav);
    }

    char crc[16];
    std::snprintf(crc, sizeof(crc), "%08X", static_cast<unsigned>(stats.crc32));
    std::string names;
    if (want_wav) {
        names = path_to_u8(u8_to_path(planned.wav_path).filename());
    }
    if (want_7z) {
        if (!names.empty()) {
            names += " + ";
        }
        names += path_to_u8(u8_to_path(planned.zlaf_path).filename());
    }
    char line[640];
    std::snprintf(
        line,
        sizeof(line),
        "Track %02d: %s; sectors %d; CRC32 0x%s; retries %d; C2 stitched %d",
        planned.track.track_number,
        names.c_str(),
        stats.sectors_ripped,
        crc,
        stats.retries,
        stats.c2_stitched_sectors
    );
    log_line = line;
    return Step::Ok;
}

Step publish_single_file_album_tracks(
    const CdRipJob &job,
    const CdRipPlan &plan,
    const std::vector<std::filesystem::path> &staged_wavs,
    const std::vector<zlaf_cd_rip_result_t> &track_stats,
    CancellationToken &cancel,
    const std::function<void(const std::string &, int, bool)> &note,
    std::vector<std::string> &created,
    std::string &error_out
) {
    const size_t n = plan.tracks.size();
    if (n == 0 || staged_wavs.size() != n || track_stats.size() != n) {
        error_out = "Internal CD rip state mismatch while staging album container.";
        return Step::Failed;
    }
    const bool want_wav = cd_rip_format_writes_wav(job.format);
    const bool have_art = !job.artwork.empty();

    auto cleanup_all_staged = [&]() {
        for (const auto &w : staged_wavs) {
            remove_file(w);
        }
    };

    if (cancel.is_cancelled()) {
        cleanup_all_staged();
        return Step::Cancelled;
    }

    const std::string backend = job.encoder_backend.empty() ? std::string(ZLAF_BACKEND_V6_STANDARD) : job.encoder_backend;
    const std::string profile = job.compression_profile.empty() ? std::string("Fast") : job.compression_profile;
    zlaf_worker_budget_t budget{};
    zlaf_resolve_worker_budget(backend.c_str(), zlaf_detect_hwi_logical_cpus(), 0, 0, 0, 0, &budget);

    std::vector<std::string> wav_u8(n);
    std::vector<const char *> wav_ptrs(n);
    std::vector<zlaf_album_track_info_t> track_overrides(n);
    for (size_t i = 0; i < n; ++i) {
        wav_u8[i] = path_to_u8(staged_wavs[i]);
        wav_ptrs[i] = wav_u8[i].c_str();
        std::memset(&track_overrides[i], 0, sizeof(zlaf_album_track_info_t));
        track_overrides[i].index = static_cast<uint32_t>(std::max(1, plan.tracks[i].track.track_number));
        copy_field(track_overrides[i].title, sizeof(track_overrides[i].title), plan.tracks[i].title);
        copy_field(track_overrides[i].artist, sizeof(track_overrides[i].artist), trim_ascii(job.artist));
    }

    zlaf_album_metadata_t album_meta{};
    const std::string resolved_album = trim_ascii(job.album).empty()
                                           ? cd_album_subfolder_name(job.album, job.musicbrainz_disc_id)
                                           : trim_ascii(job.album);
    copy_field(album_meta.album, sizeof(album_meta.album), resolved_album);
    copy_field(album_meta.album_artist, sizeof(album_meta.album_artist), trim_ascii(job.artist));
    copy_field(album_meta.release_date, sizeof(album_meta.release_date), trim_ascii(job.year));
    album_meta.has_disc_number = 1;
    album_meta.disc_number = 1;

    struct PackProgCtx {
        const std::function<void(const std::string &, int, bool)> *note = nullptr;
    } pack_prog_ctx{&note};

    char perr[512]{};
    const auto album_dst = u8_to_path(plan.album_zlaf_path);
    int rc = ZLAF_OK;
    if (job.use_v7) {
        zlaf_v7_encode_options_t v7opts{};
        zlaf_v7_default_encode_options(&v7opts);
        v7opts.chunk_duration_ms = static_cast<uint32_t>(normalize_v7_chunk_ms(job.v7_chunk_ms));
        v7opts.worker_threads = normalize_v7_decode_workers(job.v7_worker_threads);
        if (v7opts.worker_threads <= 0) {
            v7opts.worker_threads = std::max<int32_t>(1, budget.effective_workers);
        }
        v7opts.is_album = 1;
        v7opts.compute_replaygain = 1;
        v7opts.overwrite = 0;
        v7opts.verify_after_encode = 1;
        v7opts.backend = backend.c_str();
        v7opts.profile_name = profile.c_str();
        std::vector<uint8_t> raw_art;
        if (job.embed_art && !job.sidecar_art && have_art) {
            const uint8_t *art_ptr = nullptr;
            size_t art_len = 0;
            resolve_raw_art_bytes(job.artwork, raw_art, art_ptr, art_len);
            v7opts.artwork_data = art_ptr;
            v7opts.artwork_len = art_len;
        }
        v7opts.cancel_flag = &cancel.c_flag;
        v7opts.progress_cb = [](const char *msg, void *ud) {
            auto *ctx = static_cast<PackProgCtx *>(ud);
            if (!ctx || !ctx->note || !(*ctx->note) || !msg || msg[0] == '\0') {
                return;
            }
            (*ctx->note)(std::string(msg), 97, true);
        };
        v7opts.progress_user_data = &pack_prog_ctx;

        note("Packing " + std::to_string(n) + " track(s) into single-file 7ZLAF v7 Album container with ReplayGain 2.0...", 97, true);
        zlaf_v7_encode_stats_t v7stats{};
        rc = zlaf_v7_pack_wav_files(
            wav_ptrs.data(),
            n,
            plan.album_zlaf_path.c_str(),
            &album_meta,
            track_overrides.data(),
            &v7opts,
            &v7stats,
            perr,
            sizeof(perr)
        );
    } else {
        zlaf_album_pack_options_t popts{};
        popts.chunk_frames = ZLAF_V6_DEFAULT_CHUNK_FRAMES;
        popts.worker_threads = std::max<int32_t>(1, budget.effective_workers);
        popts.compression_level = ascii_iequals(profile, "Insane") ? 9 : (ascii_iequals(profile, "Aggressive") ? 7 : 6);
        popts.use_lms = 1;
        popts.use_xz = 1;
        popts.keep_htoa = 0;
        popts.compute_replaygain = 1;
        popts.overwrite = 0;
        popts.force_comp_flags = -1;
        popts.force_submode = -1;
        popts.profile_name = backend.c_str();
        popts.cancel_flag = &cancel.c_flag;
        popts.progress_cb = [](const char *msg, void *ud) {
            auto *ctx = static_cast<PackProgCtx *>(ud);
            if (!ctx || !ctx->note || !(*ctx->note) || !msg || msg[0] == '\0') {
                return;
            }
            (*ctx->note)(std::string(msg), 97, true);
        };
        popts.progress_user_data = &pack_prog_ctx;

        note("Packing " + std::to_string(n) + " track(s) into single-file 7ZLAF v6 Album container with ReplayGain 2.0...", 97, true);
        rc = zlaf_album_pack_files(
            wav_ptrs.data(),
            n,
            plan.album_zlaf_path.c_str(),
            &album_meta,
            track_overrides.data(),
            &popts,
            perr,
            sizeof(perr)
        );
    }
    if (rc != ZLAF_OK) {
        remove_file(album_dst);
        cleanup_all_staged();
        if (cancel.is_cancelled() || rc == ZLAF_ERR_CANCELLED) {
            return Step::Cancelled;
        }
        error_out = std::string(job.use_v7 ? "7ZLAF v7" : "7ZLAF v6") + " single-file album pack failed: " +
                    (perr[0] ? std::string(perr) : std::string(zlaf_status_message(rc)));
        return Step::Failed;
    }

    if (!job.use_v7 && job.embed_art && !job.sidecar_art && have_art) {
        std::vector<uint8_t> raw_art;
        const uint8_t *art_ptr = nullptr;
        size_t art_len = 0;
        resolve_raw_art_bytes(job.artwork, raw_art, art_ptr, art_len);

        zlaf_album_edit_options_t e1{};
        e1.track_index = -1;
        e1.new_art_id = "cover";
        e1.new_art_role = "front_cover";
        e1.new_art_bytes = art_ptr;
        e1.new_art_len = art_len;
        rc = zlaf_album_edit_inplace(plan.album_zlaf_path.c_str(), &e1, perr, sizeof(perr));
        if (rc == ZLAF_OK) {
            zlaf_album_probe_t pr{};
            if (zlaf_album_probe_file(plan.album_zlaf_path.c_str(), &pr, perr, sizeof(perr)) == ZLAF_OK &&
                pr.manifest_json && pr.manifest_json_len > 0) {
                JsonValue doc;
                if (parse_json(std::string_view(pr.manifest_json, pr.manifest_json_len), doc) && doc.is_object()) {
                    auto &root_obj = std::get<JsonObject>(doc.data);
                    auto it_tr = root_obj.find("tracks");
                    if (it_tr != root_obj.end() && it_tr->second.is_array()) {
                        auto &tarr = std::get<JsonArray>(it_tr->second.data);
                        for (auto &tv : tarr) {
                            if (tv.is_object()) {
                                std::get<JsonObject>(tv.data)["art_id"] = JsonValue("cover");
                            }
                        }
                    }
                    const std::string patched = serialize_json(doc, true);
                    zlaf_album_free_probe(&pr);
                    zlaf_album_edit_options_t e2{};
                    e2.track_index = -1;
                    e2.manifest_json_patch = patched.c_str();
                    rc = zlaf_album_edit_inplace(plan.album_zlaf_path.c_str(), &e2, perr, sizeof(perr));
                } else {
                    zlaf_album_free_probe(&pr);
                }
            } else {
                zlaf_album_free_probe(&pr);
            }
        }
        if (rc != ZLAF_OK) {
            remove_file(album_dst);
            cleanup_all_staged();
            error_out = std::string("Failed embedding deduplicated cover art into 7ZLAF v6 Album container: ") +
                        (perr[0] ? std::string(perr) : std::string(zlaf_status_message(rc)));
            return Step::Failed;
        }
    }

    created.push_back(plan.album_zlaf_path);

    if (want_wav) {
        for (size_t i = 0; i < n; ++i) {
            const auto &planned = plan.tracks[i];
            const std::string stage_u8 = path_to_u8(staged_wavs[i]);
            zlaf_media_tags_t tags{};
            copy_field(tags.title, sizeof(tags.title), planned.title);
            copy_field(tags.artist, sizeof(tags.artist), job.artist);
            copy_field(tags.album, sizeof(tags.album), job.album);
            copy_field(tags.year, sizeof(tags.year), job.year);
            copy_field(tags.track_number, sizeof(tags.track_number), std::to_string(planned.track.track_number));
            const bool apply_art = job.embed_art && have_art;
            if (apply_art) {
                tags.artwork_data = const_cast<uint8_t *>(job.artwork.data());
                tags.artwork_len = job.artwork.size();
            }
            const int tag_rc = zlaf_write_media_tags(stage_u8.c_str(), &tags, 1, apply_art ? 1 : 0, 0);
            tags.artwork_data = nullptr;
            if (tag_rc != ZLAF_OK) {
                remove_file(album_dst);
                created.clear();
                cleanup_all_staged();
                error_out = std::string("Failed writing WAV metadata/artwork on track ") +
                            std::to_string(planned.track.track_number) + " (" + zlaf_status_message(tag_rc) + ").";
                return Step::Failed;
            }
            std::error_code ec;
            std::filesystem::rename(staged_wavs[i], u8_to_path(planned.wav_path), ec);
            if (ec) {
                remove_file(album_dst);
                for (size_t j = 0; j < i; ++j) {
                    remove_file(u8_to_path(plan.tracks[j].wav_path));
                }
                created.clear();
                cleanup_all_staged();
                error_out = "Could not publish WAV output: " + planned.wav_path;
                return Step::Failed;
            }
            created.push_back(planned.wav_path);
        }
    } else {
        cleanup_all_staged();
    }

    const std::string album_fname = path_to_u8(album_dst.filename());
    for (size_t i = 0; i < n; ++i) {
        const auto &planned = plan.tracks[i];
        const auto &stats = track_stats[i];
        char crc[16];
        std::snprintf(crc, sizeof(crc), "%08X", static_cast<unsigned>(stats.crc32));
        std::string names;
        if (want_wav) {
            names = path_to_u8(u8_to_path(planned.wav_path).filename()) + " + ";
        }
        names += album_fname + "#track=" + std::to_string(planned.track.track_number);
        char line[640];
        std::snprintf(
            line,
            sizeof(line),
            "Track %02d: %s; sectors %d; CRC32 0x%s; retries %d; C2 stitched %d",
            planned.track.track_number,
            names.c_str(),
            stats.sectors_ripped,
            crc,
            stats.retries,
            stats.c2_stitched_sectors
        );
        note(line, 99, true);
    }
    return Step::Ok;
}

Step rip_one_wav(
    const CdRipJob &job,
    const CdTrackEntry &track,
    const std::filesystem::path &stage_wav,
    bool allow_concealment,
    CancellationToken &cancel,
    const CdRipProgressFn &progress,
    int track_index,
    int track_count,
    zlaf_cd_rip_result_t &stats,
    std::string &error_out
) {
    std::error_code ec;
    std::filesystem::remove(stage_wav, ec);
    zlaf_cd_rip_options_t opts{};
    opts.read_mode = job.fast_read ? ZLAF_CD_READ_FAST : ZLAF_CD_READ_SECURE;
    opts.use_c2 = job.use_c2 ? 1 : 0;
    opts.read_offset_samples = job.read_offset_samples;
    opts.allow_concealment = allow_concealment ? 1 : 0;
    opts.output_format = ZLAF_CD_OUT_WAV;
    opts.overwrite = 1;
    opts.cancel_flag = &cancel.c_flag;

    struct ProgCtx {
        const CdRipProgressFn *fn = nullptr;
        int track_index = 0;
        int track_count = 1;
        int last_percent = -1;
    } ctx{&progress, track_index, std::max(1, track_count), -1};

    opts.progress_cb = [](const char *msg, void *user) {
        auto *c = static_cast<ProgCtx *>(user);
        if (c == nullptr || c->fn == nullptr || !(*c->fn) || msg == nullptr || msg[0] == '\0') {
            return;
        }
        const int local = parse_trailing_percent(msg);
        const int span = std::max(1, 100 / std::max(1, c->track_count));
        const int base = (c->track_index * 100) / std::max(1, c->track_count);
        const int overall = std::clamp(base + ((local < 0 ? 0 : local) * span) / 100, 0, 99);
        if (overall == c->last_percent) {
            return;
        }
        c->last_percent = overall;
        (*c->fn)(msg, overall, false);
    };
    opts.progress_user_data = &ctx;

    char err[512]{};
    const std::string stage_u8 = path_to_u8(stage_wav);
    const int rc = zlaf_cd_rip_track(
        job.device.c_str(),
        track.start_lba,
        track.start_lba + track.sectors,
        job.audio_leadout_lba,
        stage_u8.c_str(),
        &opts,
        &stats,
        err,
        sizeof(err)
    );
    if (rc != ZLAF_OK) {
        remove_file(stage_wav);
        if (cancel.is_cancelled() || rc == ZLAF_ERR_CANCELLED) {
            return Step::Cancelled;
        }
        error_out = err[0] ? std::string(err)
                           : ("CD rip failed on track " + std::to_string(track.track_number) + ".");
        return Step::Failed;
    }
    return Step::Ok;
}

}  // namespace

bool cd_rip_format_writes_wav(CdRipFormat format) noexcept {
    return format != CdRipFormat::SevenZlaf;
}

bool cd_rip_format_writes_7zlaf(CdRipFormat format) noexcept {
    return format != CdRipFormat::Wav;
}

std::string cd_album_subfolder_name(std::string_view album, std::string_view disc_id) {
    std::string base = sanitize_component(trim_ascii(album));
    if (base.empty() || base == "Unknown Album") {
        const std::string id = sanitize_component(trim_ascii(disc_id));
        if (!id.empty() && id != "Unknown Album") {
            base = sanitize_component("Unknown Album (" + id + ")");
        } else {
            base = sanitize_component("Unknown Album (" + local_stamp() + ")");
        }
    }
    if (base.empty()) {
        base = "Unknown Album";
    }
    return base;
}

std::string cd_rip_track_filename(int track_number, bool is_7zlaf, std::string_view title) {
    const char *ext = is_7zlaf ? ".7ZLAF" : ".wav";
    char prefix[16];
    std::snprintf(prefix, sizeof(prefix), "%02d", track_number);
    const std::string clean = sanitize_component(trim_ascii(title));
    if (!clean.empty() && clean != "Unknown Album") {
        return std::string(prefix) + " - " + clean + ext;
    }
    return std::string("Track ") + prefix + ext;
}

bool plan_cd_rip_outputs(const CdRipJob &job, CdRipPlan &out, std::string &error_out) {
    out = {};
    if (job.selected.empty()) {
        error_out = "Select at least one audio track.";
        return false;
    }
    if (trim_ascii(job.output_root).empty()) {
        error_out = "Choose an output folder first.";
        return false;
    }
    const std::string album = cd_album_subfolder_name(job.album, job.musicbrainz_disc_id);
    const auto album_dir = u8_to_path(job.output_root) / u8_to_path(album);
    out.album_dir = path_to_u8(album_dir);
    out.log_path = path_to_u8(album_dir / "rip_log.txt");
    out.tracks.reserve(job.selected.size());

    const bool single_album_7z = job.single_file_album && cd_rip_format_writes_7zlaf(job.format);

    std::vector<std::string> seen;
    seen.reserve(job.selected.size() * 2 + 1);
    auto claim = [&](const std::filesystem::path &path) -> bool {
        const std::string key = path_key(path);
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) {
            error_out = "Track titles produce duplicate output filename: " + path_to_u8(path.filename());
            return false;
        }
        seen.push_back(key);
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            error_out = "Output already exists (refusing to overwrite): " + path_to_native_u8(path);
            return false;
        }
        return true;
    };

    if (single_album_7z) {
        const auto single_path = album_dir / u8_to_path(album + ".7zlaf");
        if (!claim(single_path)) {
            return false;
        }
        out.album_zlaf_path = path_to_u8(single_path);
    }

    for (const auto &sel : job.selected) {
        CdRipPlannedTrack planned;
        planned.track = sel.track;
        planned.title = trim_ascii(sel.title);
        if (planned.title.empty()) {
            char fallback[32];
            std::snprintf(fallback, sizeof(fallback), "Track %02d", sel.track.track_number);
            planned.title = fallback;
        }
        if (cd_rip_format_writes_wav(job.format)) {
            const auto path = album_dir / u8_to_path(cd_rip_track_filename(sel.track.track_number, false, sel.title));
            if (!claim(path)) {
                return false;
            }
            planned.wav_path = path_to_u8(path);
        }
        if (!single_album_7z && cd_rip_format_writes_7zlaf(job.format)) {
            const auto path = album_dir / u8_to_path(cd_rip_track_filename(sel.track.track_number, true, sel.title));
            if (!claim(path)) {
                return false;
            }
            planned.zlaf_path = path_to_u8(path);
        }
        out.tracks.push_back(std::move(planned));
    }

    if (job.save_log) {
        std::error_code ec;
        if (std::filesystem::exists(u8_to_path(out.log_path), ec)) {
            error_out = "rip_log.txt already exists in output folder: " + path_to_native_u8(u8_to_path(out.log_path));
            return false;
        }
    }
    return true;
}

bool rip_selected_cd_tracks(
    const CdRipJob &job,
    CancellationToken &cancel,
    const CdRipProgressFn &progress,
    CdRipOutcome &out,
    std::string &error_out
) {
    out = {};
    error_out.clear();
    auto note = [&](const std::string &line, int percent, bool log_line) {
        if (log_line) {
            if (!out.log_text.empty()) {
                out.log_text.push_back('\n');
            }
            out.log_text += line;
        }
        if (progress) {
            progress(line, percent, log_line);
        }
    };

    if (job.use_ctdb && job.selected.size() != job.disc_tracks.size()) {
        error_out =
            "CTDB whole-disc verification requires all audio tracks on the disc to be selected; "
            "select all tracks or disable CTDB whole-disc verify and repair.";
        return false;
    }

    CdRipPlan plan;
    if (!plan_cd_rip_outputs(job, plan, error_out)) {
        return false;
    }
    if (trim_ascii(job.device).empty()) {
        error_out = "Scan an audio CD first.";
        return false;
    }
    if (cancel.is_cancelled()) {
        return false;
    }

    std::error_code mkdir_ec;
    std::filesystem::create_directories(u8_to_path(plan.album_dir), mkdir_ec);
    if (mkdir_ec) {
        error_out = "Cannot create album output folder: " + plan.album_dir;
        return false;
    }

    if ((job.embed_art || job.sidecar_art) && job.artwork.empty()) {
        note("No cover art available to embed.", 0, true);
    }

    std::string sidecar_basename;
    std::string busy;
    if (!try_claim_optical_drive(job.device, "CD rip", &busy)) {
        error_out = "Optical drive " + job.device + " is busy (" + busy + ").";
        return false;
    }
    DriveClaim claim;
    claim.device = job.device;
    claim.held = true;

    if (job.use_c2 && !job.selected.empty()) {
        zlaf_cd_c2_probe_t probe{};
        if (zlaf_cd_probe_c2(job.device.c_str(), job.selected.front().track.start_lba, &probe) != ZLAF_OK ||
            !probe.supported) {
            error_out = std::string("CD C2 error pointers unavailable: ") +
                        (probe.detail[0] ? probe.detail : "drive rejected the probe") +
                        ". No silent fallback was used; disable C2 error pointers.";
            return false;
        }
    }

    if (cd_rip_format_writes_7zlaf(job.format) && job.sidecar_art && !job.artwork.empty()) {
        std::string sidecar_err;
        sidecar_basename = write_sidecar_7zart(plan.album_dir, job.artwork, job.album, &sidecar_err);
        if (sidecar_basename.empty()) {
            error_out = sidecar_err.empty() ? "Failed to write cover.7zart sidecar" : sidecar_err;
            return false;
        }
    }

    const auto stage_root = u8_to_path(plan.album_dir) /
                            (".zlaf_cd_stage_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(stage_root, mkdir_ec);
    if (mkdir_ec) {
        error_out = "Cannot create temporary staging folder inside: " + plan.album_dir;
        return false;
    }
    StageDir stage;
    stage.path = stage_root;

    note(
        std::string(kStudioVersion) + " CD Rip Log — " + iso_utc_now(),
        0,
        true
    );
    note(
        "Drive: " + job.device + " | DiscID: " + job.musicbrainz_disc_id + " | Mode: " +
            (job.fast_read ? "Fast/Burst" : "Secure") + " | C2: " + (job.use_c2 ? "Yes" : "No") +
            " | CTDB: " + (job.use_ctdb ? "Yes" : "No") + " | Offset: " + std::to_string(job.read_offset_samples) +
            " samples",
        0,
        true
    );

    std::string ctdb_summary;
    const int track_count = static_cast<int>(plan.tracks.size());
    const bool single_album_7z = !plan.album_zlaf_path.empty() &&
                                 job.single_file_album &&
                                 cd_rip_format_writes_7zlaf(job.format);

    auto publish_and_log = [&](size_t idx, const std::filesystem::path &wav, const zlaf_cd_rip_result_t &stats) -> Step {
        std::string line;
        const Step step = publish_staged_track(
            job, plan.tracks[idx], wav, stats, sidecar_basename, cancel, out.created_files, line, error_out
        );
        if (step == Step::Ok && !line.empty()) {
            note(line, std::min(99, ((static_cast<int>(idx) + 1) * 100) / std::max(1, track_count)), true);
        }
        return step;
    };

    if (job.use_ctdb) {
        const std::string toc = ctdb_toc_string(job);
        if (toc.empty()) {
            error_out = "Disc TOC is missing CTDB layout offsets; rescan the audio CD or disable CTDB verification.";
            return false;
        }
        std::vector<std::filesystem::path> staged(plan.tracks.size());
        std::vector<std::filesystem::path> repaired(plan.tracks.size());
        std::vector<zlaf_cd_rip_result_t> results(plan.tracks.size());
        std::vector<int32_t> start_lbas;
        start_lbas.reserve(plan.tracks.size());
        for (const auto &planned : plan.tracks) {
            start_lbas.push_back(planned.track.start_lba);
        }
        bool any_unrecovered = false;
        for (size_t i = 0; i < plan.tracks.size(); ++i) {
            if (cancel.is_cancelled()) {
                return false;
            }
            const auto &tr = plan.tracks[i];
            staged[i] = stage_root / ("stage_track_" + std::to_string(tr.track.track_number) + ".wav");
            repaired[i] = stage_root / ("repaired_track_" + std::to_string(tr.track.track_number) + ".wav");
            note(
                "Staging track " + std::to_string(i + 1) + "/" + std::to_string(plan.tracks.size()) + " (" + tr.title +
                    ") for CTDB whole-disc verification...",
                (static_cast<int>(i) * 100) / std::max(1, track_count),
                true
            );
            const Step step = rip_one_wav(
                job, tr.track, staged[i], true, cancel, progress, static_cast<int>(i), track_count, results[i], error_out
            );
            if (step != Step::Ok) {
                return false;
            }
            if (results[i].concealed_sectors > 0 || results[i].c2_unresolved_sectors > 0) {
                any_unrecovered = true;
            }
        }
        if (cancel.is_cancelled()) {
            return false;
        }

        std::vector<std::string> staged_store;
        std::vector<std::string> repaired_store;
        std::vector<const char *> staged_ptrs;
        std::vector<const char *> repaired_ptrs;
        staged_store.reserve(plan.tracks.size());
        repaired_store.reserve(plan.tracks.size());
        for (size_t i = 0; i < plan.tracks.size(); ++i) {
            staged_store.push_back(path_to_u8(staged[i]));
            repaired_store.push_back(path_to_u8(repaired[i]));
        }
        for (size_t i = 0; i < plan.tracks.size(); ++i) {
            staged_ptrs.push_back(staged_store[i].c_str());
            repaired_ptrs.push_back(repaired_store[i].c_str());
        }

        note("Querying CUETools Database (db.cue.tools) for whole-disc verification...", 92, true);
        zlaf_ctdb_result_t ctdb{};
        auto ctdb_prog = [](const char *msg, void *user) {
            auto *fn = static_cast<const CdRipProgressFn *>(user);
            if (fn && *fn && msg && msg[0]) {
                (*fn)(msg, 95, false);
            }
        };
        const int ctdb_rc = zlaf_ctdb_verify_and_repair_disc(
            toc.c_str(),
            staged_ptrs.data(),
            repaired_ptrs.data(),
            plan.tracks.size(),
            start_lbas.empty() ? nullptr : start_lbas.data(),
            nullptr,
            0,
            job.read_offset_samples,
            1,
            ctdb_prog,
            const_cast<void *>(static_cast<const void *>(&progress)),
            &cancel.c_flag,
            &ctdb
        );
        if (cancel.is_cancelled() || ctdb_rc == ZLAF_ERR_CANCELLED) {
            return false;
        }
        const std::string status = ctdb.status[0] ? trim_ascii(ctdb.status) : std::string("CTDB unverified");
        const std::string detail = trim_ascii(ctdb.detail);
        if (ctdb_rc != ZLAF_OK || !ctdb.verified || (any_unrecovered && !ctdb.repaired)) {
            std::string reason;
            if (ctdb_rc == ZLAF_OK && ctdb.verified && any_unrecovered && !ctdb.repaired) {
                reason = "Unrecovered sector errors occurred outside CTDB CRC coverage without Reed-Solomon parity repair";
            } else if (!detail.empty() && detail != status) {
                reason = status + " (" + detail + ")";
            } else if (ctdb.status[0]) {
                reason = status;
            } else {
                reason = zlaf_status_message(ctdb_rc);
            }
            error_out =
                "CTDB whole-disc verification failed: " + reason +
                ". Staged files were removed and no unverified tracks were published. "
                "Disable CTDB whole-disc verify and repair if you want to save unverified rips.";
            return false;
        }
        const std::string ctdb_line = (ctdb.repaired && !detail.empty())
                                          ? ("CTDB: " + status + " (offset " + std::to_string(ctdb.detected_offset) +
                                             " samples) — " + detail)
                                          : ("CTDB: " + status + " (offset " + std::to_string(ctdb.detected_offset) +
                                             " samples)");
        note(ctdb_line, 96, true);
        ctdb_summary = " [" + ctdb_line + "]";
        if (single_album_7z) {
            std::vector<std::filesystem::path> chosen_wavs(plan.tracks.size());
            for (size_t i = 0; i < plan.tracks.size(); ++i) {
                std::error_code exists_ec;
                const bool use_repair = ctdb.repaired && std::filesystem::exists(repaired[i], exists_ec);
                chosen_wavs[i] = use_repair ? repaired[i] : staged[i];
            }
            const Step step = publish_single_file_album_tracks(
                job, plan, chosen_wavs, results, cancel, note, out.created_files, error_out
            );
            if (step != Step::Ok) {
                return false;
            }
        } else {
            for (size_t i = 0; i < plan.tracks.size(); ++i) {
                if (cancel.is_cancelled()) {
                    return false;
                }
                std::error_code exists_ec;
                const bool use_repair = ctdb.repaired && std::filesystem::exists(repaired[i], exists_ec);
                const Step step = publish_and_log(i, use_repair ? repaired[i] : staged[i], results[i]);
                if (step != Step::Ok) {
                    return false;
                }
            }
        }
    } else if (single_album_7z) {
        std::vector<std::filesystem::path> staged(plan.tracks.size());
        std::vector<zlaf_cd_rip_result_t> results(plan.tracks.size());
        for (size_t i = 0; i < plan.tracks.size(); ++i) {
            if (cancel.is_cancelled()) {
                return false;
            }
            const auto &tr = plan.tracks[i];
            staged[i] = stage_root / ("stage_track_" + std::to_string(tr.track.track_number) + ".wav");
            note(
                "Ripping track " + std::to_string(i + 1) + "/" + std::to_string(plan.tracks.size()) + " (" + tr.title + ")...",
                (static_cast<int>(i) * 95) / std::max(1, track_count),
                true
            );
            const Step ripped = rip_one_wav(
                job, tr.track, staged[i], false, cancel, progress, static_cast<int>(i), track_count, results[i], error_out
            );
            if (ripped != Step::Ok) {
                return false;
            }
        }
        const Step packed = publish_single_file_album_tracks(
            job, plan, staged, results, cancel, note, out.created_files, error_out
        );
        if (packed != Step::Ok) {
            return false;
        }
    } else {
        for (size_t i = 0; i < plan.tracks.size(); ++i) {
            if (cancel.is_cancelled()) {
                return false;
            }
            const auto &tr = plan.tracks[i];
            const auto stage_wav = stage_root / ("stage_track_" + std::to_string(tr.track.track_number) + ".wav");
            note(
                "Ripping track " + std::to_string(i + 1) + "/" + std::to_string(plan.tracks.size()) + " (" + tr.title + ")...",
                (static_cast<int>(i) * 100) / std::max(1, track_count),
                true
            );
            zlaf_cd_rip_result_t stats{};
            const Step ripped = rip_one_wav(
                job, tr.track, stage_wav, false, cancel, progress, static_cast<int>(i), track_count, stats, error_out
            );
            if (ripped != Step::Ok) {
                return false;
            }
            const Step published = publish_and_log(i, stage_wav, stats);
            if (published != Step::Ok) {
                return false;
            }
        }
    }

    if (cancel.is_cancelled()) {
        return false;
    }

    if (job.save_log && !out.log_text.empty()) {
        std::error_code log_ec;
        if (!std::filesystem::exists(u8_to_path(plan.log_path), log_ec)) {
            std::ofstream log_file(u8_to_path(plan.log_path), std::ios::binary);
            if (log_file) {
                log_file << out.log_text << '\n';
            }
        }
    }

    if (job.auto_eject) {
        char eject_err[256]{};
        if (zlaf_cd_tray_control(job.device.c_str(), 1, eject_err, sizeof(eject_err)) == ZLAF_OK) {
            out.ejected = true;
        }
    }

    const auto spec = get_encoder_backend_spec(job.encoder_backend);
    const std::string profile = job.compression_profile.empty() ? std::string("Fast") : job.compression_profile;
    const std::string codec_tag = job.use_v7 ? ("7ZLAF v7, " + profile) : (profile + ", " + spec.short_label);
    if (single_album_7z) {
        const std::string album_fname = path_to_u8(u8_to_path(plan.album_zlaf_path).filename());
        if (job.format == CdRipFormat::Both) {
            out.summary = "Ripped " + std::to_string(plan.tracks.size()) + " track(s) to WAV and single-file " +
                          album_fname + " (" + (job.use_v7 ? "7ZLAF v7" : spec.short_label) + ").";
        } else {
            out.summary = "Ripped " + std::to_string(plan.tracks.size()) + " track(s) to single-file " +
                          album_fname + " (" + (job.use_v7 ? "7ZLAF v7" : spec.short_label) + ").";
        }
    } else if (job.format == CdRipFormat::Both) {
        out.summary = "Ripped " + std::to_string(plan.tracks.size()) + " track(s) to WAV and .7ZLAF (" + codec_tag + ").";
    } else if (job.format == CdRipFormat::SevenZlaf) {
        out.summary = "Ripped " + std::to_string(plan.tracks.size()) + " track(s) to .7ZLAF (" + codec_tag + ").";
    } else {
        out.summary = "Ripped " + std::to_string(plan.tracks.size()) + " track(s) to WAV.";
    }
    out.summary += ctdb_summary;
    note(out.summary, 100, true);
    return true;
}

}  // namespace zlaf::studio
