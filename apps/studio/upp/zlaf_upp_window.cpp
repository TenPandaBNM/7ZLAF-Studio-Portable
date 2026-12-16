#include "upp/zlaf_upp_window.hpp"
#include "zlaf_upp_embedded_assets.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>

namespace zlaf::upp {

namespace {

constexpr std::array<const char *, 10> kEqFreqLabels = {
    "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"
};

constexpr std::array<const char *, 6> kTopToolbarLabels = {
    "Player", "Queue", "CD ripper", "Single track", "Batch converter", "Metadata"
};

constexpr std::array<const char *, 6> kNavRailLabels = {
    "Music player", "Play queue", "CD ripper", "Single track", "Batch converter", "Metadata"
};

const char *nav_page_svg_cstr(int idx) noexcept {
    switch (idx) {
    case 0: return assets::kSvgMusicPlayer_cstr();
    case 1: return assets::kSvgPlayQueue_cstr();
    case 2: return assets::kSvgCdRipper_cstr();
    case 3: return assets::kSvgSingleTrack_cstr();
    case 4: return assets::kSvgBatchConverter_cstr();
    case 5: return assets::kSvgMetadata_cstr();
    default: return assets::kSvgMusicPlayer_cstr();
    }
}

std::string format_mm_ss(double seconds) {
    const int total = std::max(0, static_cast<int>(std::lround(seconds)));
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return buf;
}

std::string classify_status_category(std::string_view msg) {
    if (msg.find("CD") != std::string_view::npos || msg.find("disc") != std::string_view::npos ||
        msg.find("CTDB") != std::string_view::npos || msg.find("Ripping") != std::string_view::npos) {
        return "cd";
    }
    if (msg.find("Batch") != std::string_view::npos || msg.find("batch") != std::string_view::npos) {
        return "batch";
    }
    if (msg.find("Encod") != std::string_view::npos || msg.find("Metadata") != std::string_view::npos ||
        msg.find("verified v5") != std::string_view::npos || msg.find("benchmark") != std::string_view::npos) {
        return "encoder";
    }
    return "player";
}

bool is_image_file_ext(std::string_view path) {
    return zlaf::studio::ascii_iends_with(path, ".png") ||
           zlaf::studio::ascii_iends_with(path, ".jpg") ||
           zlaf::studio::ascii_iends_with(path, ".jpeg") ||
           zlaf::studio::ascii_iends_with(path, ".webp") ||
           zlaf::studio::ascii_iends_with(path, ".bmp") ||
           zlaf::studio::ascii_iends_with(path, ".gif") ||
           zlaf::studio::ascii_iends_with(path, ".7zart");
}

} // namespace

UppStudioWindow::UppStudioWindow(
    zlaf::studio::SettingsStore *settings,
    bool disable_glass_cli,
    bool software_render_cli
)
    : settings_(settings)
    , disable_glass_cli_(disable_glass_cli)
    , software_render_cli_(software_render_cli)
    , player_(&queue_, &dispatcher_)
    , device_poller_(settings, &dispatcher_)
    , win_bridge_(&player_, &dispatcher_, [this](const std::string &msg) {
          append_diagnostic_line("player", msg);
      })
    , sidebar_note_card_(false)
    , stage_card_(true)
    , cd_card_(false)
    , viz_card_(false)
    , now_card_(false)
    , out_card_(false)
    , eq_card_(false)
    , activity_card_(false)
    , queue_page_(false)
    , seek_slider_(false)
    , vol_slider_(false) {
    Title(to_upp(std::string("7ZLAF Studio ") + zlaf::studio::kStudioVersion));
    Sizeable().Zoomable();
    SetMinSize(Upp::Size(860, 620));
    SetRect(0, 0, 1200, 800);

    /* Load embedded PNG assets */
    app_icon_img_ = decode_upp_image_from_bytes(assets::kAssetStudioIconPng_bytes());
    if (!app_icon_img_.IsEmpty()) {
        Icon(app_icon_img_);
        header_logo_.set_image(app_icon_img_);
    }

    const auto def_art_span = assets::kAssetDefaultAlbumArtPng_bytes();
    zlaf::studio::platform::decode_image_bytes_rgba(def_art_span, default_art_rgba_);
    default_art_img_ = !default_art_rgba_.empty()
                           ? rgba_to_upp_image(default_art_rgba_)
                           : decode_upp_image_from_bytes(def_art_span);
    current_art_rgba_ = default_art_rgba_;
    current_art_img_ = default_art_img_;
    win_bridge_.set_default_artwork_bytes(
        std::vector<uint8_t>(def_art_span.begin(), def_art_span.end())
    );

    /* Build Settings dialog first so PageSettingsAccess can query toggles & encoder backend */
    UppSettingsDialog::Callbacks scb;
    scb.on_appearance_changed = [this]() { apply_appearance(); };
    scb.on_encoder_backend_changed = [this]() {
        if (disc_page_) disc_page_->update_format_ui();
        if (single_conv_page_) single_conv_page_->refresh_encoder_notice();
        if (batch_conv_page_) batch_conv_page_->refresh_encoder_notice();
        if (metadata_page_) metadata_page_->refresh_encoder_version_labels(settings_dlg_->selected_encoder_backend());
    };
    scb.on_toggle_changed = [this](const std::string &key, bool val) {
        if (key == "eq_on_var") {
            sync_equalizer_to_player();
        } else if (key == "cd_auto_load_var") {
            if (disc_page_) disc_page_->on_auto_detect_toggled(val);
        } else if (key == "batch_override_tags_var" || key == "batch_embed_art_var" || key == "batch_sidecar_cover_art_var") {
            if (batch_conv_page_) batch_conv_page_->update_buttons();
        } else if (key == "embed_art_var" || key == "sidecar_cover_art_var") {
            if (single_conv_page_) single_conv_page_->update_buttons();
        } else if (key == "apply_tags_var" || key == "apply_art_var") {
            if (metadata_page_) metadata_page_->update_buttons();
        } else if (key == "output_routing" || key == "exclusive_var" || key == "cd_bitperfect_var" || key == "cd_use_c2_var") {
            refresh_player_ui();
        } else if (key.find("terminal_") == 0) {
            Layout();
            Refresh();
        }
    };
    scb.on_cd_online_meta_changed = [this](bool enabled) {
        if (disc_page_) disc_page_->on_auto_metadata_toggled(enabled);
    };
    scb.on_open_about = [this]() { open_about_dialog(); };
    scb.on_reset_settings = [this]() {
        if (settings_) {
            settings_->reset_preserving_setup_keys();
            settings_->save();
        }
        settings_dlg_->reload_from_store();
        for (auto &sl : eq_sliders_) sl.SetValueQuiet(0);
        sync_equalizer_to_player();
        apply_appearance();
        if (disc_page_) disc_page_->update_format_ui();
        if (single_conv_page_) single_conv_page_->refresh_encoder_notice();
        if (batch_conv_page_) batch_conv_page_->refresh_encoder_notice();
        append_diagnostic_line("player", "Settings reset to factory defaults.");
    };
    scb.on_clear_diagnostics = [this]() {
        session_diagnostics_.clear();
        encoder_telemetry_lines_.clear();
        show_cross_diag_ = false;
        Layout();
        Refresh();
    };
    scb.on_export_diagnostics_now = [this]() { return export_diagnostics_log_now(false); };

    settings_dlg_ = std::make_unique<UppSettingsDialog>(
        &player_,
        settings_,
        app_icon_img_,
        disable_glass_cli_,
        std::move(scb)
    );

    mini_player_ = std::make_unique<UppMiniPlayerWindow>(
        &player_,
        app_icon_img_,
        [this]() {
            if (!IsOpen()) OpenMain();
            SetForeground();
        }
    );
    full_screen_ = std::make_unique<UppFullScreenWindow>(
        &player_,
        app_icon_img_,
        [this]() { update_spectrum_timer_state(); }
    );

    /* Header & Toolbar */
    header_title_.SetLabel("7ZLAF Studio");
    header_subtitle_.SetLabel(to_upp(
        std::string(zlaf::studio::kStudioVersion) +
        " -- Parallel V6 encoding, metadata/artwork lookup and CD WAV/.7ZLAF ripping"
    ));
    header_settings_btn_.SetLabel("Settings");
    header_settings_btn_.WhenAction = [this]() {
        if (!settings_dlg_->IsOpen()) {
            settings_dlg_->Open(this);
        } else {
            settings_dlg_->SetForeground();
        }
    };
    Add(header_logo_);
    Add(header_title_);
    Add(header_subtitle_);
    Add(header_settings_btn_);

    for (int i = 0; i < 6; ++i) {
        top_tab_btns_[static_cast<size_t>(i)].SetLabel(kTopToolbarLabels[static_cast<size_t>(i)]);
        top_tab_btns_[static_cast<size_t>(i)].WhenAction = [this, i]() { select_page_index(i); };
        Add(top_tab_btns_[static_cast<size_t>(i)]);

        nav_btns_[static_cast<size_t>(i)].SetLabel(kNavRailLabels[static_cast<size_t>(i)]);
        nav_btns_[static_cast<size_t>(i)].WhenAction = [this, i]() { select_page_index(i); };
        Add(nav_btns_[static_cast<size_t>(i)]);
    }
    mini_player_btn_.SetLabel("Mini player");
    full_screen_btn_.SetLabel("Full screen");
    mini_player_btn_.WhenAction = [this]() { open_mini_player(); };
    full_screen_btn_.WhenAction = [this]() { open_full_screen(); };
    Add(mini_player_btn_);
    Add(full_screen_btn_);

    sidebar_note_lbl_.SetText(
        "Native C++23 Build\n"
        "Playback, direct CD, CTDB verify/repair, V6 conversion, metadata copy and diagnostics are connected."
    );
    sidebar_note_card_.Add(sidebar_note_lbl_);
    Add(sidebar_note_card_);

    /* Shared blurred-artwork glass canvas */
    Add(glass_canvas_);

    /* Page 0: Music Player */
    player_heading_.SetLabel("Music player");
    player_subheading_.SetLabel("A place for your music collection");
    player_page_.Add(player_heading_);
    player_page_.Add(player_subheading_);

    stage_art_.set_image(default_art_img_);
    stage_title_.SetLabel("No track loaded");
    stage_artist_.SetLabel("Open an audio file, folder, or audio CD to begin");
    stage_codec_.SetLabel(default_audio_stack_banner());
    stage_metrics_.SetLabel("");
    add_files_btn_.SetLabel("Add audio files");
    add_folder_btn_.SetLabel("Add folder");
    artwork_tags_btn_.SetLabel("Artwork && tags");

    add_files_btn_.WhenAction = [this]() {
        const auto files = pick_open_files_dialog(
            native_window_handle(*this),
            "Add audio files to queue",
            zlaf::studio::default_music_folder(),
            {{"Audio files", "*.7zlaf;*.wav;*.flac;*.mp3;*.m4a;*.aac;*.ogg;*.opus;*.wma;*.aiff;*.aif"},
             {"All files", "*.*"}},
            true
        );
        if (!files.empty()) open_paths(files, !player_.has_loaded_track());
    };
    add_folder_btn_.WhenAction = [this]() {
        const std::string dir = pick_folder_dialog(
            native_window_handle(*this),
            "Add folder of audio tracks",
            zlaf::studio::default_music_folder()
        );
        if (!dir.empty()) open_paths({dir}, !player_.has_loaded_track());
    };
    artwork_tags_btn_.WhenAction = [this]() {
        if (player_.has_loaded_track() && !player_.current_item().is_cd_track) {
            const std::string p = player_.current_item().file_path;
            if (zlaf::studio::ascii_iends_with(p, ".7zlaf")) {
                metadata_page_->load_source(p);
                select_page_index(5);
                return;
            }
            single_conv_page_->set_source_path(p);
            select_page_index(3);
            return;
        }
        select_page_index(5);
    };

    stage_card_.Add(stage_art_);
    stage_card_.Add(stage_title_);
    stage_card_.Add(stage_artist_);
    stage_card_.Add(stage_codec_);
    stage_card_.Add(stage_metrics_);
    stage_card_.Add(add_files_btn_);
    stage_card_.Add(add_folder_btn_);
    stage_card_.Add(artwork_tags_btn_);
    player_page_.Add(stage_card_);

    /* CD playback quick card */
    cd_card_title_.SetLabel("CD playback");
    cd_card_hint_.SetLabel("Settings > Playback > CD playback");
    cd_card_icon_.set_image(default_art_img_);
    cd_card_status_.SetLabel("No audio CD loaded.");
    cd_refresh_btn_.SetLabel("Refresh drives");
    cd_load_btn_.SetLabel("Load CD");
    cd_play_btn_.SetLabel("Play CD");
    cd_eject_btn_.SetLabel("Eject");

    cd_drive_combo_.WhenAction = [this]() {
        if (disc_page_) disc_page_->select_drive(to_std(cd_drive_combo_.GetData()));
    };
    cd_refresh_btn_.WhenAction = [this]() {
        if (disc_page_) disc_page_->refresh_drives();
        refresh_cd_player_card();
    };
    cd_load_btn_.WhenAction = [this]() {
        if (disc_page_) disc_page_->load_or_play_from_player(false);
    };
    cd_play_btn_.WhenAction = [this]() {
        if (disc_page_) disc_page_->load_or_play_from_player(true);
    };
    cd_eject_btn_.WhenAction = [this]() {
        if (disc_page_) disc_page_->eject();
    };

    cd_card_.Add(cd_card_title_);
    cd_card_.Add(cd_card_hint_);
    cd_card_.Add(cd_card_icon_);
    cd_card_.Add(cd_card_status_);
    cd_card_.Add(cd_drive_combo_);
    cd_card_.Add(cd_refresh_btn_);
    cd_card_.Add(cd_load_btn_);
    cd_card_.Add(cd_play_btn_);
    cd_card_.Add(cd_eject_btn_);
    player_page_.Add(cd_card_);

    /* Visualizer card */
    viz_title_.SetLabel("Visualizer");
    viz_card_.Add(viz_title_);
    viz_card_.Add(spectrum_ctrl_);
    player_page_.Add(viz_card_);

    /* Right inspector cards */
    now_hdr_.SetLabel("Now playing");
    now_track_lbl_.SetLabel("Stopped");
    mini_queue_hdr_.SetLabel("Play queue");
    mini_queue_list_.NoHeader();
    mini_queue_list_.AddColumn("Track");
    mini_queue_list_.WhenLeftDouble = [this]() {
        const int row = mini_queue_list_.GetCursor();
        if (row >= 0 && row < static_cast<int>(queue_.items.size())) {
            player_.play_index(row);
        }
    };
    mini_queue_count_lbl_.SetLabel("0 queued tracks");
    mini_clear_queue_btn_.SetLabel("Clear queue");
    mini_clear_queue_btn_.WhenAction = [this]() {
        player_.stop();
        queue_.clear();
        player_.queue_changed();
        refresh_queue_views();
        refresh_player_ui();
    };
    now_card_.Add(now_hdr_);
    now_card_.Add(now_track_lbl_);
    now_card_.Add(mini_queue_hdr_);
    now_card_.Add(mini_queue_list_);
    now_card_.Add(mini_queue_count_lbl_);
    now_card_.Add(mini_clear_queue_btn_);
    player_page_.Add(now_card_);

    out_hdr_.SetText("Output");
    out_status_lbl_.SetText(to_upp(player_.last_output_status()));
    out_hint_lbl_.SetText("Output selection: Settings > Playback");
    out_card_.Add(out_hdr_);
    out_card_.Add(out_status_lbl_);
    out_card_.Add(out_hint_lbl_);
    player_page_.Add(out_card_);

    eq_hdr_.SetText("Equalizer");
    eq_flat_btn_.SetLabel("Flat");
    eq_note_lbl_.SetText("Shared output only; bypassed in bit-perfect and direct CD DSP-bypass modes.");
    eq_card_.Add(eq_hdr_);
    eq_card_.Add(eq_flat_btn_);
    eq_card_.Add(eq_note_lbl_);
    for (size_t i = 0; i < 10; ++i) {
        eq_sliders_[i].set_vertical(true);
        eq_sliders_[i].SetRange(-12, 12);
        const int saved_db = settings_
                                 ? std::clamp(settings_->get_int("equalizer/band_" + std::to_string(i), 0), -12, 12)
                                 : 0;
        eq_sliders_[i].SetValueQuiet(saved_db);
        eq_sliders_[i].WhenAction = [this, i]() {
            if (syncing_eq_) return;
            if (settings_) {
                settings_->set_int("equalizer/band_" + std::to_string(i), eq_sliders_[i].value());
                settings_->save();
            }
            sync_equalizer_to_player();
        };
        eq_freq_lbls_[i].SetLabel(kEqFreqLabels[i]);
        eq_freq_lbls_[i].SetAlign(Upp::ALIGN_CENTER);
        eq_card_.Add(eq_sliders_[i]);
        eq_card_.Add(eq_freq_lbls_[i]);
    }
    eq_flat_btn_.WhenAction = [this]() {
        syncing_eq_ = true;
        for (size_t i = 0; i < 10; ++i) {
            eq_sliders_[i].SetValueQuiet(0);
            if (settings_) settings_->set_int("equalizer/band_" + std::to_string(i), 0);
        }
        if (settings_) settings_->save();
        syncing_eq_ = false;
        sync_equalizer_to_player();
    };
    player_page_.Add(eq_card_);

    activity_hdr_.SetLabel("Activity");
    activity_box_.set_text("Ready.");
    activity_card_.Add(activity_hdr_);
    activity_card_.Add(activity_box_);
    player_page_.Add(activity_card_);

    glass_canvas_.Add(player_page_);

    /* Page 1: Play Queue (virtualized ArrayCtrl) */
    queue_heading_.SetLabel("Play queue");
    queue_subheading_.SetLabel("Double-click a track to play");
    queue_add_files_btn_.SetLabel("Add files...");
    queue_add_folder_btn_.SetLabel("Add folder...");
    queue_remove_btn_.SetLabel("Remove");
    queue_clear_btn_.SetLabel("Clear queue");

    queue_table_.MultiSelect();
    queue_table_.AddColumn("#", 42);
    queue_table_.AddColumn("File", 320);
    queue_table_.AddColumn("Artist", 190);
    queue_table_.AddColumn("Album", 190);
    queue_table_.AddColumn("Length", 80);
    queue_table_.WhenLeftDouble = [this]() {
        const int row = queue_table_.GetCursor();
        if (row >= 0 && row < static_cast<int>(queue_.items.size())) {
            player_.play_index(row);
        }
    };

    queue_add_files_btn_.WhenAction = add_files_btn_.WhenAction;
    queue_add_folder_btn_.WhenAction = add_folder_btn_.WhenAction;
    queue_remove_btn_.WhenAction = [this]() {
        std::vector<int> sel;
        for (int i = 0; i < queue_table_.GetCount(); ++i) {
            if (queue_table_.IsSelected(i)) sel.push_back(i);
        }
        if (sel.empty() && queue_table_.IsCursor()) {
            sel.push_back(queue_table_.GetCursor());
        }
        if (!sel.empty()) {
            queue_.remove_rows(std::move(sel));
            player_.queue_changed();
            refresh_queue_views();
            refresh_player_ui();
        }
    };
    queue_clear_btn_.WhenAction = mini_clear_queue_btn_.WhenAction;

    queue_page_.Add(queue_heading_);
    queue_page_.Add(queue_subheading_);
    queue_page_.Add(queue_add_files_btn_);
    queue_page_.Add(queue_add_folder_btn_);
    queue_page_.Add(queue_remove_btn_);
    queue_page_.Add(queue_clear_btn_);
    queue_page_.Add(queue_table_);
    glass_canvas_.Add(queue_page_);

    /* PageSettingsAccess shared across CD Ripper, Single Track, Batch Converter & Metadata pages */
    PageSettingsAccess access;
    access.store = settings_;
    access.owner_hwnd = [this]() -> void * { return native_window_handle(*this); };
    access.selected_encoder_backend = [this]() { return settings_dlg_->selected_encoder_backend(); };
    access.get_toggle = [this](const char *k) { return settings_dlg_->get_toggle(k); };
    access.set_toggle = [this](const char *k, bool v) { settings_dlg_->set_toggle(k, v, true); };
    access.cd_auto_online_metadata = [this]() { return settings_dlg_->cd_auto_online_metadata(); };
    access.set_taskbar_progress = [this](uint64_t done, uint64_t total, bool active) {
        win_bridge_.set_taskbar_progress(done, total, active, active && total == 0, false);
    };

    auto add_to_queue_fn = [this](const std::vector<std::string> &paths) {
        if (queue_.add_files(paths) > 0) {
            player_.queue_changed();
            refresh_queue_views();
            refresh_player_ui();
        }
    };

    disc_page_ = std::make_unique<UppDiscPage>(
        &player_,
        access,
        add_to_queue_fn,
        [this](
            const zlaf::studio::CdDiscToc &toc,
            const zlaf::studio::OnlineMetadataCandidate *meta,
            const std::vector<uint8_t> &art
        ) {
            queue_.sync_cd_disc_tracks(toc, meta, art, false);
            player_.queue_changed();
            refresh_queue_views();
            const std::string dev = zlaf::studio::normalize_optical_device_id(toc.device);
            for (size_t i = 0; i < queue_.items.size(); ++i) {
                if (queue_.items[i].is_cd_track &&
                    zlaf::studio::normalize_optical_device_id(queue_.items[i].cd_device) == dev) {
                    player_.play_index(static_cast<int>(i));
                    break;
                }
            }
        },
        [this](
            const zlaf::studio::CdDiscToc &toc,
            const zlaf::studio::OnlineMetadataCandidate *meta,
            const std::vector<uint8_t> &art,
            bool only_if_present
        ) {
            const size_t before_sz = queue_.items.size();
            const auto updated = queue_.sync_cd_disc_tracks(toc, meta, art, only_if_present);
            if (!updated.empty() || queue_.items.size() != before_sz) {
                if (queue_.items.size() != before_sz) {
                    player_.queue_changed();
                }
                refresh_queue_views();
                refresh_player_ui();
            }
        },
        [this](const std::string &dev) {
            if (queue_.remove_cd_tracks(dev)) {
                player_.queue_changed();
                refresh_queue_views();
                refresh_player_ui();
            }
        },
        [this]() { refresh_cd_player_card(); }
    );
    glass_canvas_.Add(*disc_page_);

    single_conv_page_ = std::make_unique<UppConversionPage>(&player_, false, access, add_to_queue_fn);
    batch_conv_page_ = std::make_unique<UppConversionPage>(&player_, true, access, add_to_queue_fn);
    metadata_page_ = std::make_unique<UppMetadataPage>(&player_, access);
    glass_canvas_.Add(*single_conv_page_);
    glass_canvas_.Add(*batch_conv_page_);
    glass_canvas_.Add(*metadata_page_);

    /* Cross-tab diagnostics bar */
    Add(cross_diag_bar_);
    cross_diag_bar_.Hide();

    /* Bottom Transport Bar */
    seek_slider_.SetRange(0, 1000);
    vol_slider_.SetRange(0, 100);
    const int init_vol = settings_ ? std::clamp(settings_->get_int("playback/volume_pct", 70), 0, 100) : 70;
    player_.set_volume_percent(init_vol);
    vol_slider_.SetValueQuiet(init_vol);

    transport_track_lbl_.SetLabel("No track loaded");
    transport_time_lbl_.SetLabel("0:00 / 0:00");
    transport_time_lbl_.SetAlign(Upp::ALIGN_RIGHT);
    shuffle_btn_.SetLabel("Shuffle: Off");
    prev_btn_.SetLabel("");
    prev_btn_.Tip("Previous track");
    play_btn_.SetLabel("Play");
    stop_btn_.SetLabel("Stop");
    next_btn_.SetLabel("");
    next_btn_.Tip("Next track");
    loop_btn_.SetLabel("Loop: Off");
    vol_lbl_.SetLabel("Volume");
    status_line_lbl_.SetLabel("Playback stopped.");

    seek_slider_.WhenAction = [this]() {
        if (syncing_transport_ || !player_.has_loaded_track()) return;
        const double dur = std::max(0.0, player_.duration_seconds());
        player_.seek_seconds(static_cast<int>(std::lround((seek_slider_.value() / 1000.0) * dur)));
    };
    vol_slider_.WhenAction = [this]() {
        if (syncing_transport_) return;
        player_.set_volume_percent(vol_slider_.value());
        if (settings_) {
            settings_->set_int("playback/volume_pct", vol_slider_.value());
            settings_->save();
        }
    };
    shuffle_btn_.WhenAction = [this]() { player_.toggle_shuffle(); };
    prev_btn_.WhenAction = [this]() { player_.skip(-1); };
    play_btn_.WhenAction = [this]() {
        if (!player_.has_loaded_track() && !queue_.items.empty()) {
            player_.play_index(0);
        } else {
            player_.toggle_play_pause();
        }
    };
    stop_btn_.WhenAction = [this]() { player_.stop(); };
    next_btn_.WhenAction = [this]() { player_.skip(1); };
    loop_btn_.WhenAction = [this]() { player_.cycle_loop_mode(); };

    Add(seek_slider_);
    Add(transport_track_lbl_);
    Add(transport_time_lbl_);
    Add(shuffle_btn_);
    Add(prev_btn_);
    Add(play_btn_);
    Add(stop_btn_);
    Add(next_btn_);
    Add(loop_btn_);
    Add(vol_lbl_);
    Add(vol_slider_);
    Add(status_line_lbl_);

    /* PlayerController & AudioDevicePoller callbacks */
    zlaf::studio::PlayerCallbacks pcb;
    pcb.on_changed = [this]() {
        refresh_player_ui();
        refresh_cd_player_card();
        update_spectrum_timer_state();
        if (disc_page_) disc_page_->update_buttons();
        if (single_conv_page_) single_conv_page_->update_buttons();
        if (batch_conv_page_) batch_conv_page_->update_buttons();
        if (metadata_page_) metadata_page_->update_buttons();
        if (settings_dlg_) settings_dlg_->update_job_buttons();
        win_bridge_.refresh();
    };
    pcb.on_status = [this](const std::string &msg) {
        set_plain_label(status_line_lbl_, msg);
        activity_box_.set_text(to_upp_display(msg));
        append_diagnostic_line(classify_status_category(msg), msg);
    };
    pcb.on_job_failed = [this](const std::string &msg) {
        const std::string full = "Operation failed: " + msg;
        set_plain_label(status_line_lbl_, full);
        activity_box_.set_text(to_upp_display(full));
        append_diagnostic_line(classify_status_category(msg), full);
        win_bridge_.set_taskbar_progress(0, 0, false, false, false);
    };
    pcb.on_track_loaded = [this](const zlaf::studio::QueueItem &, const zlaf::studio::TrackMetadataInfo &meta) {
        zlaf::studio::RgbaImageBuffer decoded;
        if (!meta.art_bytes.empty() &&
            zlaf::studio::platform::decode_image_bytes_rgba(meta.art_bytes, decoded) &&
            !decoded.empty()) {
            current_art_rgba_ = std::move(decoded);
            current_art_img_ = rgba_to_upp_image(current_art_rgba_);
        } else {
            current_art_rgba_ = default_art_rgba_;
            current_art_img_ = default_art_img_;
        }
        stage_art_.set_image(current_art_img_);
        apply_appearance();
        refresh_player_ui();
        win_bridge_.on_track_loaded();
    };
    player_.set_callbacks(std::move(pcb));

    device_poller_.set_callbacks(
        [this](const std::vector<zlaf::studio::AudioEndpointChoice> &eps) {
            if (settings_dlg_) settings_dlg_->output_panel().set_endpoints(eps);
            set_plain_label(out_status_lbl_, player_.last_output_status());
        },
        [this](const zlaf::studio::AudioEndpointChoice &added) {
            append_diagnostic_line(
                "player",
                "Audio output device connected: " + added.name + " (adjust output under Settings > Playback)"
            );
        }
    );

    sync_equalizer_to_player();
    restore_window_geometry_from_store();
    apply_appearance();
    refresh_cd_player_card();
    refresh_queue_views();
    refresh_player_ui();
    select_page_index(0);

    /* Arm low-frequency UI maintenance timers (60 FPS spectrum stays disarmed until active playback!) */
    SetTimeCallback(-100, [this]() { on_playback_tick(); }, TIMEID_PLAYBACK_TICK);
    SetTimeCallback(-40, [this]() { on_encoder_log_tick(); }, TIMEID_ENCODER_LOG_25HZ);
    SetTimeCallback(-5000, [this]() {
        if (disc_page_) disc_page_->poll_disc();
    }, TIMEID_DISC_POLL);
    SetTimeCallback(-6000, [this]() {
        device_poller_.rescan_async();
    }, TIMEID_AUDIO_HOTPLUG);
}

UppStudioWindow::~UppStudioWindow() {
    KillTimeCallback(TIMEID_PLAYBACK_TICK);
    KillTimeCallback(TIMEID_SPECTRUM_60FPS);
    KillTimeCallback(TIMEID_ENCODER_LOG_25HZ);
    KillTimeCallback(TIMEID_DISC_POLL);
    KillTimeCallback(TIMEID_AUDIO_HOTPLUG);
    device_poller_.stop();
    win_bridge_.close();
    player_.shutdown();
}

void UppStudioWindow::Close() {
    save_window_geometry_to_store();
    KillTimeCallback(TIMEID_SPECTRUM_60FPS);
    spectrum_timer_armed_ = false;
    if (settings_dlg_ && settings_dlg_->IsOpen()) settings_dlg_->Close();
    if (mini_player_ && mini_player_->IsOpen()) mini_player_->Close();
    if (full_screen_ && full_screen_->IsOpen()) full_screen_->Close();
    device_poller_.stop();
    win_bridge_.close();
    player_.shutdown();
    Upp::TopWindow::Close();
}

void UppStudioWindow::ensure_win32_attached() {
#ifdef PLATFORM_WIN32
    void *hwnd = GetHWND();
    if (!hwnd) return;
    if (!win32_attached_) {
        win32_attached_ = true;
        zlaf::studio::platform::enable_win32_file_drop(hwnd, true);
        win_bridge_.attach(hwnd);
        apply_appearance();
    }
#endif
}

void UppStudioWindow::select_page_index(int index) {
    current_page_ = std::clamp(index, 0, 5);
    player_page_.Show(current_page_ == 0);
    queue_page_.Show(current_page_ == 1);
    if (disc_page_) disc_page_->Show(current_page_ == 2);
    if (single_conv_page_) single_conv_page_->Show(current_page_ == 3);
    if (batch_conv_page_) batch_conv_page_->Show(current_page_ == 4);
    if (metadata_page_) metadata_page_->Show(current_page_ == 5);

    for (int i = 0; i < 6; ++i) {
        const bool active = (i == current_page_);
        const Upp::Color nav_ink = active ? pal_.accent : pal_.text_primary;
        const Upp::Image nav_ico = render_svg_icon_transparent(nav_page_svg_cstr(i), 14, nav_ink);
        top_tab_btns_[static_cast<size_t>(i)].SetFont(active ? Upp::StdFont(11).Bold() : Upp::StdFont(11));
        top_tab_btns_[static_cast<size_t>(i)].SetImage(nav_ico);
        nav_btns_[static_cast<size_t>(i)].SetFont(active ? Upp::StdFont(11).Bold() : Upp::StdFont(11));
        nav_btns_[static_cast<size_t>(i)].SetImage(nav_ico);
    }
    update_spectrum_timer_state();
    Layout();
    Refresh();
}

void UppStudioWindow::open_paths(const std::vector<std::string> &paths, bool play_first) {
    if (paths.empty()) return;
    const size_t before_count = queue_.items.size();
    const bool was_empty = queue_.items.empty();

    for (const std::string &raw : paths) {
        if (raw.empty()) continue;
        std::error_code ec;
        const auto fp = zlaf::studio::u8_to_path(raw);
        if (std::filesystem::is_directory(fp, ec)) {
            queue_.add_folder(raw, true);
        } else if (std::filesystem::is_regular_file(fp, ec)) {
            queue_.add_files({raw});
            if (was_empty && paths.size() == 1 && settings_dlg_ &&
                settings_dlg_->get_toggle("autoload_sibling_folder_var")) {
                const auto parent = fp.parent_path();
                if (!parent.empty()) {
                    queue_.add_folder(zlaf::studio::path_to_u8(parent), false);
                }
            }
        }
    }

    if (queue_.items.size() != before_count) {
        player_.queue_changed();
        refresh_queue_views();
        if (play_first) {
            player_.play_index(static_cast<int>(before_count));
        } else if (!player_.has_loaded_track() && !queue_.items.empty()) {
            /* Preview first added track tags/artwork in stage even when queued stopped */
            const auto &first = queue_.items[before_count];
            if (!first.is_cd_track) {
                auto meta = zlaf::studio::inspect_audio_tags_and_art(first.file_path);
                zlaf::studio::resolve_sidecar_7zart_artwork(first.file_path, meta, true);
                zlaf::studio::enrich_track_file_metrics(meta, first.file_path);
                std::string t = meta.tag_value("title");
                if (t.empty()) t = first.display_name();
                std::string a = meta.tag_value("artist");
                const std::string al = meta.tag_value("album");
                if (!a.empty() && !al.empty()) a += " -- " + al;
                else if (a.empty()) a = al;
                set_plain_label(stage_title_, t);
                set_plain_label(stage_artist_, a.empty() ? "Queued (ready to play)" : a);
                set_plain_label(stage_codec_, zlaf::studio::format_track_codec_line(
                    meta,
                    zlaf::studio::ascii_iends_with(first.file_path, ".7zlaf")
                ));
                set_plain_label(stage_metrics_, zlaf::studio::format_track_size_metrics(meta));
                zlaf::studio::RgbaImageBuffer decoded;
                if (!meta.art_bytes.empty() &&
                    zlaf::studio::platform::decode_image_bytes_rgba(meta.art_bytes, decoded) &&
                    !decoded.empty()) {
                    current_art_rgba_ = std::move(decoded);
                    current_art_img_ = rgba_to_upp_image(current_art_rgba_);
                    stage_art_.set_image(current_art_img_);
                    apply_appearance();
                }
            }
        }
        refresh_player_ui();
    }
}

void UppStudioWindow::open_mini_player() {
    if (!mini_player_) return;
    apply_appearance();
    if (!mini_player_->IsOpen()) {
        mini_player_->Open(this);
    } else {
        mini_player_->SetForeground();
    }
}

void UppStudioWindow::open_full_screen() {
    if (!full_screen_) return;
    apply_appearance();
    const auto mons = zlaf::studio::platform::enumerate_win32_monitors();
    if (!mons.empty()) {
        full_screen_->SetRect(mons[0].x, mons[0].y, mons[0].width, mons[0].height);
    } else {
        const Upp::Rect wa = Upp::Ctrl::GetWorkArea();
        if (!wa.IsEmpty()) full_screen_->SetRect(wa);
    }
    if (!full_screen_->IsOpen()) {
        full_screen_->Open(this);
#ifndef PLATFORM_WIN32
        full_screen_->FullScreen(true);
#endif
    } else {
        full_screen_->SetForeground();
    }
    update_spectrum_timer_state();
}

void UppStudioWindow::open_about_dialog() {
    auto dlg = create_about_dialog_instance();
    dlg->Run();
}

std::unique_ptr<UppAboutDialog> UppStudioWindow::create_about_dialog_instance() {
    return std::make_unique<UppAboutDialog>(
        pal_,
        app_icon_img_,
        [this]() {
            auto lic = create_licenses_dialog_instance();
            lic->Run();
        },
        [this]() {
            append_diagnostic_line("changelog", "Opened bundled offline full master change log.");
            auto clog = create_changelog_dialog_instance();
            clog->Run();
        }
    );
}

std::unique_ptr<UppLicensesDialog> UppStudioWindow::create_licenses_dialog_instance() {
    return std::make_unique<UppLicensesDialog>(pal_, app_icon_img_);
}

std::unique_ptr<UppChangelogDialog> UppStudioWindow::create_changelog_dialog_instance() {
    return std::make_unique<UppChangelogDialog>(pal_, app_icon_img_);
}

void UppStudioWindow::refresh_system_info() {
    if (settings_dlg_) settings_dlg_->refresh_system_info();
}

void UppStudioWindow::apply_appearance() {
    const bool hc = zlaf::studio::platform::is_windows_high_contrast();
    const std::string theme_pref = settings_ ? settings_->get_string("appearance/theme", "system") : "system";
    const bool dark = (theme_pref == "dark") ||
                      (theme_pref != "light" && zlaf::studio::platform::is_windows_dark_app_theme());
    const bool win7_gloss = settings_dlg_ ? settings_dlg_->get_toggle("aero_theme_var") : true;
    const bool art_bg = settings_dlg_ ? settings_dlg_->get_toggle("aero_art_bg_var") : true;
    const bool aero_fx = settings_dlg_ ? settings_dlg_->get_toggle("aero_fx_var") : true;
    const bool disable_glass = disable_glass_cli_ || software_render_cli_ || hc;

    const bool shafts_on = settings_ ? settings_->get_bool("appearance/aero_light_shafts", true) : true;
    const int shaft_strength = shafts_on
                                   ? (settings_ ? std::clamp(settings_->get_int("appearance/light_shaft_strength", 55), 0, 100) : 55)
                                   : 0;
    const int blur_px = settings_ ? std::clamp(settings_->get_int("appearance/glass_blur_px", 8), 0, 20) : 8;
    const int edge_pct = settings_ ? std::clamp(settings_->get_int("appearance/edge_refraction", 60), 0, 100) : 60;

    pal_ = UppAeroPalette::make(dark, win7_gloss, hc);
    apply_upp_chameleon_palette(pal_);

    /* Apply Win32 DWM dark title bar, Mica frame, and optional layered alpha */
    if (void *hwnd = native_window_handle(*this)) {
        const bool mica_on = !disable_glass && zlaf::studio::platform::windows_mica_supported() &&
                             (settings_ ? settings_->get_bool("appearance/windows_mica", true) : true);
        const bool alpha_on = !disable_glass &&
                              (settings_ ? settings_->get_bool("appearance/window_transparency", false) : false);
        const int opacity_pct = settings_ ? std::clamp(settings_->get_int("appearance/window_opacity", 94), 60, 100) : 94;
        zlaf::studio::platform::apply_win32_window_chrome(hwnd, dark, mica_on, alpha_on, opacity_pct);
    }

    glass_canvas_.configure(
        pal_,
        art_bg,
        aero_fx,
        disable_glass,
        shaft_strength,
        blur_px,
        edge_pct,
        &current_art_rgba_
    );

    header_title_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(13).Bold());
    header_subtitle_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    sidebar_note_card_.set_palette(pal_);
    sidebar_note_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(9));

    player_heading_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(18).Bold());
    player_subheading_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(11));

    stage_card_.set_palette(pal_);
    const Upp::Color stage_fg = pal_.high_contrast ? pal_.text_primary : Upp::Color(0xf0, 0xf8, 0xff);
    const Upp::Color stage_sub = pal_.high_contrast ? pal_.text_muted : Upp::Color(0xb6, 0xd8, 0xec);
    stage_title_.SetInk(stage_fg).SetFont(Upp::StdFont(16).Bold());
    stage_artist_.SetInk(stage_sub).SetFont(Upp::StdFont(12));
    stage_codec_.SetInk(stage_sub).SetFont(Upp::StdFont(10));
    stage_metrics_.SetInk(stage_sub).SetFont(Upp::StdFont(10));

    cd_card_.set_palette(pal_);
    cd_card_title_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    cd_card_hint_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    cd_card_hint_.SetAlign(Upp::ALIGN_RIGHT);
    cd_card_status_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));

    viz_card_.set_palette(pal_);
    viz_title_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());

    now_card_.set_palette(pal_);
    now_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    now_track_lbl_.SetInk(pal_.accent).SetFont(Upp::StdFont(10).Bold());
    mini_queue_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10).Bold());
    mini_queue_count_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));

    out_card_.set_palette(pal_);
    out_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    out_status_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    out_hint_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));

    eq_card_.set_palette(pal_);
    eq_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    eq_note_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(9));
    for (size_t i = 0; i < 10; ++i) {
        eq_sliders_[i].set_palette(pal_);
        eq_freq_lbls_[i].SetInk(pal_.text_muted).SetFont(Upp::StdFont(9));
    }

    activity_card_.set_palette(pal_);
    activity_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    activity_box_.set_palette(pal_);
    cross_diag_bar_.set_palette(pal_);

    queue_page_.set_palette(pal_);
    queue_heading_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(18).Bold());
    queue_subheading_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(11));

    seek_slider_.set_palette(pal_);
    vol_slider_.set_palette(pal_);
    transport_track_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    transport_time_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    vol_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    status_line_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));

    /* Refresh crisp theme-tinted SVG Repo (Orchid MIT) vector icons across shell & transport */
    const Upp::Color ico_ink = pal_.text_primary;
    const Upp::Color acc_ink = pal_.accent;
    for (int i = 0; i < 6; ++i) {
        const Upp::Image nav_ico = render_svg_icon_transparent(
            nav_page_svg_cstr(i), 14, (i == current_page_) ? acc_ink : ico_ink
        );
        top_tab_btns_[static_cast<size_t>(i)].SetImage(nav_ico);
        nav_btns_[static_cast<size_t>(i)].SetImage(nav_ico);
    }
    header_settings_btn_.SetImage(render_svg_icon_transparent(assets::kSvgSettings_cstr(), 14, ico_ink));
    mini_player_btn_.SetImage(render_svg_icon_transparent(assets::kSvgMiniPlayer_cstr(), 14, ico_ink));
    full_screen_btn_.SetImage(render_svg_icon_transparent(assets::kSvgFullscreen_cstr(), 14, ico_ink));

    add_files_btn_.SetImage(render_svg_icon_transparent(assets::kSvgPlus_cstr(), 14, ico_ink));
    add_folder_btn_.SetImage(render_svg_icon_transparent(assets::kSvgFolder_cstr(), 14, ico_ink));
    artwork_tags_btn_.SetImage(render_svg_icon_transparent(assets::kSvgMetadata_cstr(), 14, ico_ink));

    cd_refresh_btn_.SetImage(render_svg_icon_transparent(assets::kSvgRefresh_cstr(), 13, ico_ink));
    cd_load_btn_.SetImage(render_svg_icon_transparent(assets::kSvgCdRipper_cstr(), 13, ico_ink));
    cd_play_btn_.SetImage(render_svg_icon_transparent(assets::kSvgPlay_cstr(), 13, acc_ink));
    cd_eject_btn_.SetImage(render_svg_icon_transparent(assets::kSvgEject_cstr(), 13, ico_ink));

    mini_clear_queue_btn_.SetImage(render_svg_icon_transparent(assets::kSvgTrash_cstr(), 13, ico_ink));
    queue_add_files_btn_.SetImage(render_svg_icon_transparent(assets::kSvgPlus_cstr(), 13, ico_ink));
    queue_add_folder_btn_.SetImage(render_svg_icon_transparent(assets::kSvgFolder_cstr(), 13, ico_ink));
    queue_remove_btn_.SetImage(render_svg_icon_transparent(assets::kSvgClose_cstr(), 13, ico_ink));
    queue_clear_btn_.SetImage(render_svg_icon_transparent(assets::kSvgTrash_cstr(), 13, ico_ink));

    shuffle_btn_.SetImage(render_svg_icon_transparent(
        assets::kSvgShuffle_cstr(), 14, player_.shuffle_enabled() ? acc_ink : ico_ink
    ));
    prev_btn_.SetImage(render_svg_icon_transparent(assets::kSvgPrev_cstr(), 14, ico_ink));
    const bool active_play = player_.is_playing() && !player_.is_paused();
    play_btn_.SetImage(render_svg_icon_transparent(
        active_play ? assets::kSvgPause_cstr() : assets::kSvgPlay_cstr(), 14, acc_ink
    ));
    stop_btn_.SetImage(render_svg_icon_transparent(assets::kSvgStop_cstr(), 13, ico_ink));
    next_btn_.SetImage(render_svg_icon_transparent(assets::kSvgNext_cstr(), 14, ico_ink));
    loop_btn_.SetImage(render_svg_icon_transparent(
        assets::kSvgLoop_cstr(), 14, (player_.loop_mode() != "off") ? acc_ink : ico_ink
    ));

    if (disc_page_) disc_page_->apply_theme(pal_);
    if (single_conv_page_) single_conv_page_->apply_theme(pal_);
    if (batch_conv_page_) batch_conv_page_->apply_theme(pal_);
    if (metadata_page_) metadata_page_->apply_theme(pal_);
    if (settings_dlg_) settings_dlg_->apply_theme(pal_);
    if (mini_player_) {
        mini_player_->sync_state(
            pal_, current_art_img_, &current_art_rgba_,
            art_bg, aero_fx, disable_glass, shaft_strength, blur_px, edge_pct
        );
    }
    if (full_screen_) {
        full_screen_->sync_state(
            pal_, current_art_img_, &current_art_rgba_,
            art_bg, aero_fx, disable_glass, shaft_strength, blur_px, edge_pct
        );
    }
    Refresh();
}

void UppStudioWindow::refresh_player_ui() {
    syncing_transport_ = true;

    if (player_.has_loaded_track()) {
        const auto &item = player_.current_item();
        const auto &meta = player_.current_meta();
        std::string title = meta.tag_value("title");
        if (title.empty()) title = item.display_name();
        std::string artist = meta.tag_value("artist");
        const std::string album = meta.tag_value("album");
        if (!artist.empty() && !album.empty()) artist += " -- " + album;
        else if (artist.empty()) artist = album;

        const bool is_zlaf = !item.is_cd_track && zlaf::studio::ascii_iends_with(item.file_path, ".7zlaf");
        set_plain_label(stage_title_, title);
        set_plain_label(stage_artist_, artist.empty() ? "7ZLAF Studio" : artist);
        set_plain_label(stage_codec_, zlaf::studio::format_track_codec_line(meta, is_zlaf));
        set_plain_label(stage_metrics_, zlaf::studio::format_track_size_metrics(meta));
        set_plain_label(now_track_lbl_, title);
        set_plain_label(transport_track_lbl_, title);
    } else if (queue_.items.empty()) {
        stage_title_.SetText("No track loaded");
        stage_artist_.SetText("Open an audio file, folder, or audio CD to begin");
        stage_codec_.SetText(default_audio_stack_banner());
        stage_metrics_.SetText("");
        now_track_lbl_.SetText("Stopped");
        transport_track_lbl_.SetText("No track loaded");
    } else {
        set_plain_label(now_track_lbl_, queue_.items.front().display_name());
        set_plain_label(transport_track_lbl_, queue_.items.front().display_name());
    }

    const double dur = player_.has_loaded_track() ? std::max(0.0, player_.duration_seconds()) : 0.0;
    const double pos = player_.has_loaded_track() ? std::clamp(player_.position_seconds(), 0.0, dur) : 0.0;
    seek_slider_.Enable(dur > 0.0);
    seek_slider_.SetValueQuiet(dur > 0.0 ? static_cast<int>(std::lround((pos / dur) * 1000.0)) : 0);
    transport_time_lbl_.SetLabel(to_upp(format_mm_ss(pos) + " / " + format_mm_ss(dur)));

    const bool active_play = player_.is_playing() && !player_.is_paused();
    play_btn_.SetLabel(active_play ? "Pause" : "Play");
    play_btn_.SetImage(render_svg_icon_transparent(
        active_play ? assets::kSvgPause_cstr() : assets::kSvgPlay_cstr(), 14, pal_.accent
    ));
    shuffle_btn_.SetLabel(player_.shuffle_enabled() ? "Shuffle: On" : "Shuffle: Off");
    shuffle_btn_.SetImage(render_svg_icon_transparent(
        assets::kSvgShuffle_cstr(), 14, player_.shuffle_enabled() ? pal_.accent : pal_.text_primary
    ));
    const std::string lm = player_.loop_mode();
    loop_btn_.SetLabel(lm == "one" ? "Loop: One" : (lm == "all" ? "Loop: All" : "Loop: Off"));
    loop_btn_.SetImage(render_svg_icon_transparent(
        assets::kSvgLoop_cstr(), 14, (lm != "off") ? pal_.accent : pal_.text_primary
    ));

    const bool dsp_bypassed = player_.exclusive_enabled() ||
                              (player_.has_loaded_track() && player_.current_item().is_cd_track && player_.cd_dsp_bypass());
    vol_slider_.Enable(!dsp_bypassed);
    vol_slider_.SetValueQuiet(player_.volume_percent());

    const bool eq_active = !dsp_bypassed && (!settings_dlg_ || settings_dlg_->get_toggle("eq_on_var"));
    for (auto &sl : eq_sliders_) sl.Enable(eq_active);
    eq_flat_btn_.Enable(eq_active);

    set_plain_label(out_status_lbl_, player_.last_output_status());
    if (settings_dlg_) settings_dlg_->output_panel().update_status_text();
    if (mini_player_ && mini_player_->IsOpen()) mini_player_->refresh_transport();
    if (full_screen_ && full_screen_->IsOpen()) full_screen_->refresh_transport();

    syncing_transport_ = false;
}

void UppStudioWindow::refresh_queue_views() {
    mini_queue_list_.Clear();
    queue_table_.Clear();

    for (size_t i = 0; i < queue_.items.size(); ++i) {
        const auto &it = queue_.items[i];
        char idx_buf[16]{};
        std::snprintf(idx_buf, sizeof(idx_buf), "%zu", i + 1);
        const std::string disp = it.display_name();
        const std::string len = it.duration_sec > 0.0 ? format_mm_ss(it.duration_sec) : std::string("--:--");

        mini_queue_list_.Add(to_upp_display(std::string(idx_buf) + " - " + disp));
        queue_table_.Add(
            to_upp(idx_buf),
            to_upp_display(disp),
            to_upp_display(it.artist),
            to_upp_display(it.album),
            to_upp(len)
        );
    }

    const int cur = player_.current_index();
    if (cur >= 0 && cur < static_cast<int>(queue_.items.size())) {
        mini_queue_list_.SetCursor(cur);
        queue_table_.SetCursor(cur);
    }

    mini_queue_count_lbl_.SetLabel(to_upp(
        std::to_string(queue_.items.size()) +
        (queue_.items.size() == 1 ? " queued track" : " queued tracks")
    ));
}

void UppStudioWindow::refresh_cd_player_card() {
    if (!disc_page_) return;
    const auto &drives = disc_page_->known_drives();
    const std::string sel = disc_page_->selected_drive();
    const bool busy = player_.has_job("Task");

    std::vector<std::pair<std::string, std::string>> items;
    if (drives.empty()) {
        items.emplace_back("", "No optical drive");
        sync_droplist_if_changed(cd_drive_combo_, items, "", true);
    } else {
        items.reserve(drives.size());
        for (const auto &d : drives) items.emplace_back(d, d);
        sync_droplist_if_changed(cd_drive_combo_, items, sel.empty() ? drives.front() : sel, true);
    }

    if (disc_page_->current_toc().has_value()) {
        const auto &toc = *disc_page_->current_toc();
        std::string line = toc.device + ": " + std::to_string(toc.tracks.size()) + " audio tracks ready";
        if (disc_page_->disc_meta_result().has_value()) {
            const auto &m = *disc_page_->disc_meta_result();
            if (!m.artist.empty() || !m.album.empty()) {
                line += " (" + m.artist + (m.artist.empty() || m.album.empty() ? "" : " -- ") + m.album + ")";
            }
        }
        set_plain_label(cd_card_status_, line);
        if (!disc_page_->disc_artwork().empty()) {
            const Upp::Image dimg = decode_upp_image_from_bytes(disc_page_->disc_artwork());
            if (!dimg.IsEmpty()) cd_card_icon_.set_image(dimg);
        }
    } else {
        set_plain_label(cd_card_status_, (sel.empty() ? std::string("Optical drive") : sel) + ": No audio CD loaded.");
        cd_card_icon_.set_image(default_art_img_);
    }

    const bool has_drive = !drives.empty();
    cd_drive_combo_.Enable(!busy && has_drive);
    cd_refresh_btn_.Enable(!busy);
    cd_load_btn_.Enable(!busy && has_drive);
    cd_play_btn_.Enable(!busy && has_drive);
    cd_eject_btn_.Enable(!busy && has_drive);
}

void UppStudioWindow::sync_equalizer_to_player() {
    std::array<int, 10> gains{};
    for (size_t i = 0; i < 10; ++i) gains[i] = eq_sliders_[i].value();
    const bool eq_on = !settings_dlg_ || settings_dlg_->get_toggle("eq_on_var");
    player_.set_equalizer(eq_on, gains);
    refresh_player_ui();
}

void UppStudioWindow::update_spectrum_timer_state() {
    const bool visible_main = IsOpen() && !IsMinimized() && (current_page_ == 0);
    const bool visible_fs = full_screen_ && full_screen_->IsOpen();
    const bool should_run = player_.is_playing() && !player_.is_paused() && (visible_main || visible_fs);

    player_.set_spectrum_visualizer_wanted(should_run);
    if (should_run && !spectrum_timer_armed_) {
        spectrum_timer_armed_ = true;
        SetTimeCallback(-16, [this]() { on_spectrum_tick(); }, TIMEID_SPECTRUM_60FPS);
    } else if (!should_run && spectrum_timer_armed_) {
        spectrum_timer_armed_ = false;
        KillTimeCallback(TIMEID_SPECTRUM_60FPS);
        if (!player_.is_playing()) {
            std::array<int, 15> zero{};
            spectrum_ctrl_.set_levels(zero);
            if (full_screen_) full_screen_->set_spectrum_levels(zero);
        }
    }
}

void UppStudioWindow::on_playback_tick() {
    ensure_win32_attached();
    player_.poll_playback_tick();
    if (player_.is_playing() || player_.has_loaded_track()) {
        const double dur = player_.has_loaded_track() ? std::max(0.0, player_.duration_seconds()) : 0.0;
        const double pos = player_.has_loaded_track() ? std::clamp(player_.position_seconds(), 0.0, dur) : 0.0;
        syncing_transport_ = true;
        seek_slider_.SetValueQuiet(dur > 0.0 ? static_cast<int>(std::lround((pos / dur) * 1000.0)) : 0);
        transport_time_lbl_.SetLabel(to_upp(format_mm_ss(pos) + " / " + format_mm_ss(dur)));
        syncing_transport_ = false;
        if (mini_player_ && mini_player_->IsOpen()) mini_player_->refresh_transport();
        if (full_screen_ && full_screen_->IsOpen()) full_screen_->refresh_transport();
    }
    win_bridge_.refresh();
    update_spectrum_timer_state();
}

void UppStudioWindow::on_spectrum_tick() {
    if (!player_.is_playing() || player_.is_paused()) {
        update_spectrum_timer_state();
        return;
    }
    if (player_.sample_spectrum_frame()) {
        const auto frame = player_.spectrum_snapshot().read();
        if (current_page_ == 0) {
            spectrum_ctrl_.set_levels(frame.bands);
        }
        if (full_screen_ && full_screen_->IsOpen()) {
            full_screen_->set_spectrum_levels(frame.bands);
        }
    }
}

void UppStudioWindow::on_encoder_log_tick() {
    auto entries = player_.encoder_log().drain();
    if (entries.empty()) return;
    const bool verbose = settings_dlg_ && settings_dlg_->get_toggle("verbose_logging_var");
    for (const auto &e : entries) {
        if (!verbose && e.phase == ZLAF_PHASE_STREAM && e.progress_01 < 0.999f) {
            continue;
        }
        const std::string formatted = zlaf::studio::EncoderLogBuffer::format_entry(e);
        if (formatted.empty()) continue;
        encoder_telemetry_lines_.push_back(formatted);
        if (encoder_telemetry_lines_.size() > 300) {
            encoder_telemetry_lines_.erase(
                encoder_telemetry_lines_.begin(),
                encoder_telemetry_lines_.begin() + static_cast<ptrdiff_t>(encoder_telemetry_lines_.size() - 300)
            );
        }
    }
    if (settings_dlg_ && settings_dlg_->IsOpen()) {
        std::string joined;
        for (const auto &l : encoder_telemetry_lines_) {
            joined += l;
            joined.push_back('\n');
        }
        settings_dlg_->set_encoder_telemetry_text(joined);
    }
}

void UppStudioWindow::append_diagnostic_line(std::string_view category, std::string_view message) {
    if (message.empty()) return;
    const auto now_t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm_val{};
#ifdef _WIN32
    localtime_s(&tm_val, &now_t);
#else
    localtime_r(&now_t, &tm_val);
#endif
    char prefix[48]{};
    std::snprintf(prefix, sizeof(prefix), "[%02d:%02d:%02d] ", tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    const std::string line = std::string(prefix) + "[" + std::string(category) + "] " + std::string(message);

    session_diagnostics_.push_back(line);
    if (session_diagnostics_.size() > 500) {
        session_diagnostics_.erase(
            session_diagnostics_.begin(),
            session_diagnostics_.begin() + static_cast<ptrdiff_t>(session_diagnostics_.size() - 500)
        );
    }

    std::string export_path;
    if (settings_dlg_ && settings_dlg_->get_toggle("export_logs_var")) {
        export_path = export_diagnostics_log_now(true, line);
    }

    if (settings_dlg_) {
        std::string all;
        for (const auto &l : session_diagnostics_) {
            all += l;
            all.push_back('\n');
        }
        settings_dlg_->set_diagnostics_log_text(all, export_path);
    }

    bool pin = false;
    if (settings_dlg_) {
        if (category == "player") pin = settings_dlg_->get_toggle("terminal_player_all");
        else if (category == "cd") pin = settings_dlg_->get_toggle("terminal_cd_all");
        else if (category == "batch") pin = settings_dlg_->get_toggle("terminal_batch_all");
        else if (category == "encoder") pin = settings_dlg_->get_toggle("terminal_encoder_all");
        else if (category == "changelog") pin = settings_dlg_->get_toggle("terminal_changelog_all");
    }
    if (pin) {
        cross_diag_bar_.set_text(to_upp(line));
        if (!show_cross_diag_) {
            show_cross_diag_ = true;
            Layout();
        }
    }
}

std::string UppStudioWindow::export_diagnostics_log_now(bool append_line_only, std::string_view single_line) {
    std::filesystem::path dir;
    if (settings_ && settings_->is_isolated()) {
        dir = settings_->file_path().parent_path() / "ZLAF Logs";
    } else {
        dir = zlaf::studio::platform::get_win32_executable_dir() / "ZLAF Logs";
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        dir = zlaf::studio::u8_to_path(zlaf::studio::default_music_folder()).parent_path() / "Documents" / "ZLAF Logs";
        ec.clear();
        std::filesystem::create_directories(dir, ec);
    }
    const auto log_file = dir / "7zlaf_studio_diagnostics.log";
    std::ofstream out(log_file, std::ios::binary | (append_line_only ? std::ios::app : std::ios::trunc));
    if (!out) return {};
    if (append_line_only) {
        out << single_line << "\n";
    } else {
        for (const auto &l : session_diagnostics_) out << l << "\n";
    }
    return zlaf::studio::path_to_native_u8(log_file);
}

void UppStudioWindow::handle_dropped_paths(const std::vector<std::string> &paths) {
    if (paths.empty()) return;
    if (current_page_ == 5) {
        for (const auto &p : paths) {
            if (zlaf::studio::ascii_iends_with(p, ".7zlaf")) {
                metadata_page_->load_source(p);
                return;
            }
        }
    } else if (current_page_ == 3) {
        single_conv_page_->set_source_path(paths.front());
        return;
    } else if (current_page_ == 4) {
        std::error_code ec;
        const auto fp = zlaf::studio::u8_to_path(paths.front());
        if (std::filesystem::is_directory(fp, ec)) {
            batch_conv_page_->set_source_path(paths.front());
            return;
        }
    }
    std::vector<std::string> audio_or_dirs;
    for (const auto &p : paths) {
        if (!is_image_file_ext(p)) audio_or_dirs.push_back(p);
    }
    if (!audio_or_dirs.empty()) {
        open_paths(audio_or_dirs, false);
    }
}

void UppStudioWindow::DragAndDrop(Upp::Point, Upp::PasteClip &d) {
    if (Upp::AcceptFiles(d)) {
        const Upp::Vector<Upp::String> ufiles = Upp::GetFiles(d);
        std::vector<std::string> paths;
        paths.reserve(static_cast<size_t>(ufiles.GetCount()));
        for (const Upp::String &f : ufiles) paths.push_back(to_std(f));
        handle_dropped_paths(paths);
    }
}

bool UppStudioWindow::Key(Upp::dword key, int count) {
    if (key == Upp::K_F11) {
        open_full_screen();
        return true;
    }
    if (key == (Upp::K_O | Upp::K_CTRL)) {
        add_files_btn_.WhenAction();
        return true;
    }
    if (key == Upp::K_DELETE && current_page_ == 1) {
        Upp::Ctrl *focus = GetFocusCtrl();
        if (!dynamic_cast<Upp::EditField *>(focus) && !dynamic_cast<Upp::DocEdit *>(focus)) {
            queue_remove_btn_.WhenAction();
            return true;
        }
    }
    if (key == Upp::K_SPACE) {
        Upp::Ctrl *focus = GetFocusCtrl();
        if (!dynamic_cast<Upp::EditField *>(focus) && !dynamic_cast<Upp::DocEdit *>(focus)) {
            play_btn_.WhenAction();
            return true;
        }
    }
    return Upp::TopWindow::Key(key, count);
}

#ifdef PLATFORM_WIN32
LRESULT UppStudioWindow::WindowProc(UINT message, WPARAM wParam, LPARAM lParam) {
    ensure_win32_attached();
    if (message == 0x0233 /* WM_DROPFILES */) {
        const auto dropped = zlaf::studio::platform::extract_win32_dropped_files(
            static_cast<uint64_t>(wParam)
        );
        handle_dropped_paths(dropped);
        return 0;
    }
    if (message == 0x001A /* WM_SETTINGCHANGE */ || message == 0x0015 /* WM_SYSCOLORCHANGE */) {
        apply_appearance();
    }
    int64_t bridge_result = 0;
    if (win_bridge_.handle_wndproc(
            GetHWND(),
            static_cast<uint32_t>(message),
            static_cast<uint64_t>(wParam),
            static_cast<int64_t>(lParam),
            &bridge_result
        )) {
        return static_cast<LRESULT>(bridge_result);
    }
    return Upp::TopWindow::WindowProc(message, wParam, lParam);
}
#endif

void UppStudioWindow::save_window_geometry_to_store() {
    if (!settings_) return;
    const Upp::Rect rc = GetRect();
    zlaf::studio::WindowGeometry g;
    g.x = rc.left;
    g.y = rc.top;
    g.width = std::max(860, rc.GetWidth());
    g.height = std::max(620, rc.GetHeight());
    g.maximized = IsMaximized();
    g.valid = true;
    settings_->set_window_geometry(g);
    settings_->save();
}

void UppStudioWindow::restore_window_geometry_from_store() {
    if (!settings_) return;
    const auto saved = settings_->get_window_geometry();
    if (!saved.valid) return;
    const auto clamped = zlaf::studio::clamp_window_geometry(
        saved,
        zlaf::studio::platform::enumerate_win32_monitors(),
        860,
        620
    );
    SetRect(clamped.x, clamped.y, clamped.width, clamped.height);
    if (clamped.maximized) Maximize();
}

void UppStudioWindow::Paint(Upp::Draw &w) {
    const Upp::Size sz = GetSize();
    if (sz.cx <= 0 || sz.cy <= 0) return;

    constexpr int kHeaderH = 38;
    constexpr int kToolbarH = 34;
    constexpr int kSidebarW = 186;
    constexpr int kTransportH = 74;
    const int diag_h = show_cross_diag_ ? 26 : 0;
    const int body_top = kHeaderH + kToolbarH;
    const int body_bot = std::max(body_top, sz.cy - kTransportH - diag_h);

    /* Glossy Frutiger Aero header & toolbar bars */
    paint_aero_split_bar(
        w,
        Upp::Rect(0, 0, sz.cx, kHeaderH),
        pal_.header_top, pal_.header_mid1, pal_.header_mid2, pal_.header_bot, pal_.header_border,
        pal_.win7_gloss
    );
    paint_aero_split_bar(
        w,
        Upp::Rect(0, kHeaderH, sz.cx, kHeaderH + kToolbarH),
        pal_.panel_top, pal_.panel_mid1, pal_.panel_mid2, pal_.panel_bot, pal_.header_border,
        pal_.win7_gloss
    );

    /* Left navigation sidebar rail */
    if (body_bot > body_top) {
        Upp::DrawPainter p(w, Upp::Size(kSidebarW, body_bot - body_top));
        p.Rectangle(0, 0, kSidebarW, body_bot - body_top)
         .Fill(0, 0, pal_.sidebar_left, kSidebarW, 0, pal_.sidebar_right);
        w.DrawRect(0, body_top, kSidebarW, body_bot - body_top, pal_.sidebar_left);
        w.DrawRect(kSidebarW - 1, body_top, 1, body_bot - body_top, pal_.sidebar_border);
    }

    /* Bottom transport bar */
    paint_aero_split_bar(
        w,
        Upp::Rect(0, sz.cy - kTransportH, sz.cx, sz.cy),
        pal_.header_top, pal_.header_mid1, pal_.header_mid2, pal_.header_bot, pal_.header_border,
        pal_.win7_gloss
    );
}

void UppStudioWindow::Layout() {
    const Upp::Size sz = GetSize();
    if (sz.cx <= 0 || sz.cy <= 0) return;

    constexpr int kHeaderH = 38;
    constexpr int kToolbarH = 34;
    constexpr int kSidebarW = 186;
    constexpr int kTransportH = 74;
    const int diag_h = show_cross_diag_ ? 26 : 0;

    /* Header bar */
    header_logo_.SetRect(10, 7, 24, 24);
    header_title_.SetRect(40, 8, 114, 22);
    header_subtitle_.SetRect(158, 10, std::max(80, sz.cx - 274), 18);
    header_settings_btn_.SetRect(sz.cx - 102, 7, 92, 24);

    /* Top toolbar */
    static constexpr std::array<int, 6> kTopWidths = {84, 84, 102, 110, 134, 102};
    int tx = 10;
    for (int i = 0; i < 6; ++i) {
        const int bw = kTopWidths[static_cast<size_t>(i)];
        top_tab_btns_[static_cast<size_t>(i)].SetRect(tx, kHeaderH + 5, bw, 24);
        tx += bw + 6;
    }
    full_screen_btn_.SetRect(sz.cx - 112, kHeaderH + 5, 102, 24);
    mini_player_btn_.SetRect(sz.cx - 220, kHeaderH + 5, 102, 24);

    /* Left sidebar rail */
    const int body_top = kHeaderH + kToolbarH;
    const int body_bot = std::max(body_top + 100, sz.cy - kTransportH - diag_h);
    const int body_h = body_bot - body_top;

    for (int i = 0; i < 6; ++i) {
        nav_btns_[static_cast<size_t>(i)].SetRect(10, body_top + 12 + i * 32, kSidebarW - 20, 27);
    }
    const int note_h = 98;
    sidebar_note_card_.SetRect(10, std::max(body_top + 214, body_bot - note_h - 12), kSidebarW - 20, note_h);
    sidebar_note_lbl_.SetRect(8, 8, kSidebarW - 36, note_h - 16);

    /* Main Aero glass canvas & active page */
    const int content_w = std::max(240, sz.cx - kSidebarW);
    glass_canvas_.SetRect(kSidebarW, body_top, content_w, body_h);

    player_page_.SetRect(0, 0, content_w, body_h);
    queue_page_.SetRect(14, 14, std::max(200, content_w - 28), std::max(140, body_h - 28));
    if (disc_page_) disc_page_->SetRect(0, 0, content_w, body_h);
    if (single_conv_page_) single_conv_page_->SetRect(0, 0, content_w, body_h);
    if (batch_conv_page_) batch_conv_page_->SetRect(0, 0, content_w, body_h);
    if (metadata_page_) metadata_page_->SetRect(0, 0, content_w, body_h);

    /* Page 0: Music Player responsive 2-column (>=1120 window width) vs 1-column (<1120) */
    {
        const bool two_col = (sz.cx >= 1120);
        const int pad = 16;
        const int insp_w = two_col ? 316 : 0;
        const int left_w = two_col
                               ? std::max(320, content_w - insp_w - 3 * pad)
                               : std::max(300, content_w - 2 * pad);

        player_heading_.SetRect(pad, 10, left_w, 24);
        player_subheading_.SetRect(pad, 34, left_w, 18);

        const int stage_y = 58;
        const int stage_h = 162;
        stage_card_.SetRect(pad, stage_y, left_w, stage_h);
        stage_art_.SetRect(14, 15, 132, 132);
        const int stx = 160;
        const int stw = std::max(120, left_w - stx - 14);
        stage_title_.SetRect(stx, 16, stw, 24);
        stage_artist_.SetRect(stx, 42, stw, 20);
        stage_codec_.SetRect(stx, 66, stw, 18);
        stage_metrics_.SetRect(stx, 86, stw, 18);
        add_files_btn_.SetRect(stx, 116, 130, 26);
        add_folder_btn_.SetRect(stx + 136, 116, 108, 26);
        artwork_tags_btn_.SetRect(stx + 250, 116, 130, 26);

        const int cd_y = stage_y + stage_h + 10;
        const int cd_h = 92;
        cd_card_.SetRect(pad, cd_y, left_w, cd_h);
        cd_card_title_.SetRect(12, 8, 160, 18);
        cd_card_hint_.SetRect(std::max(180, left_w - 240), 8, 228, 18);
        cd_card_icon_.SetRect(12, 30, 48, 48);
        cd_card_status_.SetRect(68, 30, std::max(100, left_w - 80), 18);
        const int cbtn_w = 108;
        const int cd_combo_w = std::max(72, left_w - 68 - 4 * (cbtn_w + 6) - 12);
        cd_drive_combo_.SetRect(68, 52, cd_combo_w, 24);
        int cbx = 68 + cd_combo_w + 6;
        cd_refresh_btn_.SetRect(cbx, 52, cbtn_w, 24); cbx += cbtn_w + 6;
        cd_load_btn_.SetRect(cbx, 52, cbtn_w, 24); cbx += cbtn_w + 6;
        cd_play_btn_.SetRect(cbx, 52, cbtn_w, 24); cbx += cbtn_w + 6;
        cd_eject_btn_.SetRect(cbx, 52, std::max(60, left_w - cbx - 12), 24);

        const int viz_y = cd_y + cd_h + 10;
        const int viz_h = two_col ? std::clamp(body_h - viz_y - 16, 108, 180) : 112;
        viz_card_.SetRect(pad, viz_y, left_w, viz_h);
        viz_title_.SetRect(12, 8, left_w - 24, 18);
        spectrum_ctrl_.SetRect(12, 30, left_w - 24, std::max(54, viz_h - 42));

        /* Right inspector cards (beside in 2-col, or stacked below in compact 1-col) */
        const int rx = two_col ? (pad + left_w + pad) : pad;
        const int rw = two_col ? insp_w : left_w;
        int ry = two_col ? 12 : (viz_y + viz_h + 10);

        if (two_col) {
            const int act_h = 68;
            const int eq_h = 166;
            const int out_h = 84;
            const int now_h = std::max(140, body_h - ry - out_h - eq_h - act_h - 42);

            now_card_.SetRect(rx, ry, rw, now_h);
            now_hdr_.SetRect(10, 8, rw - 20, 18);
            now_track_lbl_.SetRect(10, 26, rw - 20, 18);
            mini_queue_hdr_.SetRect(10, 48, rw - 20, 16);
            mini_queue_list_.SetRect(10, 66, rw - 20, std::max(40, now_h - 102));
            mini_queue_count_lbl_.SetRect(10, now_h - 28, rw - 124, 20);
            mini_clear_queue_btn_.SetRect(rw - 110, now_h - 30, 100, 22);
            ry += now_h + 8;

            out_card_.SetRect(rx, ry, rw, out_h);
            out_hdr_.SetRect(10, 8, rw - 20, 18);
            out_status_lbl_.SetRect(10, 28, rw - 20, 32);
            out_hint_lbl_.SetRect(10, 62, rw - 20, 16);
            ry += out_h + 8;

            eq_card_.SetRect(rx, ry, rw, eq_h);
            eq_hdr_.SetRect(10, 8, rw - 76, 18);
            eq_flat_btn_.SetRect(rw - 62, 6, 52, 20);
            eq_note_lbl_.SetRect(10, 28, rw - 20, 26);
            const int band_w = (rw - 20) / 10;
            for (int b = 0; b < 10; ++b) {
                const int bx = 10 + b * band_w;
                eq_sliders_[static_cast<size_t>(b)].SetRect(bx, 56, band_w, eq_h - 78);
                eq_freq_lbls_[static_cast<size_t>(b)].SetRect(bx, eq_h - 20, band_w, 14);
            }
            ry += eq_h + 8;

            activity_card_.SetRect(rx, ry, rw, std::max(54, body_h - ry - 12));
            activity_hdr_.SetRect(10, 6, rw - 20, 16);
            activity_box_.SetRect(10, 24, rw - 20, std::max(24, activity_card_.GetSize().cy - 32));
        } else {
            /* Compact <1120 layout: show side-by-side Now Playing + Equalizer strip below visualizer */
            const int rem_h = std::max(120, body_h - ry - 12);
            const int half_w = (rw - 10) / 2;
            now_card_.SetRect(rx, ry, half_w, rem_h);
            now_hdr_.SetRect(10, 6, half_w - 20, 18);
            now_track_lbl_.SetRect(10, 24, half_w - 20, 18);
            mini_queue_hdr_.SetRect(10, 44, half_w - 20, 16);
            mini_queue_list_.SetRect(10, 62, half_w - 20, std::max(28, rem_h - 94));
            mini_queue_count_lbl_.SetRect(10, rem_h - 26, half_w - 120, 18);
            mini_clear_queue_btn_.SetRect(half_w - 108, rem_h - 28, 98, 22);

            eq_card_.SetRect(rx + half_w + 10, ry, rw - half_w - 10, rem_h);
            const int eqw = eq_card_.GetSize().cx;
            eq_hdr_.SetRect(10, 6, eqw - 76, 18);
            eq_flat_btn_.SetRect(eqw - 62, 5, 52, 20);
            eq_note_lbl_.SetRect(10, 26, eqw - 20, 24);
            const int band_w = (eqw - 20) / 10;
            for (int b = 0; b < 10; ++b) {
                const int bx = 10 + b * band_w;
                eq_sliders_[static_cast<size_t>(b)].SetRect(bx, 52, band_w, std::max(40, rem_h - 74));
                eq_freq_lbls_[static_cast<size_t>(b)].SetRect(bx, rem_h - 20, band_w, 14);
            }
            out_card_.SetRect(0, 0, 0, 0);
            activity_card_.SetRect(0, 0, 0, 0);
        }
    }

    /* Page 1: Play Queue layout */
    {
        const Upp::Size qsz = queue_page_.GetSize();
        const int qw = std::max(160, qsz.cx - 28);
        queue_heading_.SetRect(14, 10, qw, 24);
        queue_subheading_.SetRect(14, 34, qw, 18);
        queue_table_.SetRect(14, 58, qw, std::max(80, qsz.cy - 102));
        const int qby = qsz.cy - 36;
        queue_remove_btn_.SetRect(14, qby, 98, 24);
        queue_clear_btn_.SetRect(118, qby, 110, 24);
        queue_add_files_btn_.SetRect(qsz.cx - 234, qby, 106, 24);
        queue_add_folder_btn_.SetRect(qsz.cx - 122, qby, 108, 24);
    }

    /* Cross-tab Diagnostics bar */
    if (show_cross_diag_) {
        cross_diag_bar_.Show();
        cross_diag_bar_.SetRect(0, sz.cy - kTransportH - diag_h, sz.cx, diag_h);
    } else {
        cross_diag_bar_.Hide();
    }

    /* Bottom Transport Bar */
    const int ty = sz.cy - kTransportH;
    seek_slider_.SetRect(12, ty + 4, std::max(120, sz.cx - 24), 18);
    transport_track_lbl_.SetRect(14, ty + 22, std::max(120, sz.cx - 160), 16);
    transport_time_lbl_.SetRect(sz.cx - 134, ty + 22, 120, 16);

    const int mid_x = sz.cx / 2;
    const int btn_y = ty + 41;
    shuffle_btn_.SetRect(mid_x - 236, btn_y, 106, 25);
    prev_btn_.SetRect(mid_x - 124, btn_y, 38, 25);
    play_btn_.SetRect(mid_x - 80, btn_y, 78, 25);
    stop_btn_.SetRect(mid_x + 4, btn_y, 70, 25);
    next_btn_.SetRect(mid_x + 80, btn_y, 38, 25);
    loop_btn_.SetRect(mid_x + 124, btn_y, 106, 25);

    status_line_lbl_.SetRect(14, btn_y + 4, std::max(80, mid_x - 254), 18);
    vol_lbl_.SetRect(sz.cx - 178, btn_y + 4, 48, 18);
    vol_slider_.SetRect(sz.cx - 126, btn_y + 3, 112, 20);
}

} // namespace zlaf::upp
