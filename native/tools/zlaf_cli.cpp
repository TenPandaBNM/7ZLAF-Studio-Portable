#include "zlaf/zlaf_core.h"
#include "../src/sha256.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

void print_usage() {
    std::printf(
        "7ZLAF Native CLI (%s) — C11/C++23 Zero-Python Engine\n"
        "Usage:\n"
        "  7zlaf-cli budget\n"
        "  7zlaf-cli info <file.7zlaf>\n"
        "  7zlaf-cli encode <in.wav> <out.7zlaf> [--backend <id>] [--profile Fast|Aggressive|Insane]\n"
        "                   [--title T] [--artist A] [--album B] [--year Y] [--artwork <img_file>] [-f]\n"
        "  7zlaf-cli decode <in.7zlaf> <out.wav> [--threads N]\n"
        "  7zlaf-cli tags-read <media_file>\n"
        "  7zlaf-cli tags-write <media_file> [--title T] [--artist A] [--album B] [--year Y]\n"
        "                       [--genre G] [--track N] [--artwork <img_file>] [--remove-artwork]\n",
        zlaf_version_string()
    );
}

void on_progress(const char *msg, void *) {
    std::fprintf(stderr, "  %s\n", msg);
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 1;
    }
    std::string cmd = argv[1];

    if (cmd == "budget") {
        const char *modes[] = {
            ZLAF_BACKEND_V6_STANDARD,
            ZLAF_BACKEND_V6_POTATO,
            ZLAF_BACKEND_V6_HIGH,
            ZLAF_BACKEND_V6_EXPERIMENTAL,
            ZLAF_BACKEND_CLASSIC
        };
        for (const char *m : modes) {
            zlaf_worker_budget_t b{};
            if (zlaf_resolve_worker_budget(m, 0, 0, 0, 0, 0, &b) == ZLAF_OK) {
                std::printf(
                    "%-38s | target=%2d -> effective=%2d | logical=%2d (%s) affinity=%2d | avail_ram=%.1f GiB%s%s\n",
                    b.mode_label,
                    b.target_workers,
                    b.effective_workers,
                    b.logical_cpus,
                    b.logical_source,
                    b.affinity_cpus,
                    static_cast<double>(b.avail_memory_bytes) / (1024.0 * 1024.0 * 1024.0),
                    b.clamped ? " [CLAMPED: " : "",
                    b.clamped ? (std::string(b.clamp_reason) + "]").c_str() : ""
                );
            }
        }
        return 0;
    }

    if (cmd == "info" && argc >= 3) {
        zlaf_probe_info_t info{};
        int rc = zlaf_probe_file(argv[2], 1, &info);
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "Error probing '%s': %s (%d)\n", argv[2], zlaf_status_message(rc), rc);
            return 2;
        }
        std::printf(
            "File:       %s\n"
            "Format:     .7ZLAF v%d\n"
            "Audio:      %u Hz, %u-bit, %u ch, %llu frames (%.3f s)\n"
            "Blocks:     %u (part_size=%u, entropy_mode=%u, cross_radius=%u)\n"
            "Provenance: %s [%s]\n"
            "Tags JSON:  %s\n"
            "Artwork:    %zu bytes (%s)\n",
            argv[2],
            info.version,
            info.sample_rate,
            static_cast<unsigned>(info.sample_width * 8u),
            info.channels,
            static_cast<unsigned long long>(info.num_frames),
            info.duration_sec,
            info.num_blocks,
            info.part_size,
            info.entropy_mode,
            info.cross_radius,
            info.encoder_mode[0] ? info.encoder_mode : "v5/classic",
            info.encoder_backend[0] ? info.encoder_backend : "classic",
            info.tags_json ? info.tags_json : "{}",
            info.artwork_len,
            info.artwork_mime[0] ? info.artwork_mime : "none"
        );
        zlaf_free_probe_info(&info);
        return 0;
    }

    if (cmd == "encode" && argc >= 4) {
        const char *in_wav = argv[2];
        const char *out_7z = argv[3];
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        const char *profile = "Fast";
        bool overwrite = false;
        zlaf::TagMap tags;
        std::vector<uint8_t> art;

        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-f" || a == "--overwrite") overwrite = true;
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
            else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
            else if (a == "--title" && i + 1 < argc) tags["title"] = argv[++i];
            else if (a == "--artist" && i + 1 < argc) tags["artist"] = argv[++i];
            else if (a == "--album" && i + 1 < argc) tags["album"] = argv[++i];
            else if (a == "--year" && i + 1 < argc) tags["year"] = argv[++i];
            else if (a == "--artwork" && i + 1 < argc) {
                if (!zlaf::read_file_bytes(zlaf::path_from_utf8(argv[++i]), art)) {
                    std::fprintf(stderr, "Failed to read artwork file.\n");
                    return 2;
                }
            }
        }

        std::string tags_json = zlaf::serialize_flat_json_object(tags);
        zlaf_encode_options_t opts{};
        opts.backend = backend;
        opts.classic_profile = profile;
        opts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
        opts.artwork_data = art.empty() ? nullptr : art.data();
        opts.artwork_len = art.size();
        opts.progress_cb = on_progress;

        zlaf_encode_stats_t stats{};
        int rc = zlaf_encode_wav_to_v5_file(in_wav, out_7z, overwrite ? 1 : 0, &opts, &stats);
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "Encode failed: %s (%d)\n", zlaf_status_message(rc), rc);
            return 2;
        }
        std::printf(
            "Encoded '%s' -> '%s'\n"
            "  Mode:      %s (%d worker(s))\n"
            "  Entropy:   %s | Avg LPC order: %.1f | Cross: %.1f%% | LMS: %.1f%%\n"
            "  Size:      %llu -> %llu bytes (savings %.2f%%)\n"
            "  SHA-256:   %s (verified=%s in %.3f s)\n",
            in_wav, out_7z,
            stats.backend_label, stats.budget.effective_workers,
            stats.winner_entropy, stats.avg_lpc_order, stats.cross_channel_pct, stats.lms_pct,
            static_cast<unsigned long long>(stats.pcm_bytes + 44ULL),
            static_cast<unsigned long long>(stats.output_bytes),
            stats.savings_pct,
            stats.pcm_sha256,
            stats.lossless_verified ? "YES" : "NO",
            stats.elapsed_sec
        );
        return 0;
    }

    if (cmd == "decode" && argc >= 4) {
        int32_t threads = 0;
        for (int i = 4; i < argc; ++i) {
            if (std::strcmp(argv[i], "--threads") == 0 && i + 1 < argc) {
                threads = std::atoi(argv[++i]);
            }
        }
        int rc = zlaf_decode_file_to_wav(argv[2], argv[3], threads, nullptr);
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "Decode failed: %s (%d)\n", zlaf_status_message(rc), rc);
            return 2;
        }
        std::printf("Decoded '%s' -> '%s'\n", argv[2], argv[3]);
        return 0;
    }

    if (cmd == "tags-read" && argc >= 3) {
        zlaf_media_tags_t t{};
        int rc = zlaf_read_media_tags(argv[2], &t);
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "tags-read failed: %s (%d)\n", zlaf_status_message(rc), rc);
            return 2;
        }
        std::printf(
            "Title:   %s\nArtist:  %s\nAlbum:   %s\nYear:    %s\nGenre:   %s\nTrack:   %s\n"
            "Stream:  %u Hz, %u ch, %u-bit, %.2f s\nArtwork: %zu bytes (%s, %s)\n",
            t.title, t.artist, t.album, t.year, t.genre, t.track_number,
            t.sample_rate, t.channels, t.bits_per_sample, t.duration_sec,
            t.artwork_len, t.artwork_mime, t.artwork_source
        );
        zlaf_free_media_tags(&t);
        return 0;
    }

    if (cmd == "tags-write" && argc >= 3) {
        zlaf_media_tags_t cur{};
        zlaf_read_media_tags(argv[2], &cur);

        bool has_text = false, has_art = false, rm_art = false;
        std::vector<uint8_t> art;
        auto set_f = [](char *dst, size_t cap, const char *v) {
            size_t n = std::min(cap - 1, std::strlen(v));
            std::memcpy(dst, v, n);
            dst[n] = '\0';
        };
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--title" && i + 1 < argc) { set_f(cur.title, sizeof(cur.title), argv[++i]); has_text = true; }
            else if (a == "--artist" && i + 1 < argc) { set_f(cur.artist, sizeof(cur.artist), argv[++i]); has_text = true; }
            else if (a == "--album" && i + 1 < argc) { set_f(cur.album, sizeof(cur.album), argv[++i]); has_text = true; }
            else if (a == "--year" && i + 1 < argc) { set_f(cur.year, sizeof(cur.year), argv[++i]); has_text = true; }
            else if (a == "--genre" && i + 1 < argc) { set_f(cur.genre, sizeof(cur.genre), argv[++i]); has_text = true; }
            else if (a == "--track" && i + 1 < argc) { set_f(cur.track_number, sizeof(cur.track_number), argv[++i]); has_text = true; }
            else if (a == "--remove-artwork") { rm_art = true; }
            else if (a == "--artwork" && i + 1 < argc) {
                if (!zlaf::read_file_bytes(zlaf::path_from_utf8(argv[++i]), art)) {
                    zlaf_free_media_tags(&cur);
                    std::fprintf(stderr, "Failed to read artwork file.\n");
                    return 2;
                }
                std::free(cur.artwork_data);
                cur.artwork_data = static_cast<uint8_t *>(std::malloc(art.size()));
                std::memcpy(cur.artwork_data, art.data(), art.size());
                cur.artwork_len = art.size();
                has_art = true;
            }
        }
        int rc = zlaf_write_media_tags(argv[2], &cur, has_text ? 1 : 0, has_art ? 1 : 0, rm_art ? 1 : 0);
        zlaf_free_media_tags(&cur);
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "tags-write failed: %s (%d)\n", zlaf_status_message(rc), rc);
            return 2;
        }
        std::printf("Updated tags in '%s'.\n", argv[2]);
        return 0;
    }

    print_usage();
    return 1;
}
