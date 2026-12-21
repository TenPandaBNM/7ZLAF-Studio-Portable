#include "logic/aero_backdrop_renderer.hpp"
#include "logic/studio_cd_rip.hpp"
#include "logic/studio_dispatcher.hpp"
#include "logic/studio_encoder_log.hpp"
#include "logic/studio_hydrator.hpp"
#include "logic/studio_image_blur.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_player.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_track_readout.hpp"
#include "platform/linux_platform_bridge.hpp"
#include "platform/win_platform_bridge.hpp"

#include <atomic>
#include <chrono>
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
    std::printf("All zlaf_studio_logic tests passed.\n");
    return 0;
}
