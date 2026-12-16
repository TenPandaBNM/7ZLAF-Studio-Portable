#include "slint/zlaf_slint_bridge.hpp"

#include "logic/studio_json.hpp"
#include "logic/studio_track_readout.hpp"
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
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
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
};

EncodeSettings encoder_settings_from(const zlaf::studio::SettingsStore &store) {
    EncodeSettings out;
    out.backend = zlaf::studio::normalize_encoder_backend_id(
        store.get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
    );
    out.profile = zlaf::studio::resolve_effective_encoder_profile(
        out.backend,
        store.get_string("conversion/encoder_profile", "Fast")
    );
    return out;
}

bool encode_one_file(
    const std::string &src,
    const std::string &dst,
    const EncodeSettings &settings,
    zlaf::studio::CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress,
    zlaf::studio::EncoderLogBuffer &log,
    std::string &summary,
    std::string &err_out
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

    const auto info = zlaf::studio::inspect_audio_tags_and_art(src);
    const std::string tags_json = tags_json_from_map(info.tags);
    auto progress_trampoline = [](const char *msg, void *user) {
        auto *fn = static_cast<const std::function<void(const std::string &)> *>(user);
        if (fn && msg && msg[0]) {
            (*fn)(std::string(msg));
        }
    };

    zlaf_encode_options_t opts{};
    opts.backend = settings.backend.c_str();
    opts.classic_profile = settings.profile.c_str();
    opts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
    if (!info.art_bytes.empty()) {
        opts.artwork_data = info.art_bytes.data();
        opts.artwork_len = info.art_bytes.size();
    }
    opts.cancel_flag = &cancel.c_flag;
    opts.progress_cb = progress_trampoline;
    opts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
    opts.event_cb = zlaf::studio::EncoderLogBuffer::event_trampoline;
    opts.event_user_data = &log;
    opts.source_path = src.c_str();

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

bool save_metadata_edit(
    const std::string &src,
    const std::string &dst,
    const std::string &title,
    const std::string &artist,
    const std::string &album,
    const std::string &year,
    const std::string &artwork_path,
    std::string &saved_detail,
    std::string &err_out
) {
    namespace fs = std::filesystem;
    if (src.empty() || !fs::is_regular_file(zlaf::studio::u8_to_path(src))) {
        err_out = "Select a source audio file.";
        return false;
    }
    std::vector<uint8_t> artwork;
    if (!artwork_path.empty()) {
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
        const std::string tags_json = zlaf::studio::serialize_json(zlaf::studio::JsonValue(merged), false);
        const auto parent = zlaf::studio::u8_to_path(dst).parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            fs::create_directories(parent, ec);
        }
        const int rc = zlaf_update_v5_metadata_file(
            src.c_str(),
            dst.c_str(),
            0,
            tags_json.c_str(),
            artwork.empty() ? nullptr : artwork.data(),
            artwork.size(),
            0
        );
        if (rc != ZLAF_OK) {
            err_out = std::string("Metadata save failed: ") + zlaf_status_message(rc);
            return false;
        }
        saved_detail = "Saved metadata copy " + dst;
        return true;
    }

    zlaf_media_tags_t tags{};
    copy_tag_field(tags.title, sizeof(tags.title), title);
    copy_tag_field(tags.artist, sizeof(tags.artist), artist);
    copy_tag_field(tags.album, sizeof(tags.album), album);
    copy_tag_field(tags.year, sizeof(tags.year), year);
    if (!artwork.empty()) {
        tags.artwork_data = artwork.data();
        tags.artwork_len = artwork.size();
    }
    const int rc = zlaf_write_media_tags(src.c_str(), &tags, 1, artwork.empty() ? 0 : 1, 0);
    tags.artwork_data = nullptr;
    zlaf_free_media_tags(&tags);
    if (rc != ZLAF_OK) {
        err_out = std::string("Metadata save failed: ") + zlaf_status_message(rc);
        return false;
    }
    saved_detail = "Updated tags in " + src;
    return true;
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
    std::optional<zlaf::studio::CdDiscToc> loaded_toc;
    slint::PhysicalSize full_window_pixels{};
    bool saved_full_window = false;

    auto publish_drives = [&](const std::vector<std::string> &drives) {
        std::vector<std::string> rows = drives;
        std::string current = ss(ui->get_optical_drive_label());
        if (rows.empty()) {
            rows.emplace_back(kNoOpticalDrive);
            current = kNoOpticalDrive;
            ui->set_cd_playback_status(slint::SharedString("No optical drives found."));
        } else {
            if (std::find(rows.begin(), rows.end(), current) == rows.end()) {
                current = rows.front();
            }
            ui->set_cd_playback_status(slint::SharedString(
                "Found " + std::to_string(rows.size()) + " optical drive" +
                (rows.size() == 1 ? "" : "s") + ". Select one, then Load CD."
            ));
        }
        ui->set_optical_drives(string_model(rows));
        ui->set_optical_drive_label(slint::SharedString(current));
    };

    auto queue_cd = [&](const zlaf::studio::CdDiscToc &toc, bool play) {
        loaded_toc = toc;
        queue.sync_cd_disc_tracks(toc, nullptr, {}, false);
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

    auto refresh_optical = [&]() {
        if (player.has_job("CdLoad") || player.has_job("CdEject")) {
            ui->set_status_text(slint::SharedString("Optical drive is busy."));
            return;
        }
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
            }
        );
    };

    auto start_cd_load = [&](bool play) {
        const std::string dev = selected_optical_device(ui->get_optical_drive_label());
        if (dev.empty()) {
            ui->set_status_text(slint::SharedString("Refresh and select an optical drive first."));
            ui->set_cd_playback_status(slint::SharedString(
                "No optical drive selected. Click Refresh drives to scan."
            ));
            return;
        }
        if (loaded_toc &&
            zlaf::studio::normalize_optical_device_id(loaded_toc->device) ==
                zlaf::studio::normalize_optical_device_id(dev) &&
            !loaded_toc->tracks.empty()) {
            queue_cd(*loaded_toc, play);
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
        auto holder = std::make_shared<zlaf::studio::CdDiscToc>();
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
            [&, holder, play]() {
                if (!holder->tracks.empty()) {
                    queue_cd(*holder, play);
                }
            }
        );
    };

    ui->on_request_refresh_optical_drives(refresh_optical);
    ui->on_request_load_cd([&]() { start_cd_load(false); });
    ui->on_request_play_cd([&]() { start_cd_load(true); });
    ui->on_request_eject_cd([&]() {
        const std::string dev = selected_optical_device(ui->get_optical_drive_label());
        if (dev.empty()) {
            ui->set_status_text(slint::SharedString("Select an optical drive first."));
            return;
        }
        if (player.has_job("CdEject")) {
            return;
        }
        player.cancel_job("CdLoad");
        if (player.uses_cd_device(dev)) {
            player.release_cd_device(dev);
        }
        if (loaded_toc &&
            zlaf::studio::normalize_optical_device_id(loaded_toc->device) ==
                zlaf::studio::normalize_optical_device_id(dev)) {
            loaded_toc.reset();
        }
        queue.remove_cd_tracks(dev);
        push_queue_to_ui(*ui, queue);
        player.queue_changed();
        refresh_transport();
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

    auto restore_full_window = [&]() {
        apply_shell_min_size(*ui);
        if (saved_full_window) {
            ui->window().set_size(full_window_pixels);
            saved_full_window = false;
        }
    };
    ui->on_request_mini_player([&]() {
        const bool mini = !ui->get_mini_player_active();
        ui->set_mini_player_active(mini);
        if (mini) {
            ui->set_full_screen_active(false);
            if (!saved_full_window) {
                full_window_pixels = ui->window().size();
                saved_full_window = full_window_pixels.width > 0 && full_window_pixels.height > 0;
            }
            ui->set_shell_min_width(420.0f);
            ui->set_shell_min_height(150.0f);
            slint::LogicalSize compact;
            compact.width = 560.0f;
            compact.height = 168.0f;
            ui->window().set_size(compact);
            ui->set_status_text(slint::SharedString("Mini player"));
        } else {
            restore_full_window();
            ui->set_status_text(slint::SharedString("Full window"));
        }
    });
    ui->on_request_full_screen([&]() {
        const bool fs = !ui->get_full_screen_active();
        if (fs && ui->get_mini_player_active()) {
            ui->set_mini_player_active(false);
            restore_full_window();
        }
        ui->set_full_screen_active(fs);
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
    auto audio_filters = []() {
        std::ostringstream pattern;
        const auto &exts = zlaf::studio::supported_audio_extensions();
        for (size_t i = 0; i < exts.size(); ++i) {
            if (i) {
                pattern << ';';
            }
            pattern << '*' << exts[i];
        }
        return std::vector<zlaf::studio::platform::FileDialogFilter>{
            {"Audio files", pattern.str()},
            {"All files", "*.*"},
        };
    };
    const std::vector<zlaf::studio::platform::FileDialogFilter> zlaf_filters{
        {"7ZLAF files", "*.7zlaf;*.7ZLAF"},
    };
    const std::vector<zlaf::studio::platform::FileDialogFilter> image_filters{
        {"Images", "*.jpg;*.jpeg;*.png;*.webp;*.gif;*.bmp"},
        {"All files", "*.*"},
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

    auto apply_loaded_tags = [&](const std::string &path) {
        namespace fs = std::filesystem;
        if (path.empty() || !fs::is_regular_file(zlaf::studio::u8_to_path(path))) {
            ui->set_meta_status(slint::SharedString("File not found."));
            ui->set_status_text(slint::SharedString("Metadata file not found."));
            return;
        }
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
        apply_loaded_tags(path);
    });
    ui->on_request_browse_meta_source([&]() {
        const auto files = zlaf::studio::platform::pick_open_files_win32(
            shell_owner_hwnd(*ui),
            "Open audio file",
            {},
            audio_filters(),
            false
        );
        if (files.empty()) {
            ui->set_status_text(slint::SharedString("Metadata browse cancelled"));
            return;
        }
        apply_loaded_tags(files.front());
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
        const std::string suggested = ss(ui->get_meta_output_path());
        const std::string path = zlaf::studio::platform::pick_save_file_win32(
            shell_owner_hwnd(*ui),
            "Save edited .7ZLAF copy",
            suggested,
            "7zlaf",
            zlaf_filters
        );
        if (path.empty()) {
            ui->set_status_text(slint::SharedString("Metadata output browse cancelled"));
            return;
        }
        ui->set_meta_output_path(slint::SharedString(path));
    });
    ui->on_request_browse_artwork([&]() {
        const auto files = zlaf::studio::platform::pick_open_files_win32(
            shell_owner_hwnd(*ui),
            "Choose replacement artwork",
            {},
            image_filters,
            false
        );
        if (files.empty()) {
            ui->set_status_text(slint::SharedString("Artwork browse cancelled"));
            return;
        }
        ui->set_meta_artwork_path(slint::SharedString(files.front()));
        ui->set_meta_status(slint::SharedString("Replacement artwork selected."));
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
        auto detail = std::make_shared<std::string>();
        ui->set_status_text(slint::SharedString("Saving metadata..."));
        player.run_job(
            "Metadata",
            [=](
                zlaf::studio::CancellationToken &,
                const std::function<void(const std::string &)> &,
                std::string &err_out
            ) {
                save_metadata_edit(src, dst, title, artist, album, year, artwork, *detail, err_out);
            },
            [&, detail]() {
                ui->set_meta_status(slint::SharedString(*detail));
                ui->set_status_text(slint::SharedString(*detail));
            }
        );
    });

    ui->on_request_browse_single_source([&]() {
        const auto files = zlaf::studio::platform::pick_open_files_win32(
            shell_owner_hwnd(*ui),
            "Select source audio",
            {},
            audio_filters(),
            false
        );
        if (files.empty()) {
            ui->set_status_text(slint::SharedString("Source browse cancelled"));
            return;
        }
        ui->set_single_source_path(slint::SharedString(files.front()));
        if (ss(ui->get_single_output_path()).empty()) {
            ui->set_single_output_path(slint::SharedString(sibling_7zlaf(files.front())));
        }
    });
    ui->on_request_browse_single_output([&]() {
        const std::string path = zlaf::studio::platform::pick_save_file_win32(
            shell_owner_hwnd(*ui),
            "Save .7ZLAF",
            ss(ui->get_single_output_path()),
            "7zlaf",
            zlaf_filters
        );
        if (path.empty()) {
            ui->set_status_text(slint::SharedString("Output browse cancelled"));
            return;
        }
        ui->set_single_output_path(slint::SharedString(path));
    });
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
        const EncodeSettings settings = encoder_settings_from(model.store);
        auto summary = std::make_shared<std::string>();
        ui->set_status_text(slint::SharedString("Encoding " + zlaf::studio::path_to_u8(zlaf::studio::u8_to_path(src).filename()) + "..."));
        player.run_job(
            "Encode",
            [&player, src, dst, settings, summary](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &err_out
            ) {
                encode_one_file(src, dst, settings, cancel, progress, player.encoder_log(), *summary, err_out);
            },
            [&, summary]() {
                ui->set_status_text(slint::SharedString(*summary));
                ui->set_activity_text(slint::SharedString(*summary));
            }
        );
    });
    ui->on_request_browse_batch_input([&]() {
        const std::string folder = zlaf::studio::platform::pick_folder_win32(
            shell_owner_hwnd(*ui),
            "Select source folder",
            ss(ui->get_batch_input_folder())
        );
        if (folder.empty()) {
            ui->set_status_text(slint::SharedString("Input folder browse cancelled"));
            return;
        }
        ui->set_batch_input_folder(slint::SharedString(folder));
    });
    ui->on_request_browse_batch_output([&]() {
        const std::string folder = zlaf::studio::platform::pick_folder_win32(
            shell_owner_hwnd(*ui),
            "Select output folder",
            ss(ui->get_batch_output_folder())
        );
        if (folder.empty()) {
            ui->set_status_text(slint::SharedString("Output folder browse cancelled"));
            return;
        }
        ui->set_batch_output_folder(slint::SharedString(folder));
    });
    ui->on_request_start_batch_encode([&]() {
        if (player.has_job("Encode")) {
            ui->set_status_text(slint::SharedString("Conversion already running."));
            return;
        }
        const std::string src = ss(ui->get_batch_input_folder());
        const std::string dst = ss(ui->get_batch_output_folder());
        if (src.empty() || dst.empty()) {
            ui->set_status_text(slint::SharedString("Select both an input folder and an output folder."));
            return;
        }
        auto plan = std::make_shared<BatchPlan>(plan_batch_conversion(src, dst, ui->get_batch_include_subfolders()));
        if (!plan->error.empty()) {
            ui->set_status_text(slint::SharedString(plan->error));
            return;
        }
        const EncodeSettings settings = encoder_settings_from(model.store);
        auto summary = std::make_shared<std::string>();
        ui->set_status_text(slint::SharedString(
            "Batch converting " + std::to_string(plan->jobs.size()) + " files..."
        ));
        player.run_job(
            "Encode",
            [&player, plan, settings, summary](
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
                    std::string one_summary;
                    if (!encode_one_file(
                            in_file,
                            out_file,
                            settings,
                            cancel,
                            progress,
                            player.encoder_log(),
                            one_summary,
                            err_out
                        )) {
                        return;
                    }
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
            [&, summary]() {
                ui->set_status_text(slint::SharedString(*summary));
                ui->set_activity_text(slint::SharedString(*summary));
            }
        );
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
    slint::Timer spectrum_timer;
    spectrum_timer.start(slint::TimerMode::Repeated, std::chrono::milliseconds(16), [&]() {
        if (!optical_scan_started) {
            optical_scan_started = true;
            refresh_optical();
        }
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
