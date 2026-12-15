#pragma once

#include "upp/zlaf_upp_common.hpp"
#include "upp/zlaf_upp_dialogs.hpp"
#include "upp/zlaf_upp_pages.hpp"

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::upp {

/**
 * Primary 7ZLAF Studio Desktop Window powered by Ultimate++ v2026.1 over C++23 zlaf_studio_logic.
 */
class UppStudioWindow : public Upp::TopWindow {
public:
    UppStudioWindow(
        zlaf::studio::SettingsStore *settings,
        bool disable_glass_cli = false,
        bool software_render_cli = false
    );
    ~UppStudioWindow() override;

    /* Page navigation & media ingestion */
    void select_page_index(int index);
    int current_page_index() const noexcept { return current_page_; }
    void open_paths(const std::vector<std::string> &paths, bool play_first);
    void open_mini_player();
    void open_full_screen();
    void open_about_dialog();
    void refresh_system_info();

    /* Introspection hooks for --self-test & --dump-screenshots */
    UppSettingsDialog &settings_dialog() noexcept { return *settings_dlg_; }
    UppMiniPlayerWindow &mini_player() noexcept { return *mini_player_; }
    UppFullScreenWindow &full_screen_player() noexcept { return *full_screen_; }
    UppDiscPage &disc_page() noexcept { return *disc_page_; }
    UppConversionPage &single_conversion_page() noexcept { return *single_conv_page_; }
    UppConversionPage &batch_conversion_page() noexcept { return *batch_conv_page_; }
    UppMetadataPage &metadata_page() noexcept { return *metadata_page_; }
    zlaf::studio::PlayerController &player_controller() noexcept { return player_; }
    Upp::DropList &cd_drive_combo() noexcept { return cd_drive_combo_; }
    void trigger_maintenance_polls_for_test() {
        on_playback_tick();
        if (disc_page_) disc_page_->poll_disc();
        device_poller_.rescan_async();
    }

    std::unique_ptr<UppAboutDialog> create_about_dialog_instance();
    std::unique_ptr<UppLicensesDialog> create_licenses_dialog_instance();
    std::unique_ptr<UppChangelogDialog> create_changelog_dialog_instance();

    /* Upp::TopWindow / Ctrl overrides */
    void Paint(Upp::Draw &w) override;
    void Layout() override;
    bool Key(Upp::dword key, int count) override;
    void DragAndDrop(Upp::Point p, Upp::PasteClip &d) override;
    void Close() override;
#ifdef PLATFORM_WIN32
    LRESULT WindowProc(UINT message, WPARAM wParam, LPARAM lParam) override;
#endif

private:
    enum TimerIds {
        TIMEID_PLAYBACK_TICK = Upp::TopWindow::TIMEID_COUNT + 1,
        TIMEID_SPECTRUM_60FPS,
        TIMEID_ENCODER_LOG_25HZ,
        TIMEID_DISC_POLL,
        TIMEID_AUDIO_HOTPLUG,
        TIMEID_STUDIO_COUNT
    };

    void ensure_win32_attached();
    void apply_appearance();
    void refresh_player_ui();
    void refresh_queue_views();
    void refresh_cd_player_card();
    void sync_equalizer_to_player();
    void update_spectrum_timer_state();
    void on_playback_tick();
    void on_spectrum_tick();
    void on_encoder_log_tick();
    void append_diagnostic_line(std::string_view category, std::string_view message);
    std::string export_diagnostics_log_now(bool append_line_only = false, std::string_view single_line = {});
    void handle_dropped_paths(const std::vector<std::string> &paths);
    void save_window_geometry_to_store();
    void restore_window_geometry_from_store();

    zlaf::studio::SettingsStore *settings_ = nullptr;
    bool disable_glass_cli_ = false;
    bool software_render_cli_ = false;
    bool win32_attached_ = false;
    bool syncing_transport_ = false;
    bool syncing_eq_ = false;
    bool spectrum_timer_armed_ = false;
    int current_page_ = 0;

    UppUiDispatcher dispatcher_;
    zlaf::studio::AudioQueue queue_;
    zlaf::studio::PlayerController player_;
    zlaf::studio::AudioDevicePoller device_poller_;
    zlaf::studio::platform::WinPlatformBridge win_bridge_;

    UppAeroPalette pal_ = UppAeroPalette::make(true, true, false);
    Upp::Image app_icon_img_;
    Upp::Image default_art_img_;
    zlaf::studio::RgbaImageBuffer default_art_rgba_;
    Upp::Image current_art_img_;
    zlaf::studio::RgbaImageBuffer current_art_rgba_;

    /* Header bar */
    HeaderLogoCtrl header_logo_;
    Upp::Label header_title_;
    Upp::Label header_subtitle_;
    Upp::Button header_settings_btn_;

    /* Top toolbar */
    std::array<Upp::Button, 6> top_tab_btns_;
    Upp::Button mini_player_btn_;
    Upp::Button full_screen_btn_;

    /* Left sidebar rail */
    std::array<Upp::Button, 6> nav_btns_;
    AeroCardPane sidebar_note_card_;
    Upp::Label sidebar_note_lbl_;

    /* Shared blurred-artwork Aero glass canvas */
    AeroGlassPane glass_canvas_;

    /* Page 0: Music Player */
    Upp::ParentCtrl player_page_;
    Upp::Label player_heading_;
    Upp::Label player_subheading_;

    AeroCardPane stage_card_;
    AlbumArtCtrl stage_art_;
    Upp::Label stage_title_;
    Upp::Label stage_artist_;
    Upp::Label stage_codec_;
    Upp::Label stage_metrics_;
    Upp::Button add_files_btn_;
    Upp::Button add_folder_btn_;
    Upp::Button artwork_tags_btn_;

    AeroCardPane cd_card_;
    Upp::Label cd_card_title_;
    Upp::Label cd_card_hint_;
    AlbumArtCtrl cd_card_icon_;
    Upp::Label cd_card_status_;
    Upp::DropList cd_drive_combo_;
    Upp::Button cd_refresh_btn_;
    Upp::Button cd_load_btn_;
    Upp::Button cd_play_btn_;
    Upp::Button cd_eject_btn_;

    AeroCardPane viz_card_;
    Upp::Label viz_title_;
    SpectrumPreviewCtrl spectrum_ctrl_;

    /* Page 0 Right Inspector */
    AeroCardPane now_card_;
    Upp::Label now_hdr_;
    Upp::Label now_track_lbl_;
    Upp::Label mini_queue_hdr_;
    Upp::ArrayCtrl mini_queue_list_;
    Upp::Label mini_queue_count_lbl_;
    Upp::Button mini_clear_queue_btn_;

    AeroCardPane out_card_;
    Upp::Label out_hdr_;
    Upp::Label out_status_lbl_;
    Upp::Label out_hint_lbl_;

    AeroCardPane eq_card_;
    Upp::Label eq_hdr_;
    Upp::Button eq_flat_btn_;
    Upp::Label eq_note_lbl_;
    std::array<AeroSliderCtrl, 10> eq_sliders_;
    std::array<Upp::Label, 10> eq_freq_lbls_;

    AeroCardPane activity_card_;
    Upp::Label activity_hdr_;
    AeroTerminalBox activity_box_;

    /* Page 1: Play Queue */
    AeroCardPane queue_page_;
    Upp::Label queue_heading_;
    Upp::Label queue_subheading_;
    Upp::Button queue_add_files_btn_;
    Upp::Button queue_add_folder_btn_;
    Upp::Button queue_remove_btn_;
    Upp::Button queue_clear_btn_;
    Upp::ArrayCtrl queue_table_;

    /* Pages 2..5 */
    std::unique_ptr<UppDiscPage> disc_page_;
    std::unique_ptr<UppConversionPage> single_conv_page_;
    std::unique_ptr<UppConversionPage> batch_conv_page_;
    std::unique_ptr<UppMetadataPage> metadata_page_;

    /* Cross-tab Diagnostics bar */
    AeroTerminalBox cross_diag_bar_;
    bool show_cross_diag_ = false;

    /* Bottom Transport Bar */
    AeroSliderCtrl seek_slider_;
    Upp::Label transport_track_lbl_;
    Upp::Label transport_time_lbl_;
    Upp::Button shuffle_btn_;
    Upp::Button prev_btn_;
    Upp::Button play_btn_;
    Upp::Button stop_btn_;
    Upp::Button next_btn_;
    Upp::Button loop_btn_;
    Upp::Label vol_lbl_;
    AeroSliderCtrl vol_slider_;
    Upp::Label status_line_lbl_;

    /* Auxiliary windows & diagnostics history */
    std::unique_ptr<UppSettingsDialog> settings_dlg_;
    std::unique_ptr<UppMiniPlayerWindow> mini_player_;
    std::unique_ptr<UppFullScreenWindow> full_screen_;

    std::vector<std::string> session_diagnostics_;
    std::vector<std::string> encoder_telemetry_lines_;
};

} // namespace zlaf::upp
