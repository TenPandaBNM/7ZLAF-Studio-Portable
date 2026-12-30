#include "ogg_reader.hpp"

#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

#ifdef ZLAF_HAS_LIBOPUS
#include <opus_multistream.h>
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

/* stb_vorbis declarations (implementation compiled in src/stb_vorbis.c with STB_VORBIS_NO_PUSHDATA_API). */
extern "C" {
struct stb_vorbis;
typedef struct {
    unsigned int sample_rate;
    int channels;
    unsigned int setup_memory_required;
    unsigned int setup_temp_memory_required;
    unsigned int temp_memory_required;
    int max_frame_size;
} stb_vorbis_info;

typedef struct {
    const unsigned char *alloc_buffer;
    int alloc_buffer_length_in_bytes;
} stb_vorbis_alloc;

stb_vorbis *stb_vorbis_open_file(FILE *f, int close_handle_on_close, int *error, const stb_vorbis_alloc *alloc_buffer);
void stb_vorbis_close(stb_vorbis *f);
stb_vorbis_info stb_vorbis_get_info(stb_vorbis *f);
unsigned int stb_vorbis_stream_length_in_samples(stb_vorbis *f);
int stb_vorbis_get_samples_short_interleaved(stb_vorbis *f, int channels, short *buffer, int num_shorts);
int stb_vorbis_get_error(stb_vorbis *f);
}

namespace zlaf::ogg {

namespace {

inline uint16_t rd_u16_le(const uint8_t *p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline int16_t rd_i16_le(const uint8_t *p) noexcept {
    return static_cast<int16_t>(rd_u16_le(p));
}
inline uint32_t rd_u32_le(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline uint64_t rd_u64_le(const uint8_t *p) noexcept {
    return static_cast<uint64_t>(rd_u32_le(p)) |
           (static_cast<uint64_t>(rd_u32_le(p + 4)) << 32);
}

void set_err(std::string *err_out, const std::string &msg) {
    if (err_out) *err_out = msg;
}

FILE *open_stdio_unicode(const std::filesystem::path &path) noexcept {
#ifdef _WIN32
    return _wfopen(path.c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

struct OggPage {
    uint8_t header_type = 0;
    uint64_t granule_pos = 0;
    uint32_t serial = 0;
    uint32_t seq_no = 0;
    std::vector<uint8_t> seg_table;
    std::vector<uint8_t> body;
};

/* Streaming Ogg page reader (never loads the whole file into memory). */
bool read_next_page(std::ifstream &ifs, OggPage &pg) {
    uint8_t hdr[27]{};
    ifs.read(reinterpret_cast<char *>(hdr), 27);
    if (ifs.gcount() < 27) return false;

    if (std::memcmp(hdr, "OggS", 4) != 0) {
        // Resync forward up to 64 KB
        const auto start_pos = ifs.tellg() - static_cast<std::streamoff>(27);
        std::vector<uint8_t> scan(65536);
        std::memcpy(scan.data(), hdr, 27);
        ifs.read(reinterpret_cast<char *>(scan.data() + 27), static_cast<std::streamsize>(scan.size() - 27));
        const size_t avail = 27 + static_cast<size_t>(ifs.gcount());
        size_t found = std::string::npos;
        for (size_t i = 1; i + 27 <= avail; ++i) {
            if (std::memcmp(scan.data() + i, "OggS", 4) == 0 && scan[i + 4] == 0) {
                found = i;
                break;
            }
        }
        if (found == std::string::npos) return false;
        ifs.clear();
        ifs.seekg(start_pos + static_cast<std::streamoff>(found), std::ios::beg);
        ifs.read(reinterpret_cast<char *>(hdr), 27);
        if (ifs.gcount() < 27 || std::memcmp(hdr, "OggS", 4) != 0) return false;
    }

    if (hdr[4] != 0) return false;
    const uint8_t nsegs = hdr[26];
    pg.seg_table.resize(nsegs);
    if (nsegs > 0) {
        ifs.read(reinterpret_cast<char *>(pg.seg_table.data()), nsegs);
        if (ifs.gcount() < nsegs) return false;
    }
    size_t body_sz = 0;
    for (uint8_t s : pg.seg_table) body_sz += s;
    pg.body.resize(body_sz);
    if (body_sz > 0) {
        ifs.read(reinterpret_cast<char *>(pg.body.data()), static_cast<std::streamsize>(body_sz));
        if (static_cast<size_t>(ifs.gcount()) < body_sz) return false;
    }

    pg.header_type = hdr[5];
    pg.granule_pos = rd_u64_le(hdr + 6);
    pg.serial = rd_u32_le(hdr + 14);
    pg.seq_no = rd_u32_le(hdr + 18);
    return true;
}

/* Scan last 64 KB of an Ogg file for the final granule_pos of the given serial. */
uint64_t read_last_granule(std::ifstream &ifs, uint32_t serial) {
    ifs.clear();
    ifs.seekg(0, std::ios::end);
    const std::streamoff fsz = ifs.tellg();
    if (fsz <= 0) return 0;
    const size_t tail_sz = static_cast<size_t>(std::min<std::streamoff>(fsz, 65536 * 2));
    ifs.seekg(fsz - static_cast<std::streamoff>(tail_sz), std::ios::beg);
    std::vector<uint8_t> tail(tail_sz);
    ifs.read(reinterpret_cast<char *>(tail.data()), static_cast<std::streamsize>(tail_sz));
    const size_t got = static_cast<size_t>(ifs.gcount());
    if (got < 27) return 0;

    for (size_t i = got - 27; ; --i) {
        if (std::memcmp(tail.data() + i, "OggS", 4) == 0 && tail[i + 4] == 0) {
            const uint32_t pserial = rd_u32_le(tail.data() + i + 14);
            const uint64_t gran = rd_u64_le(tail.data() + i + 6);
            if (pserial == serial && gran != UINT64_MAX && gran > 0) {
                return gran;
            }
        }
        if (i == 0) break;
    }
    return 0;
}

struct OpusHeader {
    uint8_t version = 1;
    uint8_t channels = 0;
    uint16_t pre_skip = 0;
    uint32_t input_sample_rate = 0;
    int16_t output_gain_q8 = 0;
    uint8_t mapping_family = 0;
    uint8_t stream_count = 1;
    uint8_t coupled_count = 0;
    std::array<uint8_t, 255> mapping{};
};

bool parse_opus_head(const uint8_t *data, size_t len, OpusHeader &h) noexcept {
    if (len < 19 || std::memcmp(data, "OpusHead", 8) != 0) return false;
    h.version = data[8];
    if (h.version > 15) return false; // RFC 7845 major version 0
    h.channels = data[9];
    if (h.channels == 0) return false;
    h.pre_skip = rd_u16_le(data + 10);
    h.input_sample_rate = rd_u32_le(data + 12);
    h.output_gain_q8 = rd_i16_le(data + 16);
    h.mapping_family = data[18];
    if (h.mapping_family == 0) {
        if (h.channels > 2) return false;
        h.stream_count = 1;
        h.coupled_count = (h.channels == 2) ? 1 : 0;
        h.mapping[0] = 0;
        h.mapping[1] = 1;
        return true;
    }
    if (len < 21 + static_cast<size_t>(h.channels)) return false;
    h.stream_count = data[19];
    h.coupled_count = data[20];
    if (h.stream_count == 0 || h.coupled_count > h.stream_count) return false;
    for (uint8_t i = 0; i < h.channels; ++i) {
        h.mapping[i] = data[21 + i];
    }
    return true;
}

int decode_vorbis_file(
    const std::filesystem::path &path,
    volatile int *cancel_flag,
    OggInfo &out_info,
    uint8_t **out_pcm,
    size_t *out_pcm_len,
    std::string *err_out
) {
    FILE *fp = open_stdio_unicode(path);
    if (!fp) {
        set_err(err_out, "Failed to open Ogg Vorbis file.");
        return ZLAF_ERR_IO;
    }

    int err = 0;
    stb_vorbis *v = stb_vorbis_open_file(fp, 1, &err, nullptr);
    if (!v) {
        set_err(err_out, "Ogg Vorbis decoder failed to open stream (error " + std::to_string(err) + ").");
        return ZLAF_ERR_CORRUPT;
    }

    const stb_vorbis_info vi = stb_vorbis_get_info(v);
    if (vi.channels <= 0 || vi.channels > 8 || vi.sample_rate == 0) {
        stb_vorbis_close(v);
        set_err(err_out, "Unsupported Ogg Vorbis channel/sample-rate configuration.");
        return ZLAF_ERR_UNSUPPORTED;
    }

    out_info.codec = Codec::Vorbis;
    out_info.channels = static_cast<uint16_t>(vi.channels);
    out_info.sample_width = 2;
    out_info.sample_rate = vi.sample_rate;
    out_info.orig_sample_rate = vi.sample_rate;

    // Pre-flight sample length via Ogg tail scan (also handles >32-bit sample counts accurately!)
    uint64_t est_frames = 0;
    {
        std::ifstream ifs(path, std::ios::binary);
        if (ifs) {
            OggPage p0;
            if (read_next_page(ifs, p0)) {
                est_frames = read_last_granule(ifs, p0.serial);
            }
        }
        if (est_frames == 0) {
            est_frames = stb_vorbis_stream_length_in_samples(v);
        }
    }

    const size_t frame_bytes = static_cast<size_t>(vi.channels) * sizeof(int16_t);
    uint64_t alloc_bytes = (est_frames > 0)
        ? zlaf_decoder_estimated_pcm_bytes(static_cast<uint16_t>(vi.channels), 2, est_frames)
        : (1024ULL * 1024ULL);
    if (alloc_bytes == UINT64_MAX) {
        stb_vorbis_close(v);
        set_err(err_out, "Ogg Vorbis decoded size overflow.");
        return ZLAF_ERR_OOM;
    }
    if (est_frames > 0) {
        const int brc = zlaf_decoder_check_ram_budget(alloc_bytes);
        if (brc != ZLAF_OK) {
            stb_vorbis_close(v);
            char mbuf[320];
            zlaf_decoder_format_budget_exceeded(mbuf, sizeof(mbuf), alloc_bytes, zlaf_decoder_ram_cap_bytes());
            set_err(err_out, mbuf);
            return brc;
        }
    }

    size_t cap = static_cast<size_t>(std::max<uint64_t>(alloc_bytes, frame_bytes * 16384u));
    uint8_t *buf = static_cast<uint8_t *>(std::malloc(cap));
    if (!buf) {
        stb_vorbis_close(v);
        set_err(err_out, "Out of memory allocating Ogg Vorbis PCM buffer.");
        return ZLAF_ERR_OOM;
    }

    constexpr int kChunkFrames = 4096;
    const size_t chunk_bytes = static_cast<size_t>(kChunkFrames) * frame_bytes;
    const int chunk_shorts = kChunkFrames * vi.channels;
    size_t used = 0;
    uint64_t total_frames = 0;

    for (;;) {
        if (cancel_flag && *cancel_flag) {
            std::free(buf);
            stb_vorbis_close(v);
            set_err(err_out, "Audio decode cancelled.");
            return ZLAF_ERR_CANCELLED;
        }

        if (cap - used < chunk_bytes) {
            const uint64_t next_cap = std::max<uint64_t>(static_cast<uint64_t>(cap) * 2ULL,
                                                         static_cast<uint64_t>(used) + chunk_bytes);
            const int brc = zlaf_decoder_check_ram_budget(next_cap);
            if (brc != ZLAF_OK) {
                std::free(buf);
                stb_vorbis_close(v);
                char mbuf[320];
                zlaf_decoder_format_budget_exceeded(mbuf, sizeof(mbuf), next_cap, zlaf_decoder_ram_cap_bytes());
                set_err(err_out, mbuf);
                return brc;
            }
            uint8_t *grown = static_cast<uint8_t *>(std::realloc(buf, static_cast<size_t>(next_cap)));
            if (!grown) {
                std::free(buf);
                stb_vorbis_close(v);
                set_err(err_out, "Out of memory growing Ogg Vorbis PCM buffer.");
                return ZLAF_ERR_OOM;
            }
            buf = grown;
            cap = static_cast<size_t>(next_cap);
        }

        const int got = stb_vorbis_get_samples_short_interleaved(
            v, vi.channels, reinterpret_cast<short *>(buf + used), chunk_shorts
        );
        if (got <= 0) break;
        used += static_cast<size_t>(got) * frame_bytes;
        total_frames += static_cast<uint64_t>(got);
    }

    stb_vorbis_close(v);
    if (total_frames == 0 || used == 0) {
        std::free(buf);
        set_err(err_out, "Ogg Vorbis stream decoded zero PCM frames.");
        return ZLAF_ERR_CORRUPT;
    }

    out_info.num_frames = total_frames;
    out_info.duration_sec = static_cast<double>(total_frames) / static_cast<double>(out_info.sample_rate);
    *out_pcm = buf;
    *out_pcm_len = used;
    return ZLAF_OK;
}

int decode_opus_file(
    const std::filesystem::path &path,
    volatile int *cancel_flag,
    OggInfo &out_info,
    uint8_t **out_pcm,
    size_t *out_pcm_len,
    std::string *err_out
) {
#ifndef ZLAF_HAS_LIBOPUS
    (void)path;
    (void)cancel_flag;
    (void)out_info;
    (void)out_pcm;
    (void)out_pcm_len;
    set_err(err_out, "Ogg Opus support was not enabled in this build (missing libopus).");
    return ZLAF_ERR_UNSUPPORTED;
#else
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        set_err(err_out, "Failed to open Ogg Opus file.");
        return ZLAF_ERR_IO;
    }

    OggPage p0;
    if (!read_next_page(ifs, p0)) {
        set_err(err_out, "Invalid Ogg Opus container.");
        return ZLAF_ERR_CORRUPT;
    }
    OpusHeader oh{};
    if (!parse_opus_head(p0.body.data(), p0.body.size(), oh)) {
        set_err(err_out, "Invalid OpusHead identification packet.");
        return ZLAF_ERR_CORRUPT;
    }

    const uint32_t target_serial = p0.serial;
    const auto after_p0 = ifs.tellg();
    const uint64_t last_gran = read_last_granule(ifs, target_serial);
    ifs.clear();
    ifs.seekg(after_p0, std::ios::beg);

    out_info.codec = Codec::Opus;
    out_info.channels = oh.channels;
    out_info.sample_width = 2;
    out_info.sample_rate = 48000u;
    out_info.orig_sample_rate = oh.input_sample_rate ? oh.input_sample_rate : 48000u;

    const uint64_t est_frames = (last_gran > oh.pre_skip) ? (last_gran - oh.pre_skip) : 0;
    const size_t frame_bytes = static_cast<size_t>(oh.channels) * sizeof(int16_t);
    uint64_t alloc_bytes = (est_frames > 0)
        ? zlaf_decoder_estimated_pcm_bytes(oh.channels, 2, est_frames)
        : (1024ULL * 1024ULL);
    if (alloc_bytes == UINT64_MAX) {
        set_err(err_out, "Ogg Opus decoded size overflow.");
        return ZLAF_ERR_OOM;
    }
    if (est_frames > 0) {
        const int brc = zlaf_decoder_check_ram_budget(alloc_bytes);
        if (brc != ZLAF_OK) {
            char mbuf[320];
            zlaf_decoder_format_budget_exceeded(mbuf, sizeof(mbuf), alloc_bytes, zlaf_decoder_ram_cap_bytes());
            set_err(err_out, mbuf);
            return brc;
        }
    }

    int oerr = OPUS_OK;
    OpusMSDecoder *dec = opus_multistream_decoder_create(
        48000, oh.channels, oh.stream_count, oh.coupled_count, oh.mapping.data(), &oerr
    );
    if (!dec || oerr != OPUS_OK) {
        set_err(err_out, "libopus failed to initialize decoder (error " + std::to_string(oerr) + ").");
        return ZLAF_ERR_CORRUPT;
    }
    if (oh.output_gain_q8 != 0) {
        opus_multistream_decoder_ctl(dec, OPUS_SET_GAIN(static_cast<int>(oh.output_gain_q8)));
    }

    // Max Opus packet duration = 120 ms at 48 kHz = 5760 frames per channel
    constexpr int kMaxOpusFrames = 5760;
    std::vector<int16_t> pkt_pcm(static_cast<size_t>(kMaxOpusFrames) * oh.channels);

    size_t cap = static_cast<size_t>(std::max<uint64_t>(alloc_bytes, frame_bytes * 16384u));
    uint8_t *buf = static_cast<uint8_t *>(std::malloc(cap));
    if (!buf) {
        opus_multistream_decoder_destroy(dec);
        set_err(err_out, "Out of memory allocating Ogg Opus PCM buffer.");
        return ZLAF_ERR_OOM;
    }

    size_t used = 0;
    uint64_t total_frames = 0;
    uint64_t skip_left = oh.pre_skip;
    bool got_tags = false;
    std::vector<uint8_t> cur_pkt;
    OggPage pg;

    auto append_pcm = [&](const int16_t *samples, int nframes) -> int {
        if (nframes <= 0) return ZLAF_OK;
        int start_f = 0;
        if (skip_left > 0) {
            const uint64_t drop = std::min<uint64_t>(skip_left, static_cast<uint64_t>(nframes));
            skip_left -= drop;
            start_f = static_cast<int>(drop);
        }
        const int keep = nframes - start_f;
        if (keep <= 0) return ZLAF_OK;
        const size_t bytes = static_cast<size_t>(keep) * frame_bytes;
        if (cap - used < bytes) {
            const uint64_t next_cap = std::max<uint64_t>(static_cast<uint64_t>(cap) * 2ULL,
                                                         static_cast<uint64_t>(used) + bytes);
            const int brc = zlaf_decoder_check_ram_budget(next_cap);
            if (brc != ZLAF_OK) {
                char mbuf[320];
                zlaf_decoder_format_budget_exceeded(mbuf, sizeof(mbuf), next_cap, zlaf_decoder_ram_cap_bytes());
                set_err(err_out, mbuf);
                return brc;
            }
            uint8_t *grown = static_cast<uint8_t *>(std::realloc(buf, static_cast<size_t>(next_cap)));
            if (!grown) {
                set_err(err_out, "Out of memory growing Ogg Opus PCM buffer.");
                return ZLAF_ERR_OOM;
            }
            buf = grown;
            cap = static_cast<size_t>(next_cap);
        }
        std::memcpy(buf + used, samples + static_cast<size_t>(start_f) * oh.channels, bytes);
        used += bytes;
        total_frames += static_cast<uint64_t>(keep);
        return ZLAF_OK;
    };

    while (read_next_page(ifs, pg)) {
        if (cancel_flag && *cancel_flag) {
            std::free(buf);
            opus_multistream_decoder_destroy(dec);
            set_err(err_out, "Audio decode cancelled.");
            return ZLAF_ERR_CANCELLED;
        }
        if (pg.serial != target_serial) continue;

        size_t bpos = 0;
        for (uint8_t slen : pg.seg_table) {
            if (bpos + slen > pg.body.size()) break;
            if (slen > 0) {
                cur_pkt.insert(cur_pkt.end(), pg.body.data() + bpos, pg.body.data() + bpos + slen);
                bpos += slen;
            }
            if (slen < 255u) {
                if (!got_tags) {
                    got_tags = true;
                } else if (!cur_pkt.empty()) {
                    const int dec_n = opus_multistream_decode(
                        dec,
                        cur_pkt.data(),
                        static_cast<opus_int32>(cur_pkt.size()),
                        pkt_pcm.data(),
                        kMaxOpusFrames,
                        0
                    );
                    if (dec_n > 0) {
                        const int arc = append_pcm(pkt_pcm.data(), dec_n);
                        if (arc != ZLAF_OK) {
                            std::free(buf);
                            opus_multistream_decoder_destroy(dec);
                            return arc;
                        }
                    }
                }
                cur_pkt.clear();
            }
        }
        if (pg.header_type & 0x04u) break; // EOS
    }

    opus_multistream_decoder_destroy(dec);

    // Trim end padding to exact granule length if provided
    if (last_gran > oh.pre_skip) {
        const uint64_t exact_frames = last_gran - oh.pre_skip;
        if (exact_frames < total_frames) {
            total_frames = exact_frames;
            used = static_cast<size_t>(total_frames) * frame_bytes;
        }
    }

    if (total_frames == 0 || used == 0) {
        std::free(buf);
        set_err(err_out, "Ogg Opus stream decoded zero PCM frames.");
        return ZLAF_ERR_CORRUPT;
    }

    out_info.num_frames = total_frames;
    out_info.duration_sec = static_cast<double>(total_frames) / 48000.0;
    *out_pcm = buf;
    *out_pcm_len = used;
    return ZLAF_OK;
#endif
}

} // namespace

Codec sniff_codec(const std::filesystem::path &path) noexcept {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return Codec::Unknown;
    OggPage p0;
    if (!read_next_page(ifs, p0)) return Codec::Unknown;
    if (p0.body.size() >= 7 && std::memcmp(p0.body.data(), "\x01vorbis", 7) == 0) return Codec::Vorbis;
    if (p0.body.size() >= 8 && std::memcmp(p0.body.data(), "OpusHead", 8) == 0) return Codec::Opus;
    if (p0.body.size() >= 5 && std::memcmp(p0.body.data(), "\x7f" "FLAC", 5) == 0) return Codec::Flac;
    return Codec::Unknown;
}

int probe_file(const std::filesystem::path &path, OggInfo &out_info, std::string *err_out) {
    out_info = {};
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        set_err(err_out, "Failed to open Ogg file.");
        return ZLAF_ERR_IO;
    }
    OggPage p0;
    if (!read_next_page(ifs, p0)) {
        set_err(err_out, "Invalid Ogg container header.");
        return ZLAF_ERR_CORRUPT;
    }

    if (p0.body.size() >= 30 && std::memcmp(p0.body.data(), "\x01vorbis", 7) == 0) {
        out_info.codec = Codec::Vorbis;
        out_info.channels = p0.body[11];
        out_info.sample_rate = rd_u32_le(p0.body.data() + 12);
        out_info.orig_sample_rate = out_info.sample_rate;
        out_info.sample_width = 2;
        const uint64_t gran = read_last_granule(ifs, p0.serial);
        out_info.num_frames = gran;
        out_info.duration_sec = (out_info.sample_rate > 0)
            ? (static_cast<double>(gran) / static_cast<double>(out_info.sample_rate))
            : 0.0;
        return ZLAF_OK;
    }

    if (p0.body.size() >= 19 && std::memcmp(p0.body.data(), "OpusHead", 8) == 0) {
        OpusHeader oh{};
        if (!parse_opus_head(p0.body.data(), p0.body.size(), oh)) {
            set_err(err_out, "Invalid OpusHead identification packet.");
            return ZLAF_ERR_CORRUPT;
        }
        out_info.codec = Codec::Opus;
        out_info.channels = oh.channels;
        out_info.sample_rate = 48000u;
        out_info.orig_sample_rate = oh.input_sample_rate ? oh.input_sample_rate : 48000u;
        out_info.sample_width = 2;
        const uint64_t gran = read_last_granule(ifs, p0.serial);
        out_info.num_frames = (gran > oh.pre_skip) ? (gran - oh.pre_skip) : 0;
        out_info.duration_sec = static_cast<double>(out_info.num_frames) / 48000.0;
        return ZLAF_OK;
    }

    set_err(err_out, "Unsupported Ogg audio codec (expected Vorbis or Opus).");
    return ZLAF_ERR_UNSUPPORTED;
}

int decode_file(
    const std::filesystem::path &path,
    volatile int *cancel_flag,
    OggInfo &out_info,
    uint8_t **out_pcm,
    size_t *out_pcm_len,
    std::string *err_out
) {
    if (!out_pcm || !out_pcm_len) {
        set_err(err_out, "Invalid Ogg decode output pointers.");
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_pcm = nullptr;
    *out_pcm_len = 0;

    const Codec c = sniff_codec(path);
    if (c == Codec::Vorbis) {
        return decode_vorbis_file(path, cancel_flag, out_info, out_pcm, out_pcm_len, err_out);
    }
    if (c == Codec::Opus) {
        return decode_opus_file(path, cancel_flag, out_info, out_pcm, out_pcm_len, err_out);
    }
    set_err(err_out, "Unsupported or unrecognized Ogg stream codec.");
    return ZLAF_ERR_UNSUPPORTED;
}

} // namespace zlaf::ogg
