#include "zlaf/zlaf_core.h"
#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_v7.h"
#include "../src/r128_replaygain.hpp"
#include "../src/sha256.hpp"
#include "../src/wav_io.hpp"
#include "../src/zlaf_json.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <conio.h>
#include <io.h>
#include <windows.h>
#include <shellapi.h>
#else
#include <csignal>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

bool g_quiet = false;
bool g_verbose = false;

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

/* Terminal styling in classic DOS dress (MS-DOS EDIT / Turbo Pascal era):
 * double-line box panels in bold white on blue with a yellow accent, ALL-CAPS
 * yellow section headings, light-grey body text, white-on-red Error: and
 * black-on-yellow Warning: labels, and a grey status bar for the exit codes.
 * Symbols fall back to ASCII for non-UTF-8 locales, and colour is used only
 * when the stream is a TTY, NO_COLOR is unset (or empty) and TERM is not
 * dumb. Piped output stays plain; decorative panels/symbols appear only on a
 * TTY so scripted output keeps its structure. No alternate screen, no cursor
 * addressing: it stays a CLI. */
struct Style {
    bool tty = false;
    bool colour = false;
    bool utf8 = false;
    const char *reset = "";
    const char *bold = "";
    const char *dim = "";
    const char *red = "";
    const char *green = "";
    const char *yellow = "";
    const char *cyan = "";
    const char *body = "";          /* light grey body text */
    const char *heading = "";       /* bold yellow section headings */
    const char *group = "";         /* bold cyan group labels */
    const char *panel = "";         /* bold white on blue header panel */
    const char *panel_accent = "";  /* bold yellow on blue (version) */
    const char *error_label = "";   /* white on red */
    const char *warning_label = ""; /* black on yellow */
    const char *status_bar = "";    /* black on light grey */
    const char *check = "X";
    const char *bullet = "*";
    const char *pointer = ">";
};

bool stream_is_tty(FILE *stream) {
#ifdef _WIN32
    return _isatty(_fileno(stream)) != 0;
#else
    return isatty(fileno(stream)) != 0;
#endif
}

bool locale_is_utf8() {
#ifdef _WIN32
    return GetConsoleOutputCP() == CP_UTF8;
#else
    const char *loc = std::getenv("LC_ALL");
    if (!loc || !*loc) loc = std::getenv("LC_CTYPE");
    if (!loc || !*loc) loc = std::getenv("LANG");
    if (!loc) return false;
    std::string lower(loc);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.find("utf-8") != std::string::npos || lower.find("utf8") != std::string::npos;
#endif
}

#ifdef _WIN32
/* Switch the console to UTF-8 so box-drawing output renders, restoring the
 * original code page at exit. Returns true when UTF-8 output is active. */
UINT saved_console_cp = 0;
void restore_console_cp() {
    if (saved_console_cp) SetConsoleOutputCP(saved_console_cp);
}
bool enable_utf8_console() {
    if (GetConsoleOutputCP() == CP_UTF8) return true;
    saved_console_cp = GetConsoleOutputCP();
    if (!SetConsoleOutputCP(CP_UTF8)) {
        saved_console_cp = 0;
        return false;
    }
    std::atexit(restore_console_cp);
    return true;
}

/* Enable ANSI/VT processing on the console; report whether it is available. */
bool enable_vt_processing(FILE *stream) {
    const HANDLE handle = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream)));
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD mode = 0;
    if (!GetConsoleMode(handle, &mode)) return false;
    if (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) return true;
    return SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}
#endif

Style style_for(FILE *stream) {
    Style style;
    style.tty = stream_is_tty(stream);
#ifdef _WIN32
    /* Windows consoles rarely start in UTF-8; switch (and restore at exit)
     * rather than falling back to ASCII borders. */
    style.utf8 = style.tty ? enable_utf8_console() : locale_is_utf8();
#else
    style.utf8 = locale_is_utf8();
#endif
    if (style.utf8) {
        style.check = "âˆš";   /* CP437 square-root tick, as DOS apps drew it */
        style.bullet = "â– ";
        style.pointer = "â–º";
    }
    const char *no_color = std::getenv("NO_COLOR");
    const char *term = std::getenv("TERM");
#ifdef _WIN32
    /* TERM is normally unset on Windows; only an explicit "dumb" disables
     * colour there. VT availability is checked below. */
    style.colour = style.tty && (!no_color || !*no_color) &&
                   !(term && std::strcmp(term, "dumb") == 0);
#else
    style.colour = style.tty && (!no_color || !*no_color) && term && *term &&
                   std::strcmp(term, "dumb") != 0;
#endif
#ifdef _WIN32
    if (style.colour && !enable_vt_processing(stream)) style.colour = false;
#endif
    if (style.colour) {
        style.reset = "\033[0m";
        style.bold = "\033[1m";
        style.dim = "\033[2m";
        style.red = "\033[1;31m";
        style.green = "\033[1;32m";
        style.yellow = "\033[1;33m";
        style.cyan = "\033[1;36m";
        style.body = "\033[37m";
        style.heading = "\033[1;33m";
        style.group = "\033[1;36m";
        style.panel = "\033[1;37;44m";
        style.panel_accent = "\033[1;33;44m";
        style.error_label = "\033[1;37;41m";
        style.warning_label = "\033[1;30;43m";
        style.status_bar = "\033[1;30;47m";
    }
    return style;
}

/* DOS double-line header panel (TTY only): bold white on blue, yellow
 * version accent, 78 columns wide for classic 80-column terminals. The
 * title is upper-cased; non-UTF-8 locales get an ASCII =/+/| panel. */
void print_box_header(FILE *out, const std::string &title, const std::string &right) {
    const Style style = style_for(out);
    if (!style.tty) return;
    const char *tl = style.utf8 ? "â•”" : "+";
    const char *tr = style.utf8 ? "â•—" : "+";
    const char *bl = style.utf8 ? "â•š" : "+";
    const char *br = style.utf8 ? "â•" : "+";
    const char *h = style.utf8 ? "â•" : "=";
    const char *v = style.utf8 ? "â•‘" : "|";
    std::string upper = title;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    std::string line;
    for (int i = 0; i < 76; ++i) line += h;
    int pad = 72 - static_cast<int>(upper.size()) - static_cast<int>(right.size());
    if (pad < 1) pad = 1;
    std::fprintf(out, "%s%s%s%s%s\n", style.panel, tl, line.c_str(), tr, style.reset);
    std::fprintf(out, "%s%s  %s%*s%s%s%s  %s%s\n",
                 style.panel, v, upper.c_str(), pad, "",
                 style.panel_accent, right.c_str(), style.panel, v, style.reset);
    std::fprintf(out, "%s%s%s%s%s\n", style.panel, bl, line.c_str(), br, style.reset);
}

/* Exit-codes footer: a DOS grey status bar on a colour TTY, plain text
 * otherwise (piped output keeps the same information, unadorned). */
void print_exit_codes_footer(FILE *out) {
    const Style style = style_for(out);
    if (style.colour) {
        std::fprintf(out, "\n%s %-76s %s\n", style.status_bar,
                     "EXIT CODES: 0 OK   1 USAGE ERROR   2 I/O FAILURE   3 VERIFY MISMATCH",
                     style.reset);
    } else {
        std::fprintf(out,
                     "\nEXIT CODES: 0 success, 1 usage error / unknown command or flag,\n"
                     "            2 I/O or operation failure, 3 verification mismatch.\n");
    }
}

/* "âˆš " in bold green on a TTY, nothing when piped (structure unchanged). */
std::string success_mark() {
    const Style style = style_for(stdout);
    if (!style.tty) return "";
    return std::string(style.green) + style.check + style.reset + " ";
}

void print_error_prefix() {
    const Style style = style_for(stderr);
    if (style.colour) std::fprintf(stderr, "%s Error: %s ", style.error_label, style.reset);
    else std::fprintf(stderr, "Error: ");
}

void print_warning(const std::string &message) {
    const Style style = style_for(stderr);
    if (style.colour) std::fprintf(stderr, "%s Warning: %s %s\n", style.warning_label, style.reset, message.c_str());
    else std::fprintf(stderr, "Warning: %s\n", message.c_str());
}

/* DEF-02: true when two user-supplied path strings resolve to the same file.
 * Canonical form is compared first (handles symlinks, '.', '..', and the
 * on-disk case of existing files); when the output does not exist yet we fall
 * back to absolute + lexically normal. Comparison is case-insensitive on
 * Windows so alias spellings ('A.WAV' vs '.\\a.wav') are caught too. */
bool same_file_path(const char *a_u8, const char *b_u8) {
    if (!a_u8 || !b_u8) return false;
    const auto a = zlaf::path_from_utf8(a_u8);
    const auto b = zlaf::path_from_utf8(b_u8);
    std::error_code ec;
    const auto ca = std::filesystem::canonical(a, ec);
    if (ec) {
        const auto na = std::filesystem::absolute(a).lexically_normal();
        const auto nb = std::filesystem::absolute(b).lexically_normal();
#ifdef _WIN32
        return _wcsicmp(na.c_str(), nb.c_str()) == 0;
#else
        return na == nb;
#endif
    }
    const auto cb = std::filesystem::canonical(b, ec);
    if (ec) {
        const auto nb = std::filesystem::absolute(b).lexically_normal();
#ifdef _WIN32
        return _wcsicmp(ca.c_str(), nb.c_str()) == 0;
#else
        return ca == nb;
#endif
    }
#ifdef _WIN32
    return _wcsicmp(ca.c_str(), cb.c_str()) == 0;
#else
    return ca == cb;
#endif
}

/* Refuses a verb whose input and output are the same file (DEF-02: '-f' with
 * input == output used to destroy the source in place). Returns 2 (the caller's
 * error exit) when they collide, 0 otherwise. */
int reject_same_file(const char *cmd_name, const char *in_u8, const char *out_u8) {
    if (!same_file_path(in_u8, out_u8)) return 0;
    print_error_prefix();
    std::fprintf(stderr, "%s: input and output are the same file ('%s') — "
                         "pass a different output path (or drop -f)\n",
                 cmd_name, in_u8);
    return 2;
}

/* DEF-13(c): DOS device names (CON, NUL, COM1, ...) with any extension used to
 * create real, hard-to-delete files or hit the device. Returns true when the
 * path's stem (trailing spaces/dots trimmed, uppercased) is a reserved name. */
bool is_reserved_device_path(const char *out_u8) {
    if (!out_u8) return false;
    const auto p = zlaf::path_from_utf8(out_u8);
    std::string stem = zlaf::path_to_utf8(p.stem());
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") return true;
    if (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT"))) {
        return stem[3] >= '1' && stem[3] <= '9';
    }
    return false;
}

/* Refuses an output path whose stem is a reserved DOS device name. Returns 2
 * on collision, 0 otherwise. */
int reject_reserved_device_output(const char *cmd_name, const char *out_u8) {
    if (!is_reserved_device_path(out_u8)) return 0;
    print_error_prefix();
    std::fprintf(stderr, "%s: output '%s' is a reserved device name "
                         "(CON/NUL/PRN/AUX/COM1-9/LPT1-9) — pick a different name\n",
                 cmd_name, out_u8);
    return 2;
}

/* DEF-08 (option b, Benjamin 2027-01-01): legacy v5 files — and v8 single-track
 * files, which share the v5 layout — carry no on-disk integrity check: the
 * 40-byte header has no checksum field and no pcm_sha256 is stored, so a
 * corrupted payload decodes with silently different PCM and verify passes.
 * Album/v7 manifests DO store and check pcm_sha256, so they must not match.
 * Returns the container version (5 or 8) when the file is a single-track
 * no-checksum format, 0 otherwise. */
int single_track_no_checksum_version(const char *path_u8) {
    if (!path_u8) return 0;
    std::ifstream f(zlaf::path_from_utf8(path_u8), std::ios::binary);
    if (!f) return 0;
    uint8_t hdr[40]{};
    f.read(reinterpret_cast<char *>(hdr), 40);
    if (static_cast<size_t>(f.gcount()) < 40) return 0;
    if (std::memcmp(hdr, "7ZLAF", 5) != 0) return 0;
    const uint8_t ver = hdr[5];
    if (ver == 5) return 5;
    if (ver != 8) return 0;
    /* v8 discriminator used across the codebase: album layout iff the
     * audio_offset u64 LE at offset 8 equals 64. */
    uint64_t audio_off = 0;
    for (int k = 0; k < 8; ++k) audio_off |= static_cast<uint64_t>(hdr[8 + k]) << (8 * k);
    if (audio_off == 64u) return 0;
    /* DEF-08 option (c): header byte 31 (reserved) == 1 means the file
     * carries the SHA-256 integrity trailer — a real check exists, so no
     * warning. Pre-change v8 singles and all v5 files keep the warning. */
    if (hdr[31] == 1) return 0;
    return 8;
}

/* DEF-08: the one-line stderr warning — once per decoded file, return codes
 * unchanged (a warning, not a new failure mode). */
void warn_single_track_no_checksum(const char *verb, int ver) {
    if (ver == 0) return;
    print_warning(std::string(verb) +
                  ": '.7ZLAF v" + std::to_string(ver) +
                  "' single-track container stores no integrity checksum "
                  "(no pcm_sha256 on disk) — the decoded output could not be "
                  "verified against the original.");
}

/* DEF-07: quick structural integrity — every chunk payload must carry a
 * recognisable codec magic. Full verify decodes each chunk (catching flipped
 * BZMR magics with rc=3), but `info` and `verify --quick` used to return
 * rc=0 on the same files. Chunk layouts: bare BZMR/XZ payload, a wrapped
 * 7ZLAF track frame, or a ZCK container chunk whose compressed payload
 * carries a BZMR (v8/v7) or legacy XZ stream inside its first bytes.
 * Returns "" when everything checks out, else a description of the first
 * bad chunk. */
std::string quick_chunk_magic_check(const std::string &path_utf8) {
    auto has_codec_magic = [](const uint8_t *b, size_t n) {
        for (size_t k = 0; k + 4 <= n; ++k) {
            if (std::memcmp(b + k, "BZMR", 4) == 0) return true;
            if (b[k] == 0xFD && b[k + 1] == '7' && b[k + 2] == 'z' && b[k + 3] == 'X') return true;
        }
        return false;
    };
    zlaf_album_probe_t probe{};
    char perr[256]{};
    if (zlaf_album_probe_file(path_utf8.c_str(), &probe, perr, sizeof(perr)) != ZLAF_OK) {
        return ""; /* probe failure is reported by the caller's own path */
    }
    zlaf_album_chunk_info_t *chunks = nullptr;
    uint32_t cnt = 0;
    char cerr[256]{};
    if (zlaf_album_get_chunks_file(path_utf8.c_str(), &chunks, &cnt, cerr, sizeof(cerr)) != ZLAF_OK) {
        zlaf_album_free_probe(&probe);
        return cerr[0] ? cerr : "chunk table unreadable";
    }
    std::string result;
    if (cnt > 0 && chunks) {
        std::ifstream f(zlaf::path_from_utf8(path_utf8.c_str()), std::ios::binary);
        for (uint32_t i = 0; i < cnt && result.empty(); ++i) {
            if (chunks[i].byte_length == 0) continue;
            const uint64_t abs_off = probe.audio_section_offset + chunks[i].relative_offset;
            uint8_t head[64]{};
            const size_t want = static_cast<size_t>(std::min<uint64_t>(64, chunks[i].byte_length));
            f.clear();
            f.seekg(static_cast<std::streamoff>(abs_off), std::ios::beg);
            f.read(reinterpret_cast<char *>(head), static_cast<std::streamsize>(want));
            const size_t got = static_cast<size_t>(f.gcount());
            if (got < 4) {
                char msg[128];
                std::snprintf(msg, sizeof(msg), "chunk %u is truncated (header unreadable)", i);
                result = msg;
                break;
            }
            const bool wrapped_frame = chunks[i].is_v5_frame != 0 ||
                                       std::memcmp(head, "7ZLA", 4) == 0;
            if (wrapped_frame) continue;
            const bool bare_payload =
                std::memcmp(head, "BZMR", 4) == 0 ||
                (head[0] == 0xFD && head[1] == '7' && head[2] == 'z' && head[3] == 'X');
            if (bare_payload) continue;
            if (std::memcmp(head, "ZCK", 3) != 0) {
                char msg[160];
                std::snprintf(msg, sizeof(msg),
                              "chunk %u starts with unrecognised magic "
                              "%02X %02X %02X %02X (expected BZMR/XZ/ZCK/7ZLAF)",
                              i, head[0], head[1], head[2], head[3]);
                result = msg;
                break;
            }
            /* ZCK container chunk: a compressed payload must carry BZMR/XZ
             * inside; comp_flags==0 (raw ZCK) legitimately has no codec
             * magic. ZCK\x07 (v7) chunks are always compressed. */
            const bool zck_v6 = head[3] == 6;
            const bool raw_zck = zck_v6 && head[11] == 0;
            if (raw_zck) continue;
            if (!has_codec_magic(head, got)) {
                char msg[160];
                std::snprintf(msg, sizeof(msg),
                              "chunk %u carries no BZMR/XZ payload magic in its first %u bytes "
                              "(flipped or corrupt chunk header)", i, static_cast<unsigned>(got));
                result = msg;
            }
        }
    }
    std::free(chunks); /* zlaf_free_buffer is a free() wrapper; std::free matches the core's malloc */
    zlaf_album_free_probe(&probe);
    return result;
}

/* Independent bit-exact round-trip check: source PCM -> .7ZLAF v8 -> PCM, compared byte-for-byte and by SHA-256.
 * Optional tamper trials flip single bits inside the encoded stream and confirm the check notices. */
void copy_cstr_cli(char *dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

const char *mime_to_image_ext(std::string_view mime) {
    if (mime == "image/png") return ".png";
    if (mime == "image/jpeg" || mime == "image/jpg") return ".jpg";
    if (mime == "image/webp") return ".webp";
    if (mime == "image/gif") return ".gif";
    if (mime == "image/bmp") return ".bmp";
    return ".img";
}

bool is_supported_audio_ext(const std::string &e) {
    return e == ".wav" || e == ".wave" || e == ".flac" || e == ".7zlaf" ||
           e == ".mp3" || e == ".m4a" || e == ".ogg" || e == ".opus" ||
           e == ".aiff" || e == ".aif";
}

int verify_v6_container(const std::string &path_utf8, bool quick, bool tamper, bool json) {
    const auto fs_path = zlaf::path_from_utf8(path_utf8.c_str());
    std::error_code ec;
    const uint64_t encoded_bytes = std::filesystem::file_size(fs_path, ec);
    if (ec) {
        print_error_prefix();
        std::fprintf(stderr, "verify: cannot stat '%s'\n", path_utf8.c_str());
        return 2;
    }

    const double t0 = steady_seconds();
    zlaf_album_verify_report_t rep{};
    const int vrc = zlaf_album_verify_file(path_utf8.c_str(), quick ? 1 : 0, nullptr, &rep);
    if (vrc == ZLAF_ERR_IO && rep.failed_chunk_index < 0) {
        print_error_prefix();
        std::fprintf(stderr, "verify: cannot read '%s': %s\n",
                     path_utf8.c_str(), rep.error_message[0] ? rep.error_message : zlaf_status_message(vrc));
        return 2;
    }

    zlaf_album_probe_t probe{};
    char perr[256]{};
    const int prc = zlaf_album_probe_file(path_utf8.c_str(), &probe, perr, sizeof(perr));

    bool ok = (vrc == ZLAF_OK && rep.ok != 0 && prc == ZLAF_OK);
    std::string err_msg = rep.error_message[0] ? rep.error_message : (perr[0] ? perr : "");
    std::string decoded_sha;
    /* DEF-07: quick verify also validates the chunk magics it can see without
     * decoding (full verify keeps catching everything via chunk decode). */
    if (ok && quick) {
        if (const std::string bad = quick_chunk_magic_check(path_utf8); !bad.empty()) {
            ok = false;
            err_msg = "Quick chunk magic check: " + bad;
        }
    }
    uint64_t exact_pcm_bytes = probe.total_samples * probe.channels * (probe.bit_depth / 8u);
    double exact_duration = probe.sample_rate
        ? (static_cast<double>(probe.total_samples) / probe.sample_rate)
        : 0.0;

    if (ok) {
        zlaf_album_track_info_t *vtrks = nullptr;
        uint32_t vtcnt = 0;
        if (zlaf_album_get_tracks_file(path_utf8.c_str(), &vtrks, &vtcnt, nullptr, nullptr, nullptr, nullptr, 0) == ZLAF_OK &&
            vtcnt > 0 && vtrks) {
            exact_pcm_bytes = 0;
            exact_duration = 0.0;
            for (uint32_t i = 0; i < vtcnt; ++i) {
                const uint64_t dur = (vtrks[i].end_sample >= vtrks[i].start_sample)
                    ? (vtrks[i].end_sample - vtrks[i].start_sample) : 0;
                const uint32_t tsr = vtrks[i].sample_rate ? vtrks[i].sample_rate : probe.sample_rate;
                const uint16_t tch = vtrks[i].channels ? vtrks[i].channels : probe.channels;
                const uint16_t tbd = vtrks[i].bit_depth ? vtrks[i].bit_depth : probe.bit_depth;
                exact_pcm_bytes += dur * static_cast<uint64_t>(tch) * (tbd / 8u);
                if (tsr > 0) exact_duration += static_cast<double>(dur) / static_cast<double>(tsr);
            }
        }
        std::free(vtrks);
    }

    if (ok && !quick) {
        zlaf_album_reader_t *reader = nullptr;
        char rerr[256]{};
        int rrc = zlaf_album_open(path_utf8.c_str(), &reader, rerr, sizeof(rerr));
        if (rrc != ZLAF_OK || !reader) {
            ok = false;
            err_msg = rerr[0] ? rerr : zlaf_status_message(rrc);
        } else {
            // Max valid frame stride is 8 ch * 4 bytes = 32 bytes/frame
            std::vector<uint8_t> buf(65536u * 32u);
            zlaf::Sha256 sha;
            uint64_t decoded_frames = 0;
            zlaf_album_reader_seek(reader, 0);
            while (decoded_frames < probe.total_samples) {
                uint32_t cur_sr = probe.sample_rate;
                uint16_t cur_ch = probe.channels;
                uint16_t cur_bd = probe.bit_depth;
                if (zlaf_album_reader_current_format(reader, &cur_sr, &cur_ch, &cur_bd) != ZLAF_OK) {
                    ok = false;
                    err_msg = "Failed querying current track format during verify";
                    break;
                }
                const size_t cur_fb = static_cast<size_t>(cur_ch) * (cur_bd / 8u);
                const uint32_t ask = static_cast<uint32_t>(
                    std::min<uint64_t>(65536u, probe.total_samples - decoded_frames));
                uint32_t got = 0;
                rrc = zlaf_album_reader_read(reader, buf.data(), ask, &got);
                if (rrc != ZLAF_OK) {
                    ok = false;
                    err_msg = std::string("Chunk decode failed: ") + zlaf_status_message(rrc);
                    break;
                }
                if (got == 0) break;
                sha.update(buf.data(), static_cast<size_t>(got) * cur_fb);
                decoded_frames += got;
            }
            zlaf_album_close(reader);
            if (ok && decoded_frames != probe.total_samples) {
                ok = false;
                err_msg = "Decoded sample count mismatch against manifest total_samples";
            }
            if (ok) {
                decoded_sha = sha.finalize_hex();
            }
        }
    }

    const double dec_sec = steady_seconds() - t0;

    int tamper_trials = 0, tamper_detected = 0;
    if (tamper && ok && probe.chunk_table_offset > probe.audio_section_offset + 16) {
        std::vector<uint8_t> raw;
        if (zlaf::read_file_bytes(fs_path, raw) && raw.size() >= probe.chunk_table_offset) {
            const auto tmp_path = std::filesystem::temp_directory_path(ec) /
                                  ("zlaf_v6_tamper_" + std::to_string(std::rand()) + ".7zlaf");
            const std::string tmp_u8 = zlaf::path_to_utf8(tmp_path);
            const size_t lo = static_cast<size_t>(probe.audio_section_offset);
            const size_t hi = static_cast<size_t>(probe.chunk_table_offset);
            tamper_trials = 8;
            for (int i = 0; i < tamper_trials; ++i) {
                const size_t pos = lo + ((hi - lo) * static_cast<size_t>(i)) / static_cast<size_t>(tamper_trials);
                const uint8_t orig = raw[pos];
                raw[pos] ^= static_cast<uint8_t>(1u << (i & 7));
                int io_err = ZLAF_OK;
                if (zlaf::write_file_bytes_atomic(tmp_path, raw.data(), raw.size(), true, io_err)) {
                    zlaf_album_verify_report_t trep{};
                    const int trc = zlaf_album_verify_file(tmp_u8.c_str(), 0, nullptr, &trep);
                    if (trc != ZLAF_OK || trep.ok == 0) ++tamper_detected;
                }
                raw[pos] = orig;
            }
            std::filesystem::remove(tmp_path, ec);
        }
    }

    const uint16_t channels = probe.channels;
    const uint16_t sample_width = static_cast<uint16_t>(probe.bit_depth / 8u);
    const uint32_t sample_rate = probe.sample_rate;
    const uint64_t pcm_bytes = exact_pcm_bytes;
    const double duration = exact_duration;
    const int cont_ver = (probe.version == 6 || probe.version == 7 || probe.version == 8)
                             ? probe.version : 6;
    const bool is_mixed = (cont_ver == 7)
        ? ((probe.flags & ZLAF_V7_FLAG_HETEROGENEOUS_TRACKS) != 0)
        : ((probe.flags & ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS) != 0);
    const double ratio = pcm_bytes ? (static_cast<double>(encoded_bytes) / static_cast<double>(pcm_bytes)) : 0.0;
    const std::string backend_str = probe.encoder_profile[0]
        ? probe.encoder_profile
        : (probe.encoder_name[0] ? probe.encoder_name : (cont_ver == 7 ? "7ZLAF-v7" : "7ZLAF-v6"));
    const std::string mode_str = probe.container_mode[0] ? probe.container_mode : (probe.is_album ? "album" : "single");

    if (json) {
        std::printf(
            "{\"file\":\"%s\",\"channels\":%u,\"sample_width\":%u,\"sample_rate\":%u,\"duration_sec\":%.3f,"
            "\"pcm_bytes\":%llu,\"encoded_bytes\":%llu,\"ratio\":%.6f,\"encode_sec\":0.0000,\"decode_sec\":%.4f,"
            "\"backend\":\"%s\",\"source_sha256\":\"%s\",\"decoded_sha256\":\"%s\",\"bit_exact\":%s,"
            "\"tamper_trials\":%d,\"tamper_detected\":%d,"
            "\"container_version\":%d,\"container_mode\":\"%s\",\"quick\":%s,\"ok\":%s,"
            "\"tracks_checked\":%u,\"chunks_checked\":%u,\"failed_track_index\":%d,\"failed_chunk_index\":%d,"
            "\"error\":\"%s\"}\n",
            json_escape(path_utf8).c_str(), channels, sample_width, sample_rate, duration,
            static_cast<unsigned long long>(pcm_bytes), static_cast<unsigned long long>(encoded_bytes),
            ratio, dec_sec, json_escape(backend_str).c_str(),
            decoded_sha.c_str(), decoded_sha.c_str(), ok ? "true" : "false",
            tamper_trials, tamper_detected,
            cont_ver, json_escape(mode_str).c_str(), quick ? "true" : "false", ok ? "true" : "false",
            rep.tracks_checked, rep.chunks_checked, rep.failed_track_index, rep.failed_chunk_index,
            json_escape(err_msg).c_str()
        );
        if (!ok) {
            print_error_prefix();
            if (rep.failed_chunk_index >= 0 || rep.failed_track_index >= 0) {
                std::fprintf(stderr, "verify: '%s' failed at track %d, chunk %d: %s\n",
                             path_utf8.c_str(), rep.failed_track_index, rep.failed_chunk_index, err_msg.c_str());
            } else {
                std::fprintf(stderr, "verify: '%s' failed: %s\n", path_utf8.c_str(), err_msg.c_str());
            }
        }
    } else if (!ok) {
        if (!g_quiet) {
            std::printf("[FAIL] 7ZLAF v%d verification failed  %s\n", cont_ver, path_utf8.c_str());
            if (rep.failed_chunk_index >= 0 || rep.failed_track_index >= 0) {
                std::printf("  Affected track %d, chunk %d: %s\n",
                            rep.failed_track_index, rep.failed_chunk_index, err_msg.c_str());
            } else if (!err_msg.empty()) {
                std::printf("  %s\n", err_msg.c_str());
            }
        }
        print_error_prefix();
        if (rep.failed_chunk_index >= 0 || rep.failed_track_index >= 0) {
            std::fprintf(stderr, "verify: '%s' failed at track %d, chunk %d: %s\n",
                         path_utf8.c_str(), rep.failed_track_index, rep.failed_chunk_index, err_msg.c_str());
        } else {
            std::fprintf(stderr, "verify: '%s' failed: %s\n", path_utf8.c_str(), err_msg.c_str());
        }
    } else if (!g_quiet) {
        if (quick) {
            std::printf(
                "%s[PASS] 7ZLAF v%d quick verify (header + manifest)  %s\n"
                "  %u ch, %u-bit, %u Hz%s, %.2f s | %u track(s), %u chunk(s) | .7ZLAF %llu B (%.3f s)\n",
                success_mark().c_str(), cont_ver, path_utf8.c_str(),
                channels, probe.bit_depth, sample_rate, is_mixed ? " [mixed formats]" : "", duration,
                rep.tracks_checked, probe.chunk_count,
                static_cast<unsigned long long>(encoded_bytes), dec_sec
            );
        } else {
            std::printf(
                "%s[PASS] bit-exact 7ZLAF v%d container  %s\n"
                "  %u ch, %u-bit, %u Hz%s, %.2f s | %u track(s), %u chunk(s) | PCM %llu B -> .7ZLAF %llu B (%.2f%% of PCM)\n"
                "  verify+decode %.3f s (%.1fx real time) | PCM SHA-256 %s\n",
                success_mark().c_str(), cont_ver, path_utf8.c_str(),
                channels, probe.bit_depth, sample_rate, is_mixed ? " [mixed formats]" : "", duration,
                rep.tracks_checked, rep.chunks_checked,
                static_cast<unsigned long long>(pcm_bytes), static_cast<unsigned long long>(encoded_bytes),
                ratio * 100.0, dec_sec, dec_sec > 0.0 ? duration / dec_sec : 0.0,
                decoded_sha.c_str()
            );
            if (tamper_trials > 0) {
                std::printf("  tamper control: %d/%d single-bit corruptions of the encoded stream were detected\n",
                            tamper_detected, tamper_trials);
            }
        }
    }

    zlaf_album_free_probe(&probe);
    return ok ? 0 : 3;
}

int verify_one(const std::string &path_utf8, const char *backend, const char *profile, bool tamper, bool json) {
    const auto path = zlaf::path_from_utf8(path_utf8.c_str());
    /* DEF-08: single-track v5/v8 inputs carry no stored checksum — the
     * round-trip below re-encodes and compares against the decoded PCM only,
     * so warn that payload integrity cannot be checked for this format. */
    const int nochecksum_ver = single_track_no_checksum_version(path_utf8.c_str());
    std::vector<uint8_t> pcm;
    uint16_t channels = 0, sample_width = 0;
    uint32_t sample_rate = 0;
    if (lower_ext(path) == ".wav") {
        zlaf::WavPcmData wav;
        int rc = zlaf::read_riff_wav_pcm(path, wav);
        if (rc != ZLAF_OK) {
            print_error_prefix(); std::fprintf(stderr, "verify: cannot read WAV '%s': %s\n", path_utf8.c_str(), zlaf_status_message(rc));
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
            /* DEF-08 option (c): VERIFY_FAILED here can only come from the
             * v8 single-track stored-sha trailer comparison — report it as
             * an integrity failure (rc=3), like the album path does. */
            if (rc == ZLAF_ERR_VERIFY_FAILED) {
                print_error_prefix();
                std::fprintf(stderr, "verify: '%s' failed the stored SHA-256 integrity check (v8 single-track trailer): %s\n",
                             path_utf8.c_str(), err[0] ? err : zlaf_status_message(rc));
                return 3;
            }
            print_error_prefix(); std::fprintf(stderr, "verify: cannot decode '%s': %s\n", path_utf8.c_str(), err[0] ? err : zlaf_status_message(rc));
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
        print_error_prefix(); std::fprintf(stderr, "verify: '%s' contains no PCM audio\n", path_utf8.c_str());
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
        print_error_prefix(); std::fprintf(stderr, "verify: encode failed for '%s': %s\n", path_utf8.c_str(), zlaf_status_message(rc));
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
    } else if (g_quiet) {
        if (!bit_exact) {
            print_error_prefix();
            std::fprintf(stderr, "[FAIL] round trip differs  %s\n", path_utf8.c_str());
        }
    } else {
        std::printf(
            "%s%s  %s\n"
            "  %u ch, %u-bit, %u Hz, %.2f s | PCM %llu B -> .7ZLAF %llu B (%.2f%% of PCM)\n"
            "  encode %.3f s | decode %.3f s (%.1fx real time)\n"
            "  source SHA-256  %s\n"
            "  decoded SHA-256 %s\n",
            bit_exact ? success_mark().c_str() : "",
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
    /* DEF-08: warn once per verified single-track no-checksum file. */
    if (bit_exact && nochecksum_ver != 0) {
        warn_single_track_no_checksum("verify", nochecksum_ver);
    }
    return bit_exact ? 0 : 3;
}

void print_usage(FILE *out) {
    const Style style = style_for(out);
    print_box_header(out, "7ZLAF Native CLI", std::string("v") + zlaf_version_string());
    if (style.tty) std::fprintf(out, "\n");
    std::fprintf(out, "%s", style.body);
    std::fprintf(
        out,
        "Usage: 7zlaf-cli [options] <command> [arguments]\n"
        "       7zlaf-cli <command> --help\n"
        "\n"
        "Encodes, decodes, verifies, tags and plays .7ZLAF lossless audio from\n"
        "the command line, and rips CDs. Run '7zlaf-cli <command> --help' for\n"
        "the flags and examples of one command. With no arguments in an\n"
        "interactive terminal, the DOS-style shell menu opens instead\n"
        "(same as '7zlaf-cli shell').\n"
        "\n"
        "%sCOMMANDS:%s%s\n"
        "  %sENCODE / DECODE / ALBUM%s%s\n"
        "    encode              Encode WAV, folder or .cue (--single-file) to .7ZLAF\n"
        "    convert             Convert audio, folder or .cue (--single-file) to .7ZLAF\n"
        "    decode              Decode .7ZLAF to WAV (or --cue / --split for albums)\n"
        "    pack                Zero-reencode merge of a .7ZLAF folder into an album\n"
        "    unpack              Zero-reencode split of an album into per-track .7ZLAF\n"
        "    verify              Bit-exact round-trip & container CRC check\n"
        "    benchmark           Encoder benchmark / codec comparison\n"
        "  %sINSPECT%s%s\n"
        "    info                Container, stream, encoder, artwork and track details\n"
        "    spectrum            15-band spectrum of the opening window\n"
        "    budget              Worker/RAM budget per encoder backend\n"
        "    hwinfo              System and hardware report\n"
        "  %sTAGS & REPLAYGAIN%s%s\n"
        "    edit                In-place album metadata & deduplicated cover editor\n"
        "    rg-tag              In-place ReplayGain 2.0 + 4x true-peak tagger\n"
        "    tags-read           Show title/artist/album/year/genre/track/artwork\n"
        "    tags-write          Update tags and/or artwork in place\n"
        "  %sPLAYBACK / DEVICES%s%s\n"
        "    devices             List audio output endpoints\n"
        "    play                Play a .7ZLAF or WAV file\n"
        "    --headless-playback-test\n"
        "                        Decode + null-sink playback smoke test (CI)\n"
        "  %sCD RIPPING%s%s\n"
        "    cd-drives           List optical drives\n"
        "    cd-toc              Show a disc's table of contents\n"
        "    cd-rip              Rip one audio track to WAV or .7ZLAF\n"
        "  %sMETA%s%s\n"
        "    shell               Interactive DOS-style menu (terminal only)\n"
        "    completion          Print a bash/zsh/fish/PowerShell completion script\n"
        "    version             Print the version (one line)\n"
        "    licenses            Show open-source licences and third-party notices\n"
        "    help                Show this help, or help for one command\n"
        "\n"
        "%sOPTIONS:%s%s\n"
        "  -q, --quiet           Suppress progress and success summaries (requested\n"
        "                        output, JSON and errors still print).\n"
        "  -v, --verbose         Extra diagnostics on stderr.\n"
        "  -h, --help            Show help for the command (or this text at top level).\n"
        "  --version             Print the version (one line).\n"
        "\n"
        "Global options may go before or after the command. Flags accept\n"
        "--flag value or --flag=value; use -- to stop flag parsing (for file\n"
        "names starting with '-'). Results go to stdout; progress, diagnostics\n"
        "and errors go to stderr. Colour is used only on a terminal and honours\n"
        "NO_COLOR.\n",
        style.heading, style.reset, style.body,
        style.group, style.reset, style.body,
        style.group, style.reset, style.body,
        style.group, style.reset, style.body,
        style.group, style.reset, style.body,
        style.group, style.reset, style.body,
        style.group, style.reset, style.body,
        style.heading, style.reset, style.body
    );
    std::fprintf(out, "%s", style.reset);
    print_exit_codes_footer(out);
    std::fprintf(out, "%sThird-party licences (0BSD, MIT, BSD-3-Clause, LGPL-3.0 Qt in the GUI):\n"
                      "run '7zlaf-cli licenses'.%s\n", style.body, style.reset);
}

struct FlagSpec {
    const char *name;       // long name without leading dashes; "f" is the short -f flag
    bool takes_value;
};

struct CommandSpec {
    const char *name;
    int min_positional;
    int max_positional;
    const char *usage;      // one-line usage, without the leading "7zlaf-cli "
    std::vector<FlagSpec> flags;
    const char *help;       // full per-command help text
};

const char *kBackendChoices = "v6_standard, v6_potato, v6_high, v6_experimental, classic";
const char *kProfileChoices = "Fast, Aggressive, Insane";

const std::vector<CommandSpec> &command_specs() {
    static const std::vector<CommandSpec> specs = {
        {"budget", 0, 0, "budget", {},
         "Usage: 7zlaf-cli budget\n"
         "\n"
         "Show the worker-thread and RAM budget each encoder backend would use\n"
         "on this machine, including any clamping by CPU affinity or free RAM.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli budget\n"},
        {"info", 1, 1, "info <file.7zlaf>", {},
         "Usage: 7zlaf-cli info <file.7zlaf>\n"
         "\n"
         "Probe a .7ZLAF file: container version (.7ZLAF v1..v8; v5-v7 legacy,\n"
         "v8 Album/Single/chunked), stream format, block/chunk layout, encoder\n"
         "details, deduplicated artwork\n"
         "blobs, ReplayGain 2.0 loudness/peak, and per-track table.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli info album.7zlaf\n"},
        {"encode", 2, 2,
         "encode <in.wav|dir|file.cue> <out.7zlaf> [--v7] [--chunk-ms 2000|4000|8000] [--single-file] [--keep-htoa] "
         "[--backend <id>] [--profile Fast|Aggressive|Insane] "
         "[--title T] [--artist A] [--album B] [--year Y] [--artwork <img>] [-f]",
         {{"v7", false}, {"chunk-ms", true}, {"backend", true}, {"profile", true}, {"title", true}, {"artist", true},
          {"album", true}, {"year", true}, {"artwork", true},
          {"single-file", false}, {"keep-htoa", false},
          {"overwrite", false}, {"force", false}, {"f", false}},
         "Usage: 7zlaf-cli encode <in.wav|dir|file.cue> <out.7zlaf> [flags]\n"
         "\n"
         "Encode a WAV file to .7ZLAF v8 (native BZMR streams via libbamboozmr;\n"
         "Cov-LPC-36/48/64 + Cross-FIR + LMS predictors as before), or with --v7\n"
         "to unified chunked .7ZLAF v8 (ZCK\\x08 Cov-LPC), or with --single-file\n"
         "pack a folder of audio files or a .cue sheet into an album container.\n"
         "Refuses to overwrite an existing output unless -f is given.\n"
         "\n"
         "OPTIONS:\n"
         "  --v7               Encode as unified chunked .7ZLAF v8 (ZCK\\x08 Cov-LPC)\n"
         "  --chunk-ms <ms>    Chunk duration: 2000, 4000 (default), or 8000\n"
         "  --single-file      Pack a folder of audio files or a .cue sheet into a\n"
         "                     single-file .7ZLAF v8 Album container\n"
         "  --keep-htoa        Preserve Track 01 INDEX 00 Hidden Track One Audio\n"
         "                     when packing a .cue sheet with --single-file\n"
         "  --backend <id>     Encoder backend: v6_standard (default), v6_potato,\n"
         "                     v6_high, v6_experimental or classic\n"
         "  --profile <name>   Predictor profile: Fast (default, Cov-LPC-36),\n"
         "                     Aggressive (Cov-LPC-48) or Insane (Cov-LPC-64)\n"
         "  --title <text>     Embedded title tag\n"
         "  --artist <text>    Embedded artist / album-artist tag\n"
         "  --album <text>     Embedded album tag\n"
         "  --year <text>      Embedded year / release date tag\n"
         "  --artwork <img>    Embed cover artwork from an image file\n"
         "  -f, --overwrite    Overwrite the output file if it exists\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli encode track.wav track.7zlaf --title \"Song\" --artist \"Band\"\n"
         "  7zlaf-cli encode track.wav track.7zlaf --v7 --chunk-ms 4000\n"
         "  7zlaf-cli encode ./disc1 album.7zlaf --single-file --album \"Disc 1\"\n"
         "  7zlaf-cli encode rip.cue album.7zlaf --single-file --keep-htoa\n"},
        {"decode", 2, 2,
         "decode <in.7zlaf> <out.wav|out_dir> [--threads N] [--cue] [--split] [--no-art] [-f]",
         {{"threads", true}, {"cue", false}, {"split", false}, {"no-art", false},
          {"overwrite", false}, {"force", false}, {"f", false}},
         "Usage: 7zlaf-cli decode <in.7zlaf> <out.wav|out_dir> [flags]\n"
         "\n"
         "Decode a .7ZLAF file back to bit-identical WAV/RF64. For .7ZLAF v6/v8\n"
         "Album containers, --cue exports a contiguous WAV/RF64 + UTF-8 .cue\n"
         "sheet + cover art, and --split exports individual per-track WAV files\n"
         "into <out_dir>. Legacy v5/v6 XZ payloads decode through libbamboozmr's\n"
         "XZ decode-only path.\n"
         "\n"
         "OPTIONS:\n"
         "  --threads <N>      Decoder worker threads (0 = automatic, the default)\n"
         "  --cue              Export .7ZLAF v6/v8 album as contiguous WAV/RF64 + .cue\n"
         "  --split            Export .7ZLAF v6/v8 album as per-track WAVs in <out_dir>\n"
         "  --no-art           Do not extract embedded cover art alongside --cue/--split\n"
         "  -f, --overwrite    Overwrite existing output files\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli decode track.7zlaf track.wav\n"
         "  7zlaf-cli decode album.7zlaf album.wav --cue\n"
         "  7zlaf-cli decode album.7zlaf ./tracks_wav --split\n"},
        {"pack", 2, 2,
         "pack <input_dir> <output.7zlaf> [--v7] [--chunk-ms 2000|4000|8000] [--profile Fast|Aggressive|Insane] "
         "[--album <str>] [--artist <str>] [--renumber] [--no-verify] [-f|--force]",
         {{"v7", false}, {"chunk-ms", true}, {"profile", true}, {"album", true}, {"artist", true}, {"renumber", false},
          {"no-verify", false}, {"force", false}, {"f", false}},
         "Usage: 7zlaf-cli pack <input_dir> <output.7zlaf> [flags]\n"
         "\n"
         "Merge a folder of .7ZLAF track files into a single-file .7ZLAF v8 Album\n"
         "container with ZERO audio re-encoding (or with --v7 encode into a unified\n"
         "chunked .7ZLAF v8 Album container using Cov-LPC-36/48/64 chunks).\n"
         "\n"
         "OPTIONS:\n"
         "  --v7               Pack into unified chunked .7ZLAF v8 (ZCK\\x08 Cov-LPC)\n"
         "  --chunk-ms <ms>    Chunk duration: 2000, 4000 (default), or 8000\n"
         "  --profile <name>   Predictor profile: Fast, Aggressive, or Insane\n"
         "  --album <str>      Override album title in the manifest\n"
         "  --artist <str>     Override album artist in the manifest\n"
         "  --renumber         Renumber merged tracks sequentially 1..N\n"
         "  --no-verify        Skip post-pack container CRC-32 verification\n"
         "  -f, --force        Overwrite <output.7zlaf> if it already exists\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli pack ./tracks album.7zlaf --album \"Live\" --renumber\n"
         "  7zlaf-cli pack ./wav_tracks album_v7.7zlaf --v7 --chunk-ms 4000\n"},
        {"unpack", 2, 2,
         "unpack <album.7zlaf> <output_dir> [--no-verify] [-f|--force]",
         {{"no-verify", false}, {"force", false}, {"f", false}},
         "Usage: 7zlaf-cli unpack <album.7zlaf> <output_dir> [flags]\n"
         "\n"
         "Split a .7ZLAF v6/v8 Album container into standalone per-track .7ZLAF\n"
         "files in <output_dir> with ZERO audio re-encoding.\n"
         "\n"
         "OPTIONS:\n"
         "  --no-verify        Skip chunk CRC-32 verification while unpacking\n"
         "  -f, --force        Overwrite existing track files in <output_dir>\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli unpack album.7zlaf ./unpacked_tracks\n"},
        {"rg-tag", 1, 1,
         "rg-tag <file_or_dir> [--dry-run] [--force] [--no-verify]",
         {{"dry-run", false}, {"force", false}, {"no-verify", false}, {"f", false}},
         "Usage: 7zlaf-cli rg-tag <file_or_dir> [flags]\n"
         "\n"
         "Analyze ITU-R BS.1770-4 / EBU R128 ReplayGain 2.0 (-18.0 LUFS reference)\n"
         "and 4x oversampled true peak, updating .7ZLAF tags in place without\n"
         "re-encoding audio.\n"
         "\n"
         "OPTIONS:\n"
         "  --dry-run          Analyze and print ReplayGain values without modifying files\n"
         "  -f, --force        Recalculate and overwrite existing ReplayGain tags\n"
         "  --no-verify        Skip container CRC-32 verification pass\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli rg-tag album.7zlaf\n"
         "  7zlaf-cli rg-tag ./album_folder --dry-run\n"},
        {"edit", 1, 1,
         "edit <file.7zlaf> [--album <str>] [--album-artist <str>] [--date <str>] "
         "[--genre <str>] [--disc <N[/M]>] [--track-title <N=str>] "
         "[--track-artist <N=str>] [--track-isrc <N=str>] [--cover <path>] "
         "[--track-art <N=path>] [--remove-track-art <N>] [--remove-all-art]",
         {{"album", true}, {"album-artist", true}, {"date", true}, {"genre", true},
          {"disc", true}, {"track-title", true}, {"track-artist", true},
          {"track-isrc", true}, {"cover", true}, {"track-art", true},
          {"remove-track-art", true}, {"remove-all-art", false}},
         "Usage: 7zlaf-cli edit <file.7zlaf> [flags]\n"
         "\n"
         "In-place two-tier metadata and deduplicated artwork editor for .7ZLAF\n"
         "v6/v8 containers. Pure metadata edits rewrite only the tail manifest (Tier 1);\n"
         "artwork replacements or removals garbage-collect unreferenced blobs in\n"
         "place (Tier 2) without touching compressed audio chunks.\n"
         "\n"
         "OPTIONS:\n"
         "  --album <str>            Set album title\n"
         "  --album-artist <str>     Set album artist\n"
         "  --date <str>             Set release date / year\n"
         "  --genre <str>            Set album genre\n"
         "  --disc <N[/M]>           Set disc number (and optional total discs)\n"
         "  --track-title <N=str>    Set title of track N (may be repeated)\n"
         "  --track-artist <N=str>   Set artist of track N (may be repeated)\n"
         "  --track-isrc <N=str>     Set ISRC of track N (may be repeated)\n"
         "  --cover <path>           Set deduplicated album cover image\n"
         "  --track-art <N=path>     Set custom artwork for track N (may be repeated)\n"
         "  --remove-track-art <N>   Remove artwork reference from track N\n"
         "  --remove-all-art         Remove all artwork blobs and compact file\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli edit album.7zlaf --album \"Remastered\" --track-title 1=\"Overture\"\n"
         "  7zlaf-cli edit album.7zlaf --cover front.png --disc 1/2\n"},
        {"tags-read", 1, 1, "tags-read <media_file>", {},
         "Usage: 7zlaf-cli tags-read <media_file>\n"
         "\n"
         "Show the embedded tags (title, artist, album, year, genre, track),\n"
         "stream format and artwork details of a media file.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli tags-read track.7zlaf\n"},
        {"tags-write", 1, 1,
         "tags-write <media_file> [--title T] [--artist A] [--album B] [--year Y] "
         "[--genre G] [--track N] [--artwork <img>] [--remove-artwork]",
         {{"title", true}, {"artist", true}, {"album", true}, {"year", true},
          {"genre", true}, {"track", true}, {"artwork", true}, {"remove-artwork", false}},
         "Usage: 7zlaf-cli tags-write <media_file> [flags]\n"
         "\n"
         "Update embedded tags and/or artwork in place. Fields you do not pass\n"
         "keep their current values.\n"
         "\n"
         "OPTIONS:\n"
         "  --title <text>     Set the title tag\n"
         "  --artist <text>    Set the artist tag\n"
         "  --album <text>     Set the album tag\n"
         "  --year <text>      Set the year tag\n"
         "  --genre <text>     Set the genre tag\n"
         "  --track <N>        Set the track number\n"
         "  --artwork <img>    Embed cover artwork from an image file\n"
         "  --remove-artwork   Remove embedded artwork (cannot combine with --artwork)\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli tags-write track.7zlaf --album \"Greatest Hits\" --track 3\n"
         "  7zlaf-cli tags-write track.7zlaf --artwork cover.jpg\n"},
        {"devices", 0, 0, "devices", {},
         "Usage: 7zlaf-cli devices\n"
         "\n"
         "List the audio output endpoints on this machine, with the device ID\n"
         "accepted by 'play --device' and whether exclusive bit-perfect output\n"
         "is supported.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli devices\n"},
        {"spectrum", 1, 1, "spectrum <file.7zlaf|file.wav>", {},
         "Usage: 7zlaf-cli spectrum <file.7zlaf|file.wav>\n"
         "\n"
         "Print a 15-band spectrum analysis of the opening window of a\n"
         ".7ZLAF or WAV file.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli spectrum track.7zlaf\n"},
        {"play", 1, 1, "play <file.7zlaf|file.wav> [--device <hw_id>] [--exclusive] [--seconds N]",
         {{"device", true}, {"exclusive", false}, {"seconds", true}},
         "Usage: 7zlaf-cli play <file.7zlaf|file.wav> [flags]\n"
         "\n"
         "Play a .7ZLAF or WAV file on an audio output device.\n"
         "\n"
         "OPTIONS:\n"
         "  --device <hw_id>   Output device ID from '7zlaf-cli devices'\n"
         "                     (default: the system default output)\n"
         "  --exclusive        Request exclusive bit-perfect output\n"
         "  --seconds <N>      Stop after N seconds (may be fractional)\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli play track.7zlaf\n"
         "  7zlaf-cli play track.7zlaf --exclusive --seconds 30\n"},
        {"cd-drives", 0, 0, "cd-drives", {},
         "Usage: 7zlaf-cli cd-drives\n"
         "\n"
         "List the optical (CD/DVD) drives detected on this machine. The drive\n"
         "names shown are the values accepted by cd-toc and cd-rip.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli cd-drives\n"},
        {"cd-toc", 1, 1, "cd-toc <drive>", {},
         "Usage: 7zlaf-cli cd-toc <drive>\n"
         "\n"
         "Read a disc's table of contents: track list, MusicBrainz/CDDB/CTDB\n"
         "identifiers and C2 error-pointer support.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli cd-toc /dev/sr0\n"},
        {"cd-rip", 3, 3,
         "cd-rip <drive> <track_num> <out.wav|out.7zlaf> [--fast|--secure|--paranoid] "
         "[--c2] [--offset N] [--backend <id>] [-f]",
         {{"fast", false}, {"secure", false}, {"paranoid", false}, {"c2", false},
          {"offset", true}, {"backend", true}, {"overwrite", false}, {"f", false}},
         "Usage: 7zlaf-cli cd-rip <drive> <track_num> <out.wav|out.7zlaf> [flags]\n"
         "\n"
         "Rip one audio track from a CD. The output format follows the file\n"
         "extension: .7zlaf encodes losslessly, anything else writes WAV.\n"
         "\n"
         "OPTIONS:\n"
         "  --fast             Single-pass rip, no re-reads\n"
         "  --secure           Verified re-reads (the default)\n"
         "  --paranoid         Maximum re-reads for damaged discs\n"
         "  --c2               Use C2 error pointers when the drive supports them\n"
         "  --offset <N>       Drive read offset correction, in samples\n"
         "  --backend <id>     Encoder backend for .7zlaf output (see 'encode --help')\n"
         "  -f, --overwrite    Overwrite the output file if it exists\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli cd-rip /dev/sr0 1 track01.7zlaf --secure --c2\n"
         "  7zlaf-cli cd-rip /dev/sr0 2 track02.wav --offset 48\n"},
        {"hwinfo", 0, 0, "hwinfo", {},
         "Usage: 7zlaf-cli hwinfo\n"
         "\n"
         "Print a system and hardware report: OS, CPU features and the\n"
         "hardware inventory used for encoder budgeting.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli hwinfo\n"},
        {"convert", 2, 2,
         "convert <in.audio|dir|file.cue> <out.7zlaf> [--single-file] [--keep-htoa] "
         "[--backend <id>] [--album B] [--artist A] [--year Y] [--artwork <img>] [-f]",
         {{"backend", true}, {"single-file", false}, {"keep-htoa", false},
          {"album", true}, {"artist", true}, {"year", true}, {"artwork", true},
          {"overwrite", false}, {"force", false}, {"f", false}},
         "Usage: 7zlaf-cli convert <in.audio|dir|file.cue> <out.7zlaf> [flags]\n"
         "\n"
         "Convert any supported audio file (WAV, FLAC, MP3, M4A, OGG, Opus,\n"
         "AIFF, ...) to .7ZLAF v8, or with --single-file pack a folder of\n"
         "audio files or a .cue sheet + WAV/FLAC image into a .7ZLAF v8 Album\n"
         "container. Refuses to overwrite an existing output unless -f is given.\n"
         "\n"
         "OPTIONS:\n"
         "  --single-file      Pack a folder of audio files or .cue into .7ZLAF v8\n"
         "  --keep-htoa        Preserve Track 01 INDEX 00 HTOA for .cue inputs\n"
         "  --backend <id>     Encoder backend (see 'encode --help')\n"
         "  --album <text>     Album title override (for --single-file)\n"
         "  --artist <text>    Album artist override (for --single-file)\n"
         "  --year <text>      Release date / year override (for --single-file)\n"
         "  --artwork <img>    Cover artwork image (for --single-file)\n"
         "  -f, --overwrite    Overwrite the output file if it exists\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli convert song.flac song.7zlaf\n"
         "  7zlaf-cli convert ./flac_album album.7zlaf --single-file\n"},
        {"benchmark", 0, 0,
         "benchmark [--v7] [--source <audio_file>] [--backend <id>] [--profile Fast|Aggressive|Insane]",
         {{"v7", false}, {"source", true}, {"backend", true}, {"profile", true}},
         "Usage: 7zlaf-cli benchmark [flags]\n"
         "\n"
         "Run the encoder benchmark and print codec/size comparisons.\n"
         "\n"
         "OPTIONS:\n"
         "  --v7               Compare 2 s / 4 s / 8 s V7 (ZCK\\x07 Cov-LPC) vs V5 vs LPC-12 ZCK\\x06\n"
         "  --source <file>    Benchmark on this audio file instead of the\n"
         "                     built-in test signal\n"
         "  --backend <id>     Encoder backend (see 'encode --help')\n"
         "  --profile <name>   Predictor profile: Fast, Aggressive or Insane\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli benchmark\n"
         "  7zlaf-cli benchmark --v7 --source song.wav\n"
         "  7zlaf-cli benchmark --source song.wav --backend classic --profile Insane\n"},
        {"benchmark-v7", 0, 0,
         "benchmark-v7 [--source <wav_file>] [--profile Fast|Aggressive|Insane]",
         {{"source", true}, {"profile", true}},
         "Usage: 7zlaf-cli benchmark-v7 [flags]\n"
         "\n"
         "Compare V7 chunked (ZCK\\x07 Cov-LPC) at 2 s, 4 s, and 8 s chunks against\n"
         "classic V5 (7ZLAF\\x05) and legacy V6 LPC-12 chunking (ZCK\\x06).\n"
         "\n"
         "OPTIONS:\n"
         "  --source <file>    Input WAV file (defaults to 10 s synthetic stereo)\n"
         "  --profile <name>   Predictor profile: Fast, Aggressive or Insane\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli benchmark-v7\n"
         "  7zlaf-cli benchmark-v7 --source song.wav --profile Fast\n"},
        {"verify", 1, 1,
         "verify <file|dir> [--quick] [--backend <id>] [--profile P] [--json] [--tamper]",
         {{"backend", true}, {"profile", true}, {"json", false}, {"tamper", false}, {"quick", false}},
         "Usage: 7zlaf-cli verify <file|dir> [flags]\n"
         "\n"
         "Verify .7ZLAF v6/v8 containers (header CRC-32, JSON manifest schema, per-chunk\n"
         "CRC-32 and lossless PCM decode) or perform an independent bit-exact\n"
         "round-trip check (PCM -> .7ZLAF -> PCM) on audio files. Given a directory,\n"
         "every audio / .7ZLAF file in it is checked. Exit code 3 means a CRC or\n"
         "round-trip mismatch.\n"
         "\n"
         "OPTIONS:\n"
         "  --quick            Fast header CRC-32 + manifest check on .7ZLAF v6/v8 files\n"
         "  --backend <id>     Encoder backend for source round-trip (see 'encode --help')\n"
         "  --profile <name>   Classic-backend profile: Fast, Aggressive or Insane\n"
         "  --json             One JSON object per file on stdout\n"
         "  --tamper           Also flip single bits in the encoded stream and\n"
         "                     confirm the corruption is detected\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli verify album.7zlaf\n"
         "  7zlaf-cli verify album.7zlaf --quick\n"
         "  7zlaf-cli verify song.wav --json --tamper\n"},
        {"shell", 0, 0, "shell", {},
         "Usage: 7zlaf-cli shell\n"
         "\n"
         "Open the interactive DOS-style shell menu: encode, pack/unpack albums,\n"
         "decode, verify, inspect, edit tags/ReplayGain and rip from a full-screen\n"
         "text menu, in the manner of DOS Shell and Norton Commander. Running\n"
         "7zlaf-cli with no arguments in an interactive terminal opens the same\n"
         "menu; piped or scripted runs keep the usual command-line behaviour, and\n"
         "-q/--quiet or -v/--verbose on their own do not open the shell.\n"
         "'shell' needs stdin and stdout to be a terminal.\n"
         "\n"
         "KEYS:\n"
         "  Up/Down or j/k        Move the selection\n"
         "  E A D P U M R V I T C H\n"
         "                        Jump to a menu item by its hotkey letter\n"
         "  Enter                 Run the selected item\n"
         "  F1                    Help screen\n"
         "  Esc, Q or F10         Quit the shell\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli shell\n"
         "  7zlaf-cli            (in an interactive terminal)\n"},
        {"completion", 1, 1, "completion <bash|zsh|fish|powershell>", {},
         "Usage: 7zlaf-cli completion <bash|zsh|fish|powershell>\n"
         "\n"
         "Print a shell completion script for 7zlaf-cli to stdout.\n"
         "\n"
         "INSTALL:\n"
         "  bash:       7zlaf-cli completion bash > ~/.local/share/bash-completion/completions/7zlaf-cli\n"
         "              (or add 'source <(7zlaf-cli completion bash)' to ~/.bashrc)\n"
         "  zsh:        7zlaf-cli completion zsh > \"${fpath[1]}/_7zlaf-cli\"\n"
         "  fish:       7zlaf-cli completion fish > ~/.config/fish/completions/7zlaf-cli.fish\n"
         "  powershell: 7zlaf-cli completion powershell >> $PROFILE\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli completion bash\n"},
        {"version", 0, 0, "version", {},
         "Usage: 7zlaf-cli version\n"
         "\n"
         "Print the 7zlaf-cli version as a single line. For licence texts,\n"
         "use '7zlaf-cli licenses'.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli version\n"},
        {"licenses", 0, 0, "licenses", {},
         "Usage: 7zlaf-cli licenses\n"
         "\n"
         "Show open-source licences and third-party notices for this build.\n"
         "Aliases: licences, --licenses.\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli licenses\n"},
        {"--headless-playback-test", 1, 1,
         "--headless-playback-test <file> [--sink null|default] [--json-out <path>]",
         {{"sink", true}, {"json-out", true}},
         "Usage: 7zlaf-cli --headless-playback-test <file> [flags]\n"
         "\n"
         "Decode a .7ZLAF or WAV file and run a software-clocked playback\n"
         "smoke test, reporting JSON (frames, PCM SHA-256, peak/RMS,\n"
         "underruns, seek check). Used by CI; the null sink needs no audio\n"
         "hardware.\n"
         "\n"
         "OPTIONS:\n"
         "  --sink <name>      null (default) or default (real output device)\n"
         "  --json-out <path>  Write the JSON report to a file instead of stdout\n"
         "\n"
         "EXAMPLES:\n"
         "  7zlaf-cli --headless-playback-test track.7zlaf --sink null\n"},
    };
    return specs;
}

const CommandSpec *find_command(const std::string &name) {
    for (const CommandSpec &spec : command_specs()) {
        if (name == spec.name) return &spec;
    }
    return nullptr;
}

int edit_distance(const std::string &a, const std::string &b) {
    std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = static_cast<int>(j);
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = static_cast<int>(i);
        for (size_t j = 1; j <= b.size(); ++j) {
            const int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

/* Closest candidate within a small edit distance, or "" when nothing is close. */
std::string did_you_mean(const std::string &input, const std::vector<std::string> &candidates) {
    std::string best;
    int best_dist = 3; /* only suggest distance 1 or 2 */
    for (const std::string &c : candidates) {
        const int d = edit_distance(input, c);
        if (d < best_dist) {
            best_dist = d;
            best = c;
        }
    }
    return best;
}

std::vector<std::string> all_command_names() {
    std::vector<std::string> names;
    for (const CommandSpec &spec : command_specs()) names.emplace_back(spec.name);
    names.emplace_back("help");
    names.emplace_back("licences");
    names.emplace_back("headless-playback-test");
    return names;
}

void print_command_help(const CommandSpec &spec) {
    const Style style = style_for(stdout);
    print_box_header(stdout, std::string("7zlaf-cli ") + spec.name,
                     std::string("v") + zlaf_version_string());
    if (style.tty) std::printf("\n");
    std::printf("%s", style.body);
    /* Colour the section headings; the text itself is unchanged when piped. */
    const std::string text = spec.help;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t nl = text.find('\n', pos);
        const std::string line = text.substr(pos, nl == std::string::npos ? nl : nl - pos);
        if (line == "OPTIONS:" || line == "EXAMPLES:" || line == "INSTALL:" || line == "KEYS:") {
            std::printf("%s%s%s%s\n", style.heading, line.c_str(), style.reset, style.body);
        } else {
            std::printf("%s\n", line.c_str());
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    std::printf("\n%sGLOBAL OPTIONS:%s%s -q/--quiet, -v/--verbose, -h/--help "
                "(see '7zlaf-cli --help').%s\n",
                style.heading, style.reset, style.body, style.reset);
    print_exit_codes_footer(stdout);
}

int usage_error(const std::string &message, const CommandSpec *spec) {
    print_error_prefix();
    std::fprintf(stderr, "%s\n", message.c_str());
    if (spec) {
        /* Wrap the usage line at 78 columns, DOS-style, on word boundaries. */
        const std::string usage = std::string("Usage: 7zlaf-cli ") + spec->usage;
        size_t pos = 0;
        bool first = true;
        while (pos < usage.size()) {
            const size_t width = first ? 78 : 71;
            size_t end = std::min(pos + width, usage.size());
            if (end < usage.size()) {
                const size_t space = usage.rfind(' ', end);
                if (space > pos) end = space;
            }
            std::fprintf(stderr, "%s%.*s\n", first ? "" : "       ",
                         static_cast<int>(end - pos), usage.c_str() + pos);
            pos = end;
            while (pos < usage.size() && usage[pos] == ' ') ++pos;
            first = false;
        }
        std::fprintf(stderr, "Run '7zlaf-cli %s --help' for details.\n", spec->name);
    } else {
        std::fprintf(stderr, "Run '7zlaf-cli --help' for usage.\n");
    }
    return 1;
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool parse_integer(const std::string &text, long long lo, long long hi, long long &out) {
    if (text.empty()) return false;
    char *end = nullptr;
    const long long v = std::strtoll(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' || v < lo || v > hi) return false;
    out = v;
    return true;
}

bool parse_positive_double(const std::string &text, double &out) {
    if (text.empty()) return false;
    char *end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0' || !std::isfinite(v) || v <= 0.0) return false;
    out = v;
    return true;
}

bool parse_disc_spec(const std::string &text, uint32_t &disc_num, bool &has_total, uint32_t &disc_total) {
    has_total = false;
    disc_total = 0;
    const size_t slash = text.find('/');
    long long d = 0, tot = 0;
    if (slash == std::string::npos) {
        if (!parse_integer(text, 1, 999, d)) return false;
        disc_num = static_cast<uint32_t>(d);
        return true;
    }
    if (!parse_integer(text.substr(0, slash), 1, 999, d)) return false;
    if (!parse_integer(text.substr(slash + 1), 1, 999, tot)) return false;
    if (d > tot) return false;
    disc_num = static_cast<uint32_t>(d);
    has_total = true;
    disc_total = static_cast<uint32_t>(tot);
    return true;
}

bool parse_track_kv(const std::string &text, uint32_t &track_idx, std::string &val) {
    const size_t eq = text.find('=');
    if (eq == std::string::npos || eq == 0) return false;
    long long n = 0;
    if (!parse_integer(text.substr(0, eq), 0, 999, n)) return false;
    track_idx = static_cast<uint32_t>(n);
    val = text.substr(eq + 1);
    return true;
}

/* Validate one flag value; on success `canonical` holds the value to pass on
 * (profiles are normalised to Fast/Aggressive/Insane). Returns "" or an error. */
std::string validate_flag_value(const CommandSpec &spec, const std::string &flag,
                                const std::string &value, std::string &canonical) {
    canonical = value;
    long long n = 0;
    double d = 0.0;
    if (flag == "profile") {
        const std::string v = to_lower(value);
        if (v == "fast") canonical = "Fast";
        else if (v == "aggressive") canonical = "Aggressive";
        else if (v == "insane") canonical = "Insane";
        else return "invalid value '" + value + "' for --profile of '" + spec.name +
                    "' (expected one of: " + kProfileChoices + ")";
    } else if (flag == "backend") {
        char id[64]{};
        char label[128]{};
        if (zlaf_normalize_backend(value.c_str(), id, sizeof(id), label, sizeof(label)) != ZLAF_OK) {
            return "invalid value '" + value + "' for --backend of '" + spec.name +
                   "' (expected one of: " + kBackendChoices + ")";
        }
    } else if (flag == "chunk-ms") {
        if (value != "2000" && value != "4000" && value != "8000")
            return "invalid value '" + value + "' for --chunk-ms of '" + spec.name +
                   "' (expected one of: 2000, 4000, 8000)";
    } else if (flag == "threads") {
        if (!parse_integer(value, 0, 1024, n))
            return "invalid value '" + value + "' for --threads of '" + spec.name +
                   "' (expected an integer from 0 to 1024, 0 = automatic)";
    } else if (flag == "offset") {
        if (!parse_integer(value, -1000000, 1000000, n))
            return "invalid value '" + value + "' for --offset of '" + spec.name +
                   "' (expected an integer number of samples)";
    } else if (flag == "track") {
        if (!parse_integer(value, 1, 999, n))
            return "invalid value '" + value + "' for --track of '" + spec.name +
                   "' (expected a track number from 1 to 999)";
    } else if (flag == "seconds") {
        if (!parse_positive_double(value, d))
            return "invalid value '" + value + "' for --seconds of '" + spec.name +
                   "' (expected a positive number of seconds)";
    } else if (flag == "sink") {
        if (value != "null" && value != "default")
            return "invalid value '" + value + "' for --sink of '" + spec.name +
                   "' (expected one of: null, default)";
    } else if (flag == "disc") {
        uint32_t dn = 0, dt = 0;
        bool has_dt = false;
        if (!parse_disc_spec(value, dn, has_dt, dt))
            return "invalid value '" + value + "' for --disc of '" + spec.name +
                   "' (expected N or N/M where 1 <= N <= M <= 999)";
    } else if (flag == "track-title" || flag == "track-artist" || flag == "track-isrc") {
        uint32_t tidx = 0;
        std::string tv;
        if (!parse_track_kv(value, tidx, tv))
            return "invalid value '" + value + "' for --" + flag + " of '" + spec.name +
                   "' (expected <track_num>=<text>, e.g. 1=Title)";
    } else if (flag == "track-art") {
        uint32_t tidx = 0;
        std::string tv;
        if (!parse_track_kv(value, tidx, tv) || tv.empty())
            return "invalid value '" + value + "' for --track-art of '" + spec.name +
                   "' (expected <track_num>=<image_path>, e.g. 1=cover.png)";
    } else if (flag == "remove-track-art") {
        if (!parse_integer(value, 0, 999, n))
            return "invalid value '" + value + "' for --remove-track-art of '" + spec.name +
                   "' (expected a track number from 0 to 999)";
    }
    return "";
}

struct PreparedArgs {
    int exit_code = 0;              /* non-zero: stop and return this */
    bool handled = false;           /* help/version-style request already printed */
    std::vector<std::string> args;  /* normalised: command, positionals, flags */
};

/* Parse and validate the raw command line. On success `args` is normalised to
 * "command, positionals..., flags..." so the command bodies below can keep
 * their simple positional indexing, and global flags are folded into
 * g_quiet/g_verbose. Unknown commands/flags and invalid values are usage
 * errors (exit 1, stderr) rather than being silently ignored. */
PreparedArgs prepare_args(const std::vector<std::string> &raw) {
    PreparedArgs result;
    size_t i = 0;

    /* Global flags and top-level help/version may precede the command. */
    std::vector<std::string> pre_flags; /* DEF-13(c): -f/--force/--overwrite
                                         * spelled before the verb; re-appended
                                         * after the positionals if accepted. */
    while (i < raw.size()) {
        const std::string &a = raw[i];
        if (a == "--quiet" || a == "-q") { g_quiet = true; g_verbose = false; ++i; }
        else if (a == "--verbose" || a == "-v") { g_verbose = true; g_quiet = false; ++i; }
        else if (a == "-f" || a == "--force" || a == "--overwrite") { pre_flags.push_back(a); ++i; }
        else break;
    }
    if (i >= raw.size()) {
        /* No command at all: an interactive terminal gets the DOS shell
         * menu; anything else (piped, scripted, or only -q/-v given) keeps
         * the classic usage error so scripts never block on a menu. */
        if (raw.empty() && stream_is_tty(stdin) && stream_is_tty(stdout)) {
            result.args.push_back("shell");
            return result;
        }
        print_usage(stderr);
        result.exit_code = 1;
        result.handled = true;
        return result;
    }

    std::string cmd = raw[i++];
    if (cmd == "--version" || cmd == "-V") cmd = "version";
    if (cmd == "licences" || cmd == "--licenses") cmd = "licenses";
    if (cmd == "headless-playback-test") cmd = "--headless-playback-test";

    if (cmd == "help" || cmd == "--help" || cmd == "-h") {
        if (i < raw.size()) {
            std::string topic = raw[i];
            if (topic == "licences" || topic == "--licenses") topic = "licenses";
            if (topic == "headless-playback-test") topic = "--headless-playback-test";
            if (const CommandSpec *spec = find_command(topic)) {
                print_command_help(*spec);
                result.handled = true;
                return result;
            }
            if (topic == "help") {
                print_usage(stdout);
                result.handled = true;
                return result;
            }
            std::string msg = "unknown command '" + raw[i] + "'";
            const std::string guess = did_you_mean(raw[i], all_command_names());
            if (!guess.empty()) msg += " (did you mean '" + guess + "'?)";
            result.exit_code = usage_error(msg, nullptr);
            result.handled = true;
            return result;
        }
        print_usage(stdout);
        result.handled = true;
        return result;
    }

    const CommandSpec *spec = find_command(cmd);
    if (!spec) {
        std::string msg = "unknown command '" + cmd + "'";
        const std::string guess = did_you_mean(cmd, all_command_names());
        if (!guess.empty()) msg += " (did you mean '" + guess + "'?)";
        result.exit_code = usage_error(msg, nullptr);
        result.handled = true;
        return result;
    }

    std::vector<std::string> positional;
    std::vector<std::string> flags;
    std::set<std::string> seen_bool_flags;
    bool only_positional = false;

    auto fail = [&](const std::string &message) {
        result.exit_code = usage_error(message, spec);
        result.handled = true;
        return result;
    };

    for (; i < raw.size(); ++i) {
        const std::string &a = raw[i];
        if (!only_positional && a == "--") {
            only_positional = true;
            continue;
        }
        if (!only_positional && a.size() > 2 && a[0] == '-' && a[1] == '-') {
            std::string name = a.substr(2);
            std::string inline_value;
            bool has_inline = false;
            if (const size_t eq = name.find('='); eq != std::string::npos) {
                inline_value = name.substr(eq + 1);
                name = name.substr(0, eq);
                has_inline = true;
            }
            if (name == "help") {
                print_command_help(*spec);
                result.handled = true;
                return result;
            }
            if (name == "quiet" || name == "verbose") {
                if (has_inline)
                    return fail("flag '--" + name + "' of '" + cmd + "' does not take a value");
                if (name == "quiet") { g_quiet = true; g_verbose = false; }
                else { g_verbose = true; g_quiet = false; }
                continue;
            }
            const FlagSpec *flag = nullptr;
            for (const FlagSpec &f : spec->flags) {
                if (name == f.name) flag = &f;
            }
            if (!flag) {
                std::vector<std::string> candidates = {"help", "quiet", "verbose"};
                for (const FlagSpec &f : spec->flags) {
                    if (std::string(f.name) != "f") candidates.emplace_back(f.name);
                }
                std::string msg = "unknown flag '--" + name + "' for '" + cmd + "'";
                const std::string guess = did_you_mean(name, candidates);
                if (!guess.empty()) msg += " (did you mean '--" + guess + "'?)";
                return fail(msg);
            }
            if (!flag->takes_value) {
                if (has_inline)
                    return fail("flag '--" + name + "' of '" + cmd + "' does not take a value");
                seen_bool_flags.insert(name);
                flags.push_back("--" + name);
                continue;
            }
            std::string value;
            if (has_inline) {
                value = inline_value;
            } else if (i + 1 < raw.size()) {
                value = raw[++i];
            } else {
                return fail("flag '--" + name + "' of '" + cmd + "' requires a value");
            }
            std::string canonical;
            if (const std::string err = validate_flag_value(*spec, name, value, canonical); !err.empty()) {
                return fail(err);
            }
            flags.push_back("--" + name);
            flags.push_back(canonical);
            continue;
        }
        if (!only_positional && a.size() > 1 && a[0] == '-' && a != "-") {
            /* Short-flag cluster: -q, -v, -h and -f where the command allows it. */
            bool ok = true;
            for (size_t k = 1; k < a.size() && ok; ++k) {
                const char c = a[k];
                if (c == 'q') { g_quiet = true; g_verbose = false; }
                else if (c == 'v') { g_verbose = true; g_quiet = false; }
                else if (c == 'h') {
                    print_command_help(*spec);
                    result.handled = true;
                    return result;
                } else if (c == 'f') {
                    bool allowed = false;
                    for (const FlagSpec &f : spec->flags) {
                        if (std::string(f.name) == "f") allowed = true;
                    }
                    if (!allowed) {
                        return fail(std::string("unknown flag '-f' for '") + cmd + "'");
                    }
                    seen_bool_flags.insert("f");
                    flags.push_back("-f");
                } else {
                    return fail(std::string("unknown flag '-") + c + "' for '" + cmd + "'");
                }
            }
            continue;
        }
        positional.push_back(a);
    }

    if (static_cast<int>(positional.size()) < spec->min_positional) {
        return fail("'" + cmd + "' requires " + std::to_string(spec->min_positional) +
                    " argument(s), got " + std::to_string(positional.size()));
    }
    if (static_cast<int>(positional.size()) > spec->max_positional) {
        return fail("'" + cmd + "' takes " + std::to_string(spec->max_positional) +
                    " argument(s), got " + std::to_string(positional.size()) +
                    " (unexpected '" + positional[static_cast<size_t>(spec->max_positional)] + "')");
    }

    /* Command-specific cross-checks. */
    if (cmd == "cd-rip") {
        long long track = 0;
        if (!parse_integer(positional[1], 1, 999, track)) {
            return fail("invalid track number '" + positional[1] +
                        "' for 'cd-rip' (expected an integer from 1 to 999)");
        }
        int modes = 0;
        for (const char *m : {"fast", "secure", "paranoid"}) {
            if (seen_bool_flags.count(m)) ++modes;
        }
        if (modes > 1) {
            return fail("'cd-rip' read modes --fast, --secure and --paranoid are mutually exclusive");
        }
    }
    if (cmd == "tags-write" && seen_bool_flags.count("remove-artwork")) {
        for (size_t k = 0; k < flags.size(); ++k) {
            if (flags[k] == "--artwork") {
                return fail("'tags-write' cannot combine --artwork with --remove-artwork");
            }
        }
    }
    if ((cmd == "encode" || cmd == "convert") &&
        seen_bool_flags.count("keep-htoa") && !seen_bool_flags.count("single-file")) {
        return fail("'--keep-htoa' requires '--single-file'");
    }
    if (cmd == "decode" && seen_bool_flags.count("cue") && seen_bool_flags.count("split")) {
        return fail("'decode' flags --cue and --split are mutually exclusive");
    }
    if (cmd == "edit") {
        if (flags.empty()) {
            return fail("'edit' requires at least one metadata or artwork option");
        }
        if (seen_bool_flags.count("remove-all-art")) {
            for (size_t k = 0; k < flags.size(); ++k) {
                if (flags[k] == "--cover" || flags[k] == "--track-art") {
                    return fail("'edit' cannot combine --remove-all-art with --cover or --track-art");
                }
            }
        }
    }
    if (cmd == "completion") {
        const std::string &shell = positional[0];
        if (shell != "bash" && shell != "zsh" && shell != "fish" && shell != "powershell") {
            std::string msg = "invalid value '" + shell +
                              "' for 'completion' (expected one of: bash, zsh, fish, powershell)";
            const std::string guess = did_you_mean(shell, {"bash", "zsh", "fish", "powershell"});
            if (!guess.empty()) msg += " (did you mean '" + guess + "'?)";
            return fail(msg);
        }
    }

    result.args.push_back(cmd);
    result.args.insert(result.args.end(), positional.begin(), positional.end());
    /* DEF-13(c): hoisted pre-verb flags, kept only when the command accepts
     * the corresponding flag (otherwise they degrade to the old behaviour of
     * being ignored rather than erroring as "unknown command"). */
    for (const std::string &pf : pre_flags) {
        const std::string name = (pf == "-f") ? "f" : (pf == "--force") ? "force" : "overwrite";
        bool allowed = false;
        for (const FlagSpec &f : spec->flags) {
            if (name == f.name) allowed = true;
        }
        if (allowed) flags.push_back(pf);
    }
    result.args.insert(result.args.end(), flags.begin(), flags.end());
    return result;
}

std::string join_words(const std::vector<std::string> &words, const std::string &sep) {
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) {
        if (i) out += sep;
        out += words[i];
    }
    return out;
}

std::vector<std::string> command_flag_words(const CommandSpec &spec) {
    std::vector<std::string> words = {"--help", "--quiet", "--verbose"};
    for (const FlagSpec &f : spec.flags) {
        words.push_back(std::string(f.name) == "f" ? "-f" : "--" + std::string(f.name));
    }
    return words;
}

/* Completion scripts are generated from the command table above so they
 * cannot drift from the real command/flag surface. */
void print_completion(const std::string &shell) {
    std::vector<std::string> commands;
    for (const CommandSpec &spec : command_specs()) commands.emplace_back(spec.name);
    commands.emplace_back("help");

    if (shell == "bash") {
        std::printf(
            "# bash completion for 7zlaf-cli (generated by '7zlaf-cli completion bash')\n"
            "_7zlaf_cli() {\n"
            "    local cur prev words cword\n"
            "    cur=\"${COMP_WORDS[COMP_CWORD]}\"\n"
            "    prev=\"${COMP_WORDS[COMP_CWORD-1]}\"\n"
            "    local commands=\"%s\"\n"
            "    case \"$prev\" in\n"
            "        --profile) COMPREPLY=( $(compgen -W \"Fast Aggressive Insane\" -- \"$cur\") ); return ;;\n"
            "        --backend) COMPREPLY=( $(compgen -W \"v6_standard v6_potato v6_high v6_experimental classic\" -- \"$cur\") ); return ;;\n"
            "        --sink) COMPREPLY=( $(compgen -W \"null default\" -- \"$cur\") ); return ;;\n"
            "        completion) COMPREPLY=( $(compgen -W \"bash zsh fish powershell\" -- \"$cur\") ); return ;;\n"
            "    esac\n"
            "    if [[ $COMP_CWORD -eq 1 ]]; then\n"
            "        COMPREPLY=( $(compgen -W \"$commands --help --version --quiet --verbose\" -- \"$cur\") )\n"
            "        return\n"
            "    fi\n"
            "    local cmd=\"${COMP_WORDS[1]}\"\n"
            "    case \"$cmd\" in\n",
            join_words(commands, " ").c_str());
        for (const CommandSpec &spec : command_specs()) {
            std::printf("        %s) COMPREPLY=( $(compgen -W \"%s\" -- \"$cur\") ) ;;\n",
                        spec.name, join_words(command_flag_words(spec), " ").c_str());
        }
        std::printf(
            "        *) COMPREPLY=( $(compgen -W \"--help --quiet --verbose\" -- \"$cur\") ) ;;\n"
            "    esac\n"
            "}\n"
            "complete -F _7zlaf_cli 7zlaf-cli\n");
        return;
    }
    if (shell == "zsh") {
        std::printf(
            "#compdef 7zlaf-cli\n"
            "# zsh completion for 7zlaf-cli (generated by '7zlaf-cli completion zsh')\n"
            "_7zlaf_cli() {\n"
            "    local -a commands\n"
            "    commands=(\n");
        for (const CommandSpec &spec : command_specs()) {
            std::printf("        '%s:%s'\n", spec.name, spec.usage);
        }
        std::printf(
            "        'help:Show help for a command'\n"
            "    )\n"
            "    if (( CURRENT == 2 )); then\n"
            "        _describe 'command' commands\n"
            "        return\n"
            "    fi\n"
            "    case \"${words[2]}\" in\n");
        for (const CommandSpec &spec : command_specs()) {
            std::printf("        %s) _arguments '*: :(%s)' ;;\n",
                        spec.name, join_words(command_flag_words(spec), " ").c_str());
        }
        std::printf(
            "        *) _arguments '*: :(--help --quiet --verbose)' ;;\n"
            "    esac\n"
            "}\n"
            "_7zlaf_cli \"$@\"\n");
        return;
    }
    if (shell == "fish") {
        std::printf("# fish completion for 7zlaf-cli (generated by '7zlaf-cli completion fish')\n");
        for (const CommandSpec &spec : command_specs()) {
            std::printf("complete -c 7zlaf-cli -n '__fish_use_subcommand' -a %s -d '%s'\n",
                        spec.name, spec.usage);
        }
        std::printf("complete -c 7zlaf-cli -n '__fish_use_subcommand' -a help -d 'Show help for a command'\n");
        for (const CommandSpec &spec : command_specs()) {
            for (const FlagSpec &f : spec.flags) {
                if (std::string(f.name) == "f") {
                    std::printf("complete -c 7zlaf-cli -n '__fish_seen_subcommand_from %s' -s f -d 'Overwrite / force'\n",
                                spec.name);
                } else {
                    std::printf("complete -c 7zlaf-cli -n '__fish_seen_subcommand_from %s' -l %s%s\n",
                                spec.name, f.name, f.takes_value ? " -r" : "");
                }
            }
        }
        std::printf(
            "complete -c 7zlaf-cli -s q -l quiet -d 'Suppress progress and summaries'\n"
            "complete -c 7zlaf-cli -s v -l verbose -d 'Extra diagnostics'\n"
            "complete -c 7zlaf-cli -s h -l help -d 'Show help'\n");
        return;
    }
    /* powershell */
    std::printf(
        "# PowerShell completion for 7zlaf-cli (generated by '7zlaf-cli completion powershell')\n"
        "Register-ArgumentCompleter -CommandName 7zlaf-cli -ScriptBlock {\n"
        "    param($wordToComplete, $commandAst, $cursorPosition)\n"
        "    $commands = @(%s)\n"
        "    $flags = @{\n",
        [&] {
            std::vector<std::string> quoted;
            for (const std::string &c : commands) quoted.push_back("'" + c + "'");
            return join_words(quoted, ", ");
        }().c_str());
    for (const CommandSpec &spec : command_specs()) {
        std::vector<std::string> quoted;
        for (const std::string &w : command_flag_words(spec)) quoted.push_back("'" + w + "'");
        std::printf("        '%s' = @(%s)\n", spec.name, join_words(quoted, ", ").c_str());
    }
    std::printf(
        "    }\n"
        "    $words = $commandAst.ToString() -split '\\s+'\n"
        "    if ($words.Count -le 2) {\n"
        "        $candidates = $commands + @('--help', '--version', '--quiet', '--verbose')\n"
        "    } elseif ($flags.ContainsKey($words[1])) {\n"
        "        $candidates = $flags[$words[1]]\n"
        "    } else {\n"
        "        $candidates = @('--help', '--quiet', '--verbose')\n"
        "    }\n"
        "    $candidates | Where-Object { $_ -like \"$wordToComplete*\" } | ForEach-Object {\n"
        "        [System.Management.Automation.CompletionResult]::new($_, $_, 'ParameterValue', $_)\n"
        "    }\n"
        "}\n");
}

void on_progress(const char *msg, void *) {
    if (g_quiet) return;
    const Style style = style_for(stderr);
    if (style.tty) {
        std::fprintf(stderr, "  %s%s%s %s%s%s\n", style.cyan, style.pointer, style.reset,
                     style.dim, msg, style.reset);
    } else {
        std::fprintf(stderr, "  %s\n", msg);
    }
}

zlaf::json::Value json_str_or_null(std::string_view s) {
    return s.empty() ? zlaf::json::Value::make_null()
                     : zlaf::json::Value::make_string(std::string(s));
}

struct AlbumEditSpec {
    bool has_album = false;
    std::string album;
    bool has_album_artist = false;
    std::string album_artist;
    bool has_date = false;
    std::string date;
    bool has_genre = false;
    std::string genre;
    bool has_disc = false;
    uint32_t disc_num = 0;
    bool has_disc_total = false;
    uint32_t disc_total = 0;
    std::map<uint32_t, std::string> track_titles;
    std::map<uint32_t, std::string> track_artists;
    std::map<uint32_t, std::string> track_isrcs;
    bool has_cover = false;
    bool cover_only_if_empty = false;
    std::vector<uint8_t> cover_bytes;
    std::map<uint32_t, std::vector<uint8_t>> track_arts;
    std::set<uint32_t> remove_track_arts;
    bool remove_all_art = false;
};

int apply_v6_edit_spec(const char *utf8_path, const AlbumEditSpec &spec,
                       int32_t &out_used_tail, std::string &err_out) {
    out_used_tail = 1;
    zlaf_album_track_info_t *trks = nullptr;
    uint32_t tcnt = 0;
    zlaf_album_artwork_info_t *arts = nullptr;
    uint32_t acnt = 0;
    zlaf_album_metadata_t am{};
    char ebuf[256]{};
    int rc = zlaf_album_get_tracks_file(utf8_path, &trks, &tcnt, &arts, &acnt, &am, ebuf, sizeof(ebuf));
    if (rc != ZLAF_OK) {
        err_out = ebuf[0] ? ebuf : zlaf_status_message(rc);
        return 2;
    }

    std::set<uint32_t> valid_indices;
    for (uint32_t i = 0; i < tcnt; ++i) valid_indices.insert(trks[i].index);

    auto check_track_exists = [&](uint32_t idx) -> bool {
        if (valid_indices.find(idx) == valid_indices.end()) {
            err_out = "track " + std::to_string(idx) + " not found in '" + utf8_path + "'";
            return false;
        }
        return true;
    };
    for (const auto &[idx, _] : spec.track_titles) if (!check_track_exists(idx)) { std::free(trks); std::free(arts); return 2; }
    for (const auto &[idx, _] : spec.track_artists) if (!check_track_exists(idx)) { std::free(trks); std::free(arts); return 2; }
    for (const auto &[idx, _] : spec.track_isrcs) if (!check_track_exists(idx)) { std::free(trks); std::free(arts); return 2; }
    for (const auto &[idx, _] : spec.track_arts) if (!check_track_exists(idx)) { std::free(trks); std::free(arts); return 2; }
    for (uint32_t idx : spec.remove_track_arts) if (!check_track_exists(idx)) { std::free(trks); std::free(arts); return 2; }

    std::vector<std::pair<std::string, std::vector<uint8_t>>> known_blobs;
    std::set<std::string> used_ids;
    for (uint32_t i = 0; i < acnt; ++i) {
        used_ids.insert(arts[i].id);
        uint8_t *ab = nullptr;
        size_t al = 0;
        char mime[64]{};
        if (zlaf_album_extract_artwork_file(utf8_path, arts[i].id, &ab, &al, mime, sizeof(mime), ebuf, sizeof(ebuf)) == ZLAF_OK && ab) {
            known_blobs.emplace_back(arts[i].id, std::vector<uint8_t>(ab, ab + al));
            zlaf_free_buffer(ab);
        }
    }
    const uint32_t initial_art_count = acnt;
    std::free(trks);
    std::free(arts);

    uint32_t next_id_num = initial_art_count;
    auto ensure_blob_id = [&](const std::vector<uint8_t> &img_bytes, std::string &out_id) -> bool {
        for (const auto &[id, b] : known_blobs) {
            if (b.size() == img_bytes.size() &&
                (b.empty() || std::memcmp(b.data(), img_bytes.data(), b.size()) == 0)) {
                out_id = id;
                return true;
            }
        }
        std::string cand;
        do {
            cand = "art_" + std::to_string(next_id_num++);
        } while (used_ids.find(cand) != used_ids.end());

        zlaf_album_edit_options_t add_opts{};
        add_opts.new_art_id = cand.c_str();
        add_opts.new_art_role = "front_cover";
        add_opts.new_art_bytes = img_bytes.data();
        add_opts.new_art_len = img_bytes.size();
        add_opts.force_gc = 0;
        ebuf[0] = '\0';
        int arc = zlaf_album_edit_inplace(utf8_path, &add_opts, ebuf, sizeof(ebuf));
        if (arc != ZLAF_OK) {
            err_out = ebuf[0] ? ebuf : zlaf_status_message(arc);
            return false;
        }
        used_ids.insert(cand);
        known_blobs.emplace_back(cand, img_bytes);
        out_id = cand;
        return true;
    };

    std::string cover_id;
    if (spec.has_cover && !spec.cover_bytes.empty()) {
        if (!spec.cover_only_if_empty || initial_art_count == 0) {
            if (!ensure_blob_id(spec.cover_bytes, cover_id)) return 2;
        }
    }

    std::map<uint32_t, std::string> track_art_ids;
    for (const auto &[idx, bytes] : spec.track_arts) {
        std::string tid;
        if (!ensure_blob_id(bytes, tid)) return 2;
        track_art_ids[idx] = std::move(tid);
    }

    zlaf_album_probe_t probe{};
    ebuf[0] = '\0';
    rc = zlaf_album_probe_file(utf8_path, &probe, ebuf, sizeof(ebuf));
    if (rc != ZLAF_OK) {
        err_out = ebuf[0] ? ebuf : zlaf_status_message(rc);
        return 2;
    }
    zlaf::json::Value root;
    std::string jerr;
    if (!zlaf::json::parse(std::string_view(probe.manifest_json, probe.manifest_json_len), root, jerr)) {
        zlaf_album_free_probe(&probe);
        err_out = jerr;
        return 2;
    }
    zlaf_album_free_probe(&probe);

    if (!root.object_val["album_metadata"].is_object()) {
        root.object_val["album_metadata"] = zlaf::json::Value::make_object();
    }
    auto &am_obj = root.object_val["album_metadata"].object_val;
    if (spec.has_album) am_obj["album"] = json_str_or_null(spec.album);
    if (spec.has_album_artist) am_obj["album_artist"] = json_str_or_null(spec.album_artist);
    if (spec.has_date) am_obj["release_date"] = json_str_or_null(spec.date);
    if (spec.has_genre) am_obj["genre"] = json_str_or_null(spec.genre);
    if (spec.has_disc) {
        am_obj["disc_number"] = zlaf::json::Value::make_uint(spec.disc_num);
        if (spec.has_disc_total) {
            am_obj["disc_total"] = zlaf::json::Value::make_uint(spec.disc_total);
        }
    }

    std::set<std::string> live_art_ids;
    auto &trk_arr = root.object_val["tracks"].array_val;
    for (auto &tobj : trk_arr) {
        uint64_t idx_u64 = 0;
        if (const auto *vi = tobj.find("index")) vi->as_uint64(idx_u64);
        const uint32_t idx = static_cast<uint32_t>(idx_u64);

        if (auto it = spec.track_titles.find(idx); it != spec.track_titles.end()) {
            tobj.object_val["title"] = json_str_or_null(it->second);
        }
        if (auto it = spec.track_artists.find(idx); it != spec.track_artists.end()) {
            tobj.object_val["artist"] = json_str_or_null(it->second);
        }
        if (auto it = spec.track_isrcs.find(idx); it != spec.track_isrcs.end()) {
            tobj.object_val["isrc"] = json_str_or_null(it->second);
        }

        if (spec.remove_all_art) {
            tobj.object_val["art_id"] = zlaf::json::Value::make_null();
        } else {
            if (!cover_id.empty()) {
                const bool cur_empty = !tobj.find("art_id") || tobj.find("art_id")->is_null() ||
                                       (tobj.find("art_id")->is_string() && tobj.find("art_id")->string_val.empty());
                if (!spec.cover_only_if_empty || cur_empty) {
                    tobj.object_val["art_id"] = zlaf::json::Value::make_string(cover_id);
                }
            }
            if (auto it = track_art_ids.find(idx); it != track_art_ids.end()) {
                tobj.object_val["art_id"] = zlaf::json::Value::make_string(it->second);
            }
            if (spec.remove_track_arts.count(idx)) {
                tobj.object_val["art_id"] = zlaf::json::Value::make_null();
            }
        }

        if (const auto *va = tobj.find("art_id"); va && va->is_string() && !va->string_val.empty()) {
            live_art_ids.insert(va->string_val);
        }
    }

    bool need_gc = spec.remove_all_art || !spec.remove_track_arts.empty();
    for (const auto &[id, _] : known_blobs) {
        if (live_art_ids.find(id) == live_art_ids.end()) {
            need_gc = true;
            break;
        }
    }

    const std::string patched_json = zlaf::json::serialize(root, true);
    zlaf_album_edit_options_t eopts{};
    eopts.manifest_json_patch = patched_json.c_str();
    eopts.force_gc = need_gc ? 1 : 0;
    ebuf[0] = '\0';
    rc = zlaf_album_edit_inplace(utf8_path, &eopts, ebuf, sizeof(ebuf));
    if (rc != ZLAF_OK) {
        err_out = ebuf[0] ? ebuf : zlaf_status_message(rc);
        return 2;
    }
    out_used_tail = eopts.used_inplace_tail;
    return 0;
}

int pack_single_file_album_cmd(
    const char *cmd_name,
    const char *in_p,
    const char *out_p,
    const char *backend,
    bool overwrite,
    bool keep_htoa,
    const std::string &opt_title,
    const std::string &opt_artist,
    const std::string &opt_album,
    const std::string &opt_year,
    const std::vector<uint8_t> &explicit_art
) {
    const auto in_fs = zlaf::path_from_utf8(in_p);
    const auto out_fs = zlaf::path_from_utf8(out_p);
    std::error_code ec;
    if (!overwrite && std::filesystem::exists(out_fs, ec)) {
        print_error_prefix();
        std::fprintf(stderr, "%s failed: Destination file '%s' already exists (use -f/--overwrite)\n",
                     cmd_name, out_p);
        return 2;
    }

    std::vector<std::filesystem::path> fs_inputs;
    bool is_cue = false;
    if (std::filesystem::is_directory(in_fs, ec)) {
        for (const auto &entry : std::filesystem::directory_iterator(in_fs, ec)) {
            if (!entry.is_regular_file()) continue;
            if (std::filesystem::exists(out_fs, ec) &&
                std::filesystem::equivalent(entry.path(), out_fs, ec)) {
                continue;
            }
            if (is_supported_audio_ext(lower_ext(entry.path()))) {
                fs_inputs.push_back(entry.path());
            }
        }
        std::sort(fs_inputs.begin(), fs_inputs.end(), [](const auto &a, const auto &b) {
            return zlaf::path_to_utf8(a.filename()) < zlaf::path_to_utf8(b.filename());
        });
        if (fs_inputs.empty()) {
            print_error_prefix();
            std::fprintf(stderr, "%s: no supported audio files found in '%s'\n", cmd_name, in_p);
            return 2;
        }
    } else if (std::filesystem::is_regular_file(in_fs, ec)) {
        fs_inputs.push_back(in_fs);
        is_cue = (lower_ext(in_fs) == ".cue");
    } else {
        print_error_prefix();
        std::fprintf(stderr, "%s: input '%s' not found\n", cmd_name, in_p);
        return 2;
    }

    std::vector<std::string> u8_inputs;
    std::vector<const char *> c_inputs;
    u8_inputs.reserve(fs_inputs.size());
    c_inputs.reserve(fs_inputs.size());
    for (const auto &p : fs_inputs) u8_inputs.push_back(zlaf::path_to_utf8(p));
    for (const auto &s : u8_inputs) c_inputs.push_back(s.c_str());

    zlaf_album_metadata_t am{};
    std::vector<zlaf_album_track_info_t> track_overrides;
    if (!is_cue) {
        track_overrides.resize(u8_inputs.size());
        for (size_t i = 0; i < u8_inputs.size(); ++i) {
            auto &tr = track_overrides[i];
            tr.index = static_cast<uint32_t>(i + 1);
            copy_cstr_cli(tr.title, sizeof(tr.title), zlaf::path_to_utf8(fs_inputs[i].stem()));
            zlaf_media_tags_t mt{};
            if (zlaf_read_media_tags(u8_inputs[i].c_str(), &mt) == ZLAF_OK) {
                if (mt.title[0]) copy_cstr_cli(tr.title, sizeof(tr.title), mt.title);
                if (mt.artist[0]) copy_cstr_cli(tr.artist, sizeof(tr.artist), mt.artist);
                if (!am.album[0] && mt.album[0]) copy_cstr_cli(am.album, sizeof(am.album), mt.album);
                if (!am.album_artist[0] && mt.artist[0]) copy_cstr_cli(am.album_artist, sizeof(am.album_artist), mt.artist);
                if (!am.release_date[0] && mt.year[0]) copy_cstr_cli(am.release_date, sizeof(am.release_date), mt.year);
                if (!am.genre[0] && mt.genre[0]) copy_cstr_cli(am.genre, sizeof(am.genre), mt.genre);
                zlaf_free_media_tags(&mt);
            }
        }
        if (track_overrides.size() == 1) {
            if (!opt_title.empty()) copy_cstr_cli(track_overrides[0].title, sizeof(track_overrides[0].title), opt_title);
            if (!opt_artist.empty()) copy_cstr_cli(track_overrides[0].artist, sizeof(track_overrides[0].artist), opt_artist);
        }
    }
    if (!opt_album.empty()) copy_cstr_cli(am.album, sizeof(am.album), opt_album);
    if (!opt_artist.empty()) copy_cstr_cli(am.album_artist, sizeof(am.album_artist), opt_artist);
    if (!opt_year.empty()) copy_cstr_cli(am.release_date, sizeof(am.release_date), opt_year);

    char canon_id[64]{};
    char label[128]{};
    if (zlaf_normalize_backend(backend, canon_id, sizeof(canon_id), label, sizeof(label)) != ZLAF_OK) {
        copy_cstr_cli(canon_id, sizeof(canon_id), ZLAF_BACKEND_V6_STANDARD);
    }
    zlaf_worker_budget_t budget{};
    zlaf_resolve_worker_budget(canon_id, 0, 0, 0, 0, 0, &budget);

    zlaf_album_pack_options_t popts{};
    popts.chunk_frames = ZLAF_V6_DEFAULT_CHUNK_FRAMES;
    popts.worker_threads = budget.effective_workers > 0 ? budget.effective_workers : 0;
    if (std::strcmp(canon_id, ZLAF_BACKEND_V6_POTATO) == 0) popts.compression_level = 3;
    else if (std::strcmp(canon_id, ZLAF_BACKEND_V6_HIGH) == 0 ||
             std::strcmp(canon_id, ZLAF_BACKEND_V6_EXPERIMENTAL) == 0) popts.compression_level = 7;
    else popts.compression_level = 6;
    popts.use_lms = 1;
    popts.use_xz = 1;
    popts.keep_htoa = keep_htoa ? 1 : 0;
    popts.compute_replaygain = 1;
    popts.overwrite = overwrite ? 1 : 0;
    popts.force_comp_flags = -1;
    popts.force_submode = -1;
    popts.profile_name = canon_id;
    popts.progress_cb = on_progress;

    if (g_verbose) {
        std::fprintf(stderr, "verbose: %s --single-file inputs=%zu cue=%s keep_htoa=%s backend=%s workers=%d\n",
                     cmd_name, c_inputs.size(), is_cue ? "yes" : "no",
                     keep_htoa ? "yes" : "no", canon_id, popts.worker_threads);
    }

    char err[256]{};
    int rc = zlaf_album_pack_files(
        c_inputs.data(),
        c_inputs.size(),
        out_p,
        &am,
        is_cue ? nullptr : track_overrides.data(),
        &popts,
        err,
        sizeof(err)
    );
    if (rc != ZLAF_OK) {
        print_error_prefix();
        std::fprintf(stderr, "%s failed: %s\n", cmd_name, err[0] ? err : zlaf_status_message(rc));
        return 2;
    }

    if (!explicit_art.empty()) {
        AlbumEditSpec espec;
        espec.has_cover = true;
        espec.cover_bytes = explicit_art;
        int32_t used_tail = 0;
        std::string aerr;
        if (apply_v6_edit_spec(out_p, espec, used_tail, aerr) != 0) {
            print_error_prefix();
            std::fprintf(stderr, "%s: failed embedding cover artwork: %s\n", cmd_name, aerr.c_str());
            return 2;
        }
    } else {
        std::vector<uint8_t> folder_art;
        std::string faname, famime;
        if (zlaf::find_folder_cover_art(in_fs, folder_art, faname, famime) && !folder_art.empty()) {
            AlbumEditSpec espec;
            espec.has_cover = true;
            espec.cover_only_if_empty = true;
            espec.cover_bytes = std::move(folder_art);
            int32_t used_tail = 0;
            std::string aerr;
            apply_v6_edit_spec(out_p, espec, used_tail, aerr);
        }
    }

    zlaf_album_verify_report_t vrep{};
    if (zlaf_album_verify_file(out_p, 0, nullptr, &vrep) != ZLAF_OK || !vrep.ok) {
        print_error_prefix();
        std::fprintf(stderr, "%s: post-encode v6 verification failed: %s\n",
                     cmd_name, vrep.error_message[0] ? vrep.error_message : "CRC mismatch");
        return 3;
    }

    if (!g_quiet) {
        zlaf_album_probe_t probe{};
        if (zlaf_album_probe_file(out_p, &probe, err, sizeof(err)) == ZLAF_OK) {
            const uint64_t fsz = std::filesystem::file_size(out_fs, ec);
            std::printf(
                "%sPacked '%s' -> '%s' [.7ZLAF v8 (%s, %u tracks, %u chunks), %u artwork blob(s), %llu bytes]\n",
                success_mark().c_str(),
                in_p,
                out_p,
                probe.is_album ? "Album" : "Single",
                probe.track_count,
                probe.chunk_count,
                probe.artwork_count,
                static_cast<unsigned long long>(fsz)
            );
            zlaf_album_free_probe(&probe);
        }
    }
    return 0;
}

} // namespace

/* Command dispatch over normalised arguments ("command, positionals...,
 * flags...", argv[0] a placeholder). main() feeds it the validated command
 * line; the interactive shell feeds it the same shape for each menu flow,
 * so both share one implementation of every command. */
int dispatch_normalized(int argc, char **argv) {
    std::string cmd = argv[1];

    if (cmd == "licenses") {
        std::printf("7ZLAF Native CLI (%s)\n\n%s", zlaf_version_string(), zlaf_license_notice());
        return 0;
    }
    if (cmd == "version") {
        std::printf("7ZLAF Native CLI (%s)\n", zlaf_version_string());
        return 0;
    }
    if (cmd == "completion") {
        print_completion(argv[2]);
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
        if (zlaf_album_is_v6_file(argv[2]) || zlaf_v7_is_file(argv[2])) {
            zlaf_album_probe_t probe{};
            char err[256]{};
            int rc = zlaf_album_probe_file(argv[2], &probe, err, sizeof(err));
            if (rc != ZLAF_OK) {
                print_error_prefix();
                std::fprintf(stderr, "Error probing '%s': %s (%d)\n",
                             argv[2], err[0] ? err : zlaf_status_message(rc), rc);
                return 2;
            }
            zlaf_album_track_info_t *tracks = nullptr;
            uint32_t track_count = 0;
            zlaf_album_artwork_info_t *arts = nullptr;
            uint32_t art_count = 0;
            zlaf_album_metadata_t am{};
            rc = zlaf_album_get_tracks_file(argv[2], &tracks, &track_count, &arts, &art_count, &am, err, sizeof(err));
            if (rc != ZLAF_OK) {
                zlaf_album_free_probe(&probe);
                print_error_prefix();
                std::fprintf(stderr, "Error reading v6 manifest '%s': %s (%d)\n",
                             argv[2], err[0] ? err : zlaf_status_message(rc), rc);
                return 2;
            }

            /* DEF-07: info also validates the chunk magics it reads without
             * decoding (a flipped BZMR magic used to report rc=0 here while
             * full verify caught it). */
            if (const std::string bad = quick_chunk_magic_check(argv[2]); !bad.empty()) {
                zlaf_album_free_probe(&probe);
                std::free(tracks);
                std::free(arts);
                print_error_prefix();
                std::fprintf(stderr, "info: '%s' failed chunk magic check: %s\n", argv[2], bad.c_str());
                return 2;
            }

            const bool is_v7 = (probe.version == 7);
            const bool is_mixed = is_v7
                ? ((probe.flags & ZLAF_V7_FLAG_HETEROGENEOUS_TRACKS) != 0)
                : ((probe.flags & ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS) != 0);
            double dur = probe.sample_rate
                ? (static_cast<double>(probe.total_samples) / probe.sample_rate)
                : 0.0;
            if (is_mixed && track_count > 0) {
                dur = 0.0;
                for (uint32_t i = 0; i < track_count; ++i) {
                    const uint64_t tsamp = (tracks[i].end_sample >= tracks[i].start_sample)
                        ? (tracks[i].end_sample - tracks[i].start_sample) : 0;
                    const uint32_t tsr = tracks[i].sample_rate ? tracks[i].sample_rate : probe.sample_rate;
                    if (tsr > 0) dur += static_cast<double>(tsamp) / static_cast<double>(tsr);
                }
            }
            const char *mode_label = probe.is_album ? "Album" : "Single";
            std::printf(
                "File:       %s\n"
                "Container: .7ZLAF v%d (%s, %u track%s, %u chunk%s)%s\n"
                "Audio:      %u Hz, %u-bit, %u ch, %llu samples (%.3f s)%s\n",
                argv[2],
                (probe.version == 6 || probe.version == 7 || probe.version == 8) ? probe.version : 6,
                mode_label,
                probe.track_count,
                probe.track_count == 1 && !probe.is_album ? "" : "s",
                probe.chunk_count,
                probe.chunk_count == 1 && !probe.is_album ? "" : "s",
                is_mixed ? " [mixed formats]" : "",
                probe.sample_rate,
                probe.bit_depth,
                probe.channels,
                static_cast<unsigned long long>(probe.total_samples),
                dur,
                is_mixed ? " [mixed formats]" : ""
            );

            std::string enc_line = probe.encoder_name[0] ? probe.encoder_name : "7ZLAF-Studio";
            if (probe.encoder_version[0]) { enc_line += " "; enc_line += probe.encoder_version; }
            if (probe.encoder_profile[0]) { enc_line += " ["; enc_line += probe.encoder_profile; enc_line += "]"; }
            std::printf("Encoder:    %s\n", enc_line.c_str());

            if (am.album[0]) std::printf("Album:      %s\n", am.album);
            if (am.album_artist[0]) std::printf("Artist:     %s\n", am.album_artist);
            if (am.release_date[0]) std::printf("Date:       %s\n", am.release_date);
            if (am.genre[0]) std::printf("Genre:      %s\n", am.genre);
            if (am.has_disc_number) {
                if (am.has_disc_total) std::printf("Disc:       %u/%u\n", am.disc_number, am.disc_total);
                else std::printf("Disc:       %u\n", am.disc_number);
            }

            if (art_count == 0) {
                std::printf("Artwork:    none (0 deduplicated blobs)\n");
            } else {
                uint64_t total_art_bytes = 0;
                for (uint32_t i = 0; i < art_count; ++i) total_art_bytes += arts[i].byte_length;
                std::printf("Artwork:    %u deduplicated blob(s), %llu bytes total\n",
                            art_count, static_cast<unsigned long long>(total_art_bytes));
                for (uint32_t i = 0; i < art_count; ++i) {
                    const auto &a = arts[i];
                    if (a.has_width && a.has_height) {
                        std::printf("  [%s] %s (%s, %ux%u, %llu bytes)\n",
                                    a.id, a.mime, a.role[0] ? a.role : "front_cover",
                                    a.width, a.height, static_cast<unsigned long long>(a.byte_length));
                    } else {
                        std::printf("  [%s] %s (%s, %llu bytes)\n",
                                    a.id, a.mime, a.role[0] ? a.role : "front_cover",
                                    static_cast<unsigned long long>(a.byte_length));
                    }
                }
            }

            if (am.has_replaygain_album_db) {
                const double lufs = -18.0 - am.replaygain_album_db;
                if (am.has_replaygain_album_peak) {
                    const double dbtp = am.replaygain_album_peak > 0.0
                        ? (20.0 * std::log10(am.replaygain_album_peak))
                        : -120.0;
                    std::printf("ReplayGain: %+.2f dB (%.2f LUFS), peak %.6f (%.2f dBTP)\n",
                                am.replaygain_album_db, lufs, am.replaygain_album_peak, dbtp);
                } else {
                    std::printf("ReplayGain: %+.2f dB (%.2f LUFS)\n", am.replaygain_album_db, lufs);
                }
            } else {
                std::printf("ReplayGain: none\n");
            }

            std::printf("Tracks (%u):\n", track_count);
            std::printf("  %-4s %-28s %10s  %-22s %6s  %s\n",
                        "#", "Title", "Duration", "Samples (start..end)", "Chunk", "Track ReplayGain");
            for (uint32_t i = 0; i < track_count; ++i) {
                const auto &t = tracks[i];
                const uint32_t tsr = t.sample_rate ? t.sample_rate : probe.sample_rate;
                const uint16_t tch = t.channels ? t.channels : probe.channels;
                const uint16_t tbd = t.bit_depth ? t.bit_depth : probe.bit_depth;
                const uint64_t tdur_samp = (t.end_sample >= t.start_sample) ? (t.end_sample - t.start_sample) : 0;
                const double tdur = tsr
                    ? (static_cast<double>(tdur_samp) / tsr)
                    : 0.0;
                char srange[64];
                std::snprintf(srange, sizeof(srange), "%llu..%llu",
                              static_cast<unsigned long long>(t.start_sample),
                              static_cast<unsigned long long>(t.end_sample));
                char rg_str[128];
                if (t.has_replaygain_track_db) {
                    const double tlufs = -18.0 - t.replaygain_track_db;
                    if (t.has_replaygain_track_peak) {
                        std::snprintf(rg_str, sizeof(rg_str), "%+.2f dB (%.2f LUFS, peak %.6f)",
                                      t.replaygain_track_db, tlufs, t.replaygain_track_peak);
                    } else {
                        std::snprintf(rg_str, sizeof(rg_str), "%+.2f dB (%.2f LUFS)",
                                      t.replaygain_track_db, tlufs);
                    }
                } else {
                    std::snprintf(rg_str, sizeof(rg_str), "none");
                }
                std::string title_col = t.title[0] ? t.title : "(untitled)";
                if (t.artist[0] && std::strcmp(t.artist, am.album_artist) != 0) {
                    title_col += " [";
                    title_col += t.artist;
                    title_col += "]";
                }
                if (t.isrc[0]) {
                    title_col += " [ISRC:";
                    title_col += t.isrc;
                    title_col += "]";
                }
                if (is_mixed) {
                    char fmt_tag[64];
                    std::snprintf(fmt_tag, sizeof(fmt_tag), " [%u Hz / %u-bit / %u ch]", tsr, tbd, tch);
                    title_col += fmt_tag;
                }
                std::printf("  %02u   %-28s %8.3f s  %-22s %6u  %s\n",
                            t.index, title_col.c_str(), tdur, srange, t.first_chunk_index, rg_str);
            }

            std::free(tracks);
            std::free(arts);
            zlaf_album_free_probe(&probe);
            return 0;
        }

        zlaf_probe_info_t info{};
        int rc = zlaf_probe_file(argv[2], 1, &info);
        if (rc != ZLAF_OK) {
            print_error_prefix(); std::fprintf(stderr, "Error probing '%s': %s (%d)\n", argv[2], zlaf_status_message(rc), rc);
            return 2;
        }
        std::printf(
            "File:       %s\n"
            "Container:  .7ZLAF v%d\n"
            "Audio:      %u Hz, %u-bit, %u ch, %llu frames (%.3f s)\n"
            "Blocks:     %u (part_size=%u, entropy_mode=%u, cross_radius=%u)\n"
            "Encoder:    %s [%s]\n"
            "Tags JSON:  %s\n",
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
            info.tags_json ? info.tags_json : "{}"
        );
        if (info.artwork_len > 0) {
            std::printf("Artwork:    %zu bytes (%s)\n", info.artwork_len,
                        info.artwork_mime[0] ? info.artwork_mime : "unknown type");
        } else {
            std::printf("Artwork:    none\n");
        }
        zlaf_free_probe_info(&info);
        return 0;
    }

    if (cmd == "encode" && argc >= 4) {
        const char *in_wav = argv[2];
        const char *out_7z = argv[3];
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        const char *profile = "Fast";
        bool overwrite = false;
        bool single_file = false;
        bool keep_htoa = false;
        bool use_v7 = false;
        uint32_t chunk_ms = ZLAF_V7_DEFAULT_CHUNK_MS;
        std::string opt_title, opt_artist, opt_album, opt_year;
        zlaf::TagMap tags;
        std::vector<uint8_t> art;

        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-f" || a == "--overwrite" || a == "--force") overwrite = true;
            else if (a == "--v7") use_v7 = true;
            else if (a == "--chunk-ms" && i + 1 < argc) chunk_ms = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
            else if (a == "--single-file") single_file = true;
            else if (a == "--keep-htoa") keep_htoa = true;
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
            else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
            else if (a == "--title" && i + 1 < argc) { opt_title = argv[++i]; tags["title"] = opt_title; }
            else if (a == "--artist" && i + 1 < argc) { opt_artist = argv[++i]; tags["artist"] = opt_artist; }
            else if (a == "--album" && i + 1 < argc) { opt_album = argv[++i]; tags["album"] = opt_album; }
            else if (a == "--year" && i + 1 < argc) { opt_year = argv[++i]; tags["year"] = opt_year; }
            else if (a == "--artwork" && i + 1 < argc) {
                if (!zlaf::read_file_bytes(zlaf::path_from_utf8(argv[++i]), art)) {
                    print_error_prefix(); std::fprintf(stderr, "Failed to read artwork file.\n");
                    return 2;
                }
            }
        }

        if (int grc = reject_same_file("encode", in_wav, out_7z); grc) return grc;
        if (int grc = reject_reserved_device_output("encode", out_7z); grc) return grc;

        if (use_v7 && !single_file) {
            std::string tags_json = zlaf::serialize_flat_json_object(tags);
            zlaf_v7_encode_options_t vopts{};
            vopts.chunk_duration_ms = chunk_ms;
            vopts.profile_name = profile;
            vopts.backend = backend;
            vopts.overwrite = overwrite ? 1 : 0;
            vopts.verify_after_encode = 1;
            vopts.compute_replaygain = 1;
            vopts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
            vopts.artwork_data = art.empty() ? nullptr : art.data();
            vopts.artwork_len = art.size();
            vopts.progress_cb = on_progress;

            zlaf_v7_encode_stats_t st{};
            char err[256]{};
            int rc = zlaf_v7_encode_wav_to_file(in_wav, out_7z, &vopts, &st, err, sizeof(err));
            if (rc != ZLAF_OK) {
                print_error_prefix();
                std::fprintf(stderr, "V7 encode failed: %s (%d)\n", err[0] ? err : zlaf_status_message(rc), rc);
                return 2;
            }
            if (!g_quiet) std::printf(
                "%sEncoded V7 '%s' -> '%s'\n"
                "  Profile:   Cov-LPC %s | SIMD: %s | Chunk: %u ms (%u chunk(s))\n"
                "  Avg LPC:   %.1f | Cross: %.1f%% | LMS: %.1f%%\n"
                "  Size:      %llu -> %llu bytes (savings %.2f%%)\n"
                "  SHA-256:   %s (verified=%s in %.3f s)\n",
                success_mark().c_str(), in_wav, out_7z,
                st.effective_profile, st.simd_isa, st.chunk_duration_ms, st.chunk_count,
                st.avg_lpc_order, st.cross_channel_pct, st.lms_pct,
                static_cast<unsigned long long>(st.pcm_bytes + 44ULL),
                static_cast<unsigned long long>(st.output_bytes),
                st.savings_pct,
                st.pcm_sha256,
                st.lossless_verified ? "YES" : "NO",
                st.elapsed_sec
            );
            return 0;
        }

        if (single_file) {
            return pack_single_file_album_cmd(
                "encode", in_wav, out_7z, backend, overwrite, keep_htoa,
                opt_title, opt_artist, opt_album, opt_year, art
            );
        }

        std::string tags_json = zlaf::serialize_flat_json_object(tags);
        zlaf_encode_options_t opts{};
        opts.backend = backend;
        opts.classic_profile = profile;
        opts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
        opts.artwork_data = art.empty() ? nullptr : art.data();
        opts.artwork_len = art.size();
        opts.progress_cb = on_progress;

        if (g_verbose) {
            std::fprintf(stderr, "verbose: encode backend=%s profile=%s overwrite=%s tags=%zu artwork=%zu bytes\n",
                         backend, profile, overwrite ? "yes" : "no", tags.size(), art.size());
        }
        zlaf_encode_stats_t stats{};
        int rc = zlaf_encode_wav_to_v5_file(in_wav, out_7z, overwrite ? 1 : 0, &opts, &stats);
        if (rc != ZLAF_OK) {
            print_error_prefix(); std::fprintf(stderr, "Encode failed: %s (%d)\n", zlaf_status_message(rc), rc);
            return 2;
        }
        if (!stats.lossless_verified) {
            print_warning("encoded file did not pass lossless SHA-256 verification");
        }
        if (!g_quiet) std::printf(
            "%sEncoded '%s' -> '%s'\n"
            "  Mode:      %s (%d worker(s))\n"
            "  Entropy:   %s | Avg LPC order: %.1f | Cross: %.1f%% | LMS: %.1f%%\n"
            "  Size:      %llu -> %llu bytes (savings %.2f%%)\n"
            "  SHA-256:   %s (verified=%s in %.3f s)\n",
            success_mark().c_str(), in_wav, out_7z,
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
        bool want_cue = false;
        bool want_split = false;
        bool no_art = false;
        /* DEF-03: was hardcoded `true`, silently overwriting existing outputs
         * without -f. Honour the documented -f/--overwrite flag instead. */
        bool overwrite = false;
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
            else if (a == "--cue") want_cue = true;
            else if (a == "--split") want_split = true;
            else if (a == "--no-art") no_art = true;
            else if (a == "-f" || a == "--overwrite" || a == "--force") overwrite = true;
        }
        if (g_verbose) {
            std::fprintf(stderr, "verbose: decode threads=%d (0 = automatic) cue=%s split=%s no_art=%s\n",
                         threads, want_cue ? "yes" : "no", want_split ? "yes" : "no", no_art ? "yes" : "no");
        }
        int guard_rc = reject_same_file("decode", argv[2], argv[3]);
        if (guard_rc) return guard_rc;
        guard_rc = reject_reserved_device_output("decode", argv[3]);
        if (guard_rc) return guard_rc;
        /* DEF-03: honour the documented -f/--overwrite behaviour — an existing
         * output destination is refused unless -f is given (single-file and
         * album paths alike; --split into an existing directory is fine, the
         * per-track overwrite check lives in the exporter). */
        if (!overwrite) {
            const auto out_fs = zlaf::path_from_utf8(argv[3]);
            std::error_code ec;
            if (std::filesystem::exists(out_fs, ec) &&
                !(want_split && std::filesystem::is_directory(out_fs, ec))) {
                print_error_prefix();
                std::fprintf(stderr, "decode: destination '%s' already exists (use -f/--overwrite)\n", argv[3]);
                return 2;
            }
        }
        if (want_cue || want_split || zlaf_album_is_v6_file(argv[2]) || zlaf_v7_is_file(argv[2])) {
            zlaf_album_export_options_t eopts{};
            eopts.split_tracks = want_split ? 1 : 0;
            eopts.write_cue = want_cue ? 1 : 0;
            eopts.force_rf64 = 0;
            eopts.overwrite = overwrite ? 1 : 0;
            eopts.progress_cb = on_progress;
            char err[256]{};
            int rc = zlaf_album_export_wav(argv[2], argv[3], &eopts, err, sizeof(err));
            if (rc != ZLAF_OK) {
                print_error_prefix();
                std::fprintf(stderr, "Decode failed: %s (%d)\n",
                             err[0] ? err : zlaf_status_message(rc), rc);
                return rc == ZLAF_ERR_VERIFY_FAILED ? 3 : 2;
            }
            if ((want_cue || want_split) && !no_art) {
                zlaf_album_artwork_info_t *arts = nullptr;
                uint32_t acnt = 0;
                if (zlaf_album_get_tracks_file(argv[2], nullptr, nullptr, &arts, &acnt, nullptr, err, sizeof(err)) == ZLAF_OK &&
                    acnt > 0 && arts) {
                    std::filesystem::path art_dir = zlaf::path_from_utf8(argv[3]);
                    if (!want_split) {
                        art_dir = art_dir.parent_path();
                        if (art_dir.empty()) art_dir = ".";
                    }
                    std::error_code ec;
                    std::filesystem::create_directories(art_dir, ec);
                    uint32_t primary_idx = 0;
                    for (uint32_t i = 0; i < acnt; ++i) {
                        if (std::strcmp(arts[i].role, "front_cover") == 0) { primary_idx = i; break; }
                    }
                    for (uint32_t i = 0; i < acnt; ++i) {
                        uint8_t *ab = nullptr;
                        size_t al = 0;
                        char amime[64]{};
                        if (zlaf_album_extract_artwork_file(argv[2], arts[i].id, &ab, &al, amime, sizeof(amime), err, sizeof(err)) == ZLAF_OK && ab) {
                            const char *ext = mime_to_image_ext(amime[0] ? amime : arts[i].mime);
                            const std::string base = (i == primary_idx)
                                ? (std::string("cover") + ext)
                                : (std::string("cover_") + arts[i].id + ext);
                            int io_err = ZLAF_OK;
                            zlaf::write_file_bytes_atomic(art_dir / zlaf::path_from_utf8(base.c_str()), ab, al, true, io_err);
                            zlaf_free_buffer(ab);
                        }
                    }
                    std::free(arts);
                }
            }
            if (!g_quiet) {
                if (want_split) std::printf("%sExported split track WAVs '%s' -> '%s'\n", success_mark().c_str(), argv[2], argv[3]);
                else if (want_cue) std::printf("%sExported WAV + CUE '%s' -> '%s'\n", success_mark().c_str(), argv[2], argv[3]);
                else std::printf("%sDecoded '%s' -> '%s'\n", success_mark().c_str(), argv[2], argv[3]);
            }
            return 0;
        }
        int rc = zlaf_decode_file_to_wav(argv[2], argv[3], threads, nullptr);
        if (rc != ZLAF_OK) {
            print_error_prefix(); std::fprintf(stderr, "Decode failed: %s (%d)\n", zlaf_status_message(rc), rc);
            /* DEF-08 option (c): a stored-trailer SHA-256 mismatch is an
             * integrity failure — rc=3, consistent with album decode. */
            return rc == ZLAF_ERR_VERIFY_FAILED ? 3 : 2;
        }
        /* DEF-08: single-track v5/v8 decode — nothing on disk to verify
         * against, so say so once. (Album/v7 took the export branch above.) */
        warn_single_track_no_checksum("decode", single_track_no_checksum_version(argv[2]));
        if (!g_quiet) std::printf("%sDecoded '%s' -> '%s'\n", success_mark().c_str(), argv[2], argv[3]);
        return 0;
    }

    if (cmd == "pack" && argc >= 4) {
        const char *in_dir_u8 = argv[2];
        const char *out_u8 = argv[3];
        std::string opt_album, opt_artist;
        const char *profile = "Fast";
        bool renumber = false;
        bool no_verify = false;
        bool force = false;
        bool use_v7 = false;
        uint32_t chunk_ms = ZLAF_V7_DEFAULT_CHUNK_MS;
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-f" || a == "--force") force = true;
            else if (a == "--v7") use_v7 = true;
            else if (a == "--chunk-ms" && i + 1 < argc) chunk_ms = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
            else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
            else if (a == "--renumber") renumber = true;
            else if (a == "--no-verify") no_verify = true;
            else if (a == "--album" && i + 1 < argc) opt_album = argv[++i];
            else if (a == "--artist" && i + 1 < argc) opt_artist = argv[++i];
        }
        if (int grc = reject_same_file("pack", in_dir_u8, out_u8); grc) return grc;
        if (int grc = reject_reserved_device_output("pack", out_u8); grc) return grc;

        if (use_v7) {
            const auto in_dir = zlaf::path_from_utf8(in_dir_u8);
            const auto out_fs = zlaf::path_from_utf8(out_u8);
            std::error_code ec;
            if (!std::filesystem::is_directory(in_dir, ec)) {
                print_error_prefix();
                std::fprintf(stderr, "pack: input directory '%s' not found\n", in_dir_u8);
                return 2;
            }
            if (!force && std::filesystem::exists(out_fs, ec)) {
                print_error_prefix();
                std::fprintf(stderr, "pack: output file '%s' already exists (use -f/--force to overwrite)\n", out_u8);
                return 2;
            }
            std::vector<std::filesystem::path> files;
            for (const auto &entry : std::filesystem::directory_iterator(in_dir, ec)) {
                if (!entry.is_regular_file()) continue;
                const std::string ext = lower_ext(entry.path());
                if (ext == ".wav" || ext == ".wave" || ext == ".7zlaf") {
                    if (std::filesystem::exists(out_fs, ec) && std::filesystem::equivalent(entry.path(), out_fs, ec)) continue;
                    files.push_back(entry.path());
                }
            }
            std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
                return zlaf::path_to_utf8(a.filename()) < zlaf::path_to_utf8(b.filename());
            });
            if (files.empty()) {
                print_error_prefix();
                std::fprintf(stderr, "pack --v7: no .wav or .7zlaf files found in '%s'\n", in_dir_u8);
                return 2;
            }

            std::vector<std::vector<uint8_t>> pcm_store(files.size());
            std::vector<std::vector<uint8_t>> art_store(files.size());
            std::vector<zlaf_v7_track_pcm_input_t> trk_in(files.size());
            for (size_t i = 0; i < files.size(); ++i) {
                const std::string fu8 = zlaf::path_to_utf8(files[i]);
                const std::string ext = lower_ext(files[i]);
                trk_in[i].meta.index = static_cast<uint32_t>(i + 1);
                copy_cstr_cli(trk_in[i].meta.title, sizeof(trk_in[i].meta.title), zlaf::path_to_utf8(files[i].stem()));
                if (ext == ".wav" || ext == ".wave") {
                    zlaf::WavPcmData wav;
                    int rc = zlaf::read_riff_wav_pcm(files[i], wav);
                    if (rc != ZLAF_OK) {
                        print_error_prefix(); std::fprintf(stderr, "pack --v7: failed reading '%s'\n", fu8.c_str());
                        return 2;
                    }
                    pcm_store[i] = std::move(wav.pcm);
                    trk_in[i].sample_rate = wav.sample_rate;
                    trk_in[i].channels = wav.channels;
                    trk_in[i].bit_depth = static_cast<uint16_t>(wav.sample_width * 8u);
                } else {
                    zlaf_decoded_audio_t dec{};
                    int rc = zlaf_decode_file_to_pcm(fu8.c_str(), 0, nullptr, &dec);
                    if (rc != ZLAF_OK) {
                        print_error_prefix(); std::fprintf(stderr, "pack --v7: failed decoding '%s'\n", fu8.c_str());
                        return 2;
                    }
                    pcm_store[i].assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
                    trk_in[i].sample_rate = dec.info.sample_rate;
                    trk_in[i].channels = dec.info.channels;
                    trk_in[i].bit_depth = static_cast<uint16_t>(dec.info.sample_width * 8u);
                    if (dec.info.artwork_data && dec.info.artwork_len > 0) {
                        art_store[i].assign(dec.info.artwork_data, dec.info.artwork_data + dec.info.artwork_len);
                        trk_in[i].artwork_data = art_store[i].data();
                        trk_in[i].artwork_len = art_store[i].size();
                    }
                    zlaf_free_decoded_audio(&dec);
                }
                trk_in[i].pcm_data = pcm_store[i].data();
                trk_in[i].pcm_len = pcm_store[i].size();
            }

            zlaf_album_metadata_t am{};
            if (!opt_album.empty()) copy_cstr_cli(am.album, sizeof(am.album), opt_album);
            if (!opt_artist.empty()) copy_cstr_cli(am.album_artist, sizeof(am.album_artist), opt_artist);

            zlaf_v7_encode_options_t vopts{};
            vopts.chunk_duration_ms = chunk_ms;
            vopts.profile_name = profile;
            vopts.is_album = 1;
            vopts.compute_replaygain = 1;
            vopts.overwrite = force ? 1 : 0;
            vopts.verify_after_encode = no_verify ? 0 : 1;
            vopts.progress_cb = on_progress;

            zlaf_v7_encode_stats_t st{};
            char err[256]{};
            int rc = zlaf_v7_pack_pcm_tracks_to_file(trk_in.data(), trk_in.size(), out_u8, &am, &vopts, &st, err, sizeof(err));
            if (rc != ZLAF_OK) {
                print_error_prefix();
                std::fprintf(stderr, "pack --v7 failed: %s\n", err[0] ? err : zlaf_status_message(rc));
                return 2;
            }
            if (!g_quiet) std::printf(
                "%sPacked V7 album '%s' -> '%s' (%zu track(s), %u chunk(s), %u ms/chunk)\n"
                "  Profile: Cov-LPC %s | SIMD: %s | Size: %llu B (savings %.2f%% in %.3f s)\n",
                success_mark().c_str(), in_dir_u8, out_u8, files.size(), st.chunk_count, st.chunk_duration_ms,
                st.effective_profile, st.simd_isa, static_cast<unsigned long long>(st.output_bytes), st.savings_pct, st.elapsed_sec
            );
            return 0;
        }

        const auto in_dir = zlaf::path_from_utf8(in_dir_u8);
        const auto out_fs = zlaf::path_from_utf8(out_u8);
        std::error_code ec;
        if (!std::filesystem::is_directory(in_dir, ec)) {
            print_error_prefix();
            std::fprintf(stderr, "pack: input directory '%s' not found\n", in_dir_u8);
            return 2;
        }
        if (!force && std::filesystem::exists(out_fs, ec)) {
            print_error_prefix();
            std::fprintf(stderr, "pack: output file '%s' already exists (use -f/--force to overwrite)\n", out_u8);
            return 2;
        }

        std::vector<std::filesystem::path> files;
        for (const auto &entry : std::filesystem::directory_iterator(in_dir, ec)) {
            if (!entry.is_regular_file()) continue;
            if (std::filesystem::exists(out_fs, ec) &&
                std::filesystem::equivalent(entry.path(), out_fs, ec)) {
                continue;
            }
            if (lower_ext(entry.path()) == ".7zlaf") {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
            return zlaf::path_to_utf8(a.filename()) < zlaf::path_to_utf8(b.filename());
        });
        if (files.empty()) {
            print_error_prefix();
            std::fprintf(stderr, "pack: no .7ZLAF files found in '%s'\n", in_dir_u8);
            return 2;
        }

        std::vector<std::string> u8_files;
        std::vector<const char *> c_files;
        u8_files.reserve(files.size());
        c_files.reserve(files.size());
        for (const auto &p : files) u8_files.push_back(zlaf::path_to_utf8(p));
        for (const auto &s : u8_files) c_files.push_back(s.c_str());

        uint64_t input_artwork_bytes = 0;
        zlaf_album_metadata_t am{};
        std::vector<uint32_t> orig_track_numbers;
        for (const auto &f_u8 : u8_files) {
            if (zlaf_album_is_v6_file(f_u8.c_str())) {
                zlaf_album_track_info_t *trks = nullptr;
                uint32_t tcnt = 0;
                zlaf_album_artwork_info_t *arts = nullptr;
                uint32_t acnt = 0;
                zlaf_album_metadata_t fam{};
                char ebuf[256]{};
                if (zlaf_album_get_tracks_file(f_u8.c_str(), &trks, &tcnt, &arts, &acnt, &fam, ebuf, sizeof(ebuf)) == ZLAF_OK) {
                    for (uint32_t k = 0; k < acnt; ++k) input_artwork_bytes += arts[k].byte_length;
                    for (uint32_t k = 0; k < tcnt; ++k) orig_track_numbers.push_back(trks[k].index);
                    if (!am.album[0] && fam.album[0]) copy_cstr_cli(am.album, sizeof(am.album), fam.album);
                    if (!am.album_artist[0] && fam.album_artist[0]) copy_cstr_cli(am.album_artist, sizeof(am.album_artist), fam.album_artist);
                    if (!am.release_date[0] && fam.release_date[0]) copy_cstr_cli(am.release_date, sizeof(am.release_date), fam.release_date);
                    if (!am.genre[0] && fam.genre[0]) copy_cstr_cli(am.genre, sizeof(am.genre), fam.genre);
                    if (!am.has_disc_number && fam.has_disc_number) {
                        am.has_disc_number = 1; am.disc_number = fam.disc_number;
                    }
                    if (!am.has_disc_total && fam.has_disc_total) {
                        am.has_disc_total = 1; am.disc_total = fam.disc_total;
                    }
                    std::free(trks);
                    std::free(arts);
                }
            } else {
                zlaf_probe_info_t pi{};
                if (zlaf_probe_file(f_u8.c_str(), 1, &pi) == ZLAF_OK) {
                    input_artwork_bytes += pi.artwork_len;
                    uint32_t parsed_tnum = 0;
                    if (pi.tags_json && pi.tags_json_len > 0) {
                        zlaf::TagMap tm;
                        if (zlaf::parse_flat_json_object(std::string_view(pi.tags_json, pi.tags_json_len), tm)) {
                            if (!am.album_artist[0] && tm.count("artist")) copy_cstr_cli(am.album_artist, sizeof(am.album_artist), tm["artist"]);
                            if (!am.album[0] && tm.count("album")) copy_cstr_cli(am.album, sizeof(am.album), tm["album"]);
                            if (!am.release_date[0] && tm.count("year")) copy_cstr_cli(am.release_date, sizeof(am.release_date), tm["year"]);
                            if (!am.genre[0] && tm.count("genre")) copy_cstr_cli(am.genre, sizeof(am.genre), tm["genre"]);
                            const std::string tstr = tm.count("track") ? tm["track"] : (tm.count("tracknumber") ? tm["tracknumber"] : "");
                            long long tv = 0;
                            if (!tstr.empty() && parse_integer(tstr, 1, 999, tv)) {
                                parsed_tnum = static_cast<uint32_t>(tv);
                            }
                        }
                    }
                    orig_track_numbers.push_back(parsed_tnum);
                    zlaf_free_probe_info(&pi);
                }
            }
        }

        if (!opt_album.empty()) copy_cstr_cli(am.album, sizeof(am.album), opt_album);
        if (!opt_artist.empty()) copy_cstr_cli(am.album_artist, sizeof(am.album_artist), opt_artist);

        char err[256]{};
        int rc = zlaf_album_merge_fast(c_files.data(), c_files.size(), out_u8, &am, force ? 1 : 0, nullptr, err, sizeof(err));
        if (rc != ZLAF_OK) {
            print_error_prefix();
            std::fprintf(stderr, "pack failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }

        if (!renumber && !orig_track_numbers.empty()) {
            bool all_valid_unique = true;
            bool differs_from_seq = false;
            std::set<uint32_t> seen_tnums;
            for (size_t k = 0; k < orig_track_numbers.size(); ++k) {
                if (orig_track_numbers[k] == 0 || !seen_tnums.insert(orig_track_numbers[k]).second) {
                    all_valid_unique = false;
                    break;
                }
                if (orig_track_numbers[k] != static_cast<uint32_t>(k + 1)) differs_from_seq = true;
            }
            if (all_valid_unique && differs_from_seq) {
                zlaf_album_probe_t pr{};
                if (zlaf_album_probe_file(out_u8, &pr, err, sizeof(err)) == ZLAF_OK) {
                    zlaf::json::Value root;
                    std::string jerr;
                    if (zlaf::json::parse(std::string_view(pr.manifest_json, pr.manifest_json_len), root, jerr)) {
                        auto &tarr = root.object_val["tracks"].array_val;
                        if (tarr.size() == orig_track_numbers.size()) {
                            for (size_t k = 0; k < tarr.size(); ++k) {
                                tarr[k].object_val["index"] = zlaf::json::Value::make_uint(orig_track_numbers[k]);
                            }
                            const std::string patched = zlaf::json::serialize(root, true);
                            zlaf_album_edit_options_t eopts{};
                            eopts.manifest_json_patch = patched.c_str();
                            zlaf_album_edit_inplace(out_u8, &eopts, err, sizeof(err));
                        }
                    }
                    zlaf_album_free_probe(&pr);
                }
            }
        }

        if (!no_verify) {
            zlaf_album_verify_report_t vrep{};
            int vrc = zlaf_album_verify_file(out_u8, 0, nullptr, &vrep);
            if (vrc != ZLAF_OK || !vrep.ok) {
                print_error_prefix();
                std::fprintf(stderr, "pack: verification failed on '%s': %s\n",
                             out_u8, vrep.error_message[0] ? vrep.error_message : zlaf_status_message(vrc));
                return 3;
            }
        }

        zlaf_album_probe_t probe{};
        zlaf_album_artwork_info_t *out_arts = nullptr;
        uint32_t out_acnt = 0;
        if (zlaf_album_probe_file(out_u8, &probe, err, sizeof(err)) == ZLAF_OK) {
            zlaf_album_get_tracks_file(out_u8, nullptr, nullptr, &out_arts, &out_acnt, nullptr, err, sizeof(err));
            uint64_t stored_art_bytes = 0;
            for (uint32_t k = 0; k < out_acnt; ++k) stored_art_bytes += out_arts[k].byte_length;
            const uint64_t saved_art_bytes = (input_artwork_bytes > stored_art_bytes)
                ? (input_artwork_bytes - stored_art_bytes)
                : 0;
            if (!g_quiet) {
                std::printf(
                    "%sPacked '%s' -> '%s' (zero re-encode)\n"
                    "  Tracks:  %u merged | Chunks: %u\n"
                    "  Artwork: %u unique blob(s), %llu bytes (%llu deduplicated bytes saved)\n",
                    success_mark().c_str(),
                    in_dir_u8,
                    out_u8,
                    probe.track_count,
                    probe.chunk_count,
                    out_acnt,
                    static_cast<unsigned long long>(stored_art_bytes),
                    static_cast<unsigned long long>(saved_art_bytes)
                );
            }
            std::free(out_arts);
            zlaf_album_free_probe(&probe);
        }
        return 0;
    }

    if (cmd == "unpack" && argc >= 4) {
        const char *in_album = argv[2];
        const char *out_dir = argv[3];
        bool no_verify = false;
        bool force = false;
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-f" || a == "--force") force = true;
            else if (a == "--no-verify") no_verify = true;
        }
        zlaf_album_unpack_options_t uopts{};
        uopts.overwrite = force ? 1 : 0;
        uopts.verify_crc = no_verify ? 0 : 1;
        uopts.progress_cb = on_progress;

        uint32_t written = 0;
        char err[256]{};
        int rc = zlaf_album_unpack_fast(in_album, out_dir, &uopts, &written, err, sizeof(err));
        if (rc != ZLAF_OK) {
            print_error_prefix();
            std::fprintf(stderr, "unpack failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return rc == ZLAF_ERR_VERIFY_FAILED ? 3 : 2;
        }
        if (!g_quiet) {
            std::printf("%sUnpacked '%s' -> '%s' (%u track(s), zero re-encode)\n",
                        success_mark().c_str(), in_album, out_dir, written);
        }
        return 0;
    }

    if (cmd == "rg-tag" && argc >= 3) {
        const char *target_u8 = argv[2];
        bool dry_run = false;
        bool force = false;
        bool no_verify = false;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--dry-run") dry_run = true;
            else if (a == "-f" || a == "--force") force = true;
            else if (a == "--no-verify") no_verify = true;
        }

        auto tag_one_v6_album = [&](const std::string &p_u8) -> int {
            if (!no_verify) {
                zlaf_album_verify_report_t vrep{};
                int vrc = zlaf_album_verify_file(p_u8.c_str(), 0, nullptr, &vrep);
                if (vrc == ZLAF_ERR_IO && vrep.failed_chunk_index < 0) {
                    print_error_prefix();
                    std::fprintf(stderr, "rg-tag: cannot open '%s': %s\n", p_u8.c_str(), vrep.error_message);
                    return 2;
                }
                if (vrc != ZLAF_OK || !vrep.ok) {
                    print_error_prefix();
                    std::fprintf(stderr, "rg-tag: container verification failed on '%s': %s\n",
                                 p_u8.c_str(), vrep.error_message[0] ? vrep.error_message : zlaf_status_message(vrc));
                    return 3;
                }
            }

            zlaf_album_track_info_t *trks = nullptr;
            uint32_t tcnt = 0;
            zlaf_album_metadata_t am{};
            char err[256]{};
            int rc = zlaf_album_get_tracks_file(p_u8.c_str(), &trks, &tcnt, nullptr, nullptr, &am, err, sizeof(err));
            if (rc != ZLAF_OK) {
                print_error_prefix();
                std::fprintf(stderr, "rg-tag: failed reading '%s': %s\n", p_u8.c_str(), err[0] ? err : zlaf_status_message(rc));
                return 2;
            }
            bool already = am.has_replaygain_album_db != 0 && am.has_replaygain_album_peak != 0 && tcnt > 0;
            for (uint32_t k = 0; k < tcnt; ++k) {
                if (!trks[k].has_replaygain_track_db || !trks[k].has_replaygain_track_peak) already = false;
            }

            if (dry_run) {
                zlaf_album_probe_t pr{};
                if (zlaf_album_probe_file(p_u8.c_str(), &pr, err, sizeof(err)) != ZLAF_OK) {
                    std::free(trks);
                    print_error_prefix(); std::fprintf(stderr, "rg-tag: probe failed: %s\n", err);
                    return 2;
                }
                zlaf_album_reader_t *reader = nullptr;
                if (zlaf_album_open(p_u8.c_str(), &reader, err, sizeof(err)) != ZLAF_OK) {
                    zlaf_album_free_probe(&pr);
                    std::free(trks);
                    print_error_prefix(); std::fprintf(stderr, "rg-tag: open failed: %s\n", err);
                    return 2;
                }
                size_t max_fb = static_cast<size_t>(pr.channels) * (pr.bit_depth / 8u);
                for (uint32_t k = 0; k < tcnt; ++k) {
                    const uint16_t tch = trks[k].channels ? trks[k].channels : pr.channels;
                    const uint16_t tbd = trks[k].bit_depth ? trks[k].bit_depth : pr.bit_depth;
                    max_fb = std::max(max_fb, static_cast<size_t>(tch) * (tbd / 8u));
                }
                std::vector<uint8_t> cbuf(65536u * std::max<size_t>(1, max_fb));
                const uint32_t init_sr = (tcnt > 0 && trks[0].sample_rate) ? trks[0].sample_rate : pr.sample_rate;
                const uint16_t init_ch = (tcnt > 0 && trks[0].channels) ? trks[0].channels : pr.channels;
                zlaf::r128::Meter album_meter;
                album_meter.init(init_sr, init_ch);
                std::vector<zlaf::r128::LoudnessResult> tres(tcnt);

                for (uint32_t k = 0; k < tcnt; ++k) {
                    const uint32_t tsr = trks[k].sample_rate ? trks[k].sample_rate : pr.sample_rate;
                    const uint16_t tch = trks[k].channels ? trks[k].channels : pr.channels;
                    const uint16_t tbd = trks[k].bit_depth ? trks[k].bit_depth : pr.bit_depth;
                    zlaf::r128::Meter tm;
                    tm.init(tsr, tch);
                    zlaf_album_reader_seek(reader, trks[k].start_sample);
                    uint64_t rem = trks[k].end_sample - trks[k].start_sample;
                    while (rem > 0) {
                        const uint32_t ask = static_cast<uint32_t>(std::min<uint64_t>(65536u, rem));
                        uint32_t got = 0;
                        int rrc = zlaf_album_reader_read(reader, cbuf.data(), ask, &got);
                        if (rrc != ZLAF_OK) {
                            zlaf_album_close(reader);
                            zlaf_album_free_probe(&pr);
                            std::free(trks);
                            print_error_prefix();
                            std::fprintf(stderr, "rg-tag: decode error: %s\n", zlaf_status_message(rrc));
                            return rrc == ZLAF_ERR_VERIFY_FAILED ? 3 : 2;
                        }
                        if (got == 0) break;
                        tm.feed_pcm(cbuf.data(), got, tbd);
                        rem -= got;
                    }
                    tres[k] = tm.finalize();
                    album_meter.merge_from(tm);
                }
                zlaf_album_close(reader);
                zlaf_album_free_probe(&pr);
                const auto ares = album_meter.finalize();
                if (!g_quiet) {
                    std::printf("%sReplayGain 2.0 [dry-run]  %s\n", success_mark().c_str(), p_u8.c_str());
                    std::printf("  Album: %+.2f dB (%.2f LUFS), true peak %.6f (%.2f dBTP)\n",
                                ares.gain_db, ares.integrated_lufs, ares.true_peak_linear, ares.true_peak_dbtp);
                    for (uint32_t k = 0; k < tcnt; ++k) {
                        std::printf("  Track %02u (%s): %+.2f dB (%.2f LUFS), true peak %.6f\n",
                                    trks[k].index, trks[k].title[0] ? trks[k].title : "Track",
                                    tres[k].gain_db, tres[k].integrated_lufs, tres[k].true_peak_linear);
                    }
                }
                std::free(trks);
                return 0;
            }

            if (!already || force) {
                std::free(trks);
                trks = nullptr;
                zlaf_album_metadata_t out_rg{};
                rc = zlaf_album_rg_tag_inplace(p_u8.c_str(), &out_rg, err, sizeof(err));
                if (rc != ZLAF_OK) {
                    print_error_prefix();
                    std::fprintf(stderr, "rg-tag failed on '%s': %s\n",
                                 p_u8.c_str(), err[0] ? err : zlaf_status_message(rc));
                    return rc == ZLAF_ERR_VERIFY_FAILED ? 3 : 2;
                }
                if (!no_verify) {
                    zlaf_album_verify_report_t vrep{};
                    if (zlaf_album_verify_file(p_u8.c_str(), 1, nullptr, &vrep) != ZLAF_OK || !vrep.ok) {
                        print_error_prefix();
                        std::fprintf(stderr, "rg-tag: post-update manifest check failed\n");
                        return 3;
                    }
                }
                zlaf_album_get_tracks_file(p_u8.c_str(), &trks, &tcnt, nullptr, nullptr, &am, err, sizeof(err));
            }

            if (!g_quiet) {
                const double alufs = -18.0 - am.replaygain_album_db;
                const double adbtp = am.replaygain_album_peak > 0.0
                    ? (20.0 * std::log10(am.replaygain_album_peak))
                    : -120.0;
                std::printf("%sReplayGain 2.0 tagged '%s'%s\n",
                            success_mark().c_str(), p_u8.c_str(),
                            (already && !force) ? " [cached]" : "");
                std::printf("  Album: %+.2f dB (%.2f LUFS), true peak %.6f (%.2f dBTP)\n",
                            am.replaygain_album_db, alufs, am.replaygain_album_peak, adbtp);
                for (uint32_t k = 0; k < tcnt; ++k) {
                    const double tlufs = -18.0 - trks[k].replaygain_track_db;
                    std::printf("  Track %02u (%s): %+.2f dB (%.2f LUFS), true peak %.6f\n",
                                trks[k].index, trks[k].title[0] ? trks[k].title : "Track",
                                trks[k].replaygain_track_db, tlufs, trks[k].replaygain_track_peak);
                }
            }
            std::free(trks);
            return 0;
        };

        const auto target_fs = zlaf::path_from_utf8(target_u8);
        std::error_code ec;
        if (std::filesystem::is_regular_file(target_fs, ec)) {
            if (zlaf_album_is_v6_file(target_u8)) {
                return tag_one_v6_album(target_u8);
            }
            /* Single non-v6 audio file (classic .7ZLAF v5, WAV, FLAC, etc.): PCM analysis */
            std::vector<uint8_t> pcm;
            uint32_t sr = 0;
            uint16_t ch = 0, sw = 0;
            const std::string ext = lower_ext(target_fs);
            const bool is_v5_7zlaf = (ext == ".7zlaf");
            if (is_v5_7zlaf) {
                zlaf_decoded_audio_t dec{};
                int rc = zlaf_decode_file_to_pcm(target_u8, 0, nullptr, &dec);
                if (rc != ZLAF_OK) {
                    print_error_prefix();
                    std::fprintf(stderr, "rg-tag: cannot decode '%s': %s\n", target_u8, zlaf_status_message(rc));
                    return 2;
                }
                sr = dec.info.sample_rate;
                ch = dec.info.channels;
                sw = dec.info.sample_width;
                pcm.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
                zlaf_free_decoded_audio(&dec);
            } else if (ext == ".wav" || ext == ".wave") {
                zlaf::WavPcmData wav;
                int rc = zlaf::read_riff_wav_pcm(target_fs, wav);
                if (rc != ZLAF_OK) {
                    print_error_prefix();
                    std::fprintf(stderr, "rg-tag: cannot read WAV '%s': %s\n", target_u8, zlaf_status_message(rc));
                    return 2;
                }
                sr = wav.sample_rate;
                ch = wav.channels;
                sw = wav.sample_width;
                pcm = std::move(wav.pcm);
            } else {
                zlaf_decoded_audio_t dec{};
                char err[256]{};
                int rc = zlaf_decode_any_audio_file(target_u8, 0, nullptr, &dec, err, sizeof(err));
                if (rc != ZLAF_OK) {
                    print_error_prefix();
                    std::fprintf(stderr, "rg-tag: cannot decode '%s': %s\n",
                                 target_u8, err[0] ? err : zlaf_status_message(rc));
                    return 2;
                }
                sr = dec.info.sample_rate;
                ch = dec.info.channels;
                sw = dec.info.sample_width;
                pcm.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
                zlaf_free_decoded_audio(&dec);
                if (sw == 1) {
                    for (uint8_t &b : pcm) {
                        b = static_cast<uint8_t>(static_cast<int>(static_cast<int8_t>(b)) + 128);
                    }
                }
            }
            zlaf_rg_result_t rg{};
            int rc = zlaf_album_rg_analyze_pcm(pcm.data(), pcm.size(), sr, ch, static_cast<uint16_t>(sw * 8u), &rg);
            if (rc != ZLAF_OK) {
                print_error_prefix();
                std::fprintf(stderr, "rg-tag: ReplayGain analysis failed: %s\n", zlaf_status_message(rc));
                return 2;
            }
            if (is_v5_7zlaf && !dry_run) {
                zlaf_probe_info_t pi{};
                if (zlaf_probe_file(target_u8, 0, &pi) == ZLAF_OK) {
                    zlaf::TagMap tm;
                    if (pi.tags_json && pi.tags_json_len > 0) {
                        zlaf::parse_flat_json_object(std::string_view(pi.tags_json, pi.tags_json_len), tm);
                    }
                    zlaf_free_probe_info(&pi);
                    if (force || !tm.count("replaygain_track_gain")) {
                        char gbuf[32], pbuf[32];
                        std::snprintf(gbuf, sizeof(gbuf), "%+.2f dB", rg.gain_db);
                        std::snprintf(pbuf, sizeof(pbuf), "%.6f", rg.true_peak_linear);
                        tm["replaygain_track_gain"] = gbuf;
                        tm["replaygain_track_peak"] = pbuf;
                        const std::string js = zlaf::serialize_flat_json_object(tm);
                        int urc = zlaf_update_v5_metadata_file(target_u8, target_u8, 1, js.c_str(), nullptr, 0, 0);
                        if (urc != ZLAF_OK) {
                            print_error_prefix();
                            std::fprintf(stderr, "rg-tag: failed updating v5 tags: %s\n", zlaf_status_message(urc));
                            return 2;
                        }
                    }
                }
            }
            if (!g_quiet) {
                std::printf("%sReplayGain 2.0%s  %s\n"
                            "  Track: %+.2f dB (%.2f LUFS), true peak %.6f (%.2f dBTP)\n",
                            success_mark().c_str(),
                            dry_run ? " [dry-run]" : "",
                            target_u8,
                            rg.gain_db, rg.integrated_lufs, rg.true_peak_linear, rg.true_peak_dbtp);
            }
            return 0;
        }

        if (std::filesystem::is_directory(target_fs, ec)) {
            std::vector<std::filesystem::path> files;
            for (const auto &entry : std::filesystem::directory_iterator(target_fs, ec)) {
                if (!entry.is_regular_file()) continue;
                if (is_supported_audio_ext(lower_ext(entry.path()))) {
                    files.push_back(entry.path());
                }
            }
            std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
                return zlaf::path_to_utf8(a.filename()) < zlaf::path_to_utf8(b.filename());
            });
            if (files.empty()) {
                print_error_prefix();
                std::fprintf(stderr, "rg-tag: no supported audio files found in '%s'\n", target_u8);
                return 2;
            }

            /* Separate multi-track v6 album containers from single-track files in the folder */
            struct SingleItem {
                std::filesystem::path path;
                std::string u8;
                bool is_v6_single = false;
                bool is_v5_7zlaf = false;
                zlaf::r128::LoudnessResult tr{};
            };
            std::vector<SingleItem> singles;
            zlaf::r128::Meter pooled_meter;
            bool pooled_init = false;
            bool pooled_compatible = true;
            uint32_t pool_sr = 0;
            uint16_t pool_ch = 0;
            int worst = 0;

            for (const auto &fp : files) {
                const std::string fu8 = zlaf::path_to_utf8(fp);
                if (zlaf_album_is_v6_file(fu8.c_str())) {
                    zlaf_album_probe_t pr{};
                    char perr[256]{};
                    if (zlaf_album_probe_file(fu8.c_str(), &pr, perr, sizeof(perr)) != ZLAF_OK) {
                        print_error_prefix();
                        std::fprintf(stderr, "rg-tag: corrupt v6 file '%s': %s\n", fu8.c_str(), perr);
                        return 2;
                    }
                    const bool multi = (pr.is_album != 0 || pr.track_count > 1);
                    zlaf_album_free_probe(&pr);
                    if (multi) {
                        worst = std::max(worst, tag_one_v6_album(fu8));
                        continue;
                    }
                }

                /* Single-track file in folder */
                SingleItem item;
                item.path = fp;
                item.u8 = fu8;
                item.is_v6_single = zlaf_album_is_v6_file(fu8.c_str()) != 0;
                item.is_v5_7zlaf = (!item.is_v6_single && lower_ext(fp) == ".7zlaf");

                zlaf_decoded_audio_t dec{};
                char derr[256]{};
                int drc = (item.is_v6_single || item.is_v5_7zlaf)
                    ? zlaf_decode_file_to_pcm(fu8.c_str(), 0, nullptr, &dec)
                    : zlaf_decode_any_audio_file(fu8.c_str(), 0, nullptr, &dec, derr, sizeof(derr));
                if (drc != ZLAF_OK) {
                    print_error_prefix();
                    std::fprintf(stderr, "rg-tag: failed decoding '%s': %s\n",
                                 fu8.c_str(), derr[0] ? derr : zlaf_status_message(drc));
                    return 2;
                }
                if (!item.is_v6_single && !item.is_v5_7zlaf && dec.info.sample_width == 1) {
                    for (size_t b = 0; b < dec.pcm_len; ++b) {
                        dec.pcm_data[b] = static_cast<uint8_t>(static_cast<int>(static_cast<int8_t>(dec.pcm_data[b])) + 128);
                    }
                }
                const uint32_t sr = dec.info.sample_rate;
                const uint16_t ch = dec.info.channels;
                const uint16_t bd = static_cast<uint16_t>(dec.info.sample_width * 8u);
                const size_t fb = static_cast<size_t>(ch) * dec.info.sample_width;
                const size_t frames = fb ? (dec.pcm_len / fb) : 0;

                zlaf::r128::Meter tm;
                tm.init(sr, ch);
                tm.feed_pcm(dec.pcm_data, frames, bd);
                item.tr = tm.finalize();

                if (!pooled_init) {
                    pool_sr = sr;
                    pool_ch = ch;
                    pooled_init = pooled_meter.init(sr, ch);
                } else if (sr != pool_sr || ch != pool_ch) {
                    pooled_compatible = false;
                }
                if (pooled_init && pooled_compatible) {
                    pooled_meter.merge_from(tm);
                }
                zlaf_free_decoded_audio(&dec);
                singles.push_back(std::move(item));
            }

            if (!singles.empty()) {
                const bool have_album = (pooled_init && pooled_compatible);
                const auto album_rg = have_album ? pooled_meter.finalize() : zlaf::r128::LoudnessResult{};

                if (!dry_run) {
                    for (const auto &it : singles) {
                        if (it.is_v6_single) {
                            zlaf_album_probe_t pr{};
                            char ebuf[256]{};
                            if (zlaf_album_probe_file(it.u8.c_str(), &pr, ebuf, sizeof(ebuf)) == ZLAF_OK) {
                                zlaf::json::Value root;
                                std::string jerr;
                                if (zlaf::json::parse(std::string_view(pr.manifest_json, pr.manifest_json_len), root, jerr)) {
                                    const bool has_existing = pr.album_meta.has_replaygain_album_db != 0;
                                    if (force || !has_existing) {
                                        if (!root.object_val["album_metadata"].is_object()) {
                                            root.object_val["album_metadata"] = zlaf::json::Value::make_object();
                                        }
                                        if (have_album) {
                                            root.object_val["album_metadata"].object_val["replaygain_album_db"] =
                                                zlaf::json::Value::make_double(album_rg.gain_db);
                                            root.object_val["album_metadata"].object_val["replaygain_album_peak"] =
                                                zlaf::json::Value::make_double(album_rg.true_peak_linear);
                                        }
                                        auto &tarr = root.object_val["tracks"].array_val;
                                        if (!tarr.empty()) {
                                            tarr[0].object_val["replaygain_track_db"] =
                                                zlaf::json::Value::make_double(it.tr.gain_db);
                                            tarr[0].object_val["replaygain_track_peak"] =
                                                zlaf::json::Value::make_double(it.tr.true_peak_linear);
                                        }
                                        const std::string patched = zlaf::json::serialize(root, true);
                                        zlaf_album_edit_options_t eopts{};
                                        eopts.manifest_json_patch = patched.c_str();
                                        zlaf_album_edit_inplace(it.u8.c_str(), &eopts, ebuf, sizeof(ebuf));
                                    }
                                }
                                zlaf_album_free_probe(&pr);
                            }
                        } else if (it.is_v5_7zlaf) {
                            zlaf_probe_info_t pi{};
                            if (zlaf_probe_file(it.u8.c_str(), 0, &pi) == ZLAF_OK) {
                                zlaf::TagMap tm;
                                if (pi.tags_json && pi.tags_json_len > 0) {
                                    zlaf::parse_flat_json_object(std::string_view(pi.tags_json, pi.tags_json_len), tm);
                                }
                                zlaf_free_probe_info(&pi);
                                if (force || !tm.count("replaygain_track_gain")) {
                                    char buf[32];
                                    std::snprintf(buf, sizeof(buf), "%+.2f dB", it.tr.gain_db);
                                    tm["replaygain_track_gain"] = buf;
                                    std::snprintf(buf, sizeof(buf), "%.6f", it.tr.true_peak_linear);
                                    tm["replaygain_track_peak"] = buf;
                                    if (have_album) {
                                        std::snprintf(buf, sizeof(buf), "%+.2f dB", album_rg.gain_db);
                                        tm["replaygain_album_gain"] = buf;
                                        std::snprintf(buf, sizeof(buf), "%.6f", album_rg.true_peak_linear);
                                        tm["replaygain_album_peak"] = buf;
                                    }
                                    const std::string js = zlaf::serialize_flat_json_object(tm);
                                    zlaf_update_v5_metadata_file(it.u8.c_str(), it.u8.c_str(), 1, js.c_str(), nullptr, 0, 0);
                                }
                            }
                        }
                    }
                }

                if (!g_quiet) {
                    std::printf("%sReplayGain 2.0 folder%s  %s (%zu track(s))\n",
                                success_mark().c_str(), dry_run ? " [dry-run]" : "",
                                target_u8, singles.size());
                    if (have_album) {
                        std::printf("  Album: %+.2f dB (%.2f LUFS), true peak %.6f (%.2f dBTP)\n",
                                    album_rg.gain_db, album_rg.integrated_lufs,
                                    album_rg.true_peak_linear, album_rg.true_peak_dbtp);
                    }
                    for (const auto &it : singles) {
                        std::printf("  %s: %+.2f dB (%.2f LUFS), true peak %.6f\n",
                                    zlaf::path_to_utf8(it.path.filename()).c_str(),
                                    it.tr.gain_db, it.tr.integrated_lufs, it.tr.true_peak_linear);
                    }
                }
            }
            return worst;
        }

        print_error_prefix();
        std::fprintf(stderr, "rg-tag: '%s' not found\n", target_u8);
        return 2;
    }

    if (cmd == "edit" && argc >= 3) {
        const char *file_u8 = argv[2];
        AlbumEditSpec spec;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--album" && i + 1 < argc) { spec.has_album = true; spec.album = argv[++i]; }
            else if (a == "--album-artist" && i + 1 < argc) { spec.has_album_artist = true; spec.album_artist = argv[++i]; }
            else if (a == "--date" && i + 1 < argc) { spec.has_date = true; spec.date = argv[++i]; }
            else if (a == "--genre" && i + 1 < argc) { spec.has_genre = true; spec.genre = argv[++i]; }
            else if (a == "--disc" && i + 1 < argc) {
                spec.has_disc = true;
                parse_disc_spec(argv[++i], spec.disc_num, spec.has_disc_total, spec.disc_total);
            } else if (a == "--track-title" && i + 1 < argc) {
                uint32_t idx = 0; std::string v;
                if (parse_track_kv(argv[++i], idx, v)) spec.track_titles[idx] = std::move(v);
            } else if (a == "--track-artist" && i + 1 < argc) {
                uint32_t idx = 0; std::string v;
                if (parse_track_kv(argv[++i], idx, v)) spec.track_artists[idx] = std::move(v);
            } else if (a == "--track-isrc" && i + 1 < argc) {
                uint32_t idx = 0; std::string v;
                if (parse_track_kv(argv[++i], idx, v)) spec.track_isrcs[idx] = std::move(v);
            } else if (a == "--cover" && i + 1 < argc) {
                const char *cpath = argv[++i];
                if (!zlaf::read_file_bytes(zlaf::path_from_utf8(cpath), spec.cover_bytes) || spec.cover_bytes.empty()) {
                    print_error_prefix();
                    std::fprintf(stderr, "edit: failed to read cover image '%s'\n", cpath);
                    return 2;
                }
                spec.has_cover = true;
            } else if (a == "--track-art" && i + 1 < argc) {
                uint32_t idx = 0; std::string apath;
                if (parse_track_kv(argv[++i], idx, apath)) {
                    std::vector<uint8_t> abytes;
                    if (!zlaf::read_file_bytes(zlaf::path_from_utf8(apath.c_str()), abytes) || abytes.empty()) {
                        print_error_prefix();
                        std::fprintf(stderr, "edit: failed to read track artwork '%s'\n", apath.c_str());
                        return 2;
                    }
                    spec.track_arts[idx] = std::move(abytes);
                    spec.remove_track_arts.erase(idx);
                }
            } else if (a == "--remove-track-art" && i + 1 < argc) {
                long long idx = 0;
                if (parse_integer(argv[++i], 0, 999, idx)) {
                    const uint32_t uidx = static_cast<uint32_t>(idx);
                    spec.remove_track_arts.insert(uidx);
                    spec.track_arts.erase(uidx);
                }
            } else if (a == "--remove-all-art") {
                spec.remove_all_art = true;
            }
        }

        int32_t used_tail = 1;
        std::string err_msg;
        int rc = apply_v6_edit_spec(file_u8, spec, used_tail, err_msg);
        if (rc != 0) {
            print_error_prefix();
            std::fprintf(stderr, "edit failed: %s\n", err_msg.c_str());
            return rc;
        }
        if (!g_quiet) {
            std::printf("%sUpdated '%s' in place (%s)\n",
                        success_mark().c_str(),
                        file_u8,
                        used_tail ? "Tier 1 tail manifest rewrite" : "Tier 2 artwork GC compaction");
        }
        return 0;
    }

    if (cmd == "tags-read" && argc >= 3) {
        zlaf_media_tags_t t{};
        int rc = zlaf_read_media_tags(argv[2], &t);
        if (rc != ZLAF_OK) {
            print_error_prefix(); std::fprintf(stderr, "tags-read failed: %s (%d)\n", zlaf_status_message(rc), rc);
            return 2;
        }
        std::printf(
            "Title:   %s\nArtist:  %s\nAlbum:   %s\nYear:    %s\nGenre:   %s\nTrack:   %s\n"
            "Stream:  %u Hz, %u ch, %u-bit, %.2f s\n",
            t.title, t.artist, t.album, t.year, t.genre, t.track_number,
            t.sample_rate, t.channels, t.bits_per_sample, t.duration_sec
        );
        if (t.artwork_len > 0) {
            std::printf("Artwork: %zu bytes", t.artwork_len);
            if (t.artwork_mime[0] && t.artwork_source[0]) {
                std::printf(" (%s, %s)", t.artwork_mime, t.artwork_source);
            } else if (t.artwork_mime[0]) {
                std::printf(" (%s)", t.artwork_mime);
            } else if (t.artwork_source[0]) {
                std::printf(" (%s)", t.artwork_source);
            }
            std::printf("\n");
        } else {
            std::printf("Artwork: none\n");
        }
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
                    print_error_prefix(); std::fprintf(stderr, "Failed to read artwork file.\n");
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
            print_error_prefix(); std::fprintf(stderr, "tags-write failed: %s (%d)\n", zlaf_status_message(rc), rc);
            return 2;
        }
        if (!g_quiet) std::printf("%sUpdated tags in '%s'.\n", success_mark().c_str(), argv[2]);
        return 0;
    }

    if (cmd == "devices") {
        zlaf_audio_device_info_t *devs = nullptr;
        size_t count = 0;
        int rc = zlaf_list_audio_output_devices(&devs, &count);
        if (rc != ZLAF_OK) {
            print_error_prefix(); std::fprintf(stderr, "Audio device enumeration failed: %s (%d)\n", zlaf_status_message(rc), rc);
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
                print_error_prefix(); std::fprintf(stderr, "Decode failed: %s\n", zlaf_status_message(rc));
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
                print_error_prefix(); std::fprintf(stderr, "WAV read failed: %s\n", zlaf_status_message(rc));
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
                print_error_prefix(); std::fprintf(stderr, "Decode failed: %s\n", zlaf_status_message(rc));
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
                print_error_prefix(); std::fprintf(stderr, "WAV read failed: %s\n", zlaf_status_message(rc));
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
            print_error_prefix(); std::fprintf(stderr, "Audio stream open failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        if (excl && !st.active_bitperfect) {
            print_warning("exclusive bit-perfect output was requested but is not active");
        }
        if (!g_quiet) std::printf(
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
                print_error_prefix(); std::fprintf(stderr, "Audio stream write failed: %s\n", zlaf_status_message(wrc));
                zlaf_audio_stream_close(stream);
                if (cfg.exclusive_bitperfect != 0) {
                    zlaf_audio_handback_shared_device(cfg.device_hw_id);
                }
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
        if (cfg.exclusive_bitperfect != 0) {
            zlaf_audio_handback_shared_device(cfg.device_hw_id);
        }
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
            print_error_prefix(); std::fprintf(stderr, "cd-toc failed: %s\n", err[0] ? err : zlaf_status_message(rc));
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
            print_error_prefix(); std::fprintf(stderr, "cd-toc failed: %s\n", err[0] ? err : zlaf_status_message(rc));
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
            print_error_prefix(); std::fprintf(stderr, "Audio track %d not found on disc.\n", trk_num);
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
            print_error_prefix(); std::fprintf(stderr, "cd-rip failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        if (!g_quiet) std::printf(
            "%sRipped Track %02d -> '%s'\n"
            "  Engine:     %s\n"
            "  CRC-32:     %s | PCM SHA-256: %s\n"
            "  Sectors:    %d (reads=%d, retries=%d, C2 stitched=%d, verified=%s)\n"
            "  Disclosure: %s\n",
            success_mark().c_str(), trk_num, out_path, res.engine_label, res.crc32_hex, res.pcm_sha256,
            res.sectors_ripped, res.total_sector_reads, res.retries, res.c2_stitched_sectors,
            res.verified_clean ? "YES" : "NO", res.disclosure
        );
        return 0;
    }

    if (cmd == "hwinfo") {
        char report[8192]{};
        int rc = zlaf_collect_system_info(report, sizeof(report));
        if (rc != ZLAF_OK) {
            print_error_prefix(); std::fprintf(stderr, "hwinfo failed: %s\n", zlaf_status_message(rc));
            return 2;
        }
        std::printf("%s\n", report);
        return 0;
    }

    if (cmd == "verify" && argc >= 3) {
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        const char *profile = "Fast";
        bool json = false, tamper = false, quick = false;
        for (int i = 3; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--json") json = true;
            else if (a == "--tamper") tamper = true;
            else if (a == "--quick") quick = true;
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
            else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
        }
        if (g_verbose) {
            std::fprintf(stderr, "verbose: verify backend=%s profile=%s json=%s tamper=%s quick=%s\n",
                         backend, profile, json ? "yes" : "no", tamper ? "yes" : "no", quick ? "yes" : "no");
        }
        std::vector<std::string> targets;
        const auto root = zlaf::path_from_utf8(argv[2]);
        std::error_code ec;
        if (std::filesystem::is_directory(root, ec)) {
            for (const auto &entry : std::filesystem::directory_iterator(root, ec)) {
                if (!entry.is_regular_file()) continue;
                const std::string e = lower_ext(entry.path());
                if (is_supported_audio_ext(e)) {
                    const auto u8 = entry.path().u8string();
                    targets.emplace_back(reinterpret_cast<const char *>(u8.c_str()), u8.size());
                }
            }
            std::sort(targets.begin(), targets.end());
        } else {
            targets.push_back(argv[2]);
        }
        if (targets.empty()) {
            print_error_prefix(); std::fprintf(stderr, "verify: no audio files found in '%s'\n", argv[2]);
            return 2;
        }
        int worst = 0;
        for (const auto &t : targets) {
            if (zlaf_album_is_v6_file(t.c_str()) || zlaf_v7_is_file(t.c_str())) {
                worst = std::max(worst, verify_v6_container(t, quick, tamper, json));
            } else {
                worst = std::max(worst, verify_one(t, backend, profile, tamper, json));
            }
        }
        return worst;
    }

    if (cmd == "convert" && argc >= 4) {
        const char *in_p = argv[2];
        const char *out_p = argv[3];
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        bool overwrite = false;
        bool single_file = false;
        bool keep_htoa = false;
        std::string opt_album, opt_artist, opt_year;
        std::vector<uint8_t> art;
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "-f" || a == "--overwrite" || a == "--force") overwrite = true;
            else if (a == "--single-file") single_file = true;
            else if (a == "--keep-htoa") keep_htoa = true;
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
            else if (a == "--album" && i + 1 < argc) opt_album = argv[++i];
            else if (a == "--artist" && i + 1 < argc) opt_artist = argv[++i];
            else if (a == "--year" && i + 1 < argc) opt_year = argv[++i];
            else if (a == "--artwork" && i + 1 < argc) {
                if (!zlaf::read_file_bytes(zlaf::path_from_utf8(argv[++i]), art)) {
                    print_error_prefix(); std::fprintf(stderr, "Failed to read artwork file.\n");
                    return 2;
                }
            }
        }
        if (int grc = reject_same_file("convert", in_p, out_p); grc) return grc;
        if (int grc = reject_reserved_device_output("convert", out_p); grc) return grc;
        if (single_file) {
            return pack_single_file_album_cmd(
                "convert", in_p, out_p, backend, overwrite, keep_htoa,
                "", opt_artist, opt_album, opt_year, art
            );
        }
        zlaf_encode_options_t opts{};
        opts.backend = backend;
        opts.classic_profile = "Fast";
        opts.progress_cb = on_progress;
        if (g_verbose) {
            std::fprintf(stderr, "verbose: convert backend=%s overwrite=%s\n",
                         backend, overwrite ? "yes" : "no");
        }
        zlaf_encode_stats_t st{};
        char err[256]{};
        int rc = zlaf_convert_any_audio_to_v5_file(in_p, out_p, overwrite ? 1 : 0, &opts, &st, err, sizeof(err));
        if (rc != ZLAF_OK) {
            print_error_prefix(); std::fprintf(stderr, "convert failed: %s\n", err[0] ? err : zlaf_status_message(rc));
            return 2;
        }
        /* DEF-08: convert shares the single-file decode path for .7zlaf
         * inputs — same no-checksum warning, once per converted file. */
        warn_single_track_no_checksum("convert", single_track_no_checksum_version(in_p));
        if (!g_quiet) std::printf(
            "%sConverted '%s' -> '%s' [%s, %d workers, %.2f%% savings, SHA-256=%s]\n", success_mark().c_str(),
            in_p, out_p, st.backend_label, st.budget.effective_workers, st.savings_pct, st.pcm_sha256
        );
        return 0;
    }

    if (cmd == "benchmark" || cmd == "benchmark-v7") {
        const char *src = nullptr;
        const char *backend = ZLAF_BACKEND_V6_STANDARD;
        const char *profile = "Fast";
        bool bench_v7 = (cmd == "benchmark-v7");
        for (int i = 2; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--v7") bench_v7 = true;
            else if (a == "--source" && i + 1 < argc) src = argv[++i];
            else if (a == "--backend" && i + 1 < argc) backend = argv[++i];
            else if (a == "--profile" && i + 1 < argc) profile = argv[++i];
        }
        if (bench_v7) {
            std::vector<uint8_t> pcm;
            uint16_t ch = 2, sw = 2;
            uint32_t sr = 44100;
            if (src) {
                zlaf::WavPcmData wav;
                int rc = zlaf::read_riff_wav_pcm(zlaf::path_from_utf8(src), wav);
                if (rc != ZLAF_OK) {
                    print_error_prefix();
                    std::fprintf(stderr, "benchmark-v7: failed reading WAV '%s': %s\n", src, zlaf_status_message(rc));
                    return 2;
                }
                ch = wav.channels; sw = wav.sample_width; sr = wav.sample_rate;
                pcm = std::move(wav.pcm);
            } else {
                // 10 s synthetic stereo harmonic signal + periodic transients
                const size_t n_frames = static_cast<size_t>(sr) * 10u;
                pcm.resize(n_frames * 4u);
                for (size_t i = 0; i < n_frames; ++i) {
                    const double t = static_cast<double>(i) / static_cast<double>(sr);
                    const double env = 0.55 + 0.35 * std::sin(2.0 * 3.14159265358979 * 0.5 * t);
                    double l = env * (0.40 * std::sin(2.0 * 3.14159265358979 * 220.0 * t)
                                    + 0.25 * std::sin(2.0 * 3.14159265358979 * 440.0 * t)
                                    + 0.15 * std::sin(2.0 * 3.14159265358979 * 881.5 * t));
                    double r = 0.85 * l + 0.15 * env * std::sin(2.0 * 3.14159265358979 * 330.0 * t);
                    const int16_t il = static_cast<int16_t>(std::clamp(l * 28000.0, -32767.0, 32767.0));
                    const int16_t ir = static_cast<int16_t>(std::clamp(r * 28000.0, -32767.0, 32767.0));
                    std::memcpy(pcm.data() + i * 4u, &il, 2);
                    std::memcpy(pcm.data() + i * 4u + 2u, &ir, 2);
                }
            }
            const size_t n_frames = pcm.size() / (static_cast<size_t>(ch) * sw);
            const double dur_sec = static_cast<double>(n_frames) / static_cast<double>(sr);
            std::printf("7ZLAF V7 Chunk Benchmark | %u Hz, %u-bit, %u ch, %.2f s (%.2f MiB PCM) | SIMD=%s | Profile=%s\n",
                        sr, sw * 8u, ch, dur_sec, static_cast<double>(pcm.size()) / (1024.0 * 1024.0),
                        zlaf_v7_simd_isa(), profile);
            std::printf("  %-24s %11s %9s %9s %9s %8s\n",
                        "Format", "Bytes", "Ratio", "Enc (s)", "Dec (s)", "Chunks");

            // 1. V5 (whole-track Cov-LPC)
            {
                zlaf_encode_options_t eopts{};
                eopts.backend = ZLAF_BACKEND_CLASSIC;
                eopts.classic_profile = profile;
                uint8_t *buf = nullptr; size_t blen = 0; zlaf_encode_stats_t st{};
                double t0 = steady_seconds();
                int rc = zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), ch, sw, sr, &eopts, &buf, &blen, &st);
                double te = steady_seconds() - t0;
                double td = 0.0;
                if (rc == ZLAF_OK && buf) {
                    zlaf_decoded_audio_t dec{};
                    double d0 = steady_seconds();
                    zlaf_decode_to_pcm_buffer(buf, blen, 0, nullptr, &dec);
                    td = steady_seconds() - d0;
                    zlaf_free_decoded_audio(&dec);
                    zlaf_free_buffer(buf);
                }
                std::printf("  %-24s %11zu %8.2f%% %9.3f %9.3f %8u\n",
                            "V5 (whole-track)", blen, 100.0 * static_cast<double>(blen) / pcm.size(), te, td, 1u);
            }

            // 2. V6 ZCK\x06 (LPC-12, 65536 frames/chunk)
            {
                const uint32_t cframes = 65536u;
                const size_t fb = static_cast<size_t>(ch) * sw;
                size_t total_zck = 0;
                uint32_t n_ch = 0;
                std::vector<std::vector<uint8_t>> zchunks;
                double t0 = steady_seconds();
                for (size_t off = 0; off < n_frames; off += cframes) {
                    const uint32_t take = static_cast<uint32_t>(std::min<size_t>(cframes, n_frames - off));
                    zlaf_v6_chunk_encode_params_t p{};
                    p.num_frames = take; p.channels = static_cast<uint8_t>(ch);
                    p.bit_depth = static_cast<uint8_t>(sw * 8u); p.decorr_mode = 0xFF;
                    p.comp_flags = 1; p.sub_mode_hint = 0xFF; p.use_lms = 1; p.compression_level = 6;
                    uint8_t *cb = nullptr; size_t cl = 0;
                    if (zlaf_v6_chunk_encode(pcm.data() + off * fb, take * fb, &p, &cb, &cl) == ZLAF_OK && cb) {
                        total_zck += cl;
                        zchunks.emplace_back(cb, cb + cl);
                        zlaf_free_buffer(cb);
                        ++n_ch;
                    }
                }
                double te = steady_seconds() - t0;
                double d0 = steady_seconds();
                for (const auto &zc : zchunks) {
                    uint8_t *dp = nullptr; size_t dl = 0;
                    zlaf_v6_chunk_decode(zc.data(), zc.size(), nullptr, nullptr, nullptr, &dp, &dl);
                    zlaf_free_buffer(dp);
                }
                double td = steady_seconds() - d0;
                std::printf("  %-24s %11zu %8.2f%% %9.3f %9.3f %8u\n",
                            "V6 ZCK06 (LPC-12)", total_zck, 100.0 * static_cast<double>(total_zck) / pcm.size(), te, td, n_ch);
            }

            // 3. V7 ZCK\x07 (Cov-LPC-36/48/64) at 2 s / 4 s / 8 s
            for (uint32_t cms : {2000u, 4000u, 8000u}) {
                zlaf_v7_encode_options_t vopts{};
                vopts.chunk_duration_ms = cms;
                vopts.profile_name = profile;
                vopts.verify_after_encode = 0;
                uint8_t *buf = nullptr; size_t blen = 0; zlaf_v7_encode_stats_t st{};
                double t0 = steady_seconds();
                int rc = zlaf_v7_encode_pcm_to_buffer(pcm.data(), pcm.size(), ch, sw, sr, &vopts, &buf, &blen, &st);
                double te = steady_seconds() - t0;
                double td = 0.0;
                if (rc == ZLAF_OK && buf) {
                    zlaf_decoded_audio_t dec{};
                    double d0 = steady_seconds();
                    zlaf_v7_decode_buffer_to_pcm(buf, blen, 0, nullptr, &dec);
                    td = steady_seconds() - d0;
                    zlaf_free_decoded_audio(&dec);
                    zlaf_free_buffer(buf);
                }
                char lbl[32];
                std::snprintf(lbl, sizeof(lbl), "V7 ZCK07 (%u s)", cms / 1000u);
                std::printf("  %-24s %11zu %8.2f%% %9.3f %9.3f %8u\n",
                            lbl, blen, 100.0 * static_cast<double>(blen) / pcm.size(), te, td, st.chunk_count);
            }
            return 0;
        }
        if (g_verbose) {
            std::fprintf(stderr, "verbose: benchmark source=%s backend=%s profile=%s\n",
                         src ? src : "(built-in)", backend, profile);
        }
        zlaf_benchmark_result_t res{};
        int rc = zlaf_run_encoder_benchmark(src, backend, profile, 30.0, nullptr, on_progress, nullptr, &res);
        if (rc != ZLAF_OK || !res.passed) {
            print_error_prefix(); std::fprintf(stderr, "benchmark failed: %s\n", res.error_message[0] ? res.error_message : zlaf_status_message(rc));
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
                print_error_prefix(); std::fprintf(stderr, "headless-playback-test: decode failed: %s\n", zlaf_status_message(rc));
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
                print_error_prefix(); std::fprintf(stderr, "headless-playback-test: WAV read failed: %s\n", zlaf_status_message(rc));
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
            print_error_prefix(); std::fprintf(stderr, "headless-playback-test: invalid decoded audio parameters\n");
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
                if (cfg.exclusive_bitperfect != 0) {
                    zlaf_audio_handback_shared_device(cfg.device_hw_id);
                }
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
                print_error_prefix(); std::fprintf(stderr, "headless-playback-test: cannot write JSON to '%s'\n", json_out);
                return 2;
            }
            std::fputs(json, fp);
            std::fclose(fp);
        } else {
            std::fputs(json, stdout);
        }
        if (exit_code == 0 && !g_quiet) {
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

    /* Unreachable: prepare_args rejects unknown commands and bad arguments. */
    return usage_error("unknown command '" + cmd + "'", nullptr);
}

/* ------------------------------------------------------------------ */
/* Interactive DOS-style shell menu ('7zlaf-cli shell', or no args in  */
/* an interactive terminal). Full-screen text UI in the manner of DOS  */
/* Shell / Norton Commander: menu bar, blue double-line window,        */
/* hotkey items, grey F-key status bar. ANSI + termios/Win32 only,     */
/* no external dependencies; every flow reuses dispatch_normalized().  */
/* ------------------------------------------------------------------ */

namespace {

/* Run one normalised command ("command, positionals..., flags..."). */
int run_dispatch(std::vector<std::string> args) {
    static char prog[] = "7zlaf-cli";
    std::vector<char *> argv;
    argv.push_back(prog);
    for (std::string &a : args) argv.push_back(a.data());
    return dispatch_normalized(static_cast<int>(argv.size()), argv.data());
}

int display_width(const std::string &s) {
    int w = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++w; /* count code points, not bytes */
    }
    return w;
}

std::string trunc_to(const std::string &s, int width) {
    if (width <= 0) return "";
    std::string out;
    int w = 0;
    for (size_t i = 0; i < s.size();) {
        size_t len = 1;
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 0xF0) len = 4;
        else if (c >= 0xE0) len = 3;
        else if (c >= 0xC0) len = 2;
        if (i + len > s.size()) len = 1;
        if (w + 1 > width) break;
        out.append(s, i, len);
        i += len;
        ++w;
    }
    return out;
}

std::string pad_to(const std::string &s, int width) {
    std::string out = trunc_to(s, width);
    const int w = display_width(out);
    if (w < width) out.append(static_cast<size_t>(width - w), ' ');
    return out;
}

struct Seg {
    const char *style;
    std::string text;
};

enum class KeyType {
    Char, Enter, Esc, Up, Down, PgUp, PgDn, Home, End,
    F1, F10, Backspace, CtrlC, Resize, Eof, Terminate, Other
};

struct Key {
    KeyType type = KeyType::Other;
    std::string text; /* for Char: the typed bytes (UTF-8) */
};

#ifndef _WIN32
volatile std::sig_atomic_t g_shell_winch = 0;
volatile std::sig_atomic_t g_shell_terminate = 0;
void shell_signal_handler(int sig) {
    if (sig == SIGWINCH) g_shell_winch = 1;
    else g_shell_terminate = sig;
}
#endif

struct ShellUi {
    bool colour = false;
    bool utf8 = false;
    bool ansi = false; /* cursor addressing available (TERM not dumb) */
    int cols = 80;
    int rows = 25;

    /* Palette (empty strings when colour is off). */
    const char *reset = "";
    const char *blue = "";        /* light grey on blue */
    const char *blue_bold = "";   /* bold white on blue */
    const char *blue_yellow = ""; /* bold yellow on blue */
    const char *blue_cyan = "";   /* bold cyan on blue */
    const char *blue_dim = "";    /* dim on blue */
    const char *blue_green = "";
    const char *blue_red = "";
    const char *sel = "";         /* black on cyan selection bar */
    const char *status = "";      /* black on light grey */
    const char *field = "";       /* black on light grey input field */
    const char *err_label = "";   /* white on red */
    const char *warn_label = "";  /* black on yellow */

    const char *tl = "+";
    const char *tr = "+";
    const char *bl = "+";
    const char *br = "+";
    const char *hline = "=";
    const char *vline = "|";
    const char *pointer = ">";
    const char *check = "X";

    void init_style() {
        const Style style = style_for(stdout);
        colour = style.colour;
        utf8 = style.utf8;
        const char *term = std::getenv("TERM");
#ifdef _WIN32
        /* TERM is normally unset on Windows; VT availability decides. */
        ansi = !(term && std::strcmp(term, "dumb") == 0);
        if (ansi && !enable_vt_processing(stdout)) ansi = false;
        if (!ansi) colour = false;
#else
        ansi = term && *term && std::strcmp(term, "dumb") != 0;
#endif
        if (utf8) {
            tl = "â•”"; tr = "â•—"; bl = "â•š"; br = "â•";
            hline = "â•"; vline = "â•‘"; pointer = "â–º"; check = "âˆš";
        }
        if (colour) {
            reset = "\033[0m";
            blue = "\033[37;44m";
            blue_bold = "\033[1;37;44m";
            blue_yellow = "\033[1;33;44m";
            blue_cyan = "\033[1;36;44m";
            blue_dim = "\033[2;37;44m";
            blue_green = "\033[1;32;44m";
            blue_red = "\033[1;31;44m";
            sel = "\033[1;30;46m";
            status = "\033[1;30;47m";
            field = "\033[30;47m";
            err_label = "\033[1;37;41m";
            warn_label = "\033[1;30;43m";
        }
    }

    void refresh_size() {
#ifdef _WIN32
        CONSOLE_SCREEN_BUFFER_INFO info{};
        const HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
        if (handle != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(handle, &info)) {
            cols = info.srWindow.Right - info.srWindow.Left + 1;
            rows = info.srWindow.Bottom - info.srWindow.Top + 1;
        }
#else
        struct winsize ws{};
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
            cols = ws.ws_col;
            rows = ws.ws_row;
        }
#endif
        if (cols < 20) cols = 20;
        if (rows < 8) rows = 8;
    }

    int win_width() const { return cols >= 80 ? 78 : cols; }
    int margin() const { return (cols - win_width()) / 2; }
    /* Content rows inside the window: menu bar, top border, title row,
     * bottom border and status bar take five rows. */
    int content_capacity() const { return std::max(1, rows - 5); }

    /* One full-width line from styled segments, padded with fill_style. */
    std::string line(const std::vector<Seg> &segs, int width, const char *fill_style) const {
        std::string out;
        int used = 0;
        for (const Seg &seg : segs) {
            if (used >= width) break;
            const std::string text = trunc_to(seg.text, width - used);
            out += seg.style;
            out += text;
            used += display_width(text);
        }
        if (used < width) {
            out += fill_style;
            out.append(static_cast<size_t>(width - used), ' ');
        }
        out += reset;
        return out;
    }

    std::string menu_bar() const {
        const std::string version = std::string("v") + zlaf_version_string() + " ";
        const std::string left =
            " 7ZLAF STUDIO PORTABLE   Encode  Album  Decode  Tags  CD  Play  Help";
        const int gap = cols - display_width(left) - display_width(version);
        return line({{blue_bold, trunc_to(left, cols)},
                     {blue, gap > 0 ? std::string(static_cast<size_t>(gap), ' ') : ""},
                     {blue_yellow, version}},
                    cols, blue);
    }

    std::string status_bar(const std::string &text) const {
        return line({{status, " " + text}}, cols, status);
    }

    std::string border_row(bool top) const {
        std::string inner;
        for (int i = 0; i < win_width() - 2; ++i) inner += hline;
        return line({{blue, std::string(static_cast<size_t>(margin()), ' ')},
                     {blue_bold, std::string(top ? tl : bl) + inner + (top ? tr : br)}},
                    cols, blue);
    }

    /* A row inside the window; segments fill the inner width. */
    std::string window_row(const std::vector<Seg> &segs) const {
        const int inner = win_width() - 2;
        std::string out;
        out += blue;
        out.append(static_cast<size_t>(margin()), ' ');
        out += blue_bold;
        out += vline;
        int used = 0;
        for (const Seg &seg : segs) {
            if (used >= inner) break;
            const std::string text = trunc_to(seg.text, inner - used);
            out += seg.style;
            out += text;
            used += display_width(text);
        }
        if (used < inner) {
            out += blue;
            out.append(static_cast<size_t>(inner - used), ' ');
        }
        out += blue_bold;
        out += vline;
        out += blue;
        out.append(static_cast<size_t>(cols - margin() - win_width()), ' ');
        out += reset;
        return out;
    }

    std::string blank_row() const {
        return window_row({});
    }

    /* Assemble a full screen: menu bar, window with title + content rows
     * (padded to fill), status bar pinned to the last row. */
    std::vector<std::string> screen(const std::string &title,
                                    const std::vector<std::string> &content,
                                    const std::string &status_text) const {
        std::vector<std::string> lines;
        lines.push_back(menu_bar());
        lines.push_back(border_row(true));
        lines.push_back(window_row({{blue_yellow, "  " + title}}));
        const int capacity = content_capacity();
        for (int i = 0; i < capacity; ++i) {
            lines.push_back(i < static_cast<int>(content.size()) ? content[static_cast<size_t>(i)]
                                                                 : blank_row());
        }
        lines.push_back(border_row(false));
        lines.push_back(status_bar(status_text));
        return lines;
    }

    void render(const std::vector<std::string> &lines,
                int cursor_row = -1, int cursor_col = -1) const {
        std::string out;
        if (ansi) {
            out += "\033[H";
            for (size_t i = 0; i < lines.size(); ++i) {
                if (i) out += "\r\n";
                out += lines[i];
            }
            if (cursor_row >= 0) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "\033[%d;%dH\033[?25h",
                              cursor_row + 1, cursor_col + 1);
                out += buf;
            } else {
                out += "\033[?25l";
            }
        } else {
            for (const std::string &l : lines) {
                out += l;
                out += "\n";
            }
            out += "\n";
        }
        std::fwrite(out.data(), 1, out.size(), stdout);
        std::fflush(stdout);
    }
};

/* RAII terminal state: raw mode + alternate screen, always restored. */
struct TerminalGuard {
    ShellUi &ui;
    bool active = false;
#ifndef _WIN32
    termios orig{};
    struct sigaction old_winch {};
    struct sigaction old_int {};
    struct sigaction old_term {};
#else
    HANDLE in_handle = INVALID_HANDLE_VALUE;
    DWORD in_mode = 0;
    bool have_in_mode = false;
#endif

    explicit TerminalGuard(ShellUi &ui_) : ui(ui_) { enter(); }
    ~TerminalGuard() { restore(); }
    TerminalGuard(const TerminalGuard &) = delete;
    TerminalGuard &operator=(const TerminalGuard &) = delete;

    void enter() {
#ifndef _WIN32
        if (tcgetattr(STDIN_FILENO, &orig) == 0) {
            termios raw = orig;
            raw.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
            raw.c_oflag &= ~OPOST;
            raw.c_cflag |= CS8;
            raw.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            tcsetattr(STDIN_FILENO, TCSANOW, &raw);
        }
        struct sigaction sa {};
        sa.sa_handler = shell_signal_handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0; /* no SA_RESTART: poll() wakes on resize/terminate */
        sigaction(SIGWINCH, &sa, &old_winch);
        sigaction(SIGINT, &sa, &old_int);
        sigaction(SIGTERM, &sa, &old_term);
        g_shell_winch = 0;
        g_shell_terminate = 0;
#else
        in_handle = GetStdHandle(STD_INPUT_HANDLE);
        if (in_handle != INVALID_HANDLE_VALUE && GetConsoleMode(in_handle, &in_mode)) {
            have_in_mode = true;
            DWORD raw = in_mode & ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT |
                                    ENABLE_PROCESSED_INPUT);
            SetConsoleMode(in_handle, raw);
        }
#endif
        if (ui.ansi) {
            std::fputs("\033[?1049h\033[?25l\033[H\033[2J", stdout);
            std::fflush(stdout);
        }
        active = true;
    }

    void restore() {
        if (!active) return;
        active = false;
        if (ui.ansi) {
            std::fputs("\033[0m\033[?25h\033[?1049l", stdout);
            std::fflush(stdout);
        }
#ifndef _WIN32
        tcsetattr(STDIN_FILENO, TCSANOW, &orig);
        sigaction(SIGWINCH, &old_winch, nullptr);
        sigaction(SIGINT, &old_int, nullptr);
        sigaction(SIGTERM, &old_term, nullptr);
#else
        if (have_in_mode) SetConsoleMode(in_handle, in_mode);
#endif
    }
};

#ifndef _WIN32
/* Read one byte; -1 timeout, -2 EOF, -3 signal flag set. */
int read_byte_timeout(int timeout_ms) {
    pollfd pfd{};
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    const int rc = poll(&pfd, 1, timeout_ms);
    if (rc == 0) return -1;
    if (rc < 0) return -3;
    if (pfd.revents & (POLLHUP | POLLERR)) return -2;
    unsigned char c = 0;
    const ssize_t n = read(STDIN_FILENO, &c, 1);
    if (n == 0) return -2;
    if (n < 0) return -3;
    return c;
}
#endif

Key read_key() {
#ifndef _WIN32
    for (;;) {
        if (g_shell_terminate) return {KeyType::Terminate, ""};
        if (g_shell_winch) {
            g_shell_winch = 0;
            return {KeyType::Resize, ""};
        }
        const int b = read_byte_timeout(100);
        if (b == -1) continue;
        if (b == -2) return {KeyType::Eof, ""};
        if (b == -3) continue; /* signal: loop re-checks the flags */
        if (b == 3) return {KeyType::CtrlC, ""};
        if (b == 4) return {KeyType::Eof, ""};
        if (b == '\r' || b == '\n') return {KeyType::Enter, ""};
        if (b == 127 || b == 8) return {KeyType::Backspace, ""};
        if (b == '\t') return {KeyType::Down, ""};
        if (b == 27) {
            const int b2 = read_byte_timeout(30);
            if (b2 < 0) return {KeyType::Esc, ""};
            if (b2 == '[') {
                std::string seq;
                for (;;) {
                    const int c = read_byte_timeout(30);
                    if (c < 0) break;
                    if (c >= 0x40 && c <= 0x7E) {
                        seq += static_cast<char>(c);
                        break;
                    }
                    seq += static_cast<char>(c);
                    if (seq.size() > 8) break;
                }
                if (seq == "A") return {KeyType::Up, ""};
                if (seq == "B") return {KeyType::Down, ""};
                if (seq == "H" || seq == "1~" || seq == "7~") return {KeyType::Home, ""};
                if (seq == "F" || seq == "4~" || seq == "8~") return {KeyType::End, ""};
                if (seq == "5~") return {KeyType::PgUp, ""};
                if (seq == "6~") return {KeyType::PgDn, ""};
                if (seq == "11~" || seq == "1P" || seq == "P") return {KeyType::F1, ""};
                if (seq == "21~") return {KeyType::F10, ""};
                return {KeyType::Other, ""};
            }
            if (b2 == 'O') {
                const int c = read_byte_timeout(30);
                if (c == 'P') return {KeyType::F1, ""};
                if (c == 'A') return {KeyType::Up, ""};
                if (c == 'B') return {KeyType::Down, ""};
                if (c == 'H') return {KeyType::Home, ""};
                if (c == 'F') return {KeyType::End, ""};
                return {KeyType::Other, ""};
            }
            return {KeyType::Esc, ""};
        }
        if (b >= 0x20) {
            std::string text(1, static_cast<char>(b));
            int extra = 0;
            if (b >= 0xF0) extra = 3;
            else if (b >= 0xE0) extra = 2;
            else if (b >= 0xC0) extra = 1;
            for (int i = 0; i < extra; ++i) {
                const int c = read_byte_timeout(30);
                if (c < 0) break;
                text += static_cast<char>(c);
            }
            return {KeyType::Char, text};
        }
        return {KeyType::Other, ""};
    }
#else
    for (;;) {
        const int b = _getch();
        if (b == 0 || b == 224) {
            const int code = _getch();
            switch (code) {
                case 59: return {KeyType::F1, ""};
                case 68: return {KeyType::F10, ""};
                case 72: return {KeyType::Up, ""};
                case 80: return {KeyType::Down, ""};
                case 73: return {KeyType::PgUp, ""};
                case 81: return {KeyType::PgDn, ""};
                case 71: return {KeyType::Home, ""};
                case 79: return {KeyType::End, ""};
                default: return {KeyType::Other, ""};
            }
        }
        if (b == 3) return {KeyType::CtrlC, ""};
        if (b == 26) return {KeyType::Eof, ""};
        if (b == '\r' || b == '\n') return {KeyType::Enter, ""};
        if (b == 27) return {KeyType::Esc, ""};
        if (b == 8) return {KeyType::Backspace, ""};
        if (b == '\t') return {KeyType::Down, ""};
        if (b >= 0x20) return {KeyType::Char, std::string(1, static_cast<char>(b))};
        return {KeyType::Other, ""};
    }
#endif
}

/* ---- Captured command output for result screens ------------------- */

std::string strip_ansi(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '\033' && i + 1 < s.size() && s[i + 1] == '[') {
            i += 2;
            while (i < s.size() && !(s[i] >= 0x40 && s[i] <= 0x7E)) ++i;
            if (i < s.size()) ++i;
            continue;
        }
        if (s[i] != '\r') out += s[i];
        ++i;
    }
    return out;
}

struct Captured {
    int rc = 0;
    std::vector<std::string> lines;
};

/* Run a command with stdout+stderr captured to a temp file so its output
 * can be shown inside the shell window instead of corrupting the screen.
 * The command bodies are exactly the scriptable CLI's. */
Captured run_captured(const std::vector<std::string> &args) {
    Captured result;
    std::fflush(stdout);
    std::fflush(stderr);
    FILE *tmp = std::tmpfile();
    if (!tmp) {
        result.rc = 2;
        result.lines.push_back("Error: could not create a temporary file for output capture.");
        return result;
    }
#ifdef _WIN32
    const int out_fd = _fileno(stdout);
    const int err_fd = _fileno(stderr);
    const int saved_out = _dup(out_fd);
    const int saved_err = _dup(err_fd);
    _dup2(_fileno(tmp), out_fd);
    _dup2(_fileno(tmp), err_fd);
#else
    const int saved_out = dup(STDOUT_FILENO);
    const int saved_err = dup(STDERR_FILENO);
    dup2(fileno(tmp), STDOUT_FILENO);
    dup2(fileno(tmp), STDERR_FILENO);
#endif
    result.rc = run_dispatch(args);
    std::fflush(stdout);
    std::fflush(stderr);
#ifdef _WIN32
    _dup2(saved_out, out_fd);
    _dup2(saved_err, err_fd);
    _close(saved_out);
    _close(saved_err);
#else
    dup2(saved_out, STDOUT_FILENO);
    dup2(saved_err, STDERR_FILENO);
    close(saved_out);
    close(saved_err);
#endif
    std::fseek(tmp, 0, SEEK_SET);
    std::string text;
    char buf[4096];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), tmp)) > 0) text.append(buf, n);
    std::fclose(tmp);
    text = strip_ansi(text);
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? nl : nl - pos);
        while (!line.empty() && line.back() == ' ') line.pop_back();
        result.lines.push_back(line);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    while (!result.lines.empty() && result.lines.back().empty()) result.lines.pop_back();
    if (result.lines.empty()) {
        result.lines.push_back(result.rc == 0 ? "(no output)" : "(no output; see exit code)");
    }
    return result;
}

/* ---- Screens ------------------------------------------------------- */

enum class ScreenAction { Back, Quit };

const char *kShellStatus = "F1 Help   F10 Quit   Up/Dn Select   Enter Run   Q Quit";

void show_working(ShellUi &ui, const std::string &title, const std::string &what) {
    ui.refresh_size();
    std::vector<std::string> content;
    content.push_back(ui.blank_row());
    content.push_back(ui.window_row({{ui.blue_yellow, "  WORKING..."}, {ui.blue, "  " + what}}));
    ui.render(ui.screen(title, content, kShellStatus));
}

/* Scrollable result/help screen. Any key (except scroll keys) goes back;
 * Ctrl-C and F10 quit the shell. */
ScreenAction show_lines(ShellUi &ui, const std::string &title,
                        const std::vector<std::string> &raw_lines, bool is_error) {
    /* Wrap long output lines to the window instead of clipping them. */
    ui.refresh_size();
    const int wrap_width = std::max(20, ui.win_width() - 6);
    std::vector<std::string> lines;
    for (const std::string &raw : raw_lines) {
        std::string rest = raw;
        while (display_width(rest) > wrap_width) {
            std::string head = trunc_to(rest, wrap_width);
            const size_t space = head.rfind(' ');
            if (space != std::string::npos && space > static_cast<size_t>(wrap_width / 2)) {
                head = head.substr(0, space);
            }
            lines.push_back(head);
            rest = rest.substr(head.size());
            while (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
            rest = "  " + rest;
        }
        lines.push_back(rest);
    }
    int offset = 0;
    for (;;) {
        ui.refresh_size();
        const int capacity = ui.content_capacity();
        const int page = std::max(1, capacity - 2);
        const int max_offset = std::max(0, static_cast<int>(lines.size()) - page);
        offset = std::min(offset, max_offset);
        std::vector<std::string> content;
        content.push_back(ui.blank_row());
        for (int i = 0; i < page; ++i) {
            const int idx = offset + i;
            if (idx < static_cast<int>(lines.size())) {
                const std::string &l = lines[static_cast<size_t>(idx)];
                const char *style = ui.blue;
                if (l.rfind("Error:", 0) == 0) style = ui.blue_red;
                else if (l.rfind("Warning:", 0) == 0) style = ui.blue_yellow;
                content.push_back(ui.window_row({{style, "  " + l}}));
            } else {
                content.push_back(ui.blank_row());
            }
        }
        std::string hint = "Press any key to return to the menu.";
        if (max_offset > 0) {
            hint += "  Up/Dn/PgUp/PgDn scroll (" +
                    std::to_string(offset + 1) + "-" +
                    std::to_string(std::min(offset + page, static_cast<int>(lines.size()))) +
                    " of " + std::to_string(lines.size()) + ").";
        }
        content.push_back(ui.window_row({{ui.blue_dim, "  " + hint}}));
        ui.render(ui.screen(is_error ? title + "  [ERROR]" : title, content, kShellStatus));
        const Key key = read_key();
        switch (key.type) {
            case KeyType::CtrlC:
            case KeyType::F10:
            case KeyType::Eof:
            case KeyType::Terminate:
                return ScreenAction::Quit;
            case KeyType::Resize:
                continue;
            case KeyType::Up:
                offset = std::max(0, offset - 1);
                continue;
            case KeyType::Down:
                if (key.text.empty() && max_offset > 0) {
                    offset = std::min(max_offset, offset + 1);
                    continue;
                }
                return ScreenAction::Back;
            case KeyType::PgUp:
                offset = std::max(0, offset - page);
                continue;
            case KeyType::PgDn:
                offset = std::min(max_offset, offset + page);
                continue;
            case KeyType::Home:
                offset = 0;
                continue;
            case KeyType::End:
                offset = max_offset;
                continue;
            default:
                return ScreenAction::Back;
        }
    }
}

enum class EmptyMode { Cancel, Allow, UseDefault };

struct PromptOutcome {
    enum class Kind { Value, Cancel, Quit } kind = Kind::Cancel;
    std::string value;
};

/* DOS-dialog line prompt inside the window: grey input field, backspace
 * editing, Esc cancels, Ctrl-C quits the shell. */
PromptOutcome prompt_text(ShellUi &ui, const std::string &title,
                          const std::vector<std::string> &context,
                          const std::string &label,
                          const std::string &default_value,
                          EmptyMode empty_mode) {
    std::string input;
    for (;;) {
        ui.refresh_size();
        std::vector<std::string> content;
        content.push_back(ui.blank_row());
        for (const std::string &c : context) {
            content.push_back(ui.window_row({{ui.blue, "  " + c}}));
        }
        content.push_back(ui.blank_row());
        std::string label_text = "  " + label;
        if (!default_value.empty()) label_text += " [" + default_value + "]";
        content.push_back(ui.window_row({{ui.blue_yellow, label_text}}));
        const int field_row = 3 + static_cast<int>(content.size());
        const int field_w = std::max(8, ui.win_width() - 6);
        std::string shown = input;
        if (display_width(shown) > field_w - 2) {
            /* Show the tail of long paths, DOS-style. */
            while (display_width(shown) > field_w - 3 && !shown.empty()) {
                size_t cut = 1;
                while (cut < shown.size() &&
                       (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80) ++cut;
                shown.erase(0, cut);
            }
            shown = "<" + shown;
        }
        content.push_back(ui.window_row(
            {{ui.blue, "  "}, {ui.field, pad_to(" " + shown, field_w)}}));
        content.push_back(ui.blank_row());
        content.push_back(ui.window_row(
            {{ui.blue_dim, "  Enter = confirm    Esc = cancel    (blank = " +
                           std::string(empty_mode == EmptyMode::UseDefault ? "use default"
                                       : empty_mode == EmptyMode::Allow ? "skip"
                                                                        : "cancel") +
                           ")"}}));
        const int cursor_col = ui.margin() + 1 + 2 + 1 + display_width(shown);
        ui.render(ui.screen(title, content, kShellStatus), field_row, cursor_col);
        const Key key = read_key();
        switch (key.type) {
            case KeyType::CtrlC:
            case KeyType::Eof:
            case KeyType::Terminate:
                return {PromptOutcome::Kind::Quit, ""};
            case KeyType::Esc:
            case KeyType::F10:
                return {PromptOutcome::Kind::Cancel, ""};
            case KeyType::Resize:
                continue;
            case KeyType::Backspace:
                while (!input.empty() &&
                       (static_cast<unsigned char>(input.back()) & 0xC0) == 0x80) {
                    input.pop_back();
                }
                if (!input.empty()) input.pop_back();
                continue;
            case KeyType::Enter:
                if (input.empty()) {
                    if (empty_mode == EmptyMode::UseDefault)
                        return {PromptOutcome::Kind::Value, default_value};
                    if (empty_mode == EmptyMode::Allow)
                        return {PromptOutcome::Kind::Value, ""};
                    return {PromptOutcome::Kind::Cancel, ""};
                }
                return {PromptOutcome::Kind::Value, input};
            case KeyType::Char:
                input += key.text;
                continue;
            default:
                continue;
        }
    }
}

enum class ConfirmOutcome { Yes, No, Quit };

ConfirmOutcome prompt_confirm(ShellUi &ui, const std::string &title,
                              const std::string &message) {
    for (;;) {
        ui.refresh_size();
        std::vector<std::string> content;
        content.push_back(ui.blank_row());
        content.push_back(ui.window_row({{ui.warn_label, " Warning: "},
                                         {ui.blue, "  " + message}}));
        content.push_back(ui.blank_row());
        content.push_back(ui.window_row(
            {{ui.blue_yellow, "  Press Y to confirm, N or Esc to cancel (Enter = No)."}}));
        ui.render(ui.screen(title, content, kShellStatus));
        const Key key = read_key();
        if (key.type == KeyType::CtrlC || key.type == KeyType::Eof ||
            key.type == KeyType::Terminate) {
            return ConfirmOutcome::Quit;
        }
        if (key.type == KeyType::Resize) continue;
        if (key.type == KeyType::Char && (key.text == "y" || key.text == "Y")) {
            return ConfirmOutcome::Yes;
        }
        return ConfirmOutcome::No;
    }
}

std::string clean_path_input(std::string s) {
    const size_t first = s.find_first_not_of(" \t");
    const size_t last = s.find_last_not_of(" \t");
    if (first == std::string::npos) return "";
    s = s.substr(first, last - first + 1);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') ||
                          (s.front() == '\'' && s.back() == '\''))) {
        s = s.substr(1, s.size() - 2);
    }
    if (s == "~" || s.rfind("~/", 0) == 0) {
        const char *home = std::getenv("HOME");
#ifdef _WIN32
        if (!home || !*home) home = std::getenv("USERPROFILE");
#endif
        if (home && *home) s = std::string(home) + s.substr(1);
    }
    return s;
}

std::string default_output_path(const std::string &input, const char *ext) {
    std::filesystem::path p = zlaf::path_from_utf8(input.c_str());
    if (p.has_extension()) p.replace_extension(ext);
    else p += ext;
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char *>(u8.c_str()), u8.size());
}

bool path_exists(const std::string &path) {
    std::error_code ec;
    return std::filesystem::exists(zlaf::path_from_utf8(path.c_str()), ec);
}

/* Run a captured command and show its output; returns Back/Quit. */
ScreenAction run_and_show(ShellUi &ui, const std::string &title,
                          const std::string &what,
                          const std::vector<std::string> &args) {
    show_working(ui, title, what);
    const Captured cap = run_captured(args);
    return show_lines(ui, title, cap.lines, cap.rc != 0);
}

/* ---- Menu flows ---------------------------------------------------- */

ScreenAction flow_encode(ShellUi &ui) {
    const auto in = prompt_text(ui, "ENCODE WAV -> .7ZLAF",
                                {"Encode a WAV file to .7ZLAF (lossless, verified)."},
                                "Input WAV file:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    const auto out = prompt_text(ui, "ENCODE WAV -> .7ZLAF",
                                 {"Input:  " + input},
                                 "Output .7ZLAF file:",
                                 default_output_path(input, ".7zlaf"),
                                 EmptyMode::UseDefault);
    if (out.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (out.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string output = clean_path_input(out.value);
    const auto title = prompt_text(ui, "ENCODE WAV -> .7ZLAF",
                                   {"Input:  " + input, "Output: " + output},
                                   "Title tag (optional):", "", EmptyMode::Allow);
    if (title.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (title.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const auto artist = prompt_text(ui, "ENCODE WAV -> .7ZLAF",
                                    {"Input:  " + input, "Output: " + output},
                                    "Artist tag (optional):", "", EmptyMode::Allow);
    if (artist.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (artist.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;

    std::vector<std::string> args = {"encode", input, output};
    if (!title.value.empty()) { args.push_back("--title"); args.push_back(title.value); }
    if (!artist.value.empty()) { args.push_back("--artist"); args.push_back(artist.value); }
    if (path_exists(output)) {
        const ConfirmOutcome confirm = prompt_confirm(
            ui, "ENCODE WAV -> .7ZLAF",
            "'" + output + "' already exists. Overwrite it?");
        if (confirm == ConfirmOutcome::Quit) return ScreenAction::Quit;
        if (confirm == ConfirmOutcome::No) return ScreenAction::Back;
        args.push_back("-f");
    }
    return run_and_show(ui, "ENCODE WAV -> .7ZLAF", "Encoding " + input + " ...", args);
}

ScreenAction flow_decode(ShellUi &ui) {
    const auto in = prompt_text(ui, "DECODE .7ZLAF -> WAV",
                                {"Decode a .7ZLAF file (or v6/v8 Album with CUE / Split)."},
                                "Input .7ZLAF file:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    std::string mode = "wav";
    if (zlaf_album_is_v6_file(input.c_str())) {
        const auto m = prompt_text(ui, "DECODE .7ZLAF v6/v8 ALBUM",
                                   {"Input: " + input,
                                    "Modes: wav = single WAV, cue = WAV + .cue + cover, split = folder of WAVs"},
                                   "Export mode:", "wav", EmptyMode::UseDefault);
        if (m.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
        if (m.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
        mode = to_lower(clean_path_input(m.value));
    }
    const std::string def_out = (mode == "split")
        ? default_output_path(input, "_wav")
        : default_output_path(input, ".wav");
    const auto out = prompt_text(ui, "DECODE .7ZLAF -> WAV",
                                 {"Input:  " + input},
                                 mode == "split" ? "Output directory:" : "Output WAV file:",
                                 def_out,
                                 EmptyMode::UseDefault);
    if (out.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (out.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string output = clean_path_input(out.value);
    std::vector<std::string> args = {"decode", input, output};
    if (mode == "cue") args.push_back("--cue");
    else if (mode == "split") args.push_back("--split");
    if (path_exists(output) && mode != "split") {
        const ConfirmOutcome confirm = prompt_confirm(
            ui, "DECODE .7ZLAF -> WAV",
            "'" + output + "' already exists. Overwrite it?");
        if (confirm == ConfirmOutcome::Quit) return ScreenAction::Quit;
        if (confirm == ConfirmOutcome::No) return ScreenAction::Back;
        args.push_back("-f");
    }
    return run_and_show(ui, "DECODE .7ZLAF -> WAV", "Decoding " + input + " ...", args);
}

ScreenAction flow_encode_album(ShellUi &ui) {
    const auto in = prompt_text(ui, "ENCODE SINGLE-FILE ALBUM (.7ZLAF v8)",
                                {"Pack a folder of audio tracks or a .cue sheet into one .7ZLAF v8 Album."},
                                "Input folder or .cue file:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    const auto out = prompt_text(ui, "ENCODE SINGLE-FILE ALBUM (.7ZLAF v8)",
                                 {"Input:  " + input},
                                 "Output .7ZLAF v8 file:",
                                 default_output_path(input, ".7zlaf"),
                                 EmptyMode::UseDefault);
    if (out.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (out.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string output = clean_path_input(out.value);
    const auto album = prompt_text(ui, "ENCODE SINGLE-FILE ALBUM (.7ZLAF v8)",
                                   {"Input:  " + input, "Output: " + output},
                                   "Album title (optional):", "", EmptyMode::Allow);
    if (album.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (album.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const auto artist = prompt_text(ui, "ENCODE SINGLE-FILE ALBUM (.7ZLAF v8)",
                                    {"Input:  " + input, "Output: " + output},
                                    "Album artist (optional):", "", EmptyMode::Allow);
    if (artist.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (artist.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const auto cover = prompt_text(ui, "ENCODE SINGLE-FILE ALBUM (.7ZLAF v8)",
                                   {"Input:  " + input, "Output: " + output},
                                   "Cover image path (optional):", "", EmptyMode::Allow);
    if (cover.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (cover.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;

    std::vector<std::string> args = {"encode", input, output, "--single-file"};
    if (!album.value.empty()) { args.push_back("--album"); args.push_back(album.value); }
    if (!artist.value.empty()) { args.push_back("--artist"); args.push_back(artist.value); }
    if (!cover.value.empty()) { args.push_back("--artwork"); args.push_back(clean_path_input(cover.value)); }
    if (path_exists(output)) {
        const ConfirmOutcome confirm = prompt_confirm(
            ui, "ENCODE SINGLE-FILE ALBUM (.7ZLAF v8)",
            "'" + output + "' already exists. Overwrite it?");
        if (confirm == ConfirmOutcome::Quit) return ScreenAction::Quit;
        if (confirm == ConfirmOutcome::No) return ScreenAction::Back;
        args.push_back("-f");
    }
    return run_and_show(ui, "ENCODE SINGLE-FILE ALBUM (.7ZLAF v8)", "Packing " + input + " ...", args);
}

ScreenAction flow_pack_album(ShellUi &ui) {
    const auto in = prompt_text(ui, "PACK .7ZLAF FOLDER -> ALBUM",
                                {"Zero-reencode merge of a folder of .7ZLAF tracks with artwork dedup."},
                                "Input folder of .7ZLAF tracks:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    const auto out = prompt_text(ui, "PACK .7ZLAF FOLDER -> ALBUM",
                                 {"Folder: " + input},
                                 "Output .7ZLAF v8 album:",
                                 default_output_path(input, ".7zlaf"),
                                 EmptyMode::UseDefault);
    if (out.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (out.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string output = clean_path_input(out.value);
    const auto album = prompt_text(ui, "PACK .7ZLAF FOLDER -> ALBUM",
                                   {"Folder: " + input, "Output: " + output},
                                   "Album title override (optional):", "", EmptyMode::Allow);
    if (album.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (album.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    std::vector<std::string> args = {"pack", input, output};
    if (!album.value.empty()) { args.push_back("--album"); args.push_back(album.value); }
    if (path_exists(output)) {
        const ConfirmOutcome confirm = prompt_confirm(
            ui, "PACK .7ZLAF FOLDER -> ALBUM",
            "'" + output + "' already exists. Overwrite it?");
        if (confirm == ConfirmOutcome::Quit) return ScreenAction::Quit;
        if (confirm == ConfirmOutcome::No) return ScreenAction::Back;
        args.push_back("-f");
    }
    return run_and_show(ui, "PACK .7ZLAF FOLDER -> ALBUM", "Merging " + input + " ...", args);
}

ScreenAction flow_unpack_album(ShellUi &ui) {
    const auto in = prompt_text(ui, "UNPACK ALBUM -> .7ZLAF TRACKS",
                                {"Zero-reencode split of a .7ZLAF v6/v8 Album into per-track .7ZLAF files."},
                                "Input .7ZLAF v6/v8 album:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    const auto out = prompt_text(ui, "UNPACK ALBUM -> .7ZLAF TRACKS",
                                 {"Album: " + input},
                                 "Output directory:",
                                 default_output_path(input, "_tracks"),
                                 EmptyMode::UseDefault);
    if (out.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (out.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string output = clean_path_input(out.value);
    std::vector<std::string> args = {"unpack", input, output, "-f"};
    return run_and_show(ui, "UNPACK ALBUM -> .7ZLAF TRACKS", "Unpacking " + input + " ...", args);
}

ScreenAction flow_edit_album(ShellUi &ui) {
    const auto in = prompt_text(ui, "EDIT .7ZLAF v6/v8 ALBUM IN PLACE",
                                {"Two-tier in-place metadata & deduplicated cover editor."},
                                "Input .7ZLAF v6/v8 file:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    std::vector<std::string> args = {"edit", input};
    const struct { const char *flag; const char *label; } fields[] = {
        {"--album", "Album title (blank = keep):"},
        {"--album-artist", "Album artist (blank = keep):"},
        {"--date", "Release date (blank = keep):"},
        {"--genre", "Genre (blank = keep):"},
        {"--track-title", "Track title N=Title (blank = skip):"},
        {"--cover", "New cover image path (blank = keep):"},
    };
    for (const auto &field : fields) {
        const auto v = prompt_text(ui, "EDIT .7ZLAF v6/v8 ALBUM IN PLACE",
                                   {"File: " + input},
                                   field.label, "", EmptyMode::Allow);
        if (v.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
        if (v.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
        if (!v.value.empty()) {
            args.push_back(field.flag);
            args.push_back(std::strcmp(field.flag, "--cover") == 0
                               ? clean_path_input(v.value)
                               : v.value);
        }
    }
    if (args.size() == 2) {
        return show_lines(ui, "EDIT .7ZLAF v6/v8 ALBUM IN PLACE",
                          {"Nothing to change: all fields were left blank."}, false);
    }
    return run_and_show(ui, "EDIT .7ZLAF v6/v8 ALBUM IN PLACE", "Editing " + input + " ...", args);
}

ScreenAction flow_rg_tag(ShellUi &ui) {
    const auto in = prompt_text(ui, "REPLAYGAIN 2.0 TAGGER",
                                {"In-place EBU R128 / ReplayGain 2.0 + 4x true-peak analysis."},
                                "File or folder to tag:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    return run_and_show(ui, "REPLAYGAIN 2.0 TAGGER", "Analyzing " + input + " ...",
                        {"rg-tag", input, "--force"});
}

ScreenAction flow_verify(ShellUi &ui) {
    const auto in = prompt_text(ui, "VERIFY FILE",
                                {"Bit-exact round-trip check (PCM -> .7ZLAF -> PCM)."},
                                "File to verify:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    return run_and_show(ui, "VERIFY FILE", "Verifying " + input + " ...",
                        {"verify", input});
}

ScreenAction flow_info(ShellUi &ui) {
    const auto in = prompt_text(ui, "FILE INFO / TAGS",
                                {"Container, stream, encoder and tag details."},
                                "Media file:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    const bool is_7zlaf = lower_ext(zlaf::path_from_utf8(input.c_str())) == ".7zlaf";
    return run_and_show(ui, "FILE INFO / TAGS", "Reading " + input + " ...",
                        {is_7zlaf ? "info" : "tags-read", input});
}

ScreenAction flow_tags_write(ShellUi &ui) {
    const auto in = prompt_text(ui, "WRITE TAGS",
                                {"Update embedded tags in place. Blank fields are kept."},
                                "Media file:", "", EmptyMode::Cancel);
    if (in.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (in.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
    const std::string input = clean_path_input(in.value);
    std::vector<std::string> args = {"tags-write", input};
    const struct { const char *flag; const char *label; } fields[] = {
        {"--title", "Title:"}, {"--artist", "Artist:"},
        {"--album", "Album:"}, {"--year", "Year:"},
    };
    for (const auto &field : fields) {
        const auto value = prompt_text(ui, "WRITE TAGS",
                                       {"File: " + input, "Blank = keep current value."},
                                       field.label, "", EmptyMode::Allow);
        if (value.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
        if (value.kind == PromptOutcome::Kind::Cancel) return ScreenAction::Back;
        if (!value.value.empty()) {
            args.push_back(field.flag);
            args.push_back(value.value);
        }
    }
    if (args.size() == 2) {
        return show_lines(ui, "WRITE TAGS",
                          {"Nothing to change: all fields were left blank."}, false);
    }
    return run_and_show(ui, "WRITE TAGS", "Updating tags in " + input + " ...", args);
}

ScreenAction flow_cd(ShellUi &ui) {
    show_working(ui, "CD DRIVES", "Listing optical drives ...");
    const Captured drives = run_captured({"cd-drives"});
    const ScreenAction action = show_lines(ui, "CD DRIVES", drives.lines, drives.rc != 0);
    if (action == ScreenAction::Quit) return action;
    const auto drive = prompt_text(ui, "CD TABLE OF CONTENTS",
                                   {"Read a disc's track list and identifiers."},
                                   "Drive (blank = back to menu):", "",
                                   EmptyMode::Allow);
    if (drive.kind == PromptOutcome::Kind::Quit) return ScreenAction::Quit;
    if (drive.kind == PromptOutcome::Kind::Cancel || drive.value.empty()) {
        return ScreenAction::Back;
    }
    const std::string name = clean_path_input(drive.value);
    return run_and_show(ui, "CD TABLE OF CONTENTS", "Reading " + name + " ...",
                        {"cd-toc", name});
}

ScreenAction flow_devices_hw(ShellUi &ui) {
    show_working(ui, "DEVICES / HARDWARE", "Collecting device and hardware report ...");
    const Captured devices = run_captured({"devices"});
    const Captured hw = run_captured({"hwinfo"});
    std::vector<std::string> lines = devices.lines;
    lines.push_back("");
    lines.insert(lines.end(), hw.lines.begin(), hw.lines.end());
    return show_lines(ui, "DEVICES / HARDWARE", lines,
                      devices.rc != 0 || hw.rc != 0);
}

ScreenAction flow_help(ShellUi &ui) {
    const std::vector<std::string> lines = {
        "KEYS",
        "  Up/Down or j/k          Move the selection",
        "  E A D P U M R V I T C H Jump to a menu item by hotkey",
        "  Enter                   Run the selected item",
        "  F1                      This help screen",
        "  Esc, Q or F10           Quit the shell",
        "  In prompts: Enter confirms, Esc cancels, blank uses the",
        "  default shown in [brackets] where one is offered.",
        "",
        "MENU ITEMS",
        "  [E] Encode WAV -> .7ZLAF       lossless single-track encode",
        "  [A] Encode Album (.7ZLAF v8)   pack folder or .cue into one file",
        "  [D] Decode .7ZLAF -> WAV       WAV, WAV+CUE, or per-track split",
        "  [P] Pack .7ZLAF folder         zero-reencode merge + cover dedup",
        "  [U] Unpack album (v6/v8)       zero-reencode split to tracks",
        "  [M] Edit album metadata        in-place tags & deduplicated art",
        "  [R] ReplayGain 2.0 tagger      in-place EBU R128 + 4x true peak",
        "  [V] Verify a file              CRC-32 & bit-exact round-trip check",
        "  [I] File info / tags           container, stream, tracks and tags",
        "  [T] Write tags                 title/artist/album/year",
        "  [C] CD drives / TOC            list drives, read a disc",
        "  [H] Devices / hardware         audio outputs + hw report",
        "  [?] Help                       this screen",
        "  [Q] Quit to DOS",
        "",
        "Everything here runs the same commands as the scriptable CLI;",
        "run '7zlaf-cli --help' outside the shell for the full surface",
        "(convert, play, spectrum, benchmark, cd-rip, completion...).",
    };
    return show_lines(ui, "HELP", lines, false);
}

/* ---- Main menu ----------------------------------------------------- */

struct MenuItem {
    char hotkey;
    const char *label;
    const char *description;
    ScreenAction (*flow)(ShellUi &);
};

int run_shell() {
    if (!stream_is_tty(stdin) || !stream_is_tty(stdout)) {
        print_error_prefix();
        std::fprintf(stderr,
                     "'shell' needs an interactive terminal (stdin and stdout); "
                     "run '7zlaf-cli --help' for the scriptable commands.\n");
        return 1;
    }
    /* The shell is interactive by definition: quiet never suppresses its
     * result screens. Verbose diagnostics still apply inside flows. */
    const bool saved_quiet = g_quiet;
    g_quiet = false;

    ShellUi ui;
    ui.init_style();
    int exit_code = 0;
    {
        TerminalGuard guard(ui);
        static const MenuItem items[] = {
            {'E', "Encode WAV -> .7ZLAF",
             "Lossless single-track encode with SHA-256 verification and tags.", flow_encode},
            {'A', "Encode single-file Album (.7ZLAF v8)",
             "Pack an audio folder or .cue sheet into a single .7ZLAF v8 Album.", flow_encode_album},
            {'D', "Decode .7ZLAF -> WAV / CUE / Split",
             "Decode back to WAV, contiguous WAV + .cue, or split track WAVs.", flow_decode},
            {'P', "Pack .7ZLAF folder -> Album",
             "Zero-reencode folder merge with deduplicated cover artwork.", flow_pack_album},
            {'U', "Unpack Album -> .7ZLAF folder",
             "Zero-reencode split of a .7ZLAF v6/v8 Album into standalone tracks.", flow_unpack_album},
            {'M', "Edit .7ZLAF v6/v8 Album metadata / cover",
             "In-place two-tier metadata and deduplicated artwork editor.", flow_edit_album},
            {'R', "ReplayGain 2.0 tagger",
             "In-place EBU R128 loudness & 4x true-peak tagger.", flow_rg_tag},
            {'V', "Verify a file",
             "Container CRC-32 & independent bit-exact round-trip check.", flow_verify},
            {'I', "File info / tags",
             "Container, stream format, track table, encoder and embedded tags.", flow_info},
            {'T', "Write tags",
             "Update title, artist, album and year in place.", flow_tags_write},
            {'C', "CD drives / table of contents",
             "List optical drives and read a disc's track list.", flow_cd},
            {'H', "Devices / hardware report",
             "Audio output endpoints plus the system hardware report.", flow_devices_hw},
            {'?', "Help",
             "Keys and a summary of the menu items.", flow_help},
            {'Q', "Quit to DOS",
             "Leave the shell and return to the command line.", nullptr},
        };
        constexpr int count = static_cast<int>(sizeof(items) / sizeof(items[0]));
        int selected = 0;
        int scroll = 0;
        bool quit = false;
        while (!quit) {
            ui.refresh_size();
            const int capacity = ui.content_capacity();
            const int item_rows = std::max(1, capacity - 4);
            if (selected < scroll) scroll = selected;
            if (selected >= scroll + item_rows) scroll = selected - item_rows + 1;
            scroll = std::min(scroll, std::max(0, count - item_rows));

            std::vector<std::string> content;
            content.push_back(ui.blank_row());
            for (int row = 0; row < item_rows; ++row) {
                const int idx = scroll + row;
                if (idx >= count) {
                    content.push_back(ui.blank_row());
                    continue;
                }
                const MenuItem &item = items[idx];
                const std::string hotkey = std::string("[") + item.hotkey + "]";
                if (idx == selected) {
                    content.push_back(ui.window_row(
                        {{ui.sel, pad_to(std::string("    ") + ui.pointer + " " +
                                             hotkey + "  " + item.label,
                                         ui.win_width() - 2)}}));
                } else {
                    content.push_back(ui.window_row(
                        {{ui.blue, "      "},
                         {ui.blue_yellow, hotkey},
                         {ui.blue, std::string("  ") + item.label}}));
                }
            }
            content.push_back(ui.blank_row());
            content.push_back(ui.window_row(
                {{ui.blue_cyan, std::string("  ") + ui.pointer + " "},
                 {ui.blue, items[selected].description}}));
            std::string hint = ui.utf8
                ? "Select with â†‘/â†“ and Enter, or press the highlighted letter."
                : "Select with Up/Dn and Enter, or press the highlighted letter.";
            if (count > item_rows) {
                hint += "  (" + std::to_string(scroll + 1) + "-" +
                        std::to_string(std::min(scroll + item_rows, count)) +
                        " of " + std::to_string(count) + ")";
            }
            content.push_back(ui.window_row({{ui.blue_dim, "  " + hint}}));
            ui.render(ui.screen("MAIN MENU", content, kShellStatus));

            const Key key = read_key();
            switch (key.type) {
                case KeyType::CtrlC:
                case KeyType::Eof:
                case KeyType::F10:
                    quit = true;
                    break;
                case KeyType::Terminate:
                    quit = true;
#ifndef _WIN32
                    exit_code = 128 + static_cast<int>(g_shell_terminate);
#endif
                    break;
                case KeyType::Resize:
                    break;
                case KeyType::Up:
                    selected = (selected + count - 1) % count;
                    break;
                case KeyType::Down:
                    selected = (selected + 1) % count;
                    break;
                case KeyType::Home:
                    selected = 0;
                    break;
                case KeyType::End:
                    selected = count - 1;
                    break;
                case KeyType::PgUp:
                    selected = std::max(0, selected - item_rows);
                    break;
                case KeyType::PgDn:
                    selected = std::min(count - 1, selected + item_rows);
                    break;
                case KeyType::Esc:
                    quit = true;
                    break;
                case KeyType::F1:
                    if (flow_help(ui) == ScreenAction::Quit) quit = true;
                    break;
                case KeyType::Enter:
                    if (items[selected].flow == nullptr) quit = true;
                    else if (items[selected].flow(ui) == ScreenAction::Quit) quit = true;
                    break;
                case KeyType::Char: {
                    const char c = key.text.size() == 1
                        ? static_cast<char>(std::toupper(
                              static_cast<unsigned char>(key.text[0])))
                        : '\0';
                    if (c == 'J') {
                        selected = (selected + 1) % count;
                        break;
                    }
                    if (c == 'K') {
                        selected = (selected + count - 1) % count;
                        break;
                    }
                    for (int i = 0; i < count; ++i) {
                        if (items[i].hotkey == c) {
                            selected = i;
                            if (items[i].flow == nullptr) quit = true;
                            else if (items[i].flow(ui) == ScreenAction::Quit) quit = true;
                            break;
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        }
        guard.restore();
    }
    g_quiet = saved_quiet;
    return exit_code;
}

} // namespace

#ifdef _WIN32
/* DEF-04: take the command line in as wide UTF-16 (GetCommandLineW) and convert
 * every argument to UTF-8. Narrow main(argc, argv) went through the ANSI code
 * page, mangling non-ASCII paths and tag text (garbled filenames, literal '?'
 * bytes for CJK/emoji). The rest of the CLI already treats paths and tag text
 * as UTF-8 (zlaf::path_from_utf8 et al), so this fixes all of it at the entry. */
std::vector<std::string> win32_command_line_utf8() {
    std::vector<std::string> out;
    int argc_w = 0;
    LPWSTR *raw = CommandLineToArgvW(GetCommandLineW(), &argc_w);
    if (!raw || argc_w <= 0) {
        if (raw) LocalFree(raw);
        return out; /* caller falls back to narrow argv */
    }
    for (int i = 0; i < argc_w; ++i) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, raw[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s;
        if (n > 0) {
            s.resize(static_cast<size_t>(n - 1));
            WideCharToMultiByte(CP_UTF8, 0, raw[i], -1, s.data(), n, nullptr, nullptr);
        }
        out.push_back(std::move(s)); /* out[0] is the program name, as in argv */
    }
    LocalFree(raw);
    return out;
}
#endif

int main(int argc, char **argv) {
    /* Validate and normalise the command line first: unknown commands/flags
     * and invalid values are usage errors, per-command --help is handled,
     * and the result is "command, positionals..., flags..." for dispatch.
     * No arguments in an interactive terminal normalises to "shell". */
    std::vector<std::string> raw_args;
#ifdef _WIN32
    raw_args = win32_command_line_utf8();
    if (!raw_args.empty()) raw_args.erase(raw_args.begin()); /* drop program name, as with argv+1 */
#endif
    if (raw_args.empty()) raw_args.assign(argv + 1, argv + argc);
    PreparedArgs prepared = prepare_args(raw_args);
    if (prepared.handled) {
        return prepared.exit_code;
    }
    if (!prepared.args.empty() && prepared.args[0] == "shell") {
        return run_shell();
    }
    return run_dispatch(std::move(prepared.args));
}
