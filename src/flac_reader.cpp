#include "flac_reader.hpp"

#include "sha256.hpp"
#include "wav_io.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <vector>

namespace zlaf::flac {

namespace {

inline uint16_t rd_u16_be(const uint8_t *p) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
inline uint32_t rd_u24_be(const uint8_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 16) |
           (static_cast<uint32_t>(p[1]) << 8) |
           static_cast<uint32_t>(p[2]);
}
inline uint32_t rd_u32_be(const uint8_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}
inline uint32_t rd_u32_le(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline uint64_t rd_u64_be(const uint8_t *p) noexcept {
    return (static_cast<uint64_t>(rd_u32_be(p)) << 32) | rd_u32_be(p + 4);
}

std::string to_lower(std::string_view sv) {
    std::string out(sv);
    for (char &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

uint8_t crc8_flac(const uint8_t *data, size_t len) noexcept {
    uint8_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80u) ? static_cast<uint8_t>((crc << 1) ^ 0x07u) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

uint16_t crc16_flac(const uint8_t *data, size_t len) noexcept {
    uint16_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x8000u) ? static_cast<uint16_t>((crc << 1) ^ 0x8005u) : static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}

class BitReader {
public:
    BitReader(const uint8_t *data, size_t len, size_t start_pos = 0) noexcept
        : data_(data), len_(len), pos_(start_pos) {}

    size_t byte_pos() const noexcept { return pos_; }
    size_t bits_remaining() const noexcept {
        if (pos_ >= len_) return 0;
        return (len_ - pos_) * 8 - bit_off_;
    }

    bool read_bits(uint32_t n, uint64_t &out) noexcept {
        out = 0;
        if (n == 0) return true;
        if (n > 64 || bits_remaining() < n) return false;
        while (n > 0) {
            const uint32_t avail = 8 - static_cast<uint32_t>(bit_off_);
            const uint32_t take = std::min(n, avail);
            const uint32_t shift = avail - take;
            const uint64_t mask = (take == 8) ? 0xFFULL : ((1ULL << take) - 1ULL);
            out = (out << take) | ((static_cast<uint64_t>(data_[pos_]) >> shift) & mask);
            bit_off_ += take;
            if (bit_off_ == 8) {
                bit_off_ = 0;
                ++pos_;
            }
            n -= take;
        }
        return true;
    }

    bool read_sbits(uint32_t n, int64_t &out) noexcept {
        uint64_t u = 0;
        if (!read_bits(n, u)) return false;
        if (n > 0 && n < 64 && (u & (1ULL << (n - 1)))) {
            u |= (~0ULL << n);
        }
        out = static_cast<int64_t>(u);
        return true;
    }

    bool read_unary(uint64_t &out) noexcept {
        out = 0;
        for (;;) {
            if (pos_ >= len_) return false;
            const uint8_t b = data_[pos_];
            const uint32_t avail = 8 - static_cast<uint32_t>(bit_off_);
            const uint8_t shifted = static_cast<uint8_t>((b << bit_off_) & 0xFFu);
            if (shifted == 0) {
                out += avail;
                bit_off_ = 0;
                ++pos_;
                if (out > (1ULL << 26)) return false;
                continue;
            }
            uint32_t zeros = 0;
            uint8_t mask = 0x80u;
            while ((shifted & mask) == 0 && zeros < avail) {
                ++zeros;
                mask >>= 1u;
            }
            out += zeros;
            bit_off_ += zeros + 1;
            if (bit_off_ >= 8) {
                bit_off_ -= 8;
                ++pos_;
            }
            return true;
        }
    }

    bool read_utf8_uint(uint64_t &out) noexcept {
        uint64_t first = 0;
        if (!read_bits(8, first)) return false;
        if ((first & 0x80u) == 0) {
            out = first;
            return true;
        }
        int extra = 0;
        uint64_t v = 0;
        if ((first & 0xE0u) == 0xC0u) { extra = 1; v = first & 0x1Fu; }
        else if ((first & 0xF0u) == 0xE0u) { extra = 2; v = first & 0x0Fu; }
        else if ((first & 0xF8u) == 0xF0u) { extra = 3; v = first & 0x07u; }
        else if ((first & 0xFCu) == 0xF8u) { extra = 4; v = first & 0x03u; }
        else if ((first & 0xFEu) == 0xFCu) { extra = 5; v = first & 0x01u; }
        else if (first == 0xFEu) { extra = 6; v = 0; }
        else return false;

        for (int i = 0; i < extra; ++i) {
            uint64_t cont = 0;
            if (!read_bits(8, cont) || (cont & 0xC0u) != 0x80u) return false;
            v = (v << 6) | (cont & 0x3Fu);
        }
        out = v;
        return true;
    }

    void align_byte() noexcept {
        if (bit_off_ != 0) {
            bit_off_ = 0;
            ++pos_;
        }
    }

private:
    const uint8_t *data_;
    size_t len_;
    size_t pos_;
    size_t bit_off_ = 0;
};

void parse_vorbis_comment_block(const uint8_t *p, size_t len, FlacDecoded &out) {
    if (len < 8) return;
    size_t pos = 0;
    uint32_t vlen = rd_u32_le(p + pos); pos += 4;
    if (pos + vlen + 4 > len) return;
    pos += vlen;
    uint32_t count = rd_u32_le(p + pos); pos += 4;
    for (uint32_t i = 0; i < count && pos + 4 <= len; ++i) {
        uint32_t clen = rd_u32_le(p + pos); pos += 4;
        if (pos + clen > len) break;
        std::string_view sv(reinterpret_cast<const char *>(p + pos), clen);
        pos += clen;
        size_t eq = sv.find('=');
        if (eq == std::string_view::npos || eq == 0) continue;
        std::string k = to_lower(sv.substr(0, eq));
        std::string v(sv.substr(eq + 1));
        if (k == "title" && out.title.empty()) out.title = v;
        else if (k == "artist" && out.artist.empty()) out.artist = v;
        else if (k == "album" && out.album.empty()) out.album = v;
        else if (k == "albumartist" && out.album_artist.empty()) out.album_artist = v;
        else if ((k == "date" || k == "year") && out.date.empty()) out.date = v;
        else if (k == "genre" && out.genre.empty()) out.genre = v;
        else if ((k == "tracknumber" || k == "track") && out.track_number.empty()) out.track_number = v;
        else if (k == "isrc" && out.isrc.empty()) out.isrc = v;
    }
}

void parse_picture_block(const uint8_t *p, size_t len, FlacDecoded &out) {
    if (!out.artwork_bytes.empty() || len < 32) return;
    size_t pos = 4; // picture type
    uint32_t mime_len = rd_u32_be(p + pos); pos += 4;
    if (pos + mime_len + 4 > len) return;
    std::string mime(reinterpret_cast<const char *>(p + pos), mime_len);
    pos += mime_len;
    uint32_t desc_len = rd_u32_be(p + pos); pos += 4;
    if (pos + desc_len + 20 > len) return;
    pos += desc_len + 16; // w, h, depth, colors
    uint32_t dlen = rd_u32_be(p + pos); pos += 4;
    if (pos + dlen > len || dlen == 0) return;
    out.artwork_bytes.assign(p + pos, p + pos + dlen);
    out.artwork_mime = mime.empty() ? detect_image_mime(out.artwork_bytes.data(), dlen) : mime;
}

bool decode_residuals(
    BitReader &br,
    uint32_t block_size,
    uint32_t pred_order,
    std::vector<int64_t> &res_out
) {
    uint64_t method = 0;
    if (!br.read_bits(2, method) || method > 1) return false;
    const uint32_t param_bits = (method == 0) ? 4u : 5u;
    const uint32_t escape_val = (method == 0) ? 15u : 31u;

    uint64_t part_order = 0;
    if (!br.read_bits(4, part_order)) return false;
    const uint32_t num_parts = 1u << static_cast<uint32_t>(part_order);
    if (num_parts == 0 || (block_size % num_parts) != 0) return false;
    const uint32_t part_len = block_size / num_parts;
    if (pred_order > part_len) return false;

    const size_t total_res = block_size - pred_order;
    res_out.assign(total_res, 0);
    size_t out_idx = 0;

    for (uint32_t p = 0; p < num_parts; ++p) {
        const uint32_t samples = (p == 0) ? (part_len - pred_order) : part_len;
        uint64_t k = 0;
        if (!br.read_bits(param_bits, k)) return false;
        if (k == escape_val) {
            uint64_t raw_bits = 0;
            if (!br.read_bits(5, raw_bits)) return false;
            for (uint32_t s = 0; s < samples; ++s) {
                int64_t v = 0;
                if (raw_bits > 0 && !br.read_sbits(static_cast<uint32_t>(raw_bits), v)) return false;
                res_out[out_idx++] = v;
            }
        } else {
            for (uint32_t s = 0; s < samples; ++s) {
                uint64_t q = 0;
                if (!br.read_unary(q)) return false;
                uint64_t rem = 0;
                if (k > 0 && !br.read_bits(static_cast<uint32_t>(k), rem)) return false;
                const uint64_t u = (q << k) | rem;
                res_out[out_idx++] = (u & 1ULL)
                    ? -static_cast<int64_t>(u >> 1) - 1
                    : static_cast<int64_t>(u >> 1);
            }
        }
    }
    return true;
}

bool decode_subframe(
    BitReader &br,
    uint32_t block_size,
    uint32_t bps,
    std::vector<int64_t> &out
) {
    out.assign(block_size, 0);
    uint64_t pad = 0, stype = 0, wasted_flag = 0;
    if (!br.read_bits(1, pad) || pad != 0) return false;
    if (!br.read_bits(6, stype)) return false;
    if (!br.read_bits(1, wasted_flag)) return false;

    uint32_t wasted = 0;
    if (wasted_flag) {
        uint64_t w_zeros = 0;
        if (!br.read_unary(w_zeros)) return false;
        wasted = static_cast<uint32_t>(w_zeros + 1);
        if (wasted >= bps) return false;
    }
    const uint32_t eff_bps = bps - wasted;

    if (stype == 0) { // CONSTANT
        int64_t v = 0;
        if (!br.read_sbits(eff_bps, v)) return false;
        std::fill(out.begin(), out.end(), v);
    } else if (stype == 1) { // VERBATIM
        for (uint32_t i = 0; i < block_size; ++i) {
            if (!br.read_sbits(eff_bps, out[i])) return false;
        }
    } else if (stype >= 8 && stype <= 12) { // FIXED
        const uint32_t order = static_cast<uint32_t>(stype - 8);
        if (order > block_size) return false;
        for (uint32_t i = 0; i < order; ++i) {
            if (!br.read_sbits(eff_bps, out[i])) return false;
        }
        std::vector<int64_t> res;
        if (!decode_residuals(br, block_size, order, res)) return false;
        for (uint32_t i = order; i < block_size; ++i) {
            int64_t pred = 0;
            switch (order) {
                case 0: pred = 0; break;
                case 1: pred = out[i - 1]; break;
                case 2: pred = 2 * out[i - 1] - out[i - 2]; break;
                case 3: pred = 3 * out[i - 1] - 3 * out[i - 2] + out[i - 3]; break;
                case 4: pred = 4 * out[i - 1] - 6 * out[i - 2] + 4 * out[i - 3] - out[i - 4]; break;
            }
            out[i] = pred + res[i - order];
        }
    } else if (stype >= 32 && stype <= 63) { // LPC
        const uint32_t order = static_cast<uint32_t>(stype - 31);
        if (order > block_size) return false;
        for (uint32_t i = 0; i < order; ++i) {
            if (!br.read_sbits(eff_bps, out[i])) return false;
        }
        uint64_t prec_raw = 0;
        if (!br.read_bits(4, prec_raw) || prec_raw == 15) return false;
        const uint32_t qlp_prec = static_cast<uint32_t>(prec_raw + 1);
        int64_t shift_s = 0;
        if (!br.read_sbits(5, shift_s)) return false;
        if (shift_s < 0) return false;
        const uint32_t qlp_shift = static_cast<uint32_t>(shift_s);
        int64_t coeff[32]{};
        for (uint32_t j = 0; j < order; ++j) {
            if (!br.read_sbits(qlp_prec, coeff[j])) return false;
        }
        std::vector<int64_t> res;
        if (!decode_residuals(br, block_size, order, res)) return false;
        for (uint32_t i = order; i < block_size; ++i) {
            int64_t sum = 0;
            for (uint32_t j = 0; j < order; ++j) {
                sum += coeff[j] * out[i - 1 - j];
            }
            out[i] = (sum >> qlp_shift) + res[i - order];
        }
    } else {
        return false;
    }

    if (wasted > 0) {
        for (uint32_t i = 0; i < block_size; ++i) {
            out[i] = static_cast<int64_t>(static_cast<uint64_t>(out[i]) << wasted);
        }
    }
    return true;
}

bool parse_metadata(
    const std::vector<uint8_t> &raw,
    size_t &audio_start_out,
    FlacDecoded &out,
    std::vector<FlacSeekPoint> &seek_table
) {
    if (raw.size() < 42 || std::memcmp(raw.data(), "fLaC", 4) != 0) return false;
    size_t pos = 4;
    bool have_streaminfo = false;
    bool is_last = false;

    while (!is_last && pos + 4 <= raw.size()) {
        const uint8_t hdr = raw[pos];
        is_last = (hdr & 0x80u) != 0;
        const uint8_t btype = hdr & 0x7Fu;
        const uint32_t blen = rd_u24_be(raw.data() + pos + 1);
        pos += 4;
        if (blen > raw.size() - pos) return false;
        const uint8_t *blk = raw.data() + pos;

        if (btype == 0) { // STREAMINFO
            if (blen < 34) return false;
            out.info.min_block_size = rd_u16_be(blk);
            out.info.max_block_size = rd_u16_be(blk + 2);
            out.info.min_frame_size = rd_u24_be(blk + 4);
            out.info.max_frame_size = rd_u24_be(blk + 7);
            const uint64_t pack = rd_u64_be(blk + 10);
            out.info.sample_rate = static_cast<uint32_t>((pack >> 44) & 0xFFFFFu);
            out.info.channels = static_cast<uint8_t>(((pack >> 41) & 0x07u) + 1);
            out.info.bits_per_sample = static_cast<uint8_t>(((pack >> 36) & 0x1Fu) + 1);
            out.info.total_samples = pack & 0xFFFFFFFFFULL;
            std::memcpy(out.info.md5, blk + 18, 16);
            have_streaminfo = true;
        } else if (btype == 3) { // SEEKTABLE
            for (size_t off = 0; off + 18 <= blen; off += 18) {
                uint64_t sn = rd_u64_be(blk + off);
                if (sn == 0xFFFFFFFFFFFFFFFFULL) continue; // placeholder
                FlacSeekPoint sp;
                sp.sample_number = sn;
                sp.stream_offset = rd_u64_be(blk + off + 8);
                sp.num_samples = rd_u16_be(blk + off + 16);
                seek_table.push_back(sp);
            }
        } else if (btype == 4) { // VORBIS_COMMENT
            parse_vorbis_comment_block(blk, blen, out);
        } else if (btype == 6) { // PICTURE
            parse_picture_block(blk, blen, out);
        }
        pos += blen;
    }

    if (!have_streaminfo || out.info.sample_rate == 0 ||
        out.info.channels < 1 || out.info.channels > 8 ||
        (out.info.bits_per_sample != 8 && out.info.bits_per_sample != 16 &&
         out.info.bits_per_sample != 24 && out.info.bits_per_sample != 32)) {
        return false;
    }
    audio_start_out = pos;
    return true;
}

} // namespace

int probe_file(const std::filesystem::path &path, FlacStreamInfo &out_info) {
    out_info = FlacStreamInfo{};
    std::ifstream f(path, std::ios::binary);
    if (!f) return ZLAF_ERR_IO;
    uint8_t hdr[42]{};
    f.read(reinterpret_cast<char *>(hdr), 42);
    if (!f || f.gcount() < 42 || std::memcmp(hdr, "fLaC", 4) != 0) return ZLAF_ERR_CORRUPT;
    if ((hdr[4] & 0x7Fu) != 0) return ZLAF_ERR_CORRUPT;
    const uint32_t blen = rd_u24_be(hdr + 5);
    if (blen < 34) return ZLAF_ERR_CORRUPT;
    const uint8_t *blk = hdr + 8;
    out_info.min_block_size = rd_u16_be(blk);
    out_info.max_block_size = rd_u16_be(blk + 2);
    out_info.min_frame_size = rd_u24_be(blk + 4);
    out_info.max_frame_size = rd_u24_be(blk + 7);
    const uint64_t pack = rd_u64_be(blk + 10);
    out_info.sample_rate = static_cast<uint32_t>((pack >> 44) & 0xFFFFFu);
    out_info.channels = static_cast<uint8_t>(((pack >> 41) & 0x07u) + 1);
    out_info.bits_per_sample = static_cast<uint8_t>(((pack >> 36) & 0x1Fu) + 1);
    out_info.total_samples = pack & 0xFFFFFFFFFULL;
    std::memcpy(out_info.md5, blk + 18, 16);
    if (out_info.sample_rate == 0 || out_info.channels < 1 || out_info.channels > 8) {
        return ZLAF_ERR_CORRUPT;
    }
    return ZLAF_OK;
}

int decode_file(
    const std::filesystem::path &path,
    uint64_t start_frame,
    uint64_t frame_count,
    FlacDecoded &out,
    volatile int *cancel_flag,
    std::string *err_out
) {
    out = FlacDecoded{};
    std::vector<uint8_t> raw;
    if (!read_file_bytes(path, raw)) {
        if (err_out) *err_out = "Failed to read FLAC file.";
        return ZLAF_ERR_IO;
    }

    size_t audio_start = 0;
    std::vector<FlacSeekPoint> seek_table;
    if (!parse_metadata(raw, audio_start, out, seek_table)) {
        if (err_out) *err_out = "Invalid or unsupported FLAC STREAMINFO metadata.";
        return ZLAF_ERR_CORRUPT;
    }

    const uint16_t sw = static_cast<uint16_t>(out.info.bits_per_sample / 8);
    out.sample_width = sw;
    const uint64_t ch = out.info.channels;
    const size_t frame_bytes = static_cast<size_t>(ch) * sw;

    // Positional seek using SEEKTABLE if available
    size_t pos = audio_start;
    uint64_t cur_sample = 0;
    if (start_frame > 0 && !seek_table.empty()) {
        for (const auto &sp : seek_table) {
            if (sp.sample_number <= start_frame && audio_start + sp.stream_offset < raw.size()) {
                pos = audio_start + static_cast<size_t>(sp.stream_offset);
                cur_sample = sp.sample_number;
            }
        }
    }

    const uint64_t end_frame = (frame_count == 0)
        ? (out.info.total_samples > 0 ? out.info.total_samples : UINT64_MAX)
        : (start_frame + frame_count);

    if (out.info.total_samples > 0 && start_frame >= out.info.total_samples) {
        return ZLAF_OK;
    }

    std::vector<std::vector<int64_t>> sub_ch(out.info.channels);

    while (pos + 6 < raw.size()) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        if (cur_sample >= end_frame) break;

        // Sync code: 0xFFF8 or 0xFFF9 (14-bit sync 0b11111111111110 + reserved 0 + blocking strategy)
        if (raw[pos] != 0xFFu || (raw[pos + 1] & 0xFEu) != 0xF8u) {
            ++pos;
            continue;
        }
        const size_t frame_start = pos;
        BitReader br(raw.data(), raw.size(), pos);
        uint64_t sync = 0, reserved = 0, blocking = 0;
        uint64_t bs_code = 0, sr_code = 0, ch_assign = 0, bps_code = 0, rsv2 = 0;
        if (!br.read_bits(14, sync) || !br.read_bits(1, reserved) || !br.read_bits(1, blocking) ||
            !br.read_bits(4, bs_code) || !br.read_bits(4, sr_code) ||
            !br.read_bits(4, ch_assign) || !br.read_bits(3, bps_code) ||
            !br.read_bits(1, rsv2) || rsv2 != 0) {
            if (err_out) *err_out = "Corrupt FLAC frame header.";
            return ZLAF_ERR_CORRUPT;
        }

        uint64_t coded_num = 0;
        if (!br.read_utf8_uint(coded_num)) return ZLAF_ERR_CORRUPT;

        uint32_t block_size = 0;
        if (bs_code == 1) block_size = 192;
        else if (bs_code >= 2 && bs_code <= 5) block_size = 576u << static_cast<uint32_t>(bs_code - 2);
        else if (bs_code == 6) { uint64_t v = 0; if (!br.read_bits(8, v)) return ZLAF_ERR_CORRUPT; block_size = static_cast<uint32_t>(v + 1); }
        else if (bs_code == 7) { uint64_t v = 0; if (!br.read_bits(16, v)) return ZLAF_ERR_CORRUPT; block_size = static_cast<uint32_t>(v + 1); }
        else if (bs_code >= 8 && bs_code <= 15) block_size = 256u << static_cast<uint32_t>(bs_code - 8);
        else return ZLAF_ERR_CORRUPT;

        uint32_t sample_rate = out.info.sample_rate;
        if (sr_code == 12) { uint64_t v = 0; if (!br.read_bits(8, v)) return ZLAF_ERR_CORRUPT; sample_rate = static_cast<uint32_t>(v * 1000); }
        else if (sr_code == 13) { uint64_t v = 0; if (!br.read_bits(16, v)) return ZLAF_ERR_CORRUPT; sample_rate = static_cast<uint32_t>(v); }
        else if (sr_code == 14) { uint64_t v = 0; if (!br.read_bits(16, v)) return ZLAF_ERR_CORRUPT; sample_rate = static_cast<uint32_t>(v * 10); }
        (void)sample_rate;

        uint32_t frame_bps = out.info.bits_per_sample;
        if (bps_code == 1) frame_bps = 8;
        else if (bps_code == 2) frame_bps = 12;
        else if (bps_code == 4) frame_bps = 16;
        else if (bps_code == 5) frame_bps = 20;
        else if (bps_code == 6) frame_bps = 24;
        else if (bps_code == 7) frame_bps = 32;

        const size_t hdr_end = br.byte_pos();
        uint64_t hdr_crc = 0;
        if (!br.read_bits(8, hdr_crc)) return ZLAF_ERR_CORRUPT;
        if (crc8_flac(raw.data() + frame_start, hdr_end - frame_start) != static_cast<uint8_t>(hdr_crc)) {
            if (err_out) *err_out = "FLAC frame header CRC-8 mismatch.";
            return ZLAF_ERR_CORRUPT;
        }

        const uint64_t frame_first_sample = blocking ? coded_num : (coded_num * block_size);
        if (out.info.max_block_size > 0 && frame_first_sample != cur_sample && cur_sample == 0) {
            cur_sample = frame_first_sample;
        } else if (blocking) {
            cur_sample = coded_num;
        }

        // Decode subframes
        const uint8_t nch = out.info.channels;
        for (uint8_t c = 0; c < nch; ++c) {
            uint32_t sbps = frame_bps;
            if ((ch_assign == 8 && c == 1) ||
                (ch_assign == 9 && c == 0) ||
                (ch_assign == 10 && c == 1)) {
                sbps = frame_bps + 1;
            }
            if (!decode_subframe(br, block_size, sbps, sub_ch[c])) {
                if (err_out) *err_out = "Corrupt FLAC subframe payload.";
                return ZLAF_ERR_CORRUPT;
            }
        }

        br.align_byte();
        const size_t footer_pos = br.byte_pos();
        if (footer_pos + 2 > raw.size()) return ZLAF_ERR_CORRUPT;
        const uint16_t stored_crc16 = rd_u16_be(raw.data() + footer_pos);
        const uint16_t calc_crc16 = crc16_flac(raw.data() + frame_start, footer_pos - frame_start);
        if (stored_crc16 != calc_crc16) {
            if (err_out) *err_out = "FLAC frame CRC-16 mismatch.";
            return ZLAF_ERR_CORRUPT;
        }
        pos = footer_pos + 2;

        // Stereo decorrelation (RFC 9639)
        if (nch == 2) {
            if (ch_assign == 8) { // Left-side
                for (uint32_t i = 0; i < block_size; ++i) {
                    sub_ch[1][i] = sub_ch[0][i] - sub_ch[1][i];
                }
            } else if (ch_assign == 9) { // Right-side
                for (uint32_t i = 0; i < block_size; ++i) {
                    sub_ch[0][i] = sub_ch[0][i] + sub_ch[1][i];
                }
            } else if (ch_assign == 10) { // Mid-side
                for (uint32_t i = 0; i < block_size; ++i) {
                    int64_t mid = sub_ch[0][i];
                    int64_t side = sub_ch[1][i];
                    mid = (mid << 1) | (side & 1);
                    sub_ch[0][i] = (mid + side) >> 1;
                    sub_ch[1][i] = (mid - side) >> 1;
                }
            }
        }

        // Emit slice overlapping [start_frame, end_frame)
        const uint64_t frame_end_sample = cur_sample + block_size;
        if (frame_end_sample > start_frame && cur_sample < end_frame) {
            const uint64_t slice_lo = std::max(cur_sample, start_frame);
            const uint64_t slice_hi = std::min(frame_end_sample, end_frame);
            const uint32_t i0 = static_cast<uint32_t>(slice_lo - cur_sample);
            const uint32_t i1 = static_cast<uint32_t>(slice_hi - cur_sample);
            const size_t add_bytes = static_cast<size_t>(i1 - i0) * frame_bytes;

            const uint64_t next_total = static_cast<uint64_t>(out.pcm.size()) + add_bytes;
            if (zlaf_decoder_check_ram_budget(next_total) != ZLAF_OK) {
                if (err_out) *err_out = "Decoder RAM budget exceeded while decoding FLAC.";
                return ZLAF_ERR_OOM;
            }
            const size_t old_sz = out.pcm.size();
            out.pcm.resize(old_sz + add_bytes);
            uint8_t *dst = out.pcm.data() + old_sz;
            for (uint32_t i = i0; i < i1; ++i) {
                for (uint8_t c = 0; c < nch; ++c) {
                    int64_t v = sub_ch[c][i];
                    if (sw == 1) {
                        // Signed int8 [-128..127] for universal decoder consistency
                        dst[0] = static_cast<uint8_t>(static_cast<int8_t>(v));
                    } else {
                        write_one_pcm_sample(dst, v, sw);
                    }
                    dst += sw;
                }
            }
        }
        cur_sample = frame_end_sample;
    }

    return ZLAF_OK;
}

} // namespace zlaf::flac
