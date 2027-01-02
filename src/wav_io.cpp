#include "wav_io.hpp"
#include "sha256.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace zlaf {

namespace {

constexpr uint8_t WAV_SUBFORMAT_PCM[16] = {
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
};

inline uint16_t rd_u16_le(const uint8_t *p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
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

inline void wr_u16_le(std::vector<uint8_t> &buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

inline void wr_u32_le(std::vector<uint8_t> &buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

inline void put_u16_le(uint8_t *p, uint16_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void put_u32_le(uint8_t *p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline void put_u64_le(uint8_t *p, uint64_t v) noexcept {
    put_u32_le(p, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    put_u32_le(p + 4, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL));
}

struct WavDataLocation {
    uint16_t channels = 0;
    uint16_t sample_width = 0;
    uint32_t sample_rate = 0;
    uint64_t num_frames = 0;
    uint64_t data_offset = 0;
    uint64_t data_bytes = 0;
};

int parse_wav_or_rf64_headers(std::ifstream &f, uint64_t file_sz, WavDataLocation &loc) {
    loc = WavDataLocation{};
    if (file_sz < 44) return ZLAF_ERR_CORRUPT;

    char hdr[12]{};
    f.seekg(0, std::ios::beg);
    f.read(hdr, 12);
    if (!f || f.gcount() != 12) return ZLAF_ERR_CORRUPT;

    const bool is_rf64 = (std::memcmp(hdr, "RF64", 4) == 0);
    const bool is_riff = (std::memcmp(hdr, "RIFF", 4) == 0);
    if ((!is_riff && !is_rf64) || std::memcmp(hdr + 8, "WAVE", 4) != 0) {
        return ZLAF_ERR_UNSUPPORTED;
    }

    bool have_fmt = false;
    bool have_ds64 = false;
    uint64_t ds64_data_size = 0;
    uint16_t eff_tag = 0, ch = 0, block_align = 0, bits = 0;
    uint32_t sr = 0;
    uint64_t offset = 12;

    while (offset + 8 <= file_sz) {
        uint8_t chdr[8]{};
        f.read(reinterpret_cast<char *>(chdr), 8);
        if (!f || f.gcount() != 8) break;
        const uint32_t csize32 = rd_u32_le(chdr + 4);
        offset += 8;

        if (std::memcmp(chdr, "ds64", 4) == 0) {
            if (csize32 < 28 || offset + csize32 > file_sz) return ZLAF_ERR_CORRUPT;
            uint8_t ds[28]{};
            f.read(reinterpret_cast<char *>(ds), 28);
            if (!f || f.gcount() != 28) return ZLAF_ERR_CORRUPT;
            ds64_data_size = rd_u64_le(ds + 8);
            have_ds64 = true;
            const uint64_t remain = (csize32 - 28u) + (csize32 & 1u);
            if (remain > 0) f.seekg(static_cast<std::streamoff>(remain), std::ios::cur);
            offset += static_cast<uint64_t>(csize32) + (csize32 & 1u);
        } else if (std::memcmp(chdr, "fmt ", 4) == 0) {
            if (csize32 < 16 || offset + csize32 > file_sz) return ZLAF_ERR_CORRUPT;
            uint8_t fmt_buf[40]{};
            const uint32_t to_read = (csize32 >= 40u) ? 40u : 16u;
            f.read(reinterpret_cast<char *>(fmt_buf), to_read);
            if (!f || static_cast<uint32_t>(f.gcount()) != to_read) return ZLAF_ERR_CORRUPT;
            const uint16_t fmt_tag = rd_u16_le(fmt_buf);
            ch = rd_u16_le(fmt_buf + 2);
            sr = rd_u32_le(fmt_buf + 4);
            block_align = rd_u16_le(fmt_buf + 12);
            bits = rd_u16_le(fmt_buf + 14);
            eff_tag = fmt_tag;
            if (fmt_tag == 0xFFFEu) {
                if (csize32 < 40) return ZLAF_ERR_CORRUPT;
                if (std::memcmp(fmt_buf + 24, WAV_SUBFORMAT_PCM, 16) == 0) {
                    eff_tag = 1;
                }
            }
            const uint64_t remain = (csize32 - to_read) + (csize32 & 1u);
            if (remain > 0) f.seekg(static_cast<std::streamoff>(remain), std::ios::cur);
            offset += static_cast<uint64_t>(csize32) + (csize32 & 1u);
            have_fmt = true;
        } else if (std::memcmp(chdr, "data", 4) == 0) {
            if (!have_fmt) return ZLAF_ERR_CORRUPT;
            if (eff_tag != 1 || ch == 0 || ch > 64 || sr == 0 || sr > 768000u ||
                (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
                return ZLAF_ERR_UNSUPPORTED;
            }
            const uint64_t data_sz = (is_rf64 && csize32 == 0xFFFFFFFFu && have_ds64)
                ? ds64_data_size
                : static_cast<uint64_t>(csize32);
            if (data_sz > file_sz - offset) return ZLAF_ERR_CORRUPT;
            const uint16_t sw = static_cast<uint16_t>(bits / 8);
            const uint32_t fb = static_cast<uint32_t>(ch) * static_cast<uint32_t>(sw);
            if (static_cast<uint32_t>(block_align) != fb || data_sz == 0 || (data_sz % fb) != 0) {
                return ZLAF_ERR_CORRUPT;
            }
            loc.channels = ch;
            loc.sample_width = sw;
            loc.sample_rate = sr;
            loc.data_offset = offset;
            loc.data_bytes = data_sz;
            loc.num_frames = data_sz / fb;
            return ZLAF_OK;
        } else {
            if (offset + csize32 > file_sz) return ZLAF_ERR_CORRUPT;
            const uint64_t skip = static_cast<uint64_t>(csize32) + (csize32 & 1u);
            f.seekg(static_cast<std::streamoff>(skip), std::ios::cur);
            offset += skip;
        }
        if (!f && !f.eof()) return ZLAF_ERR_IO;
    }
    return ZLAF_ERR_CORRUPT;
}

} // namespace

int probe_riff_wav_pcm(const std::filesystem::path &path, WavPcmData &out) {
    out = WavPcmData{};
    std::error_code ec;
    const uint64_t file_sz = std::filesystem::file_size(path, ec);
    if (ec) return ZLAF_ERR_IO;
    std::ifstream f(path, std::ios::binary);
    if (!f) return ZLAF_ERR_IO;

    WavDataLocation loc{};
    int rc = parse_wav_or_rf64_headers(f, file_sz, loc);
    if (rc != ZLAF_OK) return rc;
    out.channels = loc.channels;
    out.sample_width = loc.sample_width;
    out.sample_rate = loc.sample_rate;
    out.num_frames = loc.num_frames;
    return ZLAF_OK;
}

int read_riff_wav_pcm(const std::filesystem::path &path, WavPcmData &out) {
    return read_riff_wav_pcm_slice(path, 0, 0, out);
}

int read_riff_wav_pcm_slice(
    const std::filesystem::path &path,
    uint64_t start_frame,
    uint64_t frame_count,
    WavPcmData &out
) {
    out = WavPcmData{};
    std::error_code ec;
    const uint64_t file_sz = std::filesystem::file_size(path, ec);
    if (ec) return ZLAF_ERR_IO;
    std::ifstream f(path, std::ios::binary);
    if (!f) return ZLAF_ERR_IO;

    WavDataLocation loc{};
    int rc = parse_wav_or_rf64_headers(f, file_sz, loc);
    if (rc != ZLAF_OK) return rc;

    if (start_frame > loc.num_frames) return ZLAF_ERR_INVALID_ARG;
    const uint64_t avail = loc.num_frames - start_frame;
    const uint64_t take = (frame_count == 0) ? avail : std::min(frame_count, avail);
    const uint64_t fb = static_cast<uint64_t>(loc.channels) * static_cast<uint64_t>(loc.sample_width);
    const uint64_t bytes = take * fb;

    if (bytes > 0) {
        const int brc = zlaf_decoder_check_ram_budget(bytes);
        if (brc != ZLAF_OK) return brc;
        out.pcm.resize(static_cast<size_t>(bytes));
        f.seekg(static_cast<std::streamoff>(loc.data_offset + start_frame * fb), std::ios::beg);
        f.read(reinterpret_cast<char *>(out.pcm.data()), static_cast<std::streamsize>(bytes));
        if (!f || static_cast<uint64_t>(f.gcount()) != bytes) {
            out.pcm.clear();
            return ZLAF_ERR_CORRUPT;
        }
    }

    out.channels = loc.channels;
    out.sample_width = loc.sample_width;
    out.sample_rate = loc.sample_rate;
    out.num_frames = take;
    return ZLAF_OK;
}

int write_wav_or_rf64_header(
    uint8_t *out_hdr,
    size_t hdr_cap,
    size_t &out_hdr_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    uint64_t data_bytes,
    bool force_rf64
) {
    out_hdr_len = 0;
    if (!out_hdr || channels == 0 || sample_rate == 0 || sample_width < 1 || sample_width > 4) {
        return ZLAF_ERR_INVALID_ARG;
    }
    const uint16_t block_align = static_cast<uint16_t>(channels * sample_width);
    if (data_bytes % block_align != 0) return ZLAF_ERR_INVALID_ARG;

    const bool use_rf64 = force_rf64 || (data_bytes > 0xFFFFFF00ULL);
    const uint64_t pad = data_bytes & 1ULL;
    const uint64_t sample_count = data_bytes / block_align;

    if (!use_rf64) {
        if (hdr_cap < 44) return ZLAF_ERR_INVALID_ARG;
        const uint32_t riff_sz = static_cast<uint32_t>(36ULL + data_bytes + pad);
        std::memcpy(out_hdr, "RIFF", 4);
        put_u32_le(out_hdr + 4, riff_sz);
        std::memcpy(out_hdr + 8, "WAVE", 4);
        std::memcpy(out_hdr + 12, "fmt ", 4);
        put_u32_le(out_hdr + 16, 16u);
        put_u16_le(out_hdr + 20, 1u);
        put_u16_le(out_hdr + 22, channels);
        put_u32_le(out_hdr + 24, sample_rate);
        put_u32_le(out_hdr + 28, sample_rate * static_cast<uint32_t>(block_align));
        put_u16_le(out_hdr + 32, block_align);
        put_u16_le(out_hdr + 34, static_cast<uint16_t>(sample_width * 8u));
        std::memcpy(out_hdr + 36, "data", 4);
        put_u32_le(out_hdr + 40, static_cast<uint32_t>(data_bytes));
        out_hdr_len = 44;
        return ZLAF_OK;
    }

    // RF64 layout: 12 (RF64/WAVE) + 36 (ds64 chunk: 8+28) + 24 (fmt chunk: 8+16) + 8 (data hdr) = 80 bytes
    if (hdr_cap < 80) return ZLAF_ERR_INVALID_ARG;
    const uint64_t riff_size64 = 72ULL + data_bytes + pad;
    std::memcpy(out_hdr, "RF64", 4);
    put_u32_le(out_hdr + 4, 0xFFFFFFFFu);
    std::memcpy(out_hdr + 8, "WAVE", 4);
    std::memcpy(out_hdr + 12, "ds64", 4);
    put_u32_le(out_hdr + 16, 28u);
    put_u64_le(out_hdr + 20, riff_size64);
    put_u64_le(out_hdr + 28, data_bytes);
    put_u64_le(out_hdr + 36, sample_count);
    put_u32_le(out_hdr + 44, 0u); // table length
    std::memcpy(out_hdr + 48, "fmt ", 4);
    put_u32_le(out_hdr + 52, 16u);
    put_u16_le(out_hdr + 56, 1u);
    put_u16_le(out_hdr + 58, channels);
    put_u32_le(out_hdr + 60, sample_rate);
    put_u32_le(out_hdr + 64, sample_rate * static_cast<uint32_t>(block_align));
    put_u16_le(out_hdr + 68, block_align);
    put_u16_le(out_hdr + 70, static_cast<uint16_t>(sample_width * 8u));
    std::memcpy(out_hdr + 72, "data", 4);
    put_u32_le(out_hdr + 76, 0xFFFFFFFFu);
    out_hdr_len = 80;
    return ZLAF_OK;
}

int write_riff_wav_pcm(
    const std::filesystem::path &path,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const uint8_t *pcm,
    size_t pcm_len,
    bool force_rf64
) {
    uint8_t hdr[80]{};
    size_t hdr_len = 0;
    int rc = write_wav_or_rf64_header(hdr, sizeof(hdr), hdr_len, channels, sample_width, sample_rate, pcm_len, force_rf64);
    if (rc != ZLAF_OK) return rc;

    const size_t pad = pcm_len & 1u;
    std::vector<uint8_t> out;
    out.reserve(hdr_len + pcm_len + pad);
    out.insert(out.end(), hdr, hdr + hdr_len);
    if (pcm && pcm_len > 0) {
        out.insert(out.end(), pcm, pcm + pcm_len);
    }
    if (pad) out.push_back(0);

    int err = ZLAF_OK;
    if (!write_file_bytes_atomic(path, out.data(), out.size(), true, err)) {
        return err;
    }
    return ZLAF_OK;
}

void pcm_bytes_to_int64_interleaved(
    const uint8_t *pcm,
    uint64_t num_frames,
    uint16_t channels,
    uint16_t sample_width,
    std::vector<int64_t> &out
) {
    size_t total = static_cast<size_t>(num_frames) * static_cast<size_t>(channels);
    out.resize(total);
    if (sample_width == 1) {
        for (size_t i = 0; i < total; ++i) {
            out[i] = static_cast<int64_t>(pcm[i]) - 128;
        }
    } else if (sample_width == 2) {
        for (size_t i = 0; i < total; ++i) {
            uint16_t u = static_cast<uint16_t>(pcm[2 * i]) |
                         (static_cast<uint16_t>(pcm[2 * i + 1]) << 8);
            out[i] = static_cast<int64_t>(static_cast<int16_t>(u));
        }
    } else if (sample_width == 3) {
        for (size_t i = 0; i < total; ++i) {
            int32_t v = static_cast<int32_t>(pcm[3 * i]) |
                        (static_cast<int32_t>(pcm[3 * i + 1]) << 8) |
                        (static_cast<int32_t>(pcm[3 * i + 2]) << 16);
            if (v >= 0x800000) v -= 0x1000000;
            out[i] = static_cast<int64_t>(v);
        }
    } else if (sample_width == 4) {
        for (size_t i = 0; i < total; ++i) {
            uint32_t u = static_cast<uint32_t>(pcm[4 * i]) |
                         (static_cast<uint32_t>(pcm[4 * i + 1]) << 8) |
                         (static_cast<uint32_t>(pcm[4 * i + 2]) << 16) |
                         (static_cast<uint32_t>(pcm[4 * i + 3]) << 24);
            out[i] = static_cast<int64_t>(static_cast<int32_t>(u));
        }
    }
}

} // namespace zlaf
