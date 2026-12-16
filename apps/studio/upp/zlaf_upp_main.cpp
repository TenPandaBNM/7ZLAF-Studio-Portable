#include "upp/zlaf_upp_window.hpp"
#include "zlaf_upp_embedded_assets.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {

struct ScopedTempDir {
    std::filesystem::path path;

    ScopedTempDir() {
        std::error_code ec;
        const auto base = std::filesystem::temp_directory_path(ec);
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        path = base / ("7zlaf_upp_selftest_" + std::to_string(tick));
        std::filesystem::create_directories(path, ec);
    }

    ~ScopedTempDir() {
        if (!path.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    }
};

void pump_upp_events(int iterations = 4, int sleep_ms = 0) {
    for (int i = 0; i < iterations; ++i) {
        Upp::Ctrl::ProcessEvents();
        if (sleep_ms > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(sleep_ms));
        }
    }
}

std::string normalize_cli_file_arg(std::string raw) {
    raw = zlaf::studio::trim_ascii(raw);
    if (raw.size() >= 7 && zlaf::studio::ascii_to_lower(raw.substr(0, 5)) == "file:") {
        std::string rest = raw.substr(5);
        while (rest.size() >= 2 && rest[0] == '/' && rest[1] == '/') {
            rest.erase(0, 1);
        }
#ifdef _WIN32
        if (rest.size() >= 3 && rest[0] == '/' && rest[2] == ':') {
            rest.erase(0, 1);
        }
#endif
        /* Percent-decode %XX in file:// URIs */
        std::string decoded;
        decoded.reserve(rest.size());
        for (size_t i = 0; i < rest.size(); ++i) {
            if (rest[i] == '%' && i + 2 < rest.size()) {
                auto hex_v = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                    return -1;
                };
                const int hi = hex_v(rest[i + 1]);
                const int lo = hex_v(rest[i + 2]);
                if (hi >= 0 && lo >= 0) {
                    decoded.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                    continue;
                }
            }
            decoded.push_back(rest[i]);
        }
        raw = zlaf::studio::path_to_native_u8(zlaf::studio::u8_to_path(decoded));
    }
    return raw;
}

int run_upp_self_test(zlaf::upp::UppStudioWindow &win, const std::filesystem::path &tmp_root) {
    win.OpenMain();
    pump_upp_events(6);

    /* 1. Exercise all 6 primary navigation pages */
    for (int page = 0; page < 6; ++page) {
        win.select_page_index(page);
        pump_upp_events(4);
    }
    win.select_page_index(0);

    /* 2. Exercise responsive 2-column (<1120 vs >=1120) layout */
    win.SetRect(80, 60, 980, 760);
    pump_upp_events(4);
    win.SetRect(80, 60, 1200, 800);
    pump_upp_events(4);

    /* 3. Exercise all 8 Settings tabs & every interactive control */
    auto &sdlg = win.settings_dialog();
    if (sdlg.tab_count() != 8) {
        std::fprintf(stderr, "SELF-TEST FAILED: expected 8 Settings tabs, got %d\n", sdlg.tab_count());
        return 1;
    }
    sdlg.Open(&win);
    pump_upp_events(4);

    int toggled_checks = 0;
    int cycled_combos = 0;
    int nudged_sliders = 0;
    for (int t = 0; t < sdlg.tab_count(); ++t) {
        sdlg.set_current_tab(t);
        pump_upp_events(3);

        for (Upp::Option *chk : sdlg.all_checkboxes_on_tab(t)) {
            if (!chk || !chk->IsEnabled()) continue;
            const int was = chk->Get();
            chk->Set(was ? 0 : 1);
            chk->WhenAction();
            pump_upp_events(2);
            chk->Set(was);
            chk->WhenAction();
            pump_upp_events(2);
            ++toggled_checks;
        }

        for (Upp::DropList *cb : sdlg.all_combos_on_tab(t)) {
            if (!cb || !cb->IsEnabled() || cb->GetCount() <= 0) continue;
            const int was = cb->GetIndex();
            for (int i = 0; i < cb->GetCount(); ++i) {
                cb->SetIndex(i);
                cb->WhenAction();
                pump_upp_events(2);
            }
            cb->SetIndex(was >= 0 ? was : 0);
            cb->WhenAction();
            pump_upp_events(2);
            ++cycled_combos;
        }

        for (zlaf::upp::AeroSliderCtrl *sl : sdlg.all_sliders_on_tab(t)) {
            if (!sl || !sl->IsEnabled()) continue;
            const int was = sl->value();
            sl->SetValueAndFire(sl->GetMin());
            pump_upp_events(2);
            sl->SetValueAndFire(sl->GetMax());
            pump_upp_events(2);
            sl->SetValueAndFire(was);
            pump_upp_events(2);
            ++nudged_sliders;
        }
    }

    /* 4. Exercise System info Detect + Diagnostics clear */
    sdlg.set_current_tab(7);
    sdlg.trigger_detect_system_info();
    pump_upp_events(45, 20);
    sdlg.trigger_clear_diagnostics();
    pump_upp_events(3);

    std::printf(
        "SELF-TEST: settings controls exercised (checkboxes=%d combos=%d sliders=%d)\n",
        toggled_checks,
        cycled_combos,
        nudged_sliders
    );
    std::fflush(stdout);
    if (toggled_checks < 20) {
        std::fprintf(stderr, "SELF-TEST FAILED: expected to toggle >=20 Settings checkboxes, got %d\n", toggled_checks);
        return 1;
    }
    sdlg.Close();
    pump_upp_events(3);

    /* 5. Exercise About, Licence Viewer (BSD-2-Clause U++ + 0BSD + MIT), and Offline Change Log */
    auto about = win.create_about_dialog_instance();
    about->Open(&win);
    pump_upp_events(3);

    const std::string lic_summary = about->license_summary_text();
    if (lic_summary.find("BSD-2-Clause") == std::string::npos ||
        lic_summary.find("0BSD") == std::string::npos ||
        lic_summary.find("MIT") == std::string::npos ||
        lic_summary.find("Icons from SVG Repo") == std::string::npos ||
        !about->has_license_texts_button()) {
        std::fprintf(stderr, "SELF-TEST FAILED: About dialog does not disclose BSD-2-Clause / 0BSD / MIT / SVG Repo licences\n");
        return 1;
    }

    auto clog = win.create_changelog_dialog_instance();
    clog->Open(about.get());
    pump_upp_events(3);
    if (clog->plain_text().size() < 200) {
        std::fprintf(stderr, "SELF-TEST FAILED: bundled full-changelog.html text is empty\n");
        return 1;
    }
    clog->Close();

    auto lic_dlg = win.create_licenses_dialog_instance();
    if (lic_dlg->document_count() < 6) {
        std::fprintf(stderr, "SELF-TEST FAILED: licence text viewer expected >=6 documents, got %d\n", lic_dlg->document_count());
        return 1;
    }
    lic_dlg->Open(about.get());
    for (int i = 0; i < lic_dlg->document_count(); ++i) {
        lic_dlg->select_document(i);
        pump_upp_events(2);
        if (lic_dlg->current_document_text().size() < 100) {
            std::fprintf(stderr, "SELF-TEST FAILED: bundled licence text '%s' is empty\n", lic_dlg->current_document_title().c_str());
            return 1;
        }
    }
    const int upp_lic_idx = lic_dlg->find_document_containing("Ultimate++");
    if (upp_lic_idx < 0) {
        std::fprintf(stderr, "SELF-TEST FAILED: Ultimate++ BSD-2-Clause licence text not bundled in executable\n");
        return 1;
    }
    const int svgrepo_lic_idx = lic_dlg->find_document_containing("SVG Repo");
    if (svgrepo_lic_idx < 0) {
        std::fprintf(stderr, "SELF-TEST FAILED: SVG Repo Orchid MIT licence text not bundled in executable\n");
        return 1;
    }
    lic_dlg->select_document(upp_lic_idx);
    pump_upp_events(2);
    if (lic_dlg->current_document_text().find("Redistribution and use in source and binary forms") == std::string::npos) {
        std::fprintf(stderr, "SELF-TEST FAILED: Ultimate++ BSD-2-Clause verbatim text incomplete\n");
        return 1;
    }
    lic_dlg->Close();
    about->Close();
    pump_upp_events(3);

    /* 6. Exercise Portrait Mini Player (1:2) & Frameless Full Screen Now Playing */
    win.open_mini_player();
    pump_upp_events(4);
    win.mini_player().Close();

    win.open_full_screen();
    pump_upp_events(4);
    win.full_screen_player().Close();
    pump_upp_events(3);

    /* 7. Exercise First-Run Setup window & Windows MSI installer seeding */
    {
        zlaf::studio::SettingsStore fresh_cfg(tmp_root / "fresh_setup.json", false);
        if (!zlaf::studio::should_show_linux_initial_setup(fresh_cfg, true)) {
            std::fprintf(stderr, "SELF-TEST FAILED: should_show_linux_initial_setup(force=true) returned false\n");
            return 1;
        }
        const auto xdg_dir = tmp_root / "xdg_data";
        const auto custom_out = tmp_root / "custom_rips";
        zlaf::upp::UppFirstRunSetupDialog setup_dlg(&fresh_cfg, xdg_dir);
        setup_dlg.Open(&win);
        pump_upp_events(3);
        setup_dlg.output_dir_edit().SetData(zlaf::upp::to_upp(zlaf::studio::path_to_native_u8(custom_out)));
        setup_dlg.theme_combo().SetData("dark");
        setup_dlg.encoder_backend_combo().SetData(ZLAF_BACKEND_V6_HIGH);
        setup_dlg.cd_autoload_checkbox().Set(0);
        setup_dlg.apply_selected_settings();
        setup_dlg.Close();
        pump_upp_events(2);

        if (!fresh_cfg.get_bool("setup/initial_setup_completed", false) ||
            fresh_cfg.get_string("appearance/theme") != "dark" ||
            fresh_cfg.get_string("conversion/encoder_backend") != ZLAF_BACKEND_V6_HIGH ||
            fresh_cfg.get_bool("placeholders/cd_auto_load_var", true) != false) {
            std::fprintf(stderr, "SELF-TEST FAILED: UppFirstRunSetupDialog did not persist selected defaults\n");
            return 1;
        }
        if (!std::filesystem::exists(xdg_dir / "applications" / "com.github.TenPandaBNM.ZLAFStudio.desktop") ||
            !std::filesystem::exists(xdg_dir / "mime" / "packages" / "com.github.TenPandaBNM.ZLAFStudio.xml")) {
            std::fprintf(stderr, "SELF-TEST FAILED: UppFirstRunSetupDialog did not write user XDG .desktop or MIME XML\n");
            return 1;
        }
        if (zlaf::studio::should_show_linux_initial_setup(fresh_cfg, false, true)) {
            std::fprintf(stderr, "SELF-TEST FAILED: completed setup triggered should_show_linux_initial_setup again\n");
            return 1;
        }

        /* Windows MSI installer defaults seeding & non-overwrite of existing user preferences */
        zlaf::studio::SettingsStore msi_fresh(tmp_root / "msi_fresh.json", false);
        const std::string msi_out = zlaf::studio::path_to_native_u8(tmp_root / "msi_rips");
        const std::map<std::string, std::string> msi_vals = {
            {"OutputDirectory", msi_out},
            {"DefaultColorTheme", "dark"},
            {"DefaultEncoderMode", ZLAF_BACKEND_V6_POTATO},
            {"DefaultCdAutoLoad", "0"},
            {"DefaultOnlineArt", "0"},
        };
        zlaf::studio::apply_windows_installer_defaults(msi_fresh, msi_vals);
        if (zlaf::studio::default_output_folder(&msi_fresh) != msi_out ||
            msi_fresh.get_string("appearance/theme") != "dark" ||
            msi_fresh.get_string("conversion/encoder_backend") != ZLAF_BACKEND_V6_POTATO ||
            msi_fresh.get_bool("placeholders/cd_auto_load_var", true) != false ||
            msi_fresh.get_bool("cd/auto_online_metadata", true) != false) {
            std::fprintf(stderr, "SELF-TEST FAILED: apply_windows_installer_defaults did not seed unset keys\n");
            return 1;
        }

        zlaf::studio::SettingsStore msi_existing(tmp_root / "msi_existing.json", false);
        const std::string user_out = zlaf::studio::path_to_native_u8(tmp_root / "user_rips");
        msi_existing.set_string("setup/default_output_dir", user_out);
        msi_existing.set_string("appearance/theme", "light");
        msi_existing.set_string("conversion/encoder_backend", ZLAF_BACKEND_V6_HIGH);
        msi_existing.set_bool("placeholders/cd_auto_load_var", true);
        msi_existing.set_bool("cd/auto_online_metadata", true);
        zlaf::studio::apply_windows_installer_defaults(msi_existing, msi_vals);
        if (zlaf::studio::default_output_folder(&msi_existing) != user_out ||
            msi_existing.get_string("appearance/theme") != "light" ||
            msi_existing.get_string("conversion/encoder_backend") != ZLAF_BACKEND_V6_HIGH ||
            msi_existing.get_bool("placeholders/cd_auto_load_var", false) != true ||
            msi_existing.get_bool("cd/auto_online_metadata", false) != true) {
            std::fprintf(stderr, "SELF-TEST FAILED: apply_windows_installer_defaults overwrote existing preferences\n");
            return 1;
        }
    }

    /* 8. Exercise batch_override_tags_var gating on Batch Converter page */
    {
        auto &batch_page = win.batch_conversion_page();
        const bool was_checked = sdlg.get_toggle("batch_override_tags_var");
        sdlg.set_toggle("batch_override_tags_var", false, true);
        pump_upp_events(2);
        if (batch_page.artist_edit().IsEnabled() || batch_page.album_edit().IsEnabled() || batch_page.year_edit().IsEnabled()) {
            std::fprintf(stderr, "SELF-TEST FAILED: batch override fields remained enabled when batch_override_tags_var was unchecked\n");
            return 1;
        }
        sdlg.set_toggle("batch_override_tags_var", true, true);
        pump_upp_events(2);
        if (!batch_page.artist_edit().IsEnabled() || !batch_page.album_edit().IsEnabled() || !batch_page.year_edit().IsEnabled()) {
            std::fprintf(stderr, "SELF-TEST FAILED: batch override fields did not enable when batch_override_tags_var was checked\n");
            return 1;
        }
        sdlg.set_toggle("batch_override_tags_var", was_checked, true);
        pump_upp_events(2);
    }

    /* 9. Regression check: background polls (DiscMonitor, AudioDevicePoller, playback tick, ManualArtPreview)
     *    must NEVER disable, clear, or steal focus/caret from active EditStrings or DropLists. */
    {
        win.select_page_index(2);
        pump_upp_events(2);
        auto &dp = win.disc_page();
        auto &artist = dp.artist_entry();
        artist.SetData("Daft Punk");
        artist.SetFocus();
        artist.Move(4, false);
        pump_upp_events(2);

        win.trigger_maintenance_polls_for_test();
        for (int tick = 0; tick < 25; ++tick) {
            Upp::Ctrl::ProcessEvents();
            if (!artist.IsEnabled() || !dp.read_mode_combo().IsEnabled() || !dp.output_format_combo().IsEnabled()) {
                std::fprintf(stderr, "SELF-TEST FAILED: CD Ripper inputs/dropdowns were disabled during background DiscMonitor poll\n");
                return 1;
            }
            if (zlaf::upp::to_std(artist.GetData()) != "Daft Punk" ||
                artist.GetCaretRect() != artist.GetCaretRect(4)) {
                std::fprintf(stderr, "SELF-TEST FAILED: CD Ripper focused EditString text or caret was altered by background poll\n");
                return 1;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
        }
        artist.Insert('!');
        if (zlaf::upp::to_std(artist.GetData()) != "Daft! Punk") {
            std::fprintf(stderr, "SELF-TEST FAILED: mid-string typing after background poll inserted at wrong position\n");
            return 1;
        }
        artist.Clear();

        /* ManualArtPreview background thumbnail fetch must not disable query_edit or provider_combo */
        dp.set_manual_search_open_for_test(true);
        auto &ms = dp.manual_search_panel();
        ms.query_edit().SetData("Discovery");
        ms.query_edit().SetFocus();
        ms.query_edit().Move(3, false);
        win.player_controller().run_job(
            "ManualArtPreview",
            [](zlaf::studio::CancellationToken &, const auto &, std::string &) {
                std::this_thread::sleep_for(std::chrono::milliseconds(60));
            }
        );
        for (int tick = 0; tick < 12; ++tick) {
            Upp::Ctrl::ProcessEvents();
            if (!ms.query_edit().IsEnabled() || !ms.provider_combo().IsEnabled()) {
                std::fprintf(stderr, "SELF-TEST FAILED: ManualArtPreview disabled manual search query field or provider dropdown\n");
                return 1;
            }
            if (ms.query_edit().GetCaretRect() != ms.query_edit().GetCaretRect(3)) {
                std::fprintf(stderr, "SELF-TEST FAILED: ManualArtPreview disturbed manual search caret position\n");
                return 1;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        dp.set_manual_search_open_for_test(false);

        /* Settings > Playback audio output DropList must not rebuild or lose items on repeated hot-plug polls */
        sdlg.Open(&win);
        sdlg.set_current_tab(1);
        pump_upp_events(2);
        auto &dev_cb = sdlg.output_panel().device_combo();
        const int before_cnt = dev_cb.GetCount();
        const std::string before_key = zlaf::upp::to_std(dev_cb.GetData());
        win.trigger_maintenance_polls_for_test();
        pump_upp_events(15, 10);
        if (dev_cb.GetCount() != before_cnt || zlaf::upp::to_std(dev_cb.GetData()) != before_key || !dev_cb.IsEnabled()) {
            std::fprintf(stderr, "SELF-TEST FAILED: Settings audio output dropdown was disrupted by hot-plug poll\n");
            return 1;
        }
        sdlg.Close();
        pump_upp_events(2);
    }

    /* 9. Verify all 30 embedded vector SVG icons rasterize with crisp coverage & transparent background */
    {
        static const std::array<std::pair<const char *, const char *>, 30> kAllSvgs = {{
            {"music_player", zlaf::upp::assets::kSvgMusicPlayer_cstr()},
            {"play_queue", zlaf::upp::assets::kSvgPlayQueue_cstr()},
            {"cd_ripper", zlaf::upp::assets::kSvgCdRipper_cstr()},
            {"single_track", zlaf::upp::assets::kSvgSingleTrack_cstr()},
            {"batch_converter", zlaf::upp::assets::kSvgBatchConverter_cstr()},
            {"metadata", zlaf::upp::assets::kSvgMetadata_cstr()},
            {"settings", zlaf::upp::assets::kSvgSettings_cstr()},
            {"equalizer", zlaf::upp::assets::kSvgEqualizer_cstr()},
            {"mini_player", zlaf::upp::assets::kSvgMiniPlayer_cstr()},
            {"fullscreen", zlaf::upp::assets::kSvgFullscreen_cstr()},
            {"actual_size", zlaf::upp::assets::kSvgActualSize_cstr()},
            {"shuffle", zlaf::upp::assets::kSvgShuffle_cstr()},
            {"prev", zlaf::upp::assets::kSvgPrev_cstr()},
            {"play", zlaf::upp::assets::kSvgPlay_cstr()},
            {"pause", zlaf::upp::assets::kSvgPause_cstr()},
            {"stop", zlaf::upp::assets::kSvgStop_cstr()},
            {"close", zlaf::upp::assets::kSvgClose_cstr()},
            {"next", zlaf::upp::assets::kSvgNext_cstr()},
            {"loop", zlaf::upp::assets::kSvgLoop_cstr()},
            {"volume", zlaf::upp::assets::kSvgVolume_cstr()},
            {"plus", zlaf::upp::assets::kSvgPlus_cstr()},
            {"folder", zlaf::upp::assets::kSvgFolder_cstr()},
            {"refresh", zlaf::upp::assets::kSvgRefresh_cstr()},
            {"eject", zlaf::upp::assets::kSvgEject_cstr()},
            {"search", zlaf::upp::assets::kSvgSearch_cstr()},
            {"globe", zlaf::upp::assets::kSvgGlobe_cstr()},
            {"save", zlaf::upp::assets::kSvgSave_cstr()},
            {"benchmark", zlaf::upp::assets::kSvgBenchmark_cstr()},
            {"trash", zlaf::upp::assets::kSvgTrash_cstr()},
            {"info", zlaf::upp::assets::kSvgInfo_cstr()},
        }};
        for (const auto &[name, svg_xml] : kAllSvgs) {
            const Upp::Image ico = zlaf::upp::render_svg_icon_transparent(svg_xml, 16, Upp::Color(0xea, 0xf5, 0xfb));
            if (ico.GetWidth() != 16 || ico.GetHeight() != 16) {
                std::fprintf(stderr, "SELF-TEST FAILED: SVG icon '%s' failed to render 16x16 image\n", name);
                return 1;
            }
            int lit = 0;
            int transparent = 0;
            for (int y = 0; y < 16; ++y) {
                const Upp::RGBA *row = ico[y];
                for (int x = 0; x < 16; ++x) {
                    if (row[x].a >= 48) ++lit;
                    if (row[x].a == 0) ++transparent;
                }
            }
            if (lit < 12 || transparent < 24) {
                std::fprintf(
                    stderr,
                    "SELF-TEST FAILED: SVG icon '%s' unexpected coverage (lit=%d transparent=%d)\n",
                    name,
                    lit,
                    transparent
                );
                return 1;
            }
        }
    }

    /* 10. Security regression: crafted QTF object pointer strings and untrusted metadata labels */
    {
        const Upp::RichText qtf_rt = Upp::ParseQTF("@@#0;@@#18446744073709551615;@@#42");
        (void)qtf_rt.GetLength();

        const std::string crafted = std::string("&\x01@@#0;R&B & Soul", 17);
        Upp::Label probe_lbl;
        zlaf::upp::set_plain_label(probe_lbl, crafted);
        if (zlaf::upp::to_std(probe_lbl.GetText()) != "&@@#0;R&B & Soul" || probe_lbl.GetAccessKeys() != 0) {
            std::fprintf(
                stderr,
                "SELF-TEST FAILED: set_plain_label did not strip QTF prefix or preserve literal '&' ('%s')\n",
                zlaf::upp::to_std(probe_lbl.GetText()).c_str()
            );
            return 1;
        }
        probe_lbl.SetRect(0, 0, 220, 28);
        Upp::ImageDraw idw(220, 28);
        probe_lbl.Paint(idw);
    }

    win.Close();
    pump_upp_events(4);
    std::printf(
        "7ZLAF-Studio Ultimate++ v2026.1 C++23 self-test passed "
        "(6 pages, 8 Settings tabs, About, Licences, Changelog, Mini Player, Full Screen, First-Run Setup).\n"
    );
    std::fflush(stdout);
    return 0;
}

int run_upp_dump_screenshots(
    zlaf::upp::UppStudioWindow &win,
    const std::filesystem::path &out_dir,
    const std::string &demo_track,
    const std::filesystem::path &tmp_root
) {
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);

    win.SetRect(60, 40, 1200, 800);
    win.OpenMain();
    win.refresh_system_info();
    pump_upp_events(12, 35);

    if (!demo_track.empty() && std::filesystem::exists(zlaf::studio::u8_to_path(demo_track), ec)) {
        win.open_paths({demo_track}, false);
        pump_upp_events(8, 25);
    }

    static constexpr std::array<const char *, 6> kPageSlugs = {
        "01_player.png",
        "02_queue.png",
        "03_cd_ripper.png",
        "04_single_track.png",
        "05_batch_converter.png",
        "06_metadata.png"
    };
    for (int p = 0; p < 6; ++p) {
        win.select_page_index(p);
        pump_upp_events(5, 20);
        zlaf::upp::save_ctrl_screenshot_png(win, out_dir / kPageSlugs[static_cast<size_t>(p)]);
    }
    win.select_page_index(0);
    pump_upp_events(3);

    auto &sdlg = win.settings_dialog();
    sdlg.SetRect(100, 70, 680, 660);
    sdlg.Open(&win);
    sdlg.set_current_tab(0);
    pump_upp_events(4, 15);
    zlaf::upp::save_ctrl_screenshot_png(sdlg, out_dir / "07_settings_appearance.png");

    sdlg.set_current_tab(3);
    pump_upp_events(4, 15);
    zlaf::upp::save_ctrl_screenshot_png(sdlg, out_dir / "07b_settings_conversion_benchmark.png");

    sdlg.set_current_tab(7);
    pump_upp_events(15, 35);
    zlaf::upp::save_ctrl_screenshot_png(sdlg, out_dir / "08_settings_sysinfo.png");

    auto about = win.create_about_dialog_instance();
    about->SetRect(120, 80, 680, 620);
    about->Open(&win);
    pump_upp_events(4, 15);
    zlaf::upp::save_ctrl_screenshot_png(*about, out_dir / "09_about.png");

    auto lic_dlg = win.create_licenses_dialog_instance();
    lic_dlg->SetRect(130, 90, 720, 560);
    lic_dlg->Open(about.get());
    pump_upp_events(4, 15);
    zlaf::upp::save_ctrl_screenshot_png(*lic_dlg, out_dir / "14_licenses.png");
    lic_dlg->Close();

    auto clog = win.create_changelog_dialog_instance();
    clog->SetRect(120, 80, 760, 600);
    clog->Open(about.get());
    pump_upp_events(4, 15);
    zlaf::upp::save_ctrl_screenshot_png(*clog, out_dir / "10_changelog.png");
    clog->Close();

    about->Close();
    sdlg.Close();

    win.open_mini_player();
    win.mini_player().SetRect(140, 80, 320, 640);
    pump_upp_events(4, 15);
    zlaf::upp::save_ctrl_screenshot_png(win.mini_player(), out_dir / "11_mini_player.png");
    win.mini_player().Close();

    win.full_screen_player().SetRect(0, 0, 1366, 768);
    win.full_screen_player().Open(&win);
    pump_upp_events(4, 15);
    zlaf::upp::save_ctrl_screenshot_png(win.full_screen_player(), out_dir / "12_full_screen.png");
    win.full_screen_player().Close();

    {
        zlaf::studio::SettingsStore shot_cfg(tmp_root / "shot_setup.json", false);
        shot_cfg.set_string("appearance/theme", "dark");
        zlaf::upp::UppFirstRunSetupDialog setup_dlg(&shot_cfg, tmp_root / "xdg_shot");
        setup_dlg.SetRect(120, 80, 740, 580);
        setup_dlg.Open(&win);
        pump_upp_events(5, 20);
        zlaf::upp::save_ctrl_screenshot_png(setup_dlg, out_dir / "13_linux_initial_setup.png");
        setup_dlg.Close();
    }

    win.Close();
    pump_upp_events(4);
    return 0;
}

} // namespace

GUI_APP_MAIN {
    zlaf::studio::platform::pin_win32_dll_directory();

    std::vector<std::string> args = zlaf::studio::platform::get_win32_command_line_args_utf8();
    if (args.empty()) {
        const Upp::Vector<Upp::String> &ucmd = Upp::CommandLine();
        args.push_back("7ZLAF-Studio");
        for (const Upp::String &a : ucmd) {
            args.push_back(zlaf::upp::to_std(a));
        }
    }

    bool self_test = false;
    bool force_first_run_setup = false;
    bool no_glass = false;
    bool software_render = false;
    std::string dump_dir;
    std::string demo_track;
    std::vector<std::string> cli_paths;

    for (size_t i = 1; i < args.size(); ++i) {
        const std::string &arg = args[i];
        if (arg == "--self-test") {
            self_test = true;
        } else if (arg == "--first-run-setup") {
            force_first_run_setup = true;
        } else if (arg == "--no-glass") {
            no_glass = true;
        } else if (arg == "--software-render") {
            software_render = true;
        } else if (arg == "--dump-screenshots" && i + 1 < args.size()) {
            dump_dir = args[++i];
        } else if (arg == "--demo-track" && i + 1 < args.size()) {
            demo_track = normalize_cli_file_arg(args[++i]);
        } else if (!arg.empty() && arg[0] != '-') {
            const std::string norm = normalize_cli_file_arg(arg);
            std::error_code ec;
            if (!norm.empty() && std::filesystem::exists(zlaf::studio::u8_to_path(norm), ec)) {
                cli_paths.push_back(norm);
            }
        }
    }

    if (self_test || !dump_dir.empty()) {
        ScopedTempDir temp_dir;
        zlaf::studio::SettingsStore isolated(temp_dir.path / "self_test_settings.json", false);
        if (!dump_dir.empty()) {
            isolated.set_string("appearance/theme", "dark");
            isolated.save();
        }
        int rc = 0;
        {
            zlaf::upp::UppStudioWindow window(&isolated, no_glass, software_render);
            if (self_test) {
                rc = run_upp_self_test(window, temp_dir.path);
            } else {
                rc = run_upp_dump_screenshots(
                    window,
                    zlaf::studio::u8_to_path(dump_dir),
                    demo_track,
                    temp_dir.path
                );
            }
        }
        Upp::SetExitCode(rc);
        return;
    }

    const auto settings_path = zlaf::studio::SettingsStore::resolve_default_settings_path(
        zlaf::studio::platform::get_win32_executable_dir()
    );
    zlaf::studio::SettingsStore user_settings(settings_path, true);
    zlaf::studio::apply_windows_installer_defaults(user_settings);

    if (zlaf::studio::should_show_linux_initial_setup(user_settings, force_first_run_setup)) {
        zlaf::upp::UppFirstRunSetupDialog setup_dialog(&user_settings);
        setup_dialog.Run();
    }

    zlaf::upp::UppStudioWindow window(&user_settings, no_glass, software_render);
    window.OpenMain();
    if (!cli_paths.empty()) {
        Upp::PostCallback([&window, cli_paths]() {
            window.open_paths(cli_paths, true);
        });
    }
    Upp::Ctrl::EventLoop(&window);
}
