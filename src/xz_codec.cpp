#include "xz_codec.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <lzma.h>

static_assert(
    LZMA_VERSION >= 50080052,
    "Security floor: liblzma >= 5.8.5 (LZMA_VERSION >= 50080052) is required."
);

namespace zlaf {

namespace {

struct LzmaStreamGuard {
    lzma_stream *strm = nullptr;
    explicit LzmaStreamGuard(lzma_stream *s) noexcept : strm(s) {}
    ~LzmaStreamGuard() {
        if (strm) {
            lzma_end(strm);
        }
    }
    LzmaStreamGuard(const LzmaStreamGuard &) = delete;
    LzmaStreamGuard &operator=(const LzmaStreamGuard &) = delete;
};

} // namespace

int xz_decompress(
    const uint8_t *src,
    size_t src_len,
    std::vector<uint8_t> &dst,
    volatile int *cancel_flag,
    uint64_t memlimit_bytes,
    size_t max_output_bytes
) {
    dst.clear();
    if (!src || src_len == 0) return ZLAF_OK;
    if (memlimit_bytes == 0) memlimit_bytes = kDefaultXzMemLimitBytes;

    lzma_stream strm = LZMA_STREAM_INIT;
    LzmaStreamGuard guard(&strm);
    lzma_ret ret = lzma_stream_decoder(&strm, memlimit_bytes, LZMA_CONCATENATED);
    if (ret != LZMA_OK) {
        return (ret == LZMA_MEM_ERROR) ? ZLAF_ERR_OOM : ZLAF_ERR_CORRUPT;
    }

    strm.next_in = src;
    strm.avail_in = src_len;
    std::vector<uint8_t> chunk(131072);

    int status = ZLAF_OK;
    for (;;) {
        if (cancel_flag && *cancel_flag) {
            status = ZLAF_ERR_CANCELLED;
            break;
        }
        strm.next_out = chunk.data();
        strm.avail_out = chunk.size();
        lzma_action action = (strm.avail_in == 0) ? LZMA_FINISH : LZMA_RUN;
        ret = lzma_code(&strm, action);
        size_t produced = chunk.size() - strm.avail_out;
        if (produced > 0) {
            if (produced > max_output_bytes || dst.size() > max_output_bytes - produced) {
                dst.clear();
                status = ZLAF_ERR_CORRUPT;
                break;
            }
            dst.insert(dst.end(), chunk.data(), chunk.data() + produced);
        }
        if (ret == LZMA_STREAM_END) {
            break;
        }
        if (ret != LZMA_OK) {
            status = (ret == LZMA_MEM_ERROR) ? ZLAF_ERR_OOM : ZLAF_ERR_CORRUPT;
            break;
        }
    }

    return status;
}

int xz_compress_bounded(
    const uint8_t *src,
    size_t src_len,
    uint32_t preset,
    uint32_t nice_len,
    uint32_t depth,
    uint32_t max_dict,
    uint32_t lc,
    uint32_t lp,
    uint32_t pb,
    uint32_t delta_dist,
    std::vector<uint8_t> &dst,
    volatile int *cancel_flag
) {
    dst.clear();
    if (!src || src_len == 0) return ZLAF_OK;

    uint32_t dict = 65536u;
    while (dict < src_len && dict < max_dict) {
        dict <<= 1u;
    }
    dict = std::min(dict, std::max<uint32_t>(4096u, max_dict));

    lzma_options_lzma opt_lzma{};
    if (lzma_lzma_preset(&opt_lzma, preset)) {
        return ZLAF_ERR_INVALID_ARG;
    }
    opt_lzma.dict_size = dict;
    opt_lzma.lc = lc;
    opt_lzma.lp = lp;
    opt_lzma.pb = pb;
    opt_lzma.nice_len = std::clamp<uint32_t>(nice_len, 8u, 273u);
    opt_lzma.mf = LZMA_MF_BT4;
    if (depth > 0) {
        opt_lzma.depth = depth;
    }

    lzma_options_delta opt_delta{};
    lzma_filter filters[3]{};
    size_t f_idx = 0;
    if (delta_dist > 0) {
        opt_delta.type = LZMA_DELTA_TYPE_BYTE;
        opt_delta.dist = std::clamp<uint32_t>(delta_dist, 1u, 256u);
        filters[f_idx].id = LZMA_FILTER_DELTA;
        filters[f_idx].options = &opt_delta;
        ++f_idx;
    }
    filters[f_idx].id = LZMA_FILTER_LZMA2;
    filters[f_idx].options = &opt_lzma;
    ++f_idx;
    filters[f_idx].id = LZMA_VLI_UNKNOWN;
    filters[f_idx].options = nullptr;

    lzma_stream strm = LZMA_STREAM_INIT;
    LzmaStreamGuard guard(&strm);
    lzma_ret ret = lzma_stream_encoder(&strm, filters, LZMA_CHECK_CRC64);
    if (ret != LZMA_OK) {
        return (ret == LZMA_MEM_ERROR) ? ZLAF_ERR_OOM : ZLAF_ERR_INVALID_ARG;
    }

    dst.reserve(std::min<size_t>(src_len + 1024, std::max<size_t>(4096, src_len / 2)));
    std::vector<uint8_t> chunk(131072);
    size_t pos = 0;
    constexpr size_t STEP = 262144;
    int status = ZLAF_OK;

    for (;;) {
        if (cancel_flag && *cancel_flag) {
            status = ZLAF_ERR_CANCELLED;
            break;
        }
        if (strm.avail_in == 0 && pos < src_len) {
            size_t take = std::min(STEP, src_len - pos);
            strm.next_in = src + pos;
            strm.avail_in = take;
            pos += take;
        }
        strm.next_out = chunk.data();
        strm.avail_out = chunk.size();
        lzma_action action = (pos >= src_len && strm.avail_in == 0) ? LZMA_FINISH : LZMA_RUN;
        ret = lzma_code(&strm, action);
        size_t produced = chunk.size() - strm.avail_out;
        if (produced > 0) {
            dst.insert(dst.end(), chunk.data(), chunk.data() + produced);
        }
        if (ret == LZMA_STREAM_END) {
            break;
        }
        if (ret != LZMA_OK) {
            status = (ret == LZMA_MEM_ERROR) ? ZLAF_ERR_OOM : ZLAF_ERR_CORRUPT;
            break;
        }
    }

    return status;
}

} // namespace zlaf
