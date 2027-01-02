#include "slint/zlaf_slint_bridge.hpp"
#include "slint/zlaf_slint_cd_rip.hpp"
#include "slint/zlaf_slint_v6_library.hpp"

#include "logic/studio_album.hpp"
#include "logic/studio_cd_rip.hpp"
#include "logic/studio_diagnostics.hpp"
#include "logic/studio_encoder_log.hpp"
#include "logic/studio_hydrator.hpp"
#include "logic/studio_image_blur.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_track_readout.hpp"
#include "platform/linux_mpris.hpp"
#include "platform/linux_platform_bridge.hpp"
#include "platform/win_platform_bridge.hpp"
#include "studio_shell.h"
#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <spawn.h>
#include <unistd.h>
#endif

namespace {

#ifdef _WIN32
std::atomic<bool> g_term_requested{false};
BOOL WINAPI win_console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT ||
        ctrl_type == CTRL_CLOSE_EVENT || ctrl_type == CTRL_LOGOFF_EVENT ||
        ctrl_type == CTRL_SHUTDOWN_EVENT) {
        g_term_requested.store(true, std::memory_order_release);
        return TRUE;
    }
    return FALSE;
}
#else
volatile sig_atomic_t g_term_requested = 0;
void posix_term_signal_handler(int) {
    g_term_requested = 1;
}
#endif

void install_termination_handlers() {
#ifdef _WIN32
    SetConsoleCtrlHandler(win_console_ctrl_handler, TRUE);
#else
    struct sigaction sa{};
    sa.sa_handler = posix_term_signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
#endif
}

bool termination_requested() noexcept {
#ifdef _WIN32
    return g_term_requested.load(std::memory_order_acquire);
#else
    return g_term_requested != 0;
#endif
}

}  // namespace

namespace {

struct ScopedTempDir {
    std::filesystem::path path;

    ScopedTempDir() {
        std::error_code ec;
        const auto base = std::filesystem::temp_directory_path(ec);
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        path = base / ("7zlaf_slint_selftest_" + std::to_string(tick));
        std::filesystem::create_directories(path, ec);
    }

    ~ScopedTempDir() {
        if (!path.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    }
};

std::string format_mm_ss(double seconds) {
    if (!(seconds >= 0.0) || seconds > 24.0 * 3600.0) {
        return "--:--";
    }
    const int total = static_cast<int>(seconds);
    const int mm = total / 60;
    const int ss = total % 60;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d:%02d", mm, ss);
    return buf;
}

std::string format_mm_ss_padded(double seconds) {
    if (!(seconds >= 0.0) || seconds > 24.0 * 3600.0) {
        return "00:00";
    }
    const int total = static_cast<int>(seconds + 0.5);
    const int mm = total / 60;
    const int sec = total % 60;
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", mm, sec);
    return buf;
}

std::string format_byte_count(uint64_t bytes) {
    char buf[64];
    if (bytes >= 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

struct EncoderUiState {
    int index = 0;
    std::string id{ZLAF_BACKEND_V6_STANDARD};
    std::string note;
    std::string warning;
    bool invalid = false;
};

int compression_profile_to_index(std::string_view profile) {
    if (zlaf::studio::ascii_iequals(profile, "Insane")) {
        return 2;
    }
    if (zlaf::studio::ascii_iequals(profile, "Aggressive")) {
        return 1;
    }
    return 0;
}

std::string normalize_compression_profile(std::string_view profile) {
    if (zlaf::studio::ascii_iequals(profile, "Insane")) {
        return "Insane";
    }
    if (zlaf::studio::ascii_iequals(profile, "Aggressive")) {
        return "Aggressive";
    }
    return "Fast";
}

int32_t compression_level_for_profile(std::string_view profile) {
    if (zlaf::studio::ascii_iequals(profile, "Insane")) {
        return 9;
    }
    if (zlaf::studio::ascii_iequals(profile, "Aggressive")) {
        return 7;
    }
    return 6;
}

int32_t v7_profile_id_from_name(std::string_view profile) {
    if (zlaf::studio::ascii_iequals(profile, "Insane")) {
        return ZLAF_V7_PROFILE_INSANE;
    }
    if (zlaf::studio::ascii_iequals(profile, "Aggressive")) {
        return ZLAF_V7_PROFILE_AGGRESSIVE;
    }
    return ZLAF_V7_PROFILE_FAST;
}

int encoder_index_for_id(std::string_view id, bool include_v7 = false) {
    const auto specs = zlaf::studio::encoder_backend_specs_for_ui(include_v7);
    for (size_t i = 0; i < specs.size(); ++i) {
        if (specs[i].id == id) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

std::string encoder_id_from_ui_value(std::string_view value, bool include_v7 = true) {
    const std::string raw = zlaf::studio::trim_ascii(value);
    for (const auto &spec : zlaf::studio::encoder_backend_specs_for_ui(include_v7)) {
        if (spec.label == raw || spec.short_label == raw || spec.id == raw) {
            return spec.id;
        }
    }
    return zlaf::studio::normalize_encoder_backend_id(raw);
}

std::string encoder_note_for(std::string_view id) {
    const auto spec = zlaf::studio::get_encoder_backend_spec(id);
    return spec.description + "\n\n" + zlaf::studio::format_encoder_budget_notice(spec.id);
}

void push_encoder_labels(zlaf::slint_ui::StudioShell &ui, bool include_v7 = false) {
    const auto specs = zlaf::studio::encoder_backend_specs_for_ui(include_v7);
    std::vector<slint::SharedString> rows;
    rows.reserve(specs.size());
    for (const auto &spec : specs) {
        rows.emplace_back(spec.label);
    }
    ui.set_encoder_backend_labels(std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(rows)));
}

std::string effective_encoder_backend(const zlaf::studio::SettingsStore &store) {
    std::string id = zlaf::studio::normalize_encoder_backend_id(
        store.get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
    );
    if (!store.get_v7_encoders_enabled() && id == ZLAF_BACKEND_V7_CHUNKED) {
        id = ZLAF_BACKEND_V6_STANDARD;
    }
    return id;
}

EncoderUiState read_encoder_ui_state(const zlaf::studio::SettingsStore &store) {
    const bool dev_v7 = store.get_v7_encoders_enabled();
    EncoderUiState out;
    out.id = zlaf::studio::normalize_encoder_backend_id(
        store.get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD),
        &out.invalid,
        &out.warning
    );
    if (!dev_v7 && out.id == ZLAF_BACKEND_V7_CHUNKED) {
        out.id = ZLAF_BACKEND_V6_STANDARD;
    }
    out.index = encoder_index_for_id(out.id, dev_v7);
    out.note = encoder_note_for(out.id);
    return out;
}

int v7_chunk_ms_to_index(int ms) {
    switch (zlaf::studio::normalize_v7_chunk_ms(ms)) {
    case 2000: return 1;
    case 4000: return 2;
    case 8000: return 3;
    default: return 0;
    }
}

int v7_decode_workers_to_index(int workers) {
    switch (zlaf::studio::normalize_v7_decode_workers(workers)) {
    case 1: return 1;
    case 2: return 2;
    case 4: return 3;
    case 8: return 4;
    default: return 0;
    }
}

void sync_developer_ui_from_store(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::studio::SettingsStore &store
) {
    const bool dev_on = store.get_developer_enabled();
    const bool v7_on = dev_on && store.get_bool("developer/enable_v7_encoders", false);
    ui.set_developer_mode_enabled(dev_on);
    ui.set_v7_encoders_enabled(v7_on);
    ui.set_v7_chunk_ms_index(v7_chunk_ms_to_index(store.get_v7_chunk_ms()));
    ui.set_v7_decode_workers_index(v7_decode_workers_to_index(store.get_v7_decode_workers()));
    push_encoder_labels(ui, v7_on);
    const EncoderUiState state = read_encoder_ui_state(store);
    ui.set_encoder_backend_index(state.index);
    ui.set_encoder_backend_note(slint::SharedString(state.note));
    ui.set_v7_backend_selected(v7_on && state.id == ZLAF_BACKEND_V7_CHUNKED);
    const auto spec = zlaf::studio::get_encoder_backend_spec(state.id);
    ui.set_compression_profile_selectable(spec.supports_profile_selection);
    ui.set_compression_profile_index(compression_profile_to_index(
        store.get_string("conversion/encoder_profile", "Fast")
    ));
    ui.set_cd_profile_selectable(ui.get_cd_output_format_index() != 0 && spec.supports_profile_selection);
    if (!dev_on && ui.get_settings_category_index() == 8) {
        ui.set_settings_category_index(0);
    }
}

struct DevModeTapTracker {
    static constexpr int kRequiredTaps = 4;
    static constexpr std::chrono::milliseconds kWindow{2500};
    int count = 0;
    std::chrono::steady_clock::time_point last_tap{};

    struct TapOutcome {
        bool unlocked = false;
        std::string message;
    };

    TapOutcome register_tap(bool already_enabled, std::chrono::steady_clock::time_point now) {
        if (already_enabled) {
            count = 0;
            return {false, "Developer options are already enabled."};
        }
        if (count == 0 || (now - last_tap) > kWindow) {
            count = 1;
        } else {
            ++count;
        }
        last_tap = now;
        if (count >= kRequiredTaps) {
            count = 0;
            return {true, "Developer options enabled."};
        }
        if (count >= 2) {
            const int remaining = kRequiredTaps - count;
            return {
                false,
                std::to_string(remaining) + " more " + (remaining == 1 ? "tap" : "taps") +
                    " to enable Developer options..."
            };
        }
        return {false, {}};
    }

    void reset() {
        count = 0;
        last_tap = {};
    }
};

void apply_encoder_ui(
    zlaf::slint_ui::StudioShell &ui,
    const EncoderUiState &state,
    const zlaf::studio::SettingsStore *store = nullptr
) {
    const bool dev_v7 = store ? store->get_v7_encoders_enabled() : ui.get_v7_encoders_enabled();
    ui.set_encoder_backend_index(state.index);
    ui.set_encoder_backend_note(slint::SharedString(state.note));
    ui.set_v7_backend_selected(dev_v7 && state.id == ZLAF_BACKEND_V7_CHUNKED);
    const auto spec = zlaf::studio::get_encoder_backend_spec(state.id);
    ui.set_compression_profile_selectable(spec.supports_profile_selection);
    if (store) {
        ui.set_compression_profile_index(compression_profile_to_index(
            store->get_string("conversion/encoder_profile", "Fast")
        ));
    }
    ui.set_cd_profile_selectable(ui.get_cd_output_format_index() != 0 && spec.supports_profile_selection);
}

// Qt writes conversion/encoder_backend and encoder/format_version together.
bool write_encoder_backend(zlaf::studio::SettingsStore &store, std::string_view ui_value) {
    const std::string id = encoder_id_from_ui_value(ui_value);
    const std::string gen = zlaf::studio::encoder_generation_ui_label(id);
    const bool backend_diff = store.get_string("conversion/encoder_backend") != id;
    const bool gen_diff = store.get_string("encoder/format_version") != gen;
    if (!backend_diff && !gen_diff) {
        return false;
    }
    if (backend_diff) {
        store.set_string("conversion/encoder_backend", id);
    }
    if (gen_diff) {
        store.set_string("encoder/format_version", gen);
    }
    store.save();
    return true;
}

void sync_encoder_format_version(zlaf::studio::SettingsStore &store, std::string_view backend_id) {
    const std::string gen = zlaf::studio::encoder_generation_ui_label(backend_id);
    if (store.get_string("encoder/format_version") == gen) {
        return;
    }
    store.set_string("encoder/format_version", gen);
    store.save();
}

slint::Image image_from_rgba(const zlaf::studio::RgbaImageBuffer &src) {
    if (src.empty() || src.width > 8192 || src.height > 8192) {
        return {};
    }
    if (src.stride < src.width * 4u) {
        return {};
    }
    const size_t need = static_cast<size_t>(src.stride) * static_cast<size_t>(src.height);
    if (src.pixels.size() < need) {
        return {};
    }
    uint32_t dw = src.width;
    uint32_t dh = src.height;
    constexpr uint32_t kCap = 512;
    const uint32_t longest = std::max(dw, dh);
    if (longest > kCap) {
        dw = std::max<uint32_t>(1u, (src.width * kCap) / longest);
        dh = std::max<uint32_t>(1u, (src.height * kCap) / longest);
    }
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buffer(dw, dh);
    slint::Rgba8Pixel *dst = buffer.begin();
    const bool downscale = (dw != src.width || dh != src.height);
    for (uint32_t y = 0; y < dh; ++y) {
        for (uint32_t x = 0; x < dw; ++x) {
            uint8_t r = 0;
            uint8_t g = 0;
            uint8_t b = 0;
            uint8_t a = 255;
            if (!downscale) {
                const uint8_t *px = src.pixels.data() + static_cast<size_t>(y) * src.stride + static_cast<size_t>(x) * 4u;
                r = px[0];
                g = px[1];
                b = px[2];
                a = px[3];
            } else {
                // Area-averaging box downsample eliminates aliasing/pixelation on high-res cover art.
                const double sy0 = (static_cast<double>(y) * src.height) / dh;
                const double sy1 = (static_cast<double>(y + 1u) * src.height) / dh;
                const double sx0 = (static_cast<double>(x) * src.width) / dw;
                const double sx1 = (static_cast<double>(x + 1u) * src.width) / dw;
                const uint32_t iy0 = std::min<uint32_t>(src.height - 1u, static_cast<uint32_t>(std::floor(sy0)));
                const uint32_t iy1 = std::min<uint32_t>(src.height, std::max<uint32_t>(iy0 + 1u, static_cast<uint32_t>(std::ceil(sy1))));
                const uint32_t ix0 = std::min<uint32_t>(src.width - 1u, static_cast<uint32_t>(std::floor(sx0)));
                const uint32_t ix1 = std::min<uint32_t>(src.width, std::max<uint32_t>(ix0 + 1u, static_cast<uint32_t>(std::ceil(sx1))));
                double sum_r = 0.0;
                double sum_g = 0.0;
                double sum_b = 0.0;
                double sum_a = 0.0;
                double sum_w = 0.0;
                for (uint32_t sy = iy0; sy < iy1; ++sy) {
                    const double wy = std::min(sy1, static_cast<double>(sy + 1u)) - std::max(sy0, static_cast<double>(sy));
                    if (wy <= 0.0) continue;
                    const uint8_t *row = src.pixels.data() + static_cast<size_t>(sy) * src.stride;
                    for (uint32_t sx = ix0; sx < ix1; ++sx) {
                        const double wx = std::min(sx1, static_cast<double>(sx + 1u)) - std::max(sx0, static_cast<double>(sx));
                        if (wx <= 0.0) continue;
                        const double w = wx * wy;
                        const uint8_t *px = row + static_cast<size_t>(sx) * 4u;
                        const double pa = static_cast<double>(px[3]) / 255.0;
                        sum_r += static_cast<double>(px[0]) * pa * w;
                        sum_g += static_cast<double>(px[1]) * pa * w;
                        sum_b += static_cast<double>(px[2]) * pa * w;
                        sum_a += static_cast<double>(px[3]) * w;
                        sum_w += w;
                    }
                }
                if (sum_w > 0.0) {
                    const double out_a = std::clamp(sum_a / sum_w, 0.0, 255.0);
                    a = static_cast<uint8_t>(std::lround(out_a));
                    if (sum_a > 1e-6) {
                        const double inv_a = 255.0 / sum_a;
                        r = static_cast<uint8_t>(std::clamp(std::lround(sum_r * inv_a), 0L, 255L));
                        g = static_cast<uint8_t>(std::clamp(std::lround(sum_g * inv_a), 0L, 255L));
                        b = static_cast<uint8_t>(std::clamp(std::lround(sum_b * inv_a), 0L, 255L));
                    }
                }
            }
            /* Slint Rgba8Pixel is premultiplied. Opaque covers (A=255) are unchanged. */
            if (a != 255) {
                r = static_cast<uint8_t>((static_cast<unsigned>(r) * a + 127u) / 255u);
                g = static_cast<uint8_t>((static_cast<unsigned>(g) * a + 127u) / 255u);
                b = static_cast<uint8_t>((static_cast<unsigned>(b) * a + 127u) / 255u);
            }
            dst[static_cast<size_t>(y) * dw + x] = slint::Rgba8Pixel{r, g, b, a};
        }
    }
    return slint::Image(buffer);
}

bool decode_cover_image(std::span<const uint8_t> bytes, slint::Image &out) {
    zlaf::studio::RgbaImageBuffer rgba;
    if (!zlaf::studio::platform::decode_image_bytes_rgba(bytes, rgba)) {
        return false;
    }
    out = image_from_rgba(rgba);
    const auto size = out.size();
    return size.width > 0 && size.height > 0;
}

std::filesystem::path module_directory() {
#ifdef _WIN32
    wchar_t buf[32768];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (n == 0 || n >= std::size(buf)) {
        return {};
    }
    return std::filesystem::path(buf).parent_path();
#elif defined(__linux__)
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec) {
        return {};
    }
    return exe.parent_path();
#else
    return {};
#endif
}

std::vector<uint8_t> read_file_bytes(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

slint::Image load_default_now_playing_art() {
    std::vector<std::filesystem::path> roots;
    const auto exe = module_directory();
    if (!exe.empty()) {
        roots.push_back(exe);
        roots.push_back(exe / "assets");
        auto up = exe;
        for (int i = 0; i < 4; ++i) {
            up = up.parent_path();
            if (up.empty() || up == up.parent_path()) {
                break;
            }
            roots.push_back(up / "assets");
        }
    }
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec) {
        roots.push_back(cwd);
        roots.push_back(cwd / "assets");
    }
    const char *names[] = {"7zlaf-studio-emblem-256.png", "default-album-art.png", "7zlaf-studio-icon.png"};
    for (const auto &root : roots) {
        for (const char *name : names) {
            const auto path = root / name;
            const auto bytes = read_file_bytes(path);
            slint::Image decoded;
            if (!bytes.empty() && decode_cover_image(bytes, decoded)) {
                return decoded;
            }
            if (std::filesystem::is_regular_file(path, ec)) {
                auto loaded = slint::Image::load_from_path(slint::SharedString(zlaf::studio::path_to_u8(path)));
                if (loaded.size().width > 0) {
                    return loaded;
                }
            }
        }
    }
    return {};
}

uint64_t art_fingerprint(const std::vector<uint8_t> &bytes) {
    uint64_t hash = bytes.size() * 1315423911ull;
    const size_t head = std::min<size_t>(bytes.size(), 64);
    for (size_t i = 0; i < head; ++i) {
        hash = (hash * 131ull) + bytes[i];
    }
    if (bytes.size() > 64) {
        for (size_t i = bytes.size() - 64; i < bytes.size(); ++i) {
            hash = (hash * 131ull) + bytes[i];
        }
    }
    return hash;
}

struct ArtTint {
    bool valid = false;
    float hue = 0.f;
    float sat = 0.f;
    bool has_secondary = false;
    float secondary_hue = 0.f;
    float secondary_sat = 0.f;
};

uint8_t hue_channel(float p, float q, float t) {
    if (t < 0.f) t += 1.f;
    if (t > 1.f) t -= 1.f;
    float v = p;
    if (t < 1.f / 6.f) v = p + (q - p) * 6.f * t;
    else if (t < 0.5f) v = q;
    else if (t < 2.f / 3.f) v = p + (q - p) * (2.f / 3.f - t) * 6.f;
    return static_cast<uint8_t>(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f);
}

slint::Color hsl_color(float h, float s, float l, uint8_t a) {
    s = std::clamp(s, 0.f, 1.f);
    l = std::clamp(l, 0.f, 1.f);
    uint8_t r = 0, g = 0, b = 0;
    if (s <= 0.001f) {
        r = g = b = static_cast<uint8_t>(l * 255.f + 0.5f);
    } else {
        const float q = l < 0.5f ? l * (1.f + s) : l + s - l * s;
        const float p = 2.f * l - q;
        r = hue_channel(p, q, h + 1.f / 3.f);
        g = hue_channel(p, q, h);
        b = hue_channel(p, q, h - 1.f / 3.f);
    }
    return slint::Color::from_argb_encoded(
        (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
        (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b)
    );
}

void rgb_to_hsl(uint8_t r, uint8_t g, uint8_t b, float &h, float &s, float &l) {
    const float rf = r / 255.f;
    const float gf = g / 255.f;
    const float bf = b / 255.f;
    const float maxv = std::max(rf, std::max(gf, bf));
    const float minv = std::min(rf, std::min(gf, bf));
    l = (maxv + minv) * 0.5f;
    const float d = maxv - minv;
    if (d < 0.0001f) {
        h = 0.f;
        s = 0.f;
        return;
    }
    s = l > 0.5f ? d / (2.f - maxv - minv) : d / (maxv + minv);
    if (maxv == rf) h = std::fmod((gf - bf) / d + (gf < bf ? 6.f : 0.f), 6.f);
    else if (maxv == gf) h = (bf - rf) / d + 2.f;
    else h = (rf - gf) / d + 4.f;
    h /= 6.f;
    if (h < 0.f) h += 1.f;
}

ArtTint sample_art_tint(const zlaf::studio::RgbaImageBuffer &src) {
    ArtTint tint;
    if (src.empty() || src.width == 0 || src.height == 0 || src.stride < src.width * 4u) return tint;
    const size_t need = static_cast<size_t>(src.stride) * src.height;
    if (src.pixels.size() < need) return tint;
    const uint32_t step = std::max(1u, std::max(src.width, src.height) / 48u);
    float hist[24]{};
    float hue_acc[24]{};
    float sat_acc[24]{};
    float weight = 0.f;
    for (uint32_t y = 0; y < src.height; y += step) {
        const uint8_t *row = src.pixels.data() + static_cast<size_t>(y) * src.stride;
        for (uint32_t x = 0; x < src.width; x += step) {
            const uint8_t *px = row + static_cast<size_t>(x) * 4u;
            if (px[3] < 128) continue;
            float h = 0.f, s = 0.f, l = 0.f;
            rgb_to_hsl(px[0], px[1], px[2], h, s, l);
            if (s < 0.12f || l < 0.06f || l > 0.94f) continue;
            const float w = s * (1.f - std::fabs(l - 0.45f));
            const int bin = std::clamp(static_cast<int>(h * 24.f), 0, 23);
            hist[bin] += w;
            hue_acc[bin] += h * w;
            sat_acc[bin] += s * w;
            weight += w;
        }
    }
    if (weight < 0.5f) return tint;
    int best = 0;
    for (int i = 1; i < 24; ++i) {
        if (hist[i] > hist[best]) best = i;
    }
    if (hist[best] <= 0.f) return tint;
    tint.valid = true;
    tint.hue = hue_acc[best] / hist[best];
    tint.sat = std::clamp(sat_acc[best] / hist[best], 0.28f, 0.7f);
    int sec = -1;
    for (int i = 0; i < 24; ++i) {
        const int diff = std::abs(i - best);
        const int circ_dist = std::min(diff, 24 - diff);
        if (circ_dist < 3) continue;
        if (hist[i] >= hist[best] * 0.12f && (sec < 0 || hist[i] > hist[sec])) {
            sec = i;
        }
    }
    if (sec >= 0 && hist[sec] > 0.f) {
        tint.has_secondary = true;
        tint.secondary_hue = hue_acc[sec] / hist[sec];
        tint.secondary_sat = std::clamp(sat_acc[sec] / hist[sec], 0.28f, 0.78f);
    }
    return tint;
}

struct VizPaletteColors {
    slint::Color bar_top{};
    slint::Color bar_bottom{};
    slint::Color rms_l{};
    slint::Color rms_r{};
    slint::Color well_border{};
    slint::Color meter_groove{};
};

VizPaletteColors default_dark_viz_palette() noexcept {
    return VizPaletteColors{
        .bar_top = slint::Color::from_argb_encoded(0xFF91BDE0),
        .bar_bottom = slint::Color::from_argb_encoded(0xFF6EA0C8),
        .rms_l = slint::Color::from_argb_encoded(0xFF6EC8A0),
        .rms_r = slint::Color::from_argb_encoded(0xFF6EA0C8),
        .well_border = slint::Color::from_argb_encoded(0xFF2D526B),
        .meter_groove = slint::Color::from_argb_encoded(0xFF122433),
    };
}

VizPaletteColors &last_dark_viz_palette() noexcept {
    static VizPaletteColors s_dark = default_dark_viz_palette();
    return s_dark;
}

float srgb_channel_to_linear(uint8_t c) noexcept {
    const float v = static_cast<float>(c) / 255.0f;
    return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float color_rel_luminance(const slint::Color &c) noexcept {
    return 0.2126f * srgb_channel_to_linear(c.red()) +
           0.7152f * srgb_channel_to_linear(c.green()) +
           0.0722f * srgb_channel_to_linear(c.blue());
}

slint::Color clamp_viz_color_for_light_bg(const slint::Color &c, float max_rel_lum) noexcept {
    if (color_rel_luminance(c) <= max_rel_lum) {
        return c;
    }
    float h = 0.0f;
    float s = 0.0f;
    float l = 0.0f;
    rgb_to_hsl(c.red(), c.green(), c.blue(), h, s, l);
    float lo = 0.04f;
    float hi = std::max(lo, l);
    slint::Color best = hsl_color(h, s, lo, c.alpha());
    for (int iter = 0; iter < 14; ++iter) {
        const float mid = 0.5f * (lo + hi);
        const slint::Color cand = hsl_color(h, s, mid, c.alpha());
        if (color_rel_luminance(cand) <= max_rel_lum) {
            best = cand;
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return best;
}

void apply_visualizer_palette(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::slint_ui::MiniPlayerWindow *mini,
    const ArtTint &tint,
    bool use_art_colors
) {
    VizPaletteColors dark_pal = default_dark_viz_palette();
    VizPaletteColors light_pal{
        .bar_top = slint::Color::from_argb_encoded(0xFF1F669E),
        .bar_bottom = slint::Color::from_argb_encoded(0xFF134875),
        .rms_l = slint::Color::from_argb_encoded(0xFF176E53),
        .rms_r = slint::Color::from_argb_encoded(0xFF1B5E94),
        .well_border = slint::Color::from_argb_encoded(0xFF9CB7D1),
        .meter_groove = slint::Color::from_argb_encoded(0xFFC5D8EA),
    };
    if (use_art_colors && tint.valid) {
        const float h1 = tint.hue;
        const float s1 = std::clamp(tint.sat, 0.35f, 0.85f);
        const float h2 = tint.has_secondary ? tint.secondary_hue : std::fmod(h1 + 0.14f, 1.0f);
        const float s2 = tint.has_secondary
            ? std::clamp(tint.secondary_sat, 0.38f, 0.88f)
            : std::clamp(s1 + 0.08f, 0.38f, 0.86f);
        dark_pal.bar_top = hsl_color(h1, std::min(0.88f, s1 + 0.18f), 0.72f, 255);
        dark_pal.bar_bottom = hsl_color(h1, std::clamp(s1, 0.38f, 0.80f), 0.46f, 255);
        dark_pal.rms_l = hsl_color(h1, std::min(0.88f, s1 + 0.16f), 0.64f, 255);
        dark_pal.rms_r = hsl_color(h2, std::min(0.90f, s2 + 0.16f), 0.64f, 255);
        dark_pal.well_border = hsl_color(h1, std::clamp(s1 * 0.65f, 0.24f, 0.60f), 0.34f, 255);
        dark_pal.meter_groove = hsl_color(h1, std::clamp(s1 * 0.55f, 0.18f, 0.50f), 0.14f, 255);

        // Light / Extra Light main right-rail visualiser sits on #dcecf8 / #e6eff9:
        // clamp max relative luminance <= 0.155 so bars & L/R RMS achieve >= 4.2:1 against
        // the card glass (and >= 3.0:1 against the #b4cadf / tinted groove) across all hues.
        light_pal.bar_top = clamp_viz_color_for_light_bg(
            hsl_color(h1, std::min(0.88f, s1 + 0.16f), 0.38f, 255),
            0.155f
        );
        light_pal.bar_bottom = clamp_viz_color_for_light_bg(
            hsl_color(h1, std::clamp(s1 + 0.08f, 0.45f, 0.84f), 0.26f, 255),
            0.095f
        );
        light_pal.rms_l = clamp_viz_color_for_light_bg(
            hsl_color(h1, std::min(0.88f, s1 + 0.16f), 0.35f, 255),
            0.155f
        );
        light_pal.rms_r = clamp_viz_color_for_light_bg(
            hsl_color(h2, std::min(0.90f, s2 + 0.16f), 0.35f, 255),
            0.155f
        );
        light_pal.well_border = hsl_color(h1, std::clamp(s1 * 0.45f, 0.18f, 0.46f), 0.72f, 255);
        light_pal.meter_groove = hsl_color(h1, 0.28f, 0.84f, 255);
    }

    last_dark_viz_palette() = dark_pal;

    const std::string scheme(ui.get_color_theme().data());
    const int theme_idx = ui.get_color_theme_index();
    const bool shell_is_light_theme =
        !ui.get_theme_is_dark() || theme_idx == 1 || theme_idx == 3 ||
        scheme == "light" || scheme == "extra-light";
    // Fullscreen overlay stage renders on dark #071019b8 regardless of light/dark chrome.
    const VizPaletteColors &shell_pal =
        (shell_is_light_theme && !ui.get_full_screen_active()) ? light_pal : dark_pal;

    ui.set_viz_bar_top(shell_pal.bar_top);
    ui.set_viz_bar_bottom(shell_pal.bar_bottom);
    ui.set_viz_rms_l_color(shell_pal.rms_l);
    ui.set_viz_rms_r_color(shell_pal.rms_r);
    ui.set_viz_well_border(shell_pal.well_border);
    ui.set_viz_meter_groove(shell_pal.meter_groove);

    // MiniPlayerWindow always renders its visualiser on dark #071019a6 scrim.
    if (mini != nullptr) {
        mini->set_viz_bar_top(dark_pal.bar_top);
        mini->set_viz_bar_bottom(dark_pal.bar_bottom);
        mini->set_viz_rms_l_color(dark_pal.rms_l);
        mini->set_viz_rms_r_color(dark_pal.rms_r);
        mini->set_viz_well_border(dark_pal.well_border);
        mini->set_viz_meter_groove(dark_pal.meter_groove);
    }
}

struct SyncedArtTintState {
    bool active = false;
    slint::Color primary{};
    slint::Color secondary{};
    slint::Color accent{};
};

SyncedArtTintState &last_synced_art_tint() noexcept {
    static SyncedArtTintState s_state{};
    return s_state;
}

void paint_art_tint(zlaf::slint_ui::StudioShell &ui, const ArtTint &tint, bool dark) {
    if (!tint.valid) return;
    const float h = tint.hue;
    const float s = std::clamp(tint.sat, 0.35f, 0.85f);
    const float h2 = tint.has_secondary ? tint.secondary_hue : std::fmod(h + 0.14f, 1.0f);
    const float s2 = tint.has_secondary
        ? std::clamp(tint.secondary_sat, 0.38f, 0.88f)
        : std::clamp(s + 0.08f, 0.38f, 0.86f);
    slint::Color primary{};
    slint::Color secondary{};
    slint::Color accent{};
    if (dark) {
        primary = hsl_color(h, std::min(0.90f, s + 0.18f), 0.62f, 255);
        secondary = hsl_color(h2, std::min(0.88f, s2 + 0.12f), 0.46f, 255);
        accent = hsl_color(h, std::min(0.86f, s + 0.16f), 0.68f, 255);
    } else {
        primary = hsl_color(h, std::min(0.86f, s + 0.14f), 0.44f, 255);
        secondary = hsl_color(h2, std::min(0.84f, s2 + 0.10f), 0.56f, 255);
        accent = hsl_color(h, std::min(0.85f, s + 0.15f), 0.36f, 255);
    }
    auto &st = last_synced_art_tint();
    st.active = true;
    st.primary = primary;
    st.secondary = secondary;
    st.accent = accent;
    ui.invoke_apply_art_tint(true, primary, secondary, accent);
}

struct OnlineCoverCache {
    std::mutex mu;
    std::map<std::string, std::vector<uint8_t>> ready;
    std::set<std::string> inflight;
};

struct NowPlayingArtwork {
    std::string cache_key;
    slint::Image fallback;
    bool fallback_ready = false;
    bool allow_online = false;
    bool suppress_theme = false;
    ArtTint tint;
    zlaf::studio::RgbaImageBuffer art_rgba;
    int backdrop_blur_px = -1;
    bool backdrop_enabled = true;
    zlaf::studio::UiDispatcher *dispatcher = nullptr;
    std::shared_ptr<OnlineCoverCache> online = std::make_shared<OnlineCoverCache>();
    std::shared_ptr<std::atomic<bool>> session_alive = std::make_shared<std::atomic<bool>>(true);
    std::function<void()> on_ready;
    std::function<void()> on_palette_changed;

    void refresh_main_backdrop(
        zlaf::slint_ui::StudioShell &ui,
        bool enabled,
        int blur_px,
        bool force = false
    ) {
        const int clamped_blur = std::clamp(blur_px, 0, 24);
        if (!force && !art_rgba.pixels.empty() &&
            enabled == backdrop_enabled && clamped_blur == backdrop_blur_px) {
            return;
        }
        backdrop_enabled = enabled;
        backdrop_blur_px = clamped_blur;
        if (enabled && !art_rgba.pixels.empty()) {
            const slint::Image blurred =
                image_from_rgba(zlaf::studio::soft_blur_backdrop(art_rgba, clamped_blur));
            if (blurred.size().width > 0 && blurred.size().height > 0) {
                ui.set_main_art_backdrop(blurred);
                ui.set_main_has_art_backdrop(true);
                ui.set_now_playing_ambient(blurred);
                ui.set_now_playing_has_ambient(true);
                ui.invoke_sync_art_backdrop_visible();
                return;
            }
        }
        ui.set_main_has_art_backdrop(false);
        ui.set_now_playing_has_ambient(false);
        ui.invoke_sync_art_backdrop_visible();
    }

    void ensure_fallback() {
        if (fallback_ready) {
            return;
        }
        fallback_ready = true;
        fallback = load_default_now_playing_art();
    }

    void clear_tint(zlaf::slint_ui::StudioShell &ui) {
        const bool had_tint = tint.valid || ui.get_dynamic_palette_on();
        tint = ArtTint{};
        last_synced_art_tint() = SyncedArtTintState{};
        if (had_tint) {
            const slint::Color none{};
            ui.invoke_apply_art_tint(false, none, none, none);
        }
        apply_visualizer_palette(ui, nullptr, tint, ui.get_visualizer_art_colors());
        if (on_palette_changed) on_palette_changed();
    }

    void reapply_theme(zlaf::slint_ui::StudioShell &ui) const {
        if (!tint.valid || suppress_theme) return;
        paint_art_tint(ui, tint, ui.get_theme_is_dark());
    }

    enum class CoverFetch { None, Started, Hit, Miss };

    std::vector<uint8_t> online_cover(
        const std::string &artist,
        const std::string &album,
        const std::string &title,
        int32_t duration_ms,
        CoverFetch &state
    ) {
        state = CoverFetch::None;
        const std::string album_key = album.empty() ? title : album;
        if (!allow_online || !online || !session_alive) return {};
        if (artist.empty() && album.empty()) return {};
        if (album.empty() && title.empty()) return {};
        const std::string key = zlaf::studio::ascii_to_lower(artist) + "\n" + zlaf::studio::ascii_to_lower(album_key);
        {
            std::lock_guard<std::mutex> lock(online->mu);
            const auto it = online->ready.find(key);
            if (it != online->ready.end()) {
                state = it->second.empty() ? CoverFetch::Miss : CoverFetch::Hit;
                return it->second;
            }
            if (!online->inflight.insert(key).second) {
                state = CoverFetch::Started;
                return {};
            }
        }
        state = CoverFetch::Started;
        auto cache = online;
        auto alive = session_alive;
        auto ready = on_ready;
        std::thread([cache, alive, ready, key, artist, album, title, duration_ms]() {
            zlaf::studio::CancellationToken cancel;
            auto bytes = zlaf::studio::fetch_album_cover_for_display(artist, album, title, duration_ms, cancel);
            if (!alive->load()) {
                std::lock_guard<std::mutex> lock(cache->mu);
                cache->ready[key] = std::move(bytes);
                cache->inflight.erase(key);
                return;
            }
            slint::invoke_from_event_loop([cache, alive, ready, key, bytes = std::move(bytes)]() mutable {
                {
                    std::lock_guard<std::mutex> lock(cache->mu);
                    cache->ready[key] = std::move(bytes);
                    cache->inflight.erase(key);
                }
                if (!alive->load()) return;
                if (ready) ready();
            });
        }).detach();
        return {};
    }

    void publish(zlaf::slint_ui::StudioShell &ui, const slint::Image &image) const {
        if (image.size().width > 0 && image.size().height > 0) {
            ui.set_now_playing_artwork(image);
            ui.set_now_playing_has_artwork(true);
        } else {
            ui.set_now_playing_has_artwork(false);
        }
    }

    void sync(zlaf::slint_ui::StudioShell &ui, const zlaf::studio::PlayerController &player) {
        ensure_fallback();
        if (!player.has_loaded_track()) {
            if (cache_key != "#none") {
                cache_key = "#none";
                art_rgba = {};
                backdrop_blur_px = -1;
                publish(ui, fallback);
                ui.set_now_playing_has_track_art(false);
                ui.set_now_playing_has_ambient(false);
                ui.set_main_has_art_backdrop(false);
                ui.invoke_sync_art_backdrop_visible();
                clear_tint(ui);
            }
            return;
        }
        const auto &item = player.current_item();
        const auto &meta = player.current_meta();
        const std::string key = item.identity() + "#" + item.art_id + "#" +
                                std::to_string(reinterpret_cast<uintptr_t>(item.album_container.get())) + "#" +
                                std::to_string(meta.art_bytes.size()) + ":" +
                                std::to_string(art_fingerprint(meta.art_bytes)) + "#" +
                                std::to_string(item.art_bytes.size()) + ":" +
                                std::to_string(art_fingerprint(item.art_bytes));
        if (key == cache_key) {
            return;
        }
        slint::Image decoded;
        zlaf::studio::RgbaImageBuffer decoded_rgba;
        bool ok = false;
        bool had_bytes = !meta.art_bytes.empty() || !item.art_bytes.empty();
        auto consider = [&](const std::vector<uint8_t> &candidate) {
            if (ok || candidate.empty()) return;
            had_bytes = true;
            zlaf::studio::RgbaImageBuffer rgba;
            if (!zlaf::studio::platform::decode_image_bytes_rgba(candidate, rgba)) {
                return;
            }
            const slint::Image image = image_from_rgba(rgba);
            if (image.size().width <= 0 || image.size().height <= 0) {
                return;
            }
            decoded = image;
            decoded_rgba = std::move(rgba);
            ok = true;
        };
        /* Embedded bytes already on the player win. Sidecar / folder art is the fallback. */
        consider(meta.art_bytes);
        consider(item.art_bytes);
        if (!ok && item.album_container != nullptr) {
            if (!item.art_id.empty()) {
                consider(item.album_container->get_artwork_bytes(item.art_id));
            }
            if (!ok) {
                for (const auto &art_info : item.album_container->artworks) {
                    if (zlaf::studio::ascii_iequals(art_info.role, "front_cover")) {
                        consider(item.album_container->get_artwork_bytes(art_info.id));
                        if (ok) break;
                    }
                }
            }
        }
        if (!ok && !item.is_cd_track && !item.album_container && !item.file_path.empty()) {
            const auto info = zlaf::studio::inspect_audio_tags_and_art(item.file_path);
            consider(info.art_bytes);
            if (!ok) {
                zlaf::studio::TrackMetadataInfo side;
                side.tags = info.tags;
                if (zlaf::studio::resolve_sidecar_7zart_artwork(item.file_path, side, true)) {
                    consider(side.art_bytes);
                }
            }
        }
        CoverFetch cover_fetch = CoverFetch::None;
        if (!ok) {
            std::string artist = meta.tag_value("artist");
            if (artist.empty()) artist = item.artist;
            std::string album = meta.tag_value("album");
            if (album.empty()) album = item.album;
            std::string title = meta.tag_value("title");
            if (title.empty()) title = item.title;
            if (title.empty() && !item.file_path.empty()) {
                title = item.display_name();
            }
            const int32_t duration_ms = meta.duration_sec > 0.5
                ? static_cast<int32_t>(std::min(meta.duration_sec * 1000.0, static_cast<double>(INT32_MAX)))
                : -1;
            consider(online_cover(artist, album, title, duration_ms, cover_fetch));
        }
        cache_key = key;
        if (ok) {
            publish(ui, decoded);
            ui.set_now_playing_has_track_art(true);
            const ArtTint next = sample_art_tint(decoded_rgba);
            if (next.valid) {
                tint = next;
                paint_art_tint(ui, tint, ui.get_theme_is_dark());
                apply_visualizer_palette(ui, nullptr, tint, ui.get_visualizer_art_colors());
                if (on_palette_changed) on_palette_changed();
            } else {
                clear_tint(ui);
            }
            art_rgba = std::move(decoded_rgba);
            backdrop_blur_px = -1;
            refresh_main_backdrop(ui, ui.get_album_art_background(), ui.get_glass_blur(), true);
            if (cover_fetch == CoverFetch::Hit) {
                ui.set_activity_text(slint::SharedString("Cover art loaded from online lookup."));
            }
        } else {
            if (cover_fetch == CoverFetch::Started) {
                ui.set_activity_text(slint::SharedString("Looking up cover art…"));
            } else if (cover_fetch == CoverFetch::Miss) {
                ui.set_activity_text(slint::SharedString("No cover art found online for this album."));
            } else if (had_bytes) {
                ui.set_activity_text(slint::SharedString(
                    "Album artwork could not be decoded; using the default artwork."
                ));
            }
            art_rgba = {};
            backdrop_blur_px = -1;
            publish(ui, fallback);
            ui.set_now_playing_has_track_art(false);
            ui.set_now_playing_has_ambient(false);
            ui.set_main_has_art_backdrop(false);
            ui.invoke_sync_art_backdrop_visible();
            clear_tint(ui);
        }
    }
};

void push_spectrum_to_ui(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::slint_bridge::VisualiserBridge &viz
) {
    std::vector<int> bands(viz.spectrum_bands().begin(), viz.spectrum_bands().end());
    ui.set_spectrum_bands(std::make_shared<slint::VectorModel<int>>(std::move(bands)));
    ui.set_waveform_rms_l(viz.waveform_rms_l());
    ui.set_waveform_rms_r(viz.waveform_rms_r());
    ui.set_audible_position_label(slint::SharedString(
        "Audible: " + format_mm_ss(viz.audible_position_seconds(ui.get_scrubber_album_mode()))
    ));
}

namespace {

std::mutex g_session_playlist_mu;
std::vector<std::string> g_session_playlist_paths;

void record_session_playlist_path(const std::string &path) {
    if (path.empty()) return;
    const std::string key = zlaf::studio::canonical_container_key(path);
    std::lock_guard<std::mutex> lock(g_session_playlist_mu);
    for (const auto &existing : g_session_playlist_paths) {
        if (zlaf::studio::canonical_container_key(existing) == key && !key.empty()) {
            return;
        }
        if (zlaf::studio::ascii_iequals(existing, path)) {
            return;
        }
    }
    g_session_playlist_paths.push_back(path);
}

std::vector<std::string> snapshot_session_playlist_paths() {
    std::lock_guard<std::mutex> lock(g_session_playlist_mu);
    return g_session_playlist_paths;
}

zlaf::slint_ui::LibraryAlbumTile make_album_tile_from_group(
    const zlaf::slint_v6::V6AlbumGroup &g,
    bool selected,
    std::map<std::pair<size_t, uint64_t>, slint::Image> &decoded_cache
) {
    zlaf::slint_ui::LibraryAlbumTile tile{};
    tile.title = slint::SharedString(zlaf::studio::sanitize_display_text(g.title));
    tile.artist = slint::SharedString(zlaf::studio::sanitize_display_text(g.artist));
    tile.year = slint::SharedString(g.year);
    tile.genre = slint::SharedString(g.genre);
    tile.count_label = slint::SharedString(g.count_label);
    tile.length_label = slint::SharedString(g.length_label);
    tile.first_queue_index = g.first_queue_index;
    tile.selected = selected;
    tile.playing = g.playing;
    tile.concept_sample = g.concept_sample;
    tile.has_cover = false;
    if (!g.cover_bytes.empty()) {
        const auto key = std::make_pair(g.cover_bytes.size(), art_fingerprint(g.cover_bytes));
        auto it = decoded_cache.find(key);
        if (it != decoded_cache.end()) {
            tile.cover = it->second;
            tile.has_cover = (tile.cover.size().width > 0 && tile.cover.size().height > 0);
        } else {
            slint::Image decoded;
            if (decode_cover_image(g.cover_bytes, decoded)) {
                tile.cover = decoded;
                tile.has_cover = true;
                decoded_cache.emplace(key, std::move(decoded));
            }
        }
    }
    return tile;
}

zlaf::slint_ui::LibraryGroupTile make_group_tile_from_summary(
    const zlaf::slint_v6::V6GroupSummary &s,
    std::map<std::pair<size_t, uint64_t>, slint::Image> &decoded_cache
) {
    zlaf::slint_ui::LibraryGroupTile tile{};
    tile.name = slint::SharedString(s.name);
    tile.key = slint::SharedString(s.key);
    tile.album_count_label = slint::SharedString(s.album_count_label);
    tile.track_count_label = slint::SharedString(s.track_count_label);
    tile.count_label = slint::SharedString(s.count_label);
    tile.playing = s.playing;
    tile.has_cover = false;
    if (!s.cover_bytes.empty()) {
        const auto key = std::make_pair(s.cover_bytes.size(), art_fingerprint(s.cover_bytes));
        auto it = decoded_cache.find(key);
        if (it != decoded_cache.end()) {
            tile.cover = it->second;
            tile.has_cover = (tile.cover.size().width > 0 && tile.cover.size().height > 0);
        } else {
            slint::Image decoded;
            if (decode_cover_image(s.cover_bytes, decoded)) {
                tile.cover = decoded;
                tile.has_cover = true;
                decoded_cache.emplace(key, std::move(decoded));
            }
        }
    }
    return tile;
}

} // namespace

void push_v6_library_playlists_to_ui(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::studio::AudioQueue &queue,
    const std::vector<std::string> &extra_dirs = {}
) {
    const auto query_ss = ui.get_library_search_query();
    const std::string search = query_ss.data() ? std::string(query_ss.data()) : std::string{};
    const auto playlists = zlaf::slint_v6::discover_v6_playlists(
        queue,
        extra_dirs,
        snapshot_session_playlist_paths(),
        search
    );
    std::vector<zlaf::slint_ui::LibraryPlaylistRow> pl_rows;
    pl_rows.reserve(playlists.size());
    for (const auto &p : playlists) {
        zlaf::slint_ui::LibraryPlaylistRow row{};
        row.name = slint::SharedString(p.name);
        row.path = slint::SharedString(p.path);
        row.format_label = slint::SharedString(p.format_label);
        row.folder_label = slint::SharedString(p.folder_label);
        row.count_label = slint::SharedString(p.count_label);
        row.missing = p.missing;
        pl_rows.push_back(std::move(row));
    }
    ui.set_library_playlists(
        std::make_shared<slint::VectorModel<zlaf::slint_ui::LibraryPlaylistRow>>(std::move(pl_rows))
    );
}

void push_v6_library_to_ui(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::studio::AudioQueue &queue,
    int active_index = -1,
    double active_track_duration_sec = 0.0
) {
    const auto query_ss = ui.get_library_search_query();
    const std::string search = query_ss.data() ? std::string(query_ss.data()) : std::string{};
    const int sort_mode = ui.get_library_sort_index();
    const bool include_concept = ui.get_library_concept_preview_enabled();

    ui.set_library_total_queued_tracks(static_cast<int>(queue.items.size()));

    std::map<std::pair<size_t, uint64_t>, slint::Image> decoded_cache;

    // 1. Album view tiles (live-filtered by album metadata AND track titles)
    const auto groups = zlaf::slint_v6::build_v6_album_groups(
        queue,
        active_index,
        search,
        sort_mode,
        include_concept,
        active_track_duration_sec
    );
    const int count = static_cast<int>(groups.size());
    int selected = ui.get_selected_album_tile();
    if (count == 0) {
        selected = -1;
    } else if (selected < 0 || selected >= count) {
        selected = 0;
    }
    ui.set_selected_album_tile(selected);

    std::vector<zlaf::slint_ui::LibraryAlbumTile> tiles;
    tiles.reserve(groups.size());
    for (size_t i = 0; i < groups.size(); ++i) {
        tiles.push_back(make_album_tile_from_group(groups[i], static_cast<int>(i) == selected, decoded_cache));
    }
    ui.set_library_albums(
        std::make_shared<slint::VectorModel<zlaf::slint_ui::LibraryAlbumTile>>(std::move(tiles))
    );

    // 2. Music view sections (every track grouped by album, album art to the left, live-filtered)
    const auto music_sections = zlaf::slint_v6::build_v6_music_sections(
        queue,
        active_index,
        search,
        sort_mode,
        active_track_duration_sec
    );
    std::vector<zlaf::slint_ui::LibraryMusicAlbumRow> music_rows;
    music_rows.reserve(music_sections.size());
    for (const auto &sec : music_sections) {
        zlaf::slint_ui::LibraryMusicAlbumRow mr{};
        mr.title = slint::SharedString(sec.album.title);
        mr.artist = slint::SharedString(sec.album.artist);
        mr.year = slint::SharedString(sec.album.year);
        mr.genre = slint::SharedString(sec.album.genre);
        mr.count_label = slint::SharedString(sec.album.count_label);
        mr.length_label = slint::SharedString(sec.album.length_label);
        mr.first_queue_index = sec.album.first_queue_index;
        mr.playing = sec.album.playing;
        mr.has_cover = false;
        if (!sec.album.cover_bytes.empty()) {
            const auto key = std::make_pair(sec.album.cover_bytes.size(), art_fingerprint(sec.album.cover_bytes));
            auto it = decoded_cache.find(key);
            if (it != decoded_cache.end()) {
                mr.cover = it->second;
                mr.has_cover = (mr.cover.size().width > 0 && mr.cover.size().height > 0);
            } else {
                slint::Image decoded;
                if (decode_cover_image(sec.album.cover_bytes, decoded)) {
                    mr.cover = decoded;
                    mr.has_cover = true;
                    decoded_cache.emplace(key, std::move(decoded));
                }
            }
        }
        std::vector<zlaf::slint_ui::LibraryMusicTrackRow> tr_rows;
        tr_rows.reserve(sec.tracks.size());
        for (const auto &tr : sec.tracks) {
            zlaf::slint_ui::LibraryMusicTrackRow row{};
            row.queue_index = tr.queue_index;
            row.track_label = slint::SharedString(tr.track_label);
            row.title = slint::SharedString(zlaf::studio::sanitize_display_text(tr.title));
            row.artist = slint::SharedString(zlaf::studio::sanitize_display_text(tr.artist));
            row.length = slint::SharedString(tr.length_label);
            row.badge_text = slint::SharedString(tr.badge_text);
            row.is_album_track = tr.is_album_track;
            row.playing = tr.playing;
            row.unresolved = tr.unresolved;
            tr_rows.push_back(std::move(row));
        }
        mr.tracks = std::make_shared<slint::VectorModel<zlaf::slint_ui::LibraryMusicTrackRow>>(std::move(tr_rows));
        music_rows.push_back(std::move(mr));
    }
    ui.set_library_music_groups(
        std::make_shared<slint::VectorModel<zlaf::slint_ui::LibraryMusicAlbumRow>>(std::move(music_rows))
    );

    // 3. Artist & Genre grids (derived from search-filtered real albums so track-level queries work too)
    const auto artists = zlaf::slint_v6::build_v6_artist_groups(groups, "");
    std::vector<zlaf::slint_ui::LibraryGroupTile> artist_tiles;
    artist_tiles.reserve(artists.size());
    for (const auto &a : artists) {
        artist_tiles.push_back(make_group_tile_from_summary(a, decoded_cache));
    }
    ui.set_library_artists(
        std::make_shared<slint::VectorModel<zlaf::slint_ui::LibraryGroupTile>>(std::move(artist_tiles))
    );

    const auto genres = zlaf::slint_v6::build_v6_genre_groups(groups, "");
    std::vector<zlaf::slint_ui::LibraryGroupTile> genre_tiles;
    genre_tiles.reserve(genres.size());
    for (const auto &ge : genres) {
        genre_tiles.push_back(make_group_tile_from_summary(ge, decoded_cache));
    }
    ui.set_library_genres(
        std::make_shared<slint::VectorModel<zlaf::slint_ui::LibraryGroupTile>>(std::move(genre_tiles))
    );

    // 4. Drill-down albums for active Artist or Genre subview
    const int subview = ui.get_library_subview_index();
    const auto ad_ss = ui.get_library_artist_drilldown();
    const auto gd_ss = ui.get_library_genre_drilldown();
    const std::string artist_drill = ad_ss.data() ? std::string(ad_ss.data()) : std::string{};
    const std::string genre_drill = gd_ss.data() ? std::string(gd_ss.data()) : std::string{};
    std::vector<zlaf::slint_ui::LibraryAlbumTile> drill_tiles;
    if (subview == 2 && !artist_drill.empty()) {
        const auto dgroups = zlaf::slint_v6::filter_v6_albums_by_group(groups, "artist", artist_drill, "");
        drill_tiles.reserve(dgroups.size());
        for (size_t i = 0; i < dgroups.size(); ++i) {
            drill_tiles.push_back(make_album_tile_from_group(
                dgroups[i],
                static_cast<int>(i) == ui.get_selected_drilldown_album_tile(),
                decoded_cache
            ));
        }
    } else if (subview == 3 && !genre_drill.empty()) {
        const auto dgroups = zlaf::slint_v6::filter_v6_albums_by_group(groups, "genre", genre_drill, "");
        drill_tiles.reserve(dgroups.size());
        for (size_t i = 0; i < dgroups.size(); ++i) {
            drill_tiles.push_back(make_album_tile_from_group(
                dgroups[i],
                static_cast<int>(i) == ui.get_selected_drilldown_album_tile(),
                decoded_cache
            ));
        }
    }
    if (drill_tiles.empty()) {
        ui.set_selected_drilldown_album_tile(-1);
    } else if (ui.get_selected_drilldown_album_tile() >= static_cast<int>(drill_tiles.size())) {
        ui.set_selected_drilldown_album_tile(0);
    }
    ui.set_library_drilldown_albums(
        std::make_shared<slint::VectorModel<zlaf::slint_ui::LibraryAlbumTile>>(std::move(drill_tiles))
    );

    // 5. Playlist view (bounded scan of session + queued library folders)
    push_v6_library_playlists_to_ui(ui, queue);
}

struct CachedSingleTrackQueueMeta {
    std::filesystem::file_time_type mtime{};
    uintmax_t file_size = 0;
    bool has_stat = false;
    std::string title;
    std::string artist;
    std::string album;
    double duration_sec = 0.0;
};

CachedSingleTrackQueueMeta lookup_cached_single_track_queue_meta(const std::string &file_path) {
    static std::mutex s_mu;
    static std::map<std::string, CachedSingleTrackQueueMeta> s_cache;

    if (file_path.empty()) {
        return {};
    }
    std::string key = zlaf::studio::canonical_container_key(file_path);
    if (key.empty()) {
        key = file_path;
    }

    std::error_code ec;
    const auto fs_path = zlaf::studio::u8_to_path(file_path);
    const uintmax_t fsize = std::filesystem::file_size(fs_path, ec);
    const bool have_size = !ec;
    ec.clear();
    const auto fmtime = std::filesystem::last_write_time(fs_path, ec);
    const bool have_stat = have_size && !ec;

    {
        std::lock_guard<std::mutex> lock(s_mu);
        const auto it = s_cache.find(key);
        if (it != s_cache.end()) {
            if (!have_stat ||
                (it->second.has_stat && it->second.file_size == fsize && it->second.mtime == fmtime)) {
                return it->second;
            }
        }
    }

    const auto info = zlaf::studio::inspect_audio_tags_and_art(file_path);
    CachedSingleTrackQueueMeta entry{};
    entry.has_stat = have_stat;
    entry.file_size = fsize;
    entry.mtime = fmtime;
    entry.title = zlaf::studio::trim_ascii(info.tag_value("title"));
    entry.artist = zlaf::studio::trim_ascii(info.tag_value("artist"));
    if (entry.artist.empty()) {
        entry.artist = zlaf::studio::trim_ascii(info.tag_value("album_artist"));
    }
    if (entry.artist.empty()) {
        entry.artist = zlaf::studio::trim_ascii(info.tag_value("albumartist"));
    }
    entry.album = zlaf::studio::trim_ascii(info.tag_value("album"));
    entry.duration_sec = info.duration_sec;

    {
        std::lock_guard<std::mutex> lock(s_mu);
        if (s_cache.size() > 4096) {
            s_cache.clear();
        }
        s_cache[key] = entry;
    }
    return entry;
}

void push_queue_to_ui(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::studio::AudioQueue &queue,
    int active_index = -1,
    double active_track_duration_sec = 0.0
) {
    ui.set_active_queue_index(active_index);
    std::vector<slint::SharedString> labels;
    std::vector<zlaf::slint_ui::QueueTableRow> table;
    labels.reserve(queue.items.size());
    table.reserve(queue.items.size());
    size_t album_virtual_count = 0;
    size_t unresolved_count = 0;
    for (size_t i = 0; i < queue.items.size(); ++i) {
        const auto &item = queue.items[i];
        zlaf::slint_ui::QueueTableRow row{};
        row.index_label = slint::SharedString(std::to_string(i + 1));

        const bool is_album_v6 = item.is_album_track ||
            (item.album_container && (item.album_container->probe.is_album != 0 || item.album_container->tracks.size() > 1));

        std::string resolved_title = zlaf::studio::trim_ascii(item.title);
        std::string resolved_artist = zlaf::studio::trim_ascii(item.artist);
        std::string resolved_album = zlaf::studio::trim_ascii(item.album);
        /* DEF-13(a): queue rows render tag text directly (not via
         * display_name), so sanitise hostile control/BiDi characters here —
         * this is the single choke point for queue row title/artist/album. */
        resolved_title = zlaf::studio::trim_ascii(zlaf::studio::sanitize_display_text(resolved_title));
        resolved_artist = zlaf::studio::trim_ascii(zlaf::studio::sanitize_display_text(resolved_artist));
        resolved_album = zlaf::studio::trim_ascii(zlaf::studio::sanitize_display_text(resolved_album));
        double resolved_duration = item.duration_sec;

        if (!(resolved_duration > 0.0) && item.album_container != nullptr) {
            if (item.album_track_vec_index < item.album_container->tracks.size()) {
                const auto &tr = item.album_container->tracks[item.album_track_vec_index];
                const uint32_t tr_sr = tr.sample_rate > 0u
                                           ? tr.sample_rate
                                           : item.album_container->probe.sample_rate;
                if (tr.end_sample > tr.start_sample && tr_sr > 0u) {
                    resolved_duration = static_cast<double>(tr.end_sample - tr.start_sample) /
                                        static_cast<double>(tr_sr);
                }
            }
            if (!(resolved_duration > 0.0) && item.end_sample > item.start_sample &&
                item.album_container->probe.sample_rate > 0u) {
                resolved_duration = static_cast<double>(item.end_sample - item.start_sample) /
                                    static_cast<double>(item.album_container->probe.sample_rate);
            }
        }

        if (!item.is_cd_track && !item.unresolved && item.album_container == nullptr && !item.file_path.empty()) {
            if (resolved_title.empty() || resolved_artist.empty() ||
                resolved_album.empty() || !(resolved_duration > 0.0)) {
                const auto cached = lookup_cached_single_track_queue_meta(item.file_path);
                if (resolved_title.empty()) resolved_title = cached.title;
                if (resolved_artist.empty()) resolved_artist = cached.artist;
                if (resolved_album.empty()) resolved_album = cached.album;
                if (!(resolved_duration > 0.0)) resolved_duration = cached.duration_sec;
            }
        }
        if (!(resolved_duration > 0.0) && active_index >= 0 &&
            static_cast<int>(i) == active_index && active_track_duration_sec > 0.0) {
            resolved_duration = active_track_duration_sec;
        }

        std::string file;
        if (item.is_cd_track || item.unresolved || is_album_v6) {
            file = item.display_name();
        } else if (!resolved_title.empty()) {
            file = resolved_title;
        } else {
            file = item.display_name();
        }

        row.file_name = slint::SharedString(zlaf::studio::sanitize_display_text(file));
        row.artist = slint::SharedString(resolved_artist.empty()
            ? std::string("\xE2\x80\x94")
            : zlaf::studio::sanitize_display_text(resolved_artist));
        row.album_label = slint::SharedString(zlaf::studio::sanitize_display_text(resolved_album));
        row.length = slint::SharedString(
            resolved_duration > 0.0 ? format_mm_ss_padded(resolved_duration) : std::string("\xE2\x80\x94")
        );
        row.is_album_track = is_album_v6;
        if (is_album_v6) {
            ++album_virtual_count;
            const int trk_no = item.track_number > 0
                ? item.track_number
                : static_cast<int>(item.album_track_vec_index + 1);
            char bbuf[32];
            std::snprintf(bbuf, sizeof(bbuf), "Album #%02d", std::max(1, trk_no));
            row.badge_text = slint::SharedString(bbuf);
        } else if (item.is_cd_track) {
            char bbuf[32];
            std::snprintf(bbuf, sizeof(bbuf), "CD #%02d", std::max(1, item.track_number));
            row.badge_text = slint::SharedString(bbuf);
        } else {
            row.badge_text = slint::SharedString("Single");
        }
        row.connect_prev = false;
        row.connect_next = false;
        row.playing = (static_cast<int>(i) == active_index);
        row.unresolved = item.unresolved;
        if (item.unresolved) {
            ++unresolved_count;
            const char *ubadge = zlaf::studio::unresolved_reason_label(item.unresolved_reason);
            switch (item.unresolved_reason) {
            case zlaf::studio::UnresolvedReason::FileMissing: ubadge = "File Missing"; break;
            case zlaf::studio::UnresolvedReason::CorruptFile: ubadge = "Corrupt File"; break;
            case zlaf::studio::UnresolvedReason::TrackMissing: ubadge = "Track Missing"; break;
            default: break;
            }
            row.unresolved_badge = slint::SharedString(ubadge);
        } else {
            row.unresolved_badge = slint::SharedString("");
        }
        labels.emplace_back(file);
        table.push_back(std::move(row));
    }
    for (size_t i = 0; i + 1 < queue.items.size(); ++i) {
        const auto &cur = queue.items[i];
        const auto &nxt = queue.items[i + 1];
        if (!cur.unresolved && !nxt.unresolved &&
            (cur.is_album_track || cur.album_container != nullptr) &&
            zlaf::studio::classify_transition(cur, nxt) == zlaf::studio::TrackTransitionKind::ContiguousSameContainer) {
            table[i].connect_next = true;
            table[i + 1].connect_prev = true;
        }
    }
    const auto n = labels.size();
    ui.set_queue_labels(std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(labels)));
    ui.set_queue_rows(std::make_shared<slint::VectorModel<zlaf::slint_ui::QueueTableRow>>(std::move(table)));
    if (ui.get_selected_track() >= static_cast<int>(queue.items.size())) {
        ui.set_selected_track(queue.items.empty() ? -1 : static_cast<int>(queue.items.size()) - 1);
    }
    std::string summary = (n == 0)
        ? std::string("0 queued tracks")
        : (std::to_string(n) + " queued track" + (n == 1 ? "" : "s"));
    if (album_virtual_count > 0) {
        summary += " \u00b7 " + std::to_string(album_virtual_count) + " album virtual";
    }
    if (unresolved_count > 0) {
        summary += " \u00b7 " + std::to_string(unresolved_count) + " unresolved";
    }
    ui.set_queue_summary_label(slint::SharedString(summary));
    push_v6_library_to_ui(ui, queue, active_index, active_track_duration_sec);
}

bool tag_name_is(std::string_view tag, std::string_view name) {
    if (tag.size() < name.size()) {
        return false;
    }
    for (size_t i = 0; i < name.size(); ++i) {
        char a = tag[i];
        char b = name[i];
        if (a >= 'A' && a <= 'Z') {
            a = static_cast<char>(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = static_cast<char>(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    if (tag.size() == name.size()) {
        return true;
    }
    const char next = tag[name.size()];
    const bool name_char = (next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') ||
                           (next >= '0' && next <= '9');
    return !name_char;
}

void replace_all(std::string &text, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return;
    }
    std::string result;
    result.reserve(text.size());
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t found = text.find(from, pos);
        if (found == std::string::npos) {
            result.append(text, pos, std::string::npos);
            break;
        }
        result.append(text, pos, found - pos);
        result.append(to);
        pos = found + from.size();
    }
    text.swap(result);
}

std::string_view html_tag_bare_name(std::string_view tag) {
    while (!tag.empty() && (tag.front() == ' ' || tag.front() == '\t')) {
        tag.remove_prefix(1);
    }
    if (!tag.empty() && tag.front() == '/') {
        tag.remove_prefix(1);
    }
    while (!tag.empty() && (tag.front() == ' ' || tag.front() == '\t')) {
        tag.remove_prefix(1);
    }
    size_t end = 0;
    while (end < tag.size()) {
        const char c = tag[end];
        if (c == ' ' || c == '\t' || c == '/' || c == '>') {
            break;
        }
        ++end;
    }
    return tag.substr(0, end);
}

std::string read_file_utf8(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF) {
        raw.erase(0, 3);
    }
    return raw;
}

void append_search_roots(std::vector<std::filesystem::path> &roots, std::filesystem::path dir) {
    for (int i = 0; i < 8 && !dir.empty(); ++i) {
        roots.push_back(dir);
        const auto parent = dir.parent_path();
        if (parent.empty() || parent == dir) {
            break;
        }
        dir = parent;
    }
}

std::filesystem::path locate_existing(std::initializer_list<std::filesystem::path> relatives) {
    namespace fs = std::filesystem;
    std::vector<fs::path> roots;
    std::error_code ec;
    const auto cwd = fs::current_path(ec);
    if (!ec) {
        append_search_roots(roots, cwd);
    }
    append_search_roots(roots, zlaf::studio::platform::get_win32_executable_dir());
    roots.emplace_back("/app/share/zlaf-studio");
    roots.emplace_back("/usr/share/zlaf-studio");
    roots.emplace_back("/app/share/licenses/com.github.TenPandaBNM.ZLAFStudio");
    roots.emplace_back("/usr/share/licenses/7zlaf-studio");
    for (const auto &root : roots) {
        for (const auto &rel : relatives) {
            const auto candidate = root / rel;
            std::error_code exists_ec;
            if (fs::is_regular_file(candidate, exists_ec)) {
                return candidate;
            }
        }
    }
    return {};
}

std::filesystem::path find_changelog_html() {
    namespace fs = std::filesystem;
    return locate_existing({
        fs::path("assets") / "full-changelog.html",
        fs::path("full-changelog.html"),
        fs::path("share") / "zlaf-studio" / "full-changelog.html",
        fs::path("..") / "share" / "zlaf-studio" / "full-changelog.html",
    });
}

std::filesystem::path find_changelog_json() {
    namespace fs = std::filesystem;
    return locate_existing({
        fs::path("assets") / "changelog_history.json",
        fs::path("changelog_history.json"),
        fs::path("share") / "zlaf-studio" / "changelog_history.json",
        fs::path("..") / "share" / "zlaf-studio" / "changelog_history.json",
    });
}

struct LicenseDoc {
    const char *label;
    const char *installed_name;
    const char *repo_relative;
};

constexpr LicenseDoc kLicenseDocs[] = {
    {"7ZLAF Studio — MIT License (LICENSE)", "LICENSE.txt", "LICENSE"},
    {"Project notices (NOTICE)", "NOTICE.txt", "NOTICE"},
    {"Slint Royalty-Free Desktop 2.0", "Slint-Royalty-Free-2.0.txt", "third_party/licenses/Slint-Royalty-Free-2.0.txt"},
    {"libbamboozmr (PandaCo) - MIT", "libbamboozmr-MIT.txt", "third_party/licenses/libbamboozmr-MIT.txt"},
    {"LZMA SDK 26.07 (libbamboozmr core) - Public Domain", "lzma-sdk-26.07-PUBLIC-DOMAIN.txt", "third_party/licenses/lzma-sdk-26.07-PUBLIC-DOMAIN.txt"},
    {"lfreist/hwinfo — MIT", "lfreist-hwinfo-MIT.txt", "third_party/licenses/lfreist-hwinfo-MIT.txt"},
    {"PCI ID database — BSD-3-Clause", "PCI-IDS-LICENSE.txt", "third_party/hwinfo/PCI-IDS-LICENSE.txt"},
    {"SVG Repo Orchid icons — MIT", "SVGRepo-Orchid-MIT.txt", "third_party/licenses/SVGRepo-Orchid-MIT.txt"},
    {"Qt 6 LGPL notice", "Qt6-LGPL-NOTICE.txt", "third_party/licenses/Qt6-LGPL-NOTICE.txt"},
    {"GNU LGPL v3.0", "LGPL-3.0.txt", "third_party/licenses/LGPL-3.0.txt"},
    {"GNU GPL v3.0", "GPL-3.0.txt", "third_party/licenses/GPL-3.0.txt"},
};

std::filesystem::path find_license_file(const LicenseDoc &doc) {
    namespace fs = std::filesystem;
    return locate_existing({
        fs::path("licenses") / doc.installed_name,
        fs::path("share") / "licenses" / "7zlaf-studio" / doc.installed_name,
        fs::path("share") / "licenses" / "com.github.TenPandaBNM.ZLAFStudio" / doc.installed_name,
        fs::path("..") / "share" / "licenses" / "7zlaf-studio" / doc.installed_name,
        fs::path("..") / "share" / "licenses" / "com.github.TenPandaBNM.ZLAFStudio" / doc.installed_name,
        fs::path(doc.repo_relative),
        fs::path(doc.installed_name),
    });
}

std::string load_license_text(std::string_view label) {
    for (const auto &doc : kLicenseDocs) {
        if (label != doc.label) {
            continue;
        }
        const auto path = find_license_file(doc);
        if (path.empty()) {
            return std::string("Licence text is unavailable in this build (") + doc.installed_name + ").";
        }
        auto text = read_file_utf8(path);
        if (text.empty()) {
            return std::string("Licence text is unavailable in this build (") + doc.installed_name + ").";
        }
        return text;
    }
    return "Licence text is unavailable in this build.";
}

void publish_license_labels(zlaf::slint_ui::StudioShell &ui) {
    std::vector<slint::SharedString> labels;
    labels.reserve(std::size(kLicenseDocs));
    for (const auto &doc : kLicenseDocs) {
        labels.emplace_back(doc.label);
    }
    ui.set_license_doc_labels(std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(labels)));
}

std::string decode_html_entities(std::string text) {
    replace_all(text, "&lt;", "<");
    replace_all(text, "&gt;", ">");
    replace_all(text, "&quot;", "\"");
    replace_all(text, "&#39;", "'");
    replace_all(text, "&#x27;", "'");
    replace_all(text, "&#X27;", "'");
    replace_all(text, "&nbsp;", " ");
    replace_all(text, "&amp;", "&");
    return text;
}

std::string collapse_whitespace(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool pending_space = false;
    for (const char c : text) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            pending_space = !out.empty();
            continue;
        }
        if (pending_space) {
            out.push_back(' ');
            pending_space = false;
        }
        out.push_back(c);
    }
    return out;
}

struct ReleaseEntry {
    int section_index = 0;
    std::string heading;
    std::string title;
    std::string meta;
    std::vector<std::string> notes;
};

struct ChangelogDoc {
    std::vector<std::string> section_titles;
    std::vector<std::string> section_notes;
    std::vector<ReleaseEntry> entries;
    std::string snapshot_commit;
    std::string snapshot_date;
};

constexpr const char *kStudioBuildsSectionTitle = "Studio C++ builds, release candidates and preview test builds";
constexpr const char *kClassicSectionTitle = "Windows and Linux release history";

bool is_classic_version(std::string_view heading) {
    return heading.size() > 1 && heading[0] == 'v' &&
           std::isdigit(static_cast<unsigned char>(heading[1])) != 0;
}

int ensure_section(ChangelogDoc &doc, std::string title) {
    doc.section_titles.push_back(std::move(title));
    doc.section_notes.emplace_back();
    return static_cast<int>(doc.section_titles.size()) - 1;
}

// Reads the generated assets/full-changelog.html (scripts/sync_changelog.py): <h2> sections,
// <h3> releases ("vX.Y - Title" for classic history), <p><b>Benchmark:</b> ...</p>, <li> notes.
ChangelogDoc parse_changelog_html(std::string_view html) {
    ChangelogDoc doc;
    std::string capture;
    bool capturing = false;
    bool skipping = false;
    std::string skip_close;
    std::string pending_note;
    int section = -1;
    auto section_has_entries = [&](int index) {
        return !doc.entries.empty() && doc.entries.back().section_index == index;
    };
    for (size_t i = 0; i < html.size();) {
        if (html[i] != '<') {
            if (capturing) {
                capture.push_back(html[i]);
            }
            ++i;
            continue;
        }
        const size_t end = html.find('>', i + 1);
        if (end == std::string_view::npos) {
            break;
        }
        const std::string_view tag = html.substr(i + 1, end - (i + 1));
        i = end + 1;
        const size_t first = tag.find_first_not_of(" \t");
        const bool is_close = first != std::string_view::npos && tag[first] == '/';
        const std::string_view name = html_tag_bare_name(tag);
        if (skipping) {
            if (is_close && tag_name_is(name, skip_close)) {
                skipping = false;
            }
            continue;
        }
        if (!is_close && (tag_name_is(name, "head") || tag_name_is(name, "script") || tag_name_is(name, "style"))) {
            skipping = true;
            skip_close = std::string(name);
            continue;
        }
        if (tag_name_is(name, "br")) {
            if (capturing) {
                capture.push_back('\n');
            }
            continue;
        }
        const bool is_h2 = tag_name_is(name, "h2");
        const bool is_h3 = tag_name_is(name, "h3");
        const bool is_li = tag_name_is(name, "li");
        const bool is_p = tag_name_is(name, "p");
        if (!(is_h2 || is_h3 || is_li || is_p || tag_name_is(name, "h1"))) {
            continue;
        }
        if (!is_close) {
            capturing = true;
            capture.clear();
            continue;
        }
        if (!capturing) {
            continue;
        }
        capturing = false;
        if (is_p && capture.find("Master build source:") != std::string::npos) {
            const std::string text = decode_html_entities(capture);
            const auto src = text.find("Master build source:");
            const auto date = text.find("Commit date:");
            if (src != std::string::npos) {
                std::string commit = collapse_whitespace(text.substr(src + 20, date == std::string::npos ? std::string::npos : date - src - 20));
                doc.snapshot_commit = commit.substr(0, std::min<size_t>(commit.size(), 7));
            }
            if (date != std::string::npos) {
                const std::string when = collapse_whitespace(text.substr(date + 12));
                doc.snapshot_date = when.substr(0, std::min<size_t>(when.size(), 10));
            }
            continue;
        }
        std::string text = collapse_whitespace(decode_html_entities(capture));
        if (text.empty()) {
            continue;
        }
        if (is_h2) {
            section = ensure_section(doc, section < 0 ? std::string(kStudioBuildsSectionTitle) : text);
            doc.section_notes[static_cast<size_t>(section)] = std::move(pending_note);
            pending_note.clear();
        } else if (is_h3) {
            if (section < 0) {
                section = ensure_section(doc, kStudioBuildsSectionTitle);
            }
            ReleaseEntry entry;
            entry.section_index = section;
            entry.heading = std::move(text);
            if (is_classic_version(entry.heading)) {
                const auto dash = entry.heading.find(" - ");
                if (dash != std::string::npos) {
                    entry.title = entry.heading.substr(dash + 3);
                    entry.heading.resize(dash);
                }
            }
            doc.entries.push_back(std::move(entry));
        } else if (is_li) {
            if (section >= 0 && section_has_entries(section)) {
                doc.entries.back().notes.push_back(std::move(text));
            }
        } else if (is_p) {
            if (text.starts_with("Benchmark:") && section >= 0 && section_has_entries(section)) {
                doc.entries.back().meta = std::move(text);
            } else if (section >= 0 && !section_has_entries(section)) {
                auto &note = doc.section_notes[static_cast<size_t>(section)];
                note = note.empty() ? std::move(text) : note + " " + text;
            } else {
                pending_note = std::move(text);
            }
        }
    }
    return doc;
}

// kStudioPreviewChanges lines look like "0.0.6.1-beta7: summary" or "Beta 6: summary";
// untagged feature lines are grouped under one "Earlier preview highlights" entry.
std::vector<ReleaseEntry> parse_preview_changes(std::string_view text, int section_index) {
    std::vector<ReleaseEntry> entries;
    constexpr std::string_view kEarlier = "Earlier preview highlights";
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string line = collapse_whitespace(text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos));
        pos = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        if (line.empty()) {
            continue;
        }
        const size_t colon = line.find(": ");
        const bool tagged = colon != std::string::npos && colon <= 40 &&
                            (std::isdigit(static_cast<unsigned char>(line[0])) != 0 || line.starts_with("Beta "));
        if (tagged) {
            ReleaseEntry entry;
            entry.section_index = section_index;
            entry.heading = line.substr(0, colon);
            entry.notes.push_back(line.substr(colon + 2));
            entries.push_back(std::move(entry));
            continue;
        }
        if (entries.empty() || entries.back().heading != kEarlier) {
            ReleaseEntry entry;
            entry.section_index = section_index;
            entry.heading = std::string(kEarlier);
            entries.push_back(std::move(entry));
        }
        entries.back().notes.push_back(std::move(line));
    }
    return entries;
}

std::vector<ReleaseEntry> load_changelog_json_entries(const std::filesystem::path &path, int section_index) {
    std::vector<ReleaseEntry> entries;
    if (path.empty()) {
        return entries;
    }
    const auto raw = read_file_utf8(path);
    zlaf::studio::JsonValue doc;
    std::string error;
    if (raw.empty() || !zlaf::studio::parse_json(raw, doc, &error) || !doc.is_object()) {
        return entries;
    }
    const zlaf::studio::JsonValue &windows = doc.field("windows");
    if (!windows.is_array()) {
        return entries;
    }
    for (const auto &item : windows.as_array()) {
        if (!item.is_object()) {
            continue;
        }
        ReleaseEntry entry;
        entry.section_index = section_index;
        entry.heading = item.field("version").as_string();
        entry.title = item.field("title").as_string();
        if (entry.heading.empty() && entry.title.empty()) {
            continue;
        }
        const std::string benchmark = item.field("benchmark").as_string();
        if (!benchmark.empty()) {
            entry.meta = "Benchmark: " + benchmark;
        }
        const zlaf::studio::JsonValue &changes = item.field("changes");
        if (changes.is_array()) {
            for (const auto &change : changes.as_array()) {
                if (!change.as_string().empty()) {
                    entry.notes.push_back(change.as_string());
                }
            }
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

ChangelogDoc load_changelog_doc() {
    ChangelogDoc doc;
    const auto html_path = find_changelog_html();
    if (!html_path.empty()) {
        doc = parse_changelog_html(read_file_utf8(html_path));
    }
    const bool has_studio = std::any_of(doc.entries.begin(), doc.entries.end(),
                                        [](const ReleaseEntry &e) { return !is_classic_version(e.heading); });
    const bool has_classic = std::any_of(doc.entries.begin(), doc.entries.end(),
                                         [](const ReleaseEntry &e) { return is_classic_version(e.heading); });
    if (has_studio && has_classic) {
        return doc;
    }
    ChangelogDoc fallback;
    const int studio = ensure_section(fallback, kStudioBuildsSectionTitle);
    fallback.entries = parse_preview_changes(zlaf::studio::kStudioPreviewChanges, studio);
    auto classic = load_changelog_json_entries(find_changelog_json(), 1);
    if (!classic.empty()) {
        ensure_section(fallback, kClassicSectionTitle);
        fallback.entries.insert(fallback.entries.end(), std::make_move_iterator(classic.begin()),
                                std::make_move_iterator(classic.end()));
    }
    return fallback;
}

std::shared_ptr<slint::VectorModel<zlaf::slint_ui::ReleaseNote>> build_release_model(
    const std::vector<ReleaseEntry> &entries,
    const std::vector<std::string> &section_titles,
    const std::vector<std::string> &section_notes,
    int filter
) {
    std::vector<zlaf::slint_ui::ReleaseNote> rows;
    rows.reserve(entries.size());
    int last_section = -1;
    for (const auto &entry : entries) {
        const bool classic = entry.section_index > 0;
        if ((filter == 1 && classic) || (filter == 2 && !classic)) {
            continue;
        }
        zlaf::slint_ui::ReleaseNote row;
        if (entry.section_index != last_section) {
            const auto idx = static_cast<size_t>(entry.section_index);
            row.section_title = slint::SharedString(idx < section_titles.size() ? section_titles[idx] : std::string());
            row.section_note = slint::SharedString(idx < section_notes.size() ? section_notes[idx] : std::string());
            last_section = entry.section_index;
        }
        row.heading = slint::SharedString(entry.heading);
        row.title = slint::SharedString(entry.title);
        row.meta = slint::SharedString(entry.meta);
        std::vector<slint::SharedString> notes(entry.notes.begin(), entry.notes.end());
        row.notes = std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(notes));
        rows.push_back(std::move(row));
    }
    return std::make_shared<slint::VectorModel<zlaf::slint_ui::ReleaseNote>>(std::move(rows));
}

void publish_changelog(zlaf::slint_ui::StudioShell &ui, int filter) {
    const ChangelogDoc doc = load_changelog_doc();
    ui.set_changelog_notes(build_release_model(doc.entries, doc.section_titles, doc.section_notes, filter));
    size_t studio = 0;
    size_t classic = 0;
    std::string newest_classic;
    std::string oldest_classic;
    for (const auto &entry : doc.entries) {
        if (entry.section_index > 0) {
            ++classic;
            if (newest_classic.empty()) {
                newest_classic = entry.heading;
            }
            oldest_classic = entry.heading;
        } else {
            ++studio;
        }
    }
    std::string summary = std::to_string(studio) + " Studio builds";
    if (classic > 0) {
        summary += " \u00b7 " + std::to_string(classic) + " classic player releases (" + oldest_classic +
                   "\u2013" + newest_classic + ")";
    }
    summary += " \u00b7 newest first";
    if (!doc.snapshot_commit.empty()) {
        summary += " \u00b7 master snapshot " + doc.snapshot_commit;
        if (!doc.snapshot_date.empty()) {
            summary += " (" + doc.snapshot_date + ")";
        }
    }
    ui.set_changelog_summary(slint::SharedString(summary));
    const auto html_path = find_changelog_html();
    ui.set_changelog_source(slint::SharedString(
        html_path.empty() ? std::string() : zlaf::slint_bridge::path_display(html_path)
    ));
}

bool open_file_with_shell(const std::filesystem::path &path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return false;
    }
#ifdef _WIN32
    const auto wide = path.wstring();
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(
        nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
#else
    const std::string native = path.string();
    char *argv[] = {const_cast<char *>("xdg-open"), const_cast<char *>(native.c_str()), nullptr};
    pid_t pid = 0;
    // Must qualify ::environ — a bare extern inside anonymous namespace
    // resolves to (anonymous)::environ and fails to link on GCC/Linux.
    return posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, ::environ) == 0;
#endif
}

/* Only Discogs release pages (attribution links) are handed to the desktop browser. */
bool open_discogs_release_in_browser(const std::string &url) {
    constexpr std::string_view kPrefix = "https://www.discogs.com/release/";
    if (url.size() <= kPrefix.size() || url.size() > kPrefix.size() + 12 ||
        url.compare(0, kPrefix.size(), kPrefix) != 0 ||
        !std::all_of(url.begin() + static_cast<std::ptrdiff_t>(kPrefix.size()), url.end(),
                     [](char c) { return c >= '0' && c <= '9'; })) {
        return false;
    }
#ifdef _WIN32
    const std::wstring wide(url.begin(), url.end());
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(
        nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
#else
    char *argv[] = {const_cast<char *>("xdg-open"), const_cast<char *>(url.c_str()), nullptr};
    pid_t pid = 0;
    return posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, ::environ) == 0;
#endif
}

#ifndef _WIN32
std::string linux_display_backend() {
    const char *wl = std::getenv("WAYLAND_DISPLAY");
    if (wl != nullptr && wl[0] != '\0') {
        return "wayland";
    }
    const char *x = std::getenv("DISPLAY");
    return (x != nullptr && x[0] != '\0') ? "x11" : "unknown";
}
#endif

std::string build_runtime_info_line() {
    std::string line = std::string(zlaf::studio::kStudioVersion);
    line += " | Slint RF Desktop";
    line += " | ";
    line += zlaf::studio::platform::windows_os_display_label();
#ifdef _WIN32
    line += " | Display backend: windows";
#else
    line += " | Display backend: " + linux_display_backend();
#endif
    return line;
}

const char *nonempty_or(const char *value, const char *fallback) {
    return (value != nullptr && value[0] != '\0') ? value : fallback;
}

std::string host_architecture_label() {
#if defined(_M_ARM64) || defined(__aarch64__)
    return "ARM64";
#elif defined(_M_X64) || defined(__x86_64__)
    return "AMD64";
#elif defined(_M_IX86) || defined(__i386__)
    return "x86";
#else
    return "unknown";
#endif
}

std::string current_executable_display() {
#ifdef _WIN32
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n > 0 && n < buf.size()) {
        buf.resize(static_cast<size_t>(n));
        return zlaf::slint_bridge::path_display(std::filesystem::path(buf));
    }
#elif defined(__linux__)
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && !exe.empty()) {
        return zlaf::slint_bridge::path_display(exe);
    }
#endif
    return "(unavailable)";
}

void append_audio_output_devices(std::ostringstream &oss) {
    zlaf_audio_device_info_t *devs = nullptr;
    size_t count = 0;
    if (zlaf_list_audio_output_devices(&devs, &count) != ZLAF_OK || devs == nullptr || count == 0) {
        oss << "Audio output: no output device enumerated\n";
        zlaf_free_audio_devices(devs);
        return;
    }
    oss << "Audio output devices: " << count << "\n";
    const size_t shown = std::min(count, static_cast<size_t>(24));
    for (size_t i = 0; i < shown; ++i) {
        const zlaf_audio_device_info_t &dev = devs[i];
        oss << "Audio device: " << nonempty_or(dev.name, "(unnamed)");
        if (dev.host_api[0] != '\0') {
            oss << " | " << dev.host_api;
        }
        if (dev.is_default_output) {
            oss << " | default";
        }
        if (dev.default_sample_rate != 0) {
            oss << " | " << dev.default_sample_rate << " Hz";
        }
        if (dev.max_output_channels != 0) {
            oss << " | channels: " << dev.max_output_channels;
        }
        if (dev.is_wasapi) {
            oss << " | WASAPI";
        }
        if (dev.supports_exclusive_bitperfect) {
            oss << " | exclusive";
        }
        if (dev.hw_id[0] != '\0') {
            oss << " | id: " << dev.hw_id;
        }
        oss << "\n";
    }
    if (count > shown) {
        oss << "Audio device: " << (count - shown) << " more not listed\n";
    }
    zlaf_free_audio_devices(devs);
}

std::string collect_hardware_report() {
    char buf[16384];
    buf[0] = '\0';
    if (zlaf_collect_system_info(buf, sizeof(buf)) != ZLAF_OK || buf[0] == '\0') {
        std::ostringstream fallback;
        fallback << "Hardware source: hardware inventory unavailable\n";
        const unsigned cpus = std::thread::hardware_concurrency();
        fallback << "CPU: logical processors: " << (cpus > 0 ? cpus : 1u)
                 << " (hwinfo report unavailable)\n";
#ifdef _WIN32
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        if (GlobalMemoryStatusEx(&ms)) {
            char rbuf[96];
            std::snprintf(
                rbuf,
                sizeof(rbuf),
                "RAM: %.2f GiB total (%.2f GiB available)\n",
                static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0),
                static_cast<double>(ms.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0)
            );
            fallback << rbuf;
        }
#endif
        return fallback.str();
    }
    std::string report(buf);
#ifdef _WIN32
    if (report.find("RAM:") == std::string::npos) {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        if (GlobalMemoryStatusEx(&ms)) {
            char rbuf[96];
            std::snprintf(
                rbuf,
                sizeof(rbuf),
                "RAM: %.2f GiB total (%.2f GiB available)\n",
                static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0),
                static_cast<double>(ms.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0)
            );
            report += rbuf;
        }
    }
#endif
    return report;
}

std::string build_system_info_report(
    std::string_view glass_status = {},
    const std::filesystem::path &active_settings_path = {}
) {
    std::ostringstream oss;
    oss << "7ZLAF Studio " << zlaf::studio::kStudioVersion << "\n";
    oss << "UI: Slint Royalty-Free Desktop 2.0 (AboutSlint)\n";
    oss << "lib7zlaf: " << nonempty_or(zlaf_version_string(), "unknown") << "\n";
    oss << "libbamboozmr: " << nonempty_or(zlaf_lzma_version_string(), "unknown") << "\n";
    oss << "OS: " << zlaf::studio::platform::windows_os_display_label() << "\n";
    oss << "Architecture: " << host_architecture_label() << "\n";
#ifdef _WIN32
    oss << "Display backend: windows\n";
    oss << "Mica supported: " << (zlaf::studio::platform::windows_mica_supported() ? "yes" : "no") << "\n";
    oss << "High contrast: " << (zlaf::studio::platform::is_windows_high_contrast() ? "yes" : "no") << "\n";
    oss << "Remote session: " << (zlaf::studio::platform::is_windows_remote_session() ? "yes" : "no") << "\n";
#else
    oss << "Display backend: " << linux_display_backend() << "\n";
    oss << "Compositor: " << (zlaf::studio::platform::is_linux_compositor_active() ? "active" : "not detected") << "\n";
    const std::string helper = zlaf::studio::platform::linux_file_dialog_helper();
    oss << "File dialog helper: " << (helper.empty() ? std::string("none (install xdg-desktop-portal, zenity or kdialog)") : helper) << "\n";
#endif
    if (!glass_status.empty()) {
        oss << "Window " << glass_status << "\n";
    }
    oss << "Executable: " << current_executable_display() << "\n";
    oss << "Install directory: " << zlaf::slint_bridge::path_display(
        zlaf::studio::platform::get_win32_executable_dir()
    ) << "\n";
    const auto effective_settings = active_settings_path.empty()
        ? zlaf::studio::SettingsStore::resolve_default_settings_path()
        : active_settings_path;
    oss << "Settings: " << zlaf::slint_bridge::path_display(effective_settings) << "\n";
    const auto changelog_path = find_changelog_html();
    oss << "Change log: " << (
        changelog_path.empty() ? std::string("(bundled page not found)")
                               : zlaf::slint_bridge::path_display(changelog_path)
    ) << "\n";
    append_audio_output_devices(oss);
    oss << "\n" << collect_hardware_report();
    return oss.str();
}

bool system_info_report_has_markers(const std::string &report) {
    const bool cpu = report.find("CPU") != std::string::npos;
    const bool ram = report.find("RAM:") != std::string::npos;
    const bool os = report.find("OS:") != std::string::npos;
    const bool audio = report.find("Audio") != std::string::npos;
    const bool settings = report.find("Settings:") != std::string::npos;
    const bool lzma = report.find("libbamboozmr:") != std::string::npos;
    const bool lib = report.find("lib7zlaf:") != std::string::npos;
    const bool executable = report.find("Executable:") != std::string::npos;
    const bool hardware = report.find("Hardware source:") != std::string::npos;
    return cpu && ram && os && audio && settings && lzma && lib && executable && hardware;
}

bool copy_utf8_to_clipboard(const std::string &utf8) {
#ifdef _WIN32
    if (utf8.empty() || !OpenClipboard(nullptr)) {
        return false;
    }
    EmptyClipboard();
    const int chars = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (chars <= 0) {
        CloseClipboard();
        return false;
    }
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(chars) * sizeof(wchar_t));
    if (mem == nullptr) {
        CloseClipboard();
        return false;
    }
    auto *dst = static_cast<wchar_t *>(GlobalLock(mem));
    if (dst == nullptr) {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, dst, chars);
    GlobalUnlock(mem);
    if (SetClipboardData(CF_UNICODETEXT, mem) == nullptr) {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
#else
    (void)utf8;
    return false;
#endif
}

bool write_snapshot_bmp(const slint::SharedPixelBuffer<slint::Rgba8Pixel> &shot, const std::filesystem::path &path) {
    const uint32_t width = shot.width();
    const uint32_t height = shot.height();
    if (width == 0 || height == 0) {
        return false;
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    const uint32_t pixel_bytes = width * height * 4u;
    auto put16 = [&](uint16_t v) { out.put(static_cast<char>(v & 0xff)); out.put(static_cast<char>(v >> 8)); };
    auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) out.put(static_cast<char>((v >> (8 * i)) & 0xff)); };
    out.put('B');
    out.put('M');
    put32(54u + pixel_bytes);
    put32(0);
    put32(54u);
    put32(40u);
    put32(width);
    put32(static_cast<uint32_t>(-static_cast<int32_t>(height)));
    put16(1);
    put16(32);
    put32(0);
    put32(pixel_bytes);
    put32(2835);
    put32(2835);
    put32(0);
    put32(0);
    for (const auto &px : shot) {
        out.put(static_cast<char>(px.b));
        out.put(static_cast<char>(px.g));
        out.put(static_cast<char>(px.r));
        out.put(static_cast<char>(px.a));
    }
    return static_cast<bool>(out);
}

void populate_about_texts(zlaf::slint_ui::StudioShell &ui) {
    ui.set_about_history(build_release_model(
        parse_preview_changes(zlaf::studio::kStudioPreviewChanges, 0), {}, {}, 0
    ));
    ui.set_about_ai_text(slint::SharedString(zlaf::studio::kStudioAboutAiDisclosure));
    ui.set_about_license_text(slint::SharedString(
        std::string(zlaf_license_notice()) +
        "\n\nIcons from SVG Repo (https://www.svgrepo.com): Orchid Line Interface Icons by Orchid "
        "(MIT License; see SVGRepo-Orchid-MIT.txt)." +
        "\n\nOnline metadata: MusicBrainz and Cover Art Archive, Apple iTunes Search, CUETools DB (CTDB) "
        "and, with your own personal access token, Discogs (data provided by Discogs; Discogs cover "
        "images are Restricted Data under the Discogs API Terms). " +
        std::string(zlaf::slint_bridge::kDiscogsNonAffiliationNotice)
    ));
    publish_changelog(ui, ui.get_changelog_filter_index());
    publish_license_labels(ui);
    ui.set_license_doc_index(0);
    ui.set_license_doc_text(slint::SharedString(load_license_text(kLicenseDocs[0].label)));
    ui.set_settings_status_line(slint::SharedString(build_runtime_info_line()));
}

void push_album_scrubber_state(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::studio::PlayerController &player
) {
    const bool is_album = player.has_loaded_track() && player.is_playing_album_container();
    ui.set_is_album_container(is_album);
    if (!is_album) {
        if (ui.get_scrubber_markers() && ui.get_scrubber_markers()->row_count() > 0) {
            ui.set_scrubber_markers(
                std::make_shared<slint::VectorModel<zlaf::slint_ui::AlbumScrubberMarker>>()
            );
        }
        ui.set_scrubber_active_track_number(1);
        ui.set_scrubber_total_tracks(1);
        ui.set_scrubber_track_summary(slint::SharedString(""));
        return;
    }

    const auto markers = player.current_album_markers();
    const auto &cur_item = player.current_item();
    const double album_dur = std::max(0.0, player.album_duration_seconds());
    int active_num = cur_item.track_number > 0
        ? cur_item.track_number
        : static_cast<int>(cur_item.album_track_vec_index + 1);

    std::vector<zlaf::slint_ui::AlbumScrubberMarker> ui_markers;
    ui_markers.reserve(markers.size());
    std::string active_title = cur_item.title;
    for (const auto &m : markers) {
        zlaf::slint_ui::AlbumScrubberMarker row{};
        row.track_vec_index = static_cast<int>(m.track_vec_index);
        row.track_number = static_cast<int>(m.track_number);
        const std::string t_title = m.title.empty()
            ? ("Track " + std::to_string(m.track_number))
            : m.title;
        row.title = slint::SharedString(t_title);
        row.start_norm = static_cast<float>(m.start_norm);
        row.end_norm = static_cast<float>(m.end_norm);
        const std::string t_time = format_mm_ss_padded(album_dur * m.start_norm);
        row.start_time_label = slint::SharedString(t_time);
        row.tooltip_label = slint::SharedString(
            std::to_string(m.track_number) + ". " + t_title + " (" + t_time + ")"
        );
        row.active = (m.track_vec_index == cur_item.album_track_vec_index);
        if (row.active) {
            active_num = static_cast<int>(m.track_number);
            if (active_title.empty()) active_title = t_title;
        }
        ui_markers.push_back(std::move(row));
    }

    std::string summary = active_title;
    if (!cur_item.album.empty()) {
        if (!summary.empty()) summary += "  \u00b7  ";
        summary += cur_item.album;
    }
    ui.set_scrubber_active_track_number(std::max(1, active_num));
    ui.set_scrubber_total_tracks(std::max(1, static_cast<int>(ui_markers.size())));
    ui.set_scrubber_track_summary(slint::SharedString(summary));
    ui.set_scrubber_markers(
        std::make_shared<slint::VectorModel<zlaf::slint_ui::AlbumScrubberMarker>>(std::move(ui_markers))
    );
}

void push_transport_readout(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::studio::PlayerController &player,
    bool seek_dragging
) {
    const bool has = player.has_loaded_track();
    const bool is_album = has && player.is_playing_album_container();
    const bool album_mode = is_album && ui.get_scrubber_album_mode();
    const double pos = album_mode ? player.album_position_seconds() : player.position_seconds();
    const double dur = album_mode ? player.album_duration_seconds() : player.duration_seconds();
    ui.set_transport_time_label(slint::SharedString(
        format_mm_ss(has ? pos : 0.0) + " / " + format_mm_ss(has ? dur : 0.0)
    ));
    if (!seek_dragging && has) {
        if (dur > 0.0) {
            ui.set_seek_position(static_cast<float>(std::clamp((pos / dur) * 1000.0, 0.0, 1000.0)));
        } else {
            ui.set_seek_position(0.0f);
        }
    } else if (!seek_dragging && !has) {
        ui.set_seek_position(0.0f);
    }
    ui.set_transport_playing(player.is_playing() && !player.is_paused());
    ui.set_shuffle_enabled(player.shuffle_enabled());
    ui.set_loop_mode_label(slint::SharedString(zlaf::slint_bridge::loop_mode_label(player.loop_mode())));
}

void push_now_playing(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::studio::PlayerController &player,
    NowPlayingArtwork &artwork
) {
    artwork.sync(ui, player);
    if (!player.has_loaded_track()) {
        ui.set_now_playing_title(slint::SharedString("No track loaded"));
        ui.set_now_playing_detail(slint::SharedString("Select a queued track to play."));
        ui.set_now_playing_codec(slint::SharedString(""));
        ui.set_now_playing_metrics(slint::SharedString(""));
        ui.set_track_status_label(slint::SharedString("No track loaded"));
        ui.set_now_playing_has_track_art(false);
        ui.set_scrubber_track_summary(slint::SharedString(""));
        ui.set_transport_time_label(slint::SharedString("0:00 / 0:00"));
        ui.set_seek_position(0.0f);
        ui.set_transport_playing(false);
        return;
    }
    const auto &item = player.current_item();
    const auto &meta = player.current_meta();
    const auto meta_title = meta.tag_value("TITLE");
    const auto meta_artist = meta.tag_value("ARTIST");
    const auto meta_album = meta.tag_value("ALBUM");
    const std::string title = !item.title.empty()
                                  ? item.title
                                  : (!meta_title.empty() ? meta_title : item.display_name());
    std::string detail;
    const std::string artist = !item.artist.empty() ? item.artist : meta_artist;
    const std::string album = !item.album.empty() ? item.album : meta_album;
    if (!artist.empty()) {
        detail = artist;
        if (!album.empty()) {
            detail += " — ";
            detail += album;
        }
    } else if (!album.empty()) {
        detail = album;
    } else {
        detail = item.tooltip_text();
    }
    ui.set_now_playing_title(slint::SharedString(title));
    ui.set_now_playing_detail(slint::SharedString(detail));
    if (item.is_cd_track) {
        const std::string cd_mode = zlaf::studio::trim_ascii(meta.mode_label).empty()
                                        ? std::string("Audio CD (16-bit)")
                                        : zlaf::studio::trim_ascii(meta.mode_label);
        ui.set_now_playing_codec(slint::SharedString(
            zlaf::studio::join_middle_dots({cd_mode, "44.1 kHz / 16-bit / Stereo"})
        ));
        ui.set_now_playing_metrics(slint::SharedString(""));
    } else {
        auto readout_meta = meta;
        zlaf::studio::finalize_track_derived_metrics(readout_meta);
        const bool is_7zlaf = !item.is_cd_track && zlaf::studio::ascii_iends_with(item.file_path, ".7zlaf");
        ui.set_now_playing_codec(slint::SharedString(
            zlaf::studio::format_track_codec_line(readout_meta, is_7zlaf)
        ));
        ui.set_now_playing_metrics(slint::SharedString(
            zlaf::studio::format_track_size_metrics(readout_meta)
        ));
    }
    ui.set_track_status_label(slint::SharedString(title));
}

void apply_shell_min_size(zlaf::slint_ui::StudioShell &ui) {
    int min_w = 860;
    int min_h = 620;
    zlaf::slint_bridge::clamp_shell_min_size(min_w, min_h);
    ui.set_shell_min_width(static_cast<float>(min_w));
    ui.set_shell_min_height(static_cast<float>(min_h));
}

void bind_ui_scale(zlaf::slint_ui::StudioShell &ui, zlaf::slint_bridge::ShellModel &model) {
    ui.invoke_apply_ui_scale_percent(model.ui_scale_percent());
    ui.on_ui_scale_changed([&](int percent) {
        model.set_ui_scale_percent(percent);
        ui.set_status_text(slint::SharedString(
            percent <= 0 ? "UI Scale: Auto" : ("UI Scale: " + std::to_string(percent) + "%")
        ));
    });
}

void bind_color_theme(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::slint_bridge::ShellModel &model,
    const std::function<void()> &after = {}
) {
    ui.invoke_apply_color_theme(slint::SharedString(model.color_theme()));
    ui.on_color_theme_changed([&, after](slint::SharedString name) {
        model.set_color_theme(std::string(name.data()));
        ui.set_status_text(slint::SharedString(
            std::string("Color theme: ") + std::string(name.data())
        ));
        if (after) after();
    });
}

void apply_online_tag_fields(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::slint_bridge::OnlineTagFields &fields
) {
    if (!fields.title.empty()) {
        ui.set_meta_title(slint::SharedString(fields.title));
    }
    if (!fields.artist.empty()) {
        ui.set_meta_artist(slint::SharedString(fields.artist));
    }
    if (!fields.album.empty()) {
        ui.set_meta_album(slint::SharedString(fields.album));
    }
    if (!fields.year.empty()) {
        ui.set_meta_year(slint::SharedString(fields.year));
    }
}

void apply_cd_online_fields(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::slint_bridge::OnlineTagFields &fields
) {
    if (!fields.artist.empty()) {
        ui.set_cd_artist(slint::SharedString(fields.artist));
    }
    if (!fields.album.empty()) {
        ui.set_cd_album(slint::SharedString(fields.album));
    }
    if (!fields.year.empty()) {
        ui.set_cd_year(slint::SharedString(fields.year));
    }
}

/** Copies online per-track titles onto matching CD ripper rows (by track number). */
int apply_cd_track_titles(zlaf::slint_ui::StudioShell &ui, const std::vector<zlaf::studio::CdTrackEntry> &tracks) {
    const auto model = ui.get_cd_rip_tracks();
    if (!model || tracks.empty()) {
        return 0;
    }
    int applied = 0;
    for (size_t i = 0; i < model->row_count(); ++i) {
        auto row = model->row_data(i);
        if (!row) {
            continue;
        }
        for (const auto &track : tracks) {
            const std::string title = zlaf::studio::trim_ascii(track.title);
            if (track.track_number == row->number && !title.empty()) {
                row->title = slint::SharedString(title);
                model->set_row_data(i, *row);
                ++applied;
                break;
            }
        }
    }
    return applied;
}

bool online_artwork_is_image(const std::vector<uint8_t> &bytes) {
    if (bytes.size() <= 64) {
        return false;
    }
    const bool jpeg = bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF;
    const bool png = bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' &&
                     bytes[3] == 'G' && bytes[4] == 0x0D && bytes[5] == 0x0A && bytes[6] == 0x1A &&
                     bytes[7] == 0x0A;
    const bool gif = bytes.size() >= 6 && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F' &&
                     bytes[3] == '8';
    const bool bmp = bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M';
    const bool webp = bytes.size() >= 12 && bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' &&
                      bytes[3] == 'F' && bytes[8] == 'W' && bytes[9] == 'E' && bytes[10] == 'B' &&
                      bytes[11] == 'P';
    if (!(jpeg || png || gif || bmp || webp)) {
        return false;
    }
#ifdef _WIN32
    zlaf::studio::RgbaImageBuffer decoded;
    return zlaf::studio::platform::decode_image_bytes_rgba(bytes, decoded);
#else
    return true;
#endif
}

std::string online_artwork_extension(const std::vector<uint8_t> &bytes) {
    if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) {
        return ".jpg";
    }
    if (bytes.size() >= 4 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G') {
        return ".png";
    }
    if (bytes.size() >= 3 && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F') {
        return ".gif";
    }
    if (bytes.size() >= 12 && bytes[8] == 'W' && bytes[9] == 'E' && bytes[10] == 'B' && bytes[11] == 'P') {
        return ".webp";
    }
    if (bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M') {
        return ".bmp";
    }
    return ".img";
}

std::string write_online_artwork_file(const std::vector<uint8_t> &bytes, std::string &err_out) {
    if (!online_artwork_is_image(bytes)) {
        err_out = "Cover art from the catalogue was not a valid image.";
        return {};
    }
    std::error_code ec;
    const auto dir = std::filesystem::temp_directory_path(ec);
    if (ec) {
        err_out = "Could not save cover art for the Tags artwork field.";
        return {};
    }
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path =
        dir / ("7zlaf-online-art-" + std::to_string(tick) + online_artwork_extension(bytes));
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        err_out = "Could not save cover art for the Tags artwork field.";
        return {};
    }
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        err_out = "Could not save cover art for the Tags artwork field.";
        return {};
    }
    return zlaf::studio::path_to_u8(path);
}

int self_test_playback_artwork() {
    auto fail = [](const char *msg) {
        std::fprintf(stderr, "SELF-TEST FAILED: %s\n", msg);
        return 1;
    };
    auto write_all = [](const std::filesystem::path &path, const uint8_t *data, size_t n) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        if (n > 0 && data != nullptr) {
            out.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(n));
        }
        return static_cast<bool>(out);
    };
    auto pixels_visible = [](std::span<const uint8_t> bytes, const char *label) {
        zlaf::studio::RgbaImageBuffer rgba;
        if (!zlaf::studio::platform::decode_image_bytes_rgba(bytes, rgba) || rgba.empty()) {
            std::fprintf(stderr, "SELF-TEST FAILED: %s did not decode to RGBA\n", label);
            return false;
        }
        bool colored = false;
        for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
            if (rgba.pixels[i + 3] == 0) {
                std::fprintf(stderr, "SELF-TEST FAILED: %s has a transparent pixel\n", label);
                return false;
            }
            if (rgba.pixels[i] != 0 || rgba.pixels[i + 1] != 0 || rgba.pixels[i + 2] != 0) {
                colored = true;
            }
        }
        if (!colored) {
            std::fprintf(stderr, "SELF-TEST FAILED: %s decoded blank\n", label);
            return false;
        }
        slint::Image image;
        if (!decode_cover_image(bytes, image)) {
            std::fprintf(stderr, "SELF-TEST FAILED: %s did not become a Slint image\n", label);
            return false;
        }
        return true;
    };

    static const uint8_t kJpeg[] = {
    0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x01, 0x00, 0x60,
    0x00, 0x60, 0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x03, 0x02, 0x02, 0x03, 0x02, 0x02, 0x03,
    0x03, 0x03, 0x03, 0x04, 0x03, 0x03, 0x04, 0x05, 0x08, 0x05, 0x05, 0x04, 0x04, 0x05, 0x0A, 0x07,
    0x07, 0x06, 0x08, 0x0C, 0x0A, 0x0C, 0x0C, 0x0B, 0x0A, 0x0B, 0x0B, 0x0D, 0x0E, 0x12, 0x10, 0x0D,
    0x0E, 0x11, 0x0E, 0x0B, 0x0B, 0x10, 0x16, 0x10, 0x11, 0x13, 0x14, 0x15, 0x15, 0x15, 0x0C, 0x0F,
    0x17, 0x18, 0x16, 0x14, 0x18, 0x12, 0x14, 0x15, 0x14, 0xFF, 0xDB, 0x00, 0x43, 0x01, 0x03, 0x04,
    0x04, 0x05, 0x04, 0x05, 0x09, 0x05, 0x05, 0x09, 0x14, 0x0D, 0x0B, 0x0D, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0xFF, 0xC0,
    0x00, 0x11, 0x08, 0x00, 0x02, 0x00, 0x02, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11,
    0x01, 0xFF, 0xC4, 0x00, 0x1F, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
    0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05,
    0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7D, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21,
    0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08, 0x23,
    0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A, 0x16, 0x17,
    0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A,
    0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A,
    0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A,
    0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
    0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7,
    0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5,
    0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1,
    0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFF, 0xC4, 0x00, 0x1F, 0x01, 0x00, 0x03,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x11, 0x00,
    0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00,
    0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13,
    0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15,
    0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26, 0x27,
    0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88,
    0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6,
    0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4,
    0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE2,
    0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9,
    0xFA, 0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3F, 0x00, 0xFB,
    0x13, 0xE0, 0x17, 0xC3, 0x5F, 0x08, 0xEA, 0xDF, 0x02, 0xBE, 0x1C, 0xDF, 0x5F, 0x78, 0x57, 0x44,
    0xBC, 0xBD, 0xB9, 0xF0, 0xDE, 0x9B, 0x34, 0xF7, 0x37, 0x1A, 0x74, 0x2F, 0x24, 0xB2, 0x35, 0xAC,
    0x65, 0x9D, 0x98, 0xAE, 0x59, 0x89, 0x24, 0x92, 0x79, 0x24, 0xD1, 0x45, 0x15, 0xF0, 0xB8, 0xAF,
    0xF7, 0x8A, 0x9E, 0xAF, 0xF3, 0x3F, 0x2B, 0xC6, 0xFF, 0x00, 0xBC, 0xD5, 0xFF, 0x00, 0x13, 0xFC,
    0xD9, 0xFF, 0xD9,
    };
    if (!pixels_visible(kJpeg, "embedded JPEG cover")) return 1;

    static const uint8_t kPlanar7zart[] = {
        0x37,0x5A,0x41,0x52,0x54,0x02,0x02,0x00,0x00,0x00,0x02,0x00,0x00,0x00,0x03,0x07,
        0xFD,0x37,0x7A,0x58,0x5A,0x00,0x00,0x04,0xE6,0xD6,0xB4,0x46,0x02,0x00,0x21,0x01,
        0x08,0x00,0x00,0x00,0xD8,0x0F,0x23,0x13,0x01,0x00,0x0B,0x41,0x00,0x00,0x00,0x9B,
        0x00,0x00,0x00,0xCE,0x00,0x00,0x00,0x00,0x5F,0x26,0x65,0x28,0xA4,0xCA,0x25,0xE6,
        0x00,0x01,0x24,0x0C,0xA6,0x18,0xD8,0xD8,0x1F,0xB6,0xF3,0x7D,0x01,0x00,0x00,0x00,
        0x00,0x04,0x59,0x5A
    };
    /* 1x1 24-bit BMP, RGB 220,30,40. Row is padded to 4 bytes. */
    static const uint8_t kBmp[] = {
        0x42,0x4D,0x3A,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x36,0x00,0x00,0x00,0x28,0x00,
        0x00,0x00,0x01,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01,0x00,0x18,0x00,0x00,0x00,
        0x00,0x00,0x04,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x28,0x1E,0xDC,0x00
    };
    if (!pixels_visible(kBmp, "BMP cover")) return 1;

    ScopedTempDir tmp;
    const auto upper_dir = tmp.path / "upper";
    const auto lower_dir = tmp.path / "lower";
    const auto cover_dir = tmp.path / "cover";
    const auto tagged_dir = tmp.path / "tagged";
    const auto embedded_dir = tmp.path / "embedded";
    std::error_code ec;
    for (const auto &dir : {upper_dir, lower_dir, cover_dir, tagged_dir, embedded_dir}) {
        std::filesystem::create_directories(dir, ec);
        if (ec) return fail("could not create artwork fixture directory");
    }

    auto expect_sidecar = [&](const std::filesystem::path &track, const char *name_part) {
        zlaf::studio::TrackMetadataInfo info;
        if (!zlaf::studio::resolve_sidecar_7zart_artwork(zlaf::studio::path_to_u8(track), info, true)) {
            std::fprintf(stderr, "SELF-TEST FAILED: sidecar was not found for %s\n", name_part);
            return false;
        }
        if (!zlaf::studio::ascii_icontains(info.art_source, name_part)) {
            std::fprintf(stderr, "SELF-TEST FAILED: sidecar source '%s' missing '%s'\n", info.art_source.c_str(), name_part);
            return false;
        }
        if (!pixels_visible(info.art_bytes, name_part)) return false;
        return true;
    };

    if (!write_all(upper_dir / "Track.7zlaf", nullptr, 0) ||
        !write_all(upper_dir / "Track.7ZART", kPlanar7zart, sizeof(kPlanar7zart)) ||
        !expect_sidecar(upper_dir / "Track.7zlaf", "Track.7ZART")) {
        return 1;
    }
    if (!write_all(lower_dir / "track.7zlaf", nullptr, 0) ||
        !write_all(lower_dir / "track.7zart", kPlanar7zart, sizeof(kPlanar7zart)) ||
        !expect_sidecar(lower_dir / "track.7zlaf", "track.7zart")) {
        return 1;
    }
    if (!write_all(cover_dir / "song.7zlaf", nullptr, 0) ||
        !write_all(cover_dir / "cover.7ZART", kPlanar7zart, sizeof(kPlanar7zart)) ||
        !expect_sidecar(cover_dir / "song.7zlaf", "cover.7ZART")) {
        return 1;
    }
    if (!write_all(tagged_dir / "song.7zlaf", nullptr, 0) ||
        !write_all(tagged_dir / "custom.7zart", kPlanar7zart, sizeof(kPlanar7zart)) ||
        !write_all(tagged_dir / "cover.7zart", kPlanar7zart, sizeof(kPlanar7zart))) {
        return fail("could not write tagged sidecar fixture");
    }
    {
        zlaf::studio::TrackMetadataInfo tagged;
        tagged.tags["art_file"] = "custom.7zart";
        if (!zlaf::studio::resolve_sidecar_7zart_artwork(zlaf::studio::path_to_u8(tagged_dir / "song.7zlaf"), tagged, true) ||
            tagged.art_source.find("custom.7zart") == std::string::npos) {
            return fail("art_file tag did not win over cover.7zart");
        }
    }

    std::vector<uint8_t> pcm(2, 0);
    zlaf_encode_options_t opts{};
    opts.backend = ZLAF_BACKEND_V6_POTATO;
    opts.artwork_data = kBmp;
    opts.artwork_len = sizeof(kBmp);
    uint8_t *encoded = nullptr;
    size_t encoded_len = 0;
    const int rc = zlaf_encode_pcm_to_v5_buffer(
        pcm.data(), pcm.size(), 1, 2, 48000, &opts, &encoded, &encoded_len, nullptr
    );
    if (rc != ZLAF_OK || encoded == nullptr || encoded_len == 0) {
        if (encoded) zlaf_free_buffer(encoded);
        std::fprintf(stderr, "SELF-TEST FAILED: could not encode embedded cover (%s)\n", zlaf_status_message(rc));
        return 1;
    }
    const auto embedded_path = embedded_dir / "embedded.7zlaf";
    const bool wrote = write_all(embedded_path, encoded, encoded_len);
    zlaf_free_buffer(encoded);
    if (!wrote) return fail("could not write embedded cover fixture");
    if (!write_all(embedded_dir / "cover.7ZART", kPlanar7zart, sizeof(kPlanar7zart))) {
        return fail("could not write competing sidecar");
    }
    const auto embedded = zlaf::studio::inspect_audio_tags_and_art(zlaf::studio::path_to_u8(embedded_path));
    if (embedded.art_bytes.empty() || embedded.art_source.find("Embedded") == std::string::npos) {
        std::fprintf(
            stderr,
            "SELF-TEST FAILED: embedded artwork was not preferred (source='%s', bytes=%zu)\n",
            embedded.art_source.c_str(),
            embedded.art_bytes.size()
        );
        return 1;
    }
    if (!pixels_visible(embedded.art_bytes, "embedded .7ZLAF cover")) return 1;

    {
        zlaf::studio::TrackMetadataInfo tagged_case;
        tagged_case.tags["artist"] = "LE SSERAFIM";
        tagged_case.tags["album"] = "UNFORGIVEN";
        if (tagged_case.tag_value("ARTIST") != "LE SSERAFIM" || tagged_case.tag_value("Album") != "UNFORGIVEN") {
            return fail("tag lookup should ignore ASCII case");
        }
    }

    auto encode_track = [&](const char *tags_json, const uint8_t *art, size_t art_len, std::vector<uint8_t> &out) {
        zlaf_encode_options_t local{};
        local.backend = ZLAF_BACKEND_V6_POTATO;
        local.tags_json = tags_json;
        local.artwork_data = art;
        local.artwork_len = art_len;
        uint8_t *buf = nullptr;
        size_t len = 0;
        const int enc = zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), 1, 2, 48000, &local, &buf, &len, nullptr);
        if (enc != ZLAF_OK || buf == nullptr || len == 0) {
            if (buf) zlaf_free_buffer(buf);
            return false;
        }
        out.assign(buf, buf + len);
        zlaf_free_buffer(buf);
        return true;
    };

    const auto album_dir = tmp.path / "shared-album";
    std::filesystem::create_directories(album_dir, ec);
    std::vector<uint8_t> with_art;
    std::vector<uint8_t> no_art;
    std::vector<uint8_t> other_album;
    if (!encode_track("{\"album\":\"Shared Album\",\"title\":\"With Art\"}", kBmp, sizeof(kBmp), with_art) ||
        !encode_track("{\"album\":\"Shared Album\",\"title\":\"No Art\"}", nullptr, 0, no_art) ||
        !encode_track("{\"album\":\"Other Album\",\"title\":\"No Art\"}", nullptr, 0, other_album) ||
        !write_all(album_dir / "01-with-art.7zlaf", with_art.data(), with_art.size()) ||
        !write_all(album_dir / "02-no-art.7zlaf", no_art.data(), no_art.size()) ||
        !write_all(album_dir / "03-other.7zlaf", other_album.data(), other_album.size())) {
        return fail("could not write sibling album fixtures");
    }
    const auto borrowed = zlaf::studio::inspect_audio_tags_and_art(zlaf::studio::path_to_u8(album_dir / "02-no-art.7zlaf"));
    if (borrowed.art_source.find("Sibling") == std::string::npos || !pixels_visible(borrowed.art_bytes, "sibling album art")) {
        std::fprintf(stderr, "SELF-TEST FAILED: sibling artwork source='%s'\n", borrowed.art_source.c_str());
        return 1;
    }
    const auto other = zlaf::studio::inspect_audio_tags_and_art(zlaf::studio::path_to_u8(album_dir / "03-other.7zlaf"));
    if (!other.art_bytes.empty()) {
        return fail("a different album in the same folder borrowed artwork");
    }

    const auto uni_dir = tmp.path / std::filesystem::path(u8"\uC774\uBE0C");
    std::filesystem::create_directories(uni_dir, ec);
    std::filesystem::create_directories(uni_dir / ".zlaf_cd_stage_test", ec);
    const auto uni_track = uni_dir / std::filesystem::path(u8"09 - No\u2010Return.7zlaf");
    if (!write_all(uni_track, no_art.data(), no_art.size()) ||
        !write_all(uni_dir / "Folder.jpg", kBmp, sizeof(kBmp))) {
        return fail("could not write unicode folder artwork");
    }
    const auto folder_art = zlaf::studio::inspect_audio_tags_and_art(zlaf::studio::path_to_u8(uni_track));
    if (folder_art.art_source.find("Folder.jpg") == std::string::npos &&
        folder_art.art_source.find("Folder") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED: unicode folder art source='%s'\n", folder_art.art_source.c_str());
        return 1;
    }
    if (!pixels_visible(folder_art.art_bytes, "Folder.jpg")) return 1;

    const auto artname_dir = tmp.path / "albumart-rank";
    std::filesystem::create_directories(artname_dir, ec);
    if (!write_all(artname_dir / "track.7zlaf", no_art.data(), no_art.size()) ||
        !write_all(artname_dir / "AlbumArtSmall.jpg", kBmp, sizeof(kBmp)) ||
        !write_all(artname_dir / "AlbumArt_{B5020207-474E-4720-337D-542A9C42F800}_Large.jpg", kJpeg, sizeof(kJpeg))) {
        return fail("could not write AlbumArt fixtures");
    }
    const auto ranked = zlaf::studio::inspect_audio_tags_and_art(zlaf::studio::path_to_u8(artname_dir / "track.7zlaf"));
    if (ranked.art_bytes.size() < 3 || ranked.art_bytes[0] != 0xFF || ranked.art_bytes[1] != 0xD8) {
        std::fprintf(stderr, "SELF-TEST FAILED: AlbumArt Large should win (source='%s')\n", ranked.art_source.c_str());
        return 1;
    }

    const auto zart_dir = tmp.path / "folder-7zart";
    std::filesystem::create_directories(zart_dir, ec);
    if (!write_all(zart_dir / "track.7zlaf", no_art.data(), no_art.size()) ||
        !write_all(zart_dir / "folder.7zart", kPlanar7zart, sizeof(kPlanar7zart))) {
        return fail("could not write folder.7zart");
    }
    const auto zart = zlaf::studio::inspect_audio_tags_and_art(zlaf::studio::path_to_u8(zart_dir / "track.7zlaf"));
    if (zart.art_source.find("folder.7zart") == std::string::npos || !pixels_visible(zart.art_bytes, "folder.7zart")) {
        std::fprintf(stderr, "SELF-TEST FAILED: folder.7zart source='%s'\n", zart.art_source.c_str());
        return 1;
    }

    const auto flac_dir = tmp.path / "flac-picture";
    std::filesystem::create_directories(flac_dir, ec);
    std::vector<uint8_t> picture;
    auto be32 = [&](uint32_t v) {
        picture.push_back(static_cast<uint8_t>(v >> 24));
        picture.push_back(static_cast<uint8_t>(v >> 16));
        picture.push_back(static_cast<uint8_t>(v >> 8));
        picture.push_back(static_cast<uint8_t>(v));
    };
    be32(3);
    be32(9);
    picture.insert(picture.end(), {'i','m','a','g','e','/','b','m','p'});
    be32(0);
    be32(1);
    be32(1);
    be32(24);
    be32(0);
    be32(static_cast<uint32_t>(sizeof(kBmp)));
    picture.insert(picture.end(), kBmp, kBmp + sizeof(kBmp));
    std::vector<uint8_t> flac = {'f','L','a','C', 0x00, 0x00, 0x00, 34};
    flac.insert(flac.end(), 34, 0);
    flac.push_back(static_cast<uint8_t>(0x80 | 6));
    flac.push_back(static_cast<uint8_t>((picture.size() >> 16) & 0xFF));
    flac.push_back(static_cast<uint8_t>((picture.size() >> 8) & 0xFF));
    flac.push_back(static_cast<uint8_t>(picture.size() & 0xFF));
    flac.insert(flac.end(), picture.begin(), picture.end());
    if (!write_all(flac_dir / "cover.flac", flac.data(), flac.size()) ||
        !write_all(flac_dir / "plain.7zlaf", no_art.data(), no_art.size())) {
        return fail("could not write FLAC picture fixture");
    }
    const auto from_flac = zlaf::studio::inspect_audio_tags_and_art(zlaf::studio::path_to_u8(flac_dir / "plain.7zlaf"));
    if (from_flac.art_source.find("Sibling") == std::string::npos || !pixels_visible(from_flac.art_bytes, "FLAC sibling picture")) {
        std::fprintf(stderr, "SELF-TEST FAILED: FLAC sibling source='%s'\n", from_flac.art_source.c_str());
        return 1;
    }
    return 0;
}

std::vector<zlaf::slint_ui::SettingToggle> settings_toggles_for(
    const zlaf::studio::SettingsStore &store,
    int category_index
);
void apply_tag_override(std::map<std::string, std::string> &tags, std::string_view key, const std::string &value);
std::string settings_toggle_store_key(std::string_view key);
void migrate_legacy_audio_settings(zlaf::studio::SettingsStore &store);
int self_test_all_toggles(zlaf::slint_ui::StudioShell &ui, const std::filesystem::path &tmp_root);
zlaf::slint_bridge::AppearanceSettings appearance_from_ui(const zlaf::slint_ui::StudioShell &ui);
void appearance_to_ui(zlaf::slint_ui::StudioShell &ui, const zlaf::slint_bridge::AppearanceSettings &a);
void sync_mini_player(
    zlaf::slint_ui::MiniPlayerWindow &mini,
    const zlaf::slint_ui::StudioShell &ui,
    bool include_artwork,
    bool include_spectrum = false
);

constexpr const char *audio_device_store_key() noexcept {
#ifdef _WIN32
    return "audio/windows_device";
#else
    return "audio/linux_device";
#endif
}

constexpr const char *audio_output_notice_text() noexcept {
#ifdef _WIN32
    return "Shared output honors the selected endpoint and allows Windows mixer conversion to the endpoint's format. "
           "It is not bit-perfect. Bit-perfect requires an explicit exclusive WASAPI endpoint at the source format; "
           "volume, EQ and fades are bypassed. No fallback to a different device is used.";
#else
    return "System Default (Shared) uses desktop PipeWire/PulseAudio; other selections use the named audio endpoint. "
           "Shared output is not bit-perfect. Bit-perfect requires explicit direct ALSA hw access at the source rate; "
           "volume, EQ, fades and resampling are bypassed. No shared or different-device fallback is used.";
#endif
}

std::string format_audio_endpoint_label(const zlaf::studio::AudioEndpointChoice &d) {
    std::string lbl = d.host_api.empty() ? d.name : (d.name + " (" + d.host_api + ")");
    if (d.supports_exclusive) {
        lbl += " [bit-perfect]";
    }
    return lbl;
}

int build_audio_output_list(
    const std::vector<zlaf::studio::AudioEndpointChoice> &devs,
    std::string_view saved_key,
    std::vector<std::string> &out_labels,
    std::vector<std::string> &out_keys
) {
    out_labels.clear();
    out_keys.clear();
    out_labels.emplace_back("System Default (Shared)");
    out_keys.emplace_back("");
    for (const auto &d : devs) {
        if (d.key.empty()) {
            continue;
        }
        out_keys.push_back(d.key);
        out_labels.push_back(format_audio_endpoint_label(d));
    }
    if (saved_key.empty()) {
        return 0;
    }
    for (size_t i = 0; i < out_keys.size(); ++i) {
        if (out_keys[i] == saved_key) {
            return static_cast<int>(i);
        }
    }
    out_keys.emplace_back(saved_key);
    out_labels.emplace_back("Unavailable: " + std::string(saved_key));
    return static_cast<int>(out_keys.size()) - 1;
}

std::string compute_routing_warning(
    const std::vector<zlaf::studio::AudioEndpointChoice> &inventory,
    std::string_view selected_key,
    bool exclusive
) {
    if (!exclusive) {
        return {};
    }
#ifndef _WIN32
    if (selected_key.empty() || !selected_key.starts_with("hw:")) {
        return "Bit-perfect Direct ALSA requires selecting an explicit hw:CARD=...,DEV=... device under Settings > Playback -> Audio output device.";
    }
#endif
    for (const auto &d : inventory) {
        if (d.key == selected_key && !d.supports_exclusive) {
            return "Selected endpoint does not support bit-perfect exclusive mode — choose a [bit-perfect] endpoint or uncheck Bit-perfect output.";
        }
    }
    return {};
}

struct OutputStatusState {
    std::vector<zlaf::studio::AudioEndpointChoice> inventory;
    std::vector<std::string> output_keys{"", };
    std::vector<std::string> output_labels{"System Default (Shared)"};
    std::string routing_warning;
    std::string verify_status_override;
    std::string last_stream_output_status;

    std::string resolve_output_status(const zlaf::studio::PlayerController &player) {
        const std::string live_status = player.last_output_status();
        if (live_status != last_stream_output_status) {
            last_stream_output_status = live_status;
            verify_status_override.clear();
        }
        if (!verify_status_override.empty()) {
            return verify_status_override;
        }
        if (!routing_warning.empty()) {
            return routing_warning;
        }
        return live_status;
    }
};

int self_test_beta7(zlaf::slint_ui::StudioShell &ui, const std::filesystem::path &dir) {
    auto fail = [](const char *msg) {
        std::fprintf(stderr, "SELF-TEST FAILED: %s\n", msg);
        return 1;
    };
    if (std::string_view(zlaf::studio::kStudioVersion).empty() ||
        std::string_view(zlaf_version_string()) != std::string_view(zlaf::studio::kStudioVersion)) {
        return fail("version identity mismatch between kStudioVersion and zlaf_version_string()");
    }

    const auto settings_path = dir / "beta7_settings.json";
    {
        zlaf::slint_bridge::ShellModel model(settings_path, false);
        zlaf::slint_bridge::AppearanceSettings a;
        a.transparent_window = true;
        a.window_opacity_percent = 10;
        a.glass_intensity_percent = 200;
        a.edge_refraction_percent = 33;
        a.aero_glass = false;
        a.album_art_background = false;
        a.background_blur_px = 19;
        model.set_appearance(a);
        model.set_diagnostics({true, true});
    }
    {
        zlaf::slint_bridge::ShellModel reloaded(settings_path, false);
        const auto a = reloaded.appearance();
        if (!a.transparent_window || a.window_opacity_percent != 40 || a.glass_intensity_percent != 95 ||
            a.edge_refraction_percent != 33 || a.aero_glass || a.album_art_background ||
            a.background_blur_px != 19 ||
            reloaded.store.get_bool("appearance/blurred_album_art_background", true)) {
            return fail("Appearance transparency/blur settings did not round-trip");
        }
        reloaded.set_appearance(zlaf::slint_bridge::AppearanceSettings{});
        zlaf::slint_bridge::ShellModel after_reset(settings_path, false);
        const auto def_a = after_reset.appearance();
        if (!def_a.album_art_background || def_a.background_blur_px != 8) {
            return fail("Reset-all did not restore album_art_background=true and background_blur_px=8");
        }
        const auto d = reloaded.diagnostics();
        if (!d.verbose || !d.auto_export || !reloaded.store.get_bool("placeholders/verbose_logging_var", false)) {
            return fail("Diagnostics verbose/auto-export settings did not round-trip");
        }
        const auto diag_rows = settings_toggles_for(reloaded.store, 6);
        const bool has_verbose = std::any_of(diag_rows.begin(), diag_rows.end(), [](const auto &row) {
            return std::string_view(row.key.data()) == "verbose_logging_var" && row.checked;
        });
        const auto cd_rows = settings_toggles_for(reloaded.store, 2);
        if (!has_verbose || cd_rows.empty() || std::string_view(cd_rows.front().key.data()) != "cd/auto_online_metadata" ||
            !cd_rows.front().checked) {
            return fail("Settings toggle model is missing Diagnostics/CD ripper rows or default-enabled auto CD lookup");
        }
    }

    {
        zlaf::studio::CdDiscToc toc11;
        toc11.device = "TESTCD11";
        toc11.musicbrainz_disc_id = "test11discid";
        zlaf::studio::OnlineMetadataCandidate meta11;
        meta11.source = "MusicBrainz DiscID";
        meta11.artist = "IRyS";
        meta11.year = "2026";
        for (int n = 1; n <= 11; ++n) {
            zlaf::studio::CdTrackEntry tr;
            tr.track_number = n;
            tr.start_lba = (n - 1) * 15000;
            tr.sectors = 15000;
            tr.duration_sec = 200.0 + n;
            toc11.tracks.push_back(tr);

            zlaf::studio::CdTrackEntry mtr = tr;
            mtr.title = "Resolved Track " + std::to_string(n);
            meta11.tracks.push_back(std::move(mtr));
        }
        toc11.audio_leadout_lba = 11 * 15000;
        zlaf::slint_bridge::publish_cd_rip_disc(ui, toc11);
        if (!ui.get_cd_rip_tracks() || ui.get_cd_rip_tracks()->row_count() != 11) {
            return fail("11-track CD rip table did not publish all 11 rows");
        }
        if (apply_cd_track_titles(ui, meta11.tracks) != 11) {
            return fail("11-track CD online titles did not apply to all 11 rows");
        }
        zlaf::studio::AudioQueue cd_q;
        cd_q.sync_cd_disc_tracks(toc11, nullptr, {}, false);
        const std::vector<uint8_t> fake_art{1, 2, 3, 4};
        cd_q.sync_cd_disc_tracks(toc11, &meta11, fake_art, true);
        if (cd_q.items.size() != 11 || cd_q.items[0].title != "Resolved Track 1" ||
            cd_q.items[10].title != "Resolved Track 11" || cd_q.items[0].artist != "IRyS" ||
            cd_q.items[0].art_bytes.size() != 4) {
            return fail("AudioQueue CD metadata/artwork sync failed for 11-track disc");
        }
        zlaf::slint_bridge::clear_cd_rip_disc(ui);
    }

    zlaf::studio::SessionDiagnosticsBuffer diag;
    diag.log_verbose("encoder", "dropped while verbose is off");
    diag.log("app", "started");
    diag.set_verbose(true);
    diag.log_verbose("encoder", "ratio=0.512 sha=abc");
    const std::string diag_text = diag.text();
    if (diag.size() != 2 || diag_text.find("[APP] started") == std::string::npos ||
        diag_text.find("[ENCODER] ratio=0.512") == std::string::npos || diag_text.front() != '[') {
        return fail("SessionDiagnosticsBuffer verbose gating / formatting");
    }
    std::string export_err;
    const auto export_path = dir / "ZLAF Logs" / "diag.log";
    if (!diag.export_to(export_path, export_err) || !std::filesystem::is_regular_file(export_path)) {
        return fail("SessionDiagnosticsBuffer export");
    }

    const auto filters = zlaf::slint_bridge::audio_open_filters();
    if (filters.empty() || filters.front().pattern.find("*.wav") == std::string::npos ||
        filters.front().pattern.find("*.WAV") == std::string::npos ||
        filters.front().pattern.find("*.7ZLAF") == std::string::npos) {
        return fail("audio picker filters must list lower- and upper-case extensions");
    }

    std::map<std::string, std::string> tags{{"TITLE", "Old"}};
    apply_tag_override(tags, "title", "New");
    apply_tag_override(tags, "artist", "  ");
    if (tags.size() != 1 || tags["TITLE"] != "New") {
        return fail("tag override should replace case-insensitively and skip blanks");
    }

    const std::string provenance = zlaf::studio::format_encoder_budget_notice(ZLAF_BACKEND_V6_STANDARD);
    if (provenance.find("Uses") == std::string::npos || provenance.size() < 80) {
        return fail("V6 encoder provenance notice is empty");
    }
    const std::string report = build_system_info_report("Glass: self-test");
    if (report.find("Window Glass: self-test") == std::string::npos) {
        return fail("system info report is missing the window glass line");
    }

    if (std::string_view(zlaf::slint_bridge::online_metadata_provider_id(2)) != "discogs") {
        return fail("provider index 2 should map to Discogs");
    }
    zlaf::studio::set_discogs_user_token("  ");
    if (zlaf::studio::discogs_token_configured()) {
        return fail("blank Discogs token should leave the provider disabled");
    }
    {
        zlaf::studio::CancellationToken cancel;
        bool threw = false;
        try {
            zlaf::studio::search_online_metadata("Artist Album", "album", "discogs", nullptr, cancel, {});
        } catch (const std::exception &ex) {
            threw = std::string_view(ex.what()).find("Discogs") != std::string_view::npos;
        }
        if (!threw) {
            return fail("Discogs search without a token should explain the missing token");
        }
    }
    zlaf::studio::set_discogs_user_token("self-test-token");
    const bool discogs_on = zlaf::studio::discogs_token_configured();
    zlaf::studio::set_discogs_user_token("");
    if (!discogs_on) {
        return fail("Discogs token was not stored");
    }
    zlaf::studio::OnlineMetadataCandidate discogs_hit;
    discogs_hit.source = "Discogs";
    discogs_hit.artist = "Artist";
    discogs_hit.album = "Album";
    discogs_hit.genre = "Electronic, Ambient";
    if (zlaf::slint_bridge::format_online_candidate_label(discogs_hit).find("Electronic, Ambient") == std::string::npos) {
        return fail("Discogs genre missing from the candidate label");
    }
    discogs_hit.release_id = "249504";
    if (zlaf::slint_bridge::discogs_release_url(discogs_hit) != "https://www.discogs.com/release/249504") {
        return fail("Discogs attribution link should point at the release page");
    }
    discogs_hit.release_id = "249504?x=1";
    zlaf::studio::OnlineMetadataCandidate mb_hit;
    mb_hit.source = "MusicBrainz";
    mb_hit.release_id = "249504";
    if (!zlaf::slint_bridge::discogs_release_url(discogs_hit).empty() ||
        !zlaf::slint_bridge::discogs_release_url(mb_hit).empty()) {
        return fail("Discogs attribution link must only use numeric Discogs release ids");
    }
    if (std::string(ui.get_about_license_text().data()).find("not affiliated with, sponsored or endorsed by Discogs") ==
        std::string::npos) {
        return fail("About licences must carry the Discogs non-affiliation notice");
    }

    ui.invoke_go_to_page(4);
    ui.invoke_open_manual_online_search();
    if (ui.get_manual_search_origin() != 4) {
        return fail("Manual online search did not record its origin page");
    }
    ui.set_manual_search_visible(false);
    ui.invoke_apply_glass(true, 0.5f, 0.7f, 0.9f, 0.6f);
    ui.invoke_apply_glass(false, 1.0f, 1.0f, 1.0f, 0.6f);
    return 0;
}

int self_test_0_0_6_1(zlaf::slint_ui::StudioShell &ui, const std::filesystem::path &dir) {
    auto fail = [](const char *msg) {
        std::fprintf(stderr, "SELF-TEST FAILED (0.0.6.1): %s\n", msg);
        return 1;
    };

    /* 1. Bit-perfect legacy migration, routing, DSP bypass, busy gating & fail-closed probe */
    if (settings_toggle_store_key("exclusive_var") != "audio/exclusive" ||
        settings_toggle_store_key("eq_on_var") != "audio/eq_enabled" ||
        settings_toggle_store_key("cd_use_c2_var") != "cd/use_c2") {
        return fail("settings_toggle_store_key mapping mismatch");
    }
    {
        const auto mig_a = dir / "v0_0_6_1_mig_a.json";
        {
            zlaf::studio::SettingsStore s(mig_a, false);
            s.set_bool("placeholders/exclusive_var", true);
            s.set_bool("placeholders/eq_on_var", false);
            s.save();
            migrate_legacy_audio_settings(s);
            if (!s.get_bool("audio/exclusive", false) || s.get_bool("audio/eq_enabled", true) ||
                s.contains("placeholders/exclusive_var") || s.contains("placeholders/eq_on_var")) {
                return fail("legacy audio settings migration failed");
            }
        }
        {
            zlaf::studio::SettingsStore reloaded(mig_a, false);
            if (!reloaded.get_bool("audio/exclusive", false) || reloaded.get_bool("audio/eq_enabled", true)) {
                return fail("migrated audio settings did not persist to disk");
            }
        }
        const auto mig_b = dir / "v0_0_6_1_mig_b.json";
        {
            zlaf::studio::SettingsStore s(mig_b, false);
            s.set_bool("audio/exclusive", false);
            s.set_bool("audio/eq_enabled", true);
            s.set_bool("placeholders/exclusive_var", true);
            s.set_bool("placeholders/eq_on_var", false);
            s.save();
            migrate_legacy_audio_settings(s);
            if (s.get_bool("audio/exclusive", true) || !s.get_bool("audio/eq_enabled", false)) {
                return fail("migration overwrote pre-existing audio/exclusive or audio/eq_enabled");
            }
        }
    }
    {
        zlaf::studio::InlineUiDispatcher disp;
        zlaf::studio::AudioQueue q;
        zlaf::studio::PlayerController p(&q, &disp);

        p.set_output_routing("hw:CARD=Test,DEV=0", "Test DAC (ALSA) [bit-perfect]", true);
        if (!p.exclusive_enabled() || p.selected_device_key() != "hw:CARD=Test,DEV=0" ||
            p.last_output_status().find("Configured exclusive bit-perfect ->") == std::string::npos) {
            return fail("PlayerController::set_output_routing exclusive state mismatch");
        }
        ui.set_dsp_bypassed(p.exclusive_enabled());
        if (!ui.get_dsp_bypassed()) {
            return fail("ui->dsp_bypassed did not reflect exclusive_enabled()");
        }

        OutputStatusState out_state;
        out_state.last_stream_output_status = p.last_output_status();
        out_state.verify_status_override = "Verified bit-perfect test readout";
        if (out_state.resolve_output_status(p) != "Verified bit-perfect test readout") {
            return fail("verify_status_override was not preserved across unchanged stream status");
        }

        p.set_output_routing("", "System Default (Shared)", false);
        if (p.exclusive_enabled() || p.last_output_status().rfind("Shared:", 0) != 0) {
            return fail("switching back to shared output did not update PlayerController status");
        }
        if (out_state.resolve_output_status(p) != p.last_output_status()) {
            return fail("verify_status_override was not superseded when output status changed");
        }
        out_state.routing_warning = "Routing warning preserved";
        if (out_state.resolve_output_status(p) != "Routing warning preserved") {
            return fail("routing_warning was not preserved when verify_status_override was empty");
        }
        ui.set_dsp_bypassed(p.exclusive_enabled());
        if (ui.get_dsp_bypassed()) {
            return fail("ui->dsp_bypassed did not clear in shared mode");
        }

        std::array<int, 10> gains{2, 0, 0, -3, 0, 0, 0, 0, 0, 4};
        p.set_equalizer(false, gains);
        if (p.eq_enabled() || p.eq_gains_db()[0] != 2 || p.eq_gains_db()[3] != -3) {
            return fail("PlayerController::set_equalizer(false, ...) mismatch");
        }
        gains[1] = 5;
        p.set_equalizer(false, gains);
        if (p.eq_enabled() || p.eq_gains_db()[1] != 5) {
            return fail("EQ band update while disabled re-enabled EQ");
        }
        p.set_cd_playback_options(true, true);
        if (!p.cd_use_c2() || !p.cd_dsp_bypass()) {
            return fail("PlayerController::set_cd_playback_options round-trip mismatch");
        }

        std::atomic<bool> hold{true};
        std::atomic<bool> entered{false};
        p.run_job(
            "VerifyBitPerfect",
            [&](zlaf::studio::CancellationToken &cancel, const std::function<void(const std::string &)> &, std::string &) {
                entered.store(true);
                while (hold.load() && !cancel.is_cancelled()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            }
        );
        for (int i = 0; i < 100 && !entered.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        ui.set_audio_output_busy(p.has_job("OutputDevices") || p.has_job("VerifyBitPerfect"));
        if (!ui.get_audio_output_busy()) {
            hold.store(false);
            return fail("audio-output-busy was not true while VerifyBitPerfect was active");
        }
        hold.store(false);
        p.shutdown();
        ui.set_audio_output_busy(p.has_job("OutputDevices") || p.has_job("VerifyBitPerfect"));
        if (ui.get_audio_output_busy()) {
            return fail("audio-output-busy did not clear after VerifyBitPerfect shutdown");
        }

        char detail[256]{};
        uint16_t cb = 0, vb = 0;
        if (zlaf_check_bitperfect_format(nullptr, 0, 2, 2, &cb, &vb, detail, sizeof(detail)) == ZLAF_OK ||
            zlaf_check_bitperfect_format("nonexistent-hw-id-999", 44100, 2, 2, &cb, &vb, detail, sizeof(detail)) == ZLAF_OK) {
            return fail("zlaf_check_bitperfect_format did not fail closed on invalid/nonexistent target");
        }
    }

    /* 2. Appearance persistence, Full Screen 0/8/24px blur & foreground cover preservation */
    {
        const auto app_path = dir / "v0_0_6_1_appearance.json";
        {
            zlaf::slint_bridge::ShellModel m(app_path, false);
            const auto def_a = m.appearance();
            if (!def_a.visualizer_art_colors || def_a.overlay_visualizer || def_a.mini_auto_hide_controls) {
                return fail("0.0.6.1 AppearanceSettings defaults mismatch");
            }
            auto a = def_a;
            a.visualizer_art_colors = false;
            a.overlay_visualizer = true;
            a.mini_auto_hide_controls = true;
            m.set_appearance(a);
            appearance_to_ui(ui, a);
            const auto round = appearance_from_ui(ui);
            if (round.visualizer_art_colors || !round.overlay_visualizer || !round.mini_auto_hide_controls) {
                return fail("0.0.6.1 appearance UI round-trip failed");
            }
        }
        {
            zlaf::slint_bridge::ShellModel m2(app_path, false);
            const auto reloaded = m2.appearance();
            if (reloaded.visualizer_art_colors || !reloaded.overlay_visualizer || !reloaded.mini_auto_hide_controls) {
                return fail("0.0.6.1 appearance settings did not persist");
            }
            m2.set_appearance(zlaf::slint_bridge::AppearanceSettings{});
            appearance_to_ui(ui, m2.appearance());
            if (!ui.get_visualizer_art_colors() || ui.get_overlay_visualizer_enabled() ||
                ui.get_mini_auto_hide_controls()) {
                return fail("0.0.6.1 appearance reset-all failed");
            }
        }

        zlaf::studio::RgbaImageBuffer amber;
        amber.width = 800;
        amber.height = 600;
        amber.stride = amber.width * 4u;
        amber.pixels.resize(static_cast<size_t>(amber.stride) * amber.height);
        for (uint32_t y = 0; y < amber.height; ++y) {
            uint8_t *row = amber.pixels.data() + static_cast<size_t>(y) * amber.stride;
            for (uint32_t x = 0; x < amber.width; ++x) {
                row[x * 4u + 0] = 225;
                row[x * 4u + 1] = 140;
                row[x * 4u + 2] = 36;
                row[x * 4u + 3] = 255;
            }
        }
        const ArtTint amber_tint = sample_art_tint(amber);
        paint_art_tint(ui, amber_tint, true);
        NowPlayingArtwork art;
        art.tint = amber_tint;
        art.art_rgba = amber;
        ui.set_now_playing_has_track_art(true);
        ui.set_album_art_background(true);
        for (int bpx : {8, 0, 24}) {
            ui.set_glass_blur(bpx);
            art.refresh_main_backdrop(ui, true, bpx, bpx == 8);
            if (!ui.get_main_has_art_backdrop() || !ui.get_now_playing_has_ambient() ||
                ui.get_main_art_backdrop().size().width != 512 ||
                ui.get_main_art_backdrop().size().height != 384 ||
                ui.get_now_playing_ambient().size().width != 512 ||
                ui.get_now_playing_ambient().size().height != 384) {
                return fail("shared 512x384 backdrop/ambient blur failed across 0/8/24 px");
            }
        }
        ui.set_album_art_background(false);
        art.refresh_main_backdrop(ui, false, 24);
        if (ui.get_main_has_art_backdrop() || ui.get_now_playing_has_ambient() ||
            ui.get_art_backdrop_visible() || !ui.get_now_playing_has_track_art() ||
            !ui.get_dynamic_palette_on()) {
            return fail("album_art_background=false must preserve now_playing_has_track_art and dynamic_palette_on");
        }
        zlaf::studio::RgbaImageBuffer portrait;
        portrait.width = 600;
        portrait.height = 800;
        portrait.stride = portrait.width * 4u;
        portrait.pixels.resize(static_cast<size_t>(portrait.stride) * portrait.height);
        for (size_t i = 0; i + 3 < portrait.pixels.size(); i += 4) {
            portrait.pixels[i + 0] = 32;
            portrait.pixels[i + 1] = 180;
            portrait.pixels[i + 2] = 224;
            portrait.pixels[i + 3] = 255;
        }
        ui.set_album_art_background(true);
        art.art_rgba = std::move(portrait);
        art.backdrop_blur_px = -1;
        art.refresh_main_backdrop(ui, true, 8, true);
        if (ui.get_main_art_backdrop().size().width != 384 || ui.get_main_art_backdrop().size().height != 512 ||
            ui.get_now_playing_ambient().size().width != 384 || ui.get_now_playing_ambient().size().height != 512) {
            return fail("forced track-change invalidation did not resize both backdrops to 384x512");
        }
        ui.set_now_playing_has_track_art(false);
        ui.set_main_has_art_backdrop(false);
        ui.set_now_playing_has_ambient(false);
        ui.invoke_sync_art_backdrop_visible();
        ui.invoke_apply_color_theme(slint::SharedString("dark"));
    }

    /* 3. Visualizer dual-hue art palette vs classic palette */
    {
        zlaf::studio::RgbaImageBuffer two_tone;
        two_tone.width = 64;
        two_tone.height = 64;
        two_tone.stride = two_tone.width * 4u;
        two_tone.pixels.resize(static_cast<size_t>(two_tone.stride) * two_tone.height);
        for (uint32_t y = 0; y < two_tone.height; ++y) {
            const bool primary = y < 44;
            uint8_t *row = two_tone.pixels.data() + static_cast<size_t>(y) * two_tone.stride;
            for (uint32_t x = 0; x < two_tone.width; ++x) {
                row[x * 4u + 0] = primary ? 24 : 242;
                row[x * 4u + 1] = primary ? 112 : 92;
                row[x * 4u + 2] = primary ? 235 : 34;
                row[x * 4u + 3] = 255;
            }
        }
        const ArtTint two = sample_art_tint(two_tone);
        const float hue_delta = std::min(
            std::fabs(two.hue - two.secondary_hue),
            1.0f - std::fabs(two.hue - two.secondary_hue)
        );
        if (!two.valid || !two.has_secondary || hue_delta < 0.10f) {
            return fail("two-tone cover did not yield distinct primary and secondary hues");
        }
        apply_visualizer_palette(ui, nullptr, two, true);
        if (ui.get_viz_bar_top().as_argb_encoded() == 0xFF91BDE0u ||
            ui.get_viz_rms_r_color().as_argb_encoded() == 0xFF6EA0C8u ||
            ui.get_viz_rms_l_color().as_argb_encoded() == ui.get_viz_rms_r_color().as_argb_encoded()) {
            return fail("art-coloured visualizer palette matched classic or collapsed secondary hue");
        }
        apply_visualizer_palette(ui, nullptr, two, false);
        if (ui.get_viz_bar_top().as_argb_encoded() != 0xFF91BDE0u ||
            ui.get_viz_rms_l_color().as_argb_encoded() != 0xFF6EC8A0u ||
            ui.get_viz_rms_r_color().as_argb_encoded() != 0xFF6EA0C8u) {
            return fail("classic visualizer palette fallback mismatch");
        }
    }

    /* 4. Mini Player auto-hide, compact visualizer & dynamic vignette growth */
    {
        auto mini = zlaf::slint_ui::MiniPlayerWindow::create();
        mini->set_auto_hide_controls(false);
        if (!mini->get_controls_visible()) {
            return fail("Mini Player controls should be visible when auto-hide is false");
        }
        mini->set_auto_hide_controls(true);
        if (mini->get_controls_visible()) {
            return fail("Mini Player controls should hide when auto-hide is true and pointer is outside");
        }
        mini->set_touch_reveal_active(true);
        if (!mini->get_controls_visible()) {
            return fail("Mini Player touch-reveal-active should reveal controls");
        }
        mini->set_touch_reveal_active(false);
        mini->set_auto_hide_controls(false);

        mini->set_show_visualizer(true);
        std::vector<int> bands{10, 20, 30, 40, 50, 60, 70, 80, 70, 60, 50, 40, 30, 20, 10};
        mini->set_spectrum_bands(std::make_shared<slint::VectorModel<int>>(std::move(bands)));
        if (!mini->get_show_visualizer() || !mini->get_spectrum_bands() ||
            mini->get_spectrum_bands()->row_count() != 15) {
            return fail("Mini Player compact visualizer state/bands mismatch");
        }

        mini->set_now_playing_title(slint::SharedString("Short"));
        mini->set_now_playing_artist(slint::SharedString(""));
        const float h_short = mini->get_dynamic_vignette_height();
        mini->set_now_playing_title(slint::SharedString(
            "Very Long Symphony Movement Title That Wraps Across Multiple Lines In Mini Player"
        ));
        mini->set_now_playing_artist(slint::SharedString("Long Ensemble Artist Name"));
        const float h_long = mini->get_dynamic_vignette_height();
        const float max_vignette = mini->get_portrait_height() * 0.64f + 0.5f;
        if (h_short < 89.5f || h_long <= 90.0f || h_long <= h_short + 5.0f || h_long > max_vignette) {
            std::fprintf(stderr, "SELF-TEST FAILED (0.0.6.1): vignette h_short=%.1f h_long=%.1f max=%.1f\n",
                         h_short, h_long, max_vignette);
            return 1;
        }
    }

    return 0;
}

std::string ss(const slint::SharedString &value);
std::shared_ptr<slint::VectorModel<slint::SharedString>> string_model(const std::vector<std::string> &rows);
void copy_tag_field(char *dst, size_t cap, const std::string &value);

int replaygain_mode_to_index(std::string_view mode) noexcept {
    if (zlaf::studio::ascii_iequals(mode, "auto")) return 1;
    if (zlaf::studio::ascii_iequals(mode, "track")) return 2;
    if (zlaf::studio::ascii_iequals(mode, "album")) return 3;
    return 0;
}

const char *replaygain_index_to_mode(int index) noexcept {
    switch (index) {
    case 1: return "auto";
    case 2: return "track";
    case 3: return "album";
    default: return "off";
    }
}

const char *replaygain_label_to_mode(std::string_view label, int fallback_index) noexcept {
    const std::string trimmed = zlaf::studio::trim_ascii(label);
    if (zlaf::studio::ascii_istarts_with(trimmed, "Auto") || zlaf::studio::ascii_iequals(trimmed, "auto")) {
        return "auto";
    }
    if (zlaf::studio::ascii_iequals(trimmed, "Track")) return "track";
    if (zlaf::studio::ascii_iequals(trimmed, "Album")) return "album";
    if (zlaf::studio::ascii_iequals(trimmed, "Off")) return "off";
    return replaygain_index_to_mode(fallback_index);
}

std::string format_rg_db(double db) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%+.2f dB", db);
    return buf;
}

// Self-contained RFC 2083 RGB PNG generator (stored deflate blocks + Adler-32 + IEEE CRC-32)
// for deterministic self-tests and rich cobalt/amber dual-hue screenshot fixtures.
std::vector<uint8_t> make_studio_demo_png(uint32_t width, uint32_t height, bool warm_variant) {
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(height) * (1u + static_cast<size_t>(width) * 3u));
    const double cx = static_cast<double>(width) * 0.5;
    const double cy = static_cast<double>(height) * 0.5;
    const double max_r = std::max(1.0, std::min(cx, cy));
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0x00); // PNG filter type 0 (None)
        const double ny = static_cast<double>(y) / std::max(1u, height - 1u);
        for (uint32_t x = 0; x < width; ++x) {
            const double nx = static_cast<double>(x) / std::max(1u, width - 1u);
            const double dx = (static_cast<double>(x) - cx) / max_r;
            const double dy = (static_cast<double>(y) - cy) / max_r;
            const double dist = std::sqrt(dx * dx + dy * dy);
            const double ring = 0.5 + 0.5 * std::sin(dist * 18.0);
            uint8_t r = 0;
            uint8_t g = 0;
            uint8_t b = 0;
            if (!warm_variant) {
                const bool amber_band = (dist > 0.28 && dist < 0.56) || (ny > 0.72 && nx > 0.35);
                if (amber_band) {
                    r = static_cast<uint8_t>(std::clamp(198.0 + 48.0 * ring, 0.0, 255.0));
                    g = static_cast<uint8_t>(std::clamp(118.0 + 44.0 * (1.0 - ny), 0.0, 255.0));
                    b = static_cast<uint8_t>(std::clamp(32.0 + 30.0 * nx, 0.0, 255.0));
                } else {
                    r = static_cast<uint8_t>(std::clamp(18.0 + 36.0 * nx + 18.0 * ring, 0.0, 255.0));
                    g = static_cast<uint8_t>(std::clamp(78.0 + 88.0 * (1.0 - dist * 0.55) + 22.0 * ring, 0.0, 255.0));
                    b = static_cast<uint8_t>(std::clamp(168.0 + 74.0 * (1.0 - ny * 0.5) + 12.0 * ring, 0.0, 255.0));
                }
            } else {
                const bool teal_core = dist < 0.36;
                if (teal_core) {
                    r = static_cast<uint8_t>(std::clamp(26.0 + 30.0 * ring, 0.0, 255.0));
                    g = static_cast<uint8_t>(std::clamp(164.0 + 56.0 * ring, 0.0, 255.0));
                    b = static_cast<uint8_t>(std::clamp(188.0 + 48.0 * (1.0 - dist), 0.0, 255.0));
                } else {
                    r = static_cast<uint8_t>(std::clamp(210.0 + 38.0 * (1.0 - ny), 0.0, 255.0));
                    g = static_cast<uint8_t>(std::clamp(88.0 + 62.0 * nx, 0.0, 255.0));
                    b = static_cast<uint8_t>(std::clamp(46.0 + 34.0 * ring, 0.0, 255.0));
                }
            }
            raw.push_back(r);
            raw.push_back(g);
            raw.push_back(b);
        }
    }

    std::vector<uint8_t> zstream;
    zstream.reserve(raw.size() + (raw.size() / 65535u + 2u) * 5u + 6u);
    zstream.push_back(0x78);
    zstream.push_back(0x01);
    size_t offset = 0;
    while (offset < raw.size()) {
        const size_t chunk = std::min<size_t>(65535u, raw.size() - offset);
        const bool final_blk = (offset + chunk >= raw.size());
        zstream.push_back(final_blk ? 0x01u : 0x00u);
        const uint16_t len16 = static_cast<uint16_t>(chunk);
        const uint16_t nlen16 = static_cast<uint16_t>(~len16);
        zstream.push_back(static_cast<uint8_t>(len16 & 0xFFu));
        zstream.push_back(static_cast<uint8_t>((len16 >> 8) & 0xFFu));
        zstream.push_back(static_cast<uint8_t>(nlen16 & 0xFFu));
        zstream.push_back(static_cast<uint8_t>((nlen16 >> 8) & 0xFFu));
        zstream.insert(zstream.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                       raw.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
        offset += chunk;
    }
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    for (uint8_t byte : raw) {
        s1 = (s1 + byte) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    const uint32_t adler = (s2 << 16) | s1;
    zstream.push_back(static_cast<uint8_t>((adler >> 24) & 0xFFu));
    zstream.push_back(static_cast<uint8_t>((adler >> 16) & 0xFFu));
    zstream.push_back(static_cast<uint8_t>((adler >> 8) & 0xFFu));
    zstream.push_back(static_cast<uint8_t>(adler & 0xFFu));

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto put_be32 = [&](std::vector<uint8_t> &dst, uint32_t v) {
        dst.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
        dst.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        dst.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        dst.push_back(static_cast<uint8_t>(v & 0xFFu));
    };
    auto append_chunk = [&](const char type[4], const uint8_t *payload, size_t len) {
        put_be32(png, static_cast<uint32_t>(len));
        const size_t type_pos = png.size();
        png.push_back(static_cast<uint8_t>(type[0]));
        png.push_back(static_cast<uint8_t>(type[1]));
        png.push_back(static_cast<uint8_t>(type[2]));
        png.push_back(static_cast<uint8_t>(type[3]));
        if (len > 0 && payload != nullptr) {
            png.insert(png.end(), payload, payload + len);
        }
        const uint32_t crc = zlaf_crc32_ieee(png.data() + type_pos, 4u + len);
        put_be32(png, crc);
    };

    std::vector<uint8_t> ihdr;
    put_be32(ihdr, width);
    put_be32(ihdr, height);
    ihdr.push_back(8); // bit depth
    ihdr.push_back(2); // RGB truecolor
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    append_chunk("IHDR", ihdr.data(), ihdr.size());
    append_chunk("IDAT", zstream.data(), zstream.size());
    append_chunk("IEND", nullptr, 0);
    return png;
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
        for (int i = 0; i < 4; ++i) out.put(static_cast<char>((v >> (8 * i)) & 0xFFu));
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

    constexpr double kTwoPi = 6.28318530717958647692;
    std::vector<int16_t> pcm(static_cast<size_t>(frames) * 2u);
    for (uint32_t f = 0; f < frames; ++f) {
        const double t = static_cast<double>(f) / static_cast<double>(sample_rate);
        const double l = 0.22 * std::sin(kTwoPi * base_freq_hz * t) +
                         0.09 * std::sin(kTwoPi * (base_freq_hz * 1.5) * t) +
                         0.04 * std::sin(kTwoPi * (base_freq_hz * 2.5) * t);
        const double r = 0.20 * std::sin(kTwoPi * (base_freq_hz * 1.25) * t) +
                         0.10 * std::sin(kTwoPi * (base_freq_hz * 2.0) * t) +
                         0.04 * std::cos(kTwoPi * (base_freq_hz * 3.0) * t);
        pcm[static_cast<size_t>(f) * 2u + 0] =
            static_cast<int16_t>(std::clamp(l * 32767.0, -32000.0, 32000.0));
        pcm[static_cast<size_t>(f) * 2u + 1] =
            static_cast<int16_t>(std::clamp(r * 32767.0, -32000.0, 32000.0));
    }
    out.write(reinterpret_cast<const char *>(pcm.data()), static_cast<std::streamsize>(data_bytes));
    return static_cast<bool>(out);
}

struct DemoV6AlbumFixture {
    std::filesystem::path album_path;
    std::filesystem::path single_path;
    std::filesystem::path unpacked_dir;
    std::vector<uint8_t> front_cover_png;
    std::vector<uint8_t> custom_track_png;
};

bool build_demo_v6_album_fixture(
    const std::filesystem::path &base_dir,
    DemoV6AlbumFixture &out,
    bool rich_screenshot_mode,
    std::string &err_out
) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path src_dir = base_dir / "v6_demo_src";
    out.unpacked_dir = base_dir / "Lossless_Horizons_Tracks";
    fs::create_directories(src_dir, ec);
    fs::create_directories(out.unpacked_dir, ec);
    if (ec) {
        err_out = "Could not create v6 fixture directories";
        return false;
    }

    const uint32_t art_dim = rich_screenshot_mode ? 180u : 40u;
    out.front_cover_png = make_studio_demo_png(art_dim, art_dim, false);
    out.custom_track_png = make_studio_demo_png(art_dim, art_dim, true);

    struct DemoTrackSpec {
        const char *title;
        const char *artist;
        const char *isrc;
        uint32_t seconds;
        double freq_hz;
    };
    static constexpr std::array<DemoTrackSpec, 6> kFullSpecs = {{
        {"Overture in Cobalt Glass", "7ZLAF Studio Ensemble", "USZLF2600001", 4, 220.0},
        {"Signal Over the Horizon", "7ZLAF Studio Ensemble", "USZLF2600002", 5, 277.18},
        {"Prism Contiguity", "7ZLAF Studio Ensemble feat. Aurora", "USZLF2600003", 5, 329.63},
        {"Nocturne for Gapless Streams", "7ZLAF Studio Ensemble", "USZLF2600004", 4, 392.00},
        {"True-Peak Horizon (-0.3 dBFS)", "7ZLAF Studio Ensemble", "USZLF2600005", 5, 440.00},
        {"Lead-Out Verification", "7ZLAF Studio Ensemble", "USZLF2600006", 4, 523.25},
    }};
    const size_t track_count = rich_screenshot_mode ? 6u : 4u;

    std::vector<std::string> wav_paths;
    std::vector<const char *> wav_ptrs;
    std::vector<zlaf_album_track_info_t> overrides(track_count);
    wav_paths.reserve(track_count);
    for (size_t i = 0; i < track_count; ++i) {
        const auto &sp = kFullSpecs[i];
        const fs::path wp = src_dir / ("track_" + std::to_string(i + 1) + ".wav");
        const uint32_t frames = rich_screenshot_mode ? (44100u * sp.seconds) : (44100u / 2u);
        if (!write_synthetic_stereo_wav(wp, 44100u, frames, sp.freq_hz)) {
            err_out = "Failed writing synthetic stereo WAV";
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
    for (const auto &p : wav_paths) wav_ptrs.push_back(p.c_str());

    zlaf_album_metadata_t am{};
    copy_tag_field(am.album, sizeof(am.album), "Lossless Horizons (v6 Gapless Edition)");
    copy_tag_field(am.album_artist, sizeof(am.album_artist), "7ZLAF Studio Ensemble");
    copy_tag_field(am.release_date, sizeof(am.release_date), "2026-12-22");
    copy_tag_field(am.genre, sizeof(am.genre), "Ambient Chamber / Electronic");
    am.has_disc_number = 1;
    am.disc_number = 1;
    am.has_disc_total = 1;
    am.disc_total = 1;

    out.album_path = base_dir / "Lossless_Horizons_Album.7zlaf";
    const std::string album_u8 = zlaf::studio::path_to_u8(out.album_path);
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
    if (zlaf_album_pack_files(
            wav_ptrs.data(),
            wav_ptrs.size(),
            album_u8.c_str(),
            &am,
            overrides.data(),
            &pack_opts,
            cerr,
            sizeof(cerr)
        ) != ZLAF_OK) {
        err_out = cerr[0] ? std::string(cerr) : "zlaf_album_pack_files failed";
        return false;
    }

    // Attach front_cover + custom override cover on track 3 via Tier 1 tail edits
    {
        zlaf_album_edit_options_t ed{};
        ed.track_index = -1;
        ed.new_art_id = "front_cover";
        ed.new_art_role = "front_cover";
        ed.new_art_bytes = out.front_cover_png.data();
        ed.new_art_len = out.front_cover_png.size();
        if (zlaf_album_edit_inplace(album_u8.c_str(), &ed, cerr, sizeof(cerr)) != ZLAF_OK) {
            err_out = cerr[0] ? std::string(cerr) : "zlaf_album_edit_inplace front_cover failed";
            return false;
        }
    }
    if (track_count >= 3) {
        zlaf_album_edit_options_t ed{};
        ed.track_index = -1;
        ed.new_art_id = "track_03_custom";
        ed.new_art_role = "track_cover";
        ed.new_art_bytes = out.custom_track_png.data();
        ed.new_art_len = out.custom_track_png.size();
        if (zlaf_album_edit_inplace(album_u8.c_str(), &ed, cerr, sizeof(cerr)) != ZLAF_OK) {
            err_out = cerr[0] ? std::string(cerr) : "zlaf_album_edit_inplace track_03_custom failed";
            return false;
        }

        zlaf_album_probe_t probe{};
        if (zlaf_album_probe_file(album_u8.c_str(), &probe, cerr, sizeof(cerr)) == ZLAF_OK &&
            probe.manifest_json != nullptr) {
            zlaf::studio::JsonValue doc;
            if (zlaf::studio::parse_json(std::string_view(probe.manifest_json, probe.manifest_json_len), doc) &&
                doc.is_object()) {
                auto root_obj = doc.as_object();
                if (auto it = root_obj.find("tracks"); it != root_obj.end() && it->second.is_array()) {
                    auto arr = it->second.as_array();
                    if (!arr.empty()) {
                        for (size_t ti = 0; ti < arr.size(); ++ti) {
                            if (!arr[ti].is_object()) continue;
                            auto tobj = arr[ti].as_object();
                            tobj["art_id"] = std::string(ti == 2 ? "track_03_custom" : "front_cover");
                            arr[ti] = zlaf::studio::JsonValue(std::move(tobj));
                        }
                        root_obj["tracks"] = zlaf::studio::JsonValue(std::move(arr));
                        const std::string patched =
                            zlaf::studio::serialize_json(zlaf::studio::JsonValue(std::move(root_obj)), false);
                        zlaf_album_edit_options_t patch_opts{};
                        patch_opts.track_index = -1;
                        patch_opts.manifest_json_patch = patched.c_str();
                        zlaf_album_edit_inplace(album_u8.c_str(), &patch_opts, cerr, sizeof(cerr));
                    }
                }
            }
        }
        zlaf_album_free_probe(&probe);
    }

    // Build a standalone single-track 7ZLAF file
    out.single_path = base_dir / "Cobalt_Prelude_Single.7zlaf";
    const char *single_in = wav_ptrs[0];
    zlaf_album_track_info_t single_tr{};
    single_tr.index = 1;
    copy_tag_field(single_tr.title, sizeof(single_tr.title), "Cobalt Prelude (Standalone Single)");
    copy_tag_field(single_tr.artist, sizeof(single_tr.artist), "TenPanda Ensemble");
    zlaf_album_metadata_t single_am{};
    copy_tag_field(single_am.album, sizeof(single_am.album), "Cobalt Singles");
    copy_tag_field(single_am.album_artist, sizeof(single_am.album_artist), "TenPanda Ensemble");
    if (zlaf_album_pack_files(
            &single_in,
            1,
            zlaf::studio::path_to_u8(out.single_path).c_str(),
            &single_am,
            &single_tr,
            &pack_opts,
            cerr,
            sizeof(cerr)
        ) != ZLAF_OK) {
        err_out = cerr[0] ? std::string(cerr) : "Failed packing standalone single";
        return false;
    }

    // Unpack album into standalone v6 track files (each carrying embedded artwork for fast-merge dedup preview)
    zlaf_album_unpack_options_t unpack_opts{};
    unpack_opts.overwrite = 1;
    unpack_opts.verify_crc = 1;
    uint32_t written = 0;
    if (zlaf_album_unpack_fast(
            album_u8.c_str(),
            zlaf::studio::path_to_u8(out.unpacked_dir).c_str(),
            &unpack_opts,
            &written,
            cerr,
            sizeof(cerr)
        ) != ZLAF_OK || written != track_count) {
        err_out = cerr[0] ? std::string(cerr) : "zlaf_album_unpack_fast fixture step failed";
        return false;
    }

    return true;
}

struct AlbumToolsInspection {
    bool valid = false;
    bool is_cue = false;
    bool fast_v6_merge = false;
    std::vector<std::string> input_files;
    std::string suggested_output;
    std::string suggested_album;
    std::string suggested_artist;
    std::string suggested_year;
    std::string suggested_genre;
    std::string headline;
    std::string savings_line;
    std::vector<std::string> track_rows;
    uint64_t saved_art_bytes = 0;
};

AlbumToolsInspection inspect_album_tools_pack(
    std::string_view raw_input,
    bool recursive = false,
    bool use_v7 = false
) {
    namespace fs = std::filesystem;
    AlbumToolsInspection out;
    const std::string trimmed = zlaf::studio::trim_ascii(raw_input);
    if (trimmed.empty()) {
        out.headline = "Select an input folder of tracks or a Red Book .CUE sheet to inspect.";
        return out;
    }
    std::error_code ec;
    const fs::path p = zlaf::studio::u8_to_path(trimmed);
    if (fs::is_regular_file(p, ec) && zlaf::studio::ascii_iends_with(trimmed, ".cue")) {
        zlaf_cue_sheet_t sheet{};
        char cerr[512]{};
        if (zlaf_cue_parse_file(trimmed.c_str(), 1, &sheet, cerr, sizeof(cerr)) != ZLAF_OK) {
            out.headline = std::string("CUE parse error: ") + (cerr[0] ? cerr : "invalid CUE sheet");
            return out;
        }
        out.valid = (sheet.track_count > 0);
        out.is_cue = true;
        out.fast_v6_merge = false;
        out.input_files.push_back(trimmed);
        out.suggested_album = sheet.album;
        out.suggested_artist = sheet.performer;
        out.suggested_year = sheet.date;
        out.suggested_genre = sheet.genre;
        const std::string stem = out.suggested_album.empty()
            ? zlaf::studio::path_to_u8(p.stem())
            : out.suggested_album;
        out.suggested_output = zlaf::studio::path_to_u8(p.parent_path() / (zlaf::studio::path_to_u8(p.stem()) + "_Album.7ZLAF"));
        out.headline = std::string("Red Book CUE sheet: ") + std::to_string(sheet.track_count) + " virtual tracks (" +
                       std::to_string(sheet.sample_rate) + " Hz / " + std::to_string(sheet.bit_depth) + "-bit, " +
                       std::to_string(sheet.channels) + " ch) referencing " + std::string(sheet.audio_file_utf8) +
                       (use_v7 ? " — will encode & pack as 7ZLAF v7." : ".");
        for (uint32_t i = 0; i < sheet.track_count; ++i) {
            const auto &tr = sheet.tracks[i];
            const double dur = (sheet.sample_rate > 0 && tr.end_sample > tr.start_sample)
                ? static_cast<double>(tr.end_sample - tr.start_sample) / static_cast<double>(sheet.sample_rate)
                : 0.0;
            char line[640];
            std::snprintf(
                line,
                sizeof(line),
                "%02u  %-34s  %-22s  [%s]",
                tr.index,
                tr.title[0] ? tr.title : "Untitled",
                tr.artist[0] ? tr.artist : (sheet.performer[0] ? sheet.performer : "-"),
                format_mm_ss_padded(dur).c_str()
            );
            out.track_rows.emplace_back(line);
        }
        zlaf_album_free_cue(&sheet);
        return out;
    }

    fs::path dir = p;
    if (fs::is_regular_file(p, ec)) {
        dir = p.parent_path();
    }
    if (!fs::is_directory(dir, ec) || ec) {
        out.headline = "Input folder or .CUE file not found: " + trimmed;
        return out;
    }

    std::vector<fs::path> candidates;
    auto consider_candidate = [&](const fs::directory_entry &ent) {
        std::error_code fec;
        if (ent.is_symlink(fec)) return;
        if (!ent.is_regular_file(fec) || fec) return;
        const std::string u8 = zlaf::studio::path_to_u8(ent.path());
        if (zlaf::studio::is_supported_audio_extension(u8)) {
            candidates.push_back(ent.path());
        }
    };
    if (recursive) {
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            std::error_code sec;
            if (it->is_symlink(sec)) {
                it.disable_recursion_pending();
                continue;
            }
            consider_candidate(*it);
        }
    } else {
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            consider_candidate(*it);
        }
    }
    std::sort(candidates.begin(), candidates.end());
    if (candidates.empty()) {
        out.headline = "No supported audio files (.7ZLAF, .FLAC, .WAV, ...) found in " + zlaf::studio::path_to_u8(dir);
        return out;
    }

    bool all_v6_single = true;
    bool has_mixed_formats = false;
    uint32_t common_sr = 0;
    uint16_t common_ch = 0;
    uint16_t common_bd = 0;
    uint64_t total_art_bytes = 0;
    uint64_t unique_art_bytes = 0;
    size_t embedded_cover_count = 0;
    std::set<std::string> unique_art_hashes;

    for (size_t i = 0; i < candidates.size(); ++i) {
        const std::string u8 = zlaf::studio::path_to_u8(candidates[i]);
        out.input_files.push_back(u8);

        if (zlaf::studio::is_chunked_container_file(u8.c_str())) {
            auto h = zlaf::studio::load_container_handle(u8);
            if (!h || h->tracks.size() != 1) {
                all_v6_single = false;
            }
            if (h) {
                const auto tfmt = zlaf::studio::resolve_container_track_format(*h, 0u);
                if (common_sr == 0) {
                    common_sr = tfmt.sample_rate;
                    common_ch = tfmt.channels;
                    common_bd = tfmt.bit_depth;
                } else if (tfmt.sample_rate != common_sr ||
                           tfmt.channels != common_ch ||
                           tfmt.bit_depth != common_bd) {
                    has_mixed_formats = true;
                }
                if (out.suggested_album.empty() && h->album_meta.album[0]) {
                    out.suggested_album = h->album_meta.album;
                }
                if (out.suggested_artist.empty() && h->album_meta.album_artist[0]) {
                    out.suggested_artist = h->album_meta.album_artist;
                }
                if (out.suggested_year.empty() && h->album_meta.release_date[0]) {
                    out.suggested_year = h->album_meta.release_date;
                }
                if (out.suggested_genre.empty() && h->album_meta.genre[0]) {
                    out.suggested_genre = h->album_meta.genre;
                }
                for (const auto &art : h->artworks) {
                    const auto &bytes = h->get_artwork_bytes(art.id);
                    if (!bytes.empty()) {
                        ++embedded_cover_count;
                        total_art_bytes += bytes.size();
                        const std::string digest = zlaf::studio::sha256_hex_bytes(bytes);
                        if (unique_art_hashes.insert(digest).second) {
                            unique_art_bytes += bytes.size();
                        }
                    }
                }
                const auto &t0 = h->tracks.front();
                const double dur = (tfmt.sample_rate > 0 && t0.end_sample > t0.start_sample)
                    ? static_cast<double>(t0.end_sample - t0.start_sample) / static_cast<double>(tfmt.sample_rate)
                    : 0.0;
                char line[640];
                std::snprintf(
                    line,
                    sizeof(line),
                    "%02zu  %-32s  %-22s  [%u Hz / %u-bit v6, %s]",
                    i + 1,
                    t0.title[0] ? t0.title : zlaf::studio::path_to_u8(candidates[i].stem()).c_str(),
                    t0.artist[0] ? t0.artist : (h->album_meta.album_artist[0] ? h->album_meta.album_artist : "-"),
                    tfmt.sample_rate,
                    static_cast<unsigned>(tfmt.bit_depth),
                    format_mm_ss_padded(dur).c_str()
                );
                out.track_rows.emplace_back(line);
                continue;
            }
        }

        all_v6_single = false;
        const auto info = zlaf::studio::inspect_audio_tags_and_art(u8);
        if (out.suggested_album.empty()) out.suggested_album = zlaf::studio::trim_ascii(info.tag_value("album"));
        if (out.suggested_artist.empty()) out.suggested_artist = zlaf::studio::trim_ascii(info.tag_value("artist"));
        if (out.suggested_year.empty()) out.suggested_year = zlaf::studio::trim_ascii(info.tag_value("year"));
        if (!info.art_bytes.empty()) {
            ++embedded_cover_count;
            total_art_bytes += info.art_bytes.size();
            const std::string digest = zlaf::studio::sha256_hex_bytes(info.art_bytes);
            if (unique_art_hashes.insert(digest).second) {
                unique_art_bytes += info.art_bytes.size();
            }
        }
        const std::string t_title = zlaf::studio::trim_ascii(info.tag_value("title"));
        const std::string t_artist = zlaf::studio::trim_ascii(info.tag_value("artist"));
        char line[640];
        std::snprintf(
            line,
            sizeof(line),
            "%02zu  %-32s  %-22s  [%u Hz / %u-bit, %s]",
            i + 1,
            t_title.empty() ? zlaf::studio::path_to_u8(candidates[i].stem()).c_str() : t_title.c_str(),
            t_artist.empty() ? "-" : t_artist.c_str(),
            info.sample_rate,
            static_cast<unsigned>(info.bits_per_sample > 0 ? info.bits_per_sample : info.sample_width * 8u),
            format_mm_ss_padded(info.duration_sec).c_str()
        );
        out.track_rows.emplace_back(line);
    }

    out.valid = true;
    out.fast_v6_merge = !use_v7 && all_v6_single && !out.input_files.empty();
    if (out.suggested_album.empty()) {
        out.suggested_album = zlaf::studio::path_to_u8(dir.filename());
    }
    const std::string safe_stem = zlaf::studio::path_to_u8(dir.filename()).empty()
        ? std::string("Album_Packed")
        : zlaf::studio::path_to_u8(dir.filename());
    out.suggested_output = zlaf::studio::path_to_u8(dir.parent_path() / (safe_stem + "_Album.7ZLAF"));

    if (out.fast_v6_merge) {
        if (has_mixed_formats) {
            out.headline = "Found " + std::to_string(out.input_files.size()) +
                           " 7ZLAF v6 tracks (mixed formats) — eligible for direct zero-reencode chunk concatenation!";
        } else {
            out.headline = "Found " + std::to_string(out.input_files.size()) + " compatible 7ZLAF v6 tracks (" +
                           std::to_string(common_sr) + " Hz / " + std::to_string(common_bd) + "-bit, " +
                           std::to_string(common_ch) + " ch) — eligible for direct zero-reencode chunk concatenation!";
        }
    } else if (use_v7) {
        out.headline = "Found " + std::to_string(out.input_files.size()) +
                       " audio tracks — will encode & pack into a single-file 7ZLAF v7 Album container.";
    } else {
        out.headline = "Found " + std::to_string(out.input_files.size()) +
                       " audio tracks — will encode & pack into a single-file 7ZLAF v6 Album container.";
    }

    if (total_art_bytes > unique_art_bytes && !unique_art_hashes.empty()) {
        out.saved_art_bytes = total_art_bytes - unique_art_bytes;
        const double pct = (static_cast<double>(out.saved_art_bytes) * 100.0) / static_cast<double>(total_art_bytes);
        char sbuf[320];
        std::snprintf(
            sbuf,
            sizeof(sbuf),
            "SHA-256 Artwork Deduplication: %zu embedded covers (%s) -> %zu unique blob%s (%s), saving %s (%.1f%%)!",
            embedded_cover_count,
            format_byte_count(total_art_bytes).c_str(),
            unique_art_hashes.size(),
            unique_art_hashes.size() == 1 ? "" : "s",
            format_byte_count(unique_art_bytes).c_str(),
            format_byte_count(out.saved_art_bytes).c_str(),
            pct
        );
        out.savings_line = sbuf;
    } else if (!unique_art_hashes.empty()) {
        out.savings_line = "Embedded artwork inspected: " + std::to_string(unique_art_hashes.size()) +
                           " unique blob(s) (" + format_byte_count(unique_art_bytes) + ").";
    }
    return out;
}

AlbumToolsInspection inspect_album_tools_unpack(std::string_view raw_album_path) {
    namespace fs = std::filesystem;
    AlbumToolsInspection out;
    const std::string trimmed = zlaf::studio::trim_ascii(raw_album_path);
    if (trimmed.empty()) {
        out.headline = "Select a 7ZLAF v6/v7 Album container to preview zero-reencode track splitting.";
        return out;
    }
    std::string err;
    auto handle = zlaf::studio::load_container_handle(trimmed, &err);
    if (!handle) {
        out.headline = err.empty() ? ("Not a valid 7ZLAF v6/v7 container: " + trimmed) : err;
        return out;
    }
    out.valid = !handle->tracks.empty();
    out.fast_v6_merge = true;
    out.input_files.push_back(trimmed);
    const fs::path p = zlaf::studio::u8_to_path(trimmed);
    out.suggested_output = zlaf::studio::path_to_u8(p.parent_path() / (zlaf::studio::path_to_u8(p.stem()) + "_Unpacked"));
    const bool is_v7 = (handle->probe.version == 7);
    const bool chunk_aligned = is_v7
        ? ((handle->probe.flags & ZLAF_V7_FLAG_CHUNK_ALIGNED_TRACKS) != 0)
        : ((handle->probe.flags & ZLAF_V6_FLAG_CHUNK_ALIGNED_TRACKS) != 0);
    const bool mixed_formats = zlaf::studio::container_has_heterogeneous_tracks(*handle);
    const std::string fmt_summary = mixed_formats
        ? "mixed formats"
        : (std::to_string(handle->probe.sample_rate) + " Hz / " + std::to_string(handle->probe.bit_depth) + "-bit");
    out.headline = std::string(is_v7 ? "7ZLAF v7" : "7ZLAF v6") + " Album container: " +
                   std::to_string(handle->tracks.size()) + " virtual tracks (" +
                   fmt_summary + ", " +
                   std::to_string(handle->probe.chunk_count) + " audio chunks, " +
                   (chunk_aligned ? "100% chunk-aligned zero-reencode split" : "hybrid boundary chunk split") + ").";
    if (!handle->artworks.empty()) {
        uint64_t art_bytes = 0;
        for (const auto &a : handle->artworks) art_bytes += a.byte_length;
        out.savings_line = "Container stores " + std::to_string(handle->artworks.size()) +
                           " deduplicated artwork blob(s) (" + format_byte_count(art_bytes) +
                           "); each unpacked track receives its resolved cover art.";
    }
    for (const auto &tr : handle->tracks) {
        const auto tfmt = zlaf::studio::resolve_container_track_format(*handle, tr);
        const double dur = (tfmt.sample_rate > 0 && tr.end_sample > tr.start_sample)
            ? static_cast<double>(tr.end_sample - tr.start_sample) / static_cast<double>(tfmt.sample_rate)
            : 0.0;
        const std::string rg = tr.has_replaygain_track_db ? format_rg_db(tr.replaygain_track_db) : "no RG";
        char line[640];
        if (mixed_formats) {
            std::snprintf(
                line,
                sizeof(line),
                "%02u  %-32s  %-20s  [%u Hz / %u-bit, %s · %s]",
                tr.index,
                tr.title[0] ? tr.title : "Untitled",
                tr.artist[0] ? tr.artist : (handle->album_meta.album_artist[0] ? handle->album_meta.album_artist : "-"),
                tfmt.sample_rate,
                static_cast<unsigned>(tfmt.bit_depth),
                format_mm_ss_padded(dur).c_str(),
                rg.c_str()
            );
        } else {
            std::snprintf(
                line,
                sizeof(line),
                "%02u  %-32s  %-20s  [%s · %s]",
                tr.index,
                tr.title[0] ? tr.title : "Untitled",
                tr.artist[0] ? tr.artist : (handle->album_meta.album_artist[0] ? handle->album_meta.album_artist : "-"),
                format_mm_ss_padded(dur).c_str(),
                rg.c_str()
            );
        }
        out.track_rows.emplace_back(line);
    }
    return out;
}

void publish_album_tools_inspection(
    zlaf::slint_ui::StudioShell &ui,
    const AlbumToolsInspection &insp,
    bool fill_empty_fields
) {
    ui.set_album_tools_headline(slint::SharedString(insp.headline));
    ui.set_album_tools_savings(slint::SharedString(insp.savings_line));
    ui.set_album_tools_tracks(string_model(insp.track_rows));
    ui.set_album_tools_fast_path(insp.fast_v6_merge);
    if (!fill_empty_fields || !insp.valid) return;
    if (ui.get_album_tools_mode() == 0) {
        if (zlaf::studio::trim_ascii(ss(ui.get_album_tools_pack_output())).empty() && !insp.suggested_output.empty()) {
            ui.set_album_tools_pack_output(slint::SharedString(insp.suggested_output));
        }
        if (zlaf::studio::trim_ascii(ss(ui.get_album_tools_pack_title())).empty() && !insp.suggested_album.empty()) {
            ui.set_album_tools_pack_title(slint::SharedString(insp.suggested_album));
        }
        if (zlaf::studio::trim_ascii(ss(ui.get_album_tools_pack_artist())).empty() && !insp.suggested_artist.empty()) {
            ui.set_album_tools_pack_artist(slint::SharedString(insp.suggested_artist));
        }
        if (zlaf::studio::trim_ascii(ss(ui.get_album_tools_pack_year())).empty() && !insp.suggested_year.empty()) {
            ui.set_album_tools_pack_year(slint::SharedString(insp.suggested_year));
        }
        if (zlaf::studio::trim_ascii(ss(ui.get_album_tools_pack_genre())).empty() && !insp.suggested_genre.empty()) {
            ui.set_album_tools_pack_genre(slint::SharedString(insp.suggested_genre));
        }
    } else {
        if (zlaf::studio::trim_ascii(ss(ui.get_album_tools_unpack_output())).empty() && !insp.suggested_output.empty()) {
            ui.set_album_tools_unpack_output(slint::SharedString(insp.suggested_output));
        }
    }
}

struct AlbumMetaEditorState {
    struct TrackEdit {
        uint32_t track_number = 1;
        std::string title;
        std::string artist;
        std::string isrc;
        double duration_sec = 0.0;
        std::string rg_label;
        std::string existing_art_id;
        bool has_override_art = false;
        bool replace_art = false;
        bool reset_art = false;
        std::vector<uint8_t> staged_art_bytes;
    };

    std::string container_path;
    std::shared_ptr<const zlaf::studio::ContainerHandle> handle;
    bool album_cover_replaced = false;
    bool album_cover_removed = false;
    std::vector<uint8_t> staged_album_cover;
    std::vector<TrackEdit> tracks;
    uint64_t serial = 1;

    static std::string find_front_cover_id(const zlaf::studio::ContainerHandle &h) {
        for (const auto &a : h.artworks) {
            if (zlaf::studio::ascii_iequals(a.role, "front_cover")) {
                return a.id;
            }
        }
        return {};
    }

    void push_tracks_to_ui(zlaf::slint_ui::StudioShell &ui) const {
        std::vector<zlaf::slint_ui::AlbumMetaTrackRow> rows;
        rows.reserve(tracks.size());
        for (size_t i = 0; i < tracks.size(); ++i) {
            const auto &tr = tracks[i];
            zlaf::slint_ui::AlbumMetaTrackRow row{};
            row.track_vec_index = static_cast<int>(i);
            row.track_number = static_cast<int>(tr.track_number);
            char nbuf[16];
            std::snprintf(nbuf, sizeof(nbuf), "%02u", tr.track_number);
            row.track_label = slint::SharedString(nbuf);
            row.duration_label = slint::SharedString(format_mm_ss_padded(tr.duration_sec));
            row.title = slint::SharedString(zlaf::studio::sanitize_display_text(tr.title));
            row.artist = slint::SharedString(zlaf::studio::sanitize_display_text(tr.artist));
            row.isrc = slint::SharedString(tr.isrc);
            row.has_override_art = tr.has_override_art;
            row.art_status = slint::SharedString(tr.has_override_art ? "Custom cover" : "Album cover");
            row.rg_label = slint::SharedString(tr.rg_label);
            rows.push_back(std::move(row));
        }
        ui.set_album_meta_tracks(
            std::make_shared<slint::VectorModel<zlaf::slint_ui::AlbumMetaTrackRow>>(std::move(rows))
        );
    }

    void load_from_handle(
        zlaf::slint_ui::StudioShell &ui,
        std::shared_ptr<const zlaf::studio::ContainerHandle> h,
        bool preserve_typed_text = false
    ) {
        if (!h) return;
        handle = std::move(h);
        container_path = handle->file_path;
        ui.set_album_meta_path(slint::SharedString(container_path));

        const bool mixed_formats = zlaf::studio::container_has_heterogeneous_tracks(*handle);
        char sum[512];
        if (mixed_formats) {
            std::snprintf(
                sum,
                sizeof(sum),
                "%s  ·  %u tracks  ·  mixed formats  ·  %u chunks",
                zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(container_path).filename()).c_str(),
                static_cast<unsigned>(handle->tracks.size()),
                handle->probe.chunk_count
            );
        } else {
            std::snprintf(
                sum,
                sizeof(sum),
                "%s  ·  %u tracks  ·  %u Hz / %u-bit / %u ch  ·  %u chunks",
                zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(container_path).filename()).c_str(),
                static_cast<unsigned>(handle->tracks.size()),
                handle->probe.sample_rate,
                static_cast<unsigned>(handle->probe.bit_depth),
                static_cast<unsigned>(handle->probe.channels),
                handle->probe.chunk_count
            );
        }
        ui.set_album_meta_summary(slint::SharedString(sum));

        if (!preserve_typed_text) {
            album_cover_replaced = false;
            album_cover_removed = false;
            staged_album_cover.clear();

            ui.set_album_meta_title(slint::SharedString(handle->album_meta.album));
            ui.set_album_meta_artist(slint::SharedString(handle->album_meta.album_artist));
            ui.set_album_meta_date(slint::SharedString(handle->album_meta.release_date));
            ui.set_album_meta_genre(slint::SharedString(handle->album_meta.genre));
            ui.set_album_meta_disc_number(slint::SharedString(
                handle->album_meta.has_disc_number ? std::to_string(handle->album_meta.disc_number) : "1"
            ));
            ui.set_album_meta_disc_total(slint::SharedString(
                handle->album_meta.has_disc_total ? std::to_string(handle->album_meta.disc_total) : "1"
            ));
        }

        if (handle->album_meta.has_replaygain_album_db) {
            char rg[128];
            if (handle->album_meta.has_replaygain_album_peak) {
                std::snprintf(
                    rg,
                    sizeof(rg),
                    "Album RG: %+.2f dB · Peak %.3f",
                    handle->album_meta.replaygain_album_db,
                    handle->album_meta.replaygain_album_peak
                );
            } else {
                std::snprintf(rg, sizeof(rg), "Album RG: %+.2f dB", handle->album_meta.replaygain_album_db);
            }
            ui.set_album_meta_rg_summary(slint::SharedString(rg));
        } else {
            ui.set_album_meta_rg_summary(slint::SharedString("ReplayGain 2.0: Not scanned"));
        }

        const std::string front_id = find_front_cover_id(*handle);
        if (!preserve_typed_text) {
            bool has_cov = false;
            if (!front_id.empty()) {
                std::string mime;
                const auto &bytes = handle->get_artwork_bytes(front_id, &mime);
                slint::Image img;
                if (!bytes.empty() && decode_cover_image(bytes, img)) {
                    ui.set_album_meta_cover(img);
                    has_cov = true;
                    ui.set_album_meta_cover_summary(slint::SharedString(
                        "Album cover '" + front_id + "': " + format_byte_count(bytes.size()) +
                        (mime.empty() ? std::string() : " (" + mime + ")") +
                        " · shared across tracks without override."
                    ));
                }
            }
            ui.set_album_meta_has_cover(has_cov);
            if (!has_cov) {
                ui.set_album_meta_cover_summary(slint::SharedString("No album cover embedded."));
            }
        }

        std::vector<TrackEdit> next_tracks;
        next_tracks.reserve(handle->tracks.size());
        for (size_t i = 0; i < handle->tracks.size(); ++i) {
            const auto &src = handle->tracks[i];
            const auto tfmt = zlaf::studio::resolve_container_track_format(*handle, src);
            TrackEdit te;
            te.track_number = src.index > 0 ? src.index : static_cast<uint32_t>(i + 1);
            te.duration_sec = (tfmt.sample_rate > 0 && src.end_sample > src.start_sample)
                ? static_cast<double>(src.end_sample - src.start_sample) / static_cast<double>(tfmt.sample_rate)
                : 0.0;
            te.rg_label = src.has_replaygain_track_db ? format_rg_db(src.replaygain_track_db) : "-- dB";
            if (preserve_typed_text && i < tracks.size()) {
                te.title = tracks[i].title;
                te.artist = tracks[i].artist;
                te.isrc = tracks[i].isrc;
                te.existing_art_id = tracks[i].existing_art_id;
                te.has_override_art = tracks[i].has_override_art;
                te.replace_art = tracks[i].replace_art;
                te.reset_art = tracks[i].reset_art;
                te.staged_art_bytes = tracks[i].staged_art_bytes;
            } else {
                te.title = src.title;
                te.artist = src.artist;
                te.isrc = src.isrc;
                te.existing_art_id = src.art_id;
                te.has_override_art = !te.existing_art_id.empty() && te.existing_art_id != front_id;
            }
            next_tracks.push_back(std::move(te));
        }
        tracks = std::move(next_tracks);
        push_tracks_to_ui(ui);
    }

    bool open_container(zlaf::slint_ui::StudioShell &ui, const std::string &path, std::string &err_out) {
        auto h = zlaf::studio::load_container_handle(path, &err_out);
        if (!h) {
            if (err_out.empty()) err_out = "File is not a valid 7ZLAF v6 container.";
            return false;
        }
        load_from_handle(ui, std::move(h), false);
        ui.set_album_meta_status(slint::SharedString(
            "Edits rewrite the tail manifest in-place and hot-swap live playback with zero audio interruption."
        ));
        ui.set_album_meta_visible(true);
        return true;
    }

    void edit_track_text(zlaf::slint_ui::StudioShell &ui, int idx, int field, const std::string &value) {
        if (idx < 0 || idx >= static_cast<int>(tracks.size())) return;
        auto &tr = tracks[static_cast<size_t>(idx)];
        if (field == 0) tr.title = value;
        else if (field == 1) tr.artist = value;
        else if (field == 2) tr.isrc = value;

        if (const auto model = ui.get_album_meta_tracks();
            model && static_cast<size_t>(idx) < model->row_count()) {
            if (auto row = model->row_data(static_cast<size_t>(idx))) {
                if (field == 0) row->title = slint::SharedString(value);
                else if (field == 1) row->artist = slint::SharedString(value);
                else if (field == 2) row->isrc = slint::SharedString(value);
                model->set_row_data(static_cast<size_t>(idx), *row);
            }
        }
    }

    bool stage_album_cover(
        zlaf::slint_ui::StudioShell &ui,
        std::vector<uint8_t> bytes,
        const std::string &source_name,
        std::string &err_out
    ) {
        slint::Image preview;
        if (bytes.empty() || !decode_cover_image(bytes, preview)) {
            err_out = "Selected cover image could not be decoded (use PNG, JPEG, or WebP).";
            return false;
        }
        const size_t sz = bytes.size();
        staged_album_cover = std::move(bytes);
        album_cover_replaced = true;
        album_cover_removed = false;
        ui.set_album_meta_cover(preview);
        ui.set_album_meta_has_cover(true);
        ui.set_album_meta_cover_summary(slint::SharedString(
            "Staged new album cover (" + format_byte_count(sz) + " from " + source_name + ") — click Save In-Place."
        ));
        return true;
    }

    void remove_album_cover(zlaf::slint_ui::StudioShell &ui) {
        staged_album_cover.clear();
        album_cover_replaced = false;
        album_cover_removed = true;
        ui.set_album_meta_has_cover(false);
        ui.set_album_meta_cover_summary(slint::SharedString(
            "Album cover marked for removal — click Save In-Place."
        ));
    }

    bool stage_track_cover(
        zlaf::slint_ui::StudioShell &ui,
        int idx,
        std::vector<uint8_t> bytes,
        std::string &err_out
    ) {
        if (idx < 0 || idx >= static_cast<int>(tracks.size())) return false;
        slint::Image preview;
        if (bytes.empty() || !decode_cover_image(bytes, preview)) {
            err_out = "Selected track cover could not be decoded.";
            return false;
        }
        auto &tr = tracks[static_cast<size_t>(idx)];
        tr.staged_art_bytes = std::move(bytes);
        tr.replace_art = true;
        tr.reset_art = false;
        tr.has_override_art = true;
        push_tracks_to_ui(ui);
        return true;
    }

    void reset_track_cover(zlaf::slint_ui::StudioShell &ui, int idx) {
        if (idx < 0 || idx >= static_cast<int>(tracks.size())) return;
        auto &tr = tracks[static_cast<size_t>(idx)];
        tr.staged_art_bytes.clear();
        tr.replace_art = false;
        tr.reset_art = true;
        tr.has_override_art = false;
        push_tracks_to_ui(ui);
    }
};

struct AlbumMetaCommitSnapshot {
    std::string container_path;
    std::string album_title;
    std::string album_artist;
    std::string release_date;
    std::string genre;
    std::string disc_number;
    std::string disc_total;
    bool album_cover_replaced = false;
    bool album_cover_removed = false;
    std::vector<uint8_t> staged_album_cover;
    std::vector<AlbumMetaEditorState::TrackEdit> tracks;
    uint64_t serial = 1;
};

bool execute_album_meta_commit_inplace(
    const AlbumMetaCommitSnapshot &snap,
    std::string &summary_out,
    std::string &err_out
) {
    if (snap.container_path.empty()) {
        err_out = "No 7ZLAF v6 container selected.";
        return false;
    }
    char cerr[512]{};
    const uint64_t stamp = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count() & 0xFFFFFFULL
    ) ^ (snap.serial * 2654435761ULL);

    // 1. Append any new album cover blob at tail (Tier 1 zero-interruption append)
    std::string new_front_art_id;
    if (snap.album_cover_replaced && !snap.staged_album_cover.empty()) {
        new_front_art_id = "front_cover_" + std::to_string(stamp);
        zlaf_album_edit_options_t ed{};
        ed.track_index = -1;
        ed.new_art_id = new_front_art_id.c_str();
        ed.new_art_role = "front_cover";
        ed.new_art_bytes = snap.staged_album_cover.data();
        ed.new_art_len = snap.staged_album_cover.size();
        if (zlaf_album_edit_inplace(snap.container_path.c_str(), &ed, cerr, sizeof(cerr)) != ZLAF_OK) {
            err_out = cerr[0] ? std::string(cerr) : "Failed writing replacement album cover in-place.";
            return false;
        }
    }

    // 2. Append any per-track override cover blobs at tail (Tier 1 zero-interruption append)
    std::vector<std::string> uploaded_track_art_ids(snap.tracks.size());
    for (size_t i = 0; i < snap.tracks.size(); ++i) {
        if (snap.tracks[i].replace_art && !snap.tracks[i].staged_art_bytes.empty()) {
            const std::string tid = "track_" + std::to_string(i + 1) + "_" + std::to_string(stamp);
            zlaf_album_edit_options_t ed{};
            ed.track_index = -1;
            ed.new_art_id = tid.c_str();
            ed.new_art_role = "track_cover";
            ed.new_art_bytes = snap.tracks[i].staged_art_bytes.data();
            ed.new_art_len = snap.tracks[i].staged_art_bytes.size();
            if (zlaf_album_edit_inplace(snap.container_path.c_str(), &ed, cerr, sizeof(cerr)) != ZLAF_OK) {
                err_out = cerr[0] ? std::string(cerr) : "Failed writing track override cover in-place.";
                return false;
            }
            uploaded_track_art_ids[i] = tid;
        }
    }

    // 3. Probe latest manifest JSON, patch album_metadata + artwork roles + tracks, and write Tier 1 tail patch
    zlaf_album_probe_t probe{};
    if (zlaf_album_probe_file(snap.container_path.c_str(), &probe, cerr, sizeof(cerr)) != ZLAF_OK ||
        probe.manifest_json == nullptr) {
        zlaf_album_free_probe(&probe);
        err_out = cerr[0] ? std::string(cerr) : "Failed reading container manifest for in-place patch.";
        return false;
    }
    const std::string raw_manifest(probe.manifest_json, probe.manifest_json_len);
    zlaf_album_free_probe(&probe);

    zlaf::studio::JsonValue doc;
    std::string parse_err;
    if (!zlaf::studio::parse_json(raw_manifest, doc, &parse_err) || !doc.is_object()) {
        err_out = "Manifest JSON parse error: " + parse_err;
        return false;
    }
    auto root_obj = doc.as_object();

    // Update artwork_blobs roles so only the active front cover carries role "front_cover"
    std::string active_front_id;
    std::set<std::string> retired_front_ids;
    if (auto it_arts = root_obj.find("artwork_blobs"); it_arts != root_obj.end() && it_arts->second.is_array()) {
        auto arts_arr = it_arts->second.as_array();
        for (auto &entry : arts_arr) {
            if (!entry.is_object()) continue;
            auto aobj = entry.as_object();
            const std::string id = aobj["id"].as_string();
            const std::string role = aobj["role"].as_string();
            if (!new_front_art_id.empty()) {
                if (id == new_front_art_id) {
                    aobj["role"] = std::string("front_cover");
                    active_front_id = id;
                } else if (zlaf::studio::ascii_iequals(role, "front_cover")) {
                    aobj["role"] = std::string("archived_cover");
                    retired_front_ids.insert(id);
                }
            } else if (snap.album_cover_removed) {
                if (zlaf::studio::ascii_iequals(role, "front_cover")) {
                    aobj["role"] = std::string("archived_cover");
                    retired_front_ids.insert(id);
                }
            } else if (zlaf::studio::ascii_iequals(role, "front_cover") && active_front_id.empty()) {
                active_front_id = id;
            }
            entry = zlaf::studio::JsonValue(std::move(aobj));
        }
        root_obj["artwork_blobs"] = zlaf::studio::JsonValue(std::move(arts_arr));
    }

    // Update album_metadata (preserving ReplayGain fields)
    zlaf::studio::JsonObject am_obj;
    if (auto it_am = root_obj.find("album_metadata"); it_am != root_obj.end() && it_am->second.is_object()) {
        am_obj = it_am->second.as_object();
    }
    auto set_nullable_str = [](zlaf::studio::JsonObject &obj, const char *key, const std::string &val) {
        const std::string t = zlaf::studio::trim_ascii(val);
        if (t.empty()) obj[key] = zlaf::studio::JsonValue(nullptr);
        else obj[key] = zlaf::studio::JsonValue(t);
    };
    set_nullable_str(am_obj, "album", snap.album_title);
    set_nullable_str(am_obj, "album_artist", snap.album_artist);
    set_nullable_str(am_obj, "release_date", snap.release_date);
    set_nullable_str(am_obj, "genre", snap.genre);
    const int dn = std::atoi(zlaf::studio::trim_ascii(snap.disc_number).c_str());
    const int dt = std::atoi(zlaf::studio::trim_ascii(snap.disc_total).c_str());
    if (dn > 0) am_obj["disc_number"] = zlaf::studio::JsonValue(dn);
    else am_obj["disc_number"] = zlaf::studio::JsonValue(nullptr);
    if (dt > 0) am_obj["disc_total"] = zlaf::studio::JsonValue(dt);
    else am_obj["disc_total"] = zlaf::studio::JsonValue(nullptr);
    root_obj["album_metadata"] = zlaf::studio::JsonValue(std::move(am_obj));

    // Update tracks array
    if (auto it_tr = root_obj.find("tracks"); it_tr != root_obj.end() && it_tr->second.is_array()) {
        auto tr_arr = it_tr->second.as_array();
        const size_t lim = std::min(tr_arr.size(), snap.tracks.size());
        for (size_t i = 0; i < lim; ++i) {
            if (!tr_arr[i].is_object()) continue;
            auto tobj = tr_arr[i].as_object();
            const auto &edit = snap.tracks[i];
            set_nullable_str(tobj, "title", edit.title);
            set_nullable_str(tobj, "artist", edit.artist);
            set_nullable_str(tobj, "isrc", edit.isrc);
            if (!uploaded_track_art_ids[i].empty()) {
                tobj["art_id"] = zlaf::studio::JsonValue(uploaded_track_art_ids[i]);
            } else if (edit.reset_art) {
                if (active_front_id.empty()) tobj["art_id"] = zlaf::studio::JsonValue(nullptr);
                else tobj["art_id"] = zlaf::studio::JsonValue(active_front_id);
            } else {
                const std::string cur_aid = tobj["art_id"].as_string();
                if (cur_aid.empty() || retired_front_ids.count(cur_aid) > 0) {
                    if (active_front_id.empty()) tobj["art_id"] = zlaf::studio::JsonValue(nullptr);
                    else tobj["art_id"] = zlaf::studio::JsonValue(active_front_id);
                }
            }
            tr_arr[i] = zlaf::studio::JsonValue(std::move(tobj));
        }
        root_obj["tracks"] = zlaf::studio::JsonValue(std::move(tr_arr));
    }

    const std::string patched_json =
        zlaf::studio::serialize_json(zlaf::studio::JsonValue(std::move(root_obj)), false);
    zlaf_album_edit_options_t patch_opts{};
    patch_opts.track_index = -1;
    patch_opts.manifest_json_patch = patched_json.c_str();
    patch_opts.force_gc = 0;
    if (zlaf_album_edit_inplace(snap.container_path.c_str(), &patch_opts, cerr, sizeof(cerr)) != ZLAF_OK) {
        err_out = cerr[0] ? std::string(cerr) : "zlaf_album_edit_inplace manifest patch failed.";
        return false;
    }

    summary_out = "Saved multi-track tags & artwork in-place (" +
                  std::string(patch_opts.used_inplace_tail ? "Tier 1 tail rewrite" : "Tier 2 compacted") +
                  ") and hot-swapped live queue.";
    return true;
}

int self_test_album_v6(zlaf::slint_ui::StudioShell &ui, const std::filesystem::path &base_dir) {
    auto fail = [](const char *msg) {
        std::fprintf(stderr, "SELF-TEST FAILED (album-v6): %s\n", msg);
        return 1;
    };

    const auto v6_dir = base_dir / "album_v6_selftest";
    DemoV6AlbumFixture fx;
    std::string fx_err;
    if (!build_demo_v6_album_fixture(v6_dir, fx, false, fx_err)) {
        std::fprintf(stderr, "SELF-TEST FAILED (album-v6): fixture build: %s\n", fx_err.c_str());
        return 1;
    }

    /* 1. 7ZLAF\x06 virtual queue load, Album #NN badges, gapless connectors & row reorder */
    zlaf::studio::InlineUiDispatcher disp;
    zlaf::studio::AudioQueue q;
    zlaf::studio::PlayerController p(&q, &disp);
    const auto settings_file = v6_dir / "rg_settings.json";
    zlaf::studio::SettingsStore store(settings_file, false);
    p.bind_settings_store(&store);

    const int added = q.add_files({
        zlaf::studio::path_to_u8(fx.single_path),
        zlaf::studio::path_to_u8(fx.album_path),
    });
    if (added != 5 || q.items.size() != 5) {
        std::fprintf(stderr, "SELF-TEST FAILED (album-v6): expected 1+4=5 queue items, got %zu (added=%d)\n",
                     q.items.size(), added);
        return 1;
    }
    push_queue_to_ui(ui, q, 2);
    const auto q_rows = ui.get_queue_rows();
    if (!q_rows || q_rows->row_count() != 5) {
        return fail("queue-rows model count != 5");
    }
    const auto r0 = q_rows->row_data(0);
    const auto r1 = q_rows->row_data(1);
    const auto r2 = q_rows->row_data(2);
    const auto r4 = q_rows->row_data(4);
    if (!r0 || !r1 || !r2 || !r4 ||
        ss(r0->badge_text) != "Single" || r0->connect_next ||
        ss(r1->badge_text) != "Album #01" || r1->connect_prev || !r1->connect_next ||
        ss(r2->badge_text) != "Album #02" || !r2->connect_prev || !r2->connect_next || !r2->playing ||
        ss(r4->badge_text) != "Album #04" || !r4->connect_prev || r4->connect_next) {
        return fail("Single vs Album #NN badges or contiguous gapless connectors mismatch");
    }

    // Reorder track #04 above track #02 -> breaks contiguity at that seam while keeping queue intact
    if (!q.reorder_row(4, 2)) {
        return fail("AudioQueue::reorder_row(4, 2) returned false");
    }
    p.queue_changed();
    push_queue_to_ui(ui, q, 1);
    const auto r1_after = ui.get_queue_rows()->row_data(1);
    const auto r2_after = ui.get_queue_rows()->row_data(2);
    if (!r1_after || !r2_after || r1_after->connect_next || r2_after->connect_prev ||
        ss(r2_after->badge_text) != "Album #04") {
        return fail("reorder_row did not update gapless contiguity connectors");
    }
    // Restore contiguous order 1..4
    if (!q.reorder_row(2, 4)) {
        return fail("AudioQueue::reorder_row restore returned false");
    }

    /* 2. AlbumTrackScrubber properties, tooltips, width/count hitbox gate & callbacks */
    {
        const auto markers = zlaf::studio::build_album_markers(q.items[1].album_container);
        if (markers.size() != 4) {
            return fail("build_album_markers expected 4 markers");
        }
        std::vector<zlaf::slint_ui::AlbumScrubberMarker> ui_markers;
        for (const auto &m : markers) {
            zlaf::slint_ui::AlbumScrubberMarker um{};
            um.track_vec_index = static_cast<int>(m.track_vec_index);
            um.track_number = static_cast<int>(m.track_number);
            um.title = slint::SharedString(m.title);
            um.start_norm = static_cast<float>(m.start_norm);
            um.end_norm = static_cast<float>(m.end_norm);
            um.start_time_label = slint::SharedString("00:01");
            um.tooltip_label = slint::SharedString(
                std::to_string(m.track_number) + ". " + m.title + " (00:01)"
            );
            um.active = (m.track_vec_index == 1);
            ui_markers.push_back(std::move(um));
        }
        ui.set_is_album_container(true);
        ui.set_scrubber_album_mode(true);
        ui.set_scrubber_active_track_number(2);
        ui.set_scrubber_total_tracks(4);
        ui.set_scrubber_markers(
            std::make_shared<slint::VectorModel<zlaf::slint_ui::AlbumScrubberMarker>>(std::move(ui_markers))
        );
        if (!ui.get_is_album_container() || !ui.get_scrubber_album_mode() ||
            ui.get_scrubber_markers()->row_count() != 4) {
            return fail("AlbumTrackScrubber properties did not bind on StudioShell");
        }
        bool toggled_mode = false;
        int jumped_track = -1;
        ui.on_request_toggle_scrubber_album_mode([&](bool m) {
            toggled_mode = m;
            ui.set_scrubber_album_mode(m);
        });
        ui.on_request_jump_album_track([&](int idx) { jumped_track = idx; });
        ui.invoke_request_toggle_scrubber_album_mode(true);
        ui.invoke_request_jump_album_track(2);
        if (!toggled_mode || jumped_track != 2) {
            return fail("AlbumTrackScrubber toggle/jump callbacks did not fire");
        }
        ui.set_is_album_container(false);
        ui.set_scrubber_album_mode(false);
    }

    /* 3. AlbumMetadataDialog in-place edit, ReplayGain 2.0 tag in-place & live hot_swap_container_handle */
    {
        AlbumMetaEditorState editor;
        std::string open_err;
        if (!editor.open_container(ui, zlaf::studio::path_to_u8(fx.album_path), open_err)) {
            std::fprintf(stderr, "SELF-TEST FAILED (album-v6): open_container: %s\n", open_err.c_str());
            return 1;
        }
        if (!ui.get_album_meta_visible() || !ui.get_album_meta_has_cover() ||
            !ui.get_album_meta_tracks() || ui.get_album_meta_tracks()->row_count() != 4) {
            return fail("AlbumMetadataDialog did not populate 4 tracks + cover");
        }
        ui.set_album_meta_title(slint::SharedString("Lossless Horizons (Remastered Live)"));
        editor.edit_track_text(ui, 1, 0, "Signal Over the Horizon (Hot-Swapped)");
        editor.edit_track_text(ui, 1, 2, "USZLF2699999");
        std::string stage_err;
        if (!editor.stage_album_cover(ui, fx.custom_track_png, "warm_cover.png", stage_err)) {
            return fail("AlbumMetaEditorState::stage_album_cover failed");
        }

        AlbumMetaCommitSnapshot snap;
        snap.container_path = editor.container_path;
        snap.album_title = ss(ui.get_album_meta_title());
        snap.album_artist = ss(ui.get_album_meta_artist());
        snap.release_date = ss(ui.get_album_meta_date());
        snap.genre = ss(ui.get_album_meta_genre());
        snap.disc_number = ss(ui.get_album_meta_disc_number());
        snap.disc_total = ss(ui.get_album_meta_disc_total());
        snap.album_cover_replaced = editor.album_cover_replaced;
        snap.album_cover_removed = editor.album_cover_removed;
        snap.staged_album_cover = editor.staged_album_cover;
        snap.tracks = editor.tracks;
        snap.serial = ++editor.serial;

        std::string commit_sum;
        std::string commit_err;
        if (!execute_album_meta_commit_inplace(snap, commit_sum, commit_err)) {
            std::fprintf(stderr, "SELF-TEST FAILED (album-v6): commit inplace: %s\n", commit_err.c_str());
            return 1;
        }

        zlaf_album_metadata_t rg_meta{};
        char rg_err[512]{};
        if (zlaf_album_rg_tag_inplace(editor.container_path.c_str(), &rg_meta, rg_err, sizeof(rg_err)) != ZLAF_OK ||
            !rg_meta.has_replaygain_album_db) {
            return fail("zlaf_album_rg_tag_inplace failed");
        }

        auto swapped_handle = zlaf::studio::load_container_handle(editor.container_path, &open_err);
        if (!swapped_handle) {
            return fail("load_container_handle after in-place edit failed");
        }
        const int swapped_rows = q.hot_swap_container_handle(editor.container_path, swapped_handle);
        p.queue_changed();
        push_queue_to_ui(ui, q, 2);
        if (swapped_rows != 4 ||
            q.items[2].title != "Signal Over the Horizon (Hot-Swapped)" ||
            q.items[2].album != "Lossless Horizons (Remastered Live)" ||
            !q.items[2].replaygain_album_db.has_value()) {
            return fail("hot_swap_container_handle did not update live queue items & ReplayGain");
        }
        editor.load_from_handle(ui, swapped_handle, false);
        const auto tr1 = ui.get_album_meta_tracks()->row_data(1);
        if (!tr1 || ss(tr1->isrc) != "USZLF2699999") {
            return fail("ISRC edit did not round-trip in v6 manifest");
        }
        ui.set_album_meta_visible(false);
    }

    /* 4. AlbumToolsDialog pre-flight inspection, deduplicated artwork byte savings & zero-reencode merge */
    {
        const auto insp = inspect_album_tools_pack(zlaf::studio::path_to_u8(fx.unpacked_dir));
        if (!insp.valid || !insp.fast_v6_merge || insp.input_files.size() != 4 || insp.saved_art_bytes == 0) {
            return fail("inspect_album_tools_pack did not detect fast v6 merge + artwork deduplication savings");
        }
        ui.set_album_tools_mode(0);
        publish_album_tools_inspection(ui, insp, true);
        if (!ui.get_album_tools_fast_path() || ss(ui.get_album_tools_savings()).find("SHA-256") == std::string::npos) {
            return fail("publish_album_tools_inspection did not populate StudioShell properties");
        }
        const auto merged_out = v6_dir / "FastMerged.7zlaf";
        std::vector<const char *> ptrs;
        for (const auto &f : insp.input_files) ptrs.push_back(f.c_str());
        char merr[512]{};
        if (zlaf_album_merge_fast(
                ptrs.data(),
                ptrs.size(),
                zlaf::studio::path_to_u8(merged_out).c_str(),
                nullptr,
                1,
                nullptr,
                merr,
                sizeof(merr)
            ) != ZLAF_OK) {
            return fail("zlaf_album_merge_fast failed on unpacked tracks");
        }
        const auto unpack_insp = inspect_album_tools_unpack(zlaf::studio::path_to_u8(merged_out));
        if (!unpack_insp.valid || unpack_insp.track_rows.size() != 4) {
            return fail("inspect_album_tools_unpack failed on fast-merged album");
        }
    }

    /* 5. .zlafpl & .m3u8 playlist save/load + moved container File Missing + one-click batch Relink */
    {
        const auto zlafpl_path = v6_dir / "mixed_queue.zlafpl";
        const auto m3u8_path = v6_dir / "mixed_queue.m3u8";
        std::string pl_err;
        if (!q.save_playlist(zlaf::studio::path_to_u8(zlafpl_path), "SelfTest Mixed", &pl_err) ||
            !q.save_playlist(zlaf::studio::path_to_u8(m3u8_path), {}, &pl_err)) {
            return fail("AudioQueue::save_playlist (.zlafpl / .m3u8) failed");
        }

        // Move the album container to a sibling subfolder so playlist load marks all 4 virtual tracks unresolved
        std::error_code ec;
        const auto moved_dir = v6_dir / "relocated_vault";
        std::filesystem::create_directories(moved_dir, ec);
        const auto moved_album = moved_dir / "Relocated_Horizons_Album.7zlaf";
        std::filesystem::rename(fx.album_path, moved_album, ec);
        if (ec) {
            return fail("failed renaming album container for relink test");
        }

        zlaf::studio::AudioQueue q_loaded;
        if (!q_loaded.load_playlist(zlaf::studio::path_to_u8(zlafpl_path), {}, false, &pl_err) ||
            q_loaded.items.size() != 5) {
            return fail("AudioQueue::load_playlist(.zlafpl) failed");
        }
        if (q_loaded.items[0].unresolved || !q_loaded.items[1].unresolved || !q_loaded.items[4].unresolved ||
            q_loaded.items[1].unresolved_reason != zlaf::studio::UnresolvedReason::FileMissing) {
            return fail("moved album container should produce unresolved FileMissing virtual rows");
        }
        push_queue_to_ui(ui, q_loaded, -1);
        const auto ur1 = ui.get_queue_rows()->row_data(1);
        if (!ur1 || !ur1->unresolved || ss(ur1->unresolved_badge) != "File Missing") {
            return fail("unresolved QueueTableRow did not expose 'File Missing' badge");
        }

        // Batch relink all 4 virtual tracks in one click
        std::string relink_err;
        const int restored = q_loaded.relink_unresolved_container(
            1, zlaf::studio::path_to_u8(moved_album), &relink_err
        );
        if (restored != 4 || q_loaded.items[1].unresolved || q_loaded.items[4].unresolved) {
            std::fprintf(stderr, "SELF-TEST FAILED (album-v6): relink restored=%d err=%s\n",
                         restored, relink_err.c_str());
            return 1;
        }
        push_queue_to_ui(ui, q_loaded, -1);
        if (!ui.get_queue_rows()->row_data(1)->connect_next ||
            ui.get_queue_rows()->row_data(1)->unresolved) {
            return fail("batch relink did not restore gapless connectors and resolved state");
        }
    }

    /* 6. ReplayGain 2.0 & CD single-file album settings persistence + DSP bypass dimming */
    {
        p.set_replaygain_options("auto", false);
        ui.set_replaygain_mode_index(replaygain_mode_to_index(p.replaygain_mode()));
        ui.set_true_peak_limiter_enabled(p.true_peak_limiter_enabled());
        if (ui.get_replaygain_mode_index() != 1 || ui.get_true_peak_limiter_enabled()) {
            return fail("ReplayGain UI state mismatch for auto / limiter=false");
        }
        store.set_bool("cd/single_file_album", true);
        store.save();

        zlaf::studio::SettingsStore reloaded(settings_file, false);
        zlaf::studio::PlayerController p2(&q, &disp);
        p2.bind_settings_store(&reloaded);
        if (p2.replaygain_mode() != "auto" || p2.true_peak_limiter_enabled() ||
            !reloaded.get_bool("cd/single_file_album", false)) {
            return fail("ReplayGain 2.0 or cd/single_file_album settings did not persist across reload");
        }
        p.set_replaygain_options("off", true);
        ui.set_replaygain_mode_index(0);
        ui.set_true_peak_limiter_enabled(true);
    }

    p.shutdown();
    return 0;
}

void append_encode_log(zlaf::slint_ui::StudioShell &ui, const std::string &line);

enum class EncodePipelineMode {
    PerFile = 0,
    AlbumPack = 1,
    AlbumMergeFast = 2,
    AlbumUnpack = 3
};

struct EncodePipelineState {
    EncodePipelineMode mode = EncodePipelineMode::PerFile;
    int active_stage = -1;
    std::string file_prefix;
    std::string last_metrics;
};

const std::array<const char *, 6> &encode_stage_labels(EncodePipelineMode mode) {
    static constexpr std::array<const char *, 6> kPerFile = {
        "1. Probe", "2. LPC + LMS", "3. Rice + LZMA2", "4. Tags & Art", "5. SHA-256 Verify", "6. Publish"
    };
    static constexpr std::array<const char *, 6> kAlbumPack = {
        "1. Probe / CUE", "2. Art & R128", "3. ZCK v6 Chunks", "4. Manifest", "5. CRC-32 Verify", "6. Publish"
    };
    static constexpr std::array<const char *, 6> kAlbumMergeFast = {
        "1. Probe v6", "2. Art & R128", "3. Fast Merge", "4. Manifest", "5. CRC-32 Verify", "6. Publish"
    };
    static constexpr std::array<const char *, 6> kAlbumUnpack = {
        "1. Probe v6", "2. CRC-32 Verify", "3. Split Tracks", "4. Dedup Art", "5. Write Files", "6. Complete"
    };
    switch (mode) {
    case EncodePipelineMode::AlbumPack: return kAlbumPack;
    case EncodePipelineMode::AlbumMergeFast: return kAlbumMergeFast;
    case EncodePipelineMode::AlbumUnpack: return kAlbumUnpack;
    case EncodePipelineMode::PerFile:
    default: return kPerFile;
    }
}

std::shared_ptr<slint::VectorModel<zlaf::slint_ui::EncodeStagePill>> make_encode_stage_model(
    EncodePipelineMode mode,
    int active_stage,
    bool all_done = false,
    bool failed = false
) {
    const auto &labels = encode_stage_labels(mode);
    std::vector<zlaf::slint_ui::EncodeStagePill> pills;
    pills.reserve(6);
    for (int i = 0; i < 6; ++i) {
        int st = 0;
        if (all_done) {
            st = 2;
        } else if (active_stage >= 0) {
            if (i < active_stage) st = 2;
            else if (i == active_stage) st = failed ? 3 : 1;
            else st = 0;
        }
        pills.push_back(zlaf::slint_ui::EncodeStagePill{slint::SharedString(labels[static_cast<size_t>(i)]), st});
    }
    return std::make_shared<slint::VectorModel<zlaf::slint_ui::EncodeStagePill>>(std::move(pills));
}

int encode_stage_for_entry(const zlaf::studio::EncoderLogEntry &entry, EncodePipelineMode mode) {
    if (mode == EncodePipelineMode::AlbumPack) {
        switch (entry.phase) {
        case ZLAF_PHASE_PROBE: return 0;
        case ZLAF_PHASE_METADATA_ART: return (entry.progress_01 < 0.50f) ? 1 : 3;
        case ZLAF_PHASE_CONFIG:
        case ZLAF_PHASE_STREAM: return 2;
        case ZLAF_PHASE_VERIFY: return 4;
        case ZLAF_PHASE_PUBLISH: return 5;
        case ZLAF_PHASE_WARN:
        default: return -1;
        }
    }
    switch (entry.phase) {
    case ZLAF_PHASE_PROBE: return 0;
    case ZLAF_PHASE_CONFIG: return 1;
    case ZLAF_PHASE_STREAM: return (entry.progress_01 < 0.46f) ? 1 : 2;
    case ZLAF_PHASE_METADATA_ART: return 3;
    case ZLAF_PHASE_VERIFY: return 4;
    case ZLAF_PHASE_PUBLISH: return 5;
    case ZLAF_PHASE_WARN:
    default: return -1;
    }
}

void reset_encode_telemetry(
    zlaf::slint_ui::StudioShell &ui,
    const std::string &label,
    EncodePipelineState *state = nullptr,
    EncodePipelineMode mode = EncodePipelineMode::PerFile
) {
    ui.set_encode_log(slint::SharedString(""));
    ui.set_encode_progress(0);
    ui.set_encode_progress_label(slint::SharedString(label));
    ui.set_encode_stage_metrics(slint::SharedString(""));
    if (state) {
        state->mode = mode;
        state->active_stage = 0;
        state->file_prefix.clear();
        state->last_metrics.clear();
    }
    ui.set_encode_stages(make_encode_stage_model(mode, 0, false, false));
}

void drain_encoder_log_to_ui(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::studio::PlayerController &player,
    zlaf::studio::SessionDiagnosticsBuffer &diagnostics,
    EncodePipelineState &state
) {
    if (!player.encoder_log().has_pending()) {
        return;
    }
    bool stage_changed = false;
    for (const auto &entry : player.encoder_log().drain()) {
        const std::string line = zlaf::studio::EncoderLogBuffer::format_entry(entry);
        append_encode_log(ui, line);
        const int mapped = encode_stage_for_entry(entry, state.mode);
        if (mapped >= 0 && mapped > state.active_stage) {
            state.active_stage = mapped;
            stage_changed = true;
        }
        ui.set_encode_progress(std::clamp(entry.progress_01 * 100.0f, 0.0f, 100.0f));
        const std::string label = state.file_prefix.empty() ? entry.message : (state.file_prefix + entry.message);
        ui.set_encode_progress_label(slint::SharedString(label));
        if (!entry.detail.empty()) {
            state.last_metrics = entry.detail;
            ui.set_encode_stage_metrics(slint::SharedString(
                state.file_prefix.empty() ? entry.detail : (state.file_prefix + entry.detail)
            ));
        } else if (!state.file_prefix.empty() && !state.last_metrics.empty()) {
            ui.set_encode_stage_metrics(slint::SharedString(state.file_prefix + state.last_metrics));
        }
        diagnostics.log_verbose("encoder", line);
    }
    if (stage_changed) {
        ui.set_encode_stages(make_encode_stage_model(state.mode, state.active_stage, false, false));
    }
}

void drain_encoder_log_to_ui_basic(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::studio::PlayerController &player,
    EncodePipelineState &state
) {
    if (!player.encoder_log().has_pending()) {
        return;
    }
    bool stage_changed = false;
    for (const auto &entry : player.encoder_log().drain()) {
        const std::string line = zlaf::studio::EncoderLogBuffer::format_entry(entry);
        append_encode_log(ui, line);
        const int mapped = encode_stage_for_entry(entry, state.mode);
        if (mapped >= 0 && mapped > state.active_stage) {
            state.active_stage = mapped;
            stage_changed = true;
        }
        ui.set_encode_progress(std::clamp(entry.progress_01 * 100.0f, 0.0f, 100.0f));
        const std::string label = state.file_prefix.empty() ? entry.message : (state.file_prefix + entry.message);
        ui.set_encode_progress_label(slint::SharedString(label));
        if (!entry.detail.empty()) {
            state.last_metrics = entry.detail;
            ui.set_encode_stage_metrics(slint::SharedString(
                state.file_prefix.empty() ? entry.detail : (state.file_prefix + entry.detail)
            ));
        }
    }
    if (stage_changed) {
        ui.set_encode_stages(make_encode_stage_model(state.mode, state.active_stage, false, false));
    }
}

int self_test_b2(zlaf::slint_ui::StudioShell &ui, const std::filesystem::path &tmp_root) {
    auto fail = [](const char *msg) {
        std::fprintf(stderr, "SELF-TEST FAILED (0.0.7.0-b4): %s\n", msg);
        return 1;
    };
    struct QueuedUiDispatcher final : zlaf::studio::UiDispatcher {
        std::mutex mu;
        std::vector<std::move_only_function<void()>> pending;
        void post(std::move_only_function<void()> fn) override {
            std::lock_guard<std::mutex> lk(mu);
            pending.push_back(std::move(fn));
        }
        void drain() {
            std::vector<std::move_only_function<void()>> batch;
            {
                std::lock_guard<std::mutex> lk(mu);
                batch.swap(pending);
            }
            for (auto &fn : batch) {
                if (fn) fn();
            }
        }
    };

    const auto b2_dir = tmp_root / "b2_selftest";
    std::error_code ec;
    std::filesystem::create_directories(b2_dir, ec);

    QueuedUiDispatcher disp;
    zlaf::studio::AudioQueue q;
    zlaf::studio::PlayerController p(&q, &disp);
    NowPlayingArtwork np_art;

    // 1. Unloaded state must clear now_playing_codec and now_playing_metrics
    push_now_playing(ui, p, np_art);
    if (!ss(ui.get_now_playing_codec()).empty() || !ss(ui.get_now_playing_metrics()).empty()) {
        return fail("unloaded state must have empty now_playing_codec and now_playing_metrics");
    }

    // 2. Encode a real .7ZLAF v5 track and load it
    const auto v5_path = b2_dir / "v5_sample.7zlaf";
    {
        const uint32_t sr = 44100;
        const uint16_t ch = 2;
        const uint16_t sw = 2;
        const uint32_t frames = 4410;
        std::vector<uint8_t> pcm(static_cast<size_t>(frames) * ch * sw, 0);
        for (uint32_t i = 0; i < frames; ++i) {
            const int16_t s = static_cast<int16_t>(std::lround(12000.0 * std::sin(2.0 * 3.14159265358979323846 * 440.0 * i / sr)));
            const size_t off = static_cast<size_t>(i) * 4;
            pcm[off] = static_cast<uint8_t>(s & 0xFF);
            pcm[off + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
            pcm[off + 2] = pcm[off];
            pcm[off + 3] = pcm[off + 1];
        }
        zlaf_encode_options_t eopts{};
        eopts.backend = ZLAF_BACKEND_V6_POTATO;
        eopts.tags_json = R"({"title":"V5 Sine","artist":"Test Artist","album":"Test Album"})";
        uint8_t *out_bytes = nullptr;
        size_t out_len = 0;
        if (zlaf_encode_pcm_to_v5_buffer(pcm.data(), pcm.size(), ch, sw, sr, &eopts, &out_bytes, &out_len, nullptr) != ZLAF_OK ||
            !out_bytes || out_len == 0) {
            if (out_bytes) zlaf_free_buffer(out_bytes);
            return fail("failed encoding v5 sample track");
        }
        std::ofstream ofs(v5_path, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char *>(out_bytes), static_cast<std::streamsize>(out_len));
        ofs.close();
        zlaf_free_buffer(out_bytes);
    }

    // 3. Build v6 album fixture and add both v5 and v6 tracks to queue
    DemoV6AlbumFixture fx;
    std::string fx_err;
    if (!build_demo_v6_album_fixture(b2_dir, fx, false, fx_err)) {
        return fail("failed building v6 fixture for b2 self-test");
    }
    if (q.add_files({zlaf::studio::path_to_u8(v5_path), zlaf::studio::path_to_u8(fx.album_path)}) < 3) {
        return fail("failed queuing v5 + v6 album tracks");
    }
    p.queue_changed();
    p.set_volume_percent(0);
    p.set_output_routing("__null__", "Headless Null Sink", false);

    std::atomic<int> loaded_idx{-1};
    p.set_callbacks(zlaf::studio::PlayerCallbacks{
        .on_changed = []() {},
        .on_status = [](const std::string &) {},
        .on_job_failed = [](const std::string &) {},
        .on_track_loaded =
            [&](const zlaf::studio::QueueItem &, const zlaf::studio::TrackMetadataInfo &) {
                loaded_idx.store(p.current_index());
            },
    });
    auto play_and_wait = [&](int idx) -> bool {
        loaded_idx.store(-1);
        p.play_index(idx);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            disp.drain();
            if (loaded_idx.load() == idx && p.has_loaded_track() && p.current_index() == idx) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        disp.drain();
        return p.has_loaded_track() && p.current_index() == idx;
    };

    // Load v5 track (index 0) and inspect UI readout
    if (!play_and_wait(0)) {
        p.shutdown();
        return fail("timed out loading v5 sample track");
    }
    push_now_playing(ui, p, np_art);
    const std::string v5_codec = ss(ui.get_now_playing_codec());
    const std::string v5_metrics = ss(ui.get_now_playing_metrics());
    if (v5_codec.empty() || v5_codec.find("7ZLAF") == std::string::npos ||
        v5_metrics.empty() || v5_metrics.find("Audio:") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED (0.0.7.0-b4): v5 codec='%s' metrics='%s'\n",
                     v5_codec.c_str(), v5_metrics.c_str());
        p.shutdown();
        return 1;
    }

    // Load v6 album virtual track (index 1) and verify update + v6 fields
    if (!play_and_wait(1)) {
        p.shutdown();
        return fail("timed out loading v6 album track 1");
    }
    push_now_playing(ui, p, np_art);
    const std::string v6_codec_1 = ss(ui.get_now_playing_codec());
    const std::string v6_metrics_1 = ss(ui.get_now_playing_metrics());
    if (v6_codec_1.empty() || v6_codec_1.find("7ZLAF v6") == std::string::npos ||
        v6_codec_1.find("ZCK v6") == std::string::npos ||
        v6_codec_1.find("Album ") == std::string::npos ||
        v6_metrics_1.find("Audio:") == std::string::npos ||
        v6_codec_1 == v5_codec) {
        std::fprintf(stderr, "SELF-TEST FAILED (0.0.7.0-b4): v6 t1 codec='%s' metrics='%s'\n",
                     v6_codec_1.c_str(), v6_metrics_1.c_str());
        p.shutdown();
        return 1;
    }

    // Advance to v6 album track 2 (index 2) and confirm codec readout updates
    if (!play_and_wait(2)) {
        p.shutdown();
        return fail("timed out loading v6 album track 2");
    }
    push_now_playing(ui, p, np_art);
    const std::string v6_codec_2 = ss(ui.get_now_playing_codec());
    if (v6_codec_2 == v6_codec_1 || v6_codec_2.find("Album 2/") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED (0.0.7.0-b4): v6 t2 did not update codec='%s' (was '%s')\n",
                     v6_codec_2.c_str(), v6_codec_1.c_str());
        p.shutdown();
        return 1;
    }
    p.stop();
    disp.drain();

    // 4. Verify 6-stage encoding stepper advances across all 6 stages and finishes all state == 2
    EncodePipelineState pipe_state;
    reset_encode_telemetry(ui, "Encoding test...", &pipe_state, EncodePipelineMode::PerFile);
    if (!ui.get_encode_stages() || ui.get_encode_stages()->row_count() != 6) {
        return fail("encode_stages must have 6 pills");
    }
    p.encoder_log().clear();
    const struct {
        zlaf_encode_phase_t phase;
        float prog;
        const char *msg;
        int expect_stage;
    } seq[] = {
        {ZLAF_PHASE_PROBE, 0.0f, "Probe complete", 0},
        {ZLAF_PHASE_CONFIG, 0.05f, "Config ready", 1},
        {ZLAF_PHASE_STREAM, 0.25f, "LPC + LMS", 1},
        {ZLAF_PHASE_STREAM, 0.65f, "Rice + LZMA2", 2},
        {ZLAF_PHASE_METADATA_ART, 0.85f, "Tags & Art", 3},
        {ZLAF_PHASE_VERIFY, 0.92f, "SHA-256 Verify", 4},
        {ZLAF_PHASE_PUBLISH, 1.0f, "Publish", 5},
    };
    for (const auto &step : seq) {
        zlaf_encode_progress_event_t ev{};
        ev.struct_size = sizeof(ev);
        ev.phase = step.phase;
        ev.progress_01 = step.prog;
        copy_tag_field(ev.message, sizeof(ev.message), step.msg);
        p.encoder_log().push_event(&ev);
        drain_encoder_log_to_ui_basic(ui, p, pipe_state);
        if (pipe_state.active_stage != step.expect_stage) {
            std::fprintf(stderr, "SELF-TEST FAILED (0.0.7.0-b4): expected stage %d got %d for '%s'\n",
                         step.expect_stage, pipe_state.active_stage, step.msg);
            return 1;
        }
        const auto pill = ui.get_encode_stages()->row_data(static_cast<size_t>(step.expect_stage));
        if (!pill || pill->state != 1) {
            return fail("active encode stage pill must have state == 1");
        }
    }
    // Simulate completion drain + final summary preservation
    zlaf_encode_progress_event_t trailing{};
    trailing.struct_size = sizeof(trailing);
    trailing.phase = ZLAF_PHASE_PUBLISH;
    trailing.progress_01 = 1.0f;
    copy_tag_field(trailing.message, sizeof(trailing.message), "Trailing publish event");
    p.encoder_log().push_event(&trailing);
    drain_encoder_log_to_ui_basic(ui, p, pipe_state);
    ui.set_encode_stages(make_encode_stage_model(pipe_state.mode, 5, true, false));
    ui.set_encode_progress(100.0f);
    ui.set_encode_progress_label(slint::SharedString("Final Summary OK"));
    for (size_t i = 0; i < 6; ++i) {
        const auto pill = ui.get_encode_stages()->row_data(i);
        if (!pill || pill->state != 2) {
            return fail("completed encode_stages must all have state == 2");
        }
    }
    if (ss(ui.get_encode_progress_label()) != "Final Summary OK" || p.encoder_log().has_pending()) {
        return fail("completion drain did not preserve final summary or left pending events");
    }

    p.shutdown();
    return 0;
}

int self_test_b5(zlaf::slint_ui::StudioShell &ui, const std::filesystem::path &tmp_root) {
    auto fail = [](const char *msg) {
        std::fprintf(stderr, "SELF-TEST FAILED (0.0.7.0-b4): %s\n", msg);
        return 1;
    };

    // 1. Version identity & #70 single-'&' verification
    if (std::string_view(zlaf::studio::kStudioVersion) != "0.0.7.0-b4" ||
        ss(ui.get_version_label()) != "0.0.7.0-b4") {
        return fail("Studio version identity mismatch (expected 0.0.7.0-b4)");
    }
    const std::string_view changes(zlaf::studio::kStudioPreviewChanges);
    if (!changes.starts_with("0.0.7.0-b4:") ||
        changes.find("0.0.7.0-b2:") == std::string_view::npos ||
        changes.find("0.0.6.2-b5:") == std::string_view::npos) {
        return fail("kStudioPreviewChanges must start with 0.0.7.0-b4: and retain 0.0.7.0-b2: and 0.0.6.2-b5:");
    }
    if (changes.find("Windows SPTD & Linux SG_IO") == std::string_view::npos ||
        changes.find("Windows SPTD && Linux SG_IO") != std::string_view::npos) {
        return fail("#70 regression: Beta 3 history must use single '&' ('Windows SPTD & Linux SG_IO')");
    }

    // 2. #72 exact b2 Blurred album art background wording
    constexpr std::string_view kExpectedBlurText =
        "Show current track artwork in soft focus behind workspace pages and full-screen view while keeping dynamic colour theming.";
    if (ss(ui.get_appearance_blur_info_text()) != kExpectedBlurText) {
        return fail("#72: appearance.blur info-text does not match exact b2 sentence");
    }

    // 3. #73 System info header row title
    if (ss(ui.get_sys_info_header_text()) != "Local hardware & audio inventory") {
        return fail("#73: sys-info header text mismatch");
    }

    // 4. #74 Single-press pinned-popup coordinate hit-probing state machine
    ui.invoke_settings_info_close();
    ui.invoke_settings_info_open(slint::SharedString("alpha"), slint::SharedString("Alpha helper"), true);
    ui.invoke_settings_info_set_icon_rect(40.0f, 100.0f, 18.0f, 18.0f);
    if (!ui.get_settings_info_active_pinned() || ss(ui.get_settings_info_active_key()) != "alpha") {
        return fail("#74: failed pinning initial info popup");
    }
    // Outside press -> probe misses, finish-probe dismisses without suppress-hover-key
    const int seq_before = ui.get_settings_info_probe_seq();
    ui.invoke_settings_info_probe(200.0f, 200.0f, 0.0f, 400.0f);
    if (ui.get_settings_info_probe_seq() != seq_before + 1 || ui.get_settings_info_probe_matched()) {
        return fail("#74: outside press should increment probe-seq with probe-matched=false");
    }
    ui.invoke_settings_info_finish_probe();
    if (ui.get_settings_info_active_pinned() || !ss(ui.get_settings_info_active_key()).empty() ||
        !ss(ui.get_settings_info_suppress_key()).empty()) {
        return fail("#74: outside finish-probe must close popup without setting suppress-hover-key");
    }
    // Same-icon press inside viewport -> closes immediately and sets suppress-hover-key
    ui.invoke_settings_info_open(slint::SharedString("alpha"), slint::SharedString("Alpha helper"), true);
    ui.invoke_settings_info_set_icon_rect(40.0f, 100.0f, 18.0f, 18.0f);
    ui.invoke_settings_info_probe(48.0f, 108.0f, 0.0f, 400.0f);
    if (ui.get_settings_info_active_pinned() || !ui.get_settings_info_probe_matched() ||
        ss(ui.get_settings_info_suppress_key()) != "alpha") {
        return fail("#74: same-icon press inside viewport must dismiss and set suppress-hover-key");
    }
    // Same-icon coords outside viewport [150, 400) -> not treated as same-icon match
    ui.invoke_settings_info_open(slint::SharedString("alpha"), slint::SharedString("Alpha helper"), true);
    ui.invoke_settings_info_set_icon_rect(40.0f, 100.0f, 18.0f, 18.0f);
    ui.invoke_settings_info_probe(48.0f, 108.0f, 150.0f, 400.0f);
    if (ui.get_settings_info_probe_matched()) {
        return fail("#74: press outside [viewport-top, viewport-bottom) must not match same-icon shortcut");
    }
    ui.invoke_settings_info_finish_probe();
    ui.invoke_settings_info_close();

    // 5. 4-tap Developer Mode unlock tracker, persisted SettingsStore keys & reset
    DevModeTapTracker tracker;
    const auto t0 = std::chrono::steady_clock::now();
    if (tracker.register_tap(false, t0).unlocked ||
        !tracker.register_tap(false, t0 + std::chrono::milliseconds(400)).message.starts_with("2 more taps")) {
        return fail("DevMode tap 1-2 feedback mismatch");
    }
    const auto tap3 = tracker.register_tap(false, t0 + std::chrono::milliseconds(800));
    if (tap3.unlocked || !tap3.message.starts_with("1 more tap")) {
        return fail("DevMode tap 3 feedback mismatch");
    }
    // Exceed 2500 ms window -> streak resets to tap 1
    const auto reset_tap = tracker.register_tap(false, t0 + std::chrono::milliseconds(3500));
    if (reset_tap.unlocked || !reset_tap.message.empty()) {
        return fail("DevMode tap window > 2500 ms must reset streak");
    }
    (void)tracker.register_tap(false, t0 + std::chrono::milliseconds(3900));
    (void)tracker.register_tap(false, t0 + std::chrono::milliseconds(4200));
    const auto tap4 = tracker.register_tap(false, t0 + std::chrono::milliseconds(4500));
    if (!tap4.unlocked || tap4.message != "Developer options enabled.") {
        return fail("DevMode tap 4 within 2500 ms must unlock Developer options");
    }
    if (tracker.register_tap(true, t0 + std::chrono::milliseconds(4600)).unlocked) {
        return fail("DevMode tap while already enabled must not re-unlock");
    }

    const auto dev_settings_path = tmp_root / "dev_mode_settings.json";
    {
        zlaf::studio::SettingsStore store(dev_settings_path, false);
        if (store.get_developer_enabled() || store.get_v7_encoders_enabled() ||
            store.get_v7_chunk_ms() != 0 || store.get_v7_decode_workers() != 0) {
            return fail("Developer Mode / V7 defaults must be off / Auto (0)");
        }
        store.set_developer_enabled(true);
        store.set_v7_encoders_enabled(true);
        store.set_v7_chunk_ms(2000);
        store.set_v7_decode_workers(4);
        store.save();
        store.set_string("conversion/encoder_backend", ZLAF_BACKEND_V7_CHUNKED);
        store.save();
        sync_developer_ui_from_store(ui, store);
        if (!ui.get_developer_mode_enabled() || !ui.get_v7_encoders_enabled() ||
            !ui.get_v7_backend_selected() ||
            ui.get_v7_chunk_ms_index() != 1 || ui.get_v7_decode_workers_index() != 3) {
            return fail("sync_developer_ui_from_store did not mirror persisted V7 settings");
        }

        // Invalid values normalize to Auto (0)
        store.set_v7_chunk_ms(999);
        store.set_v7_decode_workers(3);
        if (store.get_v7_chunk_ms() != 0 || store.get_v7_decode_workers() != 0) {
            return fail("invalid V7 chunk/worker settings must normalize to 0 (Auto)");
        }
        store.set_v7_chunk_ms(8000);
        store.set_v7_decode_workers(8);
        store.save();
    }
    {
        zlaf::studio::SettingsStore reloaded(dev_settings_path, false);
        if (!reloaded.get_developer_enabled() || !reloaded.get_v7_encoders_enabled() ||
            reloaded.get_v7_chunk_ms() != 8000 || reloaded.get_v7_decode_workers() != 8) {
            return fail("Developer Mode / V7 settings did not persist across reload");
        }
        reloaded.set_developer_enabled(false);
        if (reloaded.get_v7_encoders_enabled()) {
            return fail("get_v7_encoders_enabled() must return false when developer/enabled is false");
        }
        reloaded.set_developer_enabled(true);
        reloaded.reset_developer_options();
        reloaded.save();
        ui.set_settings_category_index(8);
        sync_developer_ui_from_store(ui, reloaded);
        if (reloaded.get_developer_enabled() || reloaded.get_v7_encoders_enabled() ||
            reloaded.get_v7_chunk_ms() != 0 || reloaded.get_v7_decode_workers() != 0 ||
            ui.get_developer_mode_enabled() || ui.get_v7_encoders_enabled() ||
            ui.get_v7_backend_selected() ||
            ui.get_settings_category_index() != 0) {
            return fail("reset_developer_options + UI sync did not clear all Dev/V7 flags and tab 8");
        }
    }

    return 0;
}

int self_test_ui_v6(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::slint_bridge::ShellModel &model,
    const std::filesystem::path &tmp_root
) {
    const auto fail = [](const std::string &msg) -> int {
        std::fprintf(stderr, "SELF-TEST FAILED (ui-v6): %s\n", msg.c_str());
        return 1;
    };
    const auto lum8 = [](const slint::Color &c) -> int {
        return (299 * static_cast<int>(c.red()) + 587 * static_cast<int>(c.green()) +
                114 * static_cast<int>(c.blue())) /
               1000;
    };
    const auto contrast_ok = [&](const slint::Color &fg, const slint::Color &face) -> bool {
        const int lf = lum8(fg);
        const int lb = lum8(face);
        if (std::abs(lf - lb) < 80) {
            return false;
        }
        return (lb < 140) ? (lf > lb) : (lf < lb);
    };
    const auto ss_of = [](const slint::SharedString &s) -> std::string {
        return s.data() ? std::string(s.data()) : std::string{};
    };
    const auto same_rgb = [](const slint::Color &a, const slint::Color &b) -> bool {
        return a.red() == b.red() && a.green() == b.green() && a.blue() == b.blue();
    };
    const auto circ_hue_dist = [](float a, float b) -> float {
        const float d = std::fabs(a - b);
        return std::min(d, 1.0f - d);
    };

    struct ThemeCase {
        const char *id;
        bool expect_dark;
    };
    static constexpr std::array<ThemeCase, 4> kThemes = {{
        {"dark", true},
        {"light", false},
        {"extra-dark", true},
        {"extra-light", false},
    }};
    static constexpr std::array<std::pair<const char *, zlaf::slint_v6::V6DemoPalette>, 4> kPalettes = {{
        {"Sunset", zlaf::slint_v6::V6DemoPalette::Sunset},
        {"Teal", zlaf::slint_v6::V6DemoPalette::Teal},
        {"Magenta", zlaf::slint_v6::V6DemoPalette::Magenta},
        {"Green", zlaf::slint_v6::V6DemoPalette::Green},
    }};

    /* 1. All 4 themes: persistence, polarity, contrast, and mini player routing */
    auto mini = zlaf::slint_ui::MiniPlayerWindow::create();
    for (const auto &tc : kThemes) {
        ui.invoke_apply_color_theme(slint::SharedString(tc.id));
        if (model.color_theme() != tc.id) {
            return fail(std::string("theme not persisted in model: ") + tc.id);
        }
        {
            zlaf::slint_bridge::ShellModel reloaded(model.settings_path, false);
            if (reloaded.color_theme() != tc.id) {
                return fail(std::string("theme did not reload from disk: ") + tc.id);
            }
        }
        if (ui.get_theme_is_dark() != tc.expect_dark) {
            return fail(std::string("theme_is_dark mismatch for ") + tc.id);
        }
        if (ui.get_dynamic_palette_on()) {
            return fail(std::string("dynamic_palette_on should be false after applying theme ") + tc.id);
        }
        const slint::Color face = ui.get_button_face();
        const slint::Color fg = ui.get_button_fg();
        const int face_lum = lum8(face);
        if (tc.expect_dark && face_lum >= 95) {
            return fail(std::string(tc.id) + " button_face too bright: lum=" + std::to_string(face_lum));
        }
        if (!tc.expect_dark && face_lum <= 160) {
            return fail(std::string(tc.id) + " button_face too dark: lum=" + std::to_string(face_lum));
        }
        if (!contrast_ok(fg, face)) {
            return fail(std::string(tc.id) + " button_fg/button_face contrast failed");
        }
        mini->invoke_apply_color_theme(slint::SharedString(tc.id));
        if (ss_of(mini->get_color_theme()) != tc.id) {
            return fail(std::string("mini player did not route theme ") + tc.id);
        }
    }

    /* 2. Sunset/Teal/Magenta/Green procedural covers shift art-tint hue across all 4 themes
     *    while keeping button_face polarity and exact RGB intact; clear restores neutral state. */
    std::array<ArtTint, 4> cover_tints{};
    for (size_t pi = 0; pi < kPalettes.size(); ++pi) {
        const auto png = zlaf::slint_v6::make_v6_cover_png(kPalettes[pi].second, 160, 160);
        if (png.empty()) {
            return fail(std::string("make_v6_cover_png returned empty for ") + kPalettes[pi].first);
        }
        zlaf::studio::RgbaImageBuffer rgba;
        if (!zlaf::studio::platform::decode_image_bytes_rgba(png, rgba)) {
            return fail(std::string("failed to decode cover png for ") + kPalettes[pi].first);
        }
        cover_tints[pi] = sample_art_tint(rgba);
        if (!cover_tints[pi].valid) {
            return fail(std::string("sample_art_tint invalid for ") + kPalettes[pi].first);
        }
    }
    for (const auto &tc : kThemes) {
        ui.invoke_apply_color_theme(slint::SharedString(tc.id));
        const slint::Color base_face = ui.get_button_face();
        std::array<float, 4> applied_hues{};
        for (size_t pi = 0; pi < kPalettes.size(); ++pi) {
            paint_art_tint(ui, cover_tints[pi], tc.expect_dark);
            if (!ui.get_dynamic_palette_on()) {
                return fail(std::string("dynamic_palette_on not set for ") + kPalettes[pi].first + " on " + tc.id);
            }
            const slint::Color tinted_face = ui.get_button_face();
            if (!same_rgb(tinted_face, base_face)) {
                return fail(std::string("art-tint overwrote button_face on ") + tc.id);
            }
            const int face_lum = lum8(tinted_face);
            if (tc.expect_dark && face_lum >= 95) {
                return fail(std::string("dark button polarity broken after art-tint on ") + tc.id);
            }
            if (!tc.expect_dark && face_lum <= 160) {
                return fail(std::string("light button polarity broken after art-tint on ") + tc.id);
            }
            const slint::Color active = ui.get_active_art_tint();
            float h = 0.f, s = 0.f, l = 0.f;
            rgb_to_hsl(active.red(), active.green(), active.blue(), h, s, l);
            applied_hues[pi] = h;
        }
        for (size_t i = 0; i < applied_hues.size(); ++i) {
            for (size_t j = i + 1; j < applied_hues.size(); ++j) {
                if (circ_hue_dist(applied_hues[i], applied_hues[j]) < 0.05f) {
                    return fail(
                        std::string("art-tint hues too close on ") + tc.id + ": " +
                        kPalettes[i].first + " vs " + kPalettes[j].first
                    );
                }
            }
        }
        const slint::Color none{};
        ui.invoke_apply_art_tint(false, none, none, none);
        if (ui.get_dynamic_palette_on()) {
            return fail(std::string("apply_art_tint(false) did not clear dynamic_palette_on on ") + tc.id);
        }
    }

    /* 3. V6 album grouping, pluralization, search, sort, no-artwork honesty & callbacks */
    const auto v6_dir = tmp_root / "ui_v6_fx";
    std::string fx_err;
    zlaf::slint_v6::V6MultiAlbumFixture sunset_fx;
    if (!zlaf::slint_v6::build_v6_screenshot_library_fixture(v6_dir / "sunset", "sunset", sunset_fx, fx_err)) {
        return fail("sunset fixture build failed: " + fx_err);
    }
    zlaf::studio::AudioQueue q;
    std::vector<std::string> track_strs;
    track_strs.reserve(sunset_fx.track_paths.size());
    for (const auto &p : sunset_fx.track_paths) {
        track_strs.push_back(zlaf::studio::path_to_u8(p));
    }
    if (q.add_files(track_strs) <= 0) {
        return fail("failed to add sunset fixture tracks to queue");
    }

    const auto groups = zlaf::slint_v6::build_v6_album_groups(q, 0, "", 0, false);
    if (groups.size() != 12) {
        return fail("expected 12 album groups, got " + std::to_string(groups.size()));
    }
    bool saw_6_tracks = false;
    bool saw_1_track = false;
    for (const auto &g : groups) {
        if (g.title == "Lossless Horizons") {
            if (g.track_count != 6 || g.count_label != "6 tracks" || !g.playing || g.cover_bytes.empty()) {
                return fail("Lossless Horizons group metadata/pluralization/cover mismatch");
            }
            saw_6_tracks = true;
        } else if (g.track_count == 1 && g.count_label == "1 track") {
            saw_1_track = true;
        }
    }
    if (!saw_6_tracks || !saw_1_track) {
        return fail("expected both '6 tracks' and '1 track' pluralization labels");
    }

    const auto filtered = zlaf::slint_v6::build_v6_album_groups(q, 0, "lossless", 0, false);
    if (filtered.size() != 1 || filtered[0].title != "Lossless Horizons") {
        return fail("search filter for 'lossless' failed");
    }
    const auto by_track_search = zlaf::slint_v6::build_v6_music_sections(q, 0, "Prism Contiguity", 0);
    if (by_track_search.size() != 1 || by_track_search[0].album.title != "Lossless Horizons" ||
        by_track_search[0].tracks.size() != 1) {
        return fail("music section track-level search filter failed");
    }
    const auto by_album_track_search = zlaf::slint_v6::build_v6_album_groups(q, 0, "Prism Contiguity", 0, false);
    if (by_album_track_search.size() != 1 || by_album_track_search[0].title != "Lossless Horizons") {
        return fail("album group track-level search filter failed");
    }

    // Duplicate "Unknown Album" normalization + Unknown Artist / Unknown Genre grouping
    {
        zlaf::studio::AudioQueue q_unknown;
        zlaf::studio::QueueItem u1;
        u1.title = "Messy Demo One";
        u1.artist = "Alice";
        u1.album = "   ";
        u1.duration_sec = 123.0;
        zlaf::studio::QueueItem u2;
        u2.title = "Demo Two";
        u2.artist = "  alice  ";
        u2.album = "  unknown   Album ";
        u2.duration_sec = 45.0;
        zlaf::studio::QueueItem u3;
        u3.title = "Mystery Song";
        u3.artist = "";
        u3.album = "";
        u3.duration_sec = 60.0;
        q_unknown.items = {u1, u2, u3};

        const auto ug = zlaf::slint_v6::build_v6_album_groups(q_unknown, -1, "", 0, false);
        if (ug.size() != 1 || ug[0].title != "Unknown Album" || ug[0].track_count != 3) {
            return fail("expected single normalized 'Unknown Album' group with 3 tracks");
        }
        const auto m_search = zlaf::slint_v6::build_v6_music_sections(q_unknown, -1, "Messy", 0);
        if (m_search.size() != 1 || m_search[0].tracks.size() != 1 ||
            m_search[0].tracks[0].title != "Messy Demo One") {
            return fail("Music view live search for 'Messy' did not filter to 1 matching track");
        }
        const auto art_groups = zlaf::slint_v6::build_v6_artist_groups(
            zlaf::slint_v6::build_v6_album_groups(q, 0, "", 0, false), ""
        );
        if (art_groups.empty() || art_groups.size() < 2) {
            return fail("build_v6_artist_groups expected multiple artist groups");
        }
        const auto gen_groups = zlaf::slint_v6::build_v6_genre_groups(
            zlaf::slint_v6::build_v6_album_groups(q, 0, "", 0, false), ""
        );
        if (gen_groups.empty() || gen_groups.size() < 2) {
            return fail("build_v6_genre_groups expected multiple genre groups");
        }
        const auto drill = zlaf::slint_v6::filter_v6_albums_by_group(
            zlaf::slint_v6::build_v6_album_groups(q, 0, "", 0, false),
            "artist",
            "neon relay",
            ""
        );
        if (drill.size() != 1 || drill[0].title != "Night Drive") {
            return fail("filter_v6_albums_by_group artist drilldown failed");
        }

        // Playlist discovery + search filtering
        const auto pl_dir = v6_dir / "pl_discovery";
        std::filesystem::create_directories(pl_dir);
        const auto pl_path = pl_dir / "Night_Mix.zlafpl";
        const auto m3u_path = pl_dir / "Ambient_Set.m3u8";
        std::string pl_err;
        if (!q_unknown.save_playlist(zlaf::studio::path_to_u8(pl_path), "Night Mix", &pl_err) ||
            !q_unknown.save_playlist(zlaf::studio::path_to_u8(m3u_path), "Ambient Set", &pl_err)) {
            return fail("playlist fixture save failed: " + pl_err);
        }
        const auto found_pls = zlaf::slint_v6::discover_v6_playlists(
            zlaf::studio::AudioQueue{},
            {zlaf::studio::path_to_u8(pl_dir)},
            {},
            ""
        );
        if (found_pls.size() != 2) {
            return fail("discover_v6_playlists expected 2 playlists, got " + std::to_string(found_pls.size()));
        }
        const auto filtered_pls = zlaf::slint_v6::discover_v6_playlists(
            zlaf::studio::AudioQueue{},
            {zlaf::studio::path_to_u8(pl_dir)},
            {},
            "night"
        );
        if (filtered_pls.size() != 1 || filtered_pls[0].name != "Night Mix") {
            return fail("discover_v6_playlists search filter failed");
        }
    }

    const auto by_count = zlaf::slint_v6::build_v6_album_groups(q, 0, "", 4, false);
    if (by_count.empty() || by_count[0].track_count != 6) {
        return fail("sort_mode=4 (track count desc) did not place 6-track album first");
    }
    const auto empty_concept = zlaf::slint_v6::build_v6_album_groups(zlaf::studio::AudioQueue{}, -1, "", 0, true);
    if (empty_concept.empty() || !empty_concept[0].concept_sample) {
        return fail("concept preview did not return concept_sample=true items");
    }

    zlaf::slint_v6::V6MultiAlbumFixture no_art_fx;
    if (!zlaf::slint_v6::build_v6_screenshot_library_fixture(v6_dir / "no_art", "no-artwork", no_art_fx, fx_err)) {
        return fail("no-artwork fixture build failed: " + fx_err);
    }
    zlaf::studio::AudioQueue q_no_art;
    std::vector<std::string> no_art_strs;
    no_art_strs.reserve(no_art_fx.track_paths.size());
    for (const auto &p : no_art_fx.track_paths) {
        no_art_strs.push_back(zlaf::studio::path_to_u8(p));
    }
    q_no_art.add_files(no_art_strs);
    const auto no_art_groups = zlaf::slint_v6::build_v6_album_groups(q_no_art, 0, "", 0, false);
    if (no_art_groups.empty()) {
        return fail("no-artwork fixture yielded no album groups");
    }
    for (const auto &g : no_art_groups) {
        if (!g.cover_bytes.empty()) {
            return fail("no-artwork track must not fabricate cover bytes");
        }
    }

    ui.set_library_search_query(slint::SharedString(""));
    ui.set_library_sort_index(0);
    ui.set_library_concept_preview_enabled(false);
    ui.set_selected_album_tile(0);
    push_queue_to_ui(ui, q, 0);
    const auto model_tiles = ui.get_library_albums();
    if (!model_tiles || model_tiles->row_count() != 12) {
        return fail("push_queue_to_ui did not populate 12 LibraryAlbumTile entries");
    }
    const auto enriched_rows = ui.get_queue_rows();
    if (!enriched_rows || enriched_rows->row_count() != 17) {
        return fail("push_queue_to_ui expected 6 virtual + 11 single = 17 QueueTableRow entries");
    }
    if (const auto single_row = enriched_rows->row_data(6)) {
        if (ss_of(single_row->file_name) != "Night Drive" ||
            ss_of(single_row->album_label) != "Night Drive" ||
            ss_of(single_row->artist) != "Neon Relay" ||
            ss_of(single_row->badge_text) != "Single" ||
            ss_of(single_row->length).find(':') == std::string::npos) {
            return fail(
                "single-track push_queue_to_ui enrichment mismatch: title='" +
                ss_of(single_row->file_name) + "' album='" + ss_of(single_row->album_label) +
                "' artist='" + ss_of(single_row->artist) + "' badge='" +
                ss_of(single_row->badge_text) + "' len='" + ss_of(single_row->length) + "'"
            );
        }
    } else {
        return fail("missing QueueTableRow at index 6");
    }
    bool any_cover_decoded = false;
    for (size_t i = 0; i < model_tiles->row_count(); ++i) {
        if (const auto row = model_tiles->row_data(i); row && row->has_cover) {
            any_cover_decoded = true;
            break;
        }
    }
    if (!any_cover_decoded) {
        return fail("expected at least one decoded cover on LibraryAlbumTile model");
    }

    int selected_cb = -1;
    int activated_cb = -1;
    int sort_cb = -1;
    bool search_cb_fired = false;
    bool concept_cb_val = false;
    ui.on_request_select_album_tile([&](int idx) { selected_cb = idx; });
    ui.on_request_activate_album_tile([&](int idx) { activated_cb = idx; });
    ui.on_request_library_sort([&](int s) { sort_cb = s; });
    ui.on_library_search_edited([&](slint::SharedString) { search_cb_fired = true; });
    ui.on_request_toggle_concept_library_preview([&](bool on) { concept_cb_val = on; });
    ui.invoke_request_select_album_tile(2);
    ui.invoke_request_activate_album_tile(3);
    ui.invoke_request_library_sort(1);
    ui.invoke_library_search_edited(slint::SharedString("night"));
    ui.invoke_request_toggle_concept_library_preview(true);
    if (selected_cb != 2 || activated_cb != 3 || sort_cb != 1 || !search_cb_fired || !concept_cb_val) {
        return fail("V6 library callbacks did not fire with expected arguments");
    }

    /* 4. Round 3: backdrop toggle/blur across all 4 themes, all 15 procedural 256x256 covers
     *    with spatial detail + exact tint bins, and 256x256 wordmark-free emblem fallback. */
    {
        const auto hue_bin = [](float h) -> int {
            return std::clamp(static_cast<int>(h * 24.f), 0, 23);
        };
        struct TintBinExpect {
            const char *name;
            zlaf::slint_v6::V6DemoPalette palette;
            int expect_primary;
            int expect_secondary;
        };
        static constexpr std::array<TintBinExpect, 4> kTintBins = {{
            {"Sunset", zlaf::slint_v6::V6DemoPalette::Sunset, 1, 21},
            {"Teal", zlaf::slint_v6::V6DemoPalette::Teal, 11, 14},
            {"Magenta", zlaf::slint_v6::V6DemoPalette::Magenta, 21, 17},
            {"Green", zlaf::slint_v6::V6DemoPalette::Green, 8, 12},
        }};
        for (const auto &tb : kTintBins) {
            const auto png = zlaf::slint_v6::make_v6_cover_png(tb.palette);
            zlaf::studio::RgbaImageBuffer rgba;
            if (!zlaf::studio::platform::decode_image_bytes_rgba(png, rgba) ||
                rgba.width != 256 || rgba.height != 256) {
                return fail(std::string("cover decode/size failed for ") + tb.name);
            }
            const ArtTint t = sample_art_tint(rgba);
            if (!t.valid || !t.has_secondary) {
                return fail(std::string("expected primary+secondary tint for ") + tb.name);
            }
            const int pb = hue_bin(t.hue);
            const int sb = hue_bin(t.secondary_hue);
            if (pb != tb.expect_primary || sb != tb.expect_secondary) {
                return fail(
                    std::string(tb.name) + " hue bins mismatch: got " +
                    std::to_string(pb) + "/" + std::to_string(sb) +
                    " expected " + std::to_string(tb.expect_primary) + "/" +
                    std::to_string(tb.expect_secondary)
                );
            }
        }

        static constexpr std::array<zlaf::slint_v6::V6DemoPalette, 15> kAllPalettes = {{
            zlaf::slint_v6::V6DemoPalette::Sunset,
            zlaf::slint_v6::V6DemoPalette::Teal,
            zlaf::slint_v6::V6DemoPalette::Magenta,
            zlaf::slint_v6::V6DemoPalette::Green,
            zlaf::slint_v6::V6DemoPalette::NightDrive,
            zlaf::slint_v6::V6DemoPalette::NorthernLight,
            zlaf::slint_v6::V6DemoPalette::GlassTides,
            zlaf::slint_v6::V6DemoPalette::AnalogSkies,
            zlaf::slint_v6::V6DemoPalette::MorningFog,
            zlaf::slint_v6::V6DemoPalette::Evergreen,
            zlaf::slint_v6::V6DemoPalette::DesertBloom,
            zlaf::slint_v6::V6DemoPalette::CityPulse,
            zlaf::slint_v6::V6DemoPalette::OceanMind,
            zlaf::slint_v6::V6DemoPalette::AutumnPaths,
            zlaf::slint_v6::V6DemoPalette::SilentPeaks,
        }};
        for (size_t i = 0; i < kAllPalettes.size(); ++i) {
            const auto png = zlaf::slint_v6::make_v6_cover_png(kAllPalettes[i]);
            zlaf::studio::RgbaImageBuffer rgba;
            if (!zlaf::studio::platform::decode_image_bytes_rgba(png, rgba) ||
                rgba.width != 256 || rgba.height != 256) {
                return fail("palette index " + std::to_string(i) + " failed 256x256 decode");
            }
            double grad_sum = 0.0;
            size_t grad_count = 0;
            for (uint32_t y = 0; y + 1 < rgba.height; y += 2) {
                const uint8_t *row = rgba.pixels.data() + static_cast<size_t>(y) * rgba.stride;
                const uint8_t *row_d = rgba.pixels.data() + static_cast<size_t>(y + 1) * rgba.stride;
                for (uint32_t x = 0; x + 1 < rgba.width; x += 2) {
                    const uint8_t *p = row + static_cast<size_t>(x) * 4u;
                    const uint8_t *px = row + static_cast<size_t>(x + 1) * 4u;
                    const uint8_t *py = row_d + static_cast<size_t>(x) * 4u;
                    const int dx = std::abs(int(p[0]) - int(px[0])) +
                                   std::abs(int(p[1]) - int(px[1])) +
                                   std::abs(int(p[2]) - int(px[2]));
                    const int dy = std::abs(int(p[0]) - int(py[0])) +
                                   std::abs(int(p[1]) - int(py[1])) +
                                   std::abs(int(p[2]) - int(py[2]));
                    grad_sum += (dx + dy) / 6.0;
                    ++grad_count;
                }
            }
            const double avg_grad = grad_count > 0 ? (grad_sum / static_cast<double>(grad_count)) : 0.0;
            if (avg_grad < 0.8) {
                return fail("palette index " + std::to_string(i) + " gradient too low: " + std::to_string(avg_grad));
            }
        }

        /* Backdrop toggle + blur (0/8/24) across all 4 themes keeping art-tint active when off */
        zlaf::studio::RgbaImageBuffer sunset_rgba;
        const auto sunset_png = zlaf::slint_v6::make_v6_cover_png(zlaf::slint_v6::V6DemoPalette::Sunset);
        if (!zlaf::studio::platform::decode_image_bytes_rgba(sunset_png, sunset_rgba)) {
            return fail("failed to decode Sunset cover for backdrop test");
        }
        const ArtTint sunset_tint = sample_art_tint(sunset_rgba);
        NowPlayingArtwork art_r3;
        art_r3.ensure_fallback();
        if (art_r3.fallback.size().width != 256 || art_r3.fallback.size().height != 256) {
            return fail(
                "default fallback art expected 256x256 emblem, got " +
                std::to_string(art_r3.fallback.size().width) + "x" +
                std::to_string(art_r3.fallback.size().height)
            );
        }
        art_r3.art_rgba = sunset_rgba;
        art_r3.tint = sunset_tint;
        for (const auto &tc : kThemes) {
            ui.invoke_apply_color_theme(slint::SharedString(tc.id));
            paint_art_tint(ui, sunset_tint, tc.expect_dark);
            ui.set_album_art_background(true);
            for (int blur_px : {0, 8, 24}) {
                ui.set_glass_blur(blur_px);
                art_r3.refresh_main_backdrop(ui, true, blur_px, blur_px == 0);
                if (!ui.get_main_has_art_backdrop() || !ui.get_art_backdrop_visible() ||
                    ui.get_main_art_backdrop().size().width <= 0 ||
                    !ui.get_dynamic_palette_on()) {
                    return fail(
                        std::string("backdrop/visible failed on ") + tc.id +
                        " blur=" + std::to_string(blur_px)
                    );
                }
            }
            ui.set_album_art_background(false);
            art_r3.refresh_main_backdrop(ui, false, 24);
            if (ui.get_main_has_art_backdrop() || ui.get_art_backdrop_visible() ||
                !ui.get_dynamic_palette_on()) {
                return fail(
                    std::string("album_art_background=false contract failed on ") + tc.id
                );
            }
        }
        /* Restore neutral clean state & verify no-artwork keeps has_track_art false */
        ui.set_album_art_background(true);
        ui.set_glass_blur(8);
        ui.set_now_playing_has_track_art(false);
        art_r3.art_rgba = {};
        art_r3.refresh_main_backdrop(ui, true, 8, true);
        art_r3.clear_tint(ui);
        if (ui.get_now_playing_has_track_art() || ui.get_main_has_art_backdrop() ||
            ui.get_art_backdrop_visible() || ui.get_dynamic_palette_on()) {
            return fail("no-artwork state left stale artwork, backdrop, or tint");
        }
    }

    ui.set_library_search_query(slint::SharedString(""));
    ui.set_library_sort_index(0);
    ui.set_library_concept_preview_enabled(false);
    ui.set_selected_album_tile(0);
    ui.invoke_apply_color_theme(slint::SharedString("dark"));
    return 0;
}

int self_test_v6_album_mode_e2e(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::slint_bridge::ShellModel &model,
    const std::filesystem::path &tmp_root
) {
    (void)model;
    const auto fail = [](const std::string &msg) -> int {
        std::fprintf(stderr, "SELF-TEST FAILED (v6-album-mode-e2e): %s\n", msg.c_str());
        return 1;
    };
    const auto circ_hue_dist = [](float a, float b) -> float {
        const float d = std::fabs(a - b);
        return std::min(d, 1.0f - d);
    };
    const auto same_rgb = [](const slint::Color &a, const slint::Color &b) -> bool {
        return a.red() == b.red() && a.green() == b.green() && a.blue() == b.blue();
    };
    const auto rgba_checksum = [](const zlaf::studio::RgbaImageBuffer &buf) -> uint64_t {
        uint64_t h = 1469598103934665603ULL;
        const size_t step = std::max<size_t>(4, (buf.pixels.size() / 4096) & ~size_t(3));
        for (size_t i = 0; i < buf.pixels.size(); i += step) {
            h = (h ^ buf.pixels[i]) * 1099511628211ULL;
        }
        return h;
    };

    struct QueuedUiDispatcher final : zlaf::studio::UiDispatcher {
        std::mutex mu;
        std::vector<std::move_only_function<void()>> pending;
        void post(std::move_only_function<void()> fn) override {
            std::lock_guard<std::mutex> lk(mu);
            pending.push_back(std::move(fn));
        }
        void drain() {
            std::vector<std::move_only_function<void()>> batch;
            {
                std::lock_guard<std::mutex> lk(mu);
                batch.swap(pending);
            }
            for (auto &fn : batch) {
                if (fn) fn();
            }
        }
    };

    const auto e2e_dir = tmp_root / "v6_album_mode_e2e";
    zlaf::slint_v6::V6MultiAlbumFixture fx;
    std::string fx_err;
    if (!zlaf::slint_v6::build_v6_screenshot_library_fixture(e2e_dir, "album-mode", fx, fx_err)) {
        return fail("album-mode fixture build failed: " + fx_err);
    }
    if (fx.primary_album_path.empty()) {
        return fail("album-mode fixture missing primary_album_path");
    }

    QueuedUiDispatcher disp;
    zlaf::studio::AudioQueue q;
    zlaf::studio::PlayerController p(&q, &disp);
    zlaf::studio::SettingsStore e2e_store(e2e_dir / "e2e_settings.json", false);
    p.bind_settings_store(&e2e_store);

    /* 1. 1 grouped LibraryAlbumTile ("6 tracks") vs 6 virtual QueueTableRows (Album #01..#06, contiguous connectors) */
    const int added = q.add_files({zlaf::studio::path_to_u8(fx.primary_album_path)});
    if (added != 6 || q.items.size() != 6) {
        return fail("expected 6 virtual tracks from Lossless_Horizons_Album.7zlaf, got " + std::to_string(q.items.size()));
    }

    ui.invoke_apply_color_theme(slint::SharedString("dark"));
    ui.set_album_art_background(true);
    ui.set_glass_blur(8);
    ui.set_library_search_query(slint::SharedString(""));
    ui.set_library_sort_index(0);
    ui.set_library_concept_preview_enabled(false);
    ui.set_selected_album_tile(0);
    ui.set_scrubber_album_mode(false);
    ui.set_mini_player_active(false);
    ui.set_full_screen_active(false);

    push_queue_to_ui(ui, q, 0);
    const auto tiles = ui.get_library_albums();
    if (!tiles || tiles->row_count() != 1) {
        return fail("expected 1 grouped LibraryAlbumTile, got " +
                    std::to_string(tiles ? tiles->row_count() : 0));
    }
    const auto tile0 = tiles->row_data(0);
    if (!tile0 || ss(tile0->title) != "Lossless Horizons" ||
        ss(tile0->count_label) != "6 tracks" || !tile0->has_cover || !tile0->playing) {
        return fail("grouped LibraryAlbumTile metadata/count_label ('6 tracks')/cover mismatch");
    }

    const auto qrows = ui.get_queue_rows();
    if (!qrows || qrows->row_count() != 6) {
        return fail("expected 6 virtual QueueTableRows, got " +
                    std::to_string(qrows ? qrows->row_count() : 0));
    }
    for (int i = 0; i < 6; ++i) {
        const auto row = qrows->row_data(static_cast<size_t>(i));
        char expect_badge[32];
        std::snprintf(expect_badge, sizeof(expect_badge), "Album #%02d", i + 1);
        const bool expect_prev = (i > 0);
        const bool expect_next = (i < 5);
        if (!row || !row->is_album_track ||
            ss(row->badge_text) != expect_badge ||
            row->connect_prev != expect_prev ||
            row->connect_next != expect_next ||
            ss(row->length).find(':') == std::string::npos) {
            return fail("virtual QueueTableRow #" + std::to_string(i + 1) +
                        " badge/connector/duration mismatch");
        }
    }

    /* 2. Play Track 1 on headless null sink -> toggle scrubber_album_mode(true) -> assert 6 monotonic markers */
    p.queue_changed();
    p.set_volume_percent(0);
    p.set_output_routing("__null__", "Headless Null Sink", false);

    NowPlayingArtwork np_art;
    np_art.allow_online = false;
    auto mini = zlaf::slint_ui::MiniPlayerWindow::create();

    auto refresh_e2e_ui = [&]() {
        push_queue_to_ui(ui, q, p.current_index());
        push_album_scrubber_state(ui, p);
        push_transport_readout(ui, p, false);
        push_now_playing(ui, p, np_art);
        sync_mini_player(*mini, ui, true, true);
    };

    std::atomic<int> loaded_idx{-1};
    p.set_callbacks(zlaf::studio::PlayerCallbacks{
        .on_changed = []() {},
        .on_status = [](const std::string &) {},
        .on_job_failed = [](const std::string &) {},
        .on_track_loaded =
            [&](const zlaf::studio::QueueItem &, const zlaf::studio::TrackMetadataInfo &) {
                loaded_idx.store(p.current_index());
            },
    });

    ui.on_request_toggle_scrubber_album_mode([&](bool album_mode) {
        ui.set_scrubber_album_mode(album_mode);
        push_album_scrubber_state(ui, p);
        push_transport_readout(ui, p, false);
        sync_mini_player(*mini, ui, false, false);
    });
    ui.on_request_jump_album_track([&](int track_vec_idx) {
        if (track_vec_idx < 0) return;
        p.jump_to_album_track(static_cast<uint32_t>(track_vec_idx));
        disp.drain();
        if (p.current_index() >= 0) {
            ui.set_selected_track(p.current_index());
        }
        np_art.cache_key.clear();
        refresh_e2e_ui();
    });
    ui.on_request_seek([&](float v) {
        if (p.has_loaded_track() && p.is_playing_album_container() && ui.get_scrubber_album_mode()) {
            p.seek_album_normalized(std::clamp(v / 1000.0f, 0.0f, 1.0f));
            disp.drain();
            if (p.current_index() >= 0) {
                ui.set_selected_track(p.current_index());
            }
            np_art.cache_key.clear();
            refresh_e2e_ui();
            return;
        }
        const double dur = p.current_meta().duration_sec;
        if (dur > 0.0) {
            p.seek_seconds(static_cast<int>(std::lround((v / 1000.0) * dur)));
            disp.drain();
            refresh_e2e_ui();
        }
    });
    ui.on_request_mini_player([&]() {
        ui.set_full_screen_active(false);
        ui.set_mini_player_active(true);
        sync_mini_player(*mini, ui, true, true);
    });
    ui.on_request_full_screen([&]() {
        if (ui.get_mini_player_active()) {
            ui.set_mini_player_active(false);
            ui.set_full_screen_active(true);
            return;
        }
        ui.set_full_screen_active(!ui.get_full_screen_active());
    });
    mini->on_request_full_screen([&]() {
        ui.set_mini_player_active(false);
        ui.set_full_screen_active(true);
    });
    mini->on_request_close([&]() {
        ui.set_mini_player_active(false);
        ui.set_full_screen_active(false);
    });

    auto cleanup_and_fail = [&](const std::string &msg) -> int {
        p.stop();
        p.shutdown();
        disp.drain();
        ui.set_scrubber_album_mode(false);
        ui.set_is_album_container(false);
        ui.set_mini_player_active(false);
        ui.set_full_screen_active(false);
        np_art.clear_tint(ui);
        ui.invoke_apply_color_theme(slint::SharedString("dark"));
        return fail(msg);
    };

    loaded_idx.store(-1);
    p.play_index(0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
        disp.drain();
        if (loaded_idx.load() == 0 && p.has_loaded_track() && p.current_index() == 0) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    disp.drain();
    if (!p.has_loaded_track() || p.current_index() != 0) {
        return cleanup_and_fail("timed out loading Track 1 on headless null sink");
    }
    if (p.is_playing() && !p.is_paused()) {
        p.toggle_play_pause();
    }
    refresh_e2e_ui();
    ui.invoke_request_toggle_scrubber_album_mode(true);

    if (!ui.get_is_album_container() || !ui.get_scrubber_album_mode() ||
        ui.get_scrubber_total_tracks() != 6 || ui.get_scrubber_active_track_number() != 1) {
        return cleanup_and_fail("Track 1 album scrubber state mismatch after toggling Album mode");
    }
    const auto markers = ui.get_scrubber_markers();
    if (!markers || markers->row_count() != 6) {
        return cleanup_and_fail("expected 6 AlbumScrubberMarkers");
    }
    float prev_end = 0.0f;
    for (size_t mi = 0; mi < 6; ++mi) {
        const auto m = markers->row_data(mi);
        if (!m || m->track_vec_index != static_cast<int>(mi) ||
            m->track_number != static_cast<int>(mi + 1) ||
            !(m->end_norm > m->start_norm) ||
            (mi == 0 && std::fabs(m->start_norm) > 0.001f) ||
            (mi > 0 && m->start_norm + 0.0005f < prev_end) ||
            (mi == 5 && std::fabs(m->end_norm - 1.0f) > 0.002f) ||
            m->active != (mi == 0)) {
            return cleanup_and_fail("AlbumScrubberMarker monotonicity/bounds failed at index " + std::to_string(mi));
        }
        prev_end = m->end_norm;
    }

    if (!ui.get_dynamic_palette_on() || !ui.get_now_playing_has_track_art() ||
        !ui.get_main_has_art_backdrop() || !ui.get_art_backdrop_visible()) {
        return cleanup_and_fail("Track 1 cover art did not activate Theme.art-tint and main_art_backdrop");
    }
    const slint::Color track1_tint = ui.get_active_art_tint();
    float h1 = 0.f, s1 = 0.f, l1 = 0.f;
    rgb_to_hsl(track1_tint.red(), track1_tint.green(), track1_tint.blue(), h1, s1, l1);
    const uint64_t track1_art_hash = rgba_checksum(np_art.art_rgba);

    /* 3. Jump via invoke_request_jump_album_track(2) to Track 3 -> per-track Teal cover hot-swaps art-tint & backdrop */
    ui.invoke_request_jump_album_track(2);
    if (p.is_playing() && !p.is_paused()) {
        p.toggle_play_pause();
    }
    if (p.current_index() != 2 || ui.get_scrubber_active_track_number() != 3 ||
        ss(ui.get_now_playing_title()) != "Prism Contiguity") {
        return cleanup_and_fail("invoke_request_jump_album_track(2) did not jump cleanly to Track 3 ('Prism Contiguity')");
    }
    const slint::Color track3_tint = ui.get_active_art_tint();
    float h3 = 0.f, s3 = 0.f, l3 = 0.f;
    rgb_to_hsl(track3_tint.red(), track3_tint.green(), track3_tint.blue(), h3, s3, l3);
    const uint64_t track3_art_hash = rgba_checksum(np_art.art_rgba);
    if (!ui.get_dynamic_palette_on() || same_rgb(track1_tint, track3_tint) ||
        circ_hue_dist(h1, h3) < 0.15f || track1_art_hash == track3_art_hash ||
        !ui.get_main_has_art_backdrop() || ui.get_main_art_backdrop().size().width <= 0) {
        return cleanup_and_fail("Track 3 custom cover override did not hot-swap Theme.art-tint hue and main_art_backdrop");
    }

    /* 4. Seek across track boundaries in Album mode (720.0f -> Track 5), then toggle Track mode & verify single-track bounds */
    ui.invoke_request_seek(720.0f);
    if (p.is_playing() && !p.is_paused()) {
        p.toggle_play_pause();
    }
    if (p.current_index() < 3 || ui.get_scrubber_active_track_number() < 4) {
        return cleanup_and_fail("Album-mode seek(720.0f) did not advance virtual track cursor past Track 3 (got index=" +
                                std::to_string(p.current_index()) + ")");
    }
    const int track_after_album_seek = p.current_index();
    const int track_num_after_album_seek = ui.get_scrubber_active_track_number();

    ui.invoke_request_toggle_scrubber_album_mode(false);
    if (ui.get_scrubber_album_mode() || !ui.get_is_album_container()) {
        return cleanup_and_fail("toggling scrubber back to Track mode failed");
    }
    const double single_dur = p.duration_seconds();
    const double total_album_dur = p.album_duration_seconds();
    if (!(single_dur > 0.2 && total_album_dur > single_dur * 4.5)) {
        return cleanup_and_fail("Track vs Album duration bounds invalid (single=" +
                                std::to_string(single_dur) + " album=" + std::to_string(total_album_dur) + ")");
    }
    ui.invoke_request_seek(0.0f);
    if (p.current_index() != track_after_album_seek || p.position_seconds() > 0.15) {
        return cleanup_and_fail("Track-mode seek(0.0f) escaped active virtual track bounds");
    }
    ui.invoke_request_seek(1000.0f);
    p.seek_seconds(999);
    disp.drain();
    refresh_e2e_ui();
    if (p.current_index() != track_after_album_seek ||
        p.position_seconds() > single_dur + 0.05) {
        return cleanup_and_fail("Track-mode upper seek escaped active virtual track bounds");
    }

    /* 5. Main -> MiniPlayerWindow -> Fullscreen -> Main state sync preserving album badge & Theme.art-tinted */
    ui.invoke_request_toggle_scrubber_album_mode(true);
    const std::string expected_badge =
        "Album \u00b7 " + std::to_string(track_num_after_album_seek) + "/6";

    // Main -> MiniPlayerWindow
    ui.invoke_request_mini_player();
    if (!ui.get_mini_player_active() || ui.get_full_screen_active() ||
        !mini->get_is_album_container() ||
        ss(mini->get_album_track_badge()) != expected_badge ||
        !mini->get_now_playing_has_artwork() ||
        !mini->get_dynamic_palette_on() ||
        !same_rgb(mini->get_active_art_tint(), ui.get_active_art_tint())) {
        return cleanup_and_fail(
            "Main -> MiniPlayerWindow sync failed: badge='" + ss(mini->get_album_track_badge()) +
            "' expected='" + expected_badge + "' mini_tinted=" +
            (mini->get_dynamic_palette_on() ? "1" : "0")
        );
    }

    // MiniPlayerWindow -> Fullscreen
    mini->invoke_request_full_screen();
    if (ui.get_mini_player_active() || !ui.get_full_screen_active() ||
        !ui.get_is_album_container() || !ui.get_scrubber_album_mode() ||
        ui.get_scrubber_total_tracks() != 6 || !ui.get_dynamic_palette_on()) {
        return cleanup_and_fail("MiniPlayerWindow -> Fullscreen sync lost album container or Theme.art-tinted state");
    }

    // Fullscreen -> Main
    ui.invoke_request_full_screen();
    sync_mini_player(*mini, ui, false, false);
    if (ui.get_mini_player_active() || ui.get_full_screen_active() ||
        !ui.get_is_album_container() ||
        ss(mini->get_album_track_badge()) != expected_badge ||
        !ui.get_dynamic_palette_on() || !mini->get_dynamic_palette_on()) {
        return cleanup_and_fail("Fullscreen -> Main sync lost album container, badge, or Theme.art-tinted state");
    }

    p.stop();
    p.shutdown();
    disp.drain();
    ui.set_scrubber_album_mode(false);
    ui.set_is_album_container(false);
    ui.set_mini_player_active(false);
    ui.set_full_screen_active(false);
    np_art.clear_tint(ui);
    ui.invoke_apply_color_theme(slint::SharedString("dark"));
    return 0;
}

int self_test_v6_library_folder_structure(zlaf::slint_ui::StudioShell &ui) {
    auto fail = [](const std::string &msg) {
        std::fprintf(stderr, "SELF-TEST FAILED (v6-library-folder-structure): %s\n", msg.c_str());
        return 1;
    };

    // 1. Verify theme-aware light/dark visualizer palette & MiniPlayerWindow dark-overlay isolation.
    {
        auto mini = zlaf::slint_ui::MiniPlayerWindow::create();
        ArtTint green_tint{};
        green_tint.valid = true;
        green_tint.hue = 0.34f;  // High-luminance green hue (stress test for >= 3:1 light contrast)
        green_tint.sat = 0.78f;
        green_tint.has_secondary = true;
        green_tint.secondary_hue = 0.50f;
        green_tint.secondary_sat = 0.80f;

        ui.set_full_screen_active(false);
        ui.invoke_apply_color_theme(slint::SharedString("light"));
        apply_visualizer_palette(ui, &*mini, green_tint, true);

        const float light_card_lum = color_rel_luminance(slint::Color::from_argb_encoded(0xFFDCECF8));
        const float ui_bar_lum = color_rel_luminance(ui.get_viz_bar_top());
        const float ui_rms_r_lum = color_rel_luminance(ui.get_viz_rms_r_color());
        const float ui_groove_lum = color_rel_luminance(ui.get_viz_meter_groove());
        const float mini_groove_lum = color_rel_luminance(mini->get_viz_meter_groove());
        const float mini_bar_lum = color_rel_luminance(mini->get_viz_bar_top());
        const float bar_contrast = (light_card_lum + 0.05f) / (ui_bar_lum + 0.05f);
        const float rms_contrast = (light_card_lum + 0.05f) / (ui_rms_r_lum + 0.05f);

        sync_mini_player(*mini, ui, false, false);
        const float mini_groove_after_sync = color_rel_luminance(mini->get_viz_meter_groove());

        ui.invoke_apply_color_theme(slint::SharedString("dark"));
        apply_visualizer_palette(ui, &*mini, ArtTint{}, true);

        if (bar_contrast < 3.0f || rms_contrast < 3.0f) {
            return fail("light-theme visualizer bars/RMS fell below 3:1 contrast against #dcecf8");
        }
        if (ui_groove_lum < 0.50f) {
            return fail("light-theme StudioShell viz_meter_groove was not light/recessed");
        }
        if (mini_groove_lum > 0.08f || mini_groove_after_sync > 0.08f || mini_bar_lum <= ui_bar_lum) {
            return fail("MiniPlayerWindow did not preserve its dark-overlay visualizer palette in light theme");
        }
    }

    // 2. Sandbox user-folder nested library structure test under temp_directory_path() + cleanup verification.
    const auto stamp = static_cast<long long>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    const std::filesystem::path tmp_dir =
        std::filesystem::temp_directory_path() /
        ("zlaf_v6_lib_folder_test_" + std::to_string(stamp));

    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);

    zlaf::slint_v6::V6LibraryFolderTestReport report{};
    std::string err;
    const bool ok = zlaf::slint_v6::run_v6_user_folder_library_structure_test(tmp_dir, report, err);
    const std::string md = zlaf::slint_v6::format_v6_library_folder_report_markdown(report);

    std::filesystem::remove_all(tmp_dir, ec);
    const bool still_exists = std::filesystem::exists(tmp_dir, ec);

    if (!ok || !report.ok) {
        return fail("run_v6_user_folder_library_structure_test failed: " +
                    (err.empty() ? report.error : err));
    }
    if (report.queued_tracks != 11) {
        return fail("expected queued_tracks == 11, got " + std::to_string(report.queued_tracks));
    }
    if (report.album_groups != 3) {
        return fail("expected album_groups == 3, got " + std::to_string(report.album_groups));
    }
    if (report.playlist_reloaded_tracks != 11) {
        return fail("expected playlist_reloaded_tracks == 11, got " +
                    std::to_string(report.playlist_reloaded_tracks));
    }
    if (report.hidden_files_found != 0) {
        return fail("expected hidden_files_found == 0, got " +
                    std::to_string(report.hidden_files_found));
    }
    if (md.empty()) {
        return fail("format_v6_library_folder_report_markdown returned empty report");
    }
    if (still_exists) {
        return fail("temporary library test folder still exists after cleanup: " +
                    zlaf::studio::path_to_u8(tmp_dir));
    }
    return 0;
}

int run_slint_self_test() {
    ScopedTempDir tmp;
    const auto settings_path = tmp.path / "self_test_settings.json";
    zlaf::slint_bridge::ShellModel model(settings_path, false);

    zlaf::studio::InlineUiDispatcher dispatcher;
    zlaf::studio::AudioQueue queue;
    zlaf::studio::PlayerController player(&queue, &dispatcher);
    zlaf::slint_bridge::VisualiserBridge viz(player);

    auto ui = zlaf::slint_ui::StudioShell::create();
    ui->set_version_label(slint::SharedString(model.version));
    ui->set_status_text(slint::SharedString("self-test"));
    ui->set_settings_path(slint::SharedString(zlaf::slint_bridge::path_display(model.settings_path)));
    ui->set_optical_drive_label(slint::SharedString("No optical drive"));
    apply_shell_min_size(*ui);
    bind_ui_scale(*ui, model);
    bind_color_theme(*ui, model);

    const int page_count = ui->get_page_count();
    if (page_count != 6) {
        std::fprintf(stderr, "SELF-TEST FAILED: expected 6 pages, got %d\n", page_count);
        return 1;
    }

    bool about_acked = false;
    bool manual_search_opened = false;
    bool settings_opened = false;
    bool changelog_opened = false;
    ui->on_request_about_slint([&]() { about_acked = true; });
    ui->on_request_manual_online_search([&]() { manual_search_opened = true; });
    ui->on_request_open_settings([&]() { settings_opened = true; });
    ui->on_request_changelog([&]() { changelog_opened = true; });
    ui->on_select_page([&](int index) {
        model.set_last_page(index);
        ui->set_status_text(slint::SharedString("page " + std::to_string(index)));
        viz.set_visualizer_wanted(index == 0);
    });
    ui->on_request_mini_player([&]() {
        ui->set_status_text(slint::SharedString("Mini player requested"));
    });
    ui->on_request_full_screen([&]() {
        ui->set_status_text(slint::SharedString("Full screen requested"));
    });

    for (int page = 0; page < page_count; ++page) {
        ui->invoke_go_to_page(page);
        if (ui->get_current_page() != page) {
            std::fprintf(stderr, "SELF-TEST FAILED: current-page=%d after go-to-page(%d)\n",
                         ui->get_current_page(), page);
            return 1;
        }
    }

    populate_about_texts(*ui);
    const std::string changelog_action(ui->get_changelog_action_label().data());
    if (changelog_action.find("change log") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED: changelog action missing (label='%s')\n",
                     changelog_action.c_str());
        return 1;
    }
    struct ReleaseScan {
        size_t rows = 0;
        size_t sections = 0;
        std::string first_heading;
        bool has_rc1 = false;
        bool has_slint_parity = false;
        bool has_classic_benchmark = false;
        bool has_classic = false;
        bool has_studio = false;
        bool duplicated_title = false;
        bool stale_upp = false;
    };
    auto scan_releases = [](const std::shared_ptr<slint::Model<zlaf::slint_ui::ReleaseNote>> &model) {
        ReleaseScan scan;
        if (!model) {
            return scan;
        }
        scan.rows = model->row_count();
        for (size_t i = 0; i < scan.rows; ++i) {
            const auto row = model->row_data(i);
            if (!row) {
                continue;
            }
            const std::string heading(row->heading.data());
            std::string notes;
            if (row->notes) {
                for (size_t n = 0; n < row->notes->row_count(); ++n) {
                    notes += std::string(row->notes->row_data(n).value_or(slint::SharedString()).data()) + "\n";
                }
            }
            if (i == 0) {
                scan.first_heading = heading;
            }
            scan.sections += row->section_title.empty() ? 0 : 1;
            scan.has_rc1 = scan.has_rc1 || heading == "0.0.6.0-rc1";
            scan.has_slint_parity = scan.has_slint_parity || notes.find("Slint parity") != std::string::npos;
            const bool classic = is_classic_version(heading);
            scan.has_classic = scan.has_classic || classic;
            scan.has_studio = scan.has_studio || !classic;
            if (heading == "v5.37" && !row->title.empty() &&
                std::string(row->meta.data()).starts_with("Benchmark:")) {
                scan.has_classic_benchmark = true;
            }
            scan.duplicated_title = scan.duplicated_title || heading.find("Full change log") != std::string::npos;
            scan.stale_upp = scan.stale_upp || notes.find("Ultimate++ (v2026") != std::string::npos ||
                             notes.find("unified Ultimate++") != std::string::npos;
        }
        return scan;
    };
    const ReleaseScan changelog_scan = scan_releases(ui->get_changelog_notes());
    if (changelog_scan.rows < 50 ||
        changelog_scan.first_heading != std::string_view(zlaf::studio::kStudioVersion) ||
        changelog_scan.sections < 2 || !changelog_scan.has_rc1 || !changelog_scan.has_slint_parity ||
        !changelog_scan.has_classic_benchmark || changelog_scan.duplicated_title) {
        std::fprintf(stderr, "SELF-TEST FAILED: full change log releases were not loaded (rows=%zu first='%s')\n",
                     changelog_scan.rows, changelog_scan.first_heading.c_str());
        return 1;
    }
    if (std::string(ui->get_changelog_summary().data()).find("v1.0") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED: change log summary missing classic range\n");
        return 1;
    }
    publish_changelog(*ui, 1);
    const ReleaseScan studio_scan = scan_releases(ui->get_changelog_notes());
    publish_changelog(*ui, 2);
    const ReleaseScan classic_scan = scan_releases(ui->get_changelog_notes());
    publish_changelog(*ui, 0);
    if (studio_scan.has_classic || !studio_scan.has_studio || classic_scan.has_studio ||
        !classic_scan.has_classic || classic_scan.sections != 1) {
        std::fprintf(stderr, "SELF-TEST FAILED: change log section filter\n");
        return 1;
    }
    const ReleaseScan about_scan = scan_releases(ui->get_about_history());
    if (about_scan.rows < 8 ||
        about_scan.first_heading != std::string_view(zlaf::studio::kStudioVersion) ||
        !about_scan.has_rc1 || about_scan.stale_upp) {
        std::fprintf(stderr, "SELF-TEST FAILED: About release history (rows=%zu first='%s')\n",
                     about_scan.rows, about_scan.first_heading.c_str());
        return 1;
    }
    if (std::string(ui->get_changelog_source().data()).empty()) {
        std::fprintf(stderr, "SELF-TEST FAILED: assets/full-changelog.html was not located\n");
        return 1;
    }
    if (std::string(ui->get_license_doc_text().data()).find("MIT") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED: full licence text was not loaded\n");
        return 1;
    }
    const std::string system_report = build_system_info_report();
    ui->set_system_info_text(slint::SharedString(system_report));
    if (!system_info_report_has_markers(system_report) ||
        std::string(ui->get_system_info_text().data()).find("RAM:") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED: system info missing Qt-parity markers\n");
        return 1;
    }

    // Settings + About overlays (rc1) host AboutSlint for RF attribution.
    ui->invoke_open_settings();
    if (!settings_opened || !ui->get_settings_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: Settings overlay did not open\n");
        return 1;
    }
    ui->invoke_open_about();
    if (!ui->get_about_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: About overlay did not open\n");
        return 1;
    }
    if (!ui->get_about_close_available()) {
        std::fprintf(stderr, "SELF-TEST FAILED: About Close/Back control is missing\n");
        return 1;
    }
    const std::string about_close(ui->get_about_close_label().data());
    if (about_close != "Back") {
        std::fprintf(stderr, "SELF-TEST FAILED: About should offer Back to Settings (label='%s')\n",
                     about_close.c_str());
        return 1;
    }
    ui->invoke_request_about_slint();
    if (!about_acked) {
        std::fprintf(stderr, "SELF-TEST FAILED: AboutSlint acknowledge callback not fired\n");
        return 1;
    }
    bool changelog_html_requested = false;
    ui->on_request_open_changelog_file([&]() { changelog_html_requested = true; });
    ui->invoke_open_changelog();
    if (!changelog_opened || !ui->get_changelog_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: Changelog action did not open\n");
        return 1;
    }
    if (!ui->get_changelog_close_available() ||
        std::string(ui->get_changelog_close_label().data()) != "Back") {
        std::fprintf(stderr, "SELF-TEST FAILED: change log Close/Back is missing\n");
        return 1;
    }
    ui->invoke_request_open_changelog_file();
    if (!changelog_html_requested) {
        std::fprintf(stderr, "SELF-TEST FAILED: Open HTML change log action missing\n");
        return 1;
    }
    ui->invoke_close_changelog();
    if (ui->get_changelog_visible() || !ui->get_about_visible() || !ui->get_settings_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: change log Back did not return to About\n");
        return 1;
    }
    ui->invoke_open_licenses();
    if (!ui->get_licenses_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: licence texts overlay did not open\n");
        return 1;
    }
    if (!ui->get_licenses_close_available() ||
        std::string(ui->get_licenses_close_label().data()) != "Back") {
        std::fprintf(stderr, "SELF-TEST FAILED: licence texts Close/Back is missing\n");
        return 1;
    }
    ui->invoke_close_licenses();
    if (ui->get_licenses_visible() || !ui->get_about_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: licence Back did not return to About\n");
        return 1;
    }
    ui->invoke_close_about();
    if (ui->get_about_visible() || !ui->get_settings_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: About Back did not return to Settings\n");
        return 1;
    }
    ui->invoke_close_settings();

    if (model.last_page() != 5) {
        std::fprintf(stderr, "SELF-TEST FAILED: last page not persisted (got %d)\n",
                     model.last_page());
        return 1;
    }

    if (model.version.empty() || model.version.find(zlaf::studio::kStudioVersion) == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED: unexpected version label '%s'\n", model.version.c_str());
        return 1;
    }

    /* #50 contrast tokens adapt to face luminance (dark faces → light ink; light → dark). */
    const auto lum8 = [](const slint::Color &c) -> int {
        return (299 * static_cast<int>(c.red()) + 587 * static_cast<int>(c.green()) +
                114 * static_cast<int>(c.blue())) /
               1000;
    };
    const auto contrast_ok = [&](const slint::Color &fg, const slint::Color &face) -> bool {
        const int lf = lum8(fg);
        const int lb = lum8(face);
        if (std::abs(lf - lb) < 80) {
            return false;
        }
        // Dark face → fg lighter; light face → fg darker.
        return (lb < 140) ? (lf > lb) : (lf < lb);
    };
    auto button_fg = ui->get_button_fg();
    auto button_face = ui->get_button_face();
    auto accent_fg = ui->get_accent_button_fg();
    if (!ui->get_theme_is_dark()) {
        std::fprintf(stderr, "SELF-TEST FAILED: default theme should be dark (rc1)\n");
        return 1;
    }
    if (!contrast_ok(button_fg, button_face)) {
        std::fprintf(stderr, "SELF-TEST FAILED: dark-theme button_fg/face contrast (#50)\n");
        return 1;
    }
    if (lum8(button_face) >= 160) {
        std::fprintf(stderr, "SELF-TEST FAILED: dark-theme button_face should be dark (rc1)\n");
        return 1;
    }
    if (lum8(accent_fg) < 180) {
        std::fprintf(stderr, "SELF-TEST FAILED: accent_button_fg should be light on dark accent faces\n");
        return 1;
    }

    /* #49 Manual online search is a Button (property) that opens the search flow. */
    if (!ui->get_manual_search_is_button()) {
        std::fprintf(stderr, "SELF-TEST FAILED: Manual online search must be a Button, not CheckBox\n");
        return 1;
    }
    ui->invoke_go_to_page(5);  // Metadata
    ui->invoke_open_manual_online_search();
    if (!manual_search_opened || !ui->get_manual_search_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: Manual online search button did not open search flow\n");
        return 1;
    }

    /* Online search mapping is offline: catalogue hits fill Tags without a live query. */
    zlaf::studio::OnlineMetadataCandidate sample;
    sample.source = "MusicBrainz";
    sample.artist = "Test Artist";
    sample.title = "Test Title";
    sample.album = "Test Album";
    sample.year = "1999";
    sample.art_urls.emplace_back("https://coverartarchive.org/release/example/front-500");
    const auto sample_fields = zlaf::slint_bridge::tags_from_online_candidate(sample);
    const auto sample_label = zlaf::slint_bridge::format_online_candidate_label(sample);
    const auto text_of = [](const slint::SharedString &value) {
        const char *data = value.data();
        return data ? std::string(data) : std::string{};
    };
    if (sample_fields.artist != "Test Artist" || sample_fields.title != "Test Title" ||
        sample_fields.album != "Test Album" || sample_fields.year != "1999" ||
        !sample_fields.has_artwork) {
        std::fprintf(stderr, "SELF-TEST FAILED: online candidate did not map onto tag fields\n");
        return 1;
    }
    if (sample_label.find("MusicBrainz") == std::string::npos ||
        sample_label.find("Test Artist") == std::string::npos ||
        sample_label.find("1999") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED: online candidate label missing tag text\n");
        return 1;
    }
    if (std::string(zlaf::slint_bridge::online_metadata_provider_id(0)) != "musicbrainz" ||
        std::string(zlaf::slint_bridge::online_metadata_provider_id(1)) != "itunes" ||
        std::string(zlaf::slint_bridge::online_metadata_provider_id(4)) != "musicbrainz") {
        std::fprintf(stderr, "SELF-TEST FAILED: online search provider id\n");
        return 1;
    }
    if (zlaf::slint_bridge::seed_online_search_query(" A ", "", " T ") != "A T") {
        std::fprintf(stderr, "SELF-TEST FAILED: online search query was not seeded from tags\n");
        return 1;
    }
    ui->set_meta_year(slint::SharedString("2001"));
    zlaf::studio::OnlineMetadataCandidate artist_only;
    artist_only.artist = "Only Artist";
    apply_online_tag_fields(*ui, zlaf::slint_bridge::tags_from_online_candidate(artist_only));
    if (text_of(ui->get_meta_artist()) != "Only Artist" || text_of(ui->get_meta_year()) != "2001") {
        std::fprintf(stderr, "SELF-TEST FAILED: applying a hit cleared an empty tag field\n");
        return 1;
    }
    apply_online_tag_fields(*ui, sample_fields);
    if (text_of(ui->get_meta_title()) != "Test Title" || text_of(ui->get_meta_album()) != "Test Album" ||
        text_of(ui->get_meta_year()) != "1999") {
        std::fprintf(stderr, "SELF-TEST FAILED: applying a hit did not fill Tags\n");
        return 1;
    }
    std::vector<uint8_t> not_image(80, 0x11);
    if (online_artwork_is_image(not_image)) {
        std::fprintf(stderr, "SELF-TEST FAILED: non-image cover bytes were accepted\n");
        return 1;
    }

    /* #49 theme toggle + persistence across UI Scale */
    ui->invoke_apply_color_theme(slint::SharedString("light"));
    if (model.color_theme() != "light" || ui->get_theme_is_dark()) {
        std::fprintf(stderr, "SELF-TEST FAILED: light theme not applied/persisted\n");
        return 1;
    }
    button_fg = ui->get_button_fg();
    button_face = ui->get_button_face();
    if (!contrast_ok(button_fg, button_face) || lum8(button_face) < 160) {
        std::fprintf(stderr, "SELF-TEST FAILED: light-theme button contrast (#50)\n");
        return 1;
    }
    ui->invoke_apply_ui_scale_percent(150);
    if (model.ui_scale_percent() != 150 || model.color_theme() != "light" || ui->get_theme_is_dark()) {
        std::fprintf(stderr, "SELF-TEST FAILED: theme did not persist across UI Scale change\n");
        return 1;
    }
    ui->invoke_apply_color_theme(slint::SharedString("dark"));
    if (model.color_theme() != "dark" || !ui->get_theme_is_dark()) {
        std::fprintf(stderr, "SELF-TEST FAILED: dark theme restore failed\n");
        return 1;
    }

    /* #53/#55 UI scale persistence */
    ui->invoke_apply_ui_scale_percent(150);
    if (model.ui_scale_percent() != 150) {
        std::fprintf(stderr, "SELF-TEST FAILED: ui scale not persisted (got %d)\n",
                     model.ui_scale_percent());
        return 1;
    }
    ui->invoke_apply_ui_scale_percent(0);
    if (model.ui_scale_percent() != 0) {
        std::fprintf(stderr, "SELF-TEST FAILED: Auto ui scale not persisted\n");
        return 1;
    }

    /* #56 XDG via Slint bridge (not zlaf_upp_dialogs) with verified fake executable. */
    const auto xdg_dir = tmp.path / "xdg_data";
    const auto fake_exe = tmp.path / "7zlaf-studio";
    {
        std::ofstream ofs(fake_exe, std::ios::binary | std::ios::trunc);
        ofs << "#!/bin/sh\n";
    }
#ifndef _WIN32
    {
        std::error_code perm_ec;
        std::filesystem::permissions(
            fake_exe,
            std::filesystem::perms::owner_all | std::filesystem::perms::group_exec |
                std::filesystem::perms::others_exec,
            std::filesystem::perm_options::add,
            perm_ec
        );
    }
#endif
    const bool xdg_ok = zlaf::studio::platform::install_user_xdg_integration(
        xdg_dir,
        zlaf::studio::path_to_u8(fake_exe)
    );
    if (!xdg_ok) {
        std::fprintf(stderr, "SELF-TEST FAILED: XDG install with verified fake exe failed\n");
        return 1;
    }
    model.store.set_bool("setup/xdg_desktop_installed", true);
    model.store.set_bool("setup/initial_setup_completed", true);
    model.store.save();
    ui->set_xdg_installed(true);
    if (!ui->get_xdg_installed()) {
        std::fprintf(stderr, "SELF-TEST FAILED: xdg-installed property not set\n");
        return 1;
    }

    /* #54: bridge must expose audible cursor (not written feeder) and idle-clear. */
    viz.set_visualizer_wanted(true);
    if (viz.audible_frame_position() != player.get_audible_frame_position()) {
        std::fprintf(stderr, "SELF-TEST FAILED: VisualiserBridge audible cursor mismatch\n");
        return 1;
    }
    if (viz.audible_frame_position() != 0) {
        std::fprintf(stderr, "SELF-TEST FAILED: expected audible frame 0 with no track\n");
        return 1;
    }
    viz.tick();
    push_spectrum_to_ui(*ui, viz);
    if (ui->get_spectrum_bands()->row_count() != 15) {
        std::fprintf(stderr, "SELF-TEST FAILED: spectrum-bands model size != 15\n");
        return 1;
    }
    viz.set_visualizer_wanted(false);

    /* #52 Phase 3 touch: unit-level TapGuard + PointerCaptureSession (no touchscreen). */
    {
        zlaf::slint_bridge::TapGuard guard(std::chrono::milliseconds(280));
        const auto t0 = std::chrono::steady_clock::now();
        if (!guard.accept_tap(t0)) {
            std::fprintf(stderr, "SELF-TEST FAILED: TapGuard rejected first tap\n");
            return 1;
        }
        if (guard.accept_tap(t0 + std::chrono::milliseconds(50))) {
            std::fprintf(stderr, "SELF-TEST FAILED: TapGuard accepted bounce within window\n");
            return 1;
        }
        if (!guard.accept_tap(t0 + std::chrono::milliseconds(300))) {
            std::fprintf(stderr, "SELF-TEST FAILED: TapGuard rejected tap after window\n");
            return 1;
        }

        zlaf::slint_bridge::PointerCaptureSession cap;
        if (!cap.begin(zlaf::slint_bridge::PointerKind::Touch, 1)) {
            std::fprintf(stderr, "SELF-TEST FAILED: capture begin touch\n");
            return 1;
        }
        if (cap.begin(zlaf::slint_bridge::PointerKind::Mouse)) {
            std::fprintf(stderr, "SELF-TEST FAILED: second capture begin should fail\n");
            return 1;
        }
        if (!cap.move()) {
            std::fprintf(stderr, "SELF-TEST FAILED: capture move\n");
            return 1;
        }
        if (cap.end(zlaf::slint_bridge::PointerKind::Touch, 2)) {
            std::fprintf(stderr, "SELF-TEST FAILED: capture end with wrong finger should fail\n");
            return 1;
        }
        if (!cap.end(zlaf::slint_bridge::PointerKind::Touch, 1) || cap.active()) {
            std::fprintf(stderr, "SELF-TEST FAILED: capture end touch finger 1\n");
            return 1;
        }
        if (!cap.begin(zlaf::slint_bridge::PointerKind::Mouse) || !cap.cancel() || cap.active()) {
            std::fprintf(stderr, "SELF-TEST FAILED: capture cancel did not clear session\n");
            return 1;
        }
    }

    int play_pause_fires = 0;
    int activate_track = -1;
    int select_track = -1;
    float last_seek = -1.0f;
    float last_volume = -1.0f;
    int last_eq_band = -2;
    float last_eq_gain = 999.0f;
    zlaf::slint_bridge::TapGuard play_guard;

    ui->on_request_play_pause([&]() {
        if (!play_guard.accept_tap()) {
            return;
        }
        play_pause_fires += 1;
        ui->set_transport_playing(!ui->get_transport_playing());
    });
    ui->on_request_activate_track([&](int index) { activate_track = index; });
    ui->on_request_select_track([&](int index) { select_track = index; });
    ui->on_request_seek([&](float v) { last_seek = v; });
    ui->on_request_volume([&](float v) { last_volume = v; });
    ui->on_request_eq_band([&](int band, float gain) {
        last_eq_band = band;
        last_eq_gain = gain;
    });

    ui->invoke_request_play_pause();
    ui->invoke_request_play_pause();  // bounce — TapGuard should drop
    if (play_pause_fires != 1 || !ui->get_transport_playing()) {
        std::fprintf(stderr,
                     "SELF-TEST FAILED: play/pause double-fire guard (fires=%d playing=%d)\n",
                     play_pause_fires, ui->get_transport_playing() ? 1 : 0);
        return 1;
    }

    ui->invoke_request_select_track(1);
    ui->invoke_request_activate_track(1);
    if (select_track != 1 || activate_track != 1) {
        std::fprintf(stderr, "SELF-TEST FAILED: track select/activate callbacks\n");
        return 1;
    }

    ui->set_seek_position(250.0f);
    ui->invoke_request_seek(250.0f);
    ui->set_volume_percent(55.0f);
    ui->invoke_request_volume(55.0f);
    ui->set_eq_band_3(4.0f);
    ui->invoke_request_eq_band(3, 4.0f);
    if (last_seek < 249.0f || last_seek > 251.0f || last_volume < 54.0f || last_volume > 56.0f ||
        last_eq_band != 3 || last_eq_gain < 3.5f || last_eq_gain > 4.5f) {
        std::fprintf(stderr, "SELF-TEST FAILED: seek/volume/EQ callback values\n");
        return 1;
    }
    /* Live queue starts empty; seed labels to verify model round-trip. */
    {
        std::vector<slint::SharedString> demo{
            slint::SharedString("Demo track A"),
            slint::SharedString("Demo track B"),
            slint::SharedString("Demo track C"),
        };
        ui->set_queue_labels(std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(demo)));
    }
    if (ui->get_queue_labels()->row_count() < 1) {
        std::fprintf(stderr, "SELF-TEST FAILED: queue-labels model empty\n");
        return 1;
    }

    int stop_fires = 0;
    int shuffle_fires = 0;
    int loop_fires = 0;
    int clear_fires = 0;
    int remove_fires = 0;
    int add_files_fires = 0;
    int add_folder_fires = 0;
    ui->on_request_stop([&]() { stop_fires += 1; });
    ui->on_request_shuffle([&]() { shuffle_fires += 1; });
    ui->on_request_loop([&]() { loop_fires += 1; });
    ui->on_request_clear_queue([&]() { clear_fires += 1; });
    ui->on_request_remove_selected([&]() { remove_fires += 1; });
    ui->on_request_add_files([&]() { add_files_fires += 1; });
    ui->on_request_add_folder([&]() { add_folder_fires += 1; });
    ui->invoke_request_stop();
    ui->invoke_request_shuffle();
    ui->invoke_request_loop();
    ui->invoke_request_clear_queue();
    ui->invoke_request_remove_selected();
    ui->invoke_request_add_files();
    ui->invoke_request_add_folder();
    if (stop_fires != 1 || shuffle_fires != 1 || loop_fires != 1 || clear_fires != 1 ||
        remove_fires != 1 || add_files_fires != 1 || add_folder_fires != 1) {
        std::fprintf(stderr, "SELF-TEST FAILED: transport/queue action callbacks\n");
        return 1;
    }

    if (zlaf::slint_bridge::loop_mode_label("off") != "Loop: Off" ||
        zlaf::slint_bridge::loop_mode_label("all") != "Loop: All" ||
        zlaf::slint_bridge::loop_mode_label("one") != "Loop: One") {
        std::fprintf(stderr, "SELF-TEST FAILED: loop_mode_label mapping\n");
        return 1;
    }

    push_encoder_labels(*ui);
    model.store.set_string("conversion/encoder_backend", ZLAF_BACKEND_V6_HIGH);
    {
        const EncoderUiState loaded = read_encoder_ui_state(model.store);
        apply_encoder_ui(*ui, loaded);
        if (loaded.invalid || loaded.id != ZLAF_BACKEND_V6_HIGH ||
            ui->get_encoder_backend_index() != encoder_index_for_id(ZLAF_BACKEND_V6_HIGH)) {
            std::fprintf(stderr, "SELF-TEST FAILED: encoder backend read index for v6_high\n");
            return 1;
        }
    }
    if (!write_encoder_backend(model.store, ZLAF_LABEL_V6_POTATO) ||
        model.store.get_string("conversion/encoder_backend") != ZLAF_BACKEND_V6_POTATO ||
        model.store.get_string("encoder/format_version") != "V6") {
        std::fprintf(stderr, "SELF-TEST FAILED: encoder backend write v6_potato / format V6\n");
        return 1;
    }
    if (!write_encoder_backend(model.store, ZLAF_LABEL_CLASSIC) ||
        model.store.get_string("conversion/encoder_backend") != ZLAF_BACKEND_CLASSIC ||
        model.store.get_string("encoder/format_version") != "V5") {
        std::fprintf(stderr, "SELF-TEST FAILED: encoder backend write classic / format V5\n");
        return 1;
    }
    apply_encoder_ui(*ui, read_encoder_ui_state(model.store));
    if (ui->get_encoder_backend_index() != encoder_index_for_id(ZLAF_BACKEND_CLASSIC)) {
        std::fprintf(stderr, "SELF-TEST FAILED: classic encoder index not applied\n");
        return 1;
    }
    {
        zlaf::studio::SettingsStore reloaded(settings_path, false);
        if (reloaded.get_string("conversion/encoder_backend") != ZLAF_BACKEND_CLASSIC ||
            reloaded.get_string("encoder/format_version") != "V5") {
            std::fprintf(stderr, "SELF-TEST FAILED: encoder backend did not persist to disk\n");
            return 1;
        }
    }
    model.store.set_string("conversion/encoder_backend", "not-a-backend");
    {
        const EncoderUiState invalid = read_encoder_ui_state(model.store);
        if (!invalid.invalid || invalid.id != ZLAF_BACKEND_V6_STANDARD) {
            std::fprintf(stderr, "SELF-TEST FAILED: invalid encoder backend was not normalized\n");
            return 1;
        }
    }

    zlaf::studio::RgbaImageBuffer rgba;
    rgba.width = 2;
    rgba.height = 1;
    rgba.stride = 8;
    rgba.pixels = {10, 20, 30, 255, 40, 50, 60, 128};
    const slint::Image cover = image_from_rgba(rgba);
    if (cover.size().width != 2 || cover.size().height != 1) {
        std::fprintf(stderr, "SELF-TEST FAILED: RGBA cover image conversion\n");
        return 1;
    }
    const slint::Image ambient = image_from_rgba(zlaf::studio::soft_blur_backdrop(rgba, 8));
    if (ambient.size().width <= 0 || ambient.size().height <= 0) {
        std::fprintf(stderr, "SELF-TEST FAILED: ambient album-art blur\n");
        return 1;
    }
    ui->set_now_playing_ambient(ambient);
    ui->set_now_playing_has_ambient(true);
    if (!ui->get_now_playing_has_ambient() || ui->get_now_playing_ambient().size().width <= 0) {
        std::fprintf(stderr, "SELF-TEST FAILED: shell ambient backdrop was not published\n");
        return 1;
    }
    zlaf::studio::RgbaImageBuffer red;
    red.width = 4;
    red.height = 4;
    red.stride = 16;
    red.pixels.assign(static_cast<size_t>(red.stride) * red.height, 0);
    for (size_t i = 0; i + 3 < red.pixels.size(); i += 4) {
        red.pixels[i] = 220;
        red.pixels[i + 1] = 28;
        red.pixels[i + 2] = 36;
        red.pixels[i + 3] = 255;
    }
    const ArtTint red_tint = sample_art_tint(red);
    if (!red_tint.valid || (red_tint.hue > 0.08f && red_tint.hue < 0.92f)) {
        std::fprintf(stderr, "SELF-TEST FAILED: red cover hue was %.3f\n", red_tint.hue);
        return 1;
    }
    paint_art_tint(*ui, red_tint, true);
    if (!ui->get_dynamic_palette_on() || ui->get_theme_accent().red() < 160) {
        std::fprintf(
            stderr,
            "SELF-TEST FAILED: dynamic palette accent r=%u\n",
            static_cast<unsigned>(ui->get_theme_accent().red())
        );
        return 1;
    }
    ui->invoke_apply_color_theme(slint::SharedString("dark"));
    if (ui->get_dynamic_palette_on()) {
        std::fprintf(stderr, "SELF-TEST FAILED: base theme did not clear the art tint\n");
        return 1;
    }
    {
        /* Beta 8 workspace blurred album-art backdrop: 512px fidelity, blur_px==0 fast path,
         * track-change forced cache invalidation, and dynamic colour retheme independence. */
        zlaf::studio::RgbaImageBuffer amber;
        amber.width = 800;
        amber.height = 600;
        amber.stride = amber.width * 4u;
        amber.pixels.resize(static_cast<size_t>(amber.stride) * amber.height);
        for (uint32_t y = 0; y < amber.height; ++y) {
            uint8_t *row = amber.pixels.data() + static_cast<size_t>(y) * amber.stride;
            for (uint32_t x = 0; x < amber.width; ++x) {
                row[x * 4u + 0] = static_cast<uint8_t>(210 + (x % 36));
                row[x * 4u + 1] = static_cast<uint8_t>(128 + (y % 40));
                row[x * 4u + 2] = 36;
                row[x * 4u + 3] = 255;
            }
        }
        const ArtTint amber_tint = sample_art_tint(amber);
        if (!amber_tint.valid) {
            std::fprintf(stderr, "SELF-TEST FAILED: synthetic 800x600 amber cover tint invalid\n");
            return 1;
        }
        paint_art_tint(*ui, amber_tint, true);

        NowPlayingArtwork art_check;
        art_check.tint = amber_tint;
        art_check.art_rgba = amber;
        ui->set_album_art_background(true);
        ui->set_glass_blur(8);
        art_check.refresh_main_backdrop(*ui, true, 8, true);
        if (!ui->get_main_has_art_backdrop() || !ui->get_art_backdrop_visible() ||
            ui->get_main_art_backdrop().size().width != 512 ||
            ui->get_main_art_backdrop().size().height != 384 ||
            !ui->get_dynamic_palette_on()) {
            std::fprintf(
                stderr,
                "SELF-TEST FAILED: 800x600 backdrop publish expected 512x384 + dynamic tint (got %ux%u)\n",
                ui->get_main_art_backdrop().size().width,
                ui->get_main_art_backdrop().size().height
            );
            return 1;
        }

        /* blur_px == 0 fast path */
        ui->set_glass_blur(0);
        art_check.refresh_main_backdrop(*ui, true, 0);
        if (!ui->get_main_has_art_backdrop() || !ui->get_art_backdrop_visible() ||
            ui->get_main_art_backdrop().size().width != 512 ||
            ui->get_main_art_backdrop().size().height != 384) {
            std::fprintf(stderr, "SELF-TEST FAILED: blur_px == 0 fast path failed\n");
            return 1;
        }

        /* Toggle album_art_background off: backdrop hides while dynamic colour tint stays active */
        ui->set_album_art_background(false);
        art_check.refresh_main_backdrop(*ui, false, 0);
        if (ui->get_main_has_art_backdrop() || ui->get_art_backdrop_visible() ||
            !ui->get_dynamic_palette_on()) {
            std::fprintf(
                stderr,
                "SELF-TEST FAILED: disabling album_art_background must hide backdrop while preserving dynamic tint\n"
            );
            return 1;
        }

        /* Track-to-track transition with identical settings (true, 8) + forced cache invalidation */
        zlaf::studio::RgbaImageBuffer cyan_portrait;
        cyan_portrait.width = 600;
        cyan_portrait.height = 800;
        cyan_portrait.stride = cyan_portrait.width * 4u;
        cyan_portrait.pixels.resize(static_cast<size_t>(cyan_portrait.stride) * cyan_portrait.height);
        for (size_t i = 0; i + 3 < cyan_portrait.pixels.size(); i += 4) {
            cyan_portrait.pixels[i + 0] = 32;
            cyan_portrait.pixels[i + 1] = 176;
            cyan_portrait.pixels[i + 2] = 224;
            cyan_portrait.pixels[i + 3] = 255;
        }
        ui->set_album_art_background(true);
        ui->set_glass_blur(8);
        art_check.refresh_main_backdrop(*ui, true, 8);
        art_check.art_rgba = std::move(cyan_portrait);
        art_check.backdrop_blur_px = -1;
        art_check.refresh_main_backdrop(*ui, true, 8, true);
        if (!ui->get_main_has_art_backdrop() ||
            ui->get_main_art_backdrop().size().width != 384 ||
            ui->get_main_art_backdrop().size().height != 512) {
            std::fprintf(stderr, "SELF-TEST FAILED: forced track-change backdrop invalidation failed\n");
            return 1;
        }

        ui->set_main_has_art_backdrop(false);
        ui->set_album_art_background(true);
        ui->set_glass_blur(8);
        ui->invoke_sync_art_backdrop_visible();
        ui->invoke_apply_color_theme(slint::SharedString("dark"));
    }
    ui->set_now_playing_artwork(cover);
    ui->set_now_playing_has_artwork(true);
    if (!ui->get_now_playing_has_artwork() || ui->get_now_playing_artwork().size().width != 2) {
        std::fprintf(stderr, "SELF-TEST FAILED: now-playing artwork property\n");
        return 1;
    }
    {
        const auto art_path = std::filesystem::path("assets") / "default-album-art.png";
        const auto bytes = read_file_bytes(art_path);
        if (!bytes.empty()) {
            slint::Image decoded;
            if (!decode_cover_image(bytes, decoded)) {
                decoded = slint::Image::load_from_path(slint::SharedString(zlaf::studio::path_to_u8(art_path)));
            }
            if (decoded.size().width == 0 || decoded.size().height == 0) {
                std::fprintf(stderr, "SELF-TEST FAILED: default album art did not decode\n");
                return 1;
            }
        }
    }

    if (self_test_playback_artwork() != 0) {
        return 1;
    }

    {
        auto mini = zlaf::slint_ui::MiniPlayerWindow::create();
        const float portrait_w = mini->get_portrait_width();
        const float portrait_h = mini->get_portrait_height();
        if (portrait_w < 280.f || portrait_w > 400.f || std::abs(portrait_w - portrait_h) > 1.f) {
            std::fprintf(
                stderr,
                "SELF-TEST FAILED: mini player should be square, got %.1f x %.1f\n",
                portrait_w,
                portrait_h
            );
            return 1;
        }
        mini->set_now_playing_title(slint::SharedString("Self-test track"));
        mini->set_now_playing_artist(slint::SharedString("Self-test artist"));
        mini->set_transport_time_label(slint::SharedString("1:02 / 3:04"));
        mini->set_seek_position(250.f);
        mini->set_transport_playing(true);
        mini->set_shuffle_enabled(true);
        mini->set_loop_mode_label(slint::SharedString("Loop: One"));
        mini->set_now_playing_has_artwork(false);
        mini->invoke_apply_color_theme(slint::SharedString("light"));
        mini->invoke_apply_ui_scale_percent(125);
        const auto mini_text = [](const slint::SharedString &value) {
            return value.data() ? std::string(value.data()) : std::string();
        };
        if (mini_text(mini->get_now_playing_title()) != "Self-test track" ||
            mini_text(mini->get_now_playing_artist()) != "Self-test artist" ||
            mini_text(mini->get_loop_mode_label()) != "Loop: One" ||
            !mini->get_transport_playing() || !mini->get_shuffle_enabled() ||
            mini_text(mini->get_color_theme()) != "light" || mini->get_ui_scale_percent() != 125 ||
            mini->get_now_playing_has_artwork()) {
            std::fprintf(stderr, "SELF-TEST FAILED: mini player state round-trip\n");
            return 1;
        }
        int closed = 0;
        int fullscreened = 0;
        int played = 0;
        mini->on_request_close([&]() { closed += 1; });
        mini->on_request_full_screen([&]() { fullscreened += 1; });
        mini->on_request_play_pause([&]() { played += 1; });
        mini->invoke_request_close();
        mini->invoke_request_full_screen();
        mini->invoke_request_play_pause();
        mini->window().on_close_requested([]() {
            return slint::CloseRequestResponse::HideWindow;
        });
        if (closed != 1 || fullscreened != 1 || played != 1) {
            std::fprintf(stderr, "SELF-TEST FAILED: mini player callbacks\n");
            return 1;
        }
    }

    // === CD RIP WORKSTREAM (beta6) BEGIN ===
    {
        auto cd_status_text = [](const slint::SharedString &value) {
            const char *data = value.data();
            return data ? std::string(data) : std::string{};
        };
        zlaf::slint_bridge::bind_cd_rip_controls(
            ui,
            player,
            queue,
            model.store,
            dispatcher,
            []() {},
            [](const std::string &) {}
        );
        ui->set_cd_output_format_index(1);
        ui->invoke_request_cd_rip_options_changed();
        if (ui->get_cd_profile_selectable()) {
            std::fprintf(stderr, "SELF-TEST FAILED: V6 backend should not enable the CD compression profile\n");
            return 1;
        }
        zlaf::studio::CdDiscToc toc;
        toc.device = "TESTDRIVE";
        toc.audio_leadout_lba = 400;
        toc.musicbrainz_disc_id = "testdisc";
        zlaf::studio::CdTrackEntry first;
        first.track_number = 1;
        first.start_lba = 0;
        first.sectors = 50;
        first.duration_sec = 65.2;
        toc.tracks.push_back(first);
        zlaf::studio::CdTrackEntry second = first;
        second.track_number = 2;
        second.start_lba = 50;
        toc.tracks.push_back(second);
        zlaf::slint_bridge::publish_cd_rip_disc(*ui, toc);
        if (!ui->get_cd_rip_tracks() || ui->get_cd_rip_tracks()->row_count() != 2) {
            std::fprintf(stderr, "SELF-TEST FAILED: CD rip track table was not published\n");
            return 1;
        }
        ui->invoke_request_cd_rip_toggle(0);
        const auto row0 = ui->get_cd_rip_tracks()->row_data(0);
        if (!row0 || row0->rip || ui->get_cd_rip_select_all()) {
            std::fprintf(stderr, "SELF-TEST FAILED: CD rip track toggle\n");
            return 1;
        }
        ui->invoke_request_cd_rip_select_all(true);
        ui->set_cd_output_folder(slint::SharedString(""));
        ui->invoke_request_cd_rip_start();
        if (cd_status_text(ui->get_status_text()).find("output folder") == std::string::npos) {
            std::fprintf(stderr, "SELF-TEST FAILED: CD rip did not require an output folder\n");
            return 1;
        }
        ui->set_cd_output_folder(slint::SharedString(zlaf::studio::path_to_u8(tmp.path)));
        ui->invoke_request_cd_rip_select_all(false);
        ui->invoke_request_cd_rip_start();
        if (cd_status_text(ui->get_status_text()).find("at least one") == std::string::npos) {
            std::fprintf(stderr, "SELF-TEST FAILED: CD rip did not require a selected track\n");
            return 1;
        }
        if (player.has_job("CdRip")) {
            std::fprintf(stderr, "SELF-TEST FAILED: CD rip started without a drive\n");
            return 1;
        }
    }
    // === CD RIP WORKSTREAM (beta6) END ===

    if (self_test_beta7(*ui, tmp.path) != 0) {
        return 1;
    }
    if (self_test_0_0_6_1(*ui, tmp.path) != 0) {
        return 1;
    }
    if (self_test_album_v6(*ui, tmp.path) != 0) {
        return 1;
    }
    if (self_test_b2(*ui, tmp.path) != 0) {
        return 1;
    }
    if (self_test_b5(*ui, tmp.path) != 0) {
        return 1;
    }
    if (self_test_all_toggles(*ui, tmp.path) != 0) {
        return 1;
    }
    if (self_test_ui_v6(*ui, model, tmp.path) != 0) {
        return 1;
    }
    if (self_test_v6_album_mode_e2e(*ui, model, tmp.path) != 0) {
        return 1;
    }
    if (self_test_v6_library_folder_structure(*ui) != 0) {
        return 1;
    }

    std::printf(
        "7ZLAF-Studio Slint C++23 self-test passed "
        "(Phase 1: icons/contrast, UI scale, compact scroll mins, XDG bridge; "
        "AboutSlint; audible-cursor visualiser; "
        "Phase 3 #52: TapGuard, capture release, play/seek/volume/EQ/track callbacks; "
        "Phase 4 #49: rc1 dark/light Theme, Manual online search Button; "
        "transport stop/shuffle/loop + queue add/clear/remove; "
        "encoder backend read/write; now-playing cover art (embedded and .7ZART sidecar); "
        "portrait MiniPlayerWindow; "
        "CD rip to WAV/.7ZLAF; "
        "About screen + Full change log action and licence texts; "
        "6-page Qt/rc1 shell + Settings/About/Changelog overlays; "
        "beta7: appearance/diagnostics round-trip, session log, picker filters, manual search origin; "
        "beta8: workspace soft-focus album-art blur, scrollable 11-track CD ripper table, default auto CD lookup & DiscMonitor; "
        "0.0.6.1: bit-perfect output routing/migration/DSP-bypass, unified Full Screen 512px blur, dual-hue visualizer & Mini Player auto-hide/vignette; "
        "v6-album: Track|Album scrubber & markers, Album #NN queue gapless connectors/reorder/playlists/relink, live in-place AlbumMetadataDialog hot-swap, zero-reencode AlbumToolsDialog & ReplayGain 2.0).\n");
    return 0;
}

std::string ss(const slint::SharedString &value) {
    const char *data = value.data();
    return data ? std::string(data) : std::string{};
}

std::shared_ptr<slint::VectorModel<slint::SharedString>> string_model(const std::vector<std::string> &rows) {
    std::vector<slint::SharedString> out;
    out.reserve(rows.size());
    for (const auto &row : rows) {
        out.emplace_back(row);
    }
    return std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(out));
}

void *shell_owner_hwnd(zlaf::slint_ui::StudioShell &ui) {
#ifdef _WIN32
    return ui.window().win32_hwnd();
#else
    (void)ui;
    return nullptr;
#endif
}

#ifdef _WIN32
void apply_window_app_icon(void *hwnd) {
    zlaf::studio::platform::apply_win32_app_icon(hwnd);
}
#endif

void append_encode_log(zlaf::slint_ui::StudioShell &ui, const std::string &line) {
    if (line.empty()) {
        return;
    }
    std::string log = ss(ui.get_encode_log());
    if (!log.empty()) {
        log.push_back('\n');
    }
    log += line;
    if (log.size() > 48000) {
        const size_t cut = log.find('\n', log.size() - 48000);
        log.erase(0, cut == std::string::npos ? log.size() - 48000 : cut + 1);
    }
    ui.set_encode_log(slint::SharedString(log));
}

// Settings categories 1..6 map onto kStudioLegacyToggles sections (Qt parity).
const char *settings_toggle_category(int category_index) {
    switch (category_index) {
    case 1: return "Playback";
    case 2: return "CD ripper";
    case 3: return "Conversion";
    case 4: return "Batch converter";
    case 5: return "Metadata";
    case 6: return "Diagnostics";
    default: return nullptr;
    }
}

// Qt stores table toggles as placeholders/<key>; a few have dedicated keys the Slint pages use.
std::string settings_toggle_store_key(std::string_view key) {
    if (key == "exclusive_var") return "audio/exclusive";
    if (key == "eq_on_var") return "audio/eq_enabled";
    if (key == "cd_use_c2_var") return "cd/use_c2";
    if (key == "sidecar_cover_art_var" ||
        key == "batch_sidecar_cover_art_var" ||
        key == "cd_sidecar_cover_art_var") {
        return "conversion/sidecar_cover_art";
    }
    if (key.find('/') != std::string_view::npos) return std::string(key);
    return "placeholders/" + std::string(key);
}

void migrate_legacy_audio_settings(zlaf::studio::SettingsStore &store) {
    bool changed = false;
    auto migrate_bool = [&](std::string_view legacy_key, std::string_view target_key) {
        if (store.contains(legacy_key)) {
            if (!store.contains(target_key)) {
                store.set_bool(target_key, store.get_bool(legacy_key, false));
            }
            store.remove(legacy_key);
            changed = true;
        }
    };
    migrate_bool("placeholders/exclusive_var", "audio/exclusive");
    migrate_bool("placeholders/eq_on_var", "audio/eq_enabled");

    bool any_legacy_sidecar_present = false;
    bool any_legacy_sidecar_true = false;
    for (const char *legacy : {
             "placeholders/sidecar_cover_art_var",
             "placeholders/batch_sidecar_cover_art_var",
             "placeholders/cd_sidecar_cover_art_var",
         }) {
        if (store.contains(legacy)) {
            any_legacy_sidecar_present = true;
            if (store.get_bool(legacy, false)) {
                any_legacy_sidecar_true = true;
            }
            store.remove(legacy);
            changed = true;
        }
    }
    if (any_legacy_sidecar_present && !store.contains("conversion/sidecar_cover_art")) {
        store.set_bool("conversion/sidecar_cover_art", any_legacy_sidecar_true);
    } else if (any_legacy_sidecar_true) {
        store.set_bool("conversion/sidecar_cover_art", true);
    }
    if (changed) {
        store.save();
    }
}

std::string settings_toggle_label(std::string_view key) {
    if (key == "cd/auto_online_metadata") {
        return "Automatically look up CD metadata and cover art online";
    }
    for (const auto &spec : zlaf::studio::kStudioLegacyToggles) {
        if (key == spec.key) {
            return spec.label;
        }
    }
    return std::string(key);
}

const char *default_platform_footer_status() noexcept {
#ifdef _WIN32
    return "Windows taskbar thumbnail media controls connected.";
#else
    return "Desktop media controls ready.";
#endif
}

bool is_playlist_path(std::string_view path) {
    return zlaf::studio::ascii_iends_with(path, ".zlafpl") ||
           zlaf::studio::ascii_iends_with(path, ".m3u8") ||
           zlaf::studio::ascii_iends_with(path, ".m3u");
}

int add_files_with_sibling_policy(
    zlaf::studio::AudioQueue &queue,
    const zlaf::studio::SettingsStore &store,
    const std::vector<std::string> &paths
) {
    namespace fs = std::filesystem;
    if (paths.size() == 1 &&
        queue.items.empty() &&
        store.get_bool(settings_toggle_store_key("autoload_sibling_folder_var"), true)) {
        std::error_code ec;
        const auto first = zlaf::studio::u8_to_path(paths[0]);
        if (fs::is_regular_file(first, ec) && !ec &&
            !is_playlist_path(paths[0]) &&
            !zlaf::studio::is_chunked_container_file(paths[0].c_str())) {
            int added = queue.add_files(paths);
            const auto parent = first.parent_path();
            if (!parent.empty()) {
                added += queue.add_folder(zlaf::studio::path_to_u8(parent), false);
            }
            return added;
        }
    }
    return queue.add_files(paths);
}

void remove_all_album_artworks_inplace(const std::string &album_out, char *cerr, size_t cerr_cap) {
    zlaf_album_track_info_t *raw_tracks = nullptr;
    uint32_t track_count = 0;
    zlaf_album_artwork_info_t *raw_arts = nullptr;
    uint32_t art_count = 0;
    zlaf_album_metadata_t album_meta{};
    if (zlaf_album_get_tracks_file(
            album_out.c_str(),
            &raw_tracks,
            &track_count,
            &raw_arts,
            &art_count,
            &album_meta,
            cerr,
            cerr_cap
        ) != ZLAF_OK) {
        if (raw_tracks) zlaf_free_buffer(raw_tracks);
        if (raw_arts) zlaf_free_buffer(raw_arts);
        return;
    }
    std::vector<std::string> art_ids;
    art_ids.reserve(art_count);
    for (uint32_t i = 0; i < art_count; ++i) {
        if (raw_arts[i].id[0]) {
            art_ids.emplace_back(raw_arts[i].id);
        }
    }
    if (raw_tracks) zlaf_free_buffer(raw_tracks);
    if (raw_arts) zlaf_free_buffer(raw_arts);
    for (const auto &id : art_ids) {
        zlaf_album_edit_options_t ed{};
        ed.track_index = -1;
        ed.remove_art_id = id.c_str();
        ed.force_gc = 1;
        zlaf_album_edit_inplace(album_out.c_str(), &ed, cerr, cerr_cap);
    }
}

std::string norm_fold(std::string_view s) {
    return zlaf::studio::ascii_to_lower(zlaf::studio::trim_ascii(s));
}

constexpr const char *kCdAutoLookupKey = "cd/auto_online_metadata";
constexpr const char *kDiscogsTokenKey = "online/discogs_token";

std::vector<zlaf::slint_ui::SettingToggle> settings_toggles_for(
    const zlaf::studio::SettingsStore &store,
    int category_index
) {
    std::vector<zlaf::slint_ui::SettingToggle> rows;
    const char *category = settings_toggle_category(category_index);
    if (category == nullptr) {
        return rows;
    }
    if (category_index == 2) {
        rows.push_back({
            slint::SharedString(kCdAutoLookupKey),
            slint::SharedString("Automatically look up CD metadata and cover art online"),
            slint::SharedString("Query MusicBrainz DiscID and Cover Art Archive after Load / scan audio CD."),
            store.get_bool(kCdAutoLookupKey, true),
        });
    }
    for (const auto &spec : zlaf::studio::kStudioLegacyToggles) {
        if (std::string_view(spec.category) != category) {
            continue;
        }
        rows.push_back({
            slint::SharedString(spec.key),
            slint::SharedString(spec.label),
            slint::SharedString(spec.tooltip),
            store.get_bool(settings_toggle_store_key(spec.key), spec.default_val),
        });
    }
    return rows;
}

void publish_settings_toggles(zlaf::slint_ui::StudioShell &ui, const zlaf::studio::SettingsStore &store) {
    ui.set_category_toggles(std::make_shared<slint::VectorModel<zlaf::slint_ui::SettingToggle>>(
        settings_toggles_for(store, ui.get_settings_category_index())
    ));
}

zlaf::slint_bridge::AppearanceSettings appearance_from_ui(const zlaf::slint_ui::StudioShell &ui) {
    zlaf::slint_bridge::AppearanceSettings a;
    a.mica = ui.get_mica_enabled();
    a.transparent_window = ui.get_glass_enabled();
    a.window_opacity_percent = ui.get_glass_opacity_percent();
    a.light_shafts = ui.get_shafts_enabled();
    a.shaft_intensity_percent = ui.get_shaft_strength_percent();
    a.album_art_background = ui.get_album_art_background();
    a.background_blur_px = ui.get_glass_blur();
    a.edge_refraction_percent = ui.get_glass_edges_percent();
    a.aero_glass = ui.get_aero_glass_enabled();
    a.glass_intensity_percent = ui.get_aero_glass_intensity();
    a.visualizer_art_colors = ui.get_visualizer_art_colors();
    a.overlay_visualizer = ui.get_overlay_visualizer_enabled();
    a.mini_auto_hide_controls = ui.get_mini_auto_hide_controls();
    a.clamp();
    return a;
}

void appearance_to_ui(zlaf::slint_ui::StudioShell &ui, const zlaf::slint_bridge::AppearanceSettings &a) {
    ui.set_mica_enabled(a.mica);
    ui.set_glass_enabled(a.transparent_window);
    ui.set_glass_opacity_percent(a.window_opacity_percent);
    ui.set_shafts_enabled(a.light_shafts);
    ui.set_shaft_strength_percent(a.shaft_intensity_percent);
    ui.set_album_art_background(a.album_art_background);
    ui.set_glass_blur(a.background_blur_px);
    ui.set_glass_edges_percent(a.edge_refraction_percent);
    ui.set_aero_glass_enabled(a.aero_glass);
    ui.set_aero_glass_intensity(a.glass_intensity_percent);
    ui.set_visualizer_art_colors(a.visualizer_art_colors);
    ui.set_overlay_visualizer_enabled(a.overlay_visualizer);
    ui.set_mini_auto_hide_controls(a.mini_auto_hide_controls);
    ui.invoke_sync_art_backdrop_visible();
}

/**
 * Chrome tint for glass bands. Vista's "Color intensity" slider maps onto chrome alpha;
 * content wells and cards stay denser so text keeps its contrast.
 */
struct GlassAlphas {
    float chrome = 1.0f;
    float content = 1.0f;
    float panel = 1.0f;
};

GlassAlphas glass_alphas_for(int intensity_percent) {
    GlassAlphas g;
    g.chrome = std::clamp(static_cast<float>(intensity_percent) / 100.0f, 0.2f, 0.95f);
    g.content = std::clamp(g.chrome + 0.22f, 0.55f, 0.97f);
    g.panel = std::clamp(g.chrome + 0.32f, 0.88f, 1.0f);
    return g;
}

/** Applies Appearance to the live windows and returns a one-line glass status. */
std::string apply_window_appearance(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::slint_ui::MiniPlayerWindow *mini,
    const zlaf::slint_bridge::AppearanceSettings &a,
    bool *needs_retry = nullptr
) {
    if (needs_retry) *needs_retry = false;
    const float edges = static_cast<float>(a.edge_refraction_percent) / 100.0f;
    const GlassAlphas alphas = glass_alphas_for(a.glass_intensity_percent);
    std::string status;
#ifdef _WIN32
    const bool dark = ui.get_theme_is_dark();
    const std::optional<bool> mica =
        zlaf::studio::platform::windows_mica_supported() ? std::optional<bool>(a.mica) : std::nullopt;
    // winit creates the HWND lazily once the event loop runs; callers retry until it exists.
    void *hwnd = ui.window().win32_hwnd();
    if (needs_retry && (hwnd == nullptr || (mini != nullptr && mini->window().is_visible() &&
                                            mini->window().win32_hwnd() == nullptr))) {
        *needs_retry = true;
    }
    const std::string chrome_warn = zlaf::studio::platform::apply_win32_window_chrome(
        hwnd, dark, mica, a.transparent_window, a.window_opacity_percent
    );
    const auto glass = zlaf::studio::platform::apply_win32_aero_glass(hwnd, a.aero_glass, a.mica && mica.has_value());
    ui.invoke_apply_glass(glass.active, alphas.chrome, alphas.content, alphas.panel, edges);
    ui.set_surface_opacity(1.0f);
    status = "Glass: " + std::string(zlaf::studio::platform::aero_glass_tier_label(glass.tier)) + ".";
    if (!glass.detail.empty()) status += " " + glass.detail;
    if (!chrome_warn.empty()) status += " " + chrome_warn;
    if (mini != nullptr) {
        zlaf::studio::platform::apply_win32_window_chrome(
            mini->window().win32_hwnd(), dark, mica, a.transparent_window, a.window_opacity_percent
        );
    }
#else
    (void)mini;
    const bool composited = zlaf::studio::platform::is_linux_compositor_active();
    const bool glass = a.aero_glass && composited;
    const bool whole_alpha = a.transparent_window && composited;
    if (glass) {
        ui.invoke_apply_glass(true, alphas.chrome, alphas.content, alphas.panel, edges);
    } else {
        ui.invoke_apply_glass(whole_alpha, 1.0f, 1.0f, 1.0f, edges);
    }
    ui.set_surface_opacity(whole_alpha ? static_cast<float>(a.window_opacity_percent) / 100.0f : 1.0f);
    if (!composited && (a.aero_glass || a.transparent_window)) {
        status = "Glass: no compositor detected; using opaque themed chrome.";
    } else if (glass) {
        status = "Glass: compositor alpha (desktop blur depends on the compositor).";
    } else {
        status = "Glass: off.";
    }
#endif
    ui.set_aero_glass_status(slint::SharedString(status));
    return status;
}

constexpr const char *kNoOpticalDrive = "No optical drive";

std::string selected_optical_device(const slint::SharedString &label) {
    const std::string value = ss(label);
    if (value.empty() || value == kNoOpticalDrive) {
        return {};
    }
    return value;
}

bool paths_equal(std::string_view a, std::string_view b) {
    namespace fs = std::filesystem;
    std::error_code ea;
    std::error_code eb;
    const auto ca = fs::weakly_canonical(zlaf::studio::u8_to_path(a), ea);
    const auto cb = fs::weakly_canonical(zlaf::studio::u8_to_path(b), eb);
    const std::string ua = ea ? std::string(a) : zlaf::studio::path_to_u8(ca);
    const std::string ub = eb ? std::string(b) : zlaf::studio::path_to_u8(cb);
    return zlaf::studio::ascii_iequals(ua, ub);
}

std::string sibling_7zlaf(const std::string &src) {
    const auto path = zlaf::studio::u8_to_path(src);
    const auto out = path.parent_path() / (zlaf::studio::path_to_u8(path.stem()) + ".7ZLAF");
    return zlaf::studio::path_to_u8(out);
}

std::string edited_7zlaf_copy(const std::string &src) {
    const auto path = zlaf::studio::u8_to_path(src);
    const auto out = path.parent_path() / (zlaf::studio::path_to_u8(path.stem()) + " (edited).7ZLAF");
    return zlaf::studio::path_to_u8(out);
}

std::vector<uint8_t> read_binary_file(const std::filesystem::path &path, std::string &err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "Cannot read file: " + zlaf::studio::path_to_u8(path);
        return {};
    }
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string tags_json_from_map(const std::map<std::string, std::string> &tags) {
    zlaf::studio::JsonObject obj;
    for (const auto &[key, value] : tags) {
        const std::string trimmed = zlaf::studio::trim_ascii(value);
        if (!trimmed.empty()) {
            obj[key] = trimmed;
        }
    }
    if (obj.empty()) {
        return {};
    }
    return zlaf::studio::serialize_json(zlaf::studio::JsonValue(std::move(obj)), false);
}

std::string tag_text(const zlaf::studio::TrackMetadataInfo &info, std::string_view key) {
    return zlaf::studio::trim_ascii(info.tag_value(key));
}

struct EncodeSettings {
    std::string backend{ZLAF_BACKEND_V6_STANDARD};
    std::string profile{"Fast"};
    bool embed_art = true;
    bool sidecar_art = false;
    bool use_v7 = false;
    int v7_chunk_ms = 0;
    int v7_worker_threads = 0;
};

EncodeSettings encoder_settings_from(const zlaf::studio::SettingsStore &store, bool batch_mode = false) {
    EncodeSettings out;
    out.backend = zlaf::studio::normalize_encoder_backend_id(
        store.get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
    );
    out.profile = zlaf::studio::resolve_effective_encoder_profile(
        out.backend,
        store.get_string("conversion/encoder_profile", "Fast")
    );
    if (batch_mode) {
        out.embed_art = store.get_bool(settings_toggle_store_key("batch_embed_art_var"), true);
        out.sidecar_art = store.get_bool(settings_toggle_store_key("batch_sidecar_cover_art_var"), false);
    } else {
        out.embed_art = store.get_bool(settings_toggle_store_key("embed_art_var"), true);
        out.sidecar_art = store.get_bool(settings_toggle_store_key("sidecar_cover_art_var"), false);
    }
    return out;
}

/** Page-level tag/artwork overrides. Empty fields keep the source value. */
struct TagOverrides {
    std::string title;
    std::string artist;
    std::string album;
    std::string year;
    std::vector<uint8_t> artwork;
};

void apply_tag_override(std::map<std::string, std::string> &tags, std::string_view key, const std::string &value) {
    const std::string trimmed = zlaf::studio::trim_ascii(value);
    if (trimmed.empty()) {
        return;
    }
    for (auto &[k, v] : tags) {
        if (zlaf::studio::ascii_iequals(k, key)) {
            v = trimmed;
            return;
        }
    }
    tags[std::string(key)] = trimmed;
}

bool encode_one_file(
    const std::string &src,
    const std::string &dst,
    const EncodeSettings &settings,
    zlaf::studio::CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress,
    zlaf::studio::EncoderLogBuffer &log,
    std::string &summary,
    std::string &err_out,
    const TagOverrides *overrides = nullptr
) {
    namespace fs = std::filesystem;
    if (fs::exists(zlaf::studio::u8_to_path(dst))) {
        err_out = "Output already exists (existing files are never overwritten): " + dst;
        return false;
    }
    const auto parent = zlaf::studio::u8_to_path(dst).parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        fs::create_directories(parent, ec);
    }

    auto info = zlaf::studio::inspect_audio_tags_and_art(src);
    if (overrides) {
        apply_tag_override(info.tags, "title", overrides->title);
        apply_tag_override(info.tags, "artist", overrides->artist);
        apply_tag_override(info.tags, "album", overrides->album);
        apply_tag_override(info.tags, "year", overrides->year);
    }
    const std::vector<uint8_t> chosen_art =
        (overrides && !overrides->artwork.empty()) ? overrides->artwork : info.art_bytes;
    const std::string tags_json = tags_json_from_map(info.tags);
    auto progress_trampoline = [](const char *msg, void *user) {
        auto *fn = static_cast<const std::function<void(const std::string &)> *>(user);
        if (fn && msg && msg[0]) {
            (*fn)(std::string(msg));
        }
    };

    std::string sidecar_filename;
    zlaf_encode_options_t opts{};
    opts.backend = settings.backend.c_str();
    opts.classic_profile = settings.profile.c_str();
    opts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
    if (settings.sidecar_art && !chosen_art.empty()) {
        std::string sidecar_err;
        sidecar_filename = zlaf::studio::write_sidecar_7zart(
            zlaf::studio::path_to_u8(parent),
            chosen_art,
            info.tag_value("album"),
            &sidecar_err
        );
        if (sidecar_filename.empty()) {
            err_out = sidecar_err.empty() ? "Failed writing .7ZART sidecar cover art." : sidecar_err;
            return false;
        }
        opts.art_file = sidecar_filename.c_str();
        opts.artwork_data = chosen_art.data();
        opts.artwork_len = chosen_art.size();
    } else if (settings.embed_art && !chosen_art.empty()) {
        opts.artwork_data = chosen_art.data();
        opts.artwork_len = chosen_art.size();
    } else {
        opts.artwork_data = nullptr;
        opts.artwork_len = 0;
    }
    opts.cancel_flag = &cancel.c_flag;
    opts.progress_cb = progress_trampoline;
    opts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
    opts.event_cb = zlaf::studio::EncoderLogBuffer::event_trampoline;
    opts.event_user_data = &log;
    opts.source_path = src.c_str();

    if (settings.use_v7) {
        zlaf_decoded_audio_t decoded{};
        char dec_err[512]{};
        const int dec_rc = zlaf_decode_any_audio_file(
            src.c_str(),
            0,
            &cancel.c_flag,
            &decoded,
            dec_err,
            sizeof(dec_err)
        );
        if (dec_rc != ZLAF_OK || !decoded.pcm_data || decoded.pcm_len == 0) {
            zlaf_free_decoded_audio(&decoded);
            if (!cancel.is_cancelled()) {
                err_out = dec_err[0] ? std::string(dec_err) : std::string(zlaf_status_message(dec_rc));
            }
            return false;
        }
        if (decoded.info.sample_width == 1) {
            for (size_t i = 0; i < decoded.pcm_len; ++i) {
                decoded.pcm_data[i] ^= 0x80u;
            }
        }
        zlaf_v7_encode_options_t v7opts{};
        zlaf_v7_default_encode_options(&v7opts);
        v7opts.chunk_duration_ms = static_cast<uint32_t>(zlaf::studio::normalize_v7_chunk_ms(settings.v7_chunk_ms));
        v7opts.worker_threads = zlaf::studio::normalize_v7_decode_workers(settings.v7_worker_threads);
        v7opts.profile_id = v7_profile_id_from_name(settings.profile);
        v7opts.is_album = 0;
        v7opts.compute_replaygain = 1;
        v7opts.overwrite = 0;
        v7opts.verify_after_encode = 1;
        v7opts.backend = settings.backend.c_str();
        v7opts.profile_name = settings.profile.c_str();
        v7opts.tags_json = opts.tags_json;
        v7opts.artwork_data = opts.artwork_data;
        v7opts.artwork_len = opts.artwork_len;
        v7opts.cancel_flag = &cancel.c_flag;
        v7opts.progress_cb = progress_trampoline;
        v7opts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
        v7opts.event_cb = zlaf::studio::EncoderLogBuffer::event_trampoline;
        v7opts.event_user_data = &log;

        zlaf_v7_encode_stats_t v7stats{};
        char v7err[512]{};
        const int rc = zlaf_v7_encode_pcm_to_file(
            decoded.pcm_data,
            decoded.pcm_len,
            decoded.info.channels,
            decoded.info.sample_width,
            decoded.info.sample_rate,
            &v7opts,
            dst.c_str(),
            &v7stats,
            v7err,
            sizeof(v7err)
        );
        zlaf_free_decoded_audio(&decoded);
        if (rc != ZLAF_OK) {
            if (!cancel.is_cancelled()) {
                err_out = v7err[0] ? std::string(v7err) : std::string(zlaf_status_message(rc));
            }
            return false;
        }
        char buf[320];
        std::snprintf(
            buf,
            sizeof(buf),
            "Encoded & SHA-256 verified 7ZLAF v7 %s (-%.1f%%, %u ms chunks, %.2fs).",
            zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(dst).filename()).c_str(),
            v7stats.savings_pct,
            static_cast<unsigned>(v7stats.chunk_duration_ms),
            v7stats.elapsed_sec
        );
        summary = buf;
        return true;
    }

    zlaf_encode_stats_t stats{};
    char err[512]{};
    const int rc = zlaf_convert_any_audio_to_v5_file(
        src.c_str(),
        dst.c_str(),
        0,
        &opts,
        &stats,
        err,
        sizeof(err)
    );
    if (rc != ZLAF_OK) {
        if (!cancel.is_cancelled()) {
            err_out = err[0] ? std::string(err) : std::string(zlaf_status_message(rc));
        }
        return false;
    }
    (void)progress;
    char buf[320];
    std::snprintf(
        buf,
        sizeof(buf),
        "Encoded & SHA-256 verified %s (-%.1f%%, %d workers, %.2fs).",
        zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(dst).filename()).c_str(),
        stats.savings_pct,
        stats.budget.effective_workers,
        stats.elapsed_sec
    );
    summary = buf;
    return true;
}

struct BatchPlan {
    std::vector<std::pair<std::string, std::string>> jobs;
    std::string error;
};

BatchPlan plan_batch_conversion(const std::string &src_folder, const std::string &dst_folder, bool recursive) {
    namespace fs = std::filesystem;
    BatchPlan plan;
    std::error_code ec;
    const auto src_raw = zlaf::studio::u8_to_path(src_folder);
    if (!fs::is_directory(src_raw, ec) || ec) {
        plan.error = "Source folder not found: " + src_folder;
        return plan;
    }
    auto dst = zlaf::studio::u8_to_path(dst_folder);
    fs::create_directories(dst, ec);
    if (ec) {
        plan.error = "Output folder is not usable: " + dst_folder;
        return plan;
    }
    const auto src = fs::weakly_canonical(src_raw, ec);
    if (ec) {
        plan.error = "Source folder not found: " + src_folder;
        return plan;
    }
    dst = fs::weakly_canonical(dst, ec);
    if (ec) {
        plan.error = "Output folder is not usable: " + dst_folder;
        return plan;
    }
    const std::string src_u8 = zlaf::studio::path_to_u8(src);
    const std::string dst_u8 = zlaf::studio::path_to_u8(dst);
    if (zlaf::studio::ascii_iequals(src_u8, dst_u8) ||
        zlaf::studio::ascii_istarts_with(dst_u8, src_u8 + "\\") ||
        zlaf::studio::ascii_istarts_with(dst_u8, src_u8 + "/")) {
        plan.error = "Choose an output folder outside the source folder.";
        return plan;
    }

    std::vector<fs::path> files;
    auto consider = [&](const fs::directory_entry &ent) {
        std::error_code entry_ec;
        if (ent.is_symlink(entry_ec)) {
            return;
        }
        if (!ent.is_regular_file(entry_ec) || entry_ec) {
            return;
        }
        const std::string u8 = zlaf::studio::path_to_u8(ent.path());
        if (!zlaf::studio::is_supported_audio_extension(u8) || zlaf::studio::ascii_iends_with(u8, ".7zlaf")) {
            return;
        }
        files.push_back(ent.path());
    };

    if (recursive) {
        fs::recursive_directory_iterator it(src, fs::directory_options::skip_permission_denied, ec);
        const fs::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            if (it->is_symlink(ec)) {
                it.disable_recursion_pending();
                continue;
            }
            consider(*it);
        }
    } else {
        fs::directory_iterator it(src, fs::directory_options::skip_permission_denied, ec);
        const fs::directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            consider(*it);
        }
    }

    std::sort(files.begin(), files.end());
    if (files.empty()) {
        plan.error = "No convertible audio files found.";
        return plan;
    }

    std::vector<std::string> seen;
    for (const auto &file : files) {
        std::error_code rel_ec;
        const auto rel = fs::relative(file, src, rel_ec);
        fs::path out = dst;
        if (!rel_ec && rel.has_parent_path() && !rel.parent_path().empty() && rel.parent_path() != ".") {
            out /= rel.parent_path();
        }
        out /= zlaf::studio::path_to_u8(file.stem()) + ".7ZLAF";
        const std::string key = zlaf::studio::ascii_to_lower(zlaf::studio::path_to_u8(out));
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) {
            plan.jobs.clear();
            plan.error = "Source filenames would produce duplicate output names. Rename them before converting.";
            return plan;
        }
        seen.push_back(key);
        plan.jobs.emplace_back(zlaf::studio::path_to_u8(file), zlaf::studio::path_to_u8(out));
    }
    return plan;
}

bool list_optical_drives(std::vector<std::string> &out, std::string &err) {
    char drives[32][64]{};
    size_t count = 0;
    const int rc = zlaf_cd_list_drives(drives, 32, &count);
    if (rc != ZLAF_OK) {
        err = zlaf_status_message(rc);
        return false;
    }
    out.clear();
    out.reserve(count);
    for (size_t i = 0; i < count && i < 32; ++i) {
        if (drives[i][0]) {
            out.emplace_back(drives[i]);
        }
    }
    return true;
}

zlaf::studio::CdDiscToc toc_from_raw(const std::string &device, const zlaf_cd_toc_t &raw) {
    zlaf::studio::CdDiscToc toc;
    toc.device = device;
    toc.audio_leadout_lba = raw.audio_leadout_lba;
    toc.raw_leadout_lba = raw.raw_leadout_lba;
    toc.musicbrainz_disc_id = raw.musicbrainz_disc_id;
    toc.cddb_disc_id = raw.cddb_disc_id;
    toc.ctdb_toc = raw.ctdb_toc;
    const int limit = std::min(raw.track_count, 99);
    for (int i = 0; i < limit; ++i) {
        if (raw.tracks[i].is_data) {
            continue;
        }
        zlaf::studio::CdTrackEntry track;
        track.track_number = raw.tracks[i].track_number;
        track.start_lba = raw.tracks[i].start_lba;
        track.sectors = raw.tracks[i].sectors;
        track.duration_sec = raw.tracks[i].duration_sec;
        toc.tracks.push_back(std::move(track));
    }
    return toc;
}

bool load_audio_disc(
    const std::string &device,
    zlaf::studio::CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress,
    zlaf::studio::CdDiscToc &out_toc,
    std::string &err_out
) {
    std::string busy;
    if (!zlaf::studio::try_claim_optical_drive(device, "load audio CD", &busy)) {
        err_out = "Optical drive " + device + " is busy (" + busy + "). Stop or finish that operation first.";
        return false;
    }
    struct ClaimGuard {
        std::string device;
        bool active = true;
        ClaimGuard(std::string dev, bool on)
            : device(std::move(dev)), active(on) {}
        ~ClaimGuard() {
            if (active) {
                zlaf::studio::release_optical_drive(device, "load audio CD");
            }
        }
    } guard(device, true);

    char derr[512]{};
    int32_t status = 0;
    if (zlaf_cd_drive_status(device.c_str(), &status, derr, sizeof(derr)) != ZLAF_OK) {
        err_out = derr[0] ? std::string(derr) : ("Cannot open optical drive " + device + ".");
        return false;
    }
    if (status != ZLAF_CD_STATUS_DISC_READY) {
        progress("Closing optical drive " + device + "...");
        derr[0] = '\0';
        const int tray_rc = zlaf_cd_tray_control(device.c_str(), 0, derr, sizeof(derr));
        if (tray_rc != ZLAF_OK) {
            err_out = "Could not close the tray on " + device + " (" +
                      (derr[0] ? std::string(derr) : std::string(zlaf_status_message(tray_rc))) +
                      "). Close the tray manually, insert an audio CD, then retry Load/Scan.";
            return false;
        }
    }

    progress("Waiting for an audio CD in " + device + "...");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    std::string last_toc_err;
    while (std::chrono::steady_clock::now() < deadline) {
        if (cancel.is_cancelled()) {
            return false;
        }
        status = 0;
        derr[0] = '\0';
        if (zlaf_cd_drive_status(device.c_str(), &status, derr, sizeof(derr)) == ZLAF_OK &&
            status == ZLAF_CD_STATUS_DISC_READY) {
            zlaf_cd_toc_t raw{};
            if (zlaf_cd_read_toc(device.c_str(), &raw, derr, sizeof(derr)) == ZLAF_OK && raw.audio_track_count > 0) {
                out_toc = toc_from_raw(device, raw);
                if (out_toc.tracks.empty()) {
                    err_out = "No audio tracks on " + device + ".";
                    return false;
                }
                return true;
            }
            if (derr[0]) {
                last_toc_err = derr;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(450));
    }
    err_out = "Timed out waiting for an audio CD in " + device + ".";
    if (!last_toc_err.empty()) {
        err_out += " Last TOC error: " + last_toc_err;
    } else {
        err_out += " No disc became ready.";
    }
    return false;
}

bool eject_optical_drive(
    const std::string &device,
    zlaf::studio::CancellationToken &cancel,
    std::string &detail,
    std::string &err_out
) {
    std::string busy;
    bool claimed = false;
    for (int attempt = 0; attempt < 10 && !cancel.is_cancelled(); ++attempt) {
        if (zlaf::studio::try_claim_optical_drive(device, "eject", &busy)) {
            claimed = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    if (cancel.is_cancelled()) {
        return false;
    }
    if (!claimed) {
        err_out = "Optical drive " + device + " is busy (" + busy + ").";
        return false;
    }
    char err[512]{};
    const int rc = zlaf_cd_tray_control(device.c_str(), 1, err, sizeof(err));
    zlaf::studio::release_optical_drive(device, "eject");
    if (rc != ZLAF_OK) {
        err_out = err[0] ? std::string(err) : ("Could not eject optical drive " + device + ".");
        return false;
    }
    detail = "Tray opened";
    return true;
}

void copy_tag_field(char *dst, size_t cap, const std::string &value) {
    if (cap == 0) {
        return;
    }
    const std::string trimmed = zlaf::studio::trim_ascii(value);
    const size_t n = std::min(cap - 1, trimmed.size());
    if (n > 0) {
        std::memcpy(dst, trimmed.data(), n);
    }
    dst[n] = '\0';
}

bool resolve_batch_online_missing(
    const std::string &in_file,
    const EncodeSettings &settings,
    const TagOverrides &base_overrides,
    zlaf::studio::CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress,
    TagOverrides &resolved_out,
    std::string &err_out
) {
    resolved_out = base_overrides;
    const std::string file_name = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(in_file).filename());

    std::string embedded_title;
    {
        zlaf_media_tags_t raw_tags{};
        if (zlaf_read_media_tags(in_file.c_str(), &raw_tags) == ZLAF_OK) {
            embedded_title = zlaf::studio::trim_ascii(raw_tags.title);
        }
        zlaf_free_media_tags(&raw_tags);
    }

    auto tinfo = zlaf::studio::inspect_audio_tags_and_art(in_file);
    if (embedded_title.empty()) {
        embedded_title = zlaf::studio::trim_ascii(tinfo.tag_value("title"));
    }
    apply_tag_override(tinfo.tags, "artist", base_overrides.artist);
    apply_tag_override(tinfo.tags, "album", base_overrides.album);
    apply_tag_override(tinfo.tags, "year", base_overrides.year);

    const bool want_art = settings.embed_art || settings.sidecar_art;
    std::vector<uint8_t> art = want_art
                                   ? (!base_overrides.artwork.empty() ? base_overrides.artwork : tinfo.art_bytes)
                                   : std::vector<uint8_t>{};

    const bool miss_artist = zlaf::studio::trim_ascii(tinfo.tag_value("artist")).empty();
    const bool miss_album = zlaf::studio::trim_ascii(tinfo.tag_value("album")).empty();
    const bool miss_year = zlaf::studio::trim_ascii(tinfo.tag_value("year")).empty();
    const bool need_art = want_art && art.empty();
    if (!miss_artist && !miss_album && !miss_year && !need_art) {
        return true;
    }

    const std::string req_title = embedded_title;
    const std::string req_artist = zlaf::studio::trim_ascii(tinfo.tag_value("artist"));
    if (req_title.empty() || req_artist.empty()) {
        err_out = "Online lookup for " + file_name +
                  " requires both an existing title and artist; add tags or disable automatic lookup.";
        return false;
    }
    if (cancel.is_cancelled()) return false;

    if (progress) progress("Searching iTunes for " + req_artist + " - " + req_title + "...");
    zlaf::studio::OnlineMetadataSearchHints hints;
    hints.title = req_title;
    hints.artist = req_artist;
    hints.album = zlaf::studio::trim_ascii(tinfo.tag_value("album"));
    if (tinfo.duration_sec > 0.0) {
        hints.duration_ms = static_cast<int32_t>(
            std::min<double>(tinfo.duration_sec * 1000.0, static_cast<double>(INT32_MAX))
        );
    }
    const auto hits = zlaf::studio::search_online_metadata(
        req_artist + " " + req_title,
        "single",
        "itunes",
        nullptr,
        cancel,
        progress,
        &hints
    );
    if (cancel.is_cancelled()) return false;

    const std::string want_t = norm_fold(req_title);
    const std::string want_a = norm_fold(req_artist);
    const std::string have_alb = norm_fold(tinfo.tag_value("album"));

    std::vector<zlaf::studio::OnlineMetadataCandidate> matches;
    std::set<std::string> distinct_album_years;
    for (const auto &hit : hits) {
        if (norm_fold(hit.title) == want_t &&
            norm_fold(hit.artist) == want_a &&
            (have_alb.empty() || norm_fold(hit.album) == have_alb)) {
            matches.push_back(hit);
            distinct_album_years.insert(norm_fold(hit.album) + "\x1F" + zlaf::studio::trim_ascii(hit.year));
        }
    }
    if (matches.empty()) {
        err_out = "No exact online match for " + file_name + "; no output was published for this track.";
        return false;
    }
    if (distinct_album_years.size() != 1) {
        err_out = "Online matches for " + file_name + " have ambiguous albums or years; no output was published for this track.";
        return false;
    }

    const auto &match = matches.front();
    if (miss_artist && !zlaf::studio::trim_ascii(match.artist).empty()) {
        resolved_out.artist = zlaf::studio::trim_ascii(match.artist);
        apply_tag_override(tinfo.tags, "artist", resolved_out.artist);
    }
    if (miss_album && !zlaf::studio::trim_ascii(match.album).empty()) {
        resolved_out.album = zlaf::studio::trim_ascii(match.album);
        apply_tag_override(tinfo.tags, "album", resolved_out.album);
    }
    if (miss_year && !zlaf::studio::trim_ascii(match.year).empty()) {
        resolved_out.year = zlaf::studio::trim_ascii(match.year);
        apply_tag_override(tinfo.tags, "year", resolved_out.year);
    }

    if (need_art && !match.art_urls.empty()) {
        if (progress) progress("Downloading artwork for " + file_name + "...");
        art = zlaf::studio::download_first_available_artwork(match.art_urls, cancel);
        if (cancel.is_cancelled()) return false;
        if (art.empty()) {
            err_out = "Artwork download failed for " + file_name + "; no output was published for this track.";
            return false;
        }
        zlaf::studio::RgbaImageBuffer decoded;
        if (!zlaf::studio::platform::decode_image_bytes_rgba(art, decoded)) {
            err_out = "Downloaded artwork for " + file_name + " is invalid; no output was published for this track.";
            return false;
        }
        resolved_out.artwork = art;
    }

    if (zlaf::studio::trim_ascii(tinfo.tag_value("artist")).empty() ||
        zlaf::studio::trim_ascii(tinfo.tag_value("album")).empty() ||
        zlaf::studio::trim_ascii(tinfo.tag_value("year")).empty() ||
        (need_art && art.empty())) {
        err_out = "Online match for " + file_name +
                  " did not provide all requested missing tags or artwork; no output was published for this track.";
        return false;
    }
    return true;
}

bool save_metadata_edit(
    const std::string &src,
    const std::string &dst,
    const std::string &title,
    const std::string &artist,
    const std::string &album,
    const std::string &year,
    const std::string &artwork_path,
    bool remove_artwork,
    std::string &saved_detail,
    std::string &err_out,
    bool apply_tags = true,
    bool apply_art = true
) {
    namespace fs = std::filesystem;
    if (!apply_tags && !apply_art) {
        err_out = "Enable Apply metadata tags or Apply album art in Settings > Metadata.";
        return false;
    }
    if (src.empty() || !fs::is_regular_file(zlaf::studio::u8_to_path(src))) {
        err_out = "Select a source audio file.";
        return false;
    }
    if (!apply_art) {
        remove_artwork = false;
    }
    std::vector<uint8_t> artwork;
    if (apply_art && !artwork_path.empty()) {
        artwork = read_binary_file(zlaf::studio::u8_to_path(artwork_path), err_out);
        if (!err_out.empty()) {
            return false;
        }
        zlaf::studio::RgbaImageBuffer decoded;
        if (!zlaf::studio::platform::decode_image_bytes_rgba(artwork, decoded)) {
            err_out = "Replacement artwork is not a valid decodable image.";
            return false;
        }
    }

    if (zlaf::studio::ascii_iends_with(src, ".7zlaf")) {
        if (dst.empty()) {
            err_out = "Choose an output .7ZLAF copy.";
            return false;
        }
        if (!zlaf::studio::ascii_iends_with(dst, ".7zlaf")) {
            err_out = "The output file must have a .7ZLAF extension.";
            return false;
        }
        if (paths_equal(src, dst)) {
            err_out = "Choose a new output file; the source cannot be overwritten.";
            return false;
        }
        if (fs::exists(zlaf::studio::u8_to_path(dst))) {
            err_out = "Output already exists: " + dst;
            return false;
        }

        std::string tags_json;
        if (apply_tags) {
            zlaf::studio::JsonObject merged;
            zlaf_probe_info_t probe{};
            if (zlaf_probe_file(src.c_str(), 0, &probe) == ZLAF_OK && probe.tags_json && probe.tags_json_len > 0) {
                zlaf::studio::JsonValue doc;
                if (zlaf::studio::parse_json(std::string_view(probe.tags_json, probe.tags_json_len), doc) &&
                    doc.is_object()) {
                    merged = doc.as_object();
                }
            }
            zlaf_free_probe_info(&probe);
            auto set_or_erase = [&](const char *key, const std::string &value) {
                const std::string trimmed = zlaf::studio::trim_ascii(value);
                if (trimmed.empty()) {
                    merged.erase(std::string(key));
                } else {
                    merged[key] = trimmed;
                }
            };
            set_or_erase("title", title);
            set_or_erase("artist", artist);
            set_or_erase("album", album);
            set_or_erase("year", year);
            tags_json = zlaf::studio::serialize_json(zlaf::studio::JsonValue(merged), false);
        }
        const auto parent = zlaf::studio::u8_to_path(dst).parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            fs::create_directories(parent, ec);
        }
        const int rc = zlaf_update_v5_metadata_file(
            src.c_str(),
            dst.c_str(),
            0,
            apply_tags ? tags_json.c_str() : nullptr,
            artwork.empty() ? nullptr : artwork.data(),
            artwork.size(),
            remove_artwork ? 1 : 0
        );
        if (rc != ZLAF_OK) {
            err_out = std::string("Metadata save failed: ") + zlaf_status_message(rc);
            return false;
        }
        saved_detail = "Saved metadata copy " + dst;
        return true;
    }

    zlaf_media_tags_t tags{};
    if (apply_tags) {
        copy_tag_field(tags.title, sizeof(tags.title), title);
        copy_tag_field(tags.artist, sizeof(tags.artist), artist);
        copy_tag_field(tags.album, sizeof(tags.album), album);
        copy_tag_field(tags.year, sizeof(tags.year), year);
    }
    if (!artwork.empty()) {
        tags.artwork_data = artwork.data();
        tags.artwork_len = artwork.size();
    }
    const int rc = zlaf_write_media_tags(
        src.c_str(),
        &tags,
        apply_tags ? 1 : 0,
        (apply_art && !artwork.empty()) ? 1 : 0,
        (apply_art && remove_artwork) ? 1 : 0
    );
    tags.artwork_data = nullptr;
    zlaf_free_media_tags(&tags);
    if (rc != ZLAF_OK) {
        err_out = std::string("Metadata save failed: ") + zlaf_status_message(rc);
        return false;
    }
    saved_detail = "Updated tags in " + src;
    return true;
}

int self_test_all_toggles(zlaf::slint_ui::StudioShell &ui, const std::filesystem::path &tmp_root) {
    namespace fs = std::filesystem;
    auto fail = [](const char *msg) {
        std::fprintf(stderr, "SELF-TEST FAILED (all-toggles): %s\n", msg);
        return 1;
    };

    const auto tdir = tmp_root / "all_toggles";
    std::error_code ec;
    fs::create_directories(tdir, ec);

    // 1. Unified sidecar key mapping & legacy migration (true wins)
    if (settings_toggle_store_key("sidecar_cover_art_var") != "conversion/sidecar_cover_art" ||
        settings_toggle_store_key("batch_sidecar_cover_art_var") != "conversion/sidecar_cover_art" ||
        settings_toggle_store_key("cd_sidecar_cover_art_var") != "conversion/sidecar_cover_art") {
        return fail("sidecar_cover_art_* keys did not unify to conversion/sidecar_cover_art");
    }
    {
        const auto mig_path = tdir / "sidecar_mig.json";
        zlaf::studio::SettingsStore s(mig_path, false);
        s.set_bool("placeholders/sidecar_cover_art_var", false);
        s.set_bool("placeholders/batch_sidecar_cover_art_var", true);
        s.set_bool("placeholders/cd_sidecar_cover_art_var", false);
        s.save();
        migrate_legacy_audio_settings(s);
        if (!s.get_bool("conversion/sidecar_cover_art", false) ||
            s.contains("placeholders/sidecar_cover_art_var") ||
            s.contains("placeholders/batch_sidecar_cover_art_var") ||
            s.contains("placeholders/cd_sidecar_cover_art_var")) {
            return fail("legacy sidecar migration failed (true must win and old keys removed)");
        }
    }

    // 2. Same-length Settings tab switch (Playback 5 <-> Batch 5) + reset all 31 toggles
    {
        const auto s_path = tdir / "toggles_reset.json";
        zlaf::studio::SettingsStore s(s_path, false);
        for (const auto &spec : zlaf::studio::kStudioLegacyToggles) {
            s.set_bool(settings_toggle_store_key(spec.key), !spec.default_val);
        }
        s.save();
        ui.set_settings_category_index(1);  // Playback (5)
        publish_settings_toggles(ui, s);
        const auto playback_rows = ui.get_category_toggles();
        ui.set_settings_category_index(4);  // Batch converter (5)
        publish_settings_toggles(ui, s);
        const auto batch_rows = ui.get_category_toggles();
        if (!playback_rows || !batch_rows ||
            playback_rows->row_count() != 5 || batch_rows->row_count() != 5) {
            return fail("expected Playback and Batch categories to both have 5 toggles");
        }
        if (ss(batch_rows->row_data(0)->key) != "batch_embed_art_var") {
            return fail("Batch category rows did not replace Playback rows cleanly");
        }
        // Reset all 31 toggles
        for (const auto &spec : zlaf::studio::kStudioLegacyToggles) {
            s.set_bool(settings_toggle_store_key(spec.key), spec.default_val);
        }
        s.save();
        publish_settings_toggles(ui, s);
        for (const auto &spec : zlaf::studio::kStudioLegacyToggles) {
            if (s.get_bool(settings_toggle_store_key(spec.key), !spec.default_val) != spec.default_val) {
                return fail("reset did not restore every kStudioLegacyToggles entry to default_val");
            }
        }
    }

    // 3. CD ripper per-row toggle followed by select_all(true) preserves rip == true on all rows
    {
        zlaf::studio::InlineUiDispatcher disp;
        zlaf::studio::AudioQueue q;
        zlaf::studio::PlayerController p(&q, &disp);
        zlaf::studio::SettingsStore s(tdir / "cd_selftest.json", false);
        auto ui_handle = zlaf::slint_ui::StudioShell::create();
        zlaf::slint_bridge::bind_cd_rip_controls(ui_handle, p, q, s, disp, nullptr, nullptr);
        zlaf::studio::CdDiscToc toc;
        toc.device = "TESTCD0";
        for (int i = 1; i <= 3; ++i) {
            zlaf::studio::CdTrackEntry tr;
            tr.track_number = i;
            tr.start_lba = i * 1000;
            tr.sectors = 1000;
            tr.duration_sec = 13.3;
            tr.title = "Track " + std::to_string(i);
            toc.tracks.push_back(tr);
        }
        zlaf::slint_bridge::publish_cd_rip_disc(*ui_handle, toc);
        ui_handle->invoke_request_cd_rip_toggle(0);
        if (ui_handle->get_cd_rip_tracks()->row_data(0)->rip) {
            return fail("request_cd_rip_toggle(0) did not clear row 0");
        }
        ui_handle->invoke_request_cd_rip_select_all(true);
        for (size_t i = 0; i < ui_handle->get_cd_rip_tracks()->row_count(); ++i) {
            if (!ui_handle->get_cd_rip_tracks()->row_data(i)->rip) {
                return fail("request_cd_rip_select_all(true) did not re-check all rows");
            }
        }
    }

    // 4. Single & Batch embed_art_var = false and sidecar_cover_art_var = true
    const auto wav_a = tdir / "src_a.wav";
    if (!write_synthetic_stereo_wav(wav_a, 44100u, 4410u, 440.0)) {
        return fail("failed writing synthetic wav_a");
    }
    const auto art_bytes = make_studio_demo_png(64, 64, false);
    const auto art_file = tdir / "cover.png";
    {
        std::ofstream ofs(art_file, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char *>(art_bytes.data()), static_cast<std::streamsize>(art_bytes.size()));
    }
    TagOverrides ov;
    ov.title = "Orig Title";
    ov.artist = "Orig Artist";
    ov.album = "Orig Album";
    ov.year = "2024";
    ov.artwork = art_bytes;

    zlaf::studio::CancellationToken cancel;
    zlaf::studio::EncoderLogBuffer elog;
    auto noop_prog = [](const std::string &) {};
    std::string summary, err;

    const auto no_art_dst = tdir / "no_art.7zlaf";
    EncodeSettings es_no_art;
    es_no_art.embed_art = false;
    es_no_art.sidecar_art = false;
    if (!encode_one_file(zlaf::studio::path_to_u8(wav_a), zlaf::studio::path_to_u8(no_art_dst),
                         es_no_art, cancel, noop_prog, elog, summary, err, &ov)) {
        return fail("encode_one_file (embed_art=false) failed");
    }
    {
        zlaf_probe_info_t probe{};
        if (zlaf_probe_file(zlaf::studio::path_to_u8(no_art_dst).c_str(), 1, &probe) != ZLAF_OK) {
            return fail("probe failed on no_art.7zlaf");
        }
        const bool has_embedded = (probe.artwork_len > 0);
        zlaf_free_probe_info(&probe);
        if (has_embedded) {
            return fail("embed_art=false still embedded artwork bytes");
        }
    }

    const auto sidecar_dir = tdir / "sidecar_out";
    const auto sidecar_dst = sidecar_dir / "track_sc.7zlaf";
    EncodeSettings es_sidecar;
    es_sidecar.embed_art = true;
    es_sidecar.sidecar_art = true;
    if (!encode_one_file(zlaf::studio::path_to_u8(wav_a), zlaf::studio::path_to_u8(sidecar_dst),
                         es_sidecar, cancel, noop_prog, elog, summary, err, &ov)) {
        return fail("encode_one_file (sidecar_art=true) failed");
    }
    {
        if (!fs::is_regular_file(sidecar_dir / "cover.7zart")) {
            return fail("sidecar_art=true did not write cover.7zart");
        }
        zlaf_probe_info_t probe{};
        if (zlaf_probe_file(zlaf::studio::path_to_u8(sidecar_dst).c_str(), 1, &probe) != ZLAF_OK) {
            return fail("probe failed on track_sc.7zlaf");
        }
        const std::string tags_s = (probe.tags_json && probe.tags_json_len > 0)
                                       ? std::string(probe.tags_json, probe.tags_json_len)
                                       : std::string();
        const bool embedded_present = (probe.artwork_len > 0);
        zlaf_free_probe_info(&probe);
        if (embedded_present || tags_s.find("art_file") == std::string::npos) {
            return fail("sidecar_art=true must set art_file tag and omit embedded 7ZART bytes");
        }
    }

    // 5. Recursive inspect_album_tools_pack & AlbumPack stage label & unified sidecar encoder_settings_from
    {
        zlaf::studio::SettingsStore ss_sync(tdir / "sidecar_sync.json", false);
        ss_sync.set_bool(settings_toggle_store_key("sidecar_cover_art_var"), true);
        if (!encoder_settings_from(ss_sync, false).sidecar_art ||
            !encoder_settings_from(ss_sync, true).sidecar_art) {
            return fail("single and batch sidecar_art did not unify via conversion/sidecar_cover_art");
        }
        ss_sync.set_bool(settings_toggle_store_key("batch_sidecar_cover_art_var"), false);
        if (encoder_settings_from(ss_sync, false).sidecar_art ||
            encoder_settings_from(ss_sync, true).sidecar_art) {
            return fail("toggling batch_sidecar_cover_art_var=false did not sync single sidecar_art");
        }
    }
    {
        const auto pack_stages = make_encode_stage_model(EncodePipelineMode::AlbumPack, -1, false, false);
        if (!pack_stages || pack_stages->row_count() < 1 ||
            ss(pack_stages->row_data(0)->label) != "1. Probe / CUE") {
            return fail("AlbumPack encode-stages first pill must be '1. Probe / CUE'");
        }
    }
    const auto rec_root = tdir / "rec_album";
    const auto rec_sub = rec_root / "disc1";
    fs::create_directories(rec_sub, ec);
    if (!write_synthetic_stereo_wav(rec_sub / "01.wav", 44100u, 2205u, 440.0)) {
        return fail("failed writing recursive wav fixture");
    }
    if (inspect_album_tools_pack(zlaf::studio::path_to_u8(rec_root), false).valid) {
        return fail("non-recursive inspect_album_tools_pack should not find nested tracks");
    }
    if (!inspect_album_tools_pack(zlaf::studio::path_to_u8(rec_root), true).valid) {
        return fail("recursive inspect_album_tools_pack did not find nested tracks");
    }

    // 6. Metadata apply_tags_var & apply_art_var
    const auto meta_src = tdir / "meta_src.7zlaf";
    EncodeSettings es_emb;
    es_emb.embed_art = true;
    es_emb.sidecar_art = false;
    if (!encode_one_file(zlaf::studio::path_to_u8(wav_a), zlaf::studio::path_to_u8(meta_src),
                         es_emb, cancel, noop_prog, elog, summary, err, &ov)) {
        return fail("encode_one_file (meta_src) failed");
    }
    const auto meta_art_only = tdir / "meta_art_only.7zlaf";
    const auto art2 = make_studio_demo_png(64, 64, true);
    const auto art2_file = tdir / "cover2.png";
    {
        std::ofstream ofs(art2_file, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char *>(art2.data()), static_cast<std::streamsize>(art2.size()));
    }
    std::string detail;
    if (!save_metadata_edit(zlaf::studio::path_to_u8(meta_src), zlaf::studio::path_to_u8(meta_art_only),
                            "NEW TITLE", "NEW ARTIST", "NEW ALBUM", "1999",
                            zlaf::studio::path_to_u8(art2_file), false, detail, err, false, true)) {
        return fail("save_metadata_edit(apply_tags=false, apply_art=true) failed");
    }
    {
        zlaf_probe_info_t probe{};
        if (zlaf_probe_file(zlaf::studio::path_to_u8(meta_art_only).c_str(), 1, &probe) != ZLAF_OK) {
            return fail("probe failed on meta_art_only.7zlaf");
        }
        const std::string tj = (probe.tags_json && probe.tags_json_len > 0)
                                   ? std::string(probe.tags_json, probe.tags_json_len)
                                   : std::string();
        zlaf_free_probe_info(&probe);
        if (tj.find("Orig Title") == std::string::npos || tj.find("NEW TITLE") != std::string::npos) {
            return fail("apply_tags=false did not preserve original tags");
        }
    }
    const auto meta_tags_only = tdir / "meta_tags_only.7zlaf";
    if (!save_metadata_edit(zlaf::studio::path_to_u8(meta_src), zlaf::studio::path_to_u8(meta_tags_only),
                            "Updated Title", "Orig Artist", "Orig Album", "2025",
                            zlaf::studio::path_to_u8(art2_file), true, detail, err, true, false)) {
        return fail("save_metadata_edit(apply_tags=true, apply_art=false) failed");
    }
    {
        zlaf_probe_info_t probe{};
        if (zlaf_probe_file(zlaf::studio::path_to_u8(meta_tags_only).c_str(), 1, &probe) != ZLAF_OK) {
            return fail("probe failed on meta_tags_only.7zlaf");
        }
        const bool kept_art = (probe.artwork_len > 0);
        const std::string tj = (probe.tags_json && probe.tags_json_len > 0)
                                   ? std::string(probe.tags_json, probe.tags_json_len)
                                   : std::string();
        zlaf_free_probe_info(&probe);
        if (!kept_art || tj.find("Updated Title") == std::string::npos) {
            return fail("apply_art=false did not preserve existing artwork while updating tags");
        }
    }
    if (save_metadata_edit(zlaf::studio::path_to_u8(meta_src), zlaf::studio::path_to_u8(tdir / "meta_none.7zlaf"),
                           "X", "Y", "Z", "2025", "", false, detail, err, false, false)) {
        return fail("save_metadata_edit(apply_tags=false, apply_art=false) should fail cleanly");
    }

    // 7. Playback autoload_sibling_folder_var on single-file add into empty queue
    {
        const auto sib_dir = tdir / "siblings";
        fs::create_directories(sib_dir, ec);
        const auto s1 = sib_dir / "t1.wav";
        const auto s2 = sib_dir / "t2.wav";
        if (!write_synthetic_stereo_wav(s1, 44100u, 1102u, 440.0) ||
            !write_synthetic_stereo_wav(s2, 44100u, 1102u, 550.0)) {
            return fail("failed writing sibling wav fixtures");
        }
        zlaf::studio::SettingsStore store_on(tdir / "sib_on.json", false);
        store_on.set_bool(settings_toggle_store_key("autoload_sibling_folder_var"), true);
        zlaf::studio::AudioQueue q_on;
        add_files_with_sibling_policy(q_on, store_on, {zlaf::studio::path_to_u8(s1)});
        if (q_on.items.size() != 2) {
            return fail("autoload_sibling_folder_var=true did not queue sibling files");
        }

        zlaf::studio::SettingsStore store_off(tdir / "sib_off.json", false);
        store_off.set_bool(settings_toggle_store_key("autoload_sibling_folder_var"), false);
        zlaf::studio::AudioQueue q_off;
        add_files_with_sibling_policy(q_off, store_off, {zlaf::studio::path_to_u8(s1)});
        if (q_off.items.size() != 1) {
            return fail("autoload_sibling_folder_var=false should queue only the selected file");
        }
    }

    // 8. Diagnostics auto-export & terminal_batch_all pinning
    {
        const auto diag_dir = tdir / "diag_exe";
        fs::create_directories(diag_dir, ec);
        zlaf::studio::SessionDiagnosticsBuffer d;
        std::filesystem::path log_file;
        bool used_fb = false;
        if (!d.set_auto_export(true, diag_dir, diag_dir, &log_file, &used_fb) ||
            log_file.empty() || !fs::is_regular_file(log_file)) {
            return fail("set_auto_export(true) did not create daily zlaf_studio_*.log");
        }
        d.log("batch", "Self-test batch event");
        const std::string pinned = d.latest_line_for_enabled_terminals(
            [](std::string_view k) { return k == "terminal_batch_all"; }
        );
        if (pinned.find("[BATCH]") == std::string::npos) {
            return fail("terminal_batch_all did not pin [BATCH] diagnostics line");
        }
        d.set_auto_export(false, diag_dir, diag_dir);
    }

    return 0;
}

void sync_mini_player(
    zlaf::slint_ui::MiniPlayerWindow &mini,
    const zlaf::slint_ui::StudioShell &ui,
    bool include_artwork,
    bool include_spectrum
) {
    mini.set_now_playing_title(ui.get_now_playing_title());
    if (ss(ui.get_now_playing_title()) == "No track loaded") {
        mini.set_now_playing_artist(slint::SharedString());
    } else {
        mini.set_now_playing_artist(ui.get_now_playing_detail());
    }
    mini.set_transport_time_label(ui.get_transport_time_label());
    mini.set_transport_playing(ui.get_transport_playing());
    mini.set_shuffle_enabled(ui.get_shuffle_enabled());
    mini.set_loop_mode_label(ui.get_loop_mode_label());
    if (!mini.get_seek_dragging()) {
        mini.set_seek_position(ui.get_seek_position());
    }
    if (!mini.get_volume_dragging()) {
        mini.set_volume_percent(ui.get_volume_percent());
    }
    if (mini.get_volume_control_enabled() != ui.get_volume_control_enabled()) {
        mini.set_volume_control_enabled(ui.get_volume_control_enabled());
    }
    if (mini.get_ui_scale_percent() != ui.get_ui_scale_percent()) {
        mini.invoke_apply_ui_scale_percent(ui.get_ui_scale_percent());
    }
    const bool theme_changed = ss(mini.get_color_theme()) != ss(ui.get_color_theme());
    if (theme_changed) {
        mini.invoke_apply_color_theme(ui.get_color_theme());
    }
    const bool shell_tinted = ui.get_dynamic_palette_on();
    if (shell_tinted) {
        const slint::Color primary = ui.get_active_art_tint();
        const slint::Color accent = ui.get_theme_accent();
        const auto &cached_tint = last_synced_art_tint();
        slint::Color secondary = primary;
        if (cached_tint.active &&
            cached_tint.primary.red() == primary.red() &&
            cached_tint.primary.green() == primary.green() &&
            cached_tint.primary.blue() == primary.blue()) {
            secondary = cached_tint.secondary;
        } else {
            float h = 0.f, s = 0.f, l = 0.f;
            rgb_to_hsl(primary.red(), primary.green(), primary.blue(), h, s, l);
            secondary = hsl_color(
                std::fmod(h + 0.14f, 1.0f),
                std::clamp(s, 0.35f, 0.88f),
                ui.get_theme_is_dark() ? 0.46f : 0.56f,
                255
            );
        }
        const slint::Color cur_mini = mini.get_active_art_tint();
        if (theme_changed || !mini.get_dynamic_palette_on() ||
            cur_mini.red() != primary.red() ||
            cur_mini.green() != primary.green() ||
            cur_mini.blue() != primary.blue()) {
            mini.invoke_apply_art_tint(true, primary, secondary, accent);
        }
    } else if (mini.get_dynamic_palette_on()) {
        const slint::Color none{};
        mini.invoke_apply_art_tint(false, none, none, none);
    }

    const bool is_album = ui.get_is_album_container();
    mini.set_is_album_container(is_album);
    if (is_album) {
        const int active_trk = std::max(1, ui.get_scrubber_active_track_number());
        const int total_trks = std::max(1, ui.get_scrubber_total_tracks());
        mini.set_album_track_badge(slint::SharedString(
            "Album \u00b7 " + std::to_string(active_trk) + "/" + std::to_string(total_trks)
        ));
    } else {
        mini.set_album_track_badge(slint::SharedString(""));
    }

    const bool auto_hide = ui.get_mini_auto_hide_controls();
    if (mini.get_auto_hide_controls() != auto_hide) {
        mini.set_auto_hide_controls(auto_hide);
    }
    const bool show_viz = ui.get_overlay_visualizer_enabled();
    const bool viz_toggled = mini.get_show_visualizer() != show_viz;
    if (viz_toggled) {
        mini.set_show_visualizer(show_viz);
    }
    const auto &dark_viz = last_dark_viz_palette();
    mini.set_viz_bar_top(dark_viz.bar_top);
    mini.set_viz_bar_bottom(dark_viz.bar_bottom);
    mini.set_viz_rms_l_color(dark_viz.rms_l);
    mini.set_viz_rms_r_color(dark_viz.rms_r);
    mini.set_viz_well_border(dark_viz.well_border);
    mini.set_viz_meter_groove(dark_viz.meter_groove);

    const bool shell_has_track_art = ui.get_now_playing_has_track_art();
    const slint::Image shell_art = ui.get_now_playing_artwork();
    const bool art_differs =
        mini.get_now_playing_has_artwork() != shell_has_track_art ||
        (shell_has_track_art &&
         (mini.get_now_playing_artwork().size().width != shell_art.size().width ||
          mini.get_now_playing_artwork().size().height != shell_art.size().height));
    if (include_artwork || art_differs) {
        mini.set_now_playing_has_artwork(shell_has_track_art);
        if (shell_has_track_art) {
            mini.set_now_playing_artwork(shell_art);
        } else {
            mini.set_now_playing_artwork(slint::Image{});
        }
    }
    if (include_spectrum || include_artwork || art_differs || viz_toggled) {
        mini.set_spectrum_bands(ui.get_spectrum_bands());
        mini.set_waveform_rms_l(ui.get_waveform_rms_l());
        mini.set_waveform_rms_r(ui.get_waveform_rms_r());
    }
}

int run_interactive(int argc, char **argv) {
    const char *override_settings = std::getenv("ZLAF_SCREENSHOT_SETTINGS");
    const bool isolated_settings = (override_settings != nullptr && override_settings[0] != '\0');
    const auto settings_path = isolated_settings
                                   ? zlaf::studio::u8_to_path(override_settings)
                                   : zlaf::studio::SettingsStore::resolve_default_settings_path();
    zlaf::slint_bridge::ShellModel model(settings_path, !isolated_settings);
    migrate_legacy_audio_settings(model.store);
    model.status = "Ready — add audio files, then double-click a queued track to play.";

    std::optional<ScopedTempDir> screenshot_demo_dir;
    install_termination_handlers();
    zlaf::slint_bridge::SlintUiDispatcher dispatcher;
    zlaf::studio::AudioQueue queue;
    zlaf::studio::PlayerController player(&queue, &dispatcher);
    player.bind_settings_store(&model.store);
    zlaf::slint_bridge::VisualiserBridge viz(player);

    auto ui = zlaf::slint_ui::StudioShell::create();
    ui->set_replaygain_mode_index(replaygain_mode_to_index(player.replaygain_mode()));
    ui->set_true_peak_limiter_enabled(player.true_peak_limiter_enabled());

    zlaf::studio::platform::WinPlatformBridge win_platform_bridge(
        &player,
        &dispatcher,
        [&](const std::string &msg) {
            ui->set_footer_status(slint::SharedString(msg));
        }
    );
    zlaf::studio::platform::LinuxMprisBridge linux_mpris_bridge(
        &player,
        &dispatcher,
        [&](const std::string &) {}
    );
    {
        const auto default_art_path = locate_existing({
            std::filesystem::path("assets") / "default-album-art.png",
            std::filesystem::path("default-album-art.png"),
        });
        if (!default_art_path.empty()) {
            auto png_bytes = read_file_bytes(default_art_path);
            if (!png_bytes.empty()) {
                win_platform_bridge.set_default_artwork_bytes(png_bytes);
                linux_mpris_bridge.set_default_artwork_bytes(std::move(png_bytes));
            }
        }
    }
    linux_mpris_bridge.set_raise_callback([&]() {
        ui->show();
    });
    linux_mpris_bridge.set_quit_callback([&]() {
        slint::quit_event_loop();
    });
    linux_mpris_bridge.start();

    AlbumMetaEditorState album_meta_editor;
    std::vector<std::string> album_tools_loadable_paths;
    ui->set_version_label(slint::SharedString(model.version));
    ui->set_status_text(slint::SharedString(model.status));
    ui->set_settings_path(slint::SharedString(zlaf::slint_bridge::path_display(model.settings_path)));
    ui->set_optical_drive_label(slint::SharedString("No optical drive"));
    ui->set_audio_output_notice(slint::SharedString(audio_output_notice_text()));
    ui->set_show_linux_setup(model.show_linux_setup_controls());
    ui->set_xdg_installed(model.xdg_installed());
    ui->set_footer_status(slint::SharedString(default_platform_footer_status()));
#ifdef _WIN32
    ui->set_mica_supported(zlaf::studio::platform::windows_mica_supported());
#else
    ui->set_mica_supported(false);
#endif
    appearance_to_ui(*ui, model.appearance());
#ifdef _WIN32
    ui->set_aero_glass_supported(!zlaf::studio::platform::is_windows_high_contrast());
#else
    ui->set_aero_glass_supported(zlaf::studio::platform::is_linux_compositor_active());
#endif
    const std::string discogs_token = model.store.get_string(kDiscogsTokenKey);
    zlaf::studio::set_discogs_user_token(discogs_token);
    ui->set_discogs_token(slint::SharedString(discogs_token));
    const auto exe_dir = zlaf::studio::platform::get_win32_executable_dir();
    const auto fallback_app_dir = model.store.file_path().parent_path();
    zlaf::studio::SessionDiagnosticsBuffer diagnostics;
    auto terminal_toggle_enabled = [&](std::string_view key) -> bool {
        const bool default_val = (key == "terminal_changelog_all");
        return model.store.get_bool(settings_toggle_store_key(key), default_val);
    };
    auto refresh_pinned_diagnostics_footer = [&]() {
        const std::string pinned = diagnostics.latest_line_for_enabled_terminals(terminal_toggle_enabled);
        ui->set_footer_status(slint::SharedString(
            pinned.empty() ? std::string(default_platform_footer_status()) : pinned
        ));
    };
    auto sync_diagnostics_auto_export = [&](bool announce) {
        const bool want_export = model.store.get_bool(settings_toggle_store_key("export_logs_var"), false);
        std::filesystem::path log_file;
        bool used_fallback = false;
        if (!want_export) {
            diagnostics.set_auto_export(false, exe_dir, fallback_app_dir, &log_file, &used_fallback);
            const std::string msg = "Auto-export logs disabled.";
            ui->set_diagnostics_status(slint::SharedString(msg));
            if (announce) {
                ui->set_settings_status_line(slint::SharedString(msg));
                ui->set_status_text(slint::SharedString(msg));
            }
            return;
        }
        if (diagnostics.set_auto_export(true, exe_dir, fallback_app_dir, &log_file, &used_fallback)) {
            const std::string msg = "Auto-exporting session logs to " +
                                    zlaf::slint_bridge::path_display(log_file) +
                                    (used_fallback ? " (fallback app data folder)" : "");
            ui->set_diagnostics_status(slint::SharedString(msg));
            if (announce) {
                ui->set_settings_status_line(slint::SharedString(msg));
                ui->set_status_text(slint::SharedString(msg));
            }
        } else {
            const std::string msg = "Auto-export logs could not open a writable ZLAF Logs file.";
            ui->set_diagnostics_status(slint::SharedString(msg));
            if (announce) {
                ui->set_settings_status_line(slint::SharedString(msg));
                ui->set_status_text(slint::SharedString(msg));
            }
        }
    };
    {
        const auto diag = model.diagnostics();
        diagnostics.set_verbose(diag.verbose);
        sync_diagnostics_auto_export(false);
        diagnostics.log("online", zlaf::studio::discogs_token_configured()
                                      ? "Discogs provider enabled (personal token set)"
                                      : "Discogs provider skipped (no token in Settings > Metadata)");
        diagnostics.log("app", "7ZLAF Studio " + model.version + " started (Slint RF Desktop)");
        diagnostics.log("settings", "Settings file: " + zlaf::slint_bridge::path_display(model.settings_path));
        diagnostics.log_verbose("runtime", build_runtime_info_line());
#ifndef _WIN32
        const std::string helper = zlaf::studio::platform::linux_file_dialog_helper();
        diagnostics.log("picker", helper.empty() ? "No file chooser: no FileChooser portal and no zenity/kdialog/yad/qarma on PATH"
                                                 : "File dialog helper: " + helper);
#endif
        refresh_pinned_diagnostics_footer();
    }
    bool about_loaded = false;
    auto ensure_about_loaded = [&]() {
        if (!about_loaded) {
            populate_about_texts(*ui);
            about_loaded = true;
        }
    };
    ensure_about_loaded();
    ui->set_system_info_text(slint::SharedString("Detecting hardware..."));
    ui->set_system_info_status(slint::SharedString("Detecting hardware..."));
    ui->set_activity_text(slint::SharedString(model.status));
    apply_shell_min_size(*ui);
    bind_ui_scale(*ui, model);
    push_encoder_labels(*ui, model.store.get_v7_encoders_enabled());
    const EncoderUiState encoder_state = read_encoder_ui_state(model.store);
    apply_encoder_ui(*ui, encoder_state, &model.store);
    sync_encoder_format_version(model.store, encoder_state.id);
    sync_developer_ui_from_store(*ui, model.store);
    DevModeTapTracker dev_tap_tracker;
    std::string encoder_settings_warning = encoder_state.invalid ? encoder_state.warning : std::string{};
    NowPlayingArtwork now_playing_art;
    now_playing_art.allow_online = true;
    now_playing_art.dispatcher = &dispatcher;
    {
        auto sys_report = std::make_shared<std::string>();
        const auto settings_path_copy = model.settings_path;
        auto alive = now_playing_art.session_alive;
        player.run_job(
            "SystemInfo",
            [sys_report, settings_path_copy](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &
            ) {
                *sys_report = build_system_info_report({}, settings_path_copy);
            },
            [&, sys_report, alive]() {
                if (!alive->load() || player.is_closing()) return;
                ui->set_system_info_text(slint::SharedString(*sys_report));
                ui->set_system_info_status(slint::SharedString(
                    "Detection finished. Source and any provider failures are listed in the report."
                ));
            }
        );
    }
    OutputStatusState output_state;
    std::array<int, 10> eq_gains{};
    for (int i = 0; i < 10; ++i) {
        eq_gains[static_cast<size_t>(i)] =
            std::clamp(model.store.get_int("audio/eq_band_" + std::to_string(i), 0), -12, 12);
    }
    ui->set_eq_band_0(static_cast<float>(eq_gains[0]));
    ui->set_eq_band_1(static_cast<float>(eq_gains[1]));
    ui->set_eq_band_2(static_cast<float>(eq_gains[2]));
    ui->set_eq_band_3(static_cast<float>(eq_gains[3]));
    ui->set_eq_band_4(static_cast<float>(eq_gains[4]));
    ui->set_eq_band_5(static_cast<float>(eq_gains[5]));
    ui->set_eq_band_6(static_cast<float>(eq_gains[6]));
    ui->set_eq_band_7(static_cast<float>(eq_gains[7]));
    ui->set_eq_band_8(static_cast<float>(eq_gains[8]));
    ui->set_eq_band_9(static_cast<float>(eq_gains[9]));

    std::optional<slint::ComponentHandle<zlaf::slint_ui::MiniPlayerWindow>> mini_window;
    now_playing_art.on_palette_changed = [&]() {
        apply_visualizer_palette(
            *ui,
            mini_window ? &**mini_window : nullptr,
            now_playing_art.tint,
            ui->get_visualizer_art_colors()
        );
        if (mini_window) {
            sync_mini_player(**mini_window, *ui, false, false);
        }
    };
    apply_visualizer_palette(*ui, nullptr, now_playing_art.tint, ui->get_visualizer_art_colors());

    std::function<void()> apply_appearance_hook;
    bind_color_theme(*ui, model, [&]() {
        if (!now_playing_art.suppress_theme) now_playing_art.reapply_theme(*ui);
        apply_visualizer_palette(
            *ui,
            mini_window ? &**mini_window : nullptr,
            now_playing_art.tint,
            ui->get_visualizer_art_colors()
        );
        if (mini_window) {
            sync_mini_player(**mini_window, *ui, false, false);
        }
        if (apply_appearance_hook) apply_appearance_hook();
    });
    apply_visualizer_palette(*ui, nullptr, now_playing_art.tint, ui->get_visualizer_art_colors());

    const int restored = model.last_page();
    if (restored >= 0 && restored < ui->get_page_count()) {
        ui->set_current_page(restored);
    }

    auto sync_viz_wanted = [&]() {
        const bool on_player =
            !ui->get_full_screen_active() && !ui->get_mini_player_active() && ui->get_current_page() == 0;
        const bool on_fs = ui->get_full_screen_active() && ui->get_overlay_visualizer_enabled();
        const bool on_mini = ui->get_mini_player_active() && ui->get_overlay_visualizer_enabled();
        viz.set_visualizer_wanted(on_player || on_fs || on_mini);
        apply_visualizer_palette(
            *ui,
            mini_window ? &**mini_window : nullptr,
            now_playing_art.tint,
            ui->get_visualizer_art_colors()
        );
    };
    sync_viz_wanted();

    auto sync_open_mini = [&](bool include_artwork, bool force, bool include_spectrum = false) {
        if (!mini_window) {
            return;
        }
        if (!force && !(*mini_window)->window().is_visible()) {
            return;
        }
        sync_mini_player(**mini_window, *ui, include_artwork, include_spectrum || force);
    };

    auto sync_audio_output_busy = [&]() {
        ui->set_audio_output_busy(player.has_job("OutputDevices") || player.has_job("VerifyBitPerfect"));
    };

    auto rebuild_audio_output_ui = [&](std::string_view saved_key) {
        const int idx = build_audio_output_list(
            output_state.inventory,
            saved_key,
            output_state.output_labels,
            output_state.output_keys
        );
        ui->set_audio_output_labels(string_model(output_state.output_labels));
        ui->set_audio_output_index(idx);
    };

    struct HwVolCache {
        std::string key;
        bool exclusive = false;
        bool supported = true;
        bool probed = false;
    };
    auto hw_vol_cache = std::make_shared<HwVolCache>();
    auto resolve_volume_control_enabled = [&](bool excl, std::string_view key) -> bool {
        if (!excl) {
            return true;
        }
        if (player.has_loaded_track() && player.is_playing()) {
            return player.hardware_volume_available();
        }
        if (hw_vol_cache->key != key || hw_vol_cache->exclusive != excl) {
            hw_vol_cache->key = std::string(key);
            hw_vol_cache->exclusive = excl;
            hw_vol_cache->supported = true; // default enabled while async probe runs
            hw_vol_cache->probed = false;
        }
        if (!hw_vol_cache->probed && !player.has_job("HwVolProbe") && !player.is_closing()) {
            const std::string req_key = hw_vol_cache->key;
            const bool req_excl = excl;
            auto probed_result = std::make_shared<bool>(true);
            auto alive = now_playing_art.session_alive;
            player.run_job(
                "HwVolProbe",
                [req_key, probed_result](
                    zlaf::studio::CancellationToken &,
                    const std::function<void(const std::string &)> &,
                    std::string &
                ) {
                    int supported = 0;
                    const int rc = zlaf_audio_device_supports_hardware_volume(
                        req_key.empty() ? nullptr : req_key.c_str(),
                        &supported,
                        nullptr,
                        0
                    );
                    *probed_result = (rc == ZLAF_OK && supported != 0);
                },
                [&, hw_vol_cache, req_key, req_excl, probed_result, alive]() {
                    if (!alive->load() || player.is_closing()) return;
                    if (hw_vol_cache->key != req_key || hw_vol_cache->exclusive != req_excl) {
                        return;
                    }
                    hw_vol_cache->supported = *probed_result;
                    hw_vol_cache->probed = true;
                    if (player.exclusive_enabled() && !player.is_playing()) {
                        ui->set_volume_control_enabled(*probed_result);
                    }
                }
            );
        }
        return hw_vol_cache->supported;
    };

    auto apply_playback_routing = [&](bool announce_warning = false) {
        const bool excl = model.store.get_bool(settings_toggle_store_key("exclusive_var"), false);
        int idx = ui->get_audio_output_index();
        if (idx < 0 || idx >= static_cast<int>(output_state.output_keys.size())) {
            idx = 0;
        }
        const std::string selected_key = output_state.output_keys[static_cast<size_t>(idx)];
        const std::string selected_label = output_state.output_labels[static_cast<size_t>(idx)];
        output_state.routing_warning = compute_routing_warning(output_state.inventory, selected_key, excl);
        if (announce_warning && !output_state.routing_warning.empty()) {
            ui->set_status_text(slint::SharedString(output_state.routing_warning));
        }
        player.set_output_routing(selected_key, selected_label, excl);
        ui->set_volume_control_enabled(resolve_volume_control_enabled(excl, selected_key));
    };

    auto sync_dsp_and_routing_from_store = [&](bool announce_warning = false) {
        const bool eq_on = model.store.get_bool(settings_toggle_store_key("eq_on_var"), true);
        const bool cd_c2 = model.store.get_bool(settings_toggle_store_key("cd_use_c2_var"), false);
        const bool cd_bp = model.store.get_bool(settings_toggle_store_key("cd_bitperfect_var"), true);
        ui->set_eq_enabled(eq_on);
        ui->set_cd_use_c2(cd_c2);
        player.set_equalizer(eq_on, eq_gains);
        player.set_cd_playback_options(cd_c2, cd_bp);
        apply_playback_routing(announce_warning);
    };

    auto refresh_transport = [&]() {
        const bool has_loaded = player.has_loaded_track();
        const double active_dur = has_loaded ? player.duration_seconds() : 0.0;
        bool active_row_missing_len = false;
        if (has_loaded && active_dur > 0.0 && player.current_index() >= 0) {
            if (const auto qrows = ui->get_queue_rows()) {
                if (const auto r = qrows->row_data(static_cast<size_t>(player.current_index()))) {
                    active_row_missing_len = (ss(r->length) == "\xE2\x80\x94" || ss(r->length).empty());
                }
            }
        }
        if (ui->get_active_queue_index() != player.current_index() || active_row_missing_len) {
            push_queue_to_ui(*ui, queue, player.current_index(), active_dur);
        }
        push_album_scrubber_state(*ui, player);
        push_transport_readout(*ui, player, ui->get_seek_dragging());
        push_now_playing(*ui, player, now_playing_art);
        ui->set_output_status_label(slint::SharedString(output_state.resolve_output_status(player)));
        const bool bypassed =
            player.exclusive_enabled() ||
            (player.has_loaded_track() && player.current_item().is_cd_track && player.cd_dsp_bypass());
        ui->set_dsp_bypassed(bypassed);
        int out_idx = ui->get_audio_output_index();
        const std::string out_key =
            (out_idx >= 0 && out_idx < static_cast<int>(output_state.output_keys.size()))
                ? output_state.output_keys[static_cast<size_t>(out_idx)]
                : std::string{};
        ui->set_volume_control_enabled(resolve_volume_control_enabled(player.exclusive_enabled(), out_key));
        win_platform_bridge.refresh();
        linux_mpris_bridge.refresh();
        sync_open_mini(true, false, false);
    };

    rebuild_audio_output_ui(model.store.get_string(audio_device_store_key()));
    sync_dsp_and_routing_from_store(false);
    push_spectrum_to_ui(*ui, viz);
    push_queue_to_ui(*ui, queue, player.current_index());
    refresh_transport();

    zlaf::studio::AudioDevicePoller audio_poller(&model.store, &dispatcher);
    audio_poller.set_callbacks(
        [&](const std::vector<zlaf::studio::AudioEndpointChoice> &devs) {
            output_state.inventory = devs;
            const std::string saved_key = model.store.get_string(audio_device_store_key());
            rebuild_audio_output_ui(saved_key);
            const bool had_verify = !output_state.verify_status_override.empty();
            apply_playback_routing(false);
            if (had_verify && !player.is_playing()) {
                output_state.last_stream_output_status = player.last_output_status();
            }
            sync_audio_output_busy();
            refresh_transport();
        },
        [&](const zlaf::studio::AudioEndpointChoice &added) {
            const std::string msg = "Audio output connected: " + format_audio_endpoint_label(added);
            diagnostics.log("audio", msg);
            ui->set_status_text(slint::SharedString(msg));
        }
    );
    audio_poller.rescan_async();
    now_playing_art.on_ready = [&]() {
        if (!now_playing_art.session_alive->load() || player.is_closing()) return;
        now_playing_art.cache_key.clear();
        refresh_transport();
    };

    std::string last_glass_status;
    bool appearance_retry = false;
    auto apply_appearance_now = [&]() {
        auto *mini = mini_window ? &**mini_window : nullptr;
        const std::string status = apply_window_appearance(*ui, mini, model.appearance(), &appearance_retry);
        if (appearance_retry) {
            return;
        }
        if (status != last_glass_status) {
            diagnostics.log("appearance", status);
            last_glass_status = status;
        }
    };
    apply_appearance_hook = apply_appearance_now;
    slint::Timer blur_debounce_timer;
    auto persist_appearance = [&]() {
        const auto before = model.appearance();
        auto now = appearance_from_ui(*ui);
        model.set_appearance(now);
        appearance_to_ui(*ui, now);
        apply_appearance_now();
        if (before.album_art_background != now.album_art_background) {
            blur_debounce_timer.stop();
            now_playing_art.refresh_main_backdrop(*ui, now.album_art_background, now.background_blur_px);
        } else if (before.background_blur_px != now.background_blur_px) {
            blur_debounce_timer.start(
                slint::TimerMode::SingleShot,
                std::chrono::milliseconds(80),
                [&]() {
                    const auto live = model.appearance();
                    now_playing_art.refresh_main_backdrop(
                        *ui,
                        live.album_art_background,
                        live.background_blur_px
                    );
                }
            );
        }
        if (before.visualizer_art_colors != now.visualizer_art_colors) {
            apply_visualizer_palette(
                *ui,
                mini_window ? &**mini_window : nullptr,
                now_playing_art.tint,
                now.visualizer_art_colors
            );
        }
        if (before.overlay_visualizer != now.overlay_visualizer) {
            sync_viz_wanted();
        }
        if (before.visualizer_art_colors != now.visualizer_art_colors ||
            before.overlay_visualizer != now.overlay_visualizer ||
            before.mini_auto_hide_controls != now.mini_auto_hide_controls) {
            sync_open_mini(false, false, before.overlay_visualizer != now.overlay_visualizer);
        }
        if (before.aero_glass != now.aero_glass || before.transparent_window != now.transparent_window) {
            diagnostics.log_verbose(
                "appearance",
                std::string("Aero glass ") + (now.aero_glass ? "on" : "off") + ", transparent window " +
                    (now.transparent_window ? "on (" + std::to_string(now.window_opacity_percent) + "%)" : "off")
            );
        }
    };

    EncodePipelineState encode_pipe_state;
    player.set_callbacks(zlaf::studio::PlayerCallbacks{
        .on_changed =
            [&]() {
                refresh_transport();
            },
        .on_status =
            [&](const std::string &msg) {
                ui->set_status_text(slint::SharedString(msg));
                ui->set_activity_text(slint::SharedString(msg));
                diagnostics.log_verbose("status", msg);
                if (ui->get_encode_busy()) {
                    append_encode_log(*ui, "» " + msg);
                    ui->set_encode_progress_label(slint::SharedString(msg));
                    if (msg.rfind("File ", 0) == 0) {
                        const size_t colon = msg.find(':');
                        if (colon != std::string::npos) {
                            encode_pipe_state.file_prefix = msg.substr(0, colon) + " \xC2\xB7 ";
                            encode_pipe_state.active_stage = 0;
                            ui->set_encode_stages(make_encode_stage_model(encode_pipe_state.mode, 0, false, false));
                        }
                    }
                }
            },
        .on_job_failed =
            [&](const std::string &msg) {
                ui->set_status_text(slint::SharedString(msg));
                ui->set_activity_text(slint::SharedString(msg));
                diagnostics.log("job", "Failed: " + msg);
                if (ui->get_encode_busy()) {
                    drain_encoder_log_to_ui(*ui, player, diagnostics, encode_pipe_state);
                    const int err_stage = std::clamp(encode_pipe_state.active_stage, 0, 5);
                    ui->set_encode_stages(make_encode_stage_model(encode_pipe_state.mode, err_stage, false, true));
                    append_encode_log(*ui, "FAILED: " + msg);
                    ui->set_encode_progress_label(slint::SharedString("Failed: " + msg));
                }
                // CD rip workstream: re-enable the form if the worker failed before its UI guard ran.
                ui->set_cd_rip_busy(false);
                ui->set_album_tools_busy(false);
                ui->set_album_meta_busy(false);
                sync_audio_output_busy();
                now_playing_art.cache_key.clear();
                push_queue_to_ui(
                    *ui,
                    queue,
                    player.current_index(),
                    player.has_loaded_track() ? player.duration_seconds() : 0.0
                );
                refresh_transport();
            },
        .on_track_loaded =
            [&](const zlaf::studio::QueueItem &, const zlaf::studio::TrackMetadataInfo &) {
                push_queue_to_ui(
                    *ui,
                    queue,
                    player.current_index(),
                    player.has_loaded_track() ? player.duration_seconds() : 0.0
                );
                refresh_transport();
                win_platform_bridge.on_track_loaded();
                linux_mpris_bridge.on_track_loaded();
            },
    });

    ui->on_select_page([&](int index) {
        model.set_last_page(index);
        ui->set_status_text(slint::SharedString("page " + std::to_string(index)));
        sync_viz_wanted();
    });
    ui->on_request_open_settings([&]() {
        publish_settings_toggles(*ui, model.store);
        ui->set_diagnostics_log_text(slint::SharedString(diagnostics.text(400)));
        ensure_about_loaded();
        if (!encoder_settings_warning.empty()) {
            ui->set_settings_status_line(slint::SharedString(encoder_settings_warning));
        } else {
            ui->set_settings_status_line(slint::SharedString(build_runtime_info_line()));
        }
    });
    bool applying_encoder = false;
    ui->on_encoder_backend_selected([&](slint::SharedString value) {
        if (applying_encoder) {
            return;
        }
        applying_encoder = true;
        const bool dev_v7 = model.store.get_v7_encoders_enabled();
        std::string id = encoder_id_from_ui_value(ss(value), dev_v7);
        if (!dev_v7 && id == ZLAF_BACKEND_V7_CHUNKED) {
            id = ZLAF_BACKEND_V6_STANDARD;
        }
        EncoderUiState next;
        next.id = id;
        next.index = encoder_index_for_id(id, dev_v7);
        next.note = encoder_note_for(id);
        apply_encoder_ui(*ui, next, &model.store);
        encoder_settings_warning.clear();
        if (write_encoder_backend(model.store, id)) {
            ui->set_status_text(slint::SharedString(
                "Encoder backend: " + zlaf::studio::get_encoder_backend_spec(id).label
            ));
        }
        if (ui->get_album_tools_visible() && ui->get_album_tools_mode() == 0) {
            const bool tool_v7 = dev_v7 && (id == ZLAF_BACKEND_V7_CHUNKED);
            publish_album_tools_inspection(
                *ui,
                inspect_album_tools_pack(ss(ui->get_album_tools_pack_input()), false, tool_v7),
                false
            );
        }
        applying_encoder = false;
    });
    ui->on_compression_profile_selected([&](slint::SharedString value) {
        const std::string norm = normalize_compression_profile(ss(value));
        model.store.set_string("conversion/encoder_profile", norm);
        model.store.save();
        ui->set_compression_profile_index(compression_profile_to_index(norm));
        const std::string msg = "Compression profile: " + norm;
        ui->set_status_text(slint::SharedString(msg));
        diagnostics.log("encoder", msg);
    });
    ui->on_version_label_tapped([&]() {
        const auto outcome = dev_tap_tracker.register_tap(
            model.store.get_developer_enabled(),
            std::chrono::steady_clock::now()
        );
        if (outcome.unlocked) {
            model.store.set_developer_enabled(true);
            model.store.save();
            sync_developer_ui_from_store(*ui, model.store);
            diagnostics.log("developer", "Developer options enabled via 4-tap version gesture");
        }
        if (!outcome.message.empty()) {
            ui->set_settings_status_line(slint::SharedString(outcome.message));
            ui->set_status_text(slint::SharedString(outcome.message));
        }
    });
    ui->on_toggle_v7_encoder_option([&](slint::SharedString scope_ss, bool checked) {
        const std::string scope = ss(scope_ss);
        if (scope == "enable") {
            model.store.set_v7_encoders_enabled(checked);
            if (!checked &&
                zlaf::studio::normalize_encoder_backend_id(
                    model.store.get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
                ) == ZLAF_BACKEND_V7_CHUNKED) {
                write_encoder_backend(model.store, ZLAF_BACKEND_V6_STANDARD);
            }
            model.store.save();
            sync_developer_ui_from_store(*ui, model.store);
            const std::string msg = checked
                ? "V7 chunked encoders enabled (available in Settings -> Conversion -> Encoder backend)."
                : "V7 chunked encoders disabled (V7 decoding remains always active).";
            diagnostics.log("developer", msg);
            ui->set_settings_status_line(slint::SharedString(msg));
            ui->set_status_text(slint::SharedString(msg));
        }
    });
    ui->on_v7_chunk_ms_selected([&](int chunk_ms) {
        const int norm = zlaf::studio::normalize_v7_chunk_ms(chunk_ms);
        model.store.set_v7_chunk_ms(norm);
        model.store.save();
        ui->set_v7_chunk_ms_index(v7_chunk_ms_to_index(norm));
        const std::string msg = (norm == 0)
            ? "V7 chunk duration: Auto (4 s)"
            : ("V7 chunk duration: " + std::to_string(norm / 1000) + " s");
        ui->set_settings_status_line(slint::SharedString(msg));
        diagnostics.log("developer", msg);
    });
    ui->on_v7_decode_workers_selected([&](int workers) {
        const int norm = zlaf::studio::normalize_v7_decode_workers(workers);
        model.store.set_v7_decode_workers(norm);
        model.store.save();
        ui->set_v7_decode_workers_index(v7_decode_workers_to_index(norm));
        const std::string msg = (norm == 0)
            ? "V7 decode workers: Auto (physical cores)"
            : ("V7 decode workers: " + std::to_string(norm));
        ui->set_settings_status_line(slint::SharedString(msg));
        diagnostics.log("developer", msg);
    });
    ui->on_request_disable_developer_options([&]() {
        ui->invoke_settings_info_close();
        dev_tap_tracker.reset();
        model.store.set_developer_enabled(false);
        model.store.set_v7_encoders_enabled(false);
        if (zlaf::studio::normalize_encoder_backend_id(
                model.store.get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
            ) == ZLAF_BACKEND_V7_CHUNKED) {
            write_encoder_backend(model.store, ZLAF_BACKEND_V6_STANDARD);
        }
        model.store.save();
        sync_developer_ui_from_store(*ui, model.store);
        const std::string msg = "Developer options disabled.";
        ui->set_settings_status_line(slint::SharedString(msg));
        ui->set_status_text(slint::SharedString(msg));
        diagnostics.log("developer", msg);
    });
    ui->on_request_close_settings([&]() {
        persist_appearance();
    });
    ui->on_request_settings_save([&]() {
        persist_appearance();
        ui->set_status_text(slint::SharedString("Settings saved"));
    });
    int published_toggle_category = -1;
    ui->on_settings_changed([&]() {
        persist_appearance();
        if (published_toggle_category != ui->get_settings_category_index()) {
            published_toggle_category = ui->get_settings_category_index();
            publish_settings_toggles(*ui, model.store);
        }
    });
    ui->on_setting_toggled([&](slint::SharedString key_ss, bool checked) {
        const std::string key = ss(key_ss);
        model.store.set_bool(settings_toggle_store_key(key), checked);
        model.store.save();
        const std::string feedback = settings_toggle_label(key) + ": " + (checked ? "enabled" : "disabled");
        ui->set_settings_status_line(slint::SharedString(feedback));
        ui->set_status_text(slint::SharedString(feedback));
        if (key == "verbose_logging_var") {
            diagnostics.set_verbose(checked);
            diagnostics.log("diagnostics", checked ? "Verbose logging enabled" : "Verbose logging disabled");
        } else if (key == "export_logs_var") {
            sync_diagnostics_auto_export(true);
        } else if (key == "cd_use_c2_var") {
            ui->set_cd_use_c2(checked);
            sync_dsp_and_routing_from_store(false);
            refresh_transport();
        } else if (key == "cd_ctdb_var") {
            ui->set_cd_use_ctdb(checked);
        } else if (key == "cd_embed_art_var") {
            ui->set_cd_embed_art(checked);
        } else if (key == "batch_override_tags_var") {
            ui->set_batch_override_tags_enabled(checked);
        } else if (key == "exclusive_var" || key == "eq_on_var" || key == "cd_bitperfect_var") {
            if (key == "exclusive_var") {
                output_state.verify_status_override.clear();
            }
            sync_dsp_and_routing_from_store(key == "exclusive_var");
            refresh_transport();
        } else if (zlaf::studio::ascii_istarts_with(key, "terminal_")) {
            refresh_pinned_diagnostics_footer();
        }
        diagnostics.log_verbose("settings", key + " = " + (checked ? "on" : "off"));
        publish_settings_toggles(*ui, model.store);
    });
    ui->on_replaygain_mode_selected([&](slint::SharedString value) {
        const std::string mode = replaygain_label_to_mode(ss(value), ui->get_replaygain_mode_index());
        ui->set_replaygain_mode_index(replaygain_mode_to_index(mode));
        player.set_replaygain_options(mode, ui->get_true_peak_limiter_enabled());
        const std::string msg = "ReplayGain 2.0 mode: " + mode +
                                (ui->get_true_peak_limiter_enabled() ? " (4x true-peak limiter -0.3 dBFS on)" : " (limiter off)");
        diagnostics.log("audio", msg);
        ui->set_settings_status_line(slint::SharedString(msg));
        ui->set_status_text(slint::SharedString(msg));
    });
    ui->on_true_peak_limiter_toggled([&](bool enabled) {
        const char *mode = replaygain_index_to_mode(ui->get_replaygain_mode_index());
        player.set_replaygain_options(mode, enabled);
        const std::string msg = std::string("4x True-Peak Limiter (-0.3 dBFS): ") + (enabled ? "enabled" : "disabled");
        diagnostics.log("audio", msg);
        ui->set_settings_status_line(slint::SharedString(msg));
        ui->set_status_text(slint::SharedString(msg));
    });
    ui->on_audio_output_selected([&](slint::SharedString value) {
        const std::string val_str = ss(value);
        const int cur_idx = ui->get_audio_output_index();
        int selected_idx = -1;
        if (cur_idx >= 0 && cur_idx < static_cast<int>(output_state.output_labels.size()) &&
            output_state.output_labels[static_cast<size_t>(cur_idx)] == val_str) {
            selected_idx = cur_idx;
        } else {
            for (size_t i = 0; i < output_state.output_labels.size(); ++i) {
                if (output_state.output_labels[i] == val_str) {
                    selected_idx = static_cast<int>(i);
                    break;
                }
            }
        }
        if (selected_idx < 0 || selected_idx >= static_cast<int>(output_state.output_keys.size())) {
            return;
        }
        ui->set_audio_output_index(selected_idx);
        const std::string chosen_key = output_state.output_keys[static_cast<size_t>(selected_idx)];
        model.store.set_string(audio_device_store_key(), chosen_key);
        model.store.save();
        output_state.verify_status_override.clear();
        apply_playback_routing(true);
        refresh_transport();
    });
    ui->on_request_refresh_audio_outputs([&]() {
        if (player.has_job("OutputDevices")) {
            return;
        }
        auto holder = std::make_shared<std::vector<zlaf::studio::AudioEndpointChoice>>();
        ui->set_audio_output_busy(true);
        player.run_job(
            "OutputDevices",
            [holder](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &
            ) {
                *holder = zlaf::studio::enumerate_audio_endpoints();
            },
            [&, holder]() {
                output_state.inventory = *holder;
                const std::string saved_key = model.store.get_string(audio_device_store_key());
                rebuild_audio_output_ui(saved_key);
                const bool had_verify = !output_state.verify_status_override.empty();
                apply_playback_routing(false);
                if (had_verify && !player.is_playing()) {
                    output_state.last_stream_output_status = player.last_output_status();
                }
                sync_audio_output_busy();
                refresh_transport();
                const int cnt = static_cast<int>(
                    std::count_if(holder->begin(), holder->end(), [](const auto &d) { return !d.key.empty(); })
                );
                const std::string msg =
                    "Found " + std::to_string(cnt) + " output devices. Shared playback honors the selection; "
                    "bit-perfect requires an exclusive hardware endpoint.";
                ui->set_settings_status_line(slint::SharedString(msg));
                ui->set_status_text(slint::SharedString(msg));
            }
        );
    });
    ui->on_request_verify_bitperfect([&]() {
        if (player.has_job("VerifyBitPerfect")) {
            return;
        }
        int idx = ui->get_audio_output_index();
        if (idx < 0 || idx >= static_cast<int>(output_state.output_keys.size())) {
            idx = 0;
        }
        const std::string key_copy = output_state.output_keys[static_cast<size_t>(idx)];
        uint32_t sr = 44100u;
        uint16_t ch = 2u;
        uint16_t sw = 2u;
        if (player.has_loaded_track() && player.current_meta().sample_rate > 0) {
            const auto &meta = player.current_meta();
            sr = meta.sample_rate;
            ch = meta.channels > 0 ? meta.channels : 2u;
            sw = (meta.sample_width >= 1 && meta.sample_width <= 4) ? meta.sample_width : 2u;
        }
        auto detail_str = std::make_shared<std::string>();
        auto ok_flag = std::make_shared<bool>(false);
        ui->set_audio_output_busy(true);
        player.run_job(
            "VerifyBitPerfect",
            [key_copy, sr, ch, sw, detail_str, ok_flag](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &err_out
            ) {
                uint16_t cbytes = 0;
                uint16_t vbits = 0;
                char detail[512]{};
                const int rc = zlaf_check_bitperfect_format(
                    key_copy.empty() ? nullptr : key_copy.c_str(),
                    sr,
                    ch,
                    sw,
                    &cbytes,
                    &vbits,
                    detail,
                    sizeof(detail)
                );
                *ok_flag = (rc == ZLAF_OK);
                if (detail[0] != '\0') {
                    *detail_str = detail;
                } else if (rc != ZLAF_OK) {
                    err_out = zlaf_status_message(rc);
                } else {
                    *detail_str = "Bit-perfect format verified.";
                }
            },
            [&, detail_str, ok_flag]() {
                output_state.verify_status_override = *detail_str;
                output_state.last_stream_output_status = player.last_output_status();
                sync_audio_output_busy();
                refresh_transport();
                ui->set_settings_status_line(slint::SharedString(*detail_str));
                ui->set_status_text(slint::SharedString(*detail_str));
                diagnostics.log("audio", std::string(*ok_flag ? "Verify bit-perfect OK: " : "Verify bit-perfect: ") + *detail_str);
            }
        );
    });
    auto ui_alive = std::make_shared<std::atomic<bool>>(true);
    std::function<void(std::function<void()>)> safe_post = [ui_alive](std::function<void()> fn) {
        try {
            slint::invoke_from_event_loop([ui_alive, fn = std::move(fn)]() {
                if (ui_alive->load()) {
                    fn();
                }
            });
        } catch (...) {
        }
    };
    diagnostics.set_listener([safe_post, &model, ui](std::string_view subsystem, std::string_view formatted_line) {
        const std::string_view toggle_key =
            zlaf::studio::SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem(subsystem);
        if (toggle_key.empty()) {
            return;
        }
        const bool default_val = (toggle_key == "terminal_changelog_all");
        if (!model.store.get_bool(settings_toggle_store_key(toggle_key), default_val)) {
            return;
        }
        const std::string line(formatted_line);
        safe_post([ui, line]() {
            ui->set_footer_status(slint::SharedString(line));
        });
    });
    auto file_dialog_open = std::make_shared<std::atomic<bool>>(false);
    // Win32 COM dialogs are modal on the UI thread; Linux helper processes block, so they run
    // on a worker and the result comes back through the Slint event loop.
    auto run_picker = [&](std::string label, auto pick, auto done) {
        using Result = decltype(pick());
        if (!zlaf::slint_bridge::native_file_dialog_available()) {
            const std::string hint = zlaf::slint_bridge::file_dialog_unavailable_hint();
            ui->set_status_text(slint::SharedString(hint));
            diagnostics.log("picker", label + ": " + hint);
            return;
        }
        if (file_dialog_open->exchange(true)) {
            ui->set_status_text(slint::SharedString("A file dialog is already open."));
            return;
        }
        diagnostics.log_verbose("picker", "Opening " + label);
        if (!zlaf::slint_bridge::file_dialogs_run_on_worker()) {
            Result result = pick();
            file_dialog_open->store(false);
            done(std::move(result));
            return;
        }
        auto deliver = std::make_shared<decltype(done)>(std::move(done));
        std::thread([pick = std::move(pick), deliver, busy = file_dialog_open, alive = ui_alive]() mutable {
            auto result = std::make_shared<Result>(pick());
            try {
                slint::invoke_from_event_loop([deliver, result, busy, alive]() {
                    busy->store(false);
                    if (alive->load()) {
                        (*deliver)(std::move(*result));
                    }
                });
            } catch (...) {
                busy->store(false);
            }
        }).detach();
    };
    ui->on_request_export_diagnostics([&]() {
        const auto default_dir = model.settings_path.parent_path() / "ZLAF Logs";
        const auto suggested = default_dir / zlaf::studio::SessionDiagnosticsBuffer::default_export_name(
            std::chrono::system_clock::now()
        );
        void *owner = shell_owner_hwnd(*ui);
        const std::string initial = zlaf::studio::path_to_u8(suggested);
        run_picker(
            "diagnostics export",
            [owner, initial]() {
                return zlaf::slint_bridge::pick_save_path(
                    owner, "Export diagnostics log", initial, "log", {{"Log files", "*.log;*.txt"}}
                );
            },
            [&](std::string path) {
                if (path.empty()) {
                    ui->set_diagnostics_status(slint::SharedString("Export cancelled."));
                    return;
                }
                std::string err;
                if (diagnostics.export_to(zlaf::studio::u8_to_path(path), err)) {
                    ui->set_diagnostics_status(slint::SharedString("Exported to " + path));
                    diagnostics.log("diagnostics", "Exported log to " + path);
                } else {
                    ui->set_diagnostics_status(slint::SharedString(err));
                }
            }
        );
    });
    ui->on_discogs_token_edited([&](slint::SharedString value) {
        const std::string token = zlaf::studio::trim_ascii(ss(value));
        const bool had = zlaf::studio::discogs_token_configured();
        model.store.set_string(kDiscogsTokenKey, token);
        model.store.save();
        zlaf::studio::set_discogs_user_token(token);
        if (had != !token.empty()) {
            diagnostics.log("online", token.empty() ? "Discogs token cleared; provider disabled"
                                                    : "Discogs token set; provider enabled");
        }
    });
    ui->on_request_clear_diagnostics([&]() {
        diagnostics.clear();
        diagnostics.log("diagnostics", "Log cleared");
        ui->set_diagnostics_status(slint::SharedString("Diagnostics log cleared."));
        refresh_pinned_diagnostics_footer();
    });
    ui->on_request_about([&]() {
        ensure_about_loaded();
        ui->set_about_visible(true);
    });
    ui->on_request_changelog([&]() {
        publish_changelog(*ui, ui->get_changelog_filter_index());
        ui->set_changelog_visible(true);
        diagnostics.log("changelog", "Opened full change log (filter " +
                                         std::to_string(ui->get_changelog_filter_index()) + ")");
    });
    ui->on_request_changelog_filter([&](int filter) {
        publish_changelog(*ui, filter);
        diagnostics.log("changelog", "Filtered change log (filter " + std::to_string(filter) + ")");
    });
    ui->on_request_open_changelog_file([&]() {
        const auto path = find_changelog_html();
        if (path.empty() || !open_file_with_shell(path)) {
            ui->set_status_text(slint::SharedString(
                "The bundled full change log HTML could not be opened."
            ));
            return;
        }
        ui->set_status_text(slint::SharedString("Opened offline full change log."));
    });
    ui->on_request_licenses([&]() {
        publish_license_labels(*ui);
        ui->set_license_doc_index(0);
        ui->set_license_doc_text(slint::SharedString(load_license_text(kLicenseDocs[0].label)));
        ui->set_licenses_visible(true);
    });
    ui->on_request_license_doc([&](slint::SharedString label) {
        ui->set_license_doc_text(slint::SharedString(load_license_text(std::string(label.data()))));
    });
    ui->on_request_reset_settings([&]() {
        model.set_appearance(zlaf::slint_bridge::AppearanceSettings{});
        model.set_color_theme("dark");
        model.set_ui_scale_percent(0);
        model.store.set_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD);
        model.store.set_string("encoder/format_version", zlaf::studio::encoder_generation_ui_label(ZLAF_BACKEND_V6_STANDARD));
        for (const auto &spec : zlaf::studio::kStudioLegacyToggles) {
            model.store.set_bool(settings_toggle_store_key(spec.key), spec.default_val);
        }
        model.store.set_bool(kCdAutoLookupKey, true);
        model.store.set_bool("cd/single_file_album", false);
        model.store.set_bool("batch/include_subfolders", true);
        model.store.set_bool("batch/pack_single_album", false);
        model.store.set_bool("conversion/sidecar_cover_art", false);
        model.store.set_string(audio_device_store_key(), "");
        model.store.reset_developer_options();
        dev_tap_tracker.reset();
        sync_developer_ui_from_store(*ui, model.store);
        ui->set_cd_use_c2(false);
        ui->set_cd_use_ctdb(false);
        ui->set_cd_embed_art(true);
        ui->set_cd_single_file_album(false);
        ui->set_batch_include_subfolders(true);
        ui->set_batch_pack_single_album(false);
        ui->set_batch_override_tags_enabled(false);
        if (!ui->get_encode_busy()) {
            encode_pipe_state.mode = EncodePipelineMode::PerFile;
            encode_pipe_state.active_stage = -1;
            ui->set_encode_stages(make_encode_stage_model(EncodePipelineMode::PerFile, -1, false, false));
        }
        diagnostics.set_verbose(false);
        sync_diagnostics_auto_export(false);
        refresh_pinned_diagnostics_footer();
        eq_gains.fill(0);
        for (int i = 0; i < 10; ++i) {
            model.store.set_int("audio/eq_band_" + std::to_string(i), 0);
        }
        ui->set_eq_band_0(0.0f);
        ui->set_eq_band_1(0.0f);
        ui->set_eq_band_2(0.0f);
        ui->set_eq_band_3(0.0f);
        ui->set_eq_band_4(0.0f);
        ui->set_eq_band_5(0.0f);
        ui->set_eq_band_6(0.0f);
        ui->set_eq_band_7(0.0f);
        ui->set_eq_band_8(0.0f);
        ui->set_eq_band_9(0.0f);
        player.set_replaygain_options("off", true);
        ui->set_replaygain_mode_index(0);
        ui->set_true_peak_limiter_enabled(true);
        model.store.save();
        publish_settings_toggles(*ui, model.store);
        encoder_settings_warning.clear();
        applying_encoder = true;
        apply_encoder_ui(*ui, read_encoder_ui_state(model.store));
        applying_encoder = false;
        appearance_to_ui(*ui, zlaf::slint_bridge::AppearanceSettings{});
        apply_appearance_now();
        ui->invoke_apply_color_theme(slint::SharedString("dark"));
        ui->invoke_apply_ui_scale_percent(0);
        blur_debounce_timer.stop();
        const auto defaults = model.appearance();
        now_playing_art.refresh_main_backdrop(*ui, defaults.album_art_background, defaults.background_blur_px);
        now_playing_art.reapply_theme(*ui);
        apply_visualizer_palette(
            *ui,
            mini_window ? &**mini_window : nullptr,
            now_playing_art.tint,
            defaults.visualizer_art_colors
        );
        sync_viz_wanted();
        output_state.verify_status_override.clear();
        output_state.routing_warning.clear();
        rebuild_audio_output_ui("");
        sync_dsp_and_routing_from_store(false);
        refresh_transport();
        sync_open_mini(false, false, true);
        ui->set_status_text(slint::SharedString("Settings reset to defaults"));
    });
    ui->on_request_refresh_system_info([&]() {
        ui->set_system_info_status(slint::SharedString("Detecting hardware..."));
        const auto report = build_system_info_report(last_glass_status, model.settings_path);
        ui->set_system_info_text(slint::SharedString(report));
        ui->set_system_info_status(slint::SharedString(
            "Detection finished. Source and any provider failures are listed in the report."
        ));
        ui->set_status_text(slint::SharedString("System info refreshed"));
    });
    ui->on_request_copy_system_info([&]() {
        const std::string report(ui->get_system_info_text().data());
        if (copy_utf8_to_clipboard(report)) {
            ui->set_system_info_status(slint::SharedString("Report copied to the clipboard."));
            ui->set_status_text(slint::SharedString("System info copied"));
        } else {
            ui->set_system_info_status(slint::SharedString("Could not copy the report to the clipboard."));
            ui->set_status_text(slint::SharedString("System info copy failed"));
        }
    });
    ui->on_request_about_slint([&]() {
        ui->set_status_text(slint::SharedString("AboutSlint acknowledged (RF Desktop 2.0)"));
    });
    struct OnlineSearchSession {
        std::vector<zlaf::studio::OnlineMetadataCandidate> candidates;
        int search_generation = 0;
        int apply_generation = 0;
    };
    auto online_search = std::make_shared<OnlineSearchSession>();

    // Tag fields of the page that opened the search: {artist, album, title}.
    auto origin_tag_hints = [&](int origin) -> std::array<std::string, 3> {
        switch (origin) {
        case 2:
            return {ss(ui->get_cd_artist()), ss(ui->get_cd_album()), {}};
        case 3: {
            std::string title = ss(ui->get_single_title());
            if (zlaf::studio::trim_ascii(title).empty() && !ss(ui->get_single_source_path()).empty()) {
                title = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(ss(ui->get_single_source_path())).stem());
            }
            return {ss(ui->get_single_artist()), ss(ui->get_single_album()), title};
        }
        case 4: {
            std::string album = ss(ui->get_batch_album());
            if (zlaf::studio::trim_ascii(album).empty() && !ss(ui->get_batch_input_folder()).empty()) {
                album = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(ss(ui->get_batch_input_folder())).filename());
            }
            return {ss(ui->get_batch_artist()), album, {}};
        }
        default:
            return {ss(ui->get_meta_artist()), ss(ui->get_meta_album()), ss(ui->get_meta_title())};
        }
    };
    ui->on_request_manual_online_search([&]() {
        const auto hints = origin_tag_hints(ui->get_manual_search_origin());
        const std::string seeded = zlaf::slint_bridge::seed_online_search_query(hints[0], hints[1], hints[2]);
        if (!seeded.empty()) {
            ui->set_manual_search_query(slint::SharedString(seeded));
        }
        diagnostics.log_verbose("online", "Manual search opened from page " +
                                              std::to_string(ui->get_manual_search_origin()));
        ui->set_status_text(slint::SharedString("Manual online search opened"));
    });
    ui->on_request_cancel_online_search([&, online_search]() {
        ++online_search->search_generation;
        player.cancel_job("OnlineSearch");
        ui->set_manual_search_busy(false);
    });
    ui->on_request_run_online_search([&, online_search]() {
        const std::string query = zlaf::studio::trim_ascii(ss(ui->get_manual_search_query()));
        if (query.empty()) {
            const std::string msg = "Enter an artist, album, or title before searching.";
            ui->set_manual_search_status(slint::SharedString(msg));
            ui->set_status_text(slint::SharedString(msg));
            return;
        }
        if (ui->get_manual_search_busy()) {
            return;
        }
        const int generation = ++online_search->search_generation;
        online_search->candidates.clear();
        ui->set_manual_search_results(string_model({}));
        ui->set_manual_search_links(string_model({}));
        ui->set_manual_search_first_discogs_link(slint::SharedString());
        ui->set_manual_search_selected(-1);
        ui->set_manual_search_busy(true);
        const std::string provider(
            zlaf::slint_bridge::online_metadata_provider_id(ui->get_manual_search_provider_index())
        );
        const std::string provider_label =
            provider == "itunes" ? "iTunes" : (provider == "discogs" ? "Discogs" : "MusicBrainz");
        const std::string searching = "Searching " + provider_label + " for \"" + query + "\"...";
        ui->set_manual_search_status(slint::SharedString(searching));
        ui->set_status_text(slint::SharedString(searching));

        const int origin = ui->get_manual_search_origin();
        const auto origin_hints = origin_tag_hints(origin);
        zlaf::studio::OnlineMetadataSearchHints hints;
        hints.artist = zlaf::studio::trim_ascii(origin_hints[0]);
        hints.album = zlaf::studio::trim_ascii(origin_hints[1]);
        hints.title = zlaf::studio::trim_ascii(origin_hints[2]);
        const std::string mode = (origin == 2 || origin == 4) ? "album" : "single";
        diagnostics.log("online", "Search " + provider + " (" + mode + "): " + query);
        auto holder = std::make_shared<std::vector<zlaf::studio::OnlineMetadataCandidate>>();
        auto error = std::make_shared<std::string>();
        player.run_job(
            "OnlineSearch",
            [query, provider, hints, holder, error, mode](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &
            ) {
                try {
                    *holder = zlaf::studio::search_online_metadata(
                        query,
                        mode,
                        provider,
                        nullptr,
                        cancel,
                        progress,
                        &hints
                    );
                } catch (const std::exception &ex) {
                    holder->clear();
                    *error = ex.what();
                }
            },
            [&, online_search, holder, error, generation, provider_label]() {
                if (generation != online_search->search_generation) {
                    return;
                }
                ui->set_manual_search_busy(false);
                if (!error->empty()) {
                    ui->set_manual_search_status(slint::SharedString(*error));
                    ui->set_status_text(slint::SharedString(*error));
                    return;
                }
                online_search->candidates = std::move(*holder);
                std::vector<std::string> rows;
                std::vector<std::string> links;
                std::string first_discogs_link;
                rows.reserve(online_search->candidates.size());
                links.reserve(online_search->candidates.size());
                for (const auto &candidate : online_search->candidates) {
                    rows.push_back(zlaf::slint_bridge::format_online_candidate_label(candidate));
                    links.push_back(zlaf::slint_bridge::discogs_release_url(candidate));
                    if (first_discogs_link.empty()) first_discogs_link = links.back();
                }
                ui->set_manual_search_results(string_model(rows));
                ui->set_manual_search_links(string_model(links));
                ui->set_manual_search_first_discogs_link(slint::SharedString(first_discogs_link));
                ui->set_manual_search_selected(rows.empty() ? -1 : 0);
                const std::string msg = rows.empty()
                    ? "No matching online results were found."
                    : ("Found " + std::to_string(rows.size()) + " " + provider_label + " result" +
                       (rows.size() == 1 ? "" : "s") +
                       ". Select one and click Apply selected.");
                diagnostics.log("online", msg);
                ui->set_manual_search_status(slint::SharedString(msg));
                ui->set_status_text(slint::SharedString(msg));
            }
        );
    });
    ui->on_request_open_discogs_release([&](slint::SharedString url) {
        const std::string target(url.data());
        const bool opened = open_discogs_release_in_browser(target);
        ui->set_status_text(slint::SharedString(
            opened ? "Opened " + target : "Could not open the Discogs release page."
        ));
    });
    std::optional<zlaf::studio::CdDiscToc> loaded_toc;
    std::optional<zlaf::studio::OnlineMetadataCandidate> loaded_cd_meta;
    std::vector<uint8_t> loaded_cd_art;
    std::string detected_cd_signature;
    std::string looked_up_cd_signature;
    std::string cd_monitor_error;
    uint64_t cd_disc_epoch = 0;
    const bool screenshot_mode = (std::getenv("ZLAF_SCREENSHOT_PAGE") != nullptr);

    auto sync_loaded_cd_queue_metadata = [&]() {
        if (!loaded_toc || loaded_toc->tracks.empty()) {
            return;
        }
        if (const auto model_rows = ui->get_cd_rip_tracks()) {
            for (size_t i = 0; i < model_rows->row_count(); ++i) {
                const auto row = model_rows->row_data(i);
                if (!row) continue;
                const std::string row_title = zlaf::studio::trim_ascii(ss(row->title));
                if (row_title.empty()) continue;
                for (auto &tr : loaded_toc->tracks) {
                    if (tr.track_number == row->number) {
                        tr.title = row_title;
                        break;
                    }
                }
            }
        }
        zlaf::studio::OnlineMetadataCandidate merged =
            loaded_cd_meta.value_or(zlaf::studio::OnlineMetadataCandidate{});
        const std::string artist = zlaf::studio::trim_ascii(ss(ui->get_cd_artist()));
        const std::string album = zlaf::studio::trim_ascii(ss(ui->get_cd_album()));
        const std::string year = zlaf::studio::trim_ascii(ss(ui->get_cd_year()));
        if (!artist.empty()) merged.artist = artist;
        if (!album.empty()) merged.album = album;
        if (!year.empty()) merged.year = year;
        merged.tracks = loaded_toc->tracks;
        loaded_cd_meta = std::move(merged);

        if (queue.has_cd_tracks(loaded_toc->device)) {
            queue.sync_cd_disc_tracks(*loaded_toc, &*loaded_cd_meta, loaded_cd_art, true);
            push_queue_to_ui(*ui, queue);
            player.queue_changed();
            now_playing_art.cache_key.clear();
            refresh_transport();
        }
    };

    ui->on_request_apply_online_search([&, online_search]() {
        const int row = ui->get_manual_search_selected();
        if (row < 0 || row >= static_cast<int>(online_search->candidates.size())) {
            const std::string msg = "Select a search result before applying it to Tags.";
            ui->set_manual_search_status(slint::SharedString(msg));
            ui->set_status_text(slint::SharedString(msg));
            return;
        }
        const auto candidate = online_search->candidates[static_cast<size_t>(row)];
        const auto fields = zlaf::slint_bridge::tags_from_online_candidate(candidate);
        const bool any_tag = !fields.title.empty() || !fields.artist.empty() || !fields.album.empty() ||
                             !fields.year.empty();
        if (!any_tag && !fields.has_artwork) {
            const std::string msg = "The selected result had no tags or cover art to apply.";
            ui->set_manual_search_status(slint::SharedString(msg));
            ui->set_status_text(slint::SharedString(msg));
            return;
        }
        const int generation = ++online_search->apply_generation;
        const int origin = ui->get_manual_search_origin();
        const bool to_meta = origin != 2 && origin != 3 && origin != 4;
        auto set_page_status = [&, origin, to_meta](const std::string &msg) {
            if (to_meta) {
                ui->set_meta_status(slint::SharedString(msg));
            } else if (origin == 2) {
                ui->set_cd_rip_meta_status(slint::SharedString(msg));
            } else if (origin == 4) {
                ui->set_batch_lookup_status(slint::SharedString(msg));
            }
            ui->set_manual_search_status(slint::SharedString(msg));
            ui->set_status_text(slint::SharedString(msg));
        };
        if (any_tag) {
            if (origin == 2) {
                apply_cd_online_fields(*ui, fields);
                apply_cd_track_titles(*ui, candidate.tracks);
                loaded_cd_meta = candidate;
                sync_loaded_cd_queue_metadata();
            } else if (origin == 3) {
                if (!fields.title.empty()) ui->set_single_title(slint::SharedString(fields.title));
                if (!fields.artist.empty()) ui->set_single_artist(slint::SharedString(fields.artist));
                if (!fields.album.empty()) ui->set_single_album(slint::SharedString(fields.album));
                if (!fields.year.empty()) ui->set_single_year(slint::SharedString(fields.year));
            } else if (origin == 4) {
                bool filled_any = false;
                if (!fields.artist.empty()) { ui->set_batch_artist(slint::SharedString(fields.artist)); filled_any = true; }
                if (!fields.album.empty()) { ui->set_batch_album(slint::SharedString(fields.album)); filled_any = true; }
                if (!fields.year.empty()) { ui->set_batch_year(slint::SharedString(fields.year)); filled_any = true; }
                if (filled_any) {
                    ui->set_batch_override_tags_enabled(true);
                    model.store.set_bool(settings_toggle_store_key("batch_override_tags_var"), true);
                    model.store.save();
                    publish_settings_toggles(*ui, model.store);
                }
            } else {
                apply_online_tag_fields(*ui, fields);
            }
        }
        const std::string discogs_url = zlaf::slint_bridge::discogs_release_url(candidate);
        const std::string attribution = discogs_url.empty()
            ? std::string()
            : " Data provided by Discogs (" + discogs_url + ").";
        diagnostics.log("online", "Applied " + fields.source + " result to page " + std::to_string(origin) +
                                      (discogs_url.empty() ? std::string() : " [" + discogs_url + "]"));
        if (to_meta && ui->get_current_page() != 5) {
            ui->invoke_go_to_page(5);
        }
        if (!fields.has_artwork) {
            const std::string msg = "Applied tags from " + fields.source + "." + attribution;
            set_page_status(to_meta ? msg + " Save metadata copy to write them." : msg);
            return;
        }
        set_page_status((any_tag ? "Applied tags from " + fields.source + "." + attribution + " " : std::string()) +
                        "Downloading cover art...");
        const std::string cd_device = ss(ui->get_cd_rip_device());
        const uint64_t expected_cd_epoch = cd_disc_epoch;

        auto art_bytes = std::make_shared<std::vector<uint8_t>>(candidate.art_bytes);
        const auto urls = candidate.art_urls;
        auto saved_path = std::make_shared<std::string>();
        auto art_error = std::make_shared<std::string>();
        player.run_job(
            "OnlineArt" + std::to_string(generation),
            [art_bytes, urls, saved_path, art_error](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &
            ) {
                try {
                    if (art_bytes->empty() && !urls.empty() && !cancel.is_cancelled()) {
                        if (progress) {
                            progress("Downloading cover art...");
                        }
                        *art_bytes = zlaf::studio::download_first_available_artwork(urls, cancel);
                    }
                    if (cancel.is_cancelled()) {
                        return;
                    }
                    if (art_bytes->empty()) {
                        *art_error = "No cover art was available for this result.";
                        return;
                    }
                    *saved_path = write_online_artwork_file(*art_bytes, *art_error);
                } catch (const std::exception &ex) {
                    *art_error = ex.what();
                    saved_path->clear();
                }
            },
            [&, online_search, generation, fields, any_tag, saved_path, art_error, art_bytes, origin, cd_device,
             expected_cd_epoch, set_page_status]() {
                if (generation != online_search->apply_generation) {
                    return;
                }
                const std::string prefix = any_tag ? "Applied tags from " + fields.source + ". " : std::string();
                if (!saved_path->empty()) {
                    std::string where = "Cover art is ready in the artwork field.";
                    if (origin == 2) {
                        if (expected_cd_epoch == cd_disc_epoch) {
                            zlaf::slint_bridge::set_cd_rip_cover_art(cd_device, *art_bytes);
                            loaded_cd_art = *art_bytes;
                            sync_loaded_cd_queue_metadata();
                        }
                        where = "Cover art is staged for the rip (" + std::to_string(art_bytes->size() / 1024) + " KB).";
                    } else if (origin == 3) {
                        ui->set_single_artwork_path(slint::SharedString(*saved_path));
                    } else if (origin == 4) {
                        ui->set_batch_artwork_path(slint::SharedString(*saved_path));
                    } else {
                        ui->set_meta_artwork_path(slint::SharedString(*saved_path));
                    }
                    set_page_status(prefix + where);
                    return;
                }
                set_page_status(prefix + (art_error->empty() ? "Cover art was not applied." : *art_error));
            }
        );
    });

    auto clear_loaded_cd_state = [&](const std::string &dev_to_remove) {
        ++cd_disc_epoch;
        player.cancel_job("CdLookup");
        player.cancel_job("DiscMonitor");
        ui->set_cd_lookup_busy(false);
        detected_cd_signature.clear();
        looked_up_cd_signature.clear();
        cd_monitor_error.clear();
        loaded_toc.reset();
        loaded_cd_meta.reset();
        loaded_cd_art.clear();
        zlaf::slint_bridge::clear_cd_rip_disc(*ui);
        if (!dev_to_remove.empty()) {
            queue.remove_cd_tracks(dev_to_remove);
            push_queue_to_ui(*ui, queue);
            player.queue_changed();
            refresh_transport();
        }
    };

    auto publish_drives = [&](const std::vector<std::string> &drives) {
        std::vector<std::string> rows = drives;
        std::string current = ss(ui->get_optical_drive_label());
        if (rows.empty()) {
            if (loaded_toc) {
                clear_loaded_cd_state(loaded_toc->device);
            }
            rows.emplace_back(kNoOpticalDrive);
            current = kNoOpticalDrive;
            ui->set_cd_playback_status(slint::SharedString("No optical drives found."));
        } else {
            if (std::find(rows.begin(), rows.end(), current) == rows.end()) {
                current = rows.front();
            }
            const bool same_loaded_drive =
                loaded_toc &&
                zlaf::studio::normalize_optical_device_id(loaded_toc->device) ==
                    zlaf::studio::normalize_optical_device_id(current);
            if (loaded_toc && !same_loaded_drive) {
                clear_loaded_cd_state(loaded_toc->device);
            }
            if (!same_loaded_drive) {
                ui->set_cd_playback_status(slint::SharedString(
                    "Found " + std::to_string(rows.size()) + " optical drive" +
                    (rows.size() == 1 ? "" : "s") + "; monitoring " + current + "."
                ));
            }
        }
        ui->set_optical_drives(string_model(rows));
        ui->set_optical_drive_label(slint::SharedString(current));
    };

    auto queue_cd = [&](const zlaf::studio::CdDiscToc &toc, bool play) {
        loaded_toc = toc;
        queue.sync_cd_disc_tracks(toc, loaded_cd_meta ? &*loaded_cd_meta : nullptr, loaded_cd_art, false);
        push_queue_to_ui(*ui, queue);
        player.queue_changed();
        int first = -1;
        const std::string want = zlaf::studio::normalize_optical_device_id(toc.device);
        for (int i = 0; i < static_cast<int>(queue.items.size()); ++i) {
            const auto &item = queue.items[static_cast<size_t>(i)];
            if (item.is_cd_track && zlaf::studio::normalize_optical_device_id(item.cd_device) == want) {
                first = i;
                break;
            }
        }
        ui->set_cd_playback_status(slint::SharedString(
            "Loaded " + std::to_string(toc.tracks.size()) + " CD tracks from " + toc.device + "."
        ));
        if (play && first >= 0) {
            ui->set_selected_track(first);
            player.play_index(first);
            ui->set_status_text(slint::SharedString(
                "Playing CD from " + toc.device + " (" + std::to_string(toc.tracks.size()) + " tracks)."
            ));
        } else {
            ui->set_status_text(slint::SharedString(
                "Loaded " + std::to_string(toc.tracks.size()) + " CD tracks from " + toc.device +
                " into player queue."
            ));
        }
        refresh_transport();
    };

    auto trigger_auto_cd_lookup_if_enabled = [&]() {
        if (!loaded_toc || loaded_toc->tracks.empty()) {
            return;
        }
        if (!model.store.get_bool(kCdAutoLookupKey, true)) {
            return;
        }
        const std::string sig = loaded_toc->signature();
        if (looked_up_cd_signature == sig || player.has_job("CdLookup")) {
            return;
        }
        looked_up_cd_signature = sig;
        ui->invoke_request_lookup_disc_online();
    };

    auto accept_detected_cd_disc = [&](const zlaf::studio::CdDiscToc &toc, bool force_queue, bool play) {
        loaded_toc = toc;
        loaded_cd_meta.reset();
        loaded_cd_art.clear();
        looked_up_cd_signature.clear();
        detected_cd_signature = toc.signature();
        cd_monitor_error.clear();
        zlaf::slint_bridge::publish_cd_rip_disc(*ui, toc);
        diagnostics.log("cd", "Loaded " + std::to_string(toc.tracks.size()) + " tracks from " +
                                  toc.device + " (DiscID " + toc.musicbrainz_disc_id + ")");
        const bool auto_queue = model.store.get_bool("placeholders/cd_auto_load_var", true);
        if (force_queue || play || auto_queue || queue.has_cd_tracks(toc.device)) {
            queue_cd(toc, play);
        } else {
            const std::string msg =
                "Loaded " + std::to_string(toc.tracks.size()) + " CD tracks from " + toc.device + ".";
            ui->set_cd_playback_status(slint::SharedString(msg));
            ui->set_status_text(slint::SharedString(msg));
        }
        trigger_auto_cd_lookup_if_enabled();
    };

    std::function<void()> poll_optical_disc;
    poll_optical_disc = [&]() {
        if (screenshot_mode || player.is_closing() || player.has_any_jobs()) {
            return;
        }
        const std::string dev = selected_optical_device(ui->get_optical_drive_label());
        if (!dev.empty() &&
            (!zlaf::studio::optical_drive_owner(dev).empty() || player.uses_cd_device(dev))) {
            return;
        }

        const uint64_t expected_epoch = cd_disc_epoch;
        const std::string prev_sig = detected_cd_signature;

        struct PollOutcome {
            std::string state;
            std::vector<std::string> drives;
            zlaf::studio::CdDiscToc toc;
            std::string error;
        };
        auto out = std::make_shared<PollOutcome>();

        player.run_job(
            "DiscMonitor",
            [dev, prev_sig, out](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &
            ) {
                if (dev.empty()) {
                    std::string list_err;
                    list_optical_drives(out->drives, list_err);
                    out->state = "drives";
                    return;
                }
                if (!zlaf::studio::optical_drive_owner(dev).empty()) {
                    out->state = "busy";
                    return;
                }
                int32_t st = 0;
                char err[512]{};
                if (zlaf_cd_drive_status(dev.c_str(), &st, err, sizeof(err)) != ZLAF_OK) {
                    out->state = "error";
                    out->error = err[0] ? std::string(err) : std::string();
                    return;
                }
                if (st != ZLAF_CD_STATUS_DISC_READY) {
                    out->state = (st == ZLAF_CD_STATUS_NO_MEDIA) ? "empty" : "pending";
                    return;
                }
                zlaf_cd_toc_t raw{};
                if (zlaf_cd_read_toc(dev.c_str(), &raw, err, sizeof(err)) != ZLAF_OK ||
                    raw.audio_track_count <= 0) {
                    out->state = "empty";
                    return;
                }
                out->toc = toc_from_raw(dev, raw);
                if (out->toc.tracks.empty()) {
                    out->state = "empty";
                    return;
                }
                out->state = (out->toc.signature() == prev_sig) ? "unchanged" : "new";
            },
            [&, expected_epoch, dev, out]() {
                if (out->state == "busy" || cd_disc_epoch != expected_epoch) {
                    return;
                }
                const std::string current_dev = selected_optical_device(ui->get_optical_drive_label());
                if (current_dev != dev) {
                    return;
                }
                if (out->state == "unchanged") {
                    return;
                }
                if (out->state == "drives") {
                    if (out->drives.empty()) {
                        return;
                    }
                    publish_drives(out->drives);
                    diagnostics.log("cd", "Detected " + std::to_string(out->drives.size()) +
                                              " optical drive(s); monitoring " + out->drives.front());
                    if (!player.is_closing()) {
                        slint::Timer::single_shot(std::chrono::milliseconds(50), [&]() {
                            if (poll_optical_disc) poll_optical_disc();
                        });
                    }
                    return;
                }
                if (out->state == "error") {
                    if (!out->error.empty() && out->error != cd_monitor_error) {
                        cd_monitor_error = out->error;
                        diagnostics.log("cd", "Automatic CD detection error on " + dev + ": " + out->error);
                    }
                    return;
                }
                cd_monitor_error.clear();
                if (out->state == "empty") {
                    if (!detected_cd_signature.empty() || loaded_toc) {
                        clear_loaded_cd_state(dev);
                        ui->set_cd_playback_status(slint::SharedString("Audio CD removed."));
                        ui->set_status_text(slint::SharedString("Audio CD removed."));
                        diagnostics.log("cd", "Audio CD removed from " + dev);
                    }
                } else if (out->state == "new") {
                    accept_detected_cd_disc(out->toc, false, false);
                }
            }
        );
    };

    auto refresh_optical = [&]() {
        // CD rip workstream: don't rescan the drive while a rip holds it.
        if (player.has_job("CdLoad") || player.has_job("CdEject") || player.has_job("CdRip")) {
            ui->set_status_text(slint::SharedString("Optical drive is busy."));
            return;
        }
        player.cancel_job("DiscMonitor");
        ui->set_status_text(slint::SharedString("Scanning optical drives..."));
        auto holder = std::make_shared<std::vector<std::string>>();
        player.run_job(
            "CdDrives",
            [holder](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &err_out
            ) {
                list_optical_drives(*holder, err_out);
            },
            [&, holder]() {
                publish_drives(*holder);
                ui->set_status_text(slint::SharedString(
                    "Found " + std::to_string(holder->size()) + " optical drives."
                ));
                if (!screenshot_mode && !holder->empty() && !player.is_closing()) {
                    slint::Timer::single_shot(std::chrono::milliseconds(50), [&]() {
                        if (poll_optical_disc) poll_optical_disc();
                    });
                }
            }
        );
    };

    auto start_cd_load = [&](bool play, bool force_rescan) {
        const std::string dev = selected_optical_device(ui->get_optical_drive_label());
        if (dev.empty()) {
            ui->set_status_text(slint::SharedString("Refresh and select an optical drive first."));
            ui->set_cd_playback_status(slint::SharedString(
                "No optical drive selected. Click Refresh drives to scan."
            ));
            return;
        }
        if (!force_rescan && loaded_toc &&
            zlaf::studio::normalize_optical_device_id(loaded_toc->device) ==
                zlaf::studio::normalize_optical_device_id(dev) &&
            !loaded_toc->tracks.empty()) {
            queue_cd(*loaded_toc, play);
            if (!loaded_cd_meta) {
                trigger_auto_cd_lookup_if_enabled();
            }
            return;
        }
        if (player.has_job("CdRip")) {
            ui->set_status_text(slint::SharedString("Cancel the CD rip before loading the disc."));
            return;
        }
        if (player.has_job("CdLoad")) {
            ui->set_status_text(slint::SharedString("CD load already running."));
            return;
        }
        if (play && player.uses_cd_device(dev)) {
            player.release_cd_device(dev);
        } else if (player.uses_cd_device(dev)) {
            ui->set_status_text(slint::SharedString(
                "Stop direct CD playback on " + dev + " before rescanning the disc."
            ));
            return;
        }
        ++cd_disc_epoch;
        const uint64_t expected_epoch = cd_disc_epoch;
        player.cancel_job("DiscMonitor");
        player.cancel_job("CdLookup");
        ui->set_cd_lookup_busy(false);
        if (force_rescan) {
            detected_cd_signature.clear();
            looked_up_cd_signature.clear();
            loaded_toc.reset();
            loaded_cd_meta.reset();
            loaded_cd_art.clear();
        }
        auto holder = std::make_shared<zlaf::studio::CdDiscToc>();
        const bool force_queue = !force_rescan || play;
        ui->set_status_text(slint::SharedString((play ? "Playing CD from " : "Loading CD from ") + dev + "..."));
        player.run_job(
            "CdLoad",
            [dev, holder](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &err_out
            ) {
                if (!load_audio_disc(dev, cancel, progress, *holder, err_out) &&
                    err_out.empty() && !cancel.is_cancelled()) {
                    err_out = "CD load failed.";
                }
            },
            [&, holder, play, force_queue, expected_epoch]() {
                if (expected_epoch != cd_disc_epoch || holder->tracks.empty()) {
                    return;
                }
                accept_detected_cd_disc(*holder, force_queue, play);
            }
        );
    };

    ui->on_request_refresh_optical_drives(refresh_optical);
    ui->on_optical_drive_selected([&](slint::SharedString value) {
        const std::string next_dev = selected_optical_device(value);
        if (loaded_toc &&
            zlaf::studio::normalize_optical_device_id(loaded_toc->device) !=
                zlaf::studio::normalize_optical_device_id(next_dev)) {
            clear_loaded_cd_state(loaded_toc->device);
        } else {
            ++cd_disc_epoch;
            player.cancel_job("DiscMonitor");
            detected_cd_signature.clear();
        }
        if (!screenshot_mode && !next_dev.empty() && !player.is_closing()) {
            slint::Timer::single_shot(std::chrono::milliseconds(50), [&]() {
                if (poll_optical_disc) poll_optical_disc();
            });
        }
    });
    ui->on_request_load_cd([&]() { start_cd_load(false, false); });
    ui->on_request_scan_cd([&]() { start_cd_load(false, true); });
    ui->on_request_play_cd([&]() { start_cd_load(true, false); });
    ui->on_request_eject_cd([&]() {
        const std::string dev = selected_optical_device(ui->get_optical_drive_label());
        if (dev.empty()) {
            ui->set_status_text(slint::SharedString("Select an optical drive first."));
            return;
        }
        if (player.has_job("CdRip")) {
            ui->set_status_text(slint::SharedString("Cancel the CD rip before ejecting."));
            return;
        }
        if (player.has_job("CdEject")) {
            return;
        }
        player.cancel_job("CdLoad");
        if (player.uses_cd_device(dev)) {
            player.release_cd_device(dev);
        }
        clear_loaded_cd_state(dev);
        auto detail = std::make_shared<std::string>();
        ui->set_status_text(slint::SharedString("Ejecting " + dev + "..."));
        ui->set_cd_playback_status(slint::SharedString("Ejecting " + dev + "..."));
        player.run_job(
            "CdEject",
            [dev, detail](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &,
                std::string &err_out
            ) {
                eject_optical_drive(dev, cancel, *detail, err_out);
            },
            [&, dev, detail]() {
                ui->set_cd_playback_status(slint::SharedString("Audio CD removed."));
                ui->set_status_text(slint::SharedString("Ejected " + dev + ": " + *detail));
            }
        );
    });

    // === CD RIP WORKSTREAM (beta6) BEGIN ===
    zlaf::slint_bridge::bind_cd_rip_controls(
        ui,
        player,
        queue,
        model.store,
        dispatcher,
        [&]() {
            sync_loaded_cd_queue_metadata();
            push_queue_to_ui(*ui, queue);
            player.queue_changed();
            refresh_transport();
        },
        [&](const std::string &dev) {
            clear_loaded_cd_state(dev);
        }
    );
    // === CD RIP WORKSTREAM (beta6) END ===

    ui->on_request_lookup_disc_online([&]() {
        if (player.has_job("CdLookup")) {
            return;
        }
        if (!loaded_toc || loaded_toc->tracks.empty()) {
            const std::string msg = "Load / scan an audio CD before looking it up online.";
            ui->set_cd_rip_meta_status(slint::SharedString(msg));
            ui->set_status_text(slint::SharedString(msg));
            return;
        }
        const zlaf::studio::CdDiscToc toc = *loaded_toc;
        const uint64_t expected_epoch = cd_disc_epoch;
        const std::string expected_sig = toc.signature();
        looked_up_cd_signature = expected_sig;
        const std::string seed =
            zlaf::slint_bridge::seed_online_search_query(ss(ui->get_cd_artist()), ss(ui->get_cd_album()), {});
        ui->set_cd_lookup_busy(true);
        ui->set_cd_rip_meta_status(slint::SharedString(
            "Looking up MusicBrainz DiscID " + toc.musicbrainz_disc_id + "..."
        ));
        diagnostics.log("online", "CD lookup DiscID " + toc.musicbrainz_disc_id + " (" +
                                      std::to_string(toc.tracks.size()) + " tracks, " + toc.device + ")");
        auto result = std::make_shared<zlaf::studio::OnlineMetadataCandidate>();
        auto error = std::make_shared<std::string>();
        const auto started = std::chrono::steady_clock::now();
        player.run_job(
            "CdLookup",
            [toc, seed, result, error](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &
            ) {
                try {
                    *result = zlaf::studio::lookup_cd_disc_online(toc, cancel, progress);
                    if (result->artist.empty() && result->album.empty() && !seed.empty() && !cancel.is_cancelled()) {
                        auto hits = zlaf::studio::search_online_metadata(seed, "cd", "auto", nullptr, cancel, progress);
                        if (!hits.empty()) {
                            *result = std::move(hits.front());
                            if (result->art_bytes.empty() && !result->art_urls.empty() && !cancel.is_cancelled()) {
                                result->art_bytes = zlaf::studio::download_first_available_artwork(result->art_urls, cancel);
                            }
                        }
                    }
                } catch (const std::exception &ex) {
                    *error = ex.what();
                }
            },
            [&, result, error, toc, expected_epoch, expected_sig, started]() {
                ui->set_cd_lookup_busy(false);
                if (expected_epoch != cd_disc_epoch || !loaded_toc || loaded_toc->signature() != expected_sig) {
                    return;
                }
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started
                ).count();
                std::string msg;
                if (!error->empty()) {
                    msg = "Online disc lookup failed: " + *error;
                } else if (result->artist.empty() && result->album.empty() && result->tracks.empty()) {
                    msg = "No MusicBrainz release matched DiscID " + toc.musicbrainz_disc_id +
                          ". Try Manual online search...";
                } else {
                    const auto fields = zlaf::slint_bridge::tags_from_online_candidate(*result);
                    apply_cd_online_fields(*ui, fields);
                    const int titled = apply_cd_track_titles(*ui, result->tracks);
                    loaded_cd_meta = *result;
                    std::string release_label;
                    if (!fields.artist.empty() && !fields.album.empty()) {
                        release_label = fields.artist + " - " + fields.album;
                    } else if (!fields.artist.empty()) {
                        release_label = fields.artist;
                    } else if (!fields.album.empty()) {
                        release_label = fields.album;
                    } else {
                        release_label = "release";
                    }
                    msg = "Found " + release_label +
                          (fields.year.empty() ? std::string() : " (" + fields.year + ")") + " via " + fields.source +
                          "; " + std::to_string(titled) + " track titles";
                    if (!result->art_bytes.empty()) {
                        zlaf::slint_bridge::set_cd_rip_cover_art(toc.device, result->art_bytes);
                        loaded_cd_art = result->art_bytes;
                        msg += "; cover art staged (" + std::to_string(result->art_bytes.size() / 1024) + " KB)";
                    } else {
                        msg += "; no cover art found";
                    }
                    msg += ".";
                    sync_loaded_cd_queue_metadata();
                }
                ui->set_cd_rip_meta_status(slint::SharedString(msg));
                ui->set_status_text(slint::SharedString(msg));
                diagnostics.log("online", msg + " [" + std::to_string(ms) + " ms]");
            }
        );
    });

    ui->on_request_batch_online_lookup([&]() {
        const std::string folder = zlaf::studio::trim_ascii(ss(ui->get_batch_input_folder()));
        if (folder.empty()) {
            const std::string msg = "Choose a source folder before looking up metadata.";
            ui->set_batch_lookup_status(slint::SharedString(msg));
            ui->set_status_text(slint::SharedString(msg));
            return;
        }
        if (player.has_job("BatchLookup")) {
            return;
        }
        struct BatchLookupResult {
            std::string artist;
            std::string album;
            std::string year;
            std::string art_path;
            std::string source;
            std::string query;
            std::string error;
            bool had_embedded_art = false;
        };
        auto result = std::make_shared<BatchLookupResult>();
        const bool recursive = ui->get_batch_include_subfolders();
        const std::string typed_artist = zlaf::studio::trim_ascii(ss(ui->get_batch_artist()));
        const std::string typed_album = zlaf::studio::trim_ascii(ss(ui->get_batch_album()));
        ui->set_batch_lookup_busy(true);
        ui->set_batch_lookup_status(slint::SharedString("Reading tags in the source folder..."));
        player.run_job(
            "BatchLookup",
            [folder, recursive, typed_artist, typed_album, result](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &
            ) {
                namespace fs = std::filesystem;
                try {
                    std::string first;
                    std::error_code ec;
                    const auto root = zlaf::studio::u8_to_path(folder);
                    auto consider = [&](const fs::directory_entry &ent) {
                        std::error_code e;
                        if (!first.empty() || !ent.is_regular_file(e)) return;
                        const std::string u8 = zlaf::studio::path_to_u8(ent.path());
                        if (zlaf::studio::is_supported_audio_extension(u8)) first = u8;
                    };
                    if (recursive) {
                        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
                             !ec && it != end && first.empty(); it.increment(ec)) {
                            consider(*it);
                        }
                    } else {
                        for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
                             !ec && it != end && first.empty(); it.increment(ec)) {
                            consider(*it);
                        }
                    }
                    zlaf::studio::OnlineMetadataSearchHints hints;
                    if (!first.empty()) {
                        const auto info = zlaf::studio::inspect_audio_tags_and_art(first);
                        hints.artist = zlaf::studio::trim_ascii(info.tag_value("artist"));
                        hints.album = zlaf::studio::trim_ascii(info.tag_value("album"));
                        result->year = zlaf::studio::trim_ascii(info.tag_value("year"));
                        result->had_embedded_art = !info.art_bytes.empty();
                    }
                    if (!typed_artist.empty()) hints.artist = typed_artist;
                    if (!typed_album.empty()) hints.album = typed_album;
                    if (hints.album.empty()) {
                        hints.album = zlaf::studio::path_to_u8(root.filename());
                    }
                    result->query = zlaf::slint_bridge::seed_online_search_query(hints.artist, hints.album, {});
                    if (result->query.empty()) {
                        result->error = "No artist, album or folder name to search for.";
                        return;
                    }
                    const auto hits = zlaf::studio::search_online_metadata(result->query, "batch", "auto", nullptr,
                                                                           cancel, progress, &hints);
                    if (hits.empty()) {
                        result->error = "No online release matched \"" + result->query + "\".";
                        return;
                    }
                    auto &best = hits.front();
                    result->artist = zlaf::studio::trim_ascii(best.artist);
                    result->album = zlaf::studio::trim_ascii(best.album);
                    if (!zlaf::studio::trim_ascii(best.year).empty()) result->year = zlaf::studio::trim_ascii(best.year);
                    result->source = zlaf::studio::trim_ascii(best.source);
                    if (!result->had_embedded_art && !cancel.is_cancelled()) {
                        auto bytes = best.art_bytes;
                        if (bytes.empty() && !best.art_urls.empty()) {
                            if (progress) progress("Downloading album art...");
                            bytes = zlaf::studio::download_first_available_artwork(best.art_urls, cancel);
                        }
                        if (!bytes.empty()) {
                            std::string err;
                            result->art_path = write_online_artwork_file(bytes, err);
                        }
                    }
                } catch (const std::exception &ex) {
                    result->error = ex.what();
                }
            },
            [&, result]() {
                ui->set_batch_lookup_busy(false);
                if (!result->error.empty()) {
                    ui->set_batch_lookup_status(slint::SharedString(result->error));
                    ui->set_status_text(slint::SharedString(result->error));
                    diagnostics.log("online", "Batch lookup: " + result->error);
                    return;
                }
                std::vector<std::string> filled;
                auto fill = [&](const std::string &value, slint::SharedString current, auto setter, const char *name) {
                    if (!value.empty() && zlaf::studio::trim_ascii(ss(current)).empty()) {
                        setter(slint::SharedString(value));
                        filled.emplace_back(name);
                    }
                };
                fill(result->artist, ui->get_batch_artist(), [&](auto v) { ui->set_batch_artist(v); }, "artist");
                fill(result->album, ui->get_batch_album(), [&](auto v) { ui->set_batch_album(v); }, "album");
                fill(result->year, ui->get_batch_year(), [&](auto v) { ui->set_batch_year(v); }, "year");
                if (!filled.empty()) {
                    ui->set_batch_override_tags_enabled(true);
                    model.store.set_bool(settings_toggle_store_key("batch_override_tags_var"), true);
                    model.store.save();
                    publish_settings_toggles(*ui, model.store);
                }
                fill(result->art_path, ui->get_batch_artwork_path(), [&](auto v) { ui->set_batch_artwork_path(v); },
                     "album art");
                std::string msg = "Matched \"" + result->query + "\" via " +
                                  (result->source.empty() ? std::string("online catalogue") : result->source) + ": ";
                if (filled.empty()) {
                    msg += "nothing was missing.";
                } else {
                    for (size_t i = 0; i < filled.size(); ++i) {
                        msg += (i ? ", " : "") + filled[i];
                    }
                    msg += " filled.";
                }
                if (result->had_embedded_art) {
                    msg += " Source files already carry artwork.";
                }
                ui->set_batch_lookup_status(slint::SharedString(msg));
                ui->set_status_text(slint::SharedString(msg));
                diagnostics.log("online", "Batch lookup: " + msg);
            }
        );
    });

    auto restore_studio = [&](bool fullscreen) {
        ui->set_mini_player_active(false);
        ui->set_full_screen_active(fullscreen);
        sync_viz_wanted();
        // Show the studio before hiding the mini player so the event loop
        // never sees zero visible windows and quits mid-playback.
        ui->show();
#ifdef _WIN32
        apply_window_app_icon(ui->window().win32_hwnd());
#endif
        if (mini_window) {
            (*mini_window)->hide();
        }
        ui->set_status_text(slint::SharedString(fullscreen ? "Full screen" : "Full window"));
    };
    auto ensure_mini_player = [&]() {
        if (mini_window) {
            return;
        }
        mini_window = zlaf::slint_ui::MiniPlayerWindow::create();
        auto &mini = *mini_window;
        mini->window().on_close_requested([&]() {
            ui->set_mini_player_active(false);
            ui->set_full_screen_active(false);
            sync_viz_wanted();
            ui->show();
            ui->set_status_text(slint::SharedString("Full window"));
            return slint::CloseRequestResponse::HideWindow;
        });
        mini->on_request_close([&]() { restore_studio(false); });
        mini->on_request_full_screen([&]() { restore_studio(true); });
        mini->on_request_play_pause([&]() { ui->invoke_request_play_pause(); });
        mini->on_request_stop([&]() { ui->invoke_request_stop(); });
        mini->on_request_prev_track([&]() { ui->invoke_request_prev_track(); });
        mini->on_request_next_track([&]() { ui->invoke_request_next_track(); });
        mini->on_request_shuffle([&]() { ui->invoke_request_shuffle(); });
        mini->on_request_loop([&]() { ui->invoke_request_loop(); });
        mini->on_request_seek([&](float value) { ui->invoke_request_seek(value); });
        mini->on_request_volume([&](float value) {
            ui->set_volume_percent(value);
            ui->invoke_request_volume(value);
        });
    };
    ui->on_request_mini_player([&]() {
        ensure_mini_player();
        sync_open_mini(true, true, true);
        (*mini_window)->show();
#ifdef _WIN32
        apply_window_app_icon((*mini_window)->window().win32_hwnd());
#endif
        apply_appearance_now();
        if (!(*mini_window)->window().is_visible()) {
            ui->set_mini_player_active(false);
            sync_viz_wanted();
            ui->set_status_text(slint::SharedString("Mini player could not open"));
            return;
        }
        ui->set_full_screen_active(false);
        ui->set_mini_player_active(true);
        sync_viz_wanted();
        ui->hide();
        ui->set_status_text(slint::SharedString("Mini player"));
    });
    ui->on_request_full_screen([&]() {
        if (mini_window && (*mini_window)->window().is_visible()) {
            restore_studio(true);
            return;
        }
        const bool fs = !ui->get_full_screen_active();
        ui->set_full_screen_active(fs);
        sync_viz_wanted();
        ui->set_status_text(slint::SharedString(fs ? "Full screen" : "Windowed"));
    });

    zlaf::slint_bridge::TapGuard play_tap_guard;
    const int init_vol = std::clamp(model.store.get_int("playback/volume_pct", 70), 0, 100);
    ui->set_volume_percent(static_cast<float>(init_vol));
    player.set_volume_percent(init_vol);

    ui->on_request_play_pause([&]() {
        if (!play_tap_guard.accept_tap()) {
            zlaf::slint_bridge::input_trace("play-pause-suppressed");
            return;
        }
        zlaf::slint_bridge::input_trace("play-pause");
        if (!player.has_loaded_track() && !queue.items.empty()) {
            const int idx = ui->get_selected_track() >= 0 ? ui->get_selected_track() : 0;
            player.play_index(idx);
        } else {
            player.toggle_play_pause();
        }
        refresh_transport();
        ui->set_status_text(slint::SharedString(
            ui->get_transport_playing() ? "Playing" : "Paused"
        ));
    });
    ui->on_request_stop([&]() {
        zlaf::slint_bridge::input_trace("stop");
        player.stop();
        refresh_transport();
        ui->set_status_text(slint::SharedString("Stopped"));
    });
    ui->on_request_shuffle([&]() {
        zlaf::slint_bridge::input_trace("shuffle");
        player.toggle_shuffle();
        ui->set_shuffle_enabled(player.shuffle_enabled());
        model.store.set_bool("playback/shuffle", player.shuffle_enabled());
        model.store.save();
    });
    ui->on_request_loop([&]() {
        zlaf::slint_bridge::input_trace("loop");
        player.cycle_loop_mode();
        ui->set_loop_mode_label(slint::SharedString(zlaf::slint_bridge::loop_mode_label(player.loop_mode())));
        model.store.set_string("playback/loop_mode", player.loop_mode());
        model.store.save();
    });
    ui->on_request_prev_track([&]() {
        zlaf::slint_bridge::input_trace("prev-track");
        player.skip(-1);
        refresh_transport();
    });
    ui->on_request_next_track([&]() {
        zlaf::slint_bridge::input_trace("next-track");
        player.skip(1);
        refresh_transport();
    });
    ui->on_request_toggle_scrubber_album_mode([&](bool album_mode) {
        zlaf::slint_bridge::input_trace("scrubber-album-mode", album_mode ? "album" : "track");
        ui->set_scrubber_album_mode(album_mode);
        push_album_scrubber_state(*ui, player);
        push_transport_readout(*ui, player, ui->get_seek_dragging());
        ui->set_audible_position_label(slint::SharedString(
            "Audible: " + format_mm_ss(viz.audible_position_seconds(album_mode))
        ));
        ui->set_status_text(slint::SharedString(
            album_mode ? "Scrubber: Whole-album gapless timeline" : "Scrubber: Single virtual track timeline"
        ));
    });
    ui->on_request_jump_album_track([&](int track_vec_idx) {
        zlaf::slint_bridge::input_trace("jump-album-track", std::to_string(track_vec_idx));
        if (track_vec_idx < 0) return;
        player.jump_to_album_track(static_cast<uint32_t>(track_vec_idx));
        if (player.current_index() >= 0) {
            ui->set_selected_track(player.current_index());
        }
        push_queue_to_ui(*ui, queue, player.current_index());
        now_playing_art.cache_key.clear();
        refresh_transport();
        win_platform_bridge.on_track_loaded();
        linux_mpris_bridge.on_track_loaded();
    });
    ui->on_request_seek([&](float v) {
        zlaf::slint_bridge::input_trace("seek", std::to_string(static_cast<int>(v)));
        if (player.has_loaded_track() && player.is_playing_album_container() && ui->get_scrubber_album_mode()) {
            player.seek_album_normalized(std::clamp(v / 1000.0f, 0.0f, 1.0f));
            if (player.current_index() >= 0) {
                ui->set_selected_track(player.current_index());
            }
            push_queue_to_ui(*ui, queue, player.current_index());
            refresh_transport();
            linux_mpris_bridge.emit_seeked(
                static_cast<int64_t>(std::llround(player.position_seconds() * 1000000.0))
            );
            return;
        }
        const double dur = player.current_meta().duration_sec;
        if (dur > 0.0) {
            player.seek_seconds(static_cast<int>(std::lround((v / 1000.0) * dur)));
            linux_mpris_bridge.emit_seeked(
                static_cast<int64_t>(std::llround(player.position_seconds() * 1000000.0))
            );
        }
    });
    ui->on_request_volume([&](float v) {
        const int pct = std::clamp(static_cast<int>(std::lround(v)), 0, 100);
        zlaf::slint_bridge::input_trace("volume", std::to_string(pct));
        player.set_volume_percent(pct);
        model.store.set_int("playback/volume_pct", pct);
        model.store.save();
    });
    ui->on_request_eq_band([&](int band, float gain) {
        zlaf::slint_bridge::input_trace(
            "eq-band",
            std::to_string(band) + "=" + std::to_string(static_cast<int>(gain))
        );
        if (band < 0) {
            eq_gains.fill(0);
            for (int i = 0; i < 10; ++i) {
                model.store.set_int("audio/eq_band_" + std::to_string(i), 0);
            }
        } else if (band >= 0 && band < 10) {
            const int g = std::clamp(static_cast<int>(std::lround(gain)), -12, 12);
            eq_gains[static_cast<size_t>(band)] = g;
            model.store.set_int("audio/eq_band_" + std::to_string(band), g);
        }
        model.store.save();
        player.set_equalizer(ui->get_eq_enabled(), eq_gains);
    });
    ui->on_request_select_track([&](int index) {
        zlaf::slint_bridge::input_trace("select-track", std::to_string(index));
        ui->set_selected_track(index);
        ui->set_status_text(slint::SharedString("Selected track " + std::to_string(index + 1)));
    });
    ui->on_request_activate_track([&](int index) {
        zlaf::slint_bridge::input_trace("activate-track", std::to_string(index));
        ui->set_selected_track(index);
        now_playing_art.cache_key.clear();
        player.play_index(index);
        refresh_transport();
        if (player.has_loaded_track()) {
            ui->set_status_text(slint::SharedString("Playing track " + std::to_string(index + 1)));
        }
    });
    ui->on_library_search_edited([&](slint::SharedString query) {
        ui->set_library_search_query(query);
        push_v6_library_to_ui(
            *ui,
            queue,
            player.current_index(),
            player.has_loaded_track() ? player.duration_seconds() : 0.0
        );
    });
    ui->on_request_library_sort([&](int sort_mode) {
        ui->set_library_sort_index(sort_mode);
        push_v6_library_to_ui(
            *ui,
            queue,
            player.current_index(),
            player.has_loaded_track() ? player.duration_seconds() : 0.0
        );
    });
    ui->on_request_library_subview_changed([&](int) {
        push_v6_library_to_ui(
            *ui,
            queue,
            player.current_index(),
            player.has_loaded_track() ? player.duration_seconds() : 0.0
        );
    });
    ui->on_request_select_artist([&](slint::SharedString artist_key) {
        const std::string key = ss(artist_key);
        std::string label = key;
        if (const auto artists = ui->get_library_artists()) {
            for (size_t i = 0; i < artists->row_count(); ++i) {
                if (const auto row = artists->row_data(i); row && ss(row->key) == key) {
                    label = ss(row->name);
                    break;
                }
            }
        }
        ui->set_library_artist_drilldown(artist_key);
        ui->set_library_artist_drilldown_label(slint::SharedString(label));
        ui->set_selected_drilldown_album_tile(0);
        push_v6_library_to_ui(
            *ui,
            queue,
            player.current_index(),
            player.has_loaded_track() ? player.duration_seconds() : 0.0
        );
    });
    ui->on_request_clear_artist_drilldown([&]() {
        ui->set_library_artist_drilldown(slint::SharedString(""));
        ui->set_library_artist_drilldown_label(slint::SharedString(""));
        ui->set_selected_drilldown_album_tile(-1);
        push_v6_library_to_ui(
            *ui,
            queue,
            player.current_index(),
            player.has_loaded_track() ? player.duration_seconds() : 0.0
        );
    });
    ui->on_request_select_genre([&](slint::SharedString genre_key) {
        const std::string key = ss(genre_key);
        std::string label = key;
        if (const auto genres = ui->get_library_genres()) {
            for (size_t i = 0; i < genres->row_count(); ++i) {
                if (const auto row = genres->row_data(i); row && ss(row->key) == key) {
                    label = ss(row->name);
                    break;
                }
            }
        }
        ui->set_library_genre_drilldown(genre_key);
        ui->set_library_genre_drilldown_label(slint::SharedString(label));
        ui->set_selected_drilldown_album_tile(0);
        push_v6_library_to_ui(
            *ui,
            queue,
            player.current_index(),
            player.has_loaded_track() ? player.duration_seconds() : 0.0
        );
    });
    ui->on_request_clear_genre_drilldown([&]() {
        ui->set_library_genre_drilldown(slint::SharedString(""));
        ui->set_library_genre_drilldown_label(slint::SharedString(""));
        ui->set_selected_drilldown_album_tile(-1);
        push_v6_library_to_ui(
            *ui,
            queue,
            player.current_index(),
            player.has_loaded_track() ? player.duration_seconds() : 0.0
        );
    });
    ui->on_request_select_drilldown_album([&](int tile_idx) {
        ui->set_selected_drilldown_album_tile(tile_idx);
        const auto tiles = ui->get_library_drilldown_albums();
        if (!tiles || tile_idx < 0 || static_cast<size_t>(tile_idx) >= tiles->row_count()) {
            return;
        }
        if (const auto tile = tiles->row_data(static_cast<size_t>(tile_idx))) {
            if (tile->first_queue_index >= 0 &&
                static_cast<size_t>(tile->first_queue_index) < queue.items.size()) {
                ui->set_selected_track(tile->first_queue_index);
                ui->set_status_text(slint::SharedString("Selected album: " + ss(tile->title)));
            }
        }
    });
    ui->on_request_activate_drilldown_album([&](int tile_idx) {
        ui->set_selected_drilldown_album_tile(tile_idx);
        const auto tiles = ui->get_library_drilldown_albums();
        if (!tiles || tile_idx < 0 || static_cast<size_t>(tile_idx) >= tiles->row_count()) {
            return;
        }
        if (const auto tile = tiles->row_data(static_cast<size_t>(tile_idx))) {
            if (tile->first_queue_index >= 0 &&
                static_cast<size_t>(tile->first_queue_index) < queue.items.size()) {
                ui->set_selected_track(tile->first_queue_index);
                now_playing_art.cache_key.clear();
                player.play_index(tile->first_queue_index);
                refresh_transport();
                if (player.has_loaded_track()) {
                    ui->set_status_text(slint::SharedString("Playing album: " + ss(tile->title)));
                }
            }
        }
    });
    auto load_playlist_from_path = [&](const std::string &pl_path, bool auto_play) {
        if (pl_path.empty()) return;
        player.stop();
        std::string err;
        if (!queue.load_playlist(pl_path, {}, false, &err)) {
            ui->set_status_text(slint::SharedString(err.empty() ? "Failed loading playlist." : err));
            return;
        }
        record_session_playlist_path(pl_path);
        ui->set_selected_track(queue.items.empty() ? -1 : 0);
        player.queue_changed();
        push_queue_to_ui(*ui, queue, player.current_index());
        if (auto_play && !queue.items.empty()) {
            now_playing_art.cache_key.clear();
            player.play_index(0);
        }
        refresh_transport();
        size_t unresolved = 0;
        for (const auto &it : queue.items) {
            if (it.unresolved) ++unresolved;
        }
        std::string msg = (auto_play ? "Playing playlist " : "Loaded playlist ") +
                          zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(pl_path).filename()) +
                          " (" + std::to_string(queue.items.size()) + " tracks";
        if (unresolved > 0) {
            msg += ", " + std::to_string(unresolved) + " unresolved — click Relink... to restore";
        }
        msg += ").";
        diagnostics.log("queue", msg);
        ui->set_status_text(slint::SharedString(msg));
    };
    ui->on_request_load_playlist_path([&](slint::SharedString pl_path) {
        load_playlist_from_path(ss(pl_path), false);
    });
    ui->on_request_play_playlist_path([&](slint::SharedString pl_path) {
        load_playlist_from_path(ss(pl_path), true);
    });
    ui->on_request_refresh_playlists([&]() {
        push_v6_library_playlists_to_ui(*ui, queue);
        ui->set_status_text(slint::SharedString("Playlists refreshed."));
    });
    ui->on_request_toggle_concept_library_preview([&](bool enabled) {
        ui->set_library_concept_preview_enabled(enabled);
        push_v6_library_to_ui(
            *ui,
            queue,
            player.current_index(),
            player.has_loaded_track() ? player.duration_seconds() : 0.0
        );
        ui->set_status_text(slint::SharedString(
            enabled
                ? "Showing concept-only sample albums (library database is concept-only in v0.0.7.0-b4)."
                : "Concept preview hidden — showing your queued library only."
        ));
    });
    ui->on_request_select_album_tile([&](int tile_idx) {
        ui->set_selected_album_tile(tile_idx);
        const auto tiles = ui->get_library_albums();
        if (!tiles || tile_idx < 0 || static_cast<size_t>(tile_idx) >= tiles->row_count()) {
            return;
        }
        const auto tile = tiles->row_data(static_cast<size_t>(tile_idx));
        if (!tile) {
            return;
        }
        const std::string title = ss(tile->title);
        if (tile->concept_sample) {
            ui->set_status_text(slint::SharedString(
                "Concept preview tile — " + title + " (sample only, not queued)."
            ));
        } else if (tile->first_queue_index >= 0 &&
                   static_cast<size_t>(tile->first_queue_index) < queue.items.size()) {
            ui->set_selected_track(tile->first_queue_index);
            ui->set_status_text(slint::SharedString("Selected album: " + title));
        }
    });
    ui->on_request_activate_album_tile([&](int tile_idx) {
        ui->set_selected_album_tile(tile_idx);
        const auto tiles = ui->get_library_albums();
        if (!tiles || tile_idx < 0 || static_cast<size_t>(tile_idx) >= tiles->row_count()) {
            return;
        }
        const auto tile = tiles->row_data(static_cast<size_t>(tile_idx));
        if (!tile) {
            return;
        }
        const std::string title = ss(tile->title);
        if (tile->concept_sample) {
            ui->set_status_text(slint::SharedString(
                "Concept preview only — add audio files to play real albums."
            ));
        } else if (tile->first_queue_index >= 0 &&
                   static_cast<size_t>(tile->first_queue_index) < queue.items.size()) {
            ui->set_selected_track(tile->first_queue_index);
            now_playing_art.cache_key.clear();
            player.play_index(tile->first_queue_index);
            refresh_transport();
            if (player.has_loaded_track()) {
                ui->set_status_text(slint::SharedString("Playing album: " + title));
            }
        }
    });

    auto after_queue_change = [&](int added) {
        push_queue_to_ui(*ui, queue, player.current_index());
        player.queue_changed();
        if (added > 0) {
            ui->set_status_text(slint::SharedString(
                "Added " + std::to_string(added) + " track" + (added == 1 ? "" : "s")
            ));
        } else {
            ui->set_status_text(slint::SharedString("No new audio files added"));
        }
    };

    ui->on_request_add_files([&]() {
        zlaf::slint_bridge::input_trace("add-files");
        void *owner = shell_owner_hwnd(*ui);
        run_picker(
            "Add audio files",
            [owner]() { return zlaf::slint_bridge::pick_audio_files(owner); },
            [&](std::vector<std::string> paths) {
                if (paths.empty()) {
                    ui->set_status_text(slint::SharedString("Add files cancelled"));
                    return;
                }
                const int added = add_files_with_sibling_policy(queue, model.store, paths);
                diagnostics.log("queue", "Add audio files: " + std::to_string(paths.size()) + " selected, " +
                                             std::to_string(added) + " added");
                after_queue_change(added);
            }
        );
    });
    ui->on_request_add_folder([&]() {
        zlaf::slint_bridge::input_trace("add-folder");
        void *owner = shell_owner_hwnd(*ui);
        run_picker(
            "Add folder",
            [owner]() { return zlaf::slint_bridge::pick_audio_folder(owner); },
            [&](std::string folder) {
                if (folder.empty()) {
                    ui->set_status_text(slint::SharedString("Add folder cancelled"));
                    return;
                }
                const int added = queue.add_folder(folder, true);
                diagnostics.log("queue", "Add folder " + folder + ": " + std::to_string(added) + " tracks added");
                after_queue_change(added);
            }
        );
    });
    ui->on_request_clear_queue([&]() {
        zlaf::slint_bridge::input_trace("clear-queue");
        player.stop();
        queue.clear();
        push_queue_to_ui(*ui, queue);
        ui->set_selected_track(-1);
        player.queue_changed();
        refresh_transport();
        ui->set_status_text(slint::SharedString("Queue cleared"));
    });
    ui->on_request_remove_selected([&]() {
        const int idx = ui->get_selected_track();
        zlaf::slint_bridge::input_trace("remove-selected", std::to_string(idx));
        if (idx < 0 || idx >= static_cast<int>(queue.items.size())) {
            ui->set_status_text(slint::SharedString("No track selected"));
            return;
        }
        if (player.current_index() == idx) {
            player.stop();
        }
        queue.remove_rows({idx});
        player.queue_changed();
        push_queue_to_ui(*ui, queue, player.current_index());
        refresh_transport();
        ui->set_status_text(slint::SharedString("Removed selected track"));
    });
    ui->on_request_reorder_queue([&](int from_idx, int to_idx) {
        zlaf::slint_bridge::input_trace("reorder-queue", std::to_string(from_idx) + "->" + std::to_string(to_idx));
        if (from_idx == to_idx) return;
        if (!queue.reorder_row(from_idx, to_idx)) {
            return;
        }
        ui->set_selected_track(to_idx);
        player.queue_changed();
        push_queue_to_ui(*ui, queue, player.current_index());
        refresh_transport();
        ui->set_status_text(slint::SharedString(
            "Moved queue row " + std::to_string(from_idx + 1) + " to " + std::to_string(to_idx + 1) + "."
        ));
    });
    ui->on_request_save_playlist([&]() {
        if (queue.items.empty()) {
            ui->set_status_text(slint::SharedString("Queue is empty — add tracks before saving a playlist."));
            return;
        }
        void *owner = shell_owner_hwnd(*ui);
        run_picker(
            "Save playlist (.zlafpl / .m3u8)",
            [owner]() {
                return zlaf::slint_bridge::pick_save_path(
                    owner,
                    "Save playlist (.zlafpl or .m3u8)",
                    "Studio_Playlist.zlafpl",
                    "zlafpl",
                    zlaf::slint_bridge::playlist_save_filters()
                );
            },
            [&](std::string path) {
                if (path.empty()) {
                    ui->set_status_text(slint::SharedString("Save playlist cancelled."));
                    return;
                }
                if (!zlaf::studio::ascii_iends_with(path, ".zlafpl") &&
                    !zlaf::studio::ascii_iends_with(path, ".m3u8") &&
                    !zlaf::studio::ascii_iends_with(path, ".m3u")) {
                    path += ".zlafpl";
                }
                std::string err;
                const std::string stem = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(path).stem());
                if (!queue.save_playlist(path, stem, &err)) {
                    ui->set_status_text(slint::SharedString(err.empty() ? "Failed saving playlist." : err));
                    return;
                }
                diagnostics.log("queue", "Saved playlist (" + std::to_string(queue.items.size()) + " rows): " + path);
                record_session_playlist_path(path);
                push_v6_library_playlists_to_ui(*ui, queue);
                ui->set_status_text(slint::SharedString(
                    "Saved playlist (" + std::to_string(queue.items.size()) + " rows) to " +
                    zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(path).filename()) + "."
                ));
            }
        );
    });
    ui->on_request_load_playlist([&]() {
        void *owner = shell_owner_hwnd(*ui);
        run_picker(
            "Load playlist (.zlafpl / .m3u8)",
            [owner]() {
                return zlaf::slint_bridge::pick_open_paths(
                    owner,
                    "Load playlist (.zlafpl or .m3u8)",
                    {},
                    zlaf::slint_bridge::playlist_open_filters(),
                    false
                );
            },
            [&](std::vector<std::string> files) {
                if (files.empty()) {
                    ui->set_status_text(slint::SharedString("Load playlist cancelled."));
                    return;
                }
                player.stop();
                std::string err;
                if (!queue.load_playlist(files.front(), {}, false, &err)) {
                    ui->set_status_text(slint::SharedString(err.empty() ? "Failed loading playlist." : err));
                    return;
                }
                record_session_playlist_path(files.front());
                ui->set_selected_track(queue.items.empty() ? -1 : 0);
                player.queue_changed();
                push_queue_to_ui(*ui, queue, player.current_index());
                refresh_transport();
                size_t unresolved = 0;
                for (const auto &it : queue.items) {
                    if (it.unresolved) ++unresolved;
                }
                std::string msg = "Loaded playlist " +
                                  zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(files.front()).filename()) +
                                  " (" + std::to_string(queue.items.size()) + " tracks";
                if (unresolved > 0) {
                    msg += ", " + std::to_string(unresolved) + " unresolved — click Relink... to restore";
                }
                msg += ").";
                diagnostics.log("queue", msg);
                ui->set_status_text(slint::SharedString(msg));
            }
        );
    });
    ui->on_request_relink_queue_row([&](int row_idx) {
        if (row_idx < 0 || row_idx >= static_cast<int>(queue.items.size())) {
            ui->set_status_text(slint::SharedString("Select an unresolved queue row to relink."));
            return;
        }
        if (!queue.items[static_cast<size_t>(row_idx)].unresolved) {
            ui->set_status_text(slint::SharedString("Selected queue row is already resolved."));
            return;
        }
        void *owner = shell_owner_hwnd(*ui);
        run_picker(
            "Relink moved container / audio file",
            [owner]() {
                return zlaf::slint_bridge::pick_open_paths(
                    owner,
                    "Locate moved 7ZLAF Album container or audio file",
                    {},
                    zlaf::slint_bridge::audio_open_filters(),
                    false
                );
            },
            [&, row_idx](std::vector<std::string> files) {
                if (files.empty()) {
                    ui->set_status_text(slint::SharedString("Relink cancelled."));
                    return;
                }
                std::string err;
                const int restored = queue.relink_unresolved_container(row_idx, files.front(), &err);
                if (restored <= 0) {
                    ui->set_status_text(slint::SharedString(
                        err.empty() ? "Could not relink row from the selected file." : err
                    ));
                    return;
                }
                player.queue_changed();
                push_queue_to_ui(*ui, queue, player.current_index());
                refresh_transport();
                const std::string msg = "Relinked " + std::to_string(restored) + " track" +
                                        (restored == 1 ? "" : "s") + " to " +
                                        zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(files.front()).filename()) + ".";
                diagnostics.log("queue", msg);
                ui->set_status_text(slint::SharedString(msg));
            }
        );
    });
    // Open / folder / save pickers for Browse... rows. `done` runs on the UI thread.
    auto browse_open = [&](std::string title, std::vector<zlaf::studio::platform::FileDialogFilter> filters,
                           std::function<void(const std::string &)> done) {
        void *owner = shell_owner_hwnd(*ui);
        run_picker(
            title,
            [owner, title, filters]() {
                return zlaf::slint_bridge::pick_open_paths(owner, title, {}, filters, false);
            },
            [&, title, done](std::vector<std::string> files) {
                if (files.empty()) {
                    ui->set_status_text(slint::SharedString(title + " cancelled"));
                    return;
                }
                diagnostics.log_verbose("picker", title + ": " + files.front());
                done(files.front());
            }
        );
    };
    auto browse_folder = [&](std::string title, std::string initial, std::function<void(const std::string &)> done) {
        void *owner = shell_owner_hwnd(*ui);
        run_picker(
            title,
            [owner, title, initial]() { return zlaf::slint_bridge::pick_folder_path(owner, title, initial); },
            [&, title, done](std::string folder) {
                if (folder.empty()) {
                    ui->set_status_text(slint::SharedString(title + " cancelled"));
                    return;
                }
                diagnostics.log_verbose("picker", title + ": " + folder);
                done(folder);
            }
        );
    };
    auto browse_save_7zlaf = [&](std::string title, std::string initial, std::function<void(const std::string &)> done) {
        void *owner = shell_owner_hwnd(*ui);
        run_picker(
            title,
            [owner, title, initial]() {
                return zlaf::slint_bridge::pick_save_path(owner, title, initial, "7zlaf",
                                                          zlaf::slint_bridge::zlaf_file_filters());
            },
            [&, title, done](std::string path) {
                if (path.empty()) {
                    ui->set_status_text(slint::SharedString(title + " cancelled"));
                    return;
                }
                diagnostics.log_verbose("picker", title + ": " + path);
                done(path);
            }
        );
    };

    auto selected_audio_file = [&](bool *cd_track) -> std::string {
        if (cd_track) {
            *cd_track = false;
        }
        const int idx = ui->get_selected_track();
        if (idx >= 0 && idx < static_cast<int>(queue.items.size())) {
            const auto &item = queue.items[static_cast<size_t>(idx)];
            if (item.is_cd_track && item.file_path.empty()) {
                if (cd_track) {
                    *cd_track = true;
                }
                return {};
            }
            if (!item.file_path.empty()) {
                return item.file_path;
            }
        }
        if (player.has_loaded_track() && !player.current_item().file_path.empty()) {
            return player.current_item().file_path;
        }
        return {};
    };

    auto open_album_meta_for_path = [&](const std::string &path) -> bool {
        std::string open_err;
        if (!album_meta_editor.open_container(*ui, path, open_err)) {
            ui->set_status_text(slint::SharedString(open_err));
            return false;
        }
        ui->set_status_text(slint::SharedString(
            "Opened Multi-Track Album Editor for " +
            zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(path).filename()) + "."
        ));
        return true;
    };

    auto apply_loaded_tags = [&](const std::string &path, bool auto_open_v6_dialog = false) {
        namespace fs = std::filesystem;
        if (path.empty() || !fs::is_regular_file(zlaf::studio::u8_to_path(path))) {
            ui->set_meta_source_is_v6_album(false);
            ui->set_meta_status(slint::SharedString("File not found."));
            ui->set_status_text(slint::SharedString("Metadata file not found."));
            return;
        }
        if (zlaf::studio::is_chunked_container_file(path.c_str())) {
            std::string v6_err;
            auto h = zlaf::studio::load_container_handle(path, &v6_err);
            if (h) {
                ui->set_meta_source_path(slint::SharedString(path));
                ui->set_meta_source_is_v6_album(true);
                ui->set_meta_album(slint::SharedString(h->album_meta.album));
                ui->set_meta_artist(slint::SharedString(h->album_meta.album_artist));
                ui->set_meta_year(slint::SharedString(h->album_meta.release_date));
                ui->set_meta_title(slint::SharedString(
                    h->tracks.size() == 1 ? std::string(h->tracks[0].title)
                                          : ("[" + std::to_string(h->tracks.size()) + " virtual album tracks]")
                ));
                ui->set_meta_output_path(slint::SharedString(""));
                ui->set_meta_artwork_path(slint::SharedString(""));
                ui->set_meta_status(slint::SharedString(
                    "7ZLAF v6 container (" + std::to_string(h->tracks.size()) + " track" +
                    (h->tracks.size() == 1 ? "" : "s") + ", " + std::to_string(h->artworks.size()) +
                    " artwork blob" + (h->artworks.size() == 1 ? "" : "s") +
                    "). Click 'Edit Album .7ZLAF In-Place...' for live zero-interruption multi-track editing."
                ));
                ui->set_status_text(slint::SharedString(
                    "Loaded 7ZLAF v6 container " +
                    zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(path).filename()) + "."
                ));
                if (auto_open_v6_dialog && (h->probe.is_album != 0 || h->tracks.size() > 1)) {
                    open_album_meta_for_path(path);
                }
                return;
            }
        }
        ui->set_meta_source_is_v6_album(false);
        const auto info = zlaf::studio::inspect_audio_tags_and_art(path);
        ui->set_meta_source_path(slint::SharedString(path));
        ui->set_meta_title(slint::SharedString(tag_text(info, "title")));
        ui->set_meta_artist(slint::SharedString(tag_text(info, "artist")));
        ui->set_meta_album(slint::SharedString(tag_text(info, "album")));
        ui->set_meta_year(slint::SharedString(tag_text(info, "year")));
        ui->set_meta_artwork_path(slint::SharedString(""));
        std::string art = info.art_bytes.empty()
                              ? std::string("No embedded artwork.")
                              : ("Embedded artwork " + std::to_string(info.art_bytes.size()) + " bytes" +
                                 (info.art_source.empty() ? std::string{} : " (" + info.art_source + ")") + ".");
        if (zlaf::studio::ascii_iends_with(path, ".7zlaf")) {
            ui->set_meta_output_path(slint::SharedString(edited_7zlaf_copy(path)));
            art += " Save writes a new .7ZLAF copy.";
        } else {
            ui->set_meta_output_path(slint::SharedString(""));
            art += " Save updates this file in place.";
        }
        ui->set_meta_status(slint::SharedString(art));
        ui->set_status_text(slint::SharedString(
            "Loaded metadata from " + zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(path).filename()) + "."
        ));
    };

    ui->on_request_artwork_tags([&]() {
        zlaf::slint_bridge::input_trace("artwork-tags");
        ui->invoke_go_to_page(5);
        bool cd_track = false;
        const std::string path = selected_audio_file(&cd_track);
        if (cd_track) {
            ui->set_meta_status(slint::SharedString(
                "CD tracks are played from the disc. Choose an audio file to edit tags."
            ));
            ui->set_status_text(slint::SharedString("CD track has no file tags to edit."));
            return;
        }
        if (path.empty()) {
            ui->set_status_text(slint::SharedString("Select a queued audio file, or browse for one."));
            return;
        }
        apply_loaded_tags(path, true);
    });
    ui->on_request_browse_meta_source([&]() {
        browse_open("Open audio file", zlaf::slint_bridge::audio_open_filters(), [&](const std::string &file) {
            apply_loaded_tags(file);
        });
    });
    ui->on_request_load_metadata([&]() {
        const std::string typed = ss(ui->get_meta_source_path());
        if (!typed.empty()) {
            apply_loaded_tags(typed);
            return;
        }
        bool cd_track = false;
        const std::string path = selected_audio_file(&cd_track);
        if (cd_track) {
            ui->set_status_text(slint::SharedString("CD track has no file tags to edit."));
            return;
        }
        if (path.empty()) {
            ui->set_status_text(slint::SharedString("Browse for an audio file to load."));
            return;
        }
        apply_loaded_tags(path);
    });
    ui->on_request_browse_meta_output([&]() {
        browse_save_7zlaf("Save edited .7ZLAF copy", ss(ui->get_meta_output_path()), [&](const std::string &path) {
            ui->set_meta_output_path(slint::SharedString(path));
        });
    });
    ui->on_request_browse_artwork([&]() {
        browse_open("Choose replacement artwork", zlaf::slint_bridge::image_open_filters(), [&](const std::string &file) {
            ui->set_meta_artwork_path(slint::SharedString(file));
            ui->set_meta_status(slint::SharedString("Replacement artwork selected."));
        });
    });
    ui->on_request_save_metadata([&]() {
        if (player.has_job("Metadata")) {
            ui->set_status_text(slint::SharedString("Metadata save already running."));
            return;
        }
        std::string src = ss(ui->get_meta_source_path());
        if (src.empty()) {
            bool cd_track = false;
            src = selected_audio_file(&cd_track);
            if (!src.empty()) {
                ui->set_meta_source_path(slint::SharedString(src));
            }
        }
        if (!src.empty() && zlaf::studio::is_chunked_container_file(src.c_str())) {
            open_album_meta_for_path(src);
            return;
        }
        std::string dst = ss(ui->get_meta_output_path());
        if (zlaf::studio::ascii_iends_with(src, ".7zlaf") && dst.empty()) {
            dst = edited_7zlaf_copy(src);
            ui->set_meta_output_path(slint::SharedString(dst));
        }
        const std::string title = ss(ui->get_meta_title());
        const std::string artist = ss(ui->get_meta_artist());
        const std::string album = ss(ui->get_meta_album());
        const std::string year = ss(ui->get_meta_year());
        const std::string artwork = ss(ui->get_meta_artwork_path());
        const bool remove_artwork = ui->get_meta_remove_artwork();
        const bool apply_tags = model.store.get_bool(settings_toggle_store_key("apply_tags_var"), true);
        const bool apply_art = model.store.get_bool(settings_toggle_store_key("apply_art_var"), true);
        auto detail = std::make_shared<std::string>();
        ui->set_meta_busy(true);
        ui->set_status_text(slint::SharedString("Saving metadata..."));
        player.run_job(
            "Metadata",
            [=](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &err_out
            ) {
                save_metadata_edit(src, dst, title, artist, album, year, artwork, remove_artwork,
                                   *detail, err_out, apply_tags, apply_art);
            },
            [&, detail]() {
                ui->set_meta_busy(false);
                ui->set_meta_status(slint::SharedString(*detail));
                ui->set_status_text(slint::SharedString(*detail));
            }
        );
    });
    ui->on_request_cancel_metadata([&]() {
        player.cancel_job("Metadata");
        ui->set_meta_busy(false);
        ui->set_status_text(slint::SharedString("Metadata save cancelled."));
    });

    ui->on_request_open_album_metadata([&]() {
        std::string path = zlaf::studio::trim_ascii(ss(ui->get_meta_source_path()));
        if (path.empty() || !zlaf::studio::is_chunked_container_file(path.c_str())) {
            bool cd_track = false;
            const std::string qpath = selected_audio_file(&cd_track);
            if (!qpath.empty() && zlaf::studio::is_chunked_container_file(qpath.c_str())) {
                path = qpath;
            }
        }
        if (!path.empty() && zlaf::studio::is_chunked_container_file(path.c_str())) {
            open_album_meta_for_path(path);
            return;
        }
        browse_open("Open 7ZLAF v6 Album container", zlaf::slint_bridge::zlaf_file_filters(), [&](const std::string &file) {
            apply_loaded_tags(file, false);
            open_album_meta_for_path(file);
        });
    });
    ui->on_request_album_meta_replace_cover([&]() {
        browse_open("Choose album cover image", zlaf::slint_bridge::image_open_filters(), [&](const std::string &file) {
            std::string err;
            auto bytes = read_binary_file(zlaf::studio::u8_to_path(file), err);
            if (!err.empty()) {
                ui->set_album_meta_status(slint::SharedString(err));
                return;
            }
            const std::string fname = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(file).filename());
            if (!album_meta_editor.stage_album_cover(*ui, std::move(bytes), fname, err)) {
                ui->set_album_meta_status(slint::SharedString(err));
                return;
            }
            ui->set_album_meta_status(slint::SharedString("Staged replacement album cover — click Save In-Place (Hot-Swap)."));
        });
    });
    ui->on_request_album_meta_remove_cover([&]() {
        album_meta_editor.remove_album_cover(*ui);
        ui->set_album_meta_status(slint::SharedString("Marked album cover for removal — click Save In-Place (Hot-Swap)."));
    });
    ui->on_request_album_meta_edit_track_title([&](int idx, slint::SharedString val) {
        album_meta_editor.edit_track_text(*ui, idx, 0, ss(val));
    });
    ui->on_request_album_meta_edit_track_artist([&](int idx, slint::SharedString val) {
        album_meta_editor.edit_track_text(*ui, idx, 1, ss(val));
    });
    ui->on_request_album_meta_edit_track_isrc([&](int idx, slint::SharedString val) {
        album_meta_editor.edit_track_text(*ui, idx, 2, ss(val));
    });
    ui->on_request_album_meta_replace_track_cover([&](int idx) {
        browse_open("Choose per-track override cover", zlaf::slint_bridge::image_open_filters(), [&, idx](const std::string &file) {
            std::string err;
            auto bytes = read_binary_file(zlaf::studio::u8_to_path(file), err);
            if (!err.empty() || !album_meta_editor.stage_track_cover(*ui, idx, std::move(bytes), err)) {
                ui->set_album_meta_status(slint::SharedString(err.empty() ? "Failed reading track cover." : err));
                return;
            }
            ui->set_album_meta_status(slint::SharedString(
                "Staged custom override cover for Track " + std::to_string(idx + 1) + " — click Save In-Place."
            ));
        });
    });
    ui->on_request_album_meta_remove_track_cover([&](int idx) {
        album_meta_editor.reset_track_cover(*ui, idx);
        ui->set_album_meta_status(slint::SharedString(
            "Reset Track " + std::to_string(idx + 1) + " to inherit album cover — click Save In-Place."
        ));
    });
    ui->on_request_album_meta_scan_rg([&]() {
        if (ui->get_album_meta_busy() || player.has_job("AlbumMetaEdit")) return;
        const std::string path = album_meta_editor.container_path;
        if (path.empty()) return;
        ui->set_album_meta_busy(true);
        ui->set_album_meta_status(slint::SharedString("Scanning ITU-R BS.1770-4 / ReplayGain 2.0 across all virtual tracks..."));
        auto new_handle = std::make_shared<std::shared_ptr<const zlaf::studio::ContainerHandle>>();
        auto summary = std::make_shared<std::string>();
        player.run_job(
            "AlbumMetaEdit",
            [path, new_handle, summary](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &err_out
            ) {
                zlaf_album_metadata_t rg{};
                char cerr[512]{};
                if (zlaf_album_rg_tag_inplace(path.c_str(), &rg, cerr, sizeof(cerr)) != ZLAF_OK) {
                    err_out = cerr[0] ? std::string(cerr) : "ReplayGain 2.0 in-place scan failed.";
                    return;
                }
                *new_handle = zlaf::studio::load_container_handle(path, &err_out);
                if (!*new_handle) {
                    if (err_out.empty()) err_out = "Failed reloading container after ReplayGain scan.";
                    return;
                }
                char sbuf[160];
                std::snprintf(
                    sbuf,
                    sizeof(sbuf),
                    "Tagged ReplayGain 2.0 in-place (Album %+.2f dB, Peak %.3f) & hot-swapped live queue.",
                    rg.replaygain_album_db,
                    rg.replaygain_album_peak
                );
                *summary = sbuf;
            },
            [&, path, new_handle, summary]() {
                ui->set_album_meta_busy(false);
                if (*new_handle) {
                    queue.hot_swap_container_handle(path, *new_handle);
                    player.queue_changed();
                    album_meta_editor.load_from_handle(*ui, *new_handle, true);
                    push_queue_to_ui(*ui, queue, player.current_index());
                    now_playing_art.cache_key.clear();
                    refresh_transport();
                    win_platform_bridge.on_track_loaded();
                    linux_mpris_bridge.on_track_loaded();
                }
                ui->set_album_meta_status(slint::SharedString(*summary));
                ui->set_status_text(slint::SharedString(*summary));
                diagnostics.log("metadata", *summary);
            }
        );
    });
    ui->on_request_album_meta_save_inplace([&]() {
        if (ui->get_album_meta_busy() || player.has_job("AlbumMetaEdit")) return;
        if (album_meta_editor.container_path.empty()) return;
        auto snap = std::make_shared<AlbumMetaCommitSnapshot>();
        snap->container_path = album_meta_editor.container_path;
        snap->album_title = ss(ui->get_album_meta_title());
        snap->album_artist = ss(ui->get_album_meta_artist());
        snap->release_date = ss(ui->get_album_meta_date());
        snap->genre = ss(ui->get_album_meta_genre());
        snap->disc_number = ss(ui->get_album_meta_disc_number());
        snap->disc_total = ss(ui->get_album_meta_disc_total());
        snap->album_cover_replaced = album_meta_editor.album_cover_replaced;
        snap->album_cover_removed = album_meta_editor.album_cover_removed;
        snap->staged_album_cover = album_meta_editor.staged_album_cover;
        snap->tracks = album_meta_editor.tracks;
        snap->serial = ++album_meta_editor.serial;

        ui->set_album_meta_busy(true);
        ui->set_album_meta_status(slint::SharedString("Writing Tier 1 tail manifest in-place..."));
        auto new_handle = std::make_shared<std::shared_ptr<const zlaf::studio::ContainerHandle>>();
        auto summary = std::make_shared<std::string>();
        player.run_job(
            "AlbumMetaEdit",
            [snap, new_handle, summary](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &err_out
            ) {
                if (!execute_album_meta_commit_inplace(*snap, *summary, err_out)) {
                    return;
                }
                *new_handle = zlaf::studio::load_container_handle(snap->container_path, &err_out);
                if (!*new_handle && err_out.empty()) {
                    err_out = "Failed reloading updated 7ZLAF v6 container.";
                }
            },
            [&, snap, new_handle, summary]() {
                ui->set_album_meta_busy(false);
                if (*new_handle) {
                    const int updated = queue.hot_swap_container_handle(snap->container_path, *new_handle);
                    player.queue_changed();
                    album_meta_editor.load_from_handle(*ui, *new_handle, false);
                    if (paths_equal(ss(ui->get_meta_source_path()), snap->container_path)) {
                        apply_loaded_tags(snap->container_path, false);
                    }
                    push_queue_to_ui(*ui, queue, player.current_index());
                    now_playing_art.cache_key.clear();
                    refresh_transport();
                    win_platform_bridge.on_track_loaded();
                    linux_mpris_bridge.on_track_loaded();
                    *summary += " (" + std::to_string(updated) + " queued row" + (updated == 1 ? "" : "s") + " refreshed)";
                }
                ui->set_album_meta_status(slint::SharedString(*summary));
                ui->set_status_text(slint::SharedString(*summary));
                diagnostics.log("metadata", *summary);
            }
        );
    });

    ui->on_request_browse_single_source([&]() {
        browse_open("Select source audio", zlaf::slint_bridge::audio_open_filters(), [&](const std::string &file) {
            ui->set_single_source_path(slint::SharedString(file));
            if (ss(ui->get_single_output_path()).empty()) {
                ui->set_single_output_path(slint::SharedString(sibling_7zlaf(file)));
            }
        });
    });
    ui->on_request_browse_single_output([&]() {
        browse_save_7zlaf("Save .7ZLAF", ss(ui->get_single_output_path()), [&](const std::string &path) {
            ui->set_single_output_path(slint::SharedString(path));
        });
    });
    ui->on_request_browse_single_artwork([&]() {
        browse_open("Choose cover artwork", zlaf::slint_bridge::image_open_filters(), [&](const std::string &file) {
            ui->set_single_artwork_path(slint::SharedString(file));
        });
    });
    ui->on_request_browse_batch_artwork([&]() {
        browse_open("Choose album artwork", zlaf::slint_bridge::image_open_filters(), [&](const std::string &file) {
            ui->set_batch_artwork_path(slint::SharedString(file));
        });
    });
    ui->on_request_cd_rip_browse_output([&]() {
        if (ui->get_cd_rip_busy()) {
            return;
        }
        browse_folder("Save ripped tracks", ss(ui->get_cd_output_folder()), [&](const std::string &folder) {
            ui->set_cd_output_folder(slint::SharedString(folder));
            ui->invoke_request_cd_rip_options_changed();
        });
    });
    auto read_override_artwork = [&](const std::string &path, TagOverrides &out) -> bool {
        const std::string trimmed = zlaf::studio::trim_ascii(path);
        if (trimmed.empty()) {
            return true;
        }
        std::string err;
        out.artwork = read_binary_file(zlaf::studio::u8_to_path(trimmed), err);
        if (out.artwork.empty()) {
            ui->set_status_text(slint::SharedString(err.empty() ? "Artwork file is empty: " + trimmed : err));
            return false;
        }
        return true;
    };
    ui->on_request_start_single_encode([&]() {
        if (player.has_job("Encode")) {
            ui->set_status_text(slint::SharedString("Conversion already running."));
            return;
        }
        const std::string src = ss(ui->get_single_source_path());
        std::string dst = ss(ui->get_single_output_path());
        if (src.empty() || dst.empty()) {
            ui->set_status_text(slint::SharedString("Select both source and output paths before converting."));
            return;
        }
        if (!zlaf::studio::ascii_iends_with(dst, ".7zlaf")) {
            dst += ".7ZLAF";
            ui->set_single_output_path(slint::SharedString(dst));
        }
        namespace fs = std::filesystem;
        if (!fs::is_regular_file(zlaf::studio::u8_to_path(src))) {
            ui->set_status_text(slint::SharedString("Source file not found: " + src));
            return;
        }
        if (fs::exists(zlaf::studio::u8_to_path(dst))) {
            ui->set_status_text(slint::SharedString(
                "Output already exists (existing files are never overwritten): " + dst
            ));
            return;
        }
        TagOverrides overrides;
        overrides.title = ss(ui->get_single_title());
        overrides.artist = ss(ui->get_single_artist());
        overrides.album = ss(ui->get_single_album());
        overrides.year = ss(ui->get_single_year());
        if (!read_override_artwork(ss(ui->get_single_artwork_path()), overrides)) {
            return;
        }
        EncodeSettings settings = encoder_settings_from(model.store, false);
        settings.backend = effective_encoder_backend(model.store);
        settings.use_v7 = ui->get_v7_encoders_enabled() && (settings.backend == ZLAF_BACKEND_V7_CHUNKED);
        settings.v7_chunk_ms = model.store.get_v7_chunk_ms();
        settings.v7_worker_threads = model.store.get_v7_decode_workers();
        auto summary = std::make_shared<std::string>();
        const std::string name = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(src).filename());
        player.encoder_log().clear();
        reset_encode_telemetry(*ui, "Encoding " + name + "...", &encode_pipe_state, EncodePipelineMode::PerFile);
        append_encode_log(*ui, zlaf::studio::format_encoder_budget_notice(settings.backend));
        diagnostics.log("encoder", "Single encode " + src + " -> " + dst + " [" + settings.backend +
                                       (settings.use_v7 ? ", v7" : "") + "]");
        ui->set_encode_busy(true);
        ui->set_status_text(slint::SharedString("Encoding " + name + "..."));
        player.run_job(
            "Encode",
            [&player, src, dst, settings, summary, overrides](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &err_out
            ) {
                encode_one_file(src, dst, settings, cancel, progress, player.encoder_log(), *summary, err_out, &overrides);
            },
            [&, summary]() {
                drain_encoder_log_to_ui(*ui, player, diagnostics, encode_pipe_state);
                ui->set_encode_stages(make_encode_stage_model(encode_pipe_state.mode, 5, true, false));
                ui->set_encode_busy(false);
                ui->set_encode_progress(100);
                ui->set_encode_progress_label(slint::SharedString(*summary));
                append_encode_log(*ui, *summary);
                diagnostics.log("encoder", *summary);
                ui->set_status_text(slint::SharedString(*summary));
                ui->set_activity_text(slint::SharedString(*summary));
            }
        );
    });
    ui->on_request_browse_batch_input([&]() {
        browse_folder("Select source folder", ss(ui->get_batch_input_folder()), [&](const std::string &folder) {
            ui->set_batch_input_folder(slint::SharedString(folder));
        });
    });
    ui->on_request_browse_batch_cue([&]() {
        browse_open("Select Red Book .CUE sheet", zlaf::slint_bridge::cue_file_filters(), [&](const std::string &cue_file) {
            ui->set_batch_input_folder(slint::SharedString(cue_file));
            ui->set_batch_pack_single_album(true);
            if (zlaf::studio::trim_ascii(ss(ui->get_batch_output_folder())).empty()) {
                ui->set_batch_output_folder(slint::SharedString(
                    zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(cue_file).parent_path())
                ));
            }
            const auto insp = inspect_album_tools_pack(cue_file);
            if (insp.valid) {
                if (zlaf::studio::trim_ascii(ss(ui->get_batch_artist())).empty() && !insp.suggested_artist.empty()) {
                    ui->set_batch_artist(slint::SharedString(insp.suggested_artist));
                }
                if (zlaf::studio::trim_ascii(ss(ui->get_batch_album())).empty() && !insp.suggested_album.empty()) {
                    ui->set_batch_album(slint::SharedString(insp.suggested_album));
                }
                if (zlaf::studio::trim_ascii(ss(ui->get_batch_year())).empty() && !insp.suggested_year.empty()) {
                    ui->set_batch_year(slint::SharedString(insp.suggested_year));
                }
            }
            ui->set_status_text(slint::SharedString(insp.headline));
        });
    });
    ui->on_request_browse_batch_output([&]() {
        browse_folder("Select output folder", ss(ui->get_batch_output_folder()), [&](const std::string &folder) {
            ui->set_batch_output_folder(slint::SharedString(folder));
        });
    });
    {
        const bool init_inc_sub = model.store.get_bool("batch/include_subfolders", true);
        const bool init_pack = model.store.get_bool("batch/pack_single_album", false);
        const bool init_override = model.store.get_bool(settings_toggle_store_key("batch_override_tags_var"), false);
        ui->set_batch_include_subfolders(init_inc_sub);
        ui->set_batch_pack_single_album(init_pack);
        ui->set_batch_override_tags_enabled(init_override);
        if (init_pack) {
            encode_pipe_state.mode = EncodePipelineMode::AlbumPack;
            ui->set_encode_stages(make_encode_stage_model(EncodePipelineMode::AlbumPack, -1, false, false));
        }
    }
    auto sync_batch_options_ui = [&](bool announce) {
        const bool inc_sub = ui->get_batch_include_subfolders();
        const bool pack_album = ui->get_batch_pack_single_album();
        const bool override_tags = ui->get_batch_override_tags_enabled();
        model.store.set_bool("batch/include_subfolders", inc_sub);
        model.store.set_bool("batch/pack_single_album", pack_album);
        model.store.set_bool(settings_toggle_store_key("batch_override_tags_var"), override_tags);
        model.store.save();
        if (!ui->get_encode_busy()) {
            const EncodePipelineMode target_mode = pack_album ? EncodePipelineMode::AlbumPack : EncodePipelineMode::PerFile;
            encode_pipe_state.mode = target_mode;
            encode_pipe_state.active_stage = -1;
            ui->set_encode_stages(make_encode_stage_model(target_mode, -1, false, false));
            if (announce) {
                const std::string msg = std::string("Batch mode: ") +
                                        (pack_album ? "Pack single-file Album .7ZLAF" : "Per-file conversion") +
                                        (inc_sub ? " (include subfolders)" : " (top-level only)") +
                                        (override_tags ? " · tag overrides ON" : " · source tags preserved");
                ui->set_status_text(slint::SharedString(msg));
                diagnostics.log("batch", msg);
            }
        }
        if (ui->get_settings_visible() && ui->get_settings_category_index() == 4) {
            publish_settings_toggles(*ui, model.store);
        }
    };
    ui->on_batch_options_changed([&]() {
        sync_batch_options_ui(true);
    });
    ui->on_request_start_batch_encode([&]() {
        if (player.has_job("Encode")) {
            ui->set_status_text(slint::SharedString("Conversion already running."));
            return;
        }
        const std::string src = zlaf::studio::trim_ascii(ss(ui->get_batch_input_folder()));
        const std::string dst = zlaf::studio::trim_ascii(ss(ui->get_batch_output_folder()));
        if (src.empty() || dst.empty()) {
            ui->set_status_text(slint::SharedString("Select both an input folder/.CUE and an output folder."));
            return;
        }
        const bool is_cue_input = zlaf::studio::ascii_iends_with(src, ".cue");
        const bool want_override = ui->get_batch_override_tags_enabled();
        TagOverrides overrides;
        overrides.artist = zlaf::studio::trim_ascii(ss(ui->get_batch_artist()));
        overrides.album = zlaf::studio::trim_ascii(ss(ui->get_batch_album()));
        overrides.year = zlaf::studio::trim_ascii(ss(ui->get_batch_year()));
        if (want_override &&
            overrides.artist.empty() && overrides.album.empty() && overrides.year.empty() &&
            !is_cue_input) {
            const std::string msg = "Enter at least one Artist, Album, or Year override, or untick Override source Artist / Album / Year tags.";
            ui->set_status_text(slint::SharedString(msg));
            diagnostics.log("batch", msg);
            return;
        }
        if (!want_override) {
            overrides.artist.clear();
            overrides.album.clear();
            overrides.year.clear();
        }
        if (!read_override_artwork(ss(ui->get_batch_artwork_path()), overrides)) {
            return;
        }
        const bool batch_embed_art = model.store.get_bool(settings_toggle_store_key("batch_embed_art_var"), true);
        const bool batch_sidecar_art = model.store.get_bool(settings_toggle_store_key("batch_sidecar_cover_art_var"), false);
        const bool want_online_missing = model.store.get_bool(settings_toggle_store_key("batch_online_missing_var"), false);

        if (ui->get_batch_pack_single_album() || is_cue_input) {
            const std::string active_backend = effective_encoder_backend(model.store);
            const bool batch_use_v7 = ui->get_v7_encoders_enabled() && (active_backend == ZLAF_BACKEND_V7_CHUNKED);
            const auto insp = inspect_album_tools_pack(src, ui->get_batch_include_subfolders(), batch_use_v7);
            if (!insp.valid || insp.input_files.empty()) {
                ui->set_status_text(slint::SharedString(insp.headline));
                diagnostics.log("batch", insp.headline);
                return;
            }
            namespace fs = std::filesystem;
            std::string album_out = dst;
            if (!zlaf::studio::ascii_iends_with(album_out, ".7zlaf")) {
                const std::string stem = !overrides.album.empty()
                    ? overrides.album
                    : (!insp.suggested_album.empty()
                        ? insp.suggested_album
                        : zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(src).stem()));
                std::string clean_stem;
                for (char c : stem) {
                    if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>') {
                        clean_stem.push_back('_');
                    } else {
                        clean_stem.push_back(c);
                    }
                }
                if (clean_stem.empty()) clean_stem = "Packed_Album";
                album_out = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(dst) / (clean_stem + ".7ZLAF"));
            }
            if (fs::exists(zlaf::studio::u8_to_path(album_out))) {
                ui->set_status_text(slint::SharedString("Output Album .7ZLAF already exists: " + album_out));
                return;
            }
            const bool autoload = model.store.get_bool("placeholders/batch_autoload_var", true);
            const int v7_chunk_ms = model.store.get_v7_chunk_ms();
            const int v7_workers = model.store.get_v7_decode_workers();
            const std::string v7_profile = zlaf::studio::resolve_effective_encoder_profile(
                active_backend,
                model.store.get_string("conversion/encoder_profile", "Fast")
            );
            const int32_t pack_comp_level = compression_level_for_profile(v7_profile);
            auto summary = std::make_shared<std::string>();
            player.encoder_log().clear();
            const EncodePipelineMode pack_mode = (!batch_use_v7 && insp.fast_v6_merge)
                                                     ? EncodePipelineMode::AlbumMergeFast
                                                     : EncodePipelineMode::AlbumPack;
            reset_encode_telemetry(
                *ui,
                batch_use_v7 ? "Packing single-file 7ZLAF v7 Album..." : "Packing single-file 7ZLAF v6 Album...",
                &encode_pipe_state,
                pack_mode
            );
            append_encode_log(*ui, insp.headline);
            if (!insp.savings_line.empty()) append_encode_log(*ui, insp.savings_line);
            diagnostics.log("batch", "Batch album pack " + src + " -> " + album_out +
                                         " (" + std::to_string(insp.input_files.size()) + " inputs" +
                                         (batch_use_v7 ? ", v7)" : ")"));
            ui->set_encode_busy(true);
            ui->set_status_text(slint::SharedString("Packing single-file Album .7ZLAF..."));
            player.run_job(
                "Encode",
                [&player, insp, album_out, overrides, batch_embed_art, batch_sidecar_art, batch_use_v7, v7_chunk_ms, v7_workers, v7_profile, pack_comp_level, summary](
                    zlaf::studio::CancellationToken &cancel,
                    const std::function<void(const std::string &)> &progress,
                    std::string &err_out
                ) {
                    std::error_code ec;
                    const auto parent = zlaf::studio::u8_to_path(album_out).parent_path();
                    if (!parent.empty()) std::filesystem::create_directories(parent, ec);

                    const std::string eff_album = !overrides.album.empty() ? overrides.album : insp.suggested_album;
                    zlaf_album_metadata_t am{};
                    copy_tag_field(am.album, sizeof(am.album), eff_album);
                    copy_tag_field(am.album_artist, sizeof(am.album_artist),
                                   !overrides.artist.empty() ? overrides.artist : insp.suggested_artist);
                    copy_tag_field(am.release_date, sizeof(am.release_date),
                                   !overrides.year.empty() ? overrides.year : insp.suggested_year);
                    copy_tag_field(am.genre, sizeof(am.genre), insp.suggested_genre);

                    std::vector<const char *> ptrs;
                    for (const auto &f : insp.input_files) ptrs.push_back(f.c_str());
                    char cerr[512]{};

                    if (batch_use_v7) {
                        auto progress_tramp = [](const char *msg, void *ud) {
                            auto *fn = static_cast<const std::function<void(const std::string &)> *>(ud);
                            if (fn && msg && msg[0]) (*fn)(std::string(msg));
                        };
                        zlaf::studio::AlbumPackOptions pack_opts;
                        pack_opts.use_v7 = true;
                        pack_opts.v7_chunk_ms = static_cast<uint32_t>(v7_chunk_ms);
                        pack_opts.worker_threads = v7_workers;
                        pack_opts.profile_name = v7_profile;
                        pack_opts.compute_replaygain = true;
                        pack_opts.verify_after_encode = true;
                        pack_opts.overwrite = false;
                        pack_opts.cancel_flag = &cancel.c_flag;
                        pack_opts.progress_cb = progress_tramp;
                        pack_opts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
                        pack_opts.event_cb = zlaf::studio::EncoderLogBuffer::event_trampoline;
                        pack_opts.event_user_data = &player.encoder_log();
                        std::string pack_err;
                        if (!zlaf::studio::pack_album_files_with_options(
                                insp.input_files, album_out, &am, nullptr, pack_opts, &pack_err)) {
                            if (!cancel.is_cancelled()) {
                                err_out = pack_err.empty() ? "7ZLAF v7 album pack failed." : pack_err;
                            }
                            return;
                        }
                    } else if (insp.fast_v6_merge) {
                        progress("Zero-reencode chunk concatenation (" + std::to_string(ptrs.size()) + " v6 tracks)...");
                        zlaf_encode_progress_event_t ev{};
                        ev.struct_size = sizeof(ev);
                        ev.phase = ZLAF_PHASE_STREAM;
                        ev.progress_01 = 0.45f;
                        copy_tag_field(ev.message, sizeof(ev.message),
                                       "Fast merge: concatenating " + std::to_string(ptrs.size()) + " v6 tracks");
                        player.encoder_log().push_event(&ev);
                        if (zlaf_album_merge_fast(
                                ptrs.data(),
                                ptrs.size(),
                                album_out.c_str(),
                                &am,
                                0,
                                &cancel.c_flag,
                                cerr,
                                sizeof(cerr)
                            ) != ZLAF_OK) {
                            err_out = cerr[0] ? std::string(cerr) : "zlaf_album_merge_fast failed.";
                            return;
                        }
                        ev.phase = ZLAF_PHASE_VERIFY;
                        ev.progress_01 = 0.85f;
                        copy_tag_field(ev.message, sizeof(ev.message), "Tagging ITU-R BS.1770-4 / ReplayGain 2.0...");
                        player.encoder_log().push_event(&ev);
                        zlaf_album_rg_tag_inplace(album_out.c_str(), nullptr, cerr, sizeof(cerr));
                    } else {
                        auto progress_tramp = [](const char *msg, void *ud) {
                            auto *fn = static_cast<const std::function<void(const std::string &)> *>(ud);
                            if (fn && msg && msg[0]) (*fn)(std::string(msg));
                        };
                        zlaf_album_pack_options_t popts{};
                        popts.compute_replaygain = 1;
                        popts.overwrite = 0;
                        popts.use_lms = 1;
                        popts.use_xz = 1;
                        popts.compression_level = pack_comp_level;
                        popts.force_comp_flags = -1;
                        popts.force_submode = -1;
                        popts.cancel_flag = &cancel.c_flag;
                        popts.progress_cb = progress_tramp;
                        popts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
                        popts.event_cb = zlaf::studio::EncoderLogBuffer::event_trampoline;
                        popts.event_user_data = &player.encoder_log();
                        if (zlaf_album_pack_files(
                                ptrs.data(),
                                ptrs.size(),
                                album_out.c_str(),
                                &am,
                                nullptr,
                                &popts,
                                cerr,
                                sizeof(cerr)
                            ) != ZLAF_OK) {
                            if (!cancel.is_cancelled()) {
                                err_out = cerr[0] ? std::string(cerr) : "zlaf_album_pack_files failed.";
                            }
                            return;
                        }
                    }

                    if (!cancel.is_cancelled()) {
                        if (batch_sidecar_art) {
                            std::vector<uint8_t> sidecar_art = overrides.artwork;
                            if (sidecar_art.empty()) {
                                uint8_t *raw_art = nullptr;
                                size_t raw_art_len = 0;
                                if (zlaf_album_extract_artwork_file(
                                        album_out.c_str(), "front_cover", &raw_art, &raw_art_len,
                                        nullptr, 0, cerr, sizeof(cerr)) == ZLAF_OK &&
                                    raw_art && raw_art_len > 0) {
                                    sidecar_art.assign(raw_art, raw_art + raw_art_len);
                                }
                                if (raw_art) zlaf_free_buffer(raw_art);
                            }
                            if (sidecar_art.empty() && !insp.input_files.empty()) {
                                sidecar_art = zlaf::studio::inspect_audio_tags_and_art(insp.input_files.front()).art_bytes;
                            }
                            if (!sidecar_art.empty()) {
                                std::string sidecar_err;
                                const std::string wrote = zlaf::studio::write_sidecar_7zart(
                                    zlaf::studio::path_to_u8(parent),
                                    sidecar_art,
                                    eff_album,
                                    &sidecar_err
                                );
                                if (wrote.empty()) {
                                    err_out = sidecar_err.empty() ? "Failed writing .7ZART sidecar cover art." : sidecar_err;
                                    return;
                                }
                            }
                        }
                        if (!batch_embed_art || batch_sidecar_art) {
                            remove_all_album_artworks_inplace(album_out, cerr, sizeof(cerr));
                        } else if (!overrides.artwork.empty()) {
                            zlaf_album_edit_options_t ed{};
                            ed.track_index = -1;
                            ed.new_art_id = "front_cover";
                            ed.new_art_role = "front_cover";
                            ed.new_art_bytes = overrides.artwork.data();
                            ed.new_art_len = overrides.artwork.size();
                            zlaf_album_edit_inplace(album_out.c_str(), &ed, cerr, sizeof(cerr));
                        }
                    }

                    *summary = std::string("Packed single-file 7ZLAF ") +
                               (batch_use_v7 ? "v7" : "v6") + " Album: " +
                               zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(album_out).filename()) + ".";
                },
                [&, album_out, summary, autoload]() {
                    drain_encoder_log_to_ui(*ui, player, diagnostics, encode_pipe_state);
                    ui->set_encode_stages(make_encode_stage_model(encode_pipe_state.mode, 5, true, false));
                    ui->set_encode_busy(false);
                    ui->set_encode_progress(100);
                    ui->set_encode_progress_label(slint::SharedString(*summary));
                    append_encode_log(*ui, *summary);
                    diagnostics.log("batch", *summary);
                    if (autoload) {
                        const int added = queue.add_files({album_out});
                        if (added > 0) {
                            player.queue_changed();
                            push_queue_to_ui(*ui, queue, player.current_index());
                        }
                    }
                    ui->set_status_text(slint::SharedString(*summary));
                    ui->set_activity_text(slint::SharedString(*summary));
                }
            );
            return;
        }
        auto plan = std::make_shared<BatchPlan>(plan_batch_conversion(src, dst, ui->get_batch_include_subfolders()));
        if (!plan->error.empty()) {
            ui->set_status_text(slint::SharedString(plan->error));
            diagnostics.log("batch", plan->error);
            return;
        }
        EncodeSettings settings = encoder_settings_from(model.store, true);
        settings.backend = effective_encoder_backend(model.store);
        settings.use_v7 = ui->get_v7_encoders_enabled() && (settings.backend == ZLAF_BACKEND_V7_CHUNKED);
        settings.v7_chunk_ms = model.store.get_v7_chunk_ms();
        settings.v7_worker_threads = model.store.get_v7_decode_workers();
        auto summary = std::make_shared<std::string>();
        auto completed = std::make_shared<std::vector<std::string>>();
        const bool autoload = model.store.get_bool("placeholders/batch_autoload_var", true);
        player.encoder_log().clear();
        reset_encode_telemetry(*ui, "Batch converting " + std::to_string(plan->jobs.size()) + " files...",
                               &encode_pipe_state, EncodePipelineMode::PerFile);
        append_encode_log(*ui, zlaf::studio::format_encoder_budget_notice(settings.backend));
        diagnostics.log("batch", "Batch encode " + src + " -> " + dst + ": " +
                                     std::to_string(plan->jobs.size()) + " files [" + settings.backend +
                                     (settings.use_v7 ? ", v7]" : "]"));
        ui->set_encode_busy(true);
        ui->set_status_text(slint::SharedString(
            "Batch converting " + std::to_string(plan->jobs.size()) + " files..."
        ));
        player.run_job(
            "Encode",
            [&player, plan, settings, summary, overrides, completed, want_online_missing](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &err_out
            ) {
                int done = 0;
                int skipped = 0;
                for (size_t i = 0; i < plan->jobs.size(); ++i) {
                    if (cancel.is_cancelled()) {
                        return;
                    }
                    const std::string &in_file = plan->jobs[i].first;
                    const std::string &out_file = plan->jobs[i].second;
                    const auto out_name = zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(out_file).filename());
                    if (std::filesystem::exists(zlaf::studio::u8_to_path(out_file))) {
                        ++skipped;
                        progress("Skipping existing output: " + out_name);
                        continue;
                    }
                    progress(
                        "File " + std::to_string(i + 1) + "/" + std::to_string(plan->jobs.size()) + ": " +
                        zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(in_file).filename())
                    );
                    TagOverrides file_overrides = overrides;
                    if (want_online_missing &&
                        !resolve_batch_online_missing(in_file, settings, overrides, cancel, progress,
                                                      file_overrides, err_out)) {
                        return;
                    }
                    std::string one_summary;
                    if (!encode_one_file(
                            in_file,
                            out_file,
                            settings,
                            cancel,
                            progress,
                            player.encoder_log(),
                            one_summary,
                            err_out,
                            &file_overrides
                        )) {
                        return;
                    }
                    progress(one_summary);
                    completed->push_back(out_file);
                    ++done;
                }
                if (done == 0) {
                    err_out = skipped > 0
                                  ? ("No files encoded (" + std::to_string(skipped) + " existing outputs skipped).")
                                  : "No convertible audio files found.";
                    return;
                }
                *summary = "Encoded " + std::to_string(done) + " file" + (done == 1 ? "" : "s");
                if (skipped > 0) {
                    *summary += ", skipped " + std::to_string(skipped) + " existing output" +
                                (skipped == 1 ? "" : "s");
                }
                *summary += ".";
            },
            [&, summary, completed, autoload]() {
                drain_encoder_log_to_ui(*ui, player, diagnostics, encode_pipe_state);
                ui->set_encode_stages(make_encode_stage_model(encode_pipe_state.mode, 5, true, false));
                ui->set_encode_busy(false);
                ui->set_encode_progress(100);
                ui->set_encode_progress_label(slint::SharedString(*summary));
                append_encode_log(*ui, *summary);
                diagnostics.log("batch", *summary);
                if (autoload && !completed->empty()) {
                    const int added = queue.add_files(*completed);
                    if (added > 0) {
                        push_queue_to_ui(*ui, queue);
                        player.queue_changed();
                    }
                }
                ui->set_status_text(slint::SharedString(*summary));
                ui->set_activity_text(slint::SharedString(*summary));
            }
        );
    });
    ui->on_request_cancel_encode([&]() {
        player.cancel_job("Encode");
        ui->set_encode_busy(false);
        ui->set_status_text(slint::SharedString("Conversion cancelled. Previously completed output files are retained."));
    });

    auto run_album_tools_inspect = [&](bool fill_empty) {
        if (ui->get_album_tools_mode() == 0) {
            const std::string active_backend = effective_encoder_backend(model.store);
            const bool tool_use_v7 = ui->get_v7_encoders_enabled() && (active_backend == ZLAF_BACKEND_V7_CHUNKED);
            const auto insp = inspect_album_tools_pack(ss(ui->get_album_tools_pack_input()), false, tool_use_v7);
            publish_album_tools_inspection(*ui, insp, fill_empty);
            ui->set_album_tools_stages(make_encode_stage_model(
                (!tool_use_v7 && insp.fast_v6_merge) ? EncodePipelineMode::AlbumMergeFast : EncodePipelineMode::AlbumPack,
                -1, false, false
            ));
            ui->set_album_tools_status(slint::SharedString(
                insp.valid ? "Pre-flight inspection ready." : insp.headline
            ));
        } else {
            const auto insp = inspect_album_tools_unpack(ss(ui->get_album_tools_unpack_input()));
            publish_album_tools_inspection(*ui, insp, fill_empty);
            ui->set_album_tools_stages(make_encode_stage_model(EncodePipelineMode::AlbumUnpack, -1, false, false));
            ui->set_album_tools_status(slint::SharedString(
                insp.valid ? "Album container verified for zero-reencode track split." : insp.headline
            ));
        }
    };

    ui->on_request_open_album_tools([&](int mode) {
        const int clamped = (mode == 1) ? 1 : 0;
        ui->set_album_tools_mode(clamped);
        if (clamped == 0 && zlaf::studio::trim_ascii(ss(ui->get_album_tools_pack_input())).empty()) {
            const std::string batch_src = zlaf::studio::trim_ascii(ss(ui->get_batch_input_folder()));
            if (!batch_src.empty()) {
                ui->set_album_tools_pack_input(slint::SharedString(batch_src));
            }
        }
        bool cd_track = false;
        const std::string sel_path = selected_audio_file(&cd_track);
        if (!sel_path.empty() && zlaf::studio::is_chunked_container_file(sel_path.c_str()) &&
            zlaf::studio::trim_ascii(ss(ui->get_album_tools_unpack_input())).empty()) {
            ui->set_album_tools_unpack_input(slint::SharedString(sel_path));
        }
        run_album_tools_inspect(true);
        ui->set_album_tools_visible(true);
    });
    ui->on_request_album_tools_mode([&](int mode) {
        ui->set_album_tools_mode(mode == 1 ? 1 : 0);
        run_album_tools_inspect(true);
    });
    ui->on_request_album_tools_browse_pack_input([&]() {
        browse_folder("Select folder of tracks to pack", ss(ui->get_album_tools_pack_input()), [&](const std::string &folder) {
            ui->set_album_tools_pack_input(slint::SharedString(folder));
            ui->set_album_tools_pack_output(slint::SharedString(""));
            run_album_tools_inspect(true);
        });
    });
    ui->on_request_album_tools_browse_pack_cue([&]() {
        browse_open("Select Red Book .CUE sheet", zlaf::slint_bridge::cue_file_filters(), [&](const std::string &cue) {
            ui->set_album_tools_pack_input(slint::SharedString(cue));
            ui->set_album_tools_pack_output(slint::SharedString(""));
            run_album_tools_inspect(true);
        });
    });
    ui->on_request_album_tools_browse_pack_output([&]() {
        browse_save_7zlaf("Save packed Album .7ZLAF", ss(ui->get_album_tools_pack_output()), [&](const std::string &out) {
            ui->set_album_tools_pack_output(slint::SharedString(out));
        });
    });
    ui->on_request_album_tools_browse_unpack_input([&]() {
        browse_open("Select Album .7ZLAF container", zlaf::slint_bridge::zlaf_file_filters(), [&](const std::string &file) {
            ui->set_album_tools_unpack_input(slint::SharedString(file));
            ui->set_album_tools_unpack_output(slint::SharedString(""));
            run_album_tools_inspect(true);
        });
    });
    ui->on_request_album_tools_browse_unpack_output([&]() {
        browse_folder("Select destination folder for unpacked tracks", ss(ui->get_album_tools_unpack_output()), [&](const std::string &folder) {
            ui->set_album_tools_unpack_output(slint::SharedString(folder));
        });
    });
    ui->on_request_album_tools_inspect([&]() {
        run_album_tools_inspect(true);
    });
    ui->on_request_album_tools_cancel([&]() {
        player.cancel_job("AlbumTools");
        ui->set_album_tools_busy(false);
        ui->set_album_tools_status(slint::SharedString("Cancelled."));
    });
    ui->on_request_album_tools_load_queue([&]() {
        if (album_tools_loadable_paths.empty()) return;
        const int added = queue.add_files(album_tools_loadable_paths);
        player.queue_changed();
        push_queue_to_ui(*ui, queue, player.current_index());
        refresh_transport();
        ui->set_album_tools_visible(false);
        ui->invoke_go_to_page(1);
        ui->set_status_text(slint::SharedString(
            "Loaded " + std::to_string(added) + " track" + (added == 1 ? "" : "s") + " into Play Queue."
        ));
    });
    ui->on_request_album_tools_run([&]() {
        if (ui->get_album_tools_busy() || player.has_job("AlbumTools")) return;
        const int mode = ui->get_album_tools_mode();
        if (mode == 0) {
            const std::string active_backend = effective_encoder_backend(model.store);
            const bool tool_use_v7 = ui->get_v7_encoders_enabled() && (active_backend == ZLAF_BACKEND_V7_CHUNKED);
            const auto insp = inspect_album_tools_pack(ss(ui->get_album_tools_pack_input()), false, tool_use_v7);
            publish_album_tools_inspection(*ui, insp, true);
            if (!insp.valid || insp.input_files.empty()) {
                ui->set_album_tools_status(slint::SharedString(insp.headline));
                return;
            }
            std::string out_path = zlaf::studio::trim_ascii(ss(ui->get_album_tools_pack_output()));
            if (out_path.empty()) out_path = insp.suggested_output;
            if (!zlaf::studio::ascii_iends_with(out_path, ".7zlaf")) out_path += ".7ZLAF";
            ui->set_album_tools_pack_output(slint::SharedString(out_path));
            if (std::filesystem::exists(zlaf::studio::u8_to_path(out_path))) {
                ui->set_album_tools_status(slint::SharedString("Output file already exists: " + out_path));
                return;
            }
            const std::string title = ss(ui->get_album_tools_pack_title());
            const std::string artist = ss(ui->get_album_tools_pack_artist());
            const std::string year = ss(ui->get_album_tools_pack_year());
            const std::string genre = ss(ui->get_album_tools_pack_genre());
            const bool compute_rg = ui->get_album_tools_pack_rg();
            const int v7_chunk_ms = model.store.get_v7_chunk_ms();
            const int v7_workers = model.store.get_v7_decode_workers();
            const std::string v7_profile = zlaf::studio::resolve_effective_encoder_profile(
                active_backend,
                model.store.get_string("conversion/encoder_profile", "Fast")
            );
            const int32_t pack_comp_level = compression_level_for_profile(v7_profile);

            const EncodePipelineMode tool_mode = (!tool_use_v7 && insp.fast_v6_merge)
                                                     ? EncodePipelineMode::AlbumMergeFast
                                                     : EncodePipelineMode::AlbumPack;
            ui->set_album_tools_busy(true);
            ui->set_album_tools_can_load_queue(false);
            ui->set_album_tools_progress(8.0f);
            ui->set_album_tools_stages(make_encode_stage_model(tool_mode, 0, false, false));
            ui->set_album_tools_status(slint::SharedString(
                tool_use_v7 ? ("Packing Album .7ZLAF v7 (" + v7_profile + ")...")
                            : (insp.fast_v6_merge ? "Running zero-reencode chunk merge..." : "Packing Album .7ZLAF...")
            ));
            auto summary = std::make_shared<std::string>();
            player.run_job(
                "AlbumTools",
                [ui_ptr = ui.operator->(), safe_post, insp, out_path, title, artist, year, genre, compute_rg, tool_use_v7, v7_chunk_ms, v7_workers, v7_profile, pack_comp_level, tool_mode, summary](
                    zlaf::studio::CancellationToken &cancel,
                    const std::function<void(const std::string &)> &progress,
                    std::string &err_out
                ) {
                    std::error_code ec;
                    const auto parent = zlaf::studio::u8_to_path(out_path).parent_path();
                    if (!parent.empty()) std::filesystem::create_directories(parent, ec);

                    zlaf_album_metadata_t am{};
                    copy_tag_field(am.album, sizeof(am.album), title);
                    copy_tag_field(am.album_artist, sizeof(am.album_artist), artist);
                    copy_tag_field(am.release_date, sizeof(am.release_date), year);
                    copy_tag_field(am.genre, sizeof(am.genre), genre);

                    std::vector<const char *> ptrs;
                    for (const auto &f : insp.input_files) ptrs.push_back(f.c_str());
                    char cerr[512]{};

                    struct ToolEventCtx {
                        const std::function<void(std::function<void()>)> *post = nullptr;
                        zlaf::slint_ui::StudioShell *ui_ptr = nullptr;
                        EncodePipelineMode mode = EncodePipelineMode::AlbumPack;
                        int last_stage = -1;
                    } ev_ctx{&safe_post, ui_ptr, tool_mode, 0};

                    auto ev_tramp = [](const zlaf_encode_progress_event_t *ev, void *ud) {
                        auto *ctx = static_cast<ToolEventCtx *>(ud);
                        if (!ctx || !ctx->post || !ctx->ui_ptr || !ev) return;
                        zlaf::studio::EncoderLogEntry entry;
                        entry.phase = ev->phase;
                        entry.progress_01 = ev->progress_01;
                        entry.message = ev->message;
                        const int mapped = encode_stage_for_entry(entry, ctx->mode);
                        if (mapped >= 0 && mapped > ctx->last_stage) {
                            ctx->last_stage = mapped;
                        }
                        const int stage_now = ctx->last_stage;
                        const float pct = std::clamp(ev->progress_01 * 100.0f, 0.0f, 100.0f);
                        const std::string msg_copy = entry.message;
                        auto *ui_p = ctx->ui_ptr;
                        const EncodePipelineMode m = ctx->mode;
                        (*ctx->post)([ui_p, m, stage_now, pct, msg_copy]() {
                            ui_p->set_album_tools_progress(pct);
                            ui_p->set_album_tools_stages(make_encode_stage_model(m, stage_now, false, false));
                            if (!msg_copy.empty()) {
                                ui_p->set_album_tools_status(slint::SharedString(msg_copy));
                            }
                        });
                    };

                    if (tool_use_v7) {
                        safe_post([ui_ptr, tool_mode]() {
                            ui_ptr->set_album_tools_progress(30.0f);
                            ui_ptr->set_album_tools_stages(make_encode_stage_model(tool_mode, 2, false, false));
                            ui_ptr->set_album_tools_status(slint::SharedString("Encoding ZCK v7 chunks..."));
                        });
                        auto tramp = [](const char *msg, void *ud) {
                            auto *fn = static_cast<const std::function<void(const std::string &)> *>(ud);
                            if (fn && msg && msg[0]) (*fn)(std::string(msg));
                        };
                        zlaf::studio::AlbumPackOptions pack_opts;
                        pack_opts.use_v7 = true;
                        pack_opts.v7_chunk_ms = static_cast<uint32_t>(v7_chunk_ms);
                        pack_opts.worker_threads = v7_workers;
                        pack_opts.profile_name = v7_profile;
                        pack_opts.compute_replaygain = compute_rg;
                        pack_opts.verify_after_encode = true;
                        pack_opts.overwrite = false;
                        pack_opts.cancel_flag = &cancel.c_flag;
                        pack_opts.progress_cb = tramp;
                        pack_opts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
                        pack_opts.event_cb = ev_tramp;
                        pack_opts.event_user_data = &ev_ctx;
                        std::string pack_err;
                        if (!zlaf::studio::pack_album_files_with_options(
                                insp.input_files, out_path, &am, nullptr, pack_opts, &pack_err)) {
                            if (!cancel.is_cancelled()) {
                                err_out = pack_err.empty() ? "7ZLAF v7 album pack failed." : pack_err;
                            }
                            return;
                        }
                    } else if (insp.fast_v6_merge) {
                        safe_post([ui_ptr, tool_mode]() {
                            ui_ptr->set_album_tools_progress(35.0f);
                            ui_ptr->set_album_tools_stages(make_encode_stage_model(tool_mode, 2, false, false));
                            ui_ptr->set_album_tools_status(slint::SharedString("Concatenating compatible v6 ZCK chunks..."));
                        });
                        if (zlaf_album_merge_fast(
                                ptrs.data(),
                                ptrs.size(),
                                out_path.c_str(),
                                &am,
                                0,
                                &cancel.c_flag,
                                cerr,
                                sizeof(cerr)
                            ) != ZLAF_OK) {
                            err_out = cerr[0] ? std::string(cerr) : "zlaf_album_merge_fast failed.";
                            return;
                        }
                        if (compute_rg && !cancel.is_cancelled()) {
                            safe_post([ui_ptr, tool_mode]() {
                                ui_ptr->set_album_tools_progress(75.0f);
                                ui_ptr->set_album_tools_stages(make_encode_stage_model(tool_mode, 4, false, false));
                                ui_ptr->set_album_tools_status(slint::SharedString("Tagging ITU-R BS.1770-4 / ReplayGain 2.0 in-place..."));
                            });
                            progress("Tagging ITU-R BS.1770-4 / ReplayGain 2.0 in-place...");
                            zlaf_album_rg_tag_inplace(out_path.c_str(), nullptr, cerr, sizeof(cerr));
                        }
                    } else {
                        auto tramp = [](const char *msg, void *ud) {
                            auto *fn = static_cast<const std::function<void(const std::string &)> *>(ud);
                            if (fn && msg && msg[0]) (*fn)(std::string(msg));
                        };
                        zlaf_album_pack_options_t popts{};
                        popts.compute_replaygain = compute_rg ? 1 : 0;
                        popts.overwrite = 0;
                        popts.use_lms = 1;
                        popts.use_xz = 1;
                        popts.compression_level = pack_comp_level;
                        popts.force_comp_flags = -1;
                        popts.force_submode = -1;
                        popts.cancel_flag = &cancel.c_flag;
                        popts.progress_cb = tramp;
                        popts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
                        popts.event_cb = ev_tramp;
                        popts.event_user_data = &ev_ctx;
                        if (zlaf_album_pack_files(
                                ptrs.data(),
                                ptrs.size(),
                                out_path.c_str(),
                                &am,
                                nullptr,
                                &popts,
                                cerr,
                                sizeof(cerr)
                            ) != ZLAF_OK) {
                            if (!cancel.is_cancelled()) {
                                err_out = cerr[0] ? std::string(cerr) : "zlaf_album_pack_files failed.";
                            }
                            return;
                        }
                    }
                    *summary = "Created Album container " +
                               zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(out_path).filename()) +
                               (tool_use_v7 ? " (7ZLAF v7 / ZCK v7)."
                                            : (insp.fast_v6_merge ? " (zero-reencode fast merge)." : "."));
                },
                [&, out_path, tool_mode, summary]() {
                    ui->set_album_tools_busy(false);
                    ui->set_album_tools_progress(100.0f);
                    ui->set_album_tools_stages(make_encode_stage_model(tool_mode, 5, true, false));
                    ui->set_album_tools_status(slint::SharedString(*summary));
                    album_tools_loadable_paths = {out_path};
                    ui->set_album_tools_can_load_queue(true);
                    ui->set_status_text(slint::SharedString(*summary));
                    diagnostics.log("album", *summary);
                }
            );
        } else {
            const std::string in_album = zlaf::studio::trim_ascii(ss(ui->get_album_tools_unpack_input()));
            const auto insp = inspect_album_tools_unpack(in_album);
            publish_album_tools_inspection(*ui, insp, true);
            if (!insp.valid) {
                ui->set_album_tools_status(slint::SharedString(insp.headline));
                return;
            }
            std::string out_dir = zlaf::studio::trim_ascii(ss(ui->get_album_tools_unpack_output()));
            if (out_dir.empty()) out_dir = insp.suggested_output;
            ui->set_album_tools_unpack_output(slint::SharedString(out_dir));
            const bool verify_crc = ui->get_album_tools_unpack_verify();

            ui->set_album_tools_busy(true);
            ui->set_album_tools_can_load_queue(false);
            ui->set_album_tools_progress(10.0f);
            ui->set_album_tools_stages(make_encode_stage_model(EncodePipelineMode::AlbumUnpack, 0, false, false));
            ui->set_album_tools_status(slint::SharedString("Splitting virtual tracks via zero-reencode fast path..."));
            auto summary = std::make_shared<std::string>();
            auto written_files = std::make_shared<std::vector<std::string>>();
            const int total_unpack_tracks = std::max(1, static_cast<int>(insp.track_rows.size()));
            player.run_job(
                "AlbumTools",
                [ui_ptr = ui.operator->(), safe_post, in_album, out_dir, verify_crc, total_unpack_tracks, summary, written_files](
                    zlaf::studio::CancellationToken &cancel,
                    const std::function<void(const std::string &)> &progress,
                    std::string &err_out
                ) {
                    struct UnpackProgCtx {
                        const std::function<void(const std::string &)> *progress = nullptr;
                        const std::function<void(std::function<void()>)> *post = nullptr;
                        zlaf::slint_ui::StudioShell *ui_ptr = nullptr;
                        int total = 1;
                        int seen = 0;
                    } uctx{&progress, &safe_post, ui_ptr, total_unpack_tracks, 0};

                    auto tramp = [](const char *msg, void *ud) {
                        auto *ctx = static_cast<UnpackProgCtx *>(ud);
                        if (!ctx || !msg || !msg[0]) return;
                        const std::string s(msg);
                        if (ctx->progress && *ctx->progress) (*ctx->progress)(s);
                        if (ctx->post && ctx->ui_ptr) {
                            int stage = 2;
                            if (s.find("CRC") != std::string::npos || s.find("Verif") != std::string::npos) {
                                stage = 1;
                            } else if (s.find("Art") != std::string::npos || s.find("art") != std::string::npos) {
                                stage = 3;
                            } else if (s.find("Writ") != std::string::npos || s.find("Track") != std::string::npos) {
                                ++ctx->seen;
                                stage = 4;
                            }
                            const float pct = std::clamp(
                                15.0f + 80.0f * (static_cast<float>(ctx->seen) / static_cast<float>(std::max(1, ctx->total))),
                                15.0f, 95.0f
                            );
                            auto *ui_p = ctx->ui_ptr;
                            (*ctx->post)([ui_p, stage, pct, s]() {
                                ui_p->set_album_tools_progress(pct);
                                ui_p->set_album_tools_stages(make_encode_stage_model(EncodePipelineMode::AlbumUnpack, stage, false, false));
                                ui_p->set_album_tools_status(slint::SharedString(s));
                            });
                        }
                    };
                    zlaf_album_unpack_options_t uopts{};
                    uopts.overwrite = 0;
                    uopts.verify_crc = verify_crc ? 1 : 0;
                    uopts.cancel_flag = &cancel.c_flag;
                    uopts.progress_cb = tramp;
                    uopts.progress_user_data = &uctx;
                    uint32_t tracks_written = 0;
                    char cerr[512]{};
                    if (zlaf_album_unpack_fast(
                            in_album.c_str(),
                            out_dir.c_str(),
                            &uopts,
                            &tracks_written,
                            cerr,
                            sizeof(cerr)
                        ) != ZLAF_OK) {
                        if (!cancel.is_cancelled()) {
                            err_out = cerr[0] ? std::string(cerr) : "zlaf_album_unpack_fast failed.";
                        }
                        return;
                    }
                    std::error_code ec;
                    for (std::filesystem::directory_iterator it(zlaf::studio::u8_to_path(out_dir), ec), end;
                         !ec && it != end; it.increment(ec)) {
                        if (it->is_regular_file(ec)) {
                            const std::string u8 = zlaf::studio::path_to_u8(it->path());
                            if (zlaf::studio::ascii_iends_with(u8, ".7zlaf")) {
                                written_files->push_back(u8);
                            }
                        }
                    }
                    std::sort(written_files->begin(), written_files->end());
                    *summary = "Unpacked " + std::to_string(tracks_written) +
                               " standalone .7ZLAF tracks (zero-reencode" +
                               (verify_crc ? ", IEEE CRC-32 verified)." : ").");
                },
                [&, summary, written_files]() {
                    ui->set_album_tools_busy(false);
                    ui->set_album_tools_progress(100.0f);
                    ui->set_album_tools_stages(make_encode_stage_model(EncodePipelineMode::AlbumUnpack, 5, true, false));
                    ui->set_album_tools_status(slint::SharedString(*summary));
                    album_tools_loadable_paths = *written_files;
                    ui->set_album_tools_can_load_queue(!album_tools_loadable_paths.empty());
                    ui->set_status_text(slint::SharedString(*summary));
                    diagnostics.log("album", *summary);
                }
            );
        }
    });

    ui->on_request_install_xdg([&](bool opt_in) {
        if (!opt_in) {
            ui->set_status_text(slint::SharedString("XDG install unchecked"));
            return;
        }
        const bool ok = model.complete_setup(true);
        ui->set_xdg_installed(model.xdg_installed());
        ui->set_status_text(slint::SharedString(model.status));
        if (!ok && model.show_linux_setup_controls()) {
            ui->set_status_text(slint::SharedString("XDG install failed — no verified executable"));
        }
    });
    ui->on_first_run_completed([&](bool save_and_launch) {
        model.complete_setup(save_and_launch && ui->get_xdg_opt_in());
        ui->set_xdg_installed(model.xdg_installed());
        ui->set_status_text(slint::SharedString(model.status));
    });

    if (model.store.get_bool("playback/shuffle", false) && !player.shuffle_enabled()) {
        player.toggle_shuffle();
    }
    {
        const auto saved_loop = model.store.get_string("playback/loop_mode", "off");
        for (int i = 0; i < 3 && player.loop_mode() != saved_loop; ++i) {
            player.cycle_loop_mode();
        }
        ui->set_shuffle_enabled(player.shuffle_enabled());
        ui->set_loop_mode_label(
            slint::SharedString(zlaf::slint_bridge::loop_mode_label(player.loop_mode()))
        );
    }

    if (model.should_show_first_run()) {
        ui->set_first_run_visible(true);
        ui->set_show_linux_setup(model.show_linux_setup_controls());
    }

    bool optical_scan_started = false;
    int telemetry_tick = 0;
    uint64_t shown_diagnostics_revision = 0;
    slint::Timer disc_monitor_timer;
    if (!screenshot_mode) {
        disc_monitor_timer.start(slint::TimerMode::Repeated, std::chrono::milliseconds(2500), [&]() {
            if (!optical_scan_started) {
                return;
            }
            poll_optical_disc();
        });
    }
    bool freeze_v6_screenshot_pose = false;
    slint::Timer spectrum_timer;
    bool exit_cleanup_done = false;
    auto begin_app_exit = [&]() {
        if (exit_cleanup_done) {
            return;
        }
        exit_cleanup_done = true;
        disc_monitor_timer.stop();
        spectrum_timer.stop();
        blur_debounce_timer.stop();
        ui_alive->store(false);
        viz.set_visualizer_wanted(false);
        audio_poller.stop();
        player.stop();
    };
    spectrum_timer.start(slint::TimerMode::Repeated, std::chrono::milliseconds(16), [&]() {
        if (termination_requested()) {
            begin_app_exit();
            slint::quit_event_loop();
            return;
        }
        if (!optical_scan_started) {
            optical_scan_started = true;
            if (!screenshot_mode) {
                refresh_optical();
            }
        }
#ifdef _WIN32
        if (!win_platform_bridge.is_attached()) {
            if (void *hwnd = shell_owner_hwnd(*ui); hwnd != nullptr) {
                if (win_platform_bridge.attach(hwnd)) {
                    win_platform_bridge.on_track_loaded();
                }
            }
        }
#endif
        if (freeze_v6_screenshot_pose) {
            sync_open_mini(false, false, false);
            return;
        }
        if (player.poll_audible_track_changes() > 0) {
            if (player.current_index() >= 0) {
                ui->set_selected_track(player.current_index());
            }
            push_queue_to_ui(*ui, queue, player.current_index());
            now_playing_art.cache_key.clear();
            refresh_transport();
            win_platform_bridge.on_track_loaded();
            linux_mpris_bridge.on_track_loaded();
        }
        if (++telemetry_tick >= 6) {
            telemetry_tick = 0;
            player.poll_playback_tick();
            if (appearance_retry) {
                apply_appearance_now();
            }
            drain_encoder_log_to_ui(*ui, player, diagnostics, encode_pipe_state);
            if (ui->get_settings_visible() && ui->get_settings_category_index() == 6 &&
                shown_diagnostics_revision != diagnostics.revision()) {
                shown_diagnostics_revision = diagnostics.revision();
                ui->set_diagnostics_log_text(slint::SharedString(diagnostics.text(400)));
            }
        }
        const bool album_mode = ui->get_scrubber_album_mode();
        const bool viz_changed = viz.tick(album_mode);
        if (viz_changed) {
            push_spectrum_to_ui(*ui, viz);
        } else if (ui->get_current_page() == 0) {
            ui->set_audible_position_label(slint::SharedString(
                "Audible: " + format_mm_ss(viz.audible_position_seconds(album_mode))
            ));
        }
        push_transport_readout(*ui, player, ui->get_seek_dragging());
        if (ui->get_encode_busy() && !player.has_job("Encode")) {
            ui->set_encode_busy(false);
        }
        if (ui->get_meta_busy() && !player.has_job("Metadata")) {
            ui->set_meta_busy(false);
        }
        if (ui->get_cd_lookup_busy() && !player.has_job("CdLookup")) {
            ui->set_cd_lookup_busy(false);
        }
        if (ui->get_batch_lookup_busy() && !player.has_job("BatchLookup")) {
            ui->set_batch_lookup_busy(false);
        }
        sync_audio_output_busy();
        sync_open_mini(false, false, viz_changed);
    });

    ui->window().on_close_requested([&]() {
        begin_app_exit();
        if (mini_window) {
            /* DEF-10: the mini player used to be merely hidden at exit,
             * leaving its window handle alive while the loop wound down.
             * Destroy it outright so no second window can outlive (or be
             * mistaken for a duplicate of) the studio window. */
            (*mini_window)->hide();
            mini_window.reset();
        }
        ui->set_mini_player_active(false);
        slint::quit_event_loop();
        return slint::CloseRequestResponse::HideWindow;
    });
    ui->show();
#ifdef _WIN32
    apply_window_app_icon(ui->window().win32_hwnd());
#endif
    apply_appearance_now();
    // Optional positional CLI audio file(s) (honours autoload_sibling_folder_var).
    if (argc > 1 && argv != nullptr) {
        std::vector<std::string> cli_paths;
        for (int i = 1; i < argc; ++i) {
            if (argv[i] == nullptr || argv[i][0] == '\0' || argv[i][0] == '-') {
                continue;
            }
            std::error_code cli_ec;
            if (std::filesystem::exists(zlaf::studio::u8_to_path(argv[i]), cli_ec) && !cli_ec) {
                cli_paths.emplace_back(argv[i]);
            }
        }
        if (!cli_paths.empty()) {
            const int added = add_files_with_sibling_policy(queue, model.store, cli_paths);
            if (added > 0) {
                push_queue_to_ui(*ui, queue, player.current_index());
                player.queue_changed();
                diagnostics.log("queue", "CLI startup added " + std::to_string(added) + " track(s)");
            }
        }
    }
    // Optional first-paint navigation for screenshot / demos (WSLg cannot inject clicks).
    if (const char *shot = std::getenv("ZLAF_SCREENSHOT_PAGE")) {
        if (const char *theme_env = std::getenv("ZLAF_SCREENSHOT_THEME");
            theme_env != nullptr && theme_env[0] != '\0') {
            const std::string theme_id(theme_env);
            ui->invoke_apply_color_theme(slint::SharedString(theme_id));
            model.set_color_theme(theme_id);
            apply_appearance_now();
        }
        if (const char *scale_env = std::getenv("ZLAF_SCREENSHOT_SCALE");
            scale_env != nullptr && scale_env[0] != '\0') {
            const int pct = std::atoi(scale_env);
            if (pct >= 0 && pct <= 300) {
                ui->invoke_apply_ui_scale_percent(pct);
            }
        }
        if (const char *dev_v7_env = std::getenv("ZLAF_SCREENSHOT_DEV_V7");
            dev_v7_env != nullptr && dev_v7_env[0] != '\0') {
            const std::string mode_v7(dev_v7_env);
            if (mode_v7 != "0" && !zlaf::studio::ascii_iequals(mode_v7, "false")) {
                model.store.set_developer_enabled(true);
                model.store.set_v7_encoders_enabled(true);
                if (zlaf::studio::ascii_iequals(mode_v7, "selected") ||
                    zlaf::studio::ascii_iequals(mode_v7, "v7") ||
                    mode_v7 == ZLAF_BACKEND_V7_CHUNKED) {
                    write_encoder_backend(model.store, ZLAF_BACKEND_V7_CHUNKED);
                }
                sync_developer_ui_from_store(*ui, model.store);
            }
        }
        if (const char *track_env = std::getenv("ZLAF_SCREENSHOT_TRACK");
            track_env != nullptr && track_env[0] != '\0') {
            std::vector<std::string> tracks;
            std::string raw(track_env);
            size_t pos = 0;
            while (pos < raw.size()) {
                const size_t sep = raw.find(';', pos);
                const std::string one = zlaf::studio::trim_ascii(
                    raw.substr(pos, sep == std::string::npos ? std::string::npos : sep - pos)
                );
                if (!one.empty()) {
                    tracks.push_back(one);
                }
                if (sep == std::string::npos) break;
                pos = sep + 1;
            }
            if (!tracks.empty() && queue.add_files(tracks) > 0) {
                push_queue_to_ui(*ui, queue);
                player.queue_changed();
                player.set_volume_percent(0);
                ui->set_volume_percent(0.0f);
                ui->set_selected_track(0);
                player.play_index(0);
                if (const char *adv = std::getenv("ZLAF_SCREENSHOT_ADVANCE_NEXT");
                    adv != nullptr && std::strcmp(adv, "1") == 0 && queue.items.size() >= 2) {
                    slint::Timer::single_shot(std::chrono::milliseconds(650), [&]() {
                        ui->set_selected_track(1);
                        player.play_index(1);
                    });
                }
            }
        }
        if (const char *sim_cd = std::getenv("ZLAF_SCREENSHOT_SIMULATE_CD");
            sim_cd != nullptr && std::strcmp(sim_cd, "1") == 0) {
            static constexpr std::array<std::pair<const char *, double>, 11> kDemoCdTracks = {{
                {"Overture in Cobalt Glass", 235.0},
                {"Signal Over the Horizon", 256.0},
                {"Run Through the Prism", 211.0},
                {"Nocturne for Two Channels", 206.0},
                {"Why the Light Stays", 221.0},
                {"Parallel Threads", 198.0},
                {"Aero Drift", 244.0},
                {"Subframe Zero", 189.0},
                {"Crystal Sector", 263.0},
                {"Midnight Verification", 214.0},
                {"Final Lead-Out", 278.0},
            }};
            zlaf::studio::CdDiscToc demo_toc;
#ifdef _WIN32
            demo_toc.device = "D:";
#else
            demo_toc.device = "/dev/sr0";
#endif
            demo_toc.musicbrainz_disc_id = "demo11trkDiscID";
            int32_t lba = 0;
            for (size_t i = 0; i < kDemoCdTracks.size(); ++i) {
                zlaf::studio::CdTrackEntry tr;
                tr.track_number = static_cast<int>(i + 1);
                tr.start_lba = lba;
                tr.duration_sec = kDemoCdTracks[i].second;
                tr.sectors = static_cast<int32_t>(tr.duration_sec * 75.0);
                tr.title = kDemoCdTracks[i].first;
                lba += tr.sectors;
                demo_toc.tracks.push_back(std::move(tr));
            }
            demo_toc.audio_leadout_lba = lba;
            ui->set_optical_drives(string_model({demo_toc.device}));
            ui->set_optical_drive_label(slint::SharedString(demo_toc.device));
            loaded_toc = demo_toc;
            zlaf::slint_bridge::publish_cd_rip_disc(*ui, demo_toc);
            ui->set_cd_artist(slint::SharedString("7ZLAF Studio Ensemble"));
            ui->set_cd_album(slint::SharedString("Lossless Horizons"));
            ui->set_cd_year(slint::SharedString("2026"));
            ui->set_cd_rip_meta_status(slint::SharedString(
                "Found 7ZLAF Studio Ensemble - Lossless Horizons (2026) via MusicBrainz DiscID; "
                "11 track titles; cover art staged (94 KB)."
            ));
            ui->set_cd_playback_status(slint::SharedString(
                "Loaded 11 CD tracks from " + demo_toc.device + "."
            ));
        }
        const std::string page(shot);
        auto open_settings_tab = [&](int category_idx) {
            ui->invoke_open_settings();
            ui->set_settings_category_index(category_idx);
            published_toggle_category = category_idx;
            publish_settings_toggles(*ui, model.store);
            ui->invoke_settings_changed();
        };
        if (page == "settings" || page == "settings-appearance") {
            open_settings_tab(0);
        } else if (page == "settings-playback" || page == "playback") {
            open_settings_tab(1);
            if (const char *ver = std::getenv("ZLAF_SCREENSHOT_VERIFY"); ver != nullptr && std::strcmp(ver, "1") == 0) {
                slint::Timer::single_shot(std::chrono::milliseconds(450), [&ui]() {
                    ui->invoke_request_verify_bitperfect();
                });
            }
        } else if (page == "settings-cd" || page == "settings-cd-ripper") {
            open_settings_tab(2);
        } else if (page == "settings-conversion") {
            open_settings_tab(3);
        } else if (page == "settings-batch" || page == "settings-batch-converter") {
            open_settings_tab(4);
        } else if (page == "settings-metadata") {
            open_settings_tab(5);
        } else if (page == "diagnostics" || page == "settings-diagnostics") {
            open_settings_tab(6);
        } else if (page == "settings-system" || page == "settings-system-info") {
            open_settings_tab(7);
            slint::Timer::single_shot(std::chrono::milliseconds(350), [&ui]() {
                ui->invoke_request_refresh_system_info();
            });
        } else if (page == "about") {
            ui->invoke_open_settings();
            ui->invoke_open_about();
        } else if (page == "changelog") {
            ui->invoke_open_settings();
            ui->invoke_open_about();
            ui->invoke_open_changelog();
        } else if (page == "mini") {
            ui->invoke_request_mini_player();
            if (const char *rev = std::getenv("ZLAF_SCREENSHOT_MINI_REVEAL");
                rev != nullptr && std::strcmp(rev, "1") == 0 && mini_window) {
                (*mini_window)->set_touch_reveal_active(true);
            }
        } else if (page == "full") {
            ui->invoke_request_full_screen();
        } else if (page == "player" || page == "0") {
            ui->invoke_go_to_page(0);
        } else if (page == "queue" || page == "1") {
            ui->invoke_go_to_page(1);
        } else if (page == "cd" || page == "2") {
            ui->invoke_go_to_page(2);
            if (const char *sc = std::getenv("ZLAF_SCREENSHOT_CD_SCROLL"); sc != nullptr && sc[0] != '\0') {
                const float scroll_px = static_cast<float>(std::atof(sc));
                slint::Timer::single_shot(std::chrono::milliseconds(300), [&ui, scroll_px]() {
                    ui->set_cd_rip_scroll_y(scroll_px);
                });
            }
        } else if (page == "single" || page == "3") {
            ui->invoke_go_to_page(3);
        } else if (page == "batch" || page == "4") {
            ui->invoke_go_to_page(4);
        } else if (page == "metadata" || page == "5") {
            ui->invoke_go_to_page(5);
        } else if (page == "album-player" || page == "album-queue" || page == "album-meta" || page == "album-tools") {
            DemoV6AlbumFixture demo_fx;
            bool have_fx = false;
            if (queue.items.empty() || page == "album-queue" || page == "album-meta" || page == "album-tools") {
                screenshot_demo_dir.emplace();
                std::string fx_err;
                have_fx = build_demo_v6_album_fixture(screenshot_demo_dir->path, demo_fx, true, fx_err);
            }
            if (page == "album-player") {
                ui->invoke_go_to_page(0);
                if (queue.items.empty() && have_fx) {
                    queue.add_files({zlaf::studio::path_to_u8(demo_fx.album_path)});
                }
                player.queue_changed();
                player.set_volume_percent(0);
                ui->set_volume_percent(0.0f);
                const int target_idx = queue.items.size() >= 3 ? 2 : 0;
                ui->set_selected_track(target_idx);
                ui->set_scrubber_album_mode(true);
                ui->set_scrubber_preview_hover_marker(3);
                if (!queue.items.empty()) {
                    player.play_index(target_idx);
                }
                push_queue_to_ui(*ui, queue, target_idx);
                refresh_transport();
                slint::Timer::single_shot(std::chrono::milliseconds(650), [&]() {
                    ui->set_scrubber_album_mode(true);
                    ui->set_scrubber_preview_hover_marker(3);
                    if (player.is_playing_album_container()) {
                        player.seek_album_normalized(0.42f);
                    }
                    push_album_scrubber_state(*ui, player);
                    refresh_transport();
                    // Ensure vivid spectrum bars even on headless / silent CI runners without an active audio sink
                    if (viz.spectrum_bands()[3] == 0 && viz.spectrum_bands()[6] == 0) {
                        std::vector<int> demo_bands = {34, 52, 68, 81, 74, 63, 86, 79, 64, 58, 71, 55, 44, 33, 24};
                        ui->set_spectrum_bands(std::make_shared<slint::VectorModel<int>>(std::move(demo_bands)));
                        ui->set_waveform_rms_l(0.64f);
                        ui->set_waveform_rms_r(0.61f);
                        ui->set_audible_position_label(slint::SharedString("Audible: 0:11"));
                    }
                    if (!ui->get_is_album_container() && !queue.items.empty() && queue.items[static_cast<size_t>(target_idx)].album_container) {
                        const auto &hc = queue.items[static_cast<size_t>(target_idx)].album_container;
                        const auto markers = zlaf::studio::build_album_markers(hc);
                        const double tot_dur = zlaf::studio::compute_container_duration_seconds(*hc);
                        const double eff_tot_dur = tot_dur > 0.0 ? tot_dur : 27.0;
                        std::vector<zlaf::slint_ui::AlbumScrubberMarker> uim;
                        for (const auto &m : markers) {
                            zlaf::slint_ui::AlbumScrubberMarker row{};
                            row.track_vec_index = static_cast<int>(m.track_vec_index);
                            row.track_number = static_cast<int>(m.track_number);
                            row.title = slint::SharedString(m.title);
                            row.start_norm = static_cast<float>(m.start_norm);
                            row.end_norm = static_cast<float>(m.end_norm);
                            const std::string tl = format_mm_ss_padded(eff_tot_dur * m.start_norm);
                            row.start_time_label = slint::SharedString(tl);
                            row.tooltip_label = slint::SharedString(
                                std::to_string(m.track_number) + ". " + m.title + " (" + tl + ")"
                            );
                            row.active = (m.track_vec_index == 2);
                            uim.push_back(std::move(row));
                        }
                        ui->set_is_album_container(true);
                        ui->set_scrubber_active_track_number(3);
                        ui->set_scrubber_total_tracks(static_cast<int>(uim.size()));
                        ui->set_scrubber_track_summary(slint::SharedString(
                            "Prism Contiguity  \u00b7  Lossless Horizons (v6 Gapless Edition)"
                        ));
                        ui->set_scrubber_markers(
                            std::make_shared<slint::VectorModel<zlaf::slint_ui::AlbumScrubberMarker>>(std::move(uim))
                        );
                        ui->set_seek_position(420.0f);
                        ui->set_transport_time_label(slint::SharedString("0:11 / 0:27"));
                        ui->set_transport_playing(true);
                        slint::Image cov;
                        if (decode_cover_image(demo_fx.custom_track_png, cov)) {
                            ui->set_now_playing_artwork(cov);
                            ui->set_now_playing_has_artwork(true);
                            ui->set_now_playing_has_track_art(true);
                        }
                        ui->set_now_playing_title(slint::SharedString("Prism Contiguity"));
                        ui->set_now_playing_detail(slint::SharedString(
                            "7ZLAF Studio Ensemble feat. Aurora — Lossless Horizons (v6 Gapless Edition)"
                        ));
                        auto demo_meta = zlaf::studio::build_container_track_metadata(*hc, 2, false);
                        zlaf::studio::finalize_track_derived_metrics(demo_meta);
                        ui->set_now_playing_codec(slint::SharedString(
                            zlaf::studio::format_track_codec_line(demo_meta, true)
                        ));
                        ui->set_now_playing_metrics(slint::SharedString(
                            zlaf::studio::format_track_size_metrics(demo_meta)
                        ));
                    }
                });
            } else if (page == "album-queue" && have_fx) {
                ui->invoke_go_to_page(1);
                queue.clear();
                queue.add_files({
                    zlaf::studio::path_to_u8(demo_fx.single_path),
                    zlaf::studio::path_to_u8(demo_fx.album_path),
                });
                for (int missing_tr = 1; missing_tr <= 2; ++missing_tr) {
                    zlaf::studio::QueueItem miss{};
                    miss.is_album_track = true;
                    miss.unresolved = true;
                    miss.unresolved_reason = zlaf::studio::UnresolvedReason::FileMissing;
                    miss.file_path = "D:/Moved_Archive/Night_Sessions_Album.7zlaf";
                    miss.track_number = missing_tr;
                    miss.album_track_vec_index = static_cast<uint32_t>(missing_tr - 1);
                    miss.title = (missing_tr == 1)
                        ? "Midnight Tape Calibration (Moved Container)"
                        : "Subframe Drift Study (Moved Container)";
                    miss.artist = "Archive Quartet";
                    miss.album = "Night Sessions (v6 Album)";
                    miss.duration_sec = (missing_tr == 1) ? 214.0 : 189.0;
                    queue.items.push_back(std::move(miss));
                }
                player.queue_changed();
                player.set_volume_percent(0);
                ui->set_volume_percent(0.0f);
                ui->set_selected_track(7);
                ui->set_scrubber_album_mode(true);
                player.play_index(3);
                push_queue_to_ui(*ui, queue, 3);
                refresh_transport();
                slint::Timer::single_shot(std::chrono::milliseconds(550), [&]() {
                    push_queue_to_ui(*ui, queue, 3);
                    ui->set_status_text(slint::SharedString(
                        "Mixed queue: Single + 6 gapless Album #01..#06 virtual tracks + 2 moved File Missing rows ready to Relink."
                    ));
                });
            } else if (page == "album-meta" && have_fx) {
                ui->invoke_go_to_page(5);
                const std::string album_u8 = zlaf::studio::path_to_u8(demo_fx.album_path);
                queue.clear();
                queue.add_files({album_u8});
                player.queue_changed();
                player.set_volume_percent(0);
                ui->set_volume_percent(0.0f);
                ui->set_scrubber_album_mode(true);
                player.play_index(2);
                apply_loaded_tags(album_u8, false);
                open_album_meta_for_path(album_u8);
            } else if (page == "album-tools" && have_fx) {
                ui->invoke_go_to_page(4);
                ui->set_album_tools_mode(0);
                ui->set_album_tools_pack_input(slint::SharedString(zlaf::studio::path_to_u8(demo_fx.unpacked_dir)));
                ui->set_album_tools_pack_output(slint::SharedString(""));
                ui->set_album_tools_pack_title(slint::SharedString(""));
                ui->set_album_tools_pack_artist(slint::SharedString(""));
                ui->set_album_tools_pack_year(slint::SharedString(""));
                ui->set_album_tools_pack_genre(slint::SharedString(""));
                run_album_tools_inspect(true);
                ui->set_album_tools_can_load_queue(true);
                ui->set_album_tools_progress(100.0f);
                ui->set_album_tools_status(slint::SharedString(
                    "Pre-flight complete: 6 compatible 7ZLAF v6 tracks ready for zero-reencode chunk concatenation."
                ));
                ui->set_album_tools_visible(true);
            }
        } else if (page.starts_with("v6-")) {
            const bool is_album_focus =
                (page == "v6-album-mode" || page == "v6-album-queue" || page == "v6-page-queue" ||
                 page == "v6-album-meta" || page == "v6-fullscreen-album");
            const bool want_track3 = is_album_focus || (page == "v6-mini");
            const bool want_hover_tip = (page == "v6-album-mode" || page == "v6-fullscreen-album");
            const bool has_shot_out = []() {
                const char *o = std::getenv("ZLAF_SCREENSHOT_OUT");
                return o != nullptr && o[0] != '\0';
            }();
            const char *lib_mode_env = std::getenv("ZLAF_SCREENSHOT_LIBRARY_MODE");
            const std::string lib_mode = (lib_mode_env != nullptr && lib_mode_env[0] != '\0')
                                             ? std::string(lib_mode_env)
                                             : std::string(is_album_focus ? "album-mode" : "sunset");

            // Route V6 screenshot / UI-test sessions to the headless null sink so 4-worker parallel
            // captures and soundcard-free CI runners decode real .7ZLAF v6 containers deterministically.
            audio_poller.stop();
            player.set_output_routing("__null__", "Headless Null Sink", false);

            screenshot_demo_dir.emplace();
            zlaf::slint_v6::V6MultiAlbumFixture fx;
            std::string fx_err;
            const bool have_fx = zlaf::slint_v6::build_v6_screenshot_library_fixture(
                screenshot_demo_dir->path, lib_mode, fx, fx_err
            );

            if (page == "v6-album-queue" || page == "v6-page-queue") {
                ui->invoke_go_to_page(1);
            } else if (page == "v6-page-cd-ripper") {
                ui->invoke_go_to_page(2);
            } else if (page == "v6-page-single") {
                ui->invoke_go_to_page(3);
            } else if (page == "v6-page-batch") {
                ui->invoke_go_to_page(4);
            } else if (page == "v6-album-meta" || page == "v6-page-metadata" || page == "v6-manual-search") {
                ui->invoke_go_to_page(5);
            } else {
                ui->invoke_go_to_page(0);
            }

            int target_idx = 0;
            if (have_fx && !fx.track_paths.empty()) {
                std::vector<std::string> track_strs;
                track_strs.reserve(fx.track_paths.size());
                for (const auto &p : fx.track_paths) {
                    track_strs.push_back(zlaf::studio::path_to_u8(p));
                }
                queue.clear();
                queue.add_files(track_strs);
                player.queue_changed();
                player.set_volume_percent(has_shot_out ? 70 : 0);
                ui->set_volume_percent(has_shot_out ? 70.0f : 0.0f);
                if (want_track3 && queue.items.size() >= 3 && queue.items[2].is_album_track) {
                    target_idx = 2;
                }
                if (page == "v6-mini") {
                    if (!player.shuffle_enabled()) {
                        player.toggle_shuffle();
                    }
                    for (int guard = 0; guard < 4 && player.loop_mode() != "one"; ++guard) {
                        player.cycle_loop_mode();
                    }
                    ui->set_shuffle_enabled(true);
                    ui->set_loop_mode_label(slint::SharedString("Loop: One"));
                }
                ui->set_scrubber_album_mode(true);
                ui->set_scrubber_preview_hover_marker(want_hover_tip ? 3 : -1);
                ui->set_selected_track(target_idx);
                ui->set_selected_album_tile(0);
                player.play_index(target_idx);
                now_playing_art.cache_key.clear();
                push_queue_to_ui(*ui, queue, target_idx);
                refresh_transport();
            } else if (!fx_err.empty()) {
                ui->set_status_text(slint::SharedString("V6 fixture failed: " + fx_err));
            }

            if (page == "v6-organise-menu") {
                ui->set_library_organise_open(true);
            } else if (page == "v6-page-cd-ripper") {
                static constexpr std::array<std::pair<const char *, double>, 11> kV6DemoCdTracks = {{
                    {"Overture in Cobalt Glass", 235.0},
                    {"Signal Over the Horizon", 256.0},
                    {"Prism Contiguity", 211.0},
                    {"Nocturne for Gapless Streams", 206.0},
                    {"Why the Light Stays", 221.0},
                    {"Parallel Threads", 198.0},
                    {"Aero Drift", 244.0},
                    {"Subframe Zero", 189.0},
                    {"Crystal Sector", 263.0},
                    {"Midnight Verification", 214.0},
                    {"Final Lead-Out", 278.0},
                }};
                zlaf::studio::CdDiscToc demo_toc;
#ifdef _WIN32
                demo_toc.device = "D:";
#else
                demo_toc.device = "/dev/sr0";
#endif
                demo_toc.musicbrainz_disc_id = "demo11trkDiscID";
                int32_t lba = 0;
                for (size_t i = 0; i < kV6DemoCdTracks.size(); ++i) {
                    zlaf::studio::CdTrackEntry tr;
                    tr.track_number = static_cast<int>(i + 1);
                    tr.start_lba = lba;
                    tr.duration_sec = kV6DemoCdTracks[i].second;
                    tr.sectors = static_cast<int32_t>(tr.duration_sec * 75.0);
                    tr.title = kV6DemoCdTracks[i].first;
                    lba += tr.sectors;
                    demo_toc.tracks.push_back(std::move(tr));
                }
                demo_toc.audio_leadout_lba = lba;
                ui->set_optical_drives(string_model({demo_toc.device}));
                ui->set_optical_drive_label(slint::SharedString(demo_toc.device));
                loaded_toc = demo_toc;
                zlaf::slint_bridge::publish_cd_rip_disc(*ui, demo_toc);
                ui->set_cd_artist(slint::SharedString("7ZLAF Studio Ensemble"));
                ui->set_cd_album(slint::SharedString("Lossless Horizons"));
                ui->set_cd_year(slint::SharedString("2026"));
                ui->set_cd_output_format_index(1);
                ui->set_cd_single_file_album(true);
                ui->set_cd_output_folder(slint::SharedString(
                    zlaf::studio::path_to_u8(screenshot_demo_dir->path / "CD_Rips" / "Lossless_Horizons")
                ));
                ui->set_cd_rip_meta_status(slint::SharedString(
                    "Found 7ZLAF Studio Ensemble — Lossless Horizons (2026) via MusicBrainz DiscID; "
                    "11 track titles; front cover staged (94 KB)."
                ));
                ui->set_cd_playback_status(slint::SharedString(
                    "Loaded 11 Red Book audio tracks from " + demo_toc.device + " (AccurateRip / CTDB ready)."
                ));
                ui->set_cd_rip_progress(100.0f);
                ui->set_cd_rip_progress_label(slint::SharedString(
                    "Ready — 11 Red Book audio tracks verified (41:55 total)"
                ));
                ui->set_cd_rip_log(slint::SharedString(
                    "[CD] Drive " + demo_toc.device + " — 11 audio tracks, Lead-out LBA 188,625 (41:55)\n"
                    "[META] MusicBrainz DiscID demo11trkDiscID matched Lossless Horizons (2026)\n"
                    "[ART] Front cover staged (1000x1000 PNG, 94 KB) — ready to rip to gapless .7ZLAF v6."
                ));
            } else if (page == "v6-page-single") {
                ui->set_single_source_path(slint::SharedString(
                    "F:/Masters/24-96/03 - Prism Contiguity (Studio Master).wav"
                ));
                ui->set_single_output_path(slint::SharedString(
                    "F:/Library/7ZLAF/Lossless Horizons/03 - Prism Contiguity.7ZLAF"
                ));
                ui->set_single_title(slint::SharedString("Prism Contiguity"));
                ui->set_single_artist(slint::SharedString("7ZLAF Studio Ensemble feat. Aurora"));
                ui->set_single_album(slint::SharedString("Lossless Horizons (v6 Studio Master)"));
                ui->set_single_year(slint::SharedString("2026"));
                ui->set_single_artwork_path(slint::SharedString(
                    "F:/Masters/24-96/cover_front_1400.png"
                ));
                ui->set_encode_stages(make_encode_stage_model(EncodePipelineMode::PerFile, 5, true, false));
                ui->set_encode_progress(100.0f);
                ui->set_encode_progress_label(slint::SharedString(
                    "Verified SHA-256 bit-exact — 48.2% of source PCM (2.07x lossless ratio)"
                ));
                ui->set_encode_stage_metrics(slint::SharedString(
                    "96.0 kHz / 24-bit / Stereo  \u00b7  V6 Standard (8 threads)  \u00b7  38.4 MB \u2192 18.5 MB  \u00b7  312x realtime"
                ));
                ui->set_encode_log(slint::SharedString(
                    "[PROBE] 03 - Prism Contiguity (Studio Master).wav — 96,000 Hz / 24-bit / 2 ch (03:31)\n"
                    "[LPC+LMS] Adaptive order-16 LPC + cascaded LMS predictor converged across 8 worker threads\n"
                    "[RICE+LZMA2] Partitioned Rice residuals + LZMA2 dictionary stream: 18,512,640 bytes (48.2%)\n"
                    "[TAGS+ART] Embedded UTF-8 Vorbis/7ZLAF manifest + 1400x1400 PNG front cover\n"
                    "[VERIFY] Decoded stream SHA-256 matches source PCM digest 100% bit-exact."
                ));
            } else if (page == "v6-page-batch") {
                ui->set_batch_input_folder(slint::SharedString(
                    "F:/Masters/2026_Studio_Sessions/Lossless_Horizons_WAV"
                ));
                ui->set_batch_output_folder(slint::SharedString(
                    "F:/Library/7ZLAF_Archive/Lossless_Horizons"
                ));
                ui->set_batch_include_subfolders(true);
                ui->set_batch_pack_single_album(true);
                ui->set_batch_override_tags_enabled(true);
                ui->set_batch_artist(slint::SharedString("7ZLAF Studio Ensemble"));
                ui->set_batch_album(slint::SharedString("Lossless Horizons (v6 Gapless Edition)"));
                ui->set_batch_year(slint::SharedString("2026"));
                ui->set_batch_artwork_path(slint::SharedString(
                    "F:/Masters/2026_Studio_Sessions/Lossless_Horizons_WAV/cover.png"
                ));
                ui->set_batch_lookup_status(slint::SharedString(
                    "Matched \"7ZLAF Studio Ensemble — Lossless Horizons\" via MusicBrainz: "
                    "artist, album, year, and front cover verified."
                ));
                ui->set_encode_stages(make_encode_stage_model(EncodePipelineMode::AlbumPack, 5, true, false));
                ui->set_encode_progress(100.0f);
                ui->set_encode_progress_label(slint::SharedString(
                    "Packed 6 gapless tracks into Lossless_Horizons_Album.7ZLAF (ReplayGain 2.0 -7.42 dB, CRC-32 verified)"
                ));
                ui->set_encode_stage_metrics(slint::SharedString(
                    "6 gapless tracks  \u00b7  44.1 kHz / 16-bit / Stereo  \u00b7  ZCK v6 container  \u00b7  51.4% of WAV"
                ));
                ui->set_encode_log(slint::SharedString(
                    "[SCAN] Discovered 6 contiguous stereo WAV masters (44.1 kHz / 16-bit) + embedded CUE markers\n"
                    "[R128] ITU-R BS.1770-4 loudness: Album -7.42 dB (Peak 0.962) across Tracks 01..06\n"
                    "[ZCK v6] Encoded 6 virtual track seek tables + deduplicated front cover + Track 03 override art\n"
                    "[VERIFY] All 6 virtual track CRC-32 & sample boundaries verified gapless."
                ));
            } else if (page == "v6-page-metadata" && have_fx && !fx.primary_album_path.empty()) {
                const std::string album_u8 = zlaf::studio::path_to_u8(fx.primary_album_path);
                apply_loaded_tags(album_u8, false);
                ui->set_meta_output_path(slint::SharedString(
                    zlaf::studio::path_to_u8(screenshot_demo_dir->path / "Lossless_Horizons_Retagged.7ZLAF")
                ));
                ui->set_meta_status(slint::SharedString(
                    "Loaded 6-track 7ZLAF v6 Album container — edit tags below or open Album Metadata Editor for live in-place hot-swap."
                ));
            } else if (page == "v6-manual-search") {
                if (have_fx && !fx.primary_album_path.empty()) {
                    apply_loaded_tags(zlaf::studio::path_to_u8(fx.primary_album_path), false);
                }
                online_search->candidates.clear();
                auto add_demo_cand = [&](const char *src, const char *artist, const char *album,
                                         const char *year, const char *genre, int tracks_cnt) {
                    zlaf::studio::OnlineMetadataCandidate c{};
                    c.source = src;
                    c.artist = artist;
                    c.album = album;
                    c.year = year;
                    c.genre = genre;
                    c.tracks.resize(static_cast<size_t>(tracks_cnt));
                    online_search->candidates.push_back(std::move(c));
                };
                add_demo_cand("MusicBrainz", "7ZLAF Studio Ensemble",
                              "Lossless Horizons (v6 Gapless Edition)", "2026", "Electronic, Ambient", 6);
                add_demo_cand("MusicBrainz", "7ZLAF Studio Ensemble",
                              "Lossless Horizons (Deluxe Studio Master)", "2026", "Modern Classical, Electronic", 11);
                add_demo_cand("iTunes", "7ZLAF Studio Ensemble feat. Aurora",
                              "Prism Contiguity — Single", "2026", "Electronic", 1);
                add_demo_cand("MusicBrainz", "Cobalt Chamber Collective",
                              "Horizons in Cobalt Glass", "2025", "Ambient, Chamber", 8);

                std::vector<std::string> rows;
                std::vector<std::string> links;
                for (const auto &c : online_search->candidates) {
                    rows.push_back(zlaf::slint_bridge::format_online_candidate_label(c));
                    links.emplace_back("");
                }
                ui->set_manual_search_origin(5);
                ui->set_manual_search_provider_index(0);
                ui->set_manual_search_query(slint::SharedString("7ZLAF Studio Ensemble — Lossless Horizons"));
                ui->set_manual_search_results(string_model(rows));
                ui->set_manual_search_links(string_model(links));
                ui->set_manual_search_first_discogs_link(slint::SharedString(""));
                ui->set_manual_search_selected(0);
                ui->set_manual_search_busy(false);
                ui->set_manual_search_status(slint::SharedString(
                    "Found 4 MusicBrainz + iTunes results. Select one and click Apply selected."
                ));
                ui->set_manual_search_visible(true);
            } else if (page == "v6-settings-appearance") {
                open_settings_tab(0);
            } else if (page == "v6-settings-playback") {
                open_settings_tab(1);
            } else if (page == "v6-settings-cd-ripper") {
                open_settings_tab(2);
            } else if (page == "v6-settings-conversion") {
                open_settings_tab(3);
            } else if (page == "v6-settings-batch") {
                open_settings_tab(4);
            } else if (page == "v6-settings-metadata") {
                open_settings_tab(5);
            } else if (page == "v6-settings-diagnostics") {
                diagnostics.log("audio", "Endpoint routed: WASAPI Shared / ReplayGain 2.0 Album mode (+4x True-Peak limiter)");
                diagnostics.log("queue", "Hydrated 4 library albums (Lossless_Horizons_Album.7zlaf + 3 companion releases)");
                diagnostics.log("encoder", "Encoder backend ready: V6 - Standard (8 Threads mode)");
                diagnostics.log("metadata", "Tier-1 tail manifest verified: 6 virtual tracks, 2 deduplicated cover blobs");
                diagnostics.log("appearance", "V6 dynamic album-art tint + soft-focus workspace backdrop active");
                open_settings_tab(6);
                ui->set_diagnostics_log_text(slint::SharedString(diagnostics.text(400)));
                ui->set_diagnostics_status(slint::SharedString(
                    "Session diagnostics buffer active — ready to export UTF-8 .log report."
                ));
            } else if (page == "v6-settings-system-info") {
                open_settings_tab(7);
                ui->set_system_info_text(slint::SharedString(
                    build_system_info_report(last_glass_status, model.settings_path)
                ));
                ui->set_system_info_status(slint::SharedString(
                    "Detection finished. Local CPU, memory, OS, display, and audio endpoint inventory verified."
                ));
            } else if (page == "v6-settings-developer") {
                model.store.set_developer_enabled(true);
                model.store.set_v7_encoders_enabled(true);
                sync_developer_ui_from_store(*ui, model.store);
                open_settings_tab(8);
                ui->set_settings_status_line(slint::SharedString(
                    "Developer options unlocked — V7 chunked container encoders enabled (opt-in per surface)."
                ));
            } else if (page == "v6-dialog-album-pack") {
                DemoV6AlbumFixture pack_fx;
                std::string pack_err;
                if (build_demo_v6_album_fixture(screenshot_demo_dir->path / "pack_demo", pack_fx, true, pack_err)) {
                    ui->set_album_tools_mode(0);
                    ui->set_album_tools_pack_input(slint::SharedString(zlaf::studio::path_to_u8(pack_fx.unpacked_dir)));
                    ui->set_album_tools_pack_output(slint::SharedString(""));
                    ui->set_album_tools_pack_title(slint::SharedString(""));
                    ui->set_album_tools_pack_artist(slint::SharedString(""));
                    ui->set_album_tools_pack_year(slint::SharedString(""));
                    ui->set_album_tools_pack_genre(slint::SharedString(""));
                    run_album_tools_inspect(true);
                    const bool mock_use_v7 =
                        ui->get_v7_encoders_enabled() &&
                        (effective_encoder_backend(model.store) == ZLAF_BACKEND_V7_CHUNKED);
                    ui->set_album_tools_stages(
                        make_encode_stage_model(
                            mock_use_v7 ? EncodePipelineMode::AlbumPack : EncodePipelineMode::AlbumMergeFast,
                            5, true, false
                        )
                    );
                    ui->set_album_tools_can_load_queue(true);
                    ui->set_album_tools_progress(100.0f);
                    ui->set_album_tools_status(slint::SharedString(
                        mock_use_v7
                            ? "Pre-flight complete: 6 tracks staged for 7ZLAF v7 chunked album encoding & packing."
                            : "Pre-flight complete: 6 compatible 7ZLAF v6 tracks ready for zero-reencode chunk concatenation."
                    ));
                }
                ui->set_album_tools_visible(true);
            } else if (page == "v6-dialog-album-unpack") {
                ui->set_album_tools_mode(1);
                if (have_fx && !fx.primary_album_path.empty()) {
                    ui->set_album_tools_unpack_input(
                        slint::SharedString(zlaf::studio::path_to_u8(fx.primary_album_path))
                    );
                    ui->set_album_tools_unpack_output(slint::SharedString(
                        zlaf::studio::path_to_u8(screenshot_demo_dir->path / "Lossless_Horizons_Unpacked")
                    ));
                    run_album_tools_inspect(true);
                    ui->set_album_tools_stages(
                        make_encode_stage_model(EncodePipelineMode::AlbumUnpack, 5, true, false)
                    );
                    ui->set_album_tools_can_load_queue(true);
                    ui->set_album_tools_progress(100.0f);
                    ui->set_album_tools_status(slint::SharedString(
                        "Verified 6 virtual 7ZLAF v6 tracks for zero-reencode split with ReplayGain 2.0 & per-track artwork."
                    ));
                }
                ui->set_album_tools_visible(true);
            } else if (page == "v6-album-meta" && have_fx && !fx.primary_album_path.empty()) {
                const std::string album_u8 = zlaf::studio::path_to_u8(fx.primary_album_path);
                apply_loaded_tags(album_u8, false);
                open_album_meta_for_path(album_u8);
            } else if (page == "v6-dialog-about") {
                ui->invoke_open_about();
            } else if (page == "v6-dialog-changelog") {
                ui->invoke_open_changelog();
            } else if (page == "v6-dialog-licenses") {
                ui->invoke_open_licenses();
            } else if (page == "v6-dialog-welcome") {
                ui->set_first_run_visible(true);
            } else if (page == "v6-fullscreen-album") {
                ui->set_overlay_visualizer_enabled(true);
                ui->set_full_screen_active(true);
                sync_viz_wanted();
            } else if (page == "v6-mini") {
                ui->invoke_request_mini_player();
                if (mini_window) {
                    (*mini_window)->set_touch_reveal_active(true);
                }
            }

            const bool is_no_artwork = (lib_mode == "no-artwork");
            auto settle_v6_pose = [&, target_idx, want_hover_tip, is_no_artwork, has_shot_out, page](bool final_pass) {
                if (!queue.items.empty()) {
                    if (player.has_loaded_track()) {
                        if (player.current_index() != target_idx &&
                            target_idx >= 0 &&
                            static_cast<size_t>(target_idx) < queue.items.size() &&
                            queue.items[static_cast<size_t>(target_idx)].album_container != nullptr) {
                            player.jump_to_album_track(
                                queue.items[static_cast<size_t>(target_idx)].album_track_vec_index
                            );
                        }
                        if (player.is_playing_album_container()) {
                            player.seek_album_normalized(target_idx == 2 ? 0.42f : 0.09f);
                        }
                        if (player.is_playing() && !player.is_paused()) {
                            player.toggle_play_pause();
                        }
                    }
                    ui->set_scrubber_album_mode(true);
                    ui->set_scrubber_preview_hover_marker(want_hover_tip ? 3 : -1);
                    push_queue_to_ui(*ui, queue, target_idx);
                    push_album_scrubber_state(*ui, player);
                    push_transport_readout(*ui, player, false);
                    now_playing_art.cache_key.clear();
                    push_now_playing(*ui, player, now_playing_art);
                    ui->set_selected_track(target_idx);
                    ui->set_selected_album_tile(0);
                }
                if (is_no_artwork) {
                    now_playing_art.art_rgba = {};
                    now_playing_art.backdrop_blur_px = -1;
                    now_playing_art.ensure_fallback();
                    now_playing_art.publish(*ui, now_playing_art.fallback);
                    ui->set_now_playing_has_track_art(false);
                    ui->set_now_playing_has_ambient(false);
                    ui->set_main_has_art_backdrop(false);
                    ui->invoke_sync_art_backdrop_visible();
                    now_playing_art.clear_tint(*ui);
                }
                if (page == "v6-organise-menu") {
                    ui->set_library_organise_open(true);
                } else if (page == "v6-dialog-welcome") {
                    ui->set_first_run_visible(true);
                }
                apply_visualizer_palette(
                    *ui,
                    mini_window ? &**mini_window : nullptr,
                    now_playing_art.tint,
                    ui->get_visualizer_art_colors()
                );
                if (final_pass && has_shot_out) {
                    freeze_v6_screenshot_pose = true;
                    std::vector<int> demo_bands = {34, 52, 68, 81, 74, 63, 86, 79, 64, 58, 71, 55, 44, 33, 24};
                    ui->set_spectrum_bands(std::make_shared<slint::VectorModel<int>>(std::move(demo_bands)));
                    ui->set_waveform_rms_l(0.64f);
                    ui->set_waveform_rms_r(0.61f);
                    ui->set_audible_position_label(slint::SharedString(
                        target_idx == 2 ? "Audible: 0:02" : "Audible: 0:00"
                    ));
                    ui->set_transport_playing(true);
                    ui->set_seek_position(target_idx == 2 ? 420.0f : 90.0f);
                    ui->set_volume_percent(70.0f);
                }
                if (page == "v6-mini" && mini_window) {
                    ui->set_shuffle_enabled(true);
                    ui->set_loop_mode_label(slint::SharedString("Loop: One"));
                    (*mini_window)->set_touch_reveal_active(true);
                    sync_open_mini(true, true, true);
                } else {
                    sync_open_mini(true, false, true);
                }
                apply_appearance_now();
            };

            slint::Timer::single_shot(std::chrono::milliseconds(220), [=]() mutable {
                settle_v6_pose(false);
            });
            slint::Timer::single_shot(std::chrono::milliseconds(650), [=]() mutable {
                settle_v6_pose(true);
                if (page == "v6-fullscreen-album") {
                    if (const char *sz = std::getenv("ZLAF_SCREENSHOT_SIZE"); sz != nullptr && sz[0] != '\0') {
                        unsigned int fw = 0, fh = 0;
                        if (std::sscanf(sz, "%ux%u", &fw, &fh) == 2 && fw >= 320 && fh >= 240) {
                            ui->window().set_fullscreen(false);
                            ui->window().set_size(slint::PhysicalSize({fw, fh}));
                        }
                    }
                }
            });
        } else if (page == "add-files") {
            ui->invoke_request_add_files();
        } else if (page == "add-folder") {
            ui->invoke_request_add_folder();
        }
        if (const char *tab_env = std::getenv("ZLAF_SCREENSHOT_SETTINGS_TAB");
            tab_env != nullptr && tab_env[0] != '\0') {
            const std::string tab_str(tab_env);
            int tab_idx = -1;
            if (tab_str == "appearance" || tab_str == "0") tab_idx = 0;
            else if (tab_str == "playback" || tab_str == "1") tab_idx = 1;
            else if (tab_str == "cd" || tab_str == "cd-ripper" || tab_str == "2") tab_idx = 2;
            else if (tab_str == "conversion" || tab_str == "3") tab_idx = 3;
            else if (tab_str == "batch" || tab_str == "4") tab_idx = 4;
            else if (tab_str == "metadata" || tab_str == "5") tab_idx = 5;
            else if (tab_str == "diagnostics" || tab_str == "6") tab_idx = 6;
            else if (tab_str == "system" || tab_str == "system-info" || tab_str == "7") tab_idx = 7;
            else if (tab_str == "developer" || tab_str == "8") tab_idx = 8;
            if (tab_idx >= 0) {
                if (tab_idx == 8) {
                    model.store.set_developer_enabled(true);
                    sync_developer_ui_from_store(*ui, model.store);
                }
                open_settings_tab(tab_idx);
            }
        }
        if (const char *at_mode_env = std::getenv("ZLAF_SCREENSHOT_ALBUM_TOOLS_MODE");
            at_mode_env != nullptr && at_mode_env[0] != '\0') {
            const std::string mode_str(at_mode_env);
            int target_mode = -1;
            if (mode_str == "0" || zlaf::studio::ascii_iequals(mode_str, "pack")) target_mode = 0;
            else if (mode_str == "1" || zlaf::studio::ascii_iequals(mode_str, "unpack")) target_mode = 1;
            if (target_mode >= 0) {
                ui->set_album_tools_mode(target_mode);
                run_album_tools_inspect(true);
                ui->set_album_tools_visible(true);
            }
        }
        const char *shot_size_env = []() -> const char * {
            if (const char *ws = std::getenv("ZLAF_SCREENSHOT_WINDOW_SIZE"); ws != nullptr && ws[0] != '\0') {
                return ws;
            }
            return std::getenv("ZLAF_SCREENSHOT_SIZE");
        }();
        const bool want_maximize = []() {
            const char *m = std::getenv("ZLAF_SCREENSHOT_MAXIMIZE");
            return m != nullptr && std::strcmp(m, "1") == 0;
        }();
        if (page == "mini" || page == "v6-mini") {
            if (shot_size_env != nullptr && shot_size_env[0] != '\0' && mini_window) {
                unsigned int mw = 0;
                unsigned int mh = 0;
                if (std::sscanf(shot_size_env, "%ux%u", &mw, &mh) == 2 && mw >= 280 && mh >= 280) {
                    (*mini_window)->window().set_size(slint::PhysicalSize({mw, mh}));
                    slint::Timer::single_shot(std::chrono::milliseconds(120), [&mini_window, &apply_appearance_now, mw, mh]() {
                        if (mini_window) {
                            (*mini_window)->window().set_size(slint::PhysicalSize({mw, mh}));
                        }
                        apply_appearance_now();
                    });
                }
            }
        } else if (page != "full") {
            if (shot_size_env != nullptr && shot_size_env[0] != '\0') {
                unsigned int w = 0;
                unsigned int h = 0;
                if (std::sscanf(shot_size_env, "%ux%u", &w, &h) == 2 && w >= 320 && h >= 240) {
                    if (page == "v6-fullscreen-album") {
                        ui->window().set_fullscreen(false);
                    }
                    ui->window().set_size(slint::PhysicalSize({w, h}));
                    if (want_maximize) {
                        ui->window().set_maximized(true);
                    }
                    slint::Timer::single_shot(std::chrono::milliseconds(120), [&ui, &apply_appearance_now, page, w, h, want_maximize]() {
                        if (page == "v6-fullscreen-album") {
                            ui->window().set_fullscreen(false);
                        }
                        ui->window().set_size(slint::PhysicalSize({w, h}));
                        if (want_maximize) {
                            ui->window().set_maximized(true);
#ifdef _WIN32
                            if (HWND hw = ui->window().win32_hwnd()) {
                                ShowWindow(hw, SW_MAXIMIZE);
                            }
#endif
                        }
                        apply_appearance_now();
                    });
                }
            } else if (want_maximize) {
                unsigned int max_w = 2560;
                unsigned int max_h = 1440;
#ifdef _WIN32
                RECT wa{};
                if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0) && wa.right > wa.left && wa.bottom > wa.top) {
                    max_w = static_cast<unsigned int>(wa.right - wa.left);
                    max_h = static_cast<unsigned int>(wa.bottom - wa.top);
                }
#endif
                ui->window().set_size(slint::PhysicalSize({max_w, max_h}));
                ui->window().set_maximized(true);
                slint::Timer::single_shot(std::chrono::milliseconds(120), [&ui, &apply_appearance_now, max_w, max_h]() {
                    ui->window().set_size(slint::PhysicalSize({max_w, max_h}));
                    ui->window().set_maximized(true);
#ifdef _WIN32
                    if (HWND hw = ui->window().win32_hwnd()) {
                        ShowWindow(hw, SW_MAXIMIZE);
                    }
#endif
                    apply_appearance_now();
                });
            }
        }
        // Renders the window to a BMP and exits; desktop grabs miss GPU-composited
        // or occluded windows.
        if (const char *out = std::getenv("ZLAF_SCREENSHOT_OUT"); out != nullptr && out[0] != '\0') {
            const std::filesystem::path out_path(out);
            const bool want_mini_shot = (page == "mini" || page == "v6-mini");
            slint::Timer::single_shot(std::chrono::milliseconds(1800), [&ui, &mini_window, want_mini_shot, out_path]() {
                const bool take_mini = want_mini_shot && mini_window && (*mini_window)->window().is_visible();
                if (const auto shot = take_mini ? (*mini_window)->window().take_snapshot() : ui->window().take_snapshot()) {
                    write_snapshot_bmp(*shot, out_path);
                }
                slint::quit_event_loop();
            });
        }
    }
    slint::run_event_loop();
    begin_app_exit();
    diagnostics.set_listener(nullptr);
    if (now_playing_art.session_alive) now_playing_art.session_alive->store(false);
    if (model.diagnostics().auto_export) {
        diagnostics.log("app", "Session ended");
        const auto path = model.settings_path.parent_path() / "ZLAF Logs" /
                          zlaf::studio::SessionDiagnosticsBuffer::default_export_name(std::chrono::system_clock::now());
        std::string err;
        diagnostics.export_to(path, err);
    }
    if (mini_window) {
        /* DEF-10: destroy (not just hide) any surviving mini window at exit. */
        (*mini_window)->hide();
        mini_window.reset();
    }
    viz.set_visualizer_wanted(false);
    win_platform_bridge.close();
    linux_mpris_bridge.close();
    audio_poller.stop();
    player.shutdown();
    queue.clear();
    screenshot_demo_dir.reset();
    return 0;
}

void cli_write_stream(bool is_stderr, std::string_view text) {
    if (text.empty()) {
        return;
    }
#ifdef _WIN32
    const DWORD std_id = is_stderr ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
    HANDLE h = GetStdHandle(std_id);
    DWORD ftype = (h != nullptr && h != INVALID_HANDLE_VALUE) ? GetFileType(h) : FILE_TYPE_UNKNOWN;
    if (ftype == FILE_TYPE_UNKNOWN) {
        static bool s_attached = false;
        if (!s_attached) {
            s_attached = (AttachConsole(ATTACH_PARENT_PROCESS) != FALSE);
        }
        h = GetStdHandle(std_id);
        ftype = (h != nullptr && h != INVALID_HANDLE_VALUE) ? GetFileType(h) : FILE_TYPE_UNKNOWN;
    }
    if (ftype != FILE_TYPE_UNKNOWN && h != nullptr && h != INVALID_HANDLE_VALUE) {
        size_t off = 0;
        while (off < text.size()) {
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(text.size() - off, 65536u));
            DWORD written = 0;
            if (!WriteFile(h, text.data() + off, chunk, &written, nullptr) || written == 0) {
                break;
            }
            off += static_cast<size_t>(written);
        }
        return;
    }
#endif
    FILE *stream = is_stderr ? stderr : stdout;
    std::fwrite(text.data(), 1, text.size(), stream);
    std::fflush(stream);
}

int run_cli_library_folder_test(const std::string &dir_u8) {
    if (zlaf::studio::trim_ascii(dir_u8).empty()) {
        cli_write_stream(true, "ERROR: --test-library-folder requires a target directory path.\n");
        return 1;
    }
    zlaf::slint_v6::V6LibraryFolderTestReport report{};
    std::string err;
    const bool ok = zlaf::slint_v6::run_v6_user_folder_library_structure_test(
        zlaf::studio::u8_to_path(dir_u8),
        report,
        err
    );
    const std::string md = zlaf::slint_v6::format_v6_library_folder_report_markdown(report);
    if (!md.empty()) {
        cli_write_stream(false, md);
        if (md.back() != '\n') {
            cli_write_stream(false, "\n");
        }
    }
    if (!ok || !report.ok) {
        const std::string msg = !err.empty() ? err : (!report.error.empty() ? report.error : "library folder test failed");
        cli_write_stream(true, "ERROR: " + msg + "\n");
        return 1;
    }
    return 0;
}

std::optional<std::string> parse_test_library_folder_arg(int argc, char *const *argv) {
    static constexpr std::string_view kFlag = "--test-library-folder";
    static constexpr std::string_view kEqPrefix = "--test-library-folder=";
    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) continue;
        const std::string_view arg(argv[i]);
        if (arg == kFlag) {
            if (i + 1 < argc && argv[i + 1] != nullptr) {
                return std::string(argv[i + 1]);
            }
            return std::string{};
        }
        if (arg.starts_with(kEqPrefix)) {
            return std::string(arg.substr(kEqPrefix.size()));
        }
    }
    return std::nullopt;
}

}  // namespace

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int) {
    int wargc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    std::vector<std::string> utf8_args;
    std::vector<char *> argv_ptrs;
    if (wargv != nullptr && wargc > 0) {
        utf8_args.reserve(static_cast<size_t>(wargc));
        argv_ptrs.reserve(static_cast<size_t>(wargc));
        for (int i = 0; i < wargc; ++i) {
            utf8_args.push_back(zlaf::studio::path_to_u8(std::filesystem::path(wargv[i])));
            argv_ptrs.push_back(utf8_args.back().data());
        }
        LocalFree(wargv);
    }
    const int argc = static_cast<int>(argv_ptrs.size());
    char **argv = argv_ptrs.empty() ? nullptr : argv_ptrs.data();
    if (const auto test_dir = parse_test_library_folder_arg(argc, argv)) {
        return run_cli_library_folder_test(*test_dir);
    }
    bool self_test = (lpCmdLine != nullptr && wcsstr(lpCmdLine, L"--self-test") != nullptr);
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--self-test") == 0) {
            self_test = true;
        }
    }
    if (self_test) {
        return run_slint_self_test();
    }
    return run_interactive(argc, argv);
}
#else
int main(int argc, char **argv) {
    if (const auto test_dir = parse_test_library_folder_arg(argc, argv)) {
        return run_cli_library_folder_test(*test_dir);
    }
    bool self_test = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--self-test") == 0) {
            self_test = true;
        }
    }
    if (self_test) {
        return run_slint_self_test();
    }
    return run_interactive(argc, argv);
}
#endif
