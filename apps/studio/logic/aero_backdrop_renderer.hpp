#pragma once

#include "logic/studio_types.hpp"

#include <cstdint>

namespace zlaf::studio {

struct AeroBackdropParams {
    uint32_t width = 0;
    uint32_t height = 0;
    bool dark = true;
    bool high_contrast = false;
    bool disable_glass = false;
    bool artwork_enabled = true;
    bool aero_fx_enabled = true;
    int shaft_strength = 55; /* 0..100 */
    int blur_radius = 8;     /* 0..32 */
    int edge_strength = 60;  /* 0..100 */

    bool operator==(const AeroBackdropParams &o) const noexcept {
        return width == o.width &&
               height == o.height &&
               dark == o.dark &&
               high_contrast == o.high_contrast &&
               disable_glass == o.disable_glass &&
               artwork_enabled == o.artwork_enabled &&
               aero_fx_enabled == o.aero_fx_enabled &&
               shaft_strength == o.shaft_strength &&
               blur_radius == o.blur_radius &&
               edge_strength == o.edge_strength;
    }
};

/**
 * Shared toolkit-free Frutiger Aero / WinUI 3 hybrid backdrop rasterizer.
 * Renders diagonal Aero base gradient, cover-cropped album artwork + separable box-StackBlur,
 * radial specular glow, S-curve ribbon shine, Win7 diagonal light shafts, and UV glass edge refraction
 * into a cached RGBA8888 pixel buffer. Automatically falls back to opaque solid chrome under
 * Windows High-Contrast or `--no-glass`.
 */
class AeroBackdropRenderer {
public:
    AeroBackdropRenderer() = default;

    const RgbaImageBuffer &render(
        const AeroBackdropParams &params,
        const RgbaImageBuffer *artwork = nullptr
    );

    void invalidate() noexcept { valid_ = false; }

private:
    bool valid_ = false;
    AeroBackdropParams cached_params_{};
    uint64_t cached_art_id_ = 0;
    RgbaImageBuffer buffer_{};
};

} // namespace zlaf::studio
