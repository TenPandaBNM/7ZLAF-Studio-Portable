#include "logic/aero_backdrop_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace zlaf::studio {

namespace {

struct ColorRgba {
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

inline uint8_t lerp_u8(uint8_t a, uint8_t b, float t) noexcept {
    const float v = static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * t;
    return static_cast<uint8_t>(std::clamp(static_cast<int>(v + 0.5f), 0, 255));
}

inline void blend_over(uint8_t *dst_rgba, uint8_t sr, uint8_t sg, uint8_t sb, int sa) noexcept {
    if (sa <= 0) return;
    if (sa >= 255) {
        dst_rgba[0] = sr;
        dst_rgba[1] = sg;
        dst_rgba[2] = sb;
        dst_rgba[3] = 255;
        return;
    }
    const int inv = 255 - sa;
    dst_rgba[0] = static_cast<uint8_t>((sr * sa + dst_rgba[0] * inv + 127) / 255);
    dst_rgba[1] = static_cast<uint8_t>((sg * sa + dst_rgba[1] * inv + 127) / 255);
    dst_rgba[2] = static_cast<uint8_t>((sb * sa + dst_rgba[2] * inv + 127) / 255);
    dst_rgba[3] = 255;
}

/* Fast 2-pass separable box blur approximating Gaussian StackBlur in O(W*H) independent of radius. */
void box_blur_rgba(std::vector<uint8_t> &pix, uint32_t w, uint32_t h, int radius) {
    if (radius <= 0 || w < 2 || h < 2) return;
    const int r = std::clamp(radius, 1, 48);
    std::vector<uint8_t> tmp(pix.size());

    for (int pass = 0; pass < 2; ++pass) {
        /* Horizontal pass: pix -> tmp */
        const int diam = 2 * r + 1;
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t *row = pix.data() + static_cast<size_t>(y) * w * 4u;
            uint8_t *out_row = tmp.data() + static_cast<size_t>(y) * w * 4u;
            int sr = 0, sg = 0, sb = 0;
            for (int k = -r; k <= r; ++k) {
                const uint32_t cx = static_cast<uint32_t>(std::clamp<int>(k, 0, static_cast<int>(w) - 1));
                sr += row[cx * 4u + 0];
                sg += row[cx * 4u + 1];
                sb += row[cx * 4u + 2];
            }
            for (uint32_t x = 0; x < w; ++x) {
                out_row[x * 4u + 0] = static_cast<uint8_t>(sr / diam);
                out_row[x * 4u + 1] = static_cast<uint8_t>(sg / diam);
                out_row[x * 4u + 2] = static_cast<uint8_t>(sb / diam);
                out_row[x * 4u + 3] = 255;
                const uint32_t left_x = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(x) - r, 0, static_cast<int>(w) - 1));
                const uint32_t right_x = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(x) + r + 1, 0, static_cast<int>(w) - 1));
                sr += static_cast<int>(row[right_x * 4u + 0]) - static_cast<int>(row[left_x * 4u + 0]);
                sg += static_cast<int>(row[right_x * 4u + 1]) - static_cast<int>(row[left_x * 4u + 1]);
                sb += static_cast<int>(row[right_x * 4u + 2]) - static_cast<int>(row[left_x * 4u + 2]);
            }
        }

        /* Vertical pass: tmp -> pix */
        for (uint32_t x = 0; x < w; ++x) {
            int sr = 0, sg = 0, sb = 0;
            for (int k = -r; k <= r; ++k) {
                const uint32_t cy = static_cast<uint32_t>(std::clamp<int>(k, 0, static_cast<int>(h) - 1));
                const uint8_t *p = tmp.data() + (static_cast<size_t>(cy) * w + x) * 4u;
                sr += p[0];
                sg += p[1];
                sb += p[2];
            }
            for (uint32_t y = 0; y < h; ++y) {
                uint8_t *dst = pix.data() + (static_cast<size_t>(y) * w + x) * 4u;
                dst[0] = static_cast<uint8_t>(sr / diam);
                dst[1] = static_cast<uint8_t>(sg / diam);
                dst[2] = static_cast<uint8_t>(sb / diam);
                dst[3] = 255;
                const uint32_t top_y = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(y) - r, 0, static_cast<int>(h) - 1));
                const uint32_t bot_y = static_cast<uint32_t>(std::clamp<int>(static_cast<int>(y) + r + 1, 0, static_cast<int>(h) - 1));
                const uint8_t *pt = tmp.data() + (static_cast<size_t>(top_y) * w + x) * 4u;
                const uint8_t *pb = tmp.data() + (static_cast<size_t>(bot_y) * w + x) * 4u;
                sr += static_cast<int>(pb[0]) - static_cast<int>(pt[0]);
                sg += static_cast<int>(pb[1]) - static_cast<int>(pt[1]);
                sb += static_cast<int>(pb[2]) - static_cast<int>(pt[2]);
            }
        }
    }
}

} // namespace

const RgbaImageBuffer &AeroBackdropRenderer::render(
    const AeroBackdropParams &params,
    const RgbaImageBuffer *artwork
) {
    const bool use_art = params.artwork_enabled && !params.high_contrast && !params.disable_glass &&
                         artwork != nullptr && !artwork->empty();
    const uint64_t art_id = use_art ? artwork->cache_id : 0;

    if (valid_ && params == cached_params_ && art_id == cached_art_id_ &&
        buffer_.width == params.width && buffer_.height == params.height) {
        return buffer_;
    }

    cached_params_ = params;
    cached_art_id_ = art_id;
    buffer_.width = params.width;
    buffer_.height = params.height;
    buffer_.stride = params.width * 4u;
    buffer_.pixels.resize(static_cast<size_t>(params.width) * params.height * 4u);
    ++buffer_.cache_id;

    if (params.width == 0 || params.height == 0) {
        valid_ = true;
        return buffer_;
    }

    const uint32_t w = params.width;
    const uint32_t h = params.height;

    /* High-Contrast or --no-glass opaque fallback */
    if (params.high_contrast || params.disable_glass) {
        const ColorRgba fill = params.high_contrast
                                   ? (params.dark ? ColorRgba{0, 0, 0, 255} : ColorRgba{255, 255, 255, 255})
                                   : (params.dark ? ColorRgba{0x18, 0x2B, 0x38, 255} : ColorRgba{0xEA, 0xF5, 0xFC, 255});
        for (size_t i = 0; i < buffer_.pixels.size(); i += 4u) {
            buffer_.pixels[i + 0] = fill.r;
            buffer_.pixels[i + 1] = fill.g;
            buffer_.pixels[i + 2] = fill.b;
            buffer_.pixels[i + 3] = 255;
        }
        valid_ = true;
        return buffer_;
    }

    /* 1. Diagonal Aero base gradient matching GlassBackground::render_background */
    const ColorRgba c0 = params.dark ? ColorRgba{0x2b, 0x49, 0x5a, 255} : ColorRgba{0xf5, 0xfb, 0xff, 255};
    const ColorRgba c1 = params.dark ? ColorRgba{0x1b, 0x35, 0x46, 255} : ColorRgba{0xd1, 0xea, 0xf7, 255};
    const ColorRgba c2 = params.dark ? ColorRgba{0x29, 0x45, 0x55, 255} : ColorRgba{0xe8, 0xf5, 0xfc, 255};

    const float fw = static_cast<float>(std::max<uint32_t>(1, w));
    const float fh = static_cast<float>(std::max<uint32_t>(1, h));
    const float diag_norm = 1.0f / (fw * fw + fh * fh);

    for (uint32_t y = 0; y < h; ++y) {
        uint8_t *row = buffer_.pixels.data() + static_cast<size_t>(y) * w * 4u;
        const float fy = static_cast<float>(y);
        for (uint32_t x = 0; x < w; ++x) {
            const float fx = static_cast<float>(x);
            const float t = std::clamp((fx * fw + fy * fh) * diag_norm, 0.0f, 1.0f);
            ColorRgba col{};
            if (t <= 0.45f) {
                const float u = t / 0.45f;
                col.r = lerp_u8(c0.r, c1.r, u);
                col.g = lerp_u8(c0.g, c1.g, u);
                col.b = lerp_u8(c0.b, c1.b, u);
            } else {
                const float u = (t - 0.45f) / 0.55f;
                col.r = lerp_u8(c1.r, c2.r, u);
                col.g = lerp_u8(c1.g, c2.g, u);
                col.b = lerp_u8(c1.b, c2.b, u);
            }
            row[x * 4u + 0] = col.r;
            row[x * 4u + 1] = col.g;
            row[x * 4u + 2] = col.b;
            row[x * 4u + 3] = 255;
        }
    }

    /* 2. Cover-cropped album artwork + tint wash */
    if (use_art && artwork->width > 0 && artwork->height > 0) {
        const float aw = static_cast<float>(artwork->width);
        const float ah = static_cast<float>(artwork->height);
        const float scale = std::max(fw / aw, fh / ah);
        const float cw = fw / scale;
        const float ch = fh / scale;
        const float sx0 = (aw - cw) * 0.5f;
        const float sy0 = (ah - ch) * 0.5f;
        const uint32_t astride = artwork->stride ? artwork->stride : (artwork->width * 4u);

        const uint8_t wash_r = params.dark ? 24 : 216;
        const uint8_t wash_g = params.dark ? 47 : 238;
        const uint8_t wash_b = params.dark ? 61 : 249;
        const int wash_a = params.dark ? 190 : 195;

        for (uint32_t y = 0; y < h; ++y) {
            uint8_t *row = buffer_.pixels.data() + static_cast<size_t>(y) * w * 4u;
            const float sy = std::clamp(sy0 + (static_cast<float>(y) + 0.5f) * (ch / fh), 0.0f, ah - 1.0f);
            const uint32_t iy = static_cast<uint32_t>(sy);
            const uint8_t *arow = artwork->pixels.data() + static_cast<size_t>(iy) * astride;
            for (uint32_t x = 0; x < w; ++x) {
                const float sx = std::clamp(sx0 + (static_cast<float>(x) + 0.5f) * (cw / fw), 0.0f, aw - 1.0f);
                const uint32_t ix = static_cast<uint32_t>(sx);
                const uint8_t *ap = arow + ix * 4u;
                blend_over(row + x * 4u, ap[0], ap[1], ap[2], ap[3]);
                blend_over(row + x * 4u, wash_r, wash_g, wash_b, wash_a);
            }
        }
    }

    /* 3. Radial specular glow + smooth Frutiger Aero S-curve ribbon */
    {
        const float gx = fw * 0.62f;
        const float gy = fh * 0.23f;
        const float gr = std::max(fw, fh) * 0.70f;
        const float inv_gr = (gr > 1.0f) ? (1.0f / gr) : 1.0f;
        const int glow_peak = params.dark ? 25 : 185;
        const int rib_peak = params.dark ? 24 : 95;

        for (uint32_t y = 0; y < h; ++y) {
            uint8_t *row = buffer_.pixels.data() + static_cast<size_t>(y) * w * 4u;
            const float fy = static_cast<float>(y);
            const float dy = fy - gy;
            const float yn = fy / fh;
            for (uint32_t x = 0; x < w; ++x) {
                const float fx = static_cast<float>(x);
                const float dx = fx - gx;
                const float dist = std::sqrt(dx * dx + dy * dy) * inv_gr;
                if (dist < 1.0f) {
                    const int ga = static_cast<int>((1.0f - dist) * static_cast<float>(glow_peak));
                    blend_over(row + x * 4u, 255, 255, 255, ga);
                }
                /* S-curve ribbon band */
                const float xn = fx / fw;
                const float center = 0.60f - 0.18f * xn + 0.09f * std::sin(xn * 5.2f);
                const float half_band = 0.095f;
                const float rdist = std::fabs(yn - center);
                if (rdist < half_band) {
                    const float edge_fade = 1.0f - (rdist / half_band);
                    const int ra = static_cast<int>(edge_fade * static_cast<float>(rib_peak));
                    blend_over(row + x * 4u, 195, 232, 248, ra);
                }
            }
        }
    }

    /* 4. Simulated background blur */
    if (params.aero_fx_enabled && params.blur_radius > 0) {
        box_blur_rgba(buffer_.pixels, w, h, params.blur_radius);
    }

    /* 5. Windows 7-inspired diagonal light shafts */
    if (params.aero_fx_enabled && params.shaft_strength > 0) {
        static constexpr std::array<std::pair<float, float>, 3> kBeams = {{
            {0.15f, 0.39f}, {0.36f, 0.68f}, {0.68f, 0.94f}
        }};
        const int base_alpha = std::clamp(static_cast<int>(std::lround(params.shaft_strength * 0.7)), 0, 255);
        for (uint32_t y = 0; y < h; ++y) {
            uint8_t *row = buffer_.pixels.data() + static_cast<size_t>(y) * w * 4u;
            const float yn = static_cast<float>(y) / fh;
            const float vfade = 1.0f - yn;
            if (vfade <= 0.01f) continue;
            for (const auto &[s0, e0] : kBeams) {
                const float left_n = s0 + (e0 - 0.12f - s0) * yn;
                const float right_n = (s0 + 0.065f) + (e0 - (s0 + 0.065f)) * yn;
                const int x0 = std::clamp(static_cast<int>(left_n * fw), 0, static_cast<int>(w));
                const int x1 = std::clamp(static_cast<int>(right_n * fw), 0, static_cast<int>(w));
                const float span = std::max(1.0f, static_cast<float>(x1 - x0));
                for (int x = x0; x < x1; ++x) {
                    const float u = (static_cast<float>(x - x0) + 0.5f) / span;
                    const float soft = 4.0f * u * (1.0f - u); /* smooth bell across shaft width */
                    const int sa = static_cast<int>(static_cast<float>(base_alpha) * vfade * (0.45f + 0.55f * soft));
                    blend_over(row + static_cast<size_t>(x) * 4u, 255, 255, 255, sa);
                }
            }
        }
    }

    /* 6. Glass edge specular refraction rim */
    if (params.aero_fx_enabled && params.edge_strength > 0) {
        const uint32_t edge = std::min<uint32_t>({12u, w / 4u, h / 4u});
        const float strength = std::clamp(static_cast<float>(params.edge_strength) / 100.0f, 0.0f, 1.0f);
        if (edge > 0 && strength > 0.0f) {
            /* Left & right specular rims */
            for (uint32_t y = 0; y < h; ++y) {
                uint8_t *row = buffer_.pixels.data() + static_cast<size_t>(y) * w * 4u;
                for (uint32_t e = 0; e < edge; ++e) {
                    const float t = 1.0f - (static_cast<float>(e) / static_cast<float>(edge));
                    const int al = static_cast<int>(150.0f * strength * t * t);
                    blend_over(row + e * 4u, 210, 244, 255, al);
                    const uint32_t rx = w - 1u - e;
                    const int ar = static_cast<int>(110.0f * strength * t * t);
                    blend_over(row + rx * 4u, 190, 232, 255, ar);
                }
            }
            /* Top specular rim */
            for (uint32_t e = 0; e < edge; ++e) {
                uint8_t *row = buffer_.pixels.data() + static_cast<size_t>(e) * w * 4u;
                const float t = 1.0f - (static_cast<float>(e) / static_cast<float>(edge));
                const int at = static_cast<int>(135.0f * strength * t * t);
                for (uint32_t x = 0; x < w; ++x) {
                    blend_over(row + x * 4u, 255, 255, 255, at);
                }
            }
        }
    }

    valid_ = true;
    return buffer_;
}

} // namespace zlaf::studio
