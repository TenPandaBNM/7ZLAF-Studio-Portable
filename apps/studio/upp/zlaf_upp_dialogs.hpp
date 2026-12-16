#pragma once

#include "upp/zlaf_upp_common.hpp"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::upp {

/** WASAPI / ALSA output routing & hardware inventory panel inside Settings > Playback. */
class UppPlaybackOutputPanel : public AeroCardPane {
public:
    UppPlaybackOutputPanel(
        zlaf::studio::PlayerController *player,
        zlaf::studio::SettingsStore *settings,
        std::function<bool(const char *)> get_toggle,
        std::function<void()> on_routing_updated = {}
    );

    void set_endpoints(const std::vector<zlaf::studio::AudioEndpointChoice> &endpoints);
    void refresh_devices_now();
    void sync_to_player();
    void update_status_text();
    void apply_theme(const UppAeroPalette &pal);

    Upp::DropList &device_combo() noexcept { return device_combo_; }
    void Layout() override;

private:
    zlaf::studio::PlayerController *player_ = nullptr;
    zlaf::studio::SettingsStore *settings_ = nullptr;
    std::function<bool(const char *)> get_toggle_;
    std::function<void()> on_routing_updated_;

    Upp::Label title_lbl_;
    Upp::DropList device_combo_;
    Upp::Button refresh_btn_;
    Upp::Label status_lbl_;

    std::vector<zlaf::studio::AudioEndpointChoice> endpoints_;
    bool updating_combo_ = false;
};

/** Local-only 1.00 - 10.00 V6 / Classic Encoder Benchmark panel inside Settings > Conversion. */
class UppEncoderBenchmarkPanel : public AeroCardPane {
public:
    UppEncoderBenchmarkPanel(
        zlaf::studio::PlayerController *player,
        zlaf::studio::SettingsStore *settings,
        std::function<void *()> owner_hwnd,
        std::function<std::string()> selected_backend,
        std::function<std::string()> selected_classic_profile
    );

    void update_buttons();
    void apply_theme(const UppAeroPalette &pal);
    void Layout() override;

private:
    void browse_audio();
    void browse_log_dir();
    void run_benchmark();

    zlaf::studio::PlayerController *player_ = nullptr;
    zlaf::studio::SettingsStore *settings_ = nullptr;
    std::function<void *()> owner_hwnd_;
    std::function<std::string()> selected_backend_;
    std::function<std::string()> selected_classic_profile_;

    Upp::Label title_lbl_;
    Upp::Label note_lbl_;
    Upp::Label src_lbl_;
    Upp::EditString src_edit_;
    Upp::Button src_browse_btn_;
    Upp::Button src_clear_btn_;

    Upp::Label log_lbl_;
    Upp::EditString log_dir_edit_;
    Upp::Button log_browse_btn_;

    Upp::Button run_btn_;
    Upp::Button cancel_btn_;
    Upp::Label score_lbl_;
    Upp::DocEdit report_view_;
};

/** Bundled open-source licence full-text viewer dialog. */
class UppLicensesDialog : public Upp::TopWindow {
public:
    explicit UppLicensesDialog(const UppAeroPalette &pal, const Upp::Image &app_icon = Upp::Image());

    int document_count() const { return selector_.GetCount(); }
    void select_document(int idx);
    int find_document_containing(std::string_view needle) const;
    std::string current_document_title() const;
    std::string current_document_text() const;

    void apply_theme(const UppAeroPalette &pal);
    void Paint(Upp::Draw &w) override;
    void Layout() override;

private:
    struct DocEntry {
        std::string title;
        std::string body;
    };

    UppAeroPalette pal_;
    std::vector<DocEntry> docs_;
    Upp::Label header_lbl_;
    Upp::DropList selector_;
    Upp::DocEdit text_view_;
    Upp::Button close_btn_;
};

/** Offline bundled master change log viewer dialog. */
class UppChangelogDialog : public Upp::TopWindow {
public:
    explicit UppChangelogDialog(const UppAeroPalette &pal, const Upp::Image &app_icon = Upp::Image());

    std::string plain_text() const { return to_std(text_view_.Get()); }
    void apply_theme(const UppAeroPalette &pal);
    void Paint(Upp::Draw &w) override;
    void Layout() override;

private:
    UppAeroPalette pal_;
    Upp::Label title_lbl_;
    Upp::DocEdit text_view_;
    Upp::Button close_btn_;
};

/** About 7ZLAF Studio dialog with full open-source licence summary, AI disclosure & preview history. */
class UppAboutDialog : public Upp::TopWindow {
public:
    UppAboutDialog(
        const UppAeroPalette &pal,
        const Upp::Image &app_icon,
        std::function<void()> on_open_licenses,
        std::function<void()> on_open_changelog
    );

    std::string license_summary_text() const { return license_summary_; }
    bool has_license_texts_button() const noexcept { return true; }

    void apply_theme(const UppAeroPalette &pal);
    void Paint(Upp::Draw &w) override;
    void Layout() override;

private:
    UppAeroPalette pal_;
    std::string license_summary_;
    std::function<void()> on_open_licenses_;
    std::function<void()> on_open_changelog_;

    HeaderLogoCtrl logo_;
    Upp::Label title_lbl_;
    Upp::Label runtime_lbl_;
    AeroCardPane license_card_;
    Upp::Label license_hdr_;
    Upp::Label license_lbl_;
    Upp::Label ai_hdr_;
    Upp::DocEdit ai_view_;
    Upp::Label changes_hdr_;
    Upp::DocEdit changes_view_;
    Upp::Button licenses_btn_;
    Upp::Button changelog_btn_;
    Upp::Button close_btn_;
};

/** 8-tab Settings dialog (Appearance, Playback, CD ripper, Conversion, Batch, Metadata, Diagnostics, System info). */
class UppSettingsDialog : public Upp::TopWindow {
public:
    struct Callbacks {
        std::function<void()> on_appearance_changed;
        std::function<void()> on_encoder_backend_changed;
        std::function<void(const std::string &, bool)> on_toggle_changed;
        std::function<void(bool)> on_cd_online_meta_changed;
        std::function<void()> on_open_about;
        std::function<void()> on_reset_settings;
        std::function<void()> on_clear_diagnostics;
        std::function<std::string()> on_export_diagnostics_now;
    };

    UppSettingsDialog(
        zlaf::studio::PlayerController *player,
        zlaf::studio::SettingsStore *settings,
        const Upp::Image &app_icon,
        bool disable_glass_cli,
        Callbacks callbacks
    );

    int tab_count() const noexcept { return 8; }
    int current_tab() const noexcept { return current_tab_; }
    void set_current_tab(int index);

    UppPlaybackOutputPanel &output_panel() noexcept { return output_panel_; }
    bool get_toggle(std::string_view key) const;
    void set_toggle(std::string_view key, bool val, bool fire_callback = true);
    Upp::Option *find_toggle_option(std::string_view key);

    bool cd_auto_online_metadata() const;
    std::string selected_encoder_backend() const;
    void reload_from_store();

    void refresh_system_info();
    void set_diagnostics_log_text(std::string_view session_log, std::string_view export_path);
    void set_encoder_telemetry_text(std::string_view enc_log);
    void update_job_buttons();
    void apply_theme(const UppAeroPalette &pal);

    /* Self-test introspection over all interactive controls */
    std::vector<Upp::Option *> all_checkboxes_on_tab(int tab_idx);
    std::vector<Upp::DropList *> all_combos_on_tab(int tab_idx);
    std::vector<AeroSliderCtrl *> all_sliders_on_tab(int tab_idx);
    void trigger_detect_system_info() { refresh_system_info(); }
    void trigger_clear_diagnostics();

    bool Key(Upp::dword key, int count) override;
    void Paint(Upp::Draw &w) override;
    void Layout() override;

private:
    void sync_appearance_labels();
    void update_encoder_budget_label();

    zlaf::studio::PlayerController *player_ = nullptr;
    zlaf::studio::SettingsStore *settings_ = nullptr;
    bool disable_glass_cli_ = false;
    Callbacks callbacks_;
    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);
    bool loading_store_ = false;
    int current_tab_ = 0;

    Upp::Label version_lbl_;
    Upp::Label runtime_lbl_;
    Upp::Label hint_lbl_;
    std::array<Upp::Button, 8> tab_btns_;
    std::array<AeroCardPane, 8> tab_pages_;

    /* Tab 0: Appearance */
    Upp::Label theme_lbl_;
    Upp::DropList theme_combo_;
    Upp::Option mica_chk_;
    Upp::Label mica_note_;
    Upp::Option alpha_chk_;
    Upp::Label opacity_lbl_;
    AeroSliderCtrl opacity_slider_;
    Upp::Label opacity_note_;
    Upp::Option shafts_chk_;
    Upp::Label shafts_lbl_;
    AeroSliderCtrl shafts_slider_;
    Upp::Label blur_lbl_;
    AeroSliderCtrl blur_slider_;
    Upp::Label edge_lbl_;
    AeroSliderCtrl edge_slider_;

    /* Legacy 31 toggles indexed by key (must precede subpanels whose callbacks query get_toggle) */
    struct ToggleBinding {
        int tab_index = 0;
        std::string key;
        bool default_val = false;
        std::unique_ptr<Upp::Option> ctrl;
    };
    std::vector<ToggleBinding> toggles_;

    /* Tab 1: Playback */
    UppPlaybackOutputPanel output_panel_;

    /* Tab 2: CD ripper */
    Upp::Option cd_online_meta_chk_;

    /* Tab 3: Conversion */
    Upp::Label encoder_mode_lbl_;
    Upp::DropList encoder_mode_combo_;
    Upp::Label encoder_budget_lbl_;
    UppEncoderBenchmarkPanel benchmark_panel_;

    /* Tab 6: Diagnostics */
    Upp::Button diag_clear_btn_;
    Upp::Button diag_export_btn_;
    Upp::Label diag_export_lbl_;
    Upp::Label diag_session_hdr_;
    Upp::DocEdit diag_session_view_;
    Upp::Label diag_encoder_hdr_;
    Upp::DocEdit diag_encoder_view_;

    /* Tab 7: System info */
    Upp::Button sysinfo_detect_btn_;
    Upp::Button sysinfo_copy_btn_;
    Upp::Label sysinfo_status_lbl_;
    Upp::DocEdit sysinfo_view_;

    /* Footer */
    Upp::Button about_btn_;
    Upp::Button reset_btn_;
    Upp::Button close_btn_;
};

/** 1:2 Portrait Mini Player window (min 240x480, default 320x640). */
class UppMiniPlayerWindow : public Upp::TopWindow {
public:
    UppMiniPlayerWindow(
        zlaf::studio::PlayerController *player,
        const Upp::Image &app_icon,
        std::function<void()> on_restore_main
    );

    void sync_state(
        const UppAeroPalette &pal,
        const Upp::Image &art_img,
        const zlaf::studio::RgbaImageBuffer *art_rgba,
        bool art_bg_enabled,
        bool aero_fx_enabled,
        bool disable_glass,
        int shaft_strength,
        int blur_px,
        int edge_strength
    );
    void refresh_transport();

    bool Key(Upp::dword key, int count) override;
    void Layout() override;

private:
    zlaf::studio::PlayerController *player_ = nullptr;
    std::function<void()> on_restore_main_;
    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);
    bool syncing_ = false;

    AeroGlassPane backdrop_;
    AeroCardPane stage_card_;
    AlbumArtCtrl art_ctrl_;
    Upp::Label title_lbl_;
    Upp::Label artist_lbl_;
    Upp::Label format_lbl_;

    AeroSliderCtrl seek_slider_;
    Upp::Label time_lbl_;

    Upp::Button prev_btn_;
    Upp::Button play_btn_;
    Upp::Button stop_btn_;
    Upp::Button next_btn_;
    Upp::Button shuffle_btn_;
    Upp::Button loop_btn_;
    Upp::Label vol_lbl_;
    AeroSliderCtrl vol_slider_;
    Upp::Button expand_btn_;
};

/** Frameless Full-Screen Now Playing stage with blurred artwork glass & 60 FPS spectrum. */
class UppFullScreenWindow : public Upp::TopWindow {
public:
    UppFullScreenWindow(
        zlaf::studio::PlayerController *player,
        const Upp::Image &app_icon,
        std::function<void()> on_exit_fullscreen
    );

    void sync_state(
        const UppAeroPalette &pal,
        const Upp::Image &art_img,
        const zlaf::studio::RgbaImageBuffer *art_rgba,
        bool art_bg_enabled,
        bool aero_fx_enabled,
        bool disable_glass,
        int shaft_strength,
        int blur_px,
        int edge_strength
    );
    void refresh_transport();
    void set_spectrum_levels(const std::array<int, 15> &levels);

    bool Key(Upp::dword key, int count) override;
    void Layout() override;

private:
    zlaf::studio::PlayerController *player_ = nullptr;
    std::function<void()> on_exit_fullscreen_;
    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);
    bool syncing_ = false;

    AeroGlassPane backdrop_;
    AeroCardPane stage_card_;
    AlbumArtCtrl art_ctrl_;
    Upp::Label title_lbl_;
    Upp::Label artist_lbl_;
    Upp::Label format_lbl_;
    Upp::Label metrics_lbl_;
    SpectrumPreviewCtrl spectrum_;

    AeroCardPane transport_card_;
    AeroSliderCtrl seek_slider_;
    Upp::Label time_lbl_;
    Upp::Button shuffle_btn_;
    Upp::Button prev_btn_;
    Upp::Button play_btn_;
    Upp::Button stop_btn_;
    Upp::Button next_btn_;
    Upp::Button loop_btn_;
    Upp::Label vol_lbl_;
    AeroSliderCtrl vol_slider_;
    Upp::Button exit_btn_;
};

/** First-Run Initial Setup window (used for --first-run-setup, fresh Linux parity tests, and screenshot 13). */
class UppFirstRunSetupDialog : public Upp::TopWindow {
public:
    explicit UppFirstRunSetupDialog(
        zlaf::studio::SettingsStore *settings,
        std::filesystem::path xdg_data_home_override = {},
        const Upp::Image &app_icon = Upp::Image()
    );

    Upp::EditString &output_dir_edit() noexcept { return output_edit_; }
    Upp::DropList &theme_combo() noexcept { return theme_combo_; }
    Upp::DropList &encoder_backend_combo() noexcept { return backend_combo_; }
    Upp::Option &cd_autoload_checkbox() noexcept { return cd_autoload_chk_; }
    Upp::Option &cd_online_checkbox() noexcept { return cd_online_chk_; }
    Upp::Option &xdg_integration_checkbox() noexcept { return xdg_chk_; }

    void apply_selected_settings();
    void apply_theme(const UppAeroPalette &pal);

    void Paint(Upp::Draw &w) override;
    void Layout() override;

private:
    zlaf::studio::SettingsStore *settings_ = nullptr;
    std::filesystem::path xdg_override_;
    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);

    HeaderLogoCtrl logo_;
    Upp::Label title_lbl_;
    Upp::Label subtitle_lbl_;
    AeroCardPane card_;

    Upp::Label output_lbl_;
    Upp::EditString output_edit_;
    Upp::Button browse_btn_;

    Upp::Label theme_lbl_;
    Upp::DropList theme_combo_;

    Upp::Label backend_lbl_;
    Upp::DropList backend_combo_;
    Upp::Label backend_note_;

    Upp::Option cd_autoload_chk_;
    Upp::Option cd_online_chk_;
    Upp::Option xdg_chk_;
    Upp::Label footer_note_;

    Upp::Button save_btn_;
};

} // namespace zlaf::upp
