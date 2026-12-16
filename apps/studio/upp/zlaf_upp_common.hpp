#pragma once

/*
 * Common Ultimate++ v2026.1 <-> C++23 zlaf_studio_logic bridge & Frutiger Aero custom controls.
 * NOTE: Never compile U++ TUs with /utf-8 (Core/Defs.h uses #pragma setlocale("C")).
 * Use u8"..." literals with u8s(...) or hex escapes for non-ASCII UI glyphs.
 */

#include <CtrlLib/CtrlLib.h>
#include <Painter/Painter.h>
#include <plugin/png/png.h>
#include <plugin/bmp/bmp.h>

#include "logic/aero_backdrop_renderer.hpp"
#include "logic/studio_dispatcher.hpp"
#include "logic/studio_encoder_log.hpp"
#include "logic/studio_hydrator.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_player.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_track_readout.hpp"
#include "logic/studio_types.hpp"
#include "platform/linux_platform_bridge.hpp"
#include "platform/win_platform_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::upp {

inline Upp::String to_upp(std::string_view utf8) {
    if (utf8.empty()) return Upp::String();
    return Upp::String(utf8.data(), static_cast<int>(utf8.size()));
}

/**
 * Sanitize dynamic/untrusted UTF-8 display strings so Ultimate++ SmartText / StdDisplay
 * never enters QTF RichText parsing on a leading '\x01' byte or renders C0 control bytes.
 */
inline Upp::String to_upp_display(std::string_view utf8) {
    if (utf8.empty()) return Upp::String();
    Upp::String out;
    out.Reserve(static_cast<int>(utf8.size()));
    for (const char ch : utf8) {
        const auto uc = static_cast<unsigned char>(ch);
        if (uc == 0x01u || (uc < 0x20u && uc != '\n' && uc != '\r' && uc != '\t')) {
            continue;
        }
        out.Cat(ch);
    }
    return out;
}

/**
 * Set plain literal UTF-8 text on a Upp::Label without '&' mnemonic stripping or '\x01' QTF parsing.
 */
inline void set_plain_label(Upp::Label &lbl, std::string_view utf8) {
    lbl.SetText(to_upp_display(utf8));
}

inline Upp::String u8s(const char8_t *lit) {
    if (!lit) return Upp::String();
    const auto *p = reinterpret_cast<const char *>(lit);
    return Upp::String(p, static_cast<int>(std::strlen(p)));
}

inline std::string to_std(const Upp::String &s) {
    return std::string(s.Begin(), static_cast<size_t>(s.GetCount()));
}

inline std::string to_std(const Upp::Value &v) {
    if (v.IsNull()) return {};
    return to_std(v.ToString());
}

/** Convert toolkit-free RGBA8888 buffer into premultiplied BGRA Upp::Image. */
inline Upp::Image rgba_to_upp_image(const zlaf::studio::RgbaImageBuffer &src) {
    if (src.empty()) return Upp::Image();
    Upp::ImageBuffer ib(static_cast<int>(src.width), static_cast<int>(src.height));
    const uint32_t stride = src.stride ? src.stride : (src.width * 4u);
    for (uint32_t y = 0; y < src.height; ++y) {
        const uint8_t *srow = src.pixels.data() + static_cast<size_t>(y) * stride;
        Upp::RGBA *drow = ib[static_cast<int>(y)];
        for (uint32_t x = 0; x < src.width; ++x) {
            const uint8_t r = srow[x * 4u + 0];
            const uint8_t g = srow[x * 4u + 1];
            const uint8_t b = srow[x * 4u + 2];
            const uint8_t a = srow[x * 4u + 3];
            Upp::RGBA &px = drow[x];
            if (a == 255) {
                px.r = r;
                px.g = g;
                px.b = b;
                px.a = 255;
            } else if (a == 0) {
                px.r = px.g = px.b = px.a = 0;
            } else {
                px.r = static_cast<Upp::byte>((r * a + 127) / 255);
                px.g = static_cast<Upp::byte>((g * a + 127) / 255);
                px.b = static_cast<Upp::byte>((b * a + 127) / 255);
                px.a = a;
            }
        }
    }
    return Upp::Image(ib);
}

inline Upp::Image decode_upp_image_from_bytes(std::span<const uint8_t> raw) {
    if (raw.empty()) return Upp::Image();
    zlaf::studio::RgbaImageBuffer rgba;
    if (zlaf::studio::platform::decode_image_bytes_rgba(raw, rgba)) {
        return rgba_to_upp_image(rgba);
    }
    Upp::String s(reinterpret_cast<const char *>(raw.data()), static_cast<int>(raw.size()));
    Upp::Image img = Upp::StreamRaster::LoadStringAny(s);
    return img;
}

/** UI event-loop dispatcher backed by Upp::PostCallback. */
class UppUiDispatcher final : public zlaf::studio::UiDispatcher {
public:
    void post(std::move_only_function<void()> task) override {
        auto shared_fn = std::make_shared<std::move_only_function<void()>>(std::move(task));
        Upp::PostCallback([shared_fn]() {
            if (*shared_fn) {
                (*shared_fn)();
            }
        });
    }
};

struct UppAeroPalette {
    bool dark = true;
    bool win7_gloss = true;
    bool high_contrast = false;

    Upp::Color window_bg;
    Upp::Color dialog_bg;
    Upp::Color text_primary;
    Upp::Color text_muted;
    Upp::Color accent;
    Upp::Color panel_top;
    Upp::Color panel_mid1;
    Upp::Color panel_mid2;
    Upp::Color panel_bot;
    Upp::Color panel_border;
    Upp::Color header_top;
    Upp::Color header_mid1;
    Upp::Color header_mid2;
    Upp::Color header_bot;
    Upp::Color header_border;
    Upp::Color sidebar_left;
    Upp::Color sidebar_right;
    Upp::Color sidebar_border;
    Upp::Color stage_inner;
    Upp::Color stage_mid;
    Upp::Color stage_outer;
    Upp::Color stage_border;
    Upp::Color terminal_bg;
    Upp::Color terminal_fg;
    Upp::Color input_bg;
    Upp::Color input_fg;
    Upp::Color input_border;

    static UppAeroPalette make(bool dark_mode, bool glossy, bool hc) noexcept {
        UppAeroPalette p{};
        p.dark = dark_mode;
        p.win7_gloss = glossy && !hc;
        p.high_contrast = hc;

        if (hc) {
            if (dark_mode) {
                p.window_bg = p.dialog_bg = p.panel_top = p.panel_mid1 = p.panel_mid2 = p.panel_bot = Upp::Black();
                p.header_top = p.header_mid1 = p.header_mid2 = p.header_bot = Upp::Black();
                p.sidebar_left = p.sidebar_right = p.stage_inner = p.stage_mid = p.stage_outer = Upp::Black();
                p.terminal_bg = p.input_bg = Upp::Black();
                p.text_primary = p.terminal_fg = p.input_fg = Upp::White();
                p.text_muted = Upp::Color(220, 220, 220);
                p.accent = Upp::Color(0, 220, 255);
                p.panel_border = p.header_border = p.sidebar_border = p.stage_border = p.input_border = Upp::White();
            } else {
                p.window_bg = p.dialog_bg = p.panel_top = p.panel_mid1 = p.panel_mid2 = p.panel_bot = Upp::White();
                p.header_top = p.header_mid1 = p.header_mid2 = p.header_bot = Upp::White();
                p.sidebar_left = p.sidebar_right = p.stage_inner = p.stage_mid = p.stage_outer = Upp::White();
                p.terminal_bg = p.input_bg = Upp::White();
                p.text_primary = p.terminal_fg = p.input_fg = Upp::Black();
                p.text_muted = Upp::Color(35, 35, 35);
                p.accent = Upp::Color(0, 70, 160);
                p.panel_border = p.header_border = p.sidebar_border = p.stage_border = p.input_border = Upp::Black();
            }
            return p;
        }

        if (dark_mode) {
            p.window_bg = Upp::Color(0x18, 0x2c, 0x3a);
            p.dialog_bg = Upp::Color(0x1d, 0x30, 0x3e);
            p.text_primary = Upp::Color(0xe6, 0xf2, 0xf8);
            p.text_muted = Upp::Color(0xa7, 0xc6, 0xd8);
            p.accent = Upp::Color(0x52, 0xb2, 0xe8);
            if (glossy) {
                p.header_top = Upp::Color(0x31, 0x51, 0x66);
                p.header_mid1 = Upp::Color(0x23, 0x3e, 0x50);
                p.header_mid2 = Upp::Color(0x19, 0x31, 0x41);
                p.header_bot = Upp::Color(0x22, 0x3d, 0x4e);
                p.panel_top = Upp::Color(0x24, 0x3f, 0x51);
                p.panel_mid1 = Upp::Color(0x1e, 0x36, 0x46);
                p.panel_mid2 = Upp::Color(0x19, 0x2f, 0x3e);
                p.panel_bot = Upp::Color(0x1f, 0x37, 0x47);
            } else {
                p.header_top = p.header_mid1 = p.header_mid2 = p.header_bot = Upp::Color(0x1d, 0x30, 0x3e);
                p.panel_top = p.panel_mid1 = p.panel_mid2 = p.panel_bot = Upp::Color(0x1f, 0x34, 0x43);
            }
            p.header_border = Upp::Color(0x45, 0x6c, 0x84);
            p.panel_border = Upp::Color(0x3c, 0x62, 0x79);
            p.sidebar_left = Upp::Color(0x1c, 0x33, 0x42);
            p.sidebar_right = Upp::Color(0x17, 0x2b, 0x38);
            p.sidebar_border = Upp::Color(0x36, 0x59, 0x6e);
            p.stage_inner = Upp::Color(0x08, 0x76, 0x8d);
            p.stage_mid = Upp::Color(0x07, 0x37, 0x53);
            p.stage_outer = Upp::Color(0x05, 0x0c, 0x16);
            p.stage_border = Upp::Color(0x47, 0x79, 0x95);
            p.terminal_bg = Upp::Color(0x0a, 0x16, 0x22);
            p.terminal_fg = Upp::Color(0xb8, 0xe0, 0xf5);
            p.input_bg = Upp::Color(0x13, 0x24, 0x30);
            p.input_fg = Upp::Color(0xe6, 0xf2, 0xf8);
            p.input_border = Upp::Color(0x3f, 0x67, 0x80);
        } else {
            p.window_bg = Upp::Color(0xdc, 0xee, 0xfa);
            p.dialog_bg = Upp::Color(0xf3, 0xfa, 0xff);
            p.text_primary = Upp::Color(0x1d, 0x34, 0x45);
            p.text_muted = Upp::Color(0x31, 0x56, 0x6a);
            p.accent = Upp::Color(0x00, 0x72, 0xb5);
            if (glossy) {
                p.header_top = Upp::Color(0xf7, 0xfd, 0xff);
                p.header_mid1 = Upp::Color(0xd0, 0xe9, 0xf5);
                p.header_mid2 = Upp::Color(0xa3, 0xcb, 0xe0);
                p.header_bot = Upp::Color(0xd6, 0xec, 0xf6);
                p.panel_top = Upp::Color(0xff, 0xff, 0xff);
                p.panel_mid1 = Upp::Color(0xf5, 0xfb, 0xfe);
                p.panel_mid2 = Upp::Color(0xed, 0xf7, 0xfc);
                p.panel_bot = Upp::Color(0xf7, 0xfc, 0xff);
            } else {
                p.header_top = p.header_mid1 = p.header_mid2 = p.header_bot = Upp::Color(0xe6, 0xf3, 0xfa);
                p.panel_top = p.panel_mid1 = p.panel_mid2 = p.panel_bot = Upp::Color(0xf8, 0xfc, 0xff);
            }
            p.header_border = Upp::Color(0x72, 0x9d, 0xb4);
            p.panel_border = Upp::Color(0xae, 0xcb, 0xdd);
            p.sidebar_left = Upp::Color(0xe7, 0xf2, 0xf8);
            p.sidebar_right = Upp::Color(0xd4, 0xe8, 0xf3);
            p.sidebar_border = Upp::Color(0x9b, 0xbd, 0xce);
            p.stage_inner = Upp::Color(0x08, 0x76, 0x8d);
            p.stage_mid = Upp::Color(0x07, 0x37, 0x53);
            p.stage_outer = Upp::Color(0x05, 0x0c, 0x16);
            p.stage_border = Upp::Color(0x47, 0x79, 0x95);
            p.terminal_bg = Upp::Color(0x0c, 0x1a, 0x26);
            p.terminal_fg = Upp::Color(0xc4, 0xe6, 0xf8);
            p.input_bg = Upp::White();
            p.input_fg = Upp::Color(0x1d, 0x34, 0x45);
            p.input_border = Upp::Color(0x8d, 0xab, 0xbc);
        }
        return p;
    }
};

inline void apply_upp_chameleon_palette(const UppAeroPalette &pal) {
    Upp::SColorPaper_Write(pal.dialog_bg);
    Upp::SColorFace_Write(pal.panel_mid1);
    Upp::SColorText_Write(pal.text_primary);
    Upp::SColorDisabled_Write(pal.text_muted);
    Upp::SColorHighlight_Write(pal.accent);
    Upp::SColorHighlightText_Write(pal.dark ? Upp::White() : Upp::White());
    Upp::SColorMenu_Write(pal.dialog_bg);
    Upp::SColorMenuText_Write(pal.text_primary);
    Upp::SColorInfo_Write(pal.dialog_bg);
    Upp::SColorInfoText_Write(pal.text_primary);
    Upp::SColorLight_Write(pal.panel_top);
    Upp::SColorShadow_Write(pal.panel_border);
    Upp::ChFinish();
}

inline void paint_aero_split_bar(
    Upp::Draw &w,
    const Upp::Rect &rc,
    const Upp::Color &top_c,
    const Upp::Color &mid1_c,
    const Upp::Color &mid2_c,
    const Upp::Color &bot_c,
    const Upp::Color &border_c,
    bool draw_top_highlight = true
) {
    if (rc.IsEmpty()) return;
    Upp::DrawPainter p(w, rc.GetSize());
    p.Begin();
    p.Translate(-rc.left, -rc.top);
    p.Rectangle(rc.left, rc.top, rc.GetWidth(), rc.GetHeight());
    p.Fill(rc.left, rc.top, top_c, rc.left, rc.bottom, bot_c);
    const int half_y = rc.top + rc.GetHeight() / 2;
    p.Rectangle(rc.left, rc.top, rc.GetWidth(), half_y - rc.top);
    p.Fill(rc.left, rc.top, top_c, rc.left, half_y, mid1_c);
    p.Rectangle(rc.left, half_y, rc.GetWidth(), rc.bottom - half_y);
    p.Fill(rc.left, half_y, mid2_c, rc.left, rc.bottom, bot_c);
    p.End();

    w.DrawRect(rc.left, rc.top, rc.GetWidth(), 1, draw_top_highlight ? Upp::Blend(top_c, Upp::White(), 90) : border_c);
    w.DrawRect(rc.left, rc.bottom - 1, rc.GetWidth(), 1, border_c);
}

/** Shared Aero glass background canvas blitting AeroBackdropRenderer cached pixels. */
class AeroGlassPane : public Upp::ParentCtrl {
public:
    AeroGlassPane() { Transparent(false); }

    void configure(
        const UppAeroPalette &pal,
        bool artwork_enabled,
        bool aero_fx_enabled,
        bool disable_glass,
        int shaft_strength,
        int blur_radius,
        int edge_strength,
        const zlaf::studio::RgbaImageBuffer *artwork
    ) {
        pal_ = pal;
        artwork_enabled_ = artwork_enabled;
        aero_fx_enabled_ = aero_fx_enabled;
        disable_glass_ = disable_glass;
        shaft_strength_ = shaft_strength;
        blur_radius_ = blur_radius;
        edge_strength_ = edge_strength;
        artwork_ = artwork;
        cached_buffer_id_ = 0;
        Refresh();
    }

    void Paint(Upp::Draw &w) override {
        const Upp::Size sz = GetSize();
        if (sz.cx <= 0 || sz.cy <= 0) return;

        zlaf::studio::AeroBackdropParams params{};
        params.width = static_cast<uint32_t>(sz.cx);
        params.height = static_cast<uint32_t>(sz.cy);
        params.dark = pal_.dark;
        params.high_contrast = pal_.high_contrast;
        params.disable_glass = disable_glass_;
        params.artwork_enabled = artwork_enabled_;
        params.aero_fx_enabled = aero_fx_enabled_;
        params.shaft_strength = shaft_strength_;
        params.blur_radius = blur_radius_;
        params.edge_strength = edge_strength_;

        const auto &buf = renderer_.render(params, artwork_);
        if (buf.cache_id != cached_buffer_id_ || cached_img_.GetSize() != sz) {
            cached_img_ = rgba_to_upp_image(buf);
            cached_buffer_id_ = buf.cache_id;
        }
        if (!cached_img_.IsEmpty()) {
            w.DrawImage(0, 0, cached_img_);
        } else {
            w.DrawRect(sz, pal_.window_bg);
        }
    }

private:
    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);
    bool artwork_enabled_ = true;
    bool aero_fx_enabled_ = true;
    bool disable_glass_ = false;
    int shaft_strength_ = 55;
    int blur_radius_ = 8;
    int edge_strength_ = 60;
    const zlaf::studio::RgbaImageBuffer *artwork_ = nullptr;
    zlaf::studio::AeroBackdropRenderer renderer_;
    uint64_t cached_buffer_id_ = 0;
    Upp::Image cached_img_;
};

/** Glossy Frutiger Aero / WinUI card panel with optional radial stage mode. */
class AeroCardPane : public Upp::ParentCtrl {
public:
    explicit AeroCardPane(bool radial_stage = false) : radial_stage_(radial_stage) {
        Transparent(false);
    }

    void set_palette(const UppAeroPalette &pal) {
        pal_ = pal;
        Refresh();
    }

    void Paint(Upp::Draw &w) override {
        const Upp::Size sz = GetSize();
        if (sz.cx <= 0 || sz.cy <= 0) return;
        Upp::DrawPainter p(w, sz);
        if (radial_stage_ && !pal_.high_contrast) {
            p.RoundedRectangle(0.5, 0.5, sz.cx - 1.0, sz.cy - 1.0, 4.0)
             .Fill(sz.cx * 0.58, sz.cy * 0.45, pal_.stage_inner, std::max(sz.cx, sz.cy) * 0.85, pal_.stage_outer)
             .Stroke(1.0, pal_.stage_border);
            return;
        }
        p.RoundedRectangle(0.5, 0.5, sz.cx - 1.0, sz.cy - 1.0, 3.0)
         .Fill(0, 0, pal_.panel_top, 0, sz.cy, pal_.panel_bot)
         .Stroke(1.0, pal_.panel_border);
        if (pal_.win7_gloss && sz.cy > 8) {
            p.Move(2.0, 1.5).Line(sz.cx - 2.0, 1.5).Stroke(1.0, Upp::Blend(pal_.panel_top, Upp::White(), 80));
        }
    }

private:
    bool radial_stage_ = false;
    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);
};

/** 32x32 HeaderLogo icon control. */
class HeaderLogoCtrl : public Upp::Ctrl {
public:
    HeaderLogoCtrl() { Transparent(); }
    void set_image(const Upp::Image &img) { img_ = img; Refresh(); }
    void Paint(Upp::Draw &w) override {
        const Upp::Size sz = GetSize();
        if (!img_.IsEmpty() && sz.cx > 0 && sz.cy > 0) {
            w.DrawImage(0, 0, Upp::Rescale(img_, sz));
        }
    }
private:
    Upp::Image img_;
};

/** Anti-aliased rounded AlbumArt widget matching Qt AlbumArt & MiniAlbumArt. */
class AlbumArtCtrl : public Upp::Ctrl {
public:
    AlbumArtCtrl() { Transparent(); }

    void set_image(const Upp::Image &img) {
        if (img.GetSerialId() != raw_img_.GetSerialId()) {
            raw_img_ = img;
            scaled_img_.Clear();
            Refresh();
        }
    }

    const Upp::Image &image() const noexcept { return raw_img_; }

    void Paint(Upp::Draw &w) override {
        const Upp::Size sz = GetSize();
        if (sz.cx <= 6 || sz.cy <= 6) return;
        const Upp::Size inner(sz.cx - 4, sz.cy - 4);
        if (!raw_img_.IsEmpty()) {
            if (scaled_img_.IsEmpty() || scaled_img_.GetSize() != inner) {
                scaled_img_ = Upp::Rescale(raw_img_, inner);
            }
            w.DrawImage(2, 2, scaled_img_);
        } else {
            w.DrawRect(2, 2, inner.cx, inner.cy, Upp::Color(0x0c, 0x22, 0x33));
        }
        Upp::DrawPainter p(w, sz);
        p.RoundedRectangle(1.5, 1.5, sz.cx - 3.0, sz.cy - 3.0, 3.0)
         .Stroke(1.0, Upp::Color(0x52, 0x6b, 0x85));
    }

private:
    Upp::Image raw_img_;
    Upp::Image scaled_img_;
};

/** Opaque 60 FPS 15-band SpectrumPreview control (zero flicker, dirty-rect refresh only). */
class SpectrumPreviewCtrl : public Upp::Ctrl {
public:
    SpectrumPreviewCtrl() {
        Transparent(false);
        heights_.fill(0);
    }

    void set_levels(const std::array<int, 15> &levels) {
        if (heights_ != levels) {
            heights_ = levels;
            Refresh();
        }
    }

    const std::array<int, 15> &levels() const noexcept { return heights_; }

    void Paint(Upp::Draw &w) override {
        const Upp::Size sz = GetSize();
        if (sz.cx <= 0 || sz.cy <= 0) return;
        const Upp::Color bg(0x07, 0x12, 0x1e);
        const Upp::Color bar(0x91, 0xbd, 0xe0);
        w.DrawRect(sz, bg);
        constexpr int padding = 12;
        constexpr int gap = 4;
        constexpr int n = 15;
        const double bar_w = std::max(1.0, (sz.cx - 2.0 * padding - gap * (n - 1)) / n);
        const int usable = std::max(1, sz.cy - 2 * padding);
        for (int i = 0; i < n; ++i) {
            const int x = static_cast<int>(std::lround(padding + i * (bar_w + gap)));
            const int bw = std::max(1, static_cast<int>(std::lround(bar_w)));
            const int bar_h = (usable * std::clamp(heights_[static_cast<size_t>(i)], 0, 100)) / 100;
            if (bar_h <= 0) continue;
            const int top = sz.cy - padding - bar_h;
            w.DrawRect(x, top, bw, bar_h, bar);
        }
        w.DrawRect(0, 0, sz.cx, 1, Upp::Color(0x2d, 0x52, 0x6b));
        w.DrawRect(0, sz.cy - 1, sz.cx, 1, Upp::Color(0x2d, 0x52, 0x6b));
        w.DrawRect(0, 0, 1, sz.cy, Upp::Color(0x2d, 0x52, 0x6b));
        w.DrawRect(sz.cx - 1, 0, 1, sz.cy, Upp::Color(0x2d, 0x52, 0x6b));
    }

private:
    std::array<int, 15> heights_{};
};

/** Keyboard-navigable horizontal & vertical Aero slider (seek, volume, EQ, appearance). */
class AeroSliderCtrl : public Upp::Ctrl {
public:
    Upp::Event<> WhenAction;

    explicit AeroSliderCtrl(bool vertical = false) : vertical_(vertical) {
        Transparent();
        WantFocus();
    }

    void SetRange(int min_val, int max_val) {
        min_ = min_val;
        max_ = std::max(min_val, max_val);
        val_ = std::clamp(val_, min_, max_);
        Refresh();
    }

    int GetMin() const noexcept { return min_; }
    int GetMax() const noexcept { return max_; }
    Upp::Value GetData() const override { return val_; }

    void SetData(const Upp::Value &v) override {
        if (v.IsNull()) return;
        const int next = std::clamp(static_cast<int>(v), min_, max_);
        if (next != val_) {
            val_ = next;
            Refresh();
        }
    }

    void SetValueQuiet(int v) {
        const int next = std::clamp(v, min_, max_);
        if (next != val_) {
            val_ = next;
            Refresh();
        }
    }

    void SetValueAndFire(int v) {
        const int next = std::clamp(v, min_, max_);
        if (next != val_) {
            val_ = next;
            Refresh();
            UpdateAction();
            WhenAction();
        }
    }

    int value() const noexcept { return val_; }
    void set_vertical(bool vertical) noexcept { vertical_ = vertical; Refresh(); }
    void set_palette(const UppAeroPalette &pal) { pal_ = pal; Refresh(); }

    void Paint(Upp::Draw &w) override {
        const Upp::Size sz = GetSize();
        if (sz.cx <= 4 || sz.cy <= 4) return;
        const bool en = IsShowEnabled();
        const Upp::Color groove = pal_.dark ? Upp::Color(0x14, 0x26, 0x33) : Upp::Color(0xc5, 0xdd, 0xec);
        const Upp::Color fill = en ? pal_.accent : pal_.text_muted;
        const Upp::Color thumb = HasFocus() ? Upp::Blend(pal_.accent, Upp::White(), 95)
                                            : (en ? Upp::Color(0xec, 0xf7, 0xff) : pal_.text_muted);
        const Upp::Color border = pal_.panel_border;

        const double span = std::max(1, max_ - min_);
        const double ratio = std::clamp(static_cast<double>(val_ - min_) / span, 0.0, 1.0);

        Upp::DrawPainter p(w, sz);
        if (!vertical_) {
            const double cy = sz.cy * 0.5;
            const double pad = 7.0;
            const double track_w = std::max(2.0, sz.cx - 2.0 * pad);
            const double tx = pad + ratio * track_w;
            p.RoundedRectangle(pad, cy - 2.5, track_w, 5.0, 2.5).Fill(groove).Stroke(1.0, border);
            if (tx > pad + 0.5) {
                p.RoundedRectangle(pad, cy - 2.5, tx - pad, 5.0, 2.5).Fill(fill);
            }
            p.Circle(tx, cy, 6.0).Fill(thumb).Stroke(1.2, en ? pal_.accent : border);
        } else {
            const double cx = sz.cx * 0.5;
            const double pad = 7.0;
            const double track_h = std::max(2.0, sz.cy - 2.0 * pad);
            const double ty = (sz.cy - pad) - ratio * track_h;
            p.RoundedRectangle(cx - 2.5, pad, 5.0, track_h, 2.5).Fill(groove).Stroke(1.0, border);
            const double zero_ratio = (min_ < 0 && max_ > 0)
                                          ? (static_cast<double>(0 - min_) / span)
                                          : 0.0;
            const double zy = (sz.cy - pad) - zero_ratio * track_h;
            const double top_y = std::min(ty, zy);
            const double h_y = std::fabs(zy - ty);
            if (h_y > 0.5) {
                p.RoundedRectangle(cx - 2.5, top_y, 5.0, h_y, 2.5).Fill(fill);
            }
            p.Circle(cx, ty, 5.5).Fill(thumb).Stroke(1.2, en ? pal_.accent : border);
        }
    }

    void LeftDown(Upp::Point pt, Upp::dword) override {
        if (!IsShowEnabled()) return;
        SetFocus();
        SetCapture();
        update_from_point(pt);
    }

    void MouseMove(Upp::Point pt, Upp::dword) override {
        if (HasCapture() && IsShowEnabled()) {
            update_from_point(pt);
        }
    }

    void LeftUp(Upp::Point pt, Upp::dword) override {
        if (HasCapture()) {
            if (IsShowEnabled()) update_from_point(pt);
            ReleaseCapture();
        }
    }

    bool Key(Upp::dword key, int) override {
        if (!IsShowEnabled()) return false;
        const int step = std::max(1, (max_ - min_) / 20);
        if (key == Upp::K_RIGHT || key == Upp::K_UP) {
            SetValueAndFire(val_ + 1);
            return true;
        }
        if (key == Upp::K_LEFT || key == Upp::K_DOWN) {
            SetValueAndFire(val_ - 1);
            return true;
        }
        if (key == Upp::K_PAGEUP) {
            SetValueAndFire(val_ + step);
            return true;
        }
        if (key == Upp::K_PAGEDOWN) {
            SetValueAndFire(val_ - step);
            return true;
        }
        if (key == Upp::K_HOME) {
            SetValueAndFire(min_);
            return true;
        }
        if (key == Upp::K_END) {
            SetValueAndFire(max_);
            return true;
        }
        return false;
    }

private:
    void update_from_point(Upp::Point pt) {
        const Upp::Size sz = GetSize();
        constexpr double pad = 7.0;
        double ratio = 0.0;
        if (!vertical_) {
            const double w = std::max(1.0, sz.cx - 2.0 * pad);
            ratio = std::clamp((pt.x - pad) / w, 0.0, 1.0);
        } else {
            const double h = std::max(1.0, sz.cy - 2.0 * pad);
            ratio = std::clamp(((sz.cy - pad) - pt.y) / h, 0.0, 1.0);
        }
        const int next = min_ + static_cast<int>(std::lround(ratio * (max_ - min_)));
        SetValueAndFire(next);
    }

    bool vertical_ = false;
    int min_ = 0;
    int max_ = 100;
    int val_ = 0;
    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);
};

/** Terminal / status readout box styled like Qt #terminal. */
class AeroTerminalBox : public Upp::Ctrl {
public:
    AeroTerminalBox() { Transparent(false); }

    void set_text(const Upp::String &s) {
        if (text_ != s) {
            text_ = s;
            Refresh();
        }
    }
    const Upp::String &text() const noexcept { return text_; }
    void set_palette(const UppAeroPalette &pal) { pal_ = pal; Refresh(); }

    void Paint(Upp::Draw &w) override {
        const Upp::Size sz = GetSize();
        if (sz.cx <= 0 || sz.cy <= 0) return;
        w.DrawRect(sz, pal_.terminal_bg);
        w.DrawRect(0, 0, sz.cx, 1, pal_.panel_border);
        w.DrawRect(0, sz.cy - 1, sz.cx, 1, pal_.panel_border);
        w.DrawRect(0, 0, 1, sz.cy, pal_.panel_border);
        w.DrawRect(sz.cx - 1, 0, 1, sz.cy, pal_.panel_border);
        Upp::DrawSmartText(w, 8, 6, std::max(10, sz.cx - 16), text_, Upp::StdFont(11), pal_.terminal_fg);
    }

private:
    Upp::String text_;
    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);
};

/** Capture any TopWindow or Ctrl hierarchy to a PNG file for --dump-screenshots. */
inline bool save_ctrl_screenshot_png(Upp::Ctrl &ctrl, const std::filesystem::path &out_path) {
    const Upp::Size sz = ctrl.GetSize();
    if (sz.cx <= 0 || sz.cy <= 0) return false;
    Upp::ImageDraw iw(sz);
    ctrl.DrawCtrl(iw, 0, 0);
    const Upp::Image img = iw;
    std::error_code ec;
    if (out_path.has_parent_path()) {
        std::filesystem::create_directories(out_path.parent_path(), ec);
    }
    return Upp::PNGEncoder().SaveFile(to_upp(zlaf::studio::path_to_u8(out_path)), img);
}

/**
 * Rasterize a NUL-terminated SVG asset onto a transparent premultiplied RGBA canvas of `px x px`,
 * substituting `ink` for `currentColor` while preserving the SVG's viewBox design padding.
 */
inline Upp::Image render_svg_icon_transparent(const char *svg_cstr, int px, Upp::Color ink) {
    if (!svg_cstr || !svg_cstr[0] || px <= 0) return Upp::Image();
    Upp::Sizef doc_sz;
    Upp::Rectf vb;
    Upp::GetSVGDimensions(svg_cstr, doc_sz, vb);

    Upp::ImageBuffer ib(px, px);
    Upp::BufferPainter sw(ib);
    sw.Clear(Upp::RGBAZero());

    const double pad = (px >= 14) ? 0.75 : 0.5;
    const double target = std::max(2.0, static_cast<double>(px) - 2.0 * pad);
    /* Upp::RenderSVG draws root <svg> children directly in viewBox user coordinates (ignoring root width/height). */
    if (!Upp::IsNull(vb) && vb.GetWidth() > 0.0 && vb.GetHeight() > 0.0) {
        const double vw = vb.GetWidth();
        const double vh = vb.GetHeight();
        const double sc = std::min(target / vw, target / vh);
        sw.Translate(pad + (target - vw * sc) * 0.5, pad + (target - vh * sc) * 0.5);
        sw.Scale(sc);
        sw.Translate(-vb.left, -vb.top);
    } else if (!Upp::IsNull(doc_sz) && doc_sz.cx > 0.0 && doc_sz.cy > 0.0) {
        const double sc = std::min(target / doc_sz.cx, target / doc_sz.cy);
        sw.Translate(pad + (target - doc_sz.cx * sc) * 0.5, pad + (target - doc_sz.cy * sc) * 0.5);
        sw.Scale(sc);
    } else {
        const Upp::Rectf bb = Upp::GetSVGBoundingBox(svg_cstr);
        if (Upp::IsNull(bb) || bb.GetWidth() <= 0.0 || bb.GetHeight() <= 0.0) return Upp::Image();
        const double sc = std::min(target / bb.GetWidth(), target / bb.GetHeight());
        sw.Translate(pad + (target - bb.GetWidth() * sc) * 0.5, pad + (target - bb.GetHeight() * sc) * 0.5);
        sw.Scale(sc);
        sw.Translate(-bb.left, -bb.top);
    }
    Upp::RenderSVG(sw, svg_cstr, ink);
    return Upp::Image(ib);
}

/** Convert bundled HTML change log into clean formatted plain text for offline DocEdit viewing. */
std::string html_changelog_to_plain_text(std::string_view html);

/** Return raw Win32 HWND on Windows, or nullptr on Linux/GTK3. */
inline void *native_window_handle(Upp::Ctrl &c) noexcept {
#ifdef PLATFORM_WIN32
    return c.GetHWND();
#else
    (void)c;
    return nullptr;
#endif
}

/** Return active display backend telemetry string for Settings / Diagnostics headers. */
inline std::string display_backend_summary_label() {
#ifdef PLATFORM_WIN32
    return "Win32 PerMonitorV2 (DWM)";
#else
    return Upp::Ctrl::IsWayland() ? "GTK3 / Wayland" : "GTK3 / X11";
#endif
}

/** Return platform-native default audio output stack summary banner. */
inline const char *default_audio_stack_banner() noexcept {
#ifdef PLATFORM_WIN32
    return "WASAPI / .7ZLAF V6 / FLAC / WAV / MP3 / M4A / OGG / OPUS";
#else
    return "ALSA / .7ZLAF V6 / FLAC / WAV / MP3 / M4A / OGG / OPUS";
#endif
}

/** Cross-platform file open dialog (Win32 COM IFileOpenDialog on Windows; themed Upp::FileSel on Linux). */
inline std::vector<std::string> pick_open_files_dialog(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_dir,
    const std::vector<zlaf::studio::platform::FileDialogFilter> &filters,
    bool allow_multi_select = false
) {
#ifdef PLATFORM_WIN32
    return zlaf::studio::platform::pick_open_files_win32(
        owner_hwnd, title, initial_dir, filters, allow_multi_select
    );
#else
    (void)owner_hwnd;
    Upp::FileSel fs;
    fs.Multi(allow_multi_select);
    if (!initial_dir.empty()) fs.ActiveDir(to_upp(initial_dir));
    for (const auto &f : filters) {
        std::string pat = f.pattern;
        for (char &ch : pat) {
            if (ch == ';') ch = ' ';
        }
        fs.Type(std::string(f.label).c_str(), pat.c_str());
    }
    if (filters.empty()) fs.AllFilesType();
    const std::string t(title);
    if (!fs.ExecuteOpen(t.empty() ? nullptr : t.c_str())) return {};
    std::vector<std::string> out;
    for (int i = 0; i < fs.GetCount(); ++i) {
        const std::string p = to_std(fs.GetFile(i));
        if (!p.empty()) out.push_back(p);
    }
    return out;
#endif
}

/** Cross-platform file save dialog (Win32 COM IFileSaveDialog on Windows; themed Upp::FileSel on Linux). */
inline std::string pick_save_file_dialog(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_path,
    std::string_view default_ext,
    const std::vector<zlaf::studio::platform::FileDialogFilter> &filters
) {
#ifdef PLATFORM_WIN32
    return zlaf::studio::platform::pick_save_file_win32(
        owner_hwnd, title, initial_path, default_ext, filters
    );
#else
    (void)owner_hwnd;
    Upp::FileSel fs;
    std::string def_ext(default_ext);
    if (!def_ext.empty() && def_ext.front() == '.') def_ext.erase(def_ext.begin());
    if (!def_ext.empty()) fs.DefaultExt(def_ext.c_str());
    for (const auto &f : filters) {
        std::string pat = f.pattern;
        for (char &ch : pat) {
            if (ch == ';') ch = ' ';
        }
        fs.Type(std::string(f.label).c_str(), pat.c_str());
    }
    if (!initial_path.empty()) {
        std::error_code ec;
        const auto fp = zlaf::studio::u8_to_path(initial_path);
        if (std::filesystem::is_directory(fp, ec)) {
            fs.ActiveDir(to_upp(initial_path));
        } else {
            fs.PreSelect(to_upp(initial_path));
        }
    }
    const std::string t(title);
    if (!fs.ExecuteSaveAs(t.empty() ? nullptr : t.c_str())) return {};
    return to_std(fs.Get());
#endif
}

/** Cross-platform directory picker dialog (Win32 COM FOS_PICKFOLDERS on Windows; Upp::FileSel on Linux). */
inline std::string pick_folder_dialog(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_dir
) {
#ifdef PLATFORM_WIN32
    return zlaf::studio::platform::pick_folder_win32(owner_hwnd, title, initial_dir);
#else
    (void)owner_hwnd;
    Upp::FileSel fs;
    if (!initial_dir.empty()) fs.ActiveDir(to_upp(initial_dir));
    const std::string t(title);
    if (!fs.ExecuteSelectDir(t.empty() ? nullptr : t.c_str())) return {};
    return to_std(fs.Get());
#endif
}

/** Return true when `dl` currently holds keyboard focus or owns the active open popup window. */
inline bool is_droplist_interacting(const Upp::DropList &dl) {
    if (dl.HasFocusDeep()) return true;
    Upp::Ctrl *fc = Upp::Ctrl::GetFocusCtrl();
    if (!fc) return false;
    Upp::Ctrl *top = fc->GetTopCtrl();
    if (top && top->IsPopUp()) {
        Upp::Ctrl *owner = top->GetOwnerCtrl();
        if (owner == &dl || (owner && dl.HasChildDeep(owner))) {
            return true;
        }
    }
    return false;
}

/**
 * Synchronize a DropList's `(key, label)` items without clearing or closing open popups when unchanged.
 * Returns true if the DropList's items or selected key were modified; false if already in sync or deferred.
 */
inline bool sync_droplist_if_changed(
    Upp::DropList &dl,
    const std::vector<std::pair<std::string, std::string>> &items,
    std::string_view desired_key,
    bool defer_if_interacting = true
) {
    bool same_items = (dl.GetCount() == static_cast<int>(items.size()));
    if (same_items) {
        for (size_t i = 0; i < items.size(); ++i) {
            if (to_std(dl.GetKey(static_cast<int>(i))) != items[i].first ||
                dl.GetValue(static_cast<int>(i)).ToString() != to_upp_display(items[i].second)) {
                same_items = false;
                break;
            }
        }
    }

    const bool interacting = defer_if_interacting && is_droplist_interacting(dl);
    if (same_items) {
        if (!interacting && to_std(dl.GetData()) != desired_key) {
            if (dl.HasKey(to_upp(desired_key))) {
                dl.SetData(to_upp(desired_key));
                return true;
            } else if (dl.GetCount() > 0 && dl.GetIndex() < 0) {
                dl.SetIndex(0);
                return true;
            }
        }
        return false;
    }

    if (interacting) {
        return false;
    }

    dl.Clear();
    for (const auto &[k, lbl] : items) {
        dl.Add(to_upp(k), to_upp_display(lbl));
    }
    if (dl.HasKey(to_upp(desired_key))) {
        dl.SetData(to_upp(desired_key));
    } else if (dl.GetCount() > 0) {
        dl.SetIndex(0);
    }
    return true;
}

} // namespace zlaf::upp
