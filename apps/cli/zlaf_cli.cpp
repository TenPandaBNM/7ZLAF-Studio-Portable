#include "zlaf/zlaf_core.h"
#include "../src/sha256.hpp"
#include "../src/wav_io.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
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

struct CliRuntime {
    bool quiet = false;
    bool verbose = false;
};

CliRuntime g_cli;

bool arg_is_help(int argc, char **argv, int from_index) {
    for (int i = from_index; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") return true;
    }
    return false;
}

void verbose_note(const char *msg) {
    if (g_cli.verbose) std::fprintf(stderr, "note: %s\n", msg);
}

void fail_op(const char *summary, const char *detail, const char *hint = nullptr) {
    std::fprintf(stderr, "Error: %s\n", summary);
    if (detail && detail[0]) std::fprintf(stderr, "  %s\n", detail);
    if (hint && hint[0]) std::fprintf(stderr, "  Hint: %s\n", hint);
    else std::fprintf(stderr, "  Hint: run '7zlaf-cli <command> --help' for usage.\n");
}

void print_common_footer() {
    std::printf(
        "\nGlobal flags: -q, --quiet (suppress progress on stderr)  |  -v, --verbose (extra diagnostics on stderr)\n"
        "Exit codes: 0 success | 1 usage or unknown command | 2 I/O or operation failure | 3 verify mismatch\n"
        "Streams: command results on stdout; progress and diagnostics on stderr (use --quiet when scripting).\n"
        "Paths: quote paths that contain spaces; on PowerShell prefer single-quoted paths. See docs/CLI.md.\n"
        "Per-command help: 7zlaf-cli <command> --help\n"
        "Shell completion: 7zlaf-cli completion bash | 7zlaf-cli completion powershell\n"
    );
}

void print_completion_bash() {
    std::printf(
        R"ZLAF_BASH(# 7zlaf-cli bash completion — eval "$(7zlaf-cli completion bash)"
_7zlaf_cli_completions() {
    local cur prev words cword
    _init_completion || return
    local cmds="budget info encode decode convert verify benchmark tags-read tags-write devices spectrum play cd-drives cd-toc cd-rip hwinfo version licenses completion help"
    local global_flags="-q --quiet -v --verbose -h --help"
    if [[ $cword -eq 1 ]]; then
        COMPREPLY=($(compgen -W "$cmds $global_flags" -- "$cur"))
        return
    fi
    case "${words[1]}" in
        encode|convert|cd-rip)
            COMPREPLY=($(compgen -W "--backend --profile -f --overwrite --help -h --title --artist --album --year --artwork" -- "$cur"))
            ;;
        decode)
            COMPREPLY=($(compgen -W "--threads --help -h" -- "$cur"))
            ;;
        verify)
            COMPREPLY=($(compgen -W "--backend --profile --json --tamper --help -h" -- "$cur"))
            ;;
        tags-write)
            COMPREPLY=($(compgen -W "--title --artist --album --year --genre --track --artwork --remove-artwork --help -h" -- "$cur"))
            ;;
        tags-read|info|spectrum|play|cd-toc)
            COMPREPLY=($(compgen -W "--help -h" -- "$cur"))
            ;;
        play)
            COMPREPLY=($(compgen -W "--device --exclusive --seconds --help -h" -- "$cur"))
            ;;
        benchmark)
            COMPREPLY=($(compgen -W "--source --backend --profile --help -h" -- "$cur"))
            ;;
        cd-rip)
            COMPREPLY=($(compgen -W "--fast --secure --paranoid --c2 --offset -f --overwrite --backend --help -h" -- "$cur"))
            ;;
        completion)
            COMPREPLY=($(compgen -W "bash powershell pwsh" -- "$cur"))
            ;;
        *)
            COMPREPLY=($(compgen -W "--help -h" -- "$cur"))
            ;;
    esac
}
complete -F _7zlaf_cli_completions 7zlaf-cli
)ZLAF_BASH"
    );
}

void print_completion_powershell() {
    std::printf(
        R"ZLAF_PS(# 7zlaf-cli PowerShell completion — dot-source this file or add to your profile.
Register-ArgumentCompleter -Native -CommandName 7zlaf-cli -ScriptBlock {
    param($wordToComplete, $commandAst, $cursorPosition)
    $tokens = $commandAst.ToString() -split '\s+' | Where-Object { $_ }
    $globalFlags = @('-q','--quiet','-v','--verbose','-h','--help')
    $cmds = @(
        'budget','info','encode','decode','convert','verify','benchmark',
        'tags-read','tags-write','devices','spectrum','play',
        'cd-drives','cd-toc','cd-rip','hwinfo','version','licenses','completion','help'
    )
  if ($tokens.Count -le 2 -and $tokens[0] -match '7zlaf') {
        $cmds + $globalFlags | Where-Object { $_ -like "$wordToComplete*" } | ForEach-Object { [System.Management.Automation.CompletionResult]::new($_, $_, 'Parameter', $_) }
        return
    }
    $sub = $tokens[1]
    $flags = switch ($sub) {
        'encode' { @('--backend','--profile','-f','--overwrite','--title','--artist','--album','--year','--artwork','--help','-h') }
        'convert' { @('--backend','-f','--overwrite','--help','-h') }
        'decode' { @('--threads','--help','-h') }
        'verify' { @('--backend','--profile','--json','--tamper','--help','-h') }
        'tags-write' { @('--title','--artist','--album','--year','--genre','--track','--artwork','--remove-artwork','--help','-h') }
        'benchmark' { @('--source','--backend','--profile','--help','-h') }
        'play' { @('--device','--exclusive','--seconds','--help','-h') }
        'cd-rip' { @('--fast','--secure','--paranoid','--c2','--offset','--backend','-f','--overwrite','--help','-h') }
        'completion' { @('bash','powershell','pwsh') }
        default { @('--help','-h') }
    }
    $flags | Where-Object { $_ -like "$wordToComplete*" } | ForEach-Object { [System.Management.Automation.CompletionResult]::new($_, $_, 'Parameter', $_) }
}
)ZLAF_PS"
    );
}

void print_encode_help() {
    std::printf(
        "7zlaf-cli encode — WAV PCM to .7ZLAF\n"
        "Usage:\n"
        "  7zlaf-cli encode <in.wav> <out.7zlaf> [options]\n"
        "\nOptions:\n"
        "  --backend <id>     v6_standard (default), v6_potato, v6_high, v6_experimental, classic\n"
        "  --profile <name>   Fast | Aggressive | Insane (classic backend only)\n"
        "  -f, --overwrite    Replace an existing output file\n"
        "  --title, --artist, --album, --year   Embed tags\n"
        "  --artwork <file>   Embed cover image (JPEG/PNG/WebP/GIF/BMP)\n"
        "\nExamples:\n"
        "  7zlaf-cli encode track.wav album.7zlaf\n"
        "  7zlaf-cli encode \"C:\\My Music\\track.wav\" out.7zlaf --backend v6_high -f\n"
        "  7zlaf-cli -q encode track.wav out.7zlaf --title \"Song\" --artist \"Band\"\n"
    );
    print_common_footer();
}

void print_decode_help() {
    std::printf(
        "7zlaf-cli decode — .7ZLAF to RIFF WAV\n"
        "Usage:\n"
        "  7zlaf-cli decode <in.7zlaf> <out.wav> [--threads N]\n"
        "\nExamples:\n"
        "  7zlaf-cli decode album.7zlaf restored.wav\n"
        "  7zlaf-cli decode album.7zlaf restored.wav --threads 4\n"
    );
    print_common_footer();
}

void print_convert_help() {
    std::printf(
        "7zlaf-cli convert — decode any supported input and encode to .7ZLAF\n"
        "Usage:\n"
        "  7zlaf-cli convert <in.audio> <out.7zlaf> [--backend <id>] [-f]\n"
        "\nExamples:\n"
        "  7zlaf-cli convert track.flac track.7zlaf\n"
        "  7zlaf-cli convert \"my track.m4a\" \"my track.7zlaf\" --backend classic -f\n"
    );
    print_common_footer();
}

void print_verify_help() {
    std::printf(
        "7zlaf-cli verify — bit-exact round-trip check (PCM -> .7ZLAF -> PCM, SHA-256)\n"
        "Usage:\n"
        "  7zlaf-cli verify <file|directory> [--backend <id>] [--profile P] [--json] [--tamper]\n"
        "\nOptions:\n"
        "  --json             One JSON object per file on stdout (for scripting)\n"
        "  --tamper           Flip bits in the encoded stream and confirm detection\n"
        "\nExit code 3 when round-trip is not bit-exact (stdout still reports details).\n"
        "\nExamples:\n"
        "  7zlaf-cli verify track.wav --tamper\n"
        "  7zlaf-cli verify ./album_wavs --json -q\n"
    );
    print_common_footer();
}

void print_tags_read_help() {
    std::printf(
        "7zlaf-cli tags-read — print tags and stream info from a media file\n"
        "Usage:\n"
        "  7zlaf-cli tags-read <media_file>\n"
        "\nExample:\n"
        "  7zlaf-cli tags-read \"Artist - Title.flac\"\n"
    );
    print_common_footer();
}

void print_tags_write_help() {
    std::printf(
        "7zlaf-cli tags-write — update tags (and optional artwork) in place\n"
        "Usage:\n"
        "  7zlaf-cli tags-write <media_file> [--title T] [--artist A] [--album B]\n"
        "                          [--year Y] [--genre G] [--track N]\n"
        "                          [--artwork <img>] [--remove-artwork]\n"
        "\nExample:\n"
        "  7zlaf-cli tags-write track.flac --title \"New title\" --artist \"Band\"\n"
    );
    print_common_footer();
}

void print_benchmark_help() {
    std::printf(
        "7zlaf-cli benchmark — encoder throughput and verification run\n"
        "Usage:\n"
        "  7zlaf-cli benchmark [--source <audio_file>] [--backend <id>] [--profile P]\n"
        "\nExample:\n"
        "  7zlaf-cli benchmark --backend v6_standard --profile Fast\n"
    );
    print_common_footer();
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

bool dispatch_command_help(const std::string &cmd) {
    if (cmd == "encode") { print_encode_help(); return true; }
    if (cmd == "decode") { print_decode_help(); return true; }
    if (cmd == "convert") { print_convert_help(); return true; }
    if (cmd == "verify") { print_verify_help(); return true; }
    if (cmd == "tags-read") { print_tags_read_help(); return true; }
    if (cmd == "tags-write") { print_tags_write_help(); return true; }
    if (cmd == "benchmark") { print_benchmark_help(); return true; }
    return false;
}

void print_usage() {
    std::printf(
        "7ZLAF Native CLI (%s) — C11/C++23 Zero-Python Engine\n"
        "\nUsage: 7zlaf-cli [-q|--quiet] [-v|--verbose] <command> [args]\n"
        "\nEncode / decode / verify:\n"
        "  encode, decode, convert, verify, benchmark\n"
        "Metadata:\n"
        "  info, tags-read, tags-write\n"
        "CD:\n"
        "  cd-drives, cd-toc, cd-rip\n"
        "Playback / analysis:\n"
        "  devices, play, spectrum\n"
        "System:\n"
        "  budget, hwinfo\n"
        "Other:\n"
        "  version, licenses, completion, help\n",
        zlaf_version_string()
    );
    print_common_footer();
    std::printf("\nThird-party licences (0BSD, MIT, BSD-3-Clause, LGPL-3.0 Qt in the GUI): run '7zlaf-cli licenses'.\n");
}

void on_progress(const char *msg, void *user) {
    const auto *rt = static_cast<const CliRuntime *>(user);
    if (rt && rt->quiet) return;
    std::fprintf(stderr, "  %s\n", msg);
}

} // namespace

int main(int argc, char **argv) {
    std::vector<char *> fwd;
    fwd.push_back(argv[0]);
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "-q" || a == "--quiet") {
            g_cli.quiet = true;
            continue;
        }
        if (a == "-v" || a == "--verbose") {
            g_cli.verbose = true;
            continue;
        }
        fwd.push_back(argv[i]);
    }
    argc = static_cast<int>(fwd.size());
    argv = fwd.data();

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
    if (arg_is_help(argc, argv, 2) && dispatch_command_help(cmd)) {
        return 0;
    }
    if (cmd == "completion" && argc >= 3) {
        const std::string shell = argv[2];
        if (shell == "bash") {
            print_completion_bash();
            return 0;
        }
        if (shell == "powershell" || shell == "pwsh") {
            print_completion_powershell();
            return 0;
        }
        fail_op("Unknown completion target", shell.c_str(), "Use: 7zlaf-cli completion bash | powershell");
        return 1;
    }
    if (cmd == "completion") {
        std::fprintf(stderr, "Usage: 7zlaf-cli completion bash | powershell\n");
        return 1;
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
            fail_op("Cannot read .7ZLAF file metadata", zlaf_status_message(rc), "Check the path and that the file is a valid .7ZLAF archive.");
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
        if (arg_is_help(argc, argv, 2)) {
            print_encode_help();
            return 0;
        }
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
                    fail_op("Cannot read artwork file", argv[i], "Check the image path exists and is readable.");
                    return 2;
                }
            }
        }

        verbose_note((std::string("encode backend=") + backend + " profile=" + profile).c_str());
        std::string tags_json = zlaf::serialize_flat_json_object(tags);
        zlaf_encode_options_t opts{};
        opts.backend = backend;
        opts.classic_profile = profile;
        opts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
        opts.artwork_data = art.empty() ? nullptr : art.data();
        opts.artwork_len = art.size();
        opts.progress_cb = on_progress;
        opts.progress_user_data = &g_cli;

        zlaf_encode_stats_t stats{};
        int rc = zlaf_encode_wav_to_v5_file(in_wav, out_7z, overwrite ? 1 : 0, &opts, &stats);
        if (rc != ZLAF_OK) {
            fail_op(
                "Encode failed",
                zlaf_status_message(rc),
                "Input must be a PCM WAV; use -f to overwrite an existing output file, or pick another --backend.");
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
        if (arg_is_help(argc, argv, 2)) {
            print_decode_help();
            return 0;
        }
        int32_t threads = 0;
        for (int i = 4; i < argc; ++i) {
            if (std::strcmp(argv[i], "--threads") == 0 && i + 1 < argc) {
                threads = std::atoi(argv[++i]);
            }
        }
        verbose_note(threads > 0 ? (std::string("decode threads=") + std::to_string(threads)).c_str() : "decode threads=auto");
        int rc = zlaf_decode_file_to_wav(argv[2], argv[3], threads, nullptr);
        if (rc != ZLAF_OK) {
            fail_op("Decode failed", zlaf_status_message(rc), "Check the input is a valid .7ZLAF file and the output path is writable.");
            return 2;
        }
        std::printf("Decoded '%s' -> '%s'\n", argv[2], argv[3]);
        return 0;
    }

    if (cmd == "tags-read" && argc >= 3) {
        if (arg_is_help(argc, argv, 2)) {
            print_tags_read_help();
            return 0;
        }
        zlaf_media_tags_t t{};
        int rc = zlaf_read_media_tags(argv[2], &t);
        if (rc != ZLAF_OK) {
            fail_op("tags-read failed", zlaf_status_message(rc), "Use a supported audio file or .7ZLAF with readable metadata.");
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
        if (arg_is_help(argc, argv, 2)) {
            print_tags_write_help();
            return 0;
        }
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
                    fail_op("Cannot read artwork file", argv[i], "Check the image path exists and is readable.");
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
            fail_op("tags-write failed", zlaf_status_message(rc), "Ensure the file format supports tag updates and the path is writable.");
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
        ropts.progress_user_data = &g_cli;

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
        if (arg_is_help(argc, argv, 2)) {
            print_verify_help();
            return 0;
        }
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
        if (arg_is_help(argc, argv, 2)) {
            print_convert_help();
            return 0;
        }
        const char *in_p = argv[2];
        const char *out_p = argv[3];
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        bool overwrite = false;
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-f" || a == "--overwrite") overwrite = true;
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
        }
        verbose_note((std::string("convert backend=") + backend).c_str());
        zlaf_encode_options_t opts{};
        opts.backend = backend;
        opts.classic_profile = "Fast";
        opts.progress_cb = on_progress;
        opts.progress_user_data = &g_cli;
        zlaf_encode_stats_t st{};
        char err[256]{};
        int rc = zlaf_convert_any_audio_to_v5_file(in_p, out_p, overwrite ? 1 : 0, &opts, &st, err, sizeof(err));
        if (rc != ZLAF_OK) {
            fail_op("convert failed", err[0] ? err : zlaf_status_message(rc), "Use a supported input format, writable output path, and -f to overwrite.");
            return 2;
        }
        std::printf(
            "Converted '%s' -> '%s' [%s, %d workers, %.2f%% savings, SHA-256=%s]\n",
            in_p, out_p, st.backend_label, st.budget.effective_workers, st.savings_pct, st.pcm_sha256
        );
        return 0;
    }

    if (cmd == "benchmark") {
        if (arg_is_help(argc, argv, 2)) {
            print_benchmark_help();
            return 0;
        }
        const char *src = nullptr;
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        const char *profile = "Fast";
        for (int i = 2; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--source" && i + 1 < argc) src = argv[++i];
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
            else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
        }
        verbose_note((std::string("benchmark backend=") + backend + " profile=" + profile).c_str());
        zlaf_benchmark_result_t res{};
        int rc = zlaf_run_encoder_benchmark(src, backend, profile, 30.0, nullptr, on_progress, &g_cli, &res);
        if (rc != ZLAF_OK || !res.passed) {
            fail_op("benchmark failed", res.error_message[0] ? res.error_message : zlaf_status_message(rc), nullptr);
            return 2;
        }
        std::printf("%s\n", res.raw_log);
        return 0;
    }

    fail_op("Unknown command", cmd.c_str(), "Run '7zlaf-cli --help' for the command list.");
    print_usage();
    return 1;
}
