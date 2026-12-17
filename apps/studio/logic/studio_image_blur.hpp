#pragma once

#include "logic/studio_types.hpp"

namespace zlaf::studio {

/**
 * Downsample decoded album artwork to at most 512 px on its longest edge,
 * composite any transparent pixels over the alpha-weighted mean RGB (with a
 * neutral dark-slate fallback when all pixels have zero alpha), and run a
 * 3-pass separable O(1)-per-pixel sliding-window box blur scaled by `blur_px`
 * (`[0, 24]`). Returns an opaque (`alpha == 255`), tightly packed RGBA buffer,
 * or an empty buffer if `src` dimensions/stride are invalid.
 */
RgbaImageBuffer soft_blur_backdrop(const RgbaImageBuffer &src, int blur_px);

} // namespace zlaf::studio
