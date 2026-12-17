#include "logic/studio_image_blur.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace zlaf::studio {

namespace {

constexpr uint32_t kMaxSourceEdge = 16384u;
constexpr uint32_t kBackdropMaxEdge = 512u;
constexpr uint8_t kZeroAlphaFallbackR = 18u;
constexpr uint8_t kZeroAlphaFallbackG = 28u;
constexpr uint8_t kZeroAlphaFallbackB = 38u;

void separable_box_blur_3pass(std::vector<uint8_t> &pix, uint32_t w, uint32_t h, int radius) {
    if (radius <= 0 || w == 0 || h == 0) {
        return;
    }
    const int max_w = static_cast<int>(w) - 1;
    const int max_h = static_cast<int>(h) - 1;
    const int diam = 2 * radius + 1;
    const int half = diam / 2;
    std::vector<uint8_t> tmp(pix.size());

    for (int pass = 0; pass < 3; ++pass) {
        /* Horizontal pass: pix -> tmp */
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t *row = pix.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
            uint8_t *out_row = tmp.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
            int sr = 0;
            int sg = 0;
            int sb = 0;
            for (int k = -radius; k <= radius; ++k) {
                const uint32_t cx = static_cast<uint32_t>(std::clamp(k, 0, max_w));
                const uint8_t *p = row + static_cast<size_t>(cx) * 4u;
                sr += p[0];
                sg += p[1];
                sb += p[2];
            }
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t *dst = out_row + static_cast<size_t>(x) * 4u;
                dst[0] = static_cast<uint8_t>((sr + half) / diam);
                dst[1] = static_cast<uint8_t>((sg + half) / diam);
                dst[2] = static_cast<uint8_t>((sb + half) / diam);
                dst[3] = 255u;

                const uint32_t left_x =
                    static_cast<uint32_t>(std::clamp(static_cast<int>(x) - radius, 0, max_w));
                const uint32_t right_x =
                    static_cast<uint32_t>(std::clamp(static_cast<int>(x) + radius + 1, 0, max_w));
                const uint8_t *pl = row + static_cast<size_t>(left_x) * 4u;
                const uint8_t *pr = row + static_cast<size_t>(right_x) * 4u;
                sr += static_cast<int>(pr[0]) - static_cast<int>(pl[0]);
                sg += static_cast<int>(pr[1]) - static_cast<int>(pl[1]);
                sb += static_cast<int>(pr[2]) - static_cast<int>(pl[2]);
            }
        }

        /* Vertical pass: tmp -> pix */
        for (uint32_t x = 0; x < w; ++x) {
            int sr = 0;
            int sg = 0;
            int sb = 0;
            for (int k = -radius; k <= radius; ++k) {
                const uint32_t cy = static_cast<uint32_t>(std::clamp(k, 0, max_h));
                const uint8_t *p =
                    tmp.data() + (static_cast<size_t>(cy) * static_cast<size_t>(w) + x) * 4u;
                sr += p[0];
                sg += p[1];
                sb += p[2];
            }
            for (uint32_t y = 0; y < h; ++y) {
                uint8_t *dst =
                    pix.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + x) * 4u;
                dst[0] = static_cast<uint8_t>((sr + half) / diam);
                dst[1] = static_cast<uint8_t>((sg + half) / diam);
                dst[2] = static_cast<uint8_t>((sb + half) / diam);
                dst[3] = 255u;

                const uint32_t top_y =
                    static_cast<uint32_t>(std::clamp(static_cast<int>(y) - radius, 0, max_h));
                const uint32_t bot_y =
                    static_cast<uint32_t>(std::clamp(static_cast<int>(y) + radius + 1, 0, max_h));
                const uint8_t *pt =
                    tmp.data() + (static_cast<size_t>(top_y) * static_cast<size_t>(w) + x) * 4u;
                const uint8_t *pb =
                    tmp.data() + (static_cast<size_t>(bot_y) * static_cast<size_t>(w) + x) * 4u;
                sr += static_cast<int>(pb[0]) - static_cast<int>(pt[0]);
                sg += static_cast<int>(pb[1]) - static_cast<int>(pt[1]);
                sb += static_cast<int>(pb[2]) - static_cast<int>(pt[2]);
            }
        }
    }
}

} // namespace

RgbaImageBuffer soft_blur_backdrop(const RgbaImageBuffer &src, int blur_px) {
    if (src.width == 0 || src.height == 0 ||
        src.width > kMaxSourceEdge || src.height > kMaxSourceEdge) {
        return {};
    }
    const size_t row_bytes = static_cast<size_t>(src.width) * 4u;
    if (static_cast<size_t>(src.stride) < row_bytes) {
        return {};
    }
    const size_t min_bytes =
        static_cast<size_t>(src.height - 1u) * static_cast<size_t>(src.stride) + row_bytes;
    if (src.pixels.size() < min_bytes) {
        return {};
    }

    const uint32_t longest = std::max(src.width, src.height);
    const uint32_t target_longest = std::min(kBackdropMaxEdge, longest);
    uint32_t dw = src.width;
    uint32_t dh = src.height;
    if (longest > target_longest) {
        dw = std::clamp<uint32_t>(
            static_cast<uint32_t>(std::lround(
                static_cast<double>(src.width) * static_cast<double>(target_longest) /
                static_cast<double>(longest)
            )),
            1u,
            target_longest
        );
        dh = std::clamp<uint32_t>(
            static_cast<uint32_t>(std::lround(
                static_cast<double>(src.height) * static_cast<double>(target_longest) /
                static_cast<double>(longest)
            )),
            1u,
            target_longest
        );
    }

    const size_t cell_count = static_cast<size_t>(dw) * static_cast<size_t>(dh);
    struct CellAccum {
        uint64_t ra = 0;
        uint64_t ga = 0;
        uint64_t ba = 0;
        uint64_t a = 0;
        uint64_t n = 0;
    };
    std::vector<CellAccum> cells(cell_count);

    uint64_t total_ra = 0;
    uint64_t total_ga = 0;
    uint64_t total_ba = 0;
    uint64_t total_a = 0;

    for (uint32_t y = 0; y < dh; ++y) {
        const uint32_t y0 =
            static_cast<uint32_t>((static_cast<uint64_t>(y) * src.height) / dh);
        const uint32_t y1 = std::min<uint32_t>(
            src.height,
            std::max<uint32_t>(
                y0 + 1u,
                static_cast<uint32_t>(((static_cast<uint64_t>(y) + 1u) * src.height) / dh)
            )
        );
        for (uint32_t x = 0; x < dw; ++x) {
            const uint32_t x0 =
                static_cast<uint32_t>((static_cast<uint64_t>(x) * src.width) / dw);
            const uint32_t x1 = std::min<uint32_t>(
                src.width,
                std::max<uint32_t>(
                    x0 + 1u,
                    static_cast<uint32_t>(((static_cast<uint64_t>(x) + 1u) * src.width) / dw)
                )
            );
            CellAccum acc{};
            for (uint32_t sy = y0; sy < y1; ++sy) {
                const size_t row_off = static_cast<size_t>(sy) * static_cast<size_t>(src.stride);
                for (uint32_t sx = x0; sx < x1; ++sx) {
                    const uint8_t *px = src.pixels.data() + row_off + static_cast<size_t>(sx) * 4u;
                    const uint64_t a = px[3];
                    acc.ra += static_cast<uint64_t>(px[0]) * a;
                    acc.ga += static_cast<uint64_t>(px[1]) * a;
                    acc.ba += static_cast<uint64_t>(px[2]) * a;
                    acc.a += a;
                    ++acc.n;
                }
            }
            cells[static_cast<size_t>(y) * static_cast<size_t>(dw) + x] = acc;
            total_ra += acc.ra;
            total_ga += acc.ga;
            total_ba += acc.ba;
            total_a += acc.a;
        }
    }

    uint8_t fill_r = kZeroAlphaFallbackR;
    uint8_t fill_g = kZeroAlphaFallbackG;
    uint8_t fill_b = kZeroAlphaFallbackB;
    if (total_a > 0) {
        fill_r = static_cast<uint8_t>((total_ra + total_a / 2u) / total_a);
        fill_g = static_cast<uint8_t>((total_ga + total_a / 2u) / total_a);
        fill_b = static_cast<uint8_t>((total_ba + total_a / 2u) / total_a);
    }

    RgbaImageBuffer dst;
    dst.width = dw;
    dst.height = dh;
    dst.stride = dw * 4u;
    dst.cache_id = src.cache_id;
    dst.pixels.resize(cell_count * 4u);

    for (size_t i = 0; i < cell_count; ++i) {
        const CellAccum &acc = cells[i];
        const uint64_t denom = 255ull * std::max<uint64_t>(1u, acc.n);
        const uint64_t inv_a = (denom >= acc.a) ? (denom - acc.a) : 0u;
        uint8_t *out = dst.pixels.data() + i * 4u;
        out[0] = static_cast<uint8_t>(
            (acc.ra + static_cast<uint64_t>(fill_r) * inv_a + denom / 2u) / denom
        );
        out[1] = static_cast<uint8_t>(
            (acc.ga + static_cast<uint64_t>(fill_g) * inv_a + denom / 2u) / denom
        );
        out[2] = static_cast<uint8_t>(
            (acc.ba + static_cast<uint64_t>(fill_b) * inv_a + denom / 2u) / denom
        );
        out[3] = 255u;
    }

    const int clamped_blur = std::clamp(blur_px, 0, 24);
    /* Scale radius to 512 px space so default blur_px=8 gives gentle soft focus (r=2,
     * sigma ~2.5 px at 512 px / ~5-8 screen px after cover-crop, matching beta4 Togeari
     * QGraphicsBlurEffect(8)) while blur_px=24 reaches deep frosted blur (r=7). */
    const int radius = (clamped_blur == 0)
        ? 0
        : std::max(
              1,
              static_cast<int>(
                  std::lround(static_cast<double>(clamped_blur) * static_cast<double>(std::max(dw, dh)) / 1800.0)
              )
          );
    if (radius > 0) {
        separable_box_blur_3pass(dst.pixels, dw, dh, radius);
    }

    return dst;
}

} // namespace zlaf::studio
