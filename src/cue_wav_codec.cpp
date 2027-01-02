#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"

#include "flac_reader.hpp"
#include "sha256.hpp"
#include "wav_io.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

inline uint16_t rd_u16_be(const uint8_t *p) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
inline uint32_t rd_u24_le(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16);
}
inline uint32_t rd_u32_be(const uint8_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void copy_cstr(char *dst, size_t cap, std::string_view src) noexcept {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string trim_ws(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && static_cast<unsigned char>(sv[b]) <= 0x20u) ++b;
    size_t e = sv.size();
    while (e > b && static_cast<unsigned char>(sv[e - 1]) <= 0x20u) --e;
    return std::string(sv.substr(b, e - b));
}

std::string unquote(std::string_view sv) {
    std::string t = trim_ws(sv);
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') {
        return t.substr(1, t.size() - 2);
    }
    return t;
}

std::string to_upper_ascii(std::string_view sv) {
    std::string out(sv);
    for (char &c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out(sv);
    for (char &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool parse_cue_timestamp_frames(std::string_view ts, uint32_t sample_rate, uint64_t &out_samples) {
    // MM:SS:FF where FF is 0..74 (75 CD frames per second). Strict form
    // required (DEF-09): lenient sscanf prefix matching used to accept
    // 'abc', '-01:00:00' and '99:99:99' by parsing them as 0.
    const std::string s = trim_ws(ts);
    if (s.size() != 8 || s[2] != ':' || s[5] != ':') return false;
    int mm = 0, ss = 0, ff = 0;
    for (int k = 0; k < 8; ++k) {
        if (k == 2 || k == 5) continue; /* colons, already position-checked */
        const char c = s[static_cast<size_t>(k)];
        if (c < '0' || c > '9') return false;
        const int d = c - '0';
        switch (k) {
            case 0: mm = d; break;
            case 1: mm = mm * 10 + d; break;
            case 3: ss = d; break;
            case 4: ss = ss * 10 + d; break;
            case 6: ff = d; break;
            case 7: ff = ff * 10 + d; break;
            default: break;
        }
    }
    if (mm > 99 || ss >= 60 || ff >= 75) return false;
    const uint64_t cd_frames = static_cast<uint64_t>(mm) * 60ULL * 75ULL +
                               static_cast<uint64_t>(ss) * 75ULL +
                               static_cast<uint64_t>(ff);
    if (sample_rate == 44100) {
        out_samples = cd_frames * 588ULL; // Exact Red Book frame = 588 samples
    } else {
        out_samples = (cd_frames * static_cast<uint64_t>(sample_rate) + 37ULL) / 75ULL;
    }
    return true;
}

struct CueTrackTemp {
    uint32_t index = 0;
    std::string title;
    std::string performer;
    std::string isrc;
    bool has_idx00 = false;
    uint64_t idx00_samples = 0;
    bool has_idx01 = false;
    uint64_t idx01_samples = 0;
    uint64_t pregap_cmd_samples = 0;
};

} // namespace

namespace zlaf {

/* Bounded PCM slice source helper for zero-copy CUE slicing over WAV/RF64/FLAC */
struct BoundedPcmSliceSource {
    std::filesystem::path audio_path;
    uint64_t start_frame = 0;
    uint64_t frame_count = 0;

    int read_slice(WavPcmData &out, volatile int *cancel_flag = nullptr) const {
        const std::string ext = to_lower_ascii(path_to_utf8(audio_path.extension()));
        if (ext == ".flac") {
            flac::FlacDecoded fd;
            int rc = flac::decode_file(audio_path, start_frame, frame_count, fd, cancel_flag, nullptr);
            if (rc != ZLAF_OK) return rc;
            out.channels = fd.info.channels;
            out.sample_rate = fd.info.sample_rate;
            out.sample_width = fd.sample_width;
            const size_t fb = static_cast<size_t>(out.channels) * out.sample_width;
            out.num_frames = (fb > 0) ? (fd.pcm.size() / fb) : 0;
            // Convert 8-bit signed back to unsigned [0..255] WAV/V6 convention if needed
            if (out.sample_width == 1) {
                for (uint8_t &b : fd.pcm) {
                    b = static_cast<uint8_t>(static_cast<int>(static_cast<int8_t>(b)) + 128);
                }
            }
            out.pcm = std::move(fd.pcm);
            return ZLAF_OK;
        }
        return read_riff_wav_pcm_slice(audio_path, start_frame, frame_count, out);
    }
};

} // namespace zlaf

extern "C" {

ZLAF_API int zlaf_sniff_image_info(
    const uint8_t *data,
    size_t len,
    char *mime_out,
    size_t mime_cap,
    uint32_t *out_width,
    uint32_t *out_height
) {
    if (out_width) *out_width = 0;
    if (out_height) *out_height = 0;
    if (mime_out && mime_cap > 0) mime_out[0] = '\0';
    if (!data || len < 12) return ZLAF_ERR_INVALID_ARG;

    // PNG: 8-byte signature + IHDR chunk (width @ 16, height @ 20 BE)
    if (len >= 24 && std::memcmp(data, "\x89PNG\r\n\x1A\n", 8) == 0 && std::memcmp(data + 12, "IHDR", 4) == 0) {
        copy_cstr(mime_out, mime_cap, "image/png");
        if (out_width) *out_width = rd_u32_be(data + 16);
        if (out_height) *out_height = rd_u32_be(data + 20);
        return ZLAF_OK;
    }

    // JPEG: SOI (FF D8 FF), scan SOF0..SOF3/SOF5..SOF7/SOF9..SOF11/SOF13..SOF15
    if (len >= 4 && data[0] == 0xFFu && data[1] == 0xD8u && data[2] == 0xFFu) {
        copy_cstr(mime_out, mime_cap, "image/jpeg");
        size_t pos = 2;
        while (pos + 4 <= len) {
            if (data[pos] != 0xFFu) break;
            while (pos < len && data[pos] == 0xFFu) ++pos;
            if (pos >= len) break;
            const uint8_t marker = data[pos++];
            if (marker == 0xD9u || marker == 0xDAu) break; // EOI / SOS
            if (marker == 0x01u || (marker >= 0xD0u && marker <= 0xD7u)) continue;
            if (pos + 2 > len) break;
            const uint16_t seg_len = rd_u16_be(data + pos);
            if (seg_len < 2 || pos + seg_len > len) break;
            const bool is_sof = (marker >= 0xC0u && marker <= 0xCFu) &&
                                marker != 0xC4u && marker != 0xC8u && marker != 0xCCu;
            if (is_sof && seg_len >= 7) {
                if (out_height) *out_height = rd_u16_be(data + pos + 3);
                if (out_width) *out_width = rd_u16_be(data + pos + 5);
                break;
            }
            pos += seg_len;
        }
        return ZLAF_OK;
    }

    // WebP: RIFF....WEBP (VP8X / VP8 / VP8L)
    if (len >= 30 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0) {
        copy_cstr(mime_out, mime_cap, "image/webp");
        if (std::memcmp(data + 12, "VP8X", 4) == 0 && len >= 30) {
            if (out_width) *out_width = rd_u24_le(data + 24) + 1;
            if (out_height) *out_height = rd_u24_le(data + 27) + 1;
        } else if (std::memcmp(data + 12, "VP8L", 4) == 0 && len >= 25) {
            uint32_t bits = static_cast<uint32_t>(data[21]) |
                            (static_cast<uint32_t>(data[22]) << 8) |
                            (static_cast<uint32_t>(data[23]) << 16) |
                            (static_cast<uint32_t>(data[24]) << 24);
            if (out_width) *out_width = (bits & 0x3FFFu) + 1;
            if (out_height) *out_height = ((bits >> 14) & 0x3FFFu) + 1;
        } else if (std::memcmp(data + 12, "VP8 ", 4) == 0 && len >= 30) {
            uint16_t w = static_cast<uint16_t>(data[26]) | (static_cast<uint16_t>(data[27]) << 8);
            uint16_t h = static_cast<uint16_t>(data[28]) | (static_cast<uint16_t>(data[29]) << 8);
            if (out_width) *out_width = w & 0x3FFFu;
            if (out_height) *out_height = h & 0x3FFFu;
        }
        return ZLAF_OK;
    }

    copy_cstr(mime_out, mime_cap, "application/octet-stream");
    return ZLAF_ERR_UNSUPPORTED;
}

ZLAF_API int zlaf_flac_decode_file_to_pcm(
    const char *utf8_path,
    uint64_t start_frame,
    uint64_t frame_count,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !out_decoded) {
        copy_cstr(err_out, err_cap, "Invalid FLAC decode arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }
    std::memset(out_decoded, 0, sizeof(*out_decoded));
    zlaf::flac::FlacDecoded fd;
    std::string err;
    int rc = zlaf::flac::decode_file(zlaf::path_from_utf8(utf8_path), start_frame, frame_count, fd, cancel_flag, &err);
    if (rc != ZLAF_OK) {
        copy_cstr(err_out, err_cap, err);
        return rc;
    }
    const size_t fb = static_cast<size_t>(fd.info.channels) * fd.sample_width;
    const uint64_t frames = (fb > 0) ? (fd.pcm.size() / fb) : 0;

    uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, fd.pcm.size())));
    if (!buf) return ZLAF_ERR_OOM;
    if (!fd.pcm.empty()) std::memcpy(buf, fd.pcm.data(), fd.pcm.size());

    out_decoded->pcm_data = buf;
    out_decoded->pcm_len = fd.pcm.size();
    out_decoded->info.channels = fd.info.channels;
    out_decoded->info.sample_width = fd.sample_width;
    out_decoded->info.sample_rate = fd.info.sample_rate;
    out_decoded->info.num_frames = frames;
    out_decoded->info.duration_sec = (fd.info.sample_rate > 0)
        ? (static_cast<double>(frames) / static_cast<double>(fd.info.sample_rate))
        : 0.0;
    {
        char mbuf[64];
        std::snprintf(mbuf, sizeof(mbuf), "FLAC RFC 9639 (%u-bit)", static_cast<unsigned>(fd.info.bits_per_sample));
        copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label), mbuf);
    }
    zlaf::TagMap tm;
    if (!fd.title.empty()) tm["title"] = fd.title;
    if (!fd.artist.empty()) tm["artist"] = fd.artist;
    if (!fd.album.empty()) tm["album"] = fd.album;
    if (!fd.album_artist.empty()) tm["albumartist"] = fd.album_artist;
    if (!fd.date.empty()) tm["date"] = fd.date;
    if (!fd.genre.empty()) tm["genre"] = fd.genre;
    if (!fd.track_number.empty()) tm["tracknumber"] = fd.track_number;
    if (!fd.isrc.empty()) tm["isrc"] = fd.isrc;
    if (!tm.empty()) {
        std::string js = zlaf::serialize_flat_json_object(tm);
        out_decoded->info.tags_json = static_cast<char *>(std::malloc(js.size() + 1));
        if (out_decoded->info.tags_json) {
            std::memcpy(out_decoded->info.tags_json, js.data(), js.size() + 1);
            out_decoded->info.tags_json_len = js.size();
        }
    }
    if (!fd.artwork_bytes.empty()) {
        out_decoded->info.artwork_data = static_cast<uint8_t *>(std::malloc(fd.artwork_bytes.size()));
        if (out_decoded->info.artwork_data) {
            std::memcpy(out_decoded->info.artwork_data, fd.artwork_bytes.data(), fd.artwork_bytes.size());
            out_decoded->info.artwork_len = fd.artwork_bytes.size();
            copy_cstr(out_decoded->info.artwork_mime, sizeof(out_decoded->info.artwork_mime), fd.artwork_mime);
            copy_cstr(out_decoded->info.artwork_source, sizeof(out_decoded->info.artwork_source), "Embedded FLAC PICTURE");
        }
    }
    std::string sha = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
    copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), sha);
    return ZLAF_OK;
}

ZLAF_API int zlaf_cue_parse_file(
    const char *utf8_cue_path,
    int keep_htoa,
    zlaf_cue_sheet_t *out_sheet,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_cue_path || !out_sheet) {
        copy_cstr(err_out, err_cap, "Invalid CUE parse arguments.");
        return ZLAF_ERR_INVALID_ARG;
    }
    std::memset(out_sheet, 0, sizeof(*out_sheet));
    const std::filesystem::path cue_path = zlaf::path_from_utf8(utf8_cue_path);
    std::ifstream f(cue_path, std::ios::binary);
    if (!f) {
        copy_cstr(err_out, err_cap, "Failed to open CUE sheet file.");
        return ZLAF_ERR_IO;
    }
    std::ostringstream oss;
    oss << f.rdbuf();
    std::string content = oss.str();
    // Strip UTF-8 BOM if present
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEFu &&
        static_cast<unsigned char>(content[1]) == 0xBBu &&
        static_cast<unsigned char>(content[2]) == 0xBFu) {
        content.erase(0, 3);
    }
    // DEF-13(b): CUE sheets are text; NUL bytes are never legitimate.
    if (content.find('\0') != std::string::npos) {
        copy_cstr(err_out, err_cap, "CUE sheet contains NUL bytes.");
        return ZLAF_ERR_CORRUPT;
    }

    // Pass 1: extract metadata & referenced FILE name
    std::string ref_file;
    std::string album_title, album_perf, album_date, album_genre;
    uint32_t disc_num = 0, disc_tot = 0;
    std::vector<std::string> lines;
    {
        std::istringstream ls(content);
        std::string line;
        while (std::getline(ls, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(trim_ws(line));
        }
    }
    for (const auto &ln : lines) {
        if (ln.empty()) continue;
        size_t sp = ln.find(' ');
        std::string cmd = to_upper_ascii((sp == std::string::npos) ? ln : ln.substr(0, sp));
        std::string rest = (sp == std::string::npos) ? "" : trim_ws(ln.substr(sp + 1));
        if (cmd == "FILE") {
            if (rest.front() == '"') {
                size_t q2 = rest.find('"', 1);
                if (q2 != std::string::npos) ref_file = rest.substr(1, q2 - 1);
            } else {
                size_t s2 = rest.find(' ');
                ref_file = (s2 == std::string::npos) ? rest : rest.substr(0, s2);
            }
            break;
        }
    }

    if (ref_file.empty()) {
        copy_cstr(err_out, err_cap, "CUE sheet contains no FILE directive.");
        return ZLAF_ERR_CORRUPT;
    }

    // Resolve audio path with .wav <-> .flac stem fallback
    std::filesystem::path cue_dir = cue_path.parent_path();
    std::filesystem::path audio_path = cue_dir / zlaf::path_from_utf8(ref_file.c_str());
    std::error_code ec;
    if (!std::filesystem::is_regular_file(audio_path, ec)) {
        std::filesystem::path stem = audio_path;
        stem.replace_extension(".flac");
        if (std::filesystem::is_regular_file(stem, ec)) {
            audio_path = stem;
        } else {
            stem.replace_extension(".wav");
            if (std::filesystem::is_regular_file(stem, ec)) {
                audio_path = stem;
            }
        }
    }

    uint32_t sample_rate = 44100;
    uint16_t channels = 2;
    uint16_t bit_depth = 16;
    uint64_t total_samples = 0;

    if (std::filesystem::is_regular_file(audio_path, ec)) {
        const std::string ext = to_lower_ascii(zlaf::path_to_utf8(audio_path.extension()));
        if (ext == ".flac") {
            zlaf::flac::FlacStreamInfo fi{};
            if (zlaf::flac::probe_file(audio_path, fi) == ZLAF_OK) {
                sample_rate = fi.sample_rate;
                channels = fi.channels;
                bit_depth = fi.bits_per_sample;
                total_samples = fi.total_samples;
            }
        } else {
            zlaf::WavPcmData wi{};
            if (zlaf::probe_riff_wav_pcm(audio_path, wi) == ZLAF_OK) {
                sample_rate = wi.sample_rate;
                channels = wi.channels;
                bit_depth = static_cast<uint16_t>(wi.sample_width * 8);
                total_samples = wi.num_frames;
            }
        }
    }

    // Pass 2: parse album metadata and tracks
    std::vector<CueTrackTemp> tracks;
    int cur = -1;
    for (const auto &ln : lines) {
        if (ln.empty()) continue;
        size_t sp = ln.find(' ');
        std::string cmd = to_upper_ascii((sp == std::string::npos) ? ln : ln.substr(0, sp));
        std::string rest = (sp == std::string::npos) ? "" : trim_ws(ln.substr(sp + 1));

        if (cmd == "REM") {
            size_t sp2 = rest.find(' ');
            std::string rk = to_upper_ascii((sp2 == std::string::npos) ? rest : rest.substr(0, sp2));
            std::string rv = (sp2 == std::string::npos) ? "" : unquote(rest.substr(sp2 + 1));
            if (rk == "DATE") album_date = rv;
            else if (rk == "GENRE") album_genre = rv;
            else if (rk == "DISCNUMBER") disc_num = static_cast<uint32_t>(std::strtoul(rv.c_str(), nullptr, 10));
            else if (rk == "TOTALDISCS" || rk == "DISCTOTAL") disc_tot = static_cast<uint32_t>(std::strtoul(rv.c_str(), nullptr, 10));
        } else if (cmd == "TITLE") {
            std::string v = unquote(rest);
            if (cur < 0) album_title = v;
            else tracks[cur].title = v;
        } else if (cmd == "PERFORMER") {
            std::string v = unquote(rest);
            if (cur < 0) album_perf = v;
            else tracks[cur].performer = v;
        } else if (cmd == "ISRC" && cur >= 0) {
            tracks[cur].isrc = unquote(rest);
        } else if (cmd == "TRACK") {
            int tnum = 0;
            char ttype[32]{};
            if (std::sscanf(rest.c_str(), "%d %31s", &tnum, ttype) < 1) {
                copy_cstr(err_out, err_cap, "CUE sheet contains a malformed TRACK line.");
                return ZLAF_ERR_CORRUPT;
            }
            /* DEF-13(b): TRACK numbers are 01..99 and unique. */
            if (tnum < 1 || tnum > 99) {
                copy_cstr(err_out, err_cap, "CUE TRACK number out of range (01..99).");
                return ZLAF_ERR_CORRUPT;
            }
            for (const auto &pt : tracks) {
                if (pt.index == static_cast<uint32_t>(tnum)) {
                    copy_cstr(err_out, err_cap, "CUE sheet contains duplicate TRACK numbers.");
                    return ZLAF_ERR_CORRUPT;
                }
            }
            {
                CueTrackTemp t;
                t.index = static_cast<uint32_t>(tnum);
                tracks.push_back(std::move(t));
                cur = static_cast<int>(tracks.size()) - 1;
            }
        } else if (cmd == "PREGAP") {
            uint64_t pg = 0;
            if (cur < 0 || !parse_cue_timestamp_frames(rest, sample_rate, pg)) {
                copy_cstr(err_out, err_cap, "CUE sheet contains a malformed PREGAP line.");
                return ZLAF_ERR_CORRUPT;
            }
            tracks[static_cast<size_t>(cur)].pregap_cmd_samples = pg;
        } else if (cmd == "INDEX" && cur >= 0) {
            int idx_num = -1;
            char ts[32]{};
            if (std::sscanf(rest.c_str(), "%d %31s", &idx_num, ts) != 2 ||
                (idx_num != 0 && idx_num != 1)) {
                copy_cstr(err_out, err_cap, "CUE sheet contains a malformed INDEX line.");
                return ZLAF_ERR_CORRUPT;
            }
            /* DEF-09: an unparseable INDEX timestamp is a corrupt sheet, not
             * a silent zero (which used to duplicate the previous track). */
            uint64_t samp = 0;
            if (!parse_cue_timestamp_frames(ts, sample_rate, samp)) {
                char msg[160];
                std::snprintf(msg, sizeof(msg),
                              "CUE sheet contains a malformed INDEX 0%d timestamp ('%s').",
                              idx_num, ts);
                copy_cstr(err_out, err_cap, msg);
                return ZLAF_ERR_CORRUPT;
            }
            if (idx_num == 0) {
                tracks[static_cast<size_t>(cur)].has_idx00 = true;
                tracks[static_cast<size_t>(cur)].idx00_samples = samp;
            } else {
                tracks[static_cast<size_t>(cur)].has_idx01 = true;
                tracks[static_cast<size_t>(cur)].idx01_samples = samp;
            }
        } else if (cmd == "INDEX") {
            /* DEF-13(b): INDEX before the first TRACK. */
            copy_cstr(err_out, err_cap, "CUE sheet contains an INDEX before the first TRACK.");
            return ZLAF_ERR_CORRUPT;
        }
    }

    if (tracks.empty()) {
        copy_cstr(err_out, err_cap, "CUE sheet contains no TRACK entries.");
        return ZLAF_ERR_CORRUPT;
    }
    /* DEF-13(b): every TRACK must carry an INDEX 01. */
    for (const auto &t : tracks) {
        if (!t.has_idx01) {
            char msg[128];
            std::snprintf(msg, sizeof(msg),
                          "CUE TRACK %u has no INDEX 01 entry.", t.index);
            copy_cstr(err_out, err_cap, msg);
            return ZLAF_ERR_CORRUPT;
        }
    }

    std::vector<zlaf_album_track_info_t> out_tracks;
    // Optional HTOA (Track 1 INDEX 00 -> INDEX 01)
    if (keep_htoa && tracks[0].has_idx00 && tracks[0].has_idx01 && tracks[0].idx01_samples > tracks[0].idx00_samples) {
        zlaf_album_track_info_t htoa{};
        htoa.index = 0;
        copy_cstr(htoa.title, sizeof(htoa.title), "HTOA (Hidden Track)");
        copy_cstr(htoa.artist, sizeof(htoa.artist), album_perf);
        htoa.start_sample = tracks[0].idx00_samples;
        htoa.end_sample = tracks[0].idx01_samples;
        htoa.pregap_samples = 0;
        out_tracks.push_back(htoa);
    }

    for (size_t i = 0; i < tracks.size(); ++i) {
        const auto &t = tracks[i];
        zlaf_album_track_info_t info{};
        info.index = t.index;
        copy_cstr(info.title, sizeof(info.title), t.title);
        copy_cstr(info.artist, sizeof(info.artist), t.performer.empty() ? album_perf : t.performer);
        copy_cstr(info.isrc, sizeof(info.isrc), t.isrc);
        info.start_sample = t.has_idx01 ? t.idx01_samples : (t.has_idx00 ? t.idx00_samples : 0);
        if (t.has_idx00 && t.has_idx01 && t.idx01_samples >= t.idx00_samples) {
            info.pregap_samples = t.idx01_samples - t.idx00_samples;
        } else {
            info.pregap_samples = t.pregap_cmd_samples;
        }
        if (i + 1 < tracks.size()) {
            const auto &nxt = tracks[i + 1];
            uint64_t next_start = nxt.has_idx00 ? nxt.idx00_samples : nxt.idx01_samples;
            if (next_start < info.start_sample) next_start = nxt.idx01_samples;
            info.end_sample = std::max(info.start_sample, next_start);
        } else {
            info.end_sample = (total_samples > info.start_sample) ? total_samples : info.start_sample;
        }
        out_tracks.push_back(info);
    }

    out_sheet->track_count = static_cast<uint32_t>(out_tracks.size());
    out_sheet->sample_rate = sample_rate;
    out_sheet->channels = channels;
    out_sheet->bit_depth = bit_depth;
    copy_cstr(out_sheet->audio_file_utf8, sizeof(out_sheet->audio_file_utf8), zlaf::path_to_utf8(audio_path));
    copy_cstr(out_sheet->album, sizeof(out_sheet->album), album_title);
    copy_cstr(out_sheet->performer, sizeof(out_sheet->performer), album_perf);
    copy_cstr(out_sheet->date, sizeof(out_sheet->date), album_date);
    copy_cstr(out_sheet->genre, sizeof(out_sheet->genre), album_genre);
    out_sheet->disc_number = disc_num;
    out_sheet->disc_total = disc_tot;

    out_sheet->tracks = static_cast<zlaf_album_track_info_t *>(
        std::malloc(out_tracks.size() * sizeof(zlaf_album_track_info_t)));
    if (!out_sheet->tracks) return ZLAF_ERR_OOM;
    std::memcpy(out_sheet->tracks, out_tracks.data(), out_tracks.size() * sizeof(zlaf_album_track_info_t));
    return ZLAF_OK;
}

ZLAF_API void zlaf_album_free_cue(zlaf_cue_sheet_t *sheet) {
    if (!sheet) return;
    std::free(sheet->tracks);
    std::memset(sheet, 0, sizeof(*sheet));
}

} // extern "C"
