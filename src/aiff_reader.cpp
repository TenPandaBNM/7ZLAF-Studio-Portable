#include "aiff_reader.hpp"

#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

namespace zlaf::aiff {

namespace {

inline uint16_t rd_u16_be(const uint8_t *p) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
inline uint32_t rd_u32_be(const uint8_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}
inline uint64_t rd_u64_be(const uint8_t *p) noexcept {
    return (static_cast<uint64_t>(rd_u32_be(p)) << 32) | rd_u32_be(p + 4);
}

/* Decode 80-bit IEEE 754 extended precision big-endian float (AIFF sampleRate). */
double decode_ieee80_be(const uint8_t b[10]) noexcept {
    const bool neg = (b[0] & 0x80u) != 0;
    const int exp = (static_cast<int>(b[0] & 0x7Fu) << 8) | static_cast<int>(b[1]);
    const uint64_t hi = rd_u32_be(b + 2);
    const uint64_t lo = rd_u32_be(b + 6);
    if (exp == 0 && hi == 0 && lo == 0) return 0.0;
    if (exp == 0x7FFF) return 0.0; // Inf/NaN invalid for sample rate
    const uint64_t mant = (hi << 32) | lo;
    const int shift = exp - 16383 - 63;
    const double val = std::ldexp(static_cast<double>(mant), shift);
    return neg ? -val : val;
}

std::string trim_nulls_ws(const std::vector<uint8_t> &buf) {
    size_t b = 0;
    while (b < buf.size() && (buf[b] == 0 || buf[b] <= 0x20u)) ++b;
    size_t e = buf.size();
    while (e > b && (buf[e - 1] == 0 || buf[e - 1] <= 0x20u)) --e;
    return std::string(reinterpret_cast<const char *>(buf.data() + b), e - b);
}

void set_err(std::string *err_out, const std::string &msg) {
    if (err_out) *err_out = msg;
}

bool is_comp(const char c[5], const char *want) noexcept {
    return std::memcmp(c, want, 4) == 0;
}

bool is_supported_compression(const char c[5], uint16_t bits, uint16_t &out_sw) noexcept {
    if (is_comp(c, "NONE") || is_comp(c, "sowt")) {
        if (bits == 8 || bits == 16 || bits == 24 || bits == 32) {
            out_sw = static_cast<uint16_t>(bits / 8);
            return true;
        }
        return false;
    }
    if ((is_comp(c, "fl32") || is_comp(c, "FL32")) && bits == 32) {
        out_sw = 4;
        return true;
    }
    if ((is_comp(c, "fl64") || is_comp(c, "FL64")) && bits == 64) {
        out_sw = 4;
        return true;
    }
    return false;
}

inline int32_t clamp_float_to_i32(double v) noexcept {
    if (!std::isfinite(v)) return 0;
    if (v >= 1.0) return std::numeric_limits<int32_t>::max();
    if (v <= -1.0) return std::numeric_limits<int32_t>::min();
    const long long scaled = std::llround(v * 2147483648.0);
    if (scaled >= 2147483647LL) return std::numeric_limits<int32_t>::max();
    if (scaled <= -2147483648LL) return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(scaled);
}

inline void write_i32_le(uint8_t *dst, int32_t v) noexcept {
    const uint32_t u = static_cast<uint32_t>(v);
    dst[0] = static_cast<uint8_t>(u & 0xFFu);
    dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
    dst[3] = static_cast<uint8_t>((u >> 24) & 0xFFu);
}

} // namespace

bool is_aiff_file(const std::filesystem::path &path) noexcept {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    uint8_t hdr[12]{};
    ifs.read(reinterpret_cast<char *>(hdr), sizeof(hdr));
    if (ifs.gcount() < 12) return false;
    if (std::memcmp(hdr, "FORM", 4) != 0) return false;
    return std::memcmp(hdr + 8, "AIFF", 4) == 0 || std::memcmp(hdr + 8, "AIFC", 4) == 0;
}

int probe_file(const std::filesystem::path &path, AiffInfo &out_info, std::string *err_out) {
    out_info = {};
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        set_err(err_out, "Failed to open AIFF file.");
        return ZLAF_ERR_IO;
    }

    ifs.seekg(0, std::ios::end);
    const std::streamoff file_sz_off = ifs.tellg();
    if (file_sz_off < 12) {
        set_err(err_out, "File too small to be a valid AIFF container.");
        return ZLAF_ERR_CORRUPT;
    }
    const uint64_t file_sz = static_cast<uint64_t>(file_sz_off);
    ifs.seekg(0, std::ios::beg);

    uint8_t hdr[12]{};
    ifs.read(reinterpret_cast<char *>(hdr), 12);
    if (!ifs || std::memcmp(hdr, "FORM", 4) != 0) {
        set_err(err_out, "Invalid AIFF FORM header.");
        return ZLAF_ERR_CORRUPT;
    }
    const bool is_aiff = (std::memcmp(hdr + 8, "AIFF", 4) == 0);
    const bool is_aifc = (std::memcmp(hdr + 8, "AIFC", 4) == 0);
    if (!is_aiff && !is_aifc) {
        set_err(err_out, "Unsupported FORM subtype (expected AIFF or AIFC).");
        return ZLAF_ERR_UNSUPPORTED;
    }
    out_info.is_aifc = is_aifc;

    const uint32_t form_sz = rd_u32_be(hdr + 4);
    const uint64_t form_end = std::min<uint64_t>(file_sz, 8ULL + static_cast<uint64_t>(form_sz));

    bool have_comm = false;
    uint64_t pos = 12;
    while (pos + 8 <= form_end) {
        ifs.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
        uint8_t chdr[8]{};
        if (!ifs.read(reinterpret_cast<char *>(chdr), 8)) break;
        const char cid[5] = {
            static_cast<char>(chdr[0]), static_cast<char>(chdr[1]),
            static_cast<char>(chdr[2]), static_cast<char>(chdr[3]), '\0'
        };
        const uint32_t csz = rd_u32_be(chdr + 4);
        const uint64_t data_pos = pos + 8;
        if (data_pos > file_sz) break;
        const uint64_t avail = std::min<uint64_t>(csz, file_sz - data_pos);

        if (std::memcmp(cid, "COMM", 4) == 0 && avail >= 18) {
            std::vector<uint8_t> cbuf(static_cast<size_t>(std::min<uint64_t>(avail, 256)));
            ifs.read(reinterpret_cast<char *>(cbuf.data()), static_cast<std::streamsize>(cbuf.size()));
            if (!ifs) {
                set_err(err_out, "Truncated AIFF COMM chunk.");
                return ZLAF_ERR_CORRUPT;
            }
            const uint16_t ch = rd_u16_be(cbuf.data());
            const uint32_t nframes = rd_u32_be(cbuf.data() + 2);
            const uint16_t bits = rd_u16_be(cbuf.data() + 6);
            const double sr_d = decode_ieee80_be(cbuf.data() + 8);
            const uint32_t sr = (sr_d > 0.0 && sr_d <= 1536000.0)
                ? static_cast<uint32_t>(std::llround(sr_d))
                : 0u;
            if (is_aifc && cbuf.size() >= 22) {
                std::memcpy(out_info.compression, cbuf.data() + 18, 4);
                out_info.compression[4] = '\0';
            } else {
                std::memcpy(out_info.compression, "NONE", 5);
            }
            out_info.channels = ch;
            out_info.bits_per_sample = bits;
            out_info.sample_rate = sr;
            out_info.num_frames = nframes;
            have_comm = true;
        } else if (std::memcmp(cid, "SSND", 4) == 0 && avail >= 8) {
            uint8_t shdr[8]{};
            if (!ifs.read(reinterpret_cast<char *>(shdr), 8)) {
                set_err(err_out, "Truncated AIFF SSND chunk.");
                return ZLAF_ERR_CORRUPT;
            }
            const uint32_t ssnd_off = rd_u32_be(shdr);
            if (8ULL + ssnd_off <= avail) {
                out_info.ssnd_data_offset = data_pos + 8ULL + ssnd_off;
                out_info.ssnd_data_bytes = avail - 8ULL - ssnd_off;
            }
        } else if ((std::memcmp(cid, "ID3 ", 4) == 0 || std::memcmp(cid, "id3 ", 4) == 0) && avail >= 10) {
            out_info.id3_offset = data_pos;
            out_info.id3_size = avail;
        } else if (std::memcmp(cid, "NAME", 4) == 0 && avail > 0 && avail <= 4096 && out_info.title.empty()) {
            std::vector<uint8_t> tbuf(static_cast<size_t>(avail));
            if (ifs.read(reinterpret_cast<char *>(tbuf.data()), static_cast<std::streamsize>(avail))) {
                out_info.title = trim_nulls_ws(tbuf);
            }
        } else if (std::memcmp(cid, "AUTH", 4) == 0 && avail > 0 && avail <= 4096 && out_info.artist.empty()) {
            std::vector<uint8_t> tbuf(static_cast<size_t>(avail));
            if (ifs.read(reinterpret_cast<char *>(tbuf.data()), static_cast<std::streamsize>(avail))) {
                out_info.artist = trim_nulls_ws(tbuf);
            }
        }

        const uint64_t step = 8ULL + static_cast<uint64_t>(csz) + (csz & 1u);
        if (step < 8ULL || step > form_end - pos) break;
        pos += step;
    }

    if (!have_comm) {
        set_err(err_out, "AIFF file is missing COMM chunk.");
        return ZLAF_ERR_CORRUPT;
    }
    if (out_info.channels == 0 || out_info.sample_rate == 0 || out_info.sample_rate > 768000u ||
        out_info.bits_per_sample == 0) {
        set_err(err_out, "Invalid AIFF channel count, sample rate, or bit depth.");
        return ZLAF_ERR_CORRUPT;
    }
    uint16_t out_sw = 0;
    if (!is_supported_compression(out_info.compression, out_info.bits_per_sample, out_sw)) {
        set_err(err_out, std::string("Unsupported AIFF/AIFC compression: ") + out_info.compression +
                             " (" + std::to_string(out_info.bits_per_sample) + "-bit).");
        return ZLAF_ERR_UNSUPPORTED;
    }
    out_info.sample_width = out_sw;

    // Fallback frame count from SSND if COMM numSampleFrames is 0 (some streaming encoders)
    const uint64_t src_bps = static_cast<uint64_t>(out_info.bits_per_sample / 8u);
    const uint64_t src_frame_bytes = static_cast<uint64_t>(out_info.channels) * src_bps;
    if (out_info.num_frames == 0 && src_frame_bytes > 0 && out_info.ssnd_data_bytes > 0) {
        out_info.num_frames = out_info.ssnd_data_bytes / src_frame_bytes;
    } else if (src_frame_bytes > 0 && out_info.ssnd_data_bytes > 0) {
        const uint64_t max_frames = out_info.ssnd_data_bytes / src_frame_bytes;
        if (out_info.num_frames > max_frames) {
            out_info.num_frames = max_frames;
        }
    }

    out_info.duration_sec = (out_info.sample_rate > 0)
        ? (static_cast<double>(out_info.num_frames) / static_cast<double>(out_info.sample_rate))
        : 0.0;
    return ZLAF_OK;
}

int decode_file(
    const std::filesystem::path &path,
    volatile int *cancel_flag,
    AiffInfo &out_info,
    uint8_t **out_pcm,
    size_t *out_pcm_len,
    std::string *err_out
) {
    if (!out_pcm || !out_pcm_len) {
        set_err(err_out, "Invalid AIFF decode output pointers.");
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_pcm = nullptr;
    *out_pcm_len = 0;

    int rc = probe_file(path, out_info, err_out);
    if (rc != ZLAF_OK) return rc;
    if (out_info.ssnd_data_offset == 0 || out_info.num_frames == 0) {
        set_err(err_out, "AIFF file contains no decodable audio frames.");
        return ZLAF_ERR_CORRUPT;
    }

    const uint64_t pcm_bytes_64 = zlaf_decoder_estimated_pcm_bytes(
        out_info.channels, out_info.sample_width, out_info.num_frames
    );
    if (pcm_bytes_64 == UINT64_MAX || pcm_bytes_64 == 0) {
        set_err(err_out, "Invalid AIFF PCM buffer size.");
        return ZLAF_ERR_CORRUPT;
    }
    rc = zlaf_decoder_check_ram_budget(pcm_bytes_64);
    if (rc != ZLAF_OK) {
        char mbuf[320];
        zlaf_decoder_format_budget_exceeded(mbuf, sizeof(mbuf), pcm_bytes_64, zlaf_decoder_ram_cap_bytes());
        set_err(err_out, mbuf);
        return rc;
    }

    uint8_t *dst = static_cast<uint8_t *>(std::malloc(static_cast<size_t>(pcm_bytes_64)));
    if (!dst) {
        set_err(err_out, "Out of memory allocating AIFF PCM buffer.");
        return ZLAF_ERR_OOM;
    }

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        std::free(dst);
        set_err(err_out, "Failed to re-open AIFF file for decoding.");
        return ZLAF_ERR_IO;
    }
    ifs.seekg(static_cast<std::streamoff>(out_info.ssnd_data_offset), std::ios::beg);

    const bool is_le = is_comp(out_info.compression, "sowt");
    const bool is_f32 = is_comp(out_info.compression, "fl32") || is_comp(out_info.compression, "FL32");
    const bool is_f64 = is_comp(out_info.compression, "fl64") || is_comp(out_info.compression, "FL64");
    const uint16_t src_bps = static_cast<uint16_t>(out_info.bits_per_sample / 8u);
    const size_t src_frame_bytes = static_cast<size_t>(out_info.channels) * src_bps;
    const size_t dst_frame_bytes = static_cast<size_t>(out_info.channels) * out_info.sample_width;

    // Fast path: little-endian PCM ('sowt') or 8-bit signed PCM can read straight into dst
    if (is_le || (!is_f32 && !is_f64 && src_bps == 1)) {
        const size_t total_sz = static_cast<size_t>(pcm_bytes_64);
        size_t done = 0;
        constexpr size_t kChunk = 256u * 1024u;
        while (done < total_sz) {
            if (cancel_flag && *cancel_flag) {
                std::free(dst);
                set_err(err_out, "Audio decode cancelled.");
                return ZLAF_ERR_CANCELLED;
            }
            const size_t take = std::min(kChunk, total_sz - done);
            ifs.read(reinterpret_cast<char *>(dst + done), static_cast<std::streamsize>(take));
            const auto got = static_cast<size_t>(ifs.gcount());
            if (got == 0) break;
            done += got;
        }
        done = (done / dst_frame_bytes) * dst_frame_bytes;
        if (done == 0) {
            std::free(dst);
            set_err(err_out, "AIFF SSND chunk truncated before any frame was decoded.");
            return ZLAF_ERR_CORRUPT;
        }
        out_info.num_frames = done / dst_frame_bytes;
        out_info.duration_sec = static_cast<double>(out_info.num_frames) / static_cast<double>(out_info.sample_rate);
        *out_pcm = dst;
        *out_pcm_len = done;
        return ZLAF_OK;
    }

    // Streaming chunk conversion for big-endian integer & IEEE float32/float64
    constexpr size_t kFramesPerChunk = 16384;
    std::vector<uint8_t> raw(kFramesPerChunk * src_frame_bytes);
    uint64_t frames_left = out_info.num_frames;
    size_t write_pos = 0;
    uint64_t frames_decoded = 0;

    while (frames_left > 0) {
        if (cancel_flag && *cancel_flag) {
            std::free(dst);
            set_err(err_out, "Audio decode cancelled.");
            return ZLAF_ERR_CANCELLED;
        }
        const size_t ask_frames = static_cast<size_t>(std::min<uint64_t>(frames_left, kFramesPerChunk));
        const size_t ask_bytes = ask_frames * src_frame_bytes;
        ifs.read(reinterpret_cast<char *>(raw.data()), static_cast<std::streamsize>(ask_bytes));
        const size_t got_bytes = static_cast<size_t>(ifs.gcount());
        const size_t got_frames = got_bytes / src_frame_bytes;
        if (got_frames == 0) break;

        const size_t n_samples = got_frames * out_info.channels;
        if (is_f32) {
            for (size_t i = 0; i < n_samples; ++i) {
                const uint32_t u = rd_u32_be(raw.data() + i * 4);
                float fv = 0.0f;
                std::memcpy(&fv, &u, sizeof(fv));
                write_i32_le(dst + write_pos + i * 4, clamp_float_to_i32(static_cast<double>(fv)));
            }
        } else if (is_f64) {
            for (size_t i = 0; i < n_samples; ++i) {
                const uint64_t u = rd_u64_be(raw.data() + i * 8);
                double dv = 0.0;
                std::memcpy(&dv, &u, sizeof(dv));
                write_i32_le(dst + write_pos + i * 4, clamp_float_to_i32(dv));
            }
        } else if (src_bps == 2) {
            for (size_t i = 0; i < n_samples; ++i) {
                const uint8_t *sp = raw.data() + i * 2;
                uint8_t *dp = dst + write_pos + i * 2;
                dp[0] = sp[1];
                dp[1] = sp[0];
            }
        } else if (src_bps == 3) {
            for (size_t i = 0; i < n_samples; ++i) {
                const uint8_t *sp = raw.data() + i * 3;
                uint8_t *dp = dst + write_pos + i * 3;
                dp[0] = sp[2];
                dp[1] = sp[1];
                dp[2] = sp[0];
            }
        } else if (src_bps == 4) {
            for (size_t i = 0; i < n_samples; ++i) {
                const uint8_t *sp = raw.data() + i * 4;
                uint8_t *dp = dst + write_pos + i * 4;
                dp[0] = sp[3];
                dp[1] = sp[2];
                dp[2] = sp[1];
                dp[3] = sp[0];
            }
        }

        write_pos += got_frames * dst_frame_bytes;
        frames_decoded += got_frames;
        frames_left -= got_frames;
    }

    if (frames_decoded == 0) {
        std::free(dst);
        set_err(err_out, "AIFF SSND chunk yielded zero frames.");
        return ZLAF_ERR_CORRUPT;
    }
    out_info.num_frames = frames_decoded;
    out_info.duration_sec = static_cast<double>(frames_decoded) / static_cast<double>(out_info.sample_rate);
    *out_pcm = dst;
    *out_pcm_len = write_pos;
    return ZLAF_OK;
}

} // namespace zlaf::aiff
