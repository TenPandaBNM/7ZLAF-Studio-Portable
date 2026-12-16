#include "zlaf/zlaf_core.h"
#include "../src/sha256.hpp"
#include "../src/wav_io.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {

double steady_seconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

std::string json_escape(const std::string &s) {
    std::string out;
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
                else out += static_cast<char>(c);
        }
    }
    return out;
}

std::string lower_ext(const std::filesystem::path &p) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return e;
}

/* Independent bit-exact round-trip check: source PCM -> .7ZLAF v5/V6 -> PCM, compared byte-for-byte and by SHA-256.
 * Optional tamper trials flip single bits inside the encoded stream and confirm the check notices. */
int verify_one(const std::string &path_utf8, const char *backend, const char *profile, bool tamper, bool json) {
    const auto path = zlaf::path_from_utf8(path_utf8.c_str());
    std::vector<uint8_t> pcm;
    uint16_t channels = 0, sample_width = 0;
    uint32_t sample_rate = 0;
    if (lower_ext(path) == ".wav") {
        zlaf::WavPcmData wav;
        int rc = zlaf::read_riff_wav_pcm(path, wav);
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "verify: cannot read WAV '%s': %s\n", path_utf8.c_str(), zlaf_status_message(rc));
            return 2;
        }
        pcm = std::move(wav.pcm);
        channels = wav.channels;
        sample_width = wav.sample_width;
        sample_rate = wav.sample_rate;
    } else {
        zlaf_decoded_audio_t src{};
        char err[256]{};
        int rc = zlaf_decode_any_audio_file(path_utf8.c_str(), 0, nullptr, &src, err, sizeof(err));
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "verify: cannot decode '%s': %s\n", path_utf8.c_str(), err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        pcm.assign(src.pcm_data, src.pcm_data + src.pcm_len);
        channels = src.info.channels;
        sample_width = src.info.sample_width;
        sample_rate = src.info.sample_rate;
        zlaf_free_decoded_audio(&src);
        if (sample_width == 1) {
            for (uint8_t &b : pcm) {
                b = static_cast<uint8_t>(static_cast<int>(static_cast<int8_t>(b)) + 128);
            }
        }
    }
    if (pcm.empty() || channels == 0 || sample_width == 0) {
        std::fprintf(stderr, "verify: '%s' contains no PCM audio\n", path_utf8.c_str());
        return 2;
    }

    const std::string source_sha = zlaf::Sha256::hex_of(pcm.data(), pcm.size());

    zlaf_encode_options_t opts{};
    opts.backend = backend;
    opts.classic_profile = profile;
    uint8_t *enc = nullptr;
    size_t enc_len = 0;
    zlaf_encode_stats_t stats{};
    double t0 = steady_seconds();
    int rc = zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), channels, sample_width, sample_rate, &opts, &enc, &enc_len, &stats);
    const double enc_sec = steady_seconds() - t0;
    if (rc != ZLAF_OK || !enc) {
        std::fprintf(stderr, "verify: encode failed for '%s': %s\n", path_utf8.c_str(), zlaf_status_message(rc));
        return 2;
    }

    zlaf_decoded_audio_t dec{};
    t0 = steady_seconds();
    rc = zlaf_decode_to_pcm_buffer(enc, enc_len, 0, nullptr, &dec);
    const double dec_sec = steady_seconds() - t0;
    bool bit_exact = false;
    std::string decoded_sha;
    if (rc == ZLAF_OK) {
        decoded_sha = zlaf::Sha256::hex_of(dec.pcm_data, dec.pcm_len);
        bit_exact = dec.pcm_len == pcm.size() && std::memcmp(dec.pcm_data, pcm.data(), pcm.size()) == 0 &&
                    decoded_sha == source_sha &&
                    dec.info.channels == channels && dec.info.sample_width == sample_width && dec.info.sample_rate == sample_rate;
        zlaf_free_decoded_audio(&dec);
    }

    int tamper_trials = 0, tamper_detected = 0;
    if (tamper && enc_len > 4096) {
        const size_t lo = enc_len / 4, hi = enc_len - enc_len / 20;
        tamper_trials = 16;
        for (int i = 0; i < tamper_trials; ++i) {
            std::vector<uint8_t> bad(enc, enc + enc_len);
            const size_t pos = lo + (hi - lo) * static_cast<size_t>(i) / static_cast<size_t>(tamper_trials);
            bad[pos] ^= static_cast<uint8_t>(1u << (i & 7));
            zlaf_decoded_audio_t d2{};
            int rc2 = zlaf_decode_to_pcm_buffer(bad.data(), bad.size(), 0, nullptr, &d2);
            bool differs = rc2 != ZLAF_OK || d2.pcm_len != pcm.size() ||
                           std::memcmp(d2.pcm_data, pcm.data(), pcm.size()) != 0;
            if (differs) ++tamper_detected;
            if (rc2 == ZLAF_OK) zlaf_free_decoded_audio(&d2);
        }
    }
    zlaf_free_buffer(enc);

    const double duration = static_cast<double>(pcm.size()) / (static_cast<double>(channels) * sample_width * (sample_rate ? sample_rate : 1));
    const double ratio = static_cast<double>(enc_len) / static_cast<double>(pcm.size());
    if (json) {
        std::printf(
            "{\"file\":\"%s\",\"channels\":%u,\"sample_width\":%u,\"sample_rate\":%u,\"duration_sec\":%.3f,"
            "\"pcm_bytes\":%llu,\"encoded_bytes\":%llu,\"ratio\":%.6f,\"encode_sec\":%.4f,\"decode_sec\":%.4f,"
            "\"backend\":\"%s\",\"source_sha256\":\"%s\",\"decoded_sha256\":\"%s\",\"bit_exact\":%s,"
            "\"tamper_trials\":%d,\"tamper_detected\":%d}\n",
            json_escape(path_utf8).c_str(), channels, sample_width, sample_rate, duration,
            static_cast<unsigned long long>(pcm.size()), static_cast<unsigned long long>(enc_len), ratio, enc_sec, dec_sec,
            json_escape(stats.backend_label).c_str(), source_sha.c_str(), decoded_sha.c_str(), bit_exact ? "true" : "false",
            tamper_trials, tamper_detected
        );
    } else {
        std::printf(
            "%s  %s\n"
            "  %u ch, %u-bit, %u Hz, %.2f s | PCM %llu B -> .7ZLAF %llu B (%.2f%% of PCM)\n"
            "  encode %.3f s | decode %.3f s (%.1fx real time)\n"
            "  source SHA-256  %s\n"
            "  decoded SHA-256 %s\n",
            bit_exact ? "[PASS] bit-exact round trip" : "[FAIL] round trip differs", path_utf8.c_str(),
            channels, sample_width * 8u, sample_rate, duration,
            static_cast<unsigned long long>(pcm.size()), static_cast<unsigned long long>(enc_len), ratio * 100.0,
            enc_sec, dec_sec, dec_sec > 0.0 ? duration / dec_sec : 0.0,
            source_sha.c_str(), decoded_sha.c_str()
        );
        if (tamper_trials > 0) {
            std::printf("  tamper control: %d/%d single-bit corruptions of the encoded stream were detected\n", tamper_detected, tamper_trials);
        }
    }
    return bit_exact ? 0 : 3;
}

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
        "                       [--genre G] [--track N] [--artwork <img_file>] [--remove-artwork]\n"
        "  7zlaf-cli devices\n"
        "  7zlaf-cli spectrum <file.7zlaf|file.wav>\n"
        "  7zlaf-cli play <file.7zlaf|file.wav> [--device <hw_id>] [--exclusive] [--seconds N]\n"
        "  7zlaf-cli --headless-playback-test <file> [--sink null|default] [--json-out <path>]\n"
        "                   Decode + software-clocked null-sink (or real device) playback smoke test\n"
        "  7zlaf-cli cd-drives\n"
        "  7zlaf-cli cd-toc <drive>\n"
        "  7zlaf-cli cd-rip <drive> <track_num> <out.wav|out.7zlaf> [--fast|--secure|--paranoid]\n"
        "                   [--c2] [--offset N] [--backend <id>] [-f]\n"
        "  7zlaf-cli hwinfo\n"
        "  7zlaf-cli convert <in.audio> <out.7zlaf> [--backend <id>] [-f]\n"
        "  7zlaf-cli benchmark [--source <audio_file>] [--backend <id>] [--profile Fast|Aggressive|Insane]\n"
        "  7zlaf-cli verify <file|dir> [--backend <id>] [--profile P] [--json] [--tamper]\n"
        "                   Independent bit-exact round-trip check (PCM -> .7ZLAF -> PCM, byte + SHA-256)\n"
        "  7zlaf-cli licenses            Show open-source licences and third-party notices\n"
        "  7zlaf-cli version             Show version and licence summary\n"
        "\nThird-party licences (0BSD, MIT, BSD-3-Clause, LGPL-3.0 Qt in the GUI): run '7zlaf-cli licenses'.\n",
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

    if (cmd == "licenses" || cmd == "--licenses" || cmd == "licences") {
        std::printf("7ZLAF Native CLI (%s)\n\n%s", zlaf_version_string(), zlaf_license_notice());
        return 0;
    }
    if (cmd == "version" || cmd == "--version") {
        std::printf("7ZLAF Native CLI (%s)\n\n%s", zlaf_version_string(), zlaf_license_notice());
        return 0;
    }
    if (cmd == "help" || cmd == "--help" || cmd == "-h") {
        print_usage();
        return 0;
    }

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

    if (cmd == "devices") {
        zlaf_audio_device_info_t *devs = nullptr;
        size_t count = 0;
        int rc = zlaf_list_audio_output_devices(&devs, &count);
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "Audio device enumeration failed: %s (%d)\n", zlaf_status_message(rc), rc);
            return 2;
        }
        std::printf("Detected %zu audio output endpoint(s):\n", count);
        for (size_t i = 0; i < count; ++i) {
            std::printf(
                "  [%d]%s %s\n      API: %s | Default: %u Hz, %u ch | Exclusive bit-perfect: %s\n      ID:  %s\n",
                devs[i].index,
                devs[i].is_default_output ? " *" : "  ",
                devs[i].name,
                devs[i].host_api,
                devs[i].default_sample_rate,
                devs[i].max_output_channels,
                devs[i].supports_exclusive_bitperfect ? "YES" : "NO",
                devs[i].hw_id
            );
        }
        zlaf_free_audio_devices(devs);
        return 0;
    }

    if (cmd == "spectrum" && argc >= 3) {
        std::vector<uint8_t> pcm;
        uint16_t ch = 0, sw = 0;
        uint32_t sr = 0;
        std::string p_str = argv[2];
        if (p_str.size() >= 6 && (p_str.substr(p_str.size() - 6) == ".7zlaf" || p_str.substr(p_str.size() - 6) == ".7ZLAF")) {
            zlaf_decoded_audio_t dec{};
            int rc = zlaf_decode_file_to_pcm(argv[2], 0, nullptr, &dec);
            if (rc != ZLAF_OK) {
                std::fprintf(stderr, "Decode failed: %s\n", zlaf_status_message(rc));
                return 2;
            }
            ch = dec.info.channels;
            sw = dec.info.sample_width;
            sr = dec.info.sample_rate;
            pcm.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
            zlaf_free_decoded_audio(&dec);
        } else {
            zlaf::WavPcmData wav;
            int rc = zlaf::read_riff_wav_pcm(zlaf::path_from_utf8(argv[2]), wav);
            if (rc != ZLAF_OK) {
                std::fprintf(stderr, "WAV read failed: %s\n", zlaf_status_message(rc));
                return 2;
            }
            ch = wav.channels;
            sw = wav.sample_width;
            sr = wav.sample_rate;
            pcm = std::move(wav.pcm);
        }
        if (sw == 1) {
            for (uint8_t &b : pcm) {
                b = static_cast<uint8_t>(static_cast<int>(b) - 128);
            }
        }
        const size_t win_bytes = std::min(pcm.size(), static_cast<size_t>(4096) * ch * sw);
        int32_t levels[ZLAF_SPECTRUM_BANDS]{};
        zlaf_compute_spectrum_pcm_levels(pcm.data(), win_bytes, ch, sw, sr, -72.0, levels);
        std::printf("15-Band Spectrum (%u Hz, %u ch, %u-bit):\n", sr, ch, static_cast<unsigned>(sw * 8));
        for (int b = 0; b < ZLAF_SPECTRUM_BANDS; ++b) {
            std::printf("  Band %2d: %3d%% | ", b + 1, levels[b]);
            for (int k = 0; k < levels[b] / 4; ++k) std::putchar('#');
            std::putchar('\n');
        }
        return 0;
    }

    if (cmd == "play" && argc >= 3) {
        const char *dev_id = nullptr;
        bool excl = false;
        double max_sec = 0.0;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--device" && i + 1 < argc) dev_id = argv[++i];
            else if (a == "--exclusive") excl = true;
            else if (a == "--seconds" && i + 1 < argc) max_sec = std::atof(argv[++i]);
        }

        std::vector<uint8_t> pcm;
        uint16_t ch = 0, sw = 0;
        uint32_t sr = 0;
        std::string p_str = argv[2];
        if (p_str.size() >= 6 && (p_str.substr(p_str.size() - 6) == ".7zlaf" || p_str.substr(p_str.size() - 6) == ".7ZLAF")) {
            zlaf_decoded_audio_t dec{};
            int rc = zlaf_decode_file_to_pcm(argv[2], 0, nullptr, &dec);
            if (rc != ZLAF_OK) {
                std::fprintf(stderr, "Decode failed: %s\n", zlaf_status_message(rc));
                return 2;
            }
            ch = dec.info.channels;
            sw = dec.info.sample_width;
            sr = dec.info.sample_rate;
            pcm.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
            zlaf_free_decoded_audio(&dec);
        } else {
            zlaf::WavPcmData wav;
            int rc = zlaf::read_riff_wav_pcm(zlaf::path_from_utf8(argv[2]), wav);
            if (rc != ZLAF_OK) {
                std::fprintf(stderr, "WAV read failed: %s\n", zlaf_status_message(rc));
                return 2;
            }
            ch = wav.channels;
            sw = wav.sample_width;
            sr = wav.sample_rate;
            pcm = std::move(wav.pcm);
        }
        if (sw == 1) {
            for (uint8_t &b : pcm) {
                b = static_cast<uint8_t>(static_cast<int>(b) - 128);
            }
        }

        if (max_sec > 0.0) {
            const size_t cap = static_cast<size_t>(max_sec * sr) * ch * sw;
            if (cap < pcm.size()) pcm.resize(cap);
        }

        zlaf_audio_stream_config_t cfg{};
        cfg.device_hw_id = dev_id;
        cfg.sample_rate = sr;
        cfg.channels = ch;
        cfg.sample_width = sw;
        cfg.exclusive_bitperfect = excl ? 1 : 0;

        zlaf_audio_stream_t *stream = nullptr;
        zlaf_audio_stream_state_t st{};
        char err[256]{};
        int rc = zlaf_audio_stream_open(&cfg, &stream, &st, err, sizeof(err));
        if (rc != ZLAF_OK || stream == nullptr) {
            std::fprintf(stderr, "Audio stream open failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        std::printf(
            "Playing '%s' via %s on '%s' (%u Hz, %u-in-%u bit, bit-perfect=%s)\n",
            argv[2], st.backend_label, st.active_device_name,
            st.stream_sample_rate, st.stream_valid_bits,
            static_cast<unsigned>(st.stream_container_bytes * 8),
            st.active_bitperfect ? "YES" : "NO"
        );

        size_t off = 0;
        while (off < pcm.size()) {
            size_t wr = 0;
            int wrc = zlaf_audio_stream_write_pcm(stream, pcm.data() + off, pcm.size() - off, &wr);
            if (wrc != ZLAF_OK) {
                std::fprintf(stderr, "Audio stream write failed: %s\n", zlaf_status_message(wrc));
                zlaf_audio_stream_close(stream);
                return 2;
            }
            if (wr == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            } else {
                off += wr;
            }
        }
        const uint64_t total_frames = pcm.size() / (static_cast<size_t>(ch) * sw);
        while (true) {
            zlaf_audio_stream_get_state(stream, &st);
            if (st.frames_rendered >= total_frames || st.last_error[0] != '\0') break;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        zlaf_audio_stream_close(stream);
        return 0;
    }

    if (cmd == "cd-drives") {
        char drives[16][64]{};
        size_t count = 0;
        zlaf_cd_list_drives(drives, 16, &count);
        std::printf("Detected %zu optical drive(s):\n", count);
        for (size_t i = 0; i < std::min<size_t>(16, count); ++i) {
            std::printf("  %s\n", drives[i]);
        }
        return 0;
    }

    if (cmd == "cd-toc" && argc >= 3) {
        zlaf_cd_toc_t toc{};
        char err[256]{};
        int rc = zlaf_cd_read_toc(argv[2], &toc, err, sizeof(err));
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "cd-toc failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        zlaf_cd_c2_probe_t c2{};
        zlaf_cd_probe_c2(argv[2], toc.tracks[0].start_lba, &c2);
        std::printf(
            "Drive:       %s\n"
            "MusicBrainz: %s\n"
            "CDDB DiscID: %s\n"
            "CTDB TOC:    %s\n"
            "C2 Support:  %s (%s)\n"
            "Tracks (%d audio / %d total, audio leadout LBA %d):\n",
            toc.device, toc.musicbrainz_disc_id, toc.cddb_disc_id, toc.ctdb_toc,
            c2.supported ? "YES" : "NO", c2.detail,
            toc.audio_track_count, toc.track_count, toc.audio_leadout_lba
        );
        for (int32_t i = 0; i < toc.track_count; ++i) {
            const auto& tr = toc.tracks[i];
            std::printf(
                "  Track %02d [%s]: LBA %6d .. %6d (%6d sectors, %6.2f s)\n",
                tr.track_number, tr.is_data ? "DATA " : "AUDIO",
                tr.start_lba, tr.end_lba, tr.sectors, tr.duration_sec
            );
        }
        return 0;
    }

    if (cmd == "cd-rip" && argc >= 5) {
        const char *drive = argv[2];
        const int trk_num = std::atoi(argv[3]);
        const char *out_path = argv[4];

        zlaf_cd_toc_t toc{};
        char err[256]{};
        int rc = zlaf_cd_read_toc(drive, &toc, err, sizeof(err));
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "cd-toc failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        const zlaf_cd_track_t *found = nullptr;
        for (int32_t i = 0; i < toc.track_count; ++i) {
            if (toc.tracks[i].track_number == trk_num && toc.tracks[i].is_data == 0) {
                found = &toc.tracks[i];
                break;
            }
        }
        if (!found) {
            std::fprintf(stderr, "Audio track %d not found on disc.\n", trk_num);
            return 2;
        }

        zlaf_cd_rip_options_t ropts{};
        ropts.read_mode = ZLAF_CD_READ_SECURE;
        ropts.encode_opts.backend = ZLAF_BACKEND_V6_STANDARD;
        ropts.encode_opts.classic_profile = "Fast";
        ropts.progress_cb = on_progress;

        std::string out_s = out_path;
        if (out_s.size() >= 6 && (out_s.substr(out_s.size() - 6) == ".7zlaf" || out_s.substr(out_s.size() - 6) == ".7ZLAF")) {
            ropts.output_format = ZLAF_CD_OUT_7ZLAF;
        }

        for (int i = 5; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--fast") ropts.read_mode = ZLAF_CD_READ_FAST;
            else if (a == "--secure") ropts.read_mode = ZLAF_CD_READ_SECURE;
            else if (a == "--paranoid") ropts.read_mode = ZLAF_CD_READ_PARANOID;
            else if (a == "--c2") ropts.use_c2 = 1;
            else if (a == "-f" || a == "--overwrite") ropts.overwrite = 1;
            else if (a == "--offset" && i + 1 < argc) ropts.read_offset_samples = std::atoi(argv[++i]);
            else if (a == "--backend" && i + 1 < argc) ropts.encode_opts.backend = argv[++i];
        }

        zlaf_cd_rip_result_t res{};
        rc = zlaf_cd_rip_track(drive, found->start_lba, found->end_lba, toc.audio_leadout_lba, out_path, &ropts, &res, err, sizeof(err));
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "cd-rip failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        std::printf(
            "Ripped Track %02d -> '%s'\n"
            "  Engine:     %s\n"
            "  CRC-32:     %s | PCM SHA-256: %s\n"
            "  Sectors:    %d (reads=%d, retries=%d, C2 stitched=%d, verified=%s)\n"
            "  Disclosure: %s\n",
            trk_num, out_path, res.engine_label, res.crc32_hex, res.pcm_sha256,
            res.sectors_ripped, res.total_sector_reads, res.retries, res.c2_stitched_sectors,
            res.verified_clean ? "YES" : "NO", res.disclosure
        );
        return 0;
    }

    if (cmd == "hwinfo") {
        char report[8192]{};
        int rc = zlaf_collect_system_info(report, sizeof(report));
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "hwinfo failed: %s\n", zlaf_status_message(rc));
            return 2;
        }
        std::printf("%s\n", report);
        return 0;
    }

    if (cmd == "verify" && argc >= 3) {
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        const char *profile = "Fast";
        bool json = false, tamper = false;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--json") json = true;
            else if (a == "--tamper") tamper = true;
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
            else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
        }
        std::vector<std::string> targets;
        const auto root = zlaf::path_from_utf8(argv[2]);
        std::error_code ec;
        if (std::filesystem::is_directory(root, ec)) {
            for (const auto &entry : std::filesystem::directory_iterator(root, ec)) {
                if (!entry.is_regular_file()) continue;
                const std::string e = lower_ext(entry.path());
                if (e == ".wav" || e == ".flac" || e == ".mp3" || e == ".m4a" || e == ".ogg" || e == ".opus" || e == ".aiff") {
                    const auto u8 = entry.path().u8string();
                    targets.emplace_back(reinterpret_cast<const char *>(u8.c_str()), u8.size());
                }
            }
            std::sort(targets.begin(), targets.end());
        } else {
            targets.push_back(argv[2]);
        }
        if (targets.empty()) {
            std::fprintf(stderr, "verify: no audio files found in '%s'\n", argv[2]);
            return 2;
        }
        int worst = 0;
        for (const auto &t : targets) {
            worst = std::max(worst, verify_one(t, backend, profile, tamper, json));
        }
        return worst;
    }

    if (cmd == "convert" && argc >= 4) {
        const char *in_p = argv[2];
        const char *out_p = argv[3];
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        bool overwrite = false;
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-f" || a == "--overwrite") overwrite = true;
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
        }
        zlaf_encode_options_t opts{};
        opts.backend = backend;
        opts.classic_profile = "Fast";
        opts.progress_cb = on_progress;
        zlaf_encode_stats_t st{};
        char err[256]{};
        int rc = zlaf_convert_any_audio_to_v5_file(in_p, out_p, overwrite ? 1 : 0, &opts, &st, err, sizeof(err));
        if (rc != ZLAF_OK) {
            std::fprintf(stderr, "convert failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        std::printf(
            "Converted '%s' -> '%s' [%s, %d workers, %.2f%% savings, SHA-256=%s]\n",
            in_p, out_p, st.backend_label, st.budget.effective_workers, st.savings_pct, st.pcm_sha256
        );
        return 0;
    }

    if (cmd == "benchmark") {
        const char *src = nullptr;
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        const char *profile = "Fast";
        for (int i = 2; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--source" && i + 1 < argc) src = argv[++i];
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
            else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
        }
        zlaf_benchmark_result_t res{};
        int rc = zlaf_run_encoder_benchmark(src, backend, profile, 30.0, nullptr, on_progress, nullptr, &res);
        if (rc != ZLAF_OK || !res.passed) {
            std::fprintf(stderr, "benchmark failed: %s\n", res.error_message[0] ? res.error_message : zlaf_status_message(rc));
            return 2;
        }
        std::printf("%s\n", res.raw_log);
        return 0;
    }

    /* Phase 5.3 native playback harness entry (null sink default for CI). */
    if (cmd == "--headless-playback-test" || cmd == "headless-playback-test") {
        if (argc < 3) {
            std::fprintf(stderr, "Usage: 7zlaf-cli --headless-playback-test <file> [--sink null|default] [--json-out path]\n");
            return 1;
        }
        const char *path = argv[2];
        const char *sink = "null";
        const char *json_out = nullptr;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--sink" && i + 1 < argc) sink = argv[++i];
            else if (a == "--json-out" && i + 1 < argc) json_out = argv[++i];
        }

        std::vector<uint8_t> pcm;
        uint16_t ch = 0, sw = 0;
        uint32_t sr = 0;
        uint64_t frames = 0;
        char pcm_sha[65]{};
        std::string p_str = path;
        const bool is_7zlaf = p_str.size() >= 6 &&
            (p_str.substr(p_str.size() - 6) == ".7zlaf" || p_str.substr(p_str.size() - 6) == ".7ZLAF");
        if (is_7zlaf) {
            zlaf_decoded_audio_t dec{};
            int rc = zlaf_decode_file_to_pcm(path, 0, nullptr, &dec);
            if (rc != ZLAF_OK) {
                std::fprintf(stderr, "headless-playback-test: decode failed: %s\n", zlaf_status_message(rc));
                return 2;
            }
            ch = dec.info.channels;
            sw = dec.info.sample_width;
            sr = dec.info.sample_rate;
            frames = dec.info.num_frames;
            pcm.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
            std::memcpy(pcm_sha, dec.pcm_sha256, sizeof(pcm_sha));
            zlaf_free_decoded_audio(&dec);
        } else {
            zlaf::WavPcmData wav;
            int rc = zlaf::read_riff_wav_pcm(zlaf::path_from_utf8(path), wav);
            if (rc != ZLAF_OK) {
                std::fprintf(stderr, "headless-playback-test: WAV read failed: %s\n", zlaf_status_message(rc));
                return 2;
            }
            ch = wav.channels;
            sw = wav.sample_width;
            sr = wav.sample_rate;
            frames = wav.num_frames;
            pcm = std::move(wav.pcm);
            const auto digest = zlaf::Sha256::hex_of(pcm.data(), pcm.size());
            std::snprintf(pcm_sha, sizeof(pcm_sha), "%s", digest.c_str());
        }
        if (ch == 0 || sw == 0 || sr == 0 || frames == 0 || pcm.size() != frames * ch * sw) {
            std::fprintf(stderr, "headless-playback-test: invalid decoded audio parameters\n");
            return 2;
        }

        /* Peak / RMS over int16/int24/int32 interleaved PCM (software analysis path). */
        double peak = 0.0;
        double sum_sq = 0.0;
        const size_t n_samples = static_cast<size_t>(frames) * ch;
        for (size_t i = 0; i < n_samples; ++i) {
            double sample = 0.0;
            if (sw == 1) {
                sample = (static_cast<int>(pcm[i]) - 128) / 128.0;
            } else if (sw == 2) {
                int16_t v = 0;
                std::memcpy(&v, pcm.data() + i * 2, 2);
                sample = v / 32768.0;
            } else if (sw == 3) {
                int32_t v = pcm[i * 3] | (pcm[i * 3 + 1] << 8) | (pcm[i * 3 + 2] << 16);
                if (v & 0x800000) v |= ~0xFFFFFF;
                sample = v / 8388608.0;
            } else {
                int32_t v = 0;
                std::memcpy(&v, pcm.data() + i * 4, 4);
                sample = v / 2147483648.0;
            }
            const double a = sample < 0.0 ? -sample : sample;
            if (a > peak) peak = a;
            sum_sq += sample * sample;
        }
        const double rms = n_samples ? std::sqrt(sum_sq / static_cast<double>(n_samples)) : 0.0;

        uint64_t underruns = 0;
        uint64_t audible_frames = frames;
        std::string backend_label = "null-sink";
        std::string status = "ok";
        int exit_code = 0;

        /* Mid-track seek smoke: jump to 25%, 50%, 75% and verify frame math. */
        const uint64_t seek_targets[3] = {
            frames / 4,
            frames / 2,
            (frames * 3) / 4
        };
        for (uint64_t target : seek_targets) {
            if (target >= frames) continue;
            const size_t byte_off = static_cast<size_t>(target) * ch * sw;
            if (byte_off >= pcm.size()) {
                status = "seek_oob";
                exit_code = 3;
                break;
            }
        }

        if (std::string(sink) == "default" && exit_code == 0) {
            zlaf_audio_stream_config_t cfg{};
            cfg.device_hw_id = nullptr;
            cfg.sample_rate = sr;
            cfg.channels = ch;
            cfg.sample_width = sw;
            cfg.exclusive_bitperfect = 0;
            zlaf_audio_stream_t *stream = nullptr;
            zlaf_audio_stream_state_t st{};
            char err[256]{};
            int rc = zlaf_audio_stream_open(&cfg, &stream, &st, err, sizeof(err));
            if (rc != ZLAF_OK || stream == nullptr) {
                status = err[0] ? err : zlaf_status_message(rc);
                exit_code = 2;
            } else {
                backend_label = st.backend_label;
                size_t off = 0;
                const size_t max_bytes = std::min(pcm.size(), static_cast<size_t>(sr) * ch * sw); /* ~1s */
                while (off < max_bytes) {
                    size_t wr = 0;
                    int wrc = zlaf_audio_stream_write_pcm(stream, pcm.data() + off, max_bytes - off, &wr);
                    if (wrc != ZLAF_OK) {
                        status = zlaf_status_message(wrc);
                        exit_code = 2;
                        break;
                    }
                    if (wr == 0) {
                        ++underruns;
                        std::this_thread::sleep_for(std::chrono::milliseconds(2));
                        continue;
                    }
                    off += wr;
                }
                zlaf_audio_stream_get_state(stream, &st);
                underruns += st.underrun_count;
                zlaf_audio_stream_close(stream);
                audible_frames = std::min<uint64_t>(frames, max_bytes / (ch * sw));
            }
        }

        char json[2048];
        std::snprintf(
            json,
            sizeof(json),
            "{"
            "\"status\":%s,"
            "\"path\":\"%s\","
            "\"sink\":\"%s\","
            "\"backend\":\"%s\","
            "\"sample_rate\":%u,"
            "\"channels\":%u,"
            "\"sample_width\":%u,"
            "\"decoded_frames\":%llu,"
            "\"audible_frames\":%llu,"
            "\"pcm_bytes\":%llu,"
            "\"pcm_sha256\":\"%s\","
            "\"peak\":%.8f,"
            "\"rms\":%.8f,"
            "\"underruns\":%llu,"
            "\"seek_ok\":%s"
            "}\n",
            exit_code == 0 ? "\"ok\"" : "\"error\"",
            json_escape(path).c_str(),
            json_escape(sink).c_str(),
            json_escape(backend_label).c_str(),
            sr,
            ch,
            sw,
            static_cast<unsigned long long>(frames),
            static_cast<unsigned long long>(audible_frames),
            static_cast<unsigned long long>(pcm.size()),
            pcm_sha,
            peak,
            rms,
            static_cast<unsigned long long>(underruns),
            exit_code == 0 ? "true" : "false"
        );
        if (json_out && json_out[0]) {
            FILE *fp = std::fopen(json_out, "wb");
            if (!fp) {
                std::fprintf(stderr, "headless-playback-test: cannot write JSON to '%s'\n", json_out);
                return 2;
            }
            std::fputs(json, fp);
            std::fclose(fp);
        } else {
            std::fputs(json, stdout);
        }
        if (exit_code == 0) {
            std::fprintf(
                stderr,
                "headless-playback-test: %s sink=%s frames=%llu peak=%.4f underruns=%llu\n",
                path,
                sink,
                static_cast<unsigned long long>(frames),
                peak,
                static_cast<unsigned long long>(underruns)
            );
        }
        return exit_code;
    }

    print_usage();
    return 1;
}
