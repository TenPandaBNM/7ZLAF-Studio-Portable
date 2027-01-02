#include "slint/zlaf_slint_v6_library.hpp"

#include "logic/studio_album.hpp"
#include "logic/studio_cd_rip.hpp"
#include "logic/studio_hydrator.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_track_readout.hpp"
#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <numbers>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

namespace zlaf::slint_v6 {

namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi_v<double>;

struct RgbF {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
};

struct PrimaryAlbumTrackSpec {
    const char *title;
    const char *artist;
    const char *isrc;
    double freq_hz;
};

struct ConceptAlbumSpec {
    const char *title;
    const char *artist;
    const char *year;
    const char *genre;
    int track_count;
    double duration_sec;
    V6DemoPalette palette;
    const char *slug;
};

constexpr std::array<PrimaryAlbumTrackSpec, 6> kPrimaryAlbumTracks = {{
    {"Overture in Cobalt Glass",      "7ZLAF Studio Ensemble",              "USZLF2600001", 220.00},
    {"Signal Over the Horizon",       "7ZLAF Studio Ensemble",              "USZLF2600002", 277.18},
    {"Prism Contiguity",              "7ZLAF Studio Ensemble feat. Aurora", "USZLF2600003", 329.63},
    {"Nocturne for Gapless Streams",  "7ZLAF Studio Ensemble",              "USZLF2600004", 392.00},
    {"True-Peak Horizon (-0.3 dBFS)", "7ZLAF Studio Ensemble",              "USZLF2600005", 440.00},
    {"Lead-Out Verification",         "7ZLAF Studio Ensemble",              "USZLF2600006", 523.25},
}};

constexpr std::array<ConceptAlbumSpec, 11> kSecondaryAlbumSpecs = {{
    {"Night Drive",    "Neon Relay",      "2024", "Synthwave",  1, 248.0, V6DemoPalette::NightDrive,    "night-drive"},
    {"Northern Light", "Aurora Ensemble", "2025", "Ambient",    1, 312.0, V6DemoPalette::NorthernLight, "northern-light"},
    {"Glass Tides",    "Harbor Tone",     "2023", "Minimal",    1, 214.0, V6DemoPalette::GlassTides,    "glass-tides"},
    {"Analog Skies",   "Tape Circuit",    "2024", "Electronic", 1, 276.0, V6DemoPalette::AnalogSkies,   "analog-skies"},
    {"Morning Fog",    "Quiet Field",     "2022", "Acoustic",   1, 198.0, V6DemoPalette::MorningFog,    "morning-fog"},
    {"Evergreen",      "Timber & Wire",   "2025", "Folk",       1, 231.0, V6DemoPalette::Evergreen,     "evergreen"},
    {"Desert Bloom",   "Red Mesa",        "2023", "Post-Rock",  1, 289.0, V6DemoPalette::DesertBloom,   "desert-bloom"},
    {"City Pulse",     "Subway Brass",    "2024", "Jazz",       1, 263.0, V6DemoPalette::CityPulse,     "city-pulse"},
    {"Ocean Mind",     "Deep Current",    "2025", "Ambient",    1, 340.0, V6DemoPalette::OceanMind,     "ocean-mind"},
    {"Autumn Paths",   "Cedar Quartet",   "2022", "Chamber",    1, 224.0, V6DemoPalette::AutumnPaths,   "autumn-paths"},
    {"Silent Peaks",   "Glacier Echo",    "2024", "Classical",  1, 305.0, V6DemoPalette::SilentPeaks,   "silent-peaks"},
}};

constexpr RgbF rgb_hex(uint32_t hex) noexcept {
    return {
        static_cast<double>((hex >> 16) & 0xFFu) / 255.0,
        static_cast<double>((hex >> 8) & 0xFFu) / 255.0,
        static_cast<double>(hex & 0xFFu) / 255.0,
    };
}

inline double clamp01(double x) noexcept {
    return std::clamp(x, 0.0, 1.0);
}

inline double smoothstep(double e0, double e1, double x) noexcept {
    if (std::fabs(e1 - e0) < 1e-12) return x < e0 ? 0.0 : 1.0;
    const double t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0 - 2.0 * t);
}

inline double lerp_d(double a, double b, double t) noexcept {
    return a + (b - a) * clamp01(t);
}

inline RgbF mix_rgb(const RgbF &a, const RgbF &b, double t) noexcept {
    const double u = clamp01(t);
    return {
        a.r + (b.r - a.r) * u,
        a.g + (b.g - a.g) * u,
        a.b + (b.b - a.b) * u,
    };
}

inline void over_rgb(RgbF &dst, const RgbF &src, double alpha) noexcept {
    dst = mix_rgb(dst, src, clamp01(alpha));
}

inline void add_rgb(RgbF &dst, const RgbF &src, double strength) noexcept {
    const double s = std::max(0.0, strength);
    dst.r = clamp01(dst.r + src.r * s);
    dst.g = clamp01(dst.g + src.g * s);
    dst.b = clamp01(dst.b + src.b * s);
}

inline uint8_t to_u8(double c) noexcept {
    return static_cast<uint8_t>(std::clamp(std::lround(c * 255.0), 0L, 255L));
}

inline double hash21(double x, double y) noexcept {
    const double s = std::sin(x * 127.1 + y * 311.7) * 43758.5453123;
    return s - std::floor(s);
}

inline double hash21_alt(double x, double y) noexcept {
    const double s = std::sin(x * 269.5 + y * 183.3) * 19583.71923;
    return s - std::floor(s);
}

inline double value_noise(double x, double y) noexcept {
    const double ix = std::floor(x);
    const double iy = std::floor(y);
    const double fx = x - ix;
    const double fy = y - iy;
    const double ux = fx * fx * (3.0 - 2.0 * fx);
    const double uy = fy * fy * (3.0 - 2.0 * fy);
    const double a = hash21(ix, iy);
    const double b = hash21(ix + 1.0, iy);
    const double c = hash21(ix, iy + 1.0);
    const double d = hash21(ix + 1.0, iy + 1.0);
    return a + (b - a) * ux + (c - a) * uy + (a - b - c + d) * ux * uy;
}

inline double fbm(double x, double y, int octaves = 3) noexcept {
    double sum = 0.0;
    double amp = 0.5;
    double freq = 1.0;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * value_noise(x * freq, y * freq);
        freq *= 2.03;
        amp *= 0.5;
    }
    return sum;
}

inline double sd_segment(double px, double py, double ax, double ay, double bx, double by) noexcept {
    const double pax = px - ax;
    const double pay = py - ay;
    const double bax = bx - ax;
    const double bay = by - ay;
    const double denom = std::max(1e-12, bax * bax + bay * bay);
    const double h = clamp01((pax * bax + pay * bay) / denom);
    const double dx = pax - bax * h;
    const double dy = pay - bay * h;
    return std::sqrt(dx * dx + dy * dy);
}

// =========================================================================
// Procedural Album Cover Renderers (256x256 default, analytic/SDF)
// =========================================================================

// 1. Sunset (Primary: bin 1 orange/amber #FF8A3D, Secondary: bin 21 magenta #E94D9E)
RgbF render_sunset(double u, double v) noexcept {
    // Rich warm amber/orange sky dominating the upper frame so sample_art_tint() selects bin 1 primary,
    // with vivid magenta dusk bands & glowing laser grid anchoring bin 21 secondary.
    RgbF col = mix_rgb(rgb_hex(0xF57D2E), rgb_hex(0xFF9436), smoothstep(0.0, 0.56, v));
    const double corner = std::pow(std::fabs(u - 0.5) * 1.45, 2.0) * (1.0 - smoothstep(0.0, 0.68, v));
    over_rgb(col, rgb_hex(0xE03A88), corner * 0.72);
    // Warm magenta atmospheric band right behind outer upper horizon.
    const double dusk_band = std::exp(-std::pow((v - 0.63) / 0.14, 2.0)) * 0.42;
    over_rgb(col, rgb_hex(0xE94D9E), dusk_band);

    // Crisp starfield dots in upper sky.
    const double gx = std::floor(u * 42.0);
    const double gy = std::floor(v * 28.0);
    const double st_r = hash21(gx, gy);
    if (v < 0.56 && st_r > 0.945) {
        const double sx = (gx + 0.2 + 0.6 * hash21_alt(gx, gy)) / 42.0;
        const double sy = (gy + 0.2 + 0.6 * hash21(gy, gx + 17.0)) / 28.0;
        const double d = std::hypot(u - sx, v - sy);
        const double star = 1.0 - smoothstep(0.002, 0.007, d);
        const RgbF sc = (st_r > 0.985) ? rgb_hex(0xFFE59E) : ((st_r > 0.968) ? rgb_hex(0xFF9ED4) : rgb_hex(0xFFFFFF));
        add_rgb(col, sc, star * 0.85);
    }

    const double cx = 0.50;
    const double cy = 0.45;
    const double dr = std::hypot(u - cx, v - cy);

    // Soft warm amber halo behind the synthwave sun.
    const double halo = std::exp(-std::max(0.0, dr - 0.21) * 7.5);
    add_rgb(col, rgb_hex(0xFF8A3D), halo * 0.36);

    // Concentric neon rings framing the sun disc.
    auto add_ring = [&](double radius, double half_w, const RgbF &rc, double alpha) {
        const double d = std::fabs(dr - radius);
        const double core = 1.0 - smoothstep(half_w * 0.5, half_w * 1.4, d);
        const double glow = std::exp(-d * 95.0) * 0.26;
        over_rgb(col, rc, core * alpha);
        add_rgb(col, rc, glow * alpha);
    };
    add_ring(0.415, 0.0028, rgb_hex(0xFFB347), 0.78);
    add_ring(0.360, 0.0046, rgb_hex(0xE94D9E), 0.95);
    add_ring(0.305, 0.0040, rgb_hex(0xFF4F9E), 0.82);
    add_ring(0.244, 0.0055, rgb_hex(0xFFBE55), 0.96);

    // Diagonal accent lines in upper corners like demo-cover-art.png.
    const double dl1 = sd_segment(u, v, 0.05, 0.11, 0.31, 0.04);
    const double dl2 = sd_segment(u, v, 0.69, 0.04, 0.95, 0.12);
    over_rgb(col, rgb_hex(0xFFB84D), (1.0 - smoothstep(0.002, 0.006, dl1)) * 0.88);
    over_rgb(col, rgb_hex(0xFF5CA8), (1.0 - smoothstep(0.002, 0.006, dl2)) * 0.88);

    // Main synthwave sun disc with horizontal scanline cutouts across the lower half.
    const double horizon_y = 0.67;
    if (dr < 0.236) {
        const double sun_mask = 1.0 - smoothstep(0.228, 0.236, dr);
        RgbF sun_col = mix_rgb(rgb_hex(0xFFC252), rgb_hex(0xFF7B24), smoothstep(cy - 0.22, cy + 0.14, v));
        sun_col = mix_rgb(sun_col, rgb_hex(0xFF5E3A), smoothstep(cy + 0.10, cy + 0.23, v));

        double slice_cut = 1.0;
        if (v > 0.515 && v < horizon_y + 0.02) {
            const double band_phase = (v - 0.515) / 0.028;
            const double frac = band_phase - std::floor(band_phase);
            const double cut_w = clamp01(0.18 + (v - 0.515) * 3.1);
            slice_cut = smoothstep(cut_w - 0.06, cut_w + 0.06, frac);
        }
        over_rgb(col, sun_col, sun_mask * slice_cut);
    }

    // 11 glowing vertical audio waveform bars centered across the sun disc.
    static constexpr std::array<double, 11> kBarHeights = {{
        0.026, 0.056, 0.088, 0.130, 0.104, 0.146, 0.098, 0.122, 0.082, 0.052, 0.030
    }};
    const double bar_cy = 0.44;
    for (int i = 0; i < 11; ++i) {
        const double bx = cx + static_cast<double>(i - 5) * 0.027;
        const double half_h = kBarHeights[static_cast<size_t>(i)] * 0.5;
        const double d_seg = sd_segment(u, v, bx, bar_cy - half_h + 0.008, bx, bar_cy + half_h - 0.008);
        const double bar_mask = 1.0 - smoothstep(0.0065, 0.0105, d_seg);
        const double bar_glow = std::exp(-d_seg * 72.0) * 0.35;
        const RgbF bc = (i % 2 == 0) ? rgb_hex(0xFFF6E8) : rgb_hex(0xFFD06A);
        add_rgb(col, bc, bar_glow);
        over_rgb(col, bc, bar_mask * 0.96);
    }

    // 3 faceted synthwave mountain peaks with lit/shadow slopes and rim highlights.
    auto draw_peak = [&](double px, double base_w, double peak_h, const RgbF &lit, const RgbF &shad, const RgbF &rim) {
        const double top_y = horizon_y - peak_h;
        if (v < top_y - 0.01 || v > horizon_y + 0.005) return;
        const double span = (v - top_y) / std::max(0.01, peak_h);
        const double half_w = span * base_w * 0.5;
        const double dx = u - px;
        if (std::fabs(dx) <= half_w) {
            const double edge_dist = half_w - std::fabs(dx);
            const double inner = smoothstep(0.0, 0.004, edge_dist);
            RgbF face = (dx < 0.0) ? lit : shad;
            face = mix_rgb(face, rgb_hex(0x3B1030), clamp01(span * 0.35));
            over_rgb(col, face, inner);
            const double rim_m = 1.0 - smoothstep(0.001, 0.0055, edge_dist);
            over_rgb(col, rim, rim_m * 0.94);
        }
    };
    draw_peak(0.18, 0.38, 0.19, rgb_hex(0x5B214A), rgb_hex(0x2D1234), rgb_hex(0xFF9C4D));
    draw_peak(0.81, 0.42, 0.22, rgb_hex(0x692350), rgb_hex(0x331136), rgb_hex(0xE94D9E));
    draw_peak(0.45, 0.34, 0.145, rgb_hex(0x4F1D44), rgb_hex(0x24102E), rgb_hex(0xFFB357));

    // Lower perspective wireframe laser plane (deep magenta/plum floor with crisp glowing grid lines).
    if (v >= horizon_y) {
        const double depth = clamp01((v - horizon_y) / (1.0 - horizon_y));
        RgbF plane = mix_rgb(rgb_hex(0xB82D78), rgb_hex(0x5A1642), std::pow(depth, 0.72));

        // Perspective horizontal lines using constant screen-space thickness estimate.
        const double pz = 0.22 / (depth + 0.065);
        const double pf = pz - std::floor(pz);
        const double h_dist = std::min(pf, 1.0 - pf);
        const double h_line = 1.0 - smoothstep(0.025, 0.075, h_dist);

        // Perspective radial lines converging at horizon vanishing point.
        const double world_x = (u - 0.50) / (depth + 0.14) * 2.2;
        const double xf = world_x - std::floor(world_x);
        const double v_dist = std::min(xf, 1.0 - xf) * (depth + 0.14);
        const double v_line = 1.0 - smoothstep(0.005, 0.013, v_dist);

        add_rgb(plane, rgb_hex(0xE94D9E), h_line * 0.85);
        add_rgb(plane, rgb_hex(0xFF8A3D), v_line * 0.82);

        // Subtle reflected orange sun streak right down the center vanishing road.
        const double refl = std::exp(-std::pow((u - 0.50) * 6.5, 2.0)) * (1.0 - depth * 0.55);
        add_rgb(plane, rgb_hex(0xFF9C47), refl * 0.42);

        // Crisp glowing horizon laser bar.
        const double h_bar = 1.0 - smoothstep(0.0, 0.009, v - horizon_y);
        add_rgb(plane, rgb_hex(0xFFD06A), h_bar * 0.90);
        col = plane;
    }

    return col;
}

// 2. Swirling logarithmic prism spirals + acoustic rings + central waveform motif
// Used for Teal (bins 11/14), Magenta (bins 21/17), and Green (bins 8/12) art-tint matrix covers.
RgbF render_prism_spiral(
    double u, double v,
    const RgbF &primary_a, const RgbF &primary_b,
    const RgbF &secondary_a, const RgbF &secondary_b,
    const RgbF &core_glow, double twist_sign
) noexcept {
    const double dx = u - 0.5;
    const double dy = v - 0.5;
    const double r = std::hypot(dx, dy);
    const double angle = std::atan2(dy, dx);

    // Rich saturated primary field (keeps primary pixels pure in target hue bin).
    RgbF col = mix_rgb(primary_b, primary_a, smoothstep(0.0, 0.65, r));

    // Crisp swirling logarithmic prism spiral arms (3 arms) switching sharply to secondary hue
    // so sample_art_tint() deterministically separates primary and secondary bins (>= 3 apart).
    const double log_r = std::log(r + 0.045);
    const double spiral_arg = angle * 3.0 + twist_sign * log_r * 5.0;
    const double spiral = 0.5 + 0.5 * std::sin(spiral_arg);
    const double sec_band = smoothstep(0.56, 0.68, spiral);
    over_rgb(col, mix_rgb(secondary_a, secondary_b, clamp01(r * 1.25)), sec_band * 0.96);

    // Concentric acoustic interference rings.
    const double ring_wave = 0.5 + 0.5 * std::cos(r * 58.0 - std::sin(angle * 4.0) * 1.2);
    const double rings = smoothstep(0.86, 0.98, ring_wave) * (1.0 - smoothstep(0.10, 0.68, r) * 0.35);
    add_rgb(col, core_glow, rings * 0.28);

    // Soft central translucent prism disc + diamond frame.
    const double disc_m = 1.0 - smoothstep(0.165, 0.175, r);
    const double disc_ring = 1.0 - smoothstep(0.003, 0.008, std::fabs(r - 0.185));
    const double diamond_d = std::fabs(dx) + std::fabs(dy);
    const double diam_ring = 1.0 - smoothstep(0.0025, 0.007, std::fabs(diamond_d - 0.265));
    over_rgb(col, mix_rgb(secondary_b, primary_b, 0.5), disc_m * 0.36);
    add_rgb(col, core_glow, disc_ring * 0.62);
    add_rgb(col, secondary_a, diam_ring * 0.42);

    // Subtle central geometric waveform bars (7 crisp rounded bars).
    static constexpr std::array<double, 7> kBars = {{0.036, 0.072, 0.118, 0.156, 0.112, 0.068, 0.038}};
    for (int i = 0; i < 7; ++i) {
        const double bx = 0.5 + static_cast<double>(i - 3) * 0.031;
        const double hh = kBars[static_cast<size_t>(i)] * 0.5;
        const double ds = sd_segment(u, v, bx, 0.5 - hh + 0.007, bx, 0.5 + hh - 0.007);
        const double bm = 1.0 - smoothstep(0.0055, 0.009, ds);
        const double bg = std::exp(-ds * 80.0) * 0.26;
        add_rgb(col, core_glow, bg);
        over_rgb(col, (i % 2 == 0) ? rgb_hex(0xFFFFFF) : core_glow, bm * 0.92);
    }

    return col;
}

// 3. NightDrive: neon city skyline towers, lit window grids, wet highway & tail-light streaks
RgbF render_night_drive(double u, double v) noexcept {
    const double horizon_y = 0.59;
    RgbF col = mix_rgb(rgb_hex(0x0B102E), rgb_hex(0x2D1B5E), smoothstep(0.0, horizon_y, v));

    // Distant pink/magenta city glow rising from horizon.
    const double city_glow = std::exp(-std::fabs(v - horizon_y) * 9.0) * std::exp(-std::pow((u - 0.5) * 1.9, 2.0));
    add_rgb(col, rgb_hex(0xFF3E94), city_glow * 0.72);
    add_rgb(col, rgb_hex(0x24C8FF), std::exp(-std::fabs(v - horizon_y) * 13.0) * 0.25);

    // Stars high overhead.
    const double sx = std::floor(u * 48.0);
    const double sy = std::floor(v * 24.0);
    if (v < 0.34 && hash21(sx, sy) > 0.955) {
        const double d = std::hypot(u - (sx + 0.5) / 48.0, v - (sy + 0.5) / 24.0);
        add_rgb(col, rgb_hex(0xD8E8FF), (1.0 - smoothstep(0.002, 0.006, d)) * 0.85);
    }

    // Two layers of city skyline towers with lit window grids.
    if (v <= horizon_y + 0.01) {
        auto draw_skyline = [&](int cols, double max_h, double seed, const RgbF &body, const RgbF &rim, double win_prob) {
            const double ci = std::floor(u * static_cast<double>(cols));
            const double local_u = u * static_cast<double>(cols) - ci;
            const double h_rand = hash21(ci, seed);
            const double bldg_h = 0.06 + h_rand * max_h;
            const double top_y = horizon_y - bldg_h;
            // Antenna spire on tall towers.
            if (h_rand > 0.72 && std::fabs(local_u - 0.5) < 0.06 && v >= top_y - 0.065 && v < top_y) {
                col = rim;
            }
            if (v >= top_y && local_u > 0.05 && local_u < 0.95) {
                col = body;
                // Rim glow on sides facing center.
                if (local_u < 0.11 || local_u > 0.89 || v < top_y + 0.006) {
                    over_rgb(col, rim, 0.45);
                }
                // Lit window grid.
                const double wx = std::floor(local_u * 6.0);
                const double wy = std::floor((v - top_y) * 90.0);
                const double fx = local_u * 6.0 - wx;
                const double fy = (v - top_y) * 90.0 - wy;
                if (wx >= 1.0 && wx <= 4.0 && fx > 0.25 && fx < 0.78 && fy > 0.30 && fy < 0.72) {
                    const double wr = hash21(ci * 13.0 + wx, wy + seed * 7.0);
                    if (wr > win_prob) {
                        const RgbF wc = (wr > 0.94) ? rgb_hex(0xFF5FB2) : ((wr > 0.86) ? rgb_hex(0x52F0FF) : rgb_hex(0xFFD27A));
                        over_rgb(col, wc, 0.92);
                    }
                }
            }
        };
        draw_skyline(20, 0.26, 3.0, rgb_hex(0x16183D), rgb_hex(0x7C4CE8), 0.78);
        draw_skyline(12, 0.33, 19.0, rgb_hex(0x0B0E24), rgb_hex(0xFF4298), 0.73);
    }

    // Wet perspective highway with glowing lanes & tail-light streaks.
    if (v > horizon_y) {
        const double depth = clamp01((v - horizon_y) / (1.0 - horizon_y));
        col = mix_rgb(rgb_hex(0x28133D), rgb_hex(0x0A0C1F), std::pow(depth, 0.65));

        // Wet asphalt neon reflection pools.
        const double city_refl = std::sin(u * 40.0 + fbm(u * 8.0, depth * 6.0) * 2.0) * 0.5 + 0.5;
        add_rgb(col, rgb_hex(0xFF3E94), city_refl * (1.0 - depth) * 0.28);
        add_rgb(col, rgb_hex(0x2CE2FF), (1.0 - city_refl) * (1.0 - depth) * 0.20);

        const double road_half = 0.03 + depth * 0.52;
        const double rx = (u - 0.5) / std::max(0.01, road_half);
        if (std::fabs(rx) < 1.0) {
            col = mix_rgb(col, rgb_hex(0x101226), 0.65);
            // Edge neon curbs.
            const double curb = smoothstep(0.90, 0.97, std::fabs(rx));
            add_rgb(col, rgb_hex(0x36D9FF), curb * 0.85);
            // Center dashed divider.
            const double dash_phase = 0.14 / (depth + 0.07);
            const double dash = smoothstep(0.45, 0.55, std::sin(dash_phase * kTwoPi));
            const double mid_line = (1.0 - smoothstep(0.02, 0.055, std::fabs(rx))) * dash;
            add_rgb(col, rgb_hex(0xFFD66B), mid_line * 0.90);
            // Glowing tail-light streaks along perspective lanes.
            auto streak = [&](double lane_x, const RgbF &sc, double w) {
                const double d = std::fabs(rx - lane_x);
                const double m = std::exp(-d * d / (w * w)) * (0.28 + 0.72 * depth);
                add_rgb(col, sc, m * 0.92);
            };
            streak(-0.42, rgb_hex(0xFF3860), 0.045);
            streak(-0.22, rgb_hex(0xFF6B8A), 0.032);
            streak(0.28, rgb_hex(0x52EFFF), 0.036);
            streak(0.56, rgb_hex(0xFF3E94), 0.048);
        }
    }
    return col;
}

// 4. NorthernLight: aurora borealis curtains, starry night sky, snow-lit alpine ridge & fjord reflection
RgbF render_northern_light(double u, double v) noexcept {
    const double water_y = 0.72;
    RgbF col = mix_rgb(rgb_hex(0x061428), rgb_hex(0x0E2F44), smoothstep(0.0, water_y, v));

    auto aurora_sample = [&](double au, double av) -> RgbF {
        RgbF glow{0, 0, 0};
        for (int k = 0; k < 3; ++k) {
            const double fk = static_cast<double>(k);
            const double center_y = 0.24 + fk * 0.095 +
                std::sin(au * (4.2 + fk * 1.1) + fk * 2.0) * 0.065 +
                std::cos(au * 8.5 - fk * 1.4) * 0.025;
            const double dist = av - center_y;
            if (dist < -0.18 || dist > 0.14) continue;
            // Sharp lower edge fading upward into vertical shimmering rays.
            const double vertical = (dist < 0.0)
                ? std::exp(dist * 9.0)
                : std::exp(-dist * 34.0);
            const double rays = 0.55 + 0.45 * std::sin(au * (36.0 + fk * 11.0) + fbm(au * 9.0, fk * 3.0) * 5.0);
            const RgbF ac = (k == 0) ? rgb_hex(0x3DF5A8) : ((k == 1) ? rgb_hex(0x1EE0C8) : rgb_hex(0x8D6BFF));
            const double s = vertical * rays * (0.72 - fk * 0.14);
            glow.r += ac.r * s;
            glow.g += ac.g * s;
            glow.b += ac.b * s;
        }
        return glow;
    };

    if (v < water_y) {
        // Crisp stars.
        const double sx = std::floor(u * 52.0);
        const double sy = std::floor(v * 32.0);
        const double sr = hash21(sx, sy);
        if (sr > 0.945 && v < 0.58) {
            const double d = std::hypot(u - (sx + 0.5) / 52.0, v - (sy + 0.5) / 32.0);
            add_rgb(col, rgb_hex(0xE8F6FF), (1.0 - smoothstep(0.002, 0.006, d)) * 0.9);
        }
        const RgbF au = aurora_sample(u, v);
        add_rgb(col, au, 0.95);

        // Jagged snow-lit alpine mountain ridge.
        const double ridge1 = 0.58 - std::fabs(std::sin(u * 7.8 + 0.5)) * 0.12 -
            fbm(u * 12.0, 2.0, 3) * 0.08;
        const double ridge2 = 0.63 - std::fabs(std::sin(u * 11.5 + 2.1)) * 0.09 -
            fbm(u * 18.0, 7.0, 3) * 0.05;
        if (v >= ridge1) {
            const double slope = (fbm(u * 12.0 + 0.03, 2.0, 3) - fbm(u * 12.0 - 0.03, 2.0, 3));
            RgbF mcol = mix_rgb(rgb_hex(0x0E2438), rgb_hex(0x285870), smoothstep(-0.02, 0.03, slope));
            // Snow-lit edge along upper ridge crest.
            const double snow = 1.0 - smoothstep(0.0, 0.025, v - ridge1);
            over_rgb(mcol, rgb_hex(0x9DF5DF), snow * 0.65);
            col = mcol;
        }
        if (v >= ridge2) {
            RgbF mcol = mix_rgb(rgb_hex(0x071522), rgb_hex(0x143347), (v - ridge2) * 4.0);
            const double rim = 1.0 - smoothstep(0.0, 0.008, v - ridge2);
            over_rgb(mcol, rgb_hex(0x52E0C2), rim * 0.55);
            col = mcol;
        }
    } else {
        // Dark fjord lake reflecting the aurora with subtle horizontal ripples.
        const double depth = (v - water_y) / (1.0 - water_y);
        col = mix_rgb(rgb_hex(0x0B2436), rgb_hex(0x040C18), depth);
        const double ripple = std::sin(v * 180.0 + fbm(u * 10.0, v * 35.0) * 6.0) * 0.018;
        const RgbF refl = aurora_sample(u + ripple, water_y - (v - water_y) * 1.65);
        add_rgb(col, refl, 0.58 * (1.0 - depth * 0.45));
        const double sheen = 1.0 - smoothstep(0.0, 0.012, v - water_y);
        add_rgb(col, rgb_hex(0x7FF5D8), sheen * 0.35);
    }
    return col;
}

// 5. GlassTides: multi-frequency layered caustic wave contours & specular water ridges
RgbF render_glass_tides(double u, double v) noexcept {
    RgbF col = mix_rgb(rgb_hex(0x144B75), rgb_hex(0x2F88B0), smoothstep(0.0, 1.0, v));
    const double n1 = fbm(u * 5.0, v * 4.5, 3);
    const double n2 = fbm(u * 8.0 + 3.2, v * 6.0 - 1.5, 3);
    // Layered translucent curved caustic wave strata.
    for (int i = 0; i < 6; ++i) {
        const double fi = static_cast<double>(i);
        const double base_y = 0.14 + fi * 0.145;
        const double wave = base_y +
            std::sin(u * (3.8 + fi * 0.55) + fi * 1.2 + n1 * 1.1) * 0.055 +
            std::cos(u * 7.2 - fi * 0.8 + n2 * 0.8) * 0.025;
        const double d = v - wave;
        if (d >= 0.0) {
            const RgbF layer_col = mix_rgb(rgb_hex(0x237CA3), rgb_hex(0x0E375C), fi / 5.5);
            over_rgb(col, layer_col, 0.62);
        }
        // Crisp glowing specular water ridge crest.
        const double crest = std::exp(-std::fabs(d) * 58.0);
        const double core = 1.0 - smoothstep(0.002, 0.008, std::fabs(d));
        add_rgb(col, rgb_hex(0x63D8EB), crest * 0.32);
        over_rgb(col, rgb_hex(0xD8FAFF), core * 0.82);
    }
    // Delicate diagonal glass light refraction.
    const double diag = std::pow(clamp01(1.0 - std::fabs(u + v * 0.7 - 0.85)), 3.0);
    add_rgb(col, rgb_hex(0xA6F2FF), diag * 0.28);
    return col;
}

// 6. AnalogSkies: retro segmented sunset disc, layered warm cumulus cloud bands, water reflection
RgbF render_analog_skies(double u, double v) noexcept {
    const double sea_y = 0.67;
    RgbF col = mix_rgb(rgb_hex(0x3E2F6B), rgb_hex(0xD96552), smoothstep(0.0, 0.42, v));
    col = mix_rgb(col, rgb_hex(0xF5A453), smoothstep(0.35, sea_y, v));

    if (v <= sea_y) {
        // Segmented retro sunset disc.
        const double dx = u - 0.52;
        const double dy = v - 0.50;
        const double dr = std::hypot(dx, dy);
        if (dr < 0.22) {
            const double sm = 1.0 - smoothstep(0.212, 0.22, dr);
            RgbF sc = mix_rgb(rgb_hex(0xFFE07A), rgb_hex(0xF26A3D), smoothstep(0.28, 0.66, v));
            double slice = 1.0;
            if (v > 0.50) {
                const double ph = (v - 0.50) / 0.026;
                const double fr = ph - std::floor(ph);
                slice = smoothstep(0.22, 0.34, fr);
            }
            over_rgb(col, sc, sm * slice);
        }
        // Layered sculpted warm cumulus cloud bands.
        auto cloud_band = [&](double by, double amp, double freq, double ph, const RgbF &top, const RgbF &bot) {
            const double puffs = std::fabs(std::sin(u * freq + ph)) * amp + fbm(u * 9.0 + ph, by * 5.0) * amp * 0.9;
            const double top_edge = by - puffs;
            const double bot_edge = by + 0.035;
            if (v >= top_edge && v <= bot_edge) {
                const double t = clamp01((v - top_edge) / std::max(0.01, bot_edge - top_edge));
                const double edge_a = smoothstep(top_edge, top_edge + 0.008, v) * (1.0 - smoothstep(bot_edge - 0.01, bot_edge, v));
                over_rgb(col, mix_rgb(top, bot, t), edge_a * 0.90);
            }
        };
        cloud_band(0.32, 0.045, 7.5, 0.4, rgb_hex(0xFFD6A8), rgb_hex(0x874F80));
        cloud_band(0.47, 0.055, 6.2, 2.0, rgb_hex(0xFFE0B0), rgb_hex(0x9C4C78));
        cloud_band(0.61, 0.038, 9.0, 1.1, rgb_hex(0xFFC582), rgb_hex(0x6C3869));
    } else {
        // Calm ocean horizon with horizontal shimmering sun reflection bars.
        const double depth = clamp01((v - sea_y) / (1.0 - sea_y));
        col = mix_rgb(rgb_hex(0x8A3E6B), rgb_hex(0x2A1F4A), depth);
        const double wob = std::sin(v * 210.0 + u * 16.0) * 0.025;
        const double width_mask = std::exp(-std::pow((u - 0.52 + wob) / (0.16 - depth * 0.07), 2.0));
        const double bars = smoothstep(0.30, 0.75, 0.5 + 0.5 * std::sin(v * 260.0));
        add_rgb(col, rgb_hex(0xFFD06B), width_mask * bars * (1.0 - depth * 0.45) * 0.92);
        add_rgb(col, rgb_hex(0xFF7B4D), (1.0 - smoothstep(0.0, 0.02, v - sea_y)) * 0.55);
    }
    return col;
}

// 7. MorningFog: 4 receding misty pine-ridge silhouettes with volumetric dawn sunbeams
RgbF render_morning_fog(double u, double v) noexcept {
    RgbF col = mix_rgb(rgb_hex(0xC9DBE3), rgb_hex(0xF5E7D2), smoothstep(0.0, 0.55, v));
    // Soft low dawn sun glow behind mist.
    const double sun_d = std::hypot(u - 0.68, v - 0.24);
    add_rgb(col, rgb_hex(0xFFF3D4), std::exp(-sun_d * 4.2) * 0.65);

    // 4 receding conifer pine ridges with atmospheric mist fade between layers.
    static constexpr std::array<double, 4> kBaseY = {{0.39, 0.51, 0.64, 0.78}};
    static constexpr std::array<uint32_t, 4> kColors = {{0x8BA6B0, 0x62808C, 0x3D5966, 0x1F333D}};
    for (int i = 0; i < 4; ++i) {
        const double fi = static_cast<double>(i);
        const double hill = kBaseY[static_cast<size_t>(i)] +
            std::sin(u * (3.2 + fi * 0.8) + fi * 1.9) * 0.055;
        // Conifer pine tree sawtooth profile along the crest.
        const double tree_freq = 28.0 + fi * 10.0;
        const double tx = u * tree_freq + fi * 5.7;
        const double ti = std::floor(tx);
        const double tf = tx - ti;
        const double tree_h = (0.025 + 0.042 * hash21(ti, fi * 9.0 + 1.0)) * (1.0 - std::fabs(tf * 2.0 - 1.0));
        const double crest = hill - tree_h;
        if (v >= crest) {
            RgbF layer_col = rgb_hex(kColors[static_cast<size_t>(i)]);
            // Soft bottom mist between ridges.
            const double fog = smoothstep(hill + 0.02, hill + 0.14, v) * (i < 3 ? 0.45 : 0.12);
            over_rgb(layer_col, rgb_hex(0xE8ECE8), fog);
            const double aa = smoothstep(crest - 0.004, crest + 0.004, v);
            over_rgb(col, layer_col, aa);
        }
        // Volumetric diagonal dawn sunbeams slicing between layers.
        const double beam_x = u + (v - 0.24) * 0.52;
        const double beam = std::pow(0.5 + 0.5 * std::sin(beam_x * 16.0 - 0.8), 6.0);
        add_rgb(col, rgb_hex(0xFFF0CC), beam * (1.0 - v * 0.65) * 0.11);
    }
    return col;
}

// 8. Evergreen: vertical forest tree trunks with diagonal golden canopy light shafts & forest mist
RgbF render_evergreen(double u, double v) noexcept {
    RgbF col = mix_rgb(rgb_hex(0x164234), rgb_hex(0x3D7A59), smoothstep(0.0, 0.72, v));
    over_rgb(col, rgb_hex(0x9BC27A), smoothstep(0.42, 0.92, v) * 0.35);

    // Three depth layers of vertical tree trunks (back hazy -> front rich dark).
    auto draw_trunks = [&](int count, double w_base, double seed, const RgbF &dark_bark, const RgbF &lit_bark, double alpha) {
        for (int i = 0; i < count; ++i) {
            const double fi = static_cast<double>(i);
            const double tx = (fi + 0.15 + 0.7 * hash21(fi, seed)) / static_cast<double>(count);
            const double lean = (hash21_alt(fi, seed) - 0.5) * 0.035;
            const double x_at_v = tx + lean * (v - 0.5);
            const double half_w = w_base * (0.65 + 0.7 * hash21(seed, fi + 3.0));
            const double dist = std::fabs(u - x_at_v);
            if (dist < half_w) {
                const double norm = (u - x_at_v) / half_w; // -1..1
                const double bark_tex = fbm(u * 60.0, v * 12.0, 2) * 0.25;
                // Lit on left edge facing golden canopy shafts.
                RgbF tc = mix_rgb(lit_bark, dark_bark, smoothstep(-0.85, 0.65, norm + bark_tex));
                const double aa = 1.0 - smoothstep(half_w * 0.85, half_w, dist);
                over_rgb(col, tc, aa * alpha);
            }
        }
    };

    draw_trunks(14, 0.011, 2.0, rgb_hex(0x285E49), rgb_hex(0x528A69), 0.72);
    // Mid canopy mist + golden diagonal sun shafts between back and foreground trunks.
    const double beam_coord = u * 0.92 - v * 0.52;
    const double shafts = std::pow(0.5 + 0.5 * std::sin(beam_coord * 22.0 + 1.3), 5.0) *
                          (1.0 - v * 0.35);
    add_rgb(col, rgb_hex(0xF5E89B), shafts * 0.42);
    draw_trunks(9, 0.019, 17.0, rgb_hex(0x13382B), rgb_hex(0x366B4F), 0.88);
    // Extra light shaft haze grazing foreground trees.
    add_rgb(col, rgb_hex(0xE8F0A8), shafts * 0.16);
    draw_trunks(5, 0.032, 41.0, rgb_hex(0x0A1F18), rgb_hex(0x214734), 0.95);

    // Soft glowing forest floor mist & mossy rim.
    const double mist = smoothstep(0.68, 1.0, v) * (0.45 + 0.35 * fbm(u * 6.0, v * 8.0));
    over_rgb(col, rgb_hex(0xCBE3B5), mist * 0.42);
    return col;
}

// 9. DesertBloom: wind-sculpted S-curve desert sand dunes with crisp lit/shadowed crest lines
RgbF render_desert_bloom(double u, double v) noexcept {
    RgbF col = mix_rgb(rgb_hex(0x8E4268), rgb_hex(0xEB8E59), smoothstep(0.0, 0.42, v));
    col = mix_rgb(col, rgb_hex(0xFFD394), smoothstep(0.32, 0.50, v));

    // Faint pale dusk sun sitting cleanly behind the far dune.
    const double sun_d = std::hypot(u - 0.34, v - 0.30);
    over_rgb(col, rgb_hex(0xFFF0C4), (1.0 - smoothstep(0.08, 0.09, sun_d)) * 0.88);

    auto draw_dune = [&](double base_y, double amp, double freq, double ph, const RgbF &lit, const RgbF &shadow, bool right_lit) {
        const double ridge = base_y + std::sin(u * freq + ph) * amp + std::cos(u * freq * 0.5 - ph * 0.8) * (amp * 0.45);
        if (v < ridge - 0.005) return;
        // S-curve vertical slip-face dividing line meandering downward from the ridge.
        const double slip_x = 0.48 + std::sin((v - base_y) * 9.0 + ph) * 0.19;
        const bool is_lit = right_lit ? (u > slip_x) : (u < slip_x);
        RgbF face = is_lit ? lit : shadow;
        // Subtle wind-ripple micro-striations.
        const double ripple = 0.5 + 0.5 * std::sin((v * 85.0 + u * 18.0) + fbm(u * 6.0, v * 6.0) * 1.6);
        face = mix_rgb(face, rgb_hex(is_lit ? 0xFFE3B0 : 0x4A1D29), ripple * 0.07);
        // Darken softly downslope.
        over_rgb(face, rgb_hex(0x3D1821), clamp01((v - ridge) * 0.55) * 0.25);
        // Crisp razor edge along sunlit dune crest.
        const double crest = 1.0 - smoothstep(0.0, 0.007, v - ridge);
        over_rgb(face, rgb_hex(0xFFE5B5), crest * 0.55);
        const double aa = smoothstep(ridge - 0.003, ridge + 0.003, v);
        over_rgb(col, face, aa);
    };
    draw_dune(0.45, 0.048, 4.2, 0.8, rgb_hex(0xE8955A), rgb_hex(0x9E4A4B), false);
    draw_dune(0.58, 0.062, 3.6, 2.3, rgb_hex(0xDE7D45), rgb_hex(0x7D303A), true);
    draw_dune(0.73, 0.075, 4.8, 0.2, rgb_hex(0xC96234), rgb_hex(0x521E28), false);
    return col;
}

// 10. CityPulse: swirling multi-ribbon fluid-art waves (cobalt, coral, amber)
RgbF render_city_pulse(double u, double v) noexcept {
    RgbF col = mix_rgb(rgb_hex(0x132A52), rgb_hex(0x285A9C), smoothstep(0.0, 1.0, u * 0.5 + v * 0.5));
    const double warp = fbm(u * 3.5, v * 3.5, 3) * 0.14;

    auto ribbon = [&](double y0, double freq, double amp, double ph, double thick, const RgbF &c1, const RgbF &c2) {
        const double cy = y0 + std::sin(u * freq + ph + warp * 5.0) * amp +
            std::cos(u * (freq * 0.55) - ph * 0.7) * (amp * 0.4);
        const double d = std::fabs(v - cy);
        const double band = 1.0 - smoothstep(thick * 0.65, thick, d);
        const double glow = std::exp(-d * 18.0) * 0.24;
        const RgbF rc = mix_rgb(c1, c2, clamp01((u + (v - cy) * 2.5) * 0.9));
        add_rgb(col, rc, glow);
        over_rgb(col, rc, band * 0.90);
        // Crisp bright ribbon crest highlight.
        const double crest = 1.0 - smoothstep(0.002, 0.008, std::fabs(v - (cy - thick * 0.68)));
        add_rgb(col, rgb_hex(0xFFF3E0), crest * 0.65);
    };

    ribbon(0.26, 4.6, 0.14, 0.3, 0.105, rgb_hex(0x2D75D6), rgb_hex(0x5CC4FF));
    ribbon(0.45, 5.1, 0.16, 1.9, 0.095, rgb_hex(0xFF5A6E), rgb_hex(0xFF9E64));
    ribbon(0.64, 4.3, 0.13, 3.2, 0.090, rgb_hex(0xFFAA3B), rgb_hex(0xFFE073));
    ribbon(0.81, 5.4, 0.11, 0.9, 0.085, rgb_hex(0x3174CC), rgb_hex(0xF05F82));
    return col;
}

// 11. OceanMind: refracted underwater caustic cellular mesh & deep turquoise currents
RgbF render_ocean_mind(double u, double v) noexcept {
    RgbF col = mix_rgb(rgb_hex(0x168EB0), rgb_hex(0x062C4A), std::pow(clamp01(v), 0.85));

    // Fast 2-scale Voronoi-style cellular caustic ridge distance (F2 - F1).
    auto caustic_mesh = [](double pu, double pv, double scale, double seed) noexcept -> double {
        const double sx = pu * scale;
        const double sy = pv * scale;
        const double ix = std::floor(sx);
        const double iy = std::floor(sy);
        double f1 = 10.0;
        double f2 = 10.0;
        for (int oy = -1; oy <= 1; ++oy) {
            for (int ox = -1; ox <= 1; ++ox) {
                const double cx = ix + static_cast<double>(ox);
                const double cy = iy + static_cast<double>(oy);
                const double px = cx + 0.15 + 0.7 * hash21(cx + seed, cy - seed);
                const double py = cy + 0.15 + 0.7 * hash21_alt(cx - seed, cy + seed);
                const double d = std::hypot(sx - px, sy - py);
                if (d < f1) {
                    f2 = f1;
                    f1 = d;
                } else if (d < f2) {
                    f2 = d;
                }
            }
        }
        return std::exp(-(f2 - f1) * 14.0);
    };

    const double w = fbm(u * 4.0, v * 4.0, 2) * 0.10;
    const double c1 = caustic_mesh(u + w, v * 1.15 - w, 6.2, 3.0);
    const double c2 = caustic_mesh(u - w * 0.7, v * 1.10 + w * 0.8, 10.5, 19.0);
    const double top_light = clamp01(1.0 - v * 0.72);
    add_rgb(col, rgb_hex(0x5CEFE0), c1 * top_light * 0.65);
    add_rgb(col, rgb_hex(0xC2FFF7), c2 * top_light * 0.42);

    // Subtle deep turquoise current ribbons.
    const double cur = smoothstep(0.68, 0.96, 0.5 + 0.5 * std::sin(u * 6.0 + v * 9.0 + w * 18.0));
    add_rgb(col, rgb_hex(0x1EC4D4), cur * 0.22);

    // Rising micro-bubbles (sparse & subtle so the caustic mesh stays crisp).
    const double bx = std::floor(u * 20.0);
    const double by = std::floor(v * 20.0);
    if (hash21(bx, by) > 0.972) {
        const double px = (bx + 0.25 + 0.5 * hash21_alt(bx, by)) / 20.0;
        const double py = (by + 0.25 + 0.5 * hash21(by, bx)) / 20.0;
        const double d = std::hypot(u - px, v - py);
        const double rim = 1.0 - smoothstep(0.003, 0.0075, std::fabs(d - 0.011));
        add_rgb(col, rgb_hex(0xD8FFFF), rim * 0.38);
    }
    return col;
}

// 12. AutumnPaths: perspective forest walkway flanked by warm autumn foliage & fallen-leaf texture
RgbF render_autumn_paths(double u, double v) noexcept {
    const double vp_y = 0.48;
    // Glowing golden mist backdrop toward vanishing point.
    RgbF col = mix_rgb(rgb_hex(0x6E272A), rgb_hex(0xE89C45), smoothstep(0.0, vp_y, v));
    const double mist_d = std::hypot((u - 0.5) * 1.1, (v - vp_y) * 1.4);
    add_rgb(col, rgb_hex(0xFFE39E), std::exp(-mist_d * 4.5) * 0.72);

    // One-point perspective forest path on lower half (organic smooth fBM foliage texture).
    if (v >= vp_y) {
        const double depth = clamp01((v - vp_y) / (1.0 - vp_y));
        const double path_half = 0.02 + depth * 0.34;
        const double dx = std::fabs(u - 0.5);
        // Smooth organic leaf-carpeted forest banks flanking path.
        const double leaf_f = fbm(u * 24.0, v * 32.0, 3);
        const double leaf_s = fbm(u * 48.0 + 7.3, v * 58.0 - 4.1, 2);
        RgbF bank = mix_rgb(rgb_hex(0x8E2D1E), rgb_hex(0xDC7A2C), smoothstep(0.25, 0.78, leaf_f));
        over_rgb(bank, rgb_hex(0xF5B542), smoothstep(0.64, 0.85, leaf_s) * 0.55);
        over_rgb(bank, rgb_hex(0x3B1815), depth * 0.48);
        col = bank;

        if (dx < path_half) {
            RgbF road = mix_rgb(rgb_hex(0xE8BA78), rgb_hex(0x6E4230), std::pow(depth, 0.72));
            // Smooth dappled fallen leaves & warm light patches on walkway.
            const double dapple = smoothstep(0.55, 0.76, leaf_s);
            over_rgb(road, (leaf_f > 0.52) ? rgb_hex(0xF5B942) : rgb_hex(0xD9522B), dapple * 0.52);
            const double edge = smoothstep(path_half - 0.032, path_half, dx);
            over_rgb(road, rgb_hex(0x8C3522), edge * 0.62);
            col = road;
        }
    }

    // Flanking dark tree trunks lining both sides in perspective.
    static constexpr std::array<double, 8> kTrunks = {{0.06, 0.16, 0.27, 0.36, 0.64, 0.73, 0.84, 0.94}};
    for (size_t i = 0; i < kTrunks.size(); ++i) {
        const double tx = kTrunks[i];
        const double edge_t = std::fabs(tx - 0.5) * 2.0; // closer to edge = thicker/closer
        const double half_w = 0.009 + edge_t * 0.026;
        const double bottom_y = vp_y + 0.05 + edge_t * 0.50;
        if (v <= bottom_y && std::fabs(u - tx) < half_w) {
            const double lit = smoothstep(-half_w, half_w, (tx < 0.5 ? (u - tx) : (tx - u)));
            over_rgb(col, mix_rgb(rgb_hex(0x2B1618), rgb_hex(0x5E3024), lit), 0.96);
        }
    }

    // Dappled warm autumn foliage canopy framing upper arch.
    const double arch_d = std::hypot((u - 0.5) * 0.95, (v - 0.56) * 1.15);
    const double f_n = fbm(u * 14.0, v * 14.0, 3);
    if (v < 0.52 && arch_d + f_n * 0.18 > 0.36) {
        RgbF fol = mix_rgb(rgb_hex(0xC93E28), rgb_hex(0xF5A433), smoothstep(0.25, 0.85, f_n));
        if (f_n < 0.36) over_rgb(fol, rgb_hex(0x6E1B1E), 0.7);
        const double m = smoothstep(0.35, 0.44, arch_d + f_n * 0.18);
        over_rgb(col, fol, m * 0.92);
    }
    return col;
}

// 13. SilentPeaks: minimalist geometric twin mountain summit, golden sun ring & topographic arcs
RgbF render_silent_peaks(double u, double v) noexcept {
    RgbF col = mix_rgb(rgb_hex(0x263859), rgb_hex(0x5D7FA8), smoothstep(0.0, 0.72, v));

    // Fine concentric topographic contour arcs sweeping across sky & valley.
    const double cx = 0.50;
    const double cy = 0.44;
    const double dr = std::hypot(u - cx, v - cy);
    const double topo = 0.5 + 0.5 * std::cos(dr * 78.0 + std::sin(u * 5.0) * 1.4);
    const double topo_line = smoothstep(0.92, 0.99, topo);
    add_rgb(col, rgb_hex(0xB8CFE8), topo_line * 0.24);

    // Minimalist thin golden sun ring behind the saddle.
    const double ring = 1.0 - smoothstep(0.002, 0.007, std::fabs(dr - 0.195));
    over_rgb(col, rgb_hex(0xF2CE7E), ring * 0.92);
    add_rgb(col, rgb_hex(0xF2CE7E), std::exp(-std::fabs(dr - 0.195) * 45.0) * 0.22);

    // Geometric twin mountain summits (crisp sunlit ivory facet vs deep slate-indigo shadow facet).
    auto draw_summit = [&](double px, double base_w, double peak_h, double base_y, const RgbF &lit, const RgbF &shad) {
        const double top_y = base_y - peak_h;
        if (v < top_y - 0.005 || v > base_y) return;
        const double span = (v - top_y) / std::max(0.01, peak_h);
        const double half_w = span * base_w * 0.5;
        const double dx = u - px;
        if (std::fabs(dx) <= half_w) {
            // Crisp zig-zag ridge shadow split line descending from apex.
            const double split = std::sin(span * 8.0) * 0.012;
            RgbF face = (dx < split) ? lit : shad;
            const double aa = smoothstep(0.0, 0.004, half_w - std::fabs(dx));
            over_rgb(col, face, aa);
        }
    };
    draw_summit(0.64, 0.64, 0.34, 0.90, rgb_hex(0xDFE8F2), rgb_hex(0x283C61));
    draw_summit(0.36, 0.62, 0.40, 0.94, rgb_hex(0xF0F5FA), rgb_hex(0x1D2D4A));

    // Clean minimalist horizon valley band at bottom.
    if (v >= 0.86) {
        const double t = smoothstep(0.86, 1.0, v);
        over_rgb(col, rgb_hex(0x18253D), t * 0.88);
        const double line = 1.0 - smoothstep(0.0, 0.005, v - 0.86);
        over_rgb(col, rgb_hex(0xE8C882), line * 0.55);
    }
    return col;
}

RgbF evaluate_palette_pixel(V6DemoPalette palette, double u, double v) noexcept {
    switch (palette) {
    case V6DemoPalette::Sunset:
        return render_sunset(u, v);
    case V6DemoPalette::Teal:
        return render_prism_spiral(
            u, v,
            rgb_hex(0x22C4B4), rgb_hex(0x16A698), // Primary: bin 11 teal (~174 deg)
            rgb_hex(0x2E7CE0), rgb_hex(0x205CB8), // Secondary: bin 14 azure blue (~213 deg)
            rgb_hex(0xA6FFF5), 1.0
        );
    case V6DemoPalette::Magenta:
        return render_prism_spiral(
            u, v,
            rgb_hex(0xE94D9E), rgb_hex(0xCC3582), // Primary: bin 21 magenta (~329 deg)
            rgb_hex(0x8E42E5), rgb_hex(0x6E2BC4), // Secondary: bin 17 violet (~267 deg)
            rgb_hex(0xFFB3DC), -1.0
        );
    case V6DemoPalette::Green:
        return render_prism_spiral(
            u, v,
            rgb_hex(0x4CC958), rgb_hex(0x34AD42), // Primary: bin 8 green (~126 deg)
            rgb_hex(0x1AC2D0), rgb_hex(0x1295A8), // Secondary: bin 12 cyan-teal (~185 deg)
            rgb_hex(0xB8FFBF), 1.0
        );
    case V6DemoPalette::NightDrive:
        return render_night_drive(u, v);
    case V6DemoPalette::NorthernLight:
        return render_northern_light(u, v);
    case V6DemoPalette::GlassTides:
        return render_glass_tides(u, v);
    case V6DemoPalette::AnalogSkies:
        return render_analog_skies(u, v);
    case V6DemoPalette::MorningFog:
        return render_morning_fog(u, v);
    case V6DemoPalette::Evergreen:
        return render_evergreen(u, v);
    case V6DemoPalette::DesertBloom:
        return render_desert_bloom(u, v);
    case V6DemoPalette::CityPulse:
        return render_city_pulse(u, v);
    case V6DemoPalette::OceanMind:
        return render_ocean_mind(u, v);
    case V6DemoPalette::AutumnPaths:
        return render_autumn_paths(u, v);
    case V6DemoPalette::SilentPeaks:
        return render_silent_peaks(u, v);
    }
    return render_sunset(u, v);
}

void append_be32(std::vector<uint8_t> &buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void append_le16(std::vector<uint8_t> &buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

uint32_t png_crc32(const uint8_t *data, size_t len) noexcept {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint32_t>(data[i]);
        for (int bit = 0; bit < 8; ++bit) {
            const uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

uint32_t adler32(const uint8_t *data, size_t len) noexcept {
    constexpr uint32_t kMod = 65521u;
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    for (size_t i = 0; i < len; ++i) {
        s1 += data[i];
        if (s1 >= kMod) s1 -= kMod;
        s2 += s1;
        if (s2 >= kMod) s2 -= kMod;
    }
    return (s2 << 16) | s1;
}

void append_png_chunk(
    std::vector<uint8_t> &out,
    const char type[4],
    const uint8_t *payload,
    size_t payload_len
) {
    append_be32(out, static_cast<uint32_t>(payload_len));
    const size_t crc_start = out.size();
    out.push_back(static_cast<uint8_t>(type[0]));
    out.push_back(static_cast<uint8_t>(type[1]));
    out.push_back(static_cast<uint8_t>(type[2]));
    out.push_back(static_cast<uint8_t>(type[3]));
    if (payload_len > 0) {
        out.insert(out.end(), payload, payload + payload_len);
    }
    const uint32_t crc = png_crc32(out.data() + crc_start, out.size() - crc_start);
    append_be32(out, crc);
}

std::string extract_year_4(std::string_view raw) {
    const std::string t = zlaf::studio::trim_ascii(raw);
    if (t.size() >= 4 &&
        t[0] >= '0' && t[0] <= '9' &&
        t[1] >= '0' && t[1] <= '9' &&
        t[2] >= '0' && t[2] <= '9' &&
        t[3] >= '0' && t[3] <= '9') {
        return t.substr(0, 4);
    }
    return t;
}

int parse_year_int(std::string_view year) noexcept {
    if (year.size() < 4) return 0;
    int value = 0;
    for (int i = 0; i < 4; ++i) {
        const char c = year[static_cast<size_t>(i)];
        if (c < '0' || c > '9') return 0;
        value = value * 10 + (c - '0');
    }
    return value;
}

std::string format_count_label(int track_count) {
    if (track_count == 1) return "1 track";
    return std::to_string(track_count) + " tracks";
}

std::string format_length_label(double total_duration_sec) {
    const int64_t total_sec = std::max<int64_t>(0, std::llround(std::max(0.0, total_duration_sec)));
    const int64_t hours = total_sec / 3600;
    const int64_t minutes = (total_sec % 3600) / 60;
    const int64_t seconds = total_sec % 60;
    char buf[32]{};
    if (hours > 0) {
        std::snprintf(
            buf, sizeof(buf), "%lld:%02lld:%02lld",
            static_cast<long long>(hours),
            static_cast<long long>(minutes),
            static_cast<long long>(seconds)
        );
    } else {
        std::snprintf(
            buf, sizeof(buf), "%02lld:%02lld",
            static_cast<long long>(minutes),
            static_cast<long long>(seconds)
        );
    }
    return std::string(buf);
}

std::string normalize_group_key_path(std::string_view path) {
    std::string key = zlaf::studio::canonical_container_key(path);
    if (key.empty()) {
        key = zlaf::studio::ascii_to_lower(path);
        for (char &c : key) {
            if (c == '\\') c = '/';
        }
    }
    return key;
}

std::vector<uint8_t> extract_container_front_cover(
    const zlaf::studio::ContainerHandle &handle,
    std::string_view item_art_id
) {
    for (const auto &art : handle.artworks) {
        if (zlaf::studio::ascii_iequals(art.role, "front_cover") ||
            zlaf::studio::ascii_iequals(art.id, "front_cover")) {
            const auto &bytes = handle.get_artwork_bytes(art.id);
            if (!bytes.empty()) return bytes;
        }
    }
    if (!item_art_id.empty()) {
        const auto &bytes = handle.get_artwork_bytes(item_art_id);
        if (!bytes.empty()) return bytes;
    }
    if (!handle.artworks.empty()) {
        const auto &bytes = handle.get_artwork_bytes(handle.artworks.front().id);
        if (!bytes.empty()) return bytes;
    }
    return {};
}

void copy_tag_field(char *dst, size_t cap, std::string_view value) noexcept {
    if (dst == nullptr || cap == 0) return;
    const size_t n = std::min(value.size(), cap - 1u);
    if (n > 0) std::memcpy(dst, value.data(), n);
    dst[n] = '\0';
}

bool write_synthetic_stereo_wav(
    const std::filesystem::path &wav_path,
    uint32_t sample_rate,
    uint32_t frames,
    double base_freq_hz
) {
    std::ofstream out(wav_path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const uint32_t data_bytes = frames * 4u;
    const uint32_t riff_bytes = 36u + data_bytes;
    auto put16 = [&](uint16_t v) {
        out.put(static_cast<char>(v & 0xFFu));
        out.put(static_cast<char>((v >> 8) & 0xFFu));
    };
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            out.put(static_cast<char>((v >> (8 * i)) & 0xFFu));
        }
    };
    out.write("RIFF", 4);
    put32(riff_bytes);
    out.write("WAVEfmt ", 8);
    put32(16u);
    put16(1u); // PCM
    put16(2u); // Stereo
    put32(sample_rate);
    put32(sample_rate * 4u);
    put16(4u);
    put16(16u);
    out.write("data", 4);
    put32(data_bytes);

    std::vector<uint8_t> pcm(static_cast<size_t>(data_bytes));
    for (uint32_t f = 0; f < frames; ++f) {
        const double t = static_cast<double>(f) / static_cast<double>(sample_rate);
        const double tail_env = (frames > 1u) ? (static_cast<double>(frames - 1u - f) / 128.0) : 1.0;
        const double env = std::min(1.0, std::min(static_cast<double>(f) / 128.0, tail_env));
        const double l = (0.22 * std::sin(kTwoPi * base_freq_hz * t) +
                          0.09 * std::sin(kTwoPi * (base_freq_hz * 1.5) * t) +
                          0.04 * std::sin(kTwoPi * (base_freq_hz * 2.5) * t)) * env;
        const double r = (0.20 * std::sin(kTwoPi * (base_freq_hz * 1.25) * t) +
                          0.10 * std::sin(kTwoPi * (base_freq_hz * 2.0) * t) +
                          0.04 * std::cos(kTwoPi * (base_freq_hz * 3.0) * t)) * env;
        const int16_t sl = static_cast<int16_t>(std::clamp(std::lround(l * 32767.0), -32000L, 32000L));
        const int16_t sr = static_cast<int16_t>(std::clamp(std::lround(r * 32767.0), -32000L, 32000L));
        const uint16_t ul = static_cast<uint16_t>(sl);
        const uint16_t ur = static_cast<uint16_t>(sr);
        const size_t off = static_cast<size_t>(f) * 4u;
        pcm[off + 0] = static_cast<uint8_t>(ul & 0xFFu);
        pcm[off + 1] = static_cast<uint8_t>((ul >> 8) & 0xFFu);
        pcm[off + 2] = static_cast<uint8_t>(ur & 0xFFu);
        pcm[off + 3] = static_cast<uint8_t>((ur >> 8) & 0xFFu);
    }
    out.write(reinterpret_cast<const char *>(pcm.data()), static_cast<std::streamsize>(data_bytes));
    return static_cast<bool>(out);
}

bool pack_lossless_horizons_v6_album(
    const std::filesystem::path &wav_src_dir,
    const std::filesystem::path &album_path,
    uint32_t sample_rate,
    uint32_t primary_frames,
    bool include_artwork,
    V6DemoPalette primary_palette,
    bool attach_track3_teal_override,
    std::string &err_out
) {
    std::error_code ec;
    if (album_path.has_parent_path()) {
        std::filesystem::create_directories(album_path.parent_path(), ec);
        if (ec) {
            err_out = "could not create album output directory: " + ec.message();
            return false;
        }
    }
    std::filesystem::create_directories(wav_src_dir, ec);
    if (ec) {
        err_out = "could not create v6 album source directory: " + ec.message();
        return false;
    }

    std::vector<std::string> wav_paths;
    std::vector<const char *> wav_ptrs;
    std::vector<zlaf_album_track_info_t> overrides(kPrimaryAlbumTracks.size());
    wav_paths.reserve(kPrimaryAlbumTracks.size());
    wav_ptrs.reserve(kPrimaryAlbumTracks.size());

    for (size_t i = 0; i < kPrimaryAlbumTracks.size(); ++i) {
        const auto &sp = kPrimaryAlbumTracks[i];
        const std::filesystem::path wp = wav_src_dir / ("track_" + std::to_string(i + 1) + ".wav");
        if (!write_synthetic_stereo_wav(wp, sample_rate, primary_frames, sp.freq_hz)) {
            std::error_code rm_ec;
            std::filesystem::remove_all(wav_src_dir, rm_ec);
            err_out = "failed writing synthetic stereo WAV: " + wp.string();
            return false;
        }
        wav_paths.push_back(zlaf::studio::path_to_u8(wp));

        zlaf_album_track_info_t ti{};
        ti.index = static_cast<uint32_t>(i + 1);
        copy_tag_field(ti.title, sizeof(ti.title), sp.title);
        copy_tag_field(ti.artist, sizeof(ti.artist), sp.artist);
        copy_tag_field(ti.isrc, sizeof(ti.isrc), sp.isrc);
        overrides[i] = ti;
    }
    for (const auto &p : wav_paths) {
        wav_ptrs.push_back(p.c_str());
    }

    zlaf_album_metadata_t am{};
    copy_tag_field(am.album, sizeof(am.album), "Lossless Horizons");
    copy_tag_field(am.album_artist, sizeof(am.album_artist), "7ZLAF Studio Ensemble");
    copy_tag_field(am.release_date, sizeof(am.release_date), "2026-12-22");
    copy_tag_field(am.genre, sizeof(am.genre), "Ambient / Electronic");
    am.has_disc_number = 1;
    am.disc_number = 1;
    am.has_disc_total = 1;
    am.disc_total = 1;

    const std::string album_u8 = zlaf::studio::path_to_u8(album_path);
    zlaf_album_pack_options_t pack_opts{};
    pack_opts.chunk_frames = 16384u;
    pack_opts.worker_threads = 2;
    pack_opts.compression_level = 3;
    pack_opts.use_lms = 1;
    pack_opts.use_xz = 1;
    pack_opts.compute_replaygain = 1;
    pack_opts.overwrite = 1;
    pack_opts.force_comp_flags = -1;
    pack_opts.force_submode = -1;

    char cerr[512]{};
    const int pack_rc = zlaf_album_pack_files(
        wav_ptrs.data(),
        wav_ptrs.size(),
        album_u8.c_str(),
        &am,
        overrides.data(),
        &pack_opts,
        cerr,
        sizeof(cerr)
    );
    {
        std::error_code rm_ec;
        std::filesystem::remove_all(wav_src_dir, rm_ec);
    }
    if (pack_rc != ZLAF_OK) {
        err_out = cerr[0] ? std::string(cerr) : "zlaf_album_pack_files failed";
        return false;
    }

    if (include_artwork) {
        const std::vector<uint8_t> primary_cover = make_v6_cover_png(primary_palette, 256u, 256u);
        {
            zlaf_album_edit_options_t ed{};
            ed.track_index = -1;
            ed.new_art_id = "front_cover";
            ed.new_art_role = "front_cover";
            ed.new_art_bytes = primary_cover.data();
            ed.new_art_len = primary_cover.size();
            cerr[0] = '\0';
            if (zlaf_album_edit_inplace(album_u8.c_str(), &ed, cerr, sizeof(cerr)) != ZLAF_OK) {
                err_out = cerr[0] ? std::string(cerr) : "zlaf_album_edit_inplace front_cover failed";
                return false;
            }
        }

        if (attach_track3_teal_override) {
            const std::vector<uint8_t> track3_cover = make_v6_cover_png(V6DemoPalette::Teal, 256u, 256u);
            zlaf_album_edit_options_t ed{};
            ed.track_index = -1;
            ed.new_art_id = "track_03_custom";
            ed.new_art_role = "track_cover";
            ed.new_art_bytes = track3_cover.data();
            ed.new_art_len = track3_cover.size();
            cerr[0] = '\0';
            if (zlaf_album_edit_inplace(album_u8.c_str(), &ed, cerr, sizeof(cerr)) != ZLAF_OK) {
                err_out = cerr[0] ? std::string(cerr) : "zlaf_album_edit_inplace track_03_custom failed";
                return false;
            }
        }

        zlaf_album_probe_t probe{};
        cerr[0] = '\0';
        const int probe_rc = zlaf_album_probe_file(album_u8.c_str(), &probe, cerr, sizeof(cerr));
        if (probe_rc != ZLAF_OK || probe.manifest_json == nullptr) {
            zlaf_album_free_probe(&probe);
            err_out = cerr[0] ? std::string(cerr) : "zlaf_album_probe_file failed after artwork attach";
            return false;
        }
        const bool has_album_rg = (probe.album_meta.has_replaygain_album_db != 0);
        zlaf::studio::JsonValue doc;
        const bool parsed_ok = zlaf::studio::parse_json(
            std::string_view(probe.manifest_json, probe.manifest_json_len),
            doc
        );
        zlaf_album_free_probe(&probe);
        if (!parsed_ok || !doc.is_object()) {
            err_out = "failed parsing v6 album manifest JSON for artwork link patch";
            return false;
        }

        auto root_obj = doc.as_object();
        if (auto it = root_obj.find("tracks"); it != root_obj.end() && it->second.is_array()) {
            auto arr = it->second.as_array();
            for (size_t ti = 0; ti < arr.size(); ++ti) {
                if (!arr[ti].is_object()) continue;
                auto tobj = arr[ti].as_object();
                tobj["art_id"] = std::string(
                    (attach_track3_teal_override && ti == 2u) ? "track_03_custom" : "front_cover"
                );
                arr[ti] = zlaf::studio::JsonValue(std::move(tobj));
            }
            root_obj["tracks"] = zlaf::studio::JsonValue(std::move(arr));
            const std::string patched =
                zlaf::studio::serialize_json(zlaf::studio::JsonValue(std::move(root_obj)), false);
            zlaf_album_edit_options_t patch_opts{};
            patch_opts.track_index = -1;
            patch_opts.manifest_json_patch = patched.c_str();
            cerr[0] = '\0';
            if (zlaf_album_edit_inplace(album_u8.c_str(), &patch_opts, cerr, sizeof(cerr)) != ZLAF_OK) {
                err_out = cerr[0] ? std::string(cerr) : "zlaf_album_edit_inplace manifest art_id patch failed";
                return false;
            }
        }

        if (!has_album_rg) {
            zlaf_album_metadata_t rg_meta{};
            cerr[0] = '\0';
            if (zlaf_album_rg_tag_inplace(album_u8.c_str(), &rg_meta, cerr, sizeof(cerr)) != ZLAF_OK) {
                err_out = cerr[0] ? std::string(cerr) : "zlaf_album_rg_tag_inplace failed";
                return false;
            }
        }
    }

    return true;
}

bool is_hidden_or_db_filename(std::string_view filename) noexcept {
    if (filename.empty()) return false;
    if (filename.front() == '.') return true;
    const std::string low = zlaf::studio::ascii_to_lower(filename);
    if (low == "thumbs.db" || low == "desktop.ini") return true;
    auto ends_with = [&low](std::string_view suffix) noexcept {
        return low.size() >= suffix.size() &&
               low.compare(low.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    return ends_with(".db") || ends_with(".sqlite") || ends_with(".sqlite3") ||
           ends_with(".db-wal") || ends_with(".db-shm") || ends_with(".wal") ||
           ends_with(".shm");
}

std::string normalize_rel_slashes(const std::filesystem::path &p) {
    std::string s = zlaf::studio::path_to_u8(p);
    for (char &c : s) {
        if (c == '\\') c = '/';
    }
    return s;
}

void walk_and_record_tree(
    const std::filesystem::path &root_dir,
    std::string_view root_label,
    std::string_view root_detail,
    bool count_hidden_in_report,
    V6LibraryFolderTestReport &report
) {
    std::error_code ec;
    if (!std::filesystem::exists(root_dir, ec) || ec) return;

    V6LibraryFolderTreeEntry root_entry;
    root_entry.rel_path = std::string(root_label) + "/";
    root_entry.is_dir = true;
    root_entry.size_bytes = 0;
    root_entry.role = "root-dir";
    root_entry.detail = std::string(root_detail);
    report.entries.push_back(std::move(root_entry));

    std::vector<std::filesystem::path> discovered;
    for (std::filesystem::recursive_directory_iterator it(
             root_dir, std::filesystem::directory_options::skip_permission_denied, ec
         ), end;
         it != end && !ec;
         it.increment(ec)) {
        discovered.push_back(it->path());
    }
    ec.clear();

    std::sort(discovered.begin(), discovered.end(), [&root_dir](const std::filesystem::path &a, const std::filesystem::path &b) {
        std::error_code r_ec;
        const std::string ra = normalize_rel_slashes(std::filesystem::relative(a, root_dir, r_ec));
        const std::string rb = normalize_rel_slashes(std::filesystem::relative(b, root_dir, r_ec));
        return ra < rb;
    });

    for (const auto &p : discovered) {
        std::error_code item_ec;
        const bool is_dir = std::filesystem::is_directory(p, item_ec);
        item_ec.clear();
        const std::string rel = std::string(root_label) + "/" +
                                normalize_rel_slashes(std::filesystem::relative(p, root_dir, item_ec)) +
                                (is_dir ? "/" : "");
        item_ec.clear();

        const std::string fname = zlaf::studio::path_to_u8(p.filename());
        if (count_hidden_in_report && is_hidden_or_db_filename(fname)) {
            ++report.hidden_files_found;
        }

        V6LibraryFolderTreeEntry ent;
        ent.rel_path = rel;
        ent.is_dir = is_dir;

        if (is_dir) {
            ent.size_bytes = 0;
            ent.role = "directory";
            const std::string fname_l = zlaf::studio::ascii_to_lower(fname);
            if (fname_l == "playlists") {
                ent.detail = "User playlists (.zlafpl & .m3u8)";
            } else if (fname_l.find("tracks") != std::string::npos) {
                ent.detail = "Fast-unpacked standalone v6 tracks (zlaf_album_unpack_fast)";
            } else {
                ent.detail = "User album/artist subfolder";
            }
        } else {
            const uint64_t sz = std::filesystem::file_size(p, item_ec);
            ent.size_bytes = item_ec ? 0u : sz;
            ++report.total_files;
            report.total_bytes += ent.size_bytes;

            const std::string ext = zlaf::studio::ascii_to_lower(zlaf::studio::path_to_u8(p.extension()));
            const std::string u8 = zlaf::studio::path_to_u8(p);

            if (ext == ".7zlaf") {
                if (zlaf_album_is_v6_file(u8.c_str()) != 0) {
                    zlaf_album_probe_t probe{};
                    char perr[256]{};
                    if (zlaf_album_probe_file(u8.c_str(), &probe, perr, sizeof(perr)) == ZLAF_OK) {
                        const bool multi = (probe.is_album != 0 || probe.track_count > 1u);
                        ent.role = multi ? "v6-album-container" : "v6-unpacked-track";
                        std::ostringstream oss;
                        if (multi) {
                            oss << probe.track_count << " gapless tracks, "
                                << probe.artwork_count << " embedded artworks, RG2.0="
                                << (probe.album_meta.has_replaygain_album_db ? "yes" : "no")
                                << ", " << probe.sample_rate << " Hz/" << probe.bit_depth << "-bit";
                        } else {
                            oss << "Unpacked 7ZLAF v6 single track ("
                                << probe.artwork_count << " artwork, "
                                << probe.sample_rate << " Hz/" << probe.bit_depth << "-bit)";
                        }
                        ent.detail = oss.str();
                        zlaf_album_free_probe(&probe);
                    } else {
                        ent.role = "v6-container";
                        ent.detail = "7ZLAF v6 file";
                    }
                } else {
                    ent.role = "standalone-track";
                    const auto info = zlaf::studio::inspect_audio_tags_and_art(u8);
                    std::ostringstream oss;
                    oss << "Album=\"" << info.tag_value("album")
                        << "\", Title=\"" << info.tag_value("title")
                        << "\", art=" << (info.art_bytes.empty() ? std::string("none")
                                                                 : (std::to_string(info.art_bytes.size()) + " B"));
                    ent.detail = oss.str();
                }
            } else if (ext == ".7zart") {
                ent.role = "sidecar-artwork";
                ent.detail = "LZMA2 [7ZART] sidecar artwork (write_sidecar_7zart)";
            } else if (ext == ".zlafpl") {
                ent.role = "playlist-zlafpl";
                ent.detail = "Mixed-mode JSON playlist (AudioQueue::save_playlist)";
            } else if (ext == ".m3u8") {
                ent.role = "playlist-m3u8";
                ent.detail = "Extended UTF-8 M3U8 playlist (#EXTZLAF + #EXTINF)";
            } else if (ext == ".txt") {
                ent.role = "rip-log";
                ent.detail = "CD Ripper verification log";
            } else {
                ent.role = "other-file";
                ent.detail = "Non-audio file";
            }
        }

        report.entries.push_back(std::move(ent));
    }
}

bool matches_search(const V6AlbumGroup &group, std::string_view query) {
    if (query.empty()) return true;
    return zlaf::studio::ascii_icontains(group.title, query) ||
           zlaf::studio::ascii_icontains(group.artist, query) ||
           zlaf::studio::ascii_icontains(group.genre, query) ||
           zlaf::studio::ascii_icontains(group.year, query);
}

std::string format_album_count_label(int album_count) {
    if (album_count == 1) return "1 album";
    return std::to_string(album_count) + " albums";
}

std::string format_track_mm_ss(double duration_sec) {
    if (!(duration_sec > 0.0) || duration_sec > 24.0 * 3600.0) {
        return "\xE2\x80\x94";
    }
    const int total = static_cast<int>(duration_sec + 0.5);
    const int mm = total / 60;
    const int sec = total % 60;
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%d:%02d", mm, sec);
    return std::string(buf);
}

double resolve_item_duration_sec(
    const zlaf::studio::QueueItem &item,
    size_t queue_index,
    int active_queue_idx,
    double active_track_duration_sec,
    const zlaf::studio::TrackMetadataInfo *probed
) {
    double d = item.duration_sec;
    if (!(d > 0.0) && item.album_container != nullptr) {
        if (item.album_track_vec_index < item.album_container->tracks.size()) {
            const auto &tr = item.album_container->tracks[item.album_track_vec_index];
            const uint32_t tr_sr = tr.sample_rate > 0u
                                       ? tr.sample_rate
                                       : item.album_container->probe.sample_rate;
            if (tr.end_sample > tr.start_sample && tr_sr > 0u) {
                d = static_cast<double>(tr.end_sample - tr.start_sample) /
                    static_cast<double>(tr_sr);
            }
        }
        if (!(d > 0.0) && item.end_sample > item.start_sample &&
            item.album_container->probe.sample_rate > 0u) {
            d = static_cast<double>(item.end_sample - item.start_sample) /
                static_cast<double>(item.album_container->probe.sample_rate);
        }
    }
    if (!(d > 0.0) && probed != nullptr && probed->duration_sec > 0.0) {
        d = probed->duration_sec;
    }
    if (!(d > 0.0) && active_queue_idx >= 0 &&
        static_cast<int>(queue_index) == active_queue_idx &&
        active_track_duration_sec > 0.0) {
        d = active_track_duration_sec;
    }
    return d > 0.0 ? d : 0.0;
}

std::vector<uint8_t> read_playlist_head_bytes(const std::filesystem::path &path, size_t max_bytes = 262144u) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return {};
    std::vector<uint8_t> buf;
    buf.reserve(std::min<size_t>(max_bytes, 4096u));
    char chunk[4096];
    while (ifs && buf.size() < max_bytes) {
        const size_t want = std::min(sizeof(chunk), max_bytes - buf.size());
        ifs.read(chunk, static_cast<std::streamsize>(want));
        const std::streamsize got = ifs.gcount();
        if (got <= 0) break;
        buf.insert(buf.end(), reinterpret_cast<const uint8_t *>(chunk), reinterpret_cast<const uint8_t *>(chunk) + got);
    }
    return buf;
}

void parse_playlist_preview(const std::filesystem::path &path, V6PlaylistEntry &entry) {
    const std::string ext = zlaf::studio::ascii_to_lower(zlaf::studio::path_to_u8(path.extension()));
    if (ext == ".zlafpl") {
        entry.format_label = "ZLAFPL";
    } else if (ext == ".m3u8") {
        entry.format_label = "M3U8";
    } else {
        entry.format_label = "M3U";
    }
    entry.name = normalize_library_label(zlaf::studio::path_to_u8(path.stem()));
    if (entry.name.empty()) {
        entry.name = zlaf::studio::path_to_u8(path.filename());
    }
    entry.folder_label = zlaf::studio::path_to_u8(path.parent_path().filename());
    if (entry.folder_label.empty()) {
        entry.folder_label = zlaf::studio::path_to_u8(path.parent_path());
    }

    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        entry.missing = true;
        entry.track_count = -1;
        entry.count_label = "File missing";
        return;
    }

    const auto bytes = read_playlist_head_bytes(path);
    if (bytes.empty()) {
        entry.track_count = 0;
        entry.count_label = format_count_label(0);
        return;
    }
    const std::string_view text(reinterpret_cast<const char *>(bytes.data()), bytes.size());

    if (ext == ".zlafpl") {
        zlaf::studio::JsonValue doc;
        if (zlaf::studio::parse_json(text, doc) && doc.is_object()) {
            const auto &obj = doc.as_object();
            if (auto it = obj.find("name"); it != obj.end() && it->second.is_string()) {
                const std::string nm = normalize_library_label(it->second.as_string());
                if (!nm.empty()) entry.name = nm;
            }
            if (auto it = obj.find("items"); it != obj.end() && it->second.is_array()) {
                entry.track_count = static_cast<int>(it->second.as_array().size());
                entry.count_label = format_count_label(entry.track_count);
            } else if (auto it2 = obj.find("tracks"); it2 != obj.end() && it2->second.is_array()) {
                entry.track_count = static_cast<int>(it2->second.as_array().size());
                entry.count_label = format_count_label(entry.track_count);
            }
        }
    } else {
        int count = 0;
        size_t pos = 0;
        while (pos < text.size()) {
            size_t eol = text.find('\n', pos);
            if (eol == std::string_view::npos) eol = text.size();
            std::string_view line = text.substr(pos, eol - pos);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            const std::string trimmed = zlaf::studio::trim_ascii(line);
            if (trimmed.rfind("#PLAYLIST:", 0) == 0) {
                const std::string nm = normalize_library_label(trimmed.substr(10));
                if (!nm.empty()) entry.name = nm;
            } else if (!trimmed.empty() && trimmed.front() != '#') {
                ++count;
            }
            pos = eol + 1;
        }
        entry.track_count = count;
        entry.count_label = format_count_label(count);
    }
}

bool write_binary_file(const std::filesystem::path &path, const uint8_t *data, size_t len) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    if (len > 0) {
        ofs.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(len));
    }
    return ofs.good();
}

std::vector<uint8_t> make_stereo_sine_pcm16(
    uint32_t sample_rate,
    uint32_t frames,
    double freq_l_hz,
    double freq_r_hz
) {
    std::vector<uint8_t> pcm;
    pcm.resize(static_cast<size_t>(frames) * 4u);
    for (uint32_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sample_rate);
        const double env = std::min(1.0, std::min(
            static_cast<double>(i) / 128.0,
            static_cast<double>(frames - 1u - i) / 128.0
        ));
        const int16_t sl = static_cast<int16_t>(std::lround(
            std::sin(kTwoPi * freq_l_hz * t) * env * 12000.0
        ));
        const int16_t sr = static_cast<int16_t>(std::lround(
            std::sin(kTwoPi * freq_r_hz * t) * env * 12000.0
        ));
        const size_t off = static_cast<size_t>(i) * 4u;
        const uint16_t ul = static_cast<uint16_t>(sl);
        const uint16_t ur = static_cast<uint16_t>(sr);
        pcm[off + 0] = static_cast<uint8_t>(ul & 0xFFu);
        pcm[off + 1] = static_cast<uint8_t>((ul >> 8) & 0xFFu);
        pcm[off + 2] = static_cast<uint8_t>(ur & 0xFFu);
        pcm[off + 3] = static_cast<uint8_t>((ur >> 8) & 0xFFu);
    }
    return pcm;
}

bool encode_fixture_track(
    const std::filesystem::path &out_path,
    const std::vector<uint8_t> &pcm,
    uint32_t sample_rate,
    const std::string &title,
    const std::string &artist,
    const std::string &album,
    const std::string &year,
    const std::string &genre,
    int track_number,
    const std::vector<uint8_t> *artwork_png,
    std::string &err_out
) {
    zlaf::studio::JsonObject tags;
    tags["title"] = title;
    tags["artist"] = artist;
    tags["album_artist"] = artist;
    tags["album"] = album;
    tags["year"] = year;
    tags["genre"] = genre;
    tags["track_number"] = std::to_string(track_number);
    const std::string tags_json = zlaf::studio::serialize_json(zlaf::studio::JsonValue(std::move(tags)), false);

    zlaf_encode_options_t opts{};
    opts.backend = ZLAF_BACKEND_V6_POTATO;
    opts.tags_json = tags_json.c_str();
    if (artwork_png != nullptr && !artwork_png->empty()) {
        opts.artwork_data = artwork_png->data();
        opts.artwork_len = artwork_png->size();
    } else {
        opts.artwork_data = nullptr;
        opts.artwork_len = 0;
    }

    uint8_t *encoded = nullptr;
    size_t encoded_len = 0;
    const int rc = zlaf_encode_pcm_to_v5_buffer(
        pcm.data(),
        pcm.size(),
        2,
        2,
        sample_rate,
        &opts,
        &encoded,
        &encoded_len,
        nullptr
    );
    if (rc != ZLAF_OK || encoded == nullptr || encoded_len == 0) {
        if (encoded != nullptr) zlaf_free_buffer(encoded);
        const char *msg = zlaf_status_message(rc);
        err_out = "zlaf_encode_pcm_to_v5_buffer failed for " + out_path.string() + ": " +
                  (msg ? msg : "unknown error");
        return false;
    }

    const bool ok = write_binary_file(out_path, encoded, encoded_len);
    zlaf_free_buffer(encoded);
    if (!ok) {
        err_out = "failed writing fixture file: " + out_path.string();
        return false;
    }
    return true;
}

V6AlbumGroup make_concept_album_group(const ConceptAlbumSpec &spec) {
    V6AlbumGroup g;
    g.title = spec.title;
    g.artist = std::string(spec.artist) + " (Concept preview)";
    g.year = spec.year;
    g.genre = std::string(spec.genre) + " (Concept preview)";
    g.first_queue_index = -1;
    g.track_count = spec.track_count;
    g.total_duration_sec = spec.duration_sec;
    g.count_label = format_count_label(spec.track_count);
    g.length_label = format_length_label(spec.duration_sec);
    g.playing = false;
    g.concept_sample = true;
    g.cover_bytes = make_v6_cover_png(spec.palette);
    return g;
}

} // namespace

std::string normalize_library_label(std::string_view raw) {
    /* DEF-13(a): hostile tag text is sanitised before whitespace collapsing —
     * control characters become spaces, BiDi override/isolate characters are
     * stripped, so tiles/rows/search keys all render clean text. */
    const std::string cleaned = zlaf::studio::sanitize_display_text(raw);
    std::string out;
    out.reserve(cleaned.size());
    bool in_ws = true; // skip leading whitespace
    for (unsigned char c : cleaned) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') {
            if (!in_ws) {
                out.push_back(' ');
                in_ws = true;
            }
        } else {
            out.push_back(static_cast<char>(c));
            in_ws = false;
        }
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string normalize_library_key(std::string_view raw) {
    return zlaf::studio::ascii_to_lower(normalize_library_label(raw));
}

namespace {

std::vector<V6MusicAlbumSection> build_v6_music_sections_internal(
    const zlaf::studio::AudioQueue &queue,
    int active_queue_idx,
    std::string_view search_query,
    int sort_mode,
    bool include_concept_preview,
    double active_track_duration_sec
) {
    std::vector<V6MusicAlbumSection> sections;
    sections.reserve(queue.items.size() + (include_concept_preview ? kSecondaryAlbumSpecs.size() : 0));

    std::unordered_map<std::string, size_t> key_to_section;
    std::unordered_map<std::string, zlaf::studio::TrackMetadataInfo> probe_cache;
    std::unordered_set<std::string> real_titles_lower;

    for (size_t i = 0; i < queue.items.size(); ++i) {
        const auto &item = queue.items[i];

        std::string key;
        std::string title;
        std::string artist;
        std::string track_artist;
        std::string track_title;
        std::string year;
        std::string genre;
        double duration_sec = 0.0;
        std::vector<uint8_t> cover_candidate;

        if (item.album_container != nullptr) {
            const auto &handle = *item.album_container;
            const std::string cpath = !handle.canonical_path.empty() ? handle.canonical_path : handle.file_path;
            key = "C\x1F" + normalize_group_key_path(cpath.empty() ? item.file_path : cpath);

            title = normalize_library_label(handle.album_meta.album);
            if (title.empty()) title = normalize_library_label(item.album);
            if (title.empty() && !item.file_path.empty()) {
                title = normalize_library_label(
                    zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(item.file_path).stem())
                );
            }
            if (title.empty()) title = "Unknown Album";

            artist = normalize_library_label(handle.album_meta.album_artist);
            if (artist.empty()) artist = normalize_library_label(item.artist);
            if (artist.empty()) artist = "Unknown Artist";

            track_artist = normalize_library_label(item.artist);
            if (track_artist.empty()) track_artist = artist;
            track_title = normalize_library_label(item.display_name());

            year = extract_year_4(handle.album_meta.release_date);
            if (year.empty()) year = extract_year_4(item.year);

            genre = normalize_library_label(handle.album_meta.genre);
            duration_sec = resolve_item_duration_sec(item, i, active_queue_idx, active_track_duration_sec, nullptr);

            if (key_to_section.find(key) == key_to_section.end()) {
                cover_candidate = extract_container_front_cover(handle, item.art_id);
            }
        } else {
            const zlaf::studio::TrackMetadataInfo *probed = nullptr;
            if (!item.is_cd_track && !item.file_path.empty()) {
                const std::string pkey = normalize_group_key_path(item.file_path);
                auto pit = probe_cache.find(pkey);
                if (pit == probe_cache.end()) {
                    pit = probe_cache.emplace(pkey, zlaf::studio::inspect_audio_tags_and_art(item.file_path)).first;
                }
                probed = &pit->second;
            }

            title = normalize_library_label(item.album);
            if (title.empty() && probed != nullptr) {
                title = normalize_library_label(probed->tag_value("album"));
            }
            if (title.empty()) title = "Unknown Album";
            const std::string norm_title = normalize_library_key(title);

            if (probed != nullptr) {
                artist = normalize_library_label(probed->tag_value("album_artist"));
                if (artist.empty()) artist = normalize_library_label(probed->tag_value("albumartist"));
            }
            if (artist.empty()) artist = normalize_library_label(item.artist);
            if (artist.empty() && probed != nullptr) {
                artist = normalize_library_label(probed->tag_value("artist"));
            }
            if (artist.empty()) artist = "Unknown Artist";

            track_artist = normalize_library_label(item.artist);
            if (track_artist.empty() && probed != nullptr) {
                track_artist = normalize_library_label(probed->tag_value("artist"));
            }
            if (track_artist.empty()) track_artist = artist;

            track_title = normalize_library_label(item.title);
            if (track_title.empty() && probed != nullptr) {
                track_title = normalize_library_label(probed->tag_value("title"));
            }
            if (track_title.empty()) track_title = normalize_library_label(item.display_name());

            year = extract_year_4(item.year);
            if (year.empty() && probed != nullptr) {
                year = extract_year_4(probed->tag_value("year"));
                if (year.empty()) year = extract_year_4(probed->tag_value("date"));
            }

            if (probed != nullptr) {
                genre = normalize_library_label(probed->tag_value("genre"));
            }
            duration_sec = resolve_item_duration_sec(item, i, active_queue_idx, active_track_duration_sec, probed);

            if (!item.art_bytes.empty()) {
                cover_candidate = item.art_bytes;
            } else if (probed != nullptr && !probed->art_bytes.empty()) {
                cover_candidate = probed->art_bytes;
            }

            // Guarantee one single "Unknown Album" group regardless of artist or whitespace/case differences.
            if (norm_title.empty() || norm_title == "unknown album") {
                title = "Unknown Album";
                key = "A\x1Funknown album";
            } else {
                const std::string norm_artist = normalize_library_key(artist);
                key = "A\x1F" + norm_title + "\x1F" + norm_artist;
            }
        }

        const bool is_album_v6 = item.is_album_track ||
            (item.album_container && (item.album_container->probe.is_album != 0 || item.album_container->tracks.size() > 1));

        V6MusicTrackEntry tr;
        tr.queue_index = static_cast<int>(i);
        tr.title = track_title;
        tr.artist = track_artist;
        tr.length_label = format_track_mm_ss(duration_sec);
        tr.is_album_track = is_album_v6;
        tr.playing = (active_queue_idx >= 0 && static_cast<int>(i) == active_queue_idx);
        tr.unresolved = item.unresolved;
        if (is_album_v6) {
            const int trk_no = item.track_number > 0
                ? item.track_number
                : static_cast<int>(item.album_track_vec_index + 1);
            char bbuf[32];
            std::snprintf(bbuf, sizeof(bbuf), "Album #%02d", std::max(1, trk_no));
            tr.badge_text = bbuf;
            tr.track_label = std::to_string(std::max(1, trk_no));
        } else if (item.is_cd_track) {
            char bbuf[32];
            std::snprintf(bbuf, sizeof(bbuf), "CD #%02d", std::max(1, item.track_number));
            tr.badge_text = bbuf;
            tr.track_label = std::to_string(std::max(1, item.track_number));
        } else {
            tr.badge_text = "Single";
            tr.track_label = item.track_number > 0 ? std::to_string(item.track_number) : "";
        }

        auto git = key_to_section.find(key);
        if (git == key_to_section.end()) {
            V6MusicAlbumSection sec;
            V6AlbumGroup &g = sec.album;
            g.album_key = key;
            g.title = title;
            g.artist = artist;
            g.artist_key = normalize_library_key(artist);
            if (g.artist_key.empty()) g.artist_key = "unknown artist";
            g.year = year;
            g.genre = genre;
            g.genre_key = genre.empty() ? std::string("unknown genre") : normalize_library_key(genre);
            g.first_queue_index = static_cast<int>(i);
            g.queue_indices.push_back(static_cast<int>(i));
            g.track_count = 1;
            g.total_duration_sec = duration_sec > 0.0 ? duration_sec : 0.0;
            g.playing = tr.playing;
            g.concept_sample = false;
            g.cover_bytes = std::move(cover_candidate);
            if (tr.track_label.empty()) tr.track_label = "1";

            real_titles_lower.insert(normalize_library_key(g.title));
            sec.tracks.push_back(std::move(tr));
            key_to_section.emplace(std::move(key), sections.size());
            sections.push_back(std::move(sec));
        } else {
            V6MusicAlbumSection &sec = sections[git->second];
            V6AlbumGroup &g = sec.album;
            ++g.track_count;
            g.queue_indices.push_back(static_cast<int>(i));
            if (duration_sec > 0.0) g.total_duration_sec += duration_sec;
            if (tr.playing) g.playing = true;
            if (g.year.empty() && !year.empty()) g.year = year;
            if (g.genre.empty() && !genre.empty()) {
                g.genre = genre;
                g.genre_key = normalize_library_key(genre);
            }
            if (g.cover_bytes.empty() && !cover_candidate.empty()) {
                g.cover_bytes = std::move(cover_candidate);
            }
            // If multiple artists collapse into the single "Unknown Album" bucket, show "Various Artists" cleanly.
            if (g.album_key == "A\x1Funknown album" &&
                normalize_library_key(artist) != g.artist_key) {
                g.artist = "Various Artists";
                g.artist_key = "various artists";
            }
            if (tr.track_label.empty()) {
                tr.track_label = std::to_string(sec.tracks.size() + 1);
            }
            sec.tracks.push_back(std::move(tr));
        }
    }

    for (auto &sec : sections) {
        sec.album.count_label = format_count_label(sec.album.track_count);
        sec.album.length_label = format_length_label(sec.album.total_duration_sec);
    }

    if (include_concept_preview) {
        for (const auto &spec : kSecondaryAlbumSpecs) {
            if (real_titles_lower.contains(normalize_library_key(spec.title))) {
                continue;
            }
            V6MusicAlbumSection sec;
            sec.album = make_concept_album_group(spec);
            sec.album.album_key = "P\x1F" + normalize_library_key(spec.title);
            sec.album.artist_key = normalize_library_key(spec.artist);
            sec.album.genre_key = normalize_library_key(spec.genre);
            sections.push_back(std::move(sec));
        }
    }

    const std::string trimmed_query = normalize_library_label(search_query);
    if (!trimmed_query.empty()) {
        std::vector<V6MusicAlbumSection> filtered;
        filtered.reserve(sections.size());
        for (auto &sec : sections) {
            const bool album_hit = matches_search(sec.album, trimmed_query);
            if (album_hit) {
                filtered.push_back(std::move(sec));
                continue;
            }
            std::vector<V6MusicTrackEntry> matching_tracks;
            for (auto &tr : sec.tracks) {
                if (zlaf::studio::ascii_icontains(tr.title, trimmed_query) ||
                    zlaf::studio::ascii_icontains(tr.artist, trimmed_query)) {
                    matching_tracks.push_back(std::move(tr));
                }
            }
            if (!matching_tracks.empty()) {
                sec.tracks = std::move(matching_tracks);
                filtered.push_back(std::move(sec));
            }
        }
        sections = std::move(filtered);
    }

    if (sort_mode >= 0) {
        auto less_ci = [](std::string_view a, std::string_view b) -> int {
            const std::string la = zlaf::studio::ascii_to_lower(a);
            const std::string lb = zlaf::studio::ascii_to_lower(b);
            if (la < lb) return -1;
            if (la > lb) return 1;
            return 0;
        };

        std::stable_sort(sections.begin(), sections.end(), [sort_mode, &less_ci](const V6MusicAlbumSection &sa, const V6MusicAlbumSection &sb) {
            const auto &a = sa.album;
            const auto &b = sb.album;
            if (a.concept_sample != b.concept_sample) return !a.concept_sample;
            switch (sort_mode) {
            case 0: {
                const int ct = less_ci(a.title, b.title);
                if (ct != 0) return ct < 0;
                return less_ci(a.artist, b.artist) < 0;
            }
            case 1: {
                const int ca = less_ci(a.artist, b.artist);
                if (ca != 0) return ca < 0;
                return less_ci(a.title, b.title) < 0;
            }
            case 2: {
                if (a.genre.empty() != b.genre.empty()) return !a.genre.empty();
                const int cg = less_ci(a.genre, b.genre);
                if (cg != 0) return cg < 0;
                return less_ci(a.title, b.title) < 0;
            }
            case 3: {
                const int ya = parse_year_int(a.year);
                const int yb = parse_year_int(b.year);
                if (ya != yb) return ya > yb;
                return less_ci(a.title, b.title) < 0;
            }
            case 4: {
                if (a.track_count != b.track_count) return a.track_count > b.track_count;
                return less_ci(a.title, b.title) < 0;
            }
            case 5: {
                if (std::fabs(a.total_duration_sec - b.total_duration_sec) > 1e-6) {
                    return a.total_duration_sec > b.total_duration_sec;
                }
                return less_ci(a.title, b.title) < 0;
            }
            default:
                return false;
            }
        });
    }

    return sections;
}

} // namespace

std::vector<V6AlbumGroup> build_v6_album_groups(
    const zlaf::studio::AudioQueue &queue,
    int active_queue_idx,
    std::string_view search_query,
    int sort_mode,
    bool include_concept_preview,
    double active_track_duration_sec
) {
    auto sections = build_v6_music_sections_internal(
        queue,
        active_queue_idx,
        search_query,
        sort_mode,
        include_concept_preview,
        active_track_duration_sec
    );
    std::vector<V6AlbumGroup> groups;
    groups.reserve(sections.size());
    for (auto &sec : sections) {
        groups.push_back(std::move(sec.album));
    }
    return groups;
}

std::vector<V6MusicAlbumSection> build_v6_music_sections(
    const zlaf::studio::AudioQueue &queue,
    int active_queue_idx,
    std::string_view search_query,
    int sort_mode,
    double active_track_duration_sec
) {
    return build_v6_music_sections_internal(
        queue,
        active_queue_idx,
        search_query,
        sort_mode,
        false,
        active_track_duration_sec
    );
}

std::vector<V6GroupSummary> build_v6_artist_groups(
    const std::vector<V6AlbumGroup> &albums,
    std::string_view search_query
) {
    std::vector<V6GroupSummary> out;
    std::unordered_map<std::string, size_t> key_to_idx;
    std::unordered_map<std::string, bool> key_matches_search;
    const std::string q = normalize_library_label(search_query);

    for (const auto &alb : albums) {
        if (alb.concept_sample) continue;
        const std::string raw_name = normalize_library_label(alb.artist);
        const std::string name = raw_name.empty() ? std::string("Unknown Artist") : raw_name;
        const std::string key = normalize_library_key(name);
        const bool alb_hit = q.empty() ||
            zlaf::studio::ascii_icontains(name, q) ||
            matches_search(alb, q);

        auto it = key_to_idx.find(key);
        if (it == key_to_idx.end()) {
            V6GroupSummary s;
            s.name = name;
            s.key = key;
            s.album_count = 1;
            s.track_count = alb.track_count;
            s.playing = alb.playing;
            s.cover_bytes = alb.cover_bytes;
            key_to_idx.emplace(key, out.size());
            key_matches_search[key] = alb_hit;
            out.push_back(std::move(s));
        } else {
            V6GroupSummary &s = out[it->second];
            ++s.album_count;
            s.track_count += alb.track_count;
            if (alb.playing) s.playing = true;
            if (s.cover_bytes.empty() && !alb.cover_bytes.empty()) {
                s.cover_bytes = alb.cover_bytes;
            }
            if (alb_hit) key_matches_search[key] = true;
        }
    }

    std::vector<V6GroupSummary> filtered;
    filtered.reserve(out.size());
    for (auto &s : out) {
        if (!q.empty() && !key_matches_search[s.key]) continue;
        s.album_count_label = format_album_count_label(s.album_count);
        s.track_count_label = format_count_label(s.track_count);
        s.count_label = s.album_count_label + " \u00b7 " + s.track_count_label;
        filtered.push_back(std::move(s));
    }

    std::stable_sort(filtered.begin(), filtered.end(), [](const V6GroupSummary &a, const V6GroupSummary &b) {
        const bool ua = (a.key == "unknown artist");
        const bool ub = (b.key == "unknown artist");
        if (ua != ub) return !ua;
        return a.key < b.key;
    });
    return filtered;
}

std::vector<V6GroupSummary> build_v6_genre_groups(
    const std::vector<V6AlbumGroup> &albums,
    std::string_view search_query
) {
    std::vector<V6GroupSummary> out;
    std::unordered_map<std::string, size_t> key_to_idx;
    std::unordered_map<std::string, bool> key_matches_search;
    const std::string q = normalize_library_label(search_query);

    for (const auto &alb : albums) {
        if (alb.concept_sample) continue;
        const std::string raw_name = normalize_library_label(alb.genre);
        const std::string name = raw_name.empty() ? std::string("Unknown Genre") : raw_name;
        const std::string key = normalize_library_key(name);
        const bool alb_hit = q.empty() ||
            zlaf::studio::ascii_icontains(name, q) ||
            matches_search(alb, q);

        auto it = key_to_idx.find(key);
        if (it == key_to_idx.end()) {
            V6GroupSummary s;
            s.name = name;
            s.key = key;
            s.album_count = 1;
            s.track_count = alb.track_count;
            s.playing = alb.playing;
            s.cover_bytes = alb.cover_bytes;
            key_to_idx.emplace(key, out.size());
            key_matches_search[key] = alb_hit;
            out.push_back(std::move(s));
        } else {
            V6GroupSummary &s = out[it->second];
            ++s.album_count;
            s.track_count += alb.track_count;
            if (alb.playing) s.playing = true;
            if (s.cover_bytes.empty() && !alb.cover_bytes.empty()) {
                s.cover_bytes = alb.cover_bytes;
            }
            if (alb_hit) key_matches_search[key] = true;
        }
    }

    std::vector<V6GroupSummary> filtered;
    filtered.reserve(out.size());
    for (auto &s : out) {
        if (!q.empty() && !key_matches_search[s.key]) continue;
        s.album_count_label = format_album_count_label(s.album_count);
        s.track_count_label = format_count_label(s.track_count);
        s.count_label = s.album_count_label + " \u00b7 " + s.track_count_label;
        filtered.push_back(std::move(s));
    }

    std::stable_sort(filtered.begin(), filtered.end(), [](const V6GroupSummary &a, const V6GroupSummary &b) {
        const bool ua = (a.key == "unknown genre");
        const bool ub = (b.key == "unknown genre");
        if (ua != ub) return !ua;
        return a.key < b.key;
    });
    return filtered;
}

std::vector<V6AlbumGroup> filter_v6_albums_by_group(
    const std::vector<V6AlbumGroup> &albums,
    std::string_view group_kind,
    std::string_view group_key,
    std::string_view search_query
) {
    const std::string target = normalize_library_key(group_key);
    const std::string q = normalize_library_label(search_query);
    const bool by_genre = zlaf::studio::ascii_iequals(group_kind, "genre");
    std::vector<V6AlbumGroup> out;
    for (const auto &alb : albums) {
        if (alb.concept_sample) continue;
        const std::string actual = by_genre
            ? (alb.genre.empty() ? std::string("unknown genre") : normalize_library_key(alb.genre))
            : (alb.artist.empty() ? std::string("unknown artist") : normalize_library_key(alb.artist));
        if (actual != target) continue;
        if (!q.empty() && !matches_search(alb, q)) continue;
        out.push_back(alb);
    }
    return out;
}

std::vector<V6PlaylistEntry> discover_v6_playlists(
    const zlaf::studio::AudioQueue &queue,
    const std::vector<std::string> &extra_dirs,
    const std::vector<std::string> &session_paths,
    std::string_view search_query
) {
    std::unordered_set<std::string> seen_dirs;
    std::vector<std::filesystem::path> candidate_dirs;
    auto push_dir = [&](const std::filesystem::path &dir) {
        if (dir.empty()) return;
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) return;
        const std::string key = normalize_group_key_path(zlaf::studio::path_to_u8(dir));
        if (seen_dirs.insert(key).second) {
            candidate_dirs.push_back(dir);
        }
    };

    for (const auto &d : extra_dirs) {
        const auto p = zlaf::studio::u8_to_path(d);
        push_dir(p);
        push_dir(p / "Playlists");
    }

    std::unordered_set<std::string> seen_files;
    std::vector<V6PlaylistEntry> entries;
    auto push_file = [&](const std::filesystem::path &file_path) {
        if (file_path.empty()) return;
        const std::string ext = zlaf::studio::ascii_to_lower(zlaf::studio::path_to_u8(file_path.extension()));
        if (ext != ".zlafpl" && ext != ".m3u8" && ext != ".m3u") return;
        const std::string u8 = zlaf::studio::path_to_u8(file_path);
        const std::string key = normalize_group_key_path(u8);
        if (!seen_files.insert(key).second) return;
        V6PlaylistEntry entry;
        entry.path = u8;
        parse_playlist_preview(file_path, entry);
        entries.push_back(std::move(entry));
    };

    for (const auto &sp : session_paths) {
        const auto p = zlaf::studio::u8_to_path(sp);
        push_file(p);
        push_dir(p.parent_path());
    }

    // Check parent directories and sibling Playlists/ directories of queued tracks (bounded, fast).
    size_t queued_dirs_checked = 0;
    for (const auto &item : queue.items) {
        if (queued_dirs_checked >= 64) break;
        if (item.file_path.empty()) continue;
        const auto p = zlaf::studio::u8_to_path(item.file_path);
        const auto parent = p.parent_path();
        if (parent.empty()) continue;
        push_dir(parent);
        push_dir(parent / "Playlists");
        const auto grand = parent.parent_path();
        if (!grand.empty()) {
            push_dir(grand / "Playlists");
        }
        ++queued_dirs_checked;
    }

    for (const auto &dir : candidate_dirs) {
        std::error_code ec;
        size_t scanned = 0;
        for (std::filesystem::directory_iterator it(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec
             ), end;
             it != end && !ec && scanned < 256;
             it.increment(ec), ++scanned) {
            std::error_code rec;
            if (!it->is_regular_file(rec) || rec) continue;
            push_file(it->path());
        }
    }

    const std::string q = normalize_library_label(search_query);
    if (!q.empty()) {
        std::vector<V6PlaylistEntry> filtered;
        filtered.reserve(entries.size());
        for (auto &e : entries) {
            if (zlaf::studio::ascii_icontains(e.name, q) ||
                zlaf::studio::ascii_icontains(e.format_label, q) ||
                zlaf::studio::ascii_icontains(e.path, q) ||
                zlaf::studio::ascii_icontains(e.folder_label, q)) {
                filtered.push_back(std::move(e));
            }
        }
        entries = std::move(filtered);
    }

    std::stable_sort(entries.begin(), entries.end(), [](const V6PlaylistEntry &a, const V6PlaylistEntry &b) {
        if (a.missing != b.missing) return !a.missing;
        const std::string la = normalize_library_key(a.name);
        const std::string lb = normalize_library_key(b.name);
        if (la != lb) return la < lb;
        return normalize_library_key(a.path) < normalize_library_key(b.path);
    });
    return entries;
}

std::vector<uint8_t> make_v6_cover_png(V6DemoPalette palette, uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) return {};

    const size_t row_bytes = 1u + static_cast<size_t>(width) * 3u;
    std::vector<uint8_t> raw(row_bytes * static_cast<size_t>(height), 0);

    const double inv_w = width > 1 ? 1.0 / static_cast<double>(width - 1) : 0.0;
    const double inv_h = height > 1 ? 1.0 / static_cast<double>(height - 1) : 0.0;

    for (uint32_t y = 0; y < height; ++y) {
        const double v = static_cast<double>(y) * inv_h;
        uint8_t *row = raw.data() + static_cast<size_t>(y) * row_bytes;
        row[0] = 0; // PNG filter type: None

        for (uint32_t x = 0; x < width; ++x) {
            const double u = static_cast<double>(x) * inv_w;
            const RgbF col = evaluate_palette_pixel(palette, u, v);
            const size_t px = 1u + static_cast<size_t>(x) * 3u;
            row[px + 0] = to_u8(col.r);
            row[px + 1] = to_u8(col.g);
            row[px + 2] = to_u8(col.b);
        }
    }

    // Wrap raw scanlines in valid zlib stream with uncompressed DEFLATE stored blocks.
    std::vector<uint8_t> zlib;
    zlib.reserve(raw.size() + (raw.size() / 65535u + 2u) * 5u + 6u);
    zlib.push_back(0x78u); // CMF: DEFLATE, 32K window
    zlib.push_back(0x01u); // FLG: FCHECK valid, no dict, fastest level

    constexpr size_t kMaxStoredBlock = 65535u;
    size_t offset = 0;
    while (offset < raw.size()) {
        const size_t remaining = raw.size() - offset;
        const uint16_t chunk = static_cast<uint16_t>(std::min(remaining, kMaxStoredBlock));
        const bool is_final = (offset + chunk) >= raw.size();
        zlib.push_back(is_final ? 0x01u : 0x00u); // BFINAL | BTYPE=00 (stored)
        append_le16(zlib, chunk);
        append_le16(zlib, static_cast<uint16_t>(~chunk));
        zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                    raw.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
        offset += chunk;
    }
    append_be32(zlib, adler32(raw.data(), raw.size()));

    std::vector<uint8_t> png;
    png.reserve(zlib.size() + 64u);
    static constexpr uint8_t kPngSig[8] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    png.insert(png.end(), std::begin(kPngSig), std::end(kPngSig));

    std::vector<uint8_t> ihdr;
    ihdr.reserve(13u);
    append_be32(ihdr, width);
    append_be32(ihdr, height);
    ihdr.push_back(8u); // bit depth
    ihdr.push_back(2u); // color type: RGB
    ihdr.push_back(0u); // compression: deflate
    ihdr.push_back(0u); // filter: adaptive
    ihdr.push_back(0u); // interlace: none
    append_png_chunk(png, "IHDR", ihdr.data(), ihdr.size());
    append_png_chunk(png, "IDAT", zlib.data(), zlib.size());
    append_png_chunk(png, "IEND", nullptr, 0);
    return png;
}

bool build_v6_screenshot_library_fixture(
    const std::filesystem::path &dir,
    std::string_view mode,
    V6MultiAlbumFixture &out,
    std::string &err_out
) {
    out.track_paths.clear();
    out.primary_album_path.clear();
    err_out.clear();

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        err_out = "could not create fixture directory: " + ec.message();
        return false;
    }

    const std::string mode_l = zlaf::studio::ascii_to_lower(zlaf::studio::trim_ascii(mode));
    V6DemoPalette primary_palette = V6DemoPalette::Sunset;
    bool include_artwork = true;
    bool is_album_mode = false;
    size_t secondary_album_count = kSecondaryAlbumSpecs.size();

    if (mode_l == "album-mode") {
        is_album_mode = true;
    } else if (mode_l == "teal") {
        primary_palette = V6DemoPalette::Teal;
    } else if (mode_l == "magenta") {
        primary_palette = V6DemoPalette::Magenta;
    } else if (mode_l == "green") {
        primary_palette = V6DemoPalette::Green;
    } else if (mode_l == "small-2") {
        secondary_album_count = 1;
    } else if (mode_l == "no-artwork") {
        include_artwork = false;
    } else if (!mode_l.empty() && mode_l != "full" && mode_l != "sunset") {
        err_out = "unknown V6 screenshot library mode: " + std::string(mode);
        return false;
    }

    constexpr uint32_t kSampleRate = 44100u;
    const uint32_t primary_frames = is_album_mode ? 44100u : 22050u;
    constexpr uint32_t kSecondaryFrames = 4410u; // 0.1s short stereo sine snippet for fast secondary encoding

    const std::filesystem::path wav_src_dir = dir / "_v6_album_src";
    const std::filesystem::path primary_album_path = dir / "Lossless_Horizons_Album.7zlaf";
    if (!pack_lossless_horizons_v6_album(
            wav_src_dir,
            primary_album_path,
            kSampleRate,
            primary_frames,
            include_artwork,
            primary_palette,
            is_album_mode,
            err_out)) {
        return false;
    }

    out.primary_album_path = primary_album_path;
    out.track_paths.push_back(primary_album_path);

    for (size_t i = 0; i < secondary_album_count; ++i) {
        const auto &spec = kSecondaryAlbumSpecs[i];
        const auto album_dir = dir / spec.slug;
        std::filesystem::create_directories(album_dir, ec);
        if (ec) {
            err_out = "could not create album directory: " + ec.message();
            return false;
        }

        const std::filesystem::path track_path = album_dir / (std::string("01-") + spec.slug + ".7zlaf");
        const double freq_l = 240.0 + static_cast<double>(i) * 19.0;
        const double freq_r = 360.0 + static_cast<double>(i) * 15.0;
        const std::vector<uint8_t> pcm = make_stereo_sine_pcm16(kSampleRate, kSecondaryFrames, freq_l, freq_r);
        const std::vector<uint8_t> cover =
            include_artwork ? make_v6_cover_png(spec.palette, 256u, 256u) : std::vector<uint8_t>{};

        if (!encode_fixture_track(
                track_path, pcm, kSampleRate,
                spec.title, spec.artist, spec.title, spec.year, spec.genre,
                1, include_artwork ? &cover : nullptr, err_out)) {
            return false;
        }
        out.track_paths.push_back(track_path);
    }

    return true;
}

bool run_v6_user_folder_library_structure_test(
    const std::filesystem::path &sandbox_root,
    V6LibraryFolderTestReport &report_out,
    std::string &err_out
) {
    report_out = {};
    err_out.clear();

    auto fail = [&](const std::string &msg) -> bool {
        err_out = msg;
        report_out.error = msg;
        report_out.ok = false;
        return false;
    };

    if (sandbox_root.empty()) {
        return fail("sandbox_root must not be empty");
    }

    const std::filesystem::path chosen_root = sandbox_root / "ChosenMusicLibrary";
    const std::filesystem::path unpacked_sibling_root = sandbox_root / "Unpacked_Album_Check";
    report_out.chosen_root = chosen_root;
    report_out.unpacked_sibling_root = unpacked_sibling_root;

    std::error_code ec;
    std::filesystem::create_directories(chosen_root, ec);
    if (ec) {
        return fail("could not create ChosenMusicLibrary: " + ec.message());
    }
    std::filesystem::create_directories(unpacked_sibling_root, ec);
    if (ec) {
        return fail("could not create Unpacked_Album_Check: " + ec.message());
    }

    constexpr uint32_t kSampleRate = 44100u;
    constexpr uint32_t kAlbumTrackFrames = 22050u; // ~0.5s per track for fast packing + valid BS.1770-4 RG
    constexpr uint32_t kSingleTrackFrames = 4410u; // ~0.1s per track for fast standalone tracks

    // 1. ChosenMusicLibrary/Lossless Horizons/Lossless_Horizons_Album.7zlaf
    const std::filesystem::path primary_album_path =
        chosen_root / "Lossless Horizons" / "Lossless_Horizons_Album.7zlaf";
    const std::filesystem::path tmp_wav_dir = sandbox_root / "_tmp_v6_album_src";
    std::string step_err;
    if (!pack_lossless_horizons_v6_album(
            tmp_wav_dir,
            primary_album_path,
            kSampleRate,
            kAlbumTrackFrames,
            true,
            V6DemoPalette::Sunset,
            true,
            step_err)) {
        return fail("step 1 (Lossless Horizons v6 album) failed: " + step_err);
    }

    // 2. ChosenMusicLibrary/Aurora Ensemble/Northern Light (2025)/ (3 standalone tracks)
    const std::filesystem::path northern_dir =
        chosen_root / "Aurora Ensemble" / "Northern Light (2025)";
    std::filesystem::create_directories(northern_dir, ec);
    if (ec) {
        return fail("could not create Aurora Ensemble/Northern Light (2025): " + ec.message());
    }
    const std::vector<uint8_t> northern_cover = make_v6_cover_png(V6DemoPalette::NorthernLight, 256u, 256u);
    struct StandaloneSpec {
        const char *filename;
        const char *title;
        int track_number;
        double freq_l;
        double freq_r;
    };
    static constexpr std::array<StandaloneSpec, 3> kNorthernTracks = {{
        {"01 - Northern Light.7zlaf", "Northern Light", 1, 240.0, 360.0},
        {"02 - Polar Glass.7zlaf",    "Polar Glass",    2, 270.0, 405.0},
        {"03 - Magnetic Dawn.7zlaf",  "Magnetic Dawn",  3, 300.0, 450.0},
    }};
    for (const auto &sp : kNorthernTracks) {
        const auto pcm = make_stereo_sine_pcm16(kSampleRate, kSingleTrackFrames, sp.freq_l, sp.freq_r);
        if (!encode_fixture_track(
                northern_dir / sp.filename,
                pcm,
                kSampleRate,
                sp.title,
                "Aurora Ensemble",
                "Northern Light",
                "2025",
                "Ambient",
                sp.track_number,
                &northern_cover,
                step_err)) {
            return fail("step 2 (Northern Light standalone track) failed: " + step_err);
        }
    }

    // 3. ChosenMusicLibrary/Neon Relay - Night Drive/ (CD Ripper convention + 7ZART sidecar + rip_log.txt)
    const std::string cd_subfolder = zlaf::studio::cd_album_subfolder_name("Neon Relay - Night Drive", "");
    const std::filesystem::path cd_rip_dir = chosen_root / zlaf::studio::u8_to_path(cd_subfolder);
    std::filesystem::create_directories(cd_rip_dir, ec);
    if (ec) {
        return fail("could not create CD Ripper album subfolder: " + ec.message());
    }
    const std::vector<uint8_t> night_drive_cover = make_v6_cover_png(V6DemoPalette::NightDrive, 256u, 256u);
    static constexpr std::array<std::pair<const char *, double>, 2> kNightDriveTracks = {{
        {"Night Drive",    260.0},
        {"Highway Vector", 310.0},
    }};
    std::vector<std::string> ripped_filenames;
    for (size_t i = 0; i < kNightDriveTracks.size(); ++i) {
        const int track_num = static_cast<int>(i + 1);
        const std::string fname = zlaf::studio::cd_rip_track_filename(track_num, true, kNightDriveTracks[i].first);
        ripped_filenames.push_back(fname);
        const auto pcm = make_stereo_sine_pcm16(
            kSampleRate,
            kSingleTrackFrames,
            kNightDriveTracks[i].second,
            kNightDriveTracks[i].second * 1.5
        );
        if (!encode_fixture_track(
                cd_rip_dir / zlaf::studio::u8_to_path(fname),
                pcm,
                kSampleRate,
                kNightDriveTracks[i].first,
                "Neon Relay",
                "Night Drive",
                "2024",
                "Synthwave",
                track_num,
                &night_drive_cover,
                step_err)) {
            return fail("step 3 (Night Drive CD Ripper track) failed: " + step_err);
        }
    }

    std::string sidecar_err;
    const std::string sidecar_name = zlaf::studio::write_sidecar_7zart(
        zlaf::studio::path_to_u8(cd_rip_dir),
        night_drive_cover,
        "Night Drive",
        &sidecar_err
    );
    if (sidecar_name.empty()) {
        return fail("step 3 (write_sidecar_7zart) failed: " + sidecar_err);
    }

    {
        std::ofstream log_out(cd_rip_dir / "rip_log.txt", std::ios::binary | std::ios::trunc);
        if (!log_out) {
            return fail("step 3 failed creating rip_log.txt");
        }
        log_out << "7ZLAF Studio CD Rip Verification Log\n"
                << "Album: Night Drive\n"
                << "Artist: Neon Relay\n"
                << "Year: 2024\n"
                << "Subfolder: " << cd_subfolder << "\n"
                << "Sidecar artwork: " << sidecar_name << "\n";
        for (size_t i = 0; i < ripped_filenames.size(); ++i) {
            log_out << "Track " << (i + 1) << ": " << ripped_filenames[i] << " [OK]\n";
        }
        if (!log_out.good()) {
            return fail("step 3 failed writing rip_log.txt");
        }
    }

    // 4 & 6. Ingest ChosenMusicLibrary recursively, verify 11 tracks & 3 album groups, save & reload playlists
    zlaf::studio::AudioQueue queue;
    const int added = queue.add_folder(zlaf::studio::path_to_u8(chosen_root), true);
    report_out.queued_tracks = static_cast<int>(queue.items.size());
    if (added != 11 || queue.items.size() != 11u) {
        return fail(
            "expected AudioQueue::add_folder(ChosenMusicLibrary, true) to ingest 11 tracks (6+3+2), got added=" +
            std::to_string(added) + ", size=" + std::to_string(queue.items.size())
        );
    }

    const auto groups = build_v6_album_groups(queue, 0, "", 0, false);
    report_out.album_groups = static_cast<int>(groups.size());
    for (const auto &g : groups) {
        std::ostringstream oss;
        oss << g.title << " — " << g.artist
            << " (" << (g.year.empty() ? "n/a" : g.year)
            << (g.genre.empty() ? "" : (", " + g.genre)) << ") · "
            << g.count_label << " · " << g.length_label
            << " · cover=" << g.cover_bytes.size() << " B";
        report_out.album_summaries.push_back(oss.str());
    }
    if (groups.size() != 3u) {
        return fail("expected 3 grouped album tiles, got " + std::to_string(groups.size()));
    }

    auto find_group = [&groups](std::string_view title) -> const V6AlbumGroup * {
        for (const auto &g : groups) {
            if (g.title == title) return &g;
        }
        return nullptr;
    };
    const auto *g_lh = find_group("Lossless Horizons");
    const auto *g_nd = find_group("Night Drive");
    const auto *g_nl = find_group("Northern Light");
    if (!g_lh || g_lh->track_count != 6 || g_lh->count_label != "6 tracks" || g_lh->cover_bytes.empty()) {
        return fail("Lossless Horizons album group mismatch (expected 6 tracks + front_cover)");
    }
    if (!g_nd || g_nd->track_count != 2 || g_nd->count_label != "2 tracks" || g_nd->cover_bytes.empty()) {
        return fail("Night Drive album group mismatch (expected 2 tracks + cover)");
    }
    if (!g_nl || g_nl->track_count != 3 || g_nl->count_label != "3 tracks" || g_nl->cover_bytes.empty()) {
        return fail("Northern Light album group mismatch (expected 3 tracks + cover)");
    }

    const std::filesystem::path playlists_dir = chosen_root / "Playlists";
    std::filesystem::create_directories(playlists_dir, ec);
    if (ec) {
        return fail("could not create Playlists directory: " + ec.message());
    }
    const std::filesystem::path zlafpl_path = playlists_dir / "Studio_Library_Mix.zlafpl";
    const std::filesystem::path m3u8_path = playlists_dir / "Studio_Library_Mix.m3u8";
    std::string pl_err;
    if (!queue.save_playlist(zlaf::studio::path_to_u8(zlafpl_path), "Studio Library Mix", &pl_err)) {
        return fail("step 4 save_playlist(.zlafpl) failed: " + pl_err);
    }
    if (!queue.save_playlist(zlaf::studio::path_to_u8(m3u8_path), "Studio Library Mix", &pl_err)) {
        return fail("step 4 save_playlist(.m3u8) failed: " + pl_err);
    }

    zlaf::studio::AudioQueue reloaded;
    if (!reloaded.load_playlist(
            zlaf::studio::path_to_u8(zlafpl_path),
            {zlaf::studio::path_to_u8(chosen_root)},
            false,
            &pl_err)) {
        return fail("step 6 load_playlist(Studio_Library_Mix.zlafpl) failed: " + pl_err);
    }
    report_out.playlist_reloaded_tracks = static_cast<int>(reloaded.items.size());
    if (reloaded.items.size() != 11u) {
        return fail(
            "expected 11 tracks when reloading Studio_Library_Mix.zlafpl, got " +
            std::to_string(reloaded.items.size())
        );
    }
    for (const auto &it : reloaded.items) {
        if (it.unresolved) {
            return fail("reloaded playlist contained unresolved item: " + it.file_path);
        }
    }

    // 5. Sibling unpack check via zlaf_album_unpack_fast() (outside ChosenMusicLibrary/)
    const std::filesystem::path unpacked_album_dir =
        unpacked_sibling_root / "Lossless Horizons (Tracks)";
    std::filesystem::create_directories(unpacked_album_dir, ec);
    if (ec) {
        return fail("could not create sibling unpack directory: " + ec.message());
    }
    zlaf_album_unpack_options_t unpack_opts{};
    unpack_opts.overwrite = 1;
    unpack_opts.verify_crc = 1;
    uint32_t unpacked_written = 0;
    char unpack_err[512]{};
    if (zlaf_album_unpack_fast(
            zlaf::studio::path_to_u8(primary_album_path).c_str(),
            zlaf::studio::path_to_u8(unpacked_album_dir).c_str(),
            &unpack_opts,
            &unpacked_written,
            unpack_err,
            sizeof(unpack_err)) != ZLAF_OK) {
        return fail(unpack_err[0] ? std::string(unpack_err) : "zlaf_album_unpack_fast failed");
    }
    if (unpacked_written != 6u) {
        return fail("expected 6 unpacked tracks from zlaf_album_unpack_fast, got " + std::to_string(unpacked_written));
    }

    // 7. Recursively walk both trees (sorted) & audit hidden/dot/DB files
    walk_and_record_tree(
        chosen_root,
        "ChosenMusicLibrary",
        "User-chosen music library root (zero hidden DB files)",
        true,
        report_out
    );
    walk_and_record_tree(
        unpacked_sibling_root,
        "Unpacked_Album_Check",
        "Sibling unpack verification root (outside user music folder)",
        true,
        report_out
    );

    if (report_out.hidden_files_found != 0) {
        return fail(
            "expected 0 hidden/dot/DB files inside user library folders, found " +
            std::to_string(report_out.hidden_files_found)
        );
    }

    report_out.ok = true;
    return true;
}

std::string format_v6_library_folder_report_markdown(
    const V6LibraryFolderTestReport &report
) {
    std::ostringstream out;
    out << "# 7ZLAF Studio V6 User-Chosen Library Folder Structure Report\n\n";
    out << "- **Status**: " << (report.ok ? "PASS" : "FAIL") << "\n";
    if (!report.error.empty()) {
        out << "- **Error**: " << report.error << "\n";
    }
    out << "- **Chosen Library Root**: `" << zlaf::studio::path_to_u8(report.chosen_root) << "`\n";
    out << "- **Sibling Unpack Check Root**: `" << zlaf::studio::path_to_u8(report.unpacked_sibling_root) << "`\n";
    out << "- **Queued Tracks (`AudioQueue::add_folder`)**: " << report.queued_tracks << "\n";
    out << "- **Grouped Album Tiles (`build_v6_album_groups`)**: " << report.album_groups << "\n";
    out << "- **Reloaded `.zlafpl` Playlist Tracks**: " << report.playlist_reloaded_tracks << "\n";
    out << "- **Total Files / Bytes Walked**: " << report.total_files << " files (" << report.total_bytes << " bytes)\n";
    out << "- **Hidden / Dot / DB Files Found**: " << report.hidden_files_found
        << (report.hidden_files_found == 0
                ? " (confirmed: 7ZLAF Studio writes zero hidden database files inside the user's music folder)"
                : " (UNEXPECTED hidden/DB files detected)")
        << "\n\n";

    if (!report.album_summaries.empty()) {
        out << "## Grouped Album Tiles\n\n";
        for (const auto &s : report.album_summaries) {
            out << "- " << s << "\n";
        }
        out << "\n";
    }

    out << "## Directory & File Layout\n\n";
    out << "| Relative Path | Type | Size (bytes) | Role | Detail |\n";
    out << "| :--- | :--- | ---: | :--- | :--- |\n";
    for (const auto &e : report.entries) {
        out << "| `" << e.rel_path << "` | "
            << (e.is_dir ? "dir" : "file") << " | "
            << e.size_bytes << " | `" << e.role << "` | "
            << e.detail << " |\n";
    }
    return out.str();
}

} // namespace zlaf::slint_v6
