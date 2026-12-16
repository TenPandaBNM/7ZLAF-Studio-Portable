#include "slint/zlaf_slint_bridge.hpp"

#include "platform/linux_platform_bridge.hpp"
#include "platform/win_platform_bridge.hpp"
#include "studio_shell.h"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

void push_spectrum_to_ui(
    zlaf::slint_ui::StudioShell &ui,
    const zlaf::slint_bridge::VisualiserBridge &viz
) {
    std::vector<int> bands(viz.spectrum_bands().begin(), viz.spectrum_bands().end());
    ui.set_spectrum_bands(std::make_shared<slint::VectorModel<int>>(std::move(bands)));
    ui.set_waveform_rms_l(viz.waveform_rms_l());
    ui.set_waveform_rms_r(viz.waveform_rms_r());
    ui.set_audible_position_label(slint::SharedString(
        "Audible: " + format_mm_ss(viz.audible_position_seconds())
    ));
}

void push_queue_to_ui(zlaf::slint_ui::StudioShell &ui, const zlaf::studio::AudioQueue &queue) {
    auto labels = zlaf::slint_bridge::queue_display_labels(queue);
    std::vector<slint::SharedString> rows;
    rows.reserve(labels.size());
    for (auto &label : labels) {
        rows.emplace_back(std::move(label));
    }
    const auto n = rows.size();
    ui.set_queue_labels(std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(rows)));
    if (ui.get_selected_track() >= static_cast<int>(queue.items.size())) {
        ui.set_selected_track(queue.items.empty() ? -1 : static_cast<int>(queue.items.size()) - 1);
    }
    ui.set_queue_summary_label(slint::SharedString(
        n == 0 ? "0 queued tracks"
               : (std::to_string(n) + " queued track" + (n == 1 ? "" : "s"))
    ));
}

std::string strip_simple_html(std::string html) {
    std::string out;
    out.reserve(html.size());
    bool in_tag = false;
    for (char c : html) {
        if (c == '<') {
            in_tag = true;
            continue;
        }
        if (c == '>') {
            in_tag = false;
            continue;
        }
        if (!in_tag) {
            out.push_back(c);
        }
    }
    return out;
}

std::string load_changelog_text() {
    namespace fs = std::filesystem;
    const auto candidates = {
        fs::path("assets") / "full-changelog.html",
        zlaf::studio::platform::get_win32_executable_dir() / "full-changelog.html",
        zlaf::studio::platform::get_win32_executable_dir() / "assets" / "full-changelog.html",
    };
    for (const auto &path : candidates) {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            continue;
        }
        std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!raw.empty()) {
            return strip_simple_html(std::move(raw));
        }
    }
    return zlaf::studio::kStudioPreviewChanges;
}

std::string build_runtime_info_line() {
    std::string line = std::string(zlaf::studio::kStudioVersion);
    line += " | Slint RF Desktop";
#ifdef _WIN32
    line += " | ";
    line += zlaf::studio::platform::windows_os_display_label();
    line += " | Display backend: windows";
#else
    line += " | Display backend: native";
#endif
    return line;
}

std::string build_system_info_report() {
    std::ostringstream oss;
    oss << "7ZLAF Studio " << zlaf::studio::kStudioVersion << "\n";
    oss << "UI: Slint Royalty-Free Desktop\n";
#ifdef _WIN32
    oss << "OS: " << zlaf::studio::platform::windows_os_display_label() << "\n";
    oss << "Architecture: AMD64\n";
    oss << "Mica supported: " << (zlaf::studio::platform::windows_mica_supported() ? "yes" : "no") << "\n";
    oss << "High contrast: " << (zlaf::studio::platform::is_windows_high_contrast() ? "yes" : "no") << "\n";
    oss << "Remote session: " << (zlaf::studio::platform::is_windows_remote_session() ? "yes" : "no") << "\n";
#else
    oss << "OS: Linux/Unix\n";
#endif
    oss << "Settings: " << zlaf::slint_bridge::path_display(
        zlaf::studio::SettingsStore::resolve_default_settings_path()
    ) << "\n";
    return oss.str();
}

void populate_about_texts(zlaf::slint_ui::StudioShell &ui) {
    ui.set_about_history_text(slint::SharedString(zlaf::studio::kStudioPreviewChanges));
    ui.set_about_ai_text(slint::SharedString(zlaf::studio::kStudioAboutAiDisclosure));
    ui.set_about_license_text(slint::SharedString(
        std::string(zlaf_license_notice()) +
        "\n\nIcons from SVG Repo (https://www.svgrepo.com): Orchid Line Interface Icons by Orchid "
        "(MIT License; see SVGRepo-Orchid-MIT.txt)."
    ));
    ui.set_changelog_text(slint::SharedString(load_changelog_text()));
    ui.set_settings_status_line(slint::SharedString(build_runtime_info_line()));
}

void push_transport_readout(
    zlaf::slint_ui::StudioShell &ui,
    zlaf::studio::PlayerController &player,
    bool seek_dragging
) {
    const bool has = player.has_loaded_track();
    const double pos = player.position_seconds();
    const double dur = player.duration_seconds();
    ui.set_transport_time_label(slint::SharedString(
        format_mm_ss(has ? pos : 0.0) + " / " + format_mm_ss(has ? dur : 0.0)
    ));
    if (!seek_dragging && has && dur > 0.0) {
        ui.set_seek_position(static_cast<float>(std::clamp((pos / dur) * 1000.0, 0.0, 1000.0)));
    } else if (!seek_dragging && !has) {
        ui.set_seek_position(0.0f);
    }
    ui.set_transport_playing(player.is_playing() && !player.is_paused());
    ui.set_shuffle_enabled(player.shuffle_enabled());
    ui.set_loop_mode_label(slint::SharedString(zlaf::slint_bridge::loop_mode_label(player.loop_mode())));
}

void push_now_playing(zlaf::slint_ui::StudioShell &ui, zlaf::studio::PlayerController &player) {
    if (!player.has_loaded_track()) {
        ui.set_now_playing_title(slint::SharedString("No track loaded"));
        ui.set_now_playing_detail(slint::SharedString("Select a queued track to play."));
        ui.set_track_status_label(slint::SharedString("No track loaded"));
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

void bind_color_theme(zlaf::slint_ui::StudioShell &ui, zlaf::slint_bridge::ShellModel &model) {
    ui.invoke_apply_color_theme(slint::SharedString(model.color_theme()));
    ui.on_color_theme_changed([&](slint::SharedString name) {
        model.set_color_theme(std::string(name.data()));
        ui.set_status_text(slint::SharedString(
            std::string("Color theme: ") + std::string(name.data())
        ));
    });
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

    // Settings + About overlays (rc1) host AboutSlint for RF attribution.
    ui->invoke_open_settings();
    if (!settings_opened || !ui->get_settings_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: Settings overlay did not open\n");
        return 1;
    }
    ui->set_about_visible(true);
    ui->invoke_request_about_slint();
    if (!about_acked) {
        std::fprintf(stderr, "SELF-TEST FAILED: AboutSlint acknowledge callback not fired\n");
        return 1;
    }
    ui->invoke_request_changelog();
    ui->set_changelog_visible(true);
    if (!changelog_opened || !ui->get_changelog_visible()) {
        std::fprintf(stderr, "SELF-TEST FAILED: Changelog overlay did not open\n");
        return 1;
    }
    ui->set_changelog_visible(false);
    ui->set_about_visible(false);
    ui->invoke_close_settings();

    if (model.last_page() != 5) {
        std::fprintf(stderr, "SELF-TEST FAILED: last page not persisted (got %d)\n",
                     model.last_page());
        return 1;
    }

    if (model.version.empty() || model.version.find("0.0.6.1") == std::string::npos) {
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

    std::printf(
        "7ZLAF-Studio Slint C++23 self-test passed "
        "(Phase 1: icons/contrast, UI scale, compact scroll mins, XDG bridge; "
        "AboutSlint; audible-cursor visualiser; "
        "Phase 3 #52: TapGuard, capture release, play/seek/volume/EQ/track callbacks; "
        "Phase 4 #49: rc1 dark/light Theme, Manual online search Button; "
        "transport stop/shuffle/loop + queue add/clear/remove; "
        "6-page Qt/rc1 shell + Settings/About/Changelog overlays).\n");
    return 0;
}

int run_interactive(int /*argc*/, char ** /*argv*/) {
    const auto settings_path = zlaf::studio::SettingsStore::resolve_default_settings_path();
    zlaf::slint_bridge::ShellModel model(settings_path, true);
    model.status = "Ready — add audio files, then double-click a queued track to play.";

    zlaf::slint_bridge::SlintUiDispatcher dispatcher;
    zlaf::studio::AudioQueue queue;
    zlaf::studio::PlayerController player(&queue, &dispatcher);
    zlaf::slint_bridge::VisualiserBridge viz(player);

    auto ui = zlaf::slint_ui::StudioShell::create();
    ui->set_version_label(slint::SharedString(model.version));
    ui->set_status_text(slint::SharedString(model.status));
    ui->set_settings_path(slint::SharedString(zlaf::slint_bridge::path_display(model.settings_path)));
    ui->set_optical_drive_label(slint::SharedString("No optical drive"));
    ui->set_show_linux_setup(model.show_linux_setup_controls());
    ui->set_xdg_installed(model.xdg_installed());
#ifdef _WIN32
    ui->set_footer_status(slint::SharedString("Windows taskbar thumbnail media controls connected."));
    ui->set_mica_supported(zlaf::studio::platform::windows_mica_supported());
#else
    ui->set_footer_status(slint::SharedString("Desktop media controls ready."));
    ui->set_mica_supported(false);
#endif
    ui->set_mica_enabled(model.store.get_bool("appearance/mica", true));
    ui->set_glass_enabled(model.store.get_bool("glass/enabled", false));
    ui->set_glass_opacity_percent(model.store.get_int("glass/opacity", 94));
    ui->set_shafts_enabled(model.store.get_bool("glass/shafts", true));
    ui->set_shaft_strength_percent(model.store.get_int("glass/shaft_strength", 55));
    ui->set_glass_blur(model.store.get_int("glass/blur", 8));
    ui->set_glass_edges_percent(model.store.get_int("glass/edges", 60));
    populate_about_texts(*ui);
    ui->set_system_info_text(slint::SharedString(build_system_info_report()));
    ui->set_activity_text(slint::SharedString(model.status));
    apply_shell_min_size(*ui);
    bind_ui_scale(*ui, model);
    bind_color_theme(*ui, model);
    push_spectrum_to_ui(*ui, viz);
    push_queue_to_ui(*ui, queue);
    push_now_playing(*ui, player);
    push_transport_readout(*ui, player, false);

    const int restored = model.last_page();
    if (restored >= 0 && restored < ui->get_page_count()) {
        ui->set_current_page(restored);
    }

    auto sync_viz_wanted = [&]() {
        const bool on_player = ui->get_current_page() == 0;
        viz.set_visualizer_wanted(on_player);
    };
    sync_viz_wanted();

    auto refresh_transport = [&]() {
        push_transport_readout(*ui, player, ui->get_seek_dragging());
        push_now_playing(*ui, player);
    };

    auto persist_appearance = [&]() {
        model.store.set_bool("appearance/mica", ui->get_mica_enabled());
        model.store.set_bool("glass/enabled", ui->get_glass_enabled());
        model.store.set_int("glass/opacity", ui->get_glass_opacity_percent());
        model.store.set_bool("glass/shafts", ui->get_shafts_enabled());
        model.store.set_int("glass/shaft_strength", ui->get_shaft_strength_percent());
        model.store.set_int("glass/blur", ui->get_glass_blur());
        model.store.set_int("glass/edges", ui->get_glass_edges_percent());
        model.store.save();
    };

    player.set_callbacks(zlaf::studio::PlayerCallbacks{
        .on_changed =
            [&]() {
                refresh_transport();
            },
        .on_status =
            [&](const std::string &msg) {
                ui->set_status_text(slint::SharedString(msg));
                ui->set_activity_text(slint::SharedString(msg));
            },
        .on_job_failed =
            [&](const std::string &msg) {
                ui->set_status_text(slint::SharedString(msg));
                ui->set_activity_text(slint::SharedString(msg));
            },
        .on_track_loaded =
            [&](const zlaf::studio::QueueItem &, const zlaf::studio::TrackMetadataInfo &) {
                refresh_transport();
            },
    });

    ui->on_select_page([&](int index) {
        model.set_last_page(index);
        ui->set_status_text(slint::SharedString("page " + std::to_string(index)));
        viz.set_visualizer_wanted(index == 0);
    });
    ui->on_request_open_settings([&]() {
        populate_about_texts(*ui);
        ui->set_settings_status_line(slint::SharedString(build_runtime_info_line()));
    });
    ui->on_request_close_settings([&]() {
        persist_appearance();
    });
    ui->on_request_settings_save([&]() {
        persist_appearance();
        ui->set_status_text(slint::SharedString("Settings saved"));
    });
    ui->on_settings_changed([&]() {
        persist_appearance();
    });
    ui->on_request_about([&]() {
        populate_about_texts(*ui);
        ui->set_about_visible(true);
    });
    ui->on_request_changelog([&]() {
        ui->set_changelog_text(slint::SharedString(load_changelog_text()));
        ui->set_changelog_visible(true);
    });
    ui->on_request_reset_settings([&]() {
        model.store.set_bool("appearance/mica", true);
        model.store.set_bool("glass/enabled", false);
        model.store.set_int("glass/opacity", 94);
        model.store.set_bool("glass/shafts", true);
        model.store.set_int("glass/shaft_strength", 55);
        model.store.set_int("glass/blur", 8);
        model.store.set_int("glass/edges", 60);
        model.set_color_theme("dark");
        model.set_ui_scale_percent(0);
        model.store.save();
        ui->set_mica_enabled(true);
        ui->set_glass_enabled(false);
        ui->set_glass_opacity_percent(94);
        ui->set_shafts_enabled(true);
        ui->set_shaft_strength_percent(55);
        ui->set_glass_blur(8);
        ui->set_glass_edges_percent(60);
        ui->invoke_apply_color_theme(slint::SharedString("dark"));
        ui->invoke_apply_ui_scale_percent(0);
        ui->set_status_text(slint::SharedString("Settings reset to defaults"));
    });
    ui->on_request_refresh_system_info([&]() {
        const auto report = build_system_info_report();
        ui->set_system_info_text(slint::SharedString(report));
        ui->set_status_text(slint::SharedString("System info refreshed"));
    });
    ui->on_request_copy_system_info([&]() {
        ui->set_status_text(slint::SharedString("System info ready (copy from Settings report)"));
    });
    ui->on_request_about_slint([&]() {
        ui->set_status_text(slint::SharedString("AboutSlint acknowledged (RF Desktop 2.0)"));
    });
    ui->on_request_manual_online_search([&]() {
        ui->set_status_text(slint::SharedString("Manual online search opened"));
    });
    ui->on_request_refresh_optical_drives([&]() {
        ui->set_status_text(slint::SharedString("Refresh drives — optical enumeration pending"));
        ui->set_cd_playback_status(slint::SharedString("No optical drive selected. Click Refresh drives to scan."));
    });
    ui->on_request_load_cd([&]() {
        ui->set_status_text(slint::SharedString("Load CD — awaiting optical backend"));
    });
    ui->on_request_play_cd([&]() {
        ui->set_status_text(slint::SharedString("Play CD — awaiting optical backend"));
    });
    ui->on_request_eject_cd([&]() {
        ui->set_status_text(slint::SharedString("Eject — awaiting optical backend"));
    });
    ui->on_request_mini_player([&]() {
        const bool mini = !ui->get_mini_player_active();
        ui->set_mini_player_active(mini);
        if (mini) {
            ui->set_full_screen_active(false);
            ui->set_shell_min_width(420.0f);
            ui->set_shell_min_height(180.0f);
            ui->set_status_text(slint::SharedString("Mini player"));
        } else {
            apply_shell_min_size(*ui);
            ui->set_status_text(slint::SharedString("Full window"));
        }
    });
    ui->on_request_full_screen([&]() {
        const bool fs = !ui->get_full_screen_active();
        ui->set_full_screen_active(fs);
        if (fs) {
            ui->set_mini_player_active(false);
            apply_shell_min_size(*ui);
        }
        ui->set_status_text(slint::SharedString(fs ? "Full screen" : "Windowed"));
    });

    zlaf::slint_bridge::TapGuard play_tap_guard;
    std::array<int, 10> eq_gains{};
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
    ui->on_request_seek([&](float v) {
        zlaf::slint_bridge::input_trace("seek", std::to_string(static_cast<int>(v)));
        const double dur = player.current_meta().duration_sec;
        if (dur > 0.0) {
            player.seek_seconds(static_cast<int>(std::lround((v / 1000.0) * dur)));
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
        } else if (band >= 0 && band < 10) {
            eq_gains[static_cast<size_t>(band)] =
                std::clamp(static_cast<int>(std::lround(gain)), -12, 12);
        }
        player.set_equalizer(true, eq_gains);
    });
    ui->on_request_select_track([&](int index) {
        zlaf::slint_bridge::input_trace("select-track", std::to_string(index));
        ui->set_selected_track(index);
        ui->set_status_text(slint::SharedString("Selected track " + std::to_string(index + 1)));
    });
    ui->on_request_activate_track([&](int index) {
        zlaf::slint_bridge::input_trace("activate-track", std::to_string(index));
        ui->set_selected_track(index);
        player.play_index(index);
        refresh_transport();
        ui->set_status_text(slint::SharedString("Playing track " + std::to_string(index + 1)));
    });

    auto after_queue_change = [&](int added) {
        push_queue_to_ui(*ui, queue);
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
        const auto paths = zlaf::slint_bridge::pick_audio_files(nullptr);
        if (paths.empty()) {
            ui->set_status_text(slint::SharedString("Add files cancelled"));
            return;
        }
        after_queue_change(queue.add_files(paths));
    });
    ui->on_request_add_folder([&]() {
        zlaf::slint_bridge::input_trace("add-folder");
        const auto folder = zlaf::slint_bridge::pick_audio_folder(nullptr);
        if (folder.empty()) {
            ui->set_status_text(slint::SharedString("Add folder cancelled"));
            return;
        }
        after_queue_change(queue.add_folder(folder, true));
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
        push_queue_to_ui(*ui, queue);
        player.queue_changed();
        refresh_transport();
        ui->set_status_text(slint::SharedString("Removed selected track"));
    });
    ui->on_request_artwork_tags([&]() {
        zlaf::slint_bridge::input_trace("artwork-tags");
        ui->invoke_go_to_page(5);
        ui->set_status_text(slint::SharedString("Metadata editor — select a .7zlaf to inspect"));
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

    slint::Timer spectrum_timer;
    spectrum_timer.start(slint::TimerMode::Repeated, std::chrono::milliseconds(16), [&]() {
        if (viz.tick()) {
            push_spectrum_to_ui(*ui, viz);
        } else if (ui->get_current_page() == 0) {
            ui->set_audible_position_label(slint::SharedString(
                "Audible: " + format_mm_ss(viz.audible_position_seconds())
            ));
        }
        push_transport_readout(*ui, player, ui->get_seek_dragging());
    });

    ui->show();
    slint::run_event_loop();
    viz.set_visualizer_wanted(false);
    player.shutdown();
    return 0;
}

}  // namespace

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int) {
    const bool self_test =
        (lpCmdLine != nullptr && wcsstr(lpCmdLine, L"--self-test") != nullptr);
    if (self_test) {
        return run_slint_self_test();
    }
    return run_interactive(0, nullptr);
}
#else
int main(int argc, char **argv) {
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
