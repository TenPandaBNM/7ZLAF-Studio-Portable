#include "wav_io.hpp"
#include "sha256.hpp"
#include "zlaf/zlaf_core.h"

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

} // namespace

int probe_riff_wav_pcm(const std::filesystem::path &path, WavPcmData &out) {
    out = WavPcmData{};
    std::ifstream f(path, std::ios::binary);
    if (!f) return ZLAF_ERR_IO;

    char riff[4]{};
    uint32_t riff_sz = 0;
    char wave[4]{};
    f.read(riff, 4);
    f.read(reinterpret_cast<char *>(&riff_sz), 4);
    f.read(wave, 4);
    if (!f || std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(wave, "WAVE", 4) != 0) {
        return ZLAF_ERR_UNSUPPORTED;
    }

    bool have_fmt = false;
    uint16_t eff_tag = 0, ch = 0, block_align = 0, bits = 0;
    uint32_t sr = 0;

    while (f) {
        char cid[4]{};
        uint32_t csize = 0;
        f.read(cid, 4);
        f.read(reinterpret_cast<char *>(&csize), 4);
        if (!f) break;

        if (std::memcmp(cid, "fmt ", 4) == 0) {
            if (csize < 16) return ZLAF_ERR_CORRUPT;
            uint16_t fmt_tag = 0;
            f.read(reinterpret_cast<char *>(&fmt_tag), 2);
            f.read(reinterpret_cast<char *>(&ch), 2);
            f.read(reinterpret_cast<char *>(&sr), 4);
            f.seekg(4, std::ios::cur);
            f.read(reinterpret_cast<char *>(&block_align), 2);
            f.read(reinterpret_cast<char *>(&bits), 2);
            eff_tag = fmt_tag;
            if (fmt_tag == 0xFFFEu) {
                if (csize < 40) return ZLAF_ERR_CORRUPT;
                f.seekg(8, std::ios::cur);
                char subfmt[16]{};
                f.read(subfmt, 16);
                if (std::memcmp(subfmt, WAV_SUBFORMAT_PCM, 16) == 0) {
                    eff_tag = 1;
                }
                const uint32_t consumed = 40u;
                if (csize > consumed) {
                    f.seekg(static_cast<std::streamoff>(csize - consumed), std::ios::cur);
                }
            } else {
                const uint32_t remain = (csize > 16u) ? (csize - 16u) : 0u;
                if (remain > 0) {
                    f.seekg(static_cast<std::streamoff>(remain), std::ios::cur);
                }
            }
            if (csize & 1u) {
                f.seekg(1, std::ios::cur);
            }
            have_fmt = true;
        } else if (std::memcmp(cid, "data", 4) == 0) {
            if (!have_fmt) return ZLAF_ERR_CORRUPT;
            if (eff_tag != 1 || ch == 0 || ch > 64 || sr == 0 ||
                (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
                return ZLAF_ERR_UNSUPPORTED;
            }
            const uint16_t sw = static_cast<uint16_t>(bits / 8);
            const uint32_t fb = static_cast<uint32_t>(ch) * static_cast<uint32_t>(sw);
            if (static_cast<uint32_t>(block_align) != fb || csize == 0 || (csize % fb) != 0) {
                return ZLAF_ERR_CORRUPT;
            }
            out.channels = ch;
            out.sample_width = sw;
            out.sample_rate = sr;
            out.num_frames = csize / fb;
            return ZLAF_OK;
        } else {
            const uint32_t pad = csize & 1u;
            f.seekg(static_cast<std::streamoff>(csize) + static_cast<std::streamoff>(pad), std::ios::cur);
        }
        if (!f && !f.eof()) {
            return ZLAF_ERR_IO;
        }
    }
    return ZLAF_ERR_CORRUPT;
}

int read_riff_wav_pcm(const std::filesystem::path &path, WavPcmData &out) {
    out = WavPcmData{};
    std::error_code ec;
    const auto file_sz = std::filesystem::file_size(path, ec);
    if (ec) return ZLAF_ERR_IO;
    if (file_sz < 44) return ZLAF_ERR_CORRUPT;

    std::ifstream f(path, std::ios::binary);
    if (!f) return ZLAF_ERR_IO;

    char hdr[12]{};
    f.read(hdr, 12);
    if (!f || f.gcount() != 12) return ZLAF_ERR_CORRUPT;
    if (std::memcmp(hdr, "RIFF", 4) != 0 || std::memcmp(hdr + 8, "WAVE", 4) != 0) {
        return ZLAF_ERR_UNSUPPORTED;
    }

    bool have_fmt = false;
    uint16_t eff_tag = 0, ch = 0, block_align = 0, bits = 0;
    uint32_t sr = 0;
    uint64_t offset = 12;

    while (offset + 8 <= file_sz) {
        uint8_t chdr[8]{};
        f.read(reinterpret_cast<char *>(chdr), 8);
        if (!f || f.gcount() != 8) break;
        const uint32_t csize = rd_u32_le(chdr + 4);
        offset += 8;
        if (offset + csize > file_sz) return ZLAF_ERR_CORRUPT;

        if (std::memcmp(chdr, "fmt ", 4) == 0) {
            if (csize < 16) return ZLAF_ERR_CORRUPT;
            uint8_t fmt_buf[40]{};
            const uint32_t to_read = (csize >= 40u) ? 40u : 16u;
            f.read(reinterpret_cast<char *>(fmt_buf), to_read);
            if (!f || static_cast<uint32_t>(f.gcount()) != to_read) return ZLAF_ERR_CORRUPT;
            const uint16_t fmt_tag = rd_u16_le(fmt_buf);
            ch = rd_u16_le(fmt_buf + 2);
            sr = rd_u32_le(fmt_buf + 4);
            block_align = rd_u16_le(fmt_buf + 12);
            bits = rd_u16_le(fmt_buf + 14);
            eff_tag = fmt_tag;
            if (fmt_tag == 0xFFFEu) {
                if (csize < 40) return ZLAF_ERR_CORRUPT;
                if (std::memcmp(fmt_buf + 24, WAV_SUBFORMAT_PCM, 16) == 0) {
                    eff_tag = 1;
                }
            }
            const uint32_t remain = csize - to_read + (csize & 1u);
            if (remain > 0) {
                f.seekg(static_cast<std::streamoff>(remain), std::ios::cur);
            }
            offset += static_cast<uint64_t>(csize) + (csize & 1u);
            have_fmt = true;
        } else if (std::memcmp(chdr, "data", 4) == 0) {
            if (!have_fmt) return ZLAF_ERR_CORRUPT;
            if (eff_tag != 1 || ch == 0 || ch > 64 || sr == 0 ||
                (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
                return ZLAF_ERR_UNSUPPORTED;
            }
            const uint16_t sw = static_cast<uint16_t>(bits / 8);
            const uint32_t fb = static_cast<uint32_t>(ch) * static_cast<uint32_t>(sw);
            if (static_cast<uint32_t>(block_align) != fb || csize == 0 || (csize % fb) != 0) {
                return ZLAF_ERR_CORRUPT;
            }
            const int brc = zlaf_decoder_check_ram_budget(csize);
            if (brc != ZLAF_OK) return brc;
            out.pcm.resize(csize);
            f.read(reinterpret_cast<char *>(out.pcm.data()), static_cast<std::streamsize>(csize));
            if (!f || static_cast<uint32_t>(f.gcount()) != csize) {
                out.pcm.clear();
                return ZLAF_ERR_CORRUPT;
            }
            out.channels = ch;
            out.sample_width = sw;
            out.sample_rate = sr;
            out.num_frames = csize / fb;
            return ZLAF_OK;
        } else {
            const uint64_t skip = static_cast<uint64_t>(csize) + (csize & 1u);
            f.seekg(static_cast<std::streamoff>(skip), std::ios::cur);
            offset += skip;
        }
        if (!f && !f.eof()) return ZLAF_ERR_IO;
    }
    return ZLAF_ERR_CORRUPT;
}

int write_riff_wav_pcm(
    const std::filesystem::path &path,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const uint8_t *pcm,
    size_t pcm_len
) {
    if (channels == 0 || sample_rate == 0 || sample_width < 1 || sample_width > 4) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (pcm_len > 0xFFFFFF00ULL) {
        return ZLAF_ERR_UNSUPPORTED;
    }
    uint16_t block_align = static_cast<uint16_t>(channels * sample_width);
    if (pcm_len % block_align != 0) {
        return ZLAF_ERR_INVALID_ARG;
    }
    uint32_t data_sz = static_cast<uint32_t>(pcm_len);
    uint32_t pad = data_sz & 1u;
    uint32_t riff_sz = 36u + data_sz + pad;

    std::vector<uint8_t> out;
    out.reserve(44u + data_sz + pad);
    out.insert(out.end(), {'R', 'I', 'F', 'F'});
    wr_u32_le(out, riff_sz);
    out.insert(out.end(), {'W', 'A', 'V', 'E'});
    out.insert(out.end(), {'f', 'm', 't', ' '});
    wr_u32_le(out, 16u);
    wr_u16_le(out, 1u); /* WAVE_FORMAT_PCM */
    wr_u16_le(out, channels);
    wr_u32_le(out, sample_rate);
    wr_u32_le(out, sample_rate * static_cast<uint32_t>(block_align));
    wr_u16_le(out, block_align);
    wr_u16_le(out, static_cast<uint16_t>(sample_width * 8u));
    out.insert(out.end(), {'d', 'a', 't', 'a'});
    wr_u32_le(out, data_sz);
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
