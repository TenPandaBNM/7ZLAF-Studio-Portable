#include "logic/aero_backdrop_renderer.hpp"
#include "logic/studio_album.hpp"
#include "logic/studio_cd_rip.hpp"
#include "logic/studio_diagnostics.hpp"
#include "logic/studio_dispatcher.hpp"
#include "logic/studio_encoder_log.hpp"
#include "logic/studio_hydrator.hpp"
#include "logic/studio_image_blur.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_player.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_track_readout.hpp"
#include "platform/linux_mpris.hpp"
#include "platform/linux_platform_bridge.hpp"
#include "platform/win_platform_bridge.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#endif

namespace {

using namespace zlaf::studio;

#define REQUIRE_TRUE(cond, msg)                                                           \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));        \
            return false;                                                                 \
        }                                                                                 \
    } while (0)

struct ScopedTempDir {
    std::filesystem::path path;

    ScopedTempDir() {
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("zlaf_test_studio_logic_" + std::to_string(tick));
        std::filesystem::create_directories(path);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

class MockUiDispatcher final : public UiDispatcher {
public:
    void post(std::move_only_function<void()> task) override {
        std::lock_guard<std::mutex> lk(mtx_);
        queue_.push(std::move(task));
    }

    size_t drain() {
        size_t ran = 0;
        while (true) {
            std::move_only_function<void()> task;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                if (queue_.empty()) break;
                task = std::move(queue_.front());
                queue_.pop();
            }
            if (task) task();
            ++ran;
        }
        return ran;
    }

private:
    std::mutex mtx_;
    std::queue<std::move_only_function<void()>> queue_;
};

std::vector<uint8_t> make_minimal_wav_bytes(uint32_t sr = 44100, uint16_t frames = 512) {
    const uint16_t ch = 2;
    const uint16_t sw = 2;
    const uint32_t data_bytes = static_cast<uint32_t>(frames) * ch * sw;
    const uint32_t riff_size = 36u + data_bytes;
    std::vector<uint8_t> out(44u + data_bytes, 0);
    std::memcpy(out.data() + 0, "RIFF", 4);
    auto put32 = [&](size_t off, uint32_t v) {
        out[off + 0] = static_cast<uint8_t>(v & 0xFFu);
        out[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        out[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        out[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    };
    auto put16 = [&](size_t off, uint16_t v) {
        out[off + 0] = static_cast<uint8_t>(v & 0xFFu);
        out[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    };
    put32(4, riff_size);
    std::memcpy(out.data() + 8, "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1); /* PCM */
    put16(22, ch);
    put32(24, sr);
    put32(28, sr * ch * sw);
    put16(32, ch * sw);
    put16(34, sw * 8);
    std::memcpy(out.data() + 36, "data", 4);
    put32(40, data_bytes);
    return out;
}

std::vector<uint8_t> make_solid_bmp_24(uint8_t r, uint8_t g, uint8_t b) {
    /* 4x4 24-bit uncompressed BMP (row stride = 12 bytes, 0 padding) */
    constexpr uint32_t w = 4;
    constexpr uint32_t h = 4;
    constexpr uint32_t pix_bytes = w * h * 3;
    std::vector<uint8_t> bmp(54 + pix_bytes, 0);
    bmp[0] = 'B'; bmp[1] = 'M';
    const uint32_t total = static_cast<uint32_t>(bmp.size());
    std::memcpy(bmp.data() + 2, &total, 4);
    const uint32_t offset = 54;
    std::memcpy(bmp.data() + 10, &offset, 4);
    const uint32_t dib = 40;
    std::memcpy(bmp.data() + 14, &dib, 4);
    std::memcpy(bmp.data() + 18, &w, 4);
    std::memcpy(bmp.data() + 22, &h, 4);
    const uint16_t planes = 1;
    const uint16_t bpp = 24;
    std::memcpy(bmp.data() + 26, &planes, 2);
    std::memcpy(bmp.data() + 28, &bpp, 2);
    std::memcpy(bmp.data() + 34, &pix_bytes, 4);
    for (size_t i = 0; i < w * h; ++i) {
        bmp[54 + i * 3 + 0] = b;
        bmp[54 + i * 3 + 1] = g;
        bmp[54 + i * 3 + 2] = r;
    }
    return bmp;
}

bool test_settings_migration() {
    ScopedTempDir tmp;

    /* 1. Legacy QSettings INI migration (including %2F keys, booleans, ints, UTF-8, @Rect) */
    const auto ini_path = tmp.path / "Qt Preview.conf";
    {
        std::ofstream ofs(ini_path, std::ios::binary);
        ofs << "[General]\n"
            << "geometry=@Rect(140 95 1280 820)\n"
            << "[appearance]\n"
            << "theme=dark\n"
            << "mica=true\n"
            << "[glass]\n"
            << "enabled=false\n"
            << "opacity=91\n"
            << "blur=10\n"
            << "[conversion]\n"
            << "encoder_backend=v6_high\n"
            << "[setup]\n"
            << "default_output_dir=\"/home/test/Music/7ZLAF Rips\"\n"
            << "[placeholders]\n"
            << "cd_auto_load_var=false\n"
            << "batch_override_tags_var=true\n";
    }

    const auto json_path = tmp.path / "settings.json";
    SettingsStore store(json_path, false);
    REQUIRE_TRUE(store.import_from_qsettings_ini(ini_path), "import_from_qsettings_ini failed");
    REQUIRE_TRUE(store.migrated_from_qt6(), "migrated_from_qt6 flag not set");
    REQUIRE_TRUE(store.save(), "SettingsStore::save failed");

    /* Reload from disk and verify deterministic round-trip */
    SettingsStore reloaded(json_path, false);
    REQUIRE_TRUE(reloaded.migrated_from_qt6(), "reloaded migrated_from_qt6 flag lost");
    REQUIRE_TRUE(reloaded.get_string("appearance/theme") == "dark", "appearance/theme mismatch");
    REQUIRE_TRUE(reloaded.get_bool("appearance/mica") == true, "appearance/mica mismatch");
    REQUIRE_TRUE(reloaded.get_bool("glass/enabled", true) == false, "glass/enabled mismatch");
    REQUIRE_TRUE(reloaded.get_int("glass/opacity") == 91, "glass/opacity mismatch");
    REQUIRE_TRUE(reloaded.get_int("glass/blur") == 10, "glass/blur mismatch");
    REQUIRE_TRUE(reloaded.get_string("conversion/encoder_backend") == "v6_high", "encoder_backend mismatch");
    REQUIRE_TRUE(reloaded.get_string("setup/default_output_dir") == "/home/test/Music/7ZLAF Rips", "default_output_dir mismatch");
    REQUIRE_TRUE(reloaded.get_bool("placeholders/cd_auto_load_var", true) == false, "cd_auto_load_var mismatch");
    REQUIRE_TRUE(reloaded.get_bool("placeholders/batch_override_tags_var", false) == true, "batch_override_tags_var mismatch");

    const WindowGeometry geom = reloaded.get_window_geometry();
    REQUIRE_TRUE(geom.valid && geom.x == 140 && geom.y == 95 && geom.width == 1280 && geom.height == 820,
                 "@Rect geometry migration mismatch");

#ifdef _WIN32
    /* 2. Windows Registry QSettings migration under a temporary isolated test subkey */
    const std::wstring test_subkey = L"Software\\7ZLAF Studio\\UnitTest_QtPreview_Migration";
    RegDeleteTreeW(HKEY_CURRENT_USER, test_subkey.c_str());
    HKEY hk_app = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, (test_subkey + L"\\appearance").c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hk_app, nullptr) == ERROR_SUCCESS) {
        const wchar_t *val = L"light";
        RegSetValueExW(hk_app, L"theme", 0, REG_SZ, reinterpret_cast<const BYTE *>(val), static_cast<DWORD>((wcslen(val) + 1) * sizeof(wchar_t)));
        RegCloseKey(hk_app);
    }
    HKEY hk_gl = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, (test_subkey + L"\\glass").c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hk_gl, nullptr) == ERROR_SUCCESS) {
        DWORD op = 88;
        RegSetValueExW(hk_gl, L"opacity", 0, REG_DWORD, reinterpret_cast<const BYTE *>(&op), sizeof(op));
        RegCloseKey(hk_gl);
    }

    SettingsStore reg_store(tmp.path / "reg_settings.json", false);
    const bool reg_ok = reg_store.import_from_qsettings_registry(test_subkey);
    RegDeleteTreeW(HKEY_CURRENT_USER, test_subkey.c_str());
    REQUIRE_TRUE(reg_ok, "import_from_qsettings_registry failed");
    REQUIRE_TRUE(reg_store.get_string("appearance/theme") == "light", "Registry theme mismatch");
    REQUIRE_TRUE(reg_store.get_int("glass/opacity") == 88, "Registry DWORD opacity mismatch");
#endif

    /* 3. Multi-monitor disconnected display geometry clamping */
    WindowGeometry offscreen{-2500, -900, 1400, 900, false, true};
    const std::vector<MonitorWorkArea> mons = {{0, 0, 1920, 1040}};
    const WindowGeometry clamped = clamp_window_geometry(offscreen, mons);
    REQUIRE_TRUE(clamped.valid && clamped.x >= 0 && clamped.y >= 0 &&
                 clamped.x + clamped.width <= 1920 && clamped.y + clamped.height <= 1040,
                 "clamp_window_geometry failed to recover offscreen window");

    /* 3b. Saved 860x620 window at 150% UI scale grows to the scaled
       shell minimum (1290x930), still capped to the work area (#55). */
    WindowGeometry small{0, 0, 860, 620, false, true};
    const WindowGeometry scaled = clamp_window_geometry(small, mons, 1290, 930);
    REQUIRE_TRUE(scaled.width == 1290 && scaled.height == 930,
                 "clamp_window_geometry ignored scaled minimum");

    return true;
}

bool test_first_run_setup() {
    ScopedTempDir tmp;

    /* 1. Fresh Linux store triggers initial setup; force_show triggers on any OS */
    SettingsStore fresh_cfg(tmp.path / "fresh_linux.json", false);
    REQUIRE_TRUE(should_show_linux_initial_setup(fresh_cfg, true, false),
                 "should_show_linux_initial_setup(force=true) returned false");
    REQUIRE_TRUE(should_show_linux_initial_setup(fresh_cfg, false, true),
                 "fresh simulated Linux SettingsStore did not trigger initial setup");

    const auto xdg_dir = tmp.path / "xdg_data";
    const auto custom_out = tmp.path / "custom_rips";
    /* Verified Exec= requires a real on-disk executable (Windows stubs + Linux). */
    const auto fake_exe = tmp.path / "7zlaf-studio";
    {
        std::ofstream exe_ofs(fake_exe, std::ios::binary | std::ios::trunc);
        REQUIRE_TRUE(static_cast<bool>(exe_ofs), "failed to create fake 7zlaf-studio executable");
        exe_ofs << "#!/bin/sh\n";
        exe_ofs.flush();
    }
#ifndef _WIN32
    {
        std::error_code perm_ec;
        std::filesystem::permissions(
            fake_exe,
            std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
                std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
                std::filesystem::perms::others_exec,
            std::filesystem::perm_options::add,
            perm_ec
        );
    }
#endif
    REQUIRE_TRUE(!platform::install_user_xdg_integration(xdg_dir, "/usr/bin/missing-7zlaf-studio"),
                 "install_user_xdg_integration should reject a missing Exec target");
    fresh_cfg.set_string("setup/default_output_dir", path_to_u8(custom_out));
    fresh_cfg.set_string("appearance/theme", "dark");
    fresh_cfg.set_string("conversion/encoder_backend", ZLAF_BACKEND_V6_HIGH);
    fresh_cfg.set_bool("placeholders/cd_auto_load_var", false);
    REQUIRE_TRUE(platform::install_user_xdg_integration(xdg_dir, path_to_u8(fake_exe)),
                 "install_user_xdg_integration failed");
    fresh_cfg.set_bool("setup/xdg_desktop_installed", true);
    fresh_cfg.set_bool("setup/initial_setup_completed", true);
    REQUIRE_TRUE(fresh_cfg.save(), "fresh_cfg.save failed");

    const auto desktop_path = xdg_dir / "applications" / "com.github.TenPandaBNM.ZLAFStudio.desktop";
    REQUIRE_TRUE(std::filesystem::exists(desktop_path), "XDG .desktop file was not created");
    REQUIRE_TRUE(std::filesystem::exists(xdg_dir / "mime" / "packages" / "com.github.TenPandaBNM.ZLAFStudio.xml"),
                 "XDG MIME .xml file was not created");
    {
        std::ifstream df(desktop_path, std::ios::binary);
        REQUIRE_TRUE(static_cast<bool>(df), "failed to read generated .desktop file");
        const std::string body((std::istreambuf_iterator<char>(df)), std::istreambuf_iterator<char>());
        const std::string exe_u8 = path_to_u8(fake_exe);
        REQUIRE_TRUE(body.find("Exec=\"" + exe_u8 + "\" %F") != std::string::npos,
                     "Exec= must quote the verified executable path");
        REQUIRE_TRUE(body.find("Comment=Play, rip and encode lossless .7ZLAF audio\n") != std::string::npos,
                     "Comment must be backend-neutral");
        REQUIRE_TRUE(body.find("native Wayland") == std::string::npos,
                     "Comment must not mention Wayland-only backend");
    }
    REQUIRE_TRUE(!should_show_linux_initial_setup(fresh_cfg, false, true),
                 "completed setup triggered should_show_linux_initial_setup again");
    REQUIRE_TRUE(default_output_folder(&fresh_cfg) == path_to_native_u8(custom_out),
                 "default_output_folder did not return configured custom_rips path");

    /* 2. Upgrade preservation: existing keys suppress first-run dialog silently */
    SettingsStore upgrade_cfg(tmp.path / "upgrade_linux.json", false);
    upgrade_cfg.set_string("appearance/theme", "light");
    REQUIRE_TRUE(!should_show_linux_initial_setup(upgrade_cfg, false, true),
                 "upgrade store erroneously triggered initial setup");
    REQUIRE_TRUE(upgrade_cfg.get_bool("setup/initial_setup_completed") == true,
                 "upgrade store did not stamp setup/initial_setup_completed");
    REQUIRE_TRUE(upgrade_cfg.get_string("appearance/theme") == "light",
                 "upgrade store lost pre-existing appearance/theme");

    /* 3. Windows MSI installer initial defaults seeding & non-overwrite of existing user preferences */
    SettingsStore msi_fresh(tmp.path / "msi_fresh.json", false);
    const std::string msi_out = path_to_u8((tmp.path / "msi_rips").lexically_normal());
    const std::map<std::string, std::string> msi_vals = {
        {"OutputDirectory", msi_out},
        {"DefaultColorTheme", "dark"},
        {"DefaultEncoderMode", ZLAF_BACKEND_V6_POTATO},
        {"DefaultCdAutoLoad", "0"},
        {"DefaultOnlineArt", "0"}
    };
    REQUIRE_TRUE(apply_windows_installer_defaults(msi_fresh, msi_vals),
                 "apply_windows_installer_defaults returned false on fresh store");
    REQUIRE_TRUE(u8_to_path(msi_fresh.get_string("setup/default_output_dir")).lexically_normal() ==
                     u8_to_path(msi_out).lexically_normal(),
                 "MSI OutputDirectory not seeded");
    REQUIRE_TRUE(msi_fresh.get_string("appearance/theme") == "dark", "MSI DefaultColorTheme not seeded");
    REQUIRE_TRUE(msi_fresh.get_string("conversion/encoder_backend") == ZLAF_BACKEND_V6_POTATO,
                 "MSI DefaultEncoderMode not seeded");
    REQUIRE_TRUE(msi_fresh.get_bool("placeholders/cd_auto_load_var", true) == false,
                 "MSI DefaultCdAutoLoad not seeded");
    REQUIRE_TRUE(msi_fresh.get_bool("cd/auto_online_metadata", true) == false,
                 "MSI DefaultOnlineArt not seeded");

    SettingsStore msi_existing(tmp.path / "msi_existing.json", false);
    const std::string user_out = path_to_u8((tmp.path / "user_rips").lexically_normal());
    msi_existing.set_string("setup/default_output_dir", user_out);
    msi_existing.set_string("appearance/theme", "light");
    msi_existing.set_string("conversion/encoder_backend", ZLAF_BACKEND_V6_HIGH);
    msi_existing.set_bool("placeholders/cd_auto_load_var", true);
    msi_existing.set_bool("cd/auto_online_metadata", true);
    REQUIRE_TRUE(!apply_windows_installer_defaults(msi_existing, msi_vals),
                 "apply_windows_installer_defaults overwrote existing user settings");
    REQUIRE_TRUE(msi_existing.get_string("appearance/theme") == "light", "existing user theme overwritten");
    REQUIRE_TRUE(msi_existing.get_string("conversion/encoder_backend") == ZLAF_BACKEND_V6_HIGH,
                 "existing user encoder_backend overwritten");
    REQUIRE_TRUE(msi_existing.get_bool("placeholders/cd_auto_load_var") == true,
                 "existing user cd_auto_load_var overwritten");
    REQUIRE_TRUE(msi_existing.get_bool("cd/auto_online_metadata") == true,
                 "existing user cd/auto_online_metadata overwritten");

    /* 4. reset_preserving_setup_keys keeps setup/* while clearing preferences */
    msi_existing.reset_preserving_setup_keys();
    REQUIRE_TRUE(msi_existing.contains("setup/default_output_dir"), "reset dropped setup/default_output_dir");
    REQUIRE_TRUE(!msi_existing.contains("appearance/theme"), "reset failed to clear appearance/theme");

    /* 5. All four canonical appearance/theme IDs round-trip through SettingsStore */
    for (const char *theme : {"dark", "light", "extra-dark", "extra-light"}) {
        const auto theme_json = tmp.path / (std::string("theme_") + theme + ".json");
        SettingsStore theme_store(theme_json, false);
        theme_store.set_string("appearance/theme", theme);
        REQUIRE_TRUE(theme_store.save(), "theme SettingsStore::save failed");

        SettingsStore theme_reloaded(theme_json, false);
        REQUIRE_TRUE(theme_reloaded.get_string("appearance/theme") == theme,
                     "appearance/theme round-trip mismatch");
    }

    return true;
}

bool test_player_controller() {
    ScopedTempDir tmp;
    MockUiDispatcher disp;
    AudioQueue queue;

    /* Create 2 valid WAV files with Unicode / CJK names */
    const auto wav1 = tmp.path / u8_to_path("01 - テスト曲.wav");
    const auto wav2 = tmp.path / u8_to_path("02 - 한국어 트랙.wav");
    const auto wav_bytes = make_minimal_wav_bytes(44100, 512);
    {
        std::ofstream f1(wav1, std::ios::binary);
        f1.write(reinterpret_cast<const char *>(wav_bytes.data()), static_cast<std::streamsize>(wav_bytes.size()));
        std::ofstream f2(wav2, std::ios::binary);
        f2.write(reinterpret_cast<const char *>(wav_bytes.data()), static_cast<std::streamsize>(wav_bytes.size()));
    }

    REQUIRE_TRUE(queue.add_folder(path_to_u8(tmp.path), false) == 2, "AudioQueue::add_folder failed on CJK WAVs");
    REQUIRE_TRUE(queue.items.size() == 2, "Expected 2 items in AudioQueue");

    PlayerController player(&queue, &disp);
    int change_count = 0;
    std::string last_status;
    player.set_callbacks({
        .on_changed = [&]() { ++change_count; },
        .on_status = [&](const std::string &s) { last_status = s; }
    });

    player.toggle_shuffle();
    REQUIRE_TRUE(player.shuffle_enabled(), "toggle_shuffle did not enable shuffle");
    player.cycle_loop_mode();
    REQUIRE_TRUE(player.loop_mode() == "all", "cycle_loop_mode 1 mismatch");
    player.cycle_loop_mode();
    REQUIRE_TRUE(player.loop_mode() == "one", "cycle_loop_mode 2 mismatch");
    player.set_volume_percent(42);
    REQUIRE_TRUE(player.volume_percent() == 42, "set_volume_percent mismatch");
    REQUIRE_TRUE(change_count >= 4, "PlayerController callbacks did not fire");

    /* Verify AtomicSpectrumSnapshot lock-free double-buffer */
    AtomicSpectrumSnapshot snap;
    SpectrumFrame f_in{};
    f_in.bands = {5, 15, 25, 35, 45, 55, 65, 75, 85, 95, 80, 60, 40, 20, 10};
    f_in.rms_l = 0.25f;
    f_in.rms_r = 0.50f;
    f_in.pts_us = 123456ull;
    snap.publish(f_in);
    const SpectrumFrame f_out = snap.read();
    REQUIRE_TRUE(f_out == f_in && snap.generation() == 1, "AtomicSpectrumSnapshot round-trip mismatch");

    /* Verify MetadataHydrator rank rules & sidecar .7zart collision avoidance */
    MetadataHydrator hyd;
    const uint64_t gen = hyd.begin_session();
    HydratedTrackMeta meta = hyd.hydrate_from_local(path_to_u8(wav1), gen);
    REQUIRE_TRUE(meta.title.value == "01 - テスト曲", "Filename heuristic CJK title mismatch");
    OnlineMetadataCandidate cand;
    cand.source = "MusicBrainz";
    cand.title = "Online Title";
    cand.artist = "Online Artist";
    REQUIRE_TRUE(hyd.merge_online(meta, cand, {}, gen), "merge_online should upgrade FilenameHeuristic");
    REQUIRE_TRUE(meta.title.value == "Online Title", "OnlineLookup did not replace FilenameHeuristic");
    MetadataHydrator::upgrade_field(meta.title, "Custom User Title", MetaProvenance::UserEdited);
    cand.title = "Another Online Title";
    hyd.merge_online(meta, cand, {}, gen);
    REQUIRE_TRUE(meta.title.value == "Custom User Title", "OnlineLookup overwrote UserEdited field");

    const auto bmp_a = make_solid_bmp_24(220, 40, 60);
    const auto bmp_b = make_solid_bmp_24(30, 180, 90);
    const auto bmp_c = make_solid_bmp_24(40, 80, 230);
    std::string sc_err;
    const std::string sc1 = write_sidecar_7zart(path_to_u8(tmp.path), bmp_a, "My Album", &sc_err);
    REQUIRE_TRUE(sc1 == "cover.7zart", "First sidecar should be cover.7zart");
    const std::string sc1_dup = write_sidecar_7zart(path_to_u8(tmp.path), bmp_a, "My Album", &sc_err);
    REQUIRE_TRUE(sc1_dup == "cover.7zart", "Identical SHA sidecar should deduplicate to cover.7zart");
    const std::string sc2 = write_sidecar_7zart(path_to_u8(tmp.path), bmp_b, "My Album", &sc_err);
    REQUIRE_TRUE(sc2 == "My Album_cover.7zart", "Second distinct sidecar should be My Album_cover.7zart");
    const std::string sc3 = write_sidecar_7zart(path_to_u8(tmp.path), bmp_c, "My Album", &sc_err);
    REQUIRE_TRUE(sc3 == "My Album_cover_2.7zart", "Third distinct sidecar should be My Album_cover_2.7zart");

    /* Verify EncoderLogBuffer telemetry formatting */
    EncoderLogBuffer log_buf;
    zlaf_encode_progress_event_t ev{};
    ev.struct_size = sizeof(ev);
    ev.phase = ZLAF_PHASE_STREAM;
    ev.progress_01 = 0.5f;
    std::snprintf(ev.message, sizeof(ev.message), "Encoding block 4");
    ev.pcm_bytes_read = 1048576;
    ev.compressed_bytes_written = 524288;
    ev.compression_ratio = 0.500;
    log_buf.push_event(&ev);
    const auto lines = log_buf.drain_formatted();
    REQUIRE_TRUE(lines.size() == 1 && lines[0].find("[STREAM  50%] Encoding block 4") != std::string::npos,
                 "EncoderLogBuffer formatting mismatch");

    /* Verify AeroBackdropRenderer normal + High-Contrast opaque fallback */
    AeroBackdropRenderer aero;
    AeroBackdropParams params{};
    params.width = 160;
    params.height = 100;
    params.dark = true;
    params.blur_radius = 6;
    params.shaft_strength = 55;
    params.edge_strength = 60;
    const auto &glass_img = aero.render(params, nullptr);
    REQUIRE_TRUE(glass_img.width == 160 && glass_img.height == 100 && glass_img.pixels.size() == 160u * 100u * 4u,
                 "AeroBackdropRenderer dimensions mismatch");
    params.high_contrast = true;
    const auto &hc_img = aero.render(params, nullptr);
    REQUIRE_TRUE(hc_img.pixels[0] == 0 && hc_img.pixels[1] == 0 && hc_img.pixels[2] == 0 && hc_img.pixels[3] == 255,
                 "AeroBackdropRenderer High-Contrast dark fallback should be pure opaque black");

    return true;
}

bool test_job_cancellation() {
    MockUiDispatcher disp;
    AudioQueue queue;
    PlayerController player(&queue, &disp);

    std::string final_status;
    bool success_called = false;
    player.set_callbacks({
        .on_status = [&](const std::string &s) { final_status = s; }
    });

    std::atomic<bool> worker_entered{false};
    player.run_job(
        "LongConvert",
        [&](CancellationToken &cancel, const std::function<void(const std::string &)> &progress, std::string &) {
            worker_entered.store(true);
            progress("Starting long encode...");
            while (!cancel.is_cancelled()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        },
        [&]() { success_called = true; }
    );

    for (int i = 0; i < 200 && !worker_entered.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE_TRUE(worker_entered.load(), "Worker thread did not start");
    REQUIRE_TRUE(player.has_job("LongConvert"), "has_job(LongConvert) false while running");

    player.cancel_job("LongConvert");

    /* Wait for worker completion task to post and drain on MockUiDispatcher */
    for (int i = 0; i < 200; ++i) {
        disp.drain();
        if (!player.has_job("LongConvert")) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE_TRUE(!player.has_job("LongConvert"), "Cancelled job remained active");
    REQUIRE_TRUE(!success_called, "on_success must not run after cancellation");
    REQUIRE_TRUE(final_status.find("Operation cancelled") != std::string::npos,
                 "Cancellation status message was not emitted");

    /* Verify UiLifetimeToken prevents use-after-free when invalidated before dispatcher drains */
    bool late_callback_fired = false;
    {
        UiLifetimeToken scoped_view;
        post_guarded(&disp, scoped_view.weak(), [&]() { late_callback_fired = true; });
        scoped_view.invalidate();
    }
    disp.drain();
    REQUIRE_TRUE(!late_callback_fired, "Invalidated UiLifetimeToken allowed late UI callback to execute");

    return true;
}

bool test_passive_poll_quietness() {
    ScopedTempDir tmp;
    MockUiDispatcher disp;
    AudioQueue queue;
    PlayerController player(&queue, &disp);

    int changed_events = 0;
    player.set_callbacks({
        .on_changed = [&]() { ++changed_events; }
    });

    /* 1. DiscMonitor passive background job must not emit global on_changed churn */
    bool monitor_done = false;
    player.run_job(
        "DiscMonitor",
        [](CancellationToken &, const std::function<void(const std::string &)> &, std::string &) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        },
        [&]() { monitor_done = true; }
    );
    for (int i = 0; i < 100 && !monitor_done; ++i) {
        disp.drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    disp.drain();
    REQUIRE_TRUE(monitor_done, "DiscMonitor job did not complete");
    REQUIRE_TRUE(changed_events == 0, "DiscMonitor emitted unexpected global on_changed events");

    /* 2. AudioDevicePoller must not re-fire on_inventory when device inventory is unchanged */
    SettingsStore store(tmp.path / "poller_settings.json", false);
    AudioDevicePoller poller(&store, &disp);
    int inventory_callbacks = 0;
    poller.set_callbacks(
        [&](const std::vector<AudioEndpointChoice> &) { ++inventory_callbacks; },
        {}
    );

    poller.rescan_async();
    for (int i = 0; i < 200 && inventory_callbacks == 0; ++i) {
        disp.drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE_TRUE(inventory_callbacks == 1, "Initial AudioDevicePoller scan did not report inventory");

    /* Second identical rescan must be suppressed (zero UI combo rebuild churn) */
    poller.rescan_async();
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    disp.drain();
    poller.stop();
    REQUIRE_TRUE(inventory_callbacks == 1, "Unchanged AudioDevicePoller rescan redundantly fired on_inventory");

    return true;
}

bool test_cd_rip_plan() {
    const auto root = std::filesystem::temp_directory_path() / "zlaf_cd_rip_plan_test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    REQUIRE_TRUE(!ec, "Could not create CD rip plan test directory");

    REQUIRE_TRUE(cd_rip_track_filename(1, false, "Hello") == "01 - Hello.wav", "WAV filename");
    REQUIRE_TRUE(cd_rip_track_filename(1, true, "Hello") == "01 - Hello.7ZLAF", ".7ZLAF filename");
    REQUIRE_TRUE(cd_rip_track_filename(3, false, "") == "Track 03.wav", "empty title filename");
    const std::string album = cd_album_subfolder_name("A:B", "disc");
    REQUIRE_TRUE(album.find(':') == std::string::npos, "album folder keeps a colon");

    CdRipJob job;
    job.output_root = path_to_u8(root);
    job.album = "Plan Album";
    job.musicbrainz_disc_id = "disc";
    job.format = CdRipFormat::Both;
    job.device = "TESTDRIVE";
    CdRipSelection track;
    track.track.track_number = 1;
    track.track.start_lba = 0;
    track.track.sectors = 10;
    track.title = "Hello";
    job.selected.push_back(track);
    job.disc_tracks.push_back(track.track);

    CdRipPlan plan;
    std::string err;
    REQUIRE_TRUE(plan_cd_rip_outputs(job, plan, err), "plan both formats");
    REQUIRE_TRUE(plan.tracks.size() == 1, "one planned track");
    REQUIRE_TRUE(!plan.tracks[0].wav_path.empty() && !plan.tracks[0].zlaf_path.empty(), "WAV and .7ZLAF paths");

    CdRipSelection duplicate = track;
    job.selected.push_back(duplicate);
    REQUIRE_TRUE(!plan_cd_rip_outputs(job, plan, err), "duplicate filename must be refused");
    REQUIRE_TRUE(err.find("duplicate") != std::string::npos, "duplicate error text");
    job.selected.pop_back();

    const auto wav = u8_to_path(job.output_root) / u8_to_path(cd_album_subfolder_name(job.album, job.musicbrainz_disc_id)) /
                     u8_to_path("01 - Hello.wav");
    std::filesystem::create_directories(wav.parent_path(), ec);
    {
        std::ofstream existing(wav, std::ios::binary);
        existing << "x";
    }
    REQUIRE_TRUE(!plan_cd_rip_outputs(job, plan, err), "existing output must be refused");
    REQUIRE_TRUE(err.find("already exists") != std::string::npos, "overwrite error text");

    job.album = "Ctdb Album";
    job.use_ctdb = true;
    CdTrackEntry extra = track.track;
    extra.track_number = 2;
    extra.start_lba = 10;
    job.disc_tracks.push_back(extra);
    CancellationToken cancel;
    CdRipOutcome outcome;
    REQUIRE_TRUE(!rip_selected_cd_tracks(job, cancel, {}, outcome, err), "partial CTDB selection must fail closed");
    REQUIRE_TRUE(err.find("CTDB") != std::string::npos, "CTDB error text");

    /* Single-file 7ZLAF\x06 album rip plan checks */
    CdRipJob single_job;
    single_job.output_root = path_to_u8(root);
    single_job.album = "Single Container Album";
    single_job.musicbrainz_disc_id = "disc_v6";
    single_job.format = CdRipFormat::SevenZlaf;
    single_job.single_file_album = true;
    single_job.device = "TESTDRIVE";
    for (int t = 1; t <= 3; ++t) {
        CdRipSelection sel;
        sel.track.track_number = t;
        sel.track.start_lba = (t - 1) * 75;
        sel.track.sectors = 75;
        sel.title = "Movement " + std::to_string(t);
        single_job.selected.push_back(sel);
        single_job.disc_tracks.push_back(sel.track);
    }
    CdRipPlan single_plan;
    REQUIRE_TRUE(plan_cd_rip_outputs(single_job, single_plan, err), "plan single_file_album SevenZlaf failed");
    REQUIRE_TRUE(!single_plan.album_zlaf_path.empty(), "album_zlaf_path must be set for single_file_album");
    REQUIRE_TRUE(ascii_iends_with(single_plan.album_zlaf_path, "Single Container Album.7zlaf"),
                 "album_zlaf_path should end with <Album>.7zlaf");
    REQUIRE_TRUE(single_plan.tracks.size() == 3, "single_plan should keep 3 planned track entries");
    for (const auto &pt : single_plan.tracks) {
        REQUIRE_TRUE(pt.wav_path.empty() && pt.zlaf_path.empty(),
                     "SevenZlaf single_file_album should not plan per-track .wav/.7ZLAF files");
    }

    /* Both + single_file_album plans per-track WAVs alongside single <Album>.7zlaf */
    single_job.format = CdRipFormat::Both;
    REQUIRE_TRUE(plan_cd_rip_outputs(single_job, single_plan, err), "plan single_file_album Both failed");
    REQUIRE_TRUE(!single_plan.album_zlaf_path.empty(), "Both single_file_album must plan album_zlaf_path");
    for (const auto &pt : single_plan.tracks) {
        REQUIRE_TRUE(!pt.wav_path.empty() && pt.zlaf_path.empty(),
                     "Both single_file_album should plan per-track WAVs and single album_zlaf_path");
    }

    /* Existing <Album>.7zlaf on disk must be refused without overwriting */
    const auto existing_v6 = u8_to_path(single_plan.album_zlaf_path);
    std::filesystem::create_directories(existing_v6.parent_path(), ec);
    {
        std::ofstream ef(existing_v6, std::ios::binary);
        ef << "7ZLAF\x06";
    }
    REQUIRE_TRUE(!plan_cd_rip_outputs(single_job, single_plan, err),
                 "existing single-file <Album>.7zlaf must be refused");
    REQUIRE_TRUE(err.find("already exists") != std::string::npos, "single-file overwrite refusal error text");

    std::filesystem::remove_all(root, ec);
    return true;
}

RgbaImageBuffer make_test_rgba(
    uint32_t w,
    uint32_t h,
    uint8_t r,
    uint8_t g,
    uint8_t b,
    uint8_t a = 255u,
    uint32_t extra_stride = 0u
) {
    RgbaImageBuffer img;
    img.width = w;
    img.height = h;
    img.stride = w * 4u + extra_stride;
    img.cache_id = 42u;
    img.pixels.assign(static_cast<size_t>(img.stride) * static_cast<size_t>(h), 0xFEu);
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t *row = img.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(img.stride);
        for (uint32_t x = 0; x < w; ++x) {
            row[x * 4u + 0] = r;
            row[x * 4u + 1] = g;
            row[x * 4u + 2] = b;
            row[x * 4u + 3] = a;
        }
    }
    return img;
}

bool all_alpha_255(const RgbaImageBuffer &img) {
    if (img.empty() || img.stride != img.width * 4u) return false;
    if (img.pixels.size() != static_cast<size_t>(img.stride) * static_cast<size_t>(img.height)) return false;
    for (size_t i = 3; i < img.pixels.size(); i += 4) {
        if (img.pixels[i] != 255u) return false;
    }
    return true;
}

bool test_soft_blur_backdrop() {
    /* 1. Invalid / undersized buffer guards */
    RgbaImageBuffer empty_in;
    REQUIRE_TRUE(soft_blur_backdrop(empty_in, 8).empty(), "empty input should return empty buffer");
    RgbaImageBuffer bad_stride = make_test_rgba(16, 16, 100, 110, 120);
    bad_stride.stride = 16 * 4u - 4u;
    REQUIRE_TRUE(soft_blur_backdrop(bad_stride, 8).empty(), "undersized stride should fail closed");
    RgbaImageBuffer short_buf = make_test_rgba(16, 16, 100, 110, 120);
    short_buf.pixels.pop_back();
    REQUIRE_TRUE(soft_blur_backdrop(short_buf, 8).empty(), "truncated pixel buffer should fail closed");

    /* 2. Target dimensions: 1000x1000 -> 512x512, 1280x720 -> 512x288, 64x64 -> 64x64, 800x600 -> 512x384 */
    const auto d_sq = soft_blur_backdrop(make_test_rgba(1000, 1000, 80, 120, 200), 8);
    REQUIRE_TRUE(d_sq.width == 512 && d_sq.height == 512 && all_alpha_255(d_sq),
                 "1000x1000 -> 512x512 dimension or alpha mismatch");

    const auto d_16_9 = soft_blur_backdrop(make_test_rgba(1280, 720, 80, 120, 200), 8);
    REQUIRE_TRUE(d_16_9.width == 512 && d_16_9.height == 288 && all_alpha_255(d_16_9),
                 "1280x720 -> 512x288 dimension or alpha mismatch");

    const auto d_small = soft_blur_backdrop(make_test_rgba(64, 64, 80, 120, 200), 8);
    REQUIRE_TRUE(d_small.width == 64 && d_small.height == 64 && all_alpha_255(d_small),
                 "64x64 -> 64x64 dimension or alpha mismatch");

    const auto d_4_3 = soft_blur_backdrop(make_test_rgba(800, 600, 80, 120, 200), 8);
    REQUIRE_TRUE(d_4_3.width == 512 && d_4_3.height == 384 && all_alpha_255(d_4_3),
                 "800x600 -> 512x384 dimension or alpha mismatch");

    /* 3. Padded stride input (stride = width * 4 + 16 with 0xFE poison in padding bytes) */
    RgbaImageBuffer padded = make_test_rgba(180, 120, 32, 64, 96, 255u, 16u);
    /* Also trim trailing padding from the final row to verify tight min_bytes stride math */
    padded.pixels.resize(static_cast<size_t>(padded.height - 1u) * padded.stride + padded.width * 4u);
    const auto out_padded = soft_blur_backdrop(padded, 8);
    REQUIRE_TRUE(out_padded.width == 180 && out_padded.height == 120 && all_alpha_255(out_padded),
                 "padded stride dimensions/alpha mismatch");
    for (size_t i = 0; i < out_padded.pixels.size(); i += 4) {
        REQUIRE_TRUE(out_padded.pixels[i + 0] == 32 &&
                     out_padded.pixels[i + 1] == 64 &&
                     out_padded.pixels[i + 2] == 96,
                     "padded stride leaked row-padding poison bytes into output");
    }

    /* 4. Zero-alpha fallback -> opaque (18, 28, 38, 255) */
    const auto transparent = make_test_rgba(96, 72, 250, 10, 240, 0u, 16u);
    const auto out_zero_a = soft_blur_backdrop(transparent, 12);
    REQUIRE_TRUE(out_zero_a.width == 96 && out_zero_a.height == 72 && all_alpha_255(out_zero_a),
                 "zero-alpha fallback dimensions/alpha mismatch");
    for (size_t i = 0; i < out_zero_a.pixels.size(); i += 4) {
        REQUIRE_TRUE(out_zero_a.pixels[i + 0] == 18 &&
                     out_zero_a.pixels[i + 1] == 28 &&
                     out_zero_a.pixels[i + 2] == 38,
                     "zero-alpha fallback did not produce (18, 28, 38)");
    }

    /* 5. Alpha-weighted transparent pixel fill prevents dark halo around opaque sleeve */
    RgbaImageBuffer sleeve = make_test_rgba(128, 128, 0, 0, 0, 0u);
    for (uint32_t y = 32; y < 96; ++y) {
        uint8_t *row = sleeve.pixels.data() + static_cast<size_t>(y) * sleeve.stride;
        for (uint32_t x = 32; x < 96; ++x) {
            row[x * 4u + 0] = 220;
            row[x * 4u + 1] = 140;
            row[x * 4u + 2] = 60;
            row[x * 4u + 3] = 255;
        }
    }
    const auto out_sleeve = soft_blur_backdrop(sleeve, 8);
    REQUIRE_TRUE(all_alpha_255(out_sleeve), "sleeve backdrop alpha invariant failed");
    REQUIRE_TRUE(out_sleeve.pixels[0] == 220 && out_sleeve.pixels[1] == 140 && out_sleeve.pixels[2] == 60,
                 "transparent border was not filled with alpha-weighted mean RGB");

    /* 6. blur_px == 0 fast path vs blur_px == 8 and blur_px == 24 smooth interior gradient */
    RgbaImageBuffer split = make_test_rgba(512, 128, 20, 30, 40, 255u);
    for (uint32_t y = 0; y < 128; ++y) {
        uint8_t *row = split.pixels.data() + static_cast<size_t>(y) * split.stride;
        for (uint32_t x = 256; x < 512; ++x) {
            row[x * 4u + 0] = 240;
            row[x * 4u + 1] = 190;
            row[x * 4u + 2] = 100;
        }
    }
    const auto b0 = soft_blur_backdrop(split, 0);
    const auto b8 = soft_blur_backdrop(split, 8);
    const auto b24 = soft_blur_backdrop(split, 24);
    REQUIRE_TRUE(all_alpha_255(b0) && all_alpha_255(b8) && all_alpha_255(b24),
                 "blur_px 0/8/24 alpha invariant failed");
    auto red_at = [](const RgbaImageBuffer &img, uint32_t x) -> int {
        return img.pixels[(static_cast<size_t>(64) * img.width + x) * 4u];
    };
    /* At blur_px == 0, the step edge at x=255 -> x=256 remains crisp */
    REQUIRE_TRUE(red_at(b0, 255) == 20 && red_at(b0, 256) == 240,
                 "blur_px == 0 fast path should preserve unblurred step edge");
    /* At blur_px == 8 and 24, interior transition across x=220..292 is monotonic and smooth */
    for (uint32_t x = 220; x < 292; ++x) {
        REQUIRE_TRUE(red_at(b8, x) <= red_at(b8, x + 1), "blur_px == 8 interior gradient not monotonic");
        REQUIRE_TRUE(red_at(b24, x) <= red_at(b24, x + 1), "blur_px == 24 interior gradient not monotonic");
    }
    REQUIRE_TRUE(red_at(b8, 254) > 40 && red_at(b8, 257) < 220,
                 "blur_px == 8 did not smooth across centre boundary");
    /* blur_px == 24 spreads further from x=256 than blur_px == 8 */
    REQUIRE_TRUE(red_at(b24, 244) > red_at(b8, 244) && red_at(b24, 268) < red_at(b8, 268),
                 "blur_px == 24 should produce a wider soft-focus spread than blur_px == 8");

    return true;
}

std::vector<uint8_t> make_sine_wav_bytes(uint32_t sr, uint32_t frames, double freq_hz, double amp) {
    const uint16_t ch = 2;
    const uint16_t sw = 2;
    const uint32_t data_bytes = frames * ch * sw;
    const uint32_t riff_size = 36u + data_bytes;
    std::vector<uint8_t> out(44u + data_bytes, 0);
    std::memcpy(out.data() + 0, "RIFF", 4);
    auto put32 = [&](size_t off, uint32_t v) {
        out[off + 0] = static_cast<uint8_t>(v & 0xFFu);
        out[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        out[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        out[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    };
    auto put16 = [&](size_t off, uint16_t v) {
        out[off + 0] = static_cast<uint8_t>(v & 0xFFu);
        out[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    };
    put32(4, riff_size);
    std::memcpy(out.data() + 8, "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);
    put16(22, ch);
    put32(24, sr);
    put32(28, sr * ch * sw);
    put16(32, ch * sw);
    put16(34, sw * 8);
    std::memcpy(out.data() + 36, "data", 4);
    put32(40, data_bytes);

    constexpr double kTwoPi = 6.28318530717958647692;
    for (uint32_t i = 0; i < frames; ++i) {
        const double s = std::sin(kTwoPi * freq_hz * static_cast<double>(i) / static_cast<double>(sr)) * amp;
        const int16_t q = static_cast<int16_t>(std::clamp(std::lround(s * 32767.0), -32768L, 32767L));
        const uint16_t u = static_cast<uint16_t>(q);
        const size_t base = 44u + static_cast<size_t>(i) * 4u;
        out[base + 0] = static_cast<uint8_t>(u & 0xFFu);
        out[base + 1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        out[base + 2] = static_cast<uint8_t>(u & 0xFFu);
        out[base + 3] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    }
    return out;
}

std::vector<uint8_t> make_tiny_png_1x1(uint8_t tag_byte = 0x90u) {
    /* Valid 1x1 8-bit RGB PNG (distinct bytes when tag_byte differs for cover swap verification) */
    std::vector<uint8_t> png = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
        0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xDE,
        0x00, 0x00, 0x00, 0x0C, 0x49, 0x44, 0x41, 0x54,
        0x08, 0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00, 0x00,
        0x03, 0x01, 0x01, 0x00, 0x18, 0xDD, 0x8D, 0xB0,
        0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44,
        0xAE, 0x42, 0x60, 0x82
    };
    if (tag_byte != 0x90u) {
        /* Append an inert ancillary tEXt comment before IEND or vary payload safely via BMP if needed */
        return make_solid_bmp_24(tag_byte, 120, 200);
    }
    return png;
}

bool create_test_v6_album_fixture(
    const std::filesystem::path &out_album_path,
    std::string_view album_title,
    std::string_view album_artist
) {
    const auto stage_dir = out_album_path.parent_path() / "_pack_stage";
    std::error_code ec;
    std::filesystem::create_directories(stage_dir, ec);

    const std::array<uint32_t, 3> frame_counts = {4410u, 8820u, 6615u}; /* 0.10 s, 0.20 s, 0.15 s @ 44.1 kHz */
    const std::array<double, 3> amps = {0.25, 0.60, 0.40};
    const std::array<const char *, 3> titles = {"Intro #1", "Suite Part #2", "Finale"};

    std::vector<std::string> wav_paths_u8;
    std::vector<const char *> wav_ptrs;
    std::vector<zlaf_album_track_info_t> overrides(3);

    for (size_t i = 0; i < 3; ++i) {
        const auto wp = stage_dir / ("trk_" + std::to_string(i + 1) + ".wav");
        const auto wbytes = make_sine_wav_bytes(44100, frame_counts[i], 440.0 + i * 110.0, amps[i]);
        std::ofstream wf(wp, std::ios::binary | std::ios::trunc);
        if (!wf) return false;
        wf.write(reinterpret_cast<const char *>(wbytes.data()), static_cast<std::streamsize>(wbytes.size()));
        wf.close();
        wav_paths_u8.push_back(path_to_u8(wp));

        std::memset(&overrides[i], 0, sizeof(zlaf_album_track_info_t));
        overrides[i].index = static_cast<uint32_t>(i + 1);
        std::snprintf(overrides[i].title, sizeof(overrides[i].title), "%s", titles[i]);
        std::snprintf(overrides[i].artist, sizeof(overrides[i].artist), "%s", std::string(album_artist).c_str());
    }
    for (const auto &s : wav_paths_u8) wav_ptrs.push_back(s.c_str());

    zlaf_album_metadata_t am{};
    std::snprintf(am.album, sizeof(am.album), "%s", std::string(album_title).c_str());
    std::snprintf(am.album_artist, sizeof(am.album_artist), "%s", std::string(album_artist).c_str());
    std::snprintf(am.release_date, sizeof(am.release_date), "2026-12-22");
    std::snprintf(am.genre, sizeof(am.genre), "Progressive");
    am.has_disc_number = 1;
    am.disc_number = 1;

    zlaf_album_pack_options_t popts{};
    popts.chunk_frames = 4096;
    popts.worker_threads = 2;
    popts.compression_level = 6;
    popts.use_lms = 1;
    popts.use_xz = 1;
    popts.compute_replaygain = 1;
    popts.overwrite = 1;
    popts.force_comp_flags = -1;
    popts.force_submode = -1;

    char err[512]{};
    const std::string out_u8 = path_to_u8(out_album_path);
    int rc = zlaf_album_pack_files(
        wav_ptrs.data(),
        wav_ptrs.size(),
        out_u8.c_str(),
        &am,
        overrides.data(),
        &popts,
        err,
        sizeof(err)
    );
    std::filesystem::remove_all(stage_dir, ec);
    if (rc != ZLAF_OK) {
        std::fprintf(stderr, "zlaf_album_pack_files failed: %s\n", err);
        return false;
    }

    /* Attach deduplicated cover art blob "cover" referenced by all 3 tracks */
    const auto png = make_tiny_png_1x1();
    zlaf_album_edit_options_t e1{};
    e1.track_index = -1;
    e1.new_art_id = "cover";
    e1.new_art_role = "front_cover";
    e1.new_art_bytes = png.data();
    e1.new_art_len = png.size();
    if (zlaf_album_edit_inplace(out_u8.c_str(), &e1, err, sizeof(err)) != ZLAF_OK) {
        return false;
    }
    for (int ti = 1; ti <= 3; ++ti) {
        zlaf_album_track_info_t tov{};
        tov.index = static_cast<uint32_t>(ti);
        std::snprintf(tov.title, sizeof(tov.title), "%s", titles[static_cast<size_t>(ti - 1)]);
        std::snprintf(tov.artist, sizeof(tov.artist), "%s", std::string(album_artist).c_str());
        std::snprintf(tov.art_id, sizeof(tov.art_id), "cover");
        zlaf_album_edit_options_t et{};
        et.track_index = ti;
        et.apply_track_meta = 1;
        et.track_meta_override = &tov;
        if (zlaf_album_edit_inplace(out_u8.c_str(), &et, err, sizeof(err)) != ZLAF_OK) {
            return false;
        }
    }
    return true;
}

bool test_v6_virtual_queue_and_markers() {
    ScopedTempDir tmp;

    /* 1. Safe trailing #track=<positive_int> URI parser with '#' in directory & filename */
    const auto p1 = parse_track_uri("C:/Music/#1 Albums/No. #1 Hit.7zlaf#track=3");
    REQUIRE_TRUE(p1.file_path == "C:/Music/#1 Albums/No. #1 Hit.7zlaf" &&
                 p1.track_number.has_value() && *p1.track_number == 3u,
                 "parse_track_uri failed on 'No. #1 Hit.7zlaf#track=3'");

    const auto p2 = parse_track_uri("C:/Music/No. #1 Hit.7zlaf");
    REQUIRE_TRUE(p2.file_path == "C:/Music/No. #1 Hit.7zlaf" && !p2.track_number.has_value(),
                 "parse_track_uri misparsed filename '#' without #track= suffix");

    const auto p3 = parse_track_uri("C:/Music/Song #track=0.7zlaf");
    REQUIRE_TRUE(p3.file_path == "C:/Music/Song #track=0.7zlaf" && !p3.track_number.has_value(),
                 "parse_track_uri must reject non-positive #track=0");

    const auto p4 = parse_track_uri("C:/Music/Song #track=remix.7zlaf");
    REQUIRE_TRUE(p4.file_path == "C:/Music/Song #track=remix.7zlaf" && !p4.track_number.has_value(),
                 "parse_track_uri must reject non-integer #track=remix");

    /* 2. Build real 3-track 7ZLAF\x06 album container with '#' in filename */
    const auto album_file = tmp.path / u8_to_path("No. #1 Hit.7zlaf");
    REQUIRE_TRUE(create_test_v6_album_fixture(album_file, "Greatest #1 Hits", "7ZLAF Ensemble"),
                 "Failed creating 3-track 7ZLAF\\x06 fixture");

    /* 3. Virtual queue expansion in AudioQueue::add_files */
    AudioQueue queue;
    const int added = queue.add_files({path_to_u8(album_file)});
    REQUIRE_TRUE(added == 3 && queue.items.size() == 3,
                 "Multi-track 7ZLAF\\x06 did not expand into 3 virtual QueueItems");

    const auto shared_handle = queue.items[0].album_container;
    REQUIRE_TRUE(shared_handle != nullptr, "Virtual QueueItem missing shared ContainerHandle");
    REQUIRE_TRUE(queue.items[1].album_container.get() == shared_handle.get() &&
                 queue.items[2].album_container.get() == shared_handle.get(),
                 "All virtual tracks from same container must share one immutable ContainerHandle");

    REQUIRE_TRUE(queue.items[0].is_album_track && queue.items[0].track_number == 1 &&
                 queue.items[0].title == "Intro #1" &&
                 queue.items[0].start_sample == 0 && queue.items[0].end_sample == 4410,
                 "Virtual track 1 fields mismatch");
    REQUIRE_TRUE(queue.items[1].is_album_track && queue.items[1].track_number == 2 &&
                 queue.items[1].title == "Suite Part #2" &&
                 queue.items[1].start_sample == 4410 && queue.items[1].end_sample == 13230,
                 "Virtual track 2 fields mismatch");
    REQUIRE_TRUE(queue.items[2].is_album_track && queue.items[2].track_number == 3 &&
                 queue.items[2].title == "Finale" &&
                 queue.items[2].start_sample == 13230 && queue.items[2].end_sample == 19845,
                 "Virtual track 3 fields mismatch");
    REQUIRE_TRUE(ascii_iends_with(queue.items[2].playlist_uri(), "No. #1 Hit.7zlaf#track=3"),
                 "playlist_uri() did not produce path#track=3");

    /* Verify lazy deduplicated cover-art cache on ContainerHandle */
    REQUIRE_TRUE(shared_handle->cached_artwork_count() == 0, "Artwork should be loaded lazily");
    const auto &art0 = shared_handle->get_artwork_bytes("cover");
    const auto &art1 = shared_handle->get_artwork_bytes("cover");
    REQUIRE_TRUE(!art0.empty() && &art0 == &art1 && shared_handle->cached_artwork_count() == 1,
                 "ContainerHandle cover-art cache should extract once and return shared reference");

    /* Verify ContainerHandle::chunks populated and exact per-track chunk byte accounting */
    REQUIRE_TRUE(!shared_handle->chunks.empty(),
                 "ContainerHandle::chunks must be populated by zlaf_album_get_chunks_file");
    const uint64_t total_container_audio =
        (shared_handle->probe.chunk_table_offset > shared_handle->probe.audio_section_offset)
            ? (shared_handle->probe.chunk_table_offset - shared_handle->probe.audio_section_offset)
            : 0;
    uint64_t sum_track_audio = 0;
    for (uint32_t ti = 0; ti < static_cast<uint32_t>(shared_handle->tracks.size()); ++ti) {
        const TrackMetadataInfo tm = build_container_track_metadata(*shared_handle, ti, false);
        sum_track_audio += tm.compressed_audio_bytes;
        const std::string codec_line = format_track_codec_line(tm, true);
        const std::string metrics_line = format_track_size_metrics(tm);
        REQUIRE_TRUE(codec_line.find("7ZLAF v6") != std::string::npos &&
                         codec_line.find("ZCK v6") != std::string::npos &&
                         codec_line.find("Album ") != std::string::npos &&
                         codec_line.find("Album Container") == std::string::npos,
                     "format_track_codec_line missing v6 chunk provenance tokens");
        REQUIRE_TRUE(metrics_line.find("Audio:") != std::string::npos &&
                         metrics_line.find("\xE2\x86\x92") != std::string::npos &&
                         metrics_line.find("Art [") != std::string::npos &&
                         metrics_line.find("kbps") != std::string::npos,
                     "format_track_size_metrics missing required audio/art/kbps readout tokens");
    }
    REQUIRE_TRUE(sum_track_audio == total_container_audio,
                 "Sum of per-track compressed_audio_bytes across v6 album must equal total_container_audio");

    /* Verify inspect_audio_tags_and_art resolves #track=N virtual track tags & cover art */
    const TrackMetadataInfo inspected_t2 = inspect_audio_tags_and_art(queue.items[1].playlist_uri());
    REQUIRE_TRUE(inspected_t2.container_version == "v6" &&
                 inspected_t2.tag_value("title") == "Suite Part #2" &&
                 inspected_t2.tag_value("album") == "Greatest #1 Hits" &&
                 inspected_t2.sample_rate == 44100 &&
                 !inspected_t2.art_bytes.empty(),
                 "inspect_audio_tags_and_art failed on 7ZLAF\\x06 #track=2 URI");

    /* 4. AlbumMarker builder & O(log N) resolve_album_bar_click */
    const auto markers = build_album_markers(shared_handle);
    REQUIRE_TRUE(markers.size() == 3, "Expected 3 AlbumMarkers");
    REQUIRE_TRUE(std::fabs(markers[0].start_norm - 0.0) < 1e-6 &&
                 std::fabs(markers[0].end_norm - (4410.0 / 19845.0)) < 1e-6 &&
                 std::fabs(markers[2].end_norm - 1.0) < 1e-6,
                 "AlbumMarker normalized boundaries mismatch");

    const auto click_start = resolve_album_bar_click(shared_handle, 0.0);
    REQUIRE_TRUE(click_start.has_value() && click_start->track_vec_index == 0 &&
                 click_start->track_number == 1 && click_start->target_container_sample == 0,
                 "resolve_album_bar_click(0.0) mismatch");

    const auto click_mid = resolve_album_bar_click(shared_handle, 0.50); /* sample ~9922 -> Track 2 [4410, 13230) */
    REQUIRE_TRUE(click_mid.has_value() && click_mid->track_vec_index == 1 &&
                 click_mid->track_number == 2 &&
                 click_mid->target_container_sample >= 4410 && click_mid->target_container_sample < 13230 &&
                 click_mid->track_relative_sample == click_mid->target_container_sample - 4410,
                 "resolve_album_bar_click(0.50) did not binary-search into Track 2");

    const auto click_end = resolve_album_bar_click(shared_handle, 1.0);
    REQUIRE_TRUE(click_end.has_value() && click_end->track_vec_index == 2 &&
                 click_end->track_number == 3 && click_end->target_container_sample == 19844,
                 "resolve_album_bar_click(1.0) did not clamp into final sample of Track 3");

    /* 5. classify_transition & reorder_row */
    REQUIRE_TRUE(classify_transition(queue.items[0], queue.items[1]) == TrackTransitionKind::ContiguousSameContainer,
                 "Track 1 -> Track 2 must classify as ContiguousSameContainer");
    REQUIRE_TRUE(classify_transition(queue.items[0], queue.items[2]) == TrackTransitionKind::SeekSameContainer,
                 "Track 1 -> Track 3 must classify as SeekSameContainer");

    const auto standalone_wav = tmp.path / "standalone.wav";
    {
        const auto wb = make_minimal_wav_bytes(44100, 512);
        std::ofstream wf(standalone_wav, std::ios::binary);
        wf.write(reinterpret_cast<const char *>(wb.data()), static_cast<std::streamsize>(wb.size()));
    }
    REQUIRE_TRUE(queue.add_files({path_to_u8(standalone_wav)}) == 1 && queue.items.size() == 4,
                 "Failed adding standalone WAV after virtual album tracks");
    REQUIRE_TRUE(classify_transition(queue.items[2], queue.items[3]) == TrackTransitionKind::SwitchContainer,
                 "Album Track 3 -> standalone WAV must classify as SwitchContainer");

    REQUIRE_TRUE(queue.reorder_row(3, 1), "reorder_row(3, 1) failed");
    REQUIRE_TRUE(!queue.items[1].is_album_track && queue.items[2].track_number == 2,
                 "reorder_row did not rotate standalone WAV into row 1");

    return true;
}

bool test_playlists_recovery_and_batch_relink() {
    ScopedTempDir tmp;
    const auto media_dir = tmp.path / "media";
    const auto pl_dir = tmp.path / "playlists";
    std::filesystem::create_directories(media_dir);
    std::filesystem::create_directories(pl_dir);

    const auto album_path = media_dir / u8_to_path("No. #1 Hit.7zlaf");
    REQUIRE_TRUE(create_test_v6_album_fixture(album_path, "Relinkable Album", "Studio Artist"),
                 "Failed creating playlist v6 album fixture");

    const auto wav_path = media_dir / "bonus.wav";
    {
        const auto wb = make_minimal_wav_bytes(44100, 512);
        std::ofstream wf(wav_path, std::ios::binary);
        wf.write(reinterpret_cast<const char *>(wb.data()), static_cast<std::streamsize>(wb.size()));
    }

    AudioQueue src_q;
    REQUIRE_TRUE(src_q.add_files({
                     path_to_u8(album_path) + "#track=1",
                     path_to_u8(wav_path),
                     path_to_u8(album_path) + "#track=2",
                     path_to_u8(album_path) + "#track=3"
                 }) == 4,
                 "Mixed-mode queue build failed");

    const auto zlafpl_path = pl_dir / "mix.zlafpl";
    const auto m3u8_path = pl_dir / "mix.m3u8";
    std::string err;
    REQUIRE_TRUE(src_q.save_playlist(path_to_u8(zlafpl_path), "Mixed Session", &err),
                 "save_playlist(.zlafpl) failed");
    REQUIRE_TRUE(src_q.save_playlist(path_to_u8(m3u8_path), {}, &err),
                 "save_playlist(.m3u8) failed");

    /* Tier 1 (relative_uri) normal round-trip for both .zlafpl and .m3u8 */
    AudioQueue loaded_json;
    REQUIRE_TRUE(loaded_json.load_playlist(path_to_u8(zlafpl_path), {}, false, &err) && loaded_json.items.size() == 4,
                 "load_playlist(.zlafpl) round-trip failed");
    REQUIRE_TRUE(!loaded_json.items[0].unresolved && loaded_json.items[0].track_number == 1 &&
                 !loaded_json.items[1].is_album_track &&
                 loaded_json.items[2].album_container.get() == loaded_json.items[0].album_container.get() &&
                 loaded_json.items[3].album_container.get() == loaded_json.items[0].album_container.get(),
                 "Per-load ContainerHandle cache did not deduplicate handle across .zlafpl rows");

    AudioQueue loaded_m3u8;
    REQUIRE_TRUE(loaded_m3u8.load_playlist(path_to_u8(m3u8_path), {}, false, &err) && loaded_m3u8.items.size() == 4,
                 "load_playlist(.m3u8) round-trip failed");
    REQUIRE_TRUE(!loaded_m3u8.items[3].unresolved && loaded_m3u8.items[3].track_number == 3 &&
                 loaded_m3u8.items[3].title == "Finale",
                 ".m3u8 #EXTZLAF + #track=3 round-trip mismatch");

    /* Tier 2 (absolute_uri) recovery: move the playlist file to a different directory so relative_uri fails */
    const auto moved_pl_dir = tmp.path / "elsewhere" / "nested";
    std::filesystem::create_directories(moved_pl_dir);
    const auto moved_zlafpl = moved_pl_dir / "mix_moved.zlafpl";
    std::filesystem::copy_file(zlafpl_path, moved_zlafpl);
    AudioQueue tier2_q;
    REQUIRE_TRUE(tier2_q.load_playlist(path_to_u8(moved_zlafpl), {}, false, &err) && tier2_q.items.size() == 4,
                 "Tier 2 absolute_uri playlist load failed");
    for (const auto &it : tier2_q.items) {
        REQUIRE_TRUE(!it.unresolved, "Tier 2 absolute_uri should resolve all rows when media is unmoved");
    }

    /* Tier 3 (lazy search_roots filename + album match): relocate album container to an archive folder */
    const auto archive_root = tmp.path / "archive_drive" / "rock";
    std::filesystem::create_directories(archive_root);
    const auto relocated_album = archive_root / u8_to_path("No. #1 Hit.7zlaf");
    std::filesystem::rename(album_path, relocated_album);

    /* Without search_roots, the 3 virtual album tracks load as FileMissing while bonus.wav stays resolved */
    AudioQueue missing_q;
    REQUIRE_TRUE(missing_q.load_playlist(path_to_u8(moved_zlafpl), {}, false, &err) && missing_q.items.size() == 4,
                 "Playlist load with missing container failed");
    REQUIRE_TRUE(missing_q.items[0].unresolved && missing_q.items[0].unresolved_reason == UnresolvedReason::FileMissing &&
                 !missing_q.items[1].unresolved &&
                 missing_q.items[2].unresolved && missing_q.items[2].unresolved_reason == UnresolvedReason::FileMissing &&
                 missing_q.items[3].unresolved && missing_q.items[3].unresolved_reason == UnresolvedReason::FileMissing,
                 "Unresolved FileMissing flags mismatch when search_roots omitted");

    /* Batch album relinking: relinking row 0 restores rows 0, 2, AND 3 in ONE single pass! */
    const int restored = missing_q.relink_unresolved_container(0, path_to_u8(relocated_album), &err);
    REQUIRE_TRUE(restored == 3, "relink_unresolved_container did not batch-restore all 3 virtual tracks in one pass");
    REQUIRE_TRUE(!missing_q.items[0].unresolved && !missing_q.items[2].unresolved && !missing_q.items[3].unresolved &&
                 missing_q.items[0].album_container != nullptr &&
                 missing_q.items[0].album_container.get() == missing_q.items[2].album_container.get() &&
                 missing_q.items[2].album_container.get() == missing_q.items[3].album_container.get() &&
                 missing_q.items[2].title == "Suite Part #2",
                 "Batch-relinked virtual tracks did not share restored ContainerHandle and metadata");

    /* With search_roots provided, Tier 3 lazy search_roots recovers the moved album automatically! */
    AudioQueue tier3_q;
    REQUIRE_TRUE(tier3_q.load_playlist(path_to_u8(moved_zlafpl), {path_to_u8(tmp.path / "archive_drive")}, false, &err),
                 "Tier 3 search_roots load_playlist failed");
    for (const auto &it : tier3_q.items) {
        REQUIRE_TRUE(!it.unresolved, "Tier 3 search_roots failed to recover relocated album tracks");
    }

    /* CorruptFile & TrackMissing classification checks */
    const auto corrupt_7z = media_dir / "corrupt.7zlaf";
    {
        std::ofstream cf(corrupt_7z, std::ios::binary);
        cf << "7ZLAF\x06TRUNCATED_GARBAGE";
    }
    const auto edge_m3u8 = pl_dir / "edge.m3u8";
    {
        std::ofstream ef(edge_m3u8, std::ios::binary);
        ef << "#EXTM3U\n"
           << path_to_u8(corrupt_7z) << "#track=1\n"
           << path_to_u8(relocated_album) << "#track=99\n";
    }
    AudioQueue edge_q;
    REQUIRE_TRUE(edge_q.load_playlist(path_to_u8(edge_m3u8), {}, false, &err) && edge_q.items.size() == 2,
                 "Edge-case M3U8 load failed");
    REQUIRE_TRUE(edge_q.items[0].unresolved && edge_q.items[0].unresolved_reason == UnresolvedReason::CorruptFile,
                 "Corrupt 7ZLAF v6 should mark UnresolvedReason::CorruptFile");
    REQUIRE_TRUE(edge_q.items[1].unresolved && edge_q.items[1].unresolved_reason == UnresolvedReason::TrackMissing,
                 "Out-of-range #track=99 should mark UnresolvedReason::TrackMissing");

    return true;
}

bool test_hot_swap_container_handle() {
    ScopedTempDir tmp;
    const auto album_path = tmp.path / "LiveEdit.7zlaf";
    REQUIRE_TRUE(create_test_v6_album_fixture(album_path, "Original Album", "Original Artist"),
                 "Failed creating hot-swap v6 fixture");

    AudioQueue queue;
    REQUIRE_TRUE(queue.add_files({path_to_u8(album_path)}) == 3, "Queue expansion failed");
    const auto old_handle = queue.items[1].album_container;
    REQUIRE_TRUE(queue.items[1].title == "Suite Part #2", "Initial track 2 title mismatch");

    /* Edit Track 2 title and album metadata in-place via zlaf_album_edit_inplace */
    zlaf_album_metadata_t new_am = old_handle->album_meta;
    std::snprintf(new_am.album, sizeof(new_am.album), "Remastered Album 2026");
    zlaf_album_track_info_t new_t2 = old_handle->tracks[1];
    std::snprintf(new_t2.title, sizeof(new_t2.title), "Suite Part #2 (Director's Cut)");

    const auto new_cover = make_solid_bmp_24(15, 220, 140);
    zlaf_album_edit_options_t eopts{};
    eopts.album_meta_override = &new_am;
    eopts.apply_album_meta = 1;
    eopts.track_index = 2;
    eopts.track_meta_override = &new_t2;
    eopts.apply_track_meta = 1;
    eopts.new_art_id = "cover";
    eopts.new_art_bytes = new_cover.data();
    eopts.new_art_len = new_cover.size();
    eopts.force_gc = 1;
    char err[512]{};
    REQUIRE_TRUE(zlaf_album_edit_inplace(path_to_u8(album_path).c_str(), &eopts, err, sizeof(err)) == ZLAF_OK,
                 "zlaf_album_edit_inplace failed before hot_swap_container_handle");

    const auto reloaded_handle = load_container_handle(path_to_u8(album_path));
    REQUIRE_TRUE(reloaded_handle != nullptr, "load_container_handle after in-place edit failed");

    const int swapped = queue.hot_swap_container_handle(old_handle->canonical_path, reloaded_handle);
    REQUIRE_TRUE(swapped == 3, "hot_swap_container_handle should refresh all 3 virtual tracks");
    REQUIRE_TRUE(queue.items[0].album_container.get() == reloaded_handle.get() &&
                 queue.items[1].album_container.get() == reloaded_handle.get() &&
                 queue.items[2].album_container.get() == reloaded_handle.get(),
                 "hot_swap_container_handle did not replace shared_ptr across all rows");
    REQUIRE_TRUE(queue.items[1].title == "Suite Part #2 (Director's Cut)" &&
                 queue.items[0].album == "Remastered Album 2026" &&
                 queue.items[2].album == "Remastered Album 2026",
                 "hot_swap_container_handle did not propagate updated track/album metadata");
    const auto &refreshed_art = queue.items[1].album_container->get_artwork_bytes("cover");
    REQUIRE_TRUE(refreshed_art == new_cover, "hot_swap_container_handle did not expose updated cover artwork bytes");

    return true;
}

bool test_replaygain_and_exclusive_bypass() {
    ScopedTempDir tmp;
    MockUiDispatcher disp;
    AudioQueue queue;

    /* 1. SettingsStore persistence via PlayerController::set_replaygain_options */
    const auto cfg_path = tmp.path / "rg_settings.json";
    SettingsStore store(cfg_path, false);
    PlayerController player(&queue, &disp);
    player.bind_settings_store(&store);
    REQUIRE_TRUE(player.replaygain_mode() == "off" && player.true_peak_limiter_enabled() == true,
                 "Default ReplayGain options mismatch");

    player.set_replaygain_options("auto", false);
    REQUIRE_TRUE(player.replaygain_mode() == "auto" && !player.true_peak_limiter_enabled(),
                 "PlayerController ReplayGain getter mismatch");

    SettingsStore reloaded(cfg_path, false);
    REQUIRE_TRUE(reloaded.get_string("audio/replaygain_mode") == "auto" &&
                 reloaded.get_bool("audio/true_peak_limiter", true) == false,
                 "ReplayGain options did not persist to SettingsStore");

    /* 2. ReplayGain mode resolution: off / auto (sequential album vs shuffled vs standalone) / track / album */
    const auto album_path = tmp.path / "RgAlbum.7zlaf";
    REQUIRE_TRUE(create_test_v6_album_fixture(album_path, "Loudness Album", "RG Artist"),
                 "Failed creating ReplayGain v6 fixture");
    REQUIRE_TRUE(queue.add_files({path_to_u8(album_path)}) == 3, "Failed queueing RG album");

    /* Override distinct deterministic track vs album gains on queue items to verify auto/track/album selection */
    queue.items[0].replaygain_track_db = -3.5;
    queue.items[0].replaygain_album_db = -7.25;
    queue.items[1].replaygain_track_db = -9.0;
    queue.items[1].replaygain_album_db = -7.25;
    queue.items[2].replaygain_track_db = -5.0;
    queue.items[2].replaygain_album_db = -7.25;

    const auto rg_off = resolve_replaygain_for_queue_item("off", false, true, false, &queue, 0, queue.items[0]);
    REQUIRE_TRUE(!rg_off.active && rg_off.gain_db == 0.0, "RG 'off' should be inactive");

    const auto rg_auto_seq0 = resolve_replaygain_for_queue_item("auto", false, true, false, &queue, 0, queue.items[0]);
    const auto rg_auto_seq2 = resolve_replaygain_for_queue_item("auto", false, true, false, &queue, 2, queue.items[2]);
    REQUIRE_TRUE(rg_auto_seq0.active && rg_auto_seq0.used_album_gain && std::fabs(rg_auto_seq0.gain_db - (-7.25)) < 1e-6,
                 "RG 'auto' must pick album gain on sequential album tracks (track 1)");
    REQUIRE_TRUE(rg_auto_seq2.active && rg_auto_seq2.used_album_gain && std::fabs(rg_auto_seq2.gain_db - (-7.25)) < 1e-6,
                 "RG 'auto' must preserve album gain on final sequential album track (track 3)");

    const auto rg_auto_shuf = resolve_replaygain_for_queue_item("auto", false, true, true, &queue, 0, queue.items[0]);
    REQUIRE_TRUE(rg_auto_shuf.active && !rg_auto_shuf.used_album_gain && std::fabs(rg_auto_shuf.gain_db - (-3.5)) < 1e-6,
                 "RG 'auto' must pick track gain when shuffle is enabled");

    AudioQueue single_q;
    single_q.items.push_back(queue.items[0]);
    const auto rg_auto_standalone = resolve_replaygain_for_queue_item("auto", false, true, false, &single_q, 0, single_q.items[0]);
    REQUIRE_TRUE(rg_auto_standalone.active && !rg_auto_standalone.used_album_gain &&
                 std::fabs(rg_auto_standalone.gain_db - (-3.5)) < 1e-6,
                 "RG 'auto' must pick track gain when track is standalone in queue");

    const auto rg_explicit_track = resolve_replaygain_for_queue_item("track", false, true, false, &queue, 1, queue.items[1]);
    REQUIRE_TRUE(rg_explicit_track.active && !rg_explicit_track.used_album_gain &&
                 std::fabs(rg_explicit_track.gain_db - (-9.0)) < 1e-6,
                 "RG 'track' mode mismatch");

    const auto rg_explicit_album = resolve_replaygain_for_queue_item("album", false, true, true, &single_q, 0, single_q.items[0]);
    REQUIRE_TRUE(rg_explicit_album.active && rg_explicit_album.used_album_gain &&
                 std::fabs(rg_explicit_album.gain_db - (-7.25)) < 1e-6,
                 "RG 'album' mode mismatch");

    /* 3. CRITICAL (docs/AI_RULES.md): Strict Exclusive-mode & CD-DSP-bypass bit-perfect zero-modification guarantee */
    const auto rg_excl = resolve_replaygain_for_queue_item("album", true /* exclusive */, false, false, &queue, 0, queue.items[0]);
    REQUIRE_TRUE(!rg_excl.active && rg_excl.gain_db == 0.0,
                 "Exclusive mode MUST strictly disable ReplayGain resolution");

    QueueItem cd_item = queue.items[0];
    cd_item.is_cd_track = true;
    const auto rg_cd_bypass = resolve_replaygain_for_queue_item("track", false, true /* cd_dsp_bypass */, false, nullptr, 0, cd_item);
    REQUIRE_TRUE(!rg_cd_bypass.active && rg_cd_bypass.gain_db == 0.0,
                 "CD DSP-bypass mode MUST strictly disable ReplayGain resolution");

    /* Build 128 stereo 16-bit frames at 0.80 FS (+9 dB RG boost would clip without -0.3 dBFS limiter) */
    constexpr size_t kFrames = 128;
    std::vector<uint8_t> orig_pcm(kFrames * 4);
    for (size_t i = 0; i < kFrames; ++i) {
        const int16_t s = (i & 1u) ? static_cast<int16_t>(26214) : static_cast<int16_t>(-26214);
        const uint16_t u = static_cast<uint16_t>(s);
        orig_pcm[i * 4 + 0] = static_cast<uint8_t>(u & 0xFFu);
        orig_pcm[i * 4 + 1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        orig_pcm[i * 4 + 2] = static_cast<uint8_t>(u & 0xFFu);
        orig_pcm[i * 4 + 3] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    }

    /* 3a. Exclusive mode: PCM bytes MUST remain 100% bit-identical (even with +9 dB RG, limiter=true, microfade=0!) */
    std::vector<uint8_t> excl_pcm = orig_pcm;
    uint32_t fade_excl = 0;
    const bool excl_modified = apply_shared_replaygain_and_microfade_pcm(
        excl_pcm.data(), kFrames, 44100, 2, 2,
        true /* exclusive */, false, false,
        true /* rg_active */, +9.0, true /* limiter */, fade_excl, 64
    );
    REQUIRE_TRUE(!excl_modified && excl_pcm == orig_pcm && fade_excl == 0,
                 "Exclusive mode violated bit-perfect guarantee by modifying PCM bytes!");

    /* 3b. CD DSP-bypass mode: PCM bytes MUST remain 100% bit-identical */
    std::vector<uint8_t> cd_pcm = orig_pcm;
    uint32_t fade_cd = 0;
    const bool cd_modified = apply_shared_replaygain_and_microfade_pcm(
        cd_pcm.data(), kFrames, 44100, 2, 2,
        false, true /* is_cd_track */, true /* cd_dsp_bypass */,
        true, +9.0, true, fade_cd, 64
    );
    REQUIRE_TRUE(!cd_modified && cd_pcm == orig_pcm && fade_cd == 0,
                 "CD DSP-bypass mode violated bit-perfect guarantee by modifying PCM bytes!");

    /* 3c. Shared mode: +9 dB RG + -0.3 dBFS true-peak limiter + 64-frame seek micro-fade */
    std::vector<uint8_t> shared_pcm = orig_pcm;
    uint32_t fade_shared = 0;
    const bool shared_modified = apply_shared_replaygain_and_microfade_pcm(
        shared_pcm.data(), kFrames, 44100, 2, 2,
        false /* shared */, false, false,
        true, +9.0, true /* -0.3 dBFS limiter */, fade_shared, 64
    );
    REQUIRE_TRUE(shared_modified && fade_shared == 64,
                 "Shared mode DSP did not advance 64-frame seek micro-fade");
    auto sample_abs = [&](size_t frame_idx) -> int {
        const uint16_t u = static_cast<uint16_t>(shared_pcm[frame_idx * 4 + 0]) |
                           (static_cast<uint16_t>(shared_pcm[frame_idx * 4 + 1]) << 8);
        return std::abs(static_cast<int>(static_cast<int16_t>(u)));
    };
    const int ceiling_i16 = static_cast<int>(std::ceil(std::pow(10.0, -0.3 / 20.0) * 32768.0)) + 2;
    REQUIRE_TRUE(sample_abs(0) < 1000 && sample_abs(0) < sample_abs(31) && sample_abs(31) < sample_abs(63),
                 "64-frame seek micro-fade did not ramp smoothly across frames 0..63");
    for (size_t i = 0; i < kFrames; ++i) {
        REQUIRE_TRUE(sample_abs(i) <= ceiling_i16,
                     "Shared-mode -0.3 dBFS true-peak limiter allowed sample above -0.3 dBFS ceiling");
    }

    /* 4. LinuxMprisBridge safe cross-platform lifecycle & deduplicated staging filename */
    const std::string stage_a1 = platform::mpris_staged_artwork_filename(path_to_u8(album_path), "cover", "image/png");
    const std::string stage_a2 = platform::mpris_staged_artwork_filename(path_to_u8(album_path), "cover", "image/png");
    const std::string stage_b = platform::mpris_staged_artwork_filename(path_to_u8(album_path), "back_cover", "image/jpeg");
    REQUIRE_TRUE(stage_a1 == stage_a2 && ascii_iends_with(stage_a1, ".png") && stage_a1 != stage_b,
                 "mpris_staged_artwork_filename failed (container_path, art_id) deduplication");

    platform::LinuxMprisBridge mpris(&player, &disp);
    mpris.set_default_artwork_bytes(make_tiny_png_1x1());
    mpris.on_track_loaded();
    mpris.refresh();
    mpris.emit_seeked(1000000);
    mpris.close();

    return true;
}

bool test_mixed_format_v6_and_audible_sync() {
    /* 1. Build a synthetic heterogeneous 3-track ContainerHandle:
          Track 1: 44.1 kHz / 16-bit / 2 ch, 112.0 s (4,939,200 frames)
          Track 2: 48.0 kHz / 24-bit / 2 ch, 200.0 s (9,600,000 frames)
          Track 3: 48.0 kHz / 24-bit / 2 ch, 100.0 s (4,800,000 frames)
          Total wall-clock = 412.0 s (sample ratios would be wildly skewed!) */
    auto h = std::make_shared<ContainerHandle>();
    h->file_path = "C:/Music/MixedCompilation.7zlaf";
    h->canonical_path = "c:/music/mixedcompilation.7zlaf";
    h->probe.version = 6;
    h->probe.flags = ZLAF_V6_FLAG_ALBUM_CONTAINER | ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS;
    h->probe.is_album = 1;
    h->probe.sample_rate = 44100;
    h->probe.channels = 2;
    h->probe.bit_depth = 16;

    zlaf_album_track_info_t t1{};
    t1.index = 1;
    std::snprintf(t1.title, sizeof(t1.title), "Track One 44.1");
    t1.start_sample = 0;
    t1.end_sample = 44100ULL * 112ULL; /* 1:52 */
    t1.sample_rate = 44100;
    t1.channels = 2;
    t1.bit_depth = 16;

    zlaf_album_track_info_t t2{};
    t2.index = 2;
    std::snprintf(t2.title, sizeof(t2.title), "Track Two 48/24");
    t2.start_sample = t1.end_sample;
    t2.end_sample = t2.start_sample + 48000ULL * 200ULL;
    t2.sample_rate = 48000;
    t2.channels = 2;
    t2.bit_depth = 24;

    zlaf_album_track_info_t t3{};
    t3.index = 3;
    std::snprintf(t3.title, sizeof(t3.title), "Track Three 48/24");
    t3.start_sample = t2.end_sample;
    t3.end_sample = t3.start_sample + 48000ULL * 100ULL;
    t3.sample_rate = 48000;
    t3.channels = 2;
    t3.bit_depth = 24;

    h->tracks = {t1, t2, t3};
    h->probe.track_count = 3;
    h->probe.total_samples = t3.end_sample;

    REQUIRE_TRUE(container_has_heterogeneous_tracks(*h),
                 "container_has_heterogeneous_tracks must return true for mixed 44.1/16 + 48/24 handle");
    REQUIRE_TRUE(std::fabs(compute_container_duration_seconds(*h) - 412.0) < 1e-6,
                 "compute_container_duration_seconds must sum wall-clock duration per track rate");
    REQUIRE_TRUE(std::fabs(compute_track_preceding_duration_seconds(*h, 0) - 0.0) < 1e-6 &&
                 std::fabs(compute_track_preceding_duration_seconds(*h, 1) - 112.0) < 1e-6 &&
                 std::fabs(compute_track_preceding_duration_seconds(*h, 2) - 312.0) < 1e-6,
                 "compute_track_preceding_duration_seconds mismatch on mixed-rate container");

    /* Per-track metadata & QueueItem use native format (NOT container header probe.*) */
    const QueueItem q1 = build_container_queue_item(h, 0);
    const QueueItem q2 = build_container_queue_item(h, 1);
    const QueueItem q3 = build_container_queue_item(h, 2);
    REQUIRE_TRUE(std::fabs(q1.duration_sec - 112.0) < 1e-6 &&
                 std::fabs(q2.duration_sec - 200.0) < 1e-6 &&
                 std::fabs(q3.duration_sec - 100.0) < 1e-6,
                 "QueueItem durations must use per-track sample_rate");

    const TrackMetadataInfo m1 = build_container_track_metadata(*h, 0, false);
    const TrackMetadataInfo m2 = build_container_track_metadata(*h, 1, false);
    REQUIRE_TRUE(m1.sample_rate == 44100 && m1.bits_per_sample == 16 && m1.sample_width == 2 &&
                 m2.sample_rate == 48000 && m2.bits_per_sample == 24 && m2.sample_width == 3 &&
                 m2.raw_pcm_bytes == (48000ULL * 200ULL * 2ULL * 3ULL),
                 "TrackMetadataInfo format or raw_pcm_bytes mismatch on mixed-format track 2");

    /* (a) Mixed-rate build_album_markers & resolve_album_bar_click are wall-clock proportional */
    const auto markers = build_album_markers(h);
    REQUIRE_TRUE(markers.size() == 3, "Expected 3 mixed-rate markers");
    REQUIRE_TRUE(std::fabs(markers[0].start_norm - 0.0) < 1e-9 &&
                 std::fabs(markers[0].end_norm - (112.0 / 412.0)) < 1e-9 &&
                 std::fabs(markers[1].start_norm - (112.0 / 412.0)) < 1e-9 &&
                 std::fabs(markers[1].end_norm - (312.0 / 412.0)) < 1e-9 &&
                 std::fabs(markers[2].start_norm - (312.0 / 412.0)) < 1e-9 &&
                 std::fabs(markers[2].end_norm - 1.0) < 1e-9,
                 "Mixed-rate AlbumMarkers must be normalised by wall-clock seconds");

    /* Click at 206.0 s (norm = 0.5) -> inside Track 2 at +94.0 s (sample 48000 * 94 = 4,512,000 rel) */
    const auto mid_click = resolve_album_bar_click(h, 0.5);
    REQUIRE_TRUE(mid_click.has_value() && mid_click->track_vec_index == 1 && mid_click->track_number == 2 &&
                 mid_click->track_relative_sample == 48000ULL * 94ULL &&
                 mid_click->target_container_sample == t2.start_sample + 48000ULL * 94ULL &&
                 std::fabs(mid_click->track_relative_seconds - 94.0) < 1e-6,
                 "Mixed-rate resolve_album_bar_click(0.5) must map to wall-clock Track 2 +94s");

    /* Click at 362.0 s (norm = 362/412) -> inside Track 3 at +50.0 s */
    const auto t3_click = resolve_album_bar_click(h, 362.0 / 412.0);
    REQUIRE_TRUE(t3_click.has_value() && t3_click->track_vec_index == 2 && t3_click->track_number == 3 &&
                 std::fabs(t3_click->track_relative_seconds - 50.0) < 1e-3 &&
                 t3_click->target_container_sample == t3.start_sample + t3_click->track_relative_sample,
                 "Mixed-rate resolve_album_bar_click into Track 3 mismatch");

    /* (b) classify_transition: SwitchContainer across format change, ContiguousSameContainer across same format */
    REQUIRE_TRUE(classify_transition(q1, q2) == TrackTransitionKind::SwitchContainer,
                 "Transition across 44.1/16 -> 48/24 boundary must return SwitchContainer");
    REQUIRE_TRUE(classify_transition(q2, q3) == TrackTransitionKind::ContiguousSameContainer,
                 "Transition across adjacent 48/24 -> 48/24 boundary must return ContiguousSameContainer");
    REQUIRE_TRUE(classify_transition(q1, q3) == TrackTransitionKind::SwitchContainer,
                 "Non-adjacent 44.1/16 -> 48/24 must return SwitchContainer");

    /* (c) Gapless audible-position snapshot: track-relative vs album-cumulative never clamped to Track 1 (112s) */
    const double preceding_t3 = compute_track_preceding_duration_seconds(*h, 2); /* 312.0 s */
    const double total_album = compute_container_duration_seconds(*h);            /* 412.0 s */
    /* Simulate continuous 48/24 stream started at Track 2 (stream_start_frame for Track 3 = 200*48000 = 9,600,000),
       now 45 seconds into Track 3 (audible_stream_frame = 245*48000 = 11,760,000). */
    const AudiblePositionSnapshot snap = compute_audible_position_snapshot(
        /* audible_stream_frame */ 245ULL * 48000ULL,
        /* active_track_stream_start_frame */ 200ULL * 48000ULL,
        /* active_track_sample_rate */ 48000u,
        /* active_track_duration_sec */ 100.0,
        /* preceding_tracks_duration_sec */ preceding_t3,
        /* album_total_duration_sec */ total_album
    );
    REQUIRE_TRUE(snap.track_relative_frames == 45ULL * 48000ULL &&
                 std::fabs(snap.track_seconds - 45.0) < 1e-6 &&
                 std::fabs(snap.album_seconds - 357.0) < 1e-6,
                 "Gapless AudiblePositionSnapshot must subtract track stream start and report album time > Track 1 duration");

    /* Even in Track 1-style scenario (uniform 44.1 kHz, Track 1 = 1:52 = 112s, playing at 27:08 = 1628s in album): */
    const AudiblePositionSnapshot uniform_snap = compute_audible_position_snapshot(
        /* audible_stream_frame */ 1628ULL * 44100ULL,
        /* active_track_stream_start_frame */ 1600ULL * 44100ULL,
        /* active_track_sample_rate */ 44100u,
        /* active_track_duration_sec */ 180.0,
        /* preceding_tracks_duration_sec */ 1600.0,
        /* album_total_duration_sec */ 4378.0 /* 72:58 */
    );
    REQUIRE_TRUE(std::fabs(uniform_snap.track_seconds - 28.0) < 1e-6 &&
                 std::fabs(uniform_snap.album_seconds - 1628.0) < 1e-6,
                 "AudiblePositionSnapshot must match scrubber 0:28 (Track) and 27:08 (Album) without clamping to 1:52");

    /* (d) Real mixed-format zlaf_album_pack_files + zlaf_album_merge_fast round-trip check */
    ScopedTempDir tmp;
    const auto w44 = tmp.path / "01_44k.wav";
    const auto w48 = tmp.path / "02_48k.wav";
    const auto b44 = make_sine_wav_bytes(44100, 4410, 440.0, 0.3);
    const auto b48 = make_sine_wav_bytes(48000, 9600, 880.0, 0.3);
    {
        std::ofstream f1(w44, std::ios::binary);
        f1.write(reinterpret_cast<const char *>(b44.data()), static_cast<std::streamsize>(b44.size()));
        std::ofstream f2(w48, std::ios::binary);
        f2.write(reinterpret_cast<const char *>(b48.data()), static_cast<std::streamsize>(b48.size()));
    }
    const std::string w44_u8 = path_to_u8(w44);
    const std::string w48_u8 = path_to_u8(w48);
    const char *inputs[2] = {w44_u8.c_str(), w48_u8.c_str()};
    const auto packed_path = tmp.path / "hetero_album.7zlaf";
    const std::string packed_u8 = path_to_u8(packed_path);
    zlaf_album_metadata_t am{};
    std::snprintf(am.album, sizeof(am.album), "Mixed Rate Test");
    zlaf_album_pack_options_t popts{};
    popts.chunk_frames = 4096;
    popts.use_lms = 1;
    popts.use_xz = 1;
    popts.overwrite = 1;
    popts.force_comp_flags = -1;
    popts.force_submode = -1;
    char err[512]{};
    REQUIRE_TRUE(zlaf_album_pack_files(inputs, 2, packed_u8.c_str(), &am, nullptr, &popts, err, sizeof(err)) == ZLAF_OK,
                 "zlaf_album_pack_files failed on mixed 44.1/48 kHz inputs");

    const auto loaded = load_container_handle(packed_u8);
    REQUIRE_TRUE(loaded != nullptr && loaded->tracks.size() == 2, "Failed loading mixed-rate packed container");
    REQUIRE_TRUE((loaded->probe.flags & ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS) != 0 &&
                 container_has_heterogeneous_tracks(*loaded),
                 "Packed mixed-rate container missing ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS");
    const auto lm = build_album_markers(loaded);
    REQUIRE_TRUE(lm.size() == 2 &&
                 std::fabs(lm[0].end_norm - (0.1 / 0.3)) < 1e-6 &&
                 std::fabs(lm[1].start_norm - (0.1 / 0.3)) < 1e-6 &&
                 std::fabs(lm[1].end_norm - 1.0) < 1e-6,
                 "Real mixed-rate container markers must be 1/3 and 2/3 by wall-clock duration");
    const QueueItem lq0 = build_container_queue_item(loaded, 0);
    const QueueItem lq1 = build_container_queue_item(loaded, 1);
    REQUIRE_TRUE(classify_transition(lq0, lq1) == TrackTransitionKind::SwitchContainer,
                 "Real mixed-rate container transition 0->1 must return SwitchContainer");

    return true;
}

bool test_studio_diagnostics() {
    ScopedTempDir tmp;

    /* 1. terminal_toggle_key_for_subsystem mapping (case-insensitive) */
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("cd") == "terminal_cd_all", "cd mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("CD") == "terminal_cd_all", "CD mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("Cd") == "terminal_cd_all", "Cd mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("batch") == "terminal_batch_all", "batch mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("BATCH") == "terminal_batch_all", "BATCH mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("encoder") == "terminal_encoder_all", "encoder mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("Encoder") == "terminal_encoder_all", "Encoder mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("metadata") == "terminal_encoder_all", "metadata mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("METADATA") == "terminal_encoder_all", "METADATA mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("album") == "terminal_encoder_all", "album mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("Album") == "terminal_encoder_all", "Album mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("changelog") == "terminal_changelog_all", "changelog mapping");
    REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem("ChangeLog") == "terminal_changelog_all", "ChangeLog mapping");
    for (std::string_view sub : {"player", "audio", "queue", "online", "status", "job", "diagnostics", "settings", "", "other"}) {
        REQUIRE_TRUE(SessionDiagnosticsBuffer::terminal_toggle_key_for_subsystem(sub) == "terminal_player_all",
                     "default terminal_player_all mapping mismatch");
    }

    /* 2. resolve_auto_export_logs_dir: writable exe_dir, empty exe_dir, unwritable exe_dir */
    const auto writable_exe = tmp.path / "portable_exe";
    const auto fallback_dir = tmp.path / "app_fallback";
    bool used_fallback = true;
    const auto resolved_primary = SessionDiagnosticsBuffer::resolve_auto_export_logs_dir(
        writable_exe, fallback_dir, &used_fallback
    );
    REQUIRE_TRUE(!used_fallback && resolved_primary == writable_exe / "ZLAF Logs" &&
                     std::filesystem::is_directory(resolved_primary) &&
                     !std::filesystem::exists(resolved_primary / ".zlaf_write_probe"),
                 "writable exe_dir should resolve to exe_dir/ZLAF Logs without leftover probe");

    const auto resolved_empty = SessionDiagnosticsBuffer::resolve_auto_export_logs_dir(
        {}, fallback_dir, &used_fallback
    );
    REQUIRE_TRUE(used_fallback && resolved_empty == fallback_dir / "ZLAF Logs" &&
                     std::filesystem::is_directory(resolved_empty),
                 "empty exe_dir should fall back to fallback_app_dir/ZLAF Logs");

    const auto file_as_dir = tmp.path / "not_a_dir";
    {
        std::ofstream blocker(file_as_dir, std::ios::binary | std::ios::trunc);
        blocker << "block";
    }
    used_fallback = false;
    const auto resolved_unwritable = SessionDiagnosticsBuffer::resolve_auto_export_logs_dir(
        file_as_dir, fallback_dir, &used_fallback
    );
    REQUIRE_TRUE(used_fallback && resolved_unwritable == fallback_dir / "ZLAF Logs",
                 "unwritable exe_dir should fall back to fallback_app_dir/ZLAF Logs");

    auto read_all = [](const std::filesystem::path &p) -> std::string {
        std::ifstream ifs(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    };
    auto count_occurrences = [](const std::string &haystack, const std::string &needle) -> size_t {
        size_t count = 0;
        size_t pos = 0;
        while ((pos = haystack.find(needle, pos)) != std::string::npos) {
            ++count;
            pos += needle.size();
        }
        return count;
    };

    /* 3. set_auto_export mid-session flush, verbose gating, live append, disable & re-enable */
    SessionDiagnosticsBuffer buf;
    REQUIRE_TRUE(!buf.auto_export_enabled() && buf.auto_export_path().empty(),
                 "auto-export should start disabled");

    buf.log("player", "pre-enable line");
    buf.log_verbose("audio", "dropped verbose pre-enable");
    REQUIRE_TRUE(buf.size() == 1, "verbose line should be dropped when verbose is false");

    std::filesystem::path active_file;
    bool fb_out = true;
    REQUIRE_TRUE(buf.set_auto_export(true, writable_exe, fallback_dir, &active_file, &fb_out),
                 "set_auto_export(true) failed");
    REQUIRE_TRUE(!fb_out && buf.auto_export_enabled() && buf.auto_export_path() == active_file &&
                     active_file.parent_path() == writable_exe / "ZLAF Logs",
                 "auto-export state mismatch after enable");
    const std::string fname = path_to_u8(active_file.filename());
    REQUIRE_TRUE(fname.rfind("zlaf_studio_", 0) == 0 && fname.size() == std::strlen("zlaf_studio_YYYY-MM-DD.log"),
                 "auto-export filename format mismatch");

    std::string contents = read_all(active_file);
    const std::string expected_header = std::string("=== 7ZLAF Studio ") + kStudioVersion + " Session ";
    REQUIRE_TRUE(contents.find(expected_header) != std::string::npos &&
                     contents.find("[PLAYER] pre-enable line\n") != std::string::npos &&
                     contents.find("dropped verbose pre-enable") == std::string::npos,
                 "mid-session enable must flush header + buffered lines without dropped verbose lines");

    buf.log("cd", "live cd event");
    buf.log_verbose("cd", "dropped verbose live");
    buf.set_verbose(true);
    buf.log_verbose("encoder", "kept verbose live");
    contents = read_all(active_file);
    REQUIRE_TRUE(contents.find("[CD] live cd event\n") != std::string::npos &&
                     contents.find("dropped verbose live") == std::string::npos &&
                     contents.find("[ENCODER] kept verbose live\n") != std::string::npos,
                 "live append / verbose gating mismatch");

    /* Disable stops further live file writes */
    REQUIRE_TRUE(buf.set_auto_export(false, writable_exe, fallback_dir, nullptr, nullptr),
                 "set_auto_export(false) failed");
    REQUIRE_TRUE(!buf.auto_export_enabled() && buf.auto_export_path().empty(),
                 "auto-export should be disabled after set_auto_export(false)");
    buf.log("batch", "while disabled");
    contents = read_all(active_file);
    REQUIRE_TRUE(contents.find("while disabled") == std::string::npos,
                 "disabling auto-export must stop further writes");

    /* Re-enable flushes only newly buffered line without duplicating previously flushed lines */
    REQUIRE_TRUE(buf.set_auto_export(true, writable_exe, fallback_dir, &active_file, &fb_out),
                 "re-enabling auto-export failed");
    contents = read_all(active_file);
    REQUIRE_TRUE(count_occurrences(contents, "pre-enable line") == 1 &&
                     count_occurrences(contents, "live cd event") == 1 &&
                     count_occurrences(contents, "while disabled") == 1,
                 "re-enabling auto-export should flush only un-flushed lines");
    REQUIRE_TRUE(buf.set_auto_export(false, writable_exe, fallback_dir),
                 "cleanup disable failed");

    /* 4. set_listener fires outside mutex_ (re-entrant read calls must not deadlock) */
    buf.set_verbose(false);
    int listener_calls = 0;
    std::string last_sub;
    std::string last_line;
    size_t observed_size = 0;
    buf.set_listener([&](std::string_view sub, std::string_view line) {
        ++listener_calls;
        last_sub.assign(sub);
        last_line.assign(line);
        observed_size = buf.size();
        (void)buf.text(1);
    });
    buf.log_verbose("audio", "ignored while verbose off");
    REQUIRE_TRUE(listener_calls == 0, "listener must not fire for dropped verbose line");
    const uint64_t rev_before = buf.revision();
    buf.log("metadata", "tag saved");
    REQUIRE_TRUE(listener_calls == 1 && last_sub == "metadata" &&
                     last_line.find("[METADATA] tag saved") != std::string::npos &&
                     observed_size == buf.size() && buf.revision() == rev_before + 1,
                 "listener payload or lock-free re-entrancy mismatch");
    buf.set_listener({});
    buf.log("player", "after listener cleared");
    REQUIRE_TRUE(listener_calls == 1, "cleared listener must not fire");

    /* 5. latest_line_for_enabled_terminals & clear() & export_to() */
    buf.clear();
    REQUIRE_TRUE(buf.size() == 0 && buf.text().empty(), "clear() did not empty buffer");
    REQUIRE_TRUE(buf.latest_line_for_enabled_terminals([](std::string_view) { return true; }).empty(),
                 "latest_line_for_enabled_terminals should return empty on empty buffer");

    buf.log("cd", "cd line 1");
    buf.log("batch", "batch line 2");
    buf.log("Metadata", "meta line 3");
    buf.log("changelog", "changelog line 4");
    buf.log("queue", "queue line 5");

    REQUIRE_TRUE(buf.latest_line_for_enabled_terminals([](std::string_view) { return false; }).empty(),
                 "all disabled must return empty");
    REQUIRE_TRUE(buf.latest_line_for_enabled_terminals([](std::string_view k) { return k == "terminal_cd_all"; })
                     .find("cd line 1") != std::string::npos,
                 "only cd enabled should return cd line 1");
    REQUIRE_TRUE(buf.latest_line_for_enabled_terminals([](std::string_view k) {
                     return k == "terminal_cd_all" || k == "terminal_encoder_all";
                 }).find("meta line 3") != std::string::npos,
                 "cd + encoder enabled should return newest matching meta line 3");
    REQUIRE_TRUE(buf.latest_line_for_enabled_terminals([](std::string_view) { return true; })
                     .find("queue line 5") != std::string::npos,
                 "all enabled should return newest queue line 5");

    const auto manual_export = tmp.path / "manual_diag.log";
    std::string export_err;
    REQUIRE_TRUE(buf.export_to(manual_export, export_err) &&
                     read_all(manual_export).find("meta line 3") != std::string::npos,
                 "export_to compatibility check failed");

    buf.clear();
    REQUIRE_TRUE(buf.latest_line_for_enabled_terminals([](std::string_view) { return true; }).empty(),
                 "latest_line_for_enabled_terminals must return empty after clear()");

    return true;
}

bool test_developer_mode_and_v7_wiring() {
    ScopedTempDir tmp;

    /* 1. Normalization helpers */
    REQUIRE_TRUE(normalize_v7_chunk_ms(0) == 0 &&
                     normalize_v7_chunk_ms(2000) == 2000 &&
                     normalize_v7_chunk_ms(4000) == 4000 &&
                     normalize_v7_chunk_ms(8000) == 8000 &&
                     normalize_v7_chunk_ms(9999) == 0,
                 "normalize_v7_chunk_ms mismatch");
    REQUIRE_TRUE(normalize_v7_decode_workers(0) == 0 &&
                     normalize_v7_decode_workers(1) == 1 &&
                     normalize_v7_decode_workers(2) == 2 &&
                     normalize_v7_decode_workers(4) == 4 &&
                     normalize_v7_decode_workers(8) == 8 &&
                     normalize_v7_decode_workers(3) == 0,
                 "normalize_v7_decode_workers mismatch");

    /* 2. Developer Mode 4-key persistence, gating & reset */
    const auto settings_file = tmp.path / "dev_settings.json";
    {
        SettingsStore store(settings_file, false);
        REQUIRE_TRUE(!store.get_developer_enabled() &&
                         !store.get_v7_encoders_enabled() &&
                         store.get_v7_chunk_ms() == 0 &&
                         store.get_v7_decode_workers() == 0,
                     "Developer Mode defaults must be disabled / auto");

        /* Enabling v7 encoders while developer/enabled is false must stay gated off */
        store.set_v7_encoders_enabled(true);
        REQUIRE_TRUE(!store.get_v7_encoders_enabled(),
                     "v7 encoders must remain gated off when developer/enabled is false");

        store.set_developer_enabled(true);
        store.set_v7_encoders_enabled(true);
        store.set_v7_chunk_ms(2000);
        store.set_v7_decode_workers(4);
        REQUIRE_TRUE(store.save(), "Failed saving Developer Mode settings");
    }
    {
        SettingsStore reloaded(settings_file, false);
        REQUIRE_TRUE(reloaded.get_developer_enabled() &&
                         reloaded.get_v7_encoders_enabled() &&
                         reloaded.get_v7_chunk_ms() == 2000 &&
                         reloaded.get_v7_decode_workers() == 4,
                     "Developer Mode 4 keys failed to persist across reload");

        /* Turning developer/enabled off must gate get_v7_encoders_enabled() off */
        reloaded.set_developer_enabled(false);
        REQUIRE_TRUE(!reloaded.get_v7_encoders_enabled(),
                     "get_v7_encoders_enabled() must be false when developer/enabled is false");

        reloaded.set_developer_enabled(true);
        reloaded.set_v7_encoders_enabled(true);
        reloaded.reset_developer_options();
        REQUIRE_TRUE(!reloaded.get_developer_enabled() &&
                         !reloaded.get_v7_encoders_enabled() &&
                         reloaded.get_v7_chunk_ms() == 0 &&
                         reloaded.get_v7_decode_workers() == 0,
                     "reset_developer_options() did not clear all 4 keys");

        reloaded.set_developer_enabled(true);
        reloaded.set_v7_encoders_enabled(true);
        reloaded.set_v7_chunk_ms(8000);
        reloaded.set_v7_decode_workers(8);
        reloaded.reset_preserving_setup_keys();
        REQUIRE_TRUE(!reloaded.get_developer_enabled() &&
                         !reloaded.get_v7_encoders_enabled() &&
                         reloaded.get_v7_chunk_ms() == 0 &&
                         reloaded.get_v7_decode_workers() == 0,
                     "reset_preserving_setup_keys() must clear all 4 Developer Mode keys");
    }

    /* 3. Preserve mandatory V6 - ... encoder backend labels & verify UI-facing V7 backend specs (#81, #82) */
    const auto &specs = encoder_backend_specs();
    REQUIRE_TRUE(specs.size() == 5, "encoder_backend_specs() must remain exact 5 standard backends");
    bool saw_v6_std = false;
    bool saw_v6_potato = false;
    for (const auto &s : specs) {
        if (s.short_label == "V6 Standard (8T)") saw_v6_std = true;
        if (s.short_label == "V6 Potato (1T)") saw_v6_potato = true;
        REQUIRE_TRUE(s.id != ZLAF_BACKEND_V7_CHUNKED,
                     "encoder_backend_specs() must not include opt-in V7 backend");
    }
    REQUIRE_TRUE(saw_v6_std && saw_v6_potato, "Mandatory V6 encoder backend labels must stay intact");

    const auto specs_no_v7 = encoder_backend_specs_for_ui(false);
    const auto specs_with_v7 = encoder_backend_specs_for_ui(true);
    REQUIRE_TRUE(specs_no_v7.size() == 5 && specs_with_v7.size() == 6,
                 "encoder_backend_specs_for_ui must return 5 without V7 and 6 with V7");
    REQUIRE_TRUE(specs_with_v7.back().id == ZLAF_BACKEND_V7_CHUNKED &&
                     specs_with_v7.back().supports_profile_selection,
                 "V7 UI backend spec must expose ZLAF_BACKEND_V7_CHUNKED with profile selection");
    REQUIRE_TRUE(resolve_effective_encoder_profile(ZLAF_BACKEND_V7_CHUNKED, "Fast") == "Fast" &&
                     resolve_effective_encoder_profile(ZLAF_BACKEND_V7_CHUNKED, "Aggressive") == "Aggressive" &&
                     resolve_effective_encoder_profile(ZLAF_BACKEND_V7_CHUNKED, "Insane") == "Insane",
                 "resolve_effective_encoder_profile must honour Fast/Aggressive/Insane for v7_chunked");
    REQUIRE_TRUE(encoder_generation_ui_label(ZLAF_BACKEND_V7_CHUNKED) == "V7",
                 "encoder_generation_ui_label(v7_chunked) must return V7");

    /* 4. V7 single-track & album container encode, readout, chunk accounting & markers */
    const auto w1 = tmp.path / "01_v7_a.wav";
    const auto w2 = tmp.path / "02_v7_b.wav";
    const auto b1 = make_sine_wav_bytes(44100, 11025, 440.0, 0.4);
    const auto b2 = make_sine_wav_bytes(44100, 11025, 660.0, 0.35);
    {
        std::ofstream f1(w1, std::ios::binary);
        f1.write(reinterpret_cast<const char *>(b1.data()), static_cast<std::streamsize>(b1.size()));
        std::ofstream f2(w2, std::ios::binary);
        f2.write(reinterpret_cast<const char *>(b2.data()), static_cast<std::streamsize>(b2.size()));
    }
    const std::string w1_u8 = path_to_u8(w1);
    const std::string w2_u8 = path_to_u8(w2);

    /* Single-track V7 encode + readout */
    const auto single_v7_path = tmp.path / "single_v7.7zlaf";
    const std::string single_v7_u8 = path_to_u8(single_v7_path);
    zlaf_v7_encode_options_t s_opts{};
    s_opts.chunk_duration_ms = 2000;
    s_opts.worker_threads = 2;
    s_opts.profile_name = "Fast";
    s_opts.compute_replaygain = 1;
    s_opts.verify_after_encode = 1;
    s_opts.overwrite = 1;
    zlaf_v7_encode_stats_t s_stats{};
    char verr[512]{};
    REQUIRE_TRUE(zlaf_v7_encode_wav_to_file(w1_u8.c_str(), single_v7_u8.c_str(), &s_opts, &s_stats, verr, sizeof(verr)) == ZLAF_OK,
                 "zlaf_v7_encode_wav_to_file failed");
    REQUIRE_TRUE(is_chunked_container_file(single_v7_u8.c_str()),
                 "is_chunked_container_file must return true for 7ZLAF v7");

    const TrackMetadataInfo single_meta = inspect_audio_tags_and_art(single_v7_u8);
    REQUIRE_TRUE(single_meta.container_version == "v7" &&
                     single_meta.container_version_num == 7 &&
                     single_meta.encoder_generation == "V7" &&
                     single_meta.compressed_audio_bytes > 0 &&
                     single_meta.effective_kbps > 0.0 &&
                     single_meta.mode_label.find("ZCK v7 (Cov-LPC-36)") != std::string::npos,
                 "Single-track V7 metadata/chunk accounting mismatch");
    const std::string codec_line = format_track_codec_line(single_meta, true);
    REQUIRE_TRUE(codec_line.find("7ZLAF v7") != std::string::npos &&
                     codec_line.find("ZCK v7 (Cov-LPC-36)") != std::string::npos,
                 "format_track_codec_line must display 7ZLAF v7 · ZCK v7 (Cov-LPC-36)");

    /* Multi-track V7 album pack via pack_album_files_with_options */
    const auto album_v7_path = tmp.path / "album_v7.7zlaf";
    const std::string album_v7_u8 = path_to_u8(album_v7_path);
    zlaf_album_metadata_t am{};
    std::snprintf(am.album, sizeof(am.album), "V7 Studio Album");
    std::snprintf(am.album_artist, sizeof(am.album_artist), "TenPanda");
    std::vector<zlaf_album_track_info_t> overrides(2);
    overrides[0].index = 1;
    std::snprintf(overrides[0].title, sizeof(overrides[0].title), "First Movement");
    overrides[1].index = 2;
    std::snprintf(overrides[1].title, sizeof(overrides[1].title), "Second Movement");

    AlbumPackOptions pack_opts;
    pack_opts.use_v7 = true;
    pack_opts.v7_chunk_ms = 2000;
    pack_opts.worker_threads = 2;
    pack_opts.profile_name = "Fast";
    pack_opts.compute_replaygain = true;
    pack_opts.verify_after_encode = true;
    pack_opts.overwrite = true;
    std::string pack_err;
    zlaf_v7_encode_stats_t a_stats{};
    REQUIRE_TRUE(pack_album_files_with_options(
                     {w1_u8, w2_u8}, album_v7_u8, &am, &overrides, pack_opts, &pack_err, &a_stats
                 ),
                 "pack_album_files_with_options(use_v7=true) failed");
    REQUIRE_TRUE(a_stats.lossless_verified != 0 && a_stats.chunk_count > 0,
                 "V7 album pack stats missing verification or chunk count");

    const auto handle = load_container_handle(album_v7_u8);
    REQUIRE_TRUE(handle != nullptr && handle->probe.version == 7 && handle->tracks.size() == 2 &&
                     !handle->chunks.empty(),
                 "load_container_handle failed on V7 album container");
    const TrackMetadataInfo tr0_meta = build_container_track_metadata(*handle, 0, true);
    REQUIRE_TRUE(tr0_meta.container_version == "v7" &&
                     tr0_meta.container_version_num == 7 &&
                     tr0_meta.compressed_audio_bytes > 0 &&
                     tr0_meta.effective_kbps > 0.0 &&
                     tr0_meta.mode_label.find("ZCK v7 (Cov-LPC-36)") != std::string::npos &&
                     tr0_meta.mode_label.find("Rice + LZMA2") != std::string::npos &&
                     tr0_meta.mode_label.find(zlaf_v7_simd_isa()) != std::string::npos &&
                     tr0_meta.mode_label.find("Album 1/2") != std::string::npos,
                 "V7 album track 0 readout/chunk byte accounting mismatch");
    const std::string album_codec_line = format_track_codec_line(tr0_meta, true);
    REQUIRE_TRUE(album_codec_line.find("7ZLAF v7") != std::string::npos &&
                     album_codec_line.find("ZCK v7") != std::string::npos,
                 "V7 album format_track_codec_line mismatch");
    const auto markers = build_album_markers(handle);
    REQUIRE_TRUE(markers.size() == 2 && std::fabs(markers[0].end_norm - 0.5) < 1e-6 &&
                     std::fabs(markers[1].end_norm - 1.0) < 1e-6,
                 "V7 album markers mismatch");
    const auto click = resolve_album_bar_click(handle, 0.75);
    REQUIRE_TRUE(click.has_value() && click->track_vec_index == 1 && click->track_number == 2,
                 "V7 album scrubber click resolution mismatch");

    /* Queue expansion & reader O(1) seek work even with Developer Mode disabled */
    SettingsStore dev_off_store(tmp.path / "dev_off.json", false);
    REQUIRE_TRUE(!dev_off_store.get_developer_enabled(), "dev_off_store must have Developer Mode disabled");
    AudioQueue v7_queue;
    REQUIRE_TRUE(v7_queue.add_files({album_v7_u8}) == 2,
                 "AudioQueue::add_files must expand V7 album container even when Developer Mode is off");
    zlaf_v7_reader_t *vr = nullptr;
    REQUIRE_TRUE(zlaf_v7_open_file(album_v7_u8.c_str(), dev_off_store.get_v7_decode_workers(), &vr, verr, sizeof(verr)) == ZLAF_OK && vr != nullptr,
                 "zlaf_v7_open_file failed");
    REQUIRE_TRUE(zlaf_v7_reader_seek(vr, 11025) == ZLAF_OK, "zlaf_v7_reader_seek failed");
    std::vector<uint8_t> pcm_out(1024 * 4);
    uint32_t got = 0;
    REQUIRE_TRUE(zlaf_v7_reader_read(vr, pcm_out.data(), 1024, &got) == ZLAF_OK && got == 1024,
                 "zlaf_v7_reader_read failed after seek");
    zlaf_v7_close(vr);

    /* #76: FLAC / v5 / CUE -> V7 album pack, standalone probe & unpack */
    {
        /* (a) Synthetic RFC 9639 FLAC (192 frames, 1ch, 16-bit, 44.1 kHz) -> V7 album */
        std::vector<uint8_t> flac = {'f', 'L', 'a', 'C'};
        flac.insert(flac.end(), {0x00, 0x00, 0x00, 34, 0x00, 0xC0, 0x00, 0xC0, 0, 0, 0, 0, 0, 0});
        const uint64_t pack = (uint64_t(44100) << 44) | (uint64_t(0) << 41) | (uint64_t(15) << 36) | 192ULL;
        for (int b = 7; b >= 0; --b) flac.push_back(static_cast<uint8_t>((pack >> (b * 8)) & 0xFF));
        flac.insert(flac.end(), 16, 0);
        const std::string vendor = "zlaf";
        const std::string tag = "TITLE=FlacV7";
        const uint32_t vclen = 4 + static_cast<uint32_t>(vendor.size()) + 4 + 4 + static_cast<uint32_t>(tag.size());
        flac.insert(flac.end(), {0x84,
                                 static_cast<uint8_t>((vclen >> 16) & 0xFF),
                                 static_cast<uint8_t>((vclen >> 8) & 0xFF),
                                 static_cast<uint8_t>(vclen & 0xFF)});
        auto push_le32 = [&](uint32_t x) {
            flac.push_back(static_cast<uint8_t>(x & 0xFF));
            flac.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
            flac.push_back(static_cast<uint8_t>((x >> 16) & 0xFF));
            flac.push_back(static_cast<uint8_t>((x >> 24) & 0xFF));
        };
        push_le32(static_cast<uint32_t>(vendor.size()));
        flac.insert(flac.end(), vendor.begin(), vendor.end());
        push_le32(1);
        push_le32(static_cast<uint32_t>(tag.size()));
        flac.insert(flac.end(), tag.begin(), tag.end());
        const size_t fstart = flac.size();
        flac.insert(flac.end(), {0xFF, 0xF8, 0x10, 0x00, 0x00});
        uint8_t crc8 = 0;
        for (size_t i = fstart; i < flac.size(); ++i) {
            crc8 ^= flac[i];
            for (int b = 0; b < 8; ++b) crc8 = (crc8 & 0x80) ? static_cast<uint8_t>((crc8 << 1) ^ 0x07) : static_cast<uint8_t>(crc8 << 1);
        }
        flac.push_back(crc8);
        flac.insert(flac.end(), {0x00, 0x08, 0x00});
        uint16_t crc16 = 0;
        for (size_t i = fstart; i < flac.size(); ++i) {
            crc16 ^= static_cast<uint16_t>(flac[i]) << 8;
            for (int b = 0; b < 8; ++b) crc16 = (crc16 & 0x8000) ? static_cast<uint16_t>((crc16 << 1) ^ 0x8005) : static_cast<uint16_t>(crc16 << 1);
        }
        flac.push_back(static_cast<uint8_t>(crc16 >> 8));
        flac.push_back(static_cast<uint8_t>(crc16 & 0xFF));
        const auto flac_path = tmp.path / "src_v7.flac";
        {
            std::ofstream ff(flac_path, std::ios::binary);
            ff.write(reinterpret_cast<const char *>(flac.data()), static_cast<std::streamsize>(flac.size()));
        }
        const auto flac_v7_out = tmp.path / "from_flac_v7.7zlaf";
        AlbumPackOptions fopts;
        fopts.use_v7 = true;
        fopts.v7_chunk_ms = 2000;
        fopts.worker_threads = 1;
        fopts.overwrite = true;
        std::string ferr;
        REQUIRE_TRUE(pack_album_files_with_options({path_to_u8(flac_path)}, path_to_u8(flac_v7_out), nullptr, nullptr, fopts, &ferr),
                     "FLAC -> V7 pack failed");
        zlaf_v7_probe_t fprobe{};
        REQUIRE_TRUE(zlaf_v7_probe_file(path_to_u8(flac_v7_out).c_str(), &fprobe, verr, sizeof(verr)) == ZLAF_OK &&
                         fprobe.version == 7 && fprobe.track_count == 1,
                     "FLAC -> V7 standalone probe failed");
        zlaf_v7_free_probe(&fprobe);
        uint32_t funpacked = 0;
        REQUIRE_TRUE(zlaf_v7_unpack_fast(path_to_u8(flac_v7_out).c_str(), path_to_u8(tmp.path / "flac_v7_unp").c_str(),
                                         nullptr, &funpacked, verr, sizeof(verr)) == ZLAF_OK && funpacked == 1,
                     "FLAC -> V7 unpack failed");

        /* (b) v5 .7ZLAF -> V7 album */
        const auto v5_in = tmp.path / "src_v5.7zlaf";
        {
            zlaf_encode_options_t e5{};
            e5.backend = ZLAF_BACKEND_V6_POTATO;
            e5.tags_json = R"({"title":"V5 In"})";
            uint8_t *ebuf = nullptr;
            size_t elen = 0;
            const auto pcm_v5 = make_sine_wav_bytes(44100, 4096, 523.25, 0.3);
            REQUIRE_TRUE(zlaf_encode_pcm_to_v5_buffer(pcm_v5.data() + 44, pcm_v5.size() - 44, 2, 2, 44100, &e5, &ebuf, &elen, nullptr) == ZLAF_OK,
                         "encode temp v5 source failed");
            std::ofstream of5(v5_in, std::ios::binary);
            of5.write(reinterpret_cast<const char *>(ebuf), static_cast<std::streamsize>(elen));
            zlaf_free_buffer(ebuf);
        }
        const auto v5_v7_out = tmp.path / "from_v5_v7.7zlaf";
        REQUIRE_TRUE(pack_album_files_with_options({path_to_u8(v5_in)}, path_to_u8(v5_v7_out), nullptr, nullptr, fopts, &ferr),
                     "v5 -> V7 pack failed");
        REQUIRE_TRUE(zlaf_v7_probe_file(path_to_u8(v5_v7_out).c_str(), &fprobe, verr, sizeof(verr)) == ZLAF_OK &&
                         fprobe.version == 7 && fprobe.track_count == 1,
                     "v5 -> V7 standalone probe failed");
        zlaf_v7_free_probe(&fprobe);

        /* (c) CUE + backing WAV -> V7 album */
        const auto cue_wav = tmp.path / "disc_img.wav";
        const auto cue_wav_bytes = make_sine_wav_bytes(44100, 44100, 440.0, 0.3);
        {
            std::ofstream wf(cue_wav, std::ios::binary);
            wf.write(reinterpret_cast<const char *>(cue_wav_bytes.data()), static_cast<std::streamsize>(cue_wav_bytes.size()));
        }
        const auto cue_file = tmp.path / "disc_img.cue";
        {
            std::ofstream cf(cue_file, std::ios::binary);
            cf << "PERFORMER \"Cue Artist\"\n"
               << "TITLE \"Cue V7 Album\"\n"
               << "FILE \"disc_img.wav\" WAVE\n"
               << "  TRACK 01 AUDIO\n"
               << "    TITLE \"Cue One\"\n"
               << "    INDEX 01 00:00:00\n"
               << "  TRACK 02 AUDIO\n"
               << "    TITLE \"Cue Two\"\n"
               << "    INDEX 01 00:00:37\n";
        }
        const auto cue_v7_out = tmp.path / "from_cue_v7.7zlaf";
        REQUIRE_TRUE(pack_album_files_with_options({path_to_u8(cue_file)}, path_to_u8(cue_v7_out), nullptr, nullptr, fopts, &ferr),
                     "CUE -> V7 pack failed");
        REQUIRE_TRUE(zlaf_v7_probe_file(path_to_u8(cue_v7_out).c_str(), &fprobe, verr, sizeof(verr)) == ZLAF_OK &&
                         fprobe.version == 7 && fprobe.track_count == 2,
                     "CUE -> V7 standalone probe failed");
        zlaf_v7_free_probe(&fprobe);
    }

    /* #85: V7 seek on null sink does not leave stuck 'Decoding album...' status */
    {
        MockUiDispatcher v7_disp;
        PlayerController v7_pc(&v7_queue, &v7_disp);
        std::string last_status;
        bool loaded_flag = false;
        v7_pc.set_callbacks({
            .on_status = [&](const std::string &s) { last_status = s; },
            .on_track_loaded = [&](const QueueItem &, const TrackMetadataInfo &) { loaded_flag = true; }
        });
        v7_pc.set_output_routing("__null__", "Headless Null Sink", false);
        v7_pc.set_volume_percent(0);
        v7_pc.play_index(0);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline && !loaded_flag) {
            v7_disp.drain();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        v7_disp.drain();
        REQUIRE_TRUE(loaded_flag, "V7 album failed to load on null sink for #85 seek test");
        v7_pc.seek_album_normalized(0.5f);
        for (int i = 0; i < 20; ++i) {
            v7_disp.drain();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        REQUIRE_TRUE(last_status.find("Decoding ") == std::string::npos,
                     "V7 seek must not leave stuck 'Decoding ...' status");
        v7_pc.shutdown();
    }

    /* CdRipJob V7 defaults + output planning compatibility */
    CdRipJob rip_job;
    REQUIRE_TRUE(!rip_job.use_v7 && rip_job.v7_chunk_ms == 0 && rip_job.v7_worker_threads == 0,
                 "CdRipJob V7 options must default to opt-in false / auto");
    rip_job.use_v7 = true;
    rip_job.v7_chunk_ms = 4000;
    rip_job.v7_worker_threads = 2;
    rip_job.format = CdRipFormat::SevenZlaf;
    rip_job.single_file_album = true;
    rip_job.output_root = path_to_u8(tmp.path / "rip_out");
    rip_job.album = "V7 Rip Album";
    CdRipSelection sel;
    sel.track.track_number = 1;
    sel.title = "Track One";
    rip_job.selected.push_back(sel);
    CdRipPlan rip_plan;
    std::string rip_err;
    REQUIRE_TRUE(plan_cd_rip_outputs(rip_job, rip_plan, rip_err) && !rip_plan.album_zlaf_path.empty(),
                 "plan_cd_rip_outputs failed with V7 options enabled");

    return true;
}

bool test_audio_handback_safety() {
    /* Non-existent device ID must return cleanly and quickly without throwing/hanging. */
    const auto t0 = std::chrono::steady_clock::now();
    zlaf_audio_handback_shared_device("__zlaf_nonexistent_test_endpoint__");
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0
    ).count();
    REQUIRE_TRUE(elapsed_ms <= 500, "zlaf_audio_handback_shared_device took too long on missing endpoint");

    /* Null/default handback and PlayerController shutdown without an active stream must succeed cleanly. */
    zlaf_audio_handback_shared_device(nullptr);
    AudioQueue q;
    MockUiDispatcher disp;
    PlayerController pc(&q, &disp);
    REQUIRE_TRUE(!pc.hardware_volume_available(),
                 "hardware_volume_available() must default to false before an exclusive stream opens");
    int hw_vol_supported = 1;
    const int hw_rc_null = zlaf_audio_device_supports_hardware_volume(nullptr, &hw_vol_supported, nullptr, 0);
    REQUIRE_TRUE(hw_rc_null == ZLAF_OK || hw_rc_null == ZLAF_ERR_IO || hw_rc_null == ZLAF_ERR_INVALID_ARG,
                 "zlaf_audio_device_supports_hardware_volume(nullptr) returned unexpected code");
    int hw_vol_missing = 1;
    (void)zlaf_audio_device_supports_hardware_volume(
        "__zlaf_nonexistent_test_endpoint__", &hw_vol_missing, nullptr, 0
    );
    pc.set_output_routing("__zlaf_nonexistent_test_endpoint__", "Missing", true);
    pc.stop();
    REQUIRE_TRUE(pc.shutdown(), "PlayerController::shutdown() failed");
    return true;
}

bool test_eof_advance_error_clear_and_bounded_switch() {
    ScopedTempDir tmp;
    MockUiDispatcher disp;
    AudioQueue queue;

    const auto wav1 = tmp.path / "eof_track_1.wav";
    const auto wav2 = tmp.path / "eof_track_2.wav";
    const auto empty_wav = tmp.path / "empty_zero_frames.wav";
    const auto wav_bytes = make_minimal_wav_bytes(44100, 1024);
    const auto zero_wav_bytes = make_minimal_wav_bytes(44100, 0);
    {
        std::ofstream f1(wav1, std::ios::binary);
        f1.write(reinterpret_cast<const char *>(wav_bytes.data()), static_cast<std::streamsize>(wav_bytes.size()));
        std::ofstream f2(wav2, std::ios::binary);
        f2.write(reinterpret_cast<const char *>(wav_bytes.data()), static_cast<std::streamsize>(wav_bytes.size()));
        std::ofstream f3(empty_wav, std::ios::binary);
        f3.write(reinterpret_cast<const char *>(zero_wav_bytes.data()), static_cast<std::streamsize>(zero_wav_bytes.size()));
    }

    REQUIRE_TRUE(queue.add_files({path_to_u8(wav1), path_to_u8(wav2)}) == 2,
                 "Failed adding EOF WAV test files");

    PlayerController pc(&queue, &disp);
    std::vector<int> loaded_indices;
    std::string last_status;
    std::string last_error;
    int error_count = 0;
    pc.set_callbacks({
        .on_status = [&](const std::string &s) { last_status = s; },
        .on_job_failed = [&](const std::string &e) { last_error = e; ++error_count; },
        .on_track_loaded = [&](const QueueItem &, const TrackMetadataInfo &) {
            loaded_indices.push_back(pc.current_index());
        }
    });
    pc.set_output_routing("__null__", "Headless Null Sink", false);
    pc.set_volume_percent(0);

    /* 1. P1.4: Track 0 -> auto-advance to Track 1 -> stop cleanly with loop=off */
    pc.play_index(0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    bool saw_finished = false;
    while (std::chrono::steady_clock::now() < deadline) {
        disp.drain();
        pc.poll_playback_tick();
        if (last_status == "Playback finished." && !pc.is_playing()) {
            saw_finished = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    REQUIRE_TRUE(saw_finished, "EOF did not auto-advance and stop cleanly with loop=off");
    REQUIRE_TRUE(loaded_indices.size() == 2 && loaded_indices[0] == 0 && loaded_indices[1] == 1,
                 "Expected auto-advance from queue index 0 to index 1");

    /* Now append empty WAV and unresolved track for P1.5 / P1.6 error-clear tests */
    REQUIRE_TRUE(queue.add_files({path_to_u8(empty_wav)}) == 1,
                 "Failed adding empty zero-frame WAV test file");
    QueueItem unres;
    unres.file_path = path_to_u8(tmp.path / "missing.wav");
    unres.title = "Missing Track";
    unres.unresolved = true;
    unres.unresolved_reason = UnresolvedReason::FileMissing;
    queue.items.push_back(unres);

    /* 2. P1.6: Unresolved track clears stale Now Playing (no track 1 left loaded) */
    REQUIRE_TRUE(pc.has_loaded_track(), "Track 1 should be loaded after natural finish");
    error_count = 0;
    last_error.clear();
    pc.play_index(3);
    disp.drain();
    REQUIRE_TRUE(error_count == 1 && !last_error.empty(), "Unresolved track should emit on_job_failed");
    REQUIRE_TRUE(!pc.has_loaded_track() && !pc.is_playing(),
                 "Unresolved track failure must clear stale Now Playing state");

    /* 3. P1.5 + P1.6: Zero-frame empty WAV fails gracefully without staying stuck at Playing 0:00/0:00 */
    pc.play_index(0);
    const auto load_dl = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < load_dl && !pc.has_loaded_track()) {
        disp.drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE_TRUE(pc.has_loaded_track(), "Failed re-loading track 0 before empty WAV test");
    error_count = 0;
    last_error.clear();
    pc.play_index(2);
    const auto err_dl = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < err_dl && error_count == 0) {
        disp.drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    disp.drain();
    REQUIRE_TRUE(error_count == 1 && !last_error.empty(), "Zero-frame WAV should emit on_job_failed");
    REQUIRE_TRUE(!pc.has_loaded_track() && !pc.is_playing(),
                 "Zero-frame WAV must clear stale Now Playing and never stay stuck Playing 0:00/0:00");

    /* 4. P0.1 / P0.2: Bounded non-deadlocking device switch to invalid endpoint + open error */
    const auto t_open = std::chrono::steady_clock::now();
    zlaf_audio_stream_config_t bad_cfg{};
    bad_cfg.device_hw_id = "__zlaf_nonexistent_test_endpoint__";
    bad_cfg.sample_rate = 48000;
    bad_cfg.channels = 2;
    bad_cfg.sample_width = 2;
    bad_cfg.exclusive_bitperfect = 0;
    zlaf_audio_stream_t *bad_stream = nullptr;
    char aerr[256]{};
    const int bad_rc = zlaf_audio_stream_open(&bad_cfg, &bad_stream, nullptr, aerr, sizeof(aerr));
    const auto open_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t_open
    ).count();
    REQUIRE_TRUE(bad_rc != ZLAF_OK && bad_stream == nullptr && open_ms < 2000,
                 "zlaf_audio_stream_open on nonexistent endpoint must fail quickly without hanging");

    pc.play_index(0);
    const auto load_dl2 = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < load_dl2 && !pc.has_loaded_track()) {
        disp.drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE_TRUE(pc.has_loaded_track(), "Failed re-loading track 0 before device switch test");
    error_count = 0;
    const auto t_sw = std::chrono::steady_clock::now();
    pc.set_output_routing("__zlaf_nonexistent_test_endpoint__", "Missing", false);
    const auto sw_dl = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < sw_dl && error_count == 0) {
        disp.drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto sw_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t_sw
    ).count();
    REQUIRE_TRUE(sw_ms < 2500 && error_count >= 1 && !pc.has_loaded_track() && !pc.is_playing(),
                 "Device switch to missing endpoint must finish boundedly, fail closed, and clear stale Now Playing");

    REQUIRE_TRUE(pc.shutdown(), "PlayerController::shutdown() failed after bounded switch test");
    return true;
}

} // namespace

int main() {
    std::printf("Running headless zlaf_studio_logic C++23 test suite...\n");
    if (!test_settings_migration()) return 1;
    std::printf("  [PASS] test_settings_migration\n");
    if (!test_first_run_setup()) return 1;
    std::printf("  [PASS] test_first_run_setup\n");
    if (!test_player_controller()) return 1;
    std::printf("  [PASS] test_player_controller\n");
    if (!test_job_cancellation()) return 1;
    std::printf("  [PASS] test_job_cancellation\n");
    if (!test_passive_poll_quietness()) return 1;
    std::printf("  [PASS] test_passive_poll_quietness\n");
    if (!test_cd_rip_plan()) return 1;
    std::printf("  [PASS] test_cd_rip_plan\n");
    if (!test_soft_blur_backdrop()) return 1;
    std::printf("  [PASS] test_soft_blur_backdrop\n");
    if (!test_v6_virtual_queue_and_markers()) return 1;
    std::printf("  [PASS] test_v6_virtual_queue_and_markers\n");
    if (!test_playlists_recovery_and_batch_relink()) return 1;
    std::printf("  [PASS] test_playlists_recovery_and_batch_relink\n");
    if (!test_hot_swap_container_handle()) return 1;
    std::printf("  [PASS] test_hot_swap_container_handle\n");
    if (!test_replaygain_and_exclusive_bypass()) return 1;
    std::printf("  [PASS] test_replaygain_and_exclusive_bypass\n");
    if (!test_mixed_format_v6_and_audible_sync()) return 1;
    std::printf("  [PASS] test_mixed_format_v6_and_audible_sync\n");
    if (!test_studio_diagnostics()) return 1;
    std::printf("  [PASS] test_studio_diagnostics\n");
    if (!test_developer_mode_and_v7_wiring()) return 1;
    std::printf("  [PASS] test_developer_mode_and_v7_wiring\n");
    if (!test_audio_handback_safety()) return 1;
    std::printf("  [PASS] test_audio_handback_safety\n");
    if (!test_eof_advance_error_clear_and_bounded_switch()) return 1;
    std::printf("  [PASS] test_eof_advance_error_clear_and_bounded_switch\n");
    std::printf("All zlaf_studio_logic tests passed.\n");
    return 0;
}
